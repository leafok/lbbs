/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * backend_leafok_section
 *   - leafok topic topology operations on LBBS section lists
 *
 * Copyright (C) 2004-2005, 2025-2026  Ling YE <leaflet@leafok.com>
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "backend_leafok_section.h"
#include "log.h"
#include "section_list.h"

int backend_leafok_locate_article_aid(const SECTION_LIST *p_section, const ARTICLE *p_article_cur,
									  int direction, int step, int32_t *p_aid)
{
	const ARTICLE *p_article;
	const ARTICLE *p_article_last;
	int32_t aid = 0;

	(void)p_section;

	if (p_article_cur == NULL || p_aid == NULL)
	{
		log_error("NULL pointer error");
		return -1;
	}

	if (direction == 1)
	{
		for (p_article_last = p_article_cur, p_article = p_article_cur->p_topic_next;
			 step > 0 && p_article->aid > p_article_cur->aid;
			 p_article = p_article->p_topic_next)
		{
			if (p_article->visible)
			{
				step--;
				p_article_last = p_article;
			}
		}
		p_article = p_article_last;
		aid = (p_article->aid > p_article_cur->aid && p_article->visible ? p_article->aid : 0);
	}
	else if (direction == -1)
	{
		for (p_article_last = p_article_cur, p_article = p_article_cur->p_topic_prior;
			 step > 0 && p_article->aid < p_article_cur->aid;
			 p_article = p_article->p_topic_prior)
		{
			if (p_article->visible)
			{
				step--;
				p_article_last = p_article;
			}
		}
		p_article = p_article_last;
		aid = (p_article->aid < p_article_cur->aid && p_article->visible ? p_article->aid : 0);
	}

	*p_aid = aid;
	return 0;
}
