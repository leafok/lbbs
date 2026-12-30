/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * backend_phpbb_client
 *   - phpBB connector client for LBBS (POC)
 *
 * Each backend instance keeps one phpBB CLI worker process alive and exchanges
 * newline-delimited JSON requests and flat JSON response lines with it. The
 * record structs' string fields point into buffers owned by the call and are
 * valid only during the callback.
 *
 * Copyright (C) 2004-2005, 2025-2026  Ling YE <leaflet@leafok.com>
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "backend_phpbb_client.h"
#include "common.h"
#include "log.h"
#include "user_priv.h"
#include "login.h"
#include "io.h"
#include "screen.h"
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#ifdef __linux__
#include <sys/prctl.h>
#endif

struct bbs_backend_phpbb
{
	char *worker_path;
	char *phpbb_root;
	char *daemon_socket;
	char *php_cli;
	pid_t pid;
	int in_fd;
	int out_fd;
	int err_fd;
	char board_url[BBS_BACKEND_URL_MAX_LEN];
	int board_url_loaded;
};

static BBS_BACKEND_PHPBB *phpbb_shared_backend = NULL;
static int phpbb_shared_atexit_registered = 0;

typedef struct _sbuf_t
{
	char *data;
	size_t len;
	size_t cap;
} SBUF;

typedef int (*worker_line_cb)(void *ctx, const char *line);

typedef struct _worker_ctx_t
{
	worker_line_cb cb;
	void *ctx;
} WORKER_CTX;

static int sbuf_reserve(SBUF *sb, size_t extra)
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

static int sbuf_append(SBUF *sb, const char *s, size_t n)
{
	if (sbuf_reserve(sb, n) < 0)
	{
		return -1;
	}
	memcpy(sb->data + sb->len, s, n);
	sb->len += n;
	sb->data[sb->len] = '\0';
	return 0;
}

static int sbuf_append_str(SBUF *sb, const char *s)
{
	return sbuf_append(sb, s, strlen(s));
}

static int sbuf_append_json_string(SBUF *sb, const char *s)
{
	static const char hex[] = "0123456789abcdef";
	const unsigned char *p = (const unsigned char *)s;

	if (sbuf_append(sb, "\"", 1) < 0)
	{
		return -1;
	}

	for (; *p != '\0'; p++)
	{
		switch (*p)
		{
		case '"':
			if (sbuf_append(sb, "\\\"", 2) < 0)
				return -1;
			break;
		case '\\':
			if (sbuf_append(sb, "\\\\", 2) < 0)
				return -1;
			break;
		case '\b':
			if (sbuf_append(sb, "\\b", 2) < 0)
				return -1;
			break;
		case '\f':
			if (sbuf_append(sb, "\\f", 2) < 0)
				return -1;
			break;
		case '\n':
			if (sbuf_append(sb, "\\n", 2) < 0)
				return -1;
			break;
		case '\r':
			if (sbuf_append(sb, "\\r", 2) < 0)
				return -1;
			break;
		case '\t':
			if (sbuf_append(sb, "\\t", 2) < 0)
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
				if (sbuf_append(sb, esc, 6) < 0)
					return -1;
			}
			else if (sbuf_append(sb, (const char *)p, 1) < 0)
			{
				return -1;
			}
			break;
		}
	}

	return sbuf_append(sb, "\"", 1);
}

static int parse_hex4(const char *s, unsigned int *value)
{
	unsigned int v = 0;
	int i;

	for (i = 0; i < 4; i++)
	{
		char c = s[i];
		v <<= 4;
		if (c >= '0' && c <= '9')
		{
			v |= (unsigned int)(c - '0');
		}
		else if (c >= 'a' && c <= 'f')
		{
			v |= (unsigned int)(c - 'a' + 10);
		}
		else if (c >= 'A' && c <= 'F')
		{
			v |= (unsigned int)(c - 'A' + 10);
		}
		else
		{
			return -1;
		}
	}
	*value = v;
	return 0;
}

static int utf8_put(unsigned int cp, char *out, size_t out_size)
{
	if (cp <= 0x7f)
	{
		if (out_size < 2)
			return -1;
		out[0] = (char)cp;
		out[1] = '\0';
		return 1;
	}
	if (cp <= 0x7ff)
	{
		if (out_size < 3)
			return -1;
		out[0] = (char)(0xc0 | (cp >> 6));
		out[1] = (char)(0x80 | (cp & 0x3f));
		out[2] = '\0';
		return 2;
	}
	if (cp <= 0xffff)
	{
		if (out_size < 4)
			return -1;
		out[0] = (char)(0xe0 | (cp >> 12));
		out[1] = (char)(0x80 | ((cp >> 6) & 0x3f));
		out[2] = (char)(0x80 | (cp & 0x3f));
		out[3] = '\0';
		return 3;
	}
	if (cp <= 0x10ffff)
	{
		if (out_size < 5)
			return -1;
		out[0] = (char)(0xf0 | (cp >> 18));
		out[1] = (char)(0x80 | ((cp >> 12) & 0x3f));
		out[2] = (char)(0x80 | ((cp >> 6) & 0x3f));
		out[3] = (char)(0x80 | (cp & 0x3f));
		out[4] = '\0';
		return 4;
	}
	return -1;
}

// Extract a flat JSON value for key into out, unescaping JSON strings.
// Works on the worker's flat JSON line format; returns 1 when found.
static int json_get(const char *line, const char *key, char *out, size_t out_size)
{
	char pattern[96];
	const char *p;
	const char *q;
	size_t n = 0;
	size_t klen = strlen(key);

	if (out == NULL || out_size == 0)
	{
		return 0;
	}
	out[0] = '\0';

	if (klen + 3 > sizeof(pattern))
	{
		return 0;
	}
	pattern[0] = '"';
	memcpy(pattern + 1, key, klen);
	pattern[klen + 1] = '"';
	pattern[klen + 2] = '\0';

	p = strstr(line, pattern);
	if (p == NULL)
	{
		return 0;
	}
	p += klen + 2;
	while (*p == ' ' || *p == '\t')
	{
		p++;
	}
	if (*p != ':')
	{
		return 0;
	}
	p++;
	while (*p == ' ' || *p == '\t')
	{
		p++;
	}

	if (*p == '"')
	{
		p++;
		while (*p != '\0' && *p != '"')
		{
			if (*p == '\\')
			{
				p++;
				switch (*p)
				{
				case '"':
					if (n + 1 < out_size)
						out[n++] = '"';
					p++;
					break;
				case '\\':
					if (n + 1 < out_size)
						out[n++] = '\\';
					p++;
					break;
				case '/':
					if (n + 1 < out_size)
						out[n++] = '/';
					p++;
					break;
				case 'b':
					if (n + 1 < out_size)
						out[n++] = '\b';
					p++;
					break;
				case 'f':
					if (n + 1 < out_size)
						out[n++] = '\f';
					p++;
					break;
				case 'n':
					if (n + 1 < out_size)
						out[n++] = '\n';
					p++;
					break;
				case 'r':
					if (n + 1 < out_size)
						out[n++] = '\r';
					p++;
					break;
				case 't':
					if (n + 1 < out_size)
						out[n++] = '\t';
					p++;
					break;
				case 'u':
				{
					unsigned int cp = 0;
					char tmp[5];
					int written;
					if (parse_hex4(p + 1, &cp) == 0)
					{
						written = utf8_put(cp, tmp, sizeof(tmp));
						if (written > 0 && n + (size_t)written < out_size)
						{
							memcpy(out + n, tmp, (size_t)written);
							n += (size_t)written;
						}
						p += 5;
					}
					else
					{
						p++;
					}
					break;
				}
				default:
					p++;
					break;
				}
			}
			else
			{
				if (n + 1 < out_size)
				{
					out[n++] = *p;
				}
				p++;
			}
		}
		out[n] = '\0';
		return 1;
	}
	else
	{
		q = p;
		while (*q != '\0' && *q != ',' && *q != '}' && *q != ' ' && *q != '\t' && *q != '\r' && *q != '\n')
		{
			q++;
		}
		n = (size_t)(q - p);
		if (n >= out_size)
		{
			n = out_size - 1;
		}
		memcpy(out, p, n);
		out[n] = '\0';
		return 1;
	}
}

static int json_get_int64(const char *line, const char *key, int64_t *out)
{
	char buf[64];
	char *end = NULL;
	long long v;

	if (!json_get(line, key, buf, sizeof(buf)))
	{
		return 0;
	}
	errno = 0;
	v = strtoll(buf, &end, 10);
	if (errno != 0 || end == buf)
	{
		return 0;
	}
	*out = (int64_t)v;
	return 1;
}

static int json_get_int(const char *line, const char *key, int *out)
{
	int64_t v;

	if (!json_get_int64(line, key, &v))
	{
		return 0;
	}
	*out = (int)v;
	return 1;
}

static char *json_get_alloc(const char *line, const char *key)
{
	char pattern[96];
	const char *p;
	size_t line_len;
	char *buf;
	size_t klen = strlen(key);

	if (klen + 3 > sizeof(pattern))
	{
		return NULL;
	}
	pattern[0] = '"';
	memcpy(pattern + 1, key, klen);
	pattern[klen + 1] = '"';
	pattern[klen + 2] = '\0';

	p = strstr(line, pattern);
	if (p == NULL)
	{
		return NULL;
	}

	line_len = strlen(line);
	buf = malloc(line_len + 1);
	if (buf == NULL)
	{
		return NULL;
	}
	if (!json_get(line, key, buf, line_len + 1))
	{
		free(buf);
		return NULL;
	}
	return buf;
}

