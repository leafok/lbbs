/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * test_article_op
 *   - tester for the process-local view of the article excerption flag
 *
 * Copyright (C) 2004-2005, 2025-2026  Ling YE <leaflet@leafok.com>
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "article_op.h"
#include "bbs.h"
#include "database.h"
#include "io.h"
#include "log.h"
#include "lru_cache.h"
#include "screen.h"
#include "section_list.h"
#include "user_priv.h"
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

// Both the window and the write that fills it are static in article_op.c, so the module is taken in as
// source instead of linked. Driving the rules through article_excerption_set() would need a database to
// produce an operation MID, so the tests hand the MID to the static writer and script the loader's
// watermark; the database, terminal and shared-memory calls the rest of the module references are
// answered here and never run.
#include <article_op.c>

static int check_count = 0;
static int failed_count = 0;

// the replay cursor article_excerption_of() compares an entry against
static int g_watermark = 0;

static void check_int(long long actual, long long expected, const char *what)
{
	check_count++;

	if (actual != expected)
	{
		failed_count++;
		printf("FAILED: %s = %lld, expected %lld\n", what, actual, expected);
	}
}

// the window is process-global and outlives a single test, so its size is read, never assumed
static long long window_count(void)
{
	return (p_article_excerption_cache == NULL) ? 0 : (long long) lru_cache_count(p_article_excerption_cache);
}

static void check_true(int ok, const char *what)
{
	check_count++;

	if (!ok)
	{
		failed_count++;
		printf("FAILED: %s\n", what);
	}
}

int section_list_last_article_op_log_mid(void)
{
	return g_watermark;
}

// referenced by the functions of article_op.c that these tests do not call
MYSQL *db_open(void)
{
	return NULL;
}

static int clearscr_count = 0;
static int moveto_row = -1;
static int moveto_col = -1;
static int press_count = 0;
static char printed[512];

void clearscr(void)
{
	clearscr_count++;
}

void moveto(int row, int col)
{
	moveto_row = row;
	moveto_col = col;
}

int prints(const char *format, ...)
{
	va_list ap;
	size_t used = strlen(printed);
	int n;

	va_start(ap, format);
	n = vsnprintf(printed + used, sizeof(printed) - used, format, ap);
	va_end(ap);

	return n;
}

int press_any_key(void)
{
	press_count++;

	return 0;
}

// an entry whose operation the loader has not replayed wins over the shared-memory copy, in both
// directions, and the flag must stay separate from the MID it carries
static void test_cached_wins(void)
{
	ARTICLE article;
	long long before;

	printf("Testing #1 ...\n");

	check_int(article_excerption_of(NULL), 0, "NULL article falls back to no excerption");

	memset(&article, 0, sizeof(article));
	article.aid = 5001;
	article.excerption = 0;

	before = window_count();
	check_int(article_excerption_of(&article), 0, "an untouched view returns the shared-memory flag");
	check_int(window_count(), before, "reading creates no entry");

	g_watermark = 100;
	check_int(article_excerption_cache_set(article.aid, 101, 1), 0, "a mid above the watermark is accepted");
	check_int(window_count(), before + 1, "the toggle occupies one entry");
	check_int(article_excerption_of(&article), 1, "the set flag wins over the stale shared-memory copy");

	article.aid = 5002;
	article.excerption = 1;
	check_int(article_excerption_cache_set(article.aid, 101, 0), 0, "an unset is accepted");
	check_int(article_excerption_of(&article), 0, "the unset flag wins over the stale shared-memory copy");

	// the smallest possible MID, which is also what an entry gets when the op log is empty
	article.aid = 5003;
	article.excerption = 0;
	check_int(article_excerption_cache_set(article.aid, 1, 1), 0, "a mid of 1 is accepted");
	g_watermark = 0;
	check_int(article_excerption_of(&article), 1, "a mid of 1 still outranks the shared-memory copy");

	// a MID beyond 8 bits must not bleed into the flag
	article.aid = 5004;
	article.excerption = 0;
	g_watermark = 1 << 20;
	check_int(article_excerption_cache_set(article.aid, (1 << 20) + 1, 1), 0, "a large mid is accepted");
	check_int(article_excerption_of(&article), 1, "a large mid keeps the flag it carries");

	lru_cache_del(p_article_excerption_cache, 5001);
	lru_cache_del(p_article_excerption_cache, 5002);
	lru_cache_del(p_article_excerption_cache, 5003);
	lru_cache_del(p_article_excerption_cache, 5004);


	printf("Completed testing #1\n");
}

