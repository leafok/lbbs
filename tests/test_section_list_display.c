/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * test_section_list_display
 *   - tester for the page grid and the reader keys of the article list
 *
 * Copyright (C) 2004-2005, 2025-2027  Ling YE <leaflet@leafok.com>
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "article_cache.h"
#include "article_del.h"
#include "article_favor.h"
#include "section_favor.h"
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
#include <errno.h>
#include <locale.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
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

static int article_post_ret = 0;
static int article_post_count = 0;
static int article_reply_ret = 0;
static int article_modify_ret = 0;
static int article_del_ret = 0;
static int article_reply_count = 0;
static int article_modify_count = 0;
static int article_del_count = 0;
static int favor_set_ret = 0;
static int favor_set_count = 0;
static int32_t favor_set_aid = 0;
static int favor_set_state = -1;
static int excerption_set_ret = 0;
static int excerption_set_count = 0;
static int excerption_set_value = -1;
static int view_set_ret = 0;
static int view_set_count = 0;
static int32_t view_set_last_aid = 0;
static int last_article_ret = 0;
static ARTICLE *last_article_ptr = NULL;
static int last_article_count = 0;
static int scan_unread_ret = 0;
static ARTICLE *scan_unread_ptr = NULL;
static int scan_uid_ret = 0;
static ARTICLE *scan_uid_ptr = NULL;
static int scan_username_ret = 0;
static ARTICLE *scan_username_ptr = NULL;
static int scan_title_ret = 0;
static ARTICLE *scan_title_ptr = NULL;
static int query_user_uid_ret = 0;
static int user_info_display_ret = 0;
static int query_user_by_name_ret = 0;
static int32_t query_user_uid_value = 0;
static int get_data_ret = -1;
static char get_data_value[64];
static char last_get_data_prompt[128];
static int get_data_queue_active = 0;
static char get_data_queue[4][64];
static int get_data_queue_len = 0;
static int get_data_queue_pos = 0;
static int section_query_ret = 0;
static int32_t section_query_sids[BBS_max_section];
static char section_query_names[BBS_max_section][BBS_section_name_max_len + 1];
static int section_query_calls = 0;
static char section_query_last_prefix[64];
static int display_data_keys[16];
static int display_data_key_len = 1;
static int display_data_key_pos = 0;
static int display_data_calls = 0;
static int display_meta_count = 0;
static int show_top10_count = 0;
static int cache_load_ret = 0;
static int cache_unload_ret = 0;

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
static char drawn_rows[SCREEN_ROWS + 2][SCREEN_COLS_MAX + 1];
static int draw_row;
static int draw_col;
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
static int displayed_menu_item_pos = -1;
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
		if (draw_row >= 0 && draw_row <= SCREEN_ROWS &&
			draw_col >= 0 && draw_col < SCREEN_COLS_MAX)
		{
			size_t room = (size_t)(SCREEN_COLS_MAX - draw_col);
			size_t copy = (n < (int)room ? (size_t)n : room);
			memcpy(drawn_rows[draw_row] + draw_col, tmp, copy);
			drawn_rows[draw_row][SCREEN_COLS_MAX] = '\0';
			draw_col += (int)copy;
		}
	}
	return n;
}

void moveto(int row, int col)
{
	draw_row = row;
	draw_col = (col > 1 ? col - 1 : 0);
	moveto_count++;
}

void clearscr(void)
{
	memset(drawn_rows, 0, sizeof(drawn_rows));
}

void clrtoeol(void)
{
	if (draw_row >= 0 && draw_row <= SCREEN_ROWS && draw_col >= 0 && draw_col <= SCREEN_COLS_MAX)
	{
		drawn_rows[draw_row][draw_col] = '\0';
	}
}

void clrline(int line_begin, int line_end)
{
	int row;

	for (row = MAX(line_begin, 0); row <= MIN(line_end, SCREEN_ROWS); row++)
	{
		memset(drawn_rows[row], 0, sizeof(drawn_rows[row]));
	}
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

int igetch_t(int sec)
{
	(void)sec;
	return igetch(0);
}

static int str_input_ex_calls = 0;
static char last_search_row4[SCREEN_COLS_MAX + 1] = "";
static char last_search_row5[SCREEN_COLS_MAX + 1] = "";

int str_input_ex(char *buffer, int buffer_length, enum io_echo_t echo_mode,
				 str_input_handler handler, void *p_ctx)
{
	int len = 0;
	int ch = 0;

	(void)echo_mode;
	str_input_ex_calls++;
	if (buffer != NULL && buffer_length > 0)
	{
		buffer[0] = '\0';
	}

	while (key_pos < key_len)
	{
		ch = key_queue[key_pos++];
		if (ch == CR)
		{
			if (handler != NULL && handler(buffer, CR, p_ctx) != 0)
			{
				continue;
			}
			snprintf(last_search_row4, sizeof(last_search_row4), "%.*s", (int)(sizeof(last_search_row4) - 1), drawn_rows[4] + 3);
			snprintf(last_search_row5, sizeof(last_search_row5), "%.*s", (int)(sizeof(last_search_row5) - 1), drawn_rows[5] + 3);
			return len;
		}
		else if (ch == KEY_ESC)
		{
			buffer[0] = '\0';
			len = 0;
			if (handler == NULL || handler(buffer, KEY_ESC, p_ctx) == 0)
			{
				snprintf(last_search_row4, sizeof(last_search_row4), "%.*s", (int)(sizeof(last_search_row4) - 1), drawn_rows[4] + 3);
				snprintf(last_search_row5, sizeof(last_search_row5), "%.*s", (int)(sizeof(last_search_row5) - 1), drawn_rows[5] + 3);
				return 0;
			}
			continue;
		}
		else if (ch == Ctrl('C') && handler != NULL)
		{
			if (handler(buffer, ch, p_ctx) == 0)
			{
				snprintf(last_search_row4, sizeof(last_search_row4), "%.*s", (int)(sizeof(last_search_row4) - 1), drawn_rows[4] + 3);
				snprintf(last_search_row5, sizeof(last_search_row5), "%.*s", (int)(sizeof(last_search_row5) - 1), drawn_rows[5] + 3);
				return len;
			}
			continue;
		}
		else if (ch == KEY_TIMEOUT || ch == KEY_NULL)
		{
			return -1;
		}
		else if (ch == BACKSPACE)
		{
			if (len > 0)
			{
				buffer[--len] = '\0';
				if (handler != NULL && handler(buffer, BACKSPACE, p_ctx) == 0)
				{
					snprintf(last_search_row4, sizeof(last_search_row4), "%.*s", (int)(sizeof(last_search_row4) - 1), drawn_rows[4] + 3);
					snprintf(last_search_row5, sizeof(last_search_row5), "%.*s", (int)(sizeof(last_search_row5) - 1), drawn_rows[5] + 3);
					return len;
				}
				else
				{
					snprintf(last_search_row4, sizeof(last_search_row4), "%.*s", (int)(sizeof(last_search_row4) - 1), drawn_rows[4] + 3);
					snprintf(last_search_row5, sizeof(last_search_row5), "%.*s", (int)(sizeof(last_search_row5) - 1), drawn_rows[5] + 3);
				}
			}
			continue;
		}
		else if (ch >= 32 && ch < 127)
		{
			if (len + 1 < buffer_length)
			{
				buffer[len++] = (char)ch;
				buffer[len] = '\0';
				if (handler != NULL && handler(buffer, ch, p_ctx) == 0)
				{
					snprintf(last_search_row4, sizeof(last_search_row4), "%.*s", (int)(sizeof(last_search_row4) - 1), drawn_rows[4] + 3);
					snprintf(last_search_row5, sizeof(last_search_row5), "%.*s", (int)(sizeof(last_search_row5) - 1), drawn_rows[5] + 3);
					return len;
				}
				snprintf(last_search_row4, sizeof(last_search_row4), "%.*s", (int)(sizeof(last_search_row4) - 1), drawn_rows[4] + 3);
				snprintf(last_search_row5, sizeof(last_search_row5), "%.*s", (int)(sizeof(last_search_row5) - 1), drawn_rows[5] + 3);
			}
		}
	}

	return len;
}

int outc(char c)
{
	char s[2] = {c, '\0'};

	out_append(s);
	if (draw_row >= 0 && draw_row <= SCREEN_ROWS &&
		draw_col >= 0 && draw_col < SCREEN_COLS_MAX)
	{
		drawn_rows[draw_row][draw_col++] = c;
		drawn_rows[draw_row][SCREEN_COLS_MAX] = '\0';
	}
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
	int ret;

	(void)p_data;
	(void)display_line_total;
	(void)p_line_offsets;
	(void)eof_exit;
	(void)key_handler;
	(void)help_filename;
	display_data_calls++;
	ret = display_data_key_pos < display_data_key_len
			  ? display_data_keys[display_data_key_pos++]
			  : KEY_LEFT;
	if (p_line_start != NULL)
	{
		*p_line_start = 0;
	}

	return ret;
}

int get_data(int row, int col, char *prompt, char *buffer, int buffer_length, int max_display_len)
{
	(void)row;
	(void)col;
	(void)max_display_len;

	snprintf(last_get_data_prompt, sizeof(last_get_data_prompt), "%s", prompt != NULL ? prompt : "");

	if (get_data_queue_active)
	{
		if (buffer_length > 0 && get_data_queue_pos < get_data_queue_len)
		{
			snprintf(buffer, (size_t)buffer_length, "%s", get_data_queue[get_data_queue_pos++]);
		}
		return (buffer_length > 0 ? (int)strlen(buffer) : 0);
	}

	if (get_data_ret < 0 || buffer_length <= 0)
	{
		if (buffer_length > 0)
		{
			buffer[0] = '\0';
		}
		return -1;
	}
	snprintf(buffer, (size_t)buffer_length, "%.*s", buffer_length > 0 ? buffer_length - 1 : 0, get_data_value);

	return get_data_ret;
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
	if (p_menu_set != NULL && p_menu_set->menu_count > 0 && p_menu_set->choose_step >= 0 &&
		p_menu_set->choose_step < MAX_MENU_DEPTH)
	{
		displayed_menu_item_pos = p_menu_set->menu_item_pos[p_menu_set->choose_step];
	}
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
	display_meta_count++;

	return 0;
}

int article_post(const SECTION_LIST *p_section, ARTICLE *p_article_new)
{
	(void)p_section;
	(void)p_article_new;
	article_post_count++;

	return article_post_ret;
}

int article_reply(const SECTION_LIST *p_section, const ARTICLE *p_article, ARTICLE *p_article_new)
{
	(void)p_section;
	(void)p_article;
	(void)p_article_new;
	article_reply_count++;

	return article_reply_ret;
}

int article_modify(const SECTION_LIST *p_section, const ARTICLE *p_article, ARTICLE *p_article_new)
{
	(void)p_section;
	(void)p_article;
	(void)p_article_new;
	article_modify_count++;

	return article_modify_ret;
}

int article_del(const SECTION_LIST *p_section, const ARTICLE *p_article)
{
	(void)p_section;
	(void)p_article;
	article_del_count++;

	return article_del_ret;
}

int article_excerption_set(SECTION_LIST *p_section, int32_t aid, int8_t set)
{
	(void)p_section;
	(void)aid;
	excerption_set_count++;
	excerption_set_value = set;

	return excerption_set_ret;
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
	(void)p_favor;
	favor_set_count++;
	favor_set_aid = aid;
	favor_set_state = state;

	return favor_set_ret;
}

int article_view_log_is_viewed(int32_t aid, const ARTICLE_VIEW_LOG *p_view_log)
{
	(void)aid;
	(void)p_view_log;

	return view_check_ret;
}

int article_view_log_set_viewed(int32_t aid, ARTICLE_VIEW_LOG *p_view_log)
{
	(void)p_view_log;
	view_set_count++;
	view_set_last_aid = aid;

	return view_set_ret;
}

ARTICLE_FAVOR BBS_article_favor;
ARTICLE_VIEW_LOG BBS_article_view_log;
SECTION_FAVOR BBS_section_favor;

static int32_t section_favor_check_sid = -1;
static int section_favor_set_ret = SECTION_FAVOR_SET_CHANGED;
static int section_favor_set_calls = 0;
static int32_t section_favor_set_sid = -1;
static int section_favor_set_state = -1;

int section_favor_check(int32_t sid, const SECTION_FAVOR *p_favor)
{
	(void)p_favor;

	return (sid == section_favor_check_sid ? 1 : 0);
}

int section_favor_set(int32_t sid, SECTION_FAVOR *p_favor, int state)
{
	(void)p_favor;
	section_favor_set_calls++;
	section_favor_set_sid = sid;
	section_favor_set_state = state;
	if (state)
	{
		section_favor_check_sid = sid;
	}
	else if (section_favor_check_sid == sid)
	{
		section_favor_check_sid = -1;
	}

	return section_favor_set_ret;
}

static SECTION_LIST *section_find_result = NULL;
static char last_section_find_name[BBS_section_name_max_len + 1] = "";
static ARTICLE *article_find_result = NULL;
static ARTICLE *article_map[8];
static int article_map_count = 0;
static int section_info_ret = 0;
static const char *section_info_stitle = "Section Title";
static const char *section_info_master = "";

ARTICLE *article_block_find_by_aid(int32_t aid)
{
	int i;

	for (i = 0; i < article_map_count; i++)
	{
		if (article_map[i] != NULL && article_map[i]->aid == aid)
		{
			return article_map[i];
		}
	}

	return article_find_result;
}

SECTION_LIST *section_list_find_by_name(const char *sname)
{
	snprintf(last_section_find_name, sizeof(last_section_find_name), "%s", sname != NULL ? sname : "");

	return section_find_result;
}

int query_section_info_by_name_prefix(const char *sname_prefix, int max_section_cnt,
									  int32_t sid_list[], char sname_list[][BBS_section_name_max_len + 1])
{
	int i;
	int n;

	section_query_calls++;
	snprintf(section_query_last_prefix, sizeof(section_query_last_prefix), "%s",
			 sname_prefix != NULL ? sname_prefix : "");
	if (section_query_ret < 0)
	{
		return section_query_ret;
	}

	n = MIN(section_query_ret, max_section_cnt);
	for (i = 0; i < n; i++)
	{
		sid_list[i] = section_query_sids[i];
		memcpy(sname_list[i], section_query_names[i], BBS_section_name_max_len + 1);
	}
	return n;
}

static int section_index_result = 0;

SECTION_LIST *section_list_find_by_sid(int32_t sid)
{
	if (section_find_result != NULL && section_find_result->sid != sid)
	{
		return NULL;
	}

	return section_find_result;
}

int get_section_index(SECTION_LIST *p_section)
{
	(void)p_section;

	return section_index_result;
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
	last_article_count++;
	*pp_article = last_article_ptr;

	return last_article_ret;
}

int scan_article_in_section_by_uid(SECTION_LIST *p_section, const ARTICLE *p_article_cur, int direction,
								   int32_t uid, const ARTICLE **pp_article)
{
	(void)p_section;
	(void)p_article_cur;
	(void)direction;
	(void)uid;

	*pp_article = scan_uid_ptr;

	return scan_uid_ret;
}

int scan_article_in_section_by_username(SECTION_LIST *p_section, const ARTICLE *p_article_cur, int direction,
										const char *username, const ARTICLE **pp_article)
{
	(void)p_section;
	(void)p_article_cur;
	(void)direction;
	(void)username;

	*pp_article = scan_username_ptr;

	return scan_username_ret;
}

int scan_article_in_section_by_title(SECTION_LIST *p_section, const ARTICLE *p_article_cur, int direction,
									 const char *title, const ARTICLE **pp_article)
{
	(void)p_section;
	(void)p_article_cur;
	(void)direction;
	(void)title;

	*pp_article = scan_title_ptr;

	return scan_title_ret;
}

int scan_unread_article_in_section(SECTION_LIST *p_section, const ARTICLE *p_article_cur,
								   const ARTICLE **pp_article_unread)
{
	(void)p_section;
	(void)p_article_cur;

	*pp_article_unread = scan_unread_ptr;

	return scan_unread_ret;
}

int query_user_info_by_uid(int32_t uid, USER_INFO *p_user, char *p_intro_buf, size_t intro_buf_len)
{
	(void)uid;
	(void)p_user;
	(void)intro_buf_len;

	p_intro_buf[0] = '\0';

	return query_user_uid_ret;
}

int query_user_info_by_username(const char *username_prefix, int max_user_cnt, int32_t uid_list[],
								char username_list[][BBS_username_max_len + 1])
{
	(void)username_prefix;
	(void)username_list;
	(void)max_user_cnt;

	uid_list[0] = query_user_uid_value;

	return query_user_by_name_ret;
}

int user_info_display(USER_INFO *p_user_info)
{
	(void)p_user_info;
	user_info_display_count++;
	return user_info_display_ret;
}

int user_list_search(void)
{
	user_list_search_count++;
	return 0;
}

static int ex_menu_prepare_ret = 0;
static int menu_shm_ret = 0;
static int ex_detach_count = 0;
static MENU_SET *ex_menu_source = NULL;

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

	if (p_ex_menu_set != NULL)
	{
		if (ex_menu_source != NULL)
		{
			*p_ex_menu_set = *ex_menu_source;
		}
		else
		{
			memset(p_ex_menu_set, 0, sizeof(*p_ex_menu_set));
		}
	}

	return ex_menu_prepare_ret;
}

