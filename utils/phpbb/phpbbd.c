/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * phpbbd
 *   - shared multi-process phpBB worker daemon for the LBBS phpBB backend
 *
 * The daemon owns a pool of persistent lbbs-worker.php processes and serves
 * one newline-delimited JSON request per Unix socket connection. Each worker
 * handles one request at a time; waiting clients are served in FIFO order.
 *
 * Copyright (C) 2004-2005, 2025-2027  Ling YE <leaflet@leafok.com>
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "backend_phpbb_client.h"
#include "bbs.h"
#include "common.h"
#include "init.h"
#include "log.h"
#include <errno.h>
#include <fcntl.h>
#include <libgen.h>
#include <locale.h>
#include <poll.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#ifdef __linux__
#include <sys/prctl.h>
#endif

enum phpbbd_constant_t
{
	PHPBBD_REQUEST_MAX_LEN = 16 * 1024 * 1024,
	PHPBBD_OUTPUT_HIGH_WATER = 256 * 1024,
	PHPBBD_IO_CHUNK_LEN = 8192,
	PHPBBD_LISTEN_BACKLOG = 128,
	PHPBBD_WORKER_RESPAWN_SEC = 1,
	PHPBBD_SHUTDOWN_WAIT_MS = 2000,
	PHPBBD_STDERR_LINE_MAX = 1024,
	PHPBBD_POLL_TIMEOUT_MS = 1000,
	PHPBBD_WORKER_END_PREFIX_LEN = 13,
};

enum phpbbd_worker_state_t
{
	PHPBBD_WORKER_EMPTY = 0,
	PHPBBD_WORKER_IDLE = 1,
	PHPBBD_WORKER_BUSY = 2,
};

enum phpbbd_client_state_t
{
	PHPBBD_CLIENT_READING = 0,
	PHPBBD_CLIENT_WAITING = 1,
	PHPBBD_CLIENT_RESPONDING = 2,
};

enum phpbbd_poll_kind_t
{
	PHPBBD_POLL_LISTENER = 0,
	PHPBBD_POLL_CLIENT = 1,
	PHPBBD_POLL_WORKER_IN = 2,
	PHPBBD_POLL_WORKER_OUT = 3,
	PHPBBD_POLL_WORKER_ERR = 4,
};

typedef struct _phpbbd_sbuf_t
{
	char *data;
	size_t len;
	size_t cap;
} PHPBBD_SBUF;

typedef struct _phpbbd_worker_t PHPBBD_WORKER;
typedef struct _phpbbd_client_t PHPBBD_CLIENT;

struct _phpbbd_client_t
{
	int fd;
	int state;
	uint64_t seq;
	time_t deadline;
	PHPBBD_SBUF in;
	PHPBBD_SBUF out;
	size_t out_off;
	PHPBBD_WORKER *worker;
	int close_after_flush;
	int close_now;
	PHPBBD_CLIENT *next;
};

struct _phpbbd_worker_t
{
	int slot;
	pid_t pid;
	int in_fd;
	int out_fd;
	int err_fd;
	int state;
	PHPBBD_CLIENT *client;
	size_t req_written;
	int out_eof;
	int err_eof;
	int exited;
	int exit_status;
	time_t next_spawn;
	int line_prefix_pos;
	int line_is_end;
	char err_line[PHPBBD_STDERR_LINE_MAX];
	size_t err_line_len;
};

struct _phpbbd_poll_item_t
{
	int kind;
	void *ptr;
};

static const char WORKER_END_PREFIX[PHPBBD_WORKER_END_PREFIX_LEN] = "{\"type\":\"end\"";

static PHPBBD_WORKER *phpbbd_workers = NULL;
static int phpbbd_worker_count = 0;
static PHPBBD_CLIENT *phpbbd_clients = NULL;
static int phpbbd_listener_fd = -1;
static int phpbbd_socket_bound = 0;
static uint64_t phpbbd_next_seq = 0;
static const char *phpbbd_php_cli = "php";

static struct pollfd *phpbbd_poll_fds = NULL;
static struct _phpbbd_poll_item_t *phpbbd_poll_items = NULL;
static size_t phpbbd_poll_cap = 0;

static int phpbbd_sbuf_reserve(PHPBBD_SBUF *sb, size_t extra)
{
	size_t need;
	size_t cap;
	char *p;

	need = sb->len + extra + 1;
	if (need <= sb->cap)
	{
		return 0;
	}
	cap = (sb->cap == 0) ? 256 : sb->cap;
	while (cap < need)
	{
		cap *= 2;
	}
	p = realloc(sb->data, cap);
	if (p == NULL)
	{
		return -1;
	}
	sb->data = p;
	sb->cap = cap;
	return 0;
}

static int phpbbd_sbuf_append(PHPBBD_SBUF *sb, const char *s, size_t n)
{
	if (phpbbd_sbuf_reserve(sb, n) < 0)
	{
		return -1;
	}
	memcpy(sb->data + sb->len, s, n);
	sb->len += n;
	sb->data[sb->len] = '\0';
	return 0;
}

static int phpbbd_sbuf_append_str(PHPBBD_SBUF *sb, const char *s)
{
	return phpbbd_sbuf_append(sb, s, strlen(s));
}

static int phpbbd_sbuf_append_json_string(PHPBBD_SBUF *sb, const char *s)
{
	static const char hex[] = "0123456789abcdef";
	const unsigned char *p = (const unsigned char *)s;

	if (phpbbd_sbuf_append(sb, "\"", 1) < 0)
	{
		return -1;
	}
	for (; *p != '\0'; p++)
	{
		switch (*p)
		{
		case '"':
			if (phpbbd_sbuf_append(sb, "\\\"", 2) < 0)
				return -1;
			break;
		case '\\':
			if (phpbbd_sbuf_append(sb, "\\\\", 2) < 0)
				return -1;
			break;
		case '\b':
			if (phpbbd_sbuf_append(sb, "\\b", 2) < 0)
				return -1;
			break;
		case '\f':
			if (phpbbd_sbuf_append(sb, "\\f", 2) < 0)
				return -1;
			break;
		case '\n':
			if (phpbbd_sbuf_append(sb, "\\n", 2) < 0)
				return -1;
			break;
		case '\r':
			if (phpbbd_sbuf_append(sb, "\\r", 2) < 0)
				return -1;
			break;
		case '\t':
			if (phpbbd_sbuf_append(sb, "\\t", 2) < 0)
				return -1;
			break;
		default:
			if (*p < 0x20)
			{
				char esc[7];
				esc[0] = '\\';
				esc[1] = 'u';
				esc[2] = '0';
				esc[3] = '0';
				esc[4] = hex[(*p >> 4) & 0x0f];
				esc[5] = hex[*p & 0x0f];
				esc[6] = '\0';
				if (phpbbd_sbuf_append(sb, esc, 6) < 0)
					return -1;
			}
			else if (phpbbd_sbuf_append(sb, (const char *)p, 1) < 0)
			{
				return -1;
			}
			break;
		}
	}
	return phpbbd_sbuf_append(sb, "\"", 1);
}

