/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * test_article_favor
 *   - tester for data model and basic operations of user favorite articles
 *
 * Copyright (C) 2004-2005, 2025-2026  Ling YE <leaflet@leafok.com>
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "article_favor.h"
#include <stdio.h>
#include <string.h>

static int test_save_cb_calls;
static int test_save_cb_rc;
static int test_save_cb_uid;
static int test_save_cb_inc_cnt;

static int test_save_cb(const ARTICLE_FAVOR *p_favor)
{
	test_save_cb_calls++;
	test_save_cb_uid = p_favor->uid;
	test_save_cb_inc_cnt = p_favor->aid_inc_cnt;
	return test_save_cb_rc;
}

int main(int argc, char *argv[])
{
	ARTICLE_FAVOR favor;
	int32_t aid;
	int i;
	int ret = 0;

	if (article_favor_load_db(NULL, 0, &favor, 0) != 0)
	{
		printf("article_favor_load_db() failed\n");
		return 1;
	}

	printf("Test #1\n");

	for (i = MAX_FAVOR_AID_INC_CNT * 3; i > 0; i--)
	{
		if (i % MAX_FAVOR_AID_INC_CNT == 0 || i % MAX_FAVOR_AID_INC_CNT == MAX_FAVOR_AID_INC_CNT / 2)
		{
			printf("Base cnt = %d, Inc cnt = %d\n", favor.aid_base_cnt, favor.aid_inc_cnt);
		}

		aid = i * 5 + 7;
		if (article_favor_check(aid, &favor) != 0)
		{
			printf("article_favor_check(%d) != 0\n", aid);
			break;
		}
		if (article_favor_set(aid, &favor, 1) != 1)
		{
			printf("article_favor_set(%d, 1) != 1\n", aid);
			break;
		}
		if (article_favor_check(aid, &favor) != 1)
		{
			printf("article_favor_check(%d) != 1\n", aid);
			break;
		}
		if ((ret = article_favor_set(aid, &favor, 0)) != 2)
		{
			printf("article_favor_set(%d, 0) != 2, ret = %d\n", aid, ret);
			break;
		}

		if (article_favor_check(aid, &favor) != 0)
		{
			printf("article_favor_check(%d) != 0\n", aid);
			break;
		}
	}

	printf("Base cnt = %d, Inc cnt = %d\n", favor.aid_base_cnt, favor.aid_inc_cnt);

	printf("Test #2\n");

	article_favor_merge_inc(&favor);

	printf("Base cnt = %d, Inc cnt = %d\n", favor.aid_base_cnt, favor.aid_inc_cnt);

	for (i = MAX_FAVOR_AID_INC_CNT * 3; i > 0; i--)
	{
		if (i % MAX_FAVOR_AID_INC_CNT == 0 || i % MAX_FAVOR_AID_INC_CNT == MAX_FAVOR_AID_INC_CNT / 2)
		{
			printf("Base cnt = %d, Inc cnt = %d\n", favor.aid_base_cnt, favor.aid_inc_cnt);
		}

		aid = i * 5 + 7;
		if (article_favor_check(aid, &favor) != 0)
		{
			printf("article_favor_check(%d) != 0\n", aid);
			break;
		}

		if (article_favor_set(aid, &favor, 1) != 1)
		{
			printf("article_favor_set(%d, 1) != 1\n", aid);
			break;
		}
		if (article_favor_check(aid, &favor) != 1)
		{
			printf("article_favor_check(%d) != 1\n", aid);
			break;
		}
	}

	printf("Base cnt = %d, Inc cnt = %d\n", favor.aid_base_cnt, favor.aid_inc_cnt);

	printf("Test #3\n");

	article_favor_merge_inc(&favor);

	printf("Base cnt = %d, Inc cnt = %d\n", favor.aid_base_cnt, favor.aid_inc_cnt);

	for (i = MAX_FAVOR_AID_INC_CNT * 3; i > 0; i--)
	{
		if (i % MAX_FAVOR_AID_INC_CNT == 0 || i % MAX_FAVOR_AID_INC_CNT == MAX_FAVOR_AID_INC_CNT / 2)
		{
			printf("Base cnt = %d, Inc cnt = %d\n", favor.aid_base_cnt, favor.aid_inc_cnt);
		}

		aid = i * 5 + 7;
		if (article_favor_check(aid, &favor) != 1)
		{
			printf("article_favor_check(%d) != 1\n", aid);
			break;
		}

		if (article_favor_set(aid, &favor, 1) != 0)
		{
			printf("article_favor_set(%d, 1) != 0\n", aid);
			break;
		}

		if (article_favor_check(aid, &favor) != 1)
		{
			printf("article_favor_check(%d) != 1\n", aid);
			break;
		}

		if (article_favor_set(aid, &favor, 0) != 1)
		{
			printf("article_favor_set(%d, 0) != 1\n", aid);
			break;
		}

		if (article_favor_check(aid, &favor) != 0)
		{
			printf("article_favor_check(%d) != 0\n", aid);
			break;
		}
	}

	printf("Base cnt = %d, Inc cnt = %d\n", favor.aid_base_cnt, favor.aid_inc_cnt);

	printf("Test #4\n");

	article_favor_merge_inc(&favor);

	printf("Base cnt = %d, Inc cnt = %d\n", favor.aid_base_cnt, favor.aid_inc_cnt);

	article_favor_unload(&favor);

	printf("Test #5\n");
	{
		ARTICLE_FAVOR full;

		memset(&full, 0, sizeof(full));
		for (i = 0; i < MAX_FAVOR_AID_BASE_CNT; i++)
		{
			if (article_favor_set(i + 1, &full, 1) != ARTICLE_FAVOR_SET_CHANGED)
			{
				printf("article_favor_set(%d, 1) failed while filling to the cap\n", i + 1);
				return 1;
			}
		}
		if (article_favor_slots_used(&full) != MAX_FAVOR_AID_BASE_CNT ||
			article_favor_set(MAX_FAVOR_AID_BASE_CNT + 1, &full, 1) != ARTICLE_FAVOR_SET_LIMITED ||
			article_favor_slots_used(&full) != MAX_FAVOR_AID_BASE_CNT)
		{
			printf("article_favor_add limit check failed\n");
			return 1;
		}
		if (article_favor_set(1, &full, 0) != ARTICLE_FAVOR_SET_CHANGED ||
			article_favor_slots_used(&full) != MAX_FAVOR_AID_BASE_CNT - 1 ||
			article_favor_set(MAX_FAVOR_AID_BASE_CNT + 1, &full, 1) != ARTICLE_FAVOR_SET_CHANGED ||
			article_favor_slots_used(&full) != MAX_FAVOR_AID_BASE_CNT ||
			article_favor_set(1, &full, 1) != ARTICLE_FAVOR_SET_LIMITED)
		{
			printf("article_favor slot replacement check failed\n");
			return 1;
		}
		if (article_favor_slots_used(NULL) != -1)
		{
			printf("article_favor_slots_used(NULL) != -1\n");
			return 1;
		}
	}

	printf("Test #6: save callback and inc flush\n");
	{
		ARTICLE_FAVOR cb;

		memset(&cb, 0, sizeof(cb));
		cb.uid = 42;
		cb.save_inc = test_save_cb;
		test_save_cb_calls = 0;
		test_save_cb_rc = 0;
		test_save_cb_uid = 0;
		test_save_cb_inc_cnt = 0;

		for (i = 1; i <= MAX_FAVOR_AID_INC_CNT; i++)
		{
			if (article_favor_set(i, &cb, 1) != ARTICLE_FAVOR_SET_CHANGED)
			{
				printf("callback setup add %d failed\n", i);
				return 1;
			}
		}
		if (test_save_cb_calls != 0 || cb.aid_inc_cnt != MAX_FAVOR_AID_INC_CNT)
		{
			printf("callback should not be called before inc is full\n");
			return 1;
		}
		if (article_favor_set(MAX_FAVOR_AID_INC_CNT + 1, &cb, 1) != ARTICLE_FAVOR_SET_CHANGED ||
			test_save_cb_calls != 1 || test_save_cb_uid != 42 ||
			test_save_cb_inc_cnt != MAX_FAVOR_AID_INC_CNT ||
			cb.aid_base_cnt != MAX_FAVOR_AID_INC_CNT || cb.aid_inc_cnt != 1 ||
			cb.aid_inc[0] != MAX_FAVOR_AID_INC_CNT + 1)
		{
			printf("callback flush on full inc failed\n");
			return 1;
		}
		for (i = MAX_FAVOR_AID_INC_CNT + 2; i <= MAX_FAVOR_AID_BASE_CNT; i++)
		{
			if (article_favor_set(i, &cb, 1) != ARTICLE_FAVOR_SET_CHANGED)
			{
				printf("callback refill add %d failed\n", i);
				return 1;
			}
		}
		if (test_save_cb_calls != 1 || cb.aid_inc_cnt != MAX_FAVOR_AID_INC_CNT)
		{
			printf("callback should stay idle while refilling\n");
			return 1;
		}
		if (article_favor_set(1500, &cb, 0) != ARTICLE_FAVOR_SET_UNDONE ||
			test_save_cb_calls != 1 || cb.aid_inc_cnt != MAX_FAVOR_AID_INC_CNT - 1)
		{
			printf("undo of pending add should not flush\n");
			return 1;
		}
		if (article_favor_set(1500, &cb, 1) != ARTICLE_FAVOR_SET_CHANGED ||
			test_save_cb_calls != 1 || cb.aid_inc_cnt != MAX_FAVOR_AID_INC_CNT)
		{
			printf("re-add of pending entry should not flush\n");
			return 1;
		}
		if (article_favor_set(1, &cb, 0) != ARTICLE_FAVOR_SET_CHANGED ||
			test_save_cb_calls != 2 || cb.aid_base_cnt != MAX_FAVOR_AID_BASE_CNT ||
			cb.aid_inc_cnt != 1 || cb.aid_inc[0] != 1)
		{
			printf("callback flush on base removal failed\n");
			return 1;
		}
	}

	printf("Test #7: callback failure and no-change flush\n");
	{
		ARTICLE_FAVOR fail;

		memset(&fail, 0, sizeof(fail));
		fail.uid = 42;
		fail.save_inc = test_save_cb;
		test_save_cb_calls = 0;
		test_save_cb_rc = -1;
		for (i = 1; i <= MAX_FAVOR_AID_INC_CNT; i++)
		{
			if (article_favor_set(i, &fail, 1) != ARTICLE_FAVOR_SET_CHANGED)
			{
				printf("failing callback setup add %d failed\n", i);
				return 1;
			}
		}
		if (article_favor_set(MAX_FAVOR_AID_INC_CNT + 1, &fail, 1) != -2 ||
			test_save_cb_calls != 1 || fail.aid_base_cnt != 0 ||
			fail.aid_inc_cnt != MAX_FAVOR_AID_INC_CNT)
		{
			printf("callback failure did not stop the flush\n");
			return 1;
		}
	}
	{
		ARTICLE_FAVOR nc;

		memset(&nc, 0, sizeof(nc));
		nc.uid = 42;
		nc.save_inc = test_save_cb;
		test_save_cb_calls = 0;
		test_save_cb_rc = 0;
		for (i = 1; i <= MAX_FAVOR_AID_INC_CNT; i++)
		{
			if (article_favor_set(i, &nc, 1) != ARTICLE_FAVOR_SET_CHANGED)
			{
				printf("no-change setup add %d failed\n", i);
				return 1;
			}
		}
		if (article_favor_set(9999, &nc, 0) != ARTICLE_FAVOR_SET_NO_CHANGE ||
			test_save_cb_calls != 0 || nc.aid_inc_cnt != MAX_FAVOR_AID_INC_CNT)
		{
			printf("unset of absent favorite triggered a flush\n");
			return 1;
		}
		if (article_favor_set(500, &nc, 0) != ARTICLE_FAVOR_SET_UNDONE ||
			test_save_cb_calls != 0 || nc.aid_inc_cnt != MAX_FAVOR_AID_INC_CNT - 1)
		{
			printf("undo of pending add on full inc triggered a flush\n");
			return 1;
		}
	}

	return 0;
}
