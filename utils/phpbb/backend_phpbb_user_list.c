/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * backend_phpbb_user_list
 *   - phpBB user list and online user list backend for LBBS
 *
 * Copyright (C) 2004-2005, 2025-2027  Ling YE <leaflet@leafok.com>
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "backend_phpbb_user_list.h"
#include "bbs.h"
#include "log.h"
#include "user_list.h"
#include <string.h>
#include <time.h>

static BBS_BACKEND_PHPBB *phpbb_user_list_backend_override = NULL;

void backend_phpbb_user_list_set_backend(BBS_BACKEND_PHPBB *backend)
{
	phpbb_user_list_backend_override = backend;
}

static BBS_BACKEND_PHPBB *phpbb_user_list_backend(void)
{
	if (phpbb_user_list_backend_override != NULL)
	{
		return phpbb_user_list_backend_override;
	}
	return bbs_backend_phpbb_get_shared();
}

static void copy_utf8_limit(char *dst, size_t dst_size, const char *src)
{
	const unsigned char *p = (const unsigned char *)(src != NULL ? src : "");
	size_t n = 0;

	if (dst_size == 0)
	{
		return;
	}
	dst[dst_size - 1] = '\0';
	while (*p != 0 && n + 1 < dst_size)
	{
		size_t clen = 1;
		unsigned char c = *p;
		size_t i;

		if ((c & 0xe0) == 0xc0)
		{
			clen = 2;
		}
		else if ((c & 0xf0) == 0xe0)
		{
			clen = 3;
		}
		else if ((c & 0xf8) == 0xf0)
		{
			clen = 4;
		}
		if (n + clen >= dst_size)
		{
			break;
		}
		for (i = 1; i < clen; i++)
		{
			if ((p[i] & 0xc0) != 0x80)
			{
				clen = 1;
				break;
			}
		}
		memcpy(dst + n, p, clen);
		n += clen;
		p += clen;
	}
	dst[n] = '\0';
}

typedef struct _phpbb_user_list_ctx_t
{
	USER_LIST *list;
	int overflow_logged;
} PHPBB_USER_LIST_CTX;

static int phpbb_user_list_cb(void *ctx, const BBS_BACKEND_USER_LIST_ITEM *src)
{
	PHPBB_USER_LIST_CTX *lc = ctx;
	USER_INFO *dst;

	if (src == NULL)
	{
		return 0;
	}
	if (lc->list->user_count >= BBS_max_user_count)
	{
		if (!lc->overflow_logged)
		{
			log_error("phpbb: too many users, exceeding limit %d", BBS_max_user_count);
			lc->overflow_logged = 1;
		}
		return 0;
	}

	dst = &(lc->list->users[lc->list->user_count]);
	memset(dst, 0, sizeof(*dst));
	dst->id = lc->list->user_count;
	dst->uid = src->uid;
	copy_utf8_limit(dst->username, sizeof(dst->username), src->username);
	copy_utf8_limit(dst->nickname, sizeof(dst->nickname), src->username);
	dst->gender = '\0';
	dst->gender_pub = 0;
	dst->life = 999;
	dst->exp = src->exp;
	dst->visit_count = 0;
	dst->signup_dt = (time_t)src->signup_dt;
	dst->last_login_dt = (time_t)src->last_login_dt;
	dst->last_logout_dt = 0;
	dst->birthday = (time_t)src->birthday;
	dst->intro = "";
	lc->list->user_count++;
	return 0;
}

int backend_phpbb_user_list_load(USER_LIST *p_list)
{
	BBS_BACKEND_PHPBB *backend;
	PHPBB_USER_LIST_CTX lc;
	char err[512];
	int count = 0;
	int ret;

	if (p_list == NULL)
	{
		log_error("NULL pointer error");
		return -1;
	}
	backend = phpbb_user_list_backend();
	if (backend == NULL)
	{
		log_error("phpBB backend is not initialized");
		return -1;
	}

	p_list->user_count = 0;
	memset(&lc, 0, sizeof(lc));
	lc.list = p_list;

	ret = bbs_backend_phpbb_user_list(backend, phpbb_user_list_cb, &lc, &count, err, sizeof(err));
	if (ret != 0)
	{
		log_error("phpbb: user_list error: %s", err);
		return -2;
	}
	log_debug("phpbb: loaded %d users", p_list->user_count);
	return 0;
}

typedef struct _phpbb_online_list_ctx_t
{
	USER_ONLINE_LIST *list;
	int overflow_logged;
} PHPBB_ONLINE_LIST_CTX;

static int phpbb_online_cb(void *ctx, const BBS_BACKEND_ONLINE_USER *src)
{
	PHPBB_ONLINE_LIST_CTX *oc = ctx;
	USER_ONLINE_INFO *dst;

	if (src == NULL || src->uid <= 0)
	{
		return 0;
	}
	if (oc->list->user_count >= BBS_max_user_online_count)
	{
		if (!oc->overflow_logged)
		{
			log_error("phpbb: too many online users, exceeding limit %d", BBS_max_user_online_count);
			oc->overflow_logged = 1;
		}
		return 0;
	}

	dst = &(oc->list->users[oc->list->user_count]);
	memset(dst, 0, sizeof(*dst));
	dst->id = oc->list->user_count;
	copy_utf8_limit(dst->session_id, sizeof(dst->session_id), src->session_id);
	dst->user_info.id = dst->id;
	dst->user_info.uid = src->uid;
	copy_utf8_limit(dst->user_info.username, sizeof(dst->user_info.username), src->username);
	copy_utf8_limit(dst->user_info.nickname, sizeof(dst->user_info.nickname), src->username);
	dst->user_info.intro = "";
	copy_utf8_limit(dst->ip, sizeof(dst->ip), src->ip);
	copy_utf8_limit(dst->current_action, sizeof(dst->current_action), src->current_action);
	dst->current_action_title = NULL;
	dst->login_tm = (time_t)src->login_tm;
	dst->last_tm = (time_t)src->last_tm;
	oc->list->user_count++;
	return 0;
}

int backend_phpbb_user_online_list_load(USER_ONLINE_LIST *p_online_list, int *p_login_count)
{
	BBS_BACKEND_PHPBB *backend;
	PHPBB_ONLINE_LIST_CTX oc;
	char err[512];
	int user_count = 0;
	int guest_count = 0;
	int ret;

	if (p_online_list == NULL)
	{
		log_error("NULL pointer error");
		return -1;
	}
	backend = phpbb_user_list_backend();
	if (backend == NULL)
	{
		log_error("phpBB backend is not initialized");
		return -1;
	}

	p_online_list->user_count = 0;
	p_online_list->guest_count = 0;
	if (p_login_count != NULL)
	{
		*p_login_count = 0;
	}

	memset(&oc, 0, sizeof(oc));
	oc.list = p_online_list;

	ret = bbs_backend_phpbb_online_list(backend, phpbb_online_cb, &oc,
										&user_count, &guest_count, err, sizeof(err));
	if (ret != 0)
	{
		log_error("phpbb: online_list error: %s", err);
		return -2;
	}
	p_online_list->guest_count = guest_count;
	log_debug("phpbb: loaded %d online users, %d guests", p_online_list->user_count, guest_count);
	return 0;
}
