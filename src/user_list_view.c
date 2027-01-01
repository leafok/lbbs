/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * user_list_view
 *   - shared view engine for user, online-user and friend lists
 *
 * Copyright (C) 2004-2005, 2025-2027  Ling YE <leaflet@leafok.com>
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "common.h"
#include "ctype.h"
#include "io.h"
#include "log.h"
#include "login.h"
#include "mail.h"
#include "screen.h"
#include "str_process.h"
#include "user_friend.h"
#include "user_info_display.h"
#include "user_priv.h"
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
	prints("离开[\033[1;32m←\033[0;37m,\033[1;32me\033[0;37m] 寄信[\033[1;32mm\033[0;37m] "
		   "加,减朋友[\033[1;32mo\033[0;37m,\033[1;32md\033[0;37m] 看说明档[\033[1;32m→\033[0;37m,\033[1;32mr\033[0;37m] "
		   "选择[\033[1;32m↑\033[0;37m,\033[1;32m↓\033[0;37m] ");
	if (flags & USER_LIST_VIEW_FLAG_SEARCH)
	{
		prints("查找[\033[1;32m/\033[0;37m] ");
	}
	prints("求救[\033[1;32mh\033[0;37m]\033[m");
	moveto(3, 0);

	if (layout == USER_LIST_LAYOUT_ONLINE)
	{
		prints("\033[44;37m \033[1;37m 编  号  用户名       昵称                 在线时长 空闲   最后活动            \033[m");
	}
	else
	{
		prints("\033[44;37m \033[1;37m 编  号  用户名       昵称                 上次登陆距今    最后活动            \033[m");
	}

	return 0;
}

