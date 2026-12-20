/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * section_list_display
 *   - user interactive feature of section articles list
 *
 * Copyright (C) 2004-2026  Leaflet <leaflet@leafok.com>
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "article_cache.h"
#include "article_favor.h"
#include "article_op.h"
#include "article_post.h"
#include "article_view_log.h"
#include "article_del.h"
#include "common.h"
#include "io.h"
#include "log.h"
#include "login.h"
#include "link_page.h"
#include "menu.h"
#include "menu_proc.h"
#include "section_list_display.h"
#include "section_list_loader.h"
#include "screen.h"
#include "str_process.h"
#include "user_info_display.h"
#include "user_list_display.h"
#include "user_priv.h"
#include <ctype.h>
#include <errno.h>
#include <string.h>
#include <time.h>
#include <sys/param.h>

enum _section_list_display_constant_t
{
	TITLE_SEARCH_MAX_LEN = 60,
};

static int32_t section_aid_locations[BBS_max_section] = {0};
static int section_topic_view_mode = 0;
static int section_topic_view_tid = -1;

enum select_cmd_t
{
	EXIT_SECTION = 0,
	VIEW_ARTICLE,
	CHANGE_PAGE,
	REDRAW_SCREEN,
	SHOW_HELP,
	CHANGE_NAME_DISPLAY,
	POST_ARTICLE,
	EDIT_ARTICLE,
	DELETE_ARTICLE,
	QUERY_ARTICLE,
	QUERY_USER,
	SET_FAVOR_ARTICLE,
	UNSET_FAVOR_ARTICLE,
	SET_EXCERPTION_ARTICLE,
	FIRST_TOPIC_ARTICLE,
	LAST_TOPIC_ARTICLE,
	LAST_SECTION_ARTICLE,
	SCAN_NEW_ARTICLE,
	SCAN_ARTICLE_BACKWARD_BY_USER,
	SCAN_ARTICLE_FORWARD_BY_USER,
	SCAN_ARTICLE_BACKWARD_BY_TITLE,
	SCAN_ARTICLE_FORWARD_BY_TITLE,
	VIEW_EX_DIR,
	SHOW_TOP10,
	SEARCH_USER,
};

// Query one screen-sized page: page rows are recomputed from the current window height
static int section_list_query_view(SECTION_LIST *p_section, int page_id,
								   const ARTICLE *p_articles[], int ontop_flags[],
								   int *p_article_count, int *p_page_count)
{
	int ret;
	int offset;
	int i;

	ret = query_section_articles(p_section, page_id, screen_list_rows(), p_articles,
								 p_article_count, p_page_count, &offset);
	if (ret < 0)
	{
		return ret;
	}

	for (i = 0; i < *p_article_count; i++)
	{
		ontop_flags[i] = (i >= offset);
	}

	return 0;
}

// A sub-screen (editor, pager, user info) may have absorbed a window resize while it
// owned the display; re-derive the page grid around the selected article
static int section_list_resync_grid(int *p_page_id, int *p_selected_index, int *p_page_size)
{
	int pos;

	if (screen_list_rows() == *p_page_size)
	{
		return 0;
	}

	if (screen_wait_min_size() < 0)
	{
		return -1;
	}

	pos = *p_page_id * *p_page_size + *p_selected_index;
	*p_page_id = pos / screen_list_rows();
	*p_selected_index = pos % screen_list_rows();
	*p_page_size = screen_list_rows();

	return 1;
}

// Convert a 20-per-page location to the current screen-sized page grid
static int section_list_locate(SECTION_LIST *p_section, const ARTICLE *p_article_cur, int direction, int step,
							   int *p_page_id, int *p_selected_index)
{
	int page20;
	int offset20;
	int article_count;
	int page_size = screen_list_rows();
	int ret;

	ret = locate_article_in_section(p_section, p_article_cur, direction, step,
									&page20, &offset20, &article_count);
	if (ret <= 0)
	{
		return ret;
	}

	*p_page_id = (page20 * BBS_article_limit_per_page + offset20) / page_size;
	*p_selected_index = (page20 * BBS_article_limit_per_page + offset20) % page_size;

	return 1;
}

static int section_list_draw_items(const ARTICLE *p_articles[], int article_count, int display_nickname,
								   const int ontop_flags[])
{
	char str_time[LINE_BUFFER_LEN];
	struct tm tm_sub;
	char title_f[BBS_article_title_max_len + 1];
	int title_f_len;
	int eol;
	int len;
	int i;
	size_t j;
	char article_flag;
	int is_viewed;
	int is_favor;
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

		if (p_articles[i]->tid == 0)
		{
			is_favor = article_favor_check(p_articles[i]->aid, &BBS_article_favor);
			if (is_favor < 0)
			{
				log_error("article_favor_check(aid=%d) error", p_articles[i]->aid);
				is_favor = 0;
			}
		}
		else
		{
			is_favor = 0;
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

		// Rewrite title with "Re: Re: " prefix into "Re: ... "
		j = 0;
		if (p_articles[i]->tid != 0)
		{
			while (strncmp(p_articles[i]->title + j, "Re: ", strlen("Re: ")) == 0)
			{
				j += strlen("Re: ");
			}
			if (j >= strlen("Re: Re: "))
			{
				strncat(title_f, "Re: ... ", sizeof(title_f) - 1 - strnlen(title_f, sizeof(title_f)));
			}
			else
			{
				j = 0;
			}
		}
		strncat(title_f, p_articles[i]->title + j, sizeof(title_f) - 1 - strnlen(title_f, sizeof(title_f)));

		len = split_line(title_f, 59 - (display_nickname ? BBS_nickname_max_len / 2 : BBS_username_max_len), &eol, &title_f_len, 1);
		if (title_f[len] != '\0')
		{
			title_f[len] = '\0';
		}

		moveto(4 + i, 1);
		if (ontop_flags[i])
		{
			prints("   \033[1;33m[提示]\033[m%c%c %s%*s %s%c%s%s\033[m",
				   (is_favor ? '@' : ' '),
				   article_flag,
				   (display_nickname ? p_articles[i]->nickname : p_articles[i]->username),
				   (display_nickname ? BBS_nickname_max_len / 2 - str_length(p_articles[i]->nickname, 1)
									 : BBS_username_max_len - str_length(p_articles[i]->username, 1)),
				   "",
				   str_time,
				   (p_articles[i]->attachment_count > 0 ? '@' : ' '),
				   (p_articles[i]->aid == section_topic_view_tid
						? "\033[1;33m"
						: (p_articles[i]->tid == section_topic_view_tid
							   ? "\033[1;36m"
							   : "")),
				   title_f);
		}
		else
		{
			prints("  %s%7d\033[m%c%c %s%*s %s%c%s%s\033[m",
				   (p_articles[i]->aid == section_topic_view_tid
						? "\033[1;33m"
						: (p_articles[i]->tid == section_topic_view_tid
							   ? "\033[1;36m"
							   : "")),
				   p_articles[i]->aid,
				   (is_favor ? '@' : ' '),
				   article_flag,
				   (display_nickname ? p_articles[i]->nickname : p_articles[i]->username),
				   (display_nickname ? BBS_nickname_max_len / 2 - str_length(p_articles[i]->nickname, 1)
									 : BBS_username_max_len - str_length(p_articles[i]->username, 1)),
				   "",
				   str_time,
				   (p_articles[i]->attachment_count > 0 ? '@' : ' '),
				   (p_articles[i]->aid == section_topic_view_tid
						? "\033[1;33m"
						: (p_articles[i]->tid == section_topic_view_tid
							   ? "\033[1;36m"
							   : "")),
				   title_f);
		}
	}

	return 0;
}