// once the watermark reaches the entry's MID the shared-memory copy is authoritative again, and the
// read itself leaves the window alone
static void test_cached_expires(void)
{
	ARTICLE article;
	long long before;

	printf("Testing #2 ...\n");

	memset(&article, 0, sizeof(article));
	article.aid = 5101;
	article.excerption = 0;

	g_watermark = 100;
	before = window_count();
	check_int(article_excerption_cache_set(article.aid, 101, 1), 0, "entry cached");
	check_int(article_excerption_of(&article), 1, "cached while the watermark is behind");

	g_watermark = 101;
	check_int(article_excerption_of(&article), 0, "the replayed entry falls back to the shared-memory copy");
	check_int(window_count(), before + 1, "an expired read leaves the window alone");

	g_watermark = 200;
	check_int(article_excerption_of(&article), 0, "a further advance keeps the shared-memory copy");

	// the same rule for an unset hiding a shared-memory copy that says 1
	article.aid = 5102;
	article.excerption = 1;
	check_int(article_excerption_cache_set(article.aid, 101, 0), 0, "unset entry cached");
	g_watermark = 100;
	check_int(article_excerption_of(&article), 0, "the unset is honoured before the replay");
	g_watermark = 101;
	check_int(article_excerption_of(&article), 1, "and gives it up on the replay");

	// expiry is the MID itself, not the replay after it
	article.aid = 5103;
	article.excerption = 0;
	g_watermark = (1 << 20) - 1;
	check_int(article_excerption_cache_set(article.aid, 1 << 20, 1), 0, "large-mid entry cached");
	check_int(article_excerption_of(&article), 1, "ahead of the watermark");
	g_watermark = 1 << 20;
	check_int(article_excerption_of(&article), 0, "and expired exactly at its own MID");

	lru_cache_del(p_article_excerption_cache, 5101);
	lru_cache_del(p_article_excerption_cache, 5102);
	lru_cache_del(p_article_excerption_cache, 5103);


	printf("Completed testing #2\n");
}

// a MID that is not above the watermark hides nothing, so it must not occupy an entry: this is what
// article_excerption_set() hands over for an unattached pool (section_list_last_article_op_log_mid()
// is -1 there) and it is what an expired view would collapse to if it were rewritten
static void test_mid_not_cached(void)
{
	ARTICLE article;
	long long before;

	printf("Testing #3 ...\n");

	memset(&article, 0, sizeof(article));
	article.aid = 5201;
	article.excerption = 1;

	g_watermark = 100;
	before = window_count();
	check_int(article_excerption_cache_set(article.aid, 0, 0), 0, "mid 0 is not an error");
	check_int(window_count(), before, "mid 0 occupies no entry");
	check_int(article_excerption_of(&article), 1, "the view stays on the shared-memory copy");

	check_int(article_excerption_cache_set(article.aid, -1, 0), 0, "a negative mid is not an error");
	check_int(window_count(), before, "a negative mid occupies no entry");
	check_int(article_excerption_of(&article), 1, "and the view stays on the shared-memory copy");

	// the pool-not-attached case as article_excerption_set() computes it: watermark -1 -> mid 0
	g_watermark = -1;
	check_int(article_excerption_cache_set(article.aid, g_watermark + 1, 0), 0, "the unattached pool is not an error");
	check_int(window_count(), before, "and caches nothing");
	check_int(article_excerption_of(&article), 1, "with the shared-memory copy still the view");


	printf("Completed testing #3\n");
}

