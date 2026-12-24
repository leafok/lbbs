/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * test_bbs
 *   - tester for BBS related common functions
 *
 * Copyright (C) 2004-2005, 2025-2026  Ling YE <leaflet@leafok.com>
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "bbs.h"
#include "user_priv.h"
#include <stdio.h>
#include <string.h>
#include <time.h>

static int failed_count = 0;

#define CHECK(cond, what)                                     \
	do                                                        \
	{                                                         \
		if (!(cond))                                          \
		{                                                     \
			failed_count++;                                   \
			printf("FAIL: %s (line %d)\n", (what), __LINE__); \
		}                                                     \
	} while (0)

static time_t utc_date(int year, int mon, int day)
{
	struct tm tm_val;

	memset(&tm_val, 0, sizeof(tm_val));
	tm_val.tm_year = year - 1900;
	tm_val.tm_mon = mon - 1;
	tm_val.tm_mday = day;
	tm_val.tm_hour = 12;
	return timegm(&tm_val);
}

static void test_astro_name(void)
{
	CHECK(strcmp(get_astro_name(utc_date(2000, 1, 20)), "摩羯") == 0, "Jan 20 is Capricorn");
	CHECK(strcmp(get_astro_name(utc_date(2000, 1, 21)), "水瓶") == 0, "Jan 21 is Aquarius");
	CHECK(strcmp(get_astro_name(utc_date(2000, 2, 19)), "水瓶") == 0, "Feb 19 is Aquarius");
	CHECK(strcmp(get_astro_name(utc_date(2000, 2, 20)), "双鱼") == 0, "Feb 20 is Pisces");
	CHECK(strcmp(get_astro_name(utc_date(2000, 3, 20)), "双鱼") == 0, "Mar 20 is Pisces");
	CHECK(strcmp(get_astro_name(utc_date(2000, 3, 21)), "白羊") == 0, "Mar 21 is Aries");
	CHECK(strcmp(get_astro_name(utc_date(2000, 8, 23)), "狮子") == 0, "Aug 23 is Leo");
	CHECK(strcmp(get_astro_name(utc_date(2000, 8, 24)), "处女") == 0, "Aug 24 is Virgo");
	CHECK(strcmp(get_astro_name(utc_date(2000, 12, 21)), "射手") == 0, "Dec 21 is Sagittarius");
	CHECK(strcmp(get_astro_name(utc_date(2000, 12, 22)), "摩羯") == 0, "Dec 22 wraps to Capricorn");
	CHECK(strcmp(get_astro_name(utc_date(2000, 12, 31)), "摩羯") == 0, "Dec 31 is Capricorn");
}

static void test_setuserfile(void)
{
	char buf[32];
	char small[8];
	char *ret;

	BBS_priv.uid = 42;
	ret = setuserfile(buf, sizeof(buf), "var/user/file");
	CHECK(ret == buf && strcmp(buf, "var/user/file/42") == 0, "path carries the uid");

	BBS_priv.uid = 0;
	ret = setuserfile(buf, sizeof(buf), "x");
	CHECK(ret == buf && strcmp(buf, "x/0") == 0, "uid 0 is formatted");

	BBS_priv.uid = 123456;
	ret = setuserfile(small, sizeof(small), "abcdefghij");
	CHECK(ret == small && strnlen(small, sizeof(small)) == sizeof(small) - 1,
		  "long path is truncated and NUL terminated");
}

int main(int argc, char *argv[])
{
	int i;
	int user_level;

	const int user_points[] = {
		-50, -1, 0, 1, 49, 50, 51, 499, 500, 501, 99999, 100000, 100001};

	const int user_cnt = sizeof(user_points) / sizeof(int);

	for (i = 0; i < user_cnt; i++)
	{
		user_level = get_user_level(user_points[i]);
		printf("%10d\t%d\t%s\n", user_points[i], user_level, get_user_level_name(user_level));
	}

	test_astro_name();
	test_setuserfile();

	return failed_count == 0 ? 0 : 1;
}
