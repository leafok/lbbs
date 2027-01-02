/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * test_section_favor_db
 *   - DB-tier tester for section_favorite load, incremental save and merge
 *
 * Copyright (C) 2004-2005, 2025-2027  Ling YE <leaflet@leafok.com>
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "section_favor.h"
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
#include <section_favor.c>
#undef db_open
#undef mysql_close

static int merge_favor_inc(SECTION_FAVOR *p_favor)
{
	XOR_ID_LIST view;

	section_favor_init_view(&view, p_favor);
	return xor_id_list_merge_inc(&view);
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
	SECTION_FAVOR favor;
	SECTION_FAVOR loaded;
	MYSQL *db;
	int i;

	(void)argc;
	(void)argv;

	if (host == NULL || user == NULL || password == NULL || database == NULL)
	{
		printf("SKIP: set LBBS_TEST_DB_HOST/USER/PASSWORD/DATABASE to run the section favorite DB tier\n");
		return 0;
	}

	if (log_begin("~test_section_favor_db.log", "~test_section_favor_db_error.log") < 0)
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

	if (run_sql(db, "CREATE TEMPORARY TABLE section_favorite ("
					"  ID int NOT NULL AUTO_INCREMENT,"
					"  UID mediumint NOT NULL,"
					"  SID smallint NOT NULL,"
					"  PRIMARY KEY (ID)) ENGINE=InnoDB") != 0)
	{
		printf("SKIP: cannot create temporary table section_favorite\n");
		mysql_close(db);
		log_end();
		return 0;
	}
	test_db = db;

	CHECK(run_sql(db, "INSERT INTO section_favorite (UID, SID) VALUES "
					  "(1, 10), (1, 20), (1, 30), (2, 40)") == 0,
		  "seed section_favorite");

	// Load baseline records
	memset(&favor, 0, sizeof(favor));
	CHECK(section_favor_load_db(test_db, 1, &favor, 0) == 0, "section_favor_load_db(test_db, 1) == 0");
	CHECK(favor.sid_base_cnt == 3, "loaded three baseline favorites");
	CHECK(favor.sid_base_cnt == 3 && favor.sid_base[0] == 10 && favor.sid_base[1] == 20 &&
			  favor.sid_base[2] == 30,
		  "baseline favorites sorted");
	CHECK(section_favor_check(20, &favor) == 1, "loaded section 20 is favorite");
	CHECK(section_favor_check(25, &favor) == 0, "unloaded section 25 is not favorite");

	memset(&loaded, 0, sizeof(loaded));
	CHECK(section_favor_load_db(test_db, 2, &loaded, 0) == 0, "section_favor_load_db(test_db, 2) == 0");
	CHECK(loaded.sid_base_cnt == 1 && loaded.sid_base[0] == 40, "uid 2 favorites isolated");
	memset(&loaded, 0, sizeof(loaded));
	CHECK(section_favor_load_db(test_db, 0, &loaded, 0) == 0 && loaded.sid_base_cnt == 0,
		  "uid 0 bypasses the database");

	// XOR incremental changes: unset a baseline favorite, set a new one
	CHECK(section_favor_set(20, &favor, 0) == 1, "queue unset of favorite 20");
	CHECK(section_favor_set(25, &favor, 1) == 1, "queue set of favorite 25");
	CHECK(favor.sid_inc_cnt == 2, "two incremental favorite changes");
	CHECK(section_favor_save_inc_db(test_db, &favor) == 0, "section_favor_save_inc_db(test_db, ) == 0");
	CHECK(strcmp(query_str(db, "SELECT GROUP_CONCAT(SID ORDER BY SID) "
							   "FROM section_favorite WHERE UID = 1"),
				 "10,25,30") == 0,
		  "save applies delete and insert");
	CHECK(query_long(db, "SELECT COUNT(*) FROM section_favorite WHERE UID = 2") == 1,
		  "save leaves other uid untouched");

	CHECK(merge_favor_inc(&favor) == 0, "merge the incremental changes into the baseline");
	CHECK(favor.sid_inc_cnt == 0 && favor.sid_base_cnt == 3 && favor.sid_base[1] == 25,
		  "merge updates in-memory baseline");

	// More than one 100-row insert batch
	for (i = 0; i < 105; i++)
	{
		if (section_favor_set(1000 + i, &favor, 1) != 1)
		{
			CHECK(0, "queue batch favorite");
			break;
		}
	}
	CHECK(favor.sid_inc_cnt == 105, "105 incremental favorites queued");
	CHECK(section_favor_save_inc_db(test_db, &favor) == 0, "mixed-batch save");
	CHECK(query_long(db, "SELECT COUNT(*) FROM section_favorite WHERE UID = 1") == 108,
		  "save inserts all 105 favorite rows");
	CHECK(merge_favor_inc(&favor) == 0, "merge after batch save");
	CHECK(favor.sid_base_cnt == 108, "baseline count after batch merge");

	memset(&loaded, 0, sizeof(loaded));
	CHECK(section_favor_load_db(test_db, 1, &loaded, 0) == 0, "reload after batch save");
	CHECK(loaded.sid_base_cnt == 108 && loaded.sid_base[0] == 10 &&
			  loaded.sid_base[107] == 1104,
		  "reloaded favorites include 105 new rows");
	CHECK(section_favor_unload(&loaded) == 0, "unload favorites");
	CHECK(section_favor_unload(&favor) == 0, "unload original favorites");

	// A full baseline triggers save and merge through xor_id_list when its incremental list fills
	memset(&favor, 0, sizeof(favor));
	favor.uid = 4;
	for (i = 0; i < MAX_FAVOR_SID_BASE_CNT; i++)
	{
		CHECK(section_favor_set(500 + i, &favor, 1) == SECTION_FAVOR_SET_CHANGED, "fill favorite list");
	}
	CHECK(favor.sid_base_cnt == 0 && favor.sid_inc_cnt == MAX_FAVOR_SID_BASE_CNT,
		  "favorites fill the incremental list before merge");
	CHECK(section_favor_set(500 + MAX_FAVOR_SID_BASE_CNT, &favor, 1) == SECTION_FAVOR_SET_LIMITED,
		  "add beyond the base cap is refused");
	CHECK(query_long(db, "SELECT COUNT(*) FROM section_favorite WHERE UID = 4") == 0,
		  "refused add did not save to the DB");
	CHECK(section_favor_save_inc_db(test_db, &favor) == 0, "save the incremental favorites");
	CHECK(merge_favor_inc(&favor) == 0, "merge the incremental favorites");
	CHECK(favor.sid_base_cnt == MAX_FAVOR_SID_BASE_CNT && favor.sid_inc_cnt == 0,
		  "merged baseline is capped at MAX_FAVOR_SID_BASE_CNT");
	CHECK(query_long(db, "SELECT COUNT(*) FROM section_favorite WHERE UID = 4") == MAX_FAVOR_SID_BASE_CNT,
		  "saved incremental favorites are in the DB");

	// Remove every favorite and persist the removals
	for (i = 0; i < MAX_FAVOR_SID_BASE_CNT; i++)
	{
		CHECK(section_favor_set(500 + i, &favor, 0) == SECTION_FAVOR_SET_CHANGED, "queue favorite removal");
	}
	CHECK(section_favor_save_inc_db(test_db, &favor) == 0, "save the favorite removals");
	CHECK(query_long(db, "SELECT COUNT(*) FROM section_favorite WHERE UID = 4") == 0,
		  "favorite removals deleted the DB rows");
	CHECK(merge_favor_inc(&favor) == 0, "merge the favorite removals");
	CHECK(favor.sid_base_cnt == 0 && favor.sid_inc_cnt == 0, "baseline is empty after removals");

	printf("section_favor_db: %d of %d checks passed\n", check_count - failed_count, check_count);

	test_db = NULL;
	mysql_close(db);
	log_end();
	if (failed_count == 0)
	{
		unlink("~test_section_favor_db.log");
		unlink("~test_section_favor_db_error.log");
	}

	return (failed_count == 0 ? 0 : 1);
}
