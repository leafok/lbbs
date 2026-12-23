/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * user_list_display
 *   - user interactive list of (online) users
 *
 * Copyright (C) 2004-2005, 2025-2026  Ling YE <leaflet@leafok.com>
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "common.h"
#include "io.h"
#include "log.h"
#include "login.h"
#include "mail.h"
#include "screen.h"
#include "str_process.h"
#include "user_list.h"
#include "user_friend.h"
#include "user_info_display.h"
#include "user_list_display.h"
#include "user_list_view.h"
#include "user_priv.h"
#include <ctype.h>
#include <string.h>
#include <time.h>
#include <sys/param.h>

static int user_list_draw_items(USER_INFO *p_users, int user_count)
{
	return user_list_view_draw_registered_items(p_users, user_count, 0, 1, 1);
}

static int user_online_list_draw_items(USER_ONLINE_INFO *p_users, int user_count)
{
	char str_time_login[LINE_BUFFER_LEN];
	char str_time_idle[LINE_BUFFER_LEN];
	const char *p_action_title;
	time_t tm_now;
	time_t tm_duration;
	struct tm *p_tm;
	int is_friend;
	int i;

	clrline(4, screen_rows - 1);

	time(&tm_now);

	for (i = 0; i < user_count; i++)
	{
		tm_duration = tm_now - p_users[i].login_tm;
		p_tm = gmtime(&tm_duration);
		if (p_tm == NULL)
		{
			log_error("Invalid time duration");
			str_time_login[0] = '\0';
		}
		else if (p_tm->tm_yday > 0)
		{
			snprintf(str_time_login, sizeof(str_time_login),
					 "%dd%dh", p_tm->tm_yday, p_tm->tm_hour);
		}
		else if (p_tm->tm_hour > 0)
		{
			snprintf(str_time_login, sizeof(str_time_login),
					 "%d:%.2d", p_tm->tm_hour, p_tm->tm_min);
		}
		else
		{
			snprintf(str_time_login, sizeof(str_time_login),
					 "%d\'%.2d\"", p_tm->tm_min, p_tm->tm_sec);
		}

		tm_duration = tm_now - p_users[i].last_tm;
		p_tm = gmtime(&tm_duration);
		if (p_tm == NULL)
		{
			log_error("Invalid time duration");
			str_time_idle[0] = '\0';
		}
		else if (p_tm->tm_min > 0)
		{
			snprintf(str_time_idle, sizeof(str_time_idle),
					 "%d\'%d\"", p_tm->tm_min, p_tm->tm_sec);
		}
		else
		{
			snprintf(str_time_idle, sizeof(str_time_idle),
					 "%d\"", p_tm->tm_sec);
		}

		p_action_title = (p_users[i].current_action_title != NULL
							  ? p_users[i].current_action_title
							  : p_users[i].current_action);

		is_friend = user_friend_check(p_users[i].user_info.uid, &BBS_user_friend);
		if (is_friend < 0)
		{
			log_error("user_friend_check(uid=%d) error", p_users[i].user_info.uid);
			is_friend = 0;
		}

		moveto(4 + i, 1);

		prints("  %6d %c%s%*s %s%*s %s%*s %s%*s %s",
			   p_users[i].id + 1,
			   (is_friend ? '@' : ' '),
			   p_users[i].user_info.username,
			   BBS_username_max_len - str_length(p_users[i].user_info.username, 1),
			   "",
			   p_users[i].user_info.nickname,
			   BBS_nickname_max_len / 2 - str_length(p_users[i].user_info.nickname, 1),
			   "",
			   str_time_login,
			   8 - str_length(str_time_login, 1),
			   "",
			   str_time_idle,
			   6 - str_length(str_time_idle, 1),
			   "",
			   p_action_title);
	}

	return 0;
}


static int user_list_view_query_all(void *p_ctx, int page_id, int page_size, void *p_items,
									int *p_user_count, int *p_page_count)
{
	(void)p_ctx;
	return query_user_list(page_id, page_size, (USER_INFO *)p_items, p_user_count, p_page_count);
}

static int user_list_view_query_online(void *p_ctx, int page_id, int page_size, void *p_items,
									   int *p_user_count, int *p_page_count)
{
	(void)p_ctx;
	return query_user_online_list(page_id, page_size, (USER_ONLINE_INFO *)p_items, p_user_count, p_page_count);
}

static int user_list_view_draw_all(const void *p_items, int user_count, int start_index)
{
	(void)start_index;
	return user_list_draw_items((USER_INFO *)p_items, user_count);
}

static int user_list_view_draw_online(const void *p_items, int user_count, int start_index)
{
	(void)start_index;
	return user_online_list_draw_items((USER_ONLINE_INFO *)p_items, user_count);
}

static void user_list_view_view_all(const void *p_items, int selected_index)
{
	user_info_display(&((USER_INFO *)p_items)[selected_index]);
}

static void user_list_view_view_online(const void *p_items, int selected_index)
{
	user_info_display(&((USER_ONLINE_INFO *)p_items)[selected_index].user_info);
}

static int32_t user_list_view_uid_all(const void *p_items, int selected_index)
{
	return ((USER_INFO *)p_items)[selected_index].uid;
}

static int32_t user_list_view_uid_online(const void *p_items, int selected_index)
{
	return ((USER_ONLINE_INFO *)p_items)[selected_index].user_info.uid;
}

static const char *user_list_view_username_all(const void *p_items, int selected_index)
{
	return ((const USER_INFO *)p_items)[selected_index].username;
}

static const char *user_list_view_username_online(const void *p_items, int selected_index)
{
	return ((const USER_ONLINE_INFO *)p_items)[selected_index].user_info.username;
}

