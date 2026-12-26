/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * test_backend_leafok_section
 *   - tester for leafok topic topology backend
 *
 * Copyright (C) 2004-2005, 2025-2026  Ling YE <leaflet@leafok.com>
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "backend_leafok_section.h"
#include "bbs.h"
#include "log.h"
#include "section_list.h"
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include <backend_leafok_section.c>

static int check_count = 0;
static int failed_count = 0;

static void check_int(long actual, long expected, const char *what)
{
	check_count++;
	if (actual != expected)
	{
		failed_count++;
		printf("FAILED: %s = %ld, expected %ld\n", what, actual, expected);
	}
}

int log_printf(enum log_level_t log_level, const char *app_file, int app_line, const char *format, ...)
{
	(void)log_level;
	(void)app_file;
	(void)app_line;
	(void)format;
	return 0;
}

static void ring_init(ARTICLE *articles, int count)
{
	int i;

	for (i = 0; i < count; i++)
	{
		memset(&articles[i], 0, sizeof(articles[i]));
		articles[i].visible = 1;
		articles[i].p_topic_next = &articles[(i + 1) % count];
		articles[i].p_topic_prior = &articles[(i + count - 1) % count];
	}
}

static void set_aid(ARTICLE *articles, int count)
{
	int i;

	for (i = 0; i < count; i++)
	{
		articles[i].aid = (i + 1) * 10;
	}
}

static void test_ring_forward(void)
{
	ARTICLE articles[5];
	int32_t aid;

	ring_init(articles, 5);
	set_aid(articles, 5);
	articles[2].visible = 0;

	aid = 99;
	check_int(backend_leafok_locate_article_aid(NULL, &articles[0], 1, 1, &aid), 0, "forward step1 rc");
	check_int(aid, 20, "forward step1 skips current");

	check_int(backend_leafok_locate_article_aid(NULL, &articles[0], 1, 2, &aid), 0, "forward step2 rc");
	check_int(aid, 40, "forward step2 skips invisible");

	check_int(backend_leafok_locate_article_aid(NULL, &articles[0], 1, 3, &aid), 0, "forward step3 rc");
	check_int(aid, 50, "forward step3");

	check_int(backend_leafok_locate_article_aid(NULL, &articles[0], 1, 4, &aid), 0, "forward step4 rc");
	check_int(aid, 50, "forward stops at ring wrap boundary");

	check_int(backend_leafok_locate_article_aid(NULL, &articles[0], 1, 100, &aid), 0, "forward large step rc");
	check_int(aid, 50, "forward large step saturated");

	check_int(backend_leafok_locate_article_aid(NULL, &articles[4], 1, 1, &aid), 0, "forward wrap rc");
	check_int(aid, 0, "forward does not wrap to earlier aid");

	check_int(backend_leafok_locate_article_aid(NULL, &articles[0], 1, 0, &aid), 0, "forward step0 rc");
	check_int(aid, 0, "forward step0 yields 0");
}

static void test_ring_backward(void)
{
	ARTICLE articles[5];
	int32_t aid;

	ring_init(articles, 5);
	set_aid(articles, 5);
	articles[2].visible = 0;

	check_int(backend_leafok_locate_article_aid(NULL, &articles[4], -1, 1, &aid), 0, "backward step1 rc");
	check_int(aid, 40, "backward step1");

	check_int(backend_leafok_locate_article_aid(NULL, &articles[4], -1, 2, &aid), 0, "backward step2 rc");
	check_int(aid, 20, "backward step2 skips invisible");

	check_int(backend_leafok_locate_article_aid(NULL, &articles[4], -1, 3, &aid), 0, "backward step3 rc");
	check_int(aid, 10, "backward step3");

	check_int(backend_leafok_locate_article_aid(NULL, &articles[4], -1, 4, &aid), 0, "backward step4 rc");
	check_int(aid, 10, "backward stops at ring wrap boundary");

	check_int(backend_leafok_locate_article_aid(NULL, &articles[0], -1, 1, &aid), 0, "backward wrap rc");
	check_int(aid, 0, "backward does not wrap to later aid");

	check_int(backend_leafok_locate_article_aid(NULL, &articles[4], -1, 0, &aid), 0, "backward step0 rc");
	check_int(aid, 0, "backward step0 yields 0");
}

static void test_boundaries(void)
{
	ARTICLE articles[4];
	int32_t aid;

	ring_init(articles, 4);
	articles[0].aid = 10;
	articles[1].aid = 5;
	articles[2].aid = 20;
	articles[3].aid = 30;
	check_int(backend_leafok_locate_article_aid(NULL, &articles[0], 1, 1, &aid), 0, "forward non-monotonic rc");
	check_int(aid, 0, "forward stops at lower aid even if visible");

	ring_init(articles, 4);
	articles[0].aid = 10;
	articles[1].aid = 10;
	articles[2].aid = 20;
	articles[3].aid = 30;
	check_int(backend_leafok_locate_article_aid(NULL, &articles[0], 1, 1, &aid), 0, "forward equal aid rc");
	check_int(aid, 0, "forward stops at equal aid");

	ring_init(articles, 4);
	articles[0].aid = 50;
	articles[3].aid = 40;
	articles[2].aid = 60;
	articles[1].aid = 20;
	check_int(backend_leafok_locate_article_aid(NULL, &articles[0], -1, 1, &aid), 0, "backward non-monotonic rc");
	check_int(aid, 40, "backward stops before higher prior");

	ring_init(articles, 4);
	set_aid(articles, 4);
	articles[1].visible = 0;
	articles[2].visible = 0;
	articles[3].visible = 0;
	check_int(backend_leafok_locate_article_aid(NULL, &articles[0], 1, 1, &aid), 0, "forward all invisible rc");
	check_int(aid, 0, "forward invisible chain yields 0");

	check_int(backend_leafok_locate_article_aid(NULL, &articles[0], 0, 1, &aid), 0, "direction 0 rc");
	check_int(aid, 0, "direction 0 yields 0");
	aid = 55;
	check_int(backend_leafok_locate_article_aid(NULL, &articles[0], 7, 1, &aid), 0, "unknown direction rc");
	check_int(aid, 0, "unknown direction yields 0");

	aid = 77;
	check_int(backend_leafok_locate_article_aid(NULL, NULL, 1, 1, &aid), -1, "NULL article rejected");
	check_int(aid, 77, "NULL article leaves output unchanged");
	check_int(backend_leafok_locate_article_aid(NULL, &articles[0], 1, 1, NULL), -1, "NULL output rejected");
}

int main(void)
{
	printf("Testing #1: leafok locate forward ...\n");
	test_ring_forward();

	printf("Testing #2: leafok locate backward ...\n");
	test_ring_backward();

	printf("Testing #3: leafok locate boundaries ...\n");
	test_boundaries();

	printf("backend_leafok_section: %d of %d checks passed\n", check_count - failed_count, check_count);
	return failed_count == 0 ? 0 : 1;
}