int show_top10_menu(void *param)
{
	(void)param;
	show_top10_count++;

	return 0;
}

int feature_unavailable(void *param)
{
	(void)param;

	return REDRAW;
}

SECTION_LIST_POOL *p_section_list_pool = NULL;

SECTION_CLASS *section_class_find_by_id(int32_t cid)
{
	int class_cnt;
	int i;

	if (p_section_list_pool == NULL)
	{
		return NULL;
	}
	class_cnt = MIN(p_section_list_pool->class_count, BBS_max_class);
	for (i = 0; i < class_cnt; i++)
	{
		if (p_section_list_pool->classes[i].cid == cid)
		{
			return &p_section_list_pool->classes[i];
		}
	}
	return NULL;
}

static int section_rd_lock_calls = 0;
static int section_rd_unlock_calls = 0;
static int section_global_rd_lock_calls = 0;
static int section_global_rd_unlock_calls = 0;
static int section_rd_lock_ret = 0;
static int section_rd_unlock_ret = 0;

int section_list_rd_lock(SECTION_LIST *p_section)
{
	if (p_section == NULL)
	{
		section_global_rd_lock_calls++;
	}
	else
	{
		section_rd_lock_calls++;
	}
	return section_rd_lock_ret;
}

int section_list_rd_unlock(SECTION_LIST *p_section)
{
	if (p_section == NULL)
	{
		section_global_rd_unlock_calls++;
	}
	else
	{
		section_rd_unlock_calls++;
	}
	return section_rd_unlock_ret;
}

static int favor_filter_ret = 0;
static int favor_filter_allow_sid = -1;
static int favor_filter_calls = 0;
static int favor_filter_last_priv = -1;
static int favor_filter_last_level = -1;
static int favor_filter_seen_priv[8];
static int favor_filter_seen_level[8];
static int favor_filter_seen_count = 0;

int favor_section_filter(void *param)
{
	MENU_ITEM *p_item = param;

	favor_filter_calls++;
	if (p_item != NULL)
	{
		favor_filter_last_priv = p_item->priv;
		favor_filter_last_level = p_item->level;
		if (favor_filter_seen_count < (int)(sizeof(favor_filter_seen_priv) / sizeof(favor_filter_seen_priv[0])))
		{
			favor_filter_seen_priv[favor_filter_seen_count] = p_item->priv;
			favor_filter_seen_level[favor_filter_seen_count] = p_item->level;
			favor_filter_seen_count++;
		}
		if (favor_filter_allow_sid >= 0)
		{
			return (p_item->priv == favor_filter_allow_sid ? 1 : 0);
		}
	}
	return favor_filter_ret;
}

int article_cache_width_select(int cols)
{
	(void)cols;

	return 0;
}

int article_cache_load_width(ARTICLE_CACHE *p_cache, const char *cache_dir, const ARTICLE *p_article, int cols)
{
	(void)cache_dir;
	(void)p_article;
	(void)cols;

	memset(p_cache, 0, sizeof(*p_cache));
	if (cache_load_ret < 0)
	{
		return cache_load_ret;
	}
	p_cache->line_total = 1;

	return 0;
}

int article_cache_load_meta(const char *cache_dir, const ARTICLE *p_article, TEXT_META *meta)
{
	(void)cache_dir;
	(void)p_article;
	memset(meta, 0, sizeof(*meta));
	return 0;
}

void text_meta_init(TEXT_META *meta)
{
	memset(meta, 0, sizeof(*meta));
}

int link_page_show(const TEXT_META *meta)
{
	(void)meta;
	return 0;
}

int article_cache_unload(ARTICLE_CACHE *p_cache)
{
	(void)p_cache;

	return cache_unload_ret;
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
			  "切换[\033[32mp\033[33m] 回复[\033[32mr\033[33m] "
			  "帮助[\033[32mh\033[33m] |",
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
			  "切换[\033[32mp\033[33m] 回复[\033[32mr\033[33m] "
			  "帮助[\033[32mh\033[33m] |",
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

	memset(&ctx, 0, sizeof(ctx));
	key = 'n';
	check_int(display_article_key_handler(&key, &ctx), 1, "'n' moves in topic mode");
	check_int(key, KEY_PGDN, "'n' pages down in topic mode");

	memset(&ctx, 0, sizeof(ctx));
	key = 'l';
	check_int(display_article_key_handler(&key, &ctx), 1, "'l' moves in topic mode");
	check_int(key, KEY_PGUP, "'l' pages up in topic mode");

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

	memset(&ctx, 0, sizeof(ctx));
	key = 'n';
	check_int(display_article_key_handler(&key, &ctx), 1, "'n' steps to the next article");
	check_int(key, KEY_DOWN, "'n' maps to down in plain mode");

	memset(&ctx, 0, sizeof(ctx));
	key = 'l';
	check_int(display_article_key_handler(&key, &ctx), 1, "'l' steps to the previous article");
	check_int(key, KEY_UP, "'l' maps to up in plain mode");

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
	key = Ctrl('A');
	check_int(display_article_key_handler(&key, &ctx), 1, "Ctrl-A opens the link page");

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

	// Excerption directory reader has its own bar and always navigates one article at a time
	memset(&ctx, 0, sizeof(ctx));
	key = 0;
	check_int(display_ex_dir_article_key_handler(&key, &ctx), 0, "ex key 0 is handled here");
	check_int(key, 0, "ex key 0 stays 0");
	check_str(ctx.msg,
			  "| 返回[\033[32m←\033[33m,\033[32mESC\033[33m] "
			  "切换[\033[32m↑\033[33m/\033[32m↓\033[33m] "
			  "移动[\033[32mPgUp\033[33m/\033[32mPgDn\033[33m] "
			  "帮助[\033[32mh\033[33m] |",
			  "the ex reader bar");

	memset(&ctx, 0, sizeof(ctx));
	ctx.reach_end = 1;
	key = KEY_DOWN;
	check_int(display_ex_dir_article_key_handler(&key, &ctx), 1, "ex down at the end is handled");
	check_int(key, KEY_DOWN, "ex down at the end steps down");

	memset(&ctx, 0, sizeof(ctx));
	ctx.reach_begin = 1;
	key = KEY_PGUP;
	check_int(display_ex_dir_article_key_handler(&key, &ctx), 1, "ex page up at the head is handled");
	check_int(key, KEY_UP, "ex page up at the head steps to the previous article");

	memset(&ctx, 0, sizeof(ctx));
	key = KEY_UP;
	check_int(display_ex_dir_article_key_handler(&key, &ctx), 0, "ex up in the middle is left alone");
	check_int(key, KEY_UP, "ex up in the middle is unchanged");

	memset(&ctx, 0, sizeof(ctx));
	key = 'j';
	check_int(display_ex_dir_article_key_handler(&key, &ctx), 1, "ex 'j' steps down");
	check_int(key, KEY_DOWN, "ex 'j' maps to down");

	memset(&ctx, 0, sizeof(ctx));
	key = 'k';
	check_int(display_ex_dir_article_key_handler(&key, &ctx), 1, "ex 'k' steps up");
	check_int(key, KEY_UP, "ex 'k' maps to up");

	memset(&ctx, 0, sizeof(ctx));
	key = 'n';
	check_int(display_ex_dir_article_key_handler(&key, &ctx), 1, "ex 'n' steps down");
	check_int(key, KEY_DOWN, "ex 'n' maps to down");

	memset(&ctx, 0, sizeof(ctx));
	key = 'l';
	check_int(display_ex_dir_article_key_handler(&key, &ctx), 1, "ex 'l' steps up");
	check_int(key, KEY_UP, "ex 'l' maps to up");

	memset(&ctx, 0, sizeof(ctx));
	key = Ctrl('A');
	check_int(display_ex_dir_article_key_handler(&key, &ctx), 1, "ex Ctrl-A opens the link page");

	memset(&ctx, 0, sizeof(ctx));
	key = 'r';
	check_int(display_ex_dir_article_key_handler(&key, &ctx), 0, "ex leaves unrelated keys alone");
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
	memset(drawn_rows, 0, sizeof(drawn_rows));
	draw_row = 0;
	draw_col = 0;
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
	displayed_menu_item_pos = -1;
	menu_control_ret = 0;
	menu_control_count = 0;
	online_update_count = 0;
	online_action[0] = '\0';
	user_list_search_count = 0;
	user_info_display_count = 0;
	key_len = 0;
	key_pos = 0;
	str_input_ex_calls = 0;
	last_search_row4[0] = '\0';
	last_search_row5[0] = '\0';
	favor_check_ret = 0;
	section_favor_check_sid = -1;
	section_favor_set_ret = SECTION_FAVOR_SET_CHANGED;
	section_favor_set_calls = 0;
	section_favor_set_sid = -1;
	section_favor_set_state = -1;
	view_check_ret = 0;
	section_find_result = NULL;
	last_section_find_name[0] = '\0';
	article_find_result = NULL;
	memset(article_map, 0, sizeof(article_map));
	article_map_count = 0;
	section_info_ret = 0;
	section_info_stitle = "Section Title";
	section_info_master = "";
	ex_menu_prepare_ret = 0;
	menu_shm_ret = 0;
	ex_detach_count = 0;
	ex_menu_source = NULL;
	memset(&fake_section, 0, sizeof(fake_section));
	memset(&fake_article, 0, sizeof(fake_article));
	SYS_server_exit = 0;
	BBS_last_access_tm = time(NULL);
	memset(&BBS_priv, 0, sizeof(BBS_priv));
	BBS_priv.uid = 7;
	BBS_priv.level = P_USER;
	setpriv(&BBS_priv, 1, S_LIST | S_POST);
	memset(fake_articles, 0, sizeof(fake_articles));
	article_post_ret = 0;
	article_post_count = 0;
	article_reply_ret = 0;
	article_modify_ret = 0;
	article_del_ret = 0;
	article_reply_count = 0;
	article_modify_count = 0;
	article_del_count = 0;
	favor_set_ret = 0;
	favor_set_count = 0;
	favor_set_aid = 0;
	favor_set_state = -1;
	excerption_set_ret = 0;
	excerption_set_count = 0;
	excerption_set_value = -1;
	view_set_ret = 0;
	view_set_count = 0;
	view_set_last_aid = 0;
	last_article_ret = 0;
	last_article_ptr = NULL;
	last_article_count = 0;
	scan_unread_ret = 0;
	scan_unread_ptr = NULL;
	scan_uid_ret = 0;
	scan_uid_ptr = NULL;
	scan_username_ret = 0;
	scan_username_ptr = NULL;
	scan_title_ret = 0;
	scan_title_ptr = NULL;
	query_user_uid_ret = 0;
	user_info_display_ret = 0;
	query_user_by_name_ret = 0;
	query_user_uid_value = 0;
	get_data_ret = -1;
	get_data_value[0] = '\0';
	last_get_data_prompt[0] = '\0';
	get_data_queue_active = 0;
	get_data_queue_len = 0;
	get_data_queue_pos = 0;
	section_query_ret = 0;
	section_query_calls = 0;
	section_query_last_prefix[0] = '\0';
	memset(section_query_sids, 0, sizeof(section_query_sids));
	memset(section_query_names, 0, sizeof(section_query_names));
	display_data_keys[0] = KEY_LEFT;
	display_data_key_len = 1;
	display_data_key_pos = 0;
	display_data_calls = 0;
	display_meta_count = 0;
	show_top10_count = 0;
	cache_load_ret = 0;
	cache_unload_ret = 0;
	section_aid_locations[0] = 0;
	section_index_result = 0;
	section_topic_view_tid = -1;
	section_rd_lock_calls = 0;
	section_rd_unlock_calls = 0;
	section_global_rd_lock_calls = 0;
	section_global_rd_unlock_calls = 0;
	section_rd_lock_ret = 0;
	section_rd_unlock_ret = 0;
	favor_filter_ret = 0;
	favor_filter_allow_sid = -1;
	favor_filter_calls = 0;
	favor_filter_last_priv = -1;
	favor_filter_last_level = -1;
	memset(favor_filter_seen_priv, 0, sizeof(favor_filter_seen_priv));
	memset(favor_filter_seen_level, 0, sizeof(favor_filter_seen_level));
	favor_filter_seen_count = 0;
	grid_reset(BBS_article_limit_per_page);
}

static void set_select_keys(const int *keys, int count)
{
	memcpy(key_queue, keys, (size_t)count * sizeof(int));
	key_len = count;
	key_pos = 0;
}

static void set_display_data_keys(const int *keys, int count)
{
	memcpy(display_data_keys, keys, (size_t)count * sizeof(int));
	display_data_key_len = count;
	display_data_key_pos = 0;
}

static void flow_reset(int article_count, int page_count)
{
	int i;

	display_reset();
	section_find_result = &fake_section;
	fake_section.sid = 1;
	query_article_count = article_count;
	query_page_count = page_count;
	query_ontop_offset = article_count;
	for (i = 0; i < article_count; i++)
	{
		fake_articles[i].aid = 100 + i;
		fake_articles[i].tid = (i == 0 ? 0 : 100);
		fake_articles[i].uid = 7;
		fake_articles[i].visible = 1;
		snprintf(fake_articles[i].username, sizeof(fake_articles[i].username), "u%02d", i);
		snprintf(fake_articles[i].title, sizeof(fake_articles[i].title), "Topic %d", i);
		fake_articles[i].sub_dt = time(NULL);
	}
}

