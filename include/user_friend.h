/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * user_friend
 *   - data model and basic operations of user friends
 *
 * Copyright (C) 2004-2005, 2025-2027  Ling YE <leaflet@leafok.com>
 */

#ifndef _USER_FRIEND_H_
#define _USER_FRIEND_H_

#include "user_list.h"
#include "xor_id_list.h"
#include <stdint.h>

enum user_friend_constant_t
{
	MAX_FRIEND_UID_BASE_CNT = 1000,
	MAX_FRIEND_UID_INC_CNT = XOR_ID_LIST_MAX_INC_CNT,
};

enum user_friend_set_result_t
{
	USER_FRIEND_SET_NO_CHANGE = 0,
	USER_FRIEND_SET_CHANGED = 1,
	USER_FRIEND_SET_UNDONE = 2,
	USER_FRIEND_SET_LIMITED = 3,
};

struct user_friend_t
{
	int uid;
	int32_t fuid_base[MAX_FRIEND_UID_BASE_CNT];
	int fuid_base_cnt;
	int32_t fuid_inc[MAX_FRIEND_UID_INC_CNT];
	int fuid_inc_cnt;
};
typedef struct user_friend_t USER_FRIEND;

extern USER_FRIEND BBS_user_friend;

// Load baseline friend UIDs from DB
extern int user_friend_load_db(MYSQL *db, int uid, USER_FRIEND *p_friend, int keep_inc);
// Clear data
extern int user_friend_unload(USER_FRIEND *p_friend);
// Save incremental friend UIDs to DB
extern int user_friend_save_inc_db(MYSQL *db, const USER_FRIEND *p_friend);
// Merge incremental friend UIDs to baseline, without DB read / write
extern int user_friend_merge_inc(USER_FRIEND *p_friend);

// Check if specific user was set as friend
extern int user_friend_check(int32_t fuid, const USER_FRIEND *p_friend);
// Count used friend slots
extern int user_friend_slots_used(const USER_FRIEND *p_friend);
// Set specific user as friend
extern int user_friend_set(int32_t fuid, USER_FRIEND *p_friend, int state);

extern int query_friend_users(USER_FRIEND *p_friend, int page_id, int page_size, USER_INFO *p_users,
							  int *p_user_count, int *p_page_count);
extern int query_friend_users_by_prefix(USER_FRIEND *p_friend, const char *prefix, int page_id, int page_size,
										USER_INFO *p_users, int *p_user_count, int *p_page_count);

#endif //_USER_FRIEND_H_
