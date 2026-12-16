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
#include <stdarg.h>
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

static char out_buf[65536];
static int moveto_count = 0;
static int outc_count = 0;
static int iflush_count = 0;
static int press_count = 0;
static char top_left[LINE_BUFFER_LEN];
static char top_center[LINE_BUFFER_LEN];
static char top_right[LINE_BUFFER_LEN];
static char bottom_last[LINE_BUFFER_LEN];
static char file_last[128];
static int display_file_count = 0;
static int display_menu_count = 0;
static int menu_control_ret = 0;
static int menu_control_count = 0;
static int online_update_count = 0;
static char online_action[32];
static int user_list_search_count = 0;
static int user_info_display_count = 0;

static void out_append(const char *s)
{
	size_t used = strlen(out_buf);
	size_t n = strlen(s);

	if (used + n + 1 > sizeof(out_buf))
	{
		n = sizeof(out_buf) - 1 - used;
	}
	memcpy(out_buf + used, s, n);
	out_buf[used + n] = '\0';
}

int prints(const char *format, ...)
{
	char tmp[4096];
	va_list ap;
	int n;

	va_start(ap, format);
	n = vsnprintf(tmp, sizeof(tmp), format, ap);
	va_end(ap);
	if (n > 0)
	{
		out_append(tmp);
	}
	return n;
}