static void set_err(char *err, size_t err_len, const char *code, const char *msg)
{
	if (err == NULL || err_len == 0)
	{
		return;
	}
	if (code != NULL && code[0] != '\0' && msg != NULL && msg[0] != '\0')
	{
		snprintf(err, err_len, "%s: %s", code, msg);
	}
	else if (code != NULL && code[0] != '\0')
	{
		snprintf(err, err_len, "%s", code);
	}
	else if (msg != NULL)
	{
		snprintf(err, err_len, "%s", msg);
	}
	else
	{
		err[0] = '\0';
	}
}

static int parse_end_line(const char *line, char *err, size_t err_len, int *is_ok)
{
	char ok[16];
	char code[64];
	char msg[512];

	if (json_get(line, "ok", ok, sizeof(ok)))
	{
		*is_ok = (strcmp(ok, "true") == 0);
	}
	else
	{
		*is_ok = 0;
	}
	if (!*is_ok)
	{
		code[0] = '\0';
		msg[0] = '\0';
		(void)json_get(line, "error", code, sizeof(code));
		(void)json_get(line, "error_message", msg, sizeof(msg));
		set_err(err, err_len, code, msg);
	}
	return 0;
}

static void worker_close_fds(BBS_BACKEND_PHPBB *backend)
{
	if (backend->in_fd >= 0)
	{
		close(backend->in_fd);
		backend->in_fd = -1;
	}
	if (backend->out_fd >= 0)
	{
		close(backend->out_fd);
		backend->out_fd = -1;
	}
	if (backend->err_fd >= 0)
	{
		close(backend->err_fd);
		backend->err_fd = -1;
	}
}

static void worker_stop(BBS_BACKEND_PHPBB *backend, int graceful)
{
	pid_t w;
	int status = 0;
	int i;

	worker_close_fds(backend);
	if (backend->pid <= 0)
	{
		backend->pid = -1;
		return;
	}

	if (graceful)
	{
		// Closing stdin is the normal shutdown signal; give PHP time to leave
		// its request loop and close its DB connection.
		for (i = 0; i < 200; i++)
		{
			w = waitpid(backend->pid, &status, WNOHANG);
			if (w == backend->pid || (w < 0 && errno == ECHILD))
			{
				backend->pid = -1;
				return;
			}
			if (w < 0 && errno != EINTR)
			{
				break;
			}
			usleep(10000);
		}
	}

	(void)kill(backend->pid, SIGKILL);
	do
	{
		w = waitpid(backend->pid, &status, 0);
	} while (w < 0 && errno == EINTR);
	backend->pid = -1;
}

static int worker_start(BBS_BACKEND_PHPBB *backend, char *err, size_t err_len)
{
	int in_pipe[2] = {-1, -1};
	int out_pipe[2] = {-1, -1};
	int err_pipe[2] = {-1, -1};
	const char *php_cli;
	const char *worker_path;
	const char *root;
	pid_t pid;
	int flags;

	php_cli = (backend->php_cli != NULL && backend->php_cli[0] != '\0') ? backend->php_cli : "php";
	worker_path = backend->worker_path;
	root = backend->phpbb_root;

	if (pipe(in_pipe) != 0 || pipe(out_pipe) != 0 || pipe(err_pipe) != 0)
	{
		set_err(err, err_len, "pipe_failed", strerror(errno));
		goto cleanup;
	}

	pid = fork();
	if (pid < 0)
	{
		set_err(err, err_len, "fork_failed", strerror(errno));
		goto cleanup;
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
		close(in_pipe[0]);
		close(out_pipe[1]);
		close(err_pipe[1]);
#ifdef __linux__
		(void)prctl(PR_SET_PDEATHSIG, SIGTERM);
#endif
		if (root != NULL && root[0] != '\0')
		{
			setenv("LBBS_PHPBB_ROOT", root, 1);
		}
		execlp(php_cli, php_cli, worker_path, (char *)NULL);
		_exit(127);
	}

	close(in_pipe[0]);
	close(out_pipe[1]);
	close(err_pipe[1]);
	in_pipe[0] = -1;
	out_pipe[1] = -1;
	err_pipe[1] = -1;

	backend->pid = pid;
	backend->in_fd = in_pipe[1];
	backend->out_fd = out_pipe[0];
	backend->err_fd = err_pipe[0];
	in_pipe[1] = -1;
	out_pipe[0] = -1;
	err_pipe[0] = -1;

	flags = fcntl(backend->in_fd, F_GETFL, 0);
	if (flags >= 0)
	{
		(void)fcntl(backend->in_fd, F_SETFL, flags | O_NONBLOCK);
	}
	(void)fcntl(backend->in_fd, F_SETFD, FD_CLOEXEC);
	(void)fcntl(backend->out_fd, F_SETFD, FD_CLOEXEC);
	(void)fcntl(backend->err_fd, F_SETFD, FD_CLOEXEC);
	return 0;

cleanup:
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
	return -1;
}

static int worker_check_alive(BBS_BACKEND_PHPBB *backend)
{
	pid_t w;
	int status = 0;

	if (backend->pid <= 0)
	{
		return -1;
	}
	do
	{
		w = waitpid(backend->pid, &status, WNOHANG);
	} while (w < 0 && errno == EINTR);
	if (w == 0)
	{
		return 0;
	}
	if (w == backend->pid || (w < 0 && errno == ECHILD))
	{
		worker_close_fds(backend);
		backend->pid = -1;
		return -1;
	}
	return 0;
}

static ssize_t worker_write_fd(int fd, const char *buf, size_t len)
{
	sigset_t set;
	sigset_t old_set;
	sigset_t pending;
	ssize_t n;
	int saved_errno;
	int masked;
	int sig;

	sigemptyset(&set);
	sigaddset(&set, SIGPIPE);
	masked = (sigprocmask(SIG_BLOCK, &set, &old_set) == 0);
	do
	{
		n = write(fd, buf, len);
	} while (n < 0 && errno == EINTR);
	saved_errno = (n < 0) ? errno : 0;
	if (masked)
	{
		if (n < 0 && saved_errno == EPIPE &&
			sigpending(&pending) == 0 && sigismember(&pending, SIGPIPE))
		{
			(void)sigwait(&set, &sig);
		}
		(void)sigprocmask(SIG_SETMASK, &old_set, NULL);
	}
	if (n < 0)
	{
		errno = saved_errno;
	}
	return n;
}

static int write_all_fd(int fd, const char *peer, const char *buf, size_t len,
						time_t deadline, size_t *p_written, int *p_timed_out,
						char *err, size_t err_len)
{
	size_t written = 0;
	char msg[256];

	*p_timed_out = 0;
	while (written < len)
	{
		ssize_t n = worker_write_fd(fd, buf + written, len - written);
		if (n > 0)
		{
			written += (size_t)n;
			continue;
		}
		if (n == 0)
		{
			snprintf(msg, sizeof(msg), "short write to %s", peer);
			set_err(err, err_len, "write_failed", msg);
			break;
		}
		if (errno == EAGAIN || errno == EWOULDBLOCK)
		{
			struct pollfd pfd;
			int pr;

			if (time(NULL) >= deadline)
			{
				*p_timed_out = 1;
				snprintf(msg, sizeof(msg), "%s timed out", peer);
				set_err(err, err_len, "worker_timeout", msg);
				break;
			}
			pfd.fd = fd;
			pfd.events = POLLOUT;
			pfd.revents = 0;
			pr = poll(&pfd, 1, 1000);
			if (pr < 0)
			{
				if (errno == EINTR)
				{
					continue;
				}
				set_err(err, err_len, "poll_failed", strerror(errno));
				break;
			}
			if (pr > 0 && (pfd.revents & (POLLERR | POLLHUP | POLLNVAL)))
			{
				snprintf(msg, sizeof(msg), "%s pipe closed", peer);
				set_err(err, err_len, "write_failed", msg);
				break;
			}
			continue;
		}
		set_err(err, err_len, "write_failed", strerror(errno));
		break;
	}
	*p_written = written;
	return (written == len) ? 0 : -1;
}

static int daemon_connect(const char *path, time_t deadline, char *err, size_t err_len)
{
	struct sockaddr_un addr;
	struct pollfd pfd;
	size_t path_len;
	int fd;
	int flags;
	int pr;
	int so_error = 0;
	socklen_t so_error_len = sizeof(so_error);

	if (path == NULL || path[0] == '\0')
	{
		set_err(err, err_len, "invalid_arg", "empty daemon socket path");
		return -1;
	}
	path_len = strlen(path);
	if (path_len >= sizeof(addr.sun_path))
	{
		set_err(err, err_len, "invalid_arg", "daemon socket path too long");
		return -1;
	}

	fd = socket(AF_UNIX, SOCK_STREAM, 0);
	if (fd < 0)
	{
		set_err(err, err_len, "connect_failed", strerror(errno));
		return -1;
	}
	(void)fcntl(fd, F_SETFD, FD_CLOEXEC);
	flags = fcntl(fd, F_GETFL, 0);
	if (flags >= 0)
	{
		(void)fcntl(fd, F_SETFL, flags | O_NONBLOCK);
	}
	memset(&addr, 0, sizeof(addr));
	addr.sun_family = AF_UNIX;
	memcpy(addr.sun_path, path, path_len + 1);

	if (connect(fd, (const struct sockaddr *)&addr, sizeof(addr)) == 0)
	{
		return fd;
	}
	if (errno != EINPROGRESS)
	{
		set_err(err, err_len, "connect_failed", strerror(errno));
		close(fd);
		return -1;
	}

	for (;;)
	{
		if (time(NULL) >= deadline)
		{
			set_err(err, err_len, "worker_timeout", "daemon connect timed out");
			close(fd);
			return -1;
		}
		pfd.fd = fd;
		pfd.events = POLLOUT;
		pfd.revents = 0;
		pr = poll(&pfd, 1, 1000);
		if (pr < 0)
		{
			if (errno == EINTR)
			{
				continue;
			}
			set_err(err, err_len, "poll_failed", strerror(errno));
			close(fd);
			return -1;
		}
		if (pr == 0)
		{
			continue;
		}
		if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &so_error, &so_error_len) < 0)
		{
			set_err(err, err_len, "connect_failed", strerror(errno));
			close(fd);
			return -1;
		}
		if (so_error != 0)
		{
			set_err(err, err_len, "connect_failed", strerror(so_error));
			close(fd);
			return -1;
		}
		return fd;
	}
}

