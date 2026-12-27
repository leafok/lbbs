/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * backend
 *   - backend-independent article operations
 *
 * Copyright (C) 2004-2005, 2025-2026  Ling YE <leaflet@leafok.com>
 */

#ifndef _BACKEND_H_
#define _BACKEND_H_

#include "bbs.h"
#include "section_list.h"
#include "user_list.h"
#include <stddef.h>

enum bbs_backend_result_t
{
	BBS_BACKEND_RESULT_ERROR = -1,
	BBS_BACKEND_RESULT_REFUSED = 0,
	BBS_BACKEND_RESULT_OK = 1,
	BBS_BACKEND_DELETE_EXCERPTION = 2,
};

enum bbs_backend_url_limit_t
{
	BBS_BACKEND_URL_MAX_LEN = 1024,
};

typedef struct bbs_article_submit_req_t
{
	const SECTION_LIST *p_section;
	const ARTICLE *p_reply_to; // NULL for a new topic
	ARTICLE *p_article_new;
	const char *title;
	const char *content;
	int sign_id;
	int transship;
	int reply_note;
	char error[512];
} BBS_ARTICLE_SUBMIT_REQ;

enum bbs_backend_loader_poll_t
{
	BBS_BACKEND_LOADER_POLL_ERROR = -1,
	BBS_BACKEND_LOADER_POLL_OK = 0,
	BBS_BACKEND_LOADER_POLL_RELOAD_SECTIONS = 1 << 0,
};

enum bbs_backend_feature_t
{
	BBS_BACKEND_FEATURE_FAVOR = 0,
	BBS_BACKEND_FEATURE_MAIL,
	BBS_BACKEND_FEATURE_USER_LIST,
	BBS_BACKEND_FEATURE_FRIEND,
	BBS_BACKEND_FEATURE_USER_SEARCH,
	BBS_BACKEND_FEATURE_PROFILE_EDIT,
	BBS_BACKEND_FEATURE_EXCERPTION,
	BBS_BACKEND_FEATURE_TOP10,
	BBS_BACKEND_FEATURE_USER_ONLINE,
};

extern int bbs_backend_article_content(const ARTICLE *p_article, char *buf, size_t buf_size,
									   int *p_reply_note, int *p_locked, int check_lock);
extern int bbs_backend_submit_article(BBS_ARTICLE_SUBMIT_REQ *p_req);
extern int bbs_backend_update_article(const ARTICLE *p_article, ARTICLE *p_article_new,
									  const char *content, int reply_note, char *err, size_t err_len);
extern int bbs_backend_delete_article(const ARTICLE *p_article, char *err, size_t err_len);
extern int bbs_backend_attachment_url(int32_t file_aid, char *buf, size_t buf_size);
extern int bbs_backend_feature_available(int feature);
extern int bbs_backend_content_to_lml(const char *content, char *buf, size_t buf_size);
extern int bbs_backend_locate_article_aid(const SECTION_LIST *p_section, const ARTICLE *p_article_cur,
										  int direction, int step, int32_t *p_aid);

extern int bbs_backend_user_list_load(USER_LIST *p_list);
extern int bbs_backend_user_online_list_load(USER_ONLINE_LIST *p_online_list, int *p_login_count);

extern int bbs_backend_loader_init(void);
extern void bbs_backend_loader_cleanup(void);
extern int bbs_backend_loader_load_sections(int update_gen_ex);
extern int bbs_backend_loader_initial_sync(void);
extern int bbs_backend_loader_poll(void);

extern int bbs_backend_login(void);
extern int bbs_backend_session_load(void);
extern int bbs_backend_session_save(void);
extern void bbs_backend_session_cleanup(void);
extern int bbs_backend_update_agreement(void);
extern int bbs_backend_ssh_auth(const char *username, const char *password);
extern void bbs_backend_ssh_cleanup(void);

#endif //_BACKEND_H_