static void phpbbd_sbuf_clear(PHPBBD_SBUF *sb)
{
	sb->len = 0;
	if (sb->data != NULL)
	{
		sb->data[0] = '\0';
	}
}

static void phpbbd_sbuf_free(PHPBBD_SBUF *sb)
{
	free(sb->data);
	sb->data = NULL;
	sb->len = 0;
	sb->cap = 0;
}

static void phpbbd_set_nonblock_cloexec(int fd)
{
	int flags;

	flags = fcntl(fd, F_GETFL, 0);
	if (flags >= 0)
	{
		(void)fcntl(fd, F_SETFL, flags | O_NONBLOCK);
	}
	(void)fcntl(fd, F_SETFD, FD_CLOEXEC);
}

static void phpbbd_worker_reset_parser(PHPBBD_WORKER *w)
{
	w->line_prefix_pos = 0;
	w->line_is_end = 0;
	w->req_written = 0;
}

static void phpbbd_worker_close_fds(PHPBBD_WORKER *w)
{
	if (w->in_fd >= 0)
	{
		close(w->in_fd);
		w->in_fd = -1;
	}
	if (w->out_fd >= 0)
	{
		close(w->out_fd);
		w->out_fd = -1;
	}
	if (w->err_fd >= 0)
	{
		close(w->err_fd);
		w->err_fd = -1;
	}
}

static void phpbbd_worker_clear(PHPBBD_WORKER *w, int respawn_delay)
{
	phpbbd_worker_close_fds(w);
	if (w->pid > 0)
	{
		(void)kill(w->pid, SIGKILL);
		while (waitpid(w->pid, NULL, 0) < 0 && errno == EINTR)
		{
		}
	}
	w->pid = 0;
	w->state = PHPBBD_WORKER_EMPTY;
	w->client = NULL;
	w->req_written = 0;
	w->out_eof = 0;
	w->err_eof = 0;
	w->exited = 0;
	w->next_spawn = time(NULL) + respawn_delay;
	phpbbd_worker_reset_parser(w);
}

static void phpbbd_worker_log_err_line(PHPBBD_WORKER *w)
{
	if (w->err_line_len > 0)
	{
		w->err_line[w->err_line_len] = '\0';
		log_error("phpBB worker[%d] stderr: %s", w->slot, w->err_line);
		w->err_line_len = 0;
	}
}

static void phpbbd_worker_log_stderr_bytes(PHPBBD_WORKER *w, const char *buf, size_t len)
{
	size_t i;

	for (i = 0; i < len; i++)
	{
		if (buf[i] == '\n' || buf[i] == '\r')
		{
			phpbbd_worker_log_err_line(w);
			continue;
		}
		if (w->err_line_len >= sizeof(w->err_line) - 1)
		{
			phpbbd_worker_log_err_line(w);
		}
		w->err_line[w->err_line_len] = buf[i];
		w->err_line_len++;
	}
}

static void phpbbd_worker_drain_stderr(PHPBBD_WORKER *w)
{
	char chunk[PHPBBD_IO_CHUNK_LEN];

	if (w->err_fd < 0 || w->err_eof)
	{
		return;
	}
	for (;;)
	{
		ssize_t n = read(w->err_fd, chunk, sizeof(chunk));
		if (n > 0)
		{
			phpbbd_worker_log_stderr_bytes(w, chunk, (size_t)n);
			continue;
		}
		if (n == 0)
		{
			phpbbd_worker_log_err_line(w);
			w->err_eof = 1;
			break;
		}
		if (errno == EINTR)
		{
			continue;
		}
		if (errno == EAGAIN || errno == EWOULDBLOCK)
		{
			break;
		}
		w->err_eof = 1;
		break;
	}
}

static int phpbbd_worker_spawn(PHPBBD_WORKER *w)
{
	int in_pipe[2] = {-1, -1};
	int out_pipe[2] = {-1, -1};
	int err_pipe[2] = {-1, -1};
	const char *root;
	pid_t parent_pid;
	pid_t pid;

	root = BBS_phpbb_root;
	if (pipe(in_pipe) != 0 || pipe(out_pipe) != 0 || pipe(err_pipe) != 0)
	{
		log_error("phpBB worker[%d] pipe() error: %s", w->slot, strerror(errno));
		goto error;
	}
	parent_pid = getpid();
	pid = fork();
	if (pid < 0)
	{
		log_error("phpBB worker[%d] fork() error: %s", w->slot, strerror(errno));
		goto error;
	}
	if (pid == 0)
	{
		close(in_pipe[1]);
		close(out_pipe[0]);
		close(err_pipe[0]);
		if (dup2(in_pipe[0], STDIN_FILENO) < 0 ||
			dup2(out_pipe[1], STDOUT_FILENO) < 0 ||
			dup2(err_pipe[1], STDERR_FILENO) < 0)
		{
			_exit(126);
		}
		if (in_pipe[0] != STDIN_FILENO)
			close(in_pipe[0]);
		if (out_pipe[1] != STDOUT_FILENO)
			close(out_pipe[1]);
		if (err_pipe[1] != STDERR_FILENO)
			close(err_pipe[1]);
#ifdef __linux__
		(void)prctl(PR_SET_PDEATHSIG, SIGTERM);
#endif
		if (getppid() != parent_pid)
		{
			_exit(0);
		}
		if (root != NULL && root[0] != '\0')
		{
			setenv("LBBS_PHPBB_ROOT", root, 1);
		}
		execlp(phpbbd_php_cli, phpbbd_php_cli, BBS_phpbb_worker, (char *)NULL);
		_exit(127);
	}

	close(in_pipe[0]);
	close(out_pipe[1]);
	close(err_pipe[1]);
	in_pipe[0] = -1;
	out_pipe[1] = -1;
	err_pipe[1] = -1;

	w->pid = pid;
	w->in_fd = in_pipe[1];
	w->out_fd = out_pipe[0];
	w->err_fd = err_pipe[0];
	in_pipe[1] = -1;
	out_pipe[0] = -1;
	err_pipe[0] = -1;
	phpbbd_set_nonblock_cloexec(w->in_fd);
	phpbbd_set_nonblock_cloexec(w->out_fd);
	phpbbd_set_nonblock_cloexec(w->err_fd);
	w->state = PHPBBD_WORKER_IDLE;
	w->client = NULL;
	w->out_eof = 0;
	w->err_eof = 0;
	w->exited = 0;
	w->err_line_len = 0;
	phpbbd_worker_reset_parser(w);
	log_common("phpBB worker[%d] started (pid %d)", w->slot, (int)pid);
	return 0;

error:
	if (in_pipe[0] >= 0)
		close(in_pipe[0]);
	if (in_pipe[1] >= 0)
		close(in_pipe[1]);
	if (out_pipe[0] >= 0)
		close(out_pipe[0]);
	if (out_pipe[1] >= 0)
		close(out_pipe[1]);
	if (err_pipe[0] >= 0)
		close(err_pipe[0]);
	if (err_pipe[1] >= 0)
		close(err_pipe[1]);
	w->state = PHPBBD_WORKER_EMPTY;
	w->pid = 0;
	w->next_spawn = time(NULL) + PHPBBD_WORKER_RESPAWN_SEC;
	return -1;
}

