/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * article_favor
 *   - data model and basic operations of user favorite articles
 *
 * Copyright (C) 2004-2005, 2025-2027  Ling YE <leaflet@leafok.com>
 */

#ifndef _ARTICLE_FAVOR_H_
#define _ARTICLE_FAVOR_H_

#include "section_list.h"
#include "xor_id_list.h"
#include <mysql.h>
#include <stdint.h>

enum article_favor_constant_t
{
	MAX_FAVOR_AID_BASE_CNT = 2000,
	MAX_FAVOR_AID_INC_CNT = XOR_ID_LIST_MAX_INC_CNT,
};

enum article_favor_set_result_t
{
	ARTICLE_FAVOR_SET_NO_CHANGE = 0,
	ARTICLE_FAVOR_SET_CHANGED = 1,
	ARTICLE_FAVOR_SET_UNDONE = 2,
	ARTICLE_FAVOR_SET_LIMITED = 3,
};

struct article_favor_t;
typedef struct article_favor_t ARTICLE_FAVOR;
typedef int (*article_favor_save_cb)(const ARTICLE_FAVOR *p_favor);

struct article_favor_t
{
	int uid;
	int32_t aid_base[MAX_FAVOR_AID_BASE_CNT];
	int aid_base_cnt;
	int32_t aid_inc[MAX_FAVOR_AID_INC_CNT];
	int aid_inc_cnt;
	// Optional incremental-save hook; when NULL, a local DB connection is used
	article_favor_save_cb save_inc;
};

extern ARTICLE_FAVOR BBS_article_favor;

// Load baseline article favorite from DB
extern int article_favor_load_db(MYSQL *db, int uid, ARTICLE_FAVOR *p_favor, int keep_inc);
// Clear data
extern int article_favor_unload(ARTICLE_FAVOR *p_favor);
// Save incremental article favorite to DB
extern int article_favor_save_inc_db(MYSQL *db, const ARTICLE_FAVOR *p_favor);
// Merge incremental article favorite to baseline, without DB read / write
extern int article_favor_merge_inc(ARTICLE_FAVOR *p_favor);

// Check if specific article was set as favorite
extern int article_favor_check(int32_t aid, const ARTICLE_FAVOR *p_favor);
// Count used favorite slots
extern int article_favor_slots_used(const ARTICLE_FAVOR *p_favor);
// Set specific article as favorite
extern int article_favor_set(int32_t aid, ARTICLE_FAVOR *p_favor, int state);

extern int query_favor_articles(ARTICLE_FAVOR *p_favor, int page_id, int page_size, const ARTICLE **p_articles,
								char p_snames[][BBS_section_name_max_len + 1], int *p_article_count, int *p_page_count);

#endif //_ARTICLE_FAVOR_H_