static int user_list_view_search(void *p_ctx)
{
	(void)p_ctx;
	return user_list_search();
}

static const USER_LIST_VIEW user_list_view_all = {
	"[已注册用户]",
	USER_LIST_LAYOUT_REGISTERED,
	USER_LIST_VIEW_FLAG_SEARCH | USER_LIST_VIEW_FLAG_REFRESH,
	"USER_LIST",
	user_list_view_query_all,
	user_list_view_draw_all,
	user_list_view_view_all,
	user_list_view_uid_all,
	user_list_view_username_all,
	user_list_view_search,
	NULL,
};

static const USER_LIST_VIEW user_list_view_online = {
	"[线上使用者]",
	USER_LIST_LAYOUT_ONLINE,
	USER_LIST_VIEW_FLAG_SEARCH | USER_LIST_VIEW_FLAG_REFRESH,
	"USER_ONLINE",
	user_list_view_query_online,
	user_list_view_draw_online,
	user_list_view_view_online,
	user_list_view_uid_online,
	user_list_view_username_online,
	user_list_view_search,
	NULL,
};

int user_list_display(int online_user)
{
	if (user_friend_load_if_needed(BBS_priv.uid, &BBS_user_friend) < 0)
	{
		log_error("user_friend_load_if_needed(uid=%d) error", BBS_priv.uid);
		return -2;
	}

	if (online_user)
	{
		USER_ONLINE_INFO online_users[SCREEN_LIST_ROWS_MAX];

		return user_list_view_display(&user_list_view_online, NULL, online_users);
	}
	else
	{
		USER_INFO users[SCREEN_LIST_ROWS_MAX];

		return user_list_view_display(&user_list_view_all, NULL, users);
	}
}

int user_list_search_select(int32_t *p_uid, char *p_username, size_t username_size)
{
	const int users_per_line = 5;
	const int max_user_lines = 20;
	const int max_user_cnt = users_per_line * max_user_lines + 1;

	char username[BBS_username_max_len + 1];
	int32_t uid_list[max_user_cnt];
	char username_list[max_user_cnt][BBS_username_max_len + 1];
	int ret;
	int i;
	int ok;
	int ch;

	if (p_uid == NULL || p_username == NULL || username_size == 0)
	{
		log_error("NULL pointer error");
		return -1;
	}

	*p_uid = 0;
	p_username[0] = '\0';
	username[0] = '\0';

	clearscr();

	while (!SYS_server_exit)
	{
		clrline(3, screen_rows);
		get_data(2, 1, "查找谁: ", username, sizeof(username), BBS_username_max_len);

		if (username[0] == '\0')
		{
			return 0;
		}

		// Verify format
		for (i = 0, ok = 1; ok && username[i] != '\0'; i++)
		{
			if (!(isalpha((unsigned char)username[i]) || (i > 0 && (isdigit((unsigned char)username[i]) || username[i] == '_'))))
			{
				ok = 0;
			}
		}
		if (ok && i > BBS_username_max_len)
		{
			ok = 0;
		}
		if (!ok)
		{
			moveto(3, 1);
			clrtoeol();
			prints("用户名格式非法");
			press_any_key();
			continue;
		}

		clrline(3, screen_rows);

		ret = query_user_info_by_username(username, max_user_cnt, uid_list, username_list);

		if (ret < 0)
		{
			log_error("query_user_info_by_username(%s) error", username);
			return -1;
		}
		else if (ret > 1)
		{
			for (i = 0; i < MIN(ret, users_per_line * max_user_lines); i++)
			{
				moveto(4 + i / users_per_line, 3 + i % users_per_line * (BBS_username_max_len + 3));
				prints("%s", username_list[i]);
			}
			moveto(screen_rows, 1);
			if (ret > users_per_line * max_user_lines)
			{
				prints("还有更多...");
			}

			moveto(3, 1);
			prints("存在多个匹配的用户，按\033[1;33mEnter\033[m精确查找");
			iflush();

			ch = igetch_t(BBS_max_user_idle_time);
			switch (ch)
			{
			case KEY_NULL:
			case KEY_TIMEOUT:
				return -1;
			case KEY_ESC:
				return 0;
			case CR:
				ret = (strcasecmp(username_list[0], username) == 0 ? 1 : 0);
				break;
			default:
				i = (int)strnlen(username, sizeof(username) - 1);
				if (i + 1 <= BBS_username_max_len && (isalnum(ch) || ch == '_'))
				{
					username[i] = (char)ch;
					username[i + 1] = '\0';
				}
				continue;
			}
		}

		clrline(3, screen_rows);
		if (ret == 0)
		{
			moveto(3, 1);
			prints("没有找到符合条件的用户");
			press_any_key();
			return 0;
		}
		else // ret == 1
		{
			*p_uid = uid_list[0];
			snprintf(p_username, username_size, "%s", username_list[0]);
			return 1;
		}
	}

	return 0;
}

int user_list_search(void)
{
	int32_t uid = 0;
	char username[BBS_username_max_len + 1];
	USER_INFO user_info;
	char user_intro[BBS_user_intro_max_len + 1];
	int ret;

	ret = user_list_search_select(&uid, username, sizeof(username));
	if (ret != 1)
	{
		return ret;
	}

	if (query_user_info_by_uid(uid, &user_info, user_intro, sizeof(user_intro)) <= 0)
	{
		log_error("query_user_info_by_uid(uid=%d) error", uid);
		return -2;
	}
	else if (user_info_display(&user_info) < 0)
	{
		log_error("user_info_display(uid=%d) error", uid);
		return -3;
	}

	return 1;
}
