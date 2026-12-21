/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * user_list_view
 *   - shared view engine for user, online-user and friend lists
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
#include "user_info_display.h"
#include "user_list.h"
#include "user_list_view.h"
#include <string.h>
#include <time.h>
#include <sys/param.h>

int user_list_view_draw_screen(const char *title, enum user_list_view_layout_t layout, unsigned int flags)
{
	clearscr();
	show_top(title, BBS_name, "");
	moveto(2, 0);
	prints("返回[\033[1;32m←\033[0;37m,\033[1;32mESC\033[0;37m] 选择[\033[1;32m↑\033[0;37m,\033[1;32m↓\033[0;37m] "
		   "查看[\033[1;32m→\033[0;37m,\033[1;32mENTER\033[0;37m] ");
	if (flags & USER_LIST_VIEW_FLAG_SEARCH)
	{
		prints("查找[\033[1;32ms\033[0;37m] ");
	}
	prints("写信[\033[1;32mCtrl-P\033[0;37m] 帮助[\033[1;32mh\033[0;37m]\033[m");
	moveto(3, 0);

	if (layout == USER_LIST_LAYOUT_ONLINE)
	{
		prints("\033[44;37m \033[1;37m 编  号  用户名       昵称                 在线时长 空闲   最后活动            \033[m");
	}
	else
	{
		prints("\033[44;37m \033[1;37m 编  号  用户名       昵称                 上次登陆距今                        \033[m");
	}

	return 0;
}