static void ex_menu_fixture(MENU_SET *p_menu_set, MENU menus[3], MENU_ITEM items[6],
							ARTICLE articles[3], int current_pos)
{
	int i;

	memset(p_menu_set, 0, sizeof(*p_menu_set));
	memset(menus, 0, sizeof(MENU) * 3);
	memset(items, 0, sizeof(MENU_ITEM) * 6);
	memset(articles, 0, sizeof(ARTICLE) * 3);

	snprintf(menus[0].name, sizeof(menus[0].name), "M_EX_1_0");
	snprintf(menus[0].title.text, sizeof(menus[0].title.text), "精华区 > Root");
	menus[0].item_count = 4;
	for (i = 0; i < 4; i++)
	{
		menus[0].items[i] = (MENU_ITEM_ID)i;
	}
	snprintf(menus[1].name, sizeof(menus[1].name), "M_EX_1_1");
	snprintf(menus[1].title.text, sizeof(menus[1].title.text), "精华区 > Directory One");
	menus[1].item_count = 1;
	menus[1].items[0] = 4;
	snprintf(menus[2].name, sizeof(menus[2].name), "M_EX_1_2");
	snprintf(menus[2].title.text, sizeof(menus[2].title.text), "精华区 > Directory Two");
	menus[2].item_count = 1;
	menus[2].items[0] = 5;

	snprintf(items[0].action, sizeof(items[0].action), "M_EX_1_1");
	items[0].action_menu_id = 1;
	snprintf(items[0].name, sizeof(items[0].name), "2003.10.09");
	snprintf(items[0].text, sizeof(items[0].text), "Directory One");
	items[0].submenu = 1;
	snprintf(items[1].action, sizeof(items[1].action), "VIEW_EX_ARTICLE");
	snprintf(items[1].name, sizeof(items[1].name), "101");
	snprintf(items[2].action, sizeof(items[2].action), "M_EX_1_2");
	items[2].action_menu_id = 2;
	snprintf(items[2].name, sizeof(items[2].name), "2003.10.16");
	snprintf(items[2].text, sizeof(items[2].text), "Directory Two");
	items[2].submenu = 1;
	snprintf(items[3].action, sizeof(items[3].action), "VIEW_EX_ARTICLE");
	snprintf(items[3].name, sizeof(items[3].name), "102");
	snprintf(items[4].action, sizeof(items[4].action), "VIEW_EX_ARTICLE");
	snprintf(items[4].name, sizeof(items[4].name), "103");
	snprintf(items[5].action, sizeof(items[5].action), "VIEW_EX_ARTICLE");
	snprintf(items[5].name, sizeof(items[5].name), "101");

	for (i = 0; i < 3; i++)
	{
		articles[i].aid = 101 + i;
		articles[i].cid = 1;
		articles[i].sid = 1;
		articles[i].visible = 1;
		snprintf(articles[i].title, sizeof(articles[i].title), "Ex %d", 101 + i);
		articles[i].sub_dt = 1065657600;
	}
	articles[1].attachment_count = 1;

	p_menu_set->menu_count = 3;
	p_menu_set->menu_item_count = 6;
	p_menu_set->p_menu_pool = menus;
	p_menu_set->p_menu_item_pool = items;
	p_menu_set->choose_step = 0;
	p_menu_set->menu_id_path[0] = 0;
	p_menu_set->menu_item_pos[0] = (int16_t)current_pos;
}

static void ex_article_case_reset(MENU_SET *p_menu_set, MENU menus[3], MENU_ITEM items[6],
								  ARTICLE articles[3], int current_pos)
{
	display_reset();
	list_rows = BBS_article_limit_per_page;
	screen_rows = SCREEN_ROWS;
	screen_cols = SCREEN_COLS;
	wait_min_size_result = 0;
	wait_min_size_count = 0;
	UTF8_fixed_width = 1;
	ex_menu_fixture(p_menu_set, menus, items, articles, current_pos);
	ex_menu_source = p_menu_set;
	fake_section.sid = 1;
	fake_section.ex_menu_tm = time(NULL);
	article_map[0] = &articles[0];
	article_map[1] = &articles[1];
	article_map[2] = &articles[2];
	article_map_count = 3;
}

static int width_before_last_field(const char *row, int utf8_fixed_width)
{
	const char *p = strrchr(row, ' ');
	char prefix[SCREEN_COLS_MAX * 4 + 1];
	size_t n;

	if (p == NULL)
	{
		return -1;
	}

	n = (size_t)(p - row) + 1;
	if (n > sizeof(prefix) - 1)
	{
		n = sizeof(prefix) - 1;
	}
	memcpy(prefix, row, n);
	prefix[n] = '\0';
	return str_length_mode(prefix, 1, utf8_fixed_width);
}

static void test_ex_article_navigation(void)
{
	MENU_SET menu_set;
	MENU menus[3];
	MENU_ITEM items[6];
	ARTICLE articles[3];
	const int k_cr_left[] = {CR, KEY_LEFT};
	const int k_right_left[] = {KEY_RIGHT, KEY_LEFT};
	const int k_down_left[] = {KEY_DOWN, KEY_LEFT};
	const int k_up_left[] = {KEY_UP, KEY_LEFT};
	const int k_resize_down_left[] = {KEY_RESIZE, KEY_DOWN, KEY_LEFT};
	const int k_ctrl_a_left[] = {Ctrl('A'), KEY_LEFT};
	const int k_up[] = {KEY_UP};
	const int k_left[] = {KEY_LEFT};
	const int k_cr[] = {CR};
	const int k_cr_left_down_left[] = {CR, KEY_LEFT, KEY_DOWN, KEY_LEFT};
	const int k_null[] = {KEY_NULL};

	printf("Testing #9: excerption directory display and article navigation ...\n");

	ex_article_case_reset(&menu_set, menus, items, articles, 1);
	set_select_keys(k_cr_left, 2);
	set_display_data_keys(k_down_left, 2);
	check_int(section_list_ex_dir_display(&fake_section), 0,
			  "ex article down moves to the next article and returns");
	check_int(display_data_calls, 2, "ex down loads two articles");
	check_int(view_set_count, 2, "both ex articles are marked viewed");
	check_int(view_set_last_aid, 102, "the next ex article is the one left on");
	check_int(drawn_rows[7][0], '>', "the cursor follows the last viewed article");
	check_contains(drawn_rows[7], "Ex 102", "the selected article title is redrawn");
	check_contains(bottom_last, "[第\033[36m1\033[33m/\033[36m1\033[33m页]",
				   "the ex directory status bar shows the page info");
	check_int(ex_detach_count, 1, "the ex menu shm is detached");

	ex_article_case_reset(&menu_set, menus, items, articles, 3);
	set_select_keys(k_cr_left, 2);
	set_display_data_keys(k_up_left, 2);
	check_int(section_list_ex_dir_display(&fake_section), 0,
			  "ex article up moves to the previous article and returns");
	check_int(display_data_calls, 2, "ex up loads two articles");
	check_int(view_set_last_aid, 101, "the previous ex article is the one left on");
	check_int(drawn_rows[5][0], '>', "the cursor moves back to the previous article");

	ex_article_case_reset(&menu_set, menus, items, articles, 1);
	set_select_keys(k_right_left, 2);
	set_display_data_keys(k_left, 1);
	check_int(section_list_ex_dir_display(&fake_section), 0, "KEY_RIGHT opens the ex article");
	check_int(display_data_calls, 1, "one ex article is opened by KEY_RIGHT");
	check_int(view_set_last_aid, 101, "KEY_RIGHT opens the highlighted article");
	check_int(drawn_rows[5][0], '>', "the cursor stays on the opened article");

	ex_article_case_reset(&menu_set, menus, items, articles, 1);
	set_select_keys(k_cr_left, 2);
	set_display_data_keys(k_up, 1);
	check_int(section_list_ex_dir_display(&fake_section), 0, "up on the first ex article exits");
	check_int(display_data_calls, 1, "the first ex article does not wrap around");
	check_int(view_set_last_aid, 101, "the first ex article stays current");
	check_int(drawn_rows[5][0], '>', "the cursor stays on the first ex article");

	ex_article_case_reset(&menu_set, menus, items, articles, 0);
	set_select_keys(k_cr, 1);
	check_int(section_list_ex_dir_display(&fake_section), 0, "a directory submenu opens natively");
	check_int(display_data_calls, 0, "a directory item does not open an article");
	check_contains(top_left, "Directory One", "the submenu title is shown in the top bar");
	check_int(drawn_rows[4][0], '>', "the submenu starts at its first item");
	check_contains(drawn_rows[4], "Ex 103", "the submenu article is listed");

	ex_article_case_reset(&menu_set, menus, items, articles, 0);
	set_select_keys(k_cr_left_down_left, 4);
	check_int(section_list_ex_dir_display(&fake_section), 0, "Left returns to the parent directory");
	check_int(display_data_calls, 0, "returning from the submenu does not open an article");
	check_contains(top_left, "Root", "the parent title is restored");
	check_int(drawn_rows[5][0], '>', "the parent cursor is kept while browsing");
	check_contains(drawn_rows[5], "Ex 101", "the parent article row is listed");

	ex_article_case_reset(&menu_set, menus, items, articles, 1);
	set_select_keys(k_cr_left, 2);
	set_display_data_keys(k_resize_down_left, 3);
	check_int(section_list_ex_dir_display(&fake_section), 0, "resize keeps reading the same ex article");
	check_int(display_data_calls, 3, "resize reloads before the next ex article");
	check_int(view_set_last_aid, 102, "the next ex article follows the resize reload");
	check_int(drawn_rows[7][0], '>', "the cursor follows the article after resize");

	ex_article_case_reset(&menu_set, menus, items, articles, 1);
	set_select_keys(k_cr_left, 2);
	set_display_data_keys(k_ctrl_a_left, 2);
	check_int(section_list_ex_dir_display(&fake_section), 0, "Ctrl-A returns to the same ex article");
	check_int(display_data_calls, 2, "the link page returns to the article");
	check_int(view_set_last_aid, 101, "the same ex article is shown after the link page");
	check_int(drawn_rows[5][0], '>', "the cursor stays on the same ex article");

	{
		int mode;

		for (mode = 0; mode <= 1; mode++)
		{
			ex_article_case_reset(&menu_set, menus, items, articles, 0);
			snprintf(items[0].name, sizeof(items[0].name), "2003.10.09");
			snprintf(items[0].text, sizeof(items[0].text), "“华山之家”");
			snprintf(items[2].name, sizeof(items[2].name), "2003.10.16");
			snprintf(items[2].text, sizeof(items[2].text), "普通目录");
			UTF8_fixed_width = mode;
			set_select_keys(k_null, 1);
			check_int(section_list_ex_dir_display(&fake_section), 0,
					  mode == 0 ? "variable width directory draws and exits" : "fixed width directory draws and exits");
			check_contains(drawn_rows[4], "“华山之家”", "the directory name comes from the item name field");
			check_contains(drawn_rows[4], "2003.10.09", "the directory date comes from the item text field");
			check_contains(drawn_rows[4], "[目录]", "directory rows carry the directory marker");
			check_int(drawn_rows[4][0], '>', "the selected directory row has the cursor");
			check_int(drawn_rows[5][0], ' ', "other rows have no cursor");
			check_contains(drawn_rows[5], "Ex 101", "the article title comes from the article block");
			check_contains(drawn_rows[7], "102 @", "the attachment marker is shown");
			check_contains(drawn_rows[7], "Ex 102", "the attached article title is shown");
			check_int(width_before_last_field(drawn_rows[4], mode), SCREEN_COLS - 10,
					  "the ambiguous-width directory date aligns");
			check_int(width_before_last_field(drawn_rows[6], mode), SCREEN_COLS - 10,
					  "the second directory date aligns");
			check_int(width_before_last_field(drawn_rows[5], mode), SCREEN_COLS - 10,
					  "the article date aligns with directory dates");
			check_int(str_length_mode(drawn_rows[3], 1, mode), SCREEN_COLS,
					  "the heading spans the screen width");
			check_int(str_length_mode(drawn_rows[4], 1, mode), SCREEN_COLS,
					  "the directory row is fixed at 80 columns");
			check_int(str_length_mode(drawn_rows[5], 1, mode), SCREEN_COLS,
					  "the article row is fixed at 80 columns");
			check_int(str_length_mode(drawn_rows[7], 1, mode), SCREEN_COLS,
					  "the attached article row is fixed at 80 columns");
		}
		UTF8_fixed_width = 1;

		ex_article_case_reset(&menu_set, menus, items, articles, 0);
		screen_cols = 120;
		UTF8_fixed_width = 0;
		set_select_keys(k_null, 1);
		check_int(section_list_ex_dir_display(&fake_section), 0, "a wide screen draws the ex directory");
		check_int(str_length_mode(drawn_rows[3], 1, 0), SCREEN_COLS,
				  "the heading stays limited to 80 columns on a wide screen");
		check_int(str_length_mode(drawn_rows[4], 1, 0), SCREEN_COLS,
				  "directory rows stay limited to 80 columns on a wide screen");
		check_int(str_length_mode(drawn_rows[5], 1, 0), SCREEN_COLS,
				  "article rows stay limited to 80 columns on a wide screen");
	}

	{
		const int k_down_down_left[] = {KEY_DOWN, KEY_DOWN, KEY_LEFT};

		ex_article_case_reset(&menu_set, menus, items, articles, 0);
		list_rows = 2;
		set_select_keys(k_down_down_left, 3);
		check_int(section_list_ex_dir_display(&fake_section), 0, "Down pages to the next ex directory page");
		check_contains(bottom_last, "[第\033[36m2\033[33m/\033[36m2\033[33m页]",
					   "the status bar follows the ex directory page");
	}

	{
		const int k_resize_left[] = {KEY_RESIZE, KEY_LEFT};

		ex_article_case_reset(&menu_set, menus, items, articles, 1);
		wait_min_size_result = -1;
		set_select_keys(k_resize_left, 2);
		check_int(section_list_ex_dir_display(&fake_section), 0,
				  "a too-small resize leaves the ex directory");
		check_int(wait_min_size_count, 1, "a too-small ex directory resize waits for the minimum size");
		check_int(ex_detach_count, 1, "leaving on a too-small resize detaches the ex menu shm");

		ex_article_case_reset(&menu_set, menus, items, articles, 1);
		set_select_keys(k_resize_left, 2);
		check_int(section_list_ex_dir_display(&fake_section), 0,
				  "a valid resize redraws and returns to the ex directory");
		check_int(wait_min_size_count, 1, "a valid resize still checks the minimum size");
		check_int(drawn_rows[5][0], '>', "redraw keeps the directory cursor");
	}

	ex_article_case_reset(&menu_set, menus, items, articles, 0);
	menus[0].item_count = 0;
	set_select_keys(k_left, 1);
	check_int(section_list_ex_dir_display(&fake_section), 0, "an empty ex menu exits cleanly");
	check_contains(out_buf, "没有可选项", "an empty ex menu shows a notice");
	check_int(press_count, 1, "the empty notice waits for a key");
	check_int(ex_detach_count, 1, "an empty ex menu still detaches its shm");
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
	check_contains(out_buf, "离开[", "KBS-style exit hint");
	check_contains(out_buf, "砍信", "delete hint");
	check_contains(out_buf, "求助", "help hint");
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
	a[1].attachment_count = 1;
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
	check_contains(out_buf, "@Re: Root Title", "attachment marker sits before the title");
	check_contains(out_buf, "[转载]", "transship marker");
	check_contains(out_buf, "M", "excerpted unviewed flag");
	check_contains(out_buf, "N", "unviewed flag");
	check_contains(out_buf, "other", "username used when nickname display is off");
	check_int(str_length_mode(drawn_rows[4], 1, UTF8_fixed_width), SCREEN_COLS,
			  "an item row is padded to 80 columns without clearing the list first");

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
	const int keys_e[] = {'e'};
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
	const int keys_space[] = {' ', KEY_LEFT};
	const int keys_ctrl_f[] = {Ctrl('F'), KEY_LEFT};
	const int keys_ctrl_b[] = {Ctrl('B'), KEY_LEFT};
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
	set_select_keys(keys_e, 1);
	check_int(section_list_select(1, 3, &page, &sel), EXIT_SECTION, "e exits like KBS");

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

	page = 0;
	sel = 0;
	set_select_keys(keys_space, 2);
	check_int(section_list_select(2, 3, &page, &sel), CHANGE_PAGE, "Space moves to next page head");
	check_int(page, 1, "Space page");

	page = 0;
	sel = 0;
	set_select_keys(keys_ctrl_f, 2);
	check_int(section_list_select(2, 3, &page, &sel), CHANGE_PAGE, "Ctrl-F moves to next page head");
	check_int(page, 1, "Ctrl-F page");

	page = 1;
	sel = 2;
	set_select_keys(keys_pgup, 2);
	check_int(section_list_select(2, 3, &page, &sel), CHANGE_PAGE, "PgUp moves to the previous page tail");
	check_int(page, 0, "PgUp page");
	check_int(sel, 19, "PgUp selection");

	page = 1;
	sel = 2;
	set_select_keys(keys_ctrl_b, 2);
	check_int(section_list_select(2, 3, &page, &sel), CHANGE_PAGE, "Ctrl-B moves to the previous page tail");
	check_int(page, 0, "Ctrl-B page");
	check_int(sel, 19, "Ctrl-B selection");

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
	setpriv(&BBS_priv, 1, S_POST);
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
	memset(&fake_article, 0, sizeof(fake_article));
	fake_article.aid = 10;
	fake_article.sid = 1;
	fake_article.visible = 0;
	article_find_result = &fake_article;
	locate_result = 0;
	set_display_data_keys(keys_left, 1);
	ret = section_list_display("S1", 10);
	check_int(ret, 0, "deleted located article is viewed and exits directly");
	check_int(display_data_calls, 1, "deleted located article opens the content viewer");

	display_reset();
	section_find_result = &fake_section;
	fake_section.sid = 1;
	memset(&fake_article, 0, sizeof(fake_article));
	fake_article.aid = 10;
	fake_article.sid = 1;
	fake_article.visible = 0;
	article_find_result = &fake_article;
	locate_result = 0;
	{
		const int resize_left[] = {KEY_RESIZE, KEY_LEFT};

		set_display_data_keys(resize_left, 2);
	}
	ret = section_list_display("S1", 10);
	check_int(ret, 0, "deleted located article exits after resize");
	check_int(display_data_calls, 2, "deleted located article reloads after resize");

	display_reset();
	section_find_result = &fake_section;
	fake_section.sid = 1;
	memset(&fake_article, 0, sizeof(fake_article));
	fake_article.aid = 10;
	fake_article.sid = 2;
	fake_article.visible = 0;
	article_find_result = &fake_article;
	locate_result = 0;
	set_select_keys(keys_left, 1);
	ret = section_list_display("S1", 10);
	check_int(ret, 0, "deleted article from another section falls back to the list");
	check_int(display_data_calls, 0, "article from another section is not viewed");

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

	{
		MENU_SET ex_set;
		MENU ex_menus[3];
		MENU_ITEM ex_items[6];
		ARTICLE ex_articles[3];
		const int ks_null[] = {KEY_NULL};
		const int ks_timeout[] = {KEY_TIMEOUT};

		ex_article_case_reset(&ex_set, ex_menus, ex_items, ex_articles, 1);
		set_select_keys(ks_null, 1);
		check_int(section_list_ex_dir_display(&fake_section), 0, "ex menu exits on KEY_NULL");
		check_int(ex_detach_count, 1, "ex menu shm detached");
		check_contains(out_buf, "Ex 101", "ex menu rows are drawn natively");

		ex_article_case_reset(&ex_set, ex_menus, ex_items, ex_articles, 1);
		BBS_last_access_tm = time(NULL) - BBS_max_user_idle_time - 1;
		set_select_keys(ks_timeout, 1);
		check_int(section_list_ex_dir_display(&fake_section), 0, "idle timeout exits the ex menu");
		check_int(ex_detach_count, 1, "idle timeout detaches the ex menu shm");
	}
}

