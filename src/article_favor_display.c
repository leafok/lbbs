/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * article_favor_display
 *   - user interactive feature to display favorite articles
 *
 * Copyright (C) 2004-2005, 2025-2027  Ling YE <leaflet@leafok.com>
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "article_favor_display.h"
#include "article_op.h"
#include "article_view_log.h"
#include "io.h"
#include "log.h"
#include "login.h"
#include "screen.h"
#include "str_process.h"
#include "section_list.h"
#include "section_list_display.h"
#include "user_priv.h"
#include <string.h>
#include <time.h>
#include <sys/param.h>

enum select_cmd_t
{
	EXIT_LIST = 0,
	LOCATE_ARTICLE,
	CHANGE_PAGE,
	REDRAW_SCREEN,
	SHOW_HELP,
	SWITCH_NAME,
	UNSET_FAVOR,
};

static int article_favor_draw_screen(int display_sname)
{
	clearscr();
	show_top("[主题收藏]", BBS_name, "");
	moveto(2, 0);
	prints("离开[\033[1;32m←\033[0;37m,\033[1;32me\033[0;37m] 选择[\033[1;32m↑\033[0;37m,\033[1;32m↓\033[0;37m] "
		   "定位[\033[1;32m→\033[0;37m,\033[1;32mr\033[0;37m] 移除[\033[1;32md\033[0;37m] "
		   "%s[\033[1;32mn\033[0;37m] 求助[\033[1;32mh\033[0;37m]\033[m",
		   (display_sname ? "用户名" : "版块名称"));
	moveto(3, 0);
	if (display_sname)
	{
		prints("\033[44;37m  \033[1;37m 编  号   版块名称             日  期  文章标题                               \033[m");
	}
	else
	{
		prints("\033[44;37m  \033[1;37m 编  号   发 布 者     日  期  文章标题                                       \033[m");
	}

	return 0;
}

// Query one screen-sized page: page rows are recomputed from the current window height
static int article_favor_query_page(ARTICLE_FAVOR *p_favor, int *p_page_id,
									const ARTICLE *p_articles[], char p_snames[][BBS_section_name_max_len + 1],
									int *p_article_count, int *p_page_count)
{
	int ret;

	for (;;)
	{
		ret = query_favor_articles(p_favor, *p_page_id, screen_list_rows(), p_articles, p_snames,
								   p_article_count, p_page_count);
		if (ret < 0 || *p_page_count <= 0 || *p_page_id < *p_page_count)
		{
			break;
		}
		// Invalid favorites removed by the query may have shrunk the page count
		*p_page_id = *p_page_count - 1;
	}

	return ret;
}

static int article_favor_draw_items(const ARTICLE *p_articles[], char p_snames[][BBS_section_name_max_len + 1],
									int article_count, int display_sname)
{
	char str_time[LINE_BUFFER_LEN];
	struct tm tm_sub;
	char title_f[BBS_article_title_max_len + 1];
	int title_f_len;
	int eol;
	int len;
	int i;
	char article_flag;
	int is_viewed;
	time_t tm_now;

	time(&tm_now);

	clrline(4, screen_rows - 1);

	for (i = 0; i < article_count; i++)
	{
		if (p_articles[i]->uid == BBS_priv.uid)
		{
			is_viewed = 1;
		}
		else
		{
			is_viewed = article_view_log_is_viewed(p_articles[i]->aid, &BBS_article_view_log);
			if (is_viewed < 0)
			{
				log_error("article_view_log_is_viewed(aid=%d) error", p_articles[i]->aid);
				is_viewed = 0;
			}
		}

		if (article_excerption_of(p_articles[i]))
		{
			article_flag = (is_viewed ? 'm' : 'M');
		}
		else if (p_articles[i]->lock && is_viewed)
		{
			article_flag = 'x';
		}
		else
		{
			article_flag = (is_viewed ? ' ' : 'N');
		}

		localtime_r(&p_articles[i]->sub_dt, &tm_sub);
		if (tm_now - p_articles[i]->sub_dt < 3600 * 24 * 365)
		{
			strftime(str_time, sizeof(str_time), "%b %e ", &tm_sub);
		}
		else
		{
			strftime(str_time, sizeof(str_time), "%m/%Y", &tm_sub);
		}

		strncpy(title_f, (p_articles[i]->tid == 0 ? "● " : ""), sizeof(title_f) - 1);
		title_f[sizeof(title_f) - 1] = '\0';
		strncat(title_f, (p_articles[i]->transship ? "[转载]" : ""), sizeof(title_f) - 1 - strnlen(title_f, sizeof(title_f)));
		strncat(title_f, p_articles[i]->title, sizeof(title_f) - 1 - strnlen(title_f, sizeof(title_f)));

		len = split_line(title_f, 59 - (display_sname ? BBS_section_name_max_len : BBS_username_max_len), &eol, &title_f_len, 1);
		if (title_f[len] != '\0')
		{
			title_f[len] = '\0';
		}

		moveto(4 + i, 1);

		prints("  %7d %c %s%*s %s%c%s",
			   p_articles[i]->aid,
			   article_flag,
			   (display_sname ? p_snames[i] : p_articles[i]->username),
			   (display_sname
					? BBS_section_name_max_len - str_length(p_snames[i], 1)
					: BBS_username_max_len - str_length(p_articles[i]->username, 1)),
			   "",
			   str_time,
			   (p_articles[i]->attachment_count > 0 ? '@' : ' '),
			   title_f);
	}

	return 0;
}

