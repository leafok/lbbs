/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * test_article_op_db
 *   - DB-tier tester for article_excerption_set()
 *
 * Copyright (C) 2004-2005, 2025-2026  Ling YE <leaflet@leafok.com>
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "article_op.h"
#include "bbs.h"
#include "common.h"
#include "database.h"
#include "io.h"
#include "log.h"
#include "lru_cache.h"
#include "screen.h"
#include "section_list.h"
#include "user_priv.h"
#include <mysql.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static MYSQL *test_db = NULL;

#define db_open() test_db
#define mysql_close(conn) ((void)(conn))
#include <article_op.c>
#undef db_open
#undef mysql_close

// scripted loader watermark and the screen stubs article_op.c references
static int g_watermark = 0;

int section_list_last_article_op_log_mid(void)
{
	return g_watermark;
}

void clearscr(void)
{
}

void moveto(int row, int col)
{
	(void)row;
	(void)col;
}

int prints(const char *format, ...)
{
	(void)format;

	return 0;
}

int press_any_key(void)
{
	return 0;
}

char hostaddr_client[IP_ADDR_LEN] = "127.0.0.1";
char BBS_server[BBS_server_max_len + 1] = "test.example";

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

static void reset_schema(MYSQL *db)
{
	CHECK(run_sql(db, "DROP TEMPORARY TABLE IF EXISTS bbs") == 0, "drop temp bbs");
	CHECK(run_sql(db, "CREATE TEMPORARY TABLE bbs ("
					  "AID int NOT NULL PRIMARY KEY, SID smallint NOT NULL DEFAULT 0, UID mediumint NOT NULL DEFAULT 0, "
					  "TID mediumint NOT NULL DEFAULT 0, transship tinyint unsigned NOT NULL DEFAULT 0, "
					  "excerption tinyint unsigned NOT NULL DEFAULT 0, gen_ex tinyint unsigned NOT NULL DEFAULT 0, "
					  "`static` tinyint unsigned NOT NULL DEFAULT 0, visible tinyint unsigned NOT NULL DEFAULT 1, "
					  "attachment_count smallint NOT NULL DEFAULT 0"
					  ") ENGINE=InnoDB") == 0,
		  "create temp bbs");
	CHECK(run_sql(db, "DROP TEMPORARY TABLE IF EXISTS bbs_article_op") == 0, "drop temp bbs_article_op");
	CHECK(run_sql(db, "CREATE TEMPORARY TABLE bbs_article_op ("
					  "MID int NOT NULL AUTO_INCREMENT PRIMARY KEY, AID int NOT NULL DEFAULT 0, "
					  "UID mediumint NOT NULL DEFAULT 0, type char(1) NOT NULL DEFAULT '', "
					  "op_dt datetime DEFAULT NULL, op_ip varchar(45) DEFAULT NULL"
					  ") ENGINE=InnoDB") == 0,
		  "create temp bbs_article_op");
	CHECK(run_sql(db, "DROP TEMPORARY TABLE IF EXISTS upload_file") == 0, "drop temp upload_file");
	CHECK(run_sql(db, "CREATE TEMPORARY TABLE upload_file ("
					  "AID mediumint NOT NULL, ref_AID mediumint NOT NULL DEFAULT 0, "
					  "UID mediumint NOT NULL DEFAULT 0, deleted tinyint unsigned NOT NULL DEFAULT 0"
					  ") ENGINE=InnoDB") == 0,
		  "create temp upload_file");
	CHECK(run_sql(db, "DROP TEMPORARY TABLE IF EXISTS ex_file") == 0, "drop temp ex_file");
	CHECK(run_sql(db, "CREATE TEMPORARY TABLE ex_file (AID int NOT NULL DEFAULT 0, FID smallint NOT NULL DEFAULT 0) "
					  "ENGINE=InnoDB") == 0,
		  "create temp ex_file");
	CHECK(run_sql(db, "DROP TEMPORARY TABLE IF EXISTS user_pubinfo") == 0, "drop temp user_pubinfo");
	CHECK(run_sql(db, "CREATE TEMPORARY TABLE user_pubinfo ("
					  "UID mediumint NOT NULL PRIMARY KEY, exp mediumint NOT NULL DEFAULT 0"
					  ") ENGINE=InnoDB") == 0,
		  "create temp user_pubinfo");
}

