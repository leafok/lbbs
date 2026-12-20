/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * test_section_list_loader
 *   - tester for section_list_loader query functions
 *
 * Copyright (C) 2004-2005, 2025-2026  Ling YE <leaflet@leafok.com>
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "article_view_log.h"
#include "bbs.h"
#include "bbs_cmd.h"
#include "log.h"
#include "menu.h"
#include "section_list.h"
#include "section_list_loader.h"
#include "trie_dict.h"
#include "user_list.h"
#include "user_priv.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

// Which block is handed out next, and which blocks the pool counts as published, are file-scope state in
// section_list.c. The state a killed append leaves behind -- a block in the published range that holds no
// article -- cannot be produced through the public calls any more, so the module is taken in as source
// rather than linked. Everything it reaches past these helpers is already in this target.
#include <section_list.c>

static const char ARTICLE_BLOCK_SHM_FILE[] = "~test_sll_article_block.dat";
static const char SECTION_LIST_SHM_FILE[] = "~test_sll_section_list.dat";
static const char TRIE_DICT_SHM_FILE[] = "~test_sll_trie_dict.dat";
static const char USER_LIST_SHM_FILE[] = "~test_sll_user_list.dat";

static int check_count = 0;
static int failed_count = 0;

// Stub: always return "not viewed" so scan_unread_article_in_section works predictably
int article_view_log_is_viewed(int32_t aid, const ARTICLE_VIEW_LOG *p_view_log)
{
	(void)aid;
	(void)p_view_log;
	return 0;
}

ARTICLE_VIEW_LOG BBS_article_view_log;

// Stubs for menu/screen dependencies (not exercised by the query functions under test)
const char CTRL_SEQ_CLR_LINE[] = "\033[K";
MENU_SET bbs_menu;
MENU_SET top10_menu;

void moveto(int row, int col)
{
	(void)row;
	(void)col;
}

void clrtoeol(void)
{
}

int outc(char c)
{
	(void)c;
	return 0;
}

int prints(const char *format, ...)
{
	(void)format;
	return 0;
}

void press_any_key(void)
{
}

int detach_menu_shm(MENU_SET *p_menu)
{
	(void)p_menu;
	return 0;
}

int load_menu(MENU_SET *p_menu, const char *menu_file)
{
	(void)p_menu;
	(void)menu_file;
	return 0;
}

int unload_menu(MENU_SET *p_menu)
{
	(void)p_menu;
	return 0;
}

bbs_cmd_handler get_cmd_handler(const char *cmd)
{
	(void)cmd;
	return NULL;
}

void clrline(void)
{
}

void show_top(const char *title, int page_id, int page_count)
{
	(void)title;
	(void)page_id;
	(void)page_count;
}