static int section_list_draw_screen(const char *sname, const char *stitle, const char *master_list, int display_nickname)
{
	char str_section_master[LINE_BUFFER_LEN] = "诚征版主中";
	char str_section_name[LINE_BUFFER_LEN];

	if (master_list[0] != '\0')
	{
		snprintf(str_section_master, sizeof(str_section_master), "版主: %s", master_list);
	}
	snprintf(str_section_name, sizeof(str_section_name), "讨论区 [%s]", sname);

	clearscr();
	show_top(str_section_master, stitle, str_section_name);
	moveto(2, 0);
	prints("返回[\033[1;32m←\033[0;37m,\033[1;32mESC\033[0;37m] 选择[\033[1;32m↑\033[0;37m,\033[1;32m↓\033[0;37m] "
		   "阅读[\033[1;32m→\033[0;37m,\033[1;32mENTER\033[0;37m] 发表[\033[1;32mCtrl-P\033[0;37m] "
		   "%s[\033[1;32mn\033[0;37m] 精华区[\033[1;32mx\033[0;37m] 帮助[\033[1;32mh\033[0;37m]\033[m",
		   (display_nickname ? "用户名" : "昵称"));
	moveto(3, 0);
	if (display_nickname)
	{
		prints("\033[44;37m  \033[1;37m 编  号   发布者昵称           日  期  文章标题                               \033[m");
	}
	else
	{
		prints("\033[44;37m  \033[1;37m 编  号   发 布 者     日  期  文章标题                                       \033[m");
	}

	return 0;
}

static enum select_cmd_t section_list_select(int total_page, int item_count, int *p_page_id, int *p_selected_index)
{
	int old_page_id = *p_page_id;
	int old_selected_index = *p_selected_index;
	int ch;
	time_t last_refresh_tm = time(NULL);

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
			return EXIT_SECTION;
		case KEY_TIMEOUT:
			if (time(NULL) - BBS_last_access_tm >= BBS_max_user_idle_time)
			{
				log_debug("User input timeout");
				return EXIT_SECTION;
			}
			continue;
		case KEY_ESC:
		case KEY_LEFT:
			return EXIT_SECTION;
		case 'n':
			return CHANGE_NAME_DISPLAY;
		case CR:
		case 'r':
		case KEY_RIGHT:
			if (item_count > 0)
			{
				return VIEW_ARTICLE;
			}
			break;
		case Ctrl('P'):
			return POST_ARTICLE;
		case 'E':
			if (item_count > 0)
			{
				return EDIT_ARTICLE;
			}
			break;
		case 'd':
			if (item_count > 0)
			{
				return DELETE_ARTICLE;
			}
			break;
		case Ctrl('Q'):
			if (item_count > 0)
			{
				return QUERY_ARTICLE;
			}
			break;
		case Ctrl('A'):
			if (item_count > 0)
			{
				return QUERY_USER;
			}
			break;
		case 'F':
			if (item_count > 0)
			{
				return SET_FAVOR_ARTICLE;
			}
			break;
		case '-':
			if (item_count > 0)
			{
				return UNSET_FAVOR_ARTICLE;
			}
			break;
		case 'm':
			if (item_count > 0)
			{
				return SET_EXCERPTION_ARTICLE;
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
				else if (ch == KEY_UP || ch == 'k') // Rotate to the tail of section list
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
			if (*p_page_id + 1 == total_page && *p_selected_index + 1 == item_count) // Press END at end of list
			{
				return LAST_SECTION_ARTICLE;
			}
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
				else if (ch == KEY_DOWN || ch == 'j') // Rotate to the head of section list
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
		case '=':
			if (item_count > 0)
			{
				return FIRST_TOPIC_ARTICLE;
			}
			break;
		case '\\':
			if (item_count > 0)
			{
				return LAST_TOPIC_ARTICLE;
			}
			break;
		case 'S':
			if (item_count > 0)
			{
				return SCAN_NEW_ARTICLE;
			}
			break;
		case 'A':
			if (item_count > 0)
			{
				return SCAN_ARTICLE_BACKWARD_BY_USER;
			}
			break;
		case 'a':
			if (item_count > 0)
			{
				return SCAN_ARTICLE_FORWARD_BY_USER;
			}
			break;
		case '?':
			if (item_count > 0)
			{
				return SCAN_ARTICLE_BACKWARD_BY_TITLE;
			}
			break;
		case '/':
			if (item_count > 0)
			{
				return SCAN_ARTICLE_FORWARD_BY_TITLE;
			}
			break;
		case 'u':
			return SEARCH_USER;
		case 'h':
			return SHOW_HELP;
		case 'x':
			return VIEW_EX_DIR;
		case 'H':
			return SHOW_TOP10;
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

		if (BBS_last_access_tm - last_refresh_tm >= BBS_section_list_load_interval)
		{
			return CHANGE_PAGE; // force section list refresh
		}
	}

	return EXIT_SECTION;
}

