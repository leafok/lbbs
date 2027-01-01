/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * user_list_view
 *   - shared view engine for user, online-user and friend lists
 *
 * Copyright (C) 2004-2005, 2025-2027  Ling YE <leaflet@leafok.com>
 */

#ifndef _USER_LIST_VIEW_H_
#define _USER_LIST_VIEW_H_

#include "user_list.h"
#include <stdint.h>

enum user_list_view_layout_t
{
	USER_LIST_LAYOUT_REGISTERED = 0,
	USER_LIST_LAYOUT_ONLINE,
};

enum user_list_view_flags_t
{
	USER_LIST_VIEW_FLAG_SEARCH = 1u << 0,
	USER_LIST_VIEW_FLAG_REFRESH = 1u << 1,
	USER_LIST_VIEW_FLAG_ADD_BY_SEARCH = 1u << 2,
};

enum select_cmd_t
{
	EXIT_LIST = 0,
	VIEW_USER,
	CHANGE_PAGE,
	REDRAW_SCREEN,
	REFRESH_LIST,
	SHOW_HELP,
	SEARCH_USER,
	COMPOSE_MAIL,
	ADD_FRIEND,
	DEL_FRIEND,
};

struct user_list_view_t
{
	const char *title;
	enum user_list_view_layout_t layout;
	unsigned int flags;
	const char *online_action;
	int (*query)(void *p_ctx, int page_id, int page_size, void *p_items,
				 int *p_user_count, int *p_page_count);
	int (*draw_items)(const void *p_items, int user_count, int start_index);
	void (*view_user)(const void *p_items, int selected_index);
	int32_t (*get_uid)(const void *p_items, int selected_index);
	const char *(*get_username)(const void *p_items, int selected_index);
	int (*search)(void *p_ctx);
	int (*search_select)(void *p_ctx, int32_t *p_uid, char *p_username, size_t username_size);
	int (*filter_items)(void *p_ctx, const char *prefix, int page_id, int page_size, void *p_items,
						int *p_user_count, int *p_page_count);
};
typedef struct user_list_view_t USER_LIST_VIEW;

extern int user_list_view_draw_screen(const char *title, enum user_list_view_layout_t layout, unsigned int flags);
extern int user_list_view_draw_registered_items(const USER_INFO *p_users, int user_count,
												int start_index, int number_by_id, int show_friend_mark);
extern enum select_cmd_t user_list_view_select(unsigned int flags, int total_page, int item_count,
											   int *p_page_id, int *p_selected_index);
extern int user_list_view_display(const USER_LIST_VIEW *p_view, void *p_ctx, void *p_items);

#endif //_USER_LIST_VIEW_H_
