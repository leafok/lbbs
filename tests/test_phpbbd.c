/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * test_phpbbd
 *   - integration tester for the shared phpBB worker daemon (phpbbd) using a
 *     fake persistent worker and a temporary installation tree
 *
 * Copyright (C) 2004-2005, 2025-2027  Ling YE <leaflet@leafok.com>
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "backend_phpbb_client.h"
#include "bbs.h"
#include "log.h"
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdarg.h>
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

#ifndef TOP_BUILDDIR
#define TOP_BUILDDIR ".."
#endif

char BBS_phpbb_worker[BBS_backend_path_max_len];
char BBS_phpbb_root[BBS_backend_path_max_len];
char BBS_phpbb_daemon[BBS_backend_path_max_len];
int BBS_phpbb_worker_count = BBS_phpbb_worker_count_default;

#define RESPONSE_CAP (512 * 1024)
#define PATH_CAP 1024

static int check_count = 0;
static int failed_count = 0;

static char root_dir[PATH_CAP];
static char bin_dir[PATH_CAP];
static char bin_path[PATH_CAP];
static char conf_dir[PATH_CAP];
static char log_dir[PATH_CAP];
static char var_dir[PATH_CAP];
static char conf_path[PATH_CAP];
static char config_php_path[PATH_CAP];
static char worker_path[PATH_CAP];
static char worker_log_path[PATH_CAP];
static char socket_path[PATH_CAP];
static char error_log_path[PATH_CAP];
static char daemon_out_path[PATH_CAP];
static char alt_conf_dir[PATH_CAP];
static char alt_conf_path[PATH_CAP];
static char alt_var_dir[PATH_CAP];
static char alt_log_dir[PATH_CAP];
static char alt_info_path[PATH_CAP];
static char alt_error_path[PATH_CAP];

static char config_text[PATH_CAP * 5];

static pid_t daemon_pid = -1;

static char resp1[RESPONSE_CAP];
static char resp2[RESPONSE_CAP];
static char resp3[RESPONSE_CAP];
static char resp4[RESPONSE_CAP];

static void check_int(long actual, long expected, const char *what)
{
	check_count++;
	if (actual != expected)
	{
		failed_count++;
		printf("FAILED: %s = %ld, expected %ld\n", what, actual, expected);
	}
}

static void check_true(int cond, const char *what)
{
	check_count++;
	if (!cond)
	{
		failed_count++;
		printf("FAILED: %s\n", what);
	}
}

static void check_contains(const char *hay, const char *needle, const char *what)
{
	check_count++;
	if (hay == NULL || strstr(hay, needle) == NULL)
	{
		failed_count++;
		printf("FAILED: %s: response does not contain [%s]\n", what, needle);
	}
}

static void make_path(char *dst, size_t cap, const char *dir, const char *name)
{
	int n = snprintf(dst, cap, "%s/%s", dir, name);

	if (n < 0 || (size_t)n >= cap)
	{
		fprintf(stderr, "path too long: %s/%s\n", dir, name);
		exit(2);
	}
}

static void ensure_dir(const char *path)
{
	if (mkdir(path, 0700) != 0)
	{
		fprintf(stderr, "mkdir(%s) failed: %s\n", path, strerror(errno));
		exit(2);
	}
}

int log_printf(enum log_level_t log_level, const char *app_file, int app_line, const char *format, ...)
{
	(void)log_level;
	(void)app_file;
	(void)app_line;
	(void)format;
	return 0;
}

