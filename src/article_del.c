/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * article_del
 *   - user interactive feature to delete article
 *
 * Copyright (C) 2004-2005, 2025-2026  Ling YE <leaflet@leafok.com>
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "article_del.h"
#include "backend.h"
#include "bbs.h"
#include "io.h"
#include "log.h"
#include "screen.h"
#include <ctype.h>
#include <stdlib.h>
#include <string.h>

int article_del(const SECTION_LIST *p_section, const ARTICLE *p_article)
{
	char err[512];
	int ret;
	int ch;

	if (p_section == NULL || p_article == NULL)
	{
		log_error("NULL pointer error");
		return -1;
	}

	if (p_article->excerption) // Delete is not allowed
	{
		clearscr();
		moveto(1, 1);
		prints("该文章无法被删除，请联系版主。");
		press_any_key();

		return 0;
	}

	clearscr();
	moveto(1, 1);
	prints("真的要删除文章？(Y)是, (N)否 [N]: ");
	iflush();

	for (ch = 0; !SYS_server_exit; ch = igetch_t(BBS_max_user_idle_time))
	{
		switch (toupper(ch))
		{
		case KEY_NULL:
		case KEY_TIMEOUT:
			return 0;
		case CR:
		case KEY_ESC:
		case 'N':
			return 0;
		case 'Y':
			break;
		default: // Invalid selection
			continue;
		}

		break;
	}

	if (SYS_server_exit) // Do not save data on shutdown
	{
		return 0;
	}

	err[0] = '\0';
	ret = bbs_backend_delete_article(p_article, err, sizeof(err));
	clearscr();
	moveto(1, 1);
	if (ret == BBS_BACKEND_DELETE_EXCERPTION)
	{
		prints("该文章无法被删除，请联系版主。");
		press_any_key();
		return 0;
	}
	if (ret == BBS_BACKEND_RESULT_REFUSED)
	{
		prints("该文章已被删除，请稍后刷新列表。");
		press_any_key();
		return 0;
	}
	if (ret < 0)
	{
		if (err[0] != '\0')
		{
			prints("\033[1;31m删除失败: %s\033[m", err);
		}
		else
		{
			prints("\033[1;31m删除失败\033[m");
		}
		press_any_key();
		return -1;
	}

	prints("删除成功，请在%d秒后刷新列表。", BBS_section_list_load_interval);
	press_any_key();
	return 1;
}
