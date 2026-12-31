/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * test_article_favor_display
 *   - tester for the favorite topic list draw, selection and paging logic
 *
 * Copyright (C) 2004-2005, 2025-2026  Ling YE <leaflet@leafok.com>
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "article_favor.h"
#include "article_favor_display.h"
#include "article_op.h"
#include "article_view_log.h"
#include "bbs.h"
#include "common.h"
#include "io.h"
#include "log.h"
#include "login.h"
#include "screen.h"
#include "section_list.h"
#include "section_list_display.h"
#include "str_process.h"
#include "user_priv.h"
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

// The static grid, selection and draw helpers are taken in as source so the key state machine and
// row formatting can be driven directly; every terminal, database and list dependency is stubbed.
#include <article_favor_display.c>

char BBS_name[BBS_name_max_len + 1] = "favorBBS";
int screen_rows = 24;
int screen_cols = 80;
BBS_user_priv BBS_priv;
time_t BBS_last_access_tm = 0;
ARTICLE_FAVOR BBS_article_favor;
ARTICLE_VIEW_LOG BBS_article_view_log;

static int print_count = 0;
static char print_lines[64][LINE_BUFFER_LEN];
static int clearscr_count = 0;
static int clrline_last_begin = -1;
static int clrline_last_end = -1;
static int clrline_count = 0;
static int show_top_count = 0;
static char top_left[64];
static char top_center[64];
static int show_bottom_count = 0;
static char bottom_msg[LINE_BUFFER_LEN];
static int display_file_count = 0;
static char display_file_name[64];
static int online_update_count = 0;
static char online_update_action[32];
static int outc_count = 0;
static char outc_chars[64];
static int iflush_count = 0;
static int moveto_count = 0;
static int moveto_last_row = -1;
static int moveto_last_col = -1;
static int press_any_key_count = 0;
static int section_display_count = 0;
static char section_display_sname[64];
static int32_t section_display_aid = 0;
static int section_display_ret = 0;
static int section_display_new_rows = 0; // when non-zero, a locate call resizes the list window

static int g_list_rows = 20;
static int wait_min_ret = 0;
static int wait_min_count = 0;

static int key_script[16];
static int key_script_len = 0;
static int key_script_pos = 0;
static int key_last_timeout = -1;
static int key_resize_rows = 0; // when non-zero, KEY_RESIZE changes the list window size

static int query_ret = 0;
static int query_calls = 0;
static int query_last_page_id = -1;
static int query_last_page_size = -1;
static int g_shrink_page1 = 0;
static int g_page_count = 1;
static int g_page_art_count[2] = {0, 0};
static const ARTICLE *g_page_articles[2][4];
static const char *g_page_snames[2][4];

static int g_viewed[8];
static int g_viewed_len = 0;
static int g_excerption[8];
static int g_excerption_len = 0;
static int favor_set_count = 0;
static int32_t favor_set_aid = 0;
static int favor_set_state = -1;

void clearscr(void)
{
	clearscr_count++;
}

void clrline(int line_begin, int line_end)
{
	clrline_count++;
	clrline_last_begin = line_begin;
	clrline_last_end = line_end;
}

void moveto(int row, int col)
{
	moveto_count++;
	moveto_last_row = row;
	moveto_last_col = col;
}

int prints(const char *format, ...)
{
	va_list ap;

	if (print_count < (int)(sizeof(print_lines) / sizeof(print_lines[0])))
	{
		va_start(ap, format);
		vsnprintf(print_lines[print_count], sizeof(print_lines[0]), format, ap);
		va_end(ap);
		print_count++;
	}
	return 0;
}

int outc(char c)
{
	if (outc_count < (int)sizeof(outc_chars) - 1)
	{
		outc_chars[outc_count++] = c;
		outc_chars[outc_count] = '\0';
	}
	return 0;
}

int iflush(void)
{
	iflush_count++;
	return 0;
}

int press_any_key(void)
{
	press_any_key_count++;
	return 0;
}

int show_top(const char *str_left, const char *str_center, const char *str_right)
{
	(void)str_right;
	show_top_count++;
	snprintf(top_left, sizeof(top_left), "%s", str_left != NULL ? str_left : "");
	snprintf(top_center, sizeof(top_center), "%s", str_center != NULL ? str_center : "");
	return 0;
}