static int display_article_key_handler(int *p_key, DISPLAY_CTX *p_ctx)
{
	switch (*p_key)
	{
	case 'p':
	case Ctrl('X'):
		section_topic_view_mode = !section_topic_view_mode;
	case 0: // Set msg
		if (section_topic_view_mode)
		{
			snprintf(p_ctx->msg, sizeof(p_ctx->msg),
					 "| 返回[\033[32m←\033[33m,\033[32mESC\033[33m] "
					 "同主题阅读[\033[32m↑\033[33m/\033[32m↓\033[33m] "
					 "切换[\033[32mp\033[33m] 回复[\033[32mr\033[33m] "
					 "帮助[\033[32mh\033[33m] |");
		}
		else
		{
			snprintf(p_ctx->msg, sizeof(p_ctx->msg),
					 "| 返回[\033[32m←\033[33m,\033[32mESC\033[33m] "
					 "移动[\033[32m↑\033[33m/\033[32m↓\033[33m/\033[32mPgUp\033[33m/\033[32mPgDn\033[33m] "
					 "切换[\033[32mp\033[33m] 回复[\033[32mr\033[33m] "
					 "帮助[\033[32mh\033[33m] |");
		}
		*p_key = 0;
		break;
	case 'r': // Reply article
		return 1;
	case Ctrl('A'): // Attachment and article links
		return 1;
	case '=': // First topic article
		return 1;
	case '\\': // Last topic article
		return 1;
	case KEY_UP:
	case KEY_PGUP:
	case KEY_HOME:
		if (p_ctx->reach_begin)
		{
			if (section_topic_view_mode)
			{
				*p_key = KEY_PGUP;
			}
			else
			{
				*p_key = KEY_UP;
			}
			return 1;
		}
		break;
	case 'k':
		if (section_topic_view_mode)
		{
			*p_key = KEY_PGUP;
		}
		else
		{
			*p_key = KEY_UP;
		}
		return 1;
	case KEY_DOWN:
	case KEY_PGDN:
	case KEY_END:
		if (p_ctx->reach_end)
		{
			if (section_topic_view_mode)
			{
				*p_key = KEY_PGDN;
			}
			else
			{
				*p_key = KEY_DOWN;
			}
			return 1;
		}
		break;
	case 'j':
		if (section_topic_view_mode)
		{
			*p_key = KEY_PGDN;
		}
		else
		{
			*p_key = KEY_DOWN;
		}
		return 1;
	}

	return 0;
}

static int section_list_display_deleted_article(const SECTION_LIST *p_section, const ARTICLE *p_article)
{
	ARTICLE_CACHE cache;
	int width;
	int ret;
	int loop;
	long line_top = 0;
	long line_top_total = 1;
	long line_start;

	do
	{
		loop = 0;
		width = article_cache_width_select(screen_cols);
		if (article_cache_load_width(&cache, VAR_ARTICLE_CACHE_DIR, p_article, width) < 0)
		{
			log_error("article_cache_load_width(aid=%d, cid=%d, cols=%d) error",
					  p_article->aid, p_article->cid, width);
			return 0;
		}

		if (user_online_update("VIEW_ARTICLE") < 0)
		{
			log_error("user_online_update(VIEW_ARTICLE) error");
		}

		line_start = 0;
		if (line_top > 0)
		{
			line_start = line_top * cache.line_total / line_top_total;
			line_start = MIN(line_start, MAX(0, cache.line_total - 1));
		}

		ret = display_data_ex(cache.p_data, cache.line_total, cache.line_offsets, 0,
							  display_article_key_handler, DATA_READER_HELP, &line_start);

		if (ret == KEY_RESIZE)
		{
			line_top = line_start;
			line_top_total = MAX(1, cache.line_total);
		}
		else
		{
			line_top = 0;
		}

		if (article_cache_unload(&cache) < 0)
		{
			log_error("article_cache_unload(aid=%d, cid=%d) error", p_article->aid, p_article->cid);
			break;
		}

		if (article_view_log_set_viewed(p_article->aid, &BBS_article_view_log) < 0)
		{
			log_error("article_view_log_set_viewed(aid=%d) error", p_article->aid);
		}

		if (ret == KEY_RESIZE)
		{
			loop = 1;
		}
		else if (ret == Ctrl('A'))
		{
			TEXT_META meta;

			if (article_cache_load_meta(VAR_ARTICLE_CACHE_DIR, p_article, &meta) < 0)
			{
				text_meta_init(&meta);
			}
			link_page_show(&meta);
			line_top = 0;
			line_top_total = 1;
			loop = 1;
		}
	} while (loop && !SYS_server_exit);

	return 0;
}