int user_list_view_draw_registered_items(const USER_INFO *p_users, int user_count,
										 int start_index, int number_by_id, int show_friend_mark)
{
	char str_time_login[LINE_BUFFER_LEN];
	char str_activity[LINE_BUFFER_LEN];
	USER_ONLINE_INFO online_info;
	const char *activity;
	time_t tm_now;
	time_t tm_duration;
	struct tm *p_tm;
	int online_count;
	int is_friend;
	int eol;
	int activity_len;
	int len;
	int online_ret;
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

		is_friend = 0;
		if (show_friend_mark)
		{
			is_friend = user_friend_check(p_users[i].uid, &BBS_user_friend);
			if (is_friend < 0)
			{
				log_error("user_friend_check(uid=%d) error", p_users[i].uid);
				is_friend = 0;
			}
		}

		str_activity[0] = '\0';
		online_count = 1;
		online_ret = query_user_online_info_by_uid(p_users[i].uid, &online_info, &online_count, 0);
		if (online_ret < 0)
		{
			log_error("query_user_online_info_by_uid(uid=%d) error", p_users[i].uid);
		}
		else if (online_ret > 0 && online_count > 0)
		{
			activity = (online_info.current_action_title != NULL
							? online_info.current_action_title
							: online_info.current_action);
			snprintf(str_activity, sizeof(str_activity), "%s", activity);
			len = split_line(str_activity, 20, &eol, &activity_len, 1);
			if (str_activity[len] != '\0')
			{
				str_activity[len] = '\0';
			}
		}

		moveto(4 + i, 1);

		prints("  %6d %c%s%*s %s%*s %s%*s %s",
			   (number_by_id ? p_users[i].id + 1 : start_index + i + 1),
			   (is_friend ? '@' : ' '),
			   p_users[i].username,
			   BBS_username_max_len - str_length(p_users[i].username, 1),
			   "",
			   p_users[i].nickname,
			   BBS_nickname_max_len / 2 - str_length(p_users[i].nickname, 1),
			   "",
			   str_time_login,
			   MAX(0, 16 - str_length(str_time_login, 1)),
			   "",
			   str_activity);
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
		case 'e':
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
		case 'r':
			if (item_count > 0)
			{
				return VIEW_USER;
			}
			break;
		case KEY_HOME:
			*p_page_id = 0;
		case 'P':
		case Ctrl('B'):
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
		case Ctrl('F'):
		case ' ':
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
		case 'a':
		case 'o':
			if (item_count > 0 || (flags & USER_LIST_VIEW_FLAG_ADD_BY_SEARCH))
			{
				return ADD_FRIEND;
			}
			break;
		case 'd':
			if (item_count > 0)
			{
				return DEL_FRIEND;
			}
			break;
		case 's':
		case '/':
			if (flags & USER_LIST_VIEW_FLAG_SEARCH)
			{
				return SEARCH_USER;
			}
			break;
		case Ctrl('P'):
		case 'm':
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

static void user_list_view_show_notice(const USER_LIST_VIEW *p_view, const char *msg)
{
	moveto(1, 0);
	clrtoeol();
	prints("%s", msg);
	press_any_key();
	user_list_view_draw_screen(p_view->title, p_view->layout, p_view->flags);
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

static const char USER_LIST_SEARCH_PROMPT[] = "查找谁: ";

typedef struct _user_list_view_search_ctx_t
{
	const USER_LIST_VIEW *p_view;
	void *p_ctx;
	void *p_items;
	int page_size;
	int base_page_id;
	int base_selected_index;
	int view_selected;
	int view_index;
	int error;
} USER_LIST_VIEW_SEARCH_CTX;

static void user_list_view_show_page_info(int page_id, int page_count)
{
	char page_info_str[LINE_BUFFER_LEN];

	snprintf(page_info_str, sizeof(page_info_str),
			 "\033[33m[第\033[36m%d\033[33m/\033[36m%d\033[33m页]",
			 page_id + 1, MAX(page_count, 1));
	show_bottom(page_info_str);
}

static int user_list_view_search_handler(char *buffer, int key, void *p_ctx)
{
	USER_LIST_VIEW_SEARCH_CTX *p_search = (USER_LIST_VIEW_SEARCH_CTX *)p_ctx;
	int user_count = 0;
	int page_count = 0;
	int valid;
	int ret;
	int i;

	if (key == KEY_ESC || key == Ctrl('C') || (key == CR && buffer[0] == '\0'))
	{
		return 0;
	}

	valid = (buffer[0] != '\0');
	for (i = 0; valid && buffer[i] != '\0'; i++)
	{
		if (!(isalpha((unsigned char)buffer[i]) ||
			  (i > 0 && (isdigit((unsigned char)buffer[i]) || buffer[i] == '_'))))
		{
			valid = 0;
		}
	}
	if (valid && i > BBS_username_max_len)
	{
		valid = 0;
	}

	if (buffer[0] == '\0')
	{
		ret = p_search->p_view->query(p_search->p_ctx, p_search->base_page_id, p_search->page_size,
									  p_search->p_items, &user_count, &page_count);
		if (ret < 0)
		{
			log_error("user list query(page_id=%d) error", p_search->base_page_id);
			p_search->error = -1;
			return 0;
		}

		p_search->p_view->draw_items(p_search->p_items, user_count,
									 p_search->base_page_id * p_search->page_size);
		if (user_count > 0 && p_search->base_selected_index >= 0 &&
			p_search->base_selected_index < user_count)
		{
			moveto(4 + p_search->base_selected_index, 1);
			outc('>');
		}
		user_list_view_show_page_info(p_search->base_page_id, page_count);
	}
	else if (!valid)
	{
		p_search->p_view->draw_items(p_search->p_items, 0, 0);
		user_list_view_show_page_info(0, 0);
	}
	else if (p_search->p_view->filter_items != NULL)
	{
		ret = p_search->p_view->filter_items(p_search->p_ctx, buffer, 0, p_search->page_size,
											 p_search->p_items, &user_count, &page_count);
		if (ret < 0)
		{
			log_error("user list filter_items(prefix=%s) error", buffer);
			p_search->error = -1;
			return 0;
		}

		p_search->p_view->draw_items(p_search->p_items, user_count, 0);
		if (user_count > 0)
		{
			moveto(4, 1);
			outc('>');
		}
		user_list_view_show_page_info(0, page_count);

		if (key == CR && user_count > 0)
		{
			p_search->view_selected = 1;
			p_search->view_index = 0;
			moveto(2, 1 + str_length(USER_LIST_SEARCH_PROMPT, 1) + str_length(buffer, 1));
			iflush();
			return 0;
		}
	}

	moveto(2, 1 + str_length(USER_LIST_SEARCH_PROMPT, 1) + str_length(buffer, 1));
	iflush();
	return 1;
}

static int user_list_view_search_inline(const USER_LIST_VIEW *p_view, void *p_ctx, void *p_items,
										int page_size, int base_page_id, int base_selected_index,
										int *p_view_selected, int *p_view_index)
{
	USER_LIST_VIEW_SEARCH_CTX search_ctx;
	char prefix[BBS_username_max_len + 1];
	int len;

	memset(&search_ctx, 0, sizeof(search_ctx));
	search_ctx.p_view = p_view;
	search_ctx.p_ctx = p_ctx;
	search_ctx.p_items = p_items;
	search_ctx.page_size = page_size;
	search_ctx.base_page_id = base_page_id;
	search_ctx.base_selected_index = base_selected_index;
	*p_view_selected = 0;
	*p_view_index = 0;

	moveto(2, 0);
	clrtoeol();
	moveto(2, 1);
	prints("%s", USER_LIST_SEARCH_PROMPT);
	iflush();

	len = str_input_ex(prefix, sizeof(prefix), DOECHO, user_list_view_search_handler, &search_ctx);
	if (len < 0 || search_ctx.error < 0)
	{
		return -1;
	}

	*p_view_selected = search_ctx.view_selected;
	*p_view_index = search_ctx.view_index;
	return 0;
}

int user_list_view_display(const USER_LIST_VIEW *p_view, void *p_ctx, void *p_items)
{
	int user_count = 0;
	int page_count = 0;
	int page_size = screen_list_rows();
	int page_id = 0;
	int selected_index = 0;
	int pos;
	int ret = 0;

	if (p_view == NULL || p_view->query == NULL || p_view->draw_items == NULL ||
		p_view->view_user == NULL || p_view->get_uid == NULL || p_view->get_username == NULL ||
		p_view->online_action == NULL)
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

		user_list_view_show_page_info(page_id, page_count);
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
			if (p_view->filter_items != NULL)
			{
				int view_selected = 0;
				int view_index = 0;

				if (user_list_view_search_inline(p_view, p_ctx, p_items, page_size,
												 page_id, selected_index,
												 &view_selected, &view_index) < 0)
				{
					log_error("user list search() error");
					return -2;
				}
				if (view_selected)
				{
					p_view->view_user(p_items, view_index);
				}
				user_list_view_draw_screen(p_view->title, p_view->layout, p_view->flags);
				ret = user_list_view_query_page(p_view, p_ctx, p_items, &page_id, page_size,
												&user_count, &page_count);
				if (ret < 0)
				{
					log_error("user list query(page_id=%d) error", page_id);
					return -2;
				}
				if (user_count == 0)
				{
					selected_index = 0;
				}
				else if (selected_index >= user_count)
				{
					selected_index = user_count - 1;
				}
			}
			else if (p_view->search != NULL)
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
		case ADD_FRIEND:
		case DEL_FRIEND:
		{
			char confirm_buf[2] = "N";
			char confirm_prompt[BBS_username_max_len + 64];
			char target_username[BBS_username_max_len + 1];
			int32_t uid = 0;
			int friend_slots_used;
			int is_friend;
			int confirm_ret;
			int set_ret;
			int use_search = (ret == ADD_FRIEND && (p_view->flags & USER_LIST_VIEW_FLAG_ADD_BY_SEARCH));

			if (ret == ADD_FRIEND)
			{
				friend_slots_used = user_friend_slots_used(&BBS_user_friend);
				if (friend_slots_used < 0)
				{
					log_error("user_friend_slots_used() error");
					user_list_view_draw_screen(p_view->title, p_view->layout, p_view->flags);
					break;
				}
				if (friend_slots_used >= MAX_FRIEND_UID_BASE_CNT)
				{
					user_list_view_show_notice(p_view, "好友数量已达上限");
					break;
				}
			}

			if (use_search)
			{
				int search_ret;

				if (p_view->search_select == NULL)
				{
					log_error("user list search_select callback is NULL");
					user_list_view_draw_screen(p_view->title, p_view->layout, p_view->flags);
					break;
				}
				target_username[0] = '\0';
				search_ret = p_view->search_select(p_ctx, &uid, target_username, sizeof(target_username));
				if (search_ret <= 0)
				{
					if (search_ret < 0)
					{
						log_error("user list search_select() error");
					}
					user_list_view_draw_screen(p_view->title, p_view->layout, p_view->flags);
					break;
				}
				user_list_view_draw_screen(p_view->title, p_view->layout, p_view->flags);
				if (p_view->draw_items(p_items, user_count, page_id * page_size) < 0)
				{
					log_error("user list draw items(page_id=%d) error", page_id);
				}
			}
			else
			{
				uid = p_view->get_uid(p_items, selected_index);
				snprintf(target_username, sizeof(target_username), "%s",
						 p_view->get_username(p_items, selected_index));
			}

			if (ret == ADD_FRIEND && uid == BBS_priv.uid)
			{
				user_list_view_show_notice(p_view, "不能添加自己为好友");
				break;
			}

			is_friend = user_friend_check(uid, &BBS_user_friend);
			if (is_friend < 0)
			{
				log_error("user_friend_check(uid=%d) error", uid);
				user_list_view_draw_screen(p_view->title, p_view->layout, p_view->flags);
				break;
			}
			if (ret == ADD_FRIEND && is_friend)
			{
				user_list_view_show_notice(p_view, "该用户已经是您的好友");
				break;
			}
			if (ret == DEL_FRIEND && !is_friend)
			{
				user_list_view_show_notice(p_view, "该用户不是您的好友");
				break;
			}

			snprintf(confirm_prompt, sizeof(confirm_prompt),
					 (ret == ADD_FRIEND ? "确定添加 %s 为好友吗[y/N]? "
										: "确定删除好友 %s 吗[y/N]? "),
					 target_username);
			moveto(1, 0);
			clrtoeol();
			confirm_ret = get_data(1, 1, confirm_prompt, confirm_buf, sizeof(confirm_buf), 1);
			if (confirm_ret >= 0 && toupper((unsigned char)confirm_buf[0]) == 'Y')
			{
				set_ret = user_friend_set(uid, &BBS_user_friend, (ret == ADD_FRIEND ? 1 : 0));
				if (set_ret < 0)
				{
					log_error("user_friend_set(uid=%d, %d) error", uid, (ret == ADD_FRIEND ? 1 : 0));
				}
				else if (set_ret == USER_FRIEND_SET_LIMITED)
				{
					user_list_view_show_notice(p_view, "好友数量已达上限");
					break;
				}
				else if (set_ret == USER_FRIEND_SET_NO_CHANGE)
				{
					user_list_view_show_notice(p_view,
											   (ret == ADD_FRIEND ? "该用户已经是您的好友" : "该用户不是您的好友"));
					break;
				}
			}
			user_list_view_draw_screen(p_view->title, p_view->layout, p_view->flags);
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
