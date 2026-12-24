/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * test_article_favor_db
 *   - DB-tier tester for article_favorite load, incremental save and merge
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
#include <mysql.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static MYSQL *test_db = NULL;

#define db_open() test_db
#define mysql_close(conn) ((void)(conn))
#include <xor_id_list.c>
#include <article_favor.c>
#undef db_open
#undef mysql_close

// Article and section pool lookups for query_favor_articles(); default empty so the other tests
// keep the no-op behavior.
static ARTICLE stub_articles[8];
static int stub_article_cnt = 0;
static SECTION_LIST stub_sections[2];
static int stub_section_missing[2] = {0, 0};
static int stub_info_fail_sid = -1;

ARTICLE *article_block_find_by_aid(int32_t aid)
{
	int i;

	for (i = 0; i < stub_article_cnt; i++)
	{
		if (stub_articles[i].aid == aid)
		{
			return &stub_articles[i];
		}
	}
	return NULL;
}

SECTION_LIST *section_list_find_by_sid(int32_t sid)
{
	int i;

	for (i = 0; i < 2; i++)
	{
		if (stub_sections[i].sid == sid && !stub_section_missing[i])
		{
			return &stub_sections[i];
		}
	}
	return NULL;
}

int get_section_info(SECTION_LIST *p_section, char *sname, char *stitle, char *master_list)
{
	(void)stitle;
	(void)master_list;

	if (p_section == NULL || p_section->sid == stub_info_fail_sid)
	{
		return -1;
	}
	if (sname != NULL)
	{
		snprintf(sname, BBS_section_name_max_len + 1, "S%d", p_section->sid);
	}
	return 0;
}

static int check_count = 0;
static int failed_count = 0;

#define CHECK(cond, what)                                     \
	do                                                        \
	{                                                         \
		check_count++;                                        \
		if (!(cond))                                          \
		{                                                     \
			failed_count++;                                   \
			printf("FAIL: %s (line %d)\n", (what), __LINE__); \
		}                                                     \
	} while (0)

static int run_sql(MYSQL *db, const char *sql)
{
	if (mysql_query(db, sql) != 0)
	{
		printf("SQL error: %s\n  [%s]\n", mysql_error(db), sql);
		return -1;
	}
	return 0;
}

static long query_long(MYSQL *db, const char *sql)
{
	MYSQL_RES *rs;
	MYSQL_ROW row;
	long v = -1;

	if (mysql_query(db, sql) != 0 || (rs = mysql_store_result(db)) == NULL)
	{
		printf("SQL error: %s\n  [%s]\n", mysql_error(db), sql);
		return -1;
	}
	if ((row = mysql_fetch_row(rs)) != NULL && row[0] != NULL)
	{
		v = atol(row[0]);
	}
	mysql_free_result(rs);
	return v;
}

static const char *query_str(MYSQL *db, const char *sql)
{
	static char value[4096];
	MYSQL_RES *rs;
	MYSQL_ROW row;

	value[0] = '\0';
	if (mysql_query(db, sql) != 0 || (rs = mysql_store_result(db)) == NULL)
	{
		printf("SQL error: %s\n  [%s]\n", mysql_error(db), sql);
		return value;
	}
	if ((row = mysql_fetch_row(rs)) != NULL && row[0] != NULL)
	{
		strncpy(value, row[0], sizeof(value) - 1);
		value[sizeof(value) - 1] = '\0';
	}
	mysql_free_result(rs);
	return value;
}