static int write_worker_script(const char *path, const char *log_path)
{
	FILE *fp = fopen(path, "w");

	if (fp == NULL)
	{
		return -1;
	}
	fprintf(fp, "#!/bin/sh\nLOG=\"%s\"\n", log_path);
	fputs("printf 'START %s\\n' \"$$\" >> \"$LOG\"\n", fp);
	fputs("while IFS= read -r line; do\n", fp);
	fputs("  printf 'REQ %s %s\\n' \"$$\" \"$line\" >> \"$LOG\"\n", fp);
	fputs("  case \"$line\" in\n", fp);
	fputs("    *'\"action\":\"ping\"'*)\n", fp);
	fputs("      printf '{\"type\":\"end\",\"ok\":true,\"worker_version\":\"1.2.3\",\"pid\":%s}\\n' \"$$\"\n",
		  fp);
	fputs("      ;;\n", fp);
	fputs("    *'\"action\":\"slow\"'*)\n", fp);
	fputs("      sleep 0.6\n", fp);
	fputs("      printf '{\"type\":\"end\",\"ok\":true,\"pid\":%s}\\n' \"$$\"\n", fp);
	fputs("      ;;\n", fp);
	fputs("    *'\"action\":\"slowA\"'*)\n", fp);
	fputs("      sleep 0.3\n", fp);
	fputs("      printf '{\"type\":\"end\",\"ok\":true,\"pid\":%s}\\n' \"$$\"\n", fp);
	fputs("      ;;\n", fp);
	fputs("    *'\"action\":\"slowB\"'*)\n", fp);
	fputs("      sleep 0.9\n", fp);
	fputs("      printf '{\"type\":\"end\",\"ok\":true,\"pid\":%s}\\n' \"$$\"\n", fp);
	fputs("      ;;\n", fp);
	fputs("    *'\"action\":\"queueC\"'*)\n", fp);
	fputs("      printf '{\"type\":\"end\",\"ok\":true,\"id\":\"C\",\"pid\":%s}\\n' \"$$\"\n", fp);
	fputs("      ;;\n", fp);
	fputs("    *'\"action\":\"queueD\"'*)\n", fp);
	fputs("      printf '{\"type\":\"end\",\"ok\":true,\"id\":\"D\",\"pid\":%s}\\n' \"$$\"\n", fp);
	fputs("      ;;\n", fp);
	fputs("    *'\"action\":\"crash\"'*)\n", fp);
	fputs("      printf 'CRASH %s\\n' \"$$\" >> \"$LOG\"\n", fp);
	fputs("      exit 7\n", fp);
	fputs("      ;;\n", fp);
	fputs("    *'\"action\":\"hang\"'*)\n", fp);
	fputs("      sleep 30\n", fp);
	fputs("      printf '{\"type\":\"end\",\"ok\":true}\\n'\n", fp);
	fputs("      ;;\n", fp);
	fputs("    *'\"action\":\"stderr\"'*)\n", fp);
	fputs("      printf 'fake worker stderr marker\\n' >&2\n", fp);
	fputs("      printf '{\"type\":\"end\",\"ok\":true}\\n'\n", fp);
	fputs("      ;;\n", fp);
	fputs("    *'\"action\":\"bulk\"'*)\n", fp);
	fputs("      PAD=$(printf '%01000d' 0)\n", fp);
	fputs("      i=0\n", fp);
	fputs("      while [ \"$i\" -lt 300 ]; do\n", fp);
	fputs("        printf '{\"type\":\"bulk\",\"i\":%d,\"pad\":\"%s\"}\\n' \"$i\" \"$PAD\"\n", fp);
	fputs("        i=$((i+1))\n", fp);
	fputs("      done\n", fp);
	fputs("      printf '{\"type\":\"end\",\"ok\":true,\"count\":300}\\n'\n", fp);
	fputs("      ;;\n", fp);
	fputs("    *'\"action\":\"snapshot\"'*)\n", fp);
	fputs("      printf '%s\\n' '{\"type\":\"article\",\"article_id\":10,\"thread_id\":10,\"board_id\":2,"
		  "\"parent_post_id\":10,\"change_id\":0,\"sub_dt\":1700000000,\"poster_id\":7,\"visible\":1,"
		  "\"lock\":0,\"ontop\":0,\"transship\":0,\"post_visibility\":1,\"topic_visibility\":1,"
		  "\"action\":\"\",\"entity\":\"post\",\"revision\":\"r1\",\"title\":\"Hello\",\"author\":\"bob\","
		  "\"sub_ip\":\"1.2.3.4\",\"bbcode_uid\":\"u1\",\"content\":\"line1\\nline2 \\\"q\\\" \\u4e2d\"}'\n",
		  fp);
	fputs("      printf '{\"type\":\"end\",\"ok\":true,\"next_cursor\":\"101\",\"has_more\":0,\"count\":1,"
		  "\"pid\":%s}\\n' \"$$\"\n",
		  fp);
	fputs("      ;;\n", fp);
	fputs("    *)\n", fp);
	fputs("      printf '{\"type\":\"end\",\"ok\":false,\"error\":\"unknown_action\","
		  "\"error_message\":\"unexpected\"}\\n'\n",
		  fp);
	fputs("      ;;\n", fp);
	fputs("  esac\n", fp);
	fputs("done\n", fp);
	fclose(fp);
	return chmod(path, 0700);
}

static int write_text_file(const char *path, const char *text)
{
	FILE *fp = fopen(path, "w");

	if (fp == NULL)
	{
		return -1;
	}
	fputs(text, fp);
	return fclose(fp);
}

static int read_file(const char *path, char *buf, size_t cap, size_t *p_len)
{
	FILE *fp = fopen(path, "r");
	size_t n;

	if (fp == NULL)
	{
		if (p_len != NULL)
		{
			*p_len = 0;
		}
		if (cap > 0)
		{
			buf[0] = '\0';
		}
		return -1;
	}
	n = fread(buf, 1, cap - 1, fp);
	buf[n] = '\0';
	fclose(fp);
	if (p_len != NULL)
	{
		*p_len = n;
	}
	return 0;
}

static int count_starts(const char *log_buf, long *p_pids, int max_pids)
{
	const char *p = log_buf;
	int count = 0;

	while ((p = strstr(p, "START ")) != NULL)
	{
		p += 6;
		if (count < max_pids)
		{
			p_pids[count] = strtol(p, NULL, 10);
		}
		count++;
	}
	return count;
}

