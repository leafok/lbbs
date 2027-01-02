/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * section_favor
 *   - data model and basic operations of user favorite sections
 *
 * Copyright (C) 2004-2005, 2025-2027  Ling YE <leaflet@leafok.com>
 */

#ifndef _SECTION_FAVOR_H_
#define _SECTION_FAVOR_H_

#include "bbs.h"
#include "xor_id_list.h"
#include <mysql.h>
#include <stdint.h>

enum section_favor_constant_t
{
	MAX_FAVOR_SID_BASE_CNT = BBS_max_section,
	MAX_FAVOR_SID_INC_CNT = XOR_ID_LIST_MAX_INC_CNT,
};

enum section_favor_set_result_t
{
	SECTION_FAVOR_SET_NO_CHANGE = 0,
	SECTION_FAVOR_SET_CHANGED = 1,
	SECTION_FAVOR_SET_UNDONE = 2,
	SECTION_FAVOR_SET_LIMITED = 3,
};

struct section_favor_t
{
	int uid;
	int32_t sid_base[MAX_FAVOR_SID_BASE_CNT];
	int sid_base_cnt;
	int32_t sid_inc[MAX_FAVOR_SID_INC_CNT];
	int sid_inc_cnt;
};
typedef struct section_favor_t SECTION_FAVOR;

extern SECTION_FAVOR BBS_section_favor;

// Load baseline section favorite from DB
extern int section_favor_load_db(MYSQL *db, int uid, SECTION_FAVOR *p_favor, int keep_inc);
// Clear data
extern int section_favor_unload(SECTION_FAVOR *p_favor);
// Save incremental section favorite to DB
extern int section_favor_save_inc_db(MYSQL *db, const SECTION_FAVOR *p_favor);
// Merge incremental section favorite to baseline, without DB read / write
extern int section_favor_merge_inc(SECTION_FAVOR *p_favor);

// Check if specific section was set as favorite
extern int section_favor_check(int32_t sid, const SECTION_FAVOR *p_favor);
// Count used favorite slots
extern int section_favor_slots_used(const SECTION_FAVOR *p_favor);
// Set specific section as favorite
extern int section_favor_set(int32_t sid, SECTION_FAVOR *p_favor, int state);

#endif //_SECTION_FAVOR_H_