static void test_display_commands(void)
{
	const int k_left[] = {KEY_LEFT};
	const int k_down_left[] = {KEY_DOWN, KEY_LEFT};
	const int k_resize[] = {KEY_RESIZE};
	const int k_resize_left[] = {KEY_RESIZE, KEY_LEFT};
	const int k_cr_left[] = {CR, KEY_LEFT};
	const int k_down_cr_left[] = {KEY_DOWN, CR, KEY_LEFT};
	const int k_end_left[] = {KEY_END, KEY_LEFT};
	const int k_end[] = {KEY_END};
	const int k_post_left[] = {Ctrl('P'), KEY_LEFT};
	const int k_edit_left[] = {'E', KEY_LEFT};
	const int k_del_left[] = {'d', KEY_LEFT};
	const int k_meta_left[] = {Ctrl('Q'), KEY_LEFT};
	const int k_user[] = {Ctrl('A')};
	const int k_user_left[] = {Ctrl('A'), KEY_LEFT};
	const int k_favor_left[] = {'F', KEY_LEFT};
	const int k_unfavor_left[] = {'-', KEY_LEFT};
	const int k_exc_left[] = {'m', KEY_LEFT};
	const int k_first_topic_left[] = {'=', KEY_LEFT};
	const int k_last_topic_left[] = {'\\', KEY_LEFT};
	const int k_scan_new[] = {'S'};
	const int k_scan_new_left[] = {'S', KEY_LEFT};
	const int k_scan_back_left[] = {'A', KEY_LEFT};
		const int k_scan_fwd_left[] = {'a', KEY_LEFT};
	const int k_scan_fwd[] = {'a'};
	const int k_title_back[] = {'?'};
	const int k_title_fwd_left[] = {'/', KEY_LEFT};
	const int k_search_left[] = {'u', KEY_LEFT};
	const int k_help_left[] = {'h', KEY_LEFT};
	const int k_exdir_left[] = {'x', KEY_LEFT};
	const int k_top10_left[] = {'H', KEY_LEFT};
	const int k_inner_up_left[] = {KEY_UP, KEY_LEFT};
	const int k_inner_down_left[] = {KEY_DOWN, KEY_LEFT};
	const int k_inner_pgdn_left[] = {KEY_PGDN, KEY_LEFT};
	const int k_inner_resize_left[] = {KEY_RESIZE, KEY_LEFT};
	const int k_inner_eq_left[] = {'=', KEY_LEFT};
	const int k_inner_reply_left[] = {'r', KEY_LEFT};

	printf("Testing #8: list command flows ...\n");

	// Exit updates the remembered article, including pinned and invisible rows
	flow_reset(1, 1);
	query_ontop_offset = 0;
	last_article_ret = 1;
	last_article_ptr = &fake_articles[0];
	set_select_keys(k_left, 1);
	check_int(section_list_display("S1", 0), 0, "exit with pinned row remembers the last article");
	check_int(last_article_count, 1, "last article lookup on pinned exit");

	flow_reset(1, 1);
	query_ontop_offset = 0;
	last_article_ret = 0;
	set_select_keys(k_left, 1);
	check_int(section_list_display("S1", 0), 0, "exit with empty section clears location");
	check_int(last_article_count, 1, "last article lookup on empty pinned section");

	flow_reset(1, 1);
	query_ontop_offset = 0;
	last_article_ret = -1;
	set_select_keys(k_left, 1);
	check_int(section_list_display("S1", 0), -3, "last article lookup failure returns -3");

	flow_reset(1, 1);
	fake_articles[0].visible = 0;
	set_select_keys(k_left, 1);
	check_int(section_list_display("S1", 0), 0, "exit on invisible row clears location");

	// Page change and redraw
	flow_reset(1, 2);
	set_select_keys(k_down_left, 2);
	check_int(section_list_display("S1", 0), 0, "Down at tail requests the next page");
	check_int(query_page_id, 1, "next page queried");

	flow_reset(1, 1);
	wait_min_size_result = 0;
	set_select_keys(k_resize_left, 2);
	check_int(section_list_display("S1", 0), 0, "resize redraws and returns to the list");
	check_int(wait_min_size_count >= 1, 1, "resize waits for the minimum size");

	flow_reset(1, 1);
	wait_min_size_result = -1;
	set_select_keys(k_resize, 1);
	check_int(section_list_display("S1", 0), 0, "too-small resize leaves the list");
	check_int(wait_min_size_count, 1, "too-small resize checked the size");

	// Reading an article and its failures
	flow_reset(2, 1);
	set_display_data_keys(k_left, 1);
	set_select_keys(k_cr_left, 2);
	check_int(section_list_display("S1", 0), 0, "Enter reads the selected article");
	check_int(display_data_calls >= 1, 1, "reader was opened");
	check_int(view_set_count >= 1, 1, "viewed article is marked read");

	flow_reset(1, 1);
	cache_load_ret = -1;
	set_select_keys(k_cr_left, 2);
	check_int(section_list_display("S1", 0), 0, "article cache load failure returns to the list");
	check_int(display_data_calls, 0, "reader is not opened on cache failure");

	flow_reset(1, 1);
	cache_unload_ret = -1;
	set_select_keys(k_cr_left, 2);
	check_int(section_list_display("S1", 0), 0, "article cache unload failure returns to the list");
	check_int(display_data_calls, 1, "reader ran before unload failure");
	check_int(view_set_count, 0, "viewed is not marked when unload fails");

	flow_reset(1, 2);
	set_display_data_keys(k_inner_down_left, 2);
	set_select_keys(k_cr_left, 2);
	check_int(section_list_display("S1", 0), 0, "Down in the reader pages forward");
	check_int(display_data_calls, 2, "reader ran for the next page");
	check_int(query_page_id, 1, "reader next page queried");

	flow_reset(1, 2);
	set_display_data_keys(k_inner_up_left, 2);
	set_select_keys(k_down_cr_left, 3);
	check_int(section_list_display("S1", 0), 0, "Up in the reader pages back");
	check_int(display_data_calls, 2, "reader ran for the previous page");
	check_int(query_page_id, 0, "reader previous page queried");

	flow_reset(1, 1);
	locate_result = 1;
	locate_page20 = 1;
	locate_offset20 = 0;
	locate_article_count = 1;
	set_display_data_keys(k_inner_pgdn_left, 2);
	set_select_keys(k_cr_left, 2);
	check_int(section_list_display("S1", 0), 0, "PgDn in the reader jumps a page");
	check_int(query_page_id, 1, "reader page jump queried");

	flow_reset(1, 1);
	set_display_data_keys(k_inner_resize_left, 2);
	set_select_keys(k_cr_left, 2);
	check_int(section_list_display("S1", 0), 0, "resize in the reader redraws and exits");
	check_int(display_data_calls, 2, "reader reopened after resize");

	flow_reset(1, 1);
	locate_result = 1;
	locate_page20 = 1;
	locate_offset20 = 0;
	locate_article_count = 1;
	set_display_data_keys(k_inner_eq_left, 2);
	set_select_keys(k_cr_left, 2);
	check_int(section_list_display("S1", 0), 0, "topic jump in the reader changes page");
	check_int(query_page_id, 1, "reader topic jump queried");

	flow_reset(1, 1);
	article_reply_ret = 1;
	set_display_data_keys(k_inner_reply_left, 2);
	set_select_keys(k_cr_left, 2);
	check_int(section_list_display("S1", 0), 0, "reply from the reader returns to the list");
	check_int(article_reply_count, 1, "reply was invoked");

	// Post, edit and delete
	flow_reset(1, 1);
	article_post_ret = 1;
	set_select_keys(k_post_left, 2);
	check_int(section_list_display("S1", 0), 0, "post from the list returns");
	check_int(article_post_count, 1, "post success invoked");

	flow_reset(1, 1);
	article_post_ret = -1;
	set_select_keys(k_post_left, 2);
	check_int(section_list_display("S1", 0), 0, "post failure returns to the list");
	check_int(article_post_count, 1, "post failure invoked");

	flow_reset(1, 1);
	setpriv(&BBS_priv, 1, S_LIST);
	set_select_keys(k_edit_left, 2);
	check_int(section_list_display("S1", 0), 0, "edit without post privilege is ignored");
	check_int(article_modify_count, 0, "edit did not run without privilege");

	flow_reset(1, 1);
	fake_articles[0].uid = 99;
	set_select_keys(k_edit_left, 2);
	check_int(section_list_display("S1", 0), 0, "edit of another user's article is ignored");
	check_int(article_modify_count, 0, "edit did not run for another user");

	flow_reset(1, 1);
	article_modify_ret = 1;
	set_select_keys(k_edit_left, 2);
	check_int(section_list_display("S1", 0), 0, "edit success returns to the list");
	check_int(article_modify_count, 1, "edit success invoked");

	flow_reset(1, 1);
	article_modify_ret = -1;
	set_select_keys(k_edit_left, 2);
	check_int(section_list_display("S1", 0), 0, "edit failure returns to the list");
	check_int(article_modify_count, 1, "edit failure invoked");

	flow_reset(1, 1);
	setpriv(&BBS_priv, 1, S_LIST);
	set_select_keys(k_del_left, 2);
	check_int(section_list_display("S1", 0), 0, "delete without post privilege is ignored");
	check_int(article_del_count, 0, "delete did not run without privilege");

	flow_reset(1, 1);
	fake_articles[0].uid = 99;
	set_select_keys(k_del_left, 2);
	check_int(section_list_display("S1", 0), 0, "delete of another user's article is ignored");
	check_int(article_del_count, 0, "delete did not run for another user");

	flow_reset(1, 1);
	setpriv(&BBS_priv, 1, S_LIST | S_POST | S_MAN_S);
	fake_articles[0].uid = 99;
	article_del_ret = 1;
	set_select_keys(k_del_left, 2);
	check_int(section_list_display("S1", 0), 0, "moderator delete succeeds");
	check_int(article_del_count, 1, "moderator delete invoked");

	flow_reset(1, 1);
	article_del_ret = -1;
	set_select_keys(k_del_left, 2);
	check_int(section_list_display("S1", 0), 0, "delete failure returns to the list");
	check_int(article_del_count, 1, "delete failure invoked");

	// Article metadata and user query
	flow_reset(1, 1);
	set_select_keys(k_meta_left, 2);
	check_int(section_list_display("S1", 0), 0, "article metadata returns to the list");
	check_int(display_meta_count, 1, "metadata viewer invoked");

	flow_reset(1, 1);
	query_user_uid_ret = -1;
	set_select_keys(k_user, 1);
	check_int(section_list_display("S1", 0), -2, "user lookup failure returns -2");

	flow_reset(1, 1);
	query_user_uid_ret = 0;
	set_select_keys(k_user_left, 2);
	check_int(section_list_display("S1", 0), 0, "deleted user notice returns to the list");
	check_contains(out_buf, "该用户已升天", "deleted user notice shown");
	check_int(user_info_display_count, 0, "deleted user has no profile");

	flow_reset(1, 1);
	query_user_uid_ret = 1;
	set_select_keys(k_user_left, 2);
	check_int(section_list_display("S1", 0), 0, "user profile returns to the list");
	check_int(user_info_display_count, 1, "user profile displayed");

	flow_reset(1, 1);
	query_user_uid_ret = 1;
	user_info_display_ret = -1;
	set_select_keys(k_user_left, 2);
	check_int(section_list_display("S1", 0), 0, "user profile failure returns to the list");
	check_int(user_info_display_count, 1, "user profile attempted");

	// Favorites and excerption
	flow_reset(1, 1);
	set_select_keys(k_favor_left, 2);
	check_int(section_list_display("S1", 0), 0, "favor returns to the list");
	check_int(favor_set_count, 1, "favor invoked");
	check_int(favor_set_aid, 100, "favor uses the topic article");
	check_int(favor_set_state, 1, "favor sets the flag");

	flow_reset(1, 1);
	set_select_keys(k_unfavor_left, 2);
	check_int(section_list_display("S1", 0), 0, "unfavor returns to the list");
	check_int(favor_set_state, 0, "unfavor clears the flag");

	flow_reset(1, 1);
	favor_set_ret = -1;
	set_select_keys(k_favor_left, 2);
	check_int(section_list_display("S1", 0), 0, "favor failure returns to the list");
	check_int(favor_set_count, 1, "favor failure invoked");

	flow_reset(1, 1);
	favor_set_ret = ARTICLE_FAVOR_SET_LIMITED;
	set_select_keys(k_favor_left, 2);
	check_int(section_list_display("S1", 0), 0, "favor limit returns to the list");
	check_int(favor_set_count, 1, "favor limit invoked");
	check_contains(out_buf, "收藏数量已达上限", "favor limit notice shown");

	flow_reset(1, 1);
	setpriv(&BBS_priv, 1, S_LIST | S_POST | S_MAN_S);
	fake_articles[0].excerption = 0;
	set_select_keys(k_exc_left, 2);
	check_int(section_list_display("S1", 0), 0, "excerption set returns to the list");
	check_int(excerption_set_count, 1, "excerption set invoked");
	check_int(excerption_set_value, 1, "excerption toggles on");

	flow_reset(1, 1);
	setpriv(&BBS_priv, 1, S_LIST | S_POST | S_MAN_S);
	fake_articles[0].excerption = 1;
	set_select_keys(k_exc_left, 2);
	check_int(section_list_display("S1", 0), 0, "excerption unset returns to the list");
	check_int(excerption_set_value, 0, "excerption toggles off");

	flow_reset(1, 1);
	set_select_keys(k_exc_left, 2);
	check_int(section_list_display("S1", 0), 0, "excerption without privilege is ignored");
	check_int(excerption_set_count, 0, "excerption did not run without privilege");

	flow_reset(1, 1);
	setpriv(&BBS_priv, 1, S_LIST | S_POST | S_MAN_S);
	excerption_set_ret = -1;
	set_select_keys(k_exc_left, 2);
	check_int(section_list_display("S1", 0), 0, "excerption failure returns to the list");
	check_int(excerption_set_count, 1, "excerption failure invoked");

	// Topic navigation and last section article
	flow_reset(1, 1);
	locate_result = 1;
	locate_page20 = 1;
	locate_offset20 = 0;
	locate_article_count = 1;
	set_select_keys(k_first_topic_left, 2);
	check_int(section_list_display("S1", 0), 0, "first topic jump returns");
	check_int(locate_direction, -1, "first topic scans backward");
	check_int(locate_step, BBS_article_limit_per_section, "topic jump uses the section limit");
	check_int(query_page_id, 1, "first topic page queried");

	flow_reset(1, 1);
	locate_result = 1;
	locate_page20 = 1;
	locate_offset20 = 0;
	locate_article_count = 1;
	set_select_keys(k_last_topic_left, 2);
	check_int(section_list_display("S1", 0), 0, "last topic jump returns");
	check_int(locate_direction, 1, "last topic scans forward");
	check_int(query_page_id, 1, "last topic page queried");

	flow_reset(1, 1);
	last_article_ret = 0;
	set_select_keys(k_end_left, 2);
	check_int(section_list_display("S1", 0), 0, "last section article on empty page");
	check_int(last_article_count, 1, "last section article checked");

	flow_reset(1, 1);
	last_article_ret = -1;
	set_select_keys(k_end, 1);
	check_int(section_list_display("S1", 0), -3, "last section article failure returns -3");

	flow_reset(1, 1);
	last_article_ret = 1;
	last_article_ptr = &fake_articles[0];
	locate_result = 1;
	locate_page20 = 1;
	locate_offset20 = 0;
	locate_article_count = 1;
	set_select_keys(k_end_left, 2);
	check_int(section_list_display("S1", 0), 0, "last section article locates the page");
	check_int(last_article_count, 1, "last section article located");
	check_int(query_page_id, 1, "last section article page queried");

	// Scans
	flow_reset(1, 1);
	scan_unread_ret = 0;
	set_select_keys(k_scan_new_left, 2);
	check_int(section_list_display("S1", 0), 0, "no unread article stays on the list");

	flow_reset(1, 1);
	scan_unread_ret = -1;
	set_select_keys(k_scan_new, 1);
	check_int(section_list_display("S1", 0), -3, "unread scan failure returns -3");

	flow_reset(1, 1);
	scan_unread_ret = 1;
	scan_unread_ptr = &fake_articles[0];
	locate_result = 1;
	locate_page20 = 1;
	locate_offset20 = 0;
	locate_article_count = 1;
	set_select_keys(k_scan_new_left, 2);
	check_int(section_list_display("S1", 0), 0, "unread article is located");
	check_int(query_page_id, 1, "unread article page queried");

	flow_reset(1, 1);
	get_data_ret = 0;
	get_data_value[0] = '\0';
	set_select_keys(k_scan_fwd_left, 2);
	check_int(section_list_display("S1", 0), 0, "empty author search stays on the list");

	flow_reset(1, 1);
	get_data_ret = 4;
	strcpy(get_data_value, "1bad");
	set_select_keys(k_scan_back_left, 2);
	check_int(section_list_display("S1", 0), 0, "invalid author name is ignored");

	flow_reset(1, 1);
	get_data_ret = 4;
	strcpy(get_data_value, "user");
	query_user_by_name_ret = -1;
	set_select_keys(k_scan_fwd_left, 2);
	check_int(section_list_display("S1", 0), 0, "author lookup failure stays on the list");

	flow_reset(1, 1);
	get_data_ret = 4;
	strcpy(get_data_value, "user");
	query_user_by_name_ret = 0;
	query_user_uid_value = 0;
	scan_username_ret = 0;
	set_select_keys(k_scan_back_left, 2);
	check_int(section_list_display("S1", 0), 0, "author name scan not found stays on the list");

	flow_reset(1, 1);
	get_data_ret = 4;
	strcpy(get_data_value, "user");
	query_user_by_name_ret = 0;
	query_user_uid_value = 0;
	scan_username_ret = -1;
	set_select_keys(k_scan_fwd, 1);
	check_int(section_list_display("S1", 0), -3, "author name scan failure returns -3");

	flow_reset(1, 1);
	get_data_ret = 4;
	strcpy(get_data_value, "user");
	query_user_by_name_ret = 0;
	query_user_uid_value = 0;
	scan_username_ret = 1;
	scan_username_ptr = &fake_articles[0];
	locate_result = 1;
	locate_page20 = 1;
	locate_offset20 = 0;
	locate_article_count = 1;
	set_select_keys(k_scan_fwd_left, 2);
	check_int(section_list_display("S1", 0), 0, "author name scan locates the article");
	check_int(query_page_id, 1, "author name scan page queried");

	flow_reset(1, 1);
	get_data_ret = 4;
	strcpy(get_data_value, "user");
	query_user_by_name_ret = 1;
	query_user_uid_value = 42;
	scan_uid_ret = 0;
	set_select_keys(k_scan_back_left, 2);
	check_int(section_list_display("S1", 0), 0, "author uid scan not found stays on the list");

	flow_reset(1, 1);
	get_data_ret = 4;
	strcpy(get_data_value, "user");
	query_user_by_name_ret = 1;
	query_user_uid_value = 42;
	scan_uid_ret = -1;
	set_select_keys(k_scan_fwd, 1);
	check_int(section_list_display("S1", 0), -3, "author uid scan failure returns -3");

	flow_reset(1, 1);
	get_data_ret = 4;
	strcpy(get_data_value, "user");
	query_user_by_name_ret = 1;
	query_user_uid_value = 42;
	scan_uid_ret = 1;
	scan_uid_ptr = &fake_articles[0];
	locate_result = 1;
	locate_page20 = 1;
	locate_offset20 = 0;
	locate_article_count = 1;
	set_select_keys(k_scan_fwd_left, 2);
	check_int(section_list_display("S1", 0), 0, "author uid scan locates the article");
	check_int(query_page_id, 1, "author uid scan page queried");

	flow_reset(1, 1);
	get_data_ret = 0;
	get_data_value[0] = '\0';
	set_select_keys(k_title_fwd_left, 2);
	check_int(section_list_display("S1", 0), 0, "empty title search stays on the list");

	flow_reset(1, 1);
	get_data_ret = 3;
	strcpy(get_data_value, "foo");
	scan_title_ret = -1;
	set_select_keys(k_title_back, 1);
	check_int(section_list_display("S1", 0), -3, "title scan failure returns -3");

	flow_reset(1, 1);
	get_data_ret = 3;
	strcpy(get_data_value, "foo");
	scan_title_ret = 0;
	set_select_keys(k_title_fwd_left, 2);
	check_int(section_list_display("S1", 0), 0, "title scan not found stays on the list");

	flow_reset(1, 1);
	get_data_ret = 3;
	strcpy(get_data_value, "foo");
	scan_title_ret = 1;
	scan_title_ptr = &fake_articles[0];
	locate_result = 1;
	locate_page20 = 1;
	locate_offset20 = 0;
	locate_article_count = 1;
	set_select_keys(k_title_fwd_left, 2);
	check_int(section_list_display("S1", 0), 0, "title scan locates the article");
	check_int(query_page_id, 1, "title scan page queried");

	// Other list helpers
	flow_reset(1, 1);
	set_select_keys(k_search_left, 2);
	check_int(section_list_display("S1", 0), 0, "user search returns to the list");
	check_int(user_list_search_count, 1, "user search invoked");

	flow_reset(1, 1);
	set_select_keys(k_help_left, 2);
	check_int(section_list_display("S1", 0), 0, "help returns to the list");
	check_int(display_file_count, 1, "help file shown");

	flow_reset(1, 1);
	fake_section.ex_menu_tm = 0;
	set_select_keys(k_exdir_left, 2);
	check_int(section_list_display("S1", 0), 0, "closed excerption directory returns to the list");
	check_contains(out_buf, "该版块精华区未开放", "closed excerption notice shown");

	flow_reset(1, 1);
	set_select_keys(k_top10_left, 2);
	check_int(section_list_display("S1", 0), 0, "top10 returns to the list");
	check_int(show_top10_count, 1, "top10 menu invoked");
}