static enum select_cmd_t article_favor_select(int total_page, int item_count, int *p_page_id, int *p_selected_index)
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
		case 'n':
			return SWITCH_NAME;
		case '-':
		case 'd':
			if (item_count > 0)
			{
				return UNSET_FAVOR;
			}
			break;
		case CR:
		case KEY_RIGHT:
		case 'r':
			if (item_count > 0)
			{
				return LOCATE_ARTICLE;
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

int article_favor_display(ARTICLE_FAVOR *p_favor)
{
	static int display_sname = 0;

	char page_info_str[LINE_BUFFER_LEN];
	char snames[SCREEN_LIST_ROWS_MAX][BBS_section_name_max_len + 1];
	const ARTICLE *p_articles[SCREEN_LIST_ROWS_MAX];
	int article_count;
	int page_count;
	int page_size = screen_list_rows();
	int page_id = 0;
	int selected_index = 0;
	int pos;
	int ret;

	if (p_favor == NULL)
	{
		log_error("NULL pointer error");
		return -1;
	}

	article_favor_draw_screen(display_sname);

	ret = article_favor_query_page(p_favor, &page_id, p_articles, snames, &article_count, &page_count);
	if (ret < 0)
	{
		log_error("query_favor_articles(page_id=%d) error", page_id);
		return -2;
	}

	if (article_count == 0) // empty list
	{
		selected_index = 0;
	}

	while (!SYS_server_exit)
	{
		// The window may have changed while a sub-screen (pager, article list)
		// owned the display; re-derive the page grid around the selected article
		if (screen_list_rows() != page_size)
		{
			if (screen_wait_min_size() < 0)
			{
				return 0;
			}
			pos = page_id * page_size + selected_index;
			page_id = pos / screen_list_rows();
			selected_index = pos % screen_list_rows();
			page_size = screen_list_rows();
			ret = article_favor_query_page(p_favor, &page_id, p_articles, snames, &article_count, &page_count);
			if (ret < 0)
			{
				log_error("query_favor_articles(page_id=%d) error", page_id);
				return -2;
			}
			if (article_count == 0) // empty list
			{
				selected_index = 0;
			}
			else if (selected_index >= article_count)
			{
				selected_index = article_count - 1;
			}
		}

		ret = article_favor_draw_items(p_articles, snames, article_count, display_sname);
		if (ret < 0)
		{
			log_error("article_favor_draw_items(page_id=%d) error", page_id);
			return -3;
		}

		snprintf(page_info_str, sizeof(page_info_str),
				 "\033[33m[第\033[36m%d\033[33m/\033[36m%d\033[33m页]",
				 page_id + 1, MAX(page_count, 1));

		show_bottom(page_info_str);
		iflush();

		if (user_online_update("ARTICLE_FAVOR") < 0)
		{
			log_error("user_online_update(ARTICLE_FAVOR) error");
		}

		ret = (int)article_favor_select(page_count, article_count, &page_id, &selected_index);
		switch (ret)
		{
		case EXIT_LIST:
			return 0;
		case UNSET_FAVOR:
			if (article_favor_set(p_articles[selected_index]->aid, &BBS_article_favor, 0) != 1)
			{
				log_error("article_favor_set(aid=%d, 0) error", p_articles[selected_index]->aid);
				break;
			}
			// continue to refresh list
		case CHANGE_PAGE:
			ret = article_favor_query_page(p_favor, &page_id, p_articles, snames, &article_count, &page_count);
			if (ret < 0)
			{
				log_error("query_favor_articles(page_id=%d) error", page_id);
				return -2;
			}

			if (article_count == 0) // empty list
			{
				selected_index = 0;
			}
			else if (selected_index >= article_count)
			{
				selected_index = article_count - 1;
			}
			break;
		case REDRAW_SCREEN:
			if (screen_wait_min_size() < 0)
			{
				return 0;
			}
			article_favor_draw_screen(display_sname);
			// Keep the selected article at the same position in the new window-sized page grid
			pos = page_id * page_size + selected_index;
			page_id = pos / screen_list_rows();
			selected_index = pos % screen_list_rows();
			page_size = screen_list_rows();
			ret = article_favor_query_page(p_favor, &page_id, p_articles, snames, &article_count, &page_count);
			if (ret < 0)
			{
				log_error("query_favor_articles(page_id=%d) error", page_id);
				return -2;
			}
			if (article_count == 0) // empty list
			{
				selected_index = 0;
			}
			else if (selected_index >= article_count)
			{
				selected_index = article_count - 1;
			}
			break;
		case LOCATE_ARTICLE:
			if (p_articles[selected_index]->visible != 1)
			{
				clearscr();
				moveto(1, 1);
				prints("该文章已被删除，无法定位到所在版块");
				press_any_key();
			}
			else if (section_list_display(snames[selected_index], p_articles[selected_index]->aid) < 0)
			{
				log_error("section_list_display(sname=%s, aid=%d) error",
						  snames[selected_index], p_articles[selected_index]->aid);
			}
			// The section list or error prompt owns the whole screen while it runs
			article_favor_draw_screen(display_sname);
			break;
		case SWITCH_NAME:
			display_sname = !display_sname;
			article_favor_draw_screen(display_sname);
			break;
		case SHOW_HELP:
			// Display help information
			display_file(DATA_ARTICLE_HELP, 1);
			article_favor_draw_screen(display_sname);
			break;
		default:
			log_error("Unknown command %d", ret);
		}
	}

	return 0;
}