int show_bottom(const char *msg)
{
	show_bottom_count++;
	snprintf(bottom_msg, sizeof(bottom_msg), "%s", msg != NULL ? msg : "");
	return 0;
}

int display_file(const char *filename, int eof_exit)
{
	(void)eof_exit;
	display_file_count++;
	snprintf(display_file_name, sizeof(display_file_name), "%s", filename != NULL ? filename : "");
	return 0;
}

int user_online_update(const char *action)
{
	online_update_count++;
	if (action != NULL)
	{
		snprintf(online_update_action, sizeof(online_update_action), "%s", action);
	}
	return 1;
}

int screen_list_rows(void)
{
	return g_list_rows;
}

int screen_wait_min_size(void)
{
	wait_min_count++;
	return wait_min_ret;
}

int section_list_display(const char *sname, int32_t aid)
{
	section_display_count++;
	snprintf(section_display_sname, sizeof(section_display_sname), "%s", sname != NULL ? sname : "");
	section_display_aid = aid;
	if (section_display_new_rows > 0)
	{
		g_list_rows = section_display_new_rows;
		section_display_new_rows = 0;
	}
	return section_display_ret;
}

int split_line(const char *buffer, int max_display_len, int *p_eol, int *p_display_len, int skip_ctrl_seq)
{
	int len = (int)strlen(buffer);

	(void)skip_ctrl_seq;
	if (len > max_display_len)
	{
		len = max_display_len;
	}
	if (p_eol != NULL)
	{
		*p_eol = 0;
	}
	if (p_display_len != NULL)
	{
		*p_display_len = len;
	}
	return len;
}

int str_length(const char *str, int skip_ctrl_seq)
{
	(void)skip_ctrl_seq;
	return (int)strlen(str);
}

int igetch(int timeout)
{
	key_last_timeout = timeout;
	if (key_script_pos < key_script_len)
	{
		int key = key_script[key_script_pos++];

		if (key == KEY_RESIZE && key_resize_rows > 0)
		{
			g_list_rows = key_resize_rows;
		}
		return key;
	}
	return KEY_LEFT;
}

int query_favor_articles(ARTICLE_FAVOR *p_favor, int page_id, int page_size, const ARTICLE **p_articles,
						 char p_snames[][BBS_section_name_max_len + 1], int *p_article_count, int *p_page_count)
{
	int i;
	int n;

	(void)p_favor;
	query_calls++;
	query_last_page_id = page_id;
	query_last_page_size = page_size;

	if (query_ret < 0)
	{
		return query_ret;
	}

	if (g_shrink_page1 && page_id == 1)
	{
		*p_article_count = 0;
		*p_page_count = 1;
		return 0;
	}

	if (page_id < 0)
	{
		page_id = 0;
	}
	if (page_id >= 2)
	{
		page_id = 1;
	}
	n = g_page_art_count[page_id];
	if (n > page_size)
	{
		n = page_size;
	}
	if (n > 4)
	{
		n = 4;
	}
	for (i = 0; i < n; i++)
	{
		p_articles[i] = g_page_articles[page_id][i];
		snprintf(p_snames[i], BBS_section_name_max_len + 1, "%s", g_page_snames[page_id][i]);
	}
	*p_article_count = n;
	*p_page_count = g_page_count;

	return 0;
}

int article_favor_set(int32_t aid, ARTICLE_FAVOR *p_favor, int state)
{
	(void)p_favor;
	favor_set_count++;
	favor_set_aid = aid;
	favor_set_state = state;
	return 1;
}

int article_view_log_is_viewed(int32_t aid, const ARTICLE_VIEW_LOG *p_view_log)
{
	(void)p_view_log;
	if (aid >= 0 && aid < g_viewed_len)
	{
		return g_viewed[aid];
	}
	return 0;
}

int8_t article_excerption_of(const ARTICLE *p_article)
{
	if (p_article != NULL && p_article->aid >= 0 && p_article->aid < g_excerption_len)
	{
		return (int8_t)g_excerption[p_article->aid];
	}
	return 0;
}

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