static void test_aid_locations_io(void)
{
	char orig_cwd[FILE_PATH_LEN];
	char workdir[64];
	char path[FILE_PATH_LEN];
	char rid[64];
	struct stat sb;
	FILE *fp;
	// The pool is 4.5 MB; on Cygwin the main thread stack is smaller than that
	static SECTION_LIST_POOL pool;

	printf("Testing #10: section aid location save and load ...\n");

	display_reset();
	memset(&pool, 0, sizeof(pool));
	pool.section_count = 2;
	pool.sections[0].sid = 1;
	pool.sections[1].sid = 2;
	p_section_list_pool = &pool;
	fake_section.sid = 1;
	section_find_result = &fake_section;

	snprintf(workdir, sizeof(workdir), "/tmp/test_sld_aid.%ld", (long)getpid());
	if (getcwd(orig_cwd, sizeof(orig_cwd)) == NULL || mkdir(workdir, 0700) != 0 || chdir(workdir) < 0)
	{
		check_int(0, 1, "temporary aid-location directory available");
		return;
	}

	check_int(section_aid_locations_save(10), -1, "save without a location directory fails");
	check_int(section_aid_locations_load(10), 0, "missing aid-location file loads as empty");
	check_int(mkdir("var", 0755), 0, "create var directory");
	path[0] = '\0';
	fp = fopen("var/section_aid_loc", "w");
	check_int(fp != NULL, 1, "blocked path file created");
	if (fp != NULL)
	{
		fclose(fp);
	}
	check_int(section_aid_locations_load(10), -1, "non-directory location path fails to open");

	unlink("var/section_aid_loc");
	check_int(mkdir("var/section_aid_loc", 0755), 0, "create aid-location directory");

	section_aid_locations[0] = 123;
	section_aid_locations[1] = 456;
	check_int(section_aid_locations_save(10), 0, "save two section locations");
	snprintf(path, sizeof(path), "%s/10", "var/section_aid_loc");
	check_int(stat(path, &sb), 0, "location file exists");
	check_int((long)sb.st_size, 16, "location file stores two (sid, aid) pairs");

	section_aid_locations[0] = 0;
	section_aid_locations[1] = 0;
	section_index_result = 0;
	check_int(section_aid_locations_load(10), 0, "load saved locations");
	check_int(section_aid_locations[0], 123, "existing section location restored");
	check_int(section_aid_locations[1], 0, "section with no matching record is skipped");

	snprintf(path, sizeof(path), "%s/11", "var/section_aid_loc");
	fp = fopen(path, "wb");
	if (fp != NULL)
	{
		fwrite("\x01", 1, 1, fp);
		fclose(fp);
	}
	check_int(section_aid_locations_load(11), 0, "truncated trailing record is ignored");

	snprintf(path, sizeof(path), "%s/12", "var/section_aid_loc");
	check_int(mkdir(path, 0755), 0, "create directory where location file belongs");
	check_int(section_aid_locations_load(12), -2, "read error on a directory reports -2");
	rmdir(path);

	snprintf(path, sizeof(path), "%s/13", "var/section_aid_loc");
	if (symlink("/dev/full", path) == 0)
	{
		check_int(section_aid_locations_save(13), -1, "flush failure during save reports -1");
		unlink(path);
	}

	snprintf(path, sizeof(path), "%s/14", "var/section_aid_loc");
	fp = fopen(path, "wb");
	if (fp != NULL)
	{
		int32_t rec[2] = {1, 999};
		fwrite(rec, sizeof(rec), 1, fp);
		fclose(fp);
	}
	section_index_result = -1;
	check_int(section_aid_locations_load(14), -3, "section index failure reports -3");
	snprintf(path, sizeof(path), "%s/14", "var/section_aid_loc");
	unlink(path);
	section_index_result = 0;

	snprintf(rid, sizeof(rid), "%s/10", "var/section_aid_loc");
	unlink(rid);
	rmdir("var/section_aid_loc");
	rmdir("var");

	if (chdir(orig_cwd) < 0)
	{
		check_int(0, 1, "restore working directory");
		return;
	}
	rmdir(workdir);
	p_section_list_pool = NULL;
}

static void test_gbk_middle_dot_alignment(void)
{
	ARTICLE a;
	const ARTICLE *pa[1];
	int ontop[1] = {0};
	int saved_fixed = UTF8_fixed_width;
	int saved_gbk = UTF8_gbk_output;
	const char *p_title;
	char prefix[SCREEN_COLS_MAX * 4 + 1];
	size_t n;

	printf("Testing #11: GBK middle-dot nickname alignment ...\n");
	display_reset();
	memset(&a, 0, sizeof(a));
	a.aid = 10;
	a.tid = 0;
	a.uid = 7;
	a.visible = 1;
	snprintf(a.username, sizeof(a.username), "me");
	snprintf(a.nickname, sizeof(a.nickname), "Leaf\u30fb\u91cd\u51fa\u6c5f\u6e56");
	snprintf(a.title, sizeof(a.title), "Root Title");
	a.sub_dt = time(NULL);
	pa[0] = &a;
	favor_check_ret = 0;
	view_check_ret = 0;
	UTF8_fixed_width = 0;
	UTF8_gbk_output = 1;

	check_int(section_list_draw_items(pa, 1, 1, ontop), 0, "draw item with GBK middle dot");
	p_title = strstr(drawn_rows[4], "Root Title");
	check_int(p_title != NULL, 1, "the GBK middle-dot row is drawn");
	if (p_title != NULL)
	{
		n = (size_t)(p_title - drawn_rows[4]);
		if (n > sizeof(prefix) - 1)
		{
			n = sizeof(prefix) - 1;
		}
		memcpy(prefix, drawn_rows[4], n);
		prefix[n] = '\0';
		check_int(str_length_mode(prefix, 1, 0), 43,
				  "the GBK middle-dot row puts the title after the two-column bullet");
		check_int(str_length_mode(prefix, 1, 1), 45,
				  "the narrow mapped glyph leaves one extra pad column over fixed-width measure");
	}

	UTF8_fixed_width = saved_fixed;
	UTF8_gbk_output = saved_gbk;
}