int main(int argc, char *argv[])
{
	const char *host = getenv("LBBS_TEST_DB_HOST");
	const char *user = getenv("LBBS_TEST_DB_USER");
	const char *password = getenv("LBBS_TEST_DB_PASSWORD");
	const char *database = getenv("LBBS_TEST_DB_DATABASE");
	SECTION_LIST section;
	MYSQL *db;

	(void)argc;
	(void)argv;

	if (host == NULL || user == NULL || password == NULL || database == NULL)
	{
		printf("SKIP: set LBBS_TEST_DB_HOST/USER/PASSWORD/DATABASE to run the DB tier\n");
		return 0;
	}

	if (log_begin("~test_article_op_db.log", "~test_article_op_db_error.log") < 0)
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

	if ((db = mysql_init(NULL)) == NULL)
	{
		printf("mysql_init() failed\n");
		log_end();
		return -1;
	}
	if (mysql_real_connect(db, host, user, password, database, 0, NULL, 0) == NULL)
	{
		printf("SKIP: cannot connect: %s\n", mysql_error(db));
		mysql_close(db);
		log_end();
		return 0;
	}
	(void)mysql_set_character_set(db, "utf8mb4");
	test_db = db;

	reset_schema(db);

	// Actor uid 7 may set excerption everywhere except section 2
	memset(&BBS_priv, 0, sizeof(BBS_priv));
	BBS_priv.uid = 7;
	setpriv(&BBS_priv, 0, S_ALL, 0);
	setpriv(&BBS_priv, 2, S_LIST, 0);

	memset(&section, 0, sizeof(section));
	section.sid = 1;

	CHECK(run_sql(db, "INSERT INTO user_pubinfo (UID, exp) VALUES (10, 100)") == 0, "seed author exp");
	CHECK(run_sql(db, "INSERT INTO bbs (AID, SID, UID, TID, transship, excerption, gen_ex, `static`, visible) VALUES "
					  "(100, 1, 10, 0, 0, 0, 1, 1, 1),"
					  "(101, 1, 10, 100, 1, 1, 0, 0, 1),"
					  "(102, 1, 10, 0, 1, 0, 0, 0, 1),"
					  "(103, 2, 10, 0, 0, 0, 0, 0, 1),"
					  "(104, 1, 10, 0, 0, 1, 0, 0, 1),"
					  "(105, 1, 10, 0, 0, 0, 1, 1, 1)") == 0,
		  "seed articles");
	CHECK(run_sql(db, "INSERT INTO upload_file (AID, ref_AID, UID, deleted) VALUES "
					  "(1, 100, 10, 0), (2, 100, 10, 1), (3, 101, 10, 0)") == 0,
		  "seed upload_file");
	CHECK(run_sql(db, "INSERT INTO ex_file (AID, FID) VALUES (100, 1), (101, 2)") == 0, "seed ex_file");

	printf("Testing #1: errors and guards ...\n");
	CHECK(article_excerption_set(NULL, 100, 1) == -1, "NULL section is rejected");
	CHECK(article_excerption_set(&section, 999, 1) == -2, "missing article is rejected");
	section.sid = 2;
	CHECK(article_excerption_set(&section, 100, 1) == -2, "section mismatch is rejected");
	section.sid = 1;
	CHECK(query_long(db, "SELECT excerption FROM bbs WHERE AID = 100") == 0, "no flag changed on rejected calls");
	CHECK(query_long(db, "SELECT COUNT(*) FROM bbs_article_op") == 0, "no op logged on rejected calls");
	CHECK(query_long(db, "SELECT exp FROM user_pubinfo WHERE UID = 10") == 100, "exp unchanged on rejected calls");

	printf("Testing #2: set excerption on a root article ...\n");
	g_watermark = 0;
	CHECK(article_excerption_set(&section, 100, 2) == 1, "setting a non-zero value succeeds");
	CHECK(query_long(db, "SELECT excerption FROM bbs WHERE AID = 100") == 1, "flag stored as 1");
	CHECK(query_long(db, "SELECT gen_ex FROM bbs WHERE AID = 100") == 1, "gen_ex kept when setting");
	CHECK(query_long(db, "SELECT `static` FROM bbs WHERE AID = 100") == 1, "static kept when setting");
	CHECK(query_long(db, "SELECT UID FROM upload_file WHERE AID = 1") == 0, "live attachment handed to system");
	CHECK(query_long(db, "SELECT UID FROM upload_file WHERE AID = 2") == 10, "deleted attachment untouched");
	CHECK(query_long(db, "SELECT exp FROM user_pubinfo WHERE UID = 10") == 150, "root excerption grants 50 exp");
	CHECK(query_long(db, "SELECT COUNT(*) FROM bbs_article_op WHERE AID = 100 AND UID = 7 AND type = 'E' "
						 "AND op_ip = '127.0.0.1'") == 1,
		  "op log records an E operation");
	CHECK(query_long(db, "SELECT COUNT(*) FROM ex_file WHERE AID = 100") == 1, "ex_file kept when setting");
	CHECK(article_excerption_of(&(ARTICLE){.aid = 100, .excerption = 0}) == 1, "cached view shows the new flag");

	// The loader has not replayed yet: the stale shared-memory copy is hidden by the cache
	g_watermark = 1;
	CHECK(article_excerption_of(&(ARTICLE){.aid = 100, .excerption = 0}) == 0, "replayed entry falls back to shared flag");

	printf("Testing #3: setting an already-set flag ...\n");
	CHECK(article_excerption_set(&section, 100, 1) == 1, "idempotent set succeeds");
	CHECK(query_long(db, "SELECT COUNT(*) FROM bbs_article_op WHERE AID = 100") == 1, "no second op logged");
	CHECK(query_long(db, "SELECT exp FROM user_pubinfo WHERE UID = 10") == 150, "exp unchanged");
	CHECK(query_long(db, "SELECT UID FROM upload_file WHERE AID = 1") == 0, "attachment unchanged");

	printf("Testing #4: unset excerption on a root article ...\n");
	g_watermark = 1;
	CHECK(article_excerption_set(&section, 100, 0) == 1, "unset succeeds");
	CHECK(query_long(db, "SELECT excerption FROM bbs WHERE AID = 100") == 0, "flag cleared");
	CHECK(query_long(db, "SELECT gen_ex FROM bbs WHERE AID = 100") == 0, "gen_ex cleared on unset");
	CHECK(query_long(db, "SELECT `static` FROM bbs WHERE AID = 100") == 0, "static cleared on unset");
	CHECK(query_long(db, "SELECT COUNT(*) FROM ex_file WHERE AID = 100") == 0, "head ex_file removed on unset");
	CHECK(query_long(db, "SELECT UID FROM upload_file WHERE AID = 1") == 10, "attachment returned to the author");
	CHECK(query_long(db, "SELECT exp FROM user_pubinfo WHERE UID = 10") == 100, "unset takes back 50 exp");
	CHECK(query_long(db, "SELECT COUNT(*) FROM bbs_article_op WHERE AID = 100 AND type = 'O'") == 1,
		  "op log records an O operation");
	CHECK(article_excerption_of(&(ARTICLE){.aid = 100, .excerption = 0}) == 0, "cached view shows the cleared flag");

	printf("Testing #5: reply and transshipment exp rules ...\n");
	CHECK(article_excerption_set(&section, 101, 0) == 1, "unset on a reply succeeds");
	CHECK(query_long(db, "SELECT exp FROM user_pubinfo WHERE UID = 10") == 90, "reply unset takes back 10 exp");
	CHECK(query_long(db, "SELECT COUNT(*) FROM ex_file WHERE AID = 101") == 1, "reply unset keeps ex_file");
	CHECK(query_long(db, "SELECT UID FROM upload_file WHERE AID = 3") == 10, "reply attachment returned");
	CHECK(query_long(db, "SELECT gen_ex FROM bbs WHERE AID = 101") == 0, "reply gen_ex stays clear");
	CHECK(article_excerption_set(&section, 102, 1) == 1, "set on a transshipped root succeeds");
	CHECK(query_long(db, "SELECT exp FROM user_pubinfo WHERE UID = 10") == 110, "transshipped root grants 20 exp");

	printf("Testing #6: section without S_GETEXP ...\n");
	section.sid = 2;
	CHECK(article_excerption_set(&section, 103, 1) == 1, "set without S_GETEXP succeeds");
	CHECK(query_long(db, "SELECT excerption FROM bbs WHERE AID = 103") == 1, "flag still updated");
	CHECK(query_long(db, "SELECT exp FROM user_pubinfo WHERE UID = 10") == 110, "exp not changed without S_GETEXP");
	CHECK(query_long(db, "SELECT COUNT(*) FROM bbs_article_op WHERE AID = 103 AND type = 'E'") == 1,
		  "op still logged without S_GETEXP");
	section.sid = 1;

	printf("Testing #7: already-set flag with no watermark ...\n");
	g_watermark = -1;
	CHECK(article_excerption_set(&section, 104, 1) == 1, "already-set article succeeds");
	CHECK(query_long(db, "SELECT COUNT(*) FROM bbs_article_op WHERE AID = 104") == 0, "no op logged for unchanged flag");
	CHECK(article_excerption_of(&(ARTICLE){.aid = 104, .excerption = 1}) == 1, "shared flag remains the view");
	g_watermark = 0;
	CHECK(article_excerption_set(&section, 105, 0) == 1, "already-clear article succeeds");
	CHECK(query_long(db, "SELECT gen_ex FROM bbs WHERE AID = 105") == 1, "gen_ex retained when flag already clear");
	CHECK(query_long(db, "SELECT `static` FROM bbs WHERE AID = 105") == 1, "static retained when flag already clear");
	CHECK(query_long(db, "SELECT COUNT(*) FROM bbs_article_op WHERE AID = 105") == 0, "no op logged when already clear");

	printf("Testing #8: database failures ...\n");
	test_db = NULL;
	CHECK(article_excerption_set(&section, 105, 1) == -1, "missing connection returns -1");
	test_db = db;

	CHECK(run_sql(db, "DROP TEMPORARY TABLE upload_file") == 0, "drop upload_file to force update error");
	CHECK(article_excerption_set(&section, 105, 1) == -2, "SQL failure propagates as -2");
	CHECK(run_sql(db, "ROLLBACK") == 0, "rollback failed upload_file transaction");

	printf("Testing #9: more database failures ...\n");
	reset_schema(db);
	CHECK(run_sql(db, "DROP TEMPORARY TABLE bbs") == 0, "drop bbs to force article query error");
	CHECK(article_excerption_set(&section, 100, 1) == -2, "missing bbs table returns -2");

	reset_schema(db);
	CHECK(run_sql(db, "INSERT INTO user_pubinfo (UID, exp) VALUES (10, 100)") == 0, "seed author exp again");
	CHECK(run_sql(db, "INSERT INTO bbs (AID, SID, UID, TID, transship, excerption, gen_ex, `static`, visible) "
					  "VALUES (100, 1, 10, 0, 0, 1, 0, 0, 1)") == 0,
		  "seed excerpted root article");
	CHECK(run_sql(db, "DROP TEMPORARY TABLE ex_file") == 0, "drop ex_file to force delete error");
	CHECK(article_excerption_set(&section, 100, 0) == -2, "missing ex_file table returns -2");
	CHECK(run_sql(db, "ROLLBACK") == 0, "rollback failed ex_file transaction");

	reset_schema(db);
	CHECK(run_sql(db, "INSERT INTO bbs (AID, SID, UID, TID, transship, excerption, gen_ex, `static`, visible) "
					  "VALUES (100, 1, 10, 0, 0, 1, 0, 0, 1)") == 0,
		  "seed article for exp failure");
	CHECK(run_sql(db, "DROP TEMPORARY TABLE user_pubinfo") == 0, "drop user_pubinfo to force exp error");
	CHECK(article_excerption_set(&section, 100, 0) == -2, "missing user_pubinfo table returns -2");
	CHECK(run_sql(db, "ROLLBACK") == 0, "rollback failed exp transaction");

	reset_schema(db);
	CHECK(run_sql(db, "INSERT INTO user_pubinfo (UID, exp) VALUES (10, 100)") == 0, "seed author exp for log error");
	CHECK(run_sql(db, "INSERT INTO bbs (AID, SID, UID, TID, transship, excerption, gen_ex, `static`, visible) "
					  "VALUES (100, 1, 10, 0, 0, 0, 0, 0, 1)") == 0,
		  "seed article for op-log error");
	CHECK(run_sql(db, "DROP TEMPORARY TABLE bbs_article_op") == 0, "drop bbs_article_op to force insert error");
	CHECK(article_excerption_set(&section, 100, 1) == -2, "missing bbs_article_op table returns -2");
	CHECK(run_sql(db, "ROLLBACK") == 0, "rollback failed log transaction");

	if (p_article_excerption_cache != NULL)
	{
		lru_cache_destroy(p_article_excerption_cache);
		p_article_excerption_cache = NULL;
	}
	mysql_close(db);

	printf("article_op_db: %d of %d checks passed\n", check_count - failed_count, check_count);

	log_end();
	unlink("~test_article_op_db.log");
	unlink("~test_article_op_db_error.log");

	return (failed_count == 0 ? 0 : 1);
}
