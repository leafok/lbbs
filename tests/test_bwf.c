/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * test_bwf
 *   - tester for bad words filter
 *
 * Copyright (C) 2004-2005, 2025-2026  Ling YE <leaflet@leafok.com>
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "bwf.h"
#include "log.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

const char *str_in[] = {
	"fuck",
	"fuck ",
	" fUck ",
	"f u c k",
	"法轮",
	"法 轮",
	" 法  轮 ",
	"大法轮",
	"法轮小",
	"大法轮小",
	"法\n轮",
	"fuckrape",
	"1 rApe  \n FuCK   2",
};

const int str_cnt = sizeof(str_in) / sizeof(const char *);

int main(int argc, char *argv[])
{
	char str[256];
	char conf_path[512];
	const char *srcdir;
	int i;
	int ret;

	if (log_begin("~test_bwf.log", "~test_bwf_error.log") < 0)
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
	snprintf(conf_path, sizeof(conf_path), "%s/../conf/badwords.conf.default", srcdir);

	// Load BWF config
	if (bwf_load(conf_path) < 0)
	{
		return -2;
	}

	if (bwf_compile() < 0)
	{
		return -2;
	}

	for (i = 0; i < str_cnt; i++)
	{
		strncpy(str, str_in[i], sizeof(str) - 1);
		str[sizeof(str) - 1] = '\0';
		printf("Input(len=%ld): %s\n", strlen(str), str);

		ret = check_badwords(str, '*');
		if (ret < 0)
		{
			printf("Error: %d", ret);
			break;
		}
		else if (ret == 0)
		{
			printf("=== Unmatched ===\n");
		}
		else // ret > 0
		{
			printf("Output(len=%ld): %s\n", strlen(str), str);
		}
	}

	bwf_cleanup();

	// An empty pattern list compiles to an empty regex, and a pattern such as x* can match
	// the empty string: either must finish and mask only the real matches
	{
		const char *path = "~test_bwf_tmp.conf";
		FILE *fp;
		int rc;

		if ((fp = fopen(path, "w")) == NULL)
		{
			printf("fopen(%s) error\n", path);
			return -1;
		}
		fclose(fp);

		if (bwf_load(path) < 0 || bwf_compile() < 0)
		{
			printf("Empty bad words file failed to load\n");
			unlink(path);
			return -1;
		}

		strcpy(str, "abc");
		rc = check_badwords(str, '*');
		if (rc != 0 || strcmp(str, "abc") != 0)
		{
			printf("Empty pattern matched: rc=%d str=[%s]\n", rc, str);
			unlink(path);
			return -1;
		}
		bwf_cleanup();

		if ((fp = fopen(path, "w")) == NULL)
		{
			printf("fopen(%s) error\n", path);
			return -1;
		}
		fprintf(fp, "x*\n");
		fclose(fp);

		if (bwf_load(path) < 0 || bwf_compile() < 0)
		{
			printf("Empty-matching pattern failed to load\n");
			unlink(path);
			return -1;
		}

		strcpy(str, "axb");
		rc = check_badwords(str, '*');
		if (rc != 1 || strcmp(str, "a*b") != 0)
		{
			printf("Empty-matching pattern gave rc=%d str=[%s]\n", rc, str);
			unlink(path);
			return -1;
		}
		unlink(path);
		bwf_cleanup();
	}

	// Error paths: use before load, missing/truncated/too-long files and invalid regex
	bwf_cleanup();
	strcpy(str, "abc");
	if (check_badwords(str, '*') != -1)
	{
		printf("check_badwords without a compiled pattern should return -1\n");
		return -1;
	}
	if (bwf_load(NULL) != -1)
	{
		printf("bwf_load(NULL) should return -1\n");
		return -1;
	}
	if (bwf_load("/nonexistent/badwords.conf") != -2)
	{
		printf("missing config should return -2\n");
		return -1;
	}

	{
		const char *path = "~test_bwf_tmp.conf";
		char longline[80];
		FILE *fp;
		int rc;

		memset(longline, 'a', 64);
		longline[63] = '\n';
		longline[64] = '\0';
		if ((fp = fopen(path, "w")) == NULL || fputs(longline, fp) == EOF)
		{
			printf("cannot write truncated fixture\n");
			return -1;
		}
		fclose(fp);
		if (bwf_load(path) != 0 || bwf_compile() != 0)
		{
			printf("64-char pattern failed to load or compile\n");
			unlink(path);
			return -1;
		}
		bwf_cleanup();

		memset(longline, 'a', 66);
		longline[65] = '\0';
		if ((fp = fopen(path, "w")) == NULL || fputs(longline, fp) == EOF)
		{
			printf("cannot write truncated fixture\n");
			return -1;
		}
		fclose(fp);
		if (bwf_load(path) != -3)
		{
			printf("over-long line should return -3\n");
			unlink(path);
			return -1;
		}

		if ((fp = fopen(path, "w")) == NULL || fputs("(\n", fp) == EOF)
		{
			printf("cannot write invalid regex fixture\n");
			return -1;
		}
		fclose(fp);
		if (bwf_load(path) != 0 || bwf_compile() != -1)
		{
			printf("invalid regex should fail compile\n");
			unlink(path);
			return -1;
		}
		bwf_cleanup();

		if ((fp = fopen(path, "w")) == NULL)
		{
			printf("cannot write limit fixture\n");
			return -1;
		}
		for (int i = 0; i < 1100; i++)
		{
			if (fputs(longline, fp) == EOF)
			{
				fclose(fp);
				unlink(path);
				return -1;
			}
		}
		fclose(fp);
		rc = bwf_load(path);
		unlink(path);
		if (rc != -3)
		{
			printf("pattern buffer limit should return -3, got %d\n", rc);
			return -1;
		}
	}

	log_end();

	unlink("~test_bwf.log");
	unlink("~test_bwf_error.log");
	return 0;
}
