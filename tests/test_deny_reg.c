/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * test_deny_reg
 *   - tester for reserved word regular expression filter
 *
 * Copyright (C) 2004-2005, 2025-2026  Ling YE <leaflet@leafok.com>
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "deny_reg.h"
#include "log.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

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

static int write_file(const char *path, const char *content)
{
	FILE *fp = fopen(path, "w");

	if (fp == NULL)
	{
		return -1;
	}
	if (fputs(content, fp) == EOF)
	{
		fclose(fp);
		return -1;
	}
	fclose(fp);
	return 0;
}

int main(int argc, char *argv[])
{
	char conf_path[512];
	const char *srcdir;
	const char *tmp_path = "~test_deny_reg_tmp.conf";
	char longline[80];
	FILE *fp;
	int i;

	(void)argc;
	(void)argv;

	if (log_begin("~test_deny_reg.log", "~test_deny_reg_error.log") < 0)
	{
		printf("Open log error\n");
		return -1;
	}
	log_common_redir(STDOUT_FILENO);
	log_error_redir(STDERR_FILENO);

	srcdir = getenv("srcdir");
	if (srcdir == NULL)
	{
		srcdir = ".";
	}
	snprintf(conf_path, sizeof(conf_path), "%s/../conf/deny_reg.conf.default", srcdir);

	// Without a compiled pattern, matching is an error
	deny_reg_cleanup();
	CHECK(check_deny_reg("anything") == -1, "unloaded deny_reg returns -1");

	// Error paths for load and compile
	CHECK(deny_reg_load(NULL) == -1, "deny_reg_load(NULL) returns -1");
	CHECK(deny_reg_load("/nonexistent/deny_reg.conf") == -2, "missing file returns -2");

	// Default rule set
	CHECK(deny_reg_load(conf_path) == 0, "default deny_reg config loads");
	CHECK(deny_reg_compile() == 0, "default deny_reg config compiles");
	CHECK(check_deny_reg("webmaster") == 1, "anchored ^web rule matches");
	CHECK(check_deny_reg("ADMIN") == 1, "matching is case-insensitive");
	CHECK(check_deny_reg("mysex") == 1, "substring rule matches");
	CHECK(check_deny_reg("fuck") == 1, "ASCII rule matches");
	CHECK(check_deny_reg("系统管理员") == 1, "UTF-8 rule matches");
	CHECK(check_deny_reg("法 轮") == 1, "character-class rule matches");
	CHECK(check_deny_reg("hello") == 0, "ordinary word is allowed");
	CHECK(check_deny_reg("") == 0, "empty input is allowed");
	deny_reg_cleanup();

	// PCRE2 syntax is supported, unlike the previous POSIX regex engine
	CHECK(write_file(tmp_path, "^user\\d+$\nfoo(?=bar)\n") == 0, "write PCRE2 fixture");
	CHECK(deny_reg_load(tmp_path) == 0 && deny_reg_compile() == 0, "PCRE2 fixture loads and compiles");
	CHECK(check_deny_reg("user42") == 1, "PCRE2 \\d syntax matches");
	CHECK(check_deny_reg("USER42") == 1, "PCRE2 matching is case-insensitive");
	CHECK(check_deny_reg("user") == 0, "PCRE2 pattern does not overmatch");
	CHECK(check_deny_reg("foobar") == 1, "PCRE2 lookahead matches");
	CHECK(check_deny_reg("foobaz") == 0, "lookahead requires its suffix");
		deny_reg_cleanup();

	// An empty rule file allows everything
	CHECK(write_file(tmp_path, "") == 0, "write empty fixture");
	CHECK(deny_reg_load(tmp_path) == 0 && deny_reg_compile() == 0, "empty fixture loads and compiles");
	CHECK(check_deny_reg("anything") == 0, "empty fixture allows any input");
	deny_reg_cleanup();

	// Pattern length, syntax and capacity errors
	memset(longline, 'a', 63);
	longline[63] = '\n';
	longline[64] = '\0';
	CHECK(write_file(tmp_path, longline) == 0, "write max-length fixture");
	CHECK(deny_reg_load(tmp_path) == 0 && deny_reg_compile() == 0, "63-character pattern loads");
	CHECK(check_deny_reg("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa") == 1,
		  "63-character pattern matches");
	deny_reg_cleanup();

	memset(longline, 'a', 66);
	longline[65] = '\0';
	CHECK(write_file(tmp_path, longline) == 0, "write over-long fixture");
	CHECK(deny_reg_load(tmp_path) == -3, "over-long line returns -3");

	CHECK(write_file(tmp_path, "(\n") == 0, "write invalid regex fixture");
	CHECK(deny_reg_load(tmp_path) == 0 && deny_reg_compile() == -1, "invalid regex fails compile");
	deny_reg_cleanup();

	if ((fp = fopen(tmp_path, "w")) == NULL)
	{
		printf("fopen(%s) error\n", tmp_path);
		return -1;
	}
	memset(longline, 'a', 63);
	longline[63] = '\n';
	longline[64] = '\0';
	for (i = 0; i < 1001; i++)
	{
		if (fputs(longline, fp) == EOF)
		{
			fclose(fp);
			unlink(tmp_path);
			return -1;
		}
	}
	fclose(fp);
	CHECK(deny_reg_load(tmp_path) == -3, "pattern buffer capacity exceeded returns -3");
	unlink(tmp_path);

	log_end();
	unlink("~test_deny_reg.log");
	unlink("~test_deny_reg_error.log");

	printf("deny_reg: %d of %d checks passed\n", check_count - failed_count, check_count);
	return (failed_count == 0 ? 0 : 1);
}
