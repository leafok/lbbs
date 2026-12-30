/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * link_page
 *   - show attachments and internal article links of a text document
 *
 * Copyright (C) 2004-2005, 2025-2026  Ling YE <leaflet@leafok.com>
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "link_page.h"
#include "backend.h"
#include "bbs.h"
#include "common.h"
#include "io.h"
#include "log.h"
#include "screen.h"
#include "section_list.h"
#include "section_list_display.h"
#include "str_process.h"
#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static char link_page_input[16];
static int link_page_input_len = 0;
static long link_page_top_line = 0;

static int link_page_key_handler(int *p_key, DISPLAY_CTX *p_ctx)
{
	if (*p_key == 0)
	{
		snprintf(p_ctx->msg, sizeof(p_ctx->msg),
				 "| 返回[\033[32m←\033[33m,\033[32mESC\033[33m] | "
				 "移动[\033[32m↑\033[33m/\033[32m↓\033[33m/\033[32mPgUp\033[33m/\033[32mPgDn\033[33m] | "
				 "跳转编号: %s |",
				 link_page_input);
		return 0;
	}

	if ((*p_key >= '0' && *p_key <= '9') || *p_key == BACKSPACE || *p_key == CR)
	{
		link_page_top_line = (p_ctx->line_top > 1 ? p_ctx->line_top - 1 : 0);
		return 1;
	}

	return 0;
}

static int link_page_jump(int32_t aid)
{
	ARTICLE *p_article;
	SECTION_LIST *p_section;

	p_article = article_block_find_by_aid(aid);
	if (p_article == NULL)
	{
		return 0;
	}

	p_section = section_list_find_by_sid(p_article->sid);
	if (p_section == NULL)
	{
		return 0;
	}

	return (section_list_display(p_section->sname, aid) >= 0 ? 1 : -1);
}

static int link_page_append(char **p_buf, size_t *p_len, size_t *p_cap, const char *fmt, ...)
{
	va_list ap;
	int need;
	char *p_new;
	size_t new_cap;

	va_start(ap, fmt);
	need = vsnprintf(*p_buf + *p_len, *p_cap - *p_len, fmt, ap);
	va_end(ap);

	if (need < 0)
	{
		return -1;
	}

	if (*p_len + (size_t)need + 1 > *p_cap)
	{
		new_cap = (*p_cap == 0 ? 4096 : *p_cap * 2);
		while (new_cap < *p_len + (size_t)need + 1)
		{
			new_cap *= 2;
		}
		p_new = realloc(*p_buf, new_cap);
		if (p_new == NULL)
		{
			return -1;
		}
		*p_buf = p_new;
		*p_cap = new_cap;

		va_start(ap, fmt);
		need = vsnprintf(*p_buf + *p_len, *p_cap - *p_len, fmt, ap);
		va_end(ap);
		if (need < 0)
		{
			return -1;
		}
	}

	*p_len += (size_t)need;

	return 0;
}