static int file_has_new_start(void)
{
	char buf[32768];
	long pids[32];

	if (read_file(worker_log_path, buf, sizeof(buf), NULL) != 0)
	{
		return 0;
	}
	return count_starts(buf, pids, 32);
}

static void wait_for_start_count(int expected)
{
	int i;

	for (i = 0; i < 60; i++)
	{
		if (file_has_new_start() >= expected)
		{
			return;
		}
		usleep(50000);
	}
}

static int count_substr(const char *hay, const char *needle)
{
	const char *p = hay;
	size_t nlen = strlen(needle);
	int count = 0;

	while (nlen > 0 && (p = strstr(p, needle)) != NULL)
	{
		count++;
		p += nlen;
	}
	return count;
}

static int wait_file_contains(const char *path, const char *needle, int timeout_ms)
{
	int waited = 0;

	while (waited <= timeout_ms)
	{
		char buf[32768];

		read_file(path, buf, sizeof(buf), NULL);
		if (strstr(buf, needle) != NULL)
		{
			return 0;
		}
		usleep(50000);
		waited += 50;
	}
	return -1;
}

static int wait_file_occurrences(const char *path, const char *needle, int expected, int timeout_ms)
{
	int waited = 0;

	while (waited <= timeout_ms)
	{
		char buf[32768];

		read_file(path, buf, sizeof(buf), NULL);
		if (count_substr(buf, needle) >= expected)
		{
			return 0;
		}
		usleep(50000);
		waited += 50;
	}
	return -1;
}

static int connect_socket(const char *path)
{
	struct sockaddr_un addr;
	size_t path_len = strlen(path);
	int fd;

	if (path_len >= sizeof(addr.sun_path))
	{
		return -1;
	}
	fd = socket(AF_UNIX, SOCK_STREAM, 0);
	if (fd < 0)
	{
		return -1;
	}
	memset(&addr, 0, sizeof(addr));
	addr.sun_family = AF_UNIX;
	memcpy(addr.sun_path, path, path_len + 1);
	while (connect(fd, (const struct sockaddr *)&addr, sizeof(addr)) != 0)
	{
		if (errno == EINTR)
		{
			continue;
		}
		close(fd);
		return -1;
	}
	return fd;
}

static int send_all_fd(int fd, const char *buf, size_t len)
{
	size_t off = 0;

	while (off < len)
	{
		ssize_t n = send(fd, buf + off, len - off, MSG_NOSIGNAL);

		if (n > 0)
		{
			off += (size_t)n;
			continue;
		}
		if (n < 0 && errno == EINTR)
		{
			continue;
		}
		return -1;
	}
	return 0;
}

static int send_request_fd(int fd, const char *req)
{
	char line[512];
	int n = snprintf(line, sizeof(line), "%s\n", req);

	if (n < 0 || (size_t)n >= sizeof(line))
	{
		return -1;
	}
	return send_all_fd(fd, line, (size_t)n);
}

static int open_request(const char *req)
{
	int fd = connect_socket(socket_path);

	if (fd < 0)
	{
		return -1;
	}
	if (send_request_fd(fd, req) != 0)
	{
		close(fd);
		return -1;
	}
	return fd;
}

static int recv_all_fd(int fd, char *buf, size_t cap, size_t *p_len)
{
	size_t total = 0;

	for (;;)
	{
		struct pollfd pfd;
		int pr;
		ssize_t n;

		pfd.fd = fd;
		pfd.events = POLLIN;
		pfd.revents = 0;
		pr = poll(&pfd, 1, 10000);
		if (pr < 0)
		{
			if (errno == EINTR)
			{
				continue;
			}
			buf[total] = '\0';
			*p_len = total;
			return -1;
		}
		if (pr == 0)
		{
			buf[total] = '\0';
			*p_len = total;
			return -1;
		}
		n = recv(fd, buf + total, cap - 1 - total, 0);
		if (n < 0)
		{
			if (errno == EINTR)
			{
				continue;
			}
			buf[total] = '\0';
			*p_len = total;
			return -1;
		}
		if (n == 0)
		{
			break;
		}
		total += (size_t)n;
		if (total + 1 >= cap)
		{
			buf[total] = '\0';
			*p_len = total;
			return -1;
		}
	}
	buf[total] = '\0';
	*p_len = total;
	return 0;
}

static int read_response_fd(int fd, char *buf, size_t cap, size_t *p_len)
{
	int ret = recv_all_fd(fd, buf, cap, p_len);

	close(fd);
	return ret;
}

static int raw_request(const char *req, char *buf, size_t cap, size_t *p_len)
{
	int fd = open_request(req);

	if (fd < 0)
	{
		buf[0] = '\0';
		if (p_len != NULL)
		{
			*p_len = 0;
		}
		return -1;
	}
	return read_response_fd(fd, buf, cap, p_len);
}

