/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * backend_article
 *   - dispatch backend-independent article operations to the configured backend
 *
 * Copyright (C) 2004-2005, 2025-2027  Ling YE <leaflet@leafok.com>
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "backend.h"
#include "backend_leafok_article.h"
#include "backend_leafok_section.h"
#include "backend_phpbb_article.h"
#include "backend_phpbb_section.h"
#include "bbs.h"

int bbs_backend_article_content(const ARTICLE *p_article, char *buf, size_t buf_size,
								int *p_reply_note, int *p_locked, int check_lock)
{
	if (BBS_backend == BBS_backend_phpbb)
	{
		return backend_phpbb_article_content(p_article, buf, buf_size, p_reply_note, p_locked, check_lock);
	}
	return backend_leafok_article_content(p_article, buf, buf_size, p_reply_note, p_locked, check_lock);
}

int bbs_backend_submit_article(BBS_ARTICLE_SUBMIT_REQ *p_req)
{
	if (BBS_backend == BBS_backend_phpbb)
	{
		return backend_phpbb_submit_article(p_req);
	}
	return backend_leafok_submit_article(p_req);
}

int bbs_backend_update_article(const ARTICLE *p_article, ARTICLE *p_article_new,
							   const char *content, int reply_note, char *err, size_t err_len)
{
	if (BBS_backend == BBS_backend_phpbb)
	{
		return backend_phpbb_update_article(p_article, p_article_new, content, reply_note, err, err_len);
	}
	return backend_leafok_update_article(p_article, p_article_new, content, reply_note, err, err_len);
}

int bbs_backend_delete_article(const ARTICLE *p_article, char *err, size_t err_len)
{
	if (BBS_backend == BBS_backend_phpbb)
	{
		return backend_phpbb_delete_article(p_article, err, err_len);
	}
	return backend_leafok_delete_article(p_article, err, err_len);
}

int bbs_backend_attachment_url(int32_t file_aid, char *buf, size_t buf_size)
{
	if (BBS_backend == BBS_backend_phpbb)
	{
		return backend_phpbb_attachment_url(file_aid, buf, buf_size);
	}
	return backend_leafok_attachment_url(file_aid, buf, buf_size);
}

int bbs_backend_locate_article_aid(const SECTION_LIST *p_section, const ARTICLE *p_article_cur,
								   int direction, int step, int32_t *p_aid)
{
	if (BBS_backend == BBS_backend_phpbb)
	{
		return backend_phpbb_locate_article_aid(p_section, p_article_cur, direction, step, p_aid);
	}
	return backend_leafok_locate_article_aid(p_section, p_article_cur, direction, step, p_aid);
}