static void reset_state(void)
{
	print_count = 0;
	memset(print_lines, 0, sizeof(print_lines));
	clearscr_count = 0;
	clrline_count = 0;
	clrline_last_begin = -1;
	clrline_last_end = -1;
	show_top_count = 0;
	top_left[0] = top_center[0] = '\0';
	show_bottom_count = 0;
	bottom_msg[0] = '\0';
	display_file_count = 0;
	display_file_name[0] = '\0';
	online_update_count = 0;
	online_update_action[0] = '\0';
	outc_count = 0;
	outc_chars[0] = '\0';
	iflush_count = 0;
	moveto_count = 0;
	moveto_last_row = moveto_last_col = -1;
	press_any_key_count = 0;
	section_display_count = 0;
	section_display_sname[0] = '\0';
	section_display_aid = 0;
	section_display_ret = 0;
	section_display_new_rows = 0;
	g_list_rows = 20;
	wait_min_ret = 0;
	wait_min_count = 0;
	key_script_len = 0;
	key_script_pos = 0;
	key_last_timeout = -1;
	key_resize_rows = 0;
	query_ret = 0;
	query_calls = 0;
	query_last_page_id = -1;
	query_last_page_size = -1;
	g_shrink_page1 = 0;
	g_page_count = 1;
	memset(key_script, 0, sizeof(key_script));
	memset(g_viewed, 0, sizeof(g_viewed));
	g_viewed_len = 0;
	memset(g_excerption, 0, sizeof(g_excerption));
	g_excerption_len = 0;
	favor_set_count = 0;
	favor_set_aid = 0;
	favor_set_state = -1;
	SYS_server_exit = 0;
	BBS_last_access_tm = time(NULL);
	BBS_priv.uid = 7;
}

static void set_keys(const int *keys, int count)
{
	memcpy(key_script, keys, (size_t)count * sizeof(int));
	key_script_len = count;
	key_script_pos = 0;
}

static int any_line_contains(const char *needle)
{
	int i;

	for (i = 0; i < print_count; i++)
	{
		if (strstr(print_lines[i], needle) != NULL)
		{
			return 1;
		}
	}
	return 0;
}

// bbsd fills these in with paths_init(); this tester links common.c but never runs it, so it pins
// the one screen name article_favor_display.c passes to the display stub
static void path_stubs_set(void)
{
	snprintf(DATA_ARTICLE_HELP, FILE_PATH_LEN, "data/article_help.txt");
}