static void phpbbd_client_detach_worker(PHPBBD_CLIENT *c)
{
	PHPBBD_WORKER *w = c->worker;

	if (w == NULL)
	{
		return;
	}
	log_common("Client disconnected during worker[%d] request; killing worker", w->slot);
	phpbbd_worker_clear(w, 0);
	c->worker = NULL;
}

static int phpbbd_client_queue_error(PHPBBD_CLIENT *c, const char *code, const char *msg)
{
	phpbbd_sbuf_clear(&c->out);
	c->out_off = 0;
	if (phpbbd_sbuf_append_str(&c->out, "{\"type\":\"end\",\"ok\":false,\"error\":") < 0 ||
		phpbbd_sbuf_append_json_string(&c->out, code) < 0 ||
		phpbbd_sbuf_append_str(&c->out, ",\"error_message\":") < 0 ||
		phpbbd_sbuf_append_json_string(&c->out, msg) < 0 ||
		phpbbd_sbuf_append_str(&c->out, "}\n") < 0)
	{
		c->close_now = 1;
		return -1;
	}
	c->state = PHPBBD_CLIENT_RESPONDING;
	c->close_after_flush = 1;
	c->deadline = time(NULL) + BBS_BACKEND_WORKER_TIMEOUT_SEC;
	return 0;
}

static PHPBBD_CLIENT *phpbbd_client_new(int fd)
{
	PHPBBD_CLIENT *c;

	c = calloc(1, sizeof(*c));
	if (c == NULL)
	{
		return NULL;
	}
	c->fd = fd;
	c->state = PHPBBD_CLIENT_READING;
	c->deadline = time(NULL) + BBS_BACKEND_WORKER_TIMEOUT_SEC;
	return c;
}

static void phpbbd_client_close_now(PHPBBD_CLIENT *c)
{
	phpbbd_client_detach_worker(c);
	if (c->fd >= 0)
	{
		close(c->fd);
		c->fd = -1;
	}
	phpbbd_sbuf_free(&c->in);
	phpbbd_sbuf_free(&c->out);
	free(c);
}

static void phpbbd_worker_finish_response(PHPBBD_WORKER *w)
{
	PHPBBD_CLIENT *c = w->client;

	w->client = NULL;
	phpbbd_worker_reset_parser(w);
	if (c != NULL)
	{
		c->worker = NULL;
		c->state = PHPBBD_CLIENT_RESPONDING;
		c->close_after_flush = 1;
		c->deadline = time(NULL) + BBS_BACKEND_WORKER_TIMEOUT_SEC;
	}
	if (w->exited)
	{
		phpbbd_worker_clear(w, PHPBBD_WORKER_RESPAWN_SEC);
	}
	else
	{
		w->state = PHPBBD_WORKER_IDLE;
	}
}

static void phpbbd_worker_fail(PHPBBD_WORKER *w, const char *code, const char *msg)
{
	PHPBBD_CLIENT *c = w->client;

	phpbbd_worker_drain_stderr(w);
	log_error("phpBB worker[%d] failed: %s: %s", w->slot, code, msg);
	if (c != NULL)
	{
		c->worker = NULL;
	}
	phpbbd_worker_clear(w, PHPBBD_WORKER_RESPAWN_SEC);
	if (c != NULL)
	{
		(void)phpbbd_client_queue_error(c, code, msg);
	}
}

static void phpbbd_worker_detect_end(PHPBBD_WORKER *w, const char *buf, size_t len, int *p_end_seen)
{
	size_t i;

	*p_end_seen = 0;
	for (i = 0; i < len; i++)
	{
		unsigned char b = (unsigned char)buf[i];

		if (w->line_prefix_pos >= 0)
		{
			if (b == (unsigned char)WORKER_END_PREFIX[w->line_prefix_pos])
			{
				w->line_prefix_pos++;
				if (w->line_prefix_pos == PHPBBD_WORKER_END_PREFIX_LEN)
				{
					w->line_is_end = 1;
					w->line_prefix_pos = -1;
				}
			}
			else
			{
				w->line_prefix_pos = -1;
			}
		}
		if (b == '\n')
		{
			if (w->line_is_end)
			{
				*p_end_seen = 1;
				w->line_prefix_pos = 0;
				w->line_is_end = 0;
				break;
			}
			w->line_prefix_pos = 0;
			w->line_is_end = 0;
		}
	}
}

static size_t phpbbd_client_out_pending(PHPBBD_CLIENT *c)
{
	return (c->out.len > c->out_off) ? (c->out.len - c->out_off) : 0;
}

static void phpbbd_process_worker_out(PHPBBD_WORKER *w)
{
	PHPBBD_CLIENT *c = w->client;
	char chunk[PHPBBD_IO_CHUNK_LEN];

	if (w == NULL || w->state != PHPBBD_WORKER_BUSY || c == NULL || c->close_now || w->out_fd < 0 ||
		w->out_eof)
	{
		return;
	}
	for (;;)
	{
		ssize_t n;
		int end_seen = 0;

		if (phpbbd_client_out_pending(c) >= PHPBBD_OUTPUT_HIGH_WATER)
		{
			break;
		}
		n = read(w->out_fd, chunk, sizeof(chunk));
		if (n > 0)
		{
			phpbbd_worker_detect_end(w, chunk, (size_t)n, &end_seen);
			if (phpbbd_sbuf_append(&c->out, chunk, (size_t)n) < 0)
			{
				phpbbd_worker_fail(w, "oom", "out of memory");
				return;
			}
			if (end_seen)
			{
				phpbbd_worker_finish_response(w);
				return;
			}
			continue;
		}
		if (n == 0)
		{
			w->out_eof = 1;
			phpbbd_worker_fail(w, "worker_exit", "worker closed stdout without end record");
			return;
		}
		if (errno == EINTR)
		{
			continue;
		}
		if (errno == EAGAIN || errno == EWOULDBLOCK)
		{
			break;
		}
		w->out_eof = 1;
		phpbbd_worker_fail(w, "worker_exit", "read from worker failed");
		return;
	}
}

