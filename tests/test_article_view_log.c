/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * test_article_view_log
 *   - tester for data persistence and query of article view log
 *
 * Copyright (C) 2004-2005, 2025-2027  Ling YE <leaflet@leafok.com>
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "article_view_log.h"
#include <stdio.h>
#include <string.h>

static int save_cb_calls = 0;
static int save_cb_fail = 0;
static int save_cb_inc_cnt = -1;
static const ARTICLE_VIEW_LOG *save_cb_last = NULL;

static int save_cb(const ARTICLE_VIEW_LOG *p_view_log)
{
	save_cb_calls++;
	save_cb_last = p_view_log;
	save_cb_inc_cnt = p_view_log->aid_inc_cnt;
	return save_cb_fail ? -1 : 0;
}

int main(int argc, char *argv[])
{
	ARTICLE_VIEW_LOG view_log;
	ARTICLE_VIEW_LOG view_log_cb;
	int32_t aid;
	int i;

	article_view_log_load_db(NULL, 0, &view_log, 0);

	for (i = MAX_VIEWED_AID_INC_CNT * 3; i > 0; i--)
	{
		if (i % MAX_VIEWED_AID_INC_CNT == 0 || i % MAX_VIEWED_AID_INC_CNT == MAX_VIEWED_AID_INC_CNT / 2)
		{
			printf("Base cnt = %d, Inc cnt = %d\n", view_log.aid_base_cnt, view_log.aid_inc_cnt);
		}

		aid = i * 5 + 7;
		if (article_view_log_is_viewed(aid, &view_log) != 0)
		{
			printf("article_view_log_is_viewed(%d) != 0\n", aid);
			break;
		}
		if (article_view_log_set_viewed(aid, &view_log) != 1)
		{
			printf("article_view_log_set_viewed(%d) != 1\n", aid);
			break;
		}
	}

	printf("Base cnt = %d, Inc cnt = %d\n", view_log.aid_base_cnt, view_log.aid_inc_cnt);

	article_view_log_unload(&view_log);

	memset(&view_log_cb, 0, sizeof(view_log_cb));
	view_log_cb.save_inc = save_cb;
	if (article_view_log_load_db(NULL, 0, &view_log_cb, 0) != 0 || view_log_cb.save_inc != NULL)
	{
		printf("article_view_log_load_db did not clear save callback\n");
		return 1;
	}

	view_log_cb.uid = 7;
	view_log_cb.save_inc = save_cb;
	save_cb_calls = 0;
	save_cb_inc_cnt = -1;
	save_cb_last = NULL;
	for (i = 1; i <= MAX_VIEWED_AID_INC_CNT; i++)
	{
		if (article_view_log_set_viewed(i * 3, &view_log_cb) != 1)
		{
			printf("callback setup set_viewed(%d) != 1\n", i * 3);
			return 1;
		}
	}
	if (save_cb_calls != 0 || view_log_cb.aid_inc_cnt != MAX_VIEWED_AID_INC_CNT)
	{
		printf("unexpected pre-overflow state: calls=%d inc=%d\n", save_cb_calls, view_log_cb.aid_inc_cnt);
		return 1;
	}
	if (article_view_log_set_viewed(MAX_VIEWED_AID_INC_CNT * 3 + 1, &view_log_cb) != 1)
	{
		printf("overflow set_viewed with callback failed\n");
		return 1;
	}
	if (save_cb_calls != 1 || save_cb_last != &view_log_cb || save_cb_inc_cnt != MAX_VIEWED_AID_INC_CNT)
	{
		printf("overflow callback not invoked correctly: calls=%d inc=%d\n", save_cb_calls, save_cb_inc_cnt);
		return 1;
	}
	if (view_log_cb.aid_base_cnt != MAX_VIEWED_AID_INC_CNT || view_log_cb.aid_inc_cnt != 1 ||
		view_log_cb.aid_inc[0] != MAX_VIEWED_AID_INC_CNT * 3 + 1)
	{
		printf("unexpected post-overflow state: base=%d inc=%d\n", view_log_cb.aid_base_cnt, view_log_cb.aid_inc_cnt);
		return 1;
	}
	article_view_log_unload(&view_log_cb);

	memset(&view_log_cb, 0, sizeof(view_log_cb));
	view_log_cb.uid = 7;
	view_log_cb.save_inc = save_cb;
	save_cb_calls = 0;
	save_cb_fail = 1;
	for (i = 1; i <= MAX_VIEWED_AID_INC_CNT; i++)
	{
		if (article_view_log_set_viewed(i * 3, &view_log_cb) != 1)
		{
			printf("failure setup set_viewed(%d) != 1\n", i * 3);
			return 1;
		}
	}
	if (article_view_log_set_viewed(MAX_VIEWED_AID_INC_CNT * 3 + 1, &view_log_cb) != -2)
	{
		printf("failed overflow callback did not return -2\n");
		return 1;
	}
	if (save_cb_calls != 1 || view_log_cb.aid_base_cnt != 0 ||
		view_log_cb.aid_inc_cnt != MAX_VIEWED_AID_INC_CNT)
	{
		printf("failed callback changed view log state: calls=%d base=%d inc=%d\n",
			   save_cb_calls, view_log_cb.aid_base_cnt, view_log_cb.aid_inc_cnt);
		return 1;
	}

	return 0;
}
