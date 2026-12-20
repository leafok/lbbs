/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * test_user_info_display
 *   - tester for user_info_display() formatting and session handling
 *
 * Copyright (C) 2004-2005, 2025-2026  Ling YE <leaflet@leafok.com>
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "bbs.h"
#include "common.h"
#include "ip_mask.h"
#include "lml.h"
#include "log.h"
#include "screen.h"
#include "str_process.h"
#include "user_info_display.h"
#include "user_list.h"
#include "user_priv.h"
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

BBS_user_priv BBS_priv;
int screen_cols = 80;
int screen_rows = 24;

static int article_cnt = 0;
static int online_ret = 0;
static int online_count = 0;
static const char *online_action[4];
static const char *online_title[4];
static const char *online_ip = "1.2.3.4";
static int display_calls = 0;
static int display_ret_first = 0;
static int display_resize_once = 0;
static char captured[8192];
static int clearscr_count = 0;

const char *get_astro_name(time_t birthday)
{
	(void)birthday;
	return "Aries";
}

int get_user_level(int point)
{
	return point / 10;
}

const char *get_user_level_name(int level)
{
	return (level >= 3 ? "LHigh" : "LLow");
}

int get_user_article_cnt(int32_t uid)
{
	(void)uid;
	return article_cnt;
}

const char *ip_mask(char *s, int level, char mask)
{
	(void)mask;
	snprintf(s, IP_ADDR_LEN, "mask%d", level);
	return s;
}

int query_user_online_info_by_uid(int32_t uid, USER_ONLINE_INFO *p_users, int *p_user_cnt, int start_id)
{
	int i;
	int n;

	(void)uid;
	(void)start_id;

	if (online_ret < 0)
	{
		return online_ret;
	}
	n = online_count < *p_user_cnt ? online_count : *p_user_cnt;
	for (i = 0; i < n; i++)
	{
		memset(&p_users[i], 0, sizeof(p_users[i]));
		strncpy(p_users[i].ip, online_ip, sizeof(p_users[i].ip) - 1);
		strncpy(p_users[i].current_action, online_action[i], sizeof(p_users[i].current_action) - 1);
		p_users[i].current_action_title = online_title[i];
	}
	*p_user_cnt = n;

	return 0;
}

int lml_render(const char *str_in, char *str_out, int buf_len, int width, int quote_mode)
{
	int len;

	(void)width;
	(void)quote_mode;
	if (str_in == NULL)
	{
		str_out[0] = '\0';
		return 0;
	}
	len = (int)strlen(str_in);
	if (len >= buf_len)
	{
		len = buf_len - 1;
	}
	memcpy(str_out, str_in, (size_t)len);
	str_out[len] = '\0';
	return len;
}

long split_data_lines(const char *p_buf, int max_display_len, long *p_line_offsets, long line_offsets_count,
					  int skip_ctrl_seq, int *p_line_widths)
{
	(void)p_buf;
	(void)max_display_len;
	(void)skip_ctrl_seq;
	(void)p_line_widths;
	if (p_line_offsets != NULL && line_offsets_count > 0)
	{
		p_line_offsets[0] = 0;
	}
	return 1;
}

void clearscr(void)
{
	clearscr_count++;
}

int display_data(const void *p_data, long display_line_total, const long *p_line_offsets, int eof_exit,
				 display_data_key_handler key_handler, const char *help_filename)
{
	int ret;

	(void)display_line_total;
	(void)p_line_offsets;
	(void)eof_exit;
	(void)key_handler;
	(void)help_filename;

	if (p_data != NULL)
	{
		snprintf(captured, sizeof(captured), "%s", (const char *)p_data);
	}
	display_calls++;
	if (display_calls == 1 && display_resize_once)
	{
		ret = KEY_RESIZE;
	}
	else
	{
		ret = display_ret_first;
	}
	return ret;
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
	article_cnt = 7;
	online_ret = 0;
	online_count = 0;
	memset(online_action, 0, sizeof(online_action));
	memset(online_title, 0, sizeof(online_title));
	online_title[0] = "Board";
	online_action[0] = "menu1";
	online_title[1] = "Chat";
	online_action[1] = "menu2";
	display_calls = 0;
	display_ret_first = 0;
	display_resize_once = 0;
	captured[0] = '\0';
	clearscr_count = 0;
	SYS_server_exit = 0;
	memset(&BBS_priv, 0, sizeof(BBS_priv));
	BBS_priv.level = P_USER;
}

static void fill_user(USER_INFO *u)
{
	memset(u, 0, sizeof(*u));
	u->uid = 3;
	strncpy(u->username, "alice", sizeof(u->username) - 1);
	strncpy(u->nickname, "Ali", sizeof(u->nickname) - 1);
	u->gender = 'M';
	u->gender_pub = 1;
	u->life = 333;
	u->exp = 30;
	u->visit_count = 5;
	u->last_login_dt = 1700000000;
	u->last_logout_dt = 1700007200;
	u->intro = "";
}