static void phpbbd_process_worker_in(PHPBBD_WORKER *w)
{
	PHPBBD_CLIENT *c = w->client;

	if (w == NULL || w->state != PHPBBD_WORKER_BUSY || c == NULL || c->close_now || w->in_fd < 0 ||
		w->req_written >= c->in.len)
	{
		return;
	}
	for (;;)
	{
		ssize_t n;

		if (w->req_written >= c->in.len)
		{
			return;
		}
		n = write(w->in_fd, c->in.data + w->req_written, c->in.len - w->req_written);
		if (n > 0)
		{
			w->req_written += (size_t)n;
			continue;
		}
		if (n == 0)
		{
			phpbbd_worker_fail(w, "write_failed", "short write to worker");
			return;
		}
		if (errno == EINTR)
		{
			continue;
		}
		if (errno == EAGAIN || errno == EWOULDBLOCK)
		{
			return;
		}
		phpbbd_worker_fail(w, "write_failed", "write to worker failed");
		return;
	}
}

static void phpbbd_process_worker_err(PHPBBD_WORKER *w)
{
	char chunk[PHPBBD_IO_CHUNK_LEN];

	if (w == NULL || w->err_fd < 0 || w->err_eof)
	{
		return;
	}
	for (;;)
	{
		ssize_t n = read(w->err_fd, chunk, sizeof(chunk));
		if (n > 0)
		{
			phpbbd_worker_log_stderr_bytes(w, chunk, (size_t)n);
			continue;
		}
		if (n == 0)
		{
			phpbbd_worker_log_err_line(w);
			w->err_eof = 1;
			return;
		}
		if (errno == EINTR)
		{
			continue;
		}
		if (errno == EAGAIN || errno == EWOULDBLOCK)
		{
			return;
		}
		phpbbd_worker_log_err_line(w);
		w->err_eof = 1;
		return;
	}
}

static void phpbbd_reap_children(void)
{
	pid_t pid;
	int status;
	int i;

	for (;;)
	{
		pid = waitpid(-1, &status, WNOHANG);
		if (pid == 0)
		{
			return;
		}
		if (pid < 0)
		{
			if (errno == EINTR)
			{
				continue;
			}
			return;
		}
		for (i = 0; i < phpbbd_worker_count; i++)
		{
			PHPBBD_WORKER *w = &phpbbd_workers[i];

			if (w->pid != pid)
			{
				continue;
			}
			w->pid = 0;
			w->exited = 1;
			w->exit_status = status;
			if (WIFEXITED(status))
			{
				log_error("phpBB worker[%d] exited with status %d", w->slot, WEXITSTATUS(status));
			}
			else if (WIFSIGNALED(status))
			{
				log_error("phpBB worker[%d] killed by signal %d", w->slot, WTERMSIG(status));
			}
			else
			{
				log_error("phpBB worker[%d] exited", w->slot);
			}
			if (w->state != PHPBBD_WORKER_BUSY)
			{
				w->client = NULL;
				phpbbd_worker_clear(w, PHPBBD_WORKER_RESPAWN_SEC);
			}
			break;
		}
	}
}

static void phpbbd_client_read_request(PHPBBD_CLIENT *c, char *err_code, size_t err_code_len,
									   char *err_msg, size_t err_msg_len, int *p_error)
{
	char chunk[PHPBBD_IO_CHUNK_LEN];
	int got_request = 0;

	*p_error = 0;
	for (;;)
	{
		ssize_t n = read(c->fd, chunk, sizeof(chunk));
		char *nl;
		size_t old_len;

		if (n > 0)
		{
			old_len = c->in.len;
			if (phpbbd_sbuf_append(&c->in, chunk, (size_t)n) < 0)
			{
				snprintf(err_code, err_code_len, "%s", "oom");
				snprintf(err_msg, err_msg_len, "%s", "out of memory");
				*p_error = 1;
				return;
			}
			if (c->in.len > PHPBBD_REQUEST_MAX_LEN)
			{
				snprintf(err_code, err_code_len, "%s", "request_too_large");
				snprintf(err_msg, err_msg_len, "%s", "request exceeds maximum length");
				*p_error = 1;
				return;
			}
			if (!got_request)
			{
				nl = memchr(c->in.data + old_len, '\n', c->in.len - old_len);
				if (nl != NULL)
				{
					size_t line_len = (size_t)(nl - c->in.data) + 1;

					c->in.len = line_len;
					c->in.data[line_len] = '\0';
					got_request = 1;
				}
			}
			if (got_request)
			{
				if (c->in.len <= 1)
				{
					snprintf(err_code, err_code_len, "%s", "invalid_request");
					snprintf(err_msg, err_msg_len, "%s", "empty request line");
					*p_error = 1;
					return;
				}
				c->state = PHPBBD_CLIENT_WAITING;
				c->seq = ++phpbbd_next_seq;
				c->deadline = time(NULL) + BBS_BACKEND_WORKER_TIMEOUT_SEC;
				return;
			}
			continue;
		}
		if (n == 0)
		{
			c->close_now = 1;
			return;
		}
		if (errno == EINTR)
		{
			continue;
		}
		if (errno == EAGAIN || errno == EWOULDBLOCK)
		{
			return;
		}
		c->close_now = 1;
		return;
	}
}

static void phpbbd_client_check_disconnect(PHPBBD_CLIENT *c)
{
	char chunk[PHPBBD_IO_CHUNK_LEN];

	for (;;)
	{
		ssize_t n = read(c->fd, chunk, sizeof(chunk));
		if (n > 0)
		{
			continue;
		}
		if (n == 0)
		{
			c->close_now = 1;
			return;
		}
		if (errno == EINTR)
		{
			continue;
		}
		if (errno == EAGAIN || errno == EWOULDBLOCK)
		{
			return;
		}
		c->close_now = 1;
		return;
	}
}

