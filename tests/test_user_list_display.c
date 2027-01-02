/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * test_user_list_display
 *   - tester for user_list_display.c with stubbed screen, IO and data lookups
 *
 * Copyright (C) 2004-2005, 2025-2027  Ling YE <leaflet@leafok.com>
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "bbs.h"
#include "common.h"
#include "io.h"
#include "log.h"
#include "screen.h"
#include "str_process.h"
#include "user_friend.h"
#include "user_info_display.h"
#include "user_list.h"
#include "user_list_display.h"
#include "user_priv.h"
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <time.h>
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

// Stubs required by user_list_display.c
int screen_rows = 24;
int screen_cols = 80;
volatile int SYS_server_exit = 0;
time_t BBS_last_access_tm = 0;
char BBS_name[BBS_name_max_len + 1] = "TestBBS";
char DATA_USER_HELP[] = "data/user_help.txt";

int mail_compose_to_user(int32_t uid)
{
	(void)uid;
	return 0;
}

static int clearscr_count = 0;
static int clrline_count = 0;
static int press_count = 0;
static int iflush_count = 0;
static int last_moveto_row = -1;
static int last_moveto_col = -1;
static char out_buf[65536];
static char top_left[128];
static char top_center[128];
static char top_right[128];
static char bottom_last[LINE_BUFFER_LEN];
static char file_last[128];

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

void clearscr(void)
{
	clearscr_count++;
}

void clrtoeol(void)
{
}

void clrline(int line_begin, int line_end)
{
	(void)line_begin;
	(void)line_end;
	clrline_count++;
}

void moveto(int row, int col)
{
	last_moveto_row = row;
	last_moveto_col = col;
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

int outc(char c)
{
	char s[2] = {c, '\0'};

	out_append(s);
	return 0;
}

int iflush(void)
{
	iflush_count++;
	return 0;
}

int press_any_key(void)
{
	press_count++;
	return 0;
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

int display_file(const char *filename, int eof_exit)
{
	(void)eof_exit;
	snprintf(file_last, sizeof(file_last), "%s", filename != NULL ? filename : "");
	return 0;
}

static int key_queue[64];
static int key_len = 0;
static int key_pos = 0;
static int igetch_calls = 0;

int igetch(int timeout)
{
	(void)timeout;
	igetch_calls++;
	if (key_pos < key_len)
	{
		return key_queue[key_pos++];
	}
	return KEY_LEFT;
}

int igetch_t(int sec)
{
	return igetch(sec);
}

static char data_queue[4][64];
static int data_len = 0;
static int data_pos = 0;
static int get_data_calls = 0;
static int str_input_ex_calls = 0;
static char last_prompt[256];

int get_data(int row, int col, char *prompt, char *buffer, int buffer_length, int max_display_len)
{
	size_t len;

	(void)row;
	(void)col;
	(void)max_display_len;
	snprintf(last_prompt, sizeof(last_prompt), "%s", prompt != NULL ? prompt : "");
	get_data_calls++;
	if (data_pos < data_len)
	{
		const char *s = data_queue[data_pos++];

		len = strlen(s);
		if (len + 1 > (size_t)buffer_length)
		{
			len = (size_t)buffer_length - 1;
		}
		memcpy(buffer, s, len);
		buffer[len] = '\0';
		return (int)len;
	}
	return (int)strlen(buffer);
}

int str_input_ex(char *buffer, int buffer_length, enum io_echo_t echo_mode,
				 str_input_handler handler, void *p_ctx)
{
	const char *s;
	int len = 0;
	int ch;

	(void)echo_mode;
	str_input_ex_calls++;
	buffer[0] = '\0';

	if (data_pos < data_len)
	{
		s = data_queue[data_pos++];
		while (*s != '\0' && len + 1 < buffer_length)
		{
			buffer[len++] = *s++;
			buffer[len] = '\0';
			if (handler != NULL && handler(buffer, buffer[len - 1], p_ctx) == 0)
			{
				return len;
			}
		}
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
			return len;
		}
		else if (ch == KEY_ESC)
		{
			buffer[0] = '\0';
			len = 0;
			if (handler == NULL || handler(buffer, KEY_ESC, p_ctx) == 0)
			{
				return 0;
			}
			continue;
		}
		else if (ch == Ctrl('C') && handler != NULL)
		{
			if (handler(buffer, ch, p_ctx) == 0)
			{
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
					return len;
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
					return len;
				}
			}
		}
	}

	return len;
}

static int list_rows = 20;
static int wait_min_result = 0;
static int wait_min_count = 0;

int screen_list_rows(void)
{
	return list_rows;
}

int screen_wait_min_size(void)
{
	wait_min_count++;
	return wait_min_result;
}

static char online_action[32];
static int online_update_count = 0;
static int online_update_ret = 0;
static char online_history[32][24];
static int online_history_len = 0;

int user_online_update(const char *action)
{
	online_update_count++;
	snprintf(online_action, sizeof(online_action), "%s", action != NULL ? action : "(null)");
	if (online_history_len < 32)
	{
		snprintf(online_history[online_history_len], sizeof(online_history[0]), "%s",
				 action != NULL ? action : "(null)");
		online_history_len++;
	}
	return online_update_ret;
}

static int action_seen(const char *action)
{
	for (int i = 0; i < online_history_len; i++)
	{
		if (strcmp(online_history[i], action) == 0)
		{
			return 1;
		}
	}
	return 0;
}

int log_printf(enum log_level_t log_level, const char *app_file, int app_line, const char *format, ...)
{
	(void)log_level;
	(void)app_file;
	(void)app_line;
	(void)format;
	return 0;
}

USER_FRIEND BBS_user_friend;
BBS_user_priv BBS_priv;
static int friend_check_ret = 0;
static int32_t friend_check_uid = -1;
static int friend_check_calls = 0;
static int friend_slots_used_ret = 0;
static int friend_set_count = 0;
static int32_t friend_set_uid = -1;
static int friend_set_state = -1;
static int friend_set_ret = 1;
static int online_lookup_ret = 0;
static USER_ONLINE_INFO online_lookup_info;

int user_friend_check(int32_t uid, const USER_FRIEND *p_friend)
{
	(void)p_friend;
	friend_check_calls++;
	if (uid == friend_check_uid)
	{
		return friend_check_ret;
	}
	return 0;
}