int section_list_display(const char *sname, int32_t aid)
{
	static int display_nickname = 0;

	SECTION_LIST *p_section;
	int64_t section_index;
	int32_t aid_location;
	char stitle[BBS_section_title_max_len + 1];
	char master_list[(BBS_username_max_len + 1) * 3 + 1];
	char page_info_str[LINE_BUFFER_LEN];
	const ARTICLE *p_articles[SCREEN_LIST_ROWS_MAX];
	int ontop_flags[SCREEN_LIST_ROWS_MAX];
	int article_count;
	int page_count;
	int page_size = screen_list_rows();
	int page_id = 0;
	int selected_index = 0;
	int8_t excerption_toggle = 0;
	ARTICLE_CACHE cache;
	int ret;
	int loop;
	long line_top;
	long line_top_total;
	long line_start;
	int width;
	int direction;
	ARTICLE article_new;
	int page_id_cur;
	const ARTICLE *p_article_locate;
	USER_INFO user_info;
	char user_intro[BBS_user_intro_max_len + 1];
	char username[BBS_username_max_len + 1];
	char username_list[1][BBS_username_max_len + 1];
	int32_t uid;
	int i;
	int ok;
	char title[BBS_article_title_max_len + 1] = "\0";

	p_section = section_list_find_by_name(sname);
	if (p_section == NULL)
	{
		log_error("Section %s not found", sname);
		return -1;
	}

	if (!checkpriv(&BBS_priv, p_section->sid, S_LIST))
	{
		log_error("Forbid access to unauthorized section, sid=%d, uid=%d",
				  p_section->sid, BBS_priv.uid);
		return -1;
	}

	section_index = get_section_index(p_section);

	if (get_section_info(p_section, NULL, stitle, master_list) < 0)
	{
		log_error("get_section_info(sid=%d) error", p_section->sid);
		return -4;
	}

	if (aid == 0)
	{
		aid_location = section_aid_locations[section_index];
	}
	else
	{
		aid_location = aid;
	}

	// Locate at article with aid_locate
	if (aid_location > 0)
	{
		p_article_locate = article_block_find_by_aid(aid_location);
		if (p_article_locate == NULL) // Not found
		{
			log_error("article_block_find_by_aid(%d) error", aid_location);
			section_aid_locations[section_index] = 0;
		}
		else
		{
			ret = section_list_locate(p_section, p_article_locate, 0, 0,
									  &page_id, &selected_index);
			if (ret < 0)
			{
				log_error("locate_article_in_section(sid=%d, aid=%d, direction=0, step=0) error",
						  p_section->sid, p_article_locate->aid);
				return -3;
			}
			else if (aid > 0 && ret == 0 && p_article_locate->visible == 0 &&
					 p_article_locate->sid == p_section->sid &&
					 checkpriv(&BBS_priv, p_article_locate->sid, S_LIST))
			{
				return section_list_display_deleted_article(p_section, p_article_locate);
			}
		}
	}

	if (section_list_draw_screen(sname, stitle, master_list, display_nickname) < 0)
	{
		log_error("section_list_draw_screen() error");
		return -2;
	}

	ret = section_list_query_view(p_section, page_id, p_articles, ontop_flags, &article_count, &page_count);
	if (ret < 0)
	{
		log_error("query_section_articles(sid=%d, page_id=%d) error", p_section->sid, page_id);
		return -3;
	}

	section_topic_view_tid = -1;

	if (article_count == 0) // empty section
	{
		selected_index = 0;
	}
	else if (aid > 0)
	{
		// Update current topic
		section_topic_view_tid = (p_articles[selected_index]->tid == 0 ? p_articles[selected_index]->aid : p_articles[selected_index]->tid);

		// Update current aid location
		section_aid_locations[section_index] = p_articles[selected_index]->aid;
	}

	while (!SYS_server_exit)
	{
		// The window may have changed while a sub-screen (pager, editor, user info)
		// owned the display; re-derive the page grid around the selected article
		ret = section_list_resync_grid(&page_id, &selected_index, &page_size);
		if (ret < 0)
		{
			return 0;
		}
		else if (ret > 0)
		{
			ret = section_list_query_view(p_section, page_id, p_articles, ontop_flags, &article_count, &page_count);
			if (ret < 0)
			{
				log_error("query_section_articles(sid=%d, page_id=%d) error", p_section->sid, page_id);
				return -3;
			}
			if (article_count == 0) // empty section
			{
				selected_index = 0;
			}
			else if (selected_index >= article_count)
			{
				selected_index = article_count - 1;
			}
		}

		ret = section_list_draw_items(p_articles, article_count, display_nickname, ontop_flags);
		if (ret < 0)
		{
			log_error("section_list_draw_items(sid=%d, page_id=%d) error", p_section->sid, page_id);
			return -4;
		}

		snprintf(page_info_str, sizeof(page_info_str),
				 "\033[33m[第\033[36m%d\033[33m/\033[36m%d\033[33m页]",
				 page_id + 1, MAX(page_count, 1));

		show_bottom(page_info_str);
		iflush();

		if (user_online_update(sname) < 0)
		{
			log_error("user_online_update(%s) error", sname);
		}

		ret = (int)section_list_select(page_count, article_count, &page_id, &selected_index);

		switch (ret)
		{
		case EXIT_SECTION:
			// Update current aid location
			if (selected_index < article_count && p_articles[selected_index] != NULL)
			{
				if (ontop_flags[selected_index])
				{
					ret = last_article_in_section(p_section, &p_article_locate);
					if (ret < 0)
					{
						log_error("last_article_in_section(sid=%d) error", p_section->sid);
						return -3;
					}
					else if (ret == 0)
					{
						section_aid_locations[section_index] = 0;
					}
					else // ret > 0
					{
						section_aid_locations[section_index] = p_article_locate->aid;
					}
				}
				else
				{
					section_aid_locations[section_index] = (p_articles[selected_index]->visible ? p_articles[selected_index]->aid : 0);
				}
			}
			return 0;
		case CHANGE_PAGE:
			ret = section_list_query_view(p_section, page_id, p_articles, ontop_flags, &article_count, &page_count);
			if (ret < 0)
			{
				log_error("query_section_articles(sid=%d, page_id=%d) error", p_section->sid, page_id);
				return -3;
			}
			if (article_count == 0) // empty section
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
			if (section_list_draw_screen(sname, stitle, master_list, display_nickname) < 0)
			{
				log_error("section_list_draw_screen() error");
				return -2;
			}
			// Keep the selected article at the same position in the new window-sized page grid
			ret = section_list_resync_grid(&page_id, &selected_index, &page_size);
			if (ret < 0)
			{
				return 0;
			}
			else if (ret > 0)
			{
				ret = section_list_query_view(p_section, page_id, p_articles, ontop_flags, &article_count, &page_count);
				if (ret < 0)
				{
					log_error("query_section_articles(sid=%d, page_id=%d) error", p_section->sid, page_id);
					return -3;
				}
				if (article_count == 0) // empty section
				{
					selected_index = 0;
				}
				else if (selected_index >= article_count)
				{
					selected_index = article_count - 1;
				}
			}
			break;
		case VIEW_ARTICLE:
			line_top = 0;
			line_top_total = 1;
			do
			{
				loop = 0;

				// The article pager may have absorbed a window resize; re-derive the
				// page grid before the next article navigation
				ret = section_list_resync_grid(&page_id, &selected_index, &page_size);
				if (ret < 0)
				{
					return 0;
				}
				else if (ret > 0)
				{
					ret = section_list_query_view(p_section, page_id, p_articles, ontop_flags, &article_count, &page_count);
					if (ret < 0)
					{
						log_error("query_section_articles(sid=%d, page_id=%d) error", p_section->sid, page_id);
						return -3;
					}
					if (article_count == 0) // empty section
					{
						selected_index = 0;
					}
					else if (selected_index >= article_count)
					{
						selected_index = article_count - 1;
					}
				}

				width = article_cache_width_select(screen_cols);
				if (article_cache_load_width(&cache, VAR_ARTICLE_CACHE_DIR, p_articles[selected_index], width) < 0)
				{
					log_error("article_cache_load(aid=%d, cid=%d, cols=%d) error",
							  p_articles[selected_index]->aid, p_articles[selected_index]->cid, width);
					break;
				}

				if (user_online_update("VIEW_ARTICLE") < 0)
				{
					log_error("user_online_update(VIEW_ARTICLE) error");
				}

				// The width buckets are rendered apart, so the line count differs; keep the
				// relative position of the top line instead of the line index
				line_start = 0;
				if (line_top > 0)
				{
					line_start = line_top * cache.line_total / line_top_total;
					line_start = MIN(line_start, MAX(0, cache.line_total - 1));
				}

				ret = display_data_ex(cache.p_data, cache.line_total, cache.line_offsets, 0,
									  display_article_key_handler, DATA_READER_HELP, &line_start);

				if (ret == KEY_RESIZE)
				{
					line_top = line_start;
					line_top_total = MAX(1, cache.line_total);
				}
				else
				{
					line_top = 0;
				}

				if (article_cache_unload(&cache) < 0)
				{
					log_error("article_cache_unload(aid=%d, cid=%d) error", p_articles[selected_index]->aid, p_articles[selected_index]->cid);
					break;
				}

				// Update article_view_log
				if (article_view_log_set_viewed(p_articles[selected_index]->aid, &BBS_article_view_log) < 0)
				{
					log_error("article_view_log_set_viewed(aid=%d) error", p_articles[selected_index]->aid);
				}

				switch (ret)
				{
				case KEY_UP:
					if (selected_index <= 0)
					{
						if (page_id > 0)
						{
							page_id--;

							ret = section_list_query_view(p_section, page_id, p_articles, ontop_flags, &article_count, &page_count);
							if (ret < 0)
							{
								log_error("query_section_articles(sid=%d, page_id=%d) error", p_section->sid, page_id);
								return -3;
							}

							selected_index = MAX(0, article_count - 1);
							loop = (article_count > 0);
						}
					}
					else
					{
						selected_index--;
						loop = 1;
					}
					break;
				case KEY_DOWN:
					if (selected_index + 1 >= article_count) // next page
					{
						if (page_id + 1 < page_count)
						{
							page_id++;
							selected_index = 0;

							ret = section_list_query_view(p_section, page_id, p_articles, ontop_flags, &article_count, &page_count);
							if (ret < 0)
							{
								log_error("query_section_articles(sid=%d, page_id=%d) error", p_section->sid, page_id);
								return -3;
							}

							if (article_count == 0) // empty page
							{
								selected_index = 0;
							}
							else
							{
								loop = 1;
							}
						}
					}
					else
					{
						selected_index++;
						loop = 1;
					}
					break;
				case KEY_RESIZE:
					loop = 1;
					break;
				case Ctrl('A'):
				{
					TEXT_META meta;

					if (article_cache_load_meta(VAR_ARTICLE_CACHE_DIR, p_articles[selected_index], &meta) < 0)
					{
						text_meta_init(&meta);
					}
					link_page_show(&meta);
					loop = 1;
					break;
				}
				case KEY_PGUP:
				case KEY_PGDN:
					direction = (ret == KEY_PGUP ? -1 : 1);
					ret = section_list_locate(p_section, p_articles[selected_index], direction, 1,
											  &page_id, &selected_index);
					if (ret < 0)
					{
						log_error("locate_article_in_section(sid=%d, aid=%d, direction=%d, step=1) error",
								  p_section->sid, p_articles[selected_index]->aid, direction);
						return -3;
					}
					else if (ret > 0) // found
					{
						ret = section_list_query_view(p_section, page_id, p_articles, ontop_flags, &article_count, &page_count);
						if (ret < 0)
						{
							log_error("query_section_articles(sid=%d, page_id=%d) error", p_section->sid, page_id);
							return -3;
						}
						loop = 1;
					}
					break;
				case 'r': // Reply article
					if (user_online_update("REPLY_ARTICLE") < 0)
					{
						log_error("user_online_update(REPLY_ARTICLE) error");
					}

					if (article_reply(p_section, p_articles[selected_index], &article_new) < 0)
					{
						log_error("article_reply(aid=%d) error", p_articles[selected_index]->aid);
					}
					else if (ret > 0) // Article replied
					{
						// The editor may have absorbed a window resize; re-derive the
						// page grid before querying the page the list returns to
						if (section_list_resync_grid(&page_id, &selected_index, &page_size) < 0)
						{
							return 0;
						}
						ret = section_list_query_view(p_section, page_id, p_articles, ontop_flags, &article_count, &page_count);
						if (ret < 0)
						{
							log_error("query_section_articles(sid=%d, page_id=%d) error", p_section->sid, page_id);
							return -3;
						}
						if (article_count == 0) // empty section
						{
							selected_index = 0;
						}
						else if (selected_index >= article_count)
						{
							selected_index = article_count - 1;
						}
					}
					loop = 1;
					break;
				case '=':  // First topic article
				case '\\': // Last topic article
					page_id_cur = page_id;
					direction = (ret == '=' ? -1 : 1);
					ret = section_list_locate(p_section, p_articles[selected_index], direction, BBS_article_limit_per_section,
											  &page_id, &selected_index);
					if (ret < 0)
					{
						log_error("locate_article_in_section(sid=%d, aid=%d, direction=%d, step=%d) error",
								  p_section->sid, p_articles[selected_index]->aid, direction, BBS_article_limit_per_section);
						return -3;
					}
					else if (ret > 0) // found
					{
						if (page_id != page_id_cur) // page changed
						{
							ret = section_list_query_view(p_section, page_id, p_articles, ontop_flags, &article_count, &page_count);
							if (ret < 0)
							{
								log_error("query_section_articles(sid=%d, page_id=%d) error", p_section->sid, page_id);
								return -3;
							}
						}
						loop = 1;
					}
					break;
				}
			} while (loop);

			// Update current topic
			section_topic_view_tid = (p_articles[selected_index]->tid == 0 ? p_articles[selected_index]->aid : p_articles[selected_index]->tid);

			if (section_list_draw_screen(sname, stitle, master_list, display_nickname) < 0)
			{
				log_error("section_list_draw_screen() error");
				return -2;
			}
			break;
		case CHANGE_NAME_DISPLAY:
			display_nickname = !display_nickname;
			if (section_list_draw_screen(sname, stitle, master_list, display_nickname) < 0)
			{
				log_error("section_list_draw_screen() error");
				return -2;
			}
			break;
		case POST_ARTICLE:
			if (user_online_update("POST_ARTICLE") < 0)
			{
				log_error("user_online_update(POST_ARTICLE) error");
			}

			if ((ret = article_post(p_section, &article_new)) < 0)
			{
				log_error("article_post(sid=%d) error", p_section->sid);
			}
			else if (ret > 0) // New article posted
			{
				// The editor may have absorbed a window resize; re-derive the
				// page grid before querying the page the list returns to
				if (section_list_resync_grid(&page_id, &selected_index, &page_size) < 0)
				{
					return 0;
				}
				ret = section_list_query_view(p_section, page_id, p_articles, ontop_flags, &article_count, &page_count);
				if (ret < 0)
				{
					log_error("query_section_articles(sid=%d, page_id=%d) error: %d", p_section->sid, page_id, ret);
					return -3;
				}
				if (article_count == 0) // empty section
				{
					selected_index = 0;
				}
				else if (selected_index >= article_count)
				{
					selected_index = article_count - 1;
				}
			}
			if (section_list_draw_screen(sname, stitle, master_list, display_nickname) < 0)
			{
				log_error("section_list_draw_screen() error");
				return -2;
			}
			break;
		case EDIT_ARTICLE:
			if (!checkpriv(&BBS_priv, p_section->sid, S_POST) ||
				p_articles[selected_index]->uid != BBS_priv.uid)
			{
				break; // No permission
			}

			if (user_online_update("EDIT_ARTICLE") < 0)
			{
				log_error("user_online_update() error");
			}

			if (article_modify(p_section, p_articles[selected_index], &article_new) < 0)
			{
				log_error("article_modify(aid=%d) error", p_articles[selected_index]->aid);
			}
			else if (ret > 0) // Article modified
			{
				// The editor may have absorbed a window resize; re-derive the
				// page grid before querying the page the list returns to
				if (section_list_resync_grid(&page_id, &selected_index, &page_size) < 0)
				{
					return 0;
				}
				ret = section_list_query_view(p_section, page_id, p_articles, ontop_flags, &article_count, &page_count);
				if (ret < 0)
				{
					log_error("query_section_articles(sid=%d, page_id=%d) error", p_section->sid, page_id);
					return -3;
				}
				if (article_count == 0) // empty section
				{
					selected_index = 0;
				}
				else if (selected_index >= article_count)
				{
					selected_index = article_count - 1;
				}
			}
			if (section_list_draw_screen(sname, stitle, master_list, display_nickname) < 0)
			{
				log_error("section_list_draw_screen() error");
				return -2;
			}
			break;
		case DELETE_ARTICLE:
			if (!checkpriv(&BBS_priv, p_section->sid, S_POST) ||
				(!checkpriv(&BBS_priv, p_section->sid, S_MAN_S) && p_articles[selected_index]->uid != BBS_priv.uid))
			{
				break; // No permission
			}
			if ((ret = article_del(p_section, p_articles[selected_index])) < 0)
			{
				log_error("article_del(aid=%d) error", p_articles[selected_index]->aid);
			}
			else if (ret > 0) // Article deleted
			{
				do
				{
					ret = section_list_query_view(p_section, page_id, p_articles, ontop_flags, &article_count, &page_count);
					if (ret < 0)
					{
						log_error("query_section_articles(sid=%d, page_id=%d) error", p_section->sid, page_id);
					}
					if (ret >= 0 && selected_index > article_count - 1)
					{
						selected_index = article_count - 1;
						break;
					}
					else if (ret < 0 && page_id > 0)
					{
						page_id--;
						selected_index = screen_list_rows() - 1;
					}
					else if (ret < 0 && page_id <= 0)
					{
						selected_index = 0;
						break;
					}
				} while (ret < 0);
			}
			if (section_list_draw_screen(sname, stitle, master_list, display_nickname) < 0)
			{
				log_error("section_list_draw_screen() error");
				return -2;
			}
			break;
		case QUERY_ARTICLE:
			if ((ret = display_article_meta(p_articles[selected_index]->aid)) < 0)
			{
				log_error("display_article_meta(aid=%d) error", p_articles[selected_index]->aid);
			}
			if (section_list_draw_screen(sname, stitle, master_list, display_nickname) < 0)
			{
				log_error("section_list_draw_screen() error");
				return -2;
			}
			break;
		case QUERY_USER:
			if ((ret = query_user_info_by_uid(p_articles[selected_index]->uid, &user_info, user_intro, sizeof(user_intro))) < 0)
			{
				log_error("query_user_info_by_uid(uid=%d) error", p_articles[selected_index]->uid);
				return -2;
			}
			else if (ret == 0)
			{
				clearscr();
				prints("该用户已升天");
				press_any_key();
			}
			else if (user_info_display(&user_info) < 0) // && ret > 0
			{
				log_error("user_info_display(uid=%d) error", p_articles[selected_index]->uid);
			}

			if (section_list_draw_screen(sname, stitle, master_list, display_nickname) < 0)
			{
				log_error("section_list_draw_screen() error");
				return -2;
			}
			break;
		case SET_FAVOR_ARTICLE:
			ret = article_favor_set(p_articles[selected_index]->tid == 0
										? p_articles[selected_index]->aid
										: p_articles[selected_index]->tid,
									&BBS_article_favor, 1);
			if (ret < 0)
			{
				log_error("article_favor_set(aid=%d, 1) error",
						  p_articles[selected_index]->tid == 0 ? p_articles[selected_index]->aid : p_articles[selected_index]->tid);
			}
			break;
		case UNSET_FAVOR_ARTICLE:
			ret = article_favor_set(p_articles[selected_index]->tid == 0
										? p_articles[selected_index]->aid
										: p_articles[selected_index]->tid,
									&BBS_article_favor, 0);
			if (ret < 0)
			{
				log_error("article_favor_set(aid=%d, 0) error",
						  p_articles[selected_index]->tid == 0 ? p_articles[selected_index]->aid : p_articles[selected_index]->tid);
			}
			break;
		case SET_EXCERPTION_ARTICLE:
			if (checkpriv(&BBS_priv, p_section->sid, S_POST | S_MAN_S))
			{
				excerption_toggle = (article_excerption_of(p_articles[selected_index]) ? 0 : 1);
				ret = article_excerption_set(p_section, p_articles[selected_index]->aid, excerption_toggle);
				if (ret < 0)
				{
					log_error("article_excerption_set(sid=%d, aid=%d, set=%d) error\n",
							  p_section->sid, p_articles[selected_index]->aid, excerption_toggle);
				}
			}
			break;
		case FIRST_TOPIC_ARTICLE:
		case LAST_TOPIC_ARTICLE:
			page_id_cur = page_id;
			direction = (ret == FIRST_TOPIC_ARTICLE ? -1 : 1);
			ret = section_list_locate(p_section, p_articles[selected_index], direction, BBS_article_limit_per_section,
									  &page_id, &selected_index);
			if (ret < 0)
			{
				log_error("locate_article_in_section(sid=%d, aid=%d, direction=%d, step=%d) error",
						  p_section->sid, p_articles[selected_index]->aid, direction, BBS_article_limit_per_section);
				return -3;
			}
			else if (ret > 0 && page_id != page_id_cur) // found and page changed
			{
				ret = section_list_query_view(p_section, page_id, p_articles, ontop_flags, &article_count, &page_count);
				if (ret < 0)
				{
					log_error("query_section_articles(sid=%d, page_id=%d) error", p_section->sid, page_id);
					return -3;
				}
			}
			break;
		case LAST_SECTION_ARTICLE:
			page_id_cur = page_id;
			ret = last_article_in_section(p_section, &p_article_locate);
			if (ret < 0)
			{
				log_error("last_article_in_section(sid=%d) error", p_section->sid);
				return -3;
			}
			else if (ret == 0)
			{
				break;
			}
			ret = section_list_locate(p_section, p_article_locate, 0, 0,
									  &page_id, &selected_index);
			if (ret < 0)
			{
				log_error("locate_article_in_section(sid=%d, aid=%d, direction=0, step=0) error",
						  p_section->sid, p_article_locate->aid);
				return -3;
			}
			else if (ret > 0 && page_id != page_id_cur) // found and page changed
			{
				ret = section_list_query_view(p_section, page_id, p_articles, ontop_flags, &article_count, &page_count);
				if (ret < 0)
				{
					log_error("query_section_articles(sid=%d, page_id=%d) error", p_section->sid, page_id);
					return -3;
				}
			}
			break;
		case SCAN_NEW_ARTICLE:
			ret = scan_unread_article_in_section(p_section, p_articles[selected_index], &p_article_locate);
			if (ret < 0)
			{
				log_error("scan_unread_article_in_section(sid=%d, aid=%d) error",
						  p_section->sid, p_articles[selected_index]->aid);
				return -3;
			}
			else if (ret == 0) // not found
			{
				break;
			}
			page_id_cur = page_id;
			ret = section_list_locate(p_section, p_article_locate, 0, 0,
									  &page_id, &selected_index);
			if (ret < 0)
			{
				log_error("locate_article_in_section(sid=%d, aid=%d, direction=0, step=0) error",
						  p_section->sid, p_article_locate->aid);
				return -3;
			}
			else if (ret > 0 && page_id != page_id_cur) // found and page changed
			{
				ret = section_list_query_view(p_section, page_id, p_articles, ontop_flags, &article_count, &page_count);
				if (ret < 0)
				{
					log_error("query_section_articles(sid=%d, page_id=%d) error", p_section->sid, page_id);
					return -3;
				}
			}
			break;
		case SCAN_ARTICLE_BACKWARD_BY_USER:
		case SCAN_ARTICLE_FORWARD_BY_USER:
			direction = (ret == SCAN_ARTICLE_FORWARD_BY_USER ? 1 : -1);
			strncpy(username, p_articles[selected_index]->username, sizeof(username) - 1);
			username[sizeof(username) - 1] = '\0';
			uid = 0;

			moveto(screen_rows, 1);
			clrtoeol();
			get_data(screen_rows, 1,
					 (direction == 1 ? "↓搜寻作者: " : "↑搜寻作者: "),
					 username, sizeof(username), BBS_username_max_len);

			// The prompt may have absorbed a window resize, whose too-small notice
			// overwrote the heading; repaint it, as after any other sub-screen
			if (section_list_draw_screen(sname, stitle, master_list, display_nickname) < 0)
			{
				log_error("section_list_draw_screen() error");
				return -2;
			}

			if (username[0] == '\0')
			{
				break;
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
				break;
			}

			ret = query_user_info_by_username(username, 1, &uid, username_list);
			if (ret < 0)
			{
				log_error("query_user_info_by_username(%s) error", username);
				break;
			}

			if (uid > 0)
			{
				ret = scan_article_in_section_by_uid(p_section, p_articles[selected_index],
													 direction, uid, &p_article_locate);
				if (ret < 0)
				{
					log_error("scan_article_in_section_by_uid(sid=%d, aid=%d, direction=%d, uid=%d) error",
							  p_section->sid, p_articles[selected_index]->aid, direction, uid);
					return -3;
				}
				else if (ret == 0) // not found
				{
					break;
				}
			}
			else // uid == 0
			{
				ret = scan_article_in_section_by_username(p_section, p_articles[selected_index],
														  direction, username, &p_article_locate);
				if (ret < 0)
				{
					log_error("scan_article_in_section_by_username(sid=%d, aid=%d, direction=%d, username=%s) error",
							  p_section->sid, p_articles[selected_index]->aid, direction, username);
					return -3;
				}
				else if (ret == 0) // not found
				{
					break;
				}
			}

			page_id_cur = page_id;
			ret = section_list_locate(p_section, p_article_locate, 0, 0,
									  &page_id, &selected_index);
			if (ret < 0)
			{
				log_error("locate_article_in_section(sid=%d, aid=%d, direction=0, step=0) error",
						  p_section->sid, p_article_locate->aid);
				return -3;
			}
			else if (ret > 0) // found
			{
				// The search prompt may have absorbed a window resize, in which case
				// the location above is already in the new grid
				if (page_id != page_id_cur || screen_list_rows() != page_size) // page changed or the window did
				{
					page_size = screen_list_rows();
					ret = section_list_query_view(p_section, page_id, p_articles, ontop_flags, &article_count, &page_count);
					if (ret < 0)
					{
						log_error("query_section_articles(sid=%d, page_id=%d) error", p_section->sid, page_id);
						return -3;
					}
				}
			}
			break;
		case SCAN_ARTICLE_BACKWARD_BY_TITLE:
		case SCAN_ARTICLE_FORWARD_BY_TITLE:
			direction = (ret == SCAN_ARTICLE_FORWARD_BY_TITLE ? 1 : -1);

			moveto(screen_rows, 1);
			clrtoeol();
			get_data(screen_rows, 1,
					 (direction == 1 ? "↓搜寻标题: " : "↑搜寻标题: "),
					 title, sizeof(title), TITLE_SEARCH_MAX_LEN);

			// The prompt may have absorbed a window resize, whose too-small notice
			// overwrote the heading; repaint it, as after any other sub-screen
			if (section_list_draw_screen(sname, stitle, master_list, display_nickname) < 0)
			{
				log_error("section_list_draw_screen() error");
				return -2;
			}

			if (title[0] == '\0')
			{
				break;
			}

			ret = scan_article_in_section_by_title(p_section, p_articles[selected_index],
												   direction, title, &p_article_locate);
			if (ret < 0)
			{
				log_error("scan_article_in_section_by_title(sid=%d, aid=%d, direction=%d, title=%s) error",
						  p_section->sid, p_articles[selected_index]->aid, direction, title);
				return -3;
			}
			else if (ret == 0) // not found
			{
				break;
			}

			page_id_cur = page_id;
			ret = section_list_locate(p_section, p_article_locate, 0, 0,
									  &page_id, &selected_index);
			if (ret < 0)
			{
				log_error("locate_article_in_section(sid=%d, aid=%d, direction=0, step=0) error",
						  p_section->sid, p_article_locate->aid);
				return -3;
			}
			else if (ret > 0) // found
			{
				// The search prompt may have absorbed a window resize, in which case
				// the location above is already in the new grid
				if (page_id != page_id_cur || screen_list_rows() != page_size) // page changed or the window did
				{
					page_size = screen_list_rows();
					ret = section_list_query_view(p_section, page_id, p_articles, ontop_flags, &article_count, &page_count);
					if (ret < 0)
					{
						log_error("query_section_articles(sid=%d, page_id=%d) error", p_section->sid, page_id);
						return -3;
					}
				}
			}
			break;
		case SEARCH_USER:
			user_list_search();
			if (section_list_draw_screen(sname, stitle, master_list, display_nickname) < 0)
			{
				log_error("section_list_draw_screen() error");
				return -2;
			}
			break;
		case SHOW_HELP:
			// Display help information
			display_file(DATA_ARTICLE_HELP, 1);
			if (section_list_draw_screen(sname, stitle, master_list, display_nickname) < 0)
			{
				log_error("section_list_draw_screen() error");
				return -2;
			}
			break;
		case VIEW_EX_DIR:
			if (section_list_ex_dir_display(p_section) < 0)
			{
				log_error("section_list_ex_dir_display(sid=%d) error", p_section->sid);
			}
			if (section_list_draw_screen(sname, stitle, master_list, display_nickname) < 0)
			{
				log_error("section_list_draw_screen() error");
				return -2;
			}
			break;
		case SHOW_TOP10:
			show_top10_menu(NULL);
			if (section_list_draw_screen(sname, stitle, master_list, display_nickname) < 0)
			{
				log_error("section_list_draw_screen() error");
				return -2;
			}
			break;
		default:
			log_error("Unknown command %d", ret);
		}
	}

	return 0;
}