static void phpbbd_client_flush_output(PHPBBD_CLIENT *c)
{
	if (c == NULL || c->close_now || c->out_off >= c->out.len)
	{
		return;
	}
	for (;;)
	{
		ssize_t n = send(c->fd, c->out.data + c->out_off, c->out.len - c->out_off, MSG_NOSIGNAL);
		if (n > 0)
		{
			c->out_off += (size_t)n;
			if (c->out_off >= c->out.len)
			{
				phpbbd_sbuf_clear(&c->out);
				c->out_off = 0;
				if (c->close_after_flush)
				{
					c->close_now = 1;
				}
				return;
			}
			continue;
		}
		if (n < 0 && errno == EINTR)
		{
			continue;
		}
		if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK))
		{
			return;
		}
		c->close_now = 1;
		return;
	}
}

static void phpbbd_listener_accept(int listener)
{
	for (;;)
	{
		PHPBBD_CLIENT *c;
		int fd = accept(listener, NULL, NULL);

		if (fd < 0)
		{
			if (errno == EINTR)
			{
				continue;
			}
			if (errno == EAGAIN || errno == EWOULDBLOCK)
			{
				return;
			}
			log_error("accept() error: %s", strerror(errno));
			return;
		}
		phpbbd_set_nonblock_cloexec(fd);
		c = phpbbd_client_new(fd);
		if (c == NULL)
		{
			log_error("Cannot allocate client for fd %d", fd);
			close(fd);
			continue;
		}
		c->next = phpbbd_clients;
		phpbbd_clients = c;
	}
}

static int phpbbd_poll_reserve(size_t need)
{
	struct pollfd *fds;
	struct _phpbbd_poll_item_t *items;

	if (need <= phpbbd_poll_cap)
	{
		return 0;
	}
	fds = realloc(phpbbd_poll_fds, need * sizeof(*fds));
	if (fds == NULL)
	{
		return -1;
	}
	phpbbd_poll_fds = fds;
	items = realloc(phpbbd_poll_items, need * sizeof(*items));
	if (items == NULL)
	{
		return -1;
	}
	phpbbd_poll_items = items;
	phpbbd_poll_cap = need;
	return 0;
}

static PHPBBD_CLIENT *phpbbd_find_waiting_client(void)
{
	PHPBBD_CLIENT *c;
	PHPBBD_CLIENT *best = NULL;

	for (c = phpbbd_clients; c != NULL; c = c->next)
	{
		if (c->close_now || c->state != PHPBBD_CLIENT_WAITING || c->worker != NULL)
		{
			continue;
		}
		if (best == NULL || c->seq < best->seq)
		{
			best = c;
		}
	}
	return best;
}

static void phpbbd_dispatch_clients(void)
{
	int i;

	for (i = 0; i < phpbbd_worker_count; i++)
	{
		PHPBBD_WORKER *w = &phpbbd_workers[i];
		PHPBBD_CLIENT *c;

		if (w->state != PHPBBD_WORKER_IDLE || w->pid <= 0)
		{
			continue;
		}
		c = phpbbd_find_waiting_client();
		if (c == NULL)
		{
			return;
		}
		w->state = PHPBBD_WORKER_BUSY;
		w->client = c;
		phpbbd_worker_reset_parser(w);
		w->out_eof = 0;
		w->err_line_len = 0;
		c->worker = w;
		c->state = PHPBBD_CLIENT_RESPONDING;
		c->close_after_flush = 0;
		c->deadline = time(NULL) + BBS_BACKEND_WORKER_TIMEOUT_SEC;
	}
}

static void phpbbd_cleanup_clients(void)
{
	PHPBBD_CLIENT **pp = &phpbbd_clients;

	while (*pp != NULL)
	{
		PHPBBD_CLIENT *c = *pp;

		if (!c->close_now)
		{
			pp = &c->next;
			continue;
		}
		*pp = c->next;
		phpbbd_client_close_now(c);
	}
}

static void phpbbd_handle_timeouts(void)
{
	time_t now = time(NULL);
	PHPBBD_CLIENT *c;

	for (c = phpbbd_clients; c != NULL; c = c->next)
	{
		if (c->close_now || now < c->deadline)
		{
			continue;
		}
		if (c->state == PHPBBD_CLIENT_READING)
		{
			c->close_now = 1;
			continue;
		}
		if (c->worker != NULL)
		{
			PHPBBD_WORKER *w = c->worker;

			c->worker = NULL;
			phpbbd_worker_drain_stderr(w);
			log_error("phpBB worker[%d] timed out; killing worker", w->slot);
			phpbbd_worker_clear(w, 0);
			(void)phpbbd_client_queue_error(c, "worker_timeout", "worker timed out");
			continue;
		}
		if (c->state == PHPBBD_CLIENT_WAITING)
		{
			(void)phpbbd_client_queue_error(c, "worker_timeout", "worker timed out");
			continue;
		}
		c->close_now = 1;
	}
}

static void phpbbd_respawn_workers(void)
{
	time_t now = time(NULL);
	int i;

	for (i = 0; i < phpbbd_worker_count; i++)
	{
		PHPBBD_WORKER *w = &phpbbd_workers[i];

		if (w->state == PHPBBD_WORKER_EMPTY && w->pid <= 0 && now >= w->next_spawn)
		{
			(void)phpbbd_worker_spawn(w);
		}
	}
}

