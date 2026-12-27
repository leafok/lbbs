/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * backend_leafok_article
 *   - leafok_bbs MySQL backend for LBBS
 *
 * Copyright (C) 2004-2005, 2025-2026  Ling YE <leaflet@leafok.com>
 */

#ifndef _BACKEND_LEAFOK_ARTICLE_H_
#define _BACKEND_LEAFOK_ARTICLE_H_

#include "backend.h"

extern int backend_leafok_article_content(const ARTICLE *p_article, char *buf, size_t buf_size,
										  int *p_reply_note, int *p_locked, int check_lock);
extern int backend_leafok_submit_article(const BBS_ARTICLE_SUBMIT_REQ *p_req);
extern int backend_leafok_update_article(const ARTICLE *p_article, ARTICLE *p_article_new,
										 const char *content, int reply_note, char *err, size_t err_len);
extern int backend_leafok_delete_article(const ARTICLE *p_article, char *err, size_t err_len);
extern int backend_leafok_attachment_url(int32_t file_aid, char *buf, size_t buf_size);

#endif //_BACKEND_LEAFOK_ARTICLE_H_
