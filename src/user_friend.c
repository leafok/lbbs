/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * user_friend
 *   - data model and basic operations of user friends
 *
 * Copyright (C) 2004-2005, 2025-2027  Ling YE <leaflet@leafok.com>
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "user_friend.h"
#include "common.h"
#include "log.h"
#include "xor_id_list.h"
#include <string.h>
#include <strings.h>
#include <sys/param.h>

USER_FRIEND BBS_user_friend;

static const XOR_ID_LIST_DB_SPEC user_friend_db_spec = {
	"friend_list",
	"UID",
	"fUID",
};

static void user_friend_init_view(XOR_ID_LIST *p_view, const USER_FRIEND *p_friend)
{
	xor_id_list_init(p_view, p_friend->uid,
					 (int32_t *)p_friend->fuid_base, (int *)&p_friend->fuid_base_cnt, MAX_FRIEND_UID_BASE_CNT,
					 (int32_t *)p_friend->fuid_inc, (int *)&p_friend->fuid_inc_cnt, MAX_FRIEND_UID_INC_CNT,
					 &user_friend_db_spec);
}

int user_friend_load_db(MYSQL *db, int uid, USER_FRIEND *p_friend, int keep_inc)
{
	XOR_ID_LIST view;

	if (p_friend == NULL)
	{
		log_error("NULL pointer error");
		return -1;
	}

	p_friend->uid = uid;
	user_friend_init_view(&view, p_friend);
	return xor_id_list_load_db(db, &view, keep_inc);
}

int user_friend_unload(USER_FRIEND *p_friend)
{
	if (p_friend == NULL)
	{
		log_error("NULL pointer error");
		return -1;
	}

	p_friend->fuid_base_cnt = 0;
	p_friend->fuid_inc_cnt = 0;

	return 0;
}

int user_friend_save_inc_db(MYSQL *db, const USER_FRIEND *p_friend)
{
	XOR_ID_LIST view;

	if (p_friend == NULL)
	{
		log_error("NULL pointer error");
		return -1;
	}

	user_friend_init_view(&view, p_friend);
	return xor_id_list_save_inc_db(db, &view);
}

int user_friend_merge_inc(USER_FRIEND *p_friend)
{
	XOR_ID_LIST view;

	if (p_friend == NULL)
	{
		log_error("NULL pointer error");
		return -1;
	}

	user_friend_init_view(&view, p_friend);
	return xor_id_list_merge_inc(&view);
}

int user_friend_check(int32_t fuid, const USER_FRIEND *p_friend)
{
	XOR_ID_LIST view;

	if (p_friend == NULL)
	{
		log_error("NULL pointer error");
		return -1;
	}

	user_friend_init_view(&view, p_friend);
	return xor_id_list_check(fuid, &view);
}

int user_friend_slots_used(const USER_FRIEND *p_friend)
{
	XOR_ID_LIST view;
	int32_t fuids[MAX_FRIEND_UID_BASE_CNT + MAX_FRIEND_UID_INC_CNT];
	int count;

	if (p_friend == NULL)
	{
		log_error("NULL pointer error");
		return -1;
	}

	if (p_friend->fuid_base_cnt + p_friend->fuid_inc_cnt < MAX_FRIEND_UID_BASE_CNT)
	{
		// Below the cap the merged count cannot reach the cap, so skip the merge
		return p_friend->fuid_base_cnt + p_friend->fuid_inc_cnt;
	}

	user_friend_init_view(&view, p_friend);
	if (xor_id_list_merge_view(&view, fuids, MAX_FRIEND_UID_BASE_CNT + MAX_FRIEND_UID_INC_CNT, &count) < 0)
	{
		return -1;
	}

	return count;
}

int user_friend_set(int32_t fuid, USER_FRIEND *p_friend, int state)
{
	XOR_ID_LIST view;
	int ret;

	if (p_friend == NULL)
	{
		log_error("NULL pointer error");
		return -1;
	}

	if (state && fuid == p_friend->uid)
	{
		return USER_FRIEND_SET_NO_CHANGE;
	}

	if (state)
	{
		ret = user_friend_check(fuid, p_friend);
		if (ret < 0)
		{
			return ret;
		}
		if (ret)
		{
			return USER_FRIEND_SET_NO_CHANGE;
		}

		ret = user_friend_slots_used(p_friend);
		if (ret < 0)
		{
			return ret;
		}
		if (ret >= MAX_FRIEND_UID_BASE_CNT)
		{
			return USER_FRIEND_SET_LIMITED;
		}
	}

	user_friend_init_view(&view, p_friend);
	return xor_id_list_set(fuid, state, &view);
}