static void queue_search_data(const char *text)
{
	get_data_queue_active = 1;
	if (get_data_queue_len < (int)(sizeof(get_data_queue) / sizeof(get_data_queue[0])))
	{
		snprintf(get_data_queue[get_data_queue_len], sizeof(get_data_queue[0]), "%s", text);
		get_data_queue_len++;
	}
}

static void test_section_search(void)
{
	char sname[BBS_section_name_max_len + 1];
	const int k_timeout[] = {KEY_TIMEOUT};
	int i;

	printf("Testing #12: section search select ...\n");

	// Empty input Enter prompts, Esc cancels
	display_reset();
	{
		int ks[] = {CR, KEY_ESC};

		set_select_keys(ks, 2);
		check_int(section_list_search_select(sname, sizeof(sname)), 0, "empty search input cancels");
	}
	check_int(section_query_calls, 0, "empty prefix never queries");
	check_contains(out_buf, "请输入版块名称或前缀", "empty Enter shows input hint");

	// Invalid section name is reported live
	display_reset();
	{
		int ks[] = {'-', KEY_ESC};

		set_select_keys(ks, 2);
		check_int(section_list_search_select(sname, sizeof(sname)), 0, "invalid name cancels on Esc");
	}
	check_int(section_query_calls, 0, "invalid name never queries");
	check_int(press_count, 0, "invalid name does not block on a key");
	check_contains(out_buf, "版块名称格式非法", "invalid section name notice");

	// Esc cancels typed input
	display_reset();
	section_query_ret = 1;
	section_query_sids[0] = 1;
	snprintf(section_query_names[0], sizeof(section_query_names[0]), "SysOp");
	{
		int ks[] = {'s', KEY_ESC};

		set_select_keys(ks, 2);
		check_int(section_list_search_select(sname, sizeof(sname)), 0, "Esc cancels search");
	}
	check_int(section_query_calls, 1, "typed char queried once before Esc");
	check_int(str_input_ex_calls, 1, "section search uses str_input_ex");

	// Ctrl-C cancels typed input
	display_reset();
	section_query_ret = 1;
	section_query_sids[0] = 1;
	snprintf(section_query_names[0], sizeof(section_query_names[0]), "SysOp");
	{
		int ks[] = {'s', Ctrl('C')};

		set_select_keys(ks, 2);
		check_int(section_list_search_select(sname, sizeof(sname)), 0, "Ctrl-C cancels search");
	}
	check_int(section_query_calls, 1, "typed char queried once before Ctrl-C");

	// Query failure
	display_reset();
	section_query_ret = -1;
	{
		int ks[] = {'s'};

		set_select_keys(ks, 1);
		check_int(section_list_search_select(sname, sizeof(sname)), -1, "query error returns -1");
	}
	check_int(section_query_calls, 1, "query error came from the prefix lookup");
	check_str(section_query_last_prefix, "s", "query failure stops on the typed prefix");

	// No match is reported live
	display_reset();
	section_query_ret = 0;
	{
		int ks[] = {'z', 'z', 'z', CR, KEY_ESC};

		set_select_keys(ks, 5);
		check_int(section_list_search_select(sname, sizeof(sname)), 0, "no match returns 0");
	}
	check_int(section_query_calls, 4, "each input update queries the prefix");
	check_str(section_query_last_prefix, "zzz", "query uses the latest typed prefix");
	check_int(press_count, 0, "no match does not block on a key");
	check_contains(out_buf, "没有找到符合条件的版块", "no match notice");

	// Unique match is shown live and waits for Enter
	display_reset();
	section_query_ret = 1;
	section_query_sids[0] = 1;
	snprintf(section_query_names[0], sizeof(section_query_names[0]), "SysOp");
	{
		int ks[] = {'s', 'y'};

		set_select_keys(ks, 2);
		check_int(section_list_search_select(sname, sizeof(sname)), 0, "unique match waits for Enter");
	}
	check_int(section_query_calls, 2, "each typed char re-queries the unique match");
	check_str(section_query_last_prefix, "sy", "unique match tracks the typed prefix");
	check_contains(out_buf, "匹配到版块: SysOp", "unique match candidate is shown immediately");

	// Enter selects a unique match
	display_reset();
	section_query_ret = 1;
	section_query_sids[0] = 1;
	snprintf(section_query_names[0], sizeof(section_query_names[0]), "SysOp");
	{
		int ks[] = {'s', 'y', CR};

		set_select_keys(ks, 3);
		check_int(section_list_search_select(sname, sizeof(sname)), 1, "Enter selects a unique match");
	}
	check_str(sname, "SysOp", "selected section name");
	check_int(section_query_calls, 3, "Enter rechecks the unique match");
	check_str(section_query_last_prefix, "sy", "selection uses the typed prefix");

	// A match the user may not read is filtered out
	display_reset();
	section_query_ret = 1;
	section_query_sids[0] = 99;
	snprintf(section_query_names[0], sizeof(section_query_names[0]), "Hidden");
	{
		int ks[] = {'h', KEY_ESC};

		set_select_keys(ks, 2);
		check_int(section_list_search_select(sname, sizeof(sname)), 0, "unreadable match is treated as no match");
	}
	check_contains(out_buf, "没有找到符合条件的版块", "unreadable match shows the no-match notice");
	check_int(strstr(out_buf, "Hidden") == NULL, 1, "unreadable candidate is not shown");

	// Multiple candidates are listed immediately and can be cancelled
	display_reset();
	section_query_ret = 2;
	section_query_sids[0] = 1;
	section_query_sids[1] = 1;
	snprintf(section_query_names[0], sizeof(section_query_names[0]), "SysOp");
	snprintf(section_query_names[1], sizeof(section_query_names[1]), "SMTP");
	{
		int ks[] = {'s', 'y', KEY_ESC};

		set_select_keys(ks, 3);
		check_int(section_list_search_select(sname, sizeof(sname)), 0, "multiple candidates with ESC cancel");
	}
	check_int(section_query_calls, 2, "each typed char updates the candidate list");
	check_str(section_query_last_prefix, "sy", "multiple candidate query uses the typed prefix");
	check_contains(out_buf, "存在多个匹配的版块", "multiple candidates notice");
	check_contains(out_buf, "SysOp", "first candidate listed");
	check_contains(out_buf, "SMTP", "second candidate listed");

	// Enter with multiple matches selects the first match
	display_reset();
	section_query_ret = 2;
	section_query_sids[0] = 1;
	section_query_sids[1] = 1;
	snprintf(section_query_names[0], sizeof(section_query_names[0]), "SysOp");
	snprintf(section_query_names[1], sizeof(section_query_names[1]), "SysOp2");
	{
		int ks[] = {'s', CR};

		set_select_keys(ks, 2);
		check_int(section_list_search_select(sname, sizeof(sname)), 1, "Enter with multiple matches selects the first");
	}
	check_str(sname, "SysOp", "Enter selects the first matching section");
	check_int(section_query_calls, 2, "Enter re-queries the multiple matches");

	// Timeout during input is an error
	display_reset();
	set_select_keys(k_timeout, 1);
	check_int(section_list_search_select(sname, sizeof(sname)), -1, "timeout during input returns -1");

	// More than 60 matches shows the overflow notice
	display_reset();
	section_query_ret = 61;
	for (i = 0; i < 61; i++)
	{
		section_query_sids[i] = 1;
		snprintf(section_query_names[i], sizeof(section_query_names[i]), "Sec%03d", i);
	}
	{
		int ks[] = {'s', KEY_ESC};

		set_select_keys(ks, 2);
		check_int(section_list_search_select(sname, sizeof(sname)), 0, "overflow candidates cancel");
	}
	check_contains(out_buf, "还有更多...", "overflow candidate notice");
	check_contains(out_buf, "Sec059", "60th candidate is listed");
	check_int(strstr(out_buf, "Sec060") == NULL, 1, "candidate beyond the visible grid is not printed");

	// Public wrapper propagates cancel
	display_reset();
	{
		int ks[] = {KEY_ESC};

		set_select_keys(ks, 1);
		check_int(section_list_search(), 0, "section_list_search cancels on Esc");
	}
}


static SECTION_LIST_POOL board_pool;

static void board_fixture_fill(SECTION_LIST *p_section, int32_t sid, int32_t class_id,
							   int32_t section_sort_order, int8_t enable,
							   const char *sname, const char *stitle, const char *master_list,
							   int32_t visible_article_count, int read_user_level)
{
	memset(p_section, 0, sizeof(*p_section));
	p_section->sid = sid;
	p_section->class_id = class_id;
	p_section->section_sort_order = section_sort_order;
	p_section->enable = enable;
	p_section->visible_article_count = visible_article_count;
	p_section->read_user_level = read_user_level;
	snprintf(p_section->sname, sizeof(p_section->sname), "%s", sname);
	snprintf(p_section->stitle, sizeof(p_section->stitle), "%s", stitle);
	snprintf(p_section->master_list, sizeof(p_section->master_list), "%s", master_list);
}

static void board_fixture_class(SECTION_CLASS *p_class, int32_t cid, int32_t sort_order,
								const char *name, const char *title)
{
	memset(p_class, 0, sizeof(*p_class));
	p_class->cid = cid;
	p_class->sort_order = sort_order;
	snprintf(p_class->name, sizeof(p_class->name), "%s", name);
	snprintf(p_class->title, sizeof(p_class->title), "%s", title);
}

static void board_fixture_reset(void)
{
	display_reset();
	memset(&board_pool, 0, sizeof(board_pool));
	p_section_list_pool = &board_pool;
	setpriv(&BBS_priv, 0, S_LIST | S_POST);

	board_pool.section_count = 5;
	board_pool.class_count = 3;
	board_fixture_class(&board_pool.classes[0], 2, 10, "catB", "Cat B");
	board_fixture_class(&board_pool.classes[1], 1, 5, "catA", "Cat A");
	board_fixture_class(&board_pool.classes[2], 3, 1, "catC", "Cat C");

	// Source order differs from the loader-maintained order index on purpose
	board_pool.order_index_count = 5;
	board_pool.order_indexes[0] = 3;
	board_pool.order_indexes[1] = 2;
	board_pool.order_indexes[2] = 1;
	board_pool.order_indexes[3] = 0;
	board_pool.order_indexes[4] = 4;

	board_fixture_fill(&board_pool.sections[0], 10, 2, 20, 1, "sBeta", "Beta Desc", "modB1 modB2 ", 7,
					   P_USER);
	board_fixture_fill(&board_pool.sections[1], 20, 1, 30, 1, "Alpha", "Alpha Desc", "modA1 ", 123,
					   P_GUEST);
	board_fixture_fill(&board_pool.sections[2], 30, 1, 10, 1, "Zero", "Zero Desc", "", 0,
					   P_GUEST);
	board_fixture_fill(&board_pool.sections[3], 40, 3, 15, 1, "Hidden", "Hidden Desc", "modH ", 5,
					   P_ADMIN_S);
	board_fixture_fill(&board_pool.sections[4], 50, 1, 5, 0, "Disabled", "Disabled Desc", "", 99,
					   P_GUEST);

	board_pool.sections[0].ex_article_count = 5;
	board_pool.sections[0].ex_menu_tm = 1700000000;
	board_pool.sections[1].ex_article_count = 0;
	board_pool.sections[1].ex_menu_tm = 1700000000;
	board_pool.sections[2].ex_article_count = 4;
	board_pool.sections[2].ex_menu_tm = 1700000000;
	board_pool.sections[3].ex_article_count = 3;
	board_pool.sections[3].ex_menu_tm = 1700000000;
	board_pool.sections[4].ex_article_count = 9;
	board_pool.sections[4].ex_menu_tm = 1700000000;
}