static void phpbbd_run_loop(void)
{
	while (!SYS_server_exit)
	{
		size_t need;
		nfds_t nfds = 0;
		PHPBBD_CLIENT *c;
		PHPBBD_WORKER *w;
		int i;
		int pr;

		if (SYS_conf_reload)
		{
			SYS_conf_reload = 0;
			if (log_restart() == 0)
			{
				log_common("Reloaded log files");
			}
			else
			{
				log_error("log_restart() error");
			}
		}
		if (SYS_child_exit)
		{
			SYS_child_exit = 0;
			phpbbd_reap_children();
		}

		// Each worker can register stderr, stdin and stdout poll slots at once.
		need = 1 + (size_t)phpbbd_worker_count * 3;
		for (c = phpbbd_clients; c != NULL; c = c->next)
		{
			if (!c->close_now)
			{
				need++;
			}
		}
		if (phpbbd_poll_reserve(need) < 0)
		{
			log_error("realloc(pollfds) error");
			usleep(100000);
			continue;
		}

		phpbbd_poll_fds[nfds].fd = phpbbd_listener_fd;
		phpbbd_poll_fds[nfds].events = POLLIN;
		phpbbd_poll_fds[nfds].revents = 0;
		phpbbd_poll_items[nfds].kind = PHPBBD_POLL_LISTENER;
		phpbbd_poll_items[nfds].ptr = NULL;
		nfds++;

		for (c = phpbbd_clients; c != NULL; c = c->next)
		{
			short events = POLLIN;

			if (c->close_now)
			{
				continue;
			}
			if (phpbbd_client_out_pending(c) > 0)
			{
				events |= POLLOUT;
			}
			phpbbd_poll_fds[nfds].fd = c->fd;
			phpbbd_poll_fds[nfds].events = events;
			phpbbd_poll_fds[nfds].revents = 0;
			phpbbd_poll_items[nfds].kind = PHPBBD_POLL_CLIENT;
			phpbbd_poll_items[nfds].ptr = c;
			nfds++;
		}

		for (i = 0; i < phpbbd_worker_count; i++)
		{
			w = &phpbbd_workers[i];
			if (w->err_fd >= 0 && !w->err_eof)
			{
				phpbbd_poll_fds[nfds].fd = w->err_fd;
				phpbbd_poll_fds[nfds].events = POLLIN;
				phpbbd_poll_fds[nfds].revents = 0;
				phpbbd_poll_items[nfds].kind = PHPBBD_POLL_WORKER_ERR;
				phpbbd_poll_items[nfds].ptr = w;
				nfds++;
			}
			if (w->state == PHPBBD_WORKER_BUSY && w->client != NULL && !w->client->close_now)
			{
				if (w->in_fd >= 0 && w->req_written < w->client->in.len)
				{
					phpbbd_poll_fds[nfds].fd = w->in_fd;
					phpbbd_poll_fds[nfds].events = POLLOUT;
					phpbbd_poll_fds[nfds].revents = 0;
					phpbbd_poll_items[nfds].kind = PHPBBD_POLL_WORKER_IN;
					phpbbd_poll_items[nfds].ptr = w;
					nfds++;
				}
				if (w->out_fd >= 0 && !w->out_eof &&
					phpbbd_client_out_pending(w->client) < PHPBBD_OUTPUT_HIGH_WATER)
				{
					phpbbd_poll_fds[nfds].fd = w->out_fd;
					phpbbd_poll_fds[nfds].events = POLLIN;
					phpbbd_poll_fds[nfds].revents = 0;
					phpbbd_poll_items[nfds].kind = PHPBBD_POLL_WORKER_OUT;
					phpbbd_poll_items[nfds].ptr = w;
					nfds++;
				}
			}
		}

		pr = poll(phpbbd_poll_fds, nfds, PHPBBD_POLL_TIMEOUT_MS);
		if (pr < 0)
		{
			if (errno == EINTR)
			{
				continue;
			}
			log_error("poll() error: %s", strerror(errno));
			usleep(100000);
			continue;
		}
		if (pr > 0)
		{
			for (i = 0; i < (int)nfds; i++)
			{
				short revents = phpbbd_poll_fds[i].revents;

				if (revents == 0)
				{
					continue;
				}
				switch (phpbbd_poll_items[i].kind)
				{
				case PHPBBD_POLL_LISTENER:
					if (revents & POLLIN)
					{
						phpbbd_listener_accept(phpbbd_listener_fd);
					}
					break;
				case PHPBBD_POLL_CLIENT:
					c = phpbbd_poll_items[i].ptr;
					if (c->close_now)
					{
						break;
					}
					if (revents & (POLLIN | POLLHUP | POLLERR))
					{
						if (c->state == PHPBBD_CLIENT_READING)
						{
							char err_code[64];
							char err_msg[128];
							int parse_error = 0;

							phpbbd_client_read_request(c, err_code, sizeof(err_code), err_msg,
													   sizeof(err_msg), &parse_error);
							if (parse_error)
							{
								(void)phpbbd_client_queue_error(c, err_code, err_msg);
							}
						}
						else
						{
							phpbbd_client_check_disconnect(c);
						}
					}
					if (!c->close_now && (revents & POLLOUT))
					{
						phpbbd_client_flush_output(c);
					}
					if (revents & (POLLERR | POLLNVAL))
					{
						c->close_now = 1;
					}
					break;
				case PHPBBD_POLL_WORKER_IN:
					w = phpbbd_poll_items[i].ptr;
					phpbbd_process_worker_in(w);
					break;
				case PHPBBD_POLL_WORKER_OUT:
					w = phpbbd_poll_items[i].ptr;
					phpbbd_process_worker_out(w);
					break;
				case PHPBBD_POLL_WORKER_ERR:
					w = phpbbd_poll_items[i].ptr;
					phpbbd_process_worker_err(w);
					break;
				default:
					break;
				}
			}
		}

		if (SYS_child_exit)
		{
			SYS_child_exit = 0;
			phpbbd_reap_children();
		}
		phpbbd_handle_timeouts();
		phpbbd_dispatch_clients();
		phpbbd_respawn_workers();
		phpbbd_cleanup_clients();
	}
}

static int phpbbd_open_socket(const char *path)
{
	struct sockaddr_un addr;
	struct stat st;
	size_t path_len;
	int fd;
	int probe;

	if (path == NULL || path[0] == '\0')
	{
		log_error("phpbb_daemon is not configured");
		return -1;
	}
	path_len = strlen(path);
	if (path_len >= sizeof(addr.sun_path))
	{
		log_error("phpbb_daemon path is too long: %s", path);
		return -1;
	}
	if (lstat(path, &st) == 0)
	{
		if (!S_ISSOCK(st.st_mode))
		{
			log_error("%s exists and is not a socket", path);
			return -1;
		}
		probe = socket(AF_UNIX, SOCK_STREAM, 0);
		if (probe < 0)
		{
			log_error("socket() error: %s", strerror(errno));
			return -1;
		}
		memset(&addr, 0, sizeof(addr));
		addr.sun_family = AF_UNIX;
		memcpy(addr.sun_path, path, path_len + 1);
		if (connect(probe, (const struct sockaddr *)&addr, sizeof(addr)) == 0)
		{
			close(probe);
			log_error("%s is already in use by another phpbbd", path);
			return -1;
		}
		close(probe);
		if (errno != ECONNREFUSED && errno != ENOENT)
		{
			log_error("Cannot probe existing socket %s: %s", path, strerror(errno));
			return -1;
		}
		if (unlink(path) < 0)
		{
			log_error("unlink(%s) error: %s", path, strerror(errno));
			return -1;
		}
	}
	else if (errno != ENOENT)
	{
		log_error("lstat(%s) error: %s", path, strerror(errno));
		return -1;
	}

	fd = socket(AF_UNIX, SOCK_STREAM, 0);
	if (fd < 0)
	{
		log_error("socket() error: %s", strerror(errno));
		return -1;
	}
	phpbbd_set_nonblock_cloexec(fd);
	memset(&addr, 0, sizeof(addr));
	addr.sun_family = AF_UNIX;
	memcpy(addr.sun_path, path, path_len + 1);
	if (bind(fd, (const struct sockaddr *)&addr, sizeof(addr)) < 0)
	{
		log_error("bind(%s) error: %s", path, strerror(errno));
		close(fd);
		return -1;
	}
	if (chmod(path, 0660) < 0)
	{
		log_error("chmod(%s) error: %s", path, strerror(errno));
		close(fd);
		(void)unlink(path);
		return -1;
	}
	if (listen(fd, PHPBBD_LISTEN_BACKLOG) < 0)
	{
		log_error("listen(%s) error: %s", path, strerror(errno));
		close(fd);
		(void)unlink(path);
		return -1;
	}
	phpbbd_socket_bound = 1;
	return fd;
}

