/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * article_favor
 *   - data model and basic operations of user favorite articles
 *
 * Copyright (C) 2004-2005, 2025-2026  Ling YE <leaflet@leafok.com>
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "article_favor.h"
#include "common.h"
#include "database.h"
#include "log.h"
#include "xor_id_list.h"
#include <string.h>
#include <sys/param.h>

ARTICLE_FAVOR BBS_article_favor;

static const XOR_ID_LIST_DB_SPEC article_favor_db_spec = {
	"article_favorite",
	"UID",
	"AID",
};

static void article_favor_init_view(XOR_ID_LIST *p_view, const ARTICLE_FAVOR *p_favor)
{
	xor_id_list_init(p_view, p_favor->uid,
					 (int32_t *)p_favor->aid_base, (int *)&p_favor->aid_base_cnt, MAX_FAVOR_AID_BASE_CNT,
					 (int32_t *)p_favor->aid_inc, (int *)&p_favor->aid_inc_cnt, MAX_FAVOR_AID_INC_CNT,
					 &article_favor_db_spec);
}

int article_favor_load_db(MYSQL *db, int uid, ARTICLE_FAVOR *p_favor, int keep_inc)
{
	XOR_ID_LIST view;

	if (p_favor == NULL)
	{
		log_error("NULL pointer error");
		return -1;
	}

	p_favor->uid = uid;
	p_favor->save_inc = NULL;
	article_favor_init_view(&view, p_favor);
	return xor_id_list_load_db(db, &view, keep_inc);
}


int article_favor_unload(ARTICLE_FAVOR *p_favor)
{
	if (p_favor == NULL)
	{
		log_error("NULL pointer error");
		return -1;
	}

	p_favor->aid_base_cnt = 0;
	p_favor->aid_inc_cnt = 0;

	return 0;
}

int article_favor_save_inc_db(MYSQL *db, const ARTICLE_FAVOR *p_favor)
{
	XOR_ID_LIST view;

	if (p_favor == NULL)
	{
		log_error("NULL pointer error");
		return -1;
	}

	article_favor_init_view(&view, p_favor);
	return xor_id_list_save_inc_db(db, &view);
}

static int article_favor_save_inc_local(const ARTICLE_FAVOR *p_favor)
{
	MYSQL *db;
	int ret;

	if (p_favor == NULL)
	{
		log_error("NULL pointer error");
		return -1;
	}

	if (p_favor->uid <= 0 || p_favor->aid_inc_cnt == 0)
	{
		return 0;
	}

	if ((db = db_open()) == NULL)
	{
		log_error("xor_id_list_save_inc() error: Unable to open DB");
		return -2;
	}

	ret = article_favor_save_inc_db(db, p_favor);
	mysql_close(db);

	return ret;
}

static int article_favor_save_inc(const ARTICLE_FAVOR *p_favor)
{
	if (p_favor == NULL)
	{
		log_error("NULL pointer error");
		return -1;
	}

	if (p_favor->save_inc != NULL)
	{
		return p_favor->save_inc(p_favor);
	}

	return article_favor_save_inc_local(p_favor);
}

static int article_favor_in_inc(int32_t aid, const ARTICLE_FAVOR *p_favor)
{
	int left = 0;
	int right = p_favor->aid_inc_cnt - 1;
	int mid;

	while (left <= right)
	{
		mid = left + (right - left) / 2;
		if (aid < p_favor->aid_inc[mid])
		{
			right = mid - 1;
		}
		else if (aid > p_favor->aid_inc[mid])
		{
			left = mid + 1;
		}
		else
		{
			return 1;
		}
	}

	return 0;
}

int article_favor_merge_inc(ARTICLE_FAVOR *p_favor)
{
	XOR_ID_LIST view;

	if (p_favor == NULL)
	{
		log_error("NULL pointer error");
		return -1;
	}

	article_favor_init_view(&view, p_favor);
	return xor_id_list_merge_inc(&view);
}

int article_favor_check(int32_t aid, const ARTICLE_FAVOR *p_favor)
{
	XOR_ID_LIST view;

	if (p_favor == NULL)
	{
		log_error("NULL pointer error");
		return -1;
	}

	article_favor_init_view(&view, p_favor);
	return xor_id_list_check(aid, &view);
}

int article_favor_slots_used(const ARTICLE_FAVOR *p_favor)
{
	XOR_ID_LIST view;
	int32_t aids[MAX_FAVOR_AID_BASE_CNT + MAX_FAVOR_AID_INC_CNT];
	int count;

	if (p_favor == NULL)
	{
		log_error("NULL pointer error");
		return -1;
	}

	if (p_favor->aid_base_cnt + p_favor->aid_inc_cnt < MAX_FAVOR_AID_BASE_CNT)
	{
		// Below the cap the merged count cannot reach the cap, so skip the merge
		return p_favor->aid_base_cnt + p_favor->aid_inc_cnt;
	}

	article_favor_init_view(&view, p_favor);
	if (xor_id_list_merge_view(&view, aids, MAX_FAVOR_AID_BASE_CNT + MAX_FAVOR_AID_INC_CNT, &count) < 0)
	{
		return -1;
	}

	return count;
}

