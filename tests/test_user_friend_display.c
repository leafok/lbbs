/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * test_user_friend_display
 *   - tester for user_friend_display.c with stubbed screen, IO and friend queries
 *
 * Copyright (C) 2004-2005, 2025-2026  Ling YE <leaflet@leafok.com>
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
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include <user_friend_display.c>

static int user_friend_draw_screen(void)
{
	return user_list_view_draw_screen("[我的好友]", USER_LIST_LAYOUT_REGISTERED, 0);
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
const char DATA_USER_HELP[] = "data/user_help.txt";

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
static char out_buf[65536];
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
	query_ret = 0;
	query_calls = 0;
	last_query_page = -1;
	last_query_page_size = -1;
	list_rows = 20;
	wait_min_result = 0;
	wait_min_count = 0;
	key_len = 0;
	key_pos = 0;
	SYS_server_exit = 0;
	BBS_last_access_tm = time(NULL);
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
	CHECK(strstr(out_buf, "写信") != NULL && strstr(out_buf, "查看") != NULL,
		  "hint row shows the supported keys");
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
	query_ret = -1;
	{
		const int keys[] = {KEY_LEFT};

		set_keys(keys, 1);
	}
	CHECK(user_friend_display(&friend) == -2, "query failure returns -2");
	CHECK(user_friend_display(NULL) == -1, "NULL friend list is rejected");
	(void)i;

	printf("user_friend_display: %d of %d checks passed\n", check_count - failed_count, check_count);

	return (failed_count == 0 ? 0 : 1);
}
