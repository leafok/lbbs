/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * test_article_view_log_db
 *   - DB-tier tester for view_article_log load, incremental save and merge
 *
 * Copyright (C) 2004-2005, 2025-2026  Ling YE <leaflet@leafok.com>
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "article_view_log.h"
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
#include <article_view_log.c>
#undef db_open
#undef mysql_close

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

int main(int argc, char *argv[])
{
	const char *host = getenv("LBBS_TEST_DB_HOST");
	const char *user = getenv("LBBS_TEST_DB_USER");
	const char *password = getenv("LBBS_TEST_DB_PASSWORD");
	const char *database = getenv("LBBS_TEST_DB_DATABASE");
	ARTICLE_VIEW_LOG view_log;
	ARTICLE_VIEW_LOG loaded;
	MYSQL *db;

	(void)argc;
	(void)argv;

	if (host == NULL || user == NULL || password == NULL || database == NULL)
	{
		printf("SKIP: set LBBS_TEST_DB_HOST/USER/PASSWORD/DATABASE to run the view log DB tier\n");
		return 0;
	}

	if (log_begin("~test_article_view_log_db.log", "~test_article_view_log_db_error.log") < 0)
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

	if (run_sql(db, "CREATE TEMPORARY TABLE view_article_log ("
					"  AID int NOT NULL,"
					"  UID mediumint NOT NULL,"
					"  dt datetime NOT NULL DEFAULT CURRENT_TIMESTAMP,"
					"  PRIMARY KEY (AID, UID)) ENGINE=InnoDB") != 0)
	{
		printf("SKIP: cannot create temporary table view_article_log\n");
		mysql_close(db);
		log_end();
		return 0;
	}
	test_db = db;

	CHECK(run_sql(db, "INSERT INTO view_article_log (AID, UID) VALUES "
					  "(10, 1), (30, 1), (50, 1), (40, 2)") == 0,
		  "seed view_article_log");

	memset(&view_log, 0, sizeof(view_log));
	CHECK(article_view_log_load_db(test_db, 1, &view_log, 0) == 0, "article_view_log_load_db(test_db, 1) == 0");
	CHECK(view_log.aid_base_cnt == 3, "loaded three baseline views");
	CHECK(view_log.aid_base_cnt == 3 && view_log.aid_base[0] == 10 &&
			  view_log.aid_base[1] == 30 && view_log.aid_base[2] == 50,
		  "baseline views sorted");
	CHECK(article_view_log_is_viewed(30, &view_log) == 1, "loaded article 30 is viewed");
	CHECK(article_view_log_is_viewed(20, &view_log) == 0, "unloaded article 20 is not viewed");

	memset(&loaded, 0, sizeof(loaded));
	CHECK(article_view_log_load_db(test_db, 0, &loaded, 0) == 0, "article_view_log_load_db(test_db, 0) == 0");
	CHECK(loaded.aid_base_cnt == 0 && loaded.aid_base == NULL, "uid 0 has no view base");
	CHECK(article_view_log_unload(&loaded) == 0, "unload uid 0");
	memset(&loaded, 0, sizeof(loaded));
	CHECK(article_view_log_load_db(test_db, 2, &loaded, 0) == 0, "article_view_log_load_db(test_db, 2) == 0");
	CHECK(loaded.aid_base_cnt == 1 && loaded.aid_base[0] == 40, "uid 2 view log isolated");
	CHECK(article_view_log_unload(&loaded) == 0, "unload uid 2");

	// Incremental save of new and already-viewed articles
	CHECK(article_view_log_set_viewed(20, &view_log) == 1, "queue new viewed article 20");
	CHECK(article_view_log_set_viewed(10, &view_log) == 0, "already viewed article is ignored");
	CHECK(article_view_log_set_viewed(30, &view_log) == 0, "baseline viewed article is ignored");
	CHECK(view_log.aid_inc_cnt == 1, "one incremental view queued");
	CHECK(article_view_log_save_inc_db(test_db, &view_log) == 0, "article_view_log_save_inc_db(test_db, ) == 0");
	CHECK(query_long(db, "SELECT COUNT(*) FROM view_article_log WHERE UID = 1") == 4,
		  "save inserts incremental view");
	CHECK(query_long(db, "SELECT COUNT(*) FROM view_article_log WHERE UID = 1 AND AID = 20") == 1,
		  "incremental view present");
	CHECK(query_long(db, "SELECT COUNT(*) FROM view_article_log WHERE UID = 2") == 1,
		  "save leaves other uid untouched");

	CHECK(article_view_log_merge_inc(&view_log) == 0, "article_view_log_merge_inc() == 0");
	CHECK(view_log.aid_inc_cnt == 0 && view_log.aid_base_cnt == 4,
		  "merge updates in-memory base");
	CHECK(article_view_log_is_viewed(20, &view_log) == 1, "merged article 20 is viewed");

	// More than one 100-row insert batch
	for (int i = 0; i < 105; i++)
	{
		if (article_view_log_set_viewed(1000 + i, &view_log) != 1)
		{
			CHECK(0, "queue batch view");
			break;
		}
	}
	CHECK(view_log.aid_inc_cnt == 105, "105 incremental views queued");
	CHECK(article_view_log_save_inc_db(test_db, &view_log) == 0, "mixed-batch view save");
	CHECK(query_long(db, "SELECT COUNT(*) FROM view_article_log WHERE UID = 1") == 109,
		  "save inserts all 105 view rows");
	CHECK(article_view_log_merge_inc(&view_log) == 0, "merge after batch view save");
	CHECK(view_log.aid_base_cnt == 109, "base count after batch view merge");

	memset(&loaded, 0, sizeof(loaded));
	CHECK(article_view_log_load_db(test_db, 1, &loaded, 0) == 0, "reload view log after save");
	CHECK(loaded.aid_base_cnt == 109 && loaded.aid_base[0] == 10 &&
			  loaded.aid_base[108] == 1104,
		  "reloaded view log includes 105 new rows");
	CHECK(article_view_log_unload(&loaded) == 0, "unload reloaded view log");
	CHECK(article_view_log_unload(&view_log) == 0, "unload original view log");

	printf("article_view_log_db: %d of %d checks passed\n", check_count - failed_count, check_count);

	test_db = NULL;
	mysql_close(db);
	log_end();
	if (failed_count == 0)
	{
		unlink("~test_article_view_log_db.log");
		unlink("~test_article_view_log_db_error.log");
	}

	return (failed_count == 0 ? 0 : 1);
}
