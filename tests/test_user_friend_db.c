/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * test_user_friend_db
 *   - DB-tier tester for friend_list load, incremental save and merge
 *
 * Copyright (C) 2004-2005, 2025-2026  Ling YE <leaflet@leafok.com>
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "user_friend.h"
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
#include <user_friend.c>
#undef db_open
#undef mysql_close

static USER_INFO stub_users[8];
static int stub_user_count = 0;

int query_user_info_by_uid(int32_t uid, USER_INFO *p_user, char *p_intro_buf, size_t intro_buf_len)
{
	int i;

	for (i = 0; i < stub_user_count; i++)
	{
		if (stub_users[i].uid == uid)
		{
			if (p_user != NULL)
			{
				*p_user = stub_users[i];
			}
			if (p_intro_buf != NULL && intro_buf_len > 0)
			{
				p_intro_buf[0] = '\0';
				if (p_user != NULL)
				{
					p_user->intro = p_intro_buf;
				}
			}
			return 1;
		}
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
	USER_FRIEND friend;
	USER_FRIEND loaded;
	MYSQL *db;
	int i;

	(void)argc;
	(void)argv;

	if (host == NULL || user == NULL || password == NULL || database == NULL)
	{
		printf("SKIP: set LBBS_TEST_DB_HOST/USER/PASSWORD/DATABASE to run the friend DB tier\n");
		return 0;
	}

	if (log_begin("~test_user_friend_db.log", "~test_user_friend_db_error.log") < 0)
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

	if (run_sql(db, "CREATE TEMPORARY TABLE friend_list ("
					"  UID mediumint NOT NULL,"
					"  fUID mediumint NOT NULL,"
					"  PRIMARY KEY (UID, fUID)) ENGINE=InnoDB") != 0)
	{
		printf("SKIP: cannot create temporary table friend_list\n");
		mysql_close(db);
		log_end();
		return 0;
	}
	test_db = db;

	CHECK(run_sql(db, "INSERT INTO friend_list (UID, fUID) VALUES "
					  "(1, 10), (1, 20), (1, 30), (2, 40)") == 0,
		  "seed friend_list");

	// Load baseline records
	memset(&friend, 0, sizeof(friend));
	CHECK(user_friend_load(1, &friend, 0) == 0, "user_friend_load(1) == 0");
	CHECK(friend.loaded == 1, "user_friend_load marks the list loaded");
	CHECK(friend.fuid_base_cnt == 3, "loaded three baseline friends");
	CHECK(friend.fuid_base_cnt == 3 && friend.fuid_base[0] == 10 && friend.fuid_base[1] == 20 &&
			  friend.fuid_base[2] == 30,
		  "baseline friends sorted");
	CHECK(user_friend_check(20, &friend) == 1, "loaded user 20 is friend");
	CHECK(user_friend_check(25, &friend) == 0, "unloaded user 25 is not friend");

	memset(&loaded, 0, sizeof(loaded));
	CHECK(user_friend_load(2, &loaded, 0) == 0, "user_friend_load(2) == 0");
	CHECK(loaded.fuid_base_cnt == 1 && loaded.fuid_base[0] == 40, "uid 2 friends isolated");
	memset(&loaded, 0, sizeof(loaded));
	CHECK(user_friend_load(0, &loaded, 0) == 0 && loaded.fuid_base_cnt == 0,
		  "uid 0 bypasses the database");

	// XOR incremental changes: unset a baseline friend, set a new one
	CHECK(user_friend_set(20, &friend, 0) == 1, "queue unset of friend 20");
	CHECK(user_friend_set(25, &friend, 1) == 1, "queue set of friend 25");
	CHECK(friend.fuid_inc_cnt == 2, "two incremental friend changes");
	CHECK(user_friend_save_inc(&friend) == 0, "user_friend_save_inc() == 0");
	CHECK(strcmp(query_str(db, "SELECT GROUP_CONCAT(fUID ORDER BY fUID) "
							   "FROM friend_list WHERE UID = 1"),
				 "10,25,30") == 0,
		  "save applies delete and insert");
	CHECK(query_long(db, "SELECT COUNT(*) FROM friend_list WHERE UID = 2") == 1,
		  "save leaves other uid untouched");

	CHECK(user_friend_merge_inc(&friend) == 0, "user_friend_merge_inc() == 0");
	CHECK(friend.fuid_inc_cnt == 0 && friend.fuid_base_cnt == 3 && friend.fuid_base[1] == 25,
		  "merge updates in-memory baseline");

	// More than one 100-row insert batch
	for (i = 0; i < 105; i++)
	{
		if (user_friend_set(1000 + i, &friend, 1) != 1)
		{
			CHECK(0, "queue batch friend");
			break;
		}
	}
	CHECK(friend.fuid_inc_cnt == 105, "105 incremental friends queued");
	CHECK(user_friend_save_inc(&friend) == 0, "mixed-batch save");
	CHECK(query_long(db, "SELECT COUNT(*) FROM friend_list WHERE UID = 1") == 108,
		  "save inserts all 105 friend rows");
	CHECK(user_friend_merge_inc(&friend) == 0, "merge after batch save");
	CHECK(friend.fuid_base_cnt == 108, "baseline count after batch merge");

	memset(&loaded, 0, sizeof(loaded));
	CHECK(user_friend_load(1, &loaded, 0) == 0, "reload after batch save");
	CHECK(loaded.fuid_base_cnt == 108 && loaded.fuid_base[0] == 10 &&
			  loaded.fuid_base[107] == 1104,
		  "reloaded friends include 105 new rows");
	CHECK(user_friend_unload(&loaded) == 0, "unload friends");
	CHECK(loaded.uid == 0 && loaded.loaded == 0, "unload resets uid and loaded flag");
	CHECK(user_friend_unload(&friend) == 0, "unload original friends");

	// Lazy load reads the baseline only once
	memset(&loaded, 0, sizeof(loaded));
	CHECK(user_friend_load_if_needed(2, &loaded) == 0, "lazy load reads the baseline");
	CHECK(loaded.loaded == 1 && loaded.fuid_base_cnt == 1 && loaded.fuid_base[0] == 40,
		  "lazy load returns the stored friend list");
	CHECK(run_sql(db, "INSERT INTO friend_list (UID, fUID) VALUES (2, 41)") == 0,
		  "modify the DB after lazy load");
	CHECK(user_friend_load_if_needed(2, &loaded) == 0 && loaded.fuid_base_cnt == 1,
		  "lazy load keeps the in-memory list once loaded");
	CHECK(user_friend_unload(&loaded) == 0, "unload lazy-loaded friends");
	CHECK(run_sql(db, "DELETE FROM friend_list WHERE UID = 2 AND fUID = 41") == 0,
		  "restore the uid 2 fixture");

	// A full incremental list saves and merges on the next set
	memset(&friend, 0, sizeof(friend));
	friend.uid = 4;
	for (i = 0; i < MAX_FRIEND_UID_INC_CNT; i++)
	{
		CHECK(user_friend_set(5000 + i, &friend, 1) == USER_FRIEND_SET_CHANGED, "fill incremental friend list");
	}
	CHECK(friend.fuid_base_cnt == 0 && friend.fuid_inc_cnt == MAX_FRIEND_UID_INC_CNT,
		  "incremental list is full before the next set");
	CHECK(user_friend_set(5000 + MAX_FRIEND_UID_INC_CNT, &friend, 1) == USER_FRIEND_SET_LIMITED,
		  "add beyond the base cap is refused");
	CHECK(friend.fuid_base_cnt == 0 && friend.fuid_inc_cnt == MAX_FRIEND_UID_INC_CNT,
		  "refused add leaves the incremental list unchanged");
	CHECK(query_long(db, "SELECT COUNT(*) FROM friend_list WHERE UID = 4") == 0,
		  "refused add did not save to the DB");
	CHECK(user_friend_save_inc(&friend) == 0, "save the incremental friends");
	CHECK(user_friend_merge_inc(&friend) == 0, "merge the incremental friends");
	CHECK(friend.fuid_base_cnt == MAX_FRIEND_UID_BASE_CNT && friend.fuid_inc_cnt == 0,
		  "merged baseline is capped at MAX_FRIEND_UID_BASE_CNT");
	CHECK(query_long(db, "SELECT COUNT(*) FROM friend_list WHERE UID = 4") == MAX_FRIEND_UID_BASE_CNT,
		  "saved incremental friends are in the DB");

	// A full removal list triggers save and merge on the next add
	for (i = 0; i < MAX_FRIEND_UID_INC_CNT; i++)
	{
		CHECK(user_friend_set(5000 + i, &friend, 0) == USER_FRIEND_SET_CHANGED, "queue friend removal");
	}
	CHECK(friend.fuid_base_cnt == MAX_FRIEND_UID_BASE_CNT && friend.fuid_inc_cnt == MAX_FRIEND_UID_INC_CNT,
		  "incremental removal list is full before the next set");
	CHECK(user_friend_set(5000 + MAX_FRIEND_UID_INC_CNT, &friend, 1) == USER_FRIEND_SET_CHANGED,
		  "add beyond a full incremental removal list succeeds");
	CHECK(friend.fuid_base_cnt == 0 && friend.fuid_inc_cnt == 1,
		  "full removal list saved and merged before appending the new friend");
	CHECK(query_long(db, "SELECT COUNT(*) FROM friend_list WHERE UID = 4") == 0,
		  "full removal list deleted the DB rows during set");
	CHECK(user_friend_save_inc(&friend) == 0, "save the remaining incremental friend");
	CHECK(user_friend_merge_inc(&friend) == 0, "merge the remaining incremental friend");
	CHECK(friend.fuid_base_cnt == 1 && friend.fuid_inc_cnt == 0, "baseline contains the new friend");
	CHECK(query_long(db, "SELECT COUNT(*) FROM friend_list WHERE UID = 4") == 1,
		  "remaining new friend persisted to the DB");

	// query_friend_users removes an unavailable friend only in the incremental list
	memset(stub_users, 0, sizeof(stub_users));
	stub_users[0].uid = 10;
	snprintf(stub_users[0].username, sizeof(stub_users[0].username), "alice");
	stub_users[1].uid = 12;
	snprintf(stub_users[1].username, sizeof(stub_users[1].username), "carol");
	stub_user_count = 2;

	{
		USER_FRIEND qf;
		USER_INFO users[4];
		int user_count;
		int page_count;

		memset(&qf, 0, sizeof(qf));
		qf.uid = 3;
		CHECK(user_friend_set(10, &qf, 1) == 1 && user_friend_set(99, &qf, 1) == 1 &&
				  user_friend_set(12, &qf, 1) == 1,
			  "queue friends with one missing user");
		CHECK(user_friend_save_inc(&qf) == 0 && user_friend_merge_inc(&qf) == 0,
			  "persist initial query fixture");

		user_count = 0;
		page_count = 0;
		CHECK(query_friend_users(&qf, 0, 3, users, &user_count, &page_count) == 0,
			  "query skips the missing friend");
		CHECK(page_count == 1 && user_count == 2 && users[0].uid == 10 && users[1].uid == 12,
			  "available friends are returned around the skipped one");
		CHECK(qf.fuid_base_cnt == 3 && qf.fuid_inc_cnt == 1 && user_friend_check(99, &qf) == 0,
			  "missing friend is staged as an incremental removal");
		CHECK(query_long(db, "SELECT COUNT(*) FROM friend_list WHERE UID = 3 AND fUID = 99") == 1,
			  "query does not save the pending removal");
		CHECK(user_friend_save_inc(&qf) == 0 && user_friend_merge_inc(&qf) == 0,
			  "save and merge the pending removal");
		CHECK(qf.fuid_base_cnt == 2 && query_long(db, "SELECT COUNT(*) FROM friend_list WHERE UID = 3") == 2,
			  "missing friend is removed from memory and database");
	}

	printf("user_friend_db: %d of %d checks passed\n", check_count - failed_count, check_count);

	test_db = NULL;
	mysql_close(db);
	log_end();
	if (failed_count == 0)
	{
		unlink("~test_user_friend_db.log");
		unlink("~test_user_friend_db_error.log");
	}

	return (failed_count == 0 ? 0 : 1);
}
