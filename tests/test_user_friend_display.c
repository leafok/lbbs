/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * test_user_friend_display
 *   - tester for user_friend_display.c with stubbed screen, IO and friend queries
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
#include "user_friend_display.h"
#include "user_info_display.h"
#include "user_list.h"
#include "user_priv.h"
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include <unistd.h>

#include <user_friend_display.c>

static int user_friend_draw_screen(void)
{
	return user_list_view_draw_screen("[我的好友]", USER_LIST_LAYOUT_REGISTERED, user_friend_view.flags);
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

int screen_rows = 24;
int screen_cols = 80;
volatile int SYS_server_exit = 0;
time_t BBS_last_access_tm = 0;
char BBS_name[BBS_name_max_len + 1] = "FriendBBS";
char DATA_USER_HELP[] = "data/user_help.txt";
USER_FRIEND BBS_user_friend;
BBS_user_priv BBS_priv;
static char out_buf[65536];
static int friend_check_ret = 1;
static int friend_slots_used_ret = 0;
static int friend_set_count = 0;
static int32_t friend_set_uid = -1;
static int friend_set_state = -1;
static int get_data_calls = 0;
static char data_value[64] = "";
static char last_prompt[256] = "";
static int rows_visible_at_get_data = 0;
static int search_select_calls = 0;
static int search_select_ret = 0;
static int32_t search_select_uid = 0;
static char search_select_name[BBS_username_max_len + 1] = "";

int user_friend_check(int32_t uid, const USER_FRIEND *p_friend)
{
	(void)uid;
	(void)p_friend;
	return friend_check_ret;
}


int user_friend_slots_used(const USER_FRIEND *p_friend)
{
	(void)p_friend;
	return friend_slots_used_ret;
}

int user_friend_set(int32_t uid, USER_FRIEND *p_friend, int state)
{
	(void)p_friend;
	friend_set_count++;
	friend_set_uid = uid;
	friend_set_state = state;
	return 1;
}

int query_user_online_info_by_uid(int32_t uid, USER_ONLINE_INFO *p_users, int *p_user_cnt, int start_id)
{
	(void)uid;
	(void)p_users;
	(void)start_id;
	if (p_user_cnt != NULL)
	{
		*p_user_cnt = 0;
	}
	return 0;
}

int user_list_search_select(int32_t *p_uid, char *p_username, size_t username_size)
{
	search_select_calls++;
	out_buf[0] = '\0'; // the full-screen search prompt hides the old list
	if (search_select_ret > 0)
	{
		if (p_uid != NULL)
		{
			*p_uid = search_select_uid;
		}
		if (p_username != NULL && username_size > 0)
		{
			snprintf(p_username, username_size, "%s", search_select_name);
		}
	}
	return search_select_ret;
}

int get_data(int row, int col, char *prompt, char *buffer, int buffer_length, int max_display_len)
{
	(void)row;
	(void)col;
	(void)max_display_len;
	snprintf(last_prompt, sizeof(last_prompt), "%s", prompt != NULL ? prompt : "");
	get_data_calls++;
	if (strstr(out_buf, "alice") != NULL)
	{
		rows_visible_at_get_data = 1;
	}
	snprintf(buffer, (size_t)buffer_length, "%s", data_value);
	return (int)strlen(buffer);
}

static int file_count = 0;
static char last_file[128];
static int user_info_count = 0;
static char last_user_info_name[BBS_username_max_len + 1];
static int32_t last_user_info_uid = 0;
static int mail_compose_count = 0;
static int32_t mail_compose_uid = 0;
static int online_update_count = 0;
static char online_action[32];

static int clearscr_count = 0;
static int clrline_count = 0;
static int iflush_count = 0;
static char top_left[128];
static char top_center[128];
static char top_right[128];
static char bottom_last[LINE_BUFFER_LEN];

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
	(void)row;
	(void)col;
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
	file_count++;
	snprintf(last_file, sizeof(last_file), "%s", filename != NULL ? filename : "");
	return 0;
}

