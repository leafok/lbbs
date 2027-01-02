/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * section_list_display
 *   - user interactive feature of section articles list
 *
 * Copyright (C) 2004-2005, 2025-2027  Ling YE <leaflet@leafok.com>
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
#include "backend.h"
#include "common.h"
#include "io.h"
#include "log.h"
#include "login.h"
#include "link_page.h"
#include "menu.h"
#include "menu_proc.h"
#include "section_list_display.h"
#include "section_favor.h"
#include "section_list_loader.h"
#include "screen.h"
#include "str_process.h"
#include "user_info_display.h"
#include "user_list_display.h"
#include "user_priv.h"
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include <unistd.h>
#include <sys/param.h>

enum _section_list_display_constant_t
{
	TITLE_SEARCH_MAX_LEN = 60,
};

static const char ex_article_action[] = "VIEW_EX_ARTICLE";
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
	char title_rewrite[BBS_article_title_max_len + 1];
	int title_f_len;
	int eol;
	int len;
	int i;
	char article_flag;
	int is_viewed;
	int is_favor;
	int name_width;
	int pad;
	time_t tm_now;

	time(&tm_now);
	name_width = (display_nickname ? BBS_nickname_max_len / 2 : BBS_username_max_len);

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

		if (p_articles[i]->tid != 0 &&
			str_rewrite_reply_title(p_articles[i]->title, title_rewrite, sizeof(title_rewrite)) == 0)
		{
			strncat(title_f, title_rewrite, sizeof(title_f) - 1 - strnlen(title_f, sizeof(title_f)));
		}
		else
		{
			strncat(title_f, p_articles[i]->title, sizeof(title_f) - 1 - strnlen(title_f, sizeof(title_f)));
		}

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
		pad = SCREEN_COLS - (14 + name_width + str_length(str_time, 1) + title_f_len);
		if (pad > 0)
		{
			prints("%*s", pad, "");
		}
	}

	for (i = article_count; i < screen_list_rows(); i++)
	{
		moveto(4 + i, 0);
		clrtoeol();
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
	prints("离开[\033[1;32m←\033[0;37m,\033[1;32me\033[0;37m] 选择[\033[1;32m↑\033[0;37m,\033[1;32m↓\033[0;37m] "
		   "阅读[\033[1;32m→\033[0;37m,\033[1;32mr\033[0;37m] 发表文章[\033[1;32mCtrl-P\033[0;37m] "
		   "砍信[\033[1;32md\033[0;37m] 求助[\033[1;32mh\033[0;37m] %s[\033[1;32mn\033[0;37m]\033[m",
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
		case 'e':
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

static int display_article_nav_key(int *p_key, const DISPLAY_CTX *p_ctx, int topic_view)
{
	// 'l'/'n' are what Cterm's mouse sends for the previous/next article areas
	switch (*p_key)
	{
	case KEY_UP:
	case KEY_PGUP:
	case KEY_HOME:
		if (p_ctx->reach_begin)
		{
			*p_key = (topic_view ? KEY_PGUP : KEY_UP);
			return 1;
		}
		break;
	case 'k':
	case 'l':
		*p_key = (topic_view ? KEY_PGUP : KEY_UP);
		return 1;
	case KEY_DOWN:
	case KEY_PGDN:
	case KEY_END:
		if (p_ctx->reach_end)
		{
			*p_key = (topic_view ? KEY_PGDN : KEY_DOWN);
			return 1;
		}
		break;
	case 'j':
	case 'n':
		*p_key = (topic_view ? KEY_PGDN : KEY_DOWN);
		return 1;
	}

	return 0;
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
	case 'r':		// Reply article
	case Ctrl('A'): // Attachment and article links
	case '=':		// First topic article
	case '\\':		// Last topic article
		return 1;
	default:
		break;
	}

	return display_article_nav_key(p_key, p_ctx, section_topic_view_mode);
}

static int display_ex_dir_article_key_handler(int *p_key, DISPLAY_CTX *p_ctx)
{
	switch (*p_key)
	{
	case 0: // Set msg
		snprintf(p_ctx->msg, sizeof(p_ctx->msg),
				 "| 返回[\033[32m←\033[33m,\033[32mESC\033[33m] "
				 "切换[\033[32m↑\033[33m/\033[32m↓\033[33m] "
				 "移动[\033[32mPgUp\033[33m/\033[32mPgDn\033[33m] "
				 "帮助[\033[32mh\033[33m] |");
		*p_key = 0;
		break;
	case Ctrl('A'): // Attachment and article links
		return 1;
	default:
		break;
	}

	return display_article_nav_key(p_key, p_ctx, 0);
}

static int section_article_display_once(const ARTICLE *p_article,
										display_data_key_handler key_handler,
										long *p_line_top, long *p_line_top_total)
{
	ARTICLE_CACHE cache;
	int width;
	int ret;
	long line_start;

	width = article_cache_width_select(screen_cols);
	if (article_cache_load_width(&cache, VAR_ARTICLE_CACHE_DIR, p_article, width) < 0)
	{
		log_error("article_cache_load_width(aid=%d, cid=%d, cols=%d) error", p_article->aid, p_article->cid, width);
		return -1;
	}

	if (user_online_update("VIEW_ARTICLE") < 0)
	{
		log_error("user_online_update(VIEW_ARTICLE) error");
	}

	// The width buckets are rendered apart, so the line count differs; keep the
	// relative position of the top line instead of the line index
	line_start = 0;
	if (*p_line_top > 0)
	{
		line_start = *p_line_top * cache.line_total / *p_line_top_total;
		line_start = MIN(line_start, MAX(0, cache.line_total - 1));
	}

	ret = display_data_ex(cache.p_data, cache.line_total, cache.line_offsets, 0,
						  key_handler, DATA_READER_HELP, &line_start);

	if (ret == KEY_RESIZE)
	{
		*p_line_top = line_start;
		*p_line_top_total = MAX(1, cache.line_total);
	}
	else
	{
		*p_line_top = 0;
	}

	if (article_cache_unload(&cache) < 0)
	{
		log_error("article_cache_unload(aid=%d, cid=%d) error", p_article->aid, p_article->cid);
		return -1;
	}

	// Update article_view_log
	if (article_view_log_set_viewed(p_article->aid, &BBS_article_view_log) < 0)
	{
		log_error("article_view_log_set_viewed(aid=%d) error", p_article->aid);
	}

	return ret;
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
	int ret;
	int loop;
	long line_top;
	long line_top_total;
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

				ret = section_article_display_once(p_articles[selected_index], display_article_key_handler,
												   &line_top, &line_top_total);
				if (ret < 0)
				{
					break;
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
			if (!bbs_backend_feature_available(BBS_BACKEND_FEATURE_USER_LIST))
			{
				feature_unavailable(NULL);
			}
			else if ((ret = query_user_info_by_uid(p_articles[selected_index]->uid, &user_info, user_intro, sizeof(user_intro))) < 0)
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
			if (!bbs_backend_feature_available(BBS_BACKEND_FEATURE_FAVOR))
			{
				feature_unavailable(NULL);
				if (section_list_draw_screen(sname, stitle, master_list, display_nickname) < 0)
				{
					log_error("section_list_draw_screen() error");
					return -2;
				}
				break;
			}
			ret = article_favor_set(p_articles[selected_index]->tid == 0
										? p_articles[selected_index]->aid
										: p_articles[selected_index]->tid,
									&BBS_article_favor, 1);
			if (ret < 0)
			{
				log_error("article_favor_set(aid=%d, 1) error",
						  p_articles[selected_index]->tid == 0 ? p_articles[selected_index]->aid : p_articles[selected_index]->tid);
			}
			else if (ret == ARTICLE_FAVOR_SET_LIMITED)
			{
				clearscr();
				prints("收藏数量已达上限");
				press_any_key();
				if (section_list_draw_screen(sname, stitle, master_list, display_nickname) < 0)
				{
					log_error("section_list_draw_screen() error");
					return -2;
				}
			}
			break;
		case UNSET_FAVOR_ARTICLE:
			if (!bbs_backend_feature_available(BBS_BACKEND_FEATURE_FAVOR))
			{
				feature_unavailable(NULL);
				if (section_list_draw_screen(sname, stitle, master_list, display_nickname) < 0)
				{
					log_error("section_list_draw_screen() error");
					return -2;
				}
				break;
			}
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
			if (!bbs_backend_feature_available(BBS_BACKEND_FEATURE_EXCERPTION))
			{
				feature_unavailable(NULL);
				if (section_list_draw_screen(sname, stitle, master_list, display_nickname) < 0)
				{
					log_error("section_list_draw_screen() error");
					return -2;
				}
				break;
			}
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
			if (bbs_backend_feature_available(BBS_BACKEND_FEATURE_USER_SEARCH))
			{
				user_list_search();
			}
			else
			{
				feature_unavailable(NULL);
			}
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
			if (!bbs_backend_feature_available(BBS_BACKEND_FEATURE_EXCERPTION))
			{
				feature_unavailable(NULL);
			}
			else if (section_list_ex_dir_display(p_section) < 0)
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

static const char SECTION_SEARCH_PROMPT[] = "查找版块: ";

typedef struct _section_list_search_ctx_t
{
	char sname[BBS_section_name_max_len + 1];
	int selected;
	int error;
} SECTION_LIST_SEARCH_CTX;

static int section_list_search_input_handler(char *buffer, int key, void *p_ctx)
{
	const int sections_per_line = 3;
	const int max_section_lines = 20;
	const int max_section_cnt = BBS_max_section;
	const int max_display_cnt = sections_per_line * max_section_lines;

	SECTION_LIST_SEARCH_CTX *p_search = (SECTION_LIST_SEARCH_CTX *)p_ctx;
	char sname_list[BBS_max_section][BBS_section_name_max_len + 1];
	int32_t sid_list[BBS_max_section];
	int ret;
	int i;
	int j;
	int ok;
	int selected = 0;

	if (key == KEY_ESC || key == Ctrl('C'))
	{
		return 0;
	}

	clrline(3, screen_rows);

	for (i = 0, ok = 1; ok && buffer[i] != '\0'; i++)
	{
		if (!(isalnum((unsigned char)buffer[i]) || buffer[i] == '_'))
		{
			ok = 0;
		}
	}
	if (ok && i > BBS_section_name_max_len)
	{
		ok = 0;
	}

	if (buffer[0] == '\0')
	{
		if (key == CR)
		{
			moveto(3, 1);
			prints("请输入版块名称或前缀");
		}
	}
	else if (!ok)
	{
		moveto(3, 1);
		prints("版块名称格式非法");
	}
	else
	{
		ret = query_section_info_by_name_prefix(buffer, max_section_cnt, sid_list, sname_list);
		if (ret < 0)
		{
			log_error("query_section_info_by_name_prefix(%s) error", buffer);
			p_search->error = -1;
			return 0;
		}

		// Keep only the sections this user may read
		for (i = 0, j = 0; i < ret; i++)
		{
			if (checkpriv(&BBS_priv, sid_list[i], S_LIST))
			{
				if (j != i)
				{
					sid_list[j] = sid_list[i];
					memcpy(sname_list[j], sname_list[i], sizeof(sname_list[j]));
				}
				j++;
			}
		}
		ret = j;

		if (ret == 0)
		{
			moveto(3, 1);
			prints("没有找到符合条件的版块");
		}
		else
		{
			for (i = 0; i < MIN(ret, max_display_cnt); i++)
			{
				moveto(4 + i / sections_per_line, 3 + i % sections_per_line * (BBS_section_name_max_len + 3));
				prints("%s", sname_list[i]);
			}
			moveto(screen_rows, 1);
			if (ret > max_display_cnt)
			{
				prints("还有更多...");
			}

			moveto(3, 1);
			if (key == CR)
			{
				snprintf(p_search->sname, sizeof(p_search->sname), "%s", sname_list[0]);
				p_search->selected = 1;
				selected = 1;
			}
			else if (ret > 1)
			{
				prints("存在多个匹配的版块，请继续输入或按\033[1;33mEnter\033[m选择第一个");
			}
			else
			{
				prints("匹配到版块: %s，按\033[1;33mEnter\033[m选择", sname_list[0]);
			}
		}
	}

	moveto(2, 1 + str_length(SECTION_SEARCH_PROMPT, 1) + str_length(buffer, 1));
	iflush();
	return (selected ? 0 : 1);
}

int section_list_search_select(char *p_sname, size_t sname_size)
{
	char prefix[BBS_section_name_max_len + 1];
	SECTION_LIST_SEARCH_CTX search_ctx;
	int len;

	if (p_sname == NULL || sname_size == 0)
	{
		log_error("NULL pointer error");
		return -1;
	}

	*p_sname = '\0';
	prefix[0] = '\0';
	memset(&search_ctx, 0, sizeof(search_ctx));

	clearscr();
	moveto(2, 1);
	prints("%s", SECTION_SEARCH_PROMPT);
	iflush();

	len = str_input_ex(prefix, sizeof(prefix), DOECHO, section_list_search_input_handler, &search_ctx);
	if (len < 0 || search_ctx.error < 0)
	{
		return -1;
	}

	if (search_ctx.selected)
	{
		snprintf(p_sname, sname_size, "%s", search_ctx.sname);
		clrline(3, screen_rows);
		return 1;
	}

	return 0;
}

int section_list_search(void)
{
	char sname[BBS_section_name_max_len + 1];
	int ret;

	ret = section_list_search_select(sname, sizeof(sname));
	if (ret != 1)
	{
		return ret;
	}

	return section_list_display(sname, 0);
}

enum _section_board_filter_t
{
	SECTION_BOARD_FILTER_GROUP = 0,
	SECTION_BOARD_FILTER_ALL,
	SECTION_BOARD_FILTER_CLASS,
	SECTION_BOARD_FILTER_FAVOR,
	SECTION_BOARD_FILTER_EX_CLASS,
};

typedef struct _section_board_entry_t
{
	int32_t sid;
	int32_t class_id;
	int32_t section_sort_order;
	int32_t visible_article_count;
	int read_user_level;
	char class_name[BBS_section_class_name_max_len + 1];
	char class_title[BBS_section_class_title_max_len + 1];
	char sname[BBS_section_name_max_len + 1];
	char stitle[BBS_section_title_max_len + 1];
	char master_list[(BBS_username_max_len + 1) * 3 + 1];
	int32_t ex_article_count;
	time_t ex_menu_tm;
	int is_favor;
} SECTION_BOARD_ENTRY;

typedef struct _section_group_entry_t
{
	int32_t class_id;
	int32_t section_count;
	char class_name[BBS_section_class_name_max_len + 1];
	char class_title[BBS_section_class_title_max_len + 1];
} SECTION_GROUP_ENTRY;

static const char SECTION_BOARD_HINT[] =
	"  主选单[\033[1;32m←\033[0;37m,\033[1;32me\033[0;37m] "
	"阅读[\033[1;32m→\033[0;37m,\033[1;32mr\033[0;37m] "
	"选择[\033[1;32m↑\033[0;37m,\033[1;32m↓\033[0;37m] "
	"添加[\033[1;32ma\033[0;37m,\033[1;32mA\033[0;37m] "
	"搜寻[\033[1;32m/\033[0;37m] "
	"求助[\033[1;32mh\033[0;37m]";

static const char SECTION_GROUP_HEADER[] =
	"\033[44;37m    \033[1;37m版块数量  栏目名称                        中  文  叙  述                    \033[m";

static const char SECTION_BOARD_HEADER[] =
	"\033[44;37m    \033[1;37m文章数量  版块名称              栏  目    中  文  叙  述        版  主      \033[m";
static const char SECTION_EX_BOARD_HEADER[] =
	"\033[44;37m    \033[1;37m文章数量  版块名称              栏  目    中  文  叙  述        更新时间    \033[m";

static int section_board_group_visible(void)
{
	return (checkpriv(&BBS_priv, 0, S_LIST) != 0 && checklevel2(&BBS_priv, 0) != 0);
}

static int section_board_entry_visible(const SECTION_BOARD_ENTRY *p_entry)
{
	return (checkpriv(&BBS_priv, 0, S_LIST) != 0 &&
			checkpriv(&BBS_priv, p_entry->sid, S_LIST) != 0 &&
			checklevel2(&BBS_priv, p_entry->read_user_level) != 0);
}

static int section_board_entry_favor_visible(const SECTION_BOARD_ENTRY *p_entry)
{
	MENU_ITEM item;

	memset(&item, 0, sizeof(item));
	item.priv = p_entry->sid;
	item.level = p_entry->read_user_level;
	return (favor_section_filter(&item) != 0);
}

static int section_board_snapshot(SECTION_BOARD_ENTRY entries[], int max_entries,
								  int mode, int32_t class_id)
{
	SECTION_BOARD_ENTRY entry;
	SECTION_CLASS *p_class;
	SECTION_LIST *p_section;
	int section_cnt;
	int order_cnt;
	int entry_cnt = 0;
	int global_locked = 0;
	int include;
	int ret = 0;
	int i;
	int32_t index;

	if (entries == NULL || max_entries <= 0)
	{
		log_error("NULL pointer error");
		return -1;
	}
	if (p_section_list_pool == NULL)
	{
		log_error("section_list not initialized");
		return -1;
	}

	// Block a reload's global write lock for the whole snapshot so every section and the
	// order index come from the same reload generation.
	if (section_list_rd_lock(NULL) < 0)
	{
		log_error("section_list_rd_lock(sid=0) error");
		return -2;
	}
	global_locked = 1;

	section_cnt = MIN(p_section_list_pool->section_count, BBS_max_section);
	order_cnt = MIN(p_section_list_pool->order_index_count, section_cnt);
	if (order_cnt < 0)
	{
		order_cnt = 0;
	}

	for (i = 0; i < order_cnt && entry_cnt < max_entries; i++)
	{
		index = p_section_list_pool->order_indexes[i];
		if (index < 0 || index >= section_cnt)
		{
			log_error("Invalid section order index %d at %d", (int)index, i);
			ret = -2;
			break;
		}
		p_section = p_section_list_pool->sections + index;

		if (section_list_rd_lock(p_section) < 0)
		{
			log_error("section_list_rd_lock(sid=%d) error", p_section->sid);
			ret = -2;
			break;
		}

		include = 0;
		if (p_section->enable &&
			((mode != SECTION_BOARD_FILTER_CLASS && mode != SECTION_BOARD_FILTER_EX_CLASS) ||
			 p_section->class_id == class_id))
		{
			memset(&entry, 0, sizeof(entry));
			entry.sid = p_section->sid;
			entry.class_id = p_section->class_id;
			entry.section_sort_order = p_section->section_sort_order;
			entry.visible_article_count = p_section->visible_article_count;
			entry.read_user_level = p_section->read_user_level;
			memcpy(entry.sname, p_section->sname, sizeof(entry.sname));
			memcpy(entry.stitle, p_section->stitle, sizeof(entry.stitle));
			memcpy(entry.master_list, p_section->master_list, sizeof(entry.master_list));
			entry.sname[sizeof(entry.sname) - 1] = '\0';
			entry.stitle[sizeof(entry.stitle) - 1] = '\0';
			entry.master_list[sizeof(entry.master_list) - 1] = '\0';
			entry.ex_article_count = p_section->ex_article_count;
			entry.ex_menu_tm = p_section->ex_menu_tm;
			entry.is_favor = section_favor_check(p_section->sid, &BBS_section_favor);
			if (entry.is_favor < 0)
			{
				log_error("section_favor_check(sid=%d) error", p_section->sid);
				entry.is_favor = 0;
			}
			p_class = section_class_find_by_id(p_section->class_id);
			if (p_class != NULL)
			{
				memcpy(entry.class_name, p_class->name, sizeof(entry.class_name));
				memcpy(entry.class_title, p_class->title, sizeof(entry.class_title));
			}
			else
			{
				entry.class_name[0] = '\0';
				entry.class_title[0] = '\0';
			}
			entry.class_name[sizeof(entry.class_name) - 1] = '\0';
			entry.class_title[sizeof(entry.class_title) - 1] = '\0';
			include = 1;
		}

		if (section_list_rd_unlock(p_section) < 0)
		{
			log_error("section_list_rd_unlock(sid=%d) error", p_section->sid);
			ret = -2;
			break;
		}

		if (!include)
		{
			continue;
		}
		if (mode == SECTION_BOARD_FILTER_CLASS || mode == SECTION_BOARD_FILTER_ALL ||
			mode == SECTION_BOARD_FILTER_EX_CLASS)
		{
			if (!section_board_entry_visible(&entry))
			{
				continue;
			}
		}
		else if (mode == SECTION_BOARD_FILTER_FAVOR)
		{
			if (!section_board_entry_favor_visible(&entry))
			{
				continue;
			}
		}
		else if (mode != SECTION_BOARD_FILTER_GROUP)
		{
			log_error("Unknown section board filter %d", mode);
			ret = -1;
			break;
		}

		entries[entry_cnt++] = entry;
	}

	if (global_locked && section_list_rd_unlock(NULL) < 0)
	{
		log_error("section_list_rd_unlock(sid=0) error");
		if (ret == 0)
		{
			ret = -2;
		}
	}

	return (ret < 0 ? ret : entry_cnt);
}

static int section_board_group_snapshot(SECTION_GROUP_ENTRY groups[], int max_groups)
{
	SECTION_LIST *p_section;
	SECTION_CLASS *p_class;
	SECTION_GROUP_ENTRY *p_group;
	int section_cnt;
	int order_cnt;
	int group_cnt = 0;
	int global_locked = 0;
	int ret = 0;
	int i;
	int j;
	int32_t index;
	int32_t class_id;

	if (groups == NULL || max_groups <= 0)
	{
		log_error("NULL pointer error");
		return -1;
	}
	if (p_section_list_pool == NULL)
	{
		log_error("section_list not initialized");
		return -1;
	}

	if (section_list_rd_lock(NULL) < 0)
	{
		log_error("section_list_rd_lock(sid=0) error");
		return -2;
	}
	global_locked = 1;

	section_cnt = MIN(p_section_list_pool->section_count, BBS_max_section);
	order_cnt = MIN(p_section_list_pool->order_index_count, section_cnt);
	if (order_cnt < 0)
	{
		order_cnt = 0;
	}

	for (i = 0; i < order_cnt; i++)
	{
		index = p_section_list_pool->order_indexes[i];
		if (index < 0 || index >= section_cnt)
		{
			log_error("Invalid section order index %d at %d", (int)index, i);
			ret = -2;
			break;
		}
		p_section = p_section_list_pool->sections + index;

		if (section_list_rd_lock(p_section) < 0)
		{
			log_error("section_list_rd_lock(sid=%d) error", p_section->sid);
			ret = -2;
			break;
		}
		if (p_section->enable &&
			section_board_group_visible() &&
			checkpriv(&BBS_priv, p_section->sid, S_LIST) &&
			checklevel2(&BBS_priv, p_section->read_user_level))
		{
			class_id = p_section->class_id;
		}
		else
		{
			class_id = -1;
		}
		if (section_list_rd_unlock(p_section) < 0)
		{
			log_error("section_list_rd_unlock(sid=%d) error", p_section->sid);
			ret = -2;
			break;
		}
		if (class_id < 0)
		{
			continue;
		}

		p_group = NULL;
		for (j = 0; j < group_cnt; j++)
		{
			if (groups[j].class_id == class_id)
			{
				p_group = &groups[j];
				break;
			}
		}
		if (p_group == NULL)
		{
			if (group_cnt >= max_groups)
			{
				break;
			}
			p_group = &groups[group_cnt++];
			memset(p_group, 0, sizeof(*p_group));
			p_group->class_id = class_id;
			p_class = section_class_find_by_id(class_id);
			if (p_class != NULL)
			{
				memcpy(p_group->class_name, p_class->name, sizeof(p_group->class_name));
				memcpy(p_group->class_title, p_class->title, sizeof(p_group->class_title));
			}
		}
		p_group->section_count++;
	}

	if (global_locked && section_list_rd_unlock(NULL) < 0)
	{
		log_error("section_list_rd_unlock(sid=0) error");
		if (ret == 0)
		{
			ret = -2;
		}
	}

	return (ret < 0 ? ret : group_cnt);
}

static void section_board_format_group(char *buf, size_t buf_size, const SECTION_GROUP_ENTRY *p_group)
{
	int name_len = (int)strlen(p_group->class_name);

	snprintf(buf, buf_size, "%6d ＋  %s%*s[%s]",
			 (int)p_group->section_count,
			 p_group->class_name,
			 MAX(0, 32 - name_len), "",
			 p_group->class_title);
}

static void section_board_format_entry(char *buf, size_t buf_size, const SECTION_BOARD_ENTRY *p_entry)
{
	char master_list[sizeof(p_entry->master_list)];
	size_t master_start = 0;
	size_t master_len = 0;
	int sname_len;
	int class_title_width;
	int stitle_width;

	// Match the old generated menu: only the highest-ranked master is shown, keeping the row
	// within the 80-column layout.
	while (master_start < sizeof(p_entry->master_list) &&
		   p_entry->master_list[master_start] != '\0' &&
		   isspace((unsigned char)p_entry->master_list[master_start]))
	{
		master_start++;
	}
	while (master_start + master_len < sizeof(p_entry->master_list) &&
		   p_entry->master_list[master_start + master_len] != '\0' &&
		   !isspace((unsigned char)p_entry->master_list[master_start + master_len]))
	{
		master_len++;
	}
	if (master_len >= sizeof(master_list))
	{
		master_len = sizeof(master_list) - 1;
	}
	memcpy(master_list, p_entry->master_list + master_start, master_len);
	master_list[master_len] = '\0';

	sname_len = (int)strlen(p_entry->sname);
	class_title_width = str_length_mode(p_entry->class_title, 1, STR_WIDTH_MODE_WIDEST);
	stitle_width = str_length_mode(p_entry->stitle, 1, STR_WIDTH_MODE_WIDEST);

	snprintf(buf, buf_size, "%6d ＋ %c%s%*s[%s]%*s%s%*s%s",
			 (int)p_entry->visible_article_count,
			 (p_entry->is_favor ? '@' : ' '),
			 p_entry->sname,
			 MAX(0, 20 - sname_len), "",
			 p_entry->class_title,
			 MAX(0, 10 - class_title_width), "",
			 p_entry->stitle,
			 MAX(0, 22 - stitle_width), "",
			 (master_len > 0 ? master_list : "诚征版主中"));
}

static void section_board_format_ex_entry(char *buf, size_t buf_size, const SECTION_BOARD_ENTRY *p_entry)
{
	char date_str[16] = "";
	struct tm tm_ex;
	int sname_len;
	int class_title_width;
	int stitle_width;

	if (p_entry->ex_menu_tm > 0 && localtime_r(&p_entry->ex_menu_tm, &tm_ex) != NULL)
	{
		strftime(date_str, sizeof(date_str), "%Y.%m.%d", &tm_ex);
	}

	sname_len = (int)strlen(p_entry->sname);
	class_title_width = str_length_mode(p_entry->class_title, 1, STR_WIDTH_MODE_WIDEST);
	stitle_width = str_length_mode(p_entry->stitle, 1, STR_WIDTH_MODE_WIDEST);

	snprintf(buf, buf_size, "%6d ＋ %c%s%*s[%s]%*s%s%*s%s",
			 (int)p_entry->ex_article_count,
			 (p_entry->is_favor ? '@' : ' '),
			 p_entry->sname,
			 MAX(0, 20 - sname_len), "",
			 p_entry->class_title,
			 MAX(0, 10 - class_title_width), "",
			 p_entry->stitle,
			 MAX(0, 22 - stitle_width), "",
			 date_str);
}

typedef void (*section_board_format_entry_fn)(char *buf, size_t buf_size, const SECTION_BOARD_ENTRY *p_entry);

static void section_board_draw_row(int row, char *text)
{
	int eol = 0;
	int display_len = 0;
	int len;

	len = split_line(text, MAX(1, screen_cols - 3), &eol, &display_len, 0);
	if (len >= 0 && text[len] != '\0')
	{
		text[len] = '\0';
	}

	moveto(row, 1);
	outc(' ');
	moveto(row, 4);
	prints("%s", text);
}

static void section_board_draw_groups(const SECTION_GROUP_ENTRY groups[], int group_count, int item_pos)
{
	char text[LINE_BUFFER_LEN];
	int page_size = MAX(1, screen_list_rows());
	int page_start = (item_pos / page_size) * page_size;
	int page_end = MIN(group_count, page_start + page_size);
	int i;

	clrline(4, 3 + page_size);
	for (i = page_start; i < page_end; i++)
	{
		section_board_format_group(text, sizeof(text), &groups[i]);
		section_board_draw_row(4 + (i - page_start), text);
	}
	if (group_count > 0)
	{
		moveto(4 + (item_pos - page_start), 1);
		outc('>');
	}
}

static void section_board_draw_entries(const SECTION_BOARD_ENTRY entries[], int entry_count, int item_pos,
									   section_board_format_entry_fn format_entry)
{
	char text[LINE_BUFFER_LEN];
	int page_size = MAX(1, screen_list_rows());
	int page_start = (item_pos / page_size) * page_size;
	int page_end = MIN(entry_count, page_start + page_size);
	int i;

	clrline(4, 3 + page_size);
	for (i = page_start; i < page_end; i++)
	{
		format_entry(text, sizeof(text), &entries[i]);
		section_board_draw_row(4 + (i - page_start), text);
	}
	if (entry_count > 0)
	{
		moveto(4 + (item_pos - page_start), 1);
		outc('>');
	}
}

static void section_board_draw_screen(const char *title, int group_view)
{
	clearscr();
	show_top(title, BBS_name, "");
	moveto(2, 0);
	prints("%s", SECTION_BOARD_HINT);
	moveto(3, 0);
	prints("%s", group_view ? SECTION_GROUP_HEADER : SECTION_BOARD_HEADER);
	show_bottom("");
}

static void section_ex_board_draw_screen(const char *title)
{
	clearscr();
	show_top(title, BBS_name, "");
	moveto(2, 0);
	prints("%s", SECTION_BOARD_HINT);
	moveto(3, 0);
	prints("%s", SECTION_EX_BOARD_HEADER);
	show_bottom("");
}

static void section_board_notice_empty(void)
{
	moveto(2, 0);
	clrtoeol();
	prints("没有可选项");
	press_any_key();
}

static int section_board_move_pos(int item_pos, int item_count, int ch)
{
	int page_size = MAX(1, screen_list_rows());
	int page_id;
	int page_count;

	if (item_count <= 0)
	{
		return 0;
	}
	if (item_pos >= item_count)
	{
		item_pos = item_count - 1;
	}
	if (item_pos < 0)
	{
		item_pos = 0;
	}

	switch (ch)
	{
	case KEY_HOME:
		return 0;
	case '$':
	case KEY_END:
		return item_count - 1;
	case KEY_UP:
		return (item_pos > 0 ? item_pos - 1 : item_count - 1);
	case KEY_DOWN:
		return (item_pos + 1 < item_count ? item_pos + 1 : 0);
	case Ctrl('B'):
	case KEY_PGUP:
		page_id = item_pos / page_size;
		return (page_id > 0 ? page_id * page_size - 1 : item_count - 1);
	case Ctrl('F'):
	case ' ':
	case KEY_PGDN:
		page_id = item_pos / page_size;
		page_count = (item_count + page_size - 1) / page_size;
		return (page_id + 1 < page_count ? (page_id + 1) * page_size : 0);
	}

	return item_pos;
}

typedef struct _section_board_search_ctx_t
{
	const SECTION_BOARD_ENTRY *entries;
	int entry_count;
	int base_item_pos;
	SECTION_BOARD_ENTRY *p_matches;
	section_board_format_entry_fn format_entry;
	char sname[BBS_section_name_max_len + 1];
	int selected;
} SECTION_BOARD_SEARCH_CTX;

static int section_board_filter_entries(const SECTION_BOARD_ENTRY entries[], int entry_count,
										const char *prefix, SECTION_BOARD_ENTRY matches[])
{
	size_t prefix_len = strlen(prefix);
	int match_count = 0;
	int i;

	for (i = 0; i < entry_count; i++)
	{
		if (strncasecmp(entries[i].sname, prefix, prefix_len) == 0)
		{
			matches[match_count++] = entries[i];
		}
	}

	return match_count;
}

static int section_board_search_input_handler(char *buffer, int key, void *p_ctx)
{
	SECTION_BOARD_SEARCH_CTX *p_search = (SECTION_BOARD_SEARCH_CTX *)p_ctx;
	int match_count = 0;
	int valid;
	int i;

	if (key == KEY_ESC || key == Ctrl('C') || (key == CR && buffer[0] == '\0'))
	{
		return 0;
	}

	if (buffer[0] == '\0')
	{
		section_board_draw_entries(p_search->entries, p_search->entry_count, p_search->base_item_pos,
								   p_search->format_entry);
	}
	else
	{
		valid = 1;
		for (i = 0; buffer[i] != '\0'; i++)
		{
			if (!(isalnum((unsigned char)buffer[i]) || buffer[i] == '_'))
			{
				valid = 0;
				break;
			}
		}
		if (valid && i > BBS_section_name_max_len)
		{
			valid = 0;
		}

		if (!valid)
		{
			section_board_draw_entries(p_search->p_matches, 0, 0, p_search->format_entry);
		}
		else
		{
			match_count = section_board_filter_entries(p_search->entries, p_search->entry_count,
													   buffer, p_search->p_matches);
			section_board_draw_entries(p_search->p_matches, match_count, 0, p_search->format_entry);

			if (key == CR && match_count > 0)
			{
				snprintf(p_search->sname, sizeof(p_search->sname), "%s", p_search->p_matches[0].sname);
				p_search->selected = 1;
				moveto(2, 1 + str_length(SECTION_SEARCH_PROMPT, 1) + str_length(buffer, 1));
				iflush();
				return 0;
			}
		}
	}

	moveto(2, 1 + str_length(SECTION_SEARCH_PROMPT, 1) + str_length(buffer, 1));
	iflush();
	return 1;
}

static int section_board_inline_search(const SECTION_BOARD_ENTRY entries[], int entry_count,
									   int base_item_pos, section_board_format_entry_fn format_entry,
									   char *p_sname, size_t sname_size)
{
	SECTION_BOARD_ENTRY matches[BBS_max_section];
	SECTION_BOARD_SEARCH_CTX search_ctx;
	char prefix[BBS_section_name_max_len + 1];
	int len;

	if (p_sname == NULL || sname_size == 0)
	{
		log_error("NULL pointer error");
		return -1;
	}

	p_sname[0] = '\0';
	memset(&search_ctx, 0, sizeof(search_ctx));
	search_ctx.entries = entries;
	search_ctx.entry_count = entry_count;
	search_ctx.base_item_pos = base_item_pos;
	search_ctx.p_matches = matches;
	search_ctx.format_entry = format_entry;

	moveto(2, 0);
	clrtoeol();
	moveto(2, 1);
	prints("%s", SECTION_SEARCH_PROMPT);
	iflush();

	len = str_input_ex(prefix, sizeof(prefix), DOECHO, section_board_search_input_handler, &search_ctx);
	if (len < 0)
	{
		return -1;
	}

	if (search_ctx.selected)
	{
		snprintf(p_sname, sname_size, "%s", search_ctx.sname);
		return 1;
	}

	return 0;
}

static void section_list_ex_open_section(const char *sname);

static void section_list_board_display(int mode, int32_t class_id, const char *title)
{
	SECTION_BOARD_ENTRY entries[BBS_max_section];
	char sname[BBS_section_name_max_len + 1];
	int is_ex = (mode == SECTION_BOARD_FILTER_EX_CLASS);
	section_board_format_entry_fn format_entry = (is_ex ? section_board_format_ex_entry : section_board_format_entry);
	int item_pos = 0;
	int entry_count = 0;
	int full_redraw = 1;
	int need_redraw = 1;
	int ch;

	while (!SYS_server_exit)
	{
		if (full_redraw || need_redraw)
		{
			entry_count = section_board_snapshot(entries, BBS_max_section, mode, class_id);
			if (entry_count < 0)
			{
				log_error("section_board_snapshot() error");
				return;
			}
			if (entry_count == 0)
			{
				section_board_notice_empty();
				return;
			}
			if (item_pos >= entry_count)
			{
				item_pos = entry_count - 1;
			}
			if (item_pos < 0)
			{
				item_pos = 0;
			}

			if (full_redraw)
			{
				if (is_ex)
				{
					section_ex_board_draw_screen(title);
				}
				else
				{
					section_board_draw_screen(title, 0);
				}
				full_redraw = 0;
			}
			section_board_draw_entries(entries, entry_count, item_pos, format_entry);
			iflush();
			need_redraw = 0;
		}

		ch = igetch(100);
		if (ch != KEY_NULL && ch != KEY_TIMEOUT)
		{
			BBS_last_access_tm = time(NULL);
			if (user_online_update(NULL) < 0)
			{
				log_error("user_online_update(NULL) error");
			}
		}

		switch (ch)
		{
		case KEY_NULL:
			return;
		case KEY_TIMEOUT:
			if (time(NULL) - BBS_last_access_tm >= BBS_max_user_idle_time)
			{
				return;
			}
			continue;
		case KEY_ESC:
		case KEY_LEFT:
		case 'e':
			return;
		case CR:
		case KEY_RIGHT:
		case 'r':
			snprintf(sname, sizeof(sname), "%s", entries[item_pos].sname);
			if (is_ex)
			{
				section_list_ex_open_section(sname);
			}
			else if (section_list_display(sname, 0) < 0)
			{
				log_error("section_list_display(%s) error", sname);
			}
			full_redraw = 1;
			break;
		case '/':
		{
			int search_ret;

			search_ret = section_board_inline_search(entries, entry_count, item_pos,
													 format_entry, sname, sizeof(sname));
			if (search_ret < 0)
			{
				return;
			}
			if (search_ret > 0)
			{
				if (is_ex)
				{
					section_list_ex_open_section(sname);
				}
				else if (section_list_display(sname, 0) < 0)
				{
					log_error("section_list_display(%s) error", sname);
				}
			}
			full_redraw = 1;
		}
		break;
		case 'h':
			display_file(DATA_ARTICLE_HELP, 1);
			full_redraw = 1;
			break;
		case 'H':
			show_top10_menu(NULL);
			full_redraw = 1;
			break;
		case 'a':
		case 'd':
		{
			int ret;

			if (!bbs_backend_feature_available(BBS_BACKEND_FEATURE_FAVOR))
			{
				feature_unavailable(NULL);
				full_redraw = 1;
				break;
			}
			if (ch == 'd')
			{
				char confirm_buf[2] = "N";
				char confirm_prompt[BBS_section_name_max_len + 64];
				int confirm_ret;

				snprintf(confirm_prompt, sizeof(confirm_prompt),
						 "确定删除收藏版块 %s 吗[y/N]? ", entries[item_pos].sname);
				moveto(1, 0);
				clrtoeol();
				confirm_ret = get_data(1, 1, confirm_prompt, confirm_buf, sizeof(confirm_buf), 1);
				if (confirm_ret < 0 || toupper((unsigned char)confirm_buf[0]) != 'Y')
				{
					full_redraw = 1;
					break;
				}
			}
			ret = section_favor_set(entries[item_pos].sid, &BBS_section_favor, ch == 'a' ? 1 : 0);
			if (ret < 0)
			{
				log_error("section_favor_set(sid=%d, %d) error", entries[item_pos].sid, ch == 'a' ? 1 : 0);
			}
			else if (ret == SECTION_FAVOR_SET_LIMITED)
			{
				clearscr();
				prints("收藏数量已达上限");
				press_any_key();
				full_redraw = 1;
			}
			else if (ret != SECTION_FAVOR_SET_NO_CHANGE)
			{
				if (ch == 'd')
				{
					full_redraw = 1;
				}
				else
				{
					need_redraw = 1;
				}
			}
			else if (ch == 'd')
			{
				full_redraw = 1;
			}
		}
		break;
		case 'A':
		{
			int search_ret;
			int ret;
			char confirm_buf[2] = "Y";
			char confirm_prompt[BBS_section_name_max_len + 64];
			SECTION_LIST *p_section;

			if (!bbs_backend_feature_available(BBS_BACKEND_FEATURE_FAVOR))
			{
				feature_unavailable(NULL);
				full_redraw = 1;
				break;
			}
			search_ret = section_list_search_select(sname, sizeof(sname));
			if (search_ret < 0)
			{
				log_error("section_list_search_select() error");
				full_redraw = 1;
				break;
			}
			if (search_ret == 1)
			{
				p_section = section_list_find_by_name(sname);
				if (p_section == NULL)
				{
					log_error("Section %s not found", sname);
					full_redraw = 1;
					break;
				}
				snprintf(confirm_prompt, sizeof(confirm_prompt), "确定收藏版块 %s 吗(Y/n)? ", sname);
				moveto(1, 0);
				clrtoeol();
				search_ret = get_data(1, 1, confirm_prompt, confirm_buf, sizeof(confirm_buf), 1);
				if (search_ret >= 0 && confirm_buf[0] != 'n' && confirm_buf[0] != 'N')
				{
					ret = section_favor_set(p_section->sid, &BBS_section_favor, 1);
					if (ret < 0)
					{
						log_error("section_favor_set(sid=%d, 1) error", p_section->sid);
					}
					else if (ret == SECTION_FAVOR_SET_LIMITED)
					{
						clearscr();
						prints("收藏数量已达上限");
						press_any_key();
					}
				}
			}
			full_redraw = 1;
		}
		break;
		case KEY_UP:
		case KEY_DOWN:
		case KEY_PGUP:
		case KEY_PGDN:
		case KEY_HOME:
		case KEY_END:
		case Ctrl('B'):
		case Ctrl('F'):
		case ' ':
		case '$':
		{
			int new_pos = section_board_move_pos(item_pos, entry_count, ch);
			if (new_pos != item_pos)
			{
				item_pos = new_pos;
				need_redraw = 1;
			}
		}
		break;
		case KEY_RESIZE:
			if (screen_wait_min_size() < 0)
			{
				return;
			}
			full_redraw = 1;
			break;
		default:
			break;
		}
	}
}

static void section_list_class_display(int32_t class_id, const char *class_title)
{
	char title[BBS_section_class_title_max_len + 3];

	snprintf(title, sizeof(title), "[%s]", class_title != NULL ? class_title : "");
	section_list_board_display(SECTION_BOARD_FILTER_CLASS, class_id, title);
}

int section_list_all_display(void)
{
	section_list_board_display(SECTION_BOARD_FILTER_ALL, 0, "[版块列表]");
	return 0;
}

int section_list_favor_display(void)
{
	section_list_board_display(SECTION_BOARD_FILTER_FAVOR, 0, "[版块收藏]");
	return 0;
}

static const char SECTION_GROUP_SEARCH_PROMPT[] = "查找栏目: ";

typedef struct _section_group_search_ctx_t
{
	const SECTION_GROUP_ENTRY *groups;
	int group_count;
	int base_item_pos;
	SECTION_GROUP_ENTRY *p_matches;
	int32_t class_id;
	char class_title[BBS_section_class_title_max_len + 1];
	int selected;
} SECTION_GROUP_SEARCH_CTX;

static int section_group_filter_entries(const SECTION_GROUP_ENTRY groups[], int group_count,
										const char *prefix, SECTION_GROUP_ENTRY matches[])
{
	size_t prefix_len = strlen(prefix);
	int match_count = 0;
	int i;

	for (i = 0; i < group_count; i++)
	{
		if (strncasecmp(groups[i].class_name, prefix, prefix_len) == 0)
		{
			matches[match_count++] = groups[i];
		}
	}

	return match_count;
}

static int section_group_search_input_handler(char *buffer, int key, void *p_ctx)
{
	SECTION_GROUP_SEARCH_CTX *p_search = (SECTION_GROUP_SEARCH_CTX *)p_ctx;
	int match_count = 0;
	int valid;
	int i;

	if (key == KEY_ESC || key == Ctrl('C') || (key == CR && buffer[0] == '\0'))
	{
		return 0;
	}

	if (buffer[0] == '\0')
	{
		section_board_draw_groups(p_search->groups, p_search->group_count, p_search->base_item_pos);
	}
	else
	{
		valid = 1;
		for (i = 0; buffer[i] != '\0'; i++)
		{
			if (!(isalnum((unsigned char)buffer[i]) || buffer[i] == '_'))
			{
				valid = 0;
				break;
			}
		}
		if (valid && i > BBS_section_class_name_max_len)
		{
			valid = 0;
		}

		if (!valid)
		{
			section_board_draw_groups(p_search->p_matches, 0, 0);
		}
		else
		{
			match_count = section_group_filter_entries(p_search->groups, p_search->group_count,
													   buffer, p_search->p_matches);
			section_board_draw_groups(p_search->p_matches, match_count, 0);

			if (key == CR && match_count > 0)
			{
				p_search->class_id = p_search->p_matches[0].class_id;
				snprintf(p_search->class_title, sizeof(p_search->class_title), "%s",
						 p_search->p_matches[0].class_title);
				p_search->selected = 1;
				moveto(2, 1 + str_length(SECTION_GROUP_SEARCH_PROMPT, 1) + str_length(buffer, 1));
				iflush();
				return 0;
			}
		}
	}

	moveto(2, 1 + str_length(SECTION_GROUP_SEARCH_PROMPT, 1) + str_length(buffer, 1));
	iflush();
	return 1;
}

static int section_group_inline_search(const SECTION_GROUP_ENTRY groups[], int group_count,
									   int base_item_pos, int32_t *p_class_id,
									   char *p_class_title, size_t title_size)
{
	SECTION_GROUP_ENTRY matches[BBS_max_class];
	SECTION_GROUP_SEARCH_CTX search_ctx;
	char prefix[BBS_section_class_name_max_len + 1];
	int len;

	if (p_class_id == NULL || p_class_title == NULL || title_size == 0)
	{
		log_error("NULL pointer error");
		return -1;
	}

	*p_class_id = 0;
	p_class_title[0] = '\0';
	memset(&search_ctx, 0, sizeof(search_ctx));
	search_ctx.groups = groups;
	search_ctx.group_count = group_count;
	search_ctx.base_item_pos = base_item_pos;
	search_ctx.p_matches = matches;

	moveto(2, 0);
	clrtoeol();
	moveto(2, 1);
	prints("%s", SECTION_GROUP_SEARCH_PROMPT);
	iflush();

	len = str_input_ex(prefix, sizeof(prefix), DOECHO, section_group_search_input_handler, &search_ctx);
	if (len < 0)
	{
		return -1;
	}

	if (search_ctx.selected)
	{
		*p_class_id = search_ctx.class_id;
		snprintf(p_class_title, title_size, "%s", search_ctx.class_title);
		return 1;
	}

	return 0;
}

static void section_list_ex_open_section(const char *sname)
{
	SECTION_LIST *p_section;

	p_section = section_list_find_by_name(sname);
	if (p_section == NULL)
	{
		log_error("Section %s not found", sname != NULL ? sname : "");
		return;
	}

	if (section_list_ex_dir_display(p_section) < 0)
	{
		log_error("section_list_ex_dir_display(sid=%d) error", p_section->sid);
	}
}

static void section_list_ex_class_display(int32_t class_id, const char *class_title)
{
	char title[BBS_section_class_title_max_len + 16];

	snprintf(title, sizeof(title), "精华区 > %s", class_title != NULL ? class_title : "");
	section_list_board_display(SECTION_BOARD_FILTER_EX_CLASS, class_id, title);
}

static int section_list_group_display_mode(int ex_only)
{
	// One group per class-table slot; classes beyond BBS_max_class cannot be synced
	SECTION_GROUP_ENTRY groups[BBS_max_class];
	char class_title[BBS_section_class_title_max_len + 1];
	int item_pos = 0;
	int group_count = 0;
	int full_redraw = 1;
	int need_redraw = 1;
	int ch;

	while (!SYS_server_exit)
	{
		if (full_redraw || need_redraw)
		{
			group_count = section_board_group_snapshot(groups, BBS_max_class);
			if (group_count < 0)
			{
				log_error("section_board_group_snapshot() error");
				return -1;
			}
			if (!section_board_group_visible())
			{
				group_count = 0;
			}
			if (group_count == 0)
			{
				section_board_notice_empty();
				return 0;
			}
			if (item_pos >= group_count)
			{
				item_pos = group_count - 1;
			}
			if (item_pos < 0)
			{
				item_pos = 0;
			}

			if (full_redraw)
			{
				section_board_draw_screen(ex_only ? "精华公布栏" : "[栏目列表]", 1);
				full_redraw = 0;
			}
			section_board_draw_groups(groups, group_count, item_pos);
			iflush();
			need_redraw = 0;
		}

		ch = igetch(100);
		if (ch != KEY_NULL && ch != KEY_TIMEOUT)
		{
			BBS_last_access_tm = time(NULL);
			if (user_online_update(NULL) < 0)
			{
				log_error("user_online_update(NULL) error");
			}
		}

		switch (ch)
		{
		case KEY_NULL:
			return 0;
		case KEY_TIMEOUT:
			if (time(NULL) - BBS_last_access_tm >= BBS_max_user_idle_time)
			{
				return 0;
			}
			continue;
		case KEY_ESC:
		case KEY_LEFT:
		case 'e':
			return 0;
		case CR:
		case KEY_RIGHT:
		case 'r':
			snprintf(class_title, sizeof(class_title), "%s", groups[item_pos].class_title);
			if (ex_only)
			{
				section_list_ex_class_display(groups[item_pos].class_id, class_title);
			}
			else
			{
				section_list_class_display(groups[item_pos].class_id, class_title);
			}
			full_redraw = 1;
			break;
		case '/':
		{
			int32_t class_id = 0;
			char search_title[BBS_section_class_title_max_len + 1];
			int search_ret;

			search_ret = section_group_inline_search(groups, group_count, item_pos,
													 &class_id, search_title, sizeof(search_title));
			if (search_ret < 0)
			{
				return 0;
			}
			if (search_ret > 0)
			{
				if (ex_only)
				{
					section_list_ex_class_display(class_id, search_title);
				}
				else
				{
					section_list_class_display(class_id, search_title);
				}
			}
			full_redraw = 1;
		}
		break;
		case 'h':
			display_file(DATA_ARTICLE_HELP, 1);
			full_redraw = 1;
			break;
		case 'H':
			show_top10_menu(NULL);
			full_redraw = 1;
			break;
		case KEY_UP:
		case KEY_DOWN:
		case KEY_PGUP:
		case KEY_PGDN:
		case KEY_HOME:
		case KEY_END:
		case Ctrl('B'):
		case Ctrl('F'):
		case ' ':
		case '$':
		{
			int new_pos = section_board_move_pos(item_pos, group_count, ch);
			if (new_pos != item_pos)
			{
				item_pos = new_pos;
				need_redraw = 1;
			}
		}
		break;
		case KEY_RESIZE:
			if (screen_wait_min_size() < 0)
			{
				return 0;
			}
			full_redraw = 1;
			break;
		default:
			break;
		}
	}

	return 0;
}

int section_list_group_display(void)
{
	return section_list_group_display_mode(0);
}

int section_list_ex_group_display(void)
{
	return section_list_group_display_mode(1);
}

static MENU *section_list_ex_current_menu(MENU_SET *p_menu_set)
{
	if (p_menu_set == NULL || p_menu_set->menu_count <= 0 ||
		p_menu_set->choose_step < 0 || p_menu_set->choose_step >= MAX_MENU_DEPTH)
	{
		return NULL;
	}

	return get_menu_by_id(p_menu_set, p_menu_set->menu_id_path[p_menu_set->choose_step]);
}

static MENU_ITEM *section_list_ex_menu_item(MENU_SET *p_menu_set, const MENU *p_menu, int item_pos)
{
	if (p_menu == NULL || item_pos < 0 || item_pos >= p_menu->item_count)
	{
		return NULL;
	}

	return get_menu_item_by_id(p_menu_set, p_menu->items[item_pos]);
}

static int section_list_ex_article_display(MENU_SET *p_menu_set)
{
	const ARTICLE *p_articles[MAX_ITEMS_PER_MENU];
	const ARTICLE *p_article;
	int16_t article_positions[MAX_ITEMS_PER_MENU];
	MENU *p_menu;
	MENU_ITEM *p_menu_item;
	int article_count = 0;
	int current_index = -1;
	int16_t item_pos;
	int32_t aid;
	int i;
	int ret;
	long line_top = 0;
	long line_top_total = 1;

	if (p_menu_set == NULL || p_menu_set->menu_count <= 0 ||
		p_menu_set->choose_step < 0 || p_menu_set->choose_step >= MAX_MENU_DEPTH)
	{
		return -1;
	}

	p_menu = get_menu_by_id(p_menu_set, p_menu_set->menu_id_path[p_menu_set->choose_step]);
	if (p_menu == NULL || p_menu->item_count <= 0)
	{
		return -1;
	}

	item_pos = p_menu_set->menu_item_pos[p_menu_set->choose_step];
	for (i = 0; i < p_menu->item_count && article_count < MAX_ITEMS_PER_MENU; i++)
	{
		p_menu_item = get_menu_item_by_id(p_menu_set, p_menu->items[i]);
		if (p_menu_item == NULL || strcmp(p_menu_item->action, ex_article_action) != 0)
		{
			continue;
		}

		aid = atoi(p_menu_item->name);
		if (aid <= 0)
		{
			continue;
		}

		p_article = article_block_find_by_aid(aid);
		if (p_article == NULL)
		{
			continue;
		}

		p_articles[article_count] = p_article;
		article_positions[article_count] = (int16_t)i;
		if (i == item_pos)
		{
			current_index = article_count;
		}
		article_count++;
	}

	if (article_count <= 0 || current_index < 0)
	{
		log_error("Invalid ex article item in menu [%s]", p_menu->name);
		return -1;
	}

	while (!SYS_server_exit)
	{
		ret = section_article_display_once(p_articles[current_index], display_ex_dir_article_key_handler,
										   &line_top, &line_top_total);
		if (ret < 0)
		{
			break;
		}

		if (ret == KEY_UP)
		{
			if (current_index <= 0)
			{
				break;
			}
			current_index--;
			line_top = 0;
			line_top_total = 1;
		}
		else if (ret == KEY_DOWN)
		{
			if (current_index + 1 >= article_count)
			{
				break;
			}
			current_index++;
			line_top = 0;
			line_top_total = 1;
		}
		else if (ret == KEY_RESIZE)
		{
			continue;
		}
		else if (ret == Ctrl('A'))
		{
			TEXT_META meta;

			if (article_cache_load_meta(VAR_ARTICLE_CACHE_DIR, p_articles[current_index], &meta) < 0)
			{
				text_meta_init(&meta);
			}
			link_page_show(&meta);
			line_top = 0;
			line_top_total = 1;
			continue;
		}
		else
		{
			break;
		}
	}

	p_menu_set->menu_item_pos[p_menu_set->choose_step] = article_positions[current_index];

	return 0;
}

static void section_list_ex_dir_draw_cursor(int row, int show)
{
	moveto(row, 1);
	outc(show ? '>' : ' ');
}

static int section_list_ex_dir_draw_page(MENU_SET *p_menu_set, int item_pos)
{
	MENU *p_menu;
	MENU_ITEM *p_menu_item;
	const ARTICLE *p_article;
	struct tm tm_sub;
	char title_f[MAX_MENUITEM_NAME_LENGTH + 1];
	char str_time[LINE_BUFFER_LEN];
	char cursor;
	const char *title_src;
	int page_size = MAX(1, screen_list_rows());
	int page_id;
	int page_start;
	int page_end;
	int title_width;
	int eol;
	int title_len;
	int len;
	int32_t aid;
	int i;

	p_menu = section_list_ex_current_menu(p_menu_set);
	if (p_menu == NULL)
	{
		return -1;
	}

	if (p_menu->item_count <= 0)
	{
		return 0;
	}

	item_pos = MIN(MAX(item_pos, 0), p_menu->item_count - 1);
	page_id = item_pos / page_size;
	page_start = page_id * page_size;
	page_end = MIN(p_menu->item_count, page_start + page_size);
	title_width = SCREEN_COLS - 22;

	clrline(4, screen_rows - 1);

	for (i = page_start; i < page_end; i++)
	{
		p_menu_item = section_list_ex_menu_item(p_menu_set, p_menu, i);
		if (p_menu_item == NULL)
		{
			continue;
		}

		moveto(4 + (i - page_start), 1);
		cursor = (i == item_pos ? '>' : ' ');
		str_time[0] = '\0';

		if (p_menu_item->submenu)
		{
			title_src = p_menu_item->text;
			snprintf(str_time, sizeof(str_time), "%.*s", 10, p_menu_item->name);
			prints("%c  [目录]  ", cursor);
		}
		else if (strcmp(p_menu_item->action, ex_article_action) == 0)
		{
			aid = atoi(p_menu_item->name);
			p_article = (aid > 0 ? article_block_find_by_aid(aid) : NULL);
			if (p_article != NULL)
			{
				title_src = p_article->title;
				localtime_r(&p_article->sub_dt, &tm_sub);
				strftime(str_time, sizeof(str_time), "%Y.%m.%d", &tm_sub);
				prints("%c %7d %c", cursor, (int)p_article->aid,
					   (p_article->attachment_count > 0 ? '@' : ' '));
			}
			else
			{
				title_src = "(文章不存在)";
				prints("%c %7d %c", cursor, (int)aid, ' ');
			}
		}
		else
		{
			title_src = "";
			prints("%c %7s %c", cursor, "", ' ');
		}

		snprintf(title_f, sizeof(title_f), "%s", title_src);
		len = split_line(title_f, title_width, &eol, &title_len, 1);
		if (title_f[len] != '\0')
		{
			title_f[len] = '\0';
		}
		prints("%s%*s %-10.10s", title_f, MAX(0, title_width - title_len), "", str_time);
	}

	return 0;
}

static void section_list_ex_dir_show_bottom(MENU_SET *p_menu_set, int item_pos)
{
	MENU *p_menu;
	char page_info_str[LINE_BUFFER_LEN];
	int page_size = MAX(1, screen_list_rows());
	int page_id = 0;
	int page_count = 1;

	p_menu = section_list_ex_current_menu(p_menu_set);
	if (p_menu != NULL && p_menu->item_count > 0)
	{
		item_pos = MIN(MAX(item_pos, 0), p_menu->item_count - 1);
		page_id = item_pos / page_size;
		page_count = MAX(1, (p_menu->item_count + page_size - 1) / page_size);
	}

	snprintf(page_info_str, sizeof(page_info_str),
			 "\033[33m[第\033[36m%d\033[33m/\033[36m%d\033[33m页]",
			 page_id + 1, page_count);
	show_bottom(page_info_str);
}

static int section_list_ex_dir_draw_screen(MENU_SET *p_menu_set, int item_pos)
{
	MENU *p_menu;
	const char *title = "精华区";
	int title_width = SCREEN_COLS - 22;
	int header_title_len;
	int ret;

	p_menu = section_list_ex_current_menu(p_menu_set);
	if (p_menu != NULL && p_menu->title.text[0] != '\0')
	{
		title = p_menu->title.text;
	}

	clearscr();
	show_top(title, BBS_name, "");
	moveto(2, 0);
	prints("离开[\033[1;32m←\033[0;37m,\033[1;32me\033[0;37m] 选择[\033[1;32m↑\033[0;37m,\033[1;32m↓\033[0;37m] "
		   "阅读[\033[1;32m→\033[0;37m,\033[1;32mr\033[0;37m] 求助[\033[1;32mh\033[0;37m]\033[m");

	moveto(3, 0);
	header_title_len = str_length("文章标题", 1);
	prints("\033[44;37m  \033[1;37m编  号\033[37m   \033[1;37m文章标题\033[37m");
	prints("%*s", MAX(0, title_width - header_title_len), "");
	prints(" \033[1;37m  日  期  \033[m");

	ret = section_list_ex_dir_draw_page(p_menu_set, item_pos);
	section_list_ex_dir_show_bottom(p_menu_set, item_pos);
	return ret;
}

static void section_list_ex_dir_change_pos(MENU_SET *p_menu_set, int old_pos, int new_pos)
{
	int page_size = MAX(1, screen_list_rows());

	p_menu_set->menu_item_pos[p_menu_set->choose_step] = (int16_t)new_pos;

	if (old_pos / page_size != new_pos / page_size)
	{
		section_list_ex_dir_draw_page(p_menu_set, new_pos);
		section_list_ex_dir_show_bottom(p_menu_set, new_pos);
	}
	else
	{
		section_list_ex_dir_draw_cursor(4 + (old_pos % page_size), 0);
		section_list_ex_dir_draw_cursor(4 + (new_pos % page_size), 1);
	}

	iflush();
}

static void section_list_ex_dir_leave_menu(MENU_SET *p_menu_set, int *p_item_pos)
{
	MENU *p_menu;

	p_menu_set->choose_step--;
	p_menu = section_list_ex_current_menu(p_menu_set);
	*p_item_pos = (p_menu != NULL ? p_menu_set->menu_item_pos[p_menu_set->choose_step] : 0);
	if (p_menu != NULL && *p_item_pos >= p_menu->item_count)
	{
		*p_item_pos = MAX(0, p_menu->item_count - 1);
	}
}

int section_list_ex_dir_display(SECTION_LIST *p_section)
{
	MENU_SET ex_menu_set;
	MENU *p_menu;
	MENU *p_submenu;
	MENU_ITEM *p_menu_item;
	int ch = 0;
	int loop;
	int item_pos;
	int new_pos;
	int page_size;
	int page_id;
	int page_count;
	int old_pos;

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

	p_menu = section_list_ex_current_menu(&ex_menu_set);
	if (p_menu == NULL)
	{
		log_error("Invalid ex menu set (sid=%d)", p_section->sid);
		detach_menu_shm(&ex_menu_set);
		return 0;
	}

	item_pos = (p_menu->item_count > 0 ? MIN(MAX(ex_menu_set.menu_item_pos[ex_menu_set.choose_step], 0),
											 p_menu->item_count - 1)
									   : 0);
	ex_menu_set.menu_item_pos[ex_menu_set.choose_step] = (int16_t)item_pos;

	section_list_ex_dir_draw_screen(&ex_menu_set, item_pos);

	for (loop = 1; !SYS_server_exit && loop;)
	{
		p_menu = section_list_ex_current_menu(&ex_menu_set);
		if (p_menu == NULL)
		{
			log_error("Invalid ex menu state (sid=%d)", p_section->sid);
			break;
		}

		if (p_menu->item_count <= 0)
		{
			moveto(4, 1);
			clrtoeol();
			prints("没有可选项");
			press_any_key();
			if (ex_menu_set.choose_step > 0)
			{
				section_list_ex_dir_leave_menu(&ex_menu_set, &item_pos);
				section_list_ex_dir_draw_screen(&ex_menu_set, item_pos);
				continue;
			}
			break;
		}

		if (item_pos < 0 || item_pos >= p_menu->item_count)
		{
			item_pos = 0;
		}
		ex_menu_set.menu_item_pos[ex_menu_set.choose_step] = (int16_t)item_pos;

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

		old_pos = item_pos;
		page_size = MAX(1, screen_list_rows());
		page_id = item_pos / page_size;
		page_count = (p_menu->item_count + page_size - 1) / page_size;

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
			}
			break;
		case KEY_RESIZE:
			if (screen_wait_min_size() < 0)
			{
				loop = 0;
				break;
			}
			section_list_ex_dir_draw_screen(&ex_menu_set, item_pos);
			break;
		case 'h':
			display_file(DATA_ARTICLE_HELP, 1);
			section_list_ex_dir_draw_screen(&ex_menu_set, item_pos);
			break;
		case KEY_ESC:
		case KEY_LEFT:
		case 'e':
			if (ex_menu_set.choose_step > 0)
			{
				section_list_ex_dir_leave_menu(&ex_menu_set, &item_pos);
				section_list_ex_dir_draw_screen(&ex_menu_set, item_pos);
			}
			else
			{
				loop = 0;
			}
			break;
		case KEY_HOME:
			new_pos = 0;
			if (new_pos != item_pos)
			{
				section_list_ex_dir_change_pos(&ex_menu_set, item_pos, new_pos);
				item_pos = new_pos;
			}
			break;
		case KEY_END:
			new_pos = p_menu->item_count - 1;
			if (new_pos != item_pos)
			{
				section_list_ex_dir_change_pos(&ex_menu_set, item_pos, new_pos);
				item_pos = new_pos;
			}
			break;
		case 'P':
		case Ctrl('B'):
		case KEY_PGUP:
			new_pos = (page_id > 0 ? MIN(p_menu->item_count - 1, page_id * page_size - 1) : 0);
			if (new_pos != item_pos)
			{
				section_list_ex_dir_change_pos(&ex_menu_set, item_pos, new_pos);
				item_pos = new_pos;
			}
			break;
		case 'N':
		case Ctrl('F'):
		case ' ':
		case KEY_PGDN:
			new_pos = (page_id + 1 < page_count ? MIN(p_menu->item_count - 1, (page_id + 1) * page_size)
												: p_menu->item_count - 1);
			if (new_pos != item_pos)
			{
				section_list_ex_dir_change_pos(&ex_menu_set, item_pos, new_pos);
				item_pos = new_pos;
			}
			break;
		case 'k':
		case KEY_UP:
			new_pos = (item_pos > 0 ? item_pos - 1 : p_menu->item_count - 1);
			if (new_pos != item_pos)
			{
				section_list_ex_dir_change_pos(&ex_menu_set, old_pos, new_pos);
				item_pos = new_pos;
			}
			break;
		case 'j':
		case KEY_DOWN:
			new_pos = (item_pos + 1 < p_menu->item_count ? item_pos + 1 : 0);
			if (new_pos != item_pos)
			{
				section_list_ex_dir_change_pos(&ex_menu_set, old_pos, new_pos);
				item_pos = new_pos;
			}
			break;
		case CR:
		case KEY_RIGHT:
		case 'r':
			p_menu_item = section_list_ex_menu_item(&ex_menu_set, p_menu, item_pos);
			if (p_menu_item == NULL)
			{
				break;
			}

			if (p_menu_item->submenu)
			{
				if (strcmp(p_menu_item->action, "..") == 0)
				{
					if (ex_menu_set.choose_step > 0)
					{
						section_list_ex_dir_leave_menu(&ex_menu_set, &item_pos);
						section_list_ex_dir_draw_screen(&ex_menu_set, item_pos);
					}
					else
					{
						loop = 0;
					}
				}
				else
				{
					if (ex_menu_set.choose_step >= MAX_MENU_DEPTH - 1)
					{
						log_error("Menu [%s] is nested past %d levels", p_menu->name, MAX_MENU_DEPTH);
						break;
					}

					p_submenu = get_menu_by_id(&ex_menu_set, p_menu_item->action_menu_id);
					if (p_submenu == NULL)
					{
						log_error("Invalid ex submenu [%s]", p_menu_item->action);
						break;
					}

					ex_menu_set.menu_item_pos[ex_menu_set.choose_step] = (int16_t)item_pos;
					ex_menu_set.choose_step++;
					ex_menu_set.menu_id_path[ex_menu_set.choose_step] = p_menu_item->action_menu_id;
					ex_menu_set.menu_item_pos[ex_menu_set.choose_step] = 0;
					item_pos = 0;
					section_list_ex_dir_draw_screen(&ex_menu_set, item_pos);
				}
			}
			else if (strcmp(p_menu_item->action, ex_article_action) == 0)
			{
				ex_menu_set.menu_item_pos[ex_menu_set.choose_step] = (int16_t)item_pos;
				if (section_list_ex_article_display(&ex_menu_set) < 0)
				{
					log_error("section_list_ex_article_display(sid=%d) error", p_section->sid);
				}
				p_menu = section_list_ex_current_menu(&ex_menu_set);
				if (p_menu == NULL)
				{
					break;
				}
				item_pos = ex_menu_set.menu_item_pos[ex_menu_set.choose_step];
				if (item_pos < 0 || item_pos >= p_menu->item_count)
				{
					item_pos = 0;
				}
				section_list_ex_dir_draw_screen(&ex_menu_set, item_pos);
			}
			break;
		default:
			break;
		}
	}

	detach_menu_shm(&ex_menu_set);

	return 0;
}

static int section_aid_write_all(int fd, const void *buf, size_t len)
{
	const char *p = (const char *)buf;
	size_t offset = 0;
	ssize_t n;

	while (offset < len)
	{
		n = write(fd, p + offset, len - offset);
		if (n < 0)
		{
			if (errno == EINTR)
			{
				continue;
			}
			return -1;
		}
		if (n == 0)
		{
			return -1;
		}
		offset += (size_t)n;
	}

	return 0;
}

static int section_aid_read_full(int fd, void *buf, size_t len)
{
	char *p = (char *)buf;
	size_t offset = 0;
	ssize_t n;

	while (offset < len)
	{
		n = read(fd, p + offset, len - offset);
		if (n < 0)
		{
			if (errno == EINTR)
			{
				continue;
			}
			return -1;
		}
		if (n == 0)
		{
			return 0;
		}
		offset += (size_t)n;
	}

	return 1;
}

int section_aid_locations_save(int uid)
{
	char filename[FILE_PATH_LEN];
	int fd;
	int i;
	int ret = 0;
	int32_t sid;

	snprintf(filename, sizeof(filename), "%s/%d", VAR_SECTION_AID_LOC_DIR, uid);

	if ((fd = open(filename, O_WRONLY | O_CREAT | O_TRUNC, 0666)) < 0)
	{
		log_error("open(%s, wb) error: %d", filename, errno);
		return -1;
	}

	for (i = 0; i < p_section_list_pool->section_count; i++)
	{
		sid = p_section_list_pool->sections[i].sid;
		if (section_aid_write_all(fd, &sid, sizeof(sid)) < 0)
		{
			log_error("write(%s, sid) error: %d", filename, errno);
			ret = -1;
			break;
		}

		if (section_aid_write_all(fd, &(section_aid_locations[i]), sizeof(section_aid_locations[i])) < 0)
		{
			log_error("write(%s, aid) error: %d", filename, errno);
			ret = -1;
			break;
		}
	}

	if (close(fd) < 0)
	{
		log_error("close(%s) error: %d", filename, errno);
		if (ret == 0)
		{
			ret = -1;
		}
	}

	return ret;
}

int section_aid_locations_load(int uid)
{
	char filename[FILE_PATH_LEN];
	int fd;
	int i;
	int32_t sid;
	int32_t aid;
	SECTION_LIST *p_section;
	int ret = 0;
	int read_ret;

	snprintf(filename, sizeof(filename), "%s/%d", VAR_SECTION_AID_LOC_DIR, uid);

	if ((fd = open(filename, O_RDONLY)) < 0)
	{
		if (errno == ENOENT) // file not exist
		{
			return 0;
		}
		log_error("open(%s, rb) error: %d", filename, errno);
		return -1;
	}

	for (;;)
	{
		read_ret = section_aid_read_full(fd, &sid, sizeof(sid));
		if (read_ret < 0)
		{
			log_error("read(%s, sid) error: %d", filename, errno);
			ret = -2;
			break;
		}
		if (read_ret == 0)
		{
			break;
		}

		read_ret = section_aid_read_full(fd, &aid, sizeof(aid));
		if (read_ret < 0)
		{
			log_error("read(%s, aid) error: %d", filename, errno);
			ret = -2;
			break;
		}
		if (read_ret == 0)
		{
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

	if (close(fd) < 0)
	{
		log_error("close(%s) error: %d", filename, errno);
		if (ret == 0)
		{
			ret = -1;
		}
	}

	return ret;
}