static int run_worker_direct(BBS_BACKEND_PHPBB *backend, const char *request,
							 worker_line_cb line_cb, void *ctx,
							 char *end_line, size_t end_line_len,
							 char *err, size_t err_len)
{
	SBUF line = {0};
	SBUF errbuf = {0};
	size_t req_len;
	char *req_line = NULL;
	int out_open;
	int err_open;
	int got_end = 0;
	int timed_out = 0;
	int callback_aborted = 0;
	int ret = -1;
	int retries = 0;
	time_t deadline;
	char chunk[4096];

	if (backend == NULL || request == NULL || end_line == NULL || end_line_len == 0)
	{
		set_err(err, err_len, "invalid_arg", "NULL argument");
		return -1;
	}
	end_line[0] = '\0';
	if (err != NULL && err_len > 0)
	{
		err[0] = '\0';
	}

	req_len = strlen(request);
	req_line = malloc(req_len + 1);
	if (req_line == NULL)
	{
		set_err(err, err_len, "oom", "out of memory");
		return -1;
	}
	memcpy(req_line, request, req_len);
	req_line[req_len] = '\n';
	req_len++;

retry:
	if (backend->pid > 0 && worker_check_alive(backend) != 0)
	{
		worker_stop(backend, 0);
	}
	if (backend->pid <= 0)
	{
		if (worker_start(backend, err, err_len) != 0)
		{
			goto cleanup;
		}
	}

	deadline = time(NULL) + BBS_BACKEND_WORKER_TIMEOUT_SEC;
	if (err != NULL && err_len > 0)
	{
		err[0] = '\0';
	}
	{
		size_t written = 0;
		int write_timed_out = 0;
		if (write_all_fd(backend->in_fd, "worker", req_line, req_len, deadline, &written,
						 &write_timed_out, err, err_len) != 0)
		{
			int can_retry = (written == 0 && !write_timed_out && retries == 0);
			worker_stop(backend, 0);
			if (can_retry)
			{
				retries++;
				goto retry;
			}
			goto cleanup;
		}
	}

	line.len = 0;
	errbuf.len = 0;
	out_open = 1;
	err_open = 1;
	deadline = time(NULL) + BBS_BACKEND_WORKER_TIMEOUT_SEC;

	while (!got_end && (out_open || err_open))
	{
		struct pollfd fds[2];
		nfds_t nfds = 0;
		int out_idx = -1;
		int err_idx = -1;
		int pr;

		if (out_open)
		{
			out_idx = (int)nfds;
			fds[nfds].fd = backend->out_fd;
			fds[nfds].events = POLLIN;
			fds[nfds].revents = 0;
			nfds++;
		}
		if (err_open)
		{
			err_idx = (int)nfds;
			fds[nfds].fd = backend->err_fd;
			fds[nfds].events = POLLIN;
			fds[nfds].revents = 0;
			nfds++;
		}

		pr = poll(fds, nfds, 1000);
		if (pr < 0)
		{
			if (errno == EINTR)
			{
				continue;
			}
			set_err(err, err_len, "poll_failed", strerror(errno));
			break;
		}
		if (pr == 0)
		{
			if (time(NULL) >= deadline)
			{
				timed_out = 1;
				set_err(err, err_len, "worker_timeout", "worker timed out");
				break;
			}
			continue;
		}

		if (out_idx >= 0 && (fds[out_idx].revents & (POLLIN | POLLHUP | POLLERR)))
		{
			ssize_t n = read(backend->out_fd, chunk, sizeof(chunk));
			if (n <= 0)
			{
				out_open = 0;
			}
			else
			{
				size_t i;
				for (i = 0; i < (size_t)n && !got_end && !callback_aborted; i++)
				{
					if (sbuf_append(&line, &chunk[i], 1) < 0)
					{
						set_err(err, err_len, "oom", "out of memory");
						goto response_abort;
					}
					if (chunk[i] == '\n')
					{
						size_t ll = line.len;
						char type_buf[16];
						while (ll > 0 && (line.data[ll - 1] == '\n' || line.data[ll - 1] == '\r'))
						{
							line.data[--ll] = '\0';
							line.len = ll;
						}
						if (line.len == 0)
						{
							continue;
						}
						type_buf[0] = '\0';
						(void)json_get(line.data, "type", type_buf, sizeof(type_buf));
						if (strcmp(type_buf, "end") == 0)
						{
							snprintf(end_line, end_line_len, "%s", line.data);
							got_end = 1;
							break;
						}
						if (line_cb != NULL && line_cb(ctx, line.data) != 0)
						{
							callback_aborted = 1;
							break;
						}
						line.len = 0;
						if (line.data != NULL)
						{
							line.data[0] = '\0';
						}
					}
				}
				if (callback_aborted)
				{
					set_err(err, err_len, "callback_aborted", "record callback aborted");
					break;
				}
			}
		}

		if (err_idx >= 0 && (fds[err_idx].revents & (POLLIN | POLLHUP | POLLERR)))
		{
			ssize_t n = read(backend->err_fd, chunk, sizeof(chunk));
			if (n <= 0)
			{
				err_open = 0;
			}
			else if (sbuf_append(&errbuf, chunk, (size_t)n) < 0)
			{
				set_err(err, err_len, "oom", "out of memory");
				goto response_abort;
			}
		}
	}

	if (!got_end)
	{
		if (err != NULL && err_len > 0 && err[0] != '\0')
		{
			goto response_abort;
		}
		if (errbuf.data != NULL && errbuf.data[0] != '\0')
		{
			set_err(err, err_len, "worker_exit", errbuf.data);
		}
		else
		{
			set_err(err, err_len, "worker_exit", "worker produced no end record");
		}
		goto response_abort;
	}

	{
		int is_ok = 0;
		parse_end_line(end_line, err, err_len, &is_ok);
		if (!is_ok)
		{
			ret = -1;
			goto cleanup;
		}
	}
	ret = 0;
	goto cleanup;

response_abort:
	(void)timed_out;
	worker_stop(backend, 0);

cleanup:
	free(line.data);
	free(errbuf.data);
	free(req_line);
	return ret;
}

static int run_daemon(BBS_BACKEND_PHPBB *backend, const char *request,
					  worker_line_cb line_cb, void *ctx,
					  char *end_line, size_t end_line_len,
					  char *err, size_t err_len)
{
	SBUF line = {0};
	size_t req_len;
	char *req_line = NULL;
	int fd = -1;
	int got_end = 0;
	int callback_aborted = 0;
	int ret = -1;
	int retries = 0;
	time_t deadline;
	char chunk[4096];

	if (backend == NULL || request == NULL || end_line == NULL || end_line_len == 0)
	{
		set_err(err, err_len, "invalid_arg", "NULL argument");
		return -1;
	}
	end_line[0] = '\0';
	if (err != NULL && err_len > 0)
	{
		err[0] = '\0';
	}

	req_len = strlen(request);
	req_line = malloc(req_len + 1);
	if (req_line == NULL)
	{
		set_err(err, err_len, "oom", "out of memory");
		return -1;
	}
	memcpy(req_line, request, req_len);
	req_line[req_len] = '\n';
	req_len++;

retry:
	if (err != NULL && err_len > 0)
	{
		err[0] = '\0';
	}
	deadline = time(NULL) + BBS_BACKEND_WORKER_TIMEOUT_SEC;
	fd = daemon_connect(backend->daemon_socket, deadline, err, err_len);
	if (fd < 0)
	{
		if (retries == 0)
		{
			retries++;
			goto retry;
		}
		goto cleanup;
	}
	{
		size_t written = 0;
		int write_timed_out = 0;
		if (write_all_fd(fd, "daemon", req_line, req_len, deadline, &written,
						 &write_timed_out, err, err_len) != 0)
		{
			int can_retry = (written == 0 && !write_timed_out && retries == 0);
			close(fd);
			fd = -1;
			if (can_retry)
			{
				retries++;
				goto retry;
			}
			goto cleanup;
		}
	}

	line.len = 0;
	deadline = time(NULL) + BBS_BACKEND_WORKER_TIMEOUT_SEC;
	while (!got_end)
	{
		struct pollfd pfd;
		ssize_t n;
		int pr;

		if (time(NULL) >= deadline)
		{
			set_err(err, err_len, "worker_timeout", "daemon timed out");
			break;
		}
		pfd.fd = fd;
		pfd.events = POLLIN;
		pfd.revents = 0;
		pr = poll(&pfd, 1, 1000);
		if (pr < 0)
		{
			if (errno == EINTR)
			{
				continue;
			}
			set_err(err, err_len, "poll_failed", strerror(errno));
			break;
		}
		if (pr == 0)
		{
			continue;
		}
		if (!(pfd.revents & (POLLIN | POLLHUP | POLLERR)))
		{
			continue;
		}
		n = read(fd, chunk, sizeof(chunk));
		if (n < 0 && (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK))
		{
			continue;
		}
		if (n <= 0)
		{
			set_err(err, err_len, "worker_exit", "daemon closed connection without end record");
			break;
		}
		{
			size_t i;
			for (i = 0; i < (size_t)n && !got_end && !callback_aborted; i++)
			{
				if (sbuf_append(&line, &chunk[i], 1) < 0)
				{
					set_err(err, err_len, "oom", "out of memory");
					callback_aborted = 1;
					break;
				}
				if (chunk[i] == '\n')
				{
					size_t ll = line.len;
					char type_buf[16];

					while (ll > 0 && (line.data[ll - 1] == '\n' || line.data[ll - 1] == '\r'))
					{
						line.data[--ll] = '\0';
						line.len = ll;
					}
					if (line.len == 0)
					{
						continue;
					}
					type_buf[0] = '\0';
					(void)json_get(line.data, "type", type_buf, sizeof(type_buf));
					if (strcmp(type_buf, "end") == 0)
					{
						snprintf(end_line, end_line_len, "%s", line.data);
						got_end = 1;
						break;
					}
					if (line_cb != NULL && line_cb(ctx, line.data) != 0)
					{
						callback_aborted = 1;
						break;
					}
					line.len = 0;
					if (line.data != NULL)
					{
						line.data[0] = '\0';
					}
				}
			}
		}
		if (callback_aborted)
		{
			if (err != NULL && err_len > 0 && err[0] == '\0')
			{
				set_err(err, err_len, "callback_aborted", "record callback aborted");
			}
			break;
		}
	}

	if (!got_end)
	{
		if (err == NULL || err_len == 0 || err[0] == '\0')
		{
			set_err(err, err_len, "worker_exit", "daemon produced no end record");
		}
		goto cleanup;
	}

	{
		int is_ok = 0;

		parse_end_line(end_line, err, err_len, &is_ok);
		if (!is_ok)
		{
			ret = -1;
			goto cleanup;
		}
	}
	ret = 0;

cleanup:
	if (fd >= 0)
	{
		close(fd);
	}
	free(line.data);
	free(req_line);
	return ret;
}

