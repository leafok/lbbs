/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * test_user_priv_db
 *   - DB-tier tester for load_priv(): permissions, admin/master, section status,
 *     bans and favorite boards
 *
 * Copyright (C) 2004-2005, 2025-2026  Ling YE <leaflet@leafok.com>
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "common.h"
#include "database.h"
#include "log.h"
#include "user_priv.h"
#include <mysql.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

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

static int create_temp_schema(MYSQL *db)
{
	static const char *ddl[] = {
		"CREATE TEMPORARY TABLE user_list ("
		"  UID mediumint NOT NULL,"
		"  p_post tinyint unsigned NOT NULL DEFAULT 0,"
		"  p_msg tinyint unsigned NOT NULL DEFAULT 0,"
		"  verified tinyint unsigned NOT NULL DEFAULT 0,"
		"  PRIMARY KEY (UID))",
		"CREATE TEMPORARY TABLE admin_config ("
		"  AID smallint NOT NULL,"
		"  UID mediumint NOT NULL DEFAULT 0,"
		"  begin_dt datetime DEFAULT NULL,"
		"  end_dt datetime DEFAULT NULL,"
		"  enable tinyint unsigned NOT NULL DEFAULT 1,"
		"  major tinyint unsigned NOT NULL DEFAULT 0,"
		"  PRIMARY KEY (AID))",
		"CREATE TEMPORARY TABLE section_class ("
		"  CID smallint NOT NULL,"
		"  enable tinyint unsigned NOT NULL DEFAULT 1,"
		"  PRIMARY KEY (CID))",
		"CREATE TEMPORARY TABLE section_config ("
		"  SID smallint NOT NULL,"
		"  CID smallint NOT NULL DEFAULT 0,"
		"  enable tinyint unsigned NOT NULL DEFAULT 1,"
		"  exp_get tinyint unsigned NOT NULL DEFAULT 0,"
		"  read_user_level smallint NOT NULL DEFAULT 0,"
		"  write_user_level smallint NOT NULL DEFAULT 0,"
		"  PRIMARY KEY (SID))",
		"CREATE TEMPORARY TABLE section_master ("
		"  MID smallint NOT NULL,"
		"  SID smallint NOT NULL DEFAULT 0,"
		"  UID mediumint NOT NULL DEFAULT 0,"
		"  begin_dt datetime DEFAULT NULL,"
		"  end_dt datetime DEFAULT NULL,"
		"  enable tinyint unsigned NOT NULL DEFAULT 1,"
		"  major tinyint unsigned NOT NULL DEFAULT 0,"
		"  PRIMARY KEY (MID))",
		"CREATE TEMPORARY TABLE ban_user_list ("
		"  BID smallint NOT NULL,"
		"  SID smallint NOT NULL DEFAULT 0,"
		"  UID mediumint NOT NULL DEFAULT 0,"
		"  ban_dt datetime DEFAULT NULL,"
		"  unban_dt datetime DEFAULT NULL,"
		"  enable tinyint unsigned NOT NULL DEFAULT 1,"
		"  PRIMARY KEY (BID))",
		"CREATE TEMPORARY TABLE section_favorite ("
		"  ID int NOT NULL,"
		"  UID mediumint NOT NULL DEFAULT 0,"
		"  SID smallint NOT NULL DEFAULT 0,"
		"  PRIMARY KEY (ID))",
		NULL};

	for (int i = 0; ddl[i] != NULL; i++)
	{
		if (run_sql(db, ddl[i]) != 0)
		{
			return -1;
		}
	}
	return 0;
}