void moveto(int row, int col)
{
	(void)row;
	(void)col;
	moveto_count++;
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

int iflush(void)
{
	iflush_count++;
	return 0;
}

static int key_queue[64];
static int key_len = 0;
static int key_pos = 0;

int igetch(int timeout)
{
	(void)timeout;
	if (key_pos < key_len)
	{
		return key_queue[key_pos++];
	}
	return KEY_NULL;
}

int outc(char c)
{
	char s[2] = {c, '\0'};

	out_append(s);
	outc_count++;
	return 0;
}

int press_any_key(void)
{
	press_count++;
	return 0;
}

int user_online_update(const char *action)
{
	online_update_count++;
	snprintf(online_action, sizeof(online_action), "%s", action != NULL ? action : "(null)");
	return 1;
}

int display_file(const char *filename, int eof_exit)
{
	(void)eof_exit;
	display_file_count++;
	snprintf(file_last, sizeof(file_last), "%s", filename != NULL ? filename : "");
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
	if (p_line_start != NULL)
	{
		*p_line_start = 0;
	}

	return KEY_LEFT;
}

int get_data(int row, int col, char *prompt, char *buffer, int buffer_length, int max_display_len)
{
	(void)row;
	(void)col;
	(void)prompt;
	(void)max_display_len;

	if (buffer_length > 0)
	{
		buffer[0] = '\0';
	}

	return -1;
}

int show_top(const char *str_left, const char *str_center, const char *str_right)
{
	snprintf(top_left, sizeof(top_left), "%s", str_left != NULL ? str_left : "");
	snprintf(top_center, sizeof(top_center), "%s", str_center != NULL ? str_center : "");
	snprintf(top_right, sizeof(top_right), "%s", str_right != NULL ? str_right : "");
	return 0;
}

int show_bottom(const char *msg)
{
	snprintf(bottom_last, sizeof(bottom_last), "%s", msg != NULL ? msg : "");
	return 0;
}

int display_menu(MENU_SET *p_menu_set)
{
	(void)p_menu_set;
	display_menu_count++;
	return 0;
}

int menu_control(MENU_SET *p_menu_set, int key)
{
	(void)p_menu_set;
	(void)key;
	menu_control_count++;
	return menu_control_ret;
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

static int favor_check_ret = 0;
static int view_check_ret = 0;

int article_favor_check(int32_t aid, const ARTICLE_FAVOR *p_favor)
{
	(void)aid;
	(void)p_favor;

	return favor_check_ret;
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

	return view_check_ret;
}

int article_view_log_set_viewed(int32_t aid, ARTICLE_VIEW_LOG *p_view_log)
{
	(void)aid;
	(void)p_view_log;

	return 0;
}

ARTICLE_FAVOR BBS_article_favor;
ARTICLE_VIEW_LOG BBS_article_view_log;

static SECTION_LIST *section_find_result = NULL;
static ARTICLE *article_find_result = NULL;
static int section_info_ret = 0;
static const char *section_info_stitle = "Section Title";
static const char *section_info_master = "";

ARTICLE *article_block_find_by_aid(int32_t aid)
{
	return article_find_result;
}

SECTION_LIST *section_list_find_by_name(const char *sname)
{
	(void)sname;

	return section_find_result;
}

SECTION_LIST *section_list_find_by_sid(int32_t sid)
{
	(void)sid;

	return section_find_result;
}

int get_section_index(SECTION_LIST *p_section)
{
	(void)p_section;

	return 0;
}

int get_section_info(SECTION_LIST *p_section, char *sname, char *stitle, char *master_list)
{
	(void)p_section;
	if (section_info_ret < 0)
	{
		return section_info_ret;
	}
	if (sname != NULL)
	{
		snprintf(sname, BBS_section_name_max_len + 1, "S1");
	}
	if (stitle != NULL)
	{
		snprintf(stitle, BBS_section_title_max_len + 1, "%s",
				 section_info_stitle != NULL ? section_info_stitle : "");
	}
	if (master_list != NULL)
	{
		unsigned int msize = (unsigned int)((BBS_username_max_len + 1) * 3 + 1);

		snprintf(master_list, msize, "%s", section_info_master != NULL ? section_info_master : "");
	}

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
	user_info_display_count++;
	return 0;
}

int user_list_search(void)
{
	user_list_search_count++;
	return 0;
}

static int ex_menu_prepare_ret = 0;
static int menu_shm_ret = 0;
static int ex_detach_count = 0;

int get_menu_shm_readonly(MENU_SET *p_menu_set)
{
	(void)p_menu_set;

	return menu_shm_ret;
}

int detach_menu_shm(MENU_SET *p_menu_set)
{
	(void)p_menu_set;
	ex_detach_count++;
	return 0;
}

int get_section_ex_menu_set(SECTION_LIST *p_section, MENU_SET *p_ex_menu_set)
{
	(void)p_section;
	(void)p_ex_menu_set;

	return ex_menu_prepare_ret;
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

static void check_contains(const char *haystack, const char *needle, const char *what)
{
	check_count++;
	if (strstr(haystack, needle) == NULL)
	{
		failed_count++;
		printf("FAILED: %s (missing [%s] in [%.120s])\n", what, needle, haystack);
	}
}

static void display_reset(void)
{
	out_buf[0] = '\0';
	moveto_count = 0;
	outc_count = 0;
	iflush_count = 0;
	press_count = 0;
	top_left[0] = '\0';
	top_center[0] = '\0';
	top_right[0] = '\0';
	bottom_last[0] = '\0';
	file_last[0] = '\0';
	display_file_count = 0;
	display_menu_count = 0;
	menu_control_ret = 0;
	menu_control_count = 0;
	online_update_count = 0;
	online_action[0] = '\0';
	user_list_search_count = 0;
	user_info_display_count = 0;
	key_len = 0;
	key_pos = 0;
	favor_check_ret = 0;
	view_check_ret = 0;
	section_find_result = NULL;
	article_find_result = NULL;
	section_info_ret = 0;
	section_info_stitle = "Section Title";
	section_info_master = "";
	ex_menu_prepare_ret = 0;
	menu_shm_ret = 0;
	ex_detach_count = 0;
	memset(&fake_section, 0, sizeof(fake_section));
	memset(&fake_article, 0, sizeof(fake_article));
	SYS_server_exit = 0;
	BBS_last_access_tm = time(NULL);
	memset(&BBS_priv, 0, sizeof(BBS_priv));
	BBS_priv.uid = 7;
	BBS_priv.level = P_USER;
	setpriv(&BBS_priv, 1, S_LIST | S_POST, 0);
	grid_reset(BBS_article_limit_per_page);
}

static void set_select_keys(const int *keys, int count)
{
	memcpy(key_queue, keys, (size_t)count * sizeof(int));
	key_len = count;
	key_pos = 0;
}

static void test_draw_helpers(void)
{
	ARTICLE a[4];
	const ARTICLE *pa[4];
	int ontop[4] = {1, 0, 0, 0};
	time_t now = time(NULL);

	printf("Testing #5: screen and item drawing ...\n");
	display_reset();

	check_int(section_list_draw_screen("S1", "Board Title", "mod1", 0), 0, "draw screen with master");
	check_contains(top_left, "版主: mod1", "master list is shown");
	check_str(top_right, "讨论区 [S1]", "section name is shown");
	check_contains(out_buf, "昵称", "nickname mode hint");
	check_str(top_center, "Board Title", "title goes to show_top center");

	display_reset();
	section_list_draw_screen("S1", "T", "", 1);
	check_str(top_left, "诚征版主中", "empty master list placeholder");
	check_contains(out_buf, "发布者昵称", "nickname column header");
	check_contains(out_buf, "用户名", "nickname mode toggle hint");

	memset(a, 0, sizeof(a));
	a[0].aid = 10;
	a[0].tid = 0;
	a[0].uid = 7;
	a[0].visible = 1;
	snprintf(a[0].username, sizeof(a[0].username), "me");
	snprintf(a[0].nickname, sizeof(a[0].nickname), "MeNick");
	snprintf(a[0].title, sizeof(a[0].title), "Root Title");
	a[0].sub_dt = now;
	a[1].aid = 11;
	a[1].tid = 10;
	a[1].uid = 9;
	a[1].visible = 1;
	a[1].lock = 1;
	snprintf(a[1].username, sizeof(a[1].username), "other");
	snprintf(a[1].nickname, sizeof(a[1].nickname), "OtherNick");
	snprintf(a[1].title, sizeof(a[1].title), "Re: Root Title");
	a[1].sub_dt = now;
	a[2].aid = 12;
	a[2].tid = 10;
	a[2].uid = 9;
	a[2].visible = 1;
	a[2].excerption = 1;
	a[2].transship = 1;
	snprintf(a[2].username, sizeof(a[2].username), "other");
	snprintf(a[2].nickname, sizeof(a[2].nickname), "OtherNick");
	snprintf(a[2].title, sizeof(a[2].title), "Re: Re: Re: Deep");
	a[2].sub_dt = now - 2 * 366 * 24 * 3600;
	pa[0] = &a[0];
	pa[1] = &a[1];
	pa[2] = &a[2];

	favor_check_ret = 1;
	view_check_ret = 0;
	check_int(section_list_draw_items(pa, 3, 0, ontop), 0, "draw items unviewed");
	check_contains(out_buf, "[提示]", "ontop row marker");
	check_contains(out_buf, "@", "favorite marker on root topic");
	check_contains(out_buf, "● Root Title", "root title gets the bullet");
	check_contains(out_buf, "Re: ... Deep", "repeated Re: prefix collapses");
	check_contains(out_buf, "[转载]", "transship marker");
	check_contains(out_buf, "M", "excerpted unviewed flag");
	check_contains(out_buf, "N", "unviewed flag");
	check_contains(out_buf, "other", "username used when nickname display is off");

	display_reset();
	favor_check_ret = -1;
	view_check_ret = 1;
	section_list_draw_items(pa, 3, 1, ontop);
	check_contains(out_buf, "OtherNick", "nickname used when enabled");
	check_contains(out_buf, "x", "locked viewed article flag");
	check_contains(out_buf, "m", "excerpted viewed flag");
	check_contains(out_buf, "/20", "old article uses month/year time");
}

static void test_select_commands(void)
{
	int page;
	int sel;
	const int keys_cr[] = {CR};
	const int keys_left[] = {KEY_LEFT};
	const int keys_nul[] = {KEY_NULL};
	const int keys_esc[] = {KEY_ESC};
	const int keys_timeout[] = {KEY_TIMEOUT};
	const int keys_timeout_left[] = {KEY_TIMEOUT, KEY_LEFT};
	const int keys_cr_left[] = {CR, KEY_LEFT};
	const int keys_down_left[] = {KEY_DOWN, KEY_LEFT};
	const int keys_up_left[] = {KEY_UP, KEY_LEFT};
	const int keys_dollar[] = {'$'};
	const int keys_end[] = {KEY_END};
	const int keys_home[] = {KEY_HOME};
	const int keys_pgdn[] = {KEY_PGDN, KEY_LEFT};
	const int keys_pgup[] = {KEY_PGUP, KEY_LEFT};
	const int keys_j_left[] = {'j', KEY_LEFT};
	const int keys_k_left[] = {'k', KEY_LEFT};
	const int keys_invalid_left[] = {'q', KEY_LEFT};
	const int keys_esc_cmd[] = {'x'};
	struct
	{
		int key;
		int expected;
		const char *what;
	} cmds[] = {
		{'n', CHANGE_NAME_DISPLAY, "n changes name display"},
		{'E', EDIT_ARTICLE, "E edits the article"},
		{'d', DELETE_ARTICLE, "d deletes the article"},
		{Ctrl('Q'), QUERY_ARTICLE, "Ctrl-Q queries by article"},
		{Ctrl('A'), QUERY_USER, "Ctrl-A queries by user"},
		{'F', SET_FAVOR_ARTICLE, "F favors the article"},
		{'-', UNSET_FAVOR_ARTICLE, "- unfavors the article"},
		{'m', SET_EXCERPTION_ARTICLE, "m toggles excerption"},
		{'=', FIRST_TOPIC_ARTICLE, "= jumps to the first topic"},
		{'\\', LAST_TOPIC_ARTICLE, "\\\\ jumps to the last topic"},
		{'S', SCAN_NEW_ARTICLE, "S scans new articles"},
		{'A', SCAN_ARTICLE_BACKWARD_BY_USER, "A scans back by user"},
		{'a', SCAN_ARTICLE_FORWARD_BY_USER, "a scans forward by user"},
		{'?', SCAN_ARTICLE_BACKWARD_BY_TITLE, "? scans back by title"},
		{'/', SCAN_ARTICLE_FORWARD_BY_TITLE, "/ scans forward by title"},
		{'u', SEARCH_USER, "u starts a user search"},
		{'h', SHOW_HELP, "h shows help"},
		{'x', VIEW_EX_DIR, "x opens the excerption directory"},
		{'H', SHOW_TOP10, "H opens top10"},
		{KEY_RESIZE, REDRAW_SCREEN, "resize redraws"},
		{Ctrl('P'), POST_ARTICLE, "Ctrl-P posts an article"},
	};

	printf("Testing #6: list select commands and navigation ...\n");
	display_reset();
	page = 0;
	sel = 0;
	set_select_keys(keys_nul, 1);
	check_int(section_list_select(1, 3, &page, &sel), EXIT_SECTION, "KEY_NULL exits");
	set_select_keys(keys_esc, 1);
	check_int(section_list_select(1, 3, &page, &sel), EXIT_SECTION, "ESC exits");
	set_select_keys(keys_left, 1);
	check_int(section_list_select(1, 3, &page, &sel), EXIT_SECTION, "Left exits");

	BBS_last_access_tm = time(NULL) - BBS_max_user_idle_time - 1;
	set_select_keys(keys_timeout, 1);
	check_int(section_list_select(1, 3, &page, &sel), EXIT_SECTION, "idle timeout exits");
	BBS_last_access_tm = time(NULL);
	set_select_keys(keys_timeout_left, 2);
	check_int(section_list_select(1, 3, &page, &sel), EXIT_SECTION, "fresh timeout reads the next key");

	for (size_t i = 0; i < sizeof(cmds) / sizeof(cmds[0]); i++)
	{
		set_select_keys(&cmds[i].key, 1);
		check_int(section_list_select(2, 3, &page, &sel), cmds[i].expected, cmds[i].what);
	}

	page = 0;
	sel = 0;
	set_select_keys(keys_cr, 1);
	check_int(section_list_select(1, 3, &page, &sel), VIEW_ARTICLE, "Enter opens the article");
	page = 0;
	sel = 0;
	set_select_keys(keys_cr_left, 2);
	check_int(section_list_select(1, 0, &page, &sel), EXIT_SECTION, "Enter on an empty page is ignored");
	set_select_keys(keys_esc_cmd, 1);
	menu_control_ret = 0;

	page = 0;
	sel = 0;
	set_select_keys(keys_down_left, 2);
	check_int(section_list_select(2, 3, &page, &sel), EXIT_SECTION, "Down moves selection");
	check_int(sel, 1, "selection moved down");
	check_contains(out_buf, ">", "moved row gets cursor");

	page = 0;
	sel = 0;
	set_select_keys(keys_j_left, 2);
	check_int(section_list_select(1, 3, &page, &sel), EXIT_SECTION, "j moves selection on one page");
	check_int(sel, 1, "j moved selection");

	page = 0;
	sel = 0;
	set_select_keys(keys_up_left, 2);
	check_int(section_list_select(2, 3, &page, &sel), CHANGE_PAGE, "Up at head rotates pages");
	check_int(page, 1, "rotated page");
	check_int(sel, 2, "rotated selection");

	page = 0;
	sel = 2;
	set_select_keys(keys_down_left, 2);
	check_int(section_list_select(2, 3, &page, &sel), CHANGE_PAGE, "Down at tail pages forward");
	check_int(page, 1, "next page");
	check_int(sel, 0, "next page head");

	page = 1;
	sel = 2;
	set_select_keys(keys_down_left, 2);
	check_int(section_list_select(2, 3, &page, &sel), CHANGE_PAGE, "Down at final tail wraps to head");

	page = 0;
	sel = 0;
	set_select_keys(keys_end, 1);
	check_int(section_list_select(2, 3, &page, &sel), CHANGE_PAGE, "End jumps to last page");
	check_int(page, 1, "End page");
	check_int(sel, 2, "End selection");

	page = 1;
	sel = 2;
	set_select_keys(keys_end, 1);
	check_int(section_list_select(2, 3, &page, &sel), LAST_SECTION_ARTICLE, "End at the tail asks for the last article");

	page = 0;
	sel = 0;
	set_select_keys(keys_dollar, 1);
	check_int(section_list_select(2, 3, &page, &sel), CHANGE_PAGE, "$ jumps to last page");

	page = 0;
	sel = 0;
	set_select_keys(keys_home, 1);
	check_int(section_list_select(2, 3, &page, &sel), EXIT_SECTION, "Home on page 0 exits via default KEY_NULL");
	check_int(page, 0, "Home stays on page 0");

	page = 1;
	sel = 2;
	set_select_keys(keys_home, 1);
	check_int(section_list_select(2, 3, &page, &sel), CHANGE_PAGE, "Home jumps to page 0");
	check_int(sel, 0, "Home resets selection");

	page = 1;
	sel = 0;
	set_select_keys(keys_k_left, 2);
	check_int(section_list_select(2, 3, &page, &sel), CHANGE_PAGE, "k at page head moves to previous tail");
	check_int(page, 0, "previous page");
	check_int(sel, 19, "previous tail");

	page = 0;
	sel = 0;
	set_select_keys(keys_pgdn, 2);
	check_int(section_list_select(2, 3, &page, &sel), CHANGE_PAGE, "PgDn moves to next page head");
	check_int(page, 1, "PgDn page");

	page = 1;
	sel = 2;
	set_select_keys(keys_pgup, 2);
	check_int(section_list_select(2, 3, &page, &sel), CHANGE_PAGE, "PgUp moves to the previous page tail");
	check_int(page, 0, "PgUp page");
	check_int(sel, 19, "PgUp selection");

	page = 0;
	sel = 0;
	set_select_keys(keys_invalid_left, 2);
	check_int(section_list_select(1, 3, &page, &sel), EXIT_SECTION, "invalid key loops and then exits");

	SYS_server_exit = 1;
	check_int(section_list_select(1, 3, &page, &sel), EXIT_SECTION, "shutdown exits the selector");
}

static void test_display_flow(void)
{
	const int keys_left[] = {KEY_LEFT};
	const int keys_n[] = {'n', KEY_LEFT};
	const int keys_x[] = {'x'};
	const int keys_timeout[] = {KEY_TIMEOUT};
	int ret;

	printf("Testing #7: section_list_display flow and excerption directory ...\n");
	display_reset();
	ret = section_list_display("S1", 0);
	check_int(ret, -1, "missing section returns -1");

	display_reset();
	section_find_result = &fake_section;
	fake_section.sid = 1;
	BBS_priv.g_priv = 0;
	BBS_priv.s_count = 0;
	setpriv(&BBS_priv, 1, S_POST, 0);
	ret = section_list_display("S1", 0);
	check_int(ret, -1, "section without list privilege is refused");

	display_reset();
	section_find_result = &fake_section;
	fake_section.sid = 1;
	section_info_ret = -1;
	ret = section_list_display("S1", 0);
	check_int(ret, -4, "section info failure returns -4");

	display_reset();
	section_find_result = &fake_section;
	fake_section.sid = 1;
	query_result = -1;
	ret = section_list_display("S1", 0);
	check_int(ret, -3, "article query failure returns -3");

	display_reset();
	section_find_result = &fake_section;
	fake_section.sid = 1;
	fake_article.aid = 10;
	article_find_result = &fake_article;
	locate_result = -1;
	ret = section_list_display("S1", 10);
	check_int(ret, -3, "locate failure returns -3");

	display_reset();
	section_find_result = &fake_section;
	fake_section.sid = 1;
	article_find_result = NULL;
	set_select_keys(keys_left, 1);
	ret = section_list_display("S1", 10);
	check_int(ret, 0, "missing located article falls back to the list and exits");

	display_reset();
	section_find_result = &fake_section;
	fake_section.sid = 1;
	section_info_stitle = "My Board";
	section_info_master = "boss";
	query_article_count = 2;
	query_page_count = 1;
	memset(fake_articles, 0, sizeof(fake_articles));
	fake_articles[0].aid = 21;
	fake_articles[0].tid = 0;
	fake_articles[0].uid = 7;
	fake_articles[0].visible = 1;
	snprintf(fake_articles[0].username, sizeof(fake_articles[0].username), "me");
	snprintf(fake_articles[0].title, sizeof(fake_articles[0].title), "Displayed Topic");
	fake_articles[0].sub_dt = time(NULL);
	fake_articles[1] = fake_articles[0];
	fake_articles[1].aid = 22;
	fake_articles[1].tid = 21;
	fake_articles[1].title[0] = '\0';
	snprintf(fake_articles[1].title, sizeof(fake_articles[1].title), "Re: Displayed Topic");
	set_select_keys(keys_left, 1);
	ret = section_list_display("S1", 0);
	check_int(ret, 0, "list displays and exits on Left");
	check_contains(out_buf, "Displayed Topic", "article title is drawn");
	check_str(top_center, "My Board", "section title is shown in the top bar");
	check_contains(top_left, "版主: boss", "master list is shown");
	check_contains(bottom_last, "1", "page info reaches show_bottom");
	check_int(online_update_count >= 2, 1, "online action is refreshed");

	display_reset();
	section_find_result = &fake_section;
	fake_section.sid = 1;
	query_article_count = 1;
	query_page_count = 1;
	memset(fake_articles, 0, sizeof(fake_articles));
	fake_articles[0].aid = 21;
	fake_articles[0].visible = 1;
	snprintf(fake_articles[0].title, sizeof(fake_articles[0].title), "Toggle");
	fake_articles[0].sub_dt = time(NULL);
	set_select_keys(keys_n, 2);
	ret = section_list_display("S1", 0);
	check_int(ret, 0, "n toggles nickname display and returns to the list");
	check_contains(out_buf, "发布者昵称", "nickname mode redraws the header");

	// Excerption directory entry
	display_reset();
	check_int(section_list_ex_dir_display(NULL), -1, "NULL section is refused");
	fake_section.sid = 1;
	fake_section.ex_menu_tm = 0;
	check_int(section_list_ex_dir_display(&fake_section), 0, "closed excerption directory returns 0");
	check_contains(out_buf, "该版块精华区未开放", "closed excerption notice is shown");
	check_int(press_count, 1, "closed notice waits for a key");

	display_reset();
	fake_section.ex_menu_tm = time(NULL);
	ex_menu_prepare_ret = -1;
	check_int(section_list_ex_dir_display(&fake_section), -3, "ex menu build failure returns -3");
	display_reset();
	fake_section.ex_menu_tm = time(NULL);
	menu_shm_ret = -1;
	check_int(section_list_ex_dir_display(&fake_section), -3, "ex menu shm failure returns -3");

	display_reset();
	fake_section.ex_menu_tm = time(NULL);
	menu_control_ret = EXITMENU;
	set_select_keys(keys_x, 1);
	check_int(section_list_ex_dir_display(&fake_section), 0, "ex menu exits on EXITMENU");
	check_int(display_menu_count, 1, "ex menu displayed once");
	check_int(menu_control_count, 1, "ex menu key handled once");
	check_int(ex_detach_count, 1, "ex menu shm detached");

	display_reset();
	fake_section.ex_menu_tm = time(NULL);
	menu_control_ret = REDRAW;
	{
		const int ks[] = {'a', KEY_NULL};

		set_select_keys(ks, 2);
	}
	check_int(section_list_ex_dir_display(&fake_section), 0, "REDRAW redraws then KEY_NULL exits");
	check_int(display_menu_count, 2, "ex menu redrawn");
	check_int(menu_control_count, 1, "one control key before KEY_NULL");

	display_reset();
	fake_section.ex_menu_tm = time(NULL);
	BBS_last_access_tm = time(NULL) - BBS_max_user_idle_time - 1;
	set_select_keys(keys_timeout, 1);
	check_int(section_list_ex_dir_display(&fake_section), 0, "idle timeout exits the ex menu");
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
	test_draw_helpers();
	test_select_commands();
	test_display_flow();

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