static void test_native_board_list(void)
{
	const int k_esc[] = {KEY_ESC};
	const int k_down_r_left_esc[] = {KEY_DOWN, 'r', KEY_LEFT, KEY_ESC};
	const int k_cr_left_esc[] = {CR, KEY_LEFT, KEY_ESC};
	const int k_r_left_esc[] = {'r', KEY_LEFT, KEY_ESC};
	const int k_e[] = {'e'};
	const int k_s_esc[] = {'S', KEY_ESC};
	const int k_slash_esc[] = {'/', KEY_ESC};
	const int k_h_esc[] = {'h', KEY_ESC};
	const int k_upper_h_esc[] = {'H', KEY_ESC};
	const int k_lower_s_esc[] = {'s', KEY_ESC};
	const int k_ctrl_s_esc[] = {Ctrl('S'), KEY_ESC};
	const int k_timeout_esc[] = {KEY_TIMEOUT, KEY_ESC};
	const char *row_text;

	printf("Testing #13: native board lists ...\n");

	// Section group list: counts only readable enabled sections and omits empty groups
	board_fixture_reset();
	set_select_keys(k_esc, 1);
	check_int(section_list_group_display(), 0, "group list exits on ESC");
	check_str(top_left, "[栏目列表]", "group list uses the existing title");
	check_contains(out_buf, "版块数量", "group list draws the existing header");
	check_contains(out_buf,
				   "主选单[\033[1;32m←\033[0;37m,\033[1;32me\033[0;37m] "
				   "阅读[\033[1;32m→\033[0;37m,\033[1;32mr\033[0;37m] "
				   "选择[\033[1;32m↑\033[0;37m,\033[1;32m↓\033[0;37m] "
				   "添加[\033[1;32ma\033[0;37m,\033[1;32mA\033[0;37m] "
				   "搜寻[\033[1;32m/\033[0;37m] "
				   "求助[\033[1;32mh\033[0;37m]",
				   "group list draws the KBS-style hint");
	row_text = drawn_rows[4] + 3;
	check_str(row_text, "     2 ＋  catA                            [Cat A]",
			  "first group row follows the sort order and keeps the column layout");
	row_text = drawn_rows[5] + 3;
	check_str(row_text, "     1 ＋  catB                            [Cat B]",
			  "second group counts the readable sections of its class");
	check_int(strstr(out_buf, "catC") == NULL, 1, "group list omits categories with no readable sections");
	check_int(drawn_rows[4][0], '>', "first group row carries the cursor");
	check_int(drawn_rows[5][0], ' ', "unselected group rows have no cursor");
	check_int(draw_row, 4, "group list leaves the cursor on the selected row");
	check_int(draw_col, 1, "group list leaves the cursor within the first columns");
	check_int(section_rd_lock_calls, 5, "group snapshot reads every section once");
	check_int(section_rd_unlock_calls, 5, "group snapshot releases every section");
	check_int(section_global_rd_lock_calls, 1, "snapshot takes the global read lock once");
	check_int(section_global_rd_unlock_calls, 1, "snapshot releases the global read lock once");
	check_int(strstr(out_buf, "Disabled") == NULL, 1, "disabled sections are not grouped");

	board_fixture_reset();
	BBS_priv.level = P_GUEST;
	set_select_keys(k_esc, 1);
	section_list_group_display();
	check_contains(out_buf, "catA", "guest sees category with guest-readable boards");
	check_int(strstr(out_buf, "catB") == NULL && strstr(out_buf, "catC") == NULL, 1,
			  "guest omits categories without guest-readable boards");

	// Group list inline search filters category rows and opens the first match on Enter
	board_fixture_reset();
	{
		int ks[] = {'/', 'c', 'a', 't', 'a', KEY_ESC};

		set_select_keys(ks, 6);
		check_int(section_list_group_display(), 0, "group list inline filter returns to groups");
	}
	check_int(str_input_ex_calls == 1, 1, "slash opens inline group search");
	check_contains(out_buf, "查找栏目: ", "group inline search shows its prompt");
	check_contains(last_search_row4, "catA", "filtered group row keeps its layout");
	check_int(strstr(last_search_row4, "catB") == NULL && strstr(last_search_row4, "catC") == NULL, 1,
			  "filtered group list hides non-matching categories");
	check_int(last_search_row5[0] == '\0', 1, "filtered group list clears rows below matches");

	board_fixture_reset();
	{
		int ks[] = {'/', 'c', 'a', 't', 'a', CR};

		set_select_keys(ks, 6);
		check_int(section_list_group_display(), 0, "group inline search opens the first matching category");
	}
	check_contains(out_buf, "[Cat A]", "Enter opens the first matching category");
	check_contains(out_buf, "Zero", "matching category opens its board list");

	board_fixture_reset();
	{
		int ks[] = {'/', 'c', ' ', KEY_ESC};

		set_select_keys(ks, 4);
		check_int(section_list_group_display(), 0, "invalid group prefix clears rows");
	}
	check_int(last_search_row4[0] == '\0', 1, "invalid group prefix shows no categories");

	board_fixture_reset();
	{
		int ks[] = {'/', CR};

		set_select_keys(ks, 2);
		check_int(section_list_group_display(), 0, "empty group search Enter cancels like Esc");
	}
	check_contains(last_search_row4, "catA", "empty group Enter restores the full group list");

	board_fixture_reset();
	{
		int ks[] = {'/', 'c', 'a', 't', CR};

		set_select_keys(ks, 5);
		check_int(section_list_group_display(), 0, "multiple matching groups opens first on Enter");
	}
	check_contains(out_buf, "Zero", "multiple matching groups opens the first category");

	board_fixture_reset();
	{
		int ks[] = {'/', 'c', 'a', 't', 'a', Ctrl('C')};

		set_select_keys(ks, 6);
		check_int(section_list_group_display(), 0, "Ctrl-C cancels group inline search");
	}
	check_contains(drawn_rows[4] + 3, "catA", "Ctrl-C group cancel restores the full group list");

	board_fixture_reset();
	{
		int ks[] = {'/', KEY_NULL};

		set_select_keys(ks, 2);
		check_int(section_list_group_display(), 0, "group search disconnect exits the group list");
	}
	check_int(str_input_ex_calls == 1, 1, "group search disconnect stops input");

	// Idle timeouts must not clear and redraw the list
	board_fixture_reset();
	set_select_keys(k_timeout_esc, 2);
	check_int(section_list_group_display(), 0, "group list exits after an idle timeout");
	check_int(iflush_count, 1, "group list does not redraw on idle timeout");

	board_fixture_reset();
	set_select_keys(k_timeout_esc, 2);
	check_int(section_list_all_display(), 0, "all-boards list exits after an idle timeout");
	check_int(iflush_count, 1, "all-boards list does not redraw on idle timeout");

	// Entering a class shows only that class's readable sections under its title
	board_fixture_reset();
	set_select_keys(k_down_r_left_esc, 4);
	check_int(section_list_group_display(), 0, "group to class to group navigation exits");
	check_contains(out_buf, "[Cat B]", "class screen uses the class title");
	check_contains(out_buf, "sBeta", "class screen lists its readable section");
	check_int(strstr(out_buf, "Zero") == NULL, 1, "class screen hides other classes");
	check_str(top_left, "[栏目列表]", "returning from a class redraws the group list");
	check_int(draw_row, 5, "the group cursor follows the selected row");
	check_int(draw_col, 1, "the group cursor stays within the first columns");

	// A class with only unreadable sections shows the empty notice
	board_fixture_reset();
	section_list_class_display(3, "Cat C");
	check_int(press_count, 1, "empty class waits for a key");
	check_contains(out_buf, "没有可选项", "empty class shows the existing notice");

	// All boards list: live visible count and full master list, sorted by class then section
	board_fixture_reset();
	set_select_keys(k_esc, 1);
	check_int(section_list_all_display(), 0, "all-boards list exits on ESC");
	check_str(top_left, "[版块列表]", "all-boards list uses the existing title");
	check_contains(out_buf, "文章数量", "all-boards list draws the existing header");
	check_contains(out_buf, "添加[\033[1;32ma\033[0;37m,\033[1;32mA\033[0;37m] 搜寻[\033[1;32m/\033[0;37m] 求助[\033[1;32mh\033[0;37m]", "all-boards list draws the board-list hint");
	row_text = drawn_rows[4] + 3;
	check_contains(row_text, "Zero", "all-boards list sorts by class and section order");
	check_contains(row_text, "诚征版主中", "empty master list falls back to the existing placeholder");
	row_text = drawn_rows[5] + 3;
	check_str(row_text, "   123 ＋  Alpha               [Cat A]     Alpha Desc            modA1",
			  "visible article count, class title, description and trimmed master list align");
	row_text = drawn_rows[6] + 3;
	check_contains(row_text, "sBeta", "third board row follows the sort order");
	check_contains(row_text, "[Cat B]", "third board row carries its class title");
	check_contains(row_text, "modB1", "the highest-ranked master is shown");
	check_int(strstr(row_text, "modB2") == NULL, 1, "only the first master is shown to keep the row width");
	check_contains(row_text, "Beta Desc", "third board row carries its description");
	check_int(drawn_rows[4][0], '>', "first all-boards row carries the cursor");
	check_int(draw_row, 4, "all-boards list leaves the cursor on the selected row");
	check_int(draw_col, 1, "all-boards list leaves the cursor within the first columns");
	check_int(strstr(out_buf, "Hidden") == NULL, 1, "unreadable sections are hidden in the all-boards list");
	check_int(strstr(out_buf, "Disabled") == NULL, 1, "disabled sections are hidden in the all-boards list");

	// Favorite boards are marked with @ in the blank before the section name
	board_fixture_reset();
	section_favor_check_sid = 20;
	set_select_keys(k_esc, 1);
	check_int(section_list_all_display(), 0, "favorite-marker board list exits on ESC");
	check_contains(drawn_rows[4] + 3, "＋  Zero", "non-favorite board keeps the blank marker");
	check_contains(drawn_rows[5] + 3, "＋ @Alpha", "favorite board shows @ before the section name");
	check_int(strstr(out_buf, "@sBeta") == NULL, 1, "non-favorite boards have no @ marker");

	// Lowercase a/d adds or removes the selected board from favorites
	board_fixture_reset();
	{
		int ks[] = {'a', KEY_ESC};

		set_select_keys(ks, 2);
		check_int(section_list_all_display(), 0, "board list exits after adding a favorite");
	}
	check_int(section_favor_set_calls, 1, "a calls section_favor_set once");
	check_int(section_favor_set_sid, 30, "a targets the selected section");
	check_int(section_favor_set_state, 1, "a sets the favorite flag");
	check_contains(drawn_rows[4] + 3, "＋ @Zero", "a redraws the board with the favorite marker");

	board_fixture_reset();
	section_favor_check_sid = 30;
	queue_search_data("y");
	{
		int ks[] = {'d', KEY_ESC};

		set_select_keys(ks, 2);
		check_int(section_list_all_display(), 0, "board list exits after removing a favorite");
	}
	check_contains(last_get_data_prompt, "确定删除收藏版块 Zero 吗[y/N]? ", "d asks for delete confirmation");
	check_int(section_favor_set_calls, 1, "d calls section_favor_set once after confirmation");
	check_int(section_favor_set_sid, 30, "d targets the selected section");
	check_int(section_favor_set_state, 0, "d clears the favorite flag");
	check_contains(drawn_rows[4] + 3, "＋  Zero", "d redraws the board without the favorite marker");

	board_fixture_reset();
	section_favor_check_sid = 30;
	queue_search_data("n");
	{
		int ks[] = {'d', KEY_ESC};

		set_select_keys(ks, 2);
		check_int(section_list_all_display(), 0, "board list exits after declining favorite deletion");
	}
	check_int(section_favor_set_calls, 0, "declined delete does not modify favorites");
	check_contains(drawn_rows[4] + 3, "＋ @Zero", "declined delete keeps the favorite marker");

	board_fixture_reset();
	section_favor_set_ret = SECTION_FAVOR_SET_LIMITED;
	{
		int ks[] = {'a', KEY_ESC};

		set_select_keys(ks, 2);
		check_int(section_list_all_display(), 0, "board list exits after hitting the favorite limit");
	}
	check_contains(out_buf, "收藏数量已达上限", "favorite limit notice is shown");

	board_fixture_reset();
	section_favor_check_sid = 30;
	section_favor_set_ret = SECTION_FAVOR_SET_NO_CHANGE;
	{
		int ks[] = {'a', KEY_ESC};

		set_select_keys(ks, 2);
		check_int(section_list_all_display(), 0, "board list exits after a no-change favorite");
	}
	check_int(iflush_count, 1, "no-change favorite does not redraw the board list");

	// Uppercase A searches all boards, asks Y/n, then favorites the first selected board
	board_fixture_reset();
	section_query_ret = 1;
	section_query_sids[0] = 30;
	snprintf(section_query_names[0], sizeof(section_query_names[0]), "Zero");
	fake_section.sid = 30;
	section_find_result = &fake_section;
	queue_search_data("y");
	{
		int ks[] = {'A', 'z', 'e', CR, KEY_ESC};

		set_select_keys(ks, 5);
		check_int(section_list_all_display(), 0, "board list exits after searching a favorite");
	}
	check_int(str_input_ex_calls, 1, "A opens the section search input");
	check_int(section_query_calls, 3, "A searches all boards on every input update");
	check_str(section_query_last_prefix, "ze", "A search uses the typed prefix");
	check_contains(last_get_data_prompt, "Y/n", "A asks for Y/n confirmation before adding");
	check_int(section_favor_set_calls, 1, "confirmed search adds one favorite");
	check_int(section_favor_set_sid, 30, "confirmed search favorites the selected board");
	check_int(section_favor_set_state, 1, "confirmed search sets the favorite flag");
	check_contains(drawn_rows[4] + 3, "＋ @Zero", "confirmed search redraws the favorite marker");

	board_fixture_reset();
	section_query_ret = 1;
	section_query_sids[0] = 30;
	snprintf(section_query_names[0], sizeof(section_query_names[0]), "Zero");
	fake_section.sid = 30;
	section_find_result = &fake_section;
	queue_search_data("n");
	{
		int ks[] = {'A', 'z', CR, KEY_ESC};

		set_select_keys(ks, 4);
		check_int(section_list_all_display(), 0, "board list exits after declining the search favorite");
	}
	check_int(section_query_calls, 2, "A search queries on every input update before declining");
	check_int(section_favor_set_calls, 0, "declined confirmation does not add a favorite");
	check_contains(drawn_rows[4] + 3, "＋  Zero", "declined confirmation leaves the row unmarked");

	// Read level filters the all-boards list live
	board_fixture_reset();
	BBS_priv.level = P_GUEST;
	set_select_keys(k_esc, 1);
	section_list_all_display();
	check_contains(out_buf, "Zero", "guest sees guest-readable boards");
	check_contains(out_buf, "Alpha", "guest sees guest-readable boards in order");
	check_int(strstr(out_buf, "sBeta") == NULL, 1, "guest does not see user-level boards");

	// The favorite list still calls the favorite filter function with each candidate's sid and level
	board_fixture_reset();
	favor_filter_allow_sid = 10;
	set_select_keys(k_esc, 1);
	check_int(section_list_favor_display(), 0, "favorite boards list exits on ESC");
	check_str(top_left, "[版块收藏]", "favorite boards list uses the existing title");
	row_text = drawn_rows[4] + 3;
	check_contains(row_text, "sBeta", "favorite filter selects only the allowed section");
	check_int(drawn_rows[4][0], '>', "favorite row carries the cursor");
	check_int(draw_row, 4, "favorite list leaves the cursor on the selected row");
	check_int(draw_col, 1, "favorite list leaves the cursor within the first columns");
	check_int(strstr(out_buf, "Alpha") == NULL, 1, "favorite list hides non-favorites");
	check_int(favor_filter_calls, 4, "favorite filter is called for every enabled section");
	check_int(favor_filter_seen_count, 4, "favorite filter argument history recorded");
	check_int(favor_filter_seen_priv[3], 10, "favorite filter receives the section sid");
	check_int(favor_filter_seen_level[3], P_USER, "favorite filter receives the section read level");

	// Empty favorite list shows the notice without drawing an empty screen
	board_fixture_reset();
	favor_filter_ret = 0;
	check_int(section_list_favor_display(), 0, "empty favorite list returns");
	check_int(press_count, 1, "empty favorite list waits for a key");
	check_contains(out_buf, "没有可选项", "empty favorite list shows the existing notice");

	// Global list privilege removes the category list too
	board_fixture_reset();
	setpriv(&BBS_priv, 0, S_POST);
	check_int(section_list_group_display(), 0, "group list without S_LIST returns");
	check_int(press_count, 1, "group list without S_LIST shows the empty notice");
	check_contains(out_buf, "没有可选项", "group list without S_LIST shows the existing notice");

	// Enter opens the section list and ESC brings the all-boards screen back
	board_fixture_reset();
	section_find_result = &fake_section;
	fake_section.sid = 1;
	query_page_size = -1;
	set_select_keys(k_cr_left_esc, 3);
	check_int(section_list_all_display(), 0, "opening a board returns to the board list");
	check_contains(out_buf, "砍信", "section list was opened from the native board list");
	check_int(query_page_size, 20, "section list queries the current screen size");
	check_str(top_left, "[版块列表]", "leaving the section list redraws the board list");

	// / opens section search; S/s are KBS sort keys and Ctrl-S is not an entry point
	board_fixture_reset();
	queue_search_data("");
	set_select_keys(k_s_esc, 2);
	section_list_all_display();
	check_int(get_data_queue_pos, 0, "uppercase S does not open the section search prompt");
	check_int(drawn_rows[4][0], '>', "uppercase S leaves the cursor on the current row");

	board_fixture_reset();
	queue_search_data("");
	set_select_keys(k_lower_s_esc, 2);
	section_list_all_display();
	check_int(get_data_queue_pos, 0, "lowercase s does not open the section search prompt");
	check_int(drawn_rows[4][0], '>', "lowercase s leaves the cursor on the current row");
	check_int(drawn_rows[6][0], ' ', "lowercase s does not jump by initial");

	board_fixture_reset();
	set_select_keys(k_slash_esc, 2);
	section_list_all_display();
	check_int(str_input_ex_calls, 1, "slash opens inline board search");
	check_contains(out_buf, "查找版块: ", "inline board search shows its prompt");
	check_str(top_left, "[版块列表]", "search cancel returns to the board list");
	check_contains(drawn_rows[4] + 3, "Zero", "search cancel restores the full board list");

	board_fixture_reset();
	section_find_result = &fake_section;
	fake_section.sid = 1;
	{
		int ks[] = {'/', 's', CR};

		set_select_keys(ks, 3);
		check_int(section_list_all_display(), 0, "inline board search opens the first matching board");
	}
	check_str(last_section_find_name, "sBeta", "Enter opens the first board matching the prefix");
	check_contains(out_buf, "查找版块: ", "board search shows prompt before opening");
	check_contains(out_buf, "砍信", "matched board section list opens");

	board_fixture_reset();
	{
		int ks[] = {'/', 'a', KEY_ESC};

		set_select_keys(ks, 3);
		check_int(section_list_all_display(), 0, "inline board filter redraws matching rows");
	}
	check_contains(last_search_row4, "Alpha", "filtered board row keeps its layout");
	check_int(strstr(last_search_row4, "Zero") == NULL && strstr(last_search_row4, "sBeta") == NULL, 1,
			  "filtered board list hides non-matching rows");
	check_int(last_search_row5[0] == '\0', 1, "filtered board list clears rows below matches");

	board_fixture_reset();
	{
		int ks[] = {'/', 'a', ' ', KEY_ESC};

		set_select_keys(ks, 4);
		check_int(section_list_all_display(), 0, "invalid board prefix clears the list");
	}
	check_int(last_search_row4[0] == '\0', 1, "invalid board prefix shows no rows");

	board_fixture_reset();
	{
		int ks[] = {'/', CR, KEY_ESC};

		set_select_keys(ks, 3);
		check_int(section_list_all_display(), 0, "empty board search Enter cancels like Esc");
	}
	check_int(str_input_ex_calls == 1 && last_section_find_name[0] == '\0', 1,
			  "empty board search Enter opens no board");

	board_fixture_reset();
	snprintf(board_pool.sections[0].sname, sizeof(board_pool.sections[0].sname), "Alpha2");
	section_find_result = &fake_section;
	fake_section.sid = 1;
	{
		int ks[] = {'/', 'a', 'l', 'p', 'h', 'a', CR};

		set_select_keys(ks, 7);
		check_int(section_list_all_display(), 0, "board search with multiple matches opens first");
	}
	check_str(last_section_find_name, "Alpha", "multiple matching boards opens the first row");

	board_fixture_reset();
	{
		int ks[] = {'/', 'a', Ctrl('C')};

		set_select_keys(ks, 3);
		check_int(section_list_all_display(), 0, "Ctrl-C cancels board inline search");
	}
	check_int(last_section_find_name[0] == '\0', 1, "Ctrl-C board cancel opens no section");
	check_str(top_left, "[版块列表]", "Ctrl-C board cancel returns to the board list");

	board_fixture_reset();
	{
		int ks[] = {'/', KEY_TIMEOUT};

		set_select_keys(ks, 2);
		check_int(section_list_all_display(), 0, "board search timeout exits the board list");
	}
	check_int(str_input_ex_calls == 1 && last_section_find_name[0] == '\0', 1,
			  "board search timeout opens no section");

	board_fixture_reset();
	set_select_keys(k_h_esc, 2);
	section_list_all_display();
	check_int(display_file_count, 1, "h shows board-list help");
	check_str(file_last, DATA_ARTICLE_HELP, "h opens the shared help file");
	check_str(top_left, "[版块列表]", "help returns to the board list");
	check_int(drawn_rows[4][0], '>', "help return restores the board list cursor");

	board_fixture_reset();
	set_select_keys(k_upper_h_esc, 2);
	section_list_all_display();
	check_int(show_top10_count, 1, "H opens Top10 from the all-boards list");
	check_str(top_left, "[版块列表]", "Top10 returns to the all-boards list");
	check_int(drawn_rows[4][0], '>', "Top10 return restores the board list cursor");

	board_fixture_reset();
	set_select_keys(k_upper_h_esc, 2);
	check_int(section_list_group_display(), 0, "H opens Top10 from the group list");
	check_int(show_top10_count, 1, "H invokes the Top10 menu on the group list");
	check_str(top_left, "[栏目列表]", "Top10 returns to the group list");

	board_fixture_reset();
	set_select_keys(k_ctrl_s_esc, 2);
	section_list_all_display();
	check_int(get_data_queue_pos, 0, "Ctrl-S no longer opens the section search prompt");
	check_int(drawn_rows[4][0], '>', "Ctrl-S leaves the cursor on the current row");

	// KBS keys e/r exit and open boards
	board_fixture_reset();
	set_select_keys(k_e, 1);
	check_int(section_list_group_display(), 0, "e exits the group list");
	check_int(section_rd_lock_calls, 5, "e exits without an extra redraw");

	board_fixture_reset();
	section_find_result = &fake_section;
	fake_section.sid = 1;
	set_select_keys(k_r_left_esc, 3);
	section_list_all_display();
	check_contains(out_buf, "砍信", "r opens the selected board");

	// Paging keys wrap and jump by the current window size
	board_fixture_reset();
	grid_reset(2);
	check_int(section_board_move_pos(0, 3, KEY_DOWN), 1, "Down moves one row");
	check_int(section_board_move_pos(2, 3, KEY_DOWN), 0, "Down wraps at the tail");
	check_int(section_board_move_pos(0, 3, KEY_UP), 2, "Up wraps at the head");
	check_int(section_board_move_pos(0, 3, KEY_PGDN), 2, "PgDn jumps to the next page");
	check_int(section_board_move_pos(2, 3, KEY_PGDN), 0, "PgDn wraps on the last page");
	check_int(section_board_move_pos(2, 3, KEY_PGUP), 1, "PgUp jumps to the previous page tail");
	check_int(section_board_move_pos(0, 3, KEY_PGUP), 2, "PgUp wraps on the first page");
	check_int(section_board_move_pos(2, 3, KEY_HOME), 0, "Home selects the first row");
	check_int(section_board_move_pos(0, 3, KEY_END), 2, "End selects the last row");
	check_int(section_board_move_pos(0, 3, '$'), 2, "dollar selects the last row");
	check_int(section_board_move_pos(0, 3, ' '), 2, "space pages down like PgDn");
	check_int(section_board_move_pos(0, 3, Ctrl('B')), 2, "Ctrl-B pages up like PgUp");
	check_int(section_board_move_pos(0, 3, Ctrl('F')), 2, "Ctrl-F pages down like PgDn");

	// Snapshot errors are reported instead of drawing stale rows
	board_fixture_reset();
	section_rd_lock_ret = -1;
	set_select_keys(k_esc, 1);
	check_int(section_list_group_display(), -1, "group list reports a read lock failure");
	check_int(section_global_rd_lock_calls, 1, "read lock failure stops at the global lock");
	check_int(section_rd_lock_calls, 0, "read lock failure does not lock a section");
	check_int(section_rd_unlock_calls, 0, "read lock failure does not unlock");

	p_section_list_pool = NULL;
}