int main(int argc, char *argv[])
{
	const char *host = getenv("LBBS_TEST_DB_HOST");
	const char *user = getenv("LBBS_TEST_DB_USER");
	const char *password = getenv("LBBS_TEST_DB_PASSWORD");
	const char *database = getenv("LBBS_TEST_DB_DATABASE");
	ARTICLE_FAVOR favor;
	ARTICLE_FAVOR loaded;
	MYSQL *db;

	(void)argc;
	(void)argv;

	if (host == NULL || user == NULL || password == NULL || database == NULL)
	{
		printf("SKIP: set LBBS_TEST_DB_HOST/USER/PASSWORD/DATABASE to run the favorite DB tier\n");
		return 0;
	}

	if (log_begin("~test_article_favor_db.log", "~test_article_favor_db_error.log") < 0)
	{
		printf("log_begin() failed\n");
		return -1;
	}

	strncpy(DB_host, host, sizeof(DB_host) - 1);
	strncpy(DB_username, user, sizeof(DB_username) - 1);
	strncpy(DB_password, password, sizeof(DB_password) - 1);
	strncpy(DB_database, database, sizeof(DB_database) - 1);
	strncpy(DB_timezone, "+00:00", sizeof(DB_timezone) - 1);
	DB_ca_cert[0] = '\0';

	db = db_open();
	if (db == NULL)
	{
		printf("SKIP: db_open() failed\n");
		log_end();
		return 0;
	}

	if (run_sql(db, "CREATE TEMPORARY TABLE article_favorite ("
					"  UID mediumint NOT NULL,"
					"  AID int NOT NULL,"
					"  PRIMARY KEY (UID, AID)) ENGINE=InnoDB") != 0)
	{
		printf("SKIP: cannot create temporary table article_favorite\n");
		mysql_close(db);
		log_end();
		return 0;
	}
	test_db = db;

	CHECK(run_sql(db, "INSERT INTO article_favorite (UID, AID) VALUES "
					  "(1, 10), (1, 20), (1, 30), (2, 40)") == 0,
		  "seed article_favorite");

	// Load baseline records
	memset(&favor, 0, sizeof(favor));
	CHECK(article_favor_load_db(test_db, 1, &favor, 0) == 0, "article_favor_load_db(test_db, 1) == 0");
	CHECK(favor.aid_base_cnt == 3, "loaded three baseline favorites");
	CHECK(favor.aid_base_cnt == 3 && favor.aid_base[0] == 10 && favor.aid_base[1] == 20 &&
			  favor.aid_base[2] == 30,
		  "baseline favorites sorted");
	CHECK(article_favor_check(20, &favor) == 1, "loaded article 20 is favorite");
	CHECK(article_favor_check(25, &favor) == 0, "unloaded article 25 is not favorite");

	memset(&loaded, 0, sizeof(loaded));
	CHECK(article_favor_load_db(test_db, 2, &loaded, 0) == 0, "article_favor_load_db(test_db, 2) == 0");
	CHECK(loaded.aid_base_cnt == 1 && loaded.aid_base[0] == 40, "uid 2 favorites isolated");
	memset(&loaded, 0, sizeof(loaded));
	CHECK(article_favor_load_db(test_db, 0, &loaded, 0) == 0 && loaded.aid_base_cnt == 0,
		  "uid 0 bypasses the database");

	// XOR incremental changes: unset a baseline aid, set a new one
	CHECK(article_favor_set(20, &favor, 0) == 1, "queue unset of article 20");
	CHECK(article_favor_set(25, &favor, 1) == 1, "queue set of article 25");
	CHECK(favor.aid_inc_cnt == 2, "two incremental favorite changes");
	CHECK(article_favor_save_inc_db(test_db, &favor) == 0, "article_favor_save_inc_db(test_db, ) == 0");
	CHECK(strcmp(query_str(db, "SELECT GROUP_CONCAT(AID ORDER BY AID) "
							   "FROM article_favorite WHERE UID = 1"),
				 "10,25,30") == 0,
		  "save applies delete and insert");
	CHECK(query_long(db, "SELECT COUNT(*) FROM article_favorite WHERE UID = 2") == 1,
		  "save leaves other uid untouched");

	CHECK(article_favor_merge_inc(&favor) == 0, "article_favor_merge_inc() == 0");
	CHECK(favor.aid_inc_cnt == 0 && favor.aid_base_cnt == 3 && favor.aid_base[1] == 25,
		  "merge updates in-memory baseline");

	// More than one 100-row insert batch
	for (int i = 0; i < 105; i++)
	{
		if (article_favor_set(1000 + i, &favor, 1) != 1)
		{
			CHECK(0, "queue batch favorite");
			break;
		}
	}
	CHECK(favor.aid_inc_cnt == 105, "105 incremental favorites queued");
	CHECK(article_favor_save_inc_db(test_db, &favor) == 0, "duplicate mixed-batch save");
	CHECK(query_long(db, "SELECT COUNT(*) FROM article_favorite WHERE UID = 1") == 108,
		  "save inserts all 105 favorite rows");
	CHECK(article_favor_merge_inc(&favor) == 0, "merge after batch save");
	CHECK(favor.aid_base_cnt == 108, "baseline count after batch merge");

	memset(&loaded, 0, sizeof(loaded));
	CHECK(article_favor_load_db(test_db, 1, &loaded, 0) == 0, "reload after batch save");
	CHECK(loaded.aid_base_cnt == 108 && loaded.aid_base[0] == 10 &&
			  loaded.aid_base[107] == 1104,
		  "reloaded favorites include 105 new rows");
	CHECK(article_favor_unload(&loaded) == 0, "unload favorites");
	CHECK(article_favor_unload(&favor) == 0, "unload original favorites");

	printf("Testing query_favor_articles() ...\n");
	{
		ARTICLE_FAVOR qf;
		const ARTICLE *pages[4];
		char snames[4][BBS_section_name_max_len + 1];
		int count;
		int page_count;
		int i;

		memset(&qf, 0, sizeof(qf));
		qf.uid = 3;
		CHECK(query_favor_articles(NULL, 0, 2, pages, snames, &count, &page_count) == -1,
			  "NULL favorite list is rejected");
		count = 0;
		page_count = 0;
		CHECK(query_favor_articles(&qf, 0, 0, pages, snames, &count, &page_count) == -1,
			  "zero page size is rejected");
		CHECK(query_favor_articles(&qf, 0, 2, NULL, snames, &count, &page_count) == -1,
			  "NULL article output is rejected");
		CHECK(query_favor_articles(&qf, 0, 2, pages, snames, NULL, &page_count) == -1,
			  "NULL article count is rejected");
		CHECK(query_favor_articles(&qf, 0, 2, pages, snames, &count, NULL) == -1,
			  "NULL page count is rejected");

		count = -1;
		page_count = -1;
		CHECK(query_favor_articles(&qf, 0, 2, pages, snames, &count, &page_count) == 0,
			  "empty favorite list returns 0");
		CHECK(count == 0 && page_count == 0, "empty favorite list has no pages");

		memset(stub_articles, 0, sizeof(stub_articles));
		stub_article_cnt = 4;
		stub_articles[0].aid = 10;
		stub_articles[0].sid = 1;
		stub_articles[1].aid = 11;
		stub_articles[1].sid = 1;
		stub_articles[2].aid = 12;
		stub_articles[2].sid = 2;
		stub_articles[3].aid = 13;
		stub_articles[3].sid = 1;
		memset(stub_sections, 0, sizeof(stub_sections));
		stub_sections[0].sid = 1;
		stub_sections[1].sid = 2;
		stub_section_missing[0] = stub_section_missing[1] = 0;
		stub_info_fail_sid = -1;

		qf.aid_base_cnt = 3;
		qf.aid_base[0] = 10;
		qf.aid_base[1] = 11;
		qf.aid_base[2] = 12;

		count = 0;
		page_count = 0;
		CHECK(query_favor_articles(&qf, 0, 2, pages, snames, &count, &page_count) == 0,
			  "first page query returns 0");
		CHECK(page_count == 2 && count == 2, "first page has two items over two pages");
		CHECK(pages[0] == &stub_articles[0] && pages[1] == &stub_articles[1] &&
				  strcmp(snames[0], "S1") == 0 && strcmp(snames[1], "S1") == 0,
			  "first page articles and section names");

		CHECK(query_favor_articles(&qf, 1, 2, pages, snames, &count, &page_count) == 0,
			  "last page query returns 0");
		CHECK(count == 1 && pages[0] == &stub_articles[2] && strcmp(snames[0], "S2") == 0,
			  "last page has the odd item with its section name");

		CHECK(query_favor_articles(&qf, -1, 2, pages, snames, &count, &page_count) == -1,
			  "negative page id is rejected");
		CHECK(query_favor_articles(&qf, 2, 2, pages, snames, &count, &page_count) == -1,
			  "page id past the end is rejected");

		// Article whose section is gone is skipped but kept in the list
		stub_section_missing[1] = 1;
		CHECK(query_favor_articles(&qf, 1, 2, pages, snames, &count, &page_count) == 0,
			  "missing section does not fail the query");
		CHECK(count == 0 && qf.aid_base_cnt == 3, "missing section item is skipped and kept");
		stub_section_missing[1] = 0;

		// Section name lookup failure is skipped the same way
		stub_info_fail_sid = 2;
		CHECK(query_favor_articles(&qf, 1, 2, pages, snames, &count, &page_count) == 0,
			  "section info failure does not fail the query");
		CHECK(count == 0 && qf.aid_base_cnt == 3, "section info failure item is skipped and kept");
		stub_info_fail_sid = -1;

		// An aid that no longer resolves to an article is removed from the favorite list
		qf.aid_base_cnt = 3;
		qf.aid_base[0] = 10;
		qf.aid_base[1] = 99;
		qf.aid_base[2] = 12;
		count = 0;
		page_count = 0;
		CHECK(query_favor_articles(&qf, 0, 3, pages, snames, &count, &page_count) == 0,
			  "missing article query returns 0");
		CHECK(count == 2 && pages[0] == &stub_articles[0] && pages[1] == &stub_articles[2],
			  "remaining articles fill the page around the removed one");
		CHECK(qf.aid_base_cnt == 2 && qf.aid_base[0] == 10 && qf.aid_base[1] == 12,
			  "missing article is removed from the baseline");
		CHECK(qf.aid_inc_cnt == 0, "removal is merged after saving");
		CHECK(query_long(db, "SELECT COUNT(*) FROM article_favorite WHERE UID = 3 AND AID = 99") == 0,
			  "removed article is gone from the database");

		// A removed article inside the current page shrinks the page count and refills from the next page
		qf.aid_base_cnt = 4;
		qf.aid_base[0] = 10;
		qf.aid_base[1] = 99;
		qf.aid_base[2] = 12;
		qf.aid_base[3] = 13;
		count = 0;
		page_count = 0;
		CHECK(query_favor_articles(&qf, 0, 3, pages, snames, &count, &page_count) == 0,
			  "shrinking page query returns 0");
		CHECK(page_count == 1 && count == 3 &&
				  pages[0] == &stub_articles[0] && pages[1] == &stub_articles[2] &&
				  pages[2] == &stub_articles[3],
			  "removed article refills the page and shrinks the page count");
		CHECK(qf.aid_base_cnt == 3 && qf.aid_base[0] == 10 &&
				  qf.aid_base[1] == 12 && qf.aid_base[2] == 13,
			  "refilled page leaves the remaining baseline intact");
		for (i = 0; i < 4; i++)
		{
			snames[i][0] = '\0';
		}
	}

	printf("article_favor_db: %d of %d checks passed\n", check_count - failed_count, check_count);

	test_db = NULL;
	mysql_close(db);
	log_end();
	if (failed_count == 0)
	{
		unlink("~test_article_favor_db.log");
		unlink("~test_article_favor_db_error.log");
	}

	return (failed_count == 0 ? 0 : 1);
}