static int run_worker(BBS_BACKEND_PHPBB *backend, const char *request,
					  worker_line_cb line_cb, void *ctx,
					  char *end_line, size_t end_line_len,
					  char *err, size_t err_len)
{
	if (backend != NULL && backend->daemon_socket != NULL && backend->daemon_socket[0] != '\0')
	{
		return run_daemon(backend, request, line_cb, ctx, end_line, end_line_len, err, err_len);
	}
	return run_worker_direct(backend, request, line_cb, ctx, end_line, end_line_len, err, err_len);
}

static int build_action_request(SBUF *sb, const char *action)
{
	sb->data = NULL;
	sb->len = 0;
	sb->cap = 0;
	if (sbuf_append_str(sb, "{\"action\":") < 0 ||
		sbuf_append_json_string(sb, action) < 0)
	{
		free(sb->data);
		sb->data = NULL;
		return -1;
	}
	return 0;
}

static int sbuf_append_field_string(SBUF *sb, const char *key, const char *value)
{
	if (sbuf_append_str(sb, ",\"") < 0 ||
		sbuf_append_str(sb, key) < 0 ||
		sbuf_append_str(sb, "\":") < 0 ||
		sbuf_append_json_string(sb, value != NULL ? value : "") < 0)
	{
		return -1;
	}
	return 0;
}

static int sbuf_append_field_int(SBUF *sb, const char *key, int64_t value)
{
	char tmp[64];

	snprintf(tmp, sizeof(tmp), ",\"%s\":%lld", key, (long long)value);
	return sbuf_append_str(sb, tmp);
}

static int sbuf_close(SBUF *sb)
{
	return sbuf_append(sb, "}", 1);
}

BBS_BACKEND_PHPBB *bbs_backend_phpbb_create(const char *worker_path, const char *phpbb_root,
											const char *daemon_socket)
{
	BBS_BACKEND_PHPBB *backend;
	const char *php_cli = getenv("LBBS_PHP_CLI");
	int daemon_mode = (daemon_socket != NULL && daemon_socket[0] != '\0');

	if (!daemon_mode && (worker_path == NULL || worker_path[0] == '\0'))
	{
		return NULL;
	}
	backend = calloc(1, sizeof(*backend));
	if (backend == NULL)
	{
		return NULL;
	}
	backend->pid = -1;
	backend->in_fd = -1;
	backend->out_fd = -1;
	backend->err_fd = -1;
	backend->worker_path = strdup(worker_path != NULL ? worker_path : "");
	backend->phpbb_root = strdup(phpbb_root != NULL ? phpbb_root : "");
	backend->daemon_socket = strdup(daemon_socket != NULL ? daemon_socket : "");
	backend->php_cli = strdup(php_cli != NULL && php_cli[0] != '\0' ? php_cli : "php");
	if (backend->worker_path == NULL || backend->phpbb_root == NULL || backend->daemon_socket == NULL ||
		backend->php_cli == NULL)
	{
		bbs_backend_phpbb_destroy(backend);
		return NULL;
	}
	return backend;
}

BBS_BACKEND_PHPBB *bbs_backend_phpbb_get_shared(void)
{
	if (phpbb_shared_backend == NULL)
	{
		phpbb_shared_backend = bbs_backend_phpbb_create(BBS_phpbb_worker, BBS_phpbb_root, BBS_phpbb_daemon);
		if (phpbb_shared_backend == NULL)
		{
			return NULL;
		}
		if (!phpbb_shared_atexit_registered)
		{
			atexit(bbs_backend_phpbb_cleanup_shared);
			phpbb_shared_atexit_registered = 1;
		}
	}
	return phpbb_shared_backend;
}

void bbs_backend_phpbb_cleanup_shared(void)
{
	BBS_BACKEND_PHPBB *backend = phpbb_shared_backend;

	if (backend == NULL)
	{
		return;
	}
	phpbb_shared_backend = NULL;
	bbs_backend_phpbb_destroy(backend);
}

void bbs_backend_phpbb_destroy(BBS_BACKEND_PHPBB *backend)
{
	if (backend == NULL)
	{
		return;
	}
	worker_stop(backend, 1);
	free(backend->worker_path);
	free(backend->phpbb_root);
	free(backend->daemon_socket);
	free(backend->php_cli);
	free(backend);
}

int bbs_backend_phpbb_ping(BBS_BACKEND_PHPBB *backend, BBS_BACKEND_PING *ping,
						   char *err, size_t err_len)
{
	SBUF req = {0};
	char end[2048];

	if (ping == NULL)
	{
		set_err(err, err_len, "invalid_arg", "ping is NULL");
		return -1;
	}
	memset(ping, 0, sizeof(*ping));
	if (build_action_request(&req, "ping") < 0 || sbuf_close(&req) < 0)
	{
		free(req.data);
		set_err(err, err_len, "oom", "out of memory");
		return -1;
	}
	if (run_worker(backend, req.data, NULL, NULL, end, sizeof(end), err, err_len) != 0)
	{
		free(req.data);
		return -1;
	}
	free(req.data);

	(void)json_get(end, "worker_version", ping->worker_version, sizeof(ping->worker_version));
	(void)json_get(end, "phpbb_version", ping->phpbb_version, sizeof(ping->phpbb_version));
	(void)json_get(end, "table_prefix", ping->table_prefix, sizeof(ping->table_prefix));
	ping->change_log_exists = (strstr(end, "\"lbbs_change_log\":true") != NULL) ? 1 : 0;
	return 0;
}

int bbs_backend_phpbb_board_url(BBS_BACKEND_PHPBB *backend, char *url, size_t url_len,
								char *err, size_t err_len)
{
	SBUF req = {0};
	char end[BBS_BACKEND_URL_MAX_LEN * 2];
	size_t len;

	if (backend == NULL || url == NULL || url_len == 0)
	{
		set_err(err, err_len, "invalid_arg", "board_url arguments invalid");
		return -1;
	}
	url[0] = '\0';
	if (!backend->board_url_loaded)
	{
		if (build_action_request(&req, "board_url") < 0 || sbuf_close(&req) < 0)
		{
			free(req.data);
			set_err(err, err_len, "oom", "out of memory");
			return -1;
		}
		if (run_worker(backend, req.data, NULL, NULL, end, sizeof(end), err, err_len) != 0)
		{
			free(req.data);
			return -1;
		}
		free(req.data);
		if (!json_get(end, "board_url", backend->board_url, sizeof(backend->board_url)) ||
			backend->board_url[0] == '\0')
		{
			backend->board_url[0] = '\0';
			set_err(err, err_len, "invalid_response", "board_url missing");
			return -1;
		}
		len = strlen(backend->board_url);
		while (len > 0 && backend->board_url[len - 1] == '/')
		{
			backend->board_url[--len] = '\0';
		}
		if (len == 0)
		{
			set_err(err, err_len, "invalid_response", "board_url is empty");
			return -1;
		}
		backend->board_url_loaded = 1;
	}
	len = strlen(backend->board_url);
	if (len >= url_len)
	{
		set_err(err, err_len, "buffer_too_small", "board_url buffer too small");
		return -1;
	}
	memcpy(url, backend->board_url, len + 1);
	return 0;
}