static void phpbbd_shutdown_workers(void)
{
	int i;
	int round;

	for (i = 0; i < phpbbd_worker_count; i++)
	{
		PHPBBD_WORKER *w = &phpbbd_workers[i];

		if (w->in_fd >= 0)
		{
			close(w->in_fd);
			w->in_fd = -1;
		}
	}
	for (round = 0; round < PHPBBD_SHUTDOWN_WAIT_MS / 10; round++)
	{
		int alive = 0;

		for (i = 0; i < phpbbd_worker_count; i++)
		{
			PHPBBD_WORKER *w = &phpbbd_workers[i];

			if (w->pid > 0)
			{
				pid_t r = waitpid(w->pid, NULL, WNOHANG);

				if (r == w->pid || (r < 0 && errno == ECHILD))
				{
					w->pid = 0;
				}
				else
				{
					alive = 1;
				}
			}
		}
		if (!alive)
		{
			break;
		}
		usleep(10000);
	}
	for (i = 0; i < phpbbd_worker_count; i++)
	{
		PHPBBD_WORKER *w = &phpbbd_workers[i];

		phpbbd_worker_close_fds(w);
		if (w->pid > 0)
		{
			(void)kill(w->pid, SIGKILL);
			while (waitpid(w->pid, NULL, 0) < 0 && errno == EINTR)
			{
			}
			w->pid = 0;
		}
	}
}

struct arg_option_t
{
	const char *short_arg;
	const char *long_arg;
	const char *description;
	int takes_value;
	void (*handler)(const char *value);
};

static int daemon_service = 1;
static int std_log_redir = 0;
static int error_log_redir = 0;

static void arg_error(void);

static void arg_foreground(const char *value)
{
	(void)value;

	daemon_service = 0;
}

static void arg_usage(void)
{
	fprintf(stderr, "Usage: phpbbd [-fhv] [--display-log] [--display-error-log] [--config-dir DIR] [--data-dir DIR] [--log-dir DIR]\n\n");
	fprintf(stderr, "  -f      --foreground            Run in foreground\n");
	fprintf(stderr, "  -h      --help                  Display help message\n");
	fprintf(stderr, "  -v      --version               Display version information\n");
	fprintf(stderr, "          --display-log           Display standard log information\n");
	fprintf(stderr, "          --display-error-log     Display error log information\n");
	fprintf(stderr, "          --config-dir DIR        Configuration directory [conf]\n");
	fprintf(stderr, "          --data-dir DIR          Data directory [var]\n");
	fprintf(stderr, "          --log-dir DIR           Log directory [log]\n");
	fprintf(stderr, "\n    If meet any bug, please report to <leaflet@leafok.com>\n\n");
}

static void arg_help(const char *value)
{
	(void)value;

	arg_usage();
	exit(0);
}

static void arg_version(const char *value)
{
	(void)value;

	fprintf(stderr, "phpbbd %s\n", APP_INFO);
	fprintf(stderr, "%s\n", COPYRIGHT_INFO);
	exit(0);
}

static void arg_display_log(const char *value)
{
	(void)value;

	std_log_redir = 1;
}

static void arg_display_error_log(const char *value)
{
	(void)value;

	error_log_redir = 1;
}

static void arg_dir_set(char *dst, const char *value)
{
	if (value == NULL || value[0] == '\0' || strlen(value) >= FILE_PATH_LEN)
	{
		arg_error();
	}

	snprintf(dst, FILE_PATH_LEN, "%s", value);
}

static void arg_config_dir(const char *value)
{
	arg_dir_set(BBS_config_dir, value);
}

static void arg_data_dir(const char *value)
{
	arg_dir_set(BBS_data_dir, value);
}

static void arg_log_dir(const char *value)
{
	arg_dir_set(BBS_log_dir, value);
}

static void arg_error(void)
{
	fprintf(stderr, "Invalid arguments\n");
	arg_usage();
	exit(1);
}

static int phpbbd_parse_args(int argc, char *argv[])
{
	int i;
	int j;

	struct arg_option_t arg_options[8] = {
		{"-f", "--foreground", "Run in foreground", 0, arg_foreground},
		{"-h", "--help", "Display help message", 0, arg_help},
		{"-v", "--version", "Display version information", 0, arg_version},
		{NULL, "--display-log", "Display standard log information", 0, arg_display_log},
		{NULL, "--display-error-log", "Display error log information", 0, arg_display_error_log},
		{NULL, "--config-dir", "Configuration directory [conf]", 1, arg_config_dir},
		{NULL, "--data-dir", "Data directory [var]", 1, arg_data_dir},
		{NULL, "--log-dir", "Log directory [log]", 1, arg_log_dir}};
	int arg_options_count = (int)(sizeof(arg_options) / sizeof(arg_options[0]));

	for (i = 1; i < argc; i++)
	{
		for (j = 0; j < arg_options_count; j++)
		{
			if ((arg_options[j].short_arg != NULL && strcmp(argv[i], arg_options[j].short_arg) == 0) ||
				(arg_options[j].long_arg != NULL && strcmp(argv[i], arg_options[j].long_arg) == 0))
			{
				// A value-taking option consumes the next argument as its directory
				arg_options[j].handler(arg_options[j].takes_value ? argv[++i] : NULL);
				break;
			}
		}
		if (j == arg_options_count)
		{
			arg_error();
			return -1;
		}
	}
	return 0;
}

