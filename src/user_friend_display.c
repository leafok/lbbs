/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * user_friend_display
 *   - user interactive list of friends
 *
 * Copyright (C) 2004-2005, 2025-2027  Ling YE <leaflet@leafok.com>
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "common.h"
#include "io.h"
#include "log.h"
#include "screen.h"
#include "user_friend.h"
#include "user_friend_display.h"
#include "user_info_display.h"
#include "user_list.h"
#include "user_list_display.h"
#include "user_list_view.h"

static int user_friend_draw_items(USER_INFO *p_users, int user_count, int start_index)
{
	return user_list_view_draw_registered_items(p_users, user_count, start_index, 0, 0);
}

static int user_friend_view_query(void *p_ctx, int page_id, int page_size, void *p_items,
								  int *p_user_count, int *p_page_count)
{
	return query_friend_users((USER_FRIEND *)p_ctx, page_id, page_size, (USER_INFO *)p_items,
							  p_user_count, p_page_count);
}

static int user_friend_view_draw_items(const void *p_items, int user_count, int start_index)
{
	return user_friend_draw_items((USER_INFO *)p_items, user_count, start_index);
}

static void user_friend_view_view_user(const void *p_items, int selected_index)
{
	user_info_display(&((USER_INFO *)p_items)[selected_index]);
}

static int32_t user_friend_view_get_uid(const void *p_items, int selected_index)
{
	return ((USER_INFO *)p_items)[selected_index].uid;
}

static const char *user_friend_view_get_username(const void *p_items, int selected_index)
{
	return ((const USER_INFO *)p_items)[selected_index].username;
}

static int user_friend_view_search_select(void *p_ctx, int32_t *p_uid, char *p_username, size_t username_size)
{
	(void)p_ctx;
	return user_list_search_select(p_uid, p_username, username_size);
}

static int user_friend_view_filter_items(void *p_ctx, const char *prefix, int page_id, int page_size,
										 void *p_items, int *p_user_count, int *p_page_count)
{
	return query_friend_users_by_prefix((USER_FRIEND *)p_ctx, prefix, page_id, page_size,
										(USER_INFO *)p_items, p_user_count, p_page_count);
}

static const USER_LIST_VIEW user_friend_view = {
	"[我的好友]",
	USER_LIST_LAYOUT_REGISTERED,
	USER_LIST_VIEW_FLAG_SEARCH | USER_LIST_VIEW_FLAG_ADD_BY_SEARCH,
	"USER_FRIEND",
	user_friend_view_query,
	user_friend_view_draw_items,
	user_friend_view_view_user,
	user_friend_view_get_uid,
	user_friend_view_get_username,
	NULL,
	user_friend_view_search_select,
	user_friend_view_filter_items,
};

int user_friend_display(USER_FRIEND *p_friend)
{
	USER_INFO users[SCREEN_LIST_ROWS_MAX];

	if (p_friend == NULL)
	{
		log_error("NULL pointer error");
		return -1;
	}


	return user_list_view_display(&user_friend_view, p_friend, users);
}