int user_friend_set(int32_t uid, USER_FRIEND *p_friend, int state)
{
	(void)p_friend;
	friend_set_count++;
	friend_set_uid = uid;
	friend_set_state = state;
	return friend_set_ret;
}


int user_friend_slots_used(const USER_FRIEND *p_friend)
{
	(void)p_friend;
	return friend_slots_used_ret;
}

int query_user_online_info_by_uid(int32_t uid, USER_ONLINE_INFO *p_users, int *p_user_cnt, int start_id)
{
	(void)uid;
	(void)start_id;
	if (online_lookup_ret > 0 && p_users != NULL && p_user_cnt != NULL && *p_user_cnt > 0)
	{
		p_users[0] = online_lookup_info;
		*p_user_cnt = 1;
		return 1;
	}
	if (p_user_cnt != NULL)
	{
		*p_user_cnt = 0;
	}
	return online_lookup_ret;
}

// Data lookup stubs
static USER_INFO stub_users[8];
static int stub_user_count = 0;
static USER_ONLINE_INFO stub_online[8];
static int stub_online_count = 0;
static int stub_page_count = 1;
static int query_list_calls = 0;
static int query_online_calls = 0;
static int filter_list_calls = 0;
static int filter_online_calls = 0;
static int filter_list_ret = 0;
static char last_filter_prefix[64] = "";
static int last_query_page = -1;
static int last_query_page_size = -1;
static int query_list_result = 0;

int query_user_list(int page_id, int page_size, USER_INFO *p_users, int *p_user_count, int *p_page_count)
{
	query_list_calls++;
	last_query_page = page_id;
	last_query_page_size = page_size;
	if (query_list_result < 0)
	{
		return query_list_result;
	}
	for (int i = 0; i < stub_user_count; i++)
	{
		p_users[i] = stub_users[i];
	}
	*p_user_count = stub_user_count;
	*p_page_count = stub_page_count;
	return 0;
}

int query_user_online_list(int page_id, int page_size, USER_ONLINE_INFO *p_online_users, int *p_user_count,
						   int *p_page_count)
{
	query_online_calls++;
	last_query_page = page_id;
	last_query_page_size = page_size;
	if (query_list_result < 0)
	{
		return query_list_result;
	}
	for (int i = 0; i < stub_online_count; i++)
	{
		p_online_users[i] = stub_online[i];
	}
	*p_user_count = stub_online_count;
	*p_page_count = stub_page_count;
	return 0;
}

int query_user_list_by_prefix(const char *prefix, int page_id, int page_size,
							 USER_INFO *p_users, int *p_user_count, int *p_page_count)
{
	int match_count = 0;
	int copy_count = 0;
	int start = page_id * page_size;
	size_t prefix_len = prefix != NULL ? strlen(prefix) : 0;

	filter_list_calls++;
	snprintf(last_filter_prefix, sizeof(last_filter_prefix), "%s", prefix != NULL ? prefix : "");
	if (filter_list_ret < 0)
	{
		return filter_list_ret;
	}
	if (query_list_result < 0)
	{
		return query_list_result;
	}
	for (int i = 0; i < stub_user_count; i++)
	{
		if (strncasecmp(stub_users[i].username, prefix, prefix_len) != 0)
		{
			continue;
		}
		if (match_count >= start && copy_count < page_size)
		{
			p_users[copy_count++] = stub_users[i];
		}
		match_count++;
	}
	*p_page_count = (match_count + page_size - 1) / page_size;
	if (match_count > 0 && (page_id < 0 || page_id >= *p_page_count))
	{
		return -3;
	}
	*p_user_count = copy_count;
	return 0;
}

int query_user_online_list_by_prefix(const char *prefix, int page_id, int page_size,
									 USER_ONLINE_INFO *p_online_users, int *p_user_count, int *p_page_count)
{
	int match_count = 0;
	int copy_count = 0;
	int start = page_id * page_size;
	size_t prefix_len = prefix != NULL ? strlen(prefix) : 0;

	filter_online_calls++;
	snprintf(last_filter_prefix, sizeof(last_filter_prefix), "%s", prefix != NULL ? prefix : "");
	if (query_list_result < 0)
	{
		return query_list_result;
	}
	for (int i = 0; i < stub_online_count; i++)
	{
		if (strncasecmp(stub_online[i].user_info.username, prefix, prefix_len) != 0)
		{
			continue;
		}
		if (match_count >= start && copy_count < page_size)
		{
			p_online_users[copy_count++] = stub_online[i];
		}
		match_count++;
	}
	*p_page_count = (match_count + page_size - 1) / page_size;
	if (match_count > 0 && (page_id < 0 || page_id >= *p_page_count))
	{
		return -3;
	}
	*p_user_count = copy_count;
	return 0;
}

static int display_user_calls = 0;
static int32_t display_user_uid = -1;
static int display_user_ret = 0;

int user_info_display(USER_INFO *p_user_info)
{
	display_user_calls++;
	display_user_uid = p_user_info != NULL ? p_user_info->uid : -1;
	return display_user_ret;
}

static int search_query_calls = 0;
static char search_last_prefix[64];
static int search_query_ret = 1;
static int32_t search_uids[4];
static char search_names[4][BBS_username_max_len + 1];
int query_user_info_by_username(const char *username_prefix, int max_user_cnt, int32_t uid_list[],
								char username_list[][BBS_username_max_len + 1])
{
	(void)max_user_cnt;
	search_query_calls++;
	snprintf(search_last_prefix, sizeof(search_last_prefix), "%s", username_prefix != NULL ? username_prefix : "");
	if (search_query_ret < 0)
	{
		return search_query_ret;
	}
	for (int i = 0; i < search_query_ret && i < max_user_cnt; i++)
	{
		uid_list[i] = (i < 4 && search_uids[i] > 0) ? search_uids[i] : i + 1;
		if (i < 4 && search_names[i][0] != '\0')
		{
			size_t l = strnlen(search_names[i], BBS_username_max_len);

			memcpy(username_list[i], search_names[i], l);
			username_list[i][l] = '\0';
		}
		else
		{
			username_list[i][0] = 'u';
			username_list[i][1] = (char)('0' + ((i % 100) / 10));
			username_list[i][2] = (char)('0' + (i % 10));
			username_list[i][3] = '\0';
		}
	}
	return search_query_ret;
}

static int uid_query_calls = 0;
static int uid_query_ret = 1;
static USER_INFO uid_query_user;