int bbs_backend_phpbb_auth(BBS_BACKEND_PHPBB *backend, const char *username, const char *password,
						   const char *client_ip, BBS_BACKEND_USER *user,
						   char *err, size_t err_len)
{
	SBUF req = {0};
	char end[2048];
	int64_t v;

	if (username == NULL || password == NULL || client_ip == NULL || user == NULL)
	{
		set_err(err, err_len, "invalid_arg", "NULL argument");
		return -1;
	}
	memset(user, 0, sizeof(*user));
	if (build_action_request(&req, "auth") < 0 ||
		sbuf_append_field_string(&req, "username", username) < 0 ||
		sbuf_append_field_string(&req, "password", password) < 0 ||
		sbuf_append_field_string(&req, "client_ip", client_ip) < 0 ||
		sbuf_close(&req) < 0)
	{
		free(req.data);
		set_err(err, err_len, "oom", "out of memory");
		return -1;
	}
	if (run_worker(backend, req.data, NULL, NULL, end, sizeof(end), err, err_len) != 0)
	{
		free(req.data);
		return -1;
	}
	free(req.data);

	if (json_get_int64(end, "uid", &v))
	{
		user->uid = (int32_t)v;
	}
	(void)json_get(end, "username", user->username, sizeof(user->username));
	(void)json_get(end, "email", user->email, sizeof(user->email));
	(void)json_get(end, "timezone", user->timezone, sizeof(user->timezone));
	(void)json_get_int(end, "user_type", &user->user_type);
	(void)json_get_int(end, "group_id", &user->group_id);
	(void)json_get_int(end, "user_posts", &user->user_posts);
	(void)json_get_int(end, "is_admin", &user->is_admin);
	return 0;
}

typedef struct _boards_ctx_t
{
	bbs_backend_board_cb cb;
	void *ctx;
	int count;
	int cb_error;
} BOARDS_CTX;

static int boards_line_cb(void *ctx, const char *line)
{
	BOARDS_CTX *bc = ctx;
	BBS_BACKEND_BOARD board;
	char type_buf[16];
	char key[32];
	int moderator_count;
	int i;

	if (!json_get(line, "type", type_buf, sizeof(type_buf)) || strcmp(type_buf, "board") != 0)
	{
		return 0;
	}
	memset(&board, 0, sizeof(board));
	(void)json_get_int(line, "board_id", &board.board_id);
	(void)json_get_int(line, "parent_id", &board.parent_id);
	(void)json_get_int(line, "forum_type", &board.type);
	(void)json_get_int(line, "status", &board.status);
	(void)json_get_int(line, "article_count", &board.article_count);
	(void)json_get_int(line, "can_read", &board.can_read);
	(void)json_get_int(line, "can_post", &board.can_post);
	(void)json_get_int(line, "can_reply", &board.can_reply);
	(void)json_get_int(line, "can_moderate", &board.can_moderate);
	(void)json_get(line, "name", board.name, sizeof(board.name));
	(void)json_get(line, "title", board.title, sizeof(board.title));
	moderator_count = 0;
	(void)json_get_int(line, "moderator_count", &moderator_count);
	if (moderator_count < 0)
	{
		moderator_count = 0;
	}
	else if (moderator_count > BBS_BACKEND_MODERATOR_MAX)
	{
		moderator_count = BBS_BACKEND_MODERATOR_MAX;
	}
	board.moderator_count = moderator_count;
	for (i = 0; i < moderator_count; i++)
	{
		snprintf(key, sizeof(key), "moderator_%d", i + 1);
		(void)json_get(line, key, board.moderators[i], sizeof(board.moderators[i]));
	}
	bc->count++;
	if (bc->cb != NULL && bc->cb(bc->ctx, &board) != 0)
	{
		bc->cb_error = 1;
		return 1;
	}
	return 0;
}

int bbs_backend_phpbb_boards(BBS_BACKEND_PHPBB *backend, int32_t uid, const char *client_ip,
							 bbs_backend_board_cb cb, void *ctx, int *count,
							 char *err, size_t err_len)
{
	SBUF req = {0};
	char end[1024];
	BOARDS_CTX bc;

	memset(&bc, 0, sizeof(bc));
	bc.cb = cb;
	bc.ctx = ctx;

	if (build_action_request(&req, "boards") < 0 ||
		sbuf_append_field_int(&req, "uid", uid) < 0 ||
		sbuf_append_field_string(&req, "client_ip", client_ip != NULL ? client_ip : "") < 0 ||
		sbuf_close(&req) < 0)
	{
		free(req.data);
		set_err(err, err_len, "oom", "out of memory");
		return -1;
	}
	if (run_worker(backend, req.data, boards_line_cb, &bc, end, sizeof(end), err, err_len) != 0)
	{
		free(req.data);
		return -1;
	}
	free(req.data);

	if (count != NULL)
	{
		*count = bc.count;
	}
	return 0;
}

static int parse_article(const char *line, BBS_BACKEND_ARTICLE *a, char **content_alloc)
{
	char type_buf[16];
	char key[32];
	int64_t v;
	int i;

	memset(a, 0, sizeof(*a));
	*content_alloc = NULL;

	if (!json_get(line, "type", type_buf, sizeof(type_buf)))
	{
		return -1;
	}
	snprintf(a->record_type, sizeof(a->record_type), "%s", type_buf);

	(void)json_get_int64(line, "article_id", &a->article_id);
	(void)json_get_int64(line, "thread_id", &a->thread_id);
	(void)json_get_int64(line, "board_id", &a->board_id);
	(void)json_get_int64(line, "parent_post_id", &a->parent_post_id);
	(void)json_get_int64(line, "change_id", &a->change_id);
	(void)json_get_int64(line, "sub_dt", &a->sub_dt);
	if (json_get_int64(line, "poster_id", &v))
	{
		a->poster_id = (int32_t)v;
	}
	(void)json_get_int(line, "visible", &a->visible);
	(void)json_get_int(line, "lock", &a->lock);
	(void)json_get_int(line, "ontop", &a->ontop);
	(void)json_get_int(line, "transship", &a->transship);
	(void)json_get_int(line, "post_visibility", &a->post_visibility);
	(void)json_get_int(line, "topic_visibility", &a->topic_visibility);
	if (json_get_int(line, "attachment_count", &a->attachment_count))
	{
		if (a->attachment_count < 0)
		{
			a->attachment_count = 0;
		}
		if (a->attachment_count > BBS_BACKEND_ATTACHMENT_MAX)
		{
			a->attachment_count = BBS_BACKEND_ATTACHMENT_MAX;
		}
	}
	for (i = 0; i < a->attachment_count; i++)
	{
		snprintf(key, sizeof(key), "attach_%d_id", i + 1);
		(void)json_get_int64(line, key, &a->attachments[i].attach_id);
		snprintf(key, sizeof(key), "attach_%d_filename", i + 1);
		(void)json_get(line, key, a->attachments[i].filename, sizeof(a->attachments[i].filename));
		snprintf(key, sizeof(key), "attach_%d_size", i + 1);
		(void)json_get_int64(line, key, &a->attachments[i].size);
	}
	if (!json_get_int64(line, "object_id", &v))
	{
		v = a->article_id;
	}
	if (strcmp(a->record_type, "change") == 0)
	{
		a->article_id = v;
		if (!json_get_int64(line, "parent_id", &a->parent_post_id))
		{
			a->parent_post_id = 0;
		}
	}
	(void)json_get(line, "action", a->action, sizeof(a->action));
	(void)json_get(line, "entity", a->entity, sizeof(a->entity));
	(void)json_get(line, "revision", a->revision, sizeof(a->revision));
	(void)json_get(line, "title", a->title, sizeof(a->title));
	(void)json_get(line, "author", a->author, sizeof(a->author));
	(void)json_get(line, "sub_ip", a->sub_ip, sizeof(a->sub_ip));
	(void)json_get(line, "bbcode_uid", a->bbcode_uid, sizeof(a->bbcode_uid));

	*content_alloc = json_get_alloc(line, "content");
	a->content = *content_alloc;
	return 0;
}

typedef struct _articles_ctx_t
{
	bbs_backend_article_cb cb;
	void *ctx;
	int count;
} ARTICLES_CTX;

static int articles_line_cb(void *ctx, const char *line)
{
	ARTICLES_CTX *ac = ctx;
	BBS_BACKEND_ARTICLE article;
	char *content = NULL;
	int ret;

	if (parse_article(line, &article, &content) != 0)
	{
		return 0;
	}
	ac->count++;
	ret = 0;
	if (ac->cb != NULL)
	{
		ret = ac->cb(ac->ctx, &article);
	}
	free(content);
	return ret;
}

static int run_cursor_action(BBS_BACKEND_PHPBB *backend, const char *action,
							 const char *cursor, int limit,
							 bbs_backend_article_cb cb, void *ctx,
							 char *next_cursor, size_t next_cursor_len,
							 int *has_more, int *count, char *err, size_t err_len)
{
	SBUF req = {0};
	char end[2048];
	ARTICLES_CTX ac;
	int limit_use;

	memset(&ac, 0, sizeof(ac));
	ac.cb = cb;
	ac.ctx = ctx;

	limit_use = (limit > 0) ? ((limit > 1000) ? 1000 : limit) : BBS_phpbb_batch_limit_default;

	if (build_action_request(&req, action) < 0 ||
		sbuf_append_field_string(&req, "cursor", cursor != NULL ? cursor : "0") < 0 ||
		sbuf_append_field_int(&req, "limit", limit_use) < 0 ||
		sbuf_close(&req) < 0)
	{
		free(req.data);
		set_err(err, err_len, "oom", "out of memory");
		return -1;
	}
	if (run_worker(backend, req.data, articles_line_cb, &ac, end, sizeof(end), err, err_len) != 0)
	{
		free(req.data);
		return -1;
	}
	free(req.data);

	if (next_cursor != NULL && next_cursor_len > 0)
	{
		if (!json_get(end, "next_cursor", next_cursor, next_cursor_len))
		{
			next_cursor[0] = '\0';
		}
	}
	if (has_more != NULL)
	{
		(void)json_get_int(end, "has_more", has_more);
	}
	if (count != NULL)
	{
		*count = ac.count;
	}
	return 0;
}