static long parse_pid(const char *resp)
{
	const char *p = strstr(resp, "\"pid\":");

	if (p == NULL)
	{
		return -1;
	}
	return strtol(p + 6, NULL, 10);
}

static int start_daemon_with_args(const char *const *extra, int nextra)
{
	pid_t pid;
	char *argvv[16];
	int k = 0;
	int i;

	if (nextra > 12)
	{
		return -1;
	}
	pid = fork();
	if (pid < 0)
	{
		return -1;
	}
	if (pid == 0)
	{
		int out_fd = open(daemon_out_path, O_WRONLY | O_CREAT | O_TRUNC, 0600);

		if (out_fd >= 0)
		{
			(void)dup2(out_fd, STDOUT_FILENO);
			(void)dup2(out_fd, STDERR_FILENO);
			if (out_fd > STDERR_FILENO)
			{
				close(out_fd);
			}
		}
		(void)setenv("LBBS_PHP_CLI", "/bin/sh", 1);
		argvv[k++] = bin_path;
		argvv[k++] = "-f";
		for (i = 0; i < nextra; i++)
		{
			argvv[k++] = (char *)extra[i];
		}
		argvv[k] = NULL;
		execv(bin_path, argvv);
		_exit(127);
	}
	daemon_pid = pid;
	return 0;
}

static int start_daemon(void)
{
	return start_daemon_with_args(NULL, 0);
}

// One short-lived invocation for the argument-parsing cases: the daemons exit before touching the socket
static int run_cli(const char *const *args, int nargs, char *out, size_t outsz)
{
	pid_t pid;
	char *argvv[8];
	char cli_out[PATH_CAP];
	int k = 0;
	int i;
	int status;

	if (nargs > 6)
	{
		return -1;
	}
	make_path(cli_out, sizeof(cli_out), root_dir, "cli.out");
	pid = fork();
	if (pid < 0)
	{
		return -1;
	}
	if (pid == 0)
	{
		int fd = open(cli_out, O_WRONLY | O_CREAT | O_TRUNC, 0600);

		if (fd >= 0)
		{
			(void)dup2(fd, STDOUT_FILENO);
			(void)dup2(fd, STDERR_FILENO);
			if (fd > STDERR_FILENO)
			{
				close(fd);
			}
		}
		(void)setenv("LBBS_PHP_CLI", "/bin/sh", 1);
		argvv[k++] = bin_path;
		for (i = 0; i < nargs; i++)
		{
			argvv[k++] = (char *)args[i];
		}
		argvv[k] = NULL;
		execv(bin_path, argvv);
		_exit(127);
	}
	while (waitpid(pid, &status, 0) < 0 && errno == EINTR)
	{
	}
	read_file(cli_out, out, outsz, NULL);
	unlink(cli_out);

	return WEXITSTATUS(status);
}

static int wait_daemon_ready(void)
{
	int i;

	for (i = 0; i < 100; i++)
	{
		int fd;
		pid_t r = waitpid(daemon_pid, NULL, WNOHANG);

		if (r == daemon_pid)
		{
			daemon_pid = -1;
			return -1;
		}
		fd = connect_socket(socket_path);
		if (fd >= 0)
		{
			close(fd);
			return 0;
		}
		usleep(50000);
	}
	return -1;
}

static int stop_daemon(int graceful)
{
	int i;
	int reaped = 0;

	if (daemon_pid <= 0)
	{
		return -1;
	}
	if (kill(daemon_pid, graceful ? SIGTERM : SIGKILL) != 0)
	{
		return -1;
	}
	for (i = 0; i < 120; i++)
	{
		pid_t r = waitpid(daemon_pid, NULL, WNOHANG);

		if (r == daemon_pid || (r < 0 && errno == ECHILD))
		{
			reaped = 1;
			break;
		}
		usleep(50000);
	}
	if (!reaped)
	{
		(void)kill(daemon_pid, SIGKILL);
		while (waitpid(daemon_pid, NULL, 0) < 0 && errno == EINTR)
		{
		}
	}
	daemon_pid = -1;
	return reaped ? 0 : -1;
}

typedef struct article_collect_t
{
	int count;
	char title[256];
	char content[256];
} ARTICLE_COLLECT;

static int collect_article_cb(void *ctx, const BBS_BACKEND_ARTICLE *article)
{
	ARTICLE_COLLECT *out = ctx;

	out->count++;
	snprintf(out->title, sizeof(out->title), "%s", article->title);
	snprintf(out->content, sizeof(out->content), "%s",
			 article->content != NULL ? article->content : "");
	return 0;
}

static int abort_article_cb(void *ctx, const BBS_BACKEND_ARTICLE *article)
{
	(void)ctx;
	(void)article;
	return 1;
}

