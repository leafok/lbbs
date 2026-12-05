/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * test_section_list_display
 *   - tester for the page grid and the reader keys of the article list
 *
 * Copyright (C) 2004-2026  Leaflet <leaflet@leafok.com>
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "article_cache.h"
#include "article_del.h"
#include "article_favor.h"
#include "article_op.h"
#include "article_post.h"
#include "article_view_log.h"
#include "bbs.h"
#include "common.h"
#include "io.h"
#include "log.h"
#include "login.h"
#include "menu.h"
#include "menu_proc.h"
#include "screen.h"
#include "section_list.h"
#include "section_list_display.h"
#include "section_list_loader.h"
#include "str_process.h"
#include "user_info_display.h"
#include "user_list.h"
#include "user_list_display.h"
#include "user_priv.h"
#include <stdio.h>
#include <string.h>
#include <unistd.h>

// The grid helpers of section_list_display.c are static, so the module is taken in as source
// instead of linked. What it reaches beyond these helpers is either a display entry point that
// would write to a terminal, or a lookup that would read the shared-memory index of a running
// server. Both are answered here: the screen calls record what they were asked to do and the
// page grid returns a scripted answer. src/bbs.c, src/common.c, src/user_priv.c, src/log.c and
// src/str_process.c are linked for real because the constants they own are what the list is
// built from.
#include <section_list_display.c>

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
		printf("FAILED: %s = [%.40s], expected [%.40s]\n", what, actual, expected);
	}
}

// The window height the list pages itself over, and the answer screen_wait_min_size() gives when
// a sub-screen has to wait for the client to grow back. Both are read repeatedly inside one call,
// so they are scripted values rather than a sequence.
static int list_rows = BBS_article_limit_per_page;
static int wait_min_size_result = 0;
static int wait_min_size_count;

int screen_list_rows(void)
{
	return list_rows;
}

int screen_wait_min_size(void)
{
	wait_min_size_count++;

	return wait_min_size_result;
}

int screen_rows = SCREEN_ROWS;
int screen_cols = SCREEN_COLS;

// The last query the list made of the article index, so a test can name the grid it was given
static int query_result = 0;
static int query_page_id;
static int query_page_size;
static int query_article_count = 0;
static int query_page_count = 1;
static int query_ontop_offset = 0;
static ARTICLE fake_articles[BBS_article_limit_per_page];

int query_section_articles(SECTION_LIST *p_section, int page_id, int page_size, const ARTICLE *p_articles[],
						   int *p_article_count, int *p_page_count, int *p_ontop_start_offset)
{
	int i;

	(void)p_section;

	query_page_id = page_id;
	query_page_size = page_size;

	if (query_result < 0)
	{
		return query_result;
	}

	for (i = 0; i < query_article_count; i++)
	{
		p_articles[i] = &fake_articles[i];
	}

	*p_article_count = query_article_count;
	*p_page_count = query_page_count;
	*p_ontop_start_offset = query_ontop_offset;

	return 0;
}

// The answer of a scan through the index, in the 20-per-page grid the loader stores its
// bookmarks in
static int locate_result = 1;
static int locate_direction;
static int locate_step;
static int locate_page20 = 0;
static int locate_offset20 = 0;
static int locate_article_count = 0;

int locate_article_in_section(SECTION_LIST *p_section, const ARTICLE *p_article_cur, int direction, int step,
							  int *p_page_id, int *p_visible_offset, int *p_article_count)
{
	(void)p_section;
	(void)p_article_cur;

	locate_direction = direction;
	locate_step = step;

	if (locate_result <= 0)
	{
		return locate_result;
	}

	*p_page_id = locate_page20;
	*p_visible_offset = locate_offset20;
	*p_article_count = locate_article_count;

	return 1;
}

static SECTION_LIST fake_section;
static ARTICLE fake_article;

int prints(const char *format, ...)
{
	(void)format;

	return 0;
}

void moveto(int row, int col)
{
	(void)row;
	(void)col;
}

void clearscr(void)
{
}

void clrtoeol(void)
{
}

void clrline(int line_begin, int line_end)
{
	(void)line_begin;
	(void)line_end;
}

// The rest of the module: display entry points and index lookups that a page of this test never
// reaches. They return without doing anything, only so the module links.
int iflush(void)
{
	return 0;
}