int bbs_backend_phpbb_snapshot(BBS_BACKEND_PHPBB *backend, const char *cursor, int limit,
							   bbs_backend_article_cb cb, void *ctx,
							   char *next_cursor, size_t next_cursor_len,
							   int *has_more, int *count, char *err, size_t err_len)
{
	return run_cursor_action(backend, "snapshot", cursor, limit, cb, ctx,
							 next_cursor, next_cursor_len, has_more, count, err, err_len);
}

int bbs_backend_phpbb_changes(BBS_BACKEND_PHPBB *backend, const char *cursor, int limit,
							  bbs_backend_article_cb cb, void *ctx,
							  char *next_cursor, size_t next_cursor_len,
							  int *has_more, int *count, char *err, size_t err_len)
{
	return run_cursor_action(backend, "changes", cursor, limit, cb, ctx,
							 next_cursor, next_cursor_len, has_more, count, err, err_len);
}

int bbs_backend_phpbb_cursor(BBS_BACKEND_PHPBB *backend, char *cursor, size_t cursor_len,
							 char *err, size_t err_len)
{
	SBUF req = {0};
	char end[1024];

	if (cursor == NULL || cursor_len == 0)
	{
		set_err(err, err_len, "invalid_arg", "cursor buffer is NULL");
		return -1;
	}
	cursor[0] = '\0';
	if (build_action_request(&req, "cursor") < 0 || sbuf_close(&req) < 0)
	{
		free(req.data);
		set_err(err, err_len, "oom", "out of memory");
		return -1;
	}
	if (run_worker(backend, req.data, NULL, NULL, end, sizeof(end), err, err_len) != 0)
	{
		free(req.data);
		return -1;
	}
	free(req.data);
	if (!json_get(end, "cursor", cursor, cursor_len))
	{
		snprintf(cursor, cursor_len, "0");
	}
	return 0;
}

int bbs_backend_phpbb_online_update(BBS_BACKEND_PHPBB *backend, int32_t uid,
									const char *session_id, const char *current_action,
									int32_t forum_id, int64_t start_time, const char *client_ip,
									char *out_session_id, size_t out_session_id_len,
									char *err, size_t err_len)
{
	SBUF req = {0};
	char end[2048];

	if (client_ip == NULL)
	{
		set_err(err, err_len, "invalid_arg", "client_ip is NULL");
		return -1;
	}
	if (build_action_request(&req, "online") < 0 ||
		sbuf_append_field_int(&req, "uid", uid) < 0 ||
		sbuf_append_field_string(&req, "session_id", session_id != NULL ? session_id : "") < 0 ||
		sbuf_append_field_string(&req, "current_action", current_action != NULL ? current_action : "") < 0 ||
		sbuf_append_field_int(&req, "forum_id", forum_id) < 0 ||
		sbuf_append_field_int(&req, "start_time", start_time) < 0 ||
		sbuf_append_field_string(&req, "client_ip", client_ip) < 0 ||
		sbuf_close(&req) < 0)
	{
		free(req.data);
		set_err(err, err_len, "oom", "out of memory");
		return -1;
	}
	if (out_session_id != NULL && out_session_id_len > 0)
	{
		out_session_id[0] = '\0';
	}
	if (run_worker(backend, req.data, NULL, NULL, end, sizeof(end), err, err_len) != 0)
	{
		free(req.data);
		return -1;
	}
	free(req.data);
	if (out_session_id != NULL && out_session_id_len > 0)
	{
		(void)json_get(end, "session_id", out_session_id, out_session_id_len);
	}
	return 0;
}

int bbs_backend_phpbb_online_delete(BBS_BACKEND_PHPBB *backend, int32_t uid,
									const char *session_id, const char *client_ip,
									char *err, size_t err_len)
{
	SBUF req = {0};
	char end[1024];

	if (client_ip == NULL)
	{
		set_err(err, err_len, "invalid_arg", "client_ip is NULL");
		return -1;
	}
	if (build_action_request(&req, "offline") < 0 ||
		sbuf_append_field_int(&req, "uid", uid) < 0 ||
		sbuf_append_field_string(&req, "session_id", session_id != NULL ? session_id : "") < 0 ||
		sbuf_append_field_string(&req, "client_ip", client_ip) < 0 ||
		sbuf_close(&req) < 0)
	{
		free(req.data);
		set_err(err, err_len, "oom", "out of memory");
		return -1;
	}
	if (run_worker(backend, req.data, NULL, NULL, end, sizeof(end), err, err_len) != 0)
	{
		free(req.data);
		return -1;
	}
	free(req.data);
	return 0;
}

typedef struct _online_list_ctx_t
{
	bbs_backend_online_user_cb cb;
	void *ctx;
	int count;
} ONLINE_LIST_CTX;

static int online_user_line_cb(void *ctx, const char *line)
{
	ONLINE_LIST_CTX *oc = ctx;
	BBS_BACKEND_ONLINE_USER user;
	char type_buf[16];

	if (!json_get(line, "type", type_buf, sizeof(type_buf)) || strcmp(type_buf, "online_user") != 0)
	{
		return 0;
	}
	memset(&user, 0, sizeof(user));
	(void)json_get_int(line, "uid", &user.uid);
	(void)json_get(line, "username", user.username, sizeof(user.username));
	(void)json_get(line, "session_id", user.session_id, sizeof(user.session_id));
	(void)json_get(line, "ip", user.ip, sizeof(user.ip));
	(void)json_get(line, "current_action", user.current_action, sizeof(user.current_action));
	(void)json_get_int64(line, "login_tm", &user.login_tm);
	(void)json_get_int64(line, "last_tm", &user.last_tm);
	oc->count++;
	if (oc->cb != NULL && oc->cb(oc->ctx, &user) != 0)
	{
		return 1;
	}
	return 0;
}

int bbs_backend_phpbb_online_list(BBS_BACKEND_PHPBB *backend,
								  bbs_backend_online_user_cb cb, void *ctx,
								  int *user_count, int *guest_count,
								  char *err, size_t err_len)
{
	SBUF req = {0};
	char end[1024];
	ONLINE_LIST_CTX oc;

	memset(&oc, 0, sizeof(oc));
	oc.cb = cb;
	oc.ctx = ctx;

	if (build_action_request(&req, "online_list") < 0 || sbuf_close(&req) < 0)
	{
		free(req.data);
		set_err(err, err_len, "oom", "out of memory");
		return -1;
	}
	if (run_worker(backend, req.data, online_user_line_cb, &oc, end, sizeof(end), err, err_len) != 0)
	{
		free(req.data);
		return -1;
	}
	free(req.data);

	if (user_count != NULL)
	{
		*user_count = oc.count;
	}
	if (guest_count != NULL)
	{
		int g = 0;
		(void)json_get_int(end, "guest_count", &g);
		*guest_count = g;
	}
	return 0;
}

typedef struct _user_list_ctx_t
{
	bbs_backend_user_list_item_cb cb;
	void *ctx;
	int count;
} USER_LIST_CTX;

static int user_list_line_cb(void *ctx, const char *line)
{
	USER_LIST_CTX *uc = ctx;
	BBS_BACKEND_USER_LIST_ITEM user;
	char type_buf[16];

	if (!json_get(line, "type", type_buf, sizeof(type_buf)) || strcmp(type_buf, "user") != 0)
	{
		return 0;
	}
	memset(&user, 0, sizeof(user));
	(void)json_get_int(line, "uid", &user.uid);
	(void)json_get(line, "username", user.username, sizeof(user.username));
	(void)json_get_int64(line, "signup_dt", &user.signup_dt);
	(void)json_get_int64(line, "last_login_dt", &user.last_login_dt);
	(void)json_get_int64(line, "birthday", &user.birthday);
	(void)json_get_int(line, "exp", &user.exp);
	uc->count++;
	if (uc->cb != NULL && uc->cb(uc->ctx, &user) != 0)
	{
		return 1;
	}
	return 0;
}

int bbs_backend_phpbb_user_list(BBS_BACKEND_PHPBB *backend,
								bbs_backend_user_list_item_cb cb, void *ctx,
								int *user_count, char *err, size_t err_len)
{
	SBUF req = {0};
	char end[1024];
	USER_LIST_CTX uc;

	memset(&uc, 0, sizeof(uc));
	uc.cb = cb;
	uc.ctx = ctx;

	if (build_action_request(&req, "user_list") < 0 || sbuf_close(&req) < 0)
	{
		free(req.data);
		set_err(err, err_len, "oom", "out of memory");
		return -1;
	}
	if (run_worker(backend, req.data, user_list_line_cb, &uc, end, sizeof(end), err, err_len) != 0)
	{
		free(req.data);
		return -1;
	}
	free(req.data);

	if (user_count != NULL)
	{
		*user_count = uc.count;
	}
	return 0;
}

typedef struct _view_log_ctx_t
{
	int32_t *aids;
	int count;
	int cap;
	int oom;
} VIEW_LOG_CTX;

