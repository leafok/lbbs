/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * test_data_file_mgr
 *   - tester for data_file_mgr() save / cancel flow
 *
 * Copyright (C) 2004-2005, 2025-2026  Ling YE <leaflet@leafok.com>
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "bbs.h"
#include "bbs_cmd.h"
#include "common.h"
#include "editor.h"
#include "io.h"
#include "lml.h"
#include "log.h"
#include "screen.h"
#include "text_meta.h"
#include <errno.h>
#include <locale.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

// The file table is file-scope state in the module, so it is taken in as source; the screen and
// the keyboard are the stubs below, and editor_display() / editor_data_save() are the real ones
#include "data_file_mgr.c"

static int check_count = 0;
static int failed_count = 0;

static void check_int(long actual, long expected, const char *what)
{
	check_count++;

	if (actual != expected)
	{
		failed_count++;
		printf("FAILED: %s = %ld, expected %ld\n", what, actual, expected);
	}
}

static void check_str(const char *actual, const char *expected, const char *what)
{
	check_count++;

	if (strcmp(actual, expected) != 0)
	{
		failed_count++;
		printf("FAILED: %s = [%s], expected [%s]\n", what, actual, expected);
	}
}

static void section_report(int n)
{
	printf("Completed testing #%d: %d of %d checks passed\n", n, check_count - failed_count, check_count);
}

// The screen half of the editor and of the manager. Nothing is drawn, so every case reads the
// files it wrote and the values the module returns instead of the screen.
// editor.c names its recovery files after the logged-in user; empty keeps the tester off the disk
char BBS_username[BBS_username_max_len + 1] = "";

int screen_rows = SCREEN_ROWS;
int screen_cols = SCREEN_COLS;
time_t BBS_last_access_tm = 0;
int BBS_editor_scroll_region = 0;
int BBS_backend = BBS_backend_leafok;
int KEY_ESC_arg = 0;

void moveto(int row, int col)
{
	(void)row;
	(void)col;
}

void clrtoeol(void)
{
}

void clrline(int line_begin, int line_end)
{
	(void)line_begin;
	(void)line_end;
}

void clrregion(int line_begin, int line_end)
{
	(void)line_begin;
	(void)line_end;
}

void clearscr(void)
{
}

int prints(const char *format, ...)
{
	(void)format;

	return 0;
}

int iflush(void)
{
	return 0;
}

int screen_wait_min_size(void)
{
	return 0;
}

int press_any_key(void)
{
	return 0;
}

int user_online_update(const char *action)
{
	(void)action;

	return 0;
}

int display_file(const char *filename, int eof_exit)
{
	(void)filename;
	(void)eof_exit;

	return 0;
}

int display_file_key_handler(int *p_key, DISPLAY_CTX *p_ctx)
{
	(void)p_key;
	(void)p_ctx;

	return 0;
}

void text_meta_init(TEXT_META *meta)
{
	memset(meta, 0, sizeof(*meta));
}

int text_meta_extract_articles(TEXT_META *meta, const char *text)
{
	(void)meta;
	(void)text;

	return 0;
}

int link_page_show(const TEXT_META *meta)
{
	(void)meta;

	return 0;
}

int display_data_ex(const void *p_data, long display_line_total, const long *p_line_offsets, int eof_exit,
					display_data_key_handler key_handler, const char *help_filename, long *p_line_start)
{
	(void)p_data;
	(void)display_line_total;
	(void)p_line_offsets;
	(void)eof_exit;
	(void)key_handler;
	(void)help_filename;
	(void)p_line_start;

	return 0;
}

// The preview would render LML; this tester only needs the editor's own text handling
int lml_render(const char *str_in, char *str_out, int buf_len, int width, int quote_mode)
{
	size_t n = strlen(str_in);

	(void)width;
	(void)quote_mode;

	if (n >= (size_t)buf_len)
	{
		n = (size_t)buf_len - 1;
	}

	memcpy(str_out, str_in, n);
	str_out[n] = '\0';

	return (int)n;
}

// The keyboard: a scripted queue. An exhausted queue answers KEY_NULL, which both the editor
// and the manager read as "the user stopped typing".
static int key_queue[16];
static int key_len = 0;
static int key_pos = 0;

static void push_key(int key)
{
	key_queue[key_len++] = key;
}

static void reset_keys(void)
{
	key_len = 0;
	key_pos = 0;
}

int igetch(int timeout)
{
	(void)timeout;

	return key_pos < key_len ? key_queue[key_pos++] : KEY_NULL;
}

int igetch_t(int sec)
{
	return igetch(sec);
}

void igetch_reset(void)
{
}

// The file number the manager asks for
static const char *file_index = "5"; // 浏览帮助 (DATA_ARTICLE_HELP)

int get_data(int row, int col, char *prompt, char *buffer, int buffer_length, int max_display_len)
{
	(void)row;
	(void)col;
	(void)prompt;
	(void)max_display_len;

	snprintf(buffer, (size_t)buffer_length, "%s", file_index);

	return 0;
}