int query_user_info_by_uid(int32_t uid, USER_INFO *p_user, char *p_intro_buf, size_t intro_buf_len)
{
	(void)intro_buf_len;
	uid_query_calls++;
	if (uid_query_ret <= 0)
	{
		return uid_query_ret;
	}
	*p_user = uid_query_user;
	p_user->uid = uid;
	if (p_intro_buf != NULL)
	{
		p_intro_buf[0] = '\0';
	}
	return 1;
}

// user_list_display.c is taken in as source so its static helpers can be driven directly
#include <user_list_display.c>

static int user_list_draw_screen(int online_user)
{
	return user_list_view_draw_screen(online_user ? "[线上使用者]" : "[已注册用户]",
									  online_user ? USER_LIST_LAYOUT_ONLINE : USER_LIST_LAYOUT_REGISTERED,
									  USER_LIST_VIEW_FLAG_SEARCH | USER_LIST_VIEW_FLAG_REFRESH);
}

static enum select_cmd_t user_list_select(int total_page, int item_count, int *p_page_id, int *p_selected_index)
{
	return user_list_view_select(USER_LIST_VIEW_FLAG_SEARCH | USER_LIST_VIEW_FLAG_REFRESH,
								 total_page, item_count, p_page_id, p_selected_index);
}

static void set_keys(const int *keys, int count)
{
	memcpy(key_queue, keys, (size_t)count * sizeof(int));
	key_len = count;
	key_pos = 0;
}

static void queue_data(const char *text)
{
	snprintf(data_queue[data_len], sizeof(data_queue[0]), "%s", text);
	data_len++;
}

static void fill_user(USER_INFO *u, int id, const char *username, const char *nickname, time_t login_dt)
{
	memset(u, 0, sizeof(*u));
	u->id = id;
	u->uid = id;
	snprintf(u->username, sizeof(u->username), "%s", username);
	snprintf(u->nickname, sizeof(u->nickname), "%s", nickname);
	u->last_login_dt = login_dt;
}

static void reset_case(void)
{
	out_buf[0] = '\0';
	clearscr_count = 0;
	clrline_count = 0;
	press_count = 0;
	iflush_count = 0;
	last_moveto_row = -1;
	last_moveto_col = -1;
	top_left[0] = '\0';
	top_center[0] = '\0';
	top_right[0] = '\0';
	bottom_last[0] = '\0';
	file_last[0] = '\0';
	key_len = 0;
	key_pos = 0;
	igetch_calls = 0;
	data_len = 0;
	data_pos = 0;
	get_data_calls = 0;
	str_input_ex_calls = 0;
	last_prompt[0] = '\0';
	list_rows = 20;
	wait_min_result = 0;
	wait_min_count = 0;
	online_action[0] = '\0';
	online_update_count = 0;
	online_update_ret = 0;
	online_history_len = 0;
	stub_user_count = 0;
	stub_online_count = 0;
	stub_page_count = 1;
	query_list_calls = 0;
	query_online_calls = 0;
	filter_list_calls = 0;
	filter_online_calls = 0;
	filter_list_ret = 0;
	last_filter_prefix[0] = '\0';
	friend_check_calls = 0;
	last_query_page = -1;
	last_query_page_size = -1;
	query_list_result = 0;
	memset(&BBS_priv, 0, sizeof(BBS_priv));
	BBS_priv.uid = 7;
	friend_check_ret = 0;
	friend_check_uid = -1;
	friend_slots_used_ret = 0;
	friend_set_count = 0;
	friend_set_uid = -1;
	friend_set_state = -1;
	friend_set_ret = 1;
	online_lookup_ret = 0;
	memset(&online_lookup_info, 0, sizeof(online_lookup_info));
	display_user_calls = 0;
	display_user_uid = -1;
	display_user_ret = 0;
	search_query_calls = 0;
	search_last_prefix[0] = '\0';
	search_query_ret = 1;
	memset(search_uids, 0, sizeof(search_uids));
	memset(search_names, 0, sizeof(search_names));
	uid_query_calls = 0;
	uid_query_ret = 1;
	memset(&uid_query_user, 0, sizeof(uid_query_user));
	SYS_server_exit = 0;
	BBS_last_access_tm = time(NULL);
}