int igetch(int timeout)
{
	(void)timeout;

	return -1;
}

int outc(char c)
{
	(void)c;

	return 0;
}

int press_any_key(void)
{
	return 0;
}

int user_online_update(const char *action)
{
	(void)action;

	return 1;
}

int display_file(const char *filename, int eof_exit)
{
	(void)filename;
	(void)eof_exit;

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

int get_data(int row, int col, char *prompt, char *buffer, int buffer_length, int max_display_len)
{
	(void)row;
	(void)col;
	(void)prompt;
	(void)buffer_length;
	(void)max_display_len;

	buffer[0] = '\0';

	return -1;
}

int show_top(const char *str_left, const char *str_center, const char *str_right)
{
	(void)str_left;
	(void)str_center;
	(void)str_right;

	return 0;
}

int show_bottom(const char *msg)
{
	(void)msg;

	return 0;
}

int display_menu(MENU_SET *p_menu_set)
{
	(void)p_menu_set;

	return 0;
}

int menu_control(MENU_SET *p_menu_set, int key)
{
	(void)p_menu_set;
	(void)key;

	return 0;
}

int display_article_meta(int32_t aid)
{
	(void)aid;

	return 0;
}

int article_post(const SECTION_LIST *p_section, ARTICLE *p_article_new)
{
	(void)p_section;
	(void)p_article_new;

	return 0;
}

int article_reply(const SECTION_LIST *p_section, const ARTICLE *p_article, ARTICLE *p_article_new)
{
	(void)p_section;
	(void)p_article;
	(void)p_article_new;

	return 0;
}

int article_modify(const SECTION_LIST *p_section, const ARTICLE *p_article, ARTICLE *p_article_new)
{
	(void)p_section;
	(void)p_article;
	(void)p_article_new;

	return 0;
}

int article_del(const SECTION_LIST *p_section, const ARTICLE *p_article)
{
	(void)p_section;
	(void)p_article;

	return 0;
}

int article_excerption_set(SECTION_LIST *p_section, int32_t aid, int8_t set)
{
	(void)p_section;
	(void)aid;
	(void)set;

	return 0;
}

// section_list_display.c reads the flag through this accessor, whose cache lives in
// src/article_op.c and is therefore not linked here; returning the shared-memory field is what
// the accessor itself does on a miss, so the stub keeps that behaviour
int8_t article_excerption_of(const ARTICLE *p_article)
{
	return (p_article == NULL) ? 0 : p_article->excerption;
}

int article_favor_check(int32_t aid, const ARTICLE_FAVOR *p_favor)
{
	(void)aid;
	(void)p_favor;

	return 0;
}

int article_favor_set(int32_t aid, ARTICLE_FAVOR *p_favor, int state)
{
	(void)aid;
	(void)p_favor;
	(void)state;

	return 0;
}

int article_view_log_is_viewed(int32_t aid, const ARTICLE_VIEW_LOG *p_view_log)
{
	(void)aid;
	(void)p_view_log;

	return 0;
}

int article_view_log_set_viewed(int32_t aid, ARTICLE_VIEW_LOG *p_view_log)
{
	(void)aid;
	(void)p_view_log;

	return 0;
}

ARTICLE_FAVOR BBS_article_favor;
ARTICLE_VIEW_LOG BBS_article_view_log;

ARTICLE *article_block_find_by_aid(int32_t aid)
{
	(void)aid;

	return NULL;
}

SECTION_LIST *section_list_find_by_name(const char *sname)
{
	(void)sname;

	return NULL;
}

SECTION_LIST *section_list_find_by_sid(int32_t sid)
{
	(void)sid;

	return NULL;
}

int get_section_index(SECTION_LIST *p_section)
{
	(void)p_section;

	return 0;
}

int get_section_info(SECTION_LIST *p_section, char *sname, char *stitle, char *master_list)
{
	(void)p_section;
	(void)stitle;
	(void)master_list;

	sname[0] = '\0';

	return 0;
}

int last_article_in_section(SECTION_LIST *p_section, const ARTICLE **pp_article)
{
	(void)p_section;

	*pp_article = NULL;

	return 0;
}

int scan_article_in_section_by_uid(SECTION_LIST *p_section, const ARTICLE *p_article_cur, int direction,
								   int32_t uid, const ARTICLE **pp_article)
{
	(void)p_section;
	(void)p_article_cur;
	(void)direction;
	(void)uid;

	*pp_article = NULL;

	return 0;
}

int scan_article_in_section_by_username(SECTION_LIST *p_section, const ARTICLE *p_article_cur, int direction,
										const char *username, const ARTICLE **pp_article)
{
	(void)p_section;
	(void)p_article_cur;
	(void)direction;
	(void)username;

	*pp_article = NULL;

	return 0;
}

int scan_article_in_section_by_title(SECTION_LIST *p_section, const ARTICLE *p_article_cur, int direction,
									 const char *title, const ARTICLE **pp_article)
{
	(void)p_section;
	(void)p_article_cur;
	(void)direction;
	(void)title;

	*pp_article = NULL;

	return 0;
}

int scan_unread_article_in_section(SECTION_LIST *p_section, const ARTICLE *p_article_cur,
								   const ARTICLE **pp_article_unread)
{
	(void)p_section;
	(void)p_article_cur;

	*pp_article_unread = NULL;

	return 0;
}

int query_user_info_by_uid(int32_t uid, USER_INFO *p_user, char *p_intro_buf, size_t intro_buf_len)
{
	(void)uid;
	(void)p_user;
	(void)intro_buf_len;

	p_intro_buf[0] = '\0';

	return 0;
}

int query_user_info_by_username(const char *username_prefix, int max_user_cnt, int32_t uid_list[],
								char username_list[][BBS_username_max_len + 1])
{
	(void)username_prefix;
	(void)max_user_cnt;
	(void)uid_list;
	(void)username_list;

	return 0;
}

int user_info_display(USER_INFO *p_user_info)
{
	(void)p_user_info;

	return 0;
}

int user_list_search(void)
{
	return 0;
}

int get_menu_shm_readonly(MENU_SET *p_menu_set)
{
	(void)p_menu_set;

	return 0;
}

int detach_menu_shm(MENU_SET *p_menu_set)
{
	(void)p_menu_set;

	return 0;
}

int get_section_ex_menu_set(SECTION_LIST *p_section, MENU_SET *p_ex_menu_set)
{
	(void)p_section;
	(void)p_ex_menu_set;

	return 0;
}

int show_top10_menu(void *param)
{
	(void)param;

	return 0;
}

SECTION_LIST_POOL *p_section_list_pool = NULL;

int article_cache_width_select(int cols)
{
	(void)cols;

	return 0;
}

int article_cache_load_width(ARTICLE_CACHE *p_cache, const char *cache_dir, const ARTICLE *p_article, int cols)
{
	(void)p_cache;
	(void)cache_dir;
	(void)p_article;
	(void)cols;

	return 0;
}

int article_cache_unload(ARTICLE_CACHE *p_cache)
{
	(void)p_cache;

	return 0;
}

// The grid every test starts from: a 20-row window on the first page, a loader that answers, and
// no article pinned on top
static void grid_reset(int rows)
{
	list_rows = rows;
	wait_min_size_result = 0;
	wait_min_size_count = 0;
	query_result = 0;
	query_article_count = 0;
	query_page_count = 1;
	query_ontop_offset = 0;
	locate_result = 1;
	locate_page20 = 0;
	locate_offset20 = 0;
	locate_article_count = 0;
}

static void test_resync_grid(void)
{
	int page_id;
	int selected_index;
	int page_size;

	printf("Testing #1: the grid follows the window height ...\n");

	// Nothing to do while the page already fits the window
	grid_reset(20);
	page_id = 3;
	selected_index = 7;
	page_size = 20;
	check_int(section_list_resync_grid(&page_id, &selected_index, &page_size), 0, "unchanged height");
	check_int(page_id, 3, "unchanged height keeps the page");
	check_int(selected_index, 7, "unchanged height keeps the row");
	check_int(wait_min_size_count, 0, "unchanged height does not wait for the window");

	// A shorter window re-cuts the same article out of the list: the position the reader was
	// looking at is what has to survive, not the page number
	grid_reset(15);
	page_id = 2;
	selected_index = 7;
	page_size = 20;
	check_int(section_list_resync_grid(&page_id, &selected_index, &page_size), 1, "shrunken window resyncs");
	check_int(page_size, 15, "page size follows the window");
	check_int(page_id * page_size + selected_index, 47, "shrunken window keeps the position");

	grid_reset(24);
	page_id = 1;
	selected_index = 5;
	page_size = 15;
	check_int(section_list_resync_grid(&page_id, &selected_index, &page_size), 1, "grown window resyncs");
	check_int(page_id, 0, "grown window page");
	check_int(selected_index, 20, "grown window row");
	check_int(page_id * page_size + selected_index, 20, "grown window keeps the position");

	// The first article stays the first article at any height
	grid_reset(9);
	page_id = 0;
	selected_index = 0;
	page_size = 20;
	check_int(section_list_resync_grid(&page_id, &selected_index, &page_size), 1, "top of the list resyncs");
	check_int(page_id, 0, "top stays on the first page");
	check_int(selected_index, 0, "top stays on the first row");

	// A window too small to draw a list leaves the grid alone and says so: the caller must not
	// repaint rows that are not there
	grid_reset(10);
	wait_min_size_result = -1;
	page_id = 2;
	selected_index = 7;
	page_size = 20;
	check_int(section_list_resync_grid(&page_id, &selected_index, &page_size), -1, "a refused window is reported");
	check_int(wait_min_size_count, 1, "a refused window waited once");
	check_int(page_id, 2, "a refused window leaves the page");
	check_int(selected_index, 7, "a refused window leaves the row");
	check_int(page_size, 20, "a refused window leaves the page size");
}

static void test_locate(void)
{
	int page_id = -1;
	int selected_index = -1;

	printf("Testing #2: a bookmark converts into the current grid ...\n");

	// The loader counts in pages of BBS_article_limit_per_page; the reader sees pages of the
	// window height, and article 47 is article 47 either way
	grid_reset(20);
	locate_page20 = 2;
	locate_offset20 = 7;
	check_int(section_list_locate(&fake_section, &fake_article, 1, 3, &page_id, &selected_index), 1, "found at 20 rows");
	check_int(page_id, 2, "page at 20 rows");
	check_int(selected_index, 7, "row at 20 rows");
	check_int(locate_direction, 1, "direction reaches the loader");
	check_int(locate_step, 3, "step reaches the loader");

	list_rows = 15;
	check_int(section_list_locate(&fake_section, &fake_article, -1, 1, &page_id, &selected_index), 1, "found at 15 rows");
	check_int(page_id, 3, "page at 15 rows");
	check_int(selected_index, 2, "row at 15 rows");

	list_rows = 24;
	check_int(section_list_locate(&fake_section, &fake_article, 1, 1, &page_id, &selected_index), 1, "found at 24 rows");
	check_int(page_id, 1, "page at 24 rows");
	check_int(selected_index, 23, "row at 24 rows");

	// The last article of a 20-per-page bookmark lands on the last row of a shorter window
	list_rows = 10;
	locate_page20 = 4;
	locate_offset20 = 19;
	check_int(section_list_locate(&fake_section, &fake_article, 1, 1, &page_id, &selected_index), 1, "found at the tail");
	check_int(page_id, 9, "tail page at 10 rows");
	check_int(selected_index, 9, "tail row at 10 rows");

	// No article to find: the caller keeps the grid it had
	list_rows = 20;
	page_id = 1;
	selected_index = 2;
	locate_result = 0;
	check_int(section_list_locate(&fake_section, &fake_article, 1, 1, &page_id, &selected_index), 0, "not found");
	check_int(page_id, 1, "not found leaves the page");
	check_int(selected_index, 2, "not found leaves the row");

	locate_result = -1;
	check_int(section_list_locate(&fake_section, &fake_article, 1, 1, &page_id, &selected_index), -1, "loader error");
	check_int(page_id, 1, "loader error leaves the page");
}

static void test_query_view(void)
{
	const ARTICLE *articles[BBS_article_limit_per_page];
	int ontop[BBS_article_limit_per_page];
	int article_count = -1;
	int page_count = -1;
	int i;

	printf("Testing #3: one page of articles and the pinned ones ...\n");

	// Pinned articles are the first ones the loader hands back from its on-top offset, and the
	// list marks them so the reader can tell them from the page's own articles
	grid_reset(20);
	query_article_count = 5;
	query_ontop_offset = 2;
	for (i = 0; i < BBS_article_limit_per_page; i++)
	{
		ontop[i] = -1;
	}

	check_int(section_list_query_view(&fake_section, 1, articles, ontop, &article_count, &page_count), 0, "query ok");
	check_int(article_count, 5, "article count reaches the caller");
	check_int(page_count, 1, "page count reaches the caller");
	check_int(ontop[0], 0, "first article is not pinned");
	check_int(ontop[1], 0, "second article is not pinned");
	check_int(ontop[2], 1, "third article is pinned");
	check_int(ontop[3], 1, "fourth article is pinned");
	check_int(ontop[4], 1, "fifth article is pinned");
	check_int(ontop[5], -1, "nothing past the page is marked");

	// The grid the loader is asked for is the current window, not the page the caller was left on
	grid_reset(15);
	check_int(section_list_query_view(&fake_section, 2, articles, ontop, &article_count, &page_count), 0, "query after resize");
	check_int(query_page_size, 15, "page size follows the window");
	check_int(query_page_id, 2, "page id passes through");

	// A loader that refuses takes its error straight to the caller, with the marks untouched
	grid_reset(20);
	query_result = -3;
	ontop[0] = 7;
	check_int(section_list_query_view(&fake_section, 0, articles, ontop, &article_count, &page_count), -3, "loader error passes through");
	check_int(ontop[0], 7, "a failed query marks nothing");

	// An empty page is a valid answer: no article, so no marks at all
	grid_reset(20);
	query_article_count = 0;
	check_int(section_list_query_view(&fake_section, 0, articles, ontop, &article_count, &page_count), 0, "empty page");
	check_int(article_count, 0, "empty page has no articles");
}

// The reader keys are the status-bar text and the remapping between the plain list and the
// same-topic reading mode, which is a file-static and therefore carries across calls.
static void test_key_handler(void)
{
	DISPLAY_CTX ctx;
	int key;

	printf("Testing #4: the reader keys ...\n");

	// The list opens in the plain mode: the bar offers movement keys, not topic reading
	memset(&ctx, 0, sizeof(ctx));
	key = 0;
	check_int(display_article_key_handler(&key, &ctx), 0, "key 0 is handled here");
	check_int(key, 0, "key 0 stays 0");
	check_str(ctx.msg,
			  "| 返回[\033[32m←\033[33m,\033[32mESC\033[33m] "
			  "移动[\033[32m↑\033[33m/\033[32m↓\033[33m/\033[32mPgUp\033[33m/\033[32mPgDn\033[33m] "
			  "切换[\033[32mp\033[33m] 回复[\033[32mr\033[33m] 帮助[\033[32mh\033[33m] |",
			  "the plain bar");

	// 'p' flips into topic reading and the bar it repaints in the same call names the keys the
	// mode actually answers to
	memset(&ctx, 0, sizeof(ctx));
	key = 'p';
	check_int(display_article_key_handler(&key, &ctx), 0, "'p' is consumed here");
	check_int(key, 0, "'p' does not reach the list");
	check_str(ctx.msg,
			  "| 返回[\033[32m←\033[33m,\033[32mESC\033[33m] "
			  "同主题阅读[\033[32m↑\033[33m/\033[32m↓\033[33m] "
			  "切换[\033[32mp\033[33m] 回复[\033[32mr\033[33m] 帮助[\033[32mh\033[33m] |",
			  "the topic bar");

	// The same-topic reading keys mean page-by-page while the mode is on ...
	memset(&ctx, 0, sizeof(ctx));
	key = 'j';
	check_int(display_article_key_handler(&key, &ctx), 1, "'j' moves in topic mode");
	check_int(key, KEY_PGDN, "'j' pages down in topic mode");

	memset(&ctx, 0, sizeof(ctx));
	key = 'k';
	check_int(display_article_key_handler(&key, &ctx), 1, "'k' moves in topic mode");
	check_int(key, KEY_PGUP, "'k' pages up in topic mode");

	// ... and one article at a time when it is off, which is what Ctrl('X') toggles back to
	memset(&ctx, 0, sizeof(ctx));
	key = Ctrl('X');
	check_int(display_article_key_handler(&key, &ctx), 0, "Ctrl('X') is consumed here");
	check_int(key, 0, "Ctrl('X') does not reach the list");

	memset(&ctx, 0, sizeof(ctx));
	key = 'j';
	check_int(display_article_key_handler(&key, &ctx), 1, "'j' moves in plain mode");
	check_int(key, KEY_DOWN, "'j' steps down in plain mode");

	memset(&ctx, 0, sizeof(ctx));
	key = 'k';
	check_int(display_article_key_handler(&key, &ctx), 1, "'k' moves in plain mode");
	check_int(key, KEY_UP, "'k' steps up in plain mode");

	// At the edges of the list the arrows become page steps only when there is nothing left to
	// step to; in the middle they are passed through as they arrived
	memset(&ctx, 0, sizeof(ctx));
	ctx.reach_end = 1;
	key = KEY_DOWN;
	check_int(display_article_key_handler(&key, &ctx), 1, "down at the end is handled");
	check_int(key, KEY_DOWN, "down at the end stays down in plain mode");

	memset(&ctx, 0, sizeof(ctx));
	key = KEY_DOWN;
	check_int(display_article_key_handler(&key, &ctx), 0, "down in the middle is left alone");
	check_int(key, KEY_DOWN, "down in the middle is unchanged");

	memset(&ctx, 0, sizeof(ctx));
	key = KEY_UP;
	check_int(display_article_key_handler(&key, &ctx), 0, "up in the middle is left alone");
	check_int(key, KEY_UP, "up in the middle is unchanged");

	memset(&ctx, 0, sizeof(ctx));
	ctx.reach_end = 1;
	key = KEY_END;
	check_int(display_article_key_handler(&key, &ctx), 1, "end at the tail is handled");
	check_int(key, KEY_DOWN, "end at the tail steps in plain mode");

	memset(&ctx, 0, sizeof(ctx));
	ctx.reach_begin = 1;
	key = KEY_HOME;
	check_int(display_article_key_handler(&key, &ctx), 1, "home at the head is handled");
	check_int(key, KEY_UP, "home at the head steps in plain mode");

	// Topic mode turns the same edge keys into page steps
	memset(&ctx, 0, sizeof(ctx));
	key = 'p';
	display_article_key_handler(&key, &ctx);
	ctx.reach_end = 1;
	key = KEY_PGDN;
	check_int(display_article_key_handler(&key, &ctx), 1, "page down at the tail is handled");
	check_int(key, KEY_PGDN, "page down at the tail stays a page");

	memset(&ctx, 0, sizeof(ctx));
	ctx.reach_begin = 1;
	key = KEY_UP;
	check_int(display_article_key_handler(&key, &ctx), 1, "up at the head is handled in topic mode");
	check_int(key, KEY_PGUP, "up at the head pages in topic mode");

	// Reply and the two topic jumps are commands the list acts on, and the bar keeps its text
	memset(&ctx, 0, sizeof(ctx));
	key = 'r';
	check_int(display_article_key_handler(&key, &ctx), 1, "'r' is a command");
	check_int(key, 'r', "'r' passes through unchanged");
	check_int(ctx.msg[0], 0, "a command sets no bar text");

	memset(&ctx, 0, sizeof(ctx));
	key = '=';
	check_int(display_article_key_handler(&key, &ctx), 1, "'=' is a command");
	memset(&ctx, 0, sizeof(ctx));
	key = '\\';
	check_int(display_article_key_handler(&key, &ctx), 1, "'\\' is a command");

	// Backspace is a command too, and everything else stays unread
	memset(&ctx, 0, sizeof(ctx));
	key = 'q';
	check_int(display_article_key_handler(&key, &ctx), 0, "'q' is left to the list");
	check_int(key, 'q', "'q' is unchanged");

	// Leave the mode as the list opens in it, so a run of this test twice in a row behaves the
	// same way
	key = 'p';
	display_article_key_handler(&key, &ctx);
}

int main(int argc, char *argv[])
{
	(void)argc;
	(void)argv;

	if (log_begin("~test_section_list_display.log", "~test_section_list_display_error.log") < 0)
	{
		printf("Open log error\n");
		return -1;
	}

	log_common_redir(STDOUT_FILENO);
	log_error_redir(STDERR_FILENO);

	test_resync_grid();
	test_locate();
	test_query_view();
	test_key_handler();

	if (failed_count > 0)
	{
		printf("Failed: %d of %d checks\n", failed_count, check_count);

		log_end();
		unlink("~test_section_list_display.log");
		unlink("~test_section_list_display_error.log");

		return -1;
	}

	printf("Done\n");

	log_end();
	unlink("~test_section_list_display.log");
	unlink("~test_section_list_display_error.log");

	return 0;
}
