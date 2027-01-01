/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * user_list_display
 *   - user interactive list of (online) users
 *
 * Copyright (C) 2004-2005, 2025-2027  Ling YE <leaflet@leafok.com>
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

static int user_list_view_filter_all(void *p_ctx, const char *prefix, int page_id, int page_size,
									 void *p_items, int *p_user_count, int *p_page_count)
{
	(void)p_ctx;
	return query_user_list_by_prefix(prefix, page_id, page_size, (USER_INFO *)p_items,
									 p_user_count, p_page_count);
}

static int user_list_view_filter_online(void *p_ctx, const char *prefix, int page_id, int page_size,
										void *p_items, int *p_user_count, int *p_page_count)
{
	(void)p_ctx;
	return query_user_online_list_by_prefix(prefix, page_id, page_size, (USER_ONLINE_INFO *)p_items,
											 p_user_count, p_page_count);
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
	user_list_view_filter_all,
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
	user_list_view_filter_online,
};

int user_list_display(int online_user)
{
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

static const char USER_SEARCH_PROMPT[] = "查找谁: ";

typedef struct _user_list_search_ctx_t
{
	int32_t uid;
	char username[BBS_username_max_len + 1];
	int selected;
	int error;
} USER_LIST_SEARCH_CTX;

static int user_list_search_input_handler(char *buffer, int key, void *p_ctx)
{
	const int users_per_line = 5;
	const int max_user_lines = 20;
	const int max_user_cnt = users_per_line * max_user_lines + 1;

	USER_LIST_SEARCH_CTX *p_search = (USER_LIST_SEARCH_CTX *)p_ctx;
	int32_t uid_list[max_user_cnt];
	char username_list[max_user_cnt][BBS_username_max_len + 1];
	int ret;
	int i;
	int ok;
	int selected = 0;

	if (key == KEY_ESC || key == Ctrl('C'))
	{
		return 0;
	}

	clrline(3, screen_rows);

	// Verify format
	for (i = 0, ok = 1; ok && buffer[i] != '\0'; i++)
	{
		if (!(isalpha((unsigned char)buffer[i]) || (i > 0 && (isdigit((unsigned char)buffer[i]) || buffer[i] == '_'))))
		{
			ok = 0;
		}
	}
	if (ok && i > BBS_username_max_len)
	{
		ok = 0;
	}

	if (buffer[0] == '\0')
	{
		// No input yet
		if (key == CR)
		{
			moveto(3, 1);
			prints("请输入用户名或前缀");
		}
	}
	else if (!ok)
	{
		moveto(3, 1);
		prints("用户名格式非法");
	}
	else
	{
		ret = query_user_info_by_username(buffer, max_user_cnt, uid_list, username_list);

		if (ret < 0)
		{
			log_error("query_user_info_by_username(%s) error", buffer);
			p_search->error = -1;
			return 0;
		}
		else if (ret == 0)
		{
			moveto(3, 1);
			prints("没有找到符合条件的用户");
		}
		else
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
			if (ret > 1)
			{
				prints("存在多个匹配的用户，请继续输入或按\033[1;33mEnter\033[m选择");
			}
			else
			{
				if (key == CR)
				{
					p_search->uid = uid_list[0];
					snprintf(p_search->username, sizeof(p_search->username), "%s", username_list[0]);
					p_search->selected = 1;
					selected = 1;
				}
				else
				{
					prints("匹配到用户: %s，按\033[1;33mEnter\033[m选择", username_list[0]);
				}
			}
		}
	}

	moveto(2, 1 + str_length(USER_SEARCH_PROMPT, 1) + str_length(buffer, 1));
	iflush();
	return (selected ? 0 : 1);
}

int user_list_search_select(int32_t *p_uid, char *p_username, size_t username_size)
{
	char username[BBS_username_max_len + 1];
	USER_LIST_SEARCH_CTX search_ctx;
	int len;

	if (p_uid == NULL || p_username == NULL || username_size == 0)
	{
		log_error("NULL pointer error");
		return -1;
	}

	*p_uid = 0;
	p_username[0] = '\0';
	username[0] = '\0';
	memset(&search_ctx, 0, sizeof(search_ctx));

	clearscr();
	moveto(2, 1);
	prints("%s", USER_SEARCH_PROMPT);
	iflush();

	len = str_input_ex(username, sizeof(username), DOECHO, user_list_search_input_handler, &search_ctx);
	if (len < 0 || search_ctx.error < 0)
	{
		return -1;
	}

	if (search_ctx.selected)
	{
		*p_uid = search_ctx.uid;
		snprintf(p_username, username_size, "%s", search_ctx.username);
		clrline(3, screen_rows);
		return 1;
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