int user_list_view_draw_registered_items(const USER_INFO *p_users, int user_count,
										 int start_index, int number_by_id)
{
	char str_time_login[LINE_BUFFER_LEN];
	time_t tm_now;
	time_t tm_duration;
	struct tm *p_tm;
	int i;

	clrline(4, screen_rows - 1);

	time(&tm_now);

	for (i = 0; i < user_count; i++)
	{
		tm_duration = tm_now - p_users[i].last_login_dt;
		p_tm = gmtime(&tm_duration);
		if (p_tm == NULL)
		{
			log_error("Invalid time duration");
			str_time_login[0] = '\0';
		}
		else if (p_tm->tm_year > 70)
		{
			snprintf(str_time_login, sizeof(str_time_login),
					 "%d年%d天", p_tm->tm_year - 70, p_tm->tm_yday);
		}
		else if (p_tm->tm_yday > 0)
		{
			snprintf(str_time_login, sizeof(str_time_login),
					 "%d天", p_tm->tm_yday);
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

		moveto(4 + i, 1);

		prints("  %6d  %s%*s %s%*s %s",
			   (number_by_id ? p_users[i].id + 1 : start_index + i + 1),
			   p_users[i].username,
			   BBS_username_max_len - str_length(p_users[i].username, 1),
			   "",
			   p_users[i].nickname,
			   BBS_nickname_max_len / 2 - str_length(p_users[i].nickname, 1),
			   "",
			   str_time_login);
	}

	return 0;
}

enum select_cmd_t user_list_view_select(unsigned int flags, int total_page, int item_count,
										int *p_page_id, int *p_selected_index)
{
	int old_page_id = *p_page_id;
	int old_selected_index = *p_selected_index;
	int ch;

	if (item_count > 0 && *p_selected_index >= 0)
	{
		moveto(4 + *p_selected_index, 1);
		outc('>');
		iflush();
	}

	while (!SYS_server_exit)
	{
		ch = igetch(100);

		if (ch != KEY_NULL && ch != KEY_TIMEOUT)
		{
			BBS_last_access_tm = time(NULL);

			// Refresh current action
			if (user_online_update(NULL) < 0)
			{
				log_error("user_online_update(NULL) error");
			}
		}

		switch (ch)
		{
		case KEY_NULL: // broken pipe
			log_debug("KEY_NULL");
		case KEY_ESC:
		case KEY_LEFT:
			return EXIT_LIST; // exit list
		case KEY_TIMEOUT:
			if (time(NULL) - BBS_last_access_tm >= BBS_max_user_idle_time)
			{
				log_debug("User input timeout");
				return EXIT_LIST; // exit list
			}
			continue;
		case CR:
		case KEY_RIGHT:
			if (item_count > 0)
			{
				return VIEW_USER;
			}
			break;
		case KEY_HOME:
			*p_page_id = 0;
		case 'P':
		case KEY_PGUP:
			*p_selected_index = 0;
		case 'k':
		case KEY_UP:
			if (*p_selected_index <= 0)
			{
				if (*p_page_id > 0)
				{
					(*p_page_id)--;
					*p_selected_index = screen_list_rows() - 1;
				}
				else if (ch == KEY_UP || ch == 'k') // Rotate to the tail of list
				{
					if (total_page > 0)
					{
						*p_page_id = total_page - 1;
					}
					if (item_count > 0)
					{
						*p_selected_index = item_count - 1;
					}
				}
			}
			else
			{
				(*p_selected_index)--;
			}
			break;
		case '$':
		case KEY_END:
			if (total_page > 0)
			{
				*p_page_id = total_page - 1;
			}
		case 'N':
		case KEY_PGDN:
			if (item_count > 0)
			{
				*p_selected_index = item_count - 1;
			}
		case 'j':
		case KEY_DOWN:
			if (*p_selected_index + 1 >= item_count) // next page
			{
				if (*p_page_id + 1 < total_page)
				{
					(*p_page_id)++;
					*p_selected_index = 0;
				}
				else if (ch == KEY_DOWN || ch == 'j') // Rotate to the head of list
				{
					*p_page_id = 0;
					*p_selected_index = 0;
				}
			}
			else
			{
				(*p_selected_index)++;
			}
			break;
		case 's':
			if (flags & USER_LIST_VIEW_FLAG_SEARCH)
			{
				return SEARCH_USER;
			}
			break;
		case Ctrl('P'):
			if (item_count > 0)
			{
				return COMPOSE_MAIL;
			}
			break;
		case KEY_F5:
			if (flags & USER_LIST_VIEW_FLAG_REFRESH)
			{
				return REFRESH_LIST;
			}
			break;
		case 'h':
			return SHOW_HELP;
		case KEY_RESIZE:
			return REDRAW_SCREEN;
		default:
			break;
		}

		if (old_page_id != *p_page_id)
		{
			return CHANGE_PAGE;
		}

		if (item_count > 0 && old_selected_index != *p_selected_index)
		{
			if (old_selected_index >= 0)
			{
				moveto(4 + old_selected_index, 1);
				outc(' ');
			}
			if (*p_selected_index >= 0)
			{
				moveto(4 + *p_selected_index, 1);
				outc('>');
			}
			iflush();

			old_selected_index = *p_selected_index;
		}
	}

	return EXIT_LIST;
}

static int user_list_view_query_page(const USER_LIST_VIEW *p_view, void *p_ctx, void *p_items,
									 int *p_page_id, int page_size, int *p_user_count, int *p_page_count)
{
	int ret;

	for (;;)
	{
		ret = p_view->query(p_ctx, *p_page_id, page_size, p_items, p_user_count, p_page_count);
		if (ret < 0 || *p_page_count <= 0 || *p_page_id < *p_page_count)
		{
			break;
		}
		// Removed unavailable entries may have shrunk the page count
		*p_page_id = *p_page_count - 1;
	}

	return ret;
}

int user_list_view_display(const USER_LIST_VIEW *p_view, void *p_ctx, void *p_items)
{
	char page_info_str[LINE_BUFFER_LEN];
	int user_count = 0;
	int page_count = 0;
	int page_size = screen_list_rows();
	int page_id = 0;
	int selected_index = 0;
	int pos;
	int ret = 0;

	if (p_view == NULL || p_view->query == NULL || p_view->draw_items == NULL ||
		p_view->view_user == NULL || p_view->get_uid == NULL || p_view->online_action == NULL)
	{
		log_error("NULL pointer error");
		return -1;
	}

	user_list_view_draw_screen(p_view->title, p_view->layout, p_view->flags);

	ret = user_list_view_query_page(p_view, p_ctx, p_items, &page_id, page_size, &user_count, &page_count);
	if (ret < 0)
	{
		log_error("user list query(page_id=%d) error", page_id);
		return -2;
	}

	if (user_count == 0) // empty list
	{
		selected_index = 0;
	}

	while (!SYS_server_exit)
	{
		// The window may have changed while a sub-screen (user info, help, search)
		// owned the display; re-derive the page grid around the selected user
		if (screen_list_rows() != page_size)
		{
			if (screen_wait_min_size() < 0)
			{
				return 0;
			}
			pos = page_id * page_size + selected_index;
			page_size = screen_list_rows();
			page_id = pos / page_size;
			selected_index = pos % page_size;
			ret = user_list_view_query_page(p_view, p_ctx, p_items, &page_id, page_size,
											&user_count, &page_count);
			if (ret < 0)
			{
				log_error("user list query(page_id=%d) error", page_id);
				return -2;
			}
			if (user_count == 0) // empty list
			{
				selected_index = 0;
			}
			else if (selected_index >= user_count)
			{
				selected_index = user_count - 1;
			}
		}

		ret = p_view->draw_items(p_items, user_count, page_id * page_size);
		if (ret < 0)
		{
			log_error("user list draw items(page_id=%d) error", page_id);
			return -3;
		}

		snprintf(page_info_str, sizeof(page_info_str),
				 "\033[33m[第\033[36m%d\033[33m/\033[36m%d\033[33m页]",
				 page_id + 1, MAX(page_count, 1));

		show_bottom(page_info_str);
		iflush();

		if (user_online_update(p_view->online_action) < 0)
		{
			log_error("user_online_update(%s) error", p_view->online_action);
		}

		ret = (int)user_list_view_select(p_view->flags, page_count, user_count, &page_id, &selected_index);
		switch (ret)
		{
		case EXIT_LIST:
			return 0;
		case REFRESH_LIST:
		case CHANGE_PAGE:
			ret = user_list_view_query_page(p_view, p_ctx, p_items, &page_id, page_size,
											&user_count, &page_count);
			if (ret < 0)
			{
				log_error("user list query(page_id=%d) error", page_id);
				return -2;
			}

			if (user_count == 0) // empty list
			{
				selected_index = 0;
			}
			else if (selected_index >= user_count)
			{
				selected_index = user_count - 1;
			}
			break;
		case REDRAW_SCREEN:
			if (screen_wait_min_size() < 0)
			{
				return 0;
			}
			user_list_view_draw_screen(p_view->title, p_view->layout, p_view->flags);
			// Keep the selected user at the same position in the new window-sized page grid
			pos = page_id * page_size + selected_index;
			page_size = screen_list_rows();
			page_id = pos / page_size;
			selected_index = pos % page_size;
			ret = user_list_view_query_page(p_view, p_ctx, p_items, &page_id, page_size,
											&user_count, &page_count);
			if (ret < 0)
			{
				log_error("user list query(page_id=%d) error", page_id);
				return -2;
			}
			if (user_count == 0) // empty list
			{
				selected_index = 0;
			}
			else if (selected_index >= user_count)
			{
				selected_index = user_count - 1;
			}
			break;
		case VIEW_USER:
			p_view->view_user(p_items, selected_index);
			user_list_view_draw_screen(p_view->title, p_view->layout, p_view->flags);
			break;
		case SEARCH_USER:
			if (p_view->search != NULL)
			{
				if (p_view->search(p_ctx) < 0)
				{
					log_error("user list search() error");
				}
				user_list_view_draw_screen(p_view->title, p_view->layout, p_view->flags);
			}
			break;
		case COMPOSE_MAIL:
		{
			int32_t uid = p_view->get_uid(p_items, selected_index);

			if (mail_compose_to_user(uid) < 0)
			{
				log_error("mail_compose_to_user(uid=%d) error", uid);
			}
			user_list_view_draw_screen(p_view->title, p_view->layout, p_view->flags);
			break;
		}
		case SHOW_HELP:
			// Display help information
			display_file(DATA_USER_HELP, 1);
			user_list_view_draw_screen(p_view->title, p_view->layout, p_view->flags);
			break;
		default:
			log_error("Unknown command %d", ret);
		}
	}

	return 0;
}