static void test_raw_protocol(void)
{
	char buf[4096];
	size_t len;
	long pid1;
	long pid2;
	int fd;
	int n;

	printf("Testing #1: sequential requests reuse the persistent worker ...\n");
	check_int(raw_request("{\"action\":\"ping\"}", resp1, sizeof(resp1), &len), 0, "first ping");
	check_contains(resp1, "\"ok\":true", "first ping ok");
	check_contains(resp1, "\"worker_version\":\"1.2.3\"", "first ping payload");
	pid1 = parse_pid(resp1);
	check_int(pid1 > 0, 1, "first ping has worker pid");
	check_int(raw_request("{\"action\":\"ping\"}", resp2, sizeof(resp2), &len), 0, "second ping");
	pid2 = parse_pid(resp2);
	check_int(pid2, pid1, "sequential pings reuse one worker process");

	printf("Testing #2: request split across writes ...\n");
	fd = connect_socket(socket_path);
	check_int(fd >= 0, 1, "connect for split request");
	if (fd >= 0)
	{
		const char *part1 = "{\"action\":";
		const char *part2 = "\"ping\"}\n";

		check_int(send_all_fd(fd, part1, strlen(part1)), 0, "send request prefix");
		usleep(80000);
		check_int(send_all_fd(fd, part2, strlen(part2)), 0, "send request suffix");
		check_int(read_response_fd(fd, buf, sizeof(buf), &len), 0, "read split request response");
		check_contains(buf, "\"ok\":true", "split request ok");
		check_int(parse_pid(buf), pid1, "split request reused idle worker");
	}

	printf("Testing #3: two workers serve concurrent requests ...\n");
	{
		int fd_a = open_request("{\"action\":\"slow\"}");
		int fd_b = open_request("{\"action\":\"slow\"}");
		long pid_a;
		long pid_b;

		check_int(fd_a >= 0, 1, "open slow request A");
		check_int(fd_b >= 0, 1, "open slow request B");
		if (fd_a >= 0 && fd_b >= 0)
		{
			check_int(read_response_fd(fd_a, resp1, sizeof(resp1), &len), 0, "response A");
			check_int(read_response_fd(fd_b, resp2, sizeof(resp2), &len), 0, "response B");
			check_contains(resp1, "\"ok\":true", "slow A ok");
			check_contains(resp2, "\"ok\":true", "slow B ok");
			pid_a = parse_pid(resp1);
			pid_b = parse_pid(resp2);
			check_int(pid_a > 0 && pid_b > 0, 1, "slow responses have worker pids");
			check_int(pid_a != pid_b, 1, "concurrent slow requests use different workers");
		}
		else
		{
			if (fd_a >= 0)
				close(fd_a);
			if (fd_b >= 0)
				close(fd_b);
		}
	}

	printf("Testing #4: waiting clients are served in FIFO order ...\n");
	{
		int fd_a;
		int fd_b;
		int fd_c;
		int fd_d;
		const char *pos_c;
		const char *pos_d;

		check_int(write_text_file(worker_log_path, ""), 0, "clear worker log");
		fd_a = open_request("{\"action\":\"slowA\"}");
		fd_b = open_request("{\"action\":\"slowB\"}");
		check_int(wait_file_occurrences(worker_log_path, "\"action\":\"slowA\"", 1, 2000), 0,
				  "slow request A dispatched");
		check_int(wait_file_occurrences(worker_log_path, "\"action\":\"slowB\"", 1, 2000), 0,
				  "slow request B dispatched");
		fd_c = open_request("{\"action\":\"queueC\"}");
		usleep(100000);
		fd_d = open_request("{\"action\":\"queueD\"}");
		check_int(fd_a >= 0 && fd_b >= 0 && fd_c >= 0 && fd_d >= 0, 1, "open queue test sockets");
		if (fd_a >= 0)
		{
			check_int(read_response_fd(fd_a, resp1, sizeof(resp1), &len), 0, "queue slow A response");
		}
		if (fd_b >= 0)
		{
			check_int(read_response_fd(fd_b, resp2, sizeof(resp2), &len), 0, "queue slow B response");
		}
		if (fd_c >= 0)
		{
			check_int(read_response_fd(fd_c, resp3, sizeof(resp3), &len), 0, "queue C response");
			check_contains(resp3, "\"id\":\"C\"", "queue C served");
		}
		if (fd_d >= 0)
		{
			check_int(read_response_fd(fd_d, resp4, sizeof(resp4), &len), 0, "queue D response");
			check_contains(resp4, "\"id\":\"D\"", "queue D served");
		}
		read_file(worker_log_path, buf, sizeof(buf), NULL);
		pos_c = strstr(buf, "\"action\":\"queueC\"");
		pos_d = strstr(buf, "\"action\":\"queueD\"");
		check_true(pos_c != NULL && pos_d != NULL, "queued requests reached workers");
		if (pos_c != NULL && pos_d != NULL)
		{
			check_true(pos_c < pos_d, "queueC dispatched before queueD");
		}
	}

	printf("Testing #5: large worker output and backpressure ...\n");
	check_int(raw_request("{\"action\":\"bulk\"}", resp1, sizeof(resp1), &len), 0, "bulk request");
	check_true(len > 300000, "bulk response is larger than the backpressure high water mark");
	check_contains(resp1, "\"type\":\"end\",\"ok\":true,\"count\":300", "bulk end record");
	n = 0;
	{
		const char *p = resp1;
		while ((p = strstr(p, "{\"type\":\"bulk\",")) != NULL)
		{
			n++;
			p++;
		}
	}
	check_int(n, 300, "all bulk records streamed");
	check_int(raw_request("{\"action\":\"ping\"}", resp2, sizeof(resp2), &len), 0, "ping after bulk");
	check_contains(resp2, "\"ok\":true", "ping works after bulk");

	printf("Testing #6: worker stderr is captured in the daemon error log ...\n");
	check_int(raw_request("{\"action\":\"stderr\"}", resp1, sizeof(resp1), &len), 0, "stderr request");
	check_contains(resp1, "\"ok\":true", "stderr request ok");
	check_int(wait_file_contains(error_log_path, "fake worker stderr marker", 2000), 0,
			  "worker stderr logged");
	check_int(wait_file_contains(error_log_path, "phpBB worker[", 2000), 0,
			  "worker stderr log identifies the worker slot");

	printf("Testing #7: worker crash reports an error and the pool respawns ...\n");
	{
		int starts_before = file_has_new_start();

		check_int(raw_request("{\"action\":\"crash\"}", resp1, sizeof(resp1), &len), 0,
				  "crash request gets an end record");
		check_contains(resp1, "\"ok\":false", "crash reports failure");
		check_contains(resp1, "\"error\":\"worker_exit\"", "crash reports worker_exit");
		wait_for_start_count(starts_before + 1);
		check_int(file_has_new_start(), starts_before + 1, "crashed worker is respawned");
		check_int(raw_request("{\"action\":\"ping\"}", resp2, sizeof(resp2), &len), 0,
				  "ping after crash respawn");
		check_contains(resp2, "\"ok\":true", "respawned worker answers ping");
	}

	printf("Testing #8: disconnecting a client kills its busy worker ...\n");
	{
		int starts_before = file_has_new_start();
		long target_pid;

		check_int(raw_request("{\"action\":\"ping\"}", resp1, sizeof(resp1), &len), 0,
				  "ping before hang");
		target_pid = parse_pid(resp1);
		check_int(target_pid > 0, 1, "hang target worker pid");
		fd = open_request("{\"action\":\"hang\"}");
		check_int(fd >= 0, 1, "open hanging request");
		if (fd >= 0)
		{
			check_int(wait_file_contains(worker_log_path, "\"action\":\"hang\"", 2000), 0,
					  "hanging request dispatched");
			close(fd);
		}
		wait_for_start_count(starts_before + 1);
		check_int(file_has_new_start(), starts_before + 1, "worker killed on client disconnect is respawned");
		check_int(raw_request("{\"action\":\"ping\"}", resp2, sizeof(resp2), &len), 0, "ping after hang");
		check_contains(resp2, "\"ok\":true", "ping succeeds after disconnect cleanup");
		check_true(parse_pid(resp2) != target_pid, "disconnected request's worker was replaced");
	}
}