// bbsd fills these in with paths_init(); this tester links common.c but never runs it, so it pins
// the aid-location directory that section_aid_locations_save/load() build their file names from
static void path_stubs_set(void)
{
	snprintf(VAR_SECTION_AID_LOC_DIR, FILE_PATH_LEN, "var/section_aid_loc");
}

static void test_native_ex_section_lists(void)
{
	const int k_esc[] = {KEY_ESC};
	time_t ex_tm = 1700000000;
	struct tm tm_ex;
	char expected_date[16];
	const char *row_text;
	int i;

	printf("Testing #14: native excerption announcement lists ...\n");
	localtime_r(&ex_tm, &tm_ex);
	strftime(expected_date, sizeof(expected_date), "%Y.%m.%d", &tm_ex);

	// Excerption announcement uses the same visibility rules as discussion boards.
	board_fixture_reset();
	set_select_keys(k_esc, 1);
	check_int(section_list_ex_group_display(), 0, "ex group list exits on ESC");
	check_str(top_left, "精华公布栏", "ex group list uses the legacy title");
	check_contains(out_buf, "版块数量", "ex group list draws the group header");
	row_text = drawn_rows[4] + 3;
	check_str(row_text, "     2 ＋  catA                            [Cat A]",
			  "ex group list counts readable sections including zero ex article sections");
	row_text = drawn_rows[5] + 3;
	check_str(row_text, "     1 ＋  catB                            [Cat B]",
			  "ex group list keeps section order");
	check_int(strstr(out_buf, "catC") == NULL, 1, "ex group list hides unreadable categories");
	check_int(drawn_rows[4][0], '>', "ex group list carries the cursor");

	board_fixture_reset();
	BBS_priv.level = P_ADMIN_S;
	set_select_keys(k_esc, 1);
	section_list_ex_group_display();
	check_contains(out_buf, "catC", "admin sees privileged section category with ex articles");

	board_fixture_reset();
	section_list_ex_class_display(3, "Cat C");
	check_int(press_count == 1 && strstr(out_buf, "没有可选项") != NULL, 1,
			  "unreadable ex section list shows the empty notice");

	board_fixture_reset();
	BBS_priv.level = P_ADMIN_S;
	{
		int ks[] = {KEY_ESC};

		set_select_keys(ks, 1);
		section_list_ex_class_display(3, "Cat C");
	}
	check_contains(out_buf, "Hidden", "admin can open privileged ex section list");

	// Ex section list uses the ex count/date row format and keeps zero-count sections.
	board_fixture_reset();
	board_pool.sections[1].ex_menu_tm = 0;
	set_select_keys(k_esc, 1);
	section_list_ex_class_display(1, "Cat A");
	check_str(top_left, "精华区 > Cat A", "ex board list uses the announce title");
	check_contains(out_buf, "更新时间", "ex board list uses the update-time header");
	row_text = drawn_rows[4] + 3;
	check_contains(row_text, "4 ＋  Zero", "ex board row shows the ex article count");
	check_contains(row_text, expected_date, "ex board row shows the ex menu date");
	row_text = drawn_rows[5] + 3;
	check_contains(row_text, "0 ＋  Alpha", "ex board row keeps sections with zero ex articles");
	check_int(strstr(out_buf, "Alpha") != NULL, 1, "zero ex article section remains visible");

	board_fixture_reset();
	section_favor_check_sid = 20;
	board_pool.sections[1].ex_menu_tm = 0;
	set_select_keys(k_esc, 1);
	section_list_ex_class_display(1, "Cat A");
	check_contains(drawn_rows[5] + 3, "0 ＋ @Alpha", "ex board favorite row shows @ before the section name");

	// Selecting a section opens its ex directory; a closed directory shows the notice.
	board_fixture_reset();
	section_find_result = &fake_section;
	fake_section.sid = 30;
	fake_section.ex_menu_tm = 0;
	{
		int ks[] = {KEY_DOWN, CR, CR, KEY_ESC, KEY_ESC};

		set_select_keys(ks, 5);
		check_int(section_list_ex_group_display(), 0, "ex group opens class and ex directory");
	}
	check_contains(out_buf, "该版块精华区未开放", "closed ex directory shows the existing notice");
	check_int(press_count == 1, 1, "closed ex directory waits for a key");

	// Inline search uses the native category search behavior.
	board_fixture_reset();
	{
		int ks[] = {'/', 'c', 'a', 't', 'a', CR};

		set_select_keys(ks, 6);
		check_int(section_list_ex_group_display(), 0, "ex group inline search opens a matched category");
	}
	check_contains(out_buf, "Zero", "ex group search opens the ex board list");

	// Section-level S_LIST controls both normal and excerption lists.
	board_fixture_reset();
	setpriv(&BBS_priv, 20, S_NONE);
	set_select_keys(k_esc, 1);
	section_list_group_display();
	check_int(drawn_rows[4][0] == '>' && strstr(drawn_rows[4] + 3, "catA") != NULL, 1,
			  "category list still shows category with remaining readable section");
	check_contains(drawn_rows[4] + 3, " 1 ＋  catA", "category count excludes section without S_LIST");
	board_fixture_reset();
	setpriv(&BBS_priv, 20, S_NONE);
	section_list_class_display(1, "Cat A");
	check_contains(out_buf, "Zero", "board list keeps section with S_LIST");
	check_int(strstr(out_buf, "Alpha") == NULL, 1, "board list hides section without S_LIST");

	board_fixture_reset();
	setpriv(&BBS_priv, 30, S_NONE);
	setpriv(&BBS_priv, 20, S_NONE);
	set_select_keys(k_esc, 1);
	section_list_ex_group_display();
	check_int(strstr(out_buf, "catA") == NULL, 1, "ex group list hides category with all section S_LIST revoked");
	board_fixture_reset();
	setpriv(&BBS_priv, 30, S_NONE);
	section_list_ex_class_display(1, "Cat A");
	check_contains(out_buf, "Alpha", "ex board list keeps readable zero-count section after S_LIST revoke");
	check_int(strstr(out_buf, "Zero") == NULL, 1, "ex board list hides zero ex section without S_LIST");

	// Missing global S_LIST hides both categories and sections.
	board_fixture_reset();
	setpriv(&BBS_priv, 0, S_POST);
	set_select_keys(k_esc, 1);
	check_int(section_list_ex_group_display(), 0, "ex group list requires S_LIST");
	check_int(press_count == 1 && strstr(out_buf, "没有可选项") != NULL, 1,
			  "ex group list without S_LIST shows the empty notice");

	board_fixture_reset();
	setpriv(&BBS_priv, 0, S_POST);
	section_list_ex_class_display(1, "Cat A");
	check_int(press_count == 1 && strstr(out_buf, "没有可选项") != NULL, 1,
			  "ex board list without S_LIST shows the empty notice");

	// Ex group and board lists reuse native navigation/help/top10/resize handlers.
	board_fixture_reset();
	{
		int ks[] = {'H', KEY_ESC};

		set_select_keys(ks, 2);
		check_int(section_list_ex_group_display(), 0, "ex group list supports Top10");
	}
	check_int(show_top10_count == 1, 1, "H opens Top10 from ex group list");

	board_fixture_reset();
	{
		int ks[] = {KEY_PGDN, KEY_ESC};

		list_rows = 1;
		set_select_keys(ks, 2);
		check_int(section_list_ex_group_display(), 0, "ex group list pages through categories");
	}
	check_contains(drawn_rows[4] + 3, "catB", "ex group page shows the next category page");

	board_fixture_reset();
	board_pool.sections[1].ex_article_count = 2;
	{
		int ks[] = {KEY_PGDN, KEY_ESC};

		list_rows = 1;
		set_select_keys(ks, 2);
		section_list_ex_class_display(1, "Cat A");
	}
	check_contains(drawn_rows[4] + 3, "Alpha", "ex board list pages through sections");

	board_fixture_reset();
	{
		int ks[] = {'h', KEY_ESC};

		set_select_keys(ks, 2);
		section_list_ex_class_display(1, "Cat A");
	}
	check_int(display_file_count == 1 && strcmp(file_last, DATA_ARTICLE_HELP) == 0, 1,
			  "ex board list opens help");

	board_fixture_reset();
	{
		int ks[] = {'H', KEY_ESC};

		set_select_keys(ks, 2);
		section_list_ex_class_display(1, "Cat A");
	}
	check_int(show_top10_count == 1, 1, "ex board list opens Top10");

	board_fixture_reset();
	{
		int ks[] = {KEY_RESIZE, KEY_ESC};

		set_select_keys(ks, 2);
		section_list_ex_class_display(1, "Cat A");
	}
	check_int(wait_min_size_count == 1, 1, "ex board list handles resize");

	board_fixture_reset();
	board_pool.sections[1].ex_article_count = 2;
	section_find_result = &fake_section;
	fake_section.sid = 20;
	fake_section.ex_menu_tm = 0;
	{
		int ks[] = {'/', 'a', 'l', CR};

		set_select_keys(ks, 4);
		section_list_ex_class_display(1, "Cat A");
	}
	check_str(last_section_find_name, "Alpha", "ex board inline search opens the matched section");
	check_contains(out_buf, "该版块精华区未开放", "matched ex section opens its directory");

	// Zero ex article counts do not hide readable sections/categories.
	board_fixture_reset();
	for (i = 0; i < 5; i++)
	{
		board_pool.sections[i].ex_article_count = 0;
	}
	set_select_keys(k_esc, 1);
	check_int(section_list_ex_group_display(), 0, "zero-count ex group list still renders");
	check_contains(out_buf, "catA", "ex group list shows readable categories with zero ex articles");
	board_fixture_reset();
	for (i = 0; i < 5; i++)
	{
		board_pool.sections[i].ex_article_count = 0;
	}
	set_select_keys(k_esc, 1);
	section_list_ex_class_display(1, "Cat A");
	check_contains(out_buf, "Zero", "ex board list shows zero-count sections");
}

int main(int argc, char *argv[])
{
	(void)argc;
	(void)argv;

	path_stubs_set();

	if (setlocale(LC_ALL, "en_US.UTF-8") == NULL)
	{
		printf("WARNING: setlocale(LC_ALL, en_US.UTF-8) failed, wide character tests may differ\n");
	}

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
	test_display_commands();
	test_ex_article_navigation();
	test_aid_locations_io();
	test_gbk_middle_dot_alignment();
	test_section_search();
	test_native_board_list();
	test_native_ex_section_lists();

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