static void check_int(long actual, long expected, const char *what)
{
	check_count++;

	if (actual != expected)
	{
		failed_count++;
		printf("FAILED: %s = %ld, expected %ld\n", what, actual, expected);
	}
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

static void section_report(int n)
{
	printf("Completed testing #%d: %d of %d checks passed\n", n, check_count - failed_count, check_count);
}

static void setup_shm(void)
{
	FILE *fp;

	fp = fopen(ARTICLE_BLOCK_SHM_FILE, "w");
	if (fp)
		fclose(fp);

	fp = fopen(SECTION_LIST_SHM_FILE, "w");
	if (fp)
		fclose(fp);

	fp = fopen(TRIE_DICT_SHM_FILE, "w");
	if (fp)
		fclose(fp);

	fp = fopen(USER_LIST_SHM_FILE, "w");
	if (fp)
		fclose(fp);

	trie_dict_init(TRIE_DICT_SHM_FILE, TRIE_NODE_PER_POOL);
	article_block_init(ARTICLE_BLOCK_SHM_FILE, 10);
	section_list_init(SECTION_LIST_SHM_FILE);
	user_list_pool_init(USER_LIST_SHM_FILE);
}

static void cleanup_shm(void)
{
	user_list_pool_cleanup();
	section_list_cleanup();
	article_block_cleanup();
	trie_dict_cleanup();

	unlink(USER_LIST_SHM_FILE);
	unlink(TRIE_DICT_SHM_FILE);
	unlink(ARTICLE_BLOCK_SHM_FILE);
	unlink(SECTION_LIST_SHM_FILE);
}

static SECTION_LIST *create_test_section(int sid, const char *name)
{
	SECTION_LIST *p_section;

	section_list_rw_lock(NULL);
	p_section = section_list_create(sid, name, "Test Section", "testuser");
	section_list_rw_unlock(NULL);

	return p_section;
}

static int append_article(SECTION_LIST *p_section, int32_t aid, int32_t uid, const char *username, const char *title,
						  int visible, int ontop)
{
	ARTICLE article;
	int ret;

	memset(&article, 0, sizeof(article));
	article.aid = aid;
	article.tid = 0;
	article.sid = p_section->sid;
	article.cid = aid;
	article.uid = uid;
	strncpy(article.username, username, sizeof(article.username) - 1);
	strncpy(article.title, title, sizeof(article.title) - 1);
	article.visible = (int8_t)visible;
	article.excerption = 0;
	article.ontop = (int8_t)ontop;
	article.lock = 0;
	article.transship = 0;

	section_list_rw_lock(p_section);
	ret = section_list_append_article(p_section, &article);
	section_list_rw_unlock(p_section);

	return ret;
}

static int append_reply(SECTION_LIST *p_section, int32_t aid, int32_t tid, int32_t uid,
						const char *username, const char *title, int visible)
{
	ARTICLE article;
	int ret;

	memset(&article, 0, sizeof(article));
	article.aid = aid;
	article.tid = tid;
	article.sid = p_section->sid;
	article.cid = tid;
	article.uid = uid;
	strncpy(article.username, username, sizeof(article.username) - 1);
	strncpy(article.title, title, sizeof(article.title) - 1);
	article.visible = (int8_t)visible;
	article.excerption = 0;
	article.ontop = 0;
	article.lock = 0;
	article.transship = 0;

	section_list_rw_lock(p_section);
	ret = section_list_append_article(p_section, &article);
	section_list_rw_unlock(p_section);

	return ret;
}

static void test_query_section_articles_empty(void)
{
	printf("Testing #1 ...\n");

	SECTION_LIST *p_section = create_test_section(100, "Empty");
	const ARTICLE *p_articles[BBS_article_limit_per_page];
	int article_count = 0;
	int page_count = 0;
	int ontop_start_offset = 0;

	int ret = query_section_articles(p_section, 0, BBS_article_limit_per_page, p_articles, &article_count, &page_count, &ontop_start_offset);

	check_int(ret, 0, "query_section_articles() on empty section returns 0");
	check_int(article_count, 0, "empty section has 0 articles");
	check_int(page_count, 0, "empty section has 0 pages");
	check_int(ontop_start_offset, BBS_article_limit_per_page, "ontop_start_offset is set to limit");

	section_report(1);
}

static void test_query_section_articles_basic(void)
{
	printf("Testing #2 ...\n");

	SECTION_LIST *p_section = create_test_section(200, "Basic");

	// Append 5 visible articles with aids 1-5
	for (int i = 1; i <= 5; i++)
	{
		char title[64];
		snprintf(title, sizeof(title), "Article %d", i);
		append_article(p_section, i, 100 + i, "user", title, 1, 0);
	}

	const ARTICLE *p_articles[BBS_article_limit_per_page];
	int article_count = 0;
	int page_count = 0;
	int ontop_start_offset = 0;

	int ret = query_section_articles(p_section, 0, BBS_article_limit_per_page, p_articles, &article_count, &page_count, &ontop_start_offset);

	check_int(ret, 0, "query_section_articles() on basic section returns 0");
	check_int(article_count, 5, "5 visible articles returned");
	check_int(page_count, 1, "1 page total");
	check_int(ontop_start_offset, 5, "ontop_start_offset equals visible count");
	check_true(p_articles[0]->aid == 1, "first article is aid=1");
	check_true(p_articles[4]->aid == 5, "last article is aid=5");

	section_report(2);
}

static void test_query_section_articles_with_invisible(void)
{
	printf("Testing #3 ...\n");

	SECTION_LIST *p_section = create_test_section(300, "Invisible");

	append_article(p_section, 100, 101, "user1", "Visible 1", 1, 0);
	append_article(p_section, 101, 102, "user2", "Invisible", 0, 0);
	append_article(p_section, 102, 103, "user3", "Visible 2", 1, 0);

	const ARTICLE *p_articles[BBS_article_limit_per_page];
	int article_count = 0;
	int page_count = 0;
	int ontop_start_offset = 0;

	query_section_articles(p_section, 0, BBS_article_limit_per_page, p_articles, &article_count, &page_count, &ontop_start_offset);

	check_int(article_count, 2, "only 2 visible articles returned");
	check_true(p_articles[0]->aid == 100, "first visible is aid=100");
	check_true(p_articles[1]->aid == 102, "second visible is aid=102");

	section_report(3);
}

static void test_query_section_articles_with_ontop(void)
{
	printf("Testing #4 ...\n");

	SECTION_LIST *p_section = create_test_section(400, "Ontop");

	append_article(p_section, 200, 101, "user1", "Normal 1", 1, 0);
	append_article(p_section, 201, 102, "user2", "Ontop 1", 1, 1);
	append_article(p_section, 202, 103, "user3", "Normal 2", 1, 0);

	const ARTICLE *p_articles[BBS_article_limit_per_page];
	int article_count = 0;
	int page_count = 0;
	int ontop_start_offset = 0;

	query_section_articles(p_section, 0, BBS_article_limit_per_page, p_articles, &article_count, &page_count, &ontop_start_offset);

	check_int(article_count, 4, "all 4 articles returned (3 from normal list + 1 ontop appended)");
	check_int(ontop_start_offset, 3, "ontop_start_offset is 3 (after normal articles)");

	section_report(4);
}

static void test_last_article_in_section(void)
{
	printf("Testing #5 ...\n");

	SECTION_LIST *p_section = create_test_section(500, "Last");

	append_article(p_section, 300, 101, "user1", "First", 1, 0);
	append_article(p_section, 301, 102, "user2", "Second", 1, 0);
	append_article(p_section, 302, 103, "user3", "Last", 1, 0);

	const ARTICLE *p_article = NULL;
	int ret = last_article_in_section(p_section, &p_article);

	check_int(ret, 1, "last_article_in_section() finds the last article");
	check_true(p_article != NULL, "p_article is not NULL");
	check_true(p_article->aid == 302, "last article is aid=302");

	// Test with invisible last article
	append_article(p_section, 303, 104, "user4", "Invisible Last", 0, 0);
	ret = last_article_in_section(p_section, &p_article);
	check_int(ret, 1, "last_article_in_section() skips invisible articles");
	check_true(p_article->aid == 302, "last visible article is still aid=302");

	section_report(5);
}

static void test_scan_article_by_uid(void)
{
	printf("Testing #6 ...\n");

	SECTION_LIST *p_section = create_test_section(600, "UID");

	append_article(p_section, 400, 101, "user1", "Article 1", 1, 0);
	append_article(p_section, 401, 102, "user2", "Article 2", 1, 0);
	append_article(p_section, 402, 101, "user1", "Article 3", 1, 0);
	append_article(p_section, 403, 103, "user3", "Article 4", 1, 0);

	const ARTICLE *p_cur = article_block_find_by_aid(400);
	const ARTICLE *p_found = NULL;

	int ret = scan_article_in_section_by_uid(p_section, p_cur, 1, 101, &p_found);
	check_int(ret, 1, "scan by uid forward finds next article by same user");
	check_true(p_found != NULL, "p_found is not NULL");
	check_true(p_found->aid == 402, "found article is aid=402");

	ret = scan_article_in_section_by_uid(p_section, p_cur, 1, 999, &p_found);
	check_int(ret, 0, "scan by uid forward returns 0 when not found");
	check_true(p_found == NULL, "p_found is NULL when not found");

	section_report(6);
}

static void test_scan_article_by_username(void)
{
	printf("Testing #7 ...\n");

	SECTION_LIST *p_section = create_test_section(700, "Username");

	append_article(p_section, 500, 101, "alice", "Article 1", 1, 0);
	append_article(p_section, 501, 102, "bob", "Article 2", 1, 0);
	append_article(p_section, 502, 103, "ALICE", "Article 3", 1, 0);

	const ARTICLE *p_cur = article_block_find_by_aid(500);
	const ARTICLE *p_found = NULL;

	// Case-insensitive match
	int ret = scan_article_in_section_by_username(p_section, p_cur, 1, "alice", &p_found);
	check_int(ret, 1, "scan by username forward finds case-insensitive match");
	check_true(p_found != NULL, "p_found is not NULL");
	check_true(p_found->aid == 502, "found article is aid=502 (ALICE matches alice)");

	section_report(7);
}

static void test_scan_article_by_title(void)
{
	printf("Testing #8 ...\n");

	SECTION_LIST *p_section = create_test_section(800, "Title");

	append_article(p_section, 600, 101, "user1", "Introduction to C", 1, 0);
	append_article(p_section, 601, 102, "user2", "Advanced C++", 1, 0);
	append_article(p_section, 602, 103, "user3", "C Programming", 1, 0);

	const ARTICLE *p_cur = article_block_find_by_aid(600);
	const ARTICLE *p_found = NULL;

	// Substring match, case-insensitive
	int ret = scan_article_in_section_by_title(p_section, p_cur, 1, "c", &p_found);
	check_int(ret, 1, "scan by title forward finds substring match");
	check_true(p_found != NULL, "p_found is not NULL");
	check_true(p_found->aid == 601, "found article is aid=601 (C++ matches c)");

	ret = scan_article_in_section_by_title(p_section, p_cur, 1, "programming", &p_found);
	check_int(ret, 1, "scan by title forward finds 'programming'");
	check_true(p_found->aid == 602, "found article is aid=602");

	section_report(8);
}

static void test_scan_unread_article(void)
{
	printf("Testing #9 ...\n");

	SECTION_LIST *p_section = create_test_section(900, "Unread");

	BBS_priv.uid = 101;

	append_article(p_section, 700, 101, "user1", "My Article", 1, 0);
	append_article(p_section, 701, 102, "user2", "Other Article", 1, 0);

	const ARTICLE *p_cur = article_block_find_by_aid(700);
	const ARTICLE *p_unread = NULL;

	int ret = scan_unread_article_in_section(p_section, p_cur, &p_unread);
	check_int(ret, 1, "scan_unread finds next unread article");
	check_true(p_unread != NULL, "p_unread is not NULL");
	check_true(p_unread->aid == 701, "unread article is aid=701 (not by current user)");

	section_report(9);
}

static void test_null_pointer_checks(void)
{
	printf("Testing #10 ...\n");

	int ret;
	const ARTICLE *p_article = NULL;
	const ARTICLE *p_articles[BBS_article_limit_per_page];
	int article_count = 0;
	int page_count = 0;
	int ontop_start_offset = 0;

	ret = query_section_articles(NULL, 0, BBS_article_limit_per_page, p_articles,
								 &article_count, &page_count, &ontop_start_offset);
	check_int(ret, -1, "query_section_articles() with NULL section returns -1");

	SECTION_LIST *p_section = create_test_section(1000, "Null");
	append_article(p_section, 800, 101, "user1", "Test", 1, 0);

	ret = last_article_in_section(NULL, &p_article);
	check_int(ret, -1, "last_article_in_section() with NULL section returns -1");

	ret = last_article_in_section(p_section, NULL);
	check_int(ret, -1, "last_article_in_section() with NULL pp_article returns -1");

	ret = scan_article_in_section_by_uid(NULL, p_article, 1, 101, &p_article);
	check_int(ret, -1, "scan by uid with NULL section returns -1");

	ret = scan_article_in_section_by_username(NULL, p_article, 1, "user", &p_article);
	check_int(ret, -1, "scan by username with NULL section returns -1");

	ret = scan_article_in_section_by_title(NULL, p_article, 1, "title", &p_article);
	check_int(ret, -1, "scan by title with NULL section returns -1");

	ret = scan_unread_article_in_section(NULL, p_article, &p_article);
	check_int(ret, -1, "scan_unread with NULL section returns -1");

	section_report(10);
}

static void test_query_section_articles_dynamic_page_size(void)
{
	printf("Testing #11 ...\n");

	SECTION_LIST *p_section = create_test_section(1100, "Dynamic");

	for (int i = 0; i < 10; i++)
	{
		char title[64];
		snprintf(title, sizeof(title), "Article %d", i);
		append_article(p_section, 900 + i, 100 + i, "user", title, 1, 0);
	}
	append_article(p_section, 910, 110, "user", "Invisible", 0, 0);
	append_article(p_section, 920, 120, "user", "Ontop 1", 1, 1);
	append_article(p_section, 921, 121, "user", "Ontop 2", 1, 1);

	// 12 visible articles (incl. the two ontop ones) + 2 ontop copies = 14 items
	const ARTICLE *p_articles[BBS_article_limit_per_page];
	int article_count = 0;
	int page_count = 0;
	int ontop_start_offset = 0;

	int ret = query_section_articles(p_section, 0, 5, p_articles, &article_count, &page_count, &ontop_start_offset);
	check_int(ret, 0, "page_size=5: first page query returns 0");
	check_int(article_count, 5, "page_size=5: first page has 5 items");
	check_int(page_count, 3, "page_size=5: 14 items span 3 pages");
	check_int(ontop_start_offset, 5, "page_size=5: no ontop copy on first page");
	check_true(p_articles[0]->aid == 900, "page_size=5: page 0 starts with aid=900");
	check_true(p_articles[4]->aid == 904, "page_size=5: page 0 ends with aid=904");

	ret = query_section_articles(p_section, 1, 5, p_articles, &article_count, &page_count, &ontop_start_offset);
	check_int(ret, 0, "page_size=5: second page query returns 0");
	check_int(article_count, 5, "page_size=5: second page has 5 items");
	check_int(ontop_start_offset, 5, "page_size=5: no ontop copy on second page");
	check_true(p_articles[0]->aid == 905, "page_size=5: page 1 starts with aid=905");
	check_true(p_articles[4]->aid == 909, "page_size=5: page 1 ends with aid=909");

	ret = query_section_articles(p_section, 2, 5, p_articles, &article_count, &page_count, &ontop_start_offset);
	check_int(ret, 0, "page_size=5: third page query returns 0");
	check_int(article_count, 4, "page_size=5: third page has 4 items");
	check_int(ontop_start_offset, 2, "page_size=5: last page ontop copies start at offset 2");
	check_true(p_articles[0]->aid == 920, "page_size=5: page 2 starts with aid=920 (normal position)");
	check_true(p_articles[2]->aid == 920, "page_size=5: page 2 has aid=920 ontop copy at offset 2");
	check_true(p_articles[3]->aid == 921, "page_size=5: page 2 ends with aid=921 ontop copy");

	ret = query_section_articles(p_section, 3, 5, p_articles, &article_count, &page_count, &ontop_start_offset);
	check_int(ret, -3, "page_size=5: page_id beyond page_count returns -3");

	ret = query_section_articles(p_section, 0, 0, p_articles, &article_count, &page_count, &ontop_start_offset);
	check_int(ret, -1, "page_size=0 returns -1");

	ret = query_section_articles(p_section, 0, 20, p_articles, &article_count, &page_count, &ontop_start_offset);
	check_int(ret, 0, "page_size=20: single page query returns 0");
	check_int(article_count, 14, "page_size=20: single page holds all 14 items");
	check_int(page_count, 1, "page_size=20: 1 page total");
	check_int(ontop_start_offset, 12, "page_size=20: ontop copies start after 12 visible articles");

	section_report(11);
}

// A restarted loader re-selects every op-log row written since bbsd started and applies it on top of
// a pool that already reflects those rows, so the pass that matters is the second one. The dispatch
// itself needs a live database connection, so this reproduces the per-row pool writes of
// section_list_loader.c and asserts that replaying them changes nothing: not the counters, not the
// page table, not the ontop array.
static int apply_op_log_operation(SECTION_LIST *p_section, const char *type, int32_t aid)
{
	ARTICLE *p_article;
	int ret = 0;

	p_article = article_block_find_by_aid(aid);
	if (p_article == NULL)
	{
		log_error("article_block_find_by_aid(%d) error", aid);
		return -1;
	}

	section_list_rw_lock(p_section);

	if (strcmp(type, "D") == 0 || strcmp(type, "X") == 0)
	{
		ret = section_list_set_article_visible(p_section, aid, 0);
		if (section_list_calculate_page(p_section, aid) < 0)
		{
			log_error("section_list_calculate_page(%d) error", aid);
		}
	}
	else if (strcmp(type, "S") == 0)
	{
		ret = section_list_set_article_visible(p_section, aid, 1);
		if (section_list_calculate_page(p_section, aid) < 0)
		{
			log_error("section_list_calculate_page(%d) error", aid);
		}
	}
	else if (strcmp(type, "L") == 0 || strcmp(type, "U") == 0)
	{
		p_article->lock = (strcmp(type, "L") == 0 ? 1 : 0);
	}
	else if (strcmp(type, "E") == 0 || strcmp(type, "O") == 0)
	{
		p_article->excerption = (strcmp(type, "E") == 0 ? 1 : 0);
	}
	else if (strcmp(type, "Z") == 0)
	{
		p_article->transship = 1;
	}
	else if (strcmp(type, "F") == 0 || strcmp(type, "V") == 0)
	{
		p_article->ontop = (strcmp(type, "F") == 0 ? 1 : 0);
		ret = section_list_update_article_ontop(p_section, p_article);
	}

	section_list_rw_unlock(p_section);

	return ret;
}

struct section_state_t
{
	int32_t article_count;
	int32_t visible_article_count;
	int32_t topic_count;
	int32_t visible_topic_count;
	int32_t page_count;
	int32_t last_page_visible_article_count;
	int32_t ontop_article_count;
	int32_t page_first_aid[BBS_article_limit_per_section / BBS_article_limit_per_page];
	int32_t ontop_aid[BBS_ontop_article_limit_per_section];
};
typedef struct section_state_t SECTION_STATE;

static void snapshot_section_state(SECTION_LIST *p_section, SECTION_STATE *p_state)
{
	int i;

	memset(p_state, 0, sizeof(*p_state));

	p_state->article_count = p_section->article_count;
	p_state->visible_article_count = p_section->visible_article_count;
	p_state->topic_count = p_section->topic_count;
	p_state->visible_topic_count = p_section->visible_topic_count;
	p_state->page_count = p_section->page_count;
	p_state->last_page_visible_article_count = p_section->last_page_visible_article_count;
	p_state->ontop_article_count = p_section->ontop_article_count;

	for (i = 0; i < p_section->page_count && i < BBS_article_limit_per_section / BBS_article_limit_per_page; i++)
	{
		p_state->page_first_aid[i] = (p_section->p_page_first_article[i] != NULL
										  ? p_section->p_page_first_article[i]->aid : 0);
	}

	for (i = 0; i < p_section->ontop_article_count && i < BBS_ontop_article_limit_per_section; i++)
	{
		p_state->ontop_aid[i] = (p_section->p_ontop_articles[i] != NULL
									 ? p_section->p_ontop_articles[i]->aid : 0);
	}
}

static void test_op_log_replay_redo_safety(void)
{
	printf("Testing #12 ...\n");

	SECTION_STATE state_once;
	SECTION_STATE state_twice;
	ARTICLE *p_article;
	int ret_first;
	int ret_replay;
	int i;
	static const char *batch[][2] = {
		{"F", "1202"}, {"F", "1203"}, {"D", "1205"}, {"S", "1205"}, {"X", "1209"},
		{"L", "1206"}, {"U", "1206"}, {"E", "1207"}, {"O", "1207"}, {"Z", "1208"}, {"F", "1210"}};
	int batch_count = (int)(sizeof(batch) / sizeof(batch[0]));

	SECTION_LIST *p_section = create_test_section(1200, "Replay");

	for (i = 0; i < 12; i++)
	{
		char title[64];
		snprintf(title, sizeof(title), "Replay article %d", i);
		append_article(p_section, 1200 + i, 300 + i, "replayer", title, 1, 0);
	}

	// The first pass is what the running loader already did
	for (i = 0; i < batch_count; i++)
	{
		apply_op_log_operation(p_section, batch[i][0], atoi(batch[i][1]));
	}

	ret_first = apply_op_log_operation(p_section, "D", 1204);
	snapshot_section_state(p_section, &state_once);

	// The replay: the same rows, in the same order, on top of the state they already produced
	for (i = 0; i < batch_count; i++)
	{
		apply_op_log_operation(p_section, batch[i][0], atoi(batch[i][1]));
	}

	ret_replay = apply_op_log_operation(p_section, "D", 1204);
	snapshot_section_state(p_section, &state_twice);

	// set_article_visible answers "already set" with 0, which is what keeps the counters from moving twice
	check_int(ret_first, 1, "the first D(1204) reports one article affected");
	check_int(ret_replay, 0, "the replayed D(1204) reports the article already invisible");

	check_int(state_twice.visible_article_count, state_once.visible_article_count, "replay leaves visible_article_count alone");
	check_int(state_twice.visible_topic_count, state_once.visible_topic_count, "replay leaves visible_topic_count alone");
	check_int(state_twice.article_count, state_once.article_count, "replay leaves article_count alone");
	check_int(state_twice.topic_count, state_once.topic_count, "replay leaves topic_count alone");
	check_int(state_twice.page_count, state_once.page_count, "replay leaves page_count alone");
	check_int(state_twice.last_page_visible_article_count, state_once.last_page_visible_article_count, "replay leaves the last page fill alone");
	check_int(state_twice.ontop_article_count, state_once.ontop_article_count, "replay does not stack a second ontop entry");

	for (i = 0; i < state_once.page_count; i++)
	{
		check_int(state_twice.page_first_aid[i], state_once.page_first_aid[i], "replay leaves the page table alone");
	}

	for (i = 0; i < state_once.ontop_article_count; i++)
	{
		check_int(state_twice.ontop_aid[i], state_once.ontop_aid[i], "replay leaves the ontop array alone");
	}

	// Absolute expectations, so a symmetric breakage of both passes still fails here
	check_int(state_once.ontop_article_count, 3, "three articles are ontop after the batch");
	check_true(state_once.ontop_aid[0] == 1202, "the oldest ontop article is aid=1202");
	check_true(state_once.ontop_aid[2] == 1210, "the newest ontop article is aid=1210");
	check_int(state_once.visible_article_count, 10, "two of the twelve articles ended up invisible");

	p_article = article_block_find_by_aid(1204);
	check_true(p_article != NULL && p_article->visible == 0, "aid=1204 is invisible after the replay");

	p_article = article_block_find_by_aid(1205);
	check_true(p_article != NULL && p_article->visible == 1, "aid=1205 is visible again, the later S row still wins on replay");

	p_article = article_block_find_by_aid(1206);
	check_true(p_article != NULL && p_article->lock == 0, "aid=1206 ends unlocked, the later U row still wins on replay");

	p_article = article_block_find_by_aid(1207);
	check_true(p_article != NULL && p_article->excerption == 0, "aid=1207 ends un-judged, the later O row still wins on replay");

	p_article = article_block_find_by_aid(1208);
	check_true(p_article != NULL && p_article->transship == 1, "aid=1208 stays transship after the replay");

	p_article = article_block_find_by_aid(1209);
	check_true(p_article != NULL && p_article->visible == 0, "the admin deletion X(1209) survives the replay");

	section_report(12);
}

static void test_op_log_watermark_in_shm(void)
{
	int fds[2];
	pid_t pid;
	int child_seen = -1;
	int status = 0;
	ssize_t nwrite;
	ssize_t nread;
	int seen;

	printf("Testing #13 ...\n");

	check_int(section_list_last_article_op_log_mid(), 0,
			  "the watermark starts at 0 on a freshly initialized pool");

	section_list_set_last_article_op_log_mid(4242);
	check_int(section_list_last_article_op_log_mid(), 4242,
			  "the watermark round-trips through the accessors");

	pid = -1;

	if (pipe(fds) == -1)
	{
		printf("FAILED: pipe() error (%d)\n", errno);
		check_count++;
		failed_count++;
	}
	else
	{
		pid = fork();

		if (pid == 0)
		{
			close(fds[0]);
			seen = section_list_last_article_op_log_mid();
			nwrite = write(fds[1], &seen, sizeof(seen));
			close(fds[1]);
			if (nwrite != (ssize_t) sizeof(seen))
			{
				_exit(1);
			}

			section_list_set_last_article_op_log_mid(909099);
			_exit(0);
		}
		else if (pid < 0)
		{
			printf("FAILED: fork() error (%d)\n", errno);
			check_count++;
			failed_count++;
			close(fds[0]);
			close(fds[1]);
		}
		else
		{
			close(fds[1]);
			nread = read(fds[0], &child_seen, sizeof(child_seen));
			close(fds[0]);

			check_true(nread == (ssize_t) sizeof(child_seen), "the child reported its view of the watermark");
			check_int(child_seen, 4242, "a forked loader process sees the watermark written before the fork");
			check_true(waitpid(pid, &status, 0) == pid, "waitpid() for the loader child");
			check_true(WIFEXITED(status) && WEXITSTATUS(status) == 0, "the loader child exited normally");
			check_int(section_list_last_article_op_log_mid(), 909099,
					  "the parent sees the watermark written by the child, so it lives in the shared mapping");
		}
	}

	section_list_cleanup();
	check_int(section_list_last_article_op_log_mid(), -1, "the watermark is unavailable once the pool is detached");

	section_list_set_last_article_op_log_mid(1);
	check_int(section_list_last_article_op_log_mid(), -1, "the setter leaves a detached pool alone");

	if (section_list_init(SECTION_LIST_SHM_FILE) < 0)
	{
		printf("FAILED: section_list_init() error\n");
		check_count++;
		failed_count++;
	}

	check_int(section_list_last_article_op_log_mid(), 0,
			  "a relaunched bbsd starts the watermark at 0, ready for the boot seed from the database");

	section_report(13);
}

static void test_missing_article_discriminator(void)
{
	SECTION_LIST *p_section;
	ARTICLE *p_article;
	int32_t front;
	int32_t aids[] = { 1401, 1402, 1403, 1405, 1406 };
	int i;

	printf("Testing #14 ...\n");

	p_section = create_test_section(1400, "Missing");
	check_true(p_section != NULL, "test section created");

	for (i = 0; i < (int) (sizeof(aids) / sizeof(aids[0])); i++)
	{
		char title[32];

		snprintf(title, sizeof(title), "article %d", aids[i]);
		append_article(p_section, aids[i], 1400 + i, "loader", title, 1, 0);
	}

	front = article_block_last_aid();
	check_int(front, 1406, "the load front is the largest AID appended so far");

	p_article = article_block_find_by_aid(1404);
	check_true(p_article == NULL, "AID 1404 was passed over, so it is absent from the pool");

	// A pass that stalls on an absent article repeats the load front in its error line, so that number has to
	// be the largest AID in the pool and a hole below it has to stay absent from it.
	check_true(1404 < front, "the hole is below the front, which is what the error line distinguishes");

	p_article = article_block_find_by_aid(front);
	check_true(p_article != NULL, "the front AID itself is in the pool, the front is not read past the data");

	for (i = 0; i < (int) (sizeof(aids) / sizeof(aids[0])); i++)
	{
		p_article = article_block_find_by_aid(aids[i]);
		check_true(p_article != NULL, "every appended AID of the holed range resolves");
	}

	section_report(14);
}

// Both answers of the block-relative scans in section_list.c come from the tail block, so a tail block that
// holds no article made a stored article unfindable and moved the load front onto memory no append wrote.
// These checks pin the invariant the fix restores: an append that is rejected takes nothing from the pool,
// and an article once stored stays findable whatever a later rejected append asked for.
static void test_block_relative_scans(void)
{
	SECTION_LIST *p_section;
	int32_t first_aid = 2001;
	int32_t last_of_block;
	int32_t aid;
	int filled = 0;
	int ret;

	printf("Testing #15 ...\n");

	// The block-relative walk below is only meaningful from an empty pool, so the count starts at a
	// known multiple of the block size instead of whatever the earlier tests left in the tail block.
	if (article_block_reset() != 0)
	{
		printf("FAILED: article_block_reset() error\n");
		check_count++;
		failed_count++;
	}

	p_section = create_test_section(1500, "Guards");
	check_true(p_section != NULL, "test section created");

	for (aid = first_aid; aid < first_aid + BBS_article_count_per_block; aid++)
	{
		char title[32];

		snprintf(title, sizeof(title), "article %d", aid);

		if (append_article(p_section, aid, 1500, "loader", title, 1, 0) != 0)
		{
			break;
		}

		filled++;
	}

	check_int(filled, BBS_article_count_per_block, "the tail block is filled to exactly its capacity");

	last_of_block = first_aid + BBS_article_count_per_block - 1;
	check_true(article_block_find_by_aid(first_aid) != NULL, "the head article of a full block is findable");
	check_true(article_block_find_by_aid(last_of_block) != NULL, "the tail article of a full block is findable");
	check_int(article_block_last_aid(), last_of_block, "a full tail block reports its own last AID");

	// The ordering check used to run after the block was taken, which left the pool with an empty tail
	// block: the reads below walked past the articles and answered for an article that is in the pool.
	ret = append_article(p_section, first_aid, 1500, "loader", "out of order", 1, 0);
	check_int(ret, -3, "an out-of-order AID is rejected with -3");
	check_int(article_block_article_count(), BBS_article_count_per_block, "the rejected append took no article slot");
	check_int(article_block_last_aid(), last_of_block, "the load front stays on the article that exists");
	check_true(article_block_find_by_aid(first_aid) != NULL, "the rejected append leaves the head of the block findable");
	check_true(article_block_find_by_aid(first_aid + BBS_article_count_per_block / 2) != NULL, "and the middle of the block findable");
	check_true(article_block_find_by_aid(last_of_block) != NULL, "and the tail of the block findable");
	check_true(article_block_find_by_aid(first_aid - 1) == NULL, "an AID below the pool is still not found");
	check_true(article_block_find_by_aid(last_of_block + 1) == NULL, "an AID above the pool is still not found");

	ret = append_article(p_section, last_of_block + 1, 1500, "loader", "after the gap", 1, 0);
	check_int(ret, 0, "the next in-order AID is accepted");
	check_int(article_block_last_aid(), last_of_block + 1, "the load front advances with it");
	check_true(article_block_find_by_aid(last_of_block + 1) != NULL, "the new article is findable");
	check_true(article_block_find_by_aid(first_aid) != NULL, "the full block stays findable behind the new tail");

	article_block_cleanup();
	check_int(article_block_last_aid(), -1, "a detached pool reports -1 instead of reading through a NULL pool");
	check_true(article_block_find_by_aid(first_aid) == NULL, "a detached pool answers NULL instead of searching it");

	if (article_block_init(ARTICLE_BLOCK_SHM_FILE, 1) < 0)
	{
		printf("FAILED: article_block_init(1) error\n");
		check_count++;
		failed_count++;
	}

	// A boot with no article in the database reaches exactly this state, and the answer is used as the
	// first AID to load, so 0 is the value that keeps the load front at the beginning.
	check_int(article_block_last_aid(), 0, "a pool with no block answers 0, which is a value and not an error");
	check_true(article_block_find_by_aid(first_aid) == NULL, "a pool with no block finds nothing");

	p_section = create_test_section(1501, "One block");
	check_true(p_section != NULL, "second test section created");

	filled = 0;
	for (aid = first_aid; aid < first_aid + BBS_article_count_per_block; aid++)
	{
		if (append_article(p_section, aid, 1501, "loader", "article", 1, 0) != 0)
		{
			break;
		}

		filled++;
	}

	check_int(filled, BBS_article_count_per_block, "the one block of the pool is filled");

	// A pool that holds no spare block is the state that tells the two rejections apart: taking the block
	// first reported the failed block take (-2) for an AID that was simply out of order.
	ret = append_article(p_section, first_aid, 1501, "loader", "out of order", 1, 0);
	check_int(ret, -3, "an out-of-order AID is rejected as an ordering error even with no free block left");
	check_int(append_article(p_section, last_of_block + 1, 1501, "loader", "no room", 1, 0), -2,
	          "a valid AID does fail for lack of a block, which is the other answer");

	check_int(article_block_last_aid(), last_of_block, "the rejected append left the load front on the pool");
	check_true(article_block_find_by_aid(last_of_block) != NULL, "the rejected append left the filled block searchable");

	article_block_cleanup();

	if (article_block_init(ARTICLE_BLOCK_SHM_FILE, 10) < 0)
	{
		printf("FAILED: article_block_init(10) error\n");
		check_count++;
		failed_count++;
	}

	section_report(15);
}

// A loader killed between publishing a block and writing its first article leaves that block inside the
// published range holding nothing, and the pool outlives the process, so the relaunched loader and every
// session read through it until the next append lands. No append can leave that state behind any more,
// which is why it is built here by hand from the same three writes the append makes: the block-relative
// scans are the only thing between that state and an answer for an article that is in the pool.
static void test_published_empty_tail(void)
{
	SECTION_LIST *p_section;
	ARTICLE_BLOCK *p_block;
	ARTICLE *p_article;
	int32_t first_aid = 4001;
	int32_t last_of_block;
	int filled = 0;
	int32_t aid;
	int ret;

	printf("Testing #16 ...\n");

	if (article_block_reset() != 0)
	{
		printf("FAILED: article_block_reset() error\n");
		check_count++;
		failed_count++;
	}

	p_section = create_test_section(1600, "Empty tail");
	check_true(p_section != NULL, "test section created");

	for (aid = first_aid; aid < first_aid + BBS_article_count_per_block; aid++)
	{
		if (append_article(p_section, aid, 1600, "loader", "article", 1, 0) != 0)
		{
			break;
		}

		filled++;
	}

	last_of_block = first_aid + BBS_article_count_per_block - 1;
	check_int(filled, BBS_article_count_per_block, "one block holds exactly its capacity of articles");
	check_int(p_article_block_pool->block_count, 1, "and is the only published block");

	p_block = pop_free_article_block();
	check_true(p_block != NULL, "a spare block is taken for the tail");
	check_int(p_block->article_count, 0, "the block comes off the free list holding no article");

	p_article_block_pool->p_block[p_article_block_pool->block_count] = p_block;
	p_article_block_pool->block_count++;

	check_int(p_article_block_pool->block_count, 2, "the published range now ends on a block with no article");

	check_int(article_block_last_aid(), last_of_block, "the load front steps back to the block that holds articles");
	check_true(article_block_find_by_aid(first_aid) != NULL, "the head of the full block stays findable past an empty tail");
	check_true(article_block_find_by_aid(first_aid + BBS_article_count_per_block / 2) != NULL, "and its middle");
	check_true(article_block_find_by_aid(last_of_block) != NULL, "and its tail");
	check_true(article_block_find_by_aid(first_aid - 1) == NULL, "an AID below the pool is still not found");
	check_true(article_block_find_by_aid(last_of_block + 1) == NULL, "an AID above the pool is still not found");

	// The index scan bounds on both counters, so it is the one shape of this state that needs no guard.
	check_true(article_block_find_by_index(0) != NULL, "the first written index resolves");
	check_true(article_block_find_by_index(BBS_article_count_per_block - 1) != NULL, "the last written index resolves");
	check_true(article_block_find_by_index(BBS_article_count_per_block) == NULL, "the empty tail publishes no index");
	check_int(article_block_article_count(), BBS_article_count_per_block, "the article count ignores the empty tail");

	// The next append fills the block it finds rather than taking a fresh one, so the pool repairs itself
	// without a restart -- which is also why the guards above only have to hold until that append.
	ret = append_article(p_section, last_of_block + 1, 1600, "loader", "first in the tail", 1, 0);
	check_int(ret, 0, "the next in-order AID is accepted into the empty tail");
	check_int(p_article_block_pool->block_count, 2, "and no third block is taken for it");
	check_int(article_block_last_aid(), last_of_block + 1, "the load front moves onto the article that was written");
	check_int(article_block_article_count(), BBS_article_count_per_block + 1, "the count follows it");
	check_true(article_block_find_by_aid(last_of_block + 1) != NULL, "the new article is findable");
	check_true(article_block_find_by_aid(first_aid) != NULL, "the full block behind it stays findable");

	p_article = article_block_find_by_aid(last_of_block + 1);
	check_true(p_article == article_block_find_by_index(BBS_article_count_per_block),
	          "the AID-relative and index-relative readers land on the same article");

	section_report(16);
}

static void test_locate_article_in_section(void)
{
	SECTION_LIST *p_section;
	const ARTICLE *p_root;
	const ARTICLE *p_reply1;
	const ARTICLE *p_reply2;
	const ARTICLE *p_reply3;
	int32_t base;
	int page_id = -1;
	int offset = -1;
	int article_count = -1;
	int ret;

	printf("Testing #17 ...\n");

	p_section = create_test_section(1700, "Locate");
	base = article_block_last_aid() + 10;

	check_int(append_article(p_section, base, 101, "tester", "Root Topic", 1, 0), 0, "append locate root");
	check_int(append_reply(p_section, base + 1, base, 102, "other", "First Reply", 1), 0, "append reply 1");
	check_int(append_reply(p_section, base + 2, base, 102, "other", "Hidden Reply", 0), 0, "append hidden reply");
	check_int(append_reply(p_section, base + 3, base, 101, "tester", "Last Reply", 1), 0, "append reply 3");

	p_root = article_block_find_by_aid(base);
	p_reply1 = article_block_find_by_aid(base + 1);
	p_reply2 = article_block_find_by_aid(base + 2);
	p_reply3 = article_block_find_by_aid(base + 3);
	check_true(p_root != NULL && p_reply1 != NULL && p_reply2 != NULL && p_reply3 != NULL,
			   "locate fixture articles resolve");

	ret = locate_article_in_section(NULL, p_root, 0, 1, &page_id, &offset, &article_count);
	check_int(ret, -1, "locate with NULL section returns -1");
	ret = locate_article_in_section(p_section, NULL, 0, 1, &page_id, &offset, &article_count);
	check_int(ret, -1, "locate with NULL current returns -1");
	ret = locate_article_in_section(p_section, p_root, 0, 1, NULL, &offset, &article_count);
	check_int(ret, -1, "locate with NULL page returns -1");
	ret = locate_article_in_section(p_section, p_root, 0, 1, &page_id, NULL, &article_count);
	check_int(ret, -1, "locate with NULL offset returns -1");
	ret = locate_article_in_section(p_section, p_root, 0, 1, &page_id, &offset, NULL);
	check_int(ret, -1, "locate with NULL count returns -1");

	ret = locate_article_in_section(p_section, p_root, 0, 1, &page_id, &offset, &article_count);
	check_int(ret, 1, "locate current root");
	check_int(page_id, 0, "root is on page 0");
	check_int(offset, 0, "root is at visible offset 0");
	check_int(article_count, 3, "page has three visible articles");

	ret = locate_article_in_section(p_section, p_root, 1, 1, &page_id, &offset, &article_count);
	check_int(ret, 1, "locate forward one reply");
	check_int(page_id, 0, "reply is on page 0");
	check_int(offset, 1, "forward lands on the first visible reply");
	check_int(article_count, 3, "page count includes ontop query");

	ret = locate_article_in_section(p_section, p_root, 1, 2, &page_id, &offset, &article_count);
	check_int(ret, 1, "locate forward two visible replies skips the hidden one");
	check_int(offset, 2, "second visible reply is at offset 2");

	ret = locate_article_in_section(p_section, p_reply3, -1, 1, &page_id, &offset, &article_count);
	check_int(ret, 1, "locate backward one visible reply");
	check_int(offset, 1, "backward from the last reply reaches reply 1");

	ret = locate_article_in_section(p_section, p_reply1, -1, 1, &page_id, &offset, &article_count);
	check_int(ret, 1, "locate backward from reply reaches the root");
	check_int(offset, 0, "root offset");

	ret = locate_article_in_section(p_section, p_reply3, 1, 1, &page_id, &offset, &article_count);
	check_int(ret, 0, "locate past the last reply finds nothing");
	ret = locate_article_in_section(p_section, p_root, -1, 1, &page_id, &offset, &article_count);
	check_int(ret, 0, "locate before the root finds nothing");

	ret = locate_article_in_section(p_section, p_reply2, 0, 1, &page_id, &offset, &article_count);
	check_int(ret, 0, "hidden current article matches no visible page slot");

	section_report(17);
}

static void test_get_section_ex_menu_set(void)
{
	SECTION_LIST *p_section;
	MENU_SET expected;
	MENU_SET got;
	int ret;

	printf("Testing #18 ...\n");

	memset(&got, 0, sizeof(got));
	ret = get_section_ex_menu_set(NULL, &got);
	check_int(ret, -1, "ex menu with NULL section returns -1");

	p_section = create_test_section(1701, "ExMenu");
	ret = get_section_ex_menu_set(p_section, NULL);
	check_int(ret, -1, "ex menu with NULL output returns -1");

	memset(&p_section->ex_menu_set, 0, sizeof(p_section->ex_menu_set));
	p_section->ex_menu_set.menu_count = 7;
	p_section->ex_menu_set.allow_exit = 1;
	strncpy(p_section->ex_menu_set.shm_name, "ex_menu_test", sizeof(p_section->ex_menu_set.shm_name) - 1);
	memcpy(&expected, &p_section->ex_menu_set, sizeof(expected));

	ret = get_section_ex_menu_set(p_section, &got);
	check_int(ret, 0, "ex menu copy returns 0");
	check_true(memcmp(&got, &expected, sizeof(got)) == 0, "ex menu snapshot matches the section copy");

	section_report(18);
}

int main(void)
{
	if (log_begin("~test_sll.log", "~test_sll_error.log") < 0)
	{
		printf("log_begin() failed\n");
		return 1;
	}

	log_common_redir(STDOUT_FILENO);
	log_error_redir(STDERR_FILENO);

	setup_shm();

	test_query_section_articles_empty();
	test_query_section_articles_basic();
	test_query_section_articles_with_invisible();
	test_query_section_articles_with_ontop();
	test_last_article_in_section();
	test_scan_article_by_uid();
	test_scan_article_by_username();
	test_scan_article_by_title();
	test_scan_unread_article();
	test_null_pointer_checks();
	test_query_section_articles_dynamic_page_size();
	test_op_log_replay_redo_safety();
	test_op_log_watermark_in_shm();
	test_missing_article_discriminator();
	test_block_relative_scans();
	test_published_empty_tail();
	test_locate_article_in_section();
	test_get_section_ex_menu_set();

	cleanup_shm();

	log_end();
	unlink("~test_sll.log");
	unlink("~test_sll_error.log");

	printf("Done\n");

	return failed_count == 0 ? 0 : 1;
}
