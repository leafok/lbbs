/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * test_file_loader
 *   - tester for shared memory based file loader
 *
 * Copyright (C) 2004-2026  Leaflet <leaflet@leafok.com>
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "file_loader.h"
#include "log.h"
#include <errno.h>
#include <libgen.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static const char *file_names[] = {
	"data/welcome.txt",
	"data/copyright.txt",
	"data/register.txt",
	"data/license.txt",
	"data/login_error.txt",
	"data/read_help.txt"};

#define FILES_CAP 6
#define PATH_CAP 512
static const char *files[FILES_CAP];

int files_cnt = FILES_CAP;

static int check_count = 0;
static int failed_count = 0;

static void check_true(int ok, const char *what)
{
	check_count++;

	if (!ok)
	{
		failed_count++;
		printf("FAILED: %s\n", what);
	}
}

static void check_int(long actual, long expected, const char *what)
{
	check_count++;

	if (actual != expected)
	{
		failed_count++;
		printf("FAILED: %s = %ld, expected %ld\n", what, actual, expected);
	}
}

static void section_report(int n)
{
	printf("Completed testing #%d: %d of %d checks passed\n", n, check_count - failed_count, check_count);
}

static void resolve_files(void)
{
	const char *srcdir = getenv("srcdir");
	char buf[PATH_CAP];
	int i;

	if (srcdir == NULL)
	{
		srcdir = ".";
	}

	for (i = 0; i < files_cnt; i++)
	{
		snprintf(buf, sizeof(buf), "%s/../%s", srcdir, file_names[i]);
		files[i] = strdup(buf);
	}
}

// The ".eaw" sibling is preloaded next to its base and goes away with it, so a session of either
// width mode reads one cache object, never the other
static void test_file_variant(void)
{
	char variant[PATH_CAP];
	void *p_shm;
	size_t data_len;
	long line_total;
	long line_total_base = 0;
	long line_total_variant = 0;
	const void *p_data;
	const long *p_line_offsets;

	printf("Testing #5\n");

	snprintf(variant, sizeof(variant), "%s%s", files[0], FILE_VARIANT_SUFFIX);

	check_int(load_file(files[0]), 0, "load_file() of a file that has a .eaw sibling");

	p_shm = get_file_shm_readonly(variant, &data_len, &line_total, &p_data, &p_line_offsets);
	check_true(p_shm != NULL, "the .eaw sibling is cached under its own name");
	if (p_shm != NULL)
	{
		line_total_variant = line_total;
		check_int(detach_file_shm(p_shm), 0, "detach_file_shm(.eaw)");
	}

	p_shm = get_file_shm_readonly(files[0], &data_len, &line_total, &p_data, &p_line_offsets);
	check_true(p_shm != NULL, "the base file is cached next to its .eaw sibling");
	if (p_shm != NULL)
	{
		line_total_base = line_total;
		check_int(detach_file_shm(p_shm), 0, "detach_file_shm(base)");
	}

	// The variant carries a glyph's second column as an ASCII pad, so it is split with the variable
	// measure; under the widest measure every art row would grow past 80 columns and wrap
	check_int(line_total_variant, line_total_base,
			  "the .eaw sibling splits into the same number of lines as its base");

	check_int(unload_file(files[0]), 0, "unload_file() of a file that has a .eaw sibling");
	check_true(get_file_shm_readonly(variant, &data_len, &line_total, &p_data, &p_line_offsets) == NULL,
			   "the .eaw shm object is gone with its base");
	check_true(get_file_shm_readonly(files[0], &data_len, &line_total, &p_data, &p_line_offsets) == NULL,
			   "the base shm object is gone");

	section_report(5);
}

int main(int argc, char *argv[])
{
	int i;
	char what[160];
	void *p_shm;
	size_t data_len;
	long line_total;
	const void *p_data;
	const long *p_line_offsets;

	if (log_begin("~test_file_loader.log", "~test_file_loader_error.log") < 0)
	{
		printf("Open log error\n");
		return -1;
	}

	log_common_redir(STDOUT_FILENO);
	log_error_redir(STDERR_FILENO);

	resolve_files();

	printf("Testing #1\n");

	for (i = 0; i < files_cnt; i++)
	{
		if (load_file(files[i]) < 0)
		{
			printf("Load file %s error\n", files[i]);
		}
	}

	for (i = 0; i < files_cnt; i++)
	{
		if ((p_shm = get_file_shm_readonly(files[i], &data_len, &line_total, &p_data, &p_line_offsets)) == NULL)
		{
			printf("Get file shm %s error\n", files[i]);
		}
		else
		{
			printf("File: %s size: %ld lines: %ld\n", files[i], data_len, line_total);

			for (int j = 0; j < line_total; j++)
			{
				printf("Line %d: %ld ~ %ld\n", j, p_line_offsets[j], p_line_offsets[j + 1]);
			}

			if (detach_file_shm(p_shm) < 0)
			{
				log_error("detach_file_shm(%s) error", files[i]);
			}
		}
	}

	printf("Testing #2\n");

	for (i = 0; i < files_cnt; i++)
	{
		if (unload_file(files[i]) < 0)
		{
			printf("Unload file %s error\n", files[i]);
		}
	}

	for (i = 0; i < files_cnt; i++)
	{
		if (load_file(files[i]) < 0)
		{
			printf("Load file %s error\n", files[i]);
		}
	}

	printf("Testing #3\n");

	for (i = 0; i < files_cnt; i++)
	{
		if (i % 2 == 0)
		{
			if (unload_file(files[i]) < 0)
			{
				printf("Unload file %s error\n", files[i]);
			}
		}
	}

	for (i = 0; i < files_cnt; i++)
	{
		if (i % 2 != 0)
		{
			if ((p_shm = get_file_shm_readonly(files[i], &data_len, &line_total, &p_data, &p_line_offsets)) == NULL)
			{
				printf("Get file shm %s error\n", files[i]);
			}
			else
			{
				printf("File: %s size: %ld lines: %ld\n", files[i], data_len, line_total);

				if (detach_file_shm(p_shm) < 0)
				{
					log_error("detach_file_shm(%s) error", files[i]);
				}
			}
		}
	}

	printf("Testing #4\n");

	// Testing #3 only reads back the odd indices, so the half of its setup that matters here -- the
	// even indices were unloaded -- is never observed, and nothing removes the three odd survivors:
	// every run left them behind in /dev/shm. get_file_shm_readonly() opens the name fresh on each
	// call, so NULL is the observable proof that an object is gone.
	for (i = 0; i < files_cnt; i++)
	{
		if (i % 2 == 0)
		{
			snprintf(what, sizeof(what), "the unloaded even index %s stays unreadable", file_names[i]);
			check_true(get_file_shm_readonly(files[i], &data_len, &line_total, &p_data, &p_line_offsets) == NULL, what);
		}
	}

	// unload_file() answers 0 for a name that is already absent (src/file_loader.c:162), so the
	// tail of the test can unload every file instead of only the survivors.
	for (i = 0; i < files_cnt; i++)
	{
		snprintf(what, sizeof(what), "unload_file(%s)", file_names[i]);
		check_int(unload_file(files[i]), 0, what);
		snprintf(what, sizeof(what), "the file shm object %s is gone after the final unload", file_names[i]);
		check_true(get_file_shm_readonly(files[i], &data_len, &line_total, &p_data, &p_line_offsets) == NULL, what);
	}

	section_report(4);

	test_file_variant();

	log_end();

	unlink("~test_file_loader.log");
	unlink("~test_file_loader_error.log");
	return failed_count == 0 ? 0 : 1;
}