int section_list_ex_dir_display(SECTION_LIST *p_section)
{
	MENU_SET ex_menu_set;
	int ch = 0;
	int loop;

	if (p_section == NULL)
	{
		log_error("NULL pointer error");
		return -1;
	}

	if (p_section->ex_menu_tm == 0) // N/A
	{
		moveto(2, 1);
		clrtoeol();
		prints("该版块精华区未开放");
		press_any_key();
		return 0;
	}

	if (get_section_ex_menu_set(p_section, &ex_menu_set) < 0)
	{
		log_error("get_section_ex_menu_set(sid=%d) error", p_section->sid);
		return -3;
	}
	if (get_menu_shm_readonly(&ex_menu_set) < 0)
	{
		log_error("get_menu_shm_readonly(sid=%d) error", p_section->sid);
		return -3;
	}

	clearscr();
	show_bottom("");

	if (display_menu(&ex_menu_set) == 0)
	{
		for (loop = 1; !SYS_server_exit && loop;)
		{
			iflush();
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
				loop = 0;
				break;
			case KEY_TIMEOUT:
				if (time(NULL) - BBS_last_access_tm >= BBS_max_user_idle_time)
				{
					log_debug("User input timeout");
					loop = 0;
					break;
				}
				continue;
			case CR:
			default:
				switch (menu_control(&ex_menu_set, ch))
				{
				case EXITMENU:
					loop = 0;
					break;
				case REDRAW:
					clearscr();
					show_bottom("");
					display_menu(&ex_menu_set);
					break;
				case NOREDRAW:
				case UNKNOWN_CMD:
				default:
					break;
				}
			}
		}
	}

	detach_menu_shm(&ex_menu_set);

	return 0;
}