// an expired entry costs a slot but nothing else, and the capacity reclaims the writes in the order
// they were made, which is the order of their MIDs: no live entry can leave before an expired one
static void test_expired_entries_cost_only_slots(void)
{
	ARTICLE article;
	int capacity = EXCERPTION_CACHE_CAPACITY;
	int i;

	printf("Testing #4 ...\n");

	memset(&article, 0, sizeof(article));
	article.excerption = 1;

	g_watermark = 0;
	for (i = 0; i < capacity; i++)
	{
		if (article_excerption_cache_set(6000 + i, i + 1, 0) < 0)
		{
			check_true(0, "filling the window failed");
			break;
		}
	}
	check_int(window_count(), capacity, "the window holds every toggle");

	// the loader has replayed the first half
	g_watermark = capacity / 2;
	article.aid = 6000;
	check_int(article_excerption_of(&article), 1, "a replayed entry stops overriding");
	article.aid = 6000 + capacity - 1;
	check_int(article_excerption_of(&article), 0, "an entry the loader has not reached still overrides");

	// the next toggle must evict the oldest write, which is expired, and keep every live entry
	article.aid = 7000;
	check_int(article_excerption_cache_set(7000, capacity + 1, 0), 0, "a toggle beyond the capacity succeeds");
	check_int(window_count(), capacity, "the window stays bounded");
	check_int(article_excerption_of(&article), 0, "the new entry is the view for its article");
	article.aid = 6000 + capacity / 2;
	check_int(article_excerption_of(&article), 0, "the oldest live entry survived the eviction");
	article.aid = 6000 + capacity - 1;
	check_int(article_excerption_of(&article), 0, "and so did the newest one");

	lru_cache_destroy(p_article_excerption_cache);
	p_article_excerption_cache = NULL;
	check_true(p_article_excerption_cache == NULL, "the released window recreates on the next toggle");
	g_watermark = 100;
	article.aid = 8001;
	article.excerption = 1;
	check_int(article_excerption_cache_set(article.aid, 101, 0), 0, "a toggle after the release succeeds");
	check_int(article_excerption_of(&article), 0, "and its entry overrides again");
	check_int(window_count(), 1, "with a window of one");

	lru_cache_del(p_article_excerption_cache, 8001);


	printf("Completed testing #4\n");
}

// The Web link screen prints the configured server and the article id twice; it is pure output
static void test_display_article_meta(void)
{
	printf("Testing #5 ...\n");

	strncpy(BBS_server, "meta.example", sizeof(BBS_server) - 1);
	BBS_server[sizeof(BBS_server) - 1] = '\0';
	clearscr_count = 0;
	moveto_row = -1;
	moveto_col = -1;
	press_count = 0;
	printed[0] = '\0';

	check_int(display_article_meta(4242), 0, "display_article_meta returns 0");
	check_int(clearscr_count, 1, "screen cleared once");
	check_int(moveto_row, 4, "URL is printed on row 4");
	check_int(moveto_col, 1, "URL starts at column 1");
	check_int(press_count, 1, "waits for a key once");
	check_true(strstr(printed, "Web") != NULL && strstr(printed, "https://meta.example/bbs/view_article.php?id=4242#4242") != NULL,
			   "prints the web view URL for the article");

	printf("Completed testing #5\n");
}

int main(int argc, char *argv[])
{
	(void)argc;
	(void)argv;

	if (log_begin("~test_article_op.log", "~test_article_op_error.log") < 0)
	{
		printf("log_begin() failed\n");

		return -1;
	}

	log_common_redir(STDOUT_FILENO);
	log_error_redir(STDERR_FILENO);

	test_cached_wins();
	test_cached_expires();
	test_mid_not_cached();
	test_expired_entries_cost_only_slots();
	test_display_article_meta();

	printf("article_op: %d of %d checks passed\n", check_count - failed_count, check_count);

	if (p_article_excerption_cache != NULL)
	{
		lru_cache_destroy(p_article_excerption_cache);
		p_article_excerption_cache = NULL;
	}

	log_end();

	unlink("~test_article_op.log");
	unlink("~test_article_op_error.log");

	return (failed_count == 0 ? 0 : 1);
}
