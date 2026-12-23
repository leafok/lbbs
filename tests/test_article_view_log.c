/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * test_article_view_log
 *   - tester for data persistence and query of article view log
 *
 * Copyright (C) 2004-2005, 2025-2026  Ling YE <leaflet@leafok.com>
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "article_view_log.h"
#include <stdio.h>

int main(int argc, char *argv[])
{
	ARTICLE_VIEW_LOG view_log;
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

	return 0;
}