int main(int argc, char *argv[])
{
	USER_INFO u;
	char expected_dt[64];
	struct tm tm_val;
	char online_life[160];

	(void)argc;
	(void)argv;

	if (log_begin("~test_user_info_display.log", "~test_user_info_display_error.log") < 0)
	{
		printf("log_begin() failed\n");
		return -1;
	}

	printf("Testing #1: argument and offline user ...\n");
	reset_state();
	CHECK(user_info_display(NULL) == -1, "NULL user is rejected");

	reset_state();
	fill_user(&u);
	u.intro = "";
	CHECK(user_info_display(&u) == 0, "offline user display returns 0");
	CHECK(display_calls == 1 && clearscr_count == 1, "screen drawn once");
	CHECK(strstr(captured, "alice (Ali) 上站 [5] 发文 [7]") != NULL, "header shows counts");
	CHECK(strstr(captured, "经验值 [30]") != NULL, "exp is shown");
	CHECK(strstr(captured, "生命 [333]") != NULL, "immortal life is preserved");
	CHECK(strstr(captured, "没有个人说明档") != NULL, "empty intro is called out");
	CHECK(strstr(captured, "从 [未知] 访问本站") != NULL, "offline user shows unknown login ip");
	localtime_r(&u.last_login_dt, &tm_val);
	strftime(expected_dt, sizeof(expected_dt), "%F %H:%M", &tm_val);
	CHECK(strstr(captured, expected_dt) != NULL, "login time is formatted");
	localtime_r(&u.last_logout_dt, &tm_val);
	strftime(expected_dt, sizeof(expected_dt), "%F %H:%M", &tm_val);
	snprintf(online_life, sizeof(online_life), "离线于 [%s]", expected_dt);
	CHECK(strstr(captured, online_life) != NULL, "logout time is formatted");
	CHECK(strstr(captured, "\033[1;36mAries座\033[m") != NULL, "public male gets the male astro color");
	CHECK(strstr(captured, "等级 [LHigh(4)]") != NULL, "level name and ordinal are shown");

	printf("Testing #2: gender and astro colors ...\n");
	reset_state();
	fill_user(&u);
	u.gender = 'F';
	CHECK(user_info_display(&u) == 0, "female display returns 0");
	CHECK(strstr(captured, "\033[1;35mAries座\033[m") != NULL, "public female gets the female astro color");

	reset_state();
	fill_user(&u);
	u.gender_pub = 0;
	CHECK(user_info_display(&u) == 0, "private gender display returns 0");
	CHECK(strstr(captured, "\033[1;33mAries座\033[m") != NULL, "hidden gender gets the neutral astro color");

	printf("Testing #3: logout time and finite life ...\n");
	reset_state();
	fill_user(&u);
	u.last_logout_dt = u.last_login_dt; // not after login: shows login time
	u.life = 15;
	u.last_login_dt = (time_t)time(NULL) - 86400 * 2;
	u.last_logout_dt = u.last_login_dt;
	CHECK(user_info_display(&u) == 0, "finite life display returns 0");
	localtime_r(&u.last_login_dt, &tm_val);
	strftime(expected_dt, sizeof(expected_dt), "%F %H:%M", &tm_val);
	snprintf(online_life, sizeof(online_life), "离线于 [%s] 生命 [12]", expected_dt);
	CHECK(strstr(captured, online_life) != NULL, "non-after-logout timestamp reuses login time and life counts days");

	printf("Testing #4: online sessions and intro ...\n");
	reset_state();
	fill_user(&u);
	u.intro = "Hello intro";
	online_count = 2;
	CHECK(user_info_display(&u) == 0, "online display returns 0");
	CHECK(strstr(captured, "目前在线，状态如下") != NULL, "online banner is shown");
	CHECK(strstr(captured, "[Board] [Chat]") != NULL, "session action titles are listed");
	CHECK(strstr(captured, "从 [mask2] 访问本站") != NULL, "normal user gets the level 2 ip mask");
	CHECK(strstr(captured, "个人说明档如下") != NULL && strstr(captured, "Hello intro") != NULL,
		  "non-empty intro is rendered");

	reset_state();
	fill_user(&u);
	u.intro = "Hello admin";
	online_count = 1;
	BBS_priv.level = P_ADMIN_M;
	CHECK(user_info_display(&u) == 0, "admin online display returns 0");
	CHECK(strstr(captured, "从 [mask1] 访问本站") != NULL, "admin gets the level 1 ip mask");

	reset_state();
	fill_user(&u);
	u.intro = "";
	online_count = 2;
	online_ret = -1;
	CHECK(user_info_display(&u) == 0, "session query failure still displays");
	CHECK(strstr(captured, "目前在线") == NULL && strstr(captured, "从 [未知] 访问本站") != NULL,
		  "failed session query degrades to offline view");

	// A session whose title is missing falls back to the raw action name
	reset_state();
	fill_user(&u);
	online_count = 1;
	online_title[0] = NULL;
	online_action[0] = "raw_action";
	CHECK(user_info_display(&u) == 0, "untitled session display returns 0");
	CHECK(strstr(captured, "[raw_action]") != NULL, "raw action name is used when no title exists");

	printf("Testing #5: resize loop ...\n");
	reset_state();
	fill_user(&u);
	display_resize_once = 1;
	display_ret_first = 0;
	CHECK(user_info_display(&u) == 0, "resize retries the display");
	CHECK(display_calls == 2 && clearscr_count == 2, "display redrawn after KEY_RESIZE");

	reset_state();
	fill_user(&u);
	display_resize_once = 1;
	SYS_server_exit = 1;
	display_ret_first = KEY_RESIZE;
	CHECK(user_info_display(&u) == 0, "shutdown stops the resize loop");
	CHECK(display_calls == 1, "shutdown does not redraw");

	log_end();
	unlink("~test_user_info_display.log");
	unlink("~test_user_info_display_error.log");

	printf("user_info_display: %d of %d checks passed\n", check_count - failed_count, check_count);

	return (failed_count == 0 ? 0 : 1);
}