int user_info_display(USER_INFO *p_user_info)
{
	user_info_count++;
	if (p_user_info != NULL)
	{
		last_user_info_uid = p_user_info->uid;
		snprintf(last_user_info_name, sizeof(last_user_info_name), "%s", p_user_info->username);
	}
	return 0;
}

int mail_compose_to_user(int32_t uid)
{
	mail_compose_count++;
	mail_compose_uid = uid;
	return 0;
}

int user_online_update(const char *action)
{
	online_update_count++;
	if (action != NULL)
	{
		snprintf(online_action, sizeof(online_action), "%s", action);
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
	return KEY_LEFT;
}

int str_input_ex(char *buffer, int buffer_length, enum io_echo_t echo_mode,
				 str_input_handler handler, void *p_ctx)
{
	int len = 0;
	int ch = 0;

	(void)echo_mode;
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

static int query_ret = 0;
static int query_calls = 0;
static int last_query_page = -1;
static int last_query_page_size = -1;
static int stub_page_count = 1;
static int g_shrink_page1 = 0;
static USER_INFO stub_users[2][4];
static int stub_user_counts[2] = {0, 0};

int query_friend_users(USER_FRIEND *p_friend, int page_id, int page_size, USER_INFO *p_users,
					   int *p_user_count, int *p_page_count)
{
	int n;

	(void)p_friend;
	query_calls++;
	last_query_page = page_id;
	last_query_page_size = page_size;
	if (query_ret < 0)
	{
		return query_ret;
	}
	if (g_shrink_page1 && page_id == 1)
	{
		*p_user_count = 0;
		*p_page_count = 1;
		return 0;
	}
	*p_page_count = stub_page_count;
	if (page_id < 0 || page_id >= 2)
	{
		*p_user_count = 0;
		return 0;
	}
	n = stub_user_counts[page_id];
	if (n > page_size)
	{
		n = page_size;
	}
	if (n > 0)
	{
		memcpy(p_users, stub_users[page_id], sizeof(USER_INFO) * (size_t)n);
	}
	*p_user_count = n;
	return 0;
}

static int filter_query_calls = 0;
static char last_filter_prefix[64] = "";

int query_friend_users_by_prefix(USER_FRIEND *p_friend, const char *prefix, int page_id, int page_size,
								 USER_INFO *p_users, int *p_user_count, int *p_page_count)
{
	int match_count = 0;
	int copy_count = 0;
	int start = page_id * page_size;
	size_t prefix_len = prefix != NULL ? strlen(prefix) : 0;

	(void)p_friend;
	filter_query_calls++;
	snprintf(last_filter_prefix, sizeof(last_filter_prefix), "%s", prefix != NULL ? prefix : "");
	if (query_ret < 0)
	{
		return query_ret;
	}
	for (int page = 0; page < 2; page++)
	{
		for (int i = 0; i < stub_user_counts[page]; i++)
		{
			USER_INFO *u = &stub_users[page][i];

			if (strncasecmp(u->username, prefix, prefix_len) != 0)
			{
				continue;
			}
			if (match_count >= start && copy_count < page_size)
			{
				p_users[copy_count++] = *u;
			}
			match_count++;
		}
	}
	*p_page_count = (match_count + page_size - 1) / page_size;
	if (match_count > 0 && (page_id < 0 || page_id >= *p_page_count))
	{
		*p_user_count = 0;
		return -3;
	}
	*p_user_count = copy_count;
	return 0;
}

static void add_stub_user(int page, int idx, int32_t uid, const char *username, const char *nickname)
{
	USER_INFO *u = &stub_users[page][idx];

	memset(u, 0, sizeof(*u));
	u->uid = uid;
	u->id = (int32_t)idx;
	snprintf(u->username, sizeof(u->username), "%s", username);
	snprintf(u->nickname, sizeof(u->nickname), "%s", nickname);
	u->last_login_dt = time(NULL);
	if (idx + 1 > stub_user_counts[page])
	{
		stub_user_counts[page] = idx + 1;
	}
}

static void set_keys(const int *keys, int n)
{
	memcpy(key_queue, keys, sizeof(int) * (size_t)n);
	key_len = n;
	key_pos = 0;
}

static void reset_state(void)
{
	clearscr_count = 0;
	clrline_count = 0;
	iflush_count = 0;
	out_buf[0] = '\0';
	top_left[0] = '\0';
	top_center[0] = '\0';
	top_right[0] = '\0';
	bottom_last[0] = '\0';
	file_count = 0;
	last_file[0] = '\0';
	user_info_count = 0;
	last_user_info_name[0] = '\0';
	last_user_info_uid = 0;
	mail_compose_count = 0;
	mail_compose_uid = 0;
	online_update_count = 0;
	online_action[0] = '\0';
	friend_check_ret = 1;
	friend_slots_used_ret = 0;
	friend_set_count = 0;
	friend_set_uid = -1;
	friend_set_state = -1;
	get_data_calls = 0;
	data_value[0] = '\0';
	last_prompt[0] = '\0';
	rows_visible_at_get_data = 0;
	search_select_calls = 0;
	search_select_ret = 0;
	search_select_uid = 0;
	search_select_name[0] = '\0';
	query_ret = 0;
	query_calls = 0;
	filter_query_calls = 0;
	last_filter_prefix[0] = '\0';
	last_query_page = -1;
	last_query_page_size = -1;
	list_rows = 20;
	wait_min_result = 0;
	wait_min_count = 0;
	key_len = 0;
	key_pos = 0;
	SYS_server_exit = 0;
	BBS_last_access_tm = time(NULL);
	memset(&BBS_priv, 0, sizeof(BBS_priv));
	BBS_priv.uid = 7;
	memset(stub_users, 0, sizeof(stub_users));
	stub_user_counts[0] = stub_user_counts[1] = 0;
	g_shrink_page1 = 0;
	stub_page_count = 1;
}

int main(int argc, char *argv[])
{
	USER_FRIEND friend;
	USER_INFO users[2];
	int i;

	(void)argc;
	(void)argv;

	memset(&friend, 0, sizeof(friend));
	reset_state();

	printf("Testing #1: screen drawing and item rows ...\n");
	CHECK(user_friend_draw_screen() == 0, "draw screen succeeds");
	CHECK(strcmp(top_left, "[我的好友]") == 0 && strcmp(top_center, "FriendBBS") == 0,
		  "top bar shows the friend list title");
	CHECK(strstr(out_buf, "寄信") != NULL && strstr(out_buf, "看说明档") != NULL &&
			  strstr(out_buf, "求救") != NULL && strstr(out_buf, "查找") != NULL,
		  "hint row shows the KBS-style keys including search");
	CHECK(strstr(out_buf, "编  号") != NULL && strstr(out_buf, "上次登陆距今") != NULL,
		  "heading matches the user list columns");

	reset_state();
	memset(users, 0, sizeof(users));
	users[0].uid = 10;
	snprintf(users[0].username, sizeof(users[0].username), "alice");
	snprintf(users[0].nickname, sizeof(users[0].nickname), "Alice");
	users[0].last_login_dt = time(NULL) - 3600;
	users[1].uid = 11;
	snprintf(users[1].username, sizeof(users[1].username), "bob");
	snprintf(users[1].nickname, sizeof(users[1].nickname), "Bob");
	users[1].last_login_dt = time(NULL) - 2 * 86400;
	CHECK(user_friend_draw_items(users, 2, 20) == 0, "draw items succeeds");
	CHECK(strstr(out_buf, "alice") != NULL && strstr(out_buf, "Alice") != NULL &&
			  strstr(out_buf, "bob") != NULL && strstr(out_buf, "Bob") != NULL,
		  "rows show usernames and nicknames");
	CHECK(strstr(out_buf, "@alice") == NULL && strstr(out_buf, "@bob") == NULL,
		  "the friend list does not show the friend marker column value");
	CHECK(strstr(out_buf, " 21 ") != NULL && strstr(out_buf, " 22 ") != NULL,
		  "row numbers continue from the page offset");
	CHECK(strstr(out_buf, "alice") < strstr(out_buf, "bob"), "rows keep their order");

	printf("Testing #2: display loop and commands ...\n");
	reset_state();
	add_stub_user(0, 0, 10, "alice", "Alice");
	add_stub_user(0, 1, 11, "bob", "Bob");
	stub_page_count = 2;
	{
		const int keys[] = {CR, KEY_LEFT};

		set_keys(keys, 2);
	}
	CHECK(user_friend_display(&friend) == 0, "view command exits cleanly");
	CHECK(query_calls == 1, "list queries once before viewing");
	CHECK(user_info_count == 1 && last_user_info_uid == 10 && strcmp(last_user_info_name, "alice") == 0,
		  "Enter opens the selected user profile");
	CHECK(online_update_count >= 1 && strcmp(online_action, "USER_FRIEND") == 0,
		  "friend list updates the online action");
	CHECK(clearscr_count >= 2, "the list redraws after the profile");

	reset_state();
	add_stub_user(0, 0, 10, "alice", "Alice");
	add_stub_user(0, 1, 11, "bob", "Bob");
	stub_page_count = 2;
	{
		const int keys[] = {Ctrl('P'), KEY_LEFT};

		set_keys(keys, 2);
	}
	CHECK(user_friend_display(&friend) == 0, "compose mail command exits cleanly");
	CHECK(mail_compose_count == 1 && mail_compose_uid == 10, "Ctrl-P writes to the selected friend");

	reset_state();
	add_stub_user(0, 0, 10, "alice", "Alice");
	{
		const int keys[] = {'h', KEY_LEFT};

		set_keys(keys, 2);
	}
	CHECK(user_friend_display(&friend) == 0, "help command exits cleanly");
	CHECK(file_count == 1 && strcmp(last_file, DATA_USER_HELP) == 0, "help opens the user help file");

	reset_state();
	add_stub_user(0, 0, 10, "alice", "Alice");
	add_stub_user(0, 1, 11, "bob", "Bob");
	add_stub_user(1, 0, 12, "carol", "Carol");
	stub_page_count = 2;
	list_rows = 2;
	{
		const int keys[] = {KEY_DOWN, KEY_DOWN, KEY_LEFT};

		set_keys(keys, 3);
	}
	CHECK(user_friend_display(&friend) == 0, "paging command exits cleanly");
	CHECK(query_calls == 2 && last_query_page == 1 && last_query_page_size == 2,
		  "Down at the tail queries the next page");
	CHECK(strstr(bottom_last, "[第\033[36m2\033[33m/\033[36m2\033[33m页]") != NULL,
		  "bottom bar shows the current page");

	reset_state();
	add_stub_user(0, 0, 10, "alice", "Alice");
	{
		const int keys[] = {KEY_RESIZE, KEY_LEFT};

		set_keys(keys, 2);
	}
	CHECK(user_friend_display(&friend) == 0, "resize command exits cleanly");
	CHECK(wait_min_count == 1 && query_calls == 2, "resize waits and re-queries the page");

	reset_state();
	add_stub_user(0, 0, 10, "alice", "Alice");
	wait_min_result = -1;
	{
		const int keys[] = {KEY_RESIZE, KEY_LEFT};

		set_keys(keys, 2);
	}
	CHECK(user_friend_display(&friend) == 0, "small resize exits the list");
	CHECK(wait_min_count == 1 && query_calls == 1, "small resize stops before re-querying");

	reset_state();
	{
		const int keys[] = {KEY_LEFT};

		set_keys(keys, 1);
	}
	CHECK(user_friend_display(&friend) == 0, "empty friend list exits cleanly");
	CHECK(strstr(bottom_last, "[第\033[36m1\033[33m/\033[36m1\033[33m页]") != NULL,
		  "empty list still shows page 1/1");
	CHECK(strstr(out_buf, "alice") == NULL, "empty list draws no rows");

	reset_state();
	add_stub_user(0, 0, 10, "alice", "Alice");
	add_stub_user(0, 1, 11, "bob", "Bob");
	stub_page_count = 2;
	g_shrink_page1 = 1;
	{
		const int keys[] = {KEY_PGDN, KEY_LEFT};

		set_keys(keys, 2);
	}
	CHECK(user_friend_display(&friend) == 0, "shrinking friend page count returns to the valid page");
	CHECK(last_query_page == 0 && query_calls >= 3,
		  "the shared list view clamps page_id and re-queries page 0");

	reset_state();
	add_stub_user(0, 0, 10, "alice", "Alice");
	{
		const int keys[] = {'d', KEY_LEFT};

		snprintf(data_value, sizeof(data_value), "y");
		set_keys(keys, 2);
	}
	CHECK(user_friend_display(&friend) == 0, "confirmed friend removal returns to the list");
	CHECK(friend_set_count == 1 && friend_set_uid == 10 && friend_set_state == 0 && get_data_calls == 1,
		  "d asks for confirmation and removes the friend");
	CHECK(strstr(last_prompt, "alice") != NULL, "friend deletion confirmation names the target user");

	reset_state();
	add_stub_user(0, 0, 10, "alice", "Alice");
	{
		const int keys[] = {'d', KEY_LEFT};

		snprintf(data_value, sizeof(data_value), "n");
		set_keys(keys, 2);
	}
	CHECK(user_friend_display(&friend) == 0, "cancelled friend removal returns to the list");
	CHECK(friend_set_count == 0 && get_data_calls == 1, "cancelled d leaves the friendship unchanged");

	reset_state();
	add_stub_user(0, 0, 10, "alice", "Alice");
	friend_check_ret = 0;
	search_select_ret = 1;
	search_select_uid = 20;
	snprintf(search_select_name, sizeof(search_select_name), "newbie");
	snprintf(data_value, sizeof(data_value), "y");
	{
		const int keys[] = {'a', KEY_LEFT};

		set_keys(keys, 2);
	}
	CHECK(user_friend_display(&friend) == 0, "friend-list add via search returns to the list");
	CHECK(search_select_calls == 1 && friend_set_count == 1 && friend_set_uid == 20 &&
			  friend_set_state == 1 && get_data_calls == 1,
		  "friend-list a searches a user, confirms, and adds the selected user");
	CHECK(rows_visible_at_get_data == 1, "the friend list rows are redrawn before the confirmation prompt");
	CHECK(strstr(last_prompt, "newbie") != NULL, "search-add confirmation names the found user");

	reset_state();
	friend_check_ret = 0;
	search_select_ret = 1;
	search_select_uid = 20;
	snprintf(search_select_name, sizeof(search_select_name), "newbie");
	snprintf(data_value, sizeof(data_value), "y");
	{
		const int keys[] = {'a', KEY_LEFT};

		set_keys(keys, 2);
	}
	CHECK(user_friend_display(&friend) == 0, "empty friend-list add via search returns to the list");
	CHECK(search_select_calls == 1 && friend_set_count == 1 && friend_set_uid == 20 &&
			  friend_set_state == 1 && get_data_calls == 1,
		  "empty friend-list a still searches, confirms, and adds the user");

	reset_state();
	add_stub_user(0, 0, 10, "alice", "Alice");
	search_select_ret = 0;
	{
		const int keys[] = {'a', KEY_LEFT};

		set_keys(keys, 2);
	}
	CHECK(user_friend_display(&friend) == 0, "cancelled friend search returns to the list");
	CHECK(search_select_calls == 1 && friend_set_count == 0 && get_data_calls == 0,
		  "cancelled search does not ask confirmation or change friends");

	reset_state();
	add_stub_user(0, 0, 10, "alice", "Alice");
	friend_check_ret = 1;
	search_select_ret = 1;
	search_select_uid = 20;
	snprintf(search_select_name, sizeof(search_select_name), "newbie");
	{
		const int keys[] = {'a', KEY_LEFT};

		set_keys(keys, 2);
	}
	CHECK(user_friend_display(&friend) == 0, "searching an existing friend returns to the list");
	CHECK(search_select_calls == 1 && friend_set_count == 0 && get_data_calls == 0,
		  "already-friend search result is refused before confirmation");
	CHECK(strstr(out_buf, "已经是您的好友") != NULL, "existing friend search shows a refusal notice");

	reset_state();
	add_stub_user(0, 0, 10, "alice", "Alice");
	friend_check_ret = 0;
	friend_slots_used_ret = MAX_FRIEND_UID_BASE_CNT;
	{
		const int keys[] = {'a', KEY_LEFT};

		set_keys(keys, 2);
	}
	CHECK(user_friend_display(&friend) == 0, "full friend-list add returns to the list");
	CHECK(search_select_calls == 0 && friend_set_count == 0 && get_data_calls == 0,
		  "full friend list refuses add before search and confirmation");
	CHECK(strstr(out_buf, "好友数量已达上限") != NULL, "full friend list shows a limit notice");

	reset_state();
	query_ret = -1;
	{
		const int keys[] = {KEY_LEFT};

		set_keys(keys, 1);
	}
	CHECK(user_friend_display(&friend) == -2, "query failure returns -2");
	CHECK(user_friend_display(NULL) == -1, "NULL friend list is rejected");

	printf("Testing #3: friend inline search ...\n");
	reset_state();
	add_stub_user(0, 0, 10, "alice", "Alice");
	add_stub_user(0, 1, 11, "bob", "Bob");
	add_stub_user(0, 2, 12, "alicia", "Alicia");
	stub_page_count = 1;
	{
		const int keys[] = {'s', 'a', 'l', CR, KEY_LEFT};

		set_keys(keys, 5);
	}
	CHECK(user_friend_display(&friend) == 0, "inline search in friend list opens the first match");
	CHECK(strstr(out_buf, "查找谁: ") != NULL, "friend inline search shows prompt on line 2");
	CHECK(filter_query_calls == 3 && strcmp(last_filter_prefix, "al") == 0,
		  "friend list filters on every prefix update");
	CHECK(user_info_count == 1 && last_user_info_uid == 10, "Enter opens the first matching friend");
	CHECK(query_calls >= 2, "returning from friend search restores the list query");

	reset_state();
	add_stub_user(0, 0, 10, "alice", "Alice");
	add_stub_user(0, 1, 11, "bob", "Bob");
	stub_page_count = 1;
	{
		const int keys[] = {'s', 'b', KEY_ESC, KEY_LEFT};

		set_keys(keys, 4);
	}
	CHECK(user_friend_display(&friend) == 0, "Esc cancels friend inline search");
	CHECK(filter_query_calls == 1 && strcmp(last_filter_prefix, "b") == 0 && user_info_count == 0,
		  "cancelled friend search does not open a user");

	reset_state();
	add_stub_user(0, 0, 10, "alice", "Alice");
	stub_page_count = 1;
	{
		const int keys[] = {'s', CR, KEY_LEFT};

		set_keys(keys, 3);
	}
	CHECK(user_friend_display(&friend) == 0, "empty friend search Enter cancels like Esc");
	CHECK(filter_query_calls == 0 && user_info_count == 0, "empty Enter neither filters nor opens a friend");

	(void)i;

	printf("user_friend_display: %d of %d checks passed\n", check_count - failed_count, check_count);

	return (failed_count == 0 ? 0 : 1);
}