static void test_client_transport(void)
{
	BBS_BACKEND_PHPBB *backend;
	BBS_BACKEND_PHPBB *shared;
	BBS_BACKEND_PING ping;
	ARTICLE_COLLECT collected;
	char cursor[64];
	char err[512];
	int has_more = -1;
	int count = -1;

	printf("Testing #9: backend client uses the daemon transport ...\n");
	backend = bbs_backend_phpbb_create(NULL, root_dir, socket_path);
	check_true(backend != NULL, "daemon-mode backend created without worker path");
	if (backend == NULL)
	{
		return;
	}
	memset(&ping, 0, sizeof(ping));
	check_int(bbs_backend_phpbb_ping(backend, &ping, err, sizeof(err)), 0, "daemon-mode ping");
	check_true(strcmp(ping.worker_version, "1.2.3") == 0, "daemon-mode ping version");

	memset(&collected, 0, sizeof(collected));
	cursor[0] = '\0';
	check_int(bbs_backend_phpbb_snapshot(backend, "0", 200, collect_article_cb, &collected,
										 cursor, sizeof(cursor), &has_more, &count, err, sizeof(err)),
			  0, "daemon-mode snapshot");
	check_int(count, 1, "daemon-mode snapshot count");
	check_int(collected.count, 1, "daemon-mode snapshot callback count");
	check_true(strcmp(collected.title, "Hello") == 0, "daemon-mode snapshot title");
	check_true(strcmp(collected.content, "line1\nline2 \"q\" 中") == 0, "daemon-mode snapshot content");
	check_true(strcmp(cursor, "101") == 0, "daemon-mode snapshot cursor");

	check_int(bbs_backend_phpbb_snapshot(backend, "0", 200, abort_article_cb, NULL,
										 cursor, sizeof(cursor), &has_more, &count, err, sizeof(err)),
			  -1, "daemon-mode callback abort fails");
	check_true(strstr(err, "callback_aborted") != NULL, "daemon-mode callback abort error");
	check_int(bbs_backend_phpbb_ping(backend, &ping, err, sizeof(err)), 0, "ping after callback abort");
	bbs_backend_phpbb_destroy(backend);

	strncpy(BBS_phpbb_worker, "", sizeof(BBS_phpbb_worker) - 1);
	strncpy(BBS_phpbb_root, root_dir, sizeof(BBS_phpbb_root) - 1);
	strncpy(BBS_phpbb_daemon, socket_path, sizeof(BBS_phpbb_daemon) - 1);
	shared = bbs_backend_phpbb_get_shared();
	check_true(shared != NULL, "shared daemon backend created");
	if (shared != NULL)
	{
		check_int(bbs_backend_phpbb_ping(shared, &ping, err, sizeof(err)), 0, "shared daemon ping");
		bbs_backend_phpbb_cleanup_shared();
	}
	BBS_phpbb_daemon[0] = '\0';
	BBS_phpbb_worker[0] = '\0';
}

