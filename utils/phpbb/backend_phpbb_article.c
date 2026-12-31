/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * backend_phpbb_article
 *   - phpBB backend article operations for LBBS
 *
 * Copyright (C) 2004-2005, 2025-2027  Ling YE <leaflet@leafok.com>
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "backend_phpbb_article.h"
#include "backend_phpbb_client.h"
#include "backend_phpbb_text.h"
#include "bbs.h"
#include "common.h"
#include "log.h"
#include "user_priv.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int backend_phpbb_article_content(const ARTICLE *p_article, char *buf, size_t buf_size,
								  int *p_reply_note, int *p_locked, int check_lock)
{
	BBS_BACKEND_PHPBB *backend;
	BBS_BACKEND_POST post;
	char err[512];
	int rc;

	if (p_article == NULL || buf == NULL || buf_size == 0)
	{
		log_error("NULL pointer error");
		return -1;
	}
	buf[0] = '\0';
	if (p_reply_note != NULL)
	{
		*p_reply_note = 0;
	}
	if (p_locked != NULL)
	{
		*p_locked = 0;
	}
	if (check_lock && p_article->lock)
	{
		if (p_locked != NULL)
		{
			*p_locked = 1;
		}
		return 0;
	}

	backend = bbs_backend_phpbb_get_shared();
	if (backend == NULL)
	{
		log_error("bbs_backend_phpbb_get_shared() error");
		return -1;
	}
	memset(&post, 0, sizeof(post));
	rc = bbs_backend_phpbb_fetch(backend, p_article->aid, &post, err, sizeof(err));
	if (rc != 0)
	{
		log_error("phpBB fetch article aid=%d error: %s", (int)p_article->aid, err);
		return -1;
	}
	if (p_reply_note != NULL)
	{
		*p_reply_note = post.reply_note ? 1 : 0;
	}
	rc = bbs_backend_phpbb_post_text_to_bbcode(post.content != NULL ? post.content : "", buf, buf_size);
	free(post.content);
	return rc < 0 ? -1 : 0;
}

int backend_phpbb_submit_article(BBS_ARTICLE_SUBMIT_REQ *p_req)
{
	BBS_BACKEND_PHPBB *backend;
	BBS_BACKEND_REPLY result;
	char err[512];
	int rc;

	if (p_req == NULL || p_req->p_section == NULL || p_req->title == NULL ||
		p_req->content == NULL || p_req->p_article_new == NULL)
	{
		log_error("NULL pointer error");
		return BBS_BACKEND_RESULT_ERROR;
	}
	if (p_req->error[0] != '\0')
	{
		p_req->error[0] = '\0';
	}

	backend = bbs_backend_phpbb_get_shared();
	if (backend == NULL)
	{
		log_error("bbs_backend_phpbb_get_shared() error");
		snprintf(p_req->error, sizeof(p_req->error), "backend create failed");
		return BBS_BACKEND_RESULT_ERROR;
	}
	if (p_req->p_reply_to != NULL)
	{
		rc = bbs_backend_phpbb_reply_post(backend, BBS_priv.uid, p_req->p_reply_to->aid,
										  p_req->title, p_req->content,
										  p_req->sign_id, p_req->reply_note, hostaddr_client,
										  &result, err, sizeof(err));
	}
	else
	{
		rc = bbs_backend_phpbb_post(backend, BBS_priv.uid, p_req->p_section->sid,
									p_req->title, p_req->content,
									p_req->sign_id, p_req->reply_note, hostaddr_client,
									&result, err, sizeof(err));
	}
	if (rc != 0)
	{
		snprintf(p_req->error, sizeof(p_req->error), "%s", err);
		return BBS_BACKEND_RESULT_ERROR;
	}
	p_req->p_article_new->aid = (int32_t)result.post_id;
	return BBS_BACKEND_RESULT_OK;
}

int backend_phpbb_update_article(const ARTICLE *p_article, ARTICLE *p_article_new,
								 const char *content, int reply_note, char *err, size_t err_len)
{
	BBS_BACKEND_PHPBB *backend;
	BBS_BACKEND_REPLY result;
	int rc;

	(void)p_article_new;
	if (p_article == NULL || content == NULL)
	{
		log_error("NULL pointer error");
		return BBS_BACKEND_RESULT_ERROR;
	}
	if (p_article->lock)
	{
		return BBS_BACKEND_RESULT_REFUSED;
	}
	backend = bbs_backend_phpbb_get_shared();
	if (backend == NULL)
	{
		log_error("bbs_backend_phpbb_get_shared() error");
		return BBS_BACKEND_RESULT_ERROR;
	}
	rc = bbs_backend_phpbb_edit(backend, BBS_priv.uid, p_article->aid, p_article->title,
								content, reply_note, hostaddr_client, &result, err, err_len);
	return rc == 0 ? BBS_BACKEND_RESULT_OK : BBS_BACKEND_RESULT_ERROR;
}

int backend_phpbb_delete_article(const ARTICLE *p_article, char *err, size_t err_len)
{
	BBS_BACKEND_PHPBB *backend;
	BBS_BACKEND_REPLY result;
	int rc;

	if (p_article == NULL)
	{
		log_error("NULL pointer error");
		return BBS_BACKEND_RESULT_ERROR;
	}
	backend = bbs_backend_phpbb_get_shared();
	if (backend == NULL)
	{
		log_error("bbs_backend_phpbb_get_shared() error");
		return BBS_BACKEND_RESULT_ERROR;
	}
	rc = bbs_backend_phpbb_delete(backend, BBS_priv.uid, p_article->aid, "",
								  hostaddr_client, &result, err, err_len);
	return rc == 0 ? BBS_BACKEND_RESULT_OK : BBS_BACKEND_RESULT_ERROR;
}

int backend_phpbb_attachment_url(int32_t file_aid, char *buf, size_t buf_size)
{
	BBS_BACKEND_PHPBB *backend;
	char board_url[BBS_BACKEND_URL_MAX_LEN];
	char err[512];
	int n;

	if (buf == NULL || buf_size == 0)
	{
		log_error("NULL pointer error");
		return -1;
	}
	buf[0] = '\0';
	backend = bbs_backend_phpbb_get_shared();
	if (backend == NULL)
	{
		log_error("bbs_backend_phpbb_get_shared() error");
		return -1;
	}
	if (bbs_backend_phpbb_board_url(backend, board_url, sizeof(board_url), err, sizeof(err)) != 0)
	{
		log_error("phpBB board URL error: %s", err);
		return -1;
	}
	n = snprintf(buf, buf_size, "%s/download/file.php?id=%d", board_url, (int)file_aid);
	if (n < 0 || (size_t)n >= buf_size)
	{
		log_error("Attachment URL buffer too small");
		buf[0] = '\0';
		return -1;
	}
	return 0;
}
