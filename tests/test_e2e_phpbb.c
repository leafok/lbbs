/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * test_e2e_phpbb
 *   - end-to-end tester for the running daemon with the phpBB backend
 *
 * Copyright (C) 2004-2005, 2025-2026  Ling YE <leaflet@leafok.com>
 */

/*
 * This runs a real bbsd from a private install directory against a configured phpBB 3.3
 * installation (real phpBB worker, database and web-facing data), a generated phpBB menu and a
 * telnet client over a socket. The tier is gated by LBBS_PHPBB_* environment variables: without
 * LBBS_PHPBB_ROOT, LBBS_PHPBB_WORKER, LBBS_PHPBB_TEST_USER and LBBS_PHPBB_TEST_PASS it prints
 * SKIP and exits 0.
 *
 * The PHP fixture helper creates a temporary forum/topic, snapshots the rows it may change and
 * restores everything afterwards. Flow: login retry -> main menu -> online/registered user lists
 * -> board list -> title search -> article read -> favorite -> favorite list -> logout, then the
 * phpBB session row, bookmark and logs are checked from outside the terminal session.
 *
 * Paths: TOP_SRCDIR and TOP_BUILDDIR are passed by tests/Makefile.am; the test falls back to the
 * srcdir environment variable and the parent directory of the current directory.
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <libssh/libssh.h>
#include <limits.h>
#include <poll.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include <utime.h>

#ifndef TOP_SRCDIR
#define TOP_SRCDIR ".."
#endif
#ifndef TOP_BUILDDIR
#define TOP_BUILDDIR ".."
#endif

enum
{
	PATH_LEN_MAX = 1024,
	STEP_PAUSE_MS = 200,
	CONNECT_TIMEOUT_MS = 15000,
	TERM_BUF_CAP = 1024 * 1024,
	TERM_RECENT_CAP = 4096,
	FILE_READ_CAP = 1024 * 1024,
	SECTION_NAME_MAX_LEN = 20,
};

static int check_count = 0;
static int failed_count = 0;

static void check_true(int ok, const char *what)
{
	check_count++;

	if (!ok)
	{
		failed_count++;
		printf("FAIL: %s\n", what);
		fflush(stdout);
	}
}

static long long monotonic_ms(void)
{
	struct timespec ts;

	if (clock_gettime(CLOCK_MONOTONIC, &ts) == -1)
	{
		return 0;
	}

	return (long long)ts.tv_sec * 1000 + (long long)ts.tv_nsec / 1000000;
}

static void sleep_ms(int ms)
{
	struct timespec ts;
	struct timespec rem;

	ts.tv_sec = ms / 1000;
	ts.tv_nsec = (long)(ms % 1000) * 1000000L;

	while (nanosleep(&ts, &rem) == -1 && errno == EINTR)
	{
		ts = rem;
	}
}

static int write_all(int fd, const void *data, size_t len)
{
	const char *p = (const char *)data;
	size_t off = 0;

	while (off < len)
	{
		ssize_t n = write(fd, p + off, len - off);

		if (n < 0)
		{
			if (errno == EINTR)
			{
				continue;
			}
			return -1;
		}
		off += (size_t)n;
	}

	return 0;
}

static int read_file_head(const char *path, char *buf, size_t buf_len)
{
	FILE *fp;
	size_t n;

	if (buf_len == 0)
	{
		return -1;
	}
	if ((fp = fopen(path, "r")) == NULL)
	{
		buf[0] = '\0';
		return -1;
	}
	n = fread(buf, 1, buf_len - 1, fp);
	buf[n] = '\0';
	fclose(fp);

	return 0;
}

static char *read_file_all(const char *path)
{
	FILE *fp;
	char *buf;
	size_t n;

	if ((fp = fopen(path, "rb")) == NULL)
	{
		return NULL;
	}
	if ((buf = malloc(FILE_READ_CAP)) == NULL)
	{
		fclose(fp);
		return NULL;
	}
	n = fread(buf, 1, FILE_READ_CAP - 1, fp);
	buf[n] = '\0';
	fclose(fp);

	return buf;
}

static int file_contains(const char *path, const char *needle)
{
	char *buf;
	int found;

	if ((buf = read_file_all(path)) == NULL)
	{
		return 0;
	}
	found = (strstr(buf, needle) != NULL);
	free(buf);

	return found;
}

static int write_text(const char *path, const char *text)
{
	FILE *fp;
	size_t len = strlen(text);
	size_t n;

	if ((fp = fopen(path, "w")) == NULL)
	{
		printf("cannot write %s: %d\n", path, errno);
		return -1;
	}
	n = fwrite(text, 1, len, fp);
	if (n != len || fclose(fp) != 0)
	{
		printf("short write on %s\n", path);
		return -1;
	}

	return 0;
}

static int copy_file(const char *src, const char *dst)
{
	char buf[8192];
	int in_fd;
	int out_fd;
	ssize_t n;
	int ret = 0;

	if ((in_fd = open(src, O_RDONLY)) == -1)
	{
		printf("cannot open %s: %d\n", src, errno);
		return -1;
	}
	if ((out_fd = open(dst, O_WRONLY | O_CREAT | O_TRUNC, 0644)) == -1)
	{
		printf("cannot create %s: %d\n", dst, errno);
		close(in_fd);
		return -1;
	}

	while ((n = read(in_fd, buf, sizeof(buf))) > 0)
	{
		if (write_all(out_fd, buf, (size_t)n) != 0)
		{
			ret = -1;
			break;
		}
	}
	if (n < 0)
	{
		ret = -1;
	}

	close(in_fd);
	if (close(out_fd) != 0)
	{
		ret = -1;
	}

	return ret;
}

static void path_join(char *dst, size_t dst_len, const char *dir, const char *name)
{
	size_t dl = strlen(dir);
	size_t nl = strlen(name);

	if (dl >= dst_len)
	{
		dl = dst_len - 1;
	}
	memcpy(dst, dir, dl);
	if (dl + 1 < dst_len)
	{
		dst[dl++] = '/';
	}
	if (dl + nl >= dst_len)
	{
		nl = dst_len - 1 - dl;
	}
	memcpy(dst + dl, name, nl);
	dst[dl + nl] = '\0';
}

static int run_command(const char *const argv[], char *out, size_t out_size, char *err, size_t err_size,
					   int *p_status)
{
	int out_pipe[2];
	int err_pipe[2];
	pid_t pid;
	int out_open = 1;
	int err_open = 1;
	size_t out_len = 0;
	size_t err_len = 0;
	int status = 0;

	if (out_size > 0)
	{
		out[0] = '\0';
	}
	if (err_size > 0)
	{
		err[0] = '\0';
	}

	if (pipe(out_pipe) != 0)
	{
		*p_status = -1;
		return -1;
	}
	if (pipe(err_pipe) != 0)
	{
		close(out_pipe[0]);
		close(out_pipe[1]);
		*p_status = -1;
		return -1;
	}

	pid = fork();
	if (pid < 0)
	{
		close(out_pipe[0]);
		close(out_pipe[1]);
		close(err_pipe[0]);
		close(err_pipe[1]);
		*p_status = -1;
		return -1;
	}
	if (pid == 0)
	{
		(void)close(out_pipe[0]);
		(void)close(err_pipe[0]);
		(void)dup2(out_pipe[1], STDOUT_FILENO);
		(void)dup2(err_pipe[1], STDERR_FILENO);
		if (out_pipe[1] > 2)
		{
			(void)close(out_pipe[1]);
		}
		if (err_pipe[1] > 2)
		{
			(void)close(err_pipe[1]);
		}
		execvp(argv[0], (char *const *)argv);
		_exit(127);
	}

	(void)close(out_pipe[1]);
	(void)close(err_pipe[1]);

	while (out_open || err_open)
	{
		struct pollfd fds[2];
		int nfds = 0;
		int out_idx = -1;
		int err_idx = -1;
		int poll_ret;

		if (out_open)
		{
			out_idx = nfds;
			fds[nfds].fd = out_pipe[0];
			fds[nfds].events = POLLIN;
			fds[nfds].revents = 0;
			nfds++;
		}
		if (err_open)
		{
			err_idx = nfds;
			fds[nfds].fd = err_pipe[0];
			fds[nfds].events = POLLIN;
			fds[nfds].revents = 0;
			nfds++;
		}

		poll_ret = poll(fds, (nfds_t)nfds, 1000);
		if (poll_ret < 0)
		{
			if (errno == EINTR)
			{
				continue;
			}
			break;
		}

		if (out_idx >= 0 && fds[out_idx].revents != 0)
		{
			char scratch[1024];
			ssize_t n = read(out_pipe[0], scratch, sizeof(scratch));

			if (n > 0)
			{
				size_t avail = (size_t)n;
				size_t room = (out_size > 0 && out_len + 1 < out_size) ? (out_size - 1 - out_len) : 0;
				size_t copy = avail < room ? avail : room;

				if (copy > 0)
				{
					memcpy(out + out_len, scratch, copy);
					out_len += copy;
					out[out_len] = '\0';
				}
			}
			else if (n == 0 || errno != EINTR)
			{
				(void)close(out_pipe[0]);
				out_open = 0;
			}
		}
		if (err_idx >= 0 && fds[err_idx].revents != 0)
		{
			char scratch[1024];
			ssize_t n = read(err_pipe[0], scratch, sizeof(scratch));

			if (n > 0)
			{
				size_t avail = (size_t)n;
				size_t room = (err_size > 0 && err_len + 1 < err_size) ? (err_size - 1 - err_len) : 0;
				size_t copy = avail < room ? avail : room;

				if (copy > 0)
				{
					memcpy(err + err_len, scratch, copy);
					err_len += copy;
					err[err_len] = '\0';
				}
			}
			else if (n == 0 || errno != EINTR)
			{
				(void)close(err_pipe[0]);
				err_open = 0;
			}
		}
	}

	if (out_open)
	{
		(void)close(out_pipe[0]);
	}
	if (err_open)
	{
		(void)close(err_pipe[0]);
	}

	if (waitpid(pid, &status, 0) != pid)
	{
		*p_status = -1;
		return -1;
	}
	*p_status = WIFEXITED(status) ? WEXITSTATUS(status) : -1;

	return *p_status == 0 ? 0 : -1;
}

static int call_helper(const char *helper, const char *phpbb_root, int nargs, const char *const *args,
					   char *out, size_t out_size, char *err, size_t err_size, int *p_status)
{
	const char *argv[16];
	int i;

	if (nargs < 0 || nargs + 4 > (int)(sizeof(argv) / sizeof(argv[0])))
	{
		*p_status = -1;
		return -1;
	}

	argv[0] = "php";
	argv[1] = helper;
	argv[2] = phpbb_root;
	for (i = 0; i < nargs; i++)
	{
		argv[3 + i] = args[i];
	}
	argv[3 + nargs] = NULL;

	return run_command(argv, out, out_size, err, err_size, p_status);
}

static int output_value(const char *out, const char *key, char *dst, size_t dst_len)
{
	const char *p = out;
	size_t key_len = strlen(key);

	if (dst_len == 0)
	{
		return 0;
	}
	dst[0] = '\0';

	while (*p != '\0')
	{
		const char *eol = strchr(p, '\n');

		if (strncmp(p, key, key_len) == 0 && p[key_len] == '=')
		{
			const char *v = p + key_len + 1;
			const char *end = eol != NULL ? eol : v + strlen(v);
			size_t len = (size_t)(end - v);

			while (len > 0 && (v[len - 1] == '\r' || v[len - 1] == ' ' || v[len - 1] == '\t'))
			{
				len--;
			}
			if (len >= dst_len)
			{
				len = dst_len - 1;
			}
			memcpy(dst, v, len);
			dst[len] = '\0';
			return 1;
		}
		if (eol == NULL)
		{
			break;
		}
		p = eol + 1;
	}

	return 0;
}

static int pick_free_port(void)
{
	int fd = socket(AF_INET, SOCK_STREAM, 0);
	struct sockaddr_in sin;
	socklen_t sin_len = sizeof(sin);
	int port = -1;

	if (fd < 0)
	{
		return -1;
	}

	memset(&sin, 0, sizeof(sin));
	sin.sin_family = AF_INET;
	sin.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
	sin.sin_port = 0;

	if (bind(fd, (const struct sockaddr *)&sin, sizeof(sin)) == 0 &&
		getsockname(fd, (struct sockaddr *)&sin, &sin_len) == 0)
	{
		port = (int)ntohs(sin.sin_port);
	}
	close(fd);

	return port;
}

static int connect_tcp(int port)
{
	int fd = socket(AF_INET, SOCK_STREAM, 0);
	struct sockaddr_in sin;

	if (fd < 0)
	{
		return -1;
	}

	memset(&sin, 0, sizeof(sin));
	sin.sin_family = AF_INET;
	sin.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
	sin.sin_port = htons((uint16_t)port);

	if (connect(fd, (const struct sockaddr *)&sin, sizeof(sin)) != 0)
	{
		close(fd);
		return -1;
	}

	return fd;
}

struct terminal
{
	int fd;
	unsigned char *buf;
	size_t len;
	unsigned char recent[TERM_RECENT_CAP];
	size_t recent_len;
	int eof;
};

static int term_open(struct terminal *t, int port)
{
	memset(t, 0, sizeof(*t));
	t->fd = connect_tcp(port);
	if (t->fd < 0)
	{
		return -1;
	}
	t->buf = malloc(TERM_BUF_CAP);
	if (t->buf == NULL)
	{
		close(t->fd);
		t->fd = -1;
		return -1;
	}

	return 0;
}

static void term_close(struct terminal *t)
{
	if (t->fd >= 0)
	{
		close(t->fd);
		t->fd = -1;
	}
	free(t->buf);
	t->buf = NULL;
	t->len = 0;
	t->recent_len = 0;
	t->eof = 0;
}

static void term_recent_append(struct terminal *t, const unsigned char *data, size_t len)
{
	if (len >= TERM_RECENT_CAP)
	{
		memcpy(t->recent, data + len - TERM_RECENT_CAP, TERM_RECENT_CAP);
		t->recent_len = TERM_RECENT_CAP;
		return;
	}
	if (t->recent_len + len > TERM_RECENT_CAP)
	{
		size_t drop = t->recent_len + len - TERM_RECENT_CAP;
		memmove(t->recent, t->recent + drop, t->recent_len - drop);
		t->recent_len -= drop;
	}
	memcpy(t->recent + t->recent_len, data, len);
	t->recent_len += len;
}

static void term_tail(const struct terminal *t, char *tail, size_t tail_size)
{
	char raw[2048];
	size_t recent_take;
	size_t buf_take;
	size_t len;
	size_t i;

	if (tail_size == 0)
	{
		return;
	}
	recent_take = t->recent_len < sizeof(raw) ? t->recent_len : sizeof(raw);
	buf_take = t->len < sizeof(raw) - recent_take ? t->len : sizeof(raw) - recent_take;
	if (buf_take < sizeof(raw) - recent_take)
	{
		// Prefer the newest bytes when the recent tail alone is shorter than the scratch buffer
		recent_take = t->recent_len < sizeof(raw) / 2 ? t->recent_len : sizeof(raw) / 2;
		buf_take = t->len < sizeof(raw) - recent_take ? t->len : sizeof(raw) - recent_take;
	}
	memcpy(raw, t->recent + t->recent_len - recent_take, recent_take);
	memcpy(raw + recent_take, t->buf + t->len - buf_take, buf_take);
	len = recent_take + buf_take;
	if (len >= tail_size)
	{
		memmove(raw, raw + len - (tail_size - 1), tail_size - 1);
		len = tail_size - 1;
	}
	for (i = 0; i < len; i++)
	{
		tail[i] = (raw[i] == '\n' || raw[i] == '\r') ? ' ' : raw[i];
	}
	tail[len] = '\0';
}

static void term_consume(struct terminal *t, size_t count)
{
	term_recent_append(t, t->buf, count);
	if (count < t->len)
	{
		memmove(t->buf, t->buf + count, t->len - count);
		t->len -= count;
	}
	else
	{
		t->len = 0;
	}
}

static int term_wait_marker(struct terminal *t, const char *marker, int timeout_ms)
{
	size_t marker_len = strlen(marker);
	long long deadline = monotonic_ms() + timeout_ms;

	for (;;)
	{
		size_t i;
		int found = 0;

		if (marker_len > 0 && t->len >= marker_len)
		{
			for (i = 0; i + marker_len <= t->len; i++)
			{
				if (memcmp(t->buf + i, marker, marker_len) == 0)
				{
					term_consume(t, i + marker_len);
					found = 1;
					break;
				}
			}
		}
		if (found)
		{
			return 1;
		}
		if (t->eof || monotonic_ms() >= deadline)
		{
			return 0;
		}

		{
			struct pollfd pfd;
			long long left = deadline - monotonic_ms();
			int poll_ms = (int)(left > 500 ? 500 : left);
			int ret;

			pfd.fd = t->fd;
			pfd.events = POLLIN;
			pfd.revents = 0;
			ret = poll(&pfd, 1, poll_ms > 0 ? poll_ms : 1);
			if (ret < 0)
			{
				if (errno == EINTR)
				{
					continue;
				}
				t->eof = 1;
				continue;
			}
			if (ret == 0)
			{
				continue;
			}

			{
				ssize_t n = recv(t->fd, t->buf + t->len, TERM_BUF_CAP - 1 - t->len, 0);

				if (n > 0)
				{
					t->len += (size_t)n;
					if (t->len > TERM_BUF_CAP - 4097)
					{
						size_t drop = t->len - 65536;

						memmove(t->buf, t->buf + drop, t->len - drop);
						t->len -= drop;
					}
				}
				else if (n == 0 || errno != EINTR)
				{
					t->eof = 1;
				}
			}
		}
	}
}

static int term_wait_eof(struct terminal *t, int timeout_ms)
{
	long long deadline = monotonic_ms() + timeout_ms;

	while (!t->eof && monotonic_ms() < deadline)
	{
		struct pollfd pfd;
		int ret;

		pfd.fd = t->fd;
		pfd.events = POLLIN;
		pfd.revents = 0;
		ret = poll(&pfd, 1, 200);
		if (ret < 0)
		{
			if (errno == EINTR)
			{
				continue;
			}
			break;
		}
		if (ret == 0)
		{
			continue;
		}
		{
			ssize_t n = recv(t->fd, t->buf + t->len, TERM_BUF_CAP - 1 - t->len, 0);

			if (n > 0)
			{
				t->len += (size_t)n;
				if (t->len > TERM_BUF_CAP - 4097)
				{
					size_t drop = t->len - 65536;

					memmove(t->buf, t->buf + drop, t->len - drop);
					t->len -= drop;
				}
			}
			else if (n == 0 || errno != EINTR)
			{
				t->eof = 1;
			}
		}
	}

	return t->eof;
}

static int term_step(struct terminal *t, const char *data, const char *marker, int timeout_ms,
					 const char *what)
{
	int ok;

	if (data != NULL)
	{
		sleep_ms(STEP_PAUSE_MS);
		if (write_all(t->fd, data, strlen(data)) != 0)
		{
			check_true(0, what);
			return 0;
		}
	}

	ok = term_wait_marker(t, marker, timeout_ms);
	check_true(ok, what);
	if (!ok)
	{
		char tail[600];

		term_tail(t, tail, sizeof(tail));
		printf("  missing [%s] on [%s]; tail=[%s]\n", marker, what, tail);
		fflush(stdout);
	}

	return ok;
}

static void term_send_pause(struct terminal *t, const char *data)
{
	sleep_ms(STEP_PAUSE_MS);
	(void)write_all(t->fd, data, strlen(data));
}

static pid_t spawn_bbsd(const char *bbsd_path, const char *out_path)
{
	pid_t pid = fork();

	if (pid != 0)
	{
		if (pid > 0)
		{
			(void)setpgid(pid, pid);
		}
		return pid;
	}

	(void)setpgid(0, 0);

	{
		int fd = open(out_path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
		int dn = open("/dev/null", O_RDONLY);

		if (fd >= 0)
		{
			(void)dup2(fd, STDOUT_FILENO);
			(void)dup2(fd, STDERR_FILENO);
			if (fd > 2)
			{
				close(fd);
			}
		}
		if (dn >= 0)
		{
			(void)dup2(dn, STDIN_FILENO);
			if (dn > 2)
			{
				close(dn);
			}
		}
	}

	execl(bbsd_path, bbsd_path, "-f", (char *)NULL);
	_exit(127);
}

static int wait_bbsd_ready(pid_t bbsd_pid, const char *log_path, const char *error_log_path,
						   int timeout_ms, int *p_exited)
{
	long long deadline = monotonic_ms() + timeout_ms;
	*p_exited = 0;

	while (monotonic_ms() < deadline)
	{
		int status;

		if (file_contains(log_path, "Listening at") &&
			file_contains(log_path, "phpBB initial snapshot loaded"))
		{
			return 1;
		}
		if (waitpid(bbsd_pid, &status, WNOHANG) == bbsd_pid)
		{
			*p_exited = 1;
			return 0;
		}
		if (file_contains(error_log_path, "Main process exit after startup failure"))
		{
			// Give waitpid() a moment to reap the exited daemon
			sleep_ms(100);
		}
		sleep_ms(100);
	}

	return 0;
}

static void stop_process(pid_t pid, int group)
{
	int status;
	long long deadline;
	int alive = 0;

	if (pid <= 0)
	{
		return;
	}

	if (waitpid(pid, &status, WNOHANG) == pid)
	{
		return;
	}

	if (group)
	{
		(void)kill(-pid, SIGTERM);
	}
	else
	{
		(void)kill(pid, SIGTERM);
	}

	deadline = monotonic_ms() + 10000;
	while (monotonic_ms() < deadline)
	{
		if (waitpid(pid, &status, WNOHANG) == pid)
		{
			return;
		}
		alive = 1;
		sleep_ms(50);
	}

	if (alive)
	{
		if (group)
		{
			(void)kill(-pid, SIGKILL);
		}
		else
		{
			(void)kill(pid, SIGKILL);
		}
		(void)waitpid(pid, &status, 0);
	}
}

static int find_source_file(const char *name, char *out, size_t out_len)
{
	char path[PATH_LEN_MAX];
	const char *srcdir = getenv("srcdir");

	snprintf(path, sizeof(path), "%s/data/%s", TOP_SRCDIR, name);
	if (access(path, R_OK) == 0)
	{
		snprintf(out, out_len, "%s", path);
		return 0;
	}
	if (srcdir != NULL)
	{
		snprintf(path, sizeof(path), "%s/../data/%s", srcdir, name);
		if (access(path, R_OK) == 0)
		{
			snprintf(out, out_len, "%s", path);
			return 0;
		}
	}
	snprintf(path, sizeof(path), "../data/%s", name);
	if (access(path, R_OK) == 0)
	{
		snprintf(out, out_len, "%s", path);
		return 0;
	}
	if (strcmp(name, "eula.txt") == 0)
	{
		return find_source_file("eula.txt.sample", out, out_len);
	}

	return -1;
}

static int find_source_path(const char *rel, char *out, size_t out_len)
{
	char path[PATH_LEN_MAX];
	const char *srcdir = getenv("srcdir");

	snprintf(path, sizeof(path), "%s/%s", TOP_SRCDIR, rel);
	if (access(path, R_OK) == 0)
	{
		snprintf(out, out_len, "%s", path);
		return 0;
	}
	if (srcdir != NULL)
	{
		snprintf(path, sizeof(path), "%s/%s", srcdir, rel);
		if (access(path, R_OK) == 0)
		{
			snprintf(out, out_len, "%s", path);
			return 0;
		}
	}
	snprintf(path, sizeof(path), "%s", rel);
	if (access(path, R_OK) == 0)
	{
		snprintf(out, out_len, "%s", path);
		return 0;
	}

	return -1;
}

static int canonical_path(const char *path, char *out, size_t out_len)
{
	char resolved[PATH_MAX];

	if (realpath(path, resolved) == NULL)
	{
		if (out_len > 0)
		{
			size_t len = strlen(path);
			if (len >= out_len)
			{
				len = out_len - 1;
			}
			memcpy(out, path, len);
			out[len] = '\0';
		}
		return -1;
	}
	if (out_len > 0)
	{
		size_t len = strlen(resolved);
		if (len >= out_len)
		{
			len = out_len - 1;
		}
		memcpy(out, resolved, len);
		out[len] = '\0';
	}
	return 0;
}

static int error_log_has_unexpected_error(const char *path)
{
	char *buf = read_file_all(path);
	const char *p;

	if (buf == NULL)
	{
		return 0;
	}

	p = buf;
	while (*p != '\0')
	{
		const char *eol = strchr(p, '\n');
		size_t len = eol != NULL ? (size_t)(eol - p) : strlen(p);
		char line[1024];

		if (len >= sizeof(line))
		{
			len = sizeof(line) - 1;
		}
		memcpy(line, p, len);
		line[len] = '\0';
		if (strstr(line, "[ERROR]") != NULL &&
			strstr(line, "Error loading SSH RSA key:") == NULL &&
			strstr(line, "Error loading SSH ECDSA key:") == NULL)
		{
			free(buf);
			return 1;
		}
		if (eol == NULL)
		{
			break;
		}
		p = eol + 1;
	}

	free(buf);
	return 0;
}

static int find_board_index(const char *menu_path, const char *target)
{
	char *buf = read_file_all(menu_path);
	const char *p;
	int in_board = 0;
	int index = 0;

	if (buf == NULL)
	{
		return -1;
	}

	p = buf;
	while (*p != '\0')
	{
		const char *eol = strchr(p, '\n');
		size_t len = eol != NULL ? (size_t)(eol - p) : strlen(p);
		char line[1024];
		char *s;
		char *end;

		if (len >= sizeof(line))
		{
			len = sizeof(line) - 1;
		}
		memcpy(line, p, len);
		line[len] = '\0';
		if (len > 0 && line[len - 1] == '\r')
		{
			line[len - 1] = '\0';
		}

		s = line;
		while (*s == ' ' || *s == '\t')
		{
			s++;
		}
		end = s + strlen(s);
		while (end > s && (end[-1] == ' ' || end[-1] == '\t'))
		{
			end--;
			*end = '\0';
		}

		if (strcmp(s, "%menu M_BOARD") == 0)
		{
			in_board = 1;
		}
		else if (in_board && strcmp(s, "%") == 0)
		{
			break;
		}
		else if (in_board && strncmp(s, "@LIST_SECTION", 13) == 0)
		{
			char *q1 = strchr(s, '"');
			char *q2 = q1 != NULL ? strchr(q1 + 1, '"') : NULL;

			if (q1 != NULL && q2 != NULL)
			{
				*q2 = '\0';
				if (strcmp(q1 + 1, target) == 0)
				{
					free(buf);
					return index;
				}
			}
			index++;
		}

		if (eol == NULL)
		{
			break;
		}
		p = eol + 1;
	}

	free(buf);
	return -1;
}

static int query_session_info(const char *helper, const char *phpbb_root, const char *state_file,
							  int *p_count, char *page, size_t page_len, char *browser,
							  size_t browser_len, char *session_id, size_t session_id_len)
{
	const char *args[3];
	char out[4096];
	char err[2048];
	char value[64];
	int status = -1;

	args[0] = "session_info";
	args[1] = state_file;
	if (call_helper(helper, phpbb_root, 2, args, out, sizeof(out), err, sizeof(err), &status) != 0)
	{
		if (err[0] != '\0')
		{
			printf("  helper session_info failed: [%s]\n", err);
			fflush(stdout);
		}
		*p_count = -1;
		return -1;
	}
	if (!output_value(out, "count", value, sizeof(value)))
	{
		*p_count = -1;
		return -1;
	}
	*p_count = atoi(value);
	if (page != NULL)
	{
		page[0] = '\0';
		if (!output_value(out, "session_page", page, page_len))
		{
			page[0] = '\0';
		}
	}
	if (browser != NULL)
	{
		browser[0] = '\0';
		if (!output_value(out, "session_browser", browser, browser_len))
		{
			browser[0] = '\0';
		}
	}
	if (session_id != NULL)
	{
		session_id[0] = '\0';
		if (!output_value(out, "session_id", session_id, session_id_len))
		{
			session_id[0] = '\0';
		}
	}

	return 0;
}

int main(int argc, char *argv[])
{
	const char *env_root = getenv("LBBS_PHPBB_ROOT");
	const char *env_worker = getenv("LBBS_PHPBB_WORKER");
	const char *test_user = getenv("LBBS_PHPBB_TEST_USER");
	const char *test_pass = getenv("LBBS_PHPBB_TEST_PASS");
	const char *env_uid = getenv("LBBS_PHPBB_TEST_UID");
	const char *env_forum = getenv("LBBS_PHPBB_TEST_FORUM");
	char sandbox[] = "/tmp/lbbs-e2e-phpbb-XXXXXX";
	char phpbb_root[PATH_LEN_MAX];
	char worker_path[PATH_LEN_MAX];
	char helper_path[PATH_LEN_MAX];
	char generator_path[PATH_LEN_MAX];
	char path_conf[PATH_LEN_MAX];
	char path_data[PATH_LEN_MAX];
	char path_var[PATH_LEN_MAX];
	char path_log[PATH_LEN_MAX];
	char path_bin[PATH_LEN_MAX];
	char path_tmp[PATH_LEN_MAX];
	char path_bbsd[PATH_LEN_MAX];
	char path_state[PATH_LEN_MAX];
	char path_menu[PATH_LEN_MAX];
	char path_bsd_log[PATH_LEN_MAX];
	char path_error_log[PATH_LEN_MAX];
	char path_out_log[PATH_LEN_MAX];
	char text[16384];
	char out[8192];
	char err[4096];
	char value[256];
	int bbsd_port = -1;
	pid_t bbsd_pid = -1;
	int client_open = 0;
	int have_sandbox = 0;
	int fixture_cleaned = 1;
	int ready = 0;
	int exit_ok = 1;
	int temp_forum_id = 0;
	char temp_sname[SECTION_NAME_MAX_LEN + 1];
	int board_index;
	int status = -1;
	int i;
	struct terminal term;

	(void)argc;
	(void)argv;

	memset(&term, 0, sizeof(term));
	term.fd = -1;

	if (env_root == NULL || env_worker == NULL || test_user == NULL || test_pass == NULL)
	{
		printf("SKIP: set LBBS_PHPBB_ROOT, LBBS_PHPBB_WORKER, LBBS_PHPBB_TEST_USER and "
			   "LBBS_PHPBB_TEST_PASS to run the phpBB e2e tier\n");
		return 0;
	}

	if (canonical_path(env_root, phpbb_root, sizeof(phpbb_root)) != 0)
	{
		printf("FAIL: cannot resolve LBBS_PHPBB_ROOT [%s]\n", env_root);
		return -1;
	}
	if (canonical_path(env_worker, worker_path, sizeof(worker_path)) != 0)
	{
		printf("FAIL: cannot resolve LBBS_PHPBB_WORKER [%s]\n", env_worker);
		return -1;
	}
	{
		char config_path[PATH_LEN_MAX];

		path_join(config_path, sizeof(config_path), phpbb_root, "config.php");
		if (access(config_path, R_OK) != 0)
		{
			printf("FAIL: phpBB config.php not found at [%s]\n", config_path);
			return -1;
		}
	}
	if (access(worker_path, R_OK) != 0)
	{
		printf("FAIL: phpBB worker not readable at [%s]\n", worker_path);
		return -1;
	}

	if (find_source_path("tests/e2e_phpbb_helper.php", helper_path, sizeof(helper_path)) != 0)
	{
		printf("FAIL: cannot find tests/e2e_phpbb_helper.php\n");
		return -1;
	}
	if (find_source_path("utils/bin/gen_section_menu_phpbb.php", generator_path, sizeof(generator_path)) != 0)
	{
		printf("FAIL: cannot find utils/bin/gen_section_menu_phpbb.php\n");
		return -1;
	}

	(void)setenv("LBBS_PHPBB_ROOT", phpbb_root, 1);
	(void)setenv("LBBS_PHPBB_WORKER", worker_path, 1);

	if (mkdtemp(sandbox) == NULL)
	{
		printf("FAIL: mkdtemp(): %d\n", errno);
		return -1;
	}
	have_sandbox = 1;

	path_join(path_conf, sizeof(path_conf), sandbox, "conf");
	path_join(path_data, sizeof(path_data), sandbox, "data");
	path_join(path_var, sizeof(path_var), sandbox, "var");
	path_join(path_log, sizeof(path_log), sandbox, "log");
	path_join(path_bin, sizeof(path_bin), sandbox, "bin");
	path_join(path_state, sizeof(path_state), sandbox, "state.json");
	path_join(path_menu, sizeof(path_menu), path_var, "menu_merged.conf");
	path_join(path_bsd_log, sizeof(path_bsd_log), path_log, "bbsd.log");
	path_join(path_error_log, sizeof(path_error_log), path_log, "error.log");
	path_join(path_out_log, sizeof(path_out_log), path_log, "out.log");

	if (mkdir(path_conf, 0755) != 0 || mkdir(path_data, 0755) != 0 || mkdir(path_var, 0755) != 0 ||
		mkdir(path_log, 0755) != 0 || mkdir(path_bin, 0755) != 0)
	{
		printf("FAIL: cannot create the sandbox directories: %d\n", errno);
		goto cleanup;
	}

	// Configuration files the daemon loads at startup
	path_join(path_tmp, sizeof(path_tmp), path_conf, "badwords.conf");
	if (write_text(path_tmp, "e2etestbad\n") != 0)
	{
		goto cleanup;
	}
	path_join(path_tmp, sizeof(path_tmp), path_conf, "deny_reg.conf");
	if (write_text(path_tmp, "^admin\n") != 0)
	{
		goto cleanup;
	}

	// Data files the daemon loads at startup
	{
		static const char *data_files[] = {
			"welcome.txt", "goodbye.txt", "eula.txt", "license.txt",
			"copyright.txt", "version.txt", "login_error.txt", "active_board.txt",
			"article_help.txt", "reader_help.txt", "user_help.txt", "mail_help.txt", "editor_help.txt"};
		char src[PATH_LEN_MAX];

		for (i = 0; i < (int)(sizeof(data_files) / sizeof(data_files[0])); i++)
		{
			if (find_source_file(data_files[i], src, sizeof(src)) != 0)
			{
				printf("FAIL: cannot find data/%s\n", data_files[i]);
				goto cleanup;
			}
			path_join(path_tmp, sizeof(path_tmp), path_data, data_files[i]);
			if (copy_file(src, path_tmp) != 0)
			{
				goto cleanup;
			}
		}
		{
			struct utimbuf eula_tm;

			path_join(path_tmp, sizeof(path_tmp), path_data, "eula.txt");
			eula_tm.actime = eula_tm.modtime = time(NULL) - 86400;
			if (utime(path_tmp, &eula_tm) != 0)
			{
				printf("FAIL: cannot backdate data/eula.txt: %d\n", errno);
				goto cleanup;
			}
		}
	}

	// SSH host key: net_server requires one even with the SSH port disabled
	{
		ssh_key key = NULL;

		path_join(path_tmp, sizeof(path_tmp), path_conf, "ssh_host_ed25519_key");
#if LIBSSH_VERSION_INT >= SSH_VERSION_INT(0, 12, 0)
		if (ssh_pki_generate_key(SSH_KEYTYPE_ED25519, NULL, &key) != SSH_OK ||
			ssh_pki_export_privkey_file(key, NULL, NULL, NULL, path_tmp) != SSH_OK)
#else
		if (ssh_pki_generate(SSH_KEYTYPE_ED25519, 0, &key) != SSH_OK ||
			ssh_pki_export_privkey_file(key, NULL, NULL, NULL, path_tmp) != SSH_OK)
#endif
		{
			printf("FAIL: cannot generate an SSH host key\n");
			if (key != NULL)
			{
				ssh_key_free(key);
			}
			goto cleanup;
		}
		ssh_key_free(key);
	}

	// bbsd binary
	path_join(path_bbsd, sizeof(path_bbsd), path_bin, "bbsd");
	{
		char resolved[PATH_MAX];
		int have_bbsd = 0;

		snprintf(path_tmp, sizeof(path_tmp), "%s/src/bbsd", TOP_BUILDDIR);
		if (access(path_tmp, X_OK) == 0 && realpath(path_tmp, resolved) != NULL)
		{
			have_bbsd = 1;
		}
		else if (access("../src/bbsd", X_OK) == 0 && realpath("../src/bbsd", resolved) != NULL)
		{
			have_bbsd = 1;
		}
		if (!have_bbsd)
		{
			printf("FAIL: cannot find the bbsd binary in the build tree\n");
			goto cleanup;
		}
		if (symlink(resolved, path_bbsd) != 0)
		{
			printf("FAIL: symlink(%s): %d\n", path_bbsd, errno);
			goto cleanup;
		}
	}

	// Fixture: temp forum/topic created through the real worker, with a state file for cleanup
	{
		const char *prepare_args[7];
		char uid_buf[32];
		char forum_buf[32];

		snprintf(uid_buf, sizeof(uid_buf), "%s", (env_uid != NULL && env_uid[0] != '\0') ? env_uid : "0");
		snprintf(forum_buf, sizeof(forum_buf), "%s",
				 (env_forum != NULL && env_forum[0] != '\0') ? env_forum : "2");
		prepare_args[0] = "prepare";
		prepare_args[1] = path_state;
		prepare_args[2] = worker_path;
		prepare_args[3] = uid_buf;
		prepare_args[4] = forum_buf;
		prepare_args[5] = "MCP Terminal E2E";
		prepare_args[6] = "MCP Terminal E2E root";

		if (call_helper(helper_path, phpbb_root, 7, prepare_args, out, sizeof(out), err, sizeof(err),
						&status) != 0)
		{
			printf("FAIL: fixture prepare failed (status %d): %s\n", status, err);
			check_true(0, "phpBB fixture prepare succeeds");
			goto cleanup;
		}
		if (!output_value(out, "ok", value, sizeof(value)) || strcmp(value, "1") != 0 ||
			!output_value(out, "forum_id", value, sizeof(value)))
		{
			printf("FAIL: unexpected prepare output: [%s]\n", out);
			check_true(0, "phpBB fixture prepare succeeds");
			goto cleanup;
		}
		temp_forum_id = atoi(value);
		check_true(temp_forum_id > 0, "phpBB fixture prepare creates a temp forum");
		if (temp_forum_id <= 0)
		{
			goto cleanup;
		}
		if (!output_value(out, "forum_name", temp_sname, sizeof(temp_sname)))
		{
			printf("FAIL: prepare output missing forum_name: [%s]\n", out);
			check_true(0, "phpBB fixture prepare reports the forum name");
			goto cleanup;
		}
		temp_sname[SECTION_NAME_MAX_LEN] = '\0';
	}

	// Generate the real phpBB menu; the temp forum must appear in M_BOARD
	{
		const char *gen_argv[4];

		gen_argv[0] = "php";
		gen_argv[1] = generator_path;
		gen_argv[2] = path_menu;
		gen_argv[3] = NULL;
		if (run_command(gen_argv, out, sizeof(out), err, sizeof(err), &status) != 0)
		{
			printf("FAIL: menu generator failed (status %d): %s\n", status, err);
			check_true(0, "phpBB menu generator succeeds");
			goto cleanup;
		}
		check_true(strstr(out, "Generated ") != NULL, "phpBB menu generator succeeds");
		{
			char *menu_text = read_file_all(path_menu);

			check_true(menu_text != NULL && strstr(menu_text, "@SEARCH_USER") != NULL &&
					   strstr(menu_text, "\"SearchUser\"") != NULL,
					   "generated M_TALK enables user search");
			check_true(menu_text != NULL && strstr(menu_text, "@LIST_FRIEND") != NULL &&
					   strstr(menu_text, "\"FriendList\"") != NULL,
					   "generated M_TALK enables friend list");
			free(menu_text);
		}
		{
			char top_text_path[PATH_LEN_MAX];
			char top_menu_path[PATH_LEN_MAX];
			char *top_text;
			char *top_menu;

			path_join(top_text_path, sizeof(top_text_path), path_var, "bbs_top.txt");
			path_join(top_menu_path, sizeof(top_menu_path), path_var, "bbs_top_menu.conf");
			top_text = read_file_all(top_text_path);
			top_menu = read_file_all(top_menu_path);
			check_true(top_text != NULL && strstr(top_text, "本站十大热门话题") != NULL,
					   "phpBB generator writes bbs_top.txt placeholder");
			check_true(top_menu != NULL && strstr(top_menu, "%menu M_TOP10") != NULL &&
					   strstr(top_menu, "%S_TOP10") != NULL,
					   "phpBB generator writes bbs_top_menu.conf placeholder");
			free(top_text);
			free(top_menu);
		}
	}
	board_index = find_board_index(path_menu, temp_sname);
	check_true(board_index >= 0, "M_BOARD lists the temporary phpBB forum");
	if (board_index < 0)
	{
		goto cleanup;
	}

	bbsd_port = pick_free_port();
	if (bbsd_port <= 0)
	{
		printf("FAIL: cannot pick a free port\n");
		goto cleanup;
	}

	snprintf(text, sizeof(text),
			 "bbs_id LBBS-phpbb-e2e\n"
			 "bbs_name phpBB-E2E\n"
			 "bbs_server 127.0.0.1\n"
			 "bbs_address 127.0.0.1\n"
			 "bbs_port %d\n"
			 "bbs_ssh_port 0\n"
			 "bbs_ws_port 0\n"
			 "bbs_editor_scroll_region 1\n"
			 "bbs_max_client 10\n"
			 "bbs_max_client_per_ip 10\n"
			 "bbs_start_dt 2026-01-01\n"
			 "bbs_sys_id 1\n"
			 "db_use_tls 0\n"
			 "db_host localhost\n"
			 "db_username unused\n"
			 "db_password unused\n"
			 "db_database unused\n"
			 "db_timezone +08:00\n"
			 "backend phpbb\n"
			 "phpbb_worker %s\n"
			 "phpbb_root %s\n"
			 "phpbb_batch_limit 200\n"
			 "section_list_load_interval 1\n",
			 bbsd_port, worker_path, phpbb_root);
	path_join(path_tmp, sizeof(path_tmp), path_conf, "bbsd.conf");
	if (write_text(path_tmp, text) != 0)
	{
		goto cleanup;
	}

	bbsd_pid = spawn_bbsd(path_bbsd, path_out_log);
	if (bbsd_pid < 0)
	{
		printf("FAIL: fork(bbsd): %d\n", errno);
		goto cleanup;
	}
	{
		int exited = 0;

		ready = wait_bbsd_ready(bbsd_pid, path_bsd_log, path_error_log, 30000, &exited);
		check_true(ready, "bbsd loads the phpBB snapshot and listens");
		if (!ready)
		{
			char out_head[2048];
			char err_head[2048];
			char log_head[2048];

			(void)read_file_head(path_out_log, out_head, sizeof(out_head));
			(void)read_file_head(path_error_log, err_head, sizeof(err_head));
			(void)read_file_head(path_bsd_log, log_head, sizeof(log_head));
			printf("  bbsd exited=%d, out=[%.600s], error=[%.600s], log=[%.600s]\n", exited, out_head,
				   err_head, log_head);
			goto cleanup;
		}
	}

	if (term_open(&term, bbsd_port) != 0)
	{
		check_true(0, "telnet client connects");
		goto cleanup;
	}
	client_open = 1;

	// Startup: charset, width mode, phpBB login with one wrong-password retry
	check_true(term_wait_marker(&term, "[U]: ", 8000), "charset selection prompt");
	term_step(&term, "U\r", "[V]: ", 5000, "UTF-8 selection");
	term_step(&term, "F\r", "请输入帐号", 5000, "fixed width selection");
	{
		char cmd[256];

		snprintf(cmd, sizeof(cmd), "%s\r", test_user);
		term_step(&term, cmd, "请输入密码", 5000, "phpBB username prompt");
	}
	term_step(&term, "wrong-password\r", "错误的用户名或密码", 5000, "wrong password is rejected");
	{
		char cmd[256];

		snprintf(cmd, sizeof(cmd), "%s\r", test_user);
		term_step(&term, cmd, "请输入密码", 5000, "retry username prompt");
		snprintf(cmd, sizeof(cmd), "%s\r", test_pass);
		term_step(&term, cmd, "按任意键继续", 10000, "correct password after retry logs in");
	}
	term_step(&term, " ", "离开 BBS站", 5000, "main menu");

	// The login session row must be the one LBBS creates for phpBB online tracking
	{
		int count = -1;
		char page[128];
		char browser[64];
		char session_id[128];
		long long deadline = monotonic_ms() + 5000;

		page[0] = '\0';
		browser[0] = '\0';
		session_id[0] = '\0';
		while (monotonic_ms() < deadline)
		{
			if (query_session_info(helper_path, phpbb_root, path_state, &count, page, sizeof(page),
								   browser, sizeof(browser), session_id, sizeof(session_id)) == 0 &&
				count >= 1)
			{
				break;
			}
			sleep_ms(100);
		}
		check_true(count == 1, "terminal login creates one phpBB LBBS session");
		if (count == 1)
		{
			check_true(strcmp(page, "index.php") == 0, "phpBB session page maps main menu to index.php");
			check_true(strcmp(browser, "LBBS") == 0, "phpBB terminal session uses LBBS browser marker");
		}
	}

	// The loader refreshes the online list on its 5 s timer
	sleep_ms(5500);

	// phpBB admin ACL maps to LBBS admin menu access
	term_send_pause(&term, "A");
	term_step(&term, "\r", "管理维护区", 5000, "admin menu");
	term_step(&term, NULL, "重载系统设置", 5000, "admin menu lists ReloadConf");
	term_step(&term, "\x1b[D", "离开 BBS站", 5000, "left returns from admin menu");

	// Talk menu: online and registered user lists from phpBB
	term_send_pause(&term, "T");
	term_step(&term, "\r", "谈天说地区", 5000, "talk menu");
	term_send_pause(&term, "O");
	term_step(&term, "\r", "[线上使用者]", 5000, "online user list");
	term_step(&term, NULL, test_user, 5000, "online user list shows the phpBB session");
	term_step(&term, NULL, "菜单选择", 5000, "online user list maps MENU action");
	term_step(&term, "\x1b[D", "谈天说地区", 5000, "left returns from online list");
	term_send_pause(&term, "U");
	term_step(&term, "\r", "[已注册用户]", 5000, "registered user list");
	term_step(&term, NULL, test_user, 5000, "registered user list shows the phpBB admin");
	term_step(&term, "s", "查找谁: ", 5000, "registered user search prompt");
	{
		char cmd[256];

		snprintf(cmd, sizeof(cmd), "%s\r", test_user);
		term_step(&term, cmd, "上站 [", 5000, "registered user search shows phpBB user detail");
	}
	term_step(&term, " ", "[已注册用户]", 5000, "user detail returns to the list");
	term_step(&term, "\x1b[D", "谈天说地区", 5000, "left returns from user list");
	term_step(&term, "\x1b[D", "离开 BBS站", 5000, "left returns to main menu");

	// Board list: navigate to the temp forum by its generated menu index, search the topic and read it
	term_send_pause(&term, "B");
	term_step(&term, "\r", "[版块列表]", 5000, "board list");
	term_send_pause(&term, "\x1b[H");
	for (i = 0; i < board_index; i++)
	{
		term_send_pause(&term, "\x1b[B");
	}
	{
		char marker[128];

		snprintf(marker, sizeof(marker), "讨论区 [%s]", temp_sname);
		term_step(&term, "\r", marker, 5000, "board list opens the temporary phpBB forum");
	}
	term_send_pause(&term, "\x1b[F");
	term_step(&term, "/", "↓搜寻标题: ", 5000, "section title search prompt");
	term_step(&term, "MCP Terminal E2E\r", "● MCP Terminal E2E", 5000,
			  "title search locates the phpBB topic");
	term_send_pause(&term, "F");
	term_step(&term, "\r", "MCP Terminal E2E root", 5000, "section list reads the phpBB article body");
	term_step(&term, "\x1b[D", "● MCP Terminal E2E", 5000, "left returns to the article list");
	term_step(&term, "\x1b[D", "[版块列表]", 5000, "left returns to board list");
	term_step(&term, "\x1b[D", "离开 BBS站", 5000, "left returns from board list");

	// Favorite list shows the article favorited above
	term_send_pause(&term, "F");
	term_step(&term, "\r", "我的收藏夹", 5000, "favorite menu");
	term_send_pause(&term, "T");
	term_step(&term, "\r", "[主题收藏]", 5000, "favorite list");
	term_step(&term, NULL, "MCP Terminal E2E", 5000, "favorite list shows the favorited phpBB topic");
	term_step(&term, "\x1b[D", "我的收藏夹", 5000, "left returns from favorite list");
	term_step(&term, "\x1b[D", "离开 BBS站", 5000, "left returns from favorite menu");

	// Logout: the phpBB LBBS session row must be removed by the worker's offline action
	term_send_pause(&term, "G");
	term_step(&term, "\r", "按任意键继续", 5000, "goodbye notice");
	term_send_pause(&term, " ");
	check_true(term_wait_eof(&term, 10000), "terminal socket closes after logout");
	term_close(&term);
	client_open = 0;

	{
		int count = -1;
		long long deadline = monotonic_ms() + 5000;

		while (monotonic_ms() < deadline)
		{
			if (query_session_info(helper_path, phpbb_root, path_state, &count, NULL, 0, NULL, 0, NULL, 0) == 0 &&
				count == 0)
			{
				break;
			}
			sleep_ms(100);
		}
		check_true(count == 0, "logout deletes the phpBB LBBS session row");
	}

	{
		const char *args[2];
		int count = -1;

		args[0] = "bookmark_count";
		args[1] = path_state;
		if (call_helper(helper_path, phpbb_root, 2, args, out, sizeof(out), err, sizeof(err), &status) == 0 &&
			output_value(out, "count", value, sizeof(value)))
		{
			count = atoi(value);
		}
		else if (err[0] != '\0')
		{
			printf("  helper bookmark_count failed: [%s]\n", err);
			fflush(stdout);
		}
		check_true(count == 1, "terminal favorite saves the phpBB bookmark");
	}

	check_true(file_contains(path_bsd_log, "phpBB initial snapshot loaded"),
			   "bbsd log records the phpBB initial snapshot");
	check_true(!error_log_has_unexpected_error(path_error_log),
			   "bbsd error log has no unexpected errors during the phpBB E2E");
	if (error_log_has_unexpected_error(path_error_log))
	{
		char err_tail[1200];

		if (read_file_head(path_error_log, err_tail, sizeof(err_tail)) == 0)
		{
			printf("  error log head=[%.1000s]\n", err_tail);
			fflush(stdout);
		}
	}

	goto cleanup;

cleanup:
	if (client_open)
	{
		term_close(&term);
	}
	if (bbsd_pid > 0)
	{
		stop_process(bbsd_pid, 1);
	}
	if (have_sandbox)
	{
		if (access(path_state, F_OK) == 0)
		{
			const char *args[2];

			args[0] = "cleanup";
			args[1] = path_state;
			if (call_helper(helper_path, phpbb_root, 2, args, out, sizeof(out), err, sizeof(err), &status) != 0)
			{
				fixture_cleaned = 0;
				printf("FAIL: phpBB fixture cleanup failed (status %d): %s\n", status, err);
				printf("  state preserved at %s\n", path_state);
				check_true(0, "phpBB fixture cleanup succeeds");
			}
			else
			{
				check_true(1, "phpBB fixture cleanup succeeds");
			}
		}

		if (fixture_cleaned)
		{
			pid_t rm_pid = fork();

			if (rm_pid == 0)
			{
				execl("/bin/rm", "rm", "-rf", "--", sandbox, (char *)NULL);
				_exit(127);
			}
			if (rm_pid > 0)
			{
				(void)waitpid(rm_pid, NULL, 0);
			}
		}
	}

	exit_ok = (failed_count == 0);
	if (exit_ok)
	{
		printf("e2e_phpbb: %d of %d checks passed\n", check_count - failed_count, check_count);
	}
	else
	{
		printf("e2e_phpbb: FAILED %d of %d checks\n", failed_count, check_count);
	}

	return exit_ok ? 0 : -1;
}