int main(int argc, char *argv[])
{
	const char *host = getenv("LBBS_TEST_DB_HOST");
	const char *user = getenv("LBBS_TEST_DB_USER");
	const char *password = getenv("LBBS_TEST_DB_PASSWORD");
	const char *database = getenv("LBBS_TEST_DB_DATABASE");
	BBS_user_priv priv;
	MYSQL *db;
	int favor = -1;

	(void)argc;
	(void)argv;

	if (host == NULL || user == NULL || password == NULL || database == NULL)
	{
		printf("SKIP: set LBBS_TEST_DB_HOST/USER/PASSWORD/DATABASE to run the user_priv DB tier\n");
		return 0;
	}

	if (log_begin("~test_user_priv_db.log", "~test_user_priv_db_error.log") < 0)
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
	if (create_temp_schema(db) != 0)
	{
		printf("SKIP: cannot create temporary tables (need CREATE TEMPORARY TABLES)\n");
		mysql_close(db);
		log_end();
		return 0;
	}

	CHECK(run_sql(db, "INSERT INTO user_list (UID, p_post, p_msg, verified) VALUES "
					  "(10, 1, 0, 1), (11, 1, 1, 0), (12, 1, 1, 1)") == 0,
		  "seed user_list");
	CHECK(run_sql(db, "INSERT INTO admin_config (AID, UID, begin_dt, end_dt, enable, major) VALUES "
					  "(1, 12, DATE_SUB(NOW(), INTERVAL 1 DAY), DATE_ADD(NOW(), INTERVAL 1 DAY), 1, 1),"
					  "(2, 10, DATE_SUB(NOW(), INTERVAL 2 DAY), DATE_SUB(NOW(), INTERVAL 1 DAY), 1, 1)") == 0,
		  "seed admin_config");
	CHECK(run_sql(db, "INSERT INTO section_class (CID, enable) VALUES (1, 1)") == 0,
		  "seed section_class");
	CHECK(run_sql(db, "INSERT INTO section_config (SID, CID, enable, exp_get, read_user_level, "
					  "write_user_level) VALUES "
					  "(101, 1, 1, 1, 0, 0), (102, 1, 1, 0, 0, 0),"
					  "(103, 1, 1, 1, 50, 0), (104, 1, 1, 1, 0, 50)") == 0,
		  "seed section_config");
	CHECK(run_sql(db, "INSERT INTO section_master (MID, SID, UID, begin_dt, end_dt, enable, major) VALUES "
					  "(1, 101, 10, DATE_SUB(NOW(), INTERVAL 1 DAY), DATE_ADD(NOW(), INTERVAL 1 DAY), 1, 0),"
					  "(2, 102, 10, DATE_SUB(NOW(), INTERVAL 1 DAY), DATE_ADD(NOW(), INTERVAL 1 DAY), 1, 1),"
					  "(3, 103, 10, DATE_SUB(NOW(), INTERVAL 1 DAY), DATE_ADD(NOW(), INTERVAL 1 DAY), 1, 0),"
					  "(4, 104, 10, DATE_SUB(NOW(), INTERVAL 1 DAY), DATE_ADD(NOW(), INTERVAL 1 DAY), 0, 1)") == 0,
		  "seed section_master");
	CHECK(run_sql(db, "INSERT INTO ban_user_list (BID, SID, UID, ban_dt, unban_dt, enable) VALUES "
					  "(1, 101, 10, DATE_SUB(NOW(), INTERVAL 1 DAY), DATE_ADD(NOW(), INTERVAL 1 DAY), 1),"
					  "(2, 104, 10, DATE_SUB(NOW(), INTERVAL 1 DAY), DATE_ADD(NOW(), INTERVAL 1 DAY), 0)") == 0,
		  "seed ban_user_list");
	CHECK(run_sql(db, "INSERT INTO section_favorite (ID, UID, SID) VALUES (1, 10, 102)") == 0,
		  "seed section_favorite");

	// Normal user: verified, can post but not message; active masters, expired admin,
	// section rules, active ban and favorite board
	memset(&priv, 0, sizeof(priv));
	CHECK(load_priv(db, &priv, 10) == 0, "load_priv(10) == 0");
	CHECK(priv.uid == 10, "priv uid");
	CHECK(priv.level == (P_USER | P_MAN_S | P_MAN_M), "user + section master levels");
	CHECK(checklevel(&priv, P_ADMIN_M) == 0, "expired admin not granted");
	CHECK(priv.g_priv == (S_DEFAULT | S_POST), "global privileges from user_list");
	CHECK(checkpriv(&priv, 101, S_MAN_S) == 1, "section 101 keeps S_MAN_S");
	CHECK(checkpriv(&priv, 101, S_POST) == 0, "ban clears S_POST on section 101");
	CHECK(getpriv(&priv, 101, &favor) == (S_MAN_S | S_LIST | S_GETEXP) && favor == 0,
		  "banned section keeps non-post privileges");
	CHECK(checkpriv(&priv, 102, S_MAN_M) == 1, "section 102 keeps S_MAN_M");
	CHECK(checkpriv(&priv, 102, S_GETEXP) == 0, "exp_get=0 clears S_GETEXP on section 102");
	CHECK(is_favor(&priv, 102) == 1 && is_favor(&priv, 101) == 0,
		  "section favorite flag loaded");
	CHECK(checkpriv(&priv, 103, S_MAN_S) == 1 && checkpriv(&priv, 103, S_LIST) == 0,
		  "high read level clears S_LIST but keeps S_MAN_S");
	CHECK(checkpriv(&priv, 104, S_POST) == 0 && checkpriv(&priv, 104, S_MAN_M) == 0,
		  "write level and disabled master affect section 104");

	// Unverified user has no p_post/p_msg from user_list
	memset(&priv, 0, sizeof(priv));
	CHECK(load_priv(db, &priv, 11) == 0, "load_priv(11) == 0");
	CHECK(priv.level == P_USER, "unverified user level");
	CHECK(priv.g_priv == S_DEFAULT, "unverified user has default global privileges");
	CHECK(checkpriv(&priv, 101, S_POST) == 0, "unverified user cannot post");
	CHECK(checkpriv(&priv, 102, S_GETEXP) == 0, "section exp_get applied to unverified user");

	// Active admin receives S_ALL and the admin level
	memset(&priv, 0, sizeof(priv));
	CHECK(load_priv(db, &priv, 12) == 0, "load_priv(12) == 0");
	CHECK(checklevel(&priv, P_ADMIN_M) == 1, "active major admin granted");
	CHECK(priv.level == (P_USER | P_ADMIN_M), "admin level value");
	CHECK(priv.g_priv == S_ALL, "active admin gets S_ALL");
	CHECK(checkpriv(&priv, 101, S_ALL) == 1, "admin has all privileges on sections");
	CHECK(is_favor(&priv, 102) == 0, "other user has no favorite flag");

	// More enabled sections than BBS_max_section: the list stops at the limit and logs the drop
	{
		char *sql = malloc(8192);
		size_t off;
		int i;
		int extra = BBS_max_section + 1;
		int accepted;

		CHECK(sql != NULL, "allocate section insert");
		if (sql != NULL)
		{
			off = (size_t)snprintf(sql, 8192,
								   "INSERT INTO section_config (SID, CID, enable, exp_get, read_user_level, "
								   "write_user_level) VALUES ");
			for (i = 0; i < extra; i++)
			{
				off += (size_t)snprintf(sql + off, 8192 - off, "%s(%d, 1, 1, 0, 0, 0)",
										(i == 0 ? "" : ","), 1000 + i);
			}
			CHECK(run_sql(db, sql) == 0, "seed extra sections");
			free(sql);
		}

		memset(&priv, 0, sizeof(priv));
		CHECK(load_priv(db, &priv, 13) == 0, "load_priv(13) with many sections == 0");
		accepted = 4 + extra;
		CHECK(priv.s_count == BBS_max_section, "section privilege list is capped at BBS_max_section");
		// Four original sections precede the extras; the last accepted extra is SID 1195
		CHECK(priv.s_count == BBS_max_section && priv.s_priv_list[BBS_max_section - 1].sid == 1195,
			  "the first 200 sections in SID order fill the list");
		CHECK(getpriv(&priv, 1195, &favor) == S_LIST, "accepted section keeps its computed privileges");
		CHECK(getpriv(&priv, 1200, &favor) == S_DEFAULT, "dropped section falls back to the global word");
		CHECK(accepted - BBS_max_section == 5, "five sections were dropped");
	}

	printf("user_priv_db: %d of %d checks passed\n", check_count - failed_count, check_count);

	mysql_close(db);
	log_end();
	if (failed_count == 0)
	{
		unlink("~test_user_priv_db.log");
		unlink("~test_user_priv_db_error.log");
	}

	return (failed_count == 0 ? 0 : 1);
}