int section_aid_locations_save(int uid)
{
	char filename[FILE_PATH_LEN];
	FILE *fp;
	int i;
	int ret = 0;

	snprintf(filename, sizeof(filename), "%s/%d", VAR_SECTION_AID_LOC_DIR, uid);

	if ((fp = fopen(filename, "wb")) == NULL)
	{
		log_error("fopen(%s, wb) error: %d", filename, errno);
		return -1;
	}

	for (i = 0; i < p_section_list_pool->section_count; i++)
	{
		if (fwrite(&(p_section_list_pool->sections[i].sid), sizeof(p_section_list_pool->sections[i].sid), 1, fp) != 1)
		{
			log_error("fwrite(%s, sid) error", filename);
			ret = -2;
			break;
		}

		if (fwrite(&(section_aid_locations[i]), sizeof(section_aid_locations[i]), 1, fp) != 1)
		{
			log_error("fwrite(%s, aid) error", filename);
			ret = -2;
			break;
		}
	}

	if (fclose(fp) < 0)
	{
		log_error("fclose(%s) error: %d", filename, errno);
		ret = -1;
	}

	return ret;
}

int section_aid_locations_load(int uid)
{
	char filename[FILE_PATH_LEN];
	FILE *fp;
	int i;
	int32_t sid;
	int32_t aid;
	SECTION_LIST *p_section;
	int ret = 0;

	snprintf(filename, sizeof(filename), "%s/%d", VAR_SECTION_AID_LOC_DIR, uid);

	if ((fp = fopen(filename, "rb")) == NULL)
	{
		if (errno == ENOENT) // file not exist
		{
			return 0;
		}
		log_error("fopen(%s, rb) error: %d", filename, errno);
		return -1;
	}

	while (!feof(fp))
	{
		if (fread(&sid, sizeof(sid), 1, fp) != 1)
		{
			if (ferror(fp) == 0)
			{
				break;
			}
			log_error("fread(%s, sid) error: %d", filename, ferror(fp));
			ret = -2;
			break;
		}

		if (fread(&aid, sizeof(aid), 1, fp) != 1)
		{
			if (ferror(fp) == 0)
			{
				break;
			}
			log_error("fread(%s, aid) error: %d", filename, ferror(fp));
			ret = -2;
			break;
		}

		p_section = section_list_find_by_sid(sid);
		if (p_section == NULL)
		{
			continue; // skip section no longer exist
		}

		i = get_section_index(p_section);
		if (i < 0)
		{
			log_error("get_section_index(sid=%d) error", sid);
			ret = -3;
			break;
		}
		section_aid_locations[i] = aid;
	}

	if (fclose(fp) < 0)
	{
		log_error("fclose(%s) error: %d", filename, errno);
		ret = -1;
	}

	return ret;
}
