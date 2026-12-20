/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * test_bbsd_cli
 *   - tester for the command line options of bbsd that exit before startup
 *
 * Copyright (C) 2004-2005, 2025-2026  Ling YE <leaflet@leafok.com>
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

#ifndef TOP_BUILDDIR
#define TOP_BUILDDIR ".."
#endif

static int check_count = 0;
static int failed_count = 0;

#define CHECK(cond, what)                                     \
	do                                                        \
	{                                                         \
		check_count++;                                        \
		if (!(cond))                                          \
		{                                                     \
			failed_count++;                                   \
			printf("FAIL: %s (line %d)\n", (what), __LINE__); \
		}                                                     \
	} while (0)

static int run_bbsd(const char *bbsd_path, const char *arg, char *out, size_t out_len)
{
	int pfd[2];
	pid_t pid;
	int status = -1;
	size_t used = 0;
	ssize_t n;

	if (pipe(pfd) != 0)
	{
		return -1;
	}

	pid = fork();
	if (pid < 0)
	{
		close(pfd[0]);
		close(pfd[1]);
		return -1;
	}

	if (pid == 0)
	{
		close(pfd[0]);
		(void)dup2(pfd[1], STDOUT_FILENO);
		(void)dup2(pfd[1], STDERR_FILENO);
		if (pfd[1] > 2)
		{
			close(pfd[1]);
		}
		execl(bbsd_path, bbsd_path, arg, (char *)NULL);
		_exit(127);
	}

	close(pfd[1]);
	while (used + 1 < out_len)
	{
		n = read(pfd[0], out + used, out_len - 1 - used);
		if (n < 0)
		{
			if (errno == EINTR)
			{
				continue;
			}
			break;
		}
		if (n == 0)
		{
			break;
		}
		used += (size_t)n;
	}
	out[used] = '\0';
	close(pfd[0]);

	while (waitpid(pid, &status, 0) < 0)
	{
		if (errno != EINTR)
		{
			return -1;
		}
	}

	return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
}

int main(int argc, char *argv[])
{
	char bbsd_path[1024];
	char out[4096];
	int rc;

	(void)argc;
	(void)argv;

	snprintf(bbsd_path, sizeof(bbsd_path), "%s/src/bbsd", TOP_BUILDDIR);
	if (access(bbsd_path, X_OK) != 0)
	{
		printf("SKIP: %s is not built\n", bbsd_path);
		return 0;
	}

	rc = run_bbsd(bbsd_path, "-h", out, sizeof(out));
	CHECK(rc == 0, "-h exits 0");
	CHECK(strstr(out, "Usage: bbsd") != NULL && strstr(out, "--foreground") != NULL &&
			  strstr(out, "--display-log") != NULL && strstr(out, "--compile-config") != NULL,
		  "-h prints the option list");

	rc = run_bbsd(bbsd_path, "--help", out, sizeof(out));
	CHECK(rc == 0 && strstr(out, "Usage: bbsd") != NULL, "--help prints the option list");

	rc = run_bbsd(bbsd_path, "-v", out, sizeof(out));
	CHECK(rc == 0 && strstr(out, "lbbs ") != NULL && strstr(out, "Copyright (C) 2004-2005, 2025-2026  Ling YE <leaflet@leafok.com>") != NULL,
		  "-v prints the version and copyright");

	rc = run_bbsd(bbsd_path, "--version", out, sizeof(out));
	CHECK(rc == 0 && strstr(out, "lbbs ") != NULL, "--version prints the version");

	rc = run_bbsd(bbsd_path, "-C", out, sizeof(out));
	CHECK(rc == 0 && strstr(out, "--enable-shared") != NULL && strstr(out, "--with-epoll") != NULL &&
			  strstr(out, "--with-sysv") != NULL && strstr(out, "--with-mariadb") != NULL,
		  "-C prints the compile configuration");

	rc = run_bbsd(bbsd_path, "--not-an-option", out, sizeof(out));
	CHECK(rc == 1, "an unknown option exits 1");
	CHECK(strstr(out, "Invalid arguments") != NULL && strstr(out, "Usage: bbsd") != NULL,
		  "an unknown option reports usage");

	printf("bbsd_cli: %d of %d checks passed\n", check_count - failed_count, check_count);

	return (failed_count == 0 ? 0 : 1);
}