int link_page_show(const TEXT_META *meta)
{
	char *buf = NULL;
	size_t buf_len = 0;
	size_t buf_cap = 4096;
	long *line_offsets = NULL;
	long line_total;
	long line_start = 0;
	const ARTICLE *jump_articles[TEXT_META_MAX_ARTICLES];
	char url[BBS_BACKEND_URL_MAX_LEN];
	int jump_count = 0;
	int i;
	int ret = 0;

	if (meta == NULL)
	{
		log_error("NULL pointer error");
		return -1;
	}

	for (i = 0; i < meta->article_count; i++)
	{
		ARTICLE *p_article = article_block_find_by_aid(meta->article_aids[i]);

		if (p_article != NULL)
		{
			jump_articles[jump_count++] = p_article;
		}
	}

	if (meta->attachment_count == 0 && jump_count == 0)
	{
		clearscr();
		moveto(2, 1);
		prints("没有附件或文章跳转");
		press_any_key();
		return 0;
	}

	buf = malloc(buf_cap);
	line_offsets = malloc((MAX_SPLIT_FILE_LINES + 1) * sizeof(long));
	if (buf == NULL || line_offsets == NULL)
	{
		log_error("malloc(link_page buffer) error: OOM");
		free(buf);
		free(line_offsets);
		return -1;
	}
	buf[0] = '\0';

	if (meta->attachment_count > 0)
	{
		if (link_page_append(&buf, &buf_len, &buf_cap, "附件链接:\n") < 0)
		{
			goto cleanup;
		}
		for (i = 0; i < meta->attachment_count; i++)
		{
			const TEXT_META_ATTACHMENT *att = &meta->attachments[i];

			if (bbs_backend_attachment_url(att->file_aid, url, sizeof(url)) < 0)
			{
				log_error("bbs_backend_attachment_url(aid=%d) error", att->file_aid);
				if (link_page_append(&buf, &buf_len, &buf_cap, "  * %s (%ld 字节)\n",
									 att->filename, att->size) < 0)
				{
					goto cleanup;
				}
				continue;
			}
			if (link_page_append(&buf, &buf_len, &buf_cap,
								 "  * %s (%ld 字节)\n    \033[4m%s\033[m\n",
								 att->filename, att->size, url) < 0)
			{
				goto cleanup;
			}
		}
	}

	if (jump_count > 0)
	{
		if (buf_len > 0 && link_page_append(&buf, &buf_len, &buf_cap, "\n") < 0)
		{
			goto cleanup;
		}
		if (link_page_append(&buf, &buf_len, &buf_cap, "文章跳转:\n") < 0)
		{
			goto cleanup;
		}
		for (i = 0; i < jump_count; i++)
		{
			if (link_page_append(&buf, &buf_len, &buf_cap, "  %3d  %-12s  《%s》\n",
								 i + 1, jump_articles[i]->username, jump_articles[i]->title) < 0)
			{
				goto cleanup;
			}
		}
		if (link_page_append(&buf, &buf_len, &buf_cap,
							 "\n输入文章编号后按 Enter 跳转，ESC返回\n") < 0)
		{
			goto cleanup;
		}
	}

	line_total = split_data_lines_mode(buf, SCREEN_COLS, line_offsets,
									   MAX_SPLIT_FILE_LINES + 1, 1, NULL, STR_WIDTH_MODE_WIDEST);
	link_page_input_len = 0;
	link_page_input[0] = '\0';
	link_page_top_line = 0;

	while (!SYS_server_exit)
	{
		ret = display_data_ex(buf, line_total, line_offsets, 0,
							  link_page_key_handler, DATA_READER_HELP, &line_start);

		if (ret >= '0' && ret <= '9')
		{
			if (link_page_input_len < (int)sizeof(link_page_input) - 1)
			{
				link_page_input[link_page_input_len++] = (char)ret;
				link_page_input[link_page_input_len] = '\0';
			}
			line_start = link_page_top_line;
			continue;
		}

		if (ret == BACKSPACE)
		{
			if (link_page_input_len > 0)
			{
				link_page_input[--link_page_input_len] = '\0';
			}
			line_start = link_page_top_line;
			continue;
		}

		if (ret == CR)
		{
			int choice = (link_page_input_len > 0 ? atoi(link_page_input) : 0);
			int jump_ret;

			if (choice == 0)
			{
				ret = 0;
				break;
			}
			if (choice > 0 && choice <= jump_count)
			{
				jump_ret = link_page_jump(jump_articles[choice - 1]->aid);
				if (jump_ret != 0)
				{
					ret = 0;
					break;
				}
			}
			link_page_input_len = 0;
			link_page_input[0] = '\0';
			line_start = link_page_top_line;
			continue;
		}

		if (ret == KEY_RESIZE)
		{
			continue;
		}

		break;
	}

	ret = 0;

cleanup:
	free(buf);
	free(line_offsets);
	return ret;
}