static const char USER_FILE[] = "data/article_help.txt.user";
static const char BASE_FILE[] = "data/article_help.txt";

static int write_file(const char *path, const char *content)
{
	FILE *fp = fopen(path, "wb");
	size_t len = strlen(content);

	if (fp == NULL)
	{
		return -1;
	}

	if (fwrite(content, 1, len, fp) != len)
	{
		fclose(fp);
		return -1;
	}

	return fclose(fp);
}

static int read_file(const char *path, char *buf, size_t buf_len)
{
	FILE *fp = fopen(path, "rb");
	size_t n;

	if (fp == NULL)
	{
		buf[0] = '\0';
		return -1;
	}

	n = fread(buf, 1, buf_len - 1, fp);
	fclose(fp);
	buf[n] = '\0';

	return (int)n;
}

static void remove_files(void)
{
	unlink(USER_FILE);
	unlink(BASE_FILE);
}

int main(void)
{
	// The module opens the file names of its table relative to the working directory, and one of
	// them (data/article_help.txt) is a tracked file of this repository: a run from the top of the
	// tree would overwrite and delete it. Everything happens in a private temporary directory.
	char workdir[] = "/tmp/test_data_file_mgr.XXXXXX";
	char orig_cwd[FILE_PATH_LEN];
	char content[256];
	long ret;

	if (getcwd(orig_cwd, sizeof(orig_cwd)) == NULL)
	{
		printf("getcwd() error (%d)\n", errno);

		return -1;
	}

	if (mkdtemp(workdir) == NULL || chdir(workdir) < 0)
	{
		printf("mkdtemp()/chdir() error (%d)\n", errno);

		return -1;
	}

	if (log_begin("~test_data_file_mgr.log", "~test_data_file_mgr_error.log") < 0)
	{
		printf("Open log error\n");

		return -1;
	}

	if (setlocale(LC_ALL, "en_US.UTF-8") == NULL)
	{
		printf("WARNING: setlocale(LC_ALL, en_US.UTF-8) failed\n");
	}

	if (editor_memory_pool_init() < 0)
	{
		printf("editor_memory_pool_init() error\n");

		return -1;
	}

	if (mkdir("data", 0755) < 0 && errno != EEXIST)
	{
		printf("mkdir(data) error (%d)\n", errno);

		return -1;
	}

	// #1: the save writes what the editor serializes — the regression that made it write nothing
	printf("Testing #1 ...\n");
	remove_files();
	write_file(USER_FILE, "hello\n");
	reset_keys();
	push_key('X');
	push_key(Ctrl('W'));
	push_key('S');
	ret = data_file_mgr(NULL);
	check_int(ret, REDRAW, "data_file_mgr() returns REDRAW after a save");
	read_file(USER_FILE, content, sizeof(content));
	check_str(content, "Xhello\n", "the edited text is written to the .user copy");
	read_file(BASE_FILE, content, sizeof(content));
	check_str(content, "Xhello\n", "the edited text is written to the base file");
	section_report(1);

	// #2: cancel leaves both copies untouched
	printf("Testing #2 ...\n");
	remove_files();
	write_file(USER_FILE, "hello\n");
	reset_keys();
	push_key(Ctrl('W'));
	push_key('C');
	ret = data_file_mgr(NULL);
	check_int(ret, REDRAW, "data_file_mgr() returns REDRAW after a cancel");
	read_file(USER_FILE, content, sizeof(content));
	check_str(content, "hello\n", "the cancel leaves the .user copy alone");
	check_int(read_file(BASE_FILE, content, sizeof(content)), -1, "the cancel creates no base file");
	section_report(2);

	// #3: an invalid file number is refused before anything is opened
	printf("Testing #3 ...\n");
	remove_files();
	write_file(USER_FILE, "hello\n");
	file_index = "12";
	reset_keys();
	ret = data_file_mgr(NULL);
	check_int(ret, REDRAW, "data_file_mgr() returns REDRAW for an invalid file number");
	read_file(USER_FILE, content, sizeof(content));
	check_str(content, "hello\n", "an invalid file number leaves the .user copy alone");
	file_index = "5";
	section_report(3);

	// #4: a shutdown never saves
	printf("Testing #4 ...\n");
	remove_files();
	write_file(USER_FILE, "hello\n");
	SYS_server_exit = 1;
	reset_keys();
	ret = data_file_mgr(NULL);
	check_int(ret, REDRAW, "data_file_mgr() returns REDRAW on shutdown");
	read_file(USER_FILE, content, sizeof(content));
	check_str(content, "hello\n", "a shutdown leaves the .user copy alone");
	SYS_server_exit = 0;
	section_report(4);

	// #5: index zero is refused as negative after subtracting one
	printf("Testing #5 ...\n");
	remove_files();
	write_file(USER_FILE, "hello\n");
	file_index = "0";
	reset_keys();
	ret = data_file_mgr(NULL);
	check_int(ret, REDRAW, "data_file_mgr() returns REDRAW for index 0");
	read_file(USER_FILE, content, sizeof(content));
	check_str(content, "hello\n", "index 0 leaves the file untouched");
	file_index = "5";
	section_report(5);

	// #6: neither the .user copy nor the base file exists
	printf("Testing #6 ...\n");
	remove_files();
	reset_keys();
	ret = data_file_mgr(NULL);
	check_int(ret, REDRAW, "missing data file still returns REDRAW");
	section_report(6);

	// #7: the base-file write fails after the .user copy was written
	if (access("/dev/full", W_OK) == 0)
	{
		printf("Testing #7 ...\n");
		remove_files();
		write_file(USER_FILE, "hello\n");
		if (symlink("/dev/full", BASE_FILE) == 0)
		{
			reset_keys();
			push_key('S');
			ret = data_file_mgr(NULL);
			check_int(ret, REDRAW, "base write failure returns REDRAW");
			read_file(USER_FILE, content, sizeof(content));
			check_str(content, "hello\n", ".user copy survives base write failure");
			unlink(BASE_FILE);
		}
		section_report(7);
	}

	// #8: the base copy cannot be opened for writing
	printf("Testing #8 ...\n");
	remove_files();
	if (mkdir(BASE_FILE, 0755) == 0)
	{
		write_file(USER_FILE, "hello\n");
		reset_keys();
		push_key('S');
		ret = data_file_mgr(NULL);
		check_int(ret, REDRAW, "base open failure returns REDRAW");
		read_file(USER_FILE, content, sizeof(content));
		check_str(content, "hello\n", ".user copy survives base open failure");
		rmdir(BASE_FILE);
	}
	section_report(8);

	// #9: only the base file exists, so the editor opens that copy
	printf("Testing #9 ...\n");
	remove_files();
	write_file(BASE_FILE, "base\n");
	reset_keys();
	push_key(Ctrl('X'));
	push_key('S');
	ret = data_file_mgr(NULL);
	check_int(ret, REDRAW, "base-only file still saves");
	read_file(USER_FILE, content, sizeof(content));
	check_str(content, "base\n", "base-only load creates and saves the .user copy");
	read_file(BASE_FILE, content, sizeof(content));
	check_str(content, "base\n", "base-only load preserves the base file");
	section_report(9);

	// #10: an empty file cannot be mapped and is refused without touching it
	printf("Testing #10 ...\n");
	remove_files();
	write_file(USER_FILE, "");
	reset_keys();
	push_key('S');
	ret = data_file_mgr(NULL);
	check_int(ret, REDRAW, "empty file still returns REDRAW");
	read_file(USER_FILE, content, sizeof(content));
	check_str(content, "", "empty file is left empty");
	section_report(10);

	// #11: an invalid key re-prompts; timeout exits without saving
	printf("Testing #11 ...\n");
	remove_files();
	write_file(USER_FILE, "hello\n");
	reset_keys();
	push_key(Ctrl('X'));
	push_key('?');
	push_key('S');
	ret = data_file_mgr(NULL);
	check_int(ret, REDRAW, "invalid key then save returns REDRAW");
	read_file(USER_FILE, content, sizeof(content));
	check_str(content, "hello\n", "invalid key preserves the text before save");

	remove_files();
	write_file(USER_FILE, "hello\n");
	reset_keys();
	push_key(Ctrl('X'));
	push_key(KEY_TIMEOUT);
	ret = data_file_mgr(NULL);
	check_int(ret, REDRAW, "timeout returns REDRAW");
	read_file(USER_FILE, content, sizeof(content));
	check_str(content, "hello\n", "timeout leaves the .user copy alone");
	section_report(11);

	// #12: the .user copy cannot be opened for writing
	printf("Testing #12 ...\n");
	remove_files();
	write_file(USER_FILE, "hello\n");
	if (chmod(USER_FILE, 0444) == 0)
	{
		reset_keys();
		push_key(Ctrl('X'));
		push_key('S');
		ret = data_file_mgr(NULL);
		check_int(ret, REDRAW, "read-only .user save returns REDRAW");
		read_file(USER_FILE, content, sizeof(content));
		check_str(content, "hello\n", "read-only .user copy is preserved");
		check_int(read_file(BASE_FILE, content, sizeof(content)), -1, "read-only .user save creates no base file");
		chmod(USER_FILE, 0644);
	}
	section_report(12);

	remove_files();
	rmdir("data");

	editor_memory_pool_cleanup();

	if (failed_count > 0)
	{
		printf("Failed: %d of %d checks\n", failed_count, check_count);

		return -1;
	}

	printf("Done\n");

	log_end();
	unlink("~test_data_file_mgr.log");
	unlink("~test_data_file_mgr_error.log");

	if (chdir(orig_cwd) < 0)
	{
		printf("chdir(%s) error (%d)\n", orig_cwd, errno);

		return -1;
	}
	rmdir(workdir);

	return 0;
}