int query_friend_users(USER_FRIEND *p_friend, int page_id, int page_size, USER_INFO *p_users,
					   int *p_user_count, int *p_page_count)
{
	int32_t fuids[MAX_FRIEND_UID_BASE_CNT];
	int total;
	int offset;
	int page_limit;
	int scan_index;
	int skipped_count = 0;
	int j = 0;
	int ret;

	if (p_friend == NULL || p_users == NULL || p_user_count == NULL || p_page_count == NULL || page_size <= 0)
	{
		log_error("Invalid parameter error");
		return -1;
	}

	{
		XOR_ID_LIST view;

		user_friend_init_view(&view, p_friend);
		if (xor_id_list_merge_view(&view, fuids, MAX_FRIEND_UID_BASE_CNT, &total) < 0)
		{
			return -2;
		}
	}

	*p_page_count = (total + page_size - 1) / page_size;
	*p_user_count = 0;

	if (total == 0)
	{
		return 0;
	}

	if (page_id < 0 || page_id >= *p_page_count)
	{
		log_error("Invalid page_id = %d, not in range [0, %d)", page_id, *p_page_count);
		return -1;
	}

	offset = page_id * page_size;
	page_limit = MIN(offset + page_size, total);
	scan_index = offset;

	while (j < page_size && scan_index < page_limit)
	{
		int32_t fuid = fuids[scan_index++];

		ret = query_user_info_by_uid(fuid, &p_users[j], NULL, 0);
		if (ret <= 0)
		{
			if (ret < 0)
			{
				log_error("query_user_info_by_uid(uid=%d) error", fuid);
			}
			else
			{
				int set_ret;

				log_error("friend_list uid=%d not found", fuid);
				set_ret = user_friend_set(fuid, p_friend, 0);
				if (set_ret < 0)
				{
					log_error("user_friend_set(uid=%d, 0) error", fuid);
				}
				else if (page_limit < total)
				{
					page_limit++; // The removed friend frees a slot for the next user
				}
			}
			skipped_count++;
			continue;
		}

		j++;
	}
	*p_user_count = j;

	if (skipped_count > 0)
	{
		XOR_ID_LIST view;
		int new_total = total;

		log_common("Skipped %d unavailable friend users for uid=%d", skipped_count, p_friend->uid);
		user_friend_init_view(&view, p_friend);
		if (xor_id_list_merge_view(&view, fuids, MAX_FRIEND_UID_BASE_CNT, &new_total) == 0)
		{
			total = new_total;
		}
		*p_page_count = (total + page_size - 1) / page_size;
	}

	return 0;
}

int query_friend_users_by_prefix(USER_FRIEND *p_friend, const char *prefix, int page_id, int page_size,
								 USER_INFO *p_users, int *p_user_count, int *p_page_count)
{
	int32_t fuids[MAX_FRIEND_UID_BASE_CNT];
	USER_INFO user_info;
	int total;
	int start;
	int match_count = 0;
	int copy_count = 0;
	int skipped_count = 0;
	int ret;
	size_t prefix_len;
	int i;

	if (p_friend == NULL || prefix == NULL || prefix[0] == '\0' || p_users == NULL ||
		p_user_count == NULL || p_page_count == NULL || page_size <= 0)
	{
		log_error("Invalid parameter error");
		return -1;
	}

	*p_user_count = 0;
	*p_page_count = 0;

	{
		XOR_ID_LIST view;

		user_friend_init_view(&view, p_friend);
		if (xor_id_list_merge_view(&view, fuids, MAX_FRIEND_UID_BASE_CNT, &total) < 0)
		{
			return -2;
		}
	}

	if (total == 0)
	{
		return 0;
	}

	prefix_len = strlen(prefix);
	start = page_id * page_size;

	for (i = 0; i < total; i++)
	{
		int32_t fuid = fuids[i];

		ret = query_user_info_by_uid(fuid, &user_info, NULL, 0);
		if (ret <= 0)
		{
			if (ret < 0)
			{
				log_error("query_user_info_by_uid(uid=%d) error", fuid);
			}
			else
			{
				int set_ret;

				log_error("friend_list uid=%d not found", fuid);
				set_ret = user_friend_set(fuid, p_friend, 0);
				if (set_ret < 0)
				{
					log_error("user_friend_set(uid=%d, 0) error", fuid);
				}
			}
			skipped_count++;
			continue;
		}

		if (strncasecmp(user_info.username, prefix, prefix_len) != 0)
		{
			continue;
		}

		if (match_count >= start && copy_count < page_size)
		{
			p_users[copy_count++] = user_info;
		}
		match_count++;
	}

	*p_page_count = (match_count + page_size - 1) / page_size;
	if (match_count > 0 && (page_id < 0 || page_id >= *p_page_count))
	{
		log_error("Invalid page_id = %d, not in range [0, %d)", page_id, *p_page_count);
		return -1;
	}
	*p_user_count = copy_count;

	if (skipped_count > 0)
	{
		log_common("Skipped %d unavailable friend users for uid=%d", skipped_count, p_friend->uid);
	}

	return 0;
}