static void test_restart_and_stale_socket(void)
{
	char buf[512];
	size_t len;

	printf("Testing #10: stale socket cleanup and graceful shutdown ...\n");
	check_int(stop_daemon(0), 0, "kill -9 daemon");
	check_int(access(socket_path, F_OK), 0, "stale socket left after SIGKILL");
	check_int(start_daemon(), 0, "restart daemon over stale socket");
	check_int(wait_daemon_ready() >= 0, 1, "restarted daemon is ready");
	check_int(raw_request("{\"action\":\"ping\"}", buf, sizeof(buf), &len), 0, "ping restarted daemon");
	check_contains(buf, "\"ok\":true", "restarted daemon ping ok");
	check_int(stop_daemon(1), 0, "graceful daemon shutdown");
	check_int(access(socket_path, F_OK) != 0, 1, "graceful shutdown removes socket");
}

static void test_dir_options(void)
{
	const char *missing_value[] = {"--data-dir"};
	const char *empty_value[] = {"--data-dir", ""};
	const char *unknown_option[] = {"--no-such-option"};
	const char *help[] = {"-h"};
	const char *relocated[] = {"--config-dir", alt_conf_dir, "--data-dir", alt_var_dir, "--log-dir", alt_log_dir};
	char out[4096];

	printf("Testing #11: command-line directory options ...\n");

	// A value-taking option must not let a malformed command line reach the daemon
	check_int(run_cli(missing_value, 1, out, sizeof(out)), 1, "--data-dir without a value exits 1");
	check_contains(out, "Invalid arguments", "the missing value is reported");
	check_int(run_cli(empty_value, 2, out, sizeof(out)), 1, "--data-dir with an empty value exits 1");
	check_int(run_cli(unknown_option, 1, out, sizeof(out)), 1, "an unknown option exits 1");
	check_int(run_cli(help, 1, out, sizeof(out)), 0, "-h exits 0");
	check_contains(out, "--config-dir DIR", "the usage lists the directory options");

	// A full boot on the relocated layout: only --config-dir is prepared, paths_init() creates the rest
	ensure_dir(alt_conf_dir);
	if (write_text_file(alt_conf_path, config_text) != 0)
	{
		check_true(0, "the relocated config was written");
		return;
	}
	check_int(start_daemon_with_args(relocated, 6), 0, "start phpbbd on relocated directories");
	if (wait_daemon_ready() >= 0)
	{
		char buf[512];
		size_t len;

		check_true(access(alt_info_path, F_OK) == 0, "phpbbd.log opens under --log-dir");
		check_true(access(alt_error_path, F_OK) == 0, "phpbbd_error.log opens under --log-dir");
		check_int(raw_request("{\"action\":\"ping\"}", buf, sizeof(buf), &len), 0, "ping the relocated daemon");
		check_contains(buf, "\"ok\":true", "relocated daemon ping ok");
		check_int(stop_daemon(1), 0, "graceful shutdown of the relocated daemon");
	}
	else
	{
		read_file(daemon_out_path, out, sizeof(out), NULL);
		check_true(0, "relocated daemon is ready");
		printf("%s\n", out);
	}
}