int main(int argc, char *argv[])
{
	ARTICLE a[6];
	const ARTICLE *pa[6];
	char snames[6][BBS_section_name_max_len + 1];
	int i;
	const int keys_nav[] = {KEY_END, KEY_HOME, KEY_DOWN, KEY_UP, KEY_LEFT};
	const int keys_cmds[] = {'n', 'h', '-', CR, KEY_ESC};
	const int keys_timeout[] = {KEY_TIMEOUT, KEY_TIMEOUT};
	const int keys_loop[] = {'h', 'n', 'n', KEY_RESIZE, KEY_DOWN, '-', CR, KEY_LEFT};
	const int keys_empty[] = {CR, '-', 'j', 'k', KEY_ESC};
	const int keys_qerr[] = {KEY_LEFT};

	(void)argc;
	(void)argv;

	path_stubs_set();

	if (log_begin("~test_article_favor_display.log", "~test_article_favor_display_error.log") < 0)
	{
		printf("log_begin() failed\n");
		return -1;
	}

	printf("Testing #1: screen drawing ...\n");
	reset_state();
	article_favor_draw_screen(0);
	CHECK(clearscr_count == 1, "screen cleared");
	CHECK(show_top_count == 1 && strcmp(top_left, "[主题收藏]") == 0 && strcmp(top_center, "favorBBS") == 0,
		  "top line names the favorite list");
	CHECK(any_line_contains(" 编  号   发 布 者"), "by-topic layout has the author column");
	CHECK(!any_line_contains(" 编  号   版块名称"), "by-topic layout has no section column");
	CHECK(any_line_contains("离开["), "KBS-style exit hint");
	CHECK(any_line_contains("定位["), "locate hint");
	CHECK(any_line_contains("移除["), "remove hint");
	CHECK(any_line_contains("求助"), "help hint");

	reset_state();
	article_favor_draw_screen(1);
	CHECK(any_line_contains(" 编  号   版块名称"), "by-section layout has the section column");
	CHECK(!any_line_contains(" 编  号   发 布 者"), "by-section layout has no author column");

	printf("Testing #2: item rows and flags ...\n");
	reset_state();
	memset(a, 0, sizeof(a));
	time_t now = time(NULL);
	a[0].aid = 1;
	a[0].uid = 7; // own article: always viewed
	a[0].tid = 0;
	strncpy(a[0].title, "Own topic", sizeof(a[0].title) - 1);
	strncpy(a[0].username, "owner", sizeof(a[0].username) - 1);
	a[0].sub_dt = now;

	a[1].aid = 2;
	a[1].uid = 10;
	a[1].tid = 100;
	strncpy(a[1].title, "Reply title", sizeof(a[1].title) - 1);
	strncpy(a[1].username, "author", sizeof(a[1].username) - 1);
	a[1].sub_dt = now - 400L * 86400L;

	a[2].aid = 3;
	a[2].uid = 10;
	a[2].tid = 0;
	a[2].transship = 1;
	strncpy(a[2].title, "Exc trans", sizeof(a[2].title) - 1);
	strncpy(a[2].username, "author", sizeof(a[2].username) - 1);
	a[2].sub_dt = now;

	a[3].aid = 4;
	a[3].uid = 10;
	a[3].tid = 0;
	a[3].lock = 1;
	strncpy(a[3].title, "Lock unread", sizeof(a[3].title) - 1);
	strncpy(a[3].username, "author", sizeof(a[3].username) - 1);
	a[3].sub_dt = now;

	a[4].aid = 5;
	a[4].uid = 10;
	a[4].tid = 0;
	a[4].lock = 1;
	strncpy(a[4].title, "Lock read", sizeof(a[4].title) - 1);
	strncpy(a[4].username, "author", sizeof(a[4].username) - 1);
	a[4].sub_dt = now;

	a[5].aid = 6;
	a[5].uid = 10;
	a[5].tid = 0;
	strncpy(a[5].title, "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz-toolong", sizeof(a[5].title) - 1);
	strncpy(a[5].username, "author", sizeof(a[5].username) - 1);
	a[5].sub_dt = now;
	a[0].attachment_count = 1;

	g_viewed_len = 7;
	g_excerption_len = 7;
	g_viewed[2] = 0; // unread
	g_viewed[3] = 1; // read + excerpted -> m
	g_viewed[4] = 0; // locked + unread -> N
	g_viewed[5] = 1; // locked + read -> x
	g_viewed[6] = -1; // log lookup failure treated as unread; excerpted -> M
	g_excerption[3] = 1;
	g_excerption[6] = 1;
	for (i = 0; i < 6; i++)
	{
		a[i].visible = 1;
		pa[i] = &a[i];
		snprintf(snames[i], sizeof(snames[i]), "S%d", i + 1);
	}

	article_favor_draw_items(pa, snames, 6, 0);
	CHECK(print_count == 6, "one row printed per article");
	CHECK(clrline_count == 1 && clrline_last_begin == 4 && clrline_last_end == screen_rows - 1,
		  "item area cleared before drawing");
	CHECK(print_lines[0][10] == ' ', "own article is viewed (plain flag)");
	CHECK(strstr(print_lines[0], "owner") != NULL, "row shows the author");
	CHECK(strstr(print_lines[0], "● Own topic") != NULL, "root article gets a bullet");
	CHECK(strstr(print_lines[0], "@● Own topic") != NULL, "attachment marker sits before the title");
	CHECK(strstr(print_lines[1], "● ") == NULL, "reply has no bullet");
	CHECK(print_lines[1][10] == 'N', "unread article gets N");
	CHECK(print_lines[2][10] == 'm', "viewed excerpted article gets m");
	CHECK(strstr(print_lines[2], "[转载]Exc trans") != NULL, "transshipped title is marked");
	CHECK(print_lines[3][10] == 'N', "locked unread article gets N");
	CHECK(print_lines[4][10] == 'x', "locked viewed article gets x");
	CHECK(print_lines[5][10] == 'M', "excerpted unread article gets M");
	CHECK(strstr(print_lines[5], "-toolong") == NULL, "long title is truncated");
	{
		char old_date[32];
		struct tm tm_old;
		time_t t_old = a[1].sub_dt;

		localtime_r(&t_old, &tm_old);
		strftime(old_date, sizeof(old_date), "%m/%Y", &tm_old);
		CHECK(strstr(print_lines[1], old_date) != NULL, "article older than a year shows month/year");
	}

	// Displaying section names changes the username column and the title width
	reset_state();
	article_favor_draw_items(pa, snames, 2, 1);
	CHECK(print_count == 2, "one row per article in section-name layout");
	CHECK(strstr(print_lines[0], "S1") != NULL && strstr(print_lines[0], "owner") == NULL,
		  "section names replace usernames");

	printf("Testing #3: selection keys ...\n");
	reset_state();
	{
		int page_id = 0;
		int sel = 0;
		set_keys(keys_nav, 5);
		CHECK(article_favor_select(1, 5, &page_id, &sel) == EXIT_LIST, "single-page navigation ends on exit key");
		CHECK(page_id == 0 && sel == 0, "End/Home/Down/Up leave the head selected");
	}

	reset_state();
	{
		int page_id = 0;
		int sel = 0;
		const int k[] = {KEY_END};
		set_keys(k, 1);
		CHECK(article_favor_select(3, 5, &page_id, &sel) == CHANGE_PAGE, "End on the first page changes page");
		CHECK(page_id == 2 && sel == 4, "End moved to the last item of the last page");
	}

	reset_state();
	{
		int page_id = 1;
		int sel = 2;
		const int k[] = {KEY_HOME};
		set_keys(k, 1);
		CHECK(article_favor_select(3, 5, &page_id, &sel) == CHANGE_PAGE, "Home on page 2 reports a page change");
		CHECK(page_id == 0 && sel == 0, "Home moves to the head of the first page");
	}

	reset_state();
	{
		int page_id = 1;
		int sel = 2;
		const int k[] = {KEY_HOME};
		set_keys(k, 1);
		CHECK(article_favor_select(3, 5, &page_id, &sel) == CHANGE_PAGE, "Home changes page when not on page 1");
		CHECK(page_id == 0 && sel == 0, "Home moves to the head of the first page");
	}

	reset_state();
	{
		int page_id = 0;
		int sel = 4;
		const int k[] = {KEY_DOWN};
		set_keys(k, 1);
		CHECK(article_favor_select(2, 5, &page_id, &sel) == CHANGE_PAGE, "Down past the last item changes page");
		CHECK(page_id == 1 && sel == 0, "next page starts at the first item");
	}

	reset_state();
	{
		int page_id = 1;
		int sel = 4;
		const int k[] = {KEY_DOWN};
		set_keys(k, 1);
		CHECK(article_favor_select(2, 5, &page_id, &sel) == CHANGE_PAGE, "Down on the last page wraps");
		CHECK(page_id == 0 && sel == 0, "wrapping returns to the head");
	}

	reset_state();
	{
		int page_id = 0;
		int sel = 0;
		set_keys(keys_cmds, 5);
		CHECK(article_favor_select(1, 3, &page_id, &sel) == SWITCH_NAME, "n returns SWITCH_NAME");
	}

	reset_state();
	{
		int page_id = 0;
		int sel = 0;
		const int k[] = {'h'};
		set_keys(k, 1);
		CHECK(article_favor_select(1, 3, &page_id, &sel) == SHOW_HELP, "h returns SHOW_HELP");
	}

	reset_state();
	{
		int page_id = 0;
		int sel = 0;
		const int k[] = {'-'};
		set_keys(k, 1);
		CHECK(article_favor_select(1, 3, &page_id, &sel) == UNSET_FAVOR, "- returns UNSET_FAVOR");
	}

	reset_state();
	{
		int page_id = 0;
		int sel = 0;
		const int k[] = {'d'};
		set_keys(k, 1);
		CHECK(article_favor_select(1, 3, &page_id, &sel) == UNSET_FAVOR, "d removes favorite like KBS");
	}

	reset_state();
	{
		int page_id = 0;
		int sel = 0;
		const int k[] = {'e'};
		set_keys(k, 1);
		CHECK(article_favor_select(1, 3, &page_id, &sel) == EXIT_LIST, "e exits like KBS");
	}

	reset_state();
	{
		int page_id = 0;
		int sel = 0;
		const int k[] = {'r'};
		set_keys(k, 1);
		CHECK(article_favor_select(1, 3, &page_id, &sel) == LOCATE_ARTICLE, "r locates like KBS");
	}

	reset_state();
	{
		int page_id = 0;
		int sel = 0;
		const int k[] = {' '};
		set_keys(k, 1);
		CHECK(article_favor_select(2, 5, &page_id, &sel) == CHANGE_PAGE, "Space moves to next page");
		CHECK(page_id == 1 && sel == 0, "Space page head");
	}

	reset_state();
	{
		int page_id = 0;
		int sel = 0;
		const int k[] = {Ctrl('F')};
		set_keys(k, 1);
		CHECK(article_favor_select(2, 5, &page_id, &sel) == CHANGE_PAGE, "Ctrl-F moves to next page");
		CHECK(page_id == 1 && sel == 0, "Ctrl-F page head");
	}

	reset_state();
	{
		int page_id = 1;
		int sel = 0;
		const int k[] = {Ctrl('B')};
		set_keys(k, 1);
		CHECK(article_favor_select(2, 5, &page_id, &sel) == CHANGE_PAGE, "Ctrl-B moves to previous page");
		CHECK(page_id == 0 && sel == 19, "Ctrl-B page tail");
	}

	reset_state();
	{
		int page_id = 0;
		int sel = 0;
		const int k[] = {CR};
		set_keys(k, 1);
		CHECK(article_favor_select(1, 3, &page_id, &sel) == LOCATE_ARTICLE, "Enter returns LOCATE_ARTICLE");
		CHECK(key_last_timeout == 100, "selection polls with 100 ms");
	}

	reset_state();
	{
		int page_id = 0;
		int sel = 0;
		const int k[] = {'-'};
		set_keys(k, 1);
		CHECK(article_favor_select(1, 0, &page_id, &sel) == EXIT_LIST, "empty list ignores - and reads on");
	}

	reset_state();
	{
		int page_id = 0;
		int sel = 0;
		BBS_last_access_tm = 0;
		set_keys(keys_timeout, 2);
		CHECK(article_favor_select(1, 3, &page_id, &sel) == EXIT_LIST, "idle timeout exits the list");
	}

	reset_state();
	{
		int page_id = 0;
		int sel = 0;
		BBS_last_access_tm = time(NULL);
		const int k[] = {KEY_TIMEOUT, KEY_ESC};
		set_keys(k, 2);
		CHECK(article_favor_select(1, 3, &page_id, &sel) == EXIT_LIST, "timeout before idle limit loops to next key");
	}

	printf("Testing #4: article_favor_display loop ...\n");
	reset_state();
	CHECK(article_favor_display(NULL) == -1, "NULL favorite list is rejected");

	// Locating an article leaves the section list / deleted-article viewer owning the full screen;
	// returning must restore the favorite header instead of keeping that screen's top rows
	reset_state();
	g_page_count = 1;
	g_page_art_count[0] = 1;
	g_page_art_count[1] = 0;
	g_page_articles[0][0] = &a[0];
	g_page_snames[0][0] = "S1";
	{
		const int k[] = {CR, KEY_LEFT};
		set_keys(k, 2);
		CHECK(article_favor_display(&BBS_article_favor) == 0, "locate then exit returns 0");
		CHECK(section_display_count == 1 && section_display_aid == a[0].aid, "Enter locates the selected article");
		CHECK(show_top_count == 2, "favorite header is redrawn after locating");
		CHECK(any_line_contains(" 编  号   发 布 者"), "favorite header replaces the visited screen");
	}

	// A deleted favorite article must not enter the section list or the deleted-article viewer
	reset_state();
	a[0].visible = 0;
	g_page_count = 1;
	g_page_art_count[0] = 1;
	g_page_art_count[1] = 0;
	g_page_articles[0][0] = &a[0];
	g_page_snames[0][0] = "S1";
	{
		const int k[] = {CR, KEY_LEFT};
		set_keys(k, 2);
		CHECK(article_favor_display(&BBS_article_favor) == 0, "deleted favorite exits cleanly");
		CHECK(section_display_count == 0, "deleted favorite does not enter the section list");
		CHECK(press_any_key_count == 1, "deleted favorite waits for a key on the notice");
		CHECK(any_line_contains("该文章已被删除"), "deleted favorite shows the deletion notice");
		CHECK(show_top_count == 2, "favorite header is restored after the notice");
	}
	a[0].visible = 1;

	// Two pages; first page has two entries; drive help, switch name twice, resize, down, unset, locate, exit
	reset_state();
	g_page_count = 2;
	g_page_art_count[0] = 2;
	g_page_art_count[1] = 1;
	g_page_articles[0][0] = &a[0];
	g_page_articles[0][1] = &a[1];
	g_page_articles[1][0] = &a[2];
	g_page_snames[0][0] = "S1";
	g_page_snames[0][1] = "S2";
	g_page_snames[1][0] = "S3";
	g_list_rows = 20;
	key_resize_rows = 18;
	set_keys(keys_loop, 8);
	CHECK(article_favor_display(&BBS_article_favor) == 0, "display returns 0 on exit");
	CHECK(show_top_count >= 3, "screen drawn for each command");
	CHECK(any_line_contains(" 编  号   版块名称") && any_line_contains(" 编  号   发 布 者"),
		  "name mode toggled and restored");
	CHECK(display_file_count == 1 && strcmp(display_file_name, DATA_ARTICLE_HELP) == 0, "help shows read help");
	CHECK(section_display_count == 1 && strcmp(section_display_sname, "S2") == 0 && section_display_aid == 2,
		  "Enter locates the selected article");
	CHECK(favor_set_count == 1 && favor_set_aid == 2 && favor_set_state == 0, "- removes the selected favorite");
	CHECK(wait_min_count >= 1, "resize checks the minimum screen size");
	CHECK(query_last_page_size == 18, "resize requeries with the new window height");
	CHECK(show_bottom_count > 0 && strstr(bottom_msg, "[第") != NULL, "page footer is drawn");
	CHECK(online_update_count > 0 && strcmp(online_update_action, "ARTICLE_FAVOR") == 0,
		  "online state refreshed with the favorite action");

	reset_state();
	g_page_count = 1;
	g_page_art_count[0] = 0;
	g_page_art_count[1] = 0;
	set_keys(keys_empty, 5);
	CHECK(article_favor_display(&BBS_article_favor) == 0, "empty favorite list exits cleanly");
	CHECK(query_calls >= 1 && favor_set_count == 0 && section_display_count == 0,
		  "empty list never removes or locates an article");
	CHECK(strstr(bottom_msg, "[第") != NULL && strstr(bottom_msg, "/") != NULL && strstr(bottom_msg, "页]") != NULL,
		  "empty list footer reports one page");

	reset_state();
	query_ret = -1;
	set_keys(keys_qerr, 1);
	CHECK(article_favor_display(&BBS_article_favor) == -2, "query error is reported");

	// A resize that reports the window too small ends the screen
	reset_state();
	g_page_count = 1;
	g_page_art_count[0] = 1;
	g_page_articles[0][0] = &a[0];
	g_page_snames[0][0] = "S1";
	{
		const int k[] = {KEY_RESIZE};
		set_keys(k, 1);
		key_resize_rows = 16;
		wait_min_ret = -1;
		CHECK(article_favor_display(&BBS_article_favor) == 0, "too-small window ends the screen");
	}

	// Re-entry after a locate that changed the window height recomputes the page grid
	// A query that removes the last items on page 1 shrinks page_count and falls back to page 0
	reset_state();
	g_page_count = 2;
	g_page_art_count[0] = 2;
	g_page_art_count[1] = 1;
	g_page_articles[0][0] = &a[0];
	g_page_articles[0][1] = &a[1];
	g_page_articles[1][0] = &a[2];
	g_page_snames[0][0] = "S1";
	g_page_snames[0][1] = "S2";
	g_page_snames[1][0] = "S3";
	g_list_rows = 20;
	g_shrink_page1 = 1;
	{
		const int k[] = {KEY_PGDN, KEY_LEFT};
		set_keys(k, 2);
		CHECK(article_favor_display(&BBS_article_favor) == 0, "shrinking page count returns to the valid page");
		CHECK(query_last_page_id == 0 && query_calls >= 3, "display clamps page_id and re-queries page 0");
	}

	// Re-entry after a locate that changed the window height recomputes the page grid
	reset_state();
	g_page_count = 1;
	g_page_art_count[0] = 2;
	g_page_articles[0][0] = &a[0];
	g_page_articles[0][1] = &a[1];
	g_page_snames[0][0] = "S1";
	g_page_snames[0][1] = "S2";
	section_display_new_rows = 10;
	{
		const int k[] = {CR, KEY_LEFT};
		set_keys(k, 2);
		CHECK(article_favor_display(&BBS_article_favor) == 0, "window change after locate is handled");
		CHECK(query_last_page_size == 10 && wait_min_count == 1, "list requeries at the new height after locate");
	}

	log_end();
	unlink("~test_article_favor_display.log");
	unlink("~test_article_favor_display_error.log");

	printf("article_favor_display: %d of %d checks passed\n", check_count - failed_count, check_count);

	return (failed_count == 0 ? 0 : 1);
}