static int view_log_line_cb(void *ctx, const char *line)
{
	VIEW_LOG_CTX *vc = ctx;
	char type_buf[16];
	int64_t aid = 0;
	int32_t *p;
	size_t cap_new;

	if (!json_get(line, "type", type_buf, sizeof(type_buf)) || strcmp(type_buf, "view") != 0)
	{
		return 0;
	}
	if (!json_get_int64(line, "aid", &aid) || aid <= 0 || aid > INT32_MAX)
	{
		return 0;
	}
	if (vc->count >= vc->cap)
	{
		cap_new = (vc->cap == 0) ? 64 : (size_t)vc->cap * 2;
		if (cap_new > (size_t)INT32_MAX / sizeof(int32_t))
		{
			vc->oom = 1;
			return -1;
		}
		p = realloc(vc->aids, sizeof(int32_t) * cap_new);
		if (p == NULL)
		{
			vc->oom = 1;
			return -1;
		}
		vc->aids = p;
		vc->cap = (int)cap_new;
	}
	vc->aids[vc->count++] = (int32_t)aid;
	return 0;
}

int bbs_backend_phpbb_view_log_load(BBS_BACKEND_PHPBB *backend, int32_t uid,
									int32_t **aids, int *count,
									char *err, size_t err_len)
{
	SBUF req = {0};
	char end[1024];
	VIEW_LOG_CTX vc;
	int ret;

	if (aids == NULL || count == NULL)
	{
		set_err(err, err_len, "invalid_arg", "view log output is NULL");
		return -1;
	}
	*aids = NULL;
	*count = 0;
	if (uid <= 0)
	{
		return 0;
	}
	if (build_action_request(&req, "view_log") < 0 ||
		sbuf_append_field_int(&req, "uid", uid) < 0 ||
		sbuf_close(&req) < 0)
	{
		free(req.data);
		set_err(err, err_len, "oom", "out of memory");
		return -1;
	}
	memset(&vc, 0, sizeof(vc));
	ret = run_worker(backend, req.data, view_log_line_cb, &vc, end, sizeof(end), err, err_len);
	free(req.data);
	if (ret != 0)
	{
		free(vc.aids);
		if (vc.oom)
		{
			set_err(err, err_len, "oom", "out of memory");
		}
		return -1;
	}
	*aids = vc.aids;
	*count = vc.count;
	return 0;
}

int bbs_backend_phpbb_view_log_save(BBS_BACKEND_PHPBB *backend, int32_t uid,
									const int32_t *aids, int count,
									char *err, size_t err_len)
{
	SBUF req = {0};
	char end[1024];
	char tmp[32];
	int i;

	if (count <= 0)
	{
		return 0;
	}
	if (aids == NULL)
	{
		set_err(err, err_len, "invalid_arg", "aids is NULL");
		return -1;
	}
	if (uid <= 0)
	{
		set_err(err, err_len, "invalid_arg", "uid must be positive");
		return -1;
	}
	if (build_action_request(&req, "view_log_save") < 0 ||
		sbuf_append_field_int(&req, "uid", uid) < 0 ||
		sbuf_append_str(&req, ",\"aids\":[") < 0)
	{
		free(req.data);
		set_err(err, err_len, "oom", "out of memory");
		return -1;
	}
	for (i = 0; i < count; i++)
	{
		snprintf(tmp, sizeof(tmp), "%s%d", (i > 0) ? "," : "", (int)aids[i]);
		if (sbuf_append_str(&req, tmp) < 0)
		{
			free(req.data);
			set_err(err, err_len, "oom", "out of memory");
			return -1;
		}
	}
	if (sbuf_append_str(&req, "]") < 0 || sbuf_close(&req) < 0)
	{
		free(req.data);
		set_err(err, err_len, "oom", "out of memory");
		return -1;
	}
	if (run_worker(backend, req.data, NULL, NULL, end, sizeof(end), err, err_len) != 0)
	{
		free(req.data);
		return -1;
	}
	free(req.data);
	return 0;
}

typedef struct _favorite_ctx_t
{
	int32_t *aids;
	int count;
	int cap;
	int oom;
} FAVORITE_CTX;

static int favorite_line_cb(void *ctx, const char *line)
{
	FAVORITE_CTX *fc = ctx;
	char type_buf[16];
	int64_t aid = 0;
	int32_t *p;
	size_t cap_new;

	if (!json_get(line, "type", type_buf, sizeof(type_buf)) || strcmp(type_buf, "favorite") != 0)
	{
		return 0;
	}
	if (!json_get_int64(line, "aid", &aid) || aid <= 0 || aid > INT32_MAX)
	{
		return 0;
	}
	if (fc->count >= fc->cap)
	{
		cap_new = (fc->cap == 0) ? 64 : (size_t)fc->cap * 2;
		if (cap_new > (size_t)INT32_MAX / sizeof(int32_t))
		{
			fc->oom = 1;
			return -1;
		}
		p = realloc(fc->aids, sizeof(int32_t) * cap_new);
		if (p == NULL)
		{
			fc->oom = 1;
			return -1;
		}
		fc->aids = p;
		fc->cap = (int)cap_new;
	}
	fc->aids[fc->count++] = (int32_t)aid;
	return 0;
}

int bbs_backend_phpbb_favorite_load(BBS_BACKEND_PHPBB *backend, int32_t uid,
									int32_t **aids, int *count,
									char *err, size_t err_len)
{
	SBUF req = {0};
	char end[1024];
	FAVORITE_CTX fc;
	int ret;

	if (aids == NULL || count == NULL)
	{
		set_err(err, err_len, "invalid_arg", "favorite output is NULL");
		return -1;
	}
	*aids = NULL;
	*count = 0;
	if (uid <= 0)
	{
		return 0;
	}
	if (build_action_request(&req, "favorite_load") < 0 ||
		sbuf_append_field_int(&req, "uid", uid) < 0 ||
		sbuf_close(&req) < 0)
	{
		free(req.data);
		set_err(err, err_len, "oom", "out of memory");
		return -1;
	}
	memset(&fc, 0, sizeof(fc));
	ret = run_worker(backend, req.data, favorite_line_cb, &fc, end, sizeof(end), err, err_len);
	free(req.data);
	if (ret != 0)
	{
		free(fc.aids);
		if (fc.oom)
		{
			set_err(err, err_len, "oom", "out of memory");
		}
		return -1;
	}
	*aids = fc.aids;
	*count = fc.count;
	return 0;
}

static int sbuf_append_field_int_array(SBUF *sb, const char *key, const int32_t *values, int count)
{
	char tmp[32];
	int i;

	if (sbuf_append_str(sb, ",\"") < 0 ||
		sbuf_append_str(sb, key) < 0 ||
		sbuf_append_str(sb, "\":[") < 0)
	{
		return -1;
	}
	for (i = 0; i < count; i++)
	{
		snprintf(tmp, sizeof(tmp), "%s%d", (i > 0) ? "," : "", (int)values[i]);
		if (sbuf_append_str(sb, tmp) < 0)
		{
			return -1;
		}
	}
	return sbuf_append_str(sb, "]");
}

int bbs_backend_phpbb_favorite_save(BBS_BACKEND_PHPBB *backend, int32_t uid,
									const int32_t *adds, int add_count,
									const int32_t *removes, int remove_count,
									char *err, size_t err_len)
{
	SBUF req = {0};
	char end[1024];

	if (add_count < 0 || remove_count < 0)
	{
		set_err(err, err_len, "invalid_arg", "favorite counts must be non-negative");
		return -1;
	}
	if (add_count == 0 && remove_count == 0)
	{
		return 0;
	}
	if ((add_count > 0 && adds == NULL) || (remove_count > 0 && removes == NULL))
	{
		set_err(err, err_len, "invalid_arg", "favorite aid list is NULL");
		return -1;
	}
	if (uid <= 0)
	{
		set_err(err, err_len, "invalid_arg", "uid must be positive");
		return -1;
	}
	if (build_action_request(&req, "favorite_save") < 0 ||
		sbuf_append_field_int(&req, "uid", uid) < 0 ||
		sbuf_append_field_int_array(&req, "adds", adds, add_count) < 0 ||
		sbuf_append_field_int_array(&req, "removes", removes, remove_count) < 0 ||
		sbuf_close(&req) < 0)
	{
		free(req.data);
		set_err(err, err_len, "oom", "out of memory");
		return -1;
	}
	if (run_worker(backend, req.data, NULL, NULL, end, sizeof(end), err, err_len) != 0)
	{
		free(req.data);
		return -1;
	}
	free(req.data);
	return 0;
}

typedef struct _friend_ctx_t
{
	int32_t *uids;
	int count;
	int cap;
	int oom;
} FRIEND_CTX;

static int friend_line_cb(void *ctx, const char *line)
{
	FRIEND_CTX *fc = ctx;
	char type_buf[16];
	int64_t uid = 0;
	int32_t *p;
	size_t cap_new;

	if (!json_get(line, "type", type_buf, sizeof(type_buf)) || strcmp(type_buf, "friend") != 0)
	{
		return 0;
	}
	if (!json_get_int64(line, "uid", &uid) || uid <= 0 || uid > INT32_MAX)
	{
		return 0;
	}
	if (fc->count >= fc->cap)
	{
		cap_new = (fc->cap == 0) ? 64 : (size_t)fc->cap * 2;
		if (cap_new > (size_t)INT32_MAX / sizeof(int32_t))
		{
			fc->oom = 1;
			return -1;
		}
		p = realloc(fc->uids, sizeof(int32_t) * cap_new);
		if (p == NULL)
		{
			fc->oom = 1;
			return -1;
		}
		fc->uids = p;
		fc->cap = (int)cap_new;
	}
	fc->uids[fc->count++] = (int32_t)uid;
	return 0;
}

