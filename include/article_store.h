/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * article_store
 *   - headless article write transaction shared by the interactive
 *     post/reply paths and the NNTP bridge (innbbsd)
 *
 * Copyright (C) 2004-2005, 2025-2026  Ling YE <leaflet@leafok.com>
 */

#ifndef ARTICLE_STORE_H
#define ARTICLE_STORE_H

#include <mysql.h>
#include <stdint.h>

enum article_store_field_len_t
{
	ARTICLE_STORE_USERNAME_MAX_LEN = 20,
	ARTICLE_STORE_NICKNAME_MAX_LEN = 20,
	ARTICLE_STORE_TITLE_MAX_LEN = 80,
	ARTICLE_STORE_IP_MAX_LEN = 45,
	ARTICLE_STORE_TITLE_BUF_LEN = ARTICLE_STORE_TITLE_MAX_LEN * 4 + 1,
};

typedef struct
{
	int32_t sid;		  // section id
	int32_t tid;		  // 0 = new topic; otherwise the root article AID
	int32_t parent_tid;	  // replied-to article's TID as the caller sees it (may be 0); notification scope
	int32_t parent_aid;	  // replied-to article AID (notification scope); 0 for a new topic
	int32_t uid;		  // author UID
	int32_t sys_id;		  // sender of the reply notification; used only when notify != 0
	const char *username; // author username (escaped by the store)
	const char *nickname; // author nickname (escaped by the store)
	const char *title;	  // article title (escaped by the store)
	const char *content;  // article body, LML text (escaped by the store)
	int32_t content_len;  // body bytes; negative means strlen(content)
	int transship;		  // 0/1; reply callers pass 0
	const char *sub_ip;	  // source address (escaped by the store)
	int reply_note;		  // 0/1 written to bbs.reply_note
	int exp_snapshot;	  // value written to bbs.exp (author exp at post time)
	int icon;			  // value written to bbs.icon (interactive paths use 1)
	int exp_delta;		  // 0 = do not touch user_pubinfo.exp; otherwise add this
	int64_t sub_epoch;	  // >0 = UTC epoch for sub_dt/last_reply_dt instead of NOW()
	int notify;			  // 1 = insert bbs_msg notifications for reply authors
} article_store_req;

typedef struct
{
	int32_t aid;
	int32_t cid;
} article_store_res;

// Runs the whole write transaction on `db` (SET autocommit=0 / BEGIN / COMMIT) and restores
// autocommit=1 before returning, so a caller that reuses the connection starts outside a
// transaction. On failure it ROLLBACKs and returns -1; `db` is never closed here.
int article_store_write(MYSQL *db, const article_store_req *req, article_store_res *res);

#endif