int main(int argc, char *argv[])
{
	const int k_left[] = {KEY_LEFT};
	const int k_esc[] = {KEY_ESC};
	const int k_cr[] = {CR};
	const int k_s[] = {'s'};
	const int k_slash[] = {'/'};
	const int k_e[] = {'e'};
	const int k_r[] = {'r'};
	const int k_m[] = {'m'};
	const int k_h[] = {'h'};
	const int k_resize[] = {KEY_RESIZE};
	const int k_f5[] = {KEY_F5};
	const int k_down_then_left[] = {KEY_DOWN, KEY_LEFT};
	const int k_end_left[] = {KEY_END, KEY_LEFT};
	const int k_pgdn_left[] = {KEY_PGDN, KEY_LEFT};
	const int k_ctrl_b_left[] = {Ctrl('B'), KEY_LEFT};
	const int k_ctrl_f_left[] = {Ctrl('F'), KEY_LEFT};
	const int k_space_left[] = {' ', KEY_LEFT};
	const int k_j_left[] = {'j', KEY_LEFT};
	const int k_k_left[] = {'k', KEY_LEFT};
	const int k_up_left[] = {KEY_UP, KEY_LEFT};
	const int k_timeout_left[] = {KEY_TIMEOUT, KEY_LEFT};
	const int k_timeout[] = {KEY_TIMEOUT};
	const int k_null[] = {KEY_NULL};
	USER_INFO users[3];
	USER_INFO u1, u2;
	time_t now;

	(void)argc;
	(void)argv;

	now = time(NULL);

	printf("Testing #1: draw helpers ...\n");
	reset_case();
	list_rows = 20;
	screen_rows = 24;
	CHECK(user_list_draw_screen(0) == 0, "draw screen for users succeeds");
	CHECK(strcmp(top_left, "[已注册用户]") == 0 && strcmp(top_center, "TestBBS") == 0, "user list header");
	CHECK(strstr(out_buf, "编  号") != NULL && strstr(out_buf, "上次登陆距今") != NULL,
		  "user list column header");
	CHECK(strstr(out_buf, "最后活动") != NULL, "user list heading includes the last activity column");
	CHECK(strstr(out_buf, "离开[") != NULL && strstr(out_buf, "寄信[") != NULL &&
			  strstr(out_buf, "看说明档[") != NULL && strstr(out_buf, "求救") != NULL,
		  "user list hint row uses KBS-style labels");
	CHECK(strstr(out_buf, "查找[") != NULL, "searchable user list shows the search hint");
	reset_case();
	CHECK(user_list_draw_screen(1) == 0 && strcmp(top_left, "[线上使用者]") == 0 &&
			  strstr(out_buf, "在线时长") != NULL,
		  "online list header");

	reset_case();
	now = time(NULL);
	fill_user(&users[0], 0, "alice", "Alice", now - 5);
	fill_user(&users[1], 1, "bob", "Bob", now - 90);
	fill_user(&users[2], 2, "old", "Old", now - 3 * 366 * 24 * 3600);
	CHECK(user_list_draw_items(users, 3) == 0, "user row drawing succeeds");
	CHECK(strstr(out_buf, "alice") != NULL && strstr(out_buf, "Alice") != NULL && strstr(out_buf, "alice") != NULL,
		  "username and nickname are printed");
	CHECK(strstr(out_buf, "年") != NULL, "old login uses the year/day form");
	CHECK(clrline_count == 1, "item area is cleared once");

	reset_case();
	now = time(NULL);
	fill_user(&users[0], 0, "alice", "Alice", now - 5);
	friend_check_uid = 0;
	friend_check_ret = 1;
	online_lookup_ret = 1;
	snprintf(online_lookup_info.current_action, sizeof(online_lookup_info.current_action), "raw_action");
	memset(&online_lookup_info.current_action_title, 0, sizeof(online_lookup_info.current_action_title));
	CHECK(user_list_view_draw_registered_items(users, 1, 0, 1, 1) == 0, "registered row with friend marker draws");
	CHECK(strstr(out_buf, "@alice") != NULL, "friend marker occupies the pre-username space");
	CHECK(strstr(out_buf, "raw_action") != NULL, "online friend shows the last activity");

	reset_case();
	fill_user(&users[0], 0, "alice", "Alice", now - 5);
	friend_check_uid = 0;
	friend_check_ret = 1;
	CHECK(user_list_view_draw_registered_items(users, 1, 0, 1, 0) == 0, "rows without friend marker draw");
	CHECK(strstr(out_buf, "@alice") == NULL, "show_friend_mark=0 hides the friend marker");

	{
		USER_ONLINE_INFO on[3];

		now = time(NULL);
		memset(on, 0, sizeof(on));
		fill_user(&on[0].user_info, 0, "alice", "Alice", now);
		on[0].login_tm = now - 30;
		on[0].last_tm = now - 10;
		on[0].current_action_title = "Board";
		fill_user(&on[1].user_info, 1, "bob", "Bob", now);
		on[1].login_tm = now - 3700;
		on[1].last_tm = now - 90;
		on[1].current_action_title = NULL;
		snprintf(on[1].current_action, sizeof(on[1].current_action), "raw_action");
		fill_user(&on[2].user_info, 2, "old", "Old", now);
		on[2].login_tm = now - 2 * 86400;
		on[2].last_tm = now - 5;
		on[2].current_action_title = "Idle";

		reset_case();
		friend_check_uid = 0;
		friend_check_ret = 1;
		CHECK(user_online_list_draw_items(on, 3) == 0, "online row drawing succeeds");
		CHECK(strstr(out_buf, "@alice") != NULL, "online row marks a friend with @");
		CHECK(strstr(out_buf, "Board") != NULL && strstr(out_buf, "raw_action") != NULL,
			  "action title falls back to the raw action");
		CHECK(strstr(out_buf, "0'") != NULL && strstr(out_buf, "1:01") != NULL &&
				  strstr(out_buf, "2d") != NULL,
			  "online durations use sec/min/hour/day forms");
	}

	printf("Testing #2: user_list_select commands ...\n");
	reset_case();
	{
		int page = 0;
		int sel = 0;

		set_keys(k_left, 1);
		CHECK(user_list_select(1, 5, &page, &sel) == EXIT_LIST, "Left exits the list");
		CHECK(last_moveto_row == 4 && strstr(out_buf, ">") != NULL, "current row gets the cursor marker");
	}
	reset_case();
	{
		int page = 0;
		int sel = 2;

		set_keys(k_esc, 1);
		CHECK(user_list_select(1, 5, &page, &sel) == EXIT_LIST, "ESC exits the list");
	}
	reset_case();
	{
		int page = 0;
		int sel = 0;

		set_keys(k_null, 1);
		CHECK(user_list_select(1, 5, &page, &sel) == EXIT_LIST, "KEY_NULL exits the list");
	}
	reset_case();
	{
		int page = 0;
		int sel = 0;

		BBS_last_access_tm = time(NULL) - BBS_max_user_idle_time - 1;
		set_keys(k_timeout, 1);
		CHECK(user_list_select(1, 5, &page, &sel) == EXIT_LIST, "idle timeout exits the list");
	}
	reset_case();
	{
		int page = 0;
		int sel = 0;

		BBS_last_access_tm = time(NULL);
		set_keys(k_timeout_left, 2);
		CHECK(user_list_select(1, 5, &page, &sel) == EXIT_LIST, "fresh timeout continues and reads the next key");
		CHECK(igetch_calls == 2, "timeout consumed one key before Left");
	}
	reset_case();
	{
		int page = 0;
		int sel = 0;

		set_keys(k_cr, 1);
		CHECK(user_list_select(1, 5, &page, &sel) == VIEW_USER, "Enter opens the selected user");
	}
	reset_case();
	{
		int page = 0;
		int sel = 0;

		set_keys(k_cr, 1);
		CHECK(user_list_select(1, 0, &page, &sel) == EXIT_LIST, "Enter on an empty page does nothing until Left");
	}
	{
		int page = 0;
		int sel = 0;

		reset_case();
		set_keys(k_s, 1);
		CHECK(user_list_select(1, 5, &page, &sel) == SEARCH_USER, "s starts a search");
		reset_case();
		set_keys(k_slash, 1);
		CHECK(user_list_select(1, 5, &page, &sel) == SEARCH_USER, "/ starts a search like KBS");
		reset_case();
		set_keys(k_e, 1);
		CHECK(user_list_select(1, 5, &page, &sel) == EXIT_LIST, "e exits like KBS");
		reset_case();
		set_keys(k_r, 1);
		CHECK(user_list_select(1, 5, &page, &sel) == VIEW_USER, "r views the user like KBS");
		reset_case();
		set_keys(k_m, 1);
		CHECK(user_list_select(1, 5, &page, &sel) == COMPOSE_MAIL, "m writes a mail like KBS");
		reset_case();
		{
			const int k_a[] = {'a'};
			const int k_o[] = {'o'};
			const int k_d[] = {'d'};

			set_keys(k_a, 1);
			CHECK(user_list_select(1, 5, &page, &sel) == ADD_FRIEND, "a starts adding a friend");
			reset_case();
			set_keys(k_o, 1);
			CHECK(user_list_select(1, 5, &page, &sel) == ADD_FRIEND, "o starts adding a friend like KBS");
			reset_case();
			set_keys(k_d, 1);
			CHECK(user_list_select(1, 5, &page, &sel) == DEL_FRIEND, "d starts deleting a friend");
		}
		reset_case();
		set_keys(k_f5, 1);
		CHECK(user_list_select(1, 5, &page, &sel) == REFRESH_LIST, "F5 refreshes");
		reset_case();
		set_keys(k_h, 1);
		CHECK(user_list_select(1, 5, &page, &sel) == SHOW_HELP, "h shows help");
		reset_case();
		set_keys(k_resize, 1);
		CHECK(user_list_select(1, 5, &page, &sel) == REDRAW_SCREEN, "resize redraws");
	}

	reset_case();
	{
		int page = 0;
		int sel = 0;

		set_keys(k_down_then_left, 2);
		CHECK(user_list_select(2, 3, &page, &sel) == EXIT_LIST && sel == 1, "Down moves the selection");
	}
	reset_case();
	{
		int page = 0;
		int sel = 0;

		set_keys(k_up_left, 2);
		CHECK(user_list_select(2, 3, &page, &sel) == CHANGE_PAGE && page == 1 && sel == 2,
			  "Up at the head rotates to the tail");
	}
	reset_case();
	{
		int page = 0;
		int sel = 0;

		set_keys(k_k_left, 2);
		CHECK(user_list_select(1, 3, &page, &sel) == EXIT_LIST && page == 0 && sel == 2,
			  "k at the head rotates within the last page on a single-page list");
	}
	reset_case();
	{
		int page = 1;
		int sel = 0;

		set_keys(k_k_left, 2);
		CHECK(user_list_select(2, 3, &page, &sel) == CHANGE_PAGE && page == 0 && sel == 19,
			  "k at page head moves to the previous page tail");
	}
	reset_case();
	{
		int page = 0;
		int sel = 2;

		set_keys(k_j_left, 2);
		CHECK(user_list_select(2, 3, &page, &sel) == CHANGE_PAGE && page == 1 && sel == 0,
			  "j at page tail moves to the next page head");
	}
	reset_case();
	{
		int page = 1;
		int sel = 2;

		set_keys(k_down_then_left, 2);
		CHECK(user_list_select(2, 3, &page, &sel) == CHANGE_PAGE && page == 0 && sel == 0,
			  "Down at the tail rotates to the head");
	}
	reset_case();
	{
		int page = 0;
		int sel = 0;

		set_keys(k_end_left, 2);
		CHECK(user_list_select(2, 3, &page, &sel) == CHANGE_PAGE && page == 1 && sel == 2,
			  "End jumps to the last page tail");
	}
	reset_case();
	{
		int page = 0;
		int sel = 0;

		set_keys(k_pgdn_left, 2);
		CHECK(user_list_select(2, 3, &page, &sel) == CHANGE_PAGE && page == 1 && sel == 0,
			  "PgDn pages to the head of the next page");
	}
	reset_case();
	{
		int page = 0;
		int sel = 0;

		set_keys(k_space_left, 2);
		CHECK(user_list_select(2, 3, &page, &sel) == CHANGE_PAGE && page == 1 && sel == 0,
			  "Space pages to the next page head like Cterm mouse");
	}
	reset_case();
	{
		int page = 0;
		int sel = 0;

		set_keys(k_ctrl_f_left, 2);
		CHECK(user_list_select(2, 3, &page, &sel) == CHANGE_PAGE && page == 1 && sel == 0,
			  "Ctrl-F pages to the next page head");
	}
	reset_case();
	{
		int page = 1;
		int sel = 0;

		set_keys(k_ctrl_b_left, 2);
		CHECK(user_list_select(2, 3, &page, &sel) == CHANGE_PAGE && page == 0 && sel == 19,
			  "Ctrl-B pages to the previous page tail like Cterm mouse");
	}
	reset_case();
	{
		int page = 1;
		int sel = 0;

		set_keys(k_left, 1);
		CHECK(user_list_select(2, 3, &page, &sel) == EXIT_LIST && sel == 0, "Left keeps selection");
	}
	reset_case();
	{
		int page = 0;
		int sel = 0;

		SYS_server_exit = 1;
		CHECK(user_list_select(1, 5, &page, &sel) == EXIT_LIST, "shutdown exits the list");
	}

	printf("Testing #3: user_list_display loops ...\n");
	reset_case();
	query_list_result = -1;
	CHECK(user_list_display(0) == -2, "query failure returns -2");
	CHECK(query_list_calls == 1 && clearscr_count == 1, "draw screen happens before the failing query");
	reset_case();
	stub_user_count = 0;
	stub_page_count = 0;
	set_keys(k_left, 1);
	CHECK(user_list_display(0) == 0, "empty list exits cleanly");
	CHECK(strstr(bottom_last, "第\033[36m1\033[33m/\033[36m1\033[33m页") != NULL, "empty list shows page 1/1");
	CHECK(action_seen("USER_LIST"), "user list updates online action");
	CHECK(last_query_page == 0 && last_query_page_size == 20, "query gets page and window size");

	reset_case();
	fill_user(&stub_users[0], 0, "alice", "Alice", now);
	fill_user(&stub_users[1], 1, "bob", "Bob", now);
	stub_user_count = 2;
	stub_page_count = 1;
	queue_data("");
	{
		int ks[] = {KEY_DOWN, CR, 's', KEY_ESC, 'h', KEY_RESIZE, KEY_F5, KEY_LEFT};

		set_keys(ks, 8);
		CHECK(user_list_display(0) == 0, "user list handles view/search/help/resize/refresh and exits");
	}
	CHECK(display_user_calls == 1 && display_user_uid == 1, "Enter opens the selected user detail");
	CHECK(query_list_calls >= 2 && strcmp(file_last, DATA_USER_HELP) == 0, "refresh re-queries and help opens");
	CHECK(wait_min_count == 1, "resize waits for the minimum screen size");
	CHECK(action_seen("USER_LIST"), "repeat drawing keeps the user list action");

	reset_case();
	fill_user(&stub_users[0], 0, "alice", "Alice", now);
	stub_user_count = 1;
	stub_page_count = 1;
	queue_data("y");
	{
		int ks[] = {'a', KEY_LEFT};

		set_keys(ks, 2);
		CHECK(user_list_display(0) == 0, "confirmed add friend returns to the list");
	}
	CHECK(friend_set_count == 1 && friend_set_uid == 0 && friend_set_state == 1,
		  "confirmed a adds the selected user as friend");
	CHECK(get_data_calls == 1, "add friend asks for confirmation");
	CHECK(strstr(last_prompt, "alice") != NULL, "add confirmation names the target user");

	reset_case();
	fill_user(&stub_users[0], 0, "alice", "Alice", now);
	stub_user_count = 1;
	stub_page_count = 1;
	friend_check_uid = 0;
	friend_check_ret = 1;
	queue_data("Y");
	{
		int ks[] = {'d', KEY_LEFT};

		set_keys(ks, 2);
		CHECK(user_list_display(0) == 0, "confirmed delete friend returns to the list");
	}
	CHECK(friend_set_count == 1 && friend_set_uid == 0 && friend_set_state == 0,
		  "confirmed d removes the selected friend");
	CHECK(strstr(last_prompt, "alice") != NULL, "delete confirmation names the target user");

	reset_case();
	fill_user(&stub_users[0], 0, "alice", "Alice", now);
	stub_user_count = 1;
	stub_page_count = 1;
	friend_check_uid = 0;
	friend_check_ret = 1;
	queue_data("n");
	{
		int ks[] = {'d', KEY_LEFT};

		set_keys(ks, 2);
		CHECK(user_list_display(0) == 0, "cancelled delete friend returns to the list");
	}
	CHECK(friend_set_count == 0 && get_data_calls == 1, "cancelled confirmation leaves friendship unchanged");

	reset_case();
	fill_user(&stub_users[0], 0, "alice", "Alice", now);
	stub_user_count = 1;
	stub_page_count = 1;
	friend_check_uid = 0;
	friend_check_ret = 1;
	{
		int ks[] = {'a', KEY_LEFT};

		set_keys(ks, 2);
		CHECK(user_list_display(0) == 0, "already-friend add returns to the list");
	}
	CHECK(friend_set_count == 0 && get_data_calls == 0 && press_count == 1,
		  "adding an existing friend is refused before confirmation");
	CHECK(strstr(out_buf, "已经是您的好友") != NULL, "already-friend add shows a refusal notice");

	reset_case();
	fill_user(&stub_users[0], 0, "alice", "Alice", now);
	stub_user_count = 1;
	stub_page_count = 1;
	friend_slots_used_ret = MAX_FRIEND_UID_BASE_CNT;
	{
		int ks[] = {'a', KEY_LEFT};

		set_keys(ks, 2);
		CHECK(user_list_display(0) == 0, "full friend list add returns to the list");
	}
	CHECK(friend_set_count == 0 && get_data_calls == 0 && press_count == 1,
		  "full friend list refuses add before confirmation");
	CHECK(strstr(out_buf, "好友数量已达上限") != NULL, "full friend list shows a limit notice");

	reset_case();
	fill_user(&stub_users[0], 0, "alice", "Alice", now);
	stub_user_count = 1;
	stub_page_count = 1;
	friend_set_ret = USER_FRIEND_SET_LIMITED;
	queue_data("y");
	{
		int ks[] = {'a', KEY_LEFT};

		set_keys(ks, 2);
		CHECK(user_list_display(0) == 0, "limited friend add returns to the list");
	}
	CHECK(friend_set_count == 1 && get_data_calls == 1 && press_count == 1,
		  "a limited set after confirmation shows a refusal notice");
	CHECK(strstr(out_buf, "好友数量已达上限") != NULL, "limited set shows the limit notice");

	reset_case();
	fill_user(&stub_users[0], 0, "alice", "Alice", now);
	stub_user_count = 1;
	stub_page_count = 1;
	{
		int ks[] = {'d', KEY_LEFT};

		set_keys(ks, 2);
		CHECK(user_list_display(0) == 0, "non-friend delete returns to the list");
	}
	CHECK(friend_set_count == 0 && get_data_calls == 0 && press_count == 1,
		  "deleting a non-friend is refused before confirmation");
	CHECK(strstr(out_buf, "不是您的好友") != NULL, "non-friend delete shows a refusal notice");

	reset_case();
	fill_user(&stub_users[0], 7, "myself", "Myself", now);
	stub_user_count = 1;
	stub_page_count = 1;
	queue_data("y");
	{
		int ks[] = {'a', KEY_LEFT};

		set_keys(ks, 2);
		CHECK(user_list_display(0) == 0, "self add exits cleanly");
	}
	CHECK(friend_set_count == 0 && get_data_calls == 0 && press_count == 1,
		  "self add skips confirmation and changes nothing");
	CHECK(strstr(out_buf, "不能添加自己为好友") != NULL, "self add shows a notice");

	reset_case();
	fill_user(&u1, 0, "alice", "Alice", now);
	fill_user(&u2, 1, "bob", "Bob", now);
	memset(&stub_online[0], 0, sizeof(stub_online[0]));
	stub_online[0].user_info = u1;
	snprintf(stub_online[0].current_action, sizeof(stub_online[0].current_action), "IDLE");
	stub_online[1].user_info = u2;
	snprintf(stub_online[1].current_action, sizeof(stub_online[1].current_action), "IDLE");
	stub_online_count = 2;
	stub_page_count = 1;
	set_keys(k_left, 1);
	CHECK(user_list_display(1) == 0, "online list displays and exits");
	CHECK(query_online_calls == 1 && query_list_calls == 0, "online list uses the online query");
	CHECK(action_seen("USER_ONLINE"), "online list updates online action");

	reset_case();
	query_list_result = -1;
	CHECK(user_list_display(1) == -2, "online query failure returns -2");

	reset_case();
	fill_user(&stub_users[0], 0, "alice", "Alice", now);
	stub_user_count = 1;
	stub_page_count = 1;
	wait_min_result = -1;
	set_keys(k_resize, 1);
	CHECK(user_list_display(0) == 0, "resize wait failure exits the list");

	printf("Testing #3b: user list inline search ...\n");
	reset_case();
	fill_user(&stub_users[0], 7, "alice", "Alice", now);
	fill_user(&stub_users[1], 1, "bob", "Bob", now);
	fill_user(&stub_users[2], 8, "alicia", "Alicia", now);
	stub_user_count = 3;
	stub_page_count = 1;
	queue_data("alice");
	{
		int ks[] = {'s', CR, KEY_LEFT};

		set_keys(ks, 3);
		CHECK(user_list_display(0) == 0, "inline search selects a match and returns to the list");
	}
	CHECK(strstr(out_buf, "查找谁: ") != NULL, "inline search shows its prompt on line 2");
	CHECK(filter_list_calls == 6 && strcmp(last_filter_prefix, "alice") == 0, "every prefix update filters the user list");
	CHECK(display_user_calls == 1 && display_user_uid == 7, "Enter opens the unique matched user");
	CHECK(query_list_calls >= 2, "cancelling or leaving search restores the full list");
	CHECK(friend_check_calls == 16, "filtered rows redraw only the matching users");

	reset_case();
	fill_user(&stub_users[0], 7, "alice", "Alice", now);
	fill_user(&stub_users[1], 8, "alicia", "Alicia", now);
	stub_user_count = 2;
	stub_page_count = 1;
	queue_data("ali");
	{
		int ks[] = {'s', CR, KEY_LEFT};

		set_keys(ks, 3);
		CHECK(user_list_display(0) == 0, "inline search with multiple matches returns to the list after Enter");
	}
	CHECK(filter_list_calls == 4 && strcmp(last_filter_prefix, "ali") == 0, "multiple-match Enter uses the current prefix");
	CHECK(display_user_calls == 1 && display_user_uid == 7, "multiple-match Enter opens the first match");
	CHECK(query_list_calls >= 2, "returning from the first match restores the list query");

	reset_case();
	fill_user(&stub_users[0], 7, "alice", "Alice", now);
	stub_user_count = 1;
	stub_page_count = 1;
	{
		int ks[] = {'s', CR, KEY_LEFT};

		set_keys(ks, 3);
		CHECK(user_list_display(0) == 0, "empty inline search Enter cancels like Esc");
	}
	CHECK(filter_list_calls == 0 && display_user_calls == 0 && press_count == 0,
		  "empty Enter neither filters nor opens a user");

	reset_case();
	fill_user(&stub_users[0], 7, "alice", "Alice", now);
	fill_user(&stub_users[1], 1, "bob", "Bob", now);
	stub_user_count = 2;
	stub_page_count = 1;
	queue_data("a ");
	{
		int ks[] = {'s', KEY_ESC, KEY_LEFT};

		set_keys(ks, 3);
		CHECK(user_list_display(0) == 0, "invalid inline prefix cancels cleanly");
	}
	CHECK(filter_list_calls == 1 && strcmp(last_filter_prefix, "a") == 0,
		  "invalid prefix does not trigger another filter query");
	CHECK(friend_check_calls == 5 && display_user_calls == 0,
		  "invalid prefix clears the list instead of showing all users");

	reset_case();
	fill_user(&stub_users[0], 7, "alice", "Alice", now);
	stub_user_count = 1;
	stub_page_count = 1;
	filter_list_ret = -1;
	{
		int ks[] = {'s', 'a'};

		set_keys(ks, 2);
		CHECK(user_list_display(0) == -2, "inline filter query failure returns -2");
	}
	CHECK(filter_list_calls == 1 && display_user_calls == 0,
		  "inline filter query failure stops searching");

	reset_case();
	fill_user(&stub_users[0], 7, "alice", "Alice", now);
	fill_user(&stub_users[1], 1, "bob", "Bob", now);
	stub_user_count = 2;
	stub_page_count = 1;
	queue_data("ali");
	{
		int ks[] = {'s', KEY_ESC, KEY_LEFT};

		set_keys(ks, 3);
		CHECK(user_list_display(0) == 0, "Esc cancels inline search");
	}
	CHECK(filter_list_calls == 3 && strcmp(last_filter_prefix, "ali") == 0, "prefix chars filter live");
	CHECK(display_user_calls == 0, "Esc does not open a user");

	reset_case();
	memset(&stub_online[0], 0, sizeof(stub_online[0]));
	memset(&stub_online[1], 0, sizeof(stub_online[1]));
	fill_user(&stub_online[0].user_info, 7, "alice", "Alice", now);
	fill_user(&stub_online[1].user_info, 1, "bob", "Bob", now);
	snprintf(stub_online[0].current_action, sizeof(stub_online[0].current_action), "IDLE");
	snprintf(stub_online[1].current_action, sizeof(stub_online[1].current_action), "IDLE");
	stub_online_count = 2;
	stub_page_count = 1;
	queue_data("bob");
	{
		int ks[] = {'s', Ctrl('C'), KEY_LEFT};

		set_keys(ks, 3);
		CHECK(user_list_display(1) == 0, "Ctrl-C cancels online list inline search");
	}
	CHECK(filter_online_calls == 3 && strcmp(last_filter_prefix, "bob") == 0,
		  "online list filters by username prefix too");

	printf("Testing #4: user_list_search ...\n");
	reset_case();
	queue_data("");
	CHECK(user_list_search() == 0 && str_input_ex_calls == 1 && get_data_calls == 0,
		  "empty search input returns 0");
	CHECK(strstr(out_buf, "查找谁: ") != NULL, "search displays the prompt");
	reset_case();
	queue_data("1bad");
	{
		int ks[] = {KEY_ESC};

		set_keys(ks, 1);
		CHECK(user_list_search() == 0 && press_count == 0 && strstr(out_buf, "用户名格式非法") != NULL,
			  "invalid username format is reported live");
	}
	CHECK(search_query_calls == 0 && get_data_calls == 0, "invalid format never queries");
	reset_case();
	queue_data("alice");
	{
		int ks[] = {KEY_ESC};

		set_keys(ks, 1);
		CHECK(user_list_search() == 0 && press_count == 0, "Esc cancels search");
	}
	reset_case();
	queue_data("alice");
	search_query_ret = 1;
	search_uids[0] = 7;
	snprintf(search_names[0], sizeof(search_names[0]), "alice");
	{
		int ks[] = {Ctrl('C')};

		set_keys(ks, 1);
		CHECK(user_list_search() == 0 && uid_query_calls == 0 && press_count == 0, "Ctrl-C cancels search");
	}

	reset_case();
	queue_data("alice");
	search_query_ret = -1;
	CHECK(user_list_search() == -1, "search query failure returns -1");
	CHECK(search_query_calls == 1 && strcmp(search_last_prefix, "a") == 0, "query failure stops input");

	reset_case();
	queue_data("zzz");
	search_query_ret = 0;
	{
		int ks[] = {CR, KEY_ESC};

		set_keys(ks, 2);
		CHECK(user_list_search() == 0 && strstr(out_buf, "没有找到符合条件的用户") != NULL && press_count == 0,
			  "no match is reported live");
	}
	CHECK(search_query_calls == 4 && strcmp(search_last_prefix, "zzz") == 0, "each input update queries");

	reset_case();
	queue_data("alice");
	search_query_ret = 1;
	search_uids[0] = 7;
	snprintf(search_names[0], sizeof(search_names[0]), "alice");
	CHECK(user_list_search() == 0 && strstr(out_buf, "匹配到用户: alice") != NULL && uid_query_calls == 0,
		  "unique match waits for Enter");
	CHECK(search_query_calls == 5 && strcmp(search_last_prefix, "alice") == 0, "unique match updates per key");

	reset_case();
	queue_data("alice");
	search_query_ret = 1;
	search_uids[0] = 7;
	snprintf(search_names[0], sizeof(search_names[0]), "alice");
	memset(&uid_query_user, 0, sizeof(uid_query_user));
	snprintf(uid_query_user.username, sizeof(uid_query_user.username), "alice");
	{
		int ks[] = {CR};

		set_keys(ks, 1);
		CHECK(user_list_search() == 1, "Enter selects a unique match");
	}
	CHECK(search_query_calls == 6 && strcmp(search_last_prefix, "alice") == 0, "Enter rechecks the unique match");
	CHECK(uid_query_calls == 1 && display_user_calls == 1 && display_user_uid == 7, "matched user is loaded and shown");

	reset_case();
	queue_data("alice");
	uid_query_ret = 0;
	{
		int ks[] = {CR};

		set_keys(ks, 1);
		CHECK(user_list_search() == -2, "user detail lookup failure returns -2");
	}

	reset_case();
	queue_data("alice");
	uid_query_ret = 1;
	display_user_ret = -1;
	{
		int ks[] = {CR};

		set_keys(ks, 1);
		CHECK(user_list_search() == -3, "user detail display failure returns -3");
	}

	reset_case();
	queue_data("ali");
	search_query_ret = 2;
	search_uids[0] = 1;
	search_uids[1] = 2;
	snprintf(search_names[0], sizeof(search_names[0]), "alicea");
	snprintf(search_names[1], sizeof(search_names[1]), "aliceb");
	{
		int ks[] = {KEY_ESC};

		set_keys(ks, 1);
		CHECK(user_list_search() == 0, "multiple matches with ESC return 0");
	}
	CHECK(strstr(out_buf, "存在多个匹配的用户") != NULL && strstr(out_buf, "alicea") != NULL &&
			  strstr(out_buf, "aliceb") != NULL,
		  "multiple matches list the candidates");

	reset_case();
	queue_data("ali");
	search_query_ret = 2;
	search_uids[0] = 1;
	search_uids[1] = 2;
	snprintf(search_names[0], sizeof(search_names[0]), "alicea");
	snprintf(search_names[1], sizeof(search_names[1]), "aliceb");
	{
		int ks[] = {'c', CR, KEY_ESC};

		set_keys(ks, 3);
		CHECK(user_list_search() == 1, "typed character continues the search and Enter selects the first match");
	}
	CHECK(search_query_calls == 5 && strcmp(search_last_prefix, "alic") == 0, "typed char is appended to the prefix");
	CHECK(uid_query_calls == 1 && display_user_uid == 1, "multi-match Enter selects the first user");

	reset_case();
	queue_data("alicea");
	search_query_ret = 2;
	search_uids[0] = 1;
	search_uids[1] = 2;
	snprintf(search_names[0], sizeof(search_names[0]), "alicea");
	snprintf(search_names[1], sizeof(search_names[1]), "aliceb");
	{
		int ks[] = {CR, KEY_ESC};

		set_keys(ks, 2);
		CHECK(user_list_search() == 1 && uid_query_calls == 1 && display_user_calls == 1 && display_user_uid == 1,
			  "Enter with two matches selects the first user");
	}
	CHECK(search_query_calls == 7 && strstr(out_buf, "存在多个匹配的用户") != NULL,
		  "two matches are listed before Enter selects the first");

	reset_case();
	queue_data("alice");
	search_query_ret = 2;
	search_uids[0] = 1;
	search_uids[1] = 2;
	snprintf(search_names[0], sizeof(search_names[0]), "bob");
	snprintf(search_names[1], sizeof(search_names[1]), "bobby");
	{
		int ks[] = {CR, KEY_ESC};

		set_keys(ks, 2);
		CHECK(user_list_search() == 1 && uid_query_calls == 1 && display_user_uid == 1,
			  "Enter selects the first match even when its name differs from the prefix");
	}

	reset_case();
	queue_data("alice");
	search_query_ret = 2;
	search_uids[0] = 1;
	snprintf(search_names[0], sizeof(search_names[0]), "alice");
	{
		int ks[] = {KEY_TIMEOUT};

		set_keys(ks, 1);
		CHECK(user_list_search() == -1, "timeout during input returns -1");
	}

	reset_case();
	queue_data("alice");
	search_query_ret = 101;
	for (int i = 0; i < 4; i++)
	{
		search_uids[i] = i + 1;
		snprintf(search_names[i], sizeof(search_names[i]), "u%02d", i);
	}
	{
		int ks[] = {KEY_ESC};

		set_keys(ks, 1);
		CHECK(user_list_search() == 0 && strstr(out_buf, "还有更多...") != NULL,
			  "more than 100 matches shows the overflow notice");
	}

	snprintf(u1.username, sizeof(u1.username), "alice");
	u2 = u1;
	u1.uid = 1;
	u2.uid = 2;
	(void)users;
	(void)k_cr;
	(void)k_h;
	(void)k_s;

	printf("user_list_display: %d of %d checks passed\n", check_count - failed_count, check_count);

	return (failed_count == 0 ? 0 : 1);
}