static void cleanup_files(void)
{
	unlink(worker_path);
	unlink(worker_log_path);
	unlink(config_php_path);
	unlink(conf_path);
	unlink(daemon_out_path);
	unlink(error_log_path);
	{
		char path[PATH_CAP];

		make_path(path, sizeof(path), log_dir, "phpbbd.log");
		unlink(path);
	}
	// The relocated boot leaves alt_var/data behind if paths_init() got that far
	unlink(alt_conf_path);
	rmdir(alt_conf_dir);
	unlink(alt_info_path);
	unlink(alt_error_path);
	rmdir(alt_log_dir);
	{
		char path[PATH_CAP];

		make_path(path, sizeof(path), alt_var_dir, "data");
		rmdir(path);
	}
	rmdir(alt_var_dir);
	unlink(bin_path);
	unlink(socket_path);
	rmdir(log_dir);
	rmdir(var_dir);
	rmdir(conf_dir);
	rmdir(bin_dir);
	rmdir(root_dir);
}

int main(void)
{
	char tmpl_root[] = "/tmp/lbbs_phpbbd_test_XXXXXX";
	int n;

	if (mkdtemp(tmpl_root) == NULL)
	{
		printf("SKIP: mkdtemp failed: %s\n", strerror(errno));
		return 0;
	}
	snprintf(root_dir, sizeof(root_dir), "%s", tmpl_root);

	make_path(bin_dir, sizeof(bin_dir), root_dir, "bin");
	make_path(conf_dir, sizeof(conf_dir), root_dir, "conf");
	make_path(log_dir, sizeof(log_dir), root_dir, "log");
	make_path(var_dir, sizeof(var_dir), root_dir, "var");
	make_path(bin_path, sizeof(bin_path), root_dir, "bin/phpbbd");
	make_path(conf_path, sizeof(conf_path), root_dir, "conf/bbsd.conf");
	make_path(config_php_path, sizeof(config_php_path), root_dir, "config.php");
	make_path(worker_path, sizeof(worker_path), root_dir, "worker.sh");
	make_path(worker_log_path, sizeof(worker_log_path), root_dir, "worker.log");
	make_path(socket_path, sizeof(socket_path), root_dir, "var/phpbbd.sock");
	make_path(error_log_path, sizeof(error_log_path), root_dir, "log/phpbbd_error.log");
	make_path(daemon_out_path, sizeof(daemon_out_path), root_dir, "daemon.out");
	make_path(alt_conf_dir, sizeof(alt_conf_dir), root_dir, "alt_conf");
	make_path(alt_conf_path, sizeof(alt_conf_path), alt_conf_dir, "bbsd.conf");
	make_path(alt_var_dir, sizeof(alt_var_dir), root_dir, "alt_var");
	make_path(alt_log_dir, sizeof(alt_log_dir), root_dir, "alt_log");
	make_path(alt_info_path, sizeof(alt_info_path), alt_log_dir, "phpbbd.log");
	make_path(alt_error_path, sizeof(alt_error_path), alt_log_dir, "phpbbd_error.log");

	ensure_dir(bin_dir);
	ensure_dir(conf_dir);
	ensure_dir(log_dir);
	ensure_dir(var_dir);
	{
		char real_bin[PATH_CAP];
		make_path(real_bin, sizeof(real_bin), TOP_BUILDDIR, "utils/phpbb/phpbbd");
		if (symlink(real_bin, bin_path) != 0)
		{
			printf("SKIP: cannot link %s to %s: %s\n", real_bin, bin_path, strerror(errno));
			cleanup_files();
			return 0;
		}
	}

	if (write_text_file(config_php_path, "<?php\n") != 0 ||
		write_worker_script(worker_path, worker_log_path) != 0 ||
		write_text_file(worker_log_path, "") != 0)
	{
		printf("SKIP: cannot write test fixtures: %s\n", strerror(errno));
		cleanup_files();
		return 0;
	}
	n = snprintf(config_text, sizeof(config_text),
				 "backend phpbb\n"
				 "phpbb_worker %s\n"
				 "phpbb_root %s\n"
				 "phpbb_daemon %s\n"
				 "phpbb_worker_count 2\n",
				 worker_path, root_dir, socket_path);
	if (n < 0 || (size_t)n >= sizeof(config_text) ||
		write_text_file(conf_path, config_text) != 0)
	{
		printf("FAILED: cannot write test config\n");
		cleanup_files();
		return 1;
	}

	daemon_pid = -1;
	check_int(start_daemon(), 0, "start phpbbd");
	if (wait_daemon_ready() < 0)
	{
		char out[4096];

		read_file(daemon_out_path, out, sizeof(out), NULL);
		printf("FAILED: phpbbd did not become ready\n%s\n", out);
		cleanup_files();
		return 1;
	}

	test_raw_protocol();
	test_client_transport();
	test_restart_and_stale_socket();
	test_dir_options();

	if (daemon_pid > 0)
	{
		(void)stop_daemon(1);
	}
	cleanup_files();

	printf("phpbbd: %d of %d checks passed\n", check_count - failed_count, check_count);
	return failed_count == 0 ? 0 : 1;
}