static int phpbbd_preflight(void)
{
	char path[BBS_backend_path_max_len + 16];

	if (BBS_phpbb_daemon[0] == '\0')
	{
		log_error("phpbb_daemon is not configured");
		return -1;
	}
	if (BBS_phpbb_worker[0] == '\0')
	{
		log_error("phpbb_worker is not configured");
		return -1;
	}
	if (BBS_phpbb_root[0] == '\0')
	{
		log_error("phpbb_root is not configured");
		return -1;
	}
	if (BBS_phpbb_worker_count < BBS_phpbb_worker_count_min ||
		BBS_phpbb_worker_count > BBS_phpbb_worker_count_max)
	{
		log_error("phpbb_worker_count must be between %d and %d", BBS_phpbb_worker_count_min,
				  BBS_phpbb_worker_count_max);
		return -1;
	}
	if (access(BBS_phpbb_worker, R_OK) != 0)
	{
		log_error("Cannot read phpbb_worker %s: %s", BBS_phpbb_worker, strerror(errno));
		return -1;
	}
	snprintf(path, sizeof(path), "%s/config.php", BBS_phpbb_root);
	if (access(path, R_OK) != 0)
	{
		log_error("Cannot read %s: %s", path, strerror(errno));
		return -1;
	}
	return 0;
}

int main(int argc, char *argv[])
{
	char file_path_temp[FILE_PATH_LEN];
	struct sigaction act = {0};
	const char *php_cli;
	int i;

	if (phpbbd_parse_args(argc, argv) < 0)
	{
		return 1;
	}
	if (daemon_service)
	{
		init_daemon();
	}

	strncpy(file_path_temp, argv[0], sizeof(file_path_temp) - 1);
	file_path_temp[sizeof(file_path_temp) - 1] = '\0';
	if (chdir(dirname(file_path_temp)) < 0)
	{
		fprintf(stderr, "chdir(%s) error: %d\n", dirname(file_path_temp), errno);
		return 1;
	}
	if (chdir("..") < 0)
	{
		fprintf(stderr, "chdir(..) error: %d\n", errno);
		return 1;
	}
	if (access("conf/bbsd.conf", R_OK) != 0 &&
		access("conf/bbsd.conf.default", R_OK) != 0)
	{
		if (chdir("..") < 0)
		{
			fprintf(stderr, "chdir(..) error: %d\n", errno);
			return 1;
		}
	}

	// Rebase the conf/, var/, data/ and log/ paths after the chdir to the install root and before
	// anything opens one; like bbsd, paths_init() failures only reach stderr before log_begin()
	if (paths_init() < 0)
	{
		return -2;
	}

	if (setlocale(LC_ALL, "en_US.UTF-8") == NULL)
	{
		fprintf(stderr, "setlocale(LC_ALL, en_US.UTF-8) error\n");
		return 1;
	}

	fprintf(stderr, "phpbbd %s\n", APP_INFO);

	if (log_begin(LOG_FILE_PHPBBD_INFO, LOG_FILE_PHPBBD_ERROR) < 0)
	{
		return 1;
	}
	if ((!daemon_service) && std_log_redir)
	{
		log_common_redir(STDERR_FILENO);
	}
	if ((!daemon_service) && error_log_redir)
	{
		log_error_redir(STDERR_FILENO);
	}

	log_common("Starting phpbbd (%s)", APP_INFO);

	if (load_conf(CONF_BBSD) < 0)
	{
		log_error("load_conf(%s) error", CONF_BBSD);
		log_end();
		return 1;
	}
	if (phpbbd_preflight() < 0)
	{
		log_end();
		return 1;
	}

	php_cli = getenv("LBBS_PHP_CLI");
	phpbbd_php_cli = (php_cli != NULL && php_cli[0] != '\0') ? php_cli : "php";

	act.sa_handler = sig_term_handler;
	sigemptyset(&act.sa_mask);
	act.sa_flags = 0;
	sigaction(SIGTERM, &act, NULL);
	sigaction(SIGINT, &act, NULL);
	act.sa_handler = sig_hup_handler;
	sigaction(SIGHUP, &act, NULL);
	act.sa_handler = sig_chld_handler;
	sigaction(SIGCHLD, &act, NULL);
	act.sa_handler = SIG_IGN;
	sigaction(SIGPIPE, &act, NULL);

	phpbbd_listener_fd = phpbbd_open_socket(BBS_phpbb_daemon);
	if (phpbbd_listener_fd < 0)
	{
		log_end();
		return 1;
	}

	phpbbd_worker_count = BBS_phpbb_worker_count;
	phpbbd_workers = calloc((size_t)phpbbd_worker_count, sizeof(*phpbbd_workers));
	if (phpbbd_workers == NULL)
	{
		log_error("Cannot allocate worker pool");
		close(phpbbd_listener_fd);
		phpbbd_listener_fd = -1;
		(void)unlink(BBS_phpbb_daemon);
		log_end();
		return 1;
	}
	for (i = 0; i < phpbbd_worker_count; i++)
	{
		phpbbd_workers[i].slot = i;
		phpbbd_workers[i].pid = 0;
		phpbbd_workers[i].in_fd = -1;
		phpbbd_workers[i].out_fd = -1;
		phpbbd_workers[i].err_fd = -1;
		phpbbd_workers[i].state = PHPBBD_WORKER_EMPTY;
		(void)phpbbd_worker_spawn(&phpbbd_workers[i]);
	}

	log_common("phpbbd ready: socket=%s workers=%d worker=%s root=%s", BBS_phpbb_daemon,
			   phpbbd_worker_count, BBS_phpbb_worker, BBS_phpbb_root);

	phpbbd_run_loop();

	log_common("Shutting down: closing clients and workers");
	{
		PHPBBD_CLIENT *c;

		for (c = phpbbd_clients; c != NULL; c = c->next)
		{
			c->close_now = 1;
		}
	}
	phpbbd_cleanup_clients();
	phpbbd_shutdown_workers();
	if (phpbbd_listener_fd >= 0)
	{
		close(phpbbd_listener_fd);
		phpbbd_listener_fd = -1;
	}
	if (phpbbd_socket_bound)
	{
		(void)unlink(BBS_phpbb_daemon);
		phpbbd_socket_bound = 0;
	}
	free(phpbbd_workers);
	phpbbd_workers = NULL;
	free(phpbbd_poll_fds);
	phpbbd_poll_fds = NULL;
	free(phpbbd_poll_items);
	phpbbd_poll_items = NULL;
	phpbbd_poll_cap = 0;

	log_common("phpbbd stopped");
	log_end();
	return 0;
}
