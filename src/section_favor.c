/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * section_favor
 *   - data model and basic operations of user favorite sections
 *
 * Copyright (C) 2004-2005, 2025-2027  Ling YE <leaflet@leafok.com>
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "section_favor.h"
#include "common.h"
#include "log.h"
#include "xor_id_list.h"
#include <string.h>

SECTION_FAVOR BBS_section_favor;

static const XOR_ID_LIST_DB_SPEC section_favor_db_spec = {
	"section_favorite",
	"UID",
	"SID",
};

static void section_favor_init_view(XOR_ID_LIST *p_view, const SECTION_FAVOR *p_favor)
{
	xor_id_list_init(p_view, p_favor->uid,
					 (int32_t *)p_favor->sid_base, (int *)&p_favor->sid_base_cnt, MAX_FAVOR_SID_BASE_CNT,
					 (int32_t *)p_favor->sid_inc, (int *)&p_favor->sid_inc_cnt, MAX_FAVOR_SID_INC_CNT,
					 &section_favor_db_spec);
}

int section_favor_load_db(MYSQL *db, int uid, SECTION_FAVOR *p_favor, int keep_inc)
{
	XOR_ID_LIST view;

	if (p_favor == NULL)
	{
		log_error("NULL pointer error");
		return -1;
	}

	p_favor->uid = uid;
	section_favor_init_view(&view, p_favor);
	return xor_id_list_load_db(db, &view, keep_inc);
}

int section_favor_unload(SECTION_FAVOR *p_favor)
{
	if (p_favor == NULL)
	{
		log_error("NULL pointer error");
		return -1;
	}

	p_favor->sid_base_cnt = 0;
	p_favor->sid_inc_cnt = 0;

	return 0;
}

int section_favor_save_inc_db(MYSQL *db, const SECTION_FAVOR *p_favor)
{
	XOR_ID_LIST view;

	if (p_favor == NULL)
	{
		log_error("NULL pointer error");
		return -1;
	}

	section_favor_init_view(&view, p_favor);
	return xor_id_list_save_inc_db(db, &view);
}

int section_favor_merge_inc(SECTION_FAVOR *p_favor)
{
	XOR_ID_LIST view;

	if (p_favor == NULL)
	{
		log_error("NULL pointer error");
		return -1;
	}

	section_favor_init_view(&view, p_favor);
	return xor_id_list_merge_inc(&view);
}

int section_favor_check(int32_t sid, const SECTION_FAVOR *p_favor)
{
	XOR_ID_LIST view;

	if (p_favor == NULL)
	{
		log_error("NULL pointer error");
		return -1;
	}

	section_favor_init_view(&view, p_favor);
	return xor_id_list_check(sid, &view);
}

int section_favor_slots_used(const SECTION_FAVOR *p_favor)
{
	XOR_ID_LIST view;
	int32_t sids[MAX_FAVOR_SID_BASE_CNT + MAX_FAVOR_SID_INC_CNT];
	int count;

	if (p_favor == NULL)
	{
		log_error("NULL pointer error");
		return -1;
	}

	if (p_favor->sid_base_cnt + p_favor->sid_inc_cnt < MAX_FAVOR_SID_BASE_CNT)
	{
		// Below the cap the merged count cannot reach the cap, so skip the merge
		return p_favor->sid_base_cnt + p_favor->sid_inc_cnt;
	}

	section_favor_init_view(&view, p_favor);
	if (xor_id_list_merge_view(&view, sids, MAX_FAVOR_SID_BASE_CNT + MAX_FAVOR_SID_INC_CNT, &count) < 0)
	{
		return -1;
	}

	return count;
}

int section_favor_set(int32_t sid, SECTION_FAVOR *p_favor, int state)
{
	XOR_ID_LIST view;
	int ret;

	if (p_favor == NULL)
	{
		log_error("NULL pointer error");
		return -1;
	}

	if (state)
	{
		ret = section_favor_check(sid, p_favor);
		if (ret < 0)
		{
			return ret;
		}
		if (ret)
		{
			return SECTION_FAVOR_SET_NO_CHANGE;
		}

		ret = section_favor_slots_used(p_favor);
		if (ret < 0)
		{
			return ret;
		}
		if (ret >= MAX_FAVOR_SID_BASE_CNT)
		{
			return SECTION_FAVOR_SET_LIMITED;
		}
	}

	section_favor_init_view(&view, p_favor);
	return xor_id_list_set(sid, state, &view);
}