int article_favor_set(int32_t aid, ARTICLE_FAVOR *p_favor, int state)
{
	XOR_ID_LIST view;
	int ret;

	if (p_favor == NULL)
	{
		log_error("NULL pointer error");
		return -1;
	}

	ret = article_favor_check(aid, p_favor);
	if (ret < 0)
	{
		return ret;
	}
	if (state)
	{
		if (ret)
		{
			return ARTICLE_FAVOR_SET_NO_CHANGE;
		}

		ret = article_favor_slots_used(p_favor);
		if (ret < 0)
		{
			return ret;
		}
		if (ret >= MAX_FAVOR_AID_BASE_CNT)
		{
			return ARTICLE_FAVOR_SET_LIMITED;
		}
	}
	else if (!ret)
	{
		return ARTICLE_FAVOR_SET_NO_CHANGE;
	}

	if (p_favor->aid_inc_cnt >= MAX_FAVOR_AID_INC_CNT &&
		!article_favor_in_inc(aid, p_favor))
	{
		if (article_favor_save_inc(p_favor) < 0)
		{
			log_error("article_favor_save_inc() error");
			return -2;
		}
		if (article_favor_merge_inc(p_favor) < 0)
		{
			log_error("article_favor_merge_inc() error");
			return -2;
		}
	}

	article_favor_init_view(&view, p_favor);
	return xor_id_list_set(aid, state, &view);
}

int query_favor_articles(ARTICLE_FAVOR *p_favor, int page_id, int page_size, const ARTICLE **p_articles,
						 char p_snames[][BBS_section_name_max_len + 1], int *p_article_count, int *p_page_count)
{
	SECTION_LIST *p_section;
	int32_t aid;
	int offset;
	int page_limit;
	int scan_index;
	int j;
	int skipped_count = 0;

	if (p_favor == NULL || p_articles == NULL || p_article_count == NULL || p_page_count == NULL || page_size <= 0)
	{
		log_error("Invalid parameter error");
		return -1;
	}

	if (article_favor_save_inc(p_favor) < 0)
	{
		log_error("article_favor_save_inc() error");
		return -2;
	}
	if (article_favor_merge_inc(p_favor) < 0)
	{
		log_error("article_favor_merge_inc() error");
		return -2;
	}

	*p_page_count = (p_favor->aid_base_cnt + page_size - 1) / page_size;
	*p_article_count = 0;

	if (p_favor->aid_base_cnt == 0)
	{
		// empty list
		return 0;
	}

	if (page_id < 0 || page_id >= *p_page_count)
	{
		log_error("Invalid page_id = %d, not in range [0, %d)", page_id, *p_page_count);
		return -1;
	}

	offset = page_id * page_size;
	page_limit = MIN(offset + page_size, p_favor->aid_base_cnt);
	scan_index = offset;
	j = 0;

	while (j < page_size && scan_index < page_limit)
	{
		aid = p_favor->aid_base[scan_index++];
		p_articles[j] = article_block_find_by_aid(aid);
		if (p_articles[j] == NULL)
		{
			log_error("article_block_find_by_aid(aid=%d) error: page_id=%d, i=%d",
					  aid, page_id, scan_index - 1 - offset);
			article_favor_set(aid, p_favor, 0); // Remove invalid aid from list
			skipped_count++;
			if (page_limit < p_favor->aid_base_cnt)
			{
				page_limit++; // The removed base entry frees a slot for the next article
			}
			continue;
		}

		p_section = section_list_find_by_sid(p_articles[j]->sid);
		if (p_section == NULL)
		{
			log_error("section_list_find_by_sid(%d) error", p_articles[j]->sid);
			skipped_count++;
			continue;
		}

		if (get_section_info(p_section, p_snames[j], NULL, NULL) < 0)
		{
			log_error("get_section_info(sid=%d) error", p_section->sid);
			skipped_count++;
			continue;
		}

		j++;
	}
	*p_article_count = j;

	if (skipped_count > 0)
	{
		log_common("Skipped %d unavailable favorite articles for uid=%d", skipped_count, p_favor->uid);

		if (article_favor_save_inc(p_favor) < 0)
		{
			log_error("article_favor_save_inc() error");
		}
		else if (article_favor_merge_inc(p_favor) < 0)
		{
			log_error("article_favor_merge_inc() error");
		}

		*p_page_count = (p_favor->aid_base_cnt + page_size - 1) / page_size;
	}

	return 0;
}