int bbs_backend_phpbb_friend_load(BBS_BACKEND_PHPBB *backend, int32_t uid,
								  int32_t **uids, int *count,
								  char *err, size_t err_len)
{
	SBUF req = {0};
	char end[1024];
	FRIEND_CTX fc;
	int ret;

	if (uids == NULL || count == NULL)
	{
		set_err(err, err_len, "invalid_arg", "friend output is NULL");
		return -1;
	}
	*uids = NULL;
	*count = 0;
	if (uid <= 0)
	{
		return 0;
	}
	if (build_action_request(&req, "friend_load") < 0 ||
		sbuf_append_field_int(&req, "uid", uid) < 0 ||
		sbuf_close(&req) < 0)
	{
		free(req.data);
		set_err(err, err_len, "oom", "out of memory");
		return -1;
	}
	memset(&fc, 0, sizeof(fc));
	ret = run_worker(backend, req.data, friend_line_cb, &fc, end, sizeof(end), err, err_len);
	free(req.data);
	if (ret != 0)
	{
		free(fc.uids);
		if (fc.oom)
		{
			set_err(err, err_len, "oom", "out of memory");
		}
		return -1;
	}
	*uids = fc.uids;
	*count = fc.count;
	return 0;
}

int bbs_backend_phpbb_friend_save(BBS_BACKEND_PHPBB *backend, int32_t uid,
								  const int32_t *adds, int add_count,
								  const int32_t *removes, int remove_count,
								  char *err, size_t err_len)
{
	SBUF req = {0};
	char end[1024];

	if (add_count < 0 || remove_count < 0)
	{
		set_err(err, err_len, "invalid_arg", "friend counts must be non-negative");
		return -1;
	}
	if (add_count == 0 && remove_count == 0)
	{
		return 0;
	}
	if ((add_count > 0 && adds == NULL) || (remove_count > 0 && removes == NULL))
	{
		set_err(err, err_len, "invalid_arg", "friend uid list is NULL");
		return -1;
	}
	if (uid <= 0)
	{
		set_err(err, err_len, "invalid_arg", "uid must be positive");
		return -1;
	}
	if (build_action_request(&req, "friend_save") < 0 ||
		sbuf_append_field_int(&req, "uid", uid) < 0 ||
		sbuf_append_field_int_array(&req, "adds", adds, add_count) < 0 ||
		sbuf_append_field_int_array(&req, "removes", removes, remove_count) < 0 ||
		sbuf_close(&req) < 0)
	{
		free(req.data);
		set_err(err, err_len, "oom", "out of memory");
		return -1;
	}
	if (run_worker(backend, req.data, NULL, NULL, end, sizeof(end), err, err_len) != 0)
	{
		free(req.data);
		return -1;
	}
	free(req.data);
	return 0;
}

static int phpbb_submit_write(BBS_BACKEND_PHPBB *backend, const char *action,
							  int32_t uid, int64_t topic_id, int64_t post_id, int32_t forum_id,
							  const char *subject, const char *message,
							  int sign_id, int reply_note, const char *reason,
							  const char *client_ip, BBS_BACKEND_REPLY *reply,
							  char *err, size_t err_len)
{
	SBUF req = {0};
	char end[2048];
	int64_t v;
	int ret;
	int with_sign;
	int with_notify;

	if (message == NULL || client_ip == NULL || reply == NULL)
	{
		set_err(err, err_len, "invalid_arg", "NULL argument");
		return -1;
	}
	memset(reply, 0, sizeof(*reply));
	with_sign = (strcmp(action, "reply") == 0 || strcmp(action, "post") == 0);
	with_notify = (with_sign || strcmp(action, "edit") == 0);

	if (build_action_request(&req, action) < 0 ||
		sbuf_append_field_int(&req, "uid", uid) < 0 ||
		(topic_id > 0 ? sbuf_append_field_int(&req, "topic_id", topic_id) : 0) < 0 ||
		(post_id > 0 ? sbuf_append_field_int(&req, "post_id", post_id) : 0) < 0 ||
		(forum_id > 0 ? sbuf_append_field_int(&req, "forum_id", forum_id) : 0) < 0 ||
		sbuf_append_field_string(&req, "subject", subject != NULL ? subject : "") < 0 ||
		sbuf_append_field_string(&req, "message", message) < 0 ||
		(with_sign && sbuf_append_field_int(&req, "sign_id", sign_id) < 0) ||
		(with_notify && sbuf_append_field_int(&req, "reply_note", reply_note ? 1 : 0) < 0) ||
		(reason != NULL && reason[0] != '\0' ? sbuf_append_field_string(&req, "reason", reason) : 0) < 0 ||
		sbuf_append_field_string(&req, "client_ip", client_ip) < 0 ||
		sbuf_close(&req) < 0)
	{
		free(req.data);
		set_err(err, err_len, "oom", "out of memory");
		return -1;
	}
	ret = run_worker(backend, req.data, NULL, NULL, end, sizeof(end), err, err_len);
	free(req.data);
	if (ret != 0)
	{
		return -1;
	}

	if (json_get_int64(end, "post_id", &v))
	{
		reply->post_id = v;
	}
	if (json_get_int64(end, "topic_id", &v))
	{
		reply->topic_id = v;
	}
	if (json_get_int64(end, "forum_id", &v))
	{
		reply->forum_id = v;
	}
	(void)json_get(end, "revision", reply->revision, sizeof(reply->revision));
	(void)json_get(end, "redirect", reply->redirect, sizeof(reply->redirect));
	return 0;
}

int bbs_backend_phpbb_reply(BBS_BACKEND_PHPBB *backend, int32_t uid, int64_t topic_id,
							const char *subject, const char *message,
							int sign_id, int reply_note, const char *client_ip,
							BBS_BACKEND_REPLY *reply, char *err, size_t err_len)
{
	return phpbb_submit_write(backend, "reply", uid, topic_id, 0, 0, subject, message,
							  sign_id, reply_note, NULL, client_ip, reply, err, err_len);
}

int bbs_backend_phpbb_reply_post(BBS_BACKEND_PHPBB *backend, int32_t uid, int64_t post_id,
								 const char *subject, const char *message,
								 int sign_id, int reply_note, const char *client_ip,
								 BBS_BACKEND_REPLY *reply, char *err, size_t err_len)
{
	return phpbb_submit_write(backend, "reply", uid, 0, post_id, 0, subject, message,
							  sign_id, reply_note, NULL, client_ip, reply, err, err_len);
}

int bbs_backend_phpbb_post(BBS_BACKEND_PHPBB *backend, int32_t uid, int32_t forum_id,
						   const char *subject, const char *message,
						   int sign_id, int reply_note, const char *client_ip,
						   BBS_BACKEND_REPLY *reply, char *err, size_t err_len)
{
	return phpbb_submit_write(backend, "post", uid, 0, 0, forum_id, subject, message,
							  sign_id, reply_note, NULL, client_ip, reply, err, err_len);
}

int bbs_backend_phpbb_fetch(BBS_BACKEND_PHPBB *backend, int64_t post_id,
							BBS_BACKEND_POST *post, char *err, size_t err_len)
{
	SBUF req = {0};
	char *end;
	int64_t v;

	if (post == NULL || post_id <= 0)
	{
		set_err(err, err_len, "invalid_arg", "post_id and post buffer are required");
		return -1;
	}
	memset(post, 0, sizeof(*post));
	post->post_id = post_id;

	end = malloc(BBS_BACKEND_FETCH_END_MAX);
	if (end == NULL)
	{
		set_err(err, err_len, "oom", "out of memory");
		return -1;
	}

	if (build_action_request(&req, "fetch") < 0 ||
		sbuf_append_field_int(&req, "post_id", post_id) < 0 ||
		sbuf_close(&req) < 0)
	{
		free(req.data);
		free(end);
		set_err(err, err_len, "oom", "out of memory");
		return -1;
	}
	if (run_worker(backend, req.data, NULL, NULL, end, BBS_BACKEND_FETCH_END_MAX, err, err_len) != 0)
	{
		free(req.data);
		free(end);
		return -1;
	}
	free(req.data);

	if (json_get_int64(end, "topic_id", &v))
	{
		post->topic_id = v;
	}
	if (json_get_int64(end, "forum_id", &v))
	{
		post->forum_id = v;
	}
	if (json_get_int64(end, "poster_id", &v))
	{
		post->poster_id = (int32_t)v;
	}
	(void)json_get(end, "subject", post->subject, sizeof(post->subject));
	(void)json_get(end, "revision", post->revision, sizeof(post->revision));
	(void)json_get_int(end, "reply_note", &post->reply_note);
	post->content = json_get_alloc(end, "message");
	free(end);
	if (post->content == NULL)
	{
		post->content = calloc(1, 1);
		if (post->content == NULL)
		{
			set_err(err, err_len, "oom", "out of memory");
			return -1;
		}
	}
	return 0;
}

int bbs_backend_phpbb_edit(BBS_BACKEND_PHPBB *backend, int32_t uid, int64_t post_id,
						   const char *subject, const char *message,
						   int reply_note, const char *client_ip,
						   BBS_BACKEND_REPLY *reply, char *err, size_t err_len)
{
	return phpbb_submit_write(backend, "edit", uid, 0, post_id, 0, subject, message,
							  0, reply_note, NULL, client_ip, reply, err, err_len);
}

int bbs_backend_phpbb_delete(BBS_BACKEND_PHPBB *backend, int32_t uid, int64_t post_id,
							 const char *reason, const char *client_ip,
							 BBS_BACKEND_REPLY *reply, char *err, size_t err_len)
{
	return phpbb_submit_write(backend, "delete", uid, 0, post_id, 0, "", "", 0, 0, reason,
							  client_ip, reply, err, err_len);
}
