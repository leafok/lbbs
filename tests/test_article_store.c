/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * test_article_store
 *   - DB-backed differential checks for the shared post/reply transaction
 *
 * The tables are created as session-scoped TEMPORARY tables with the names the
 * store writes to, so the real schema is shadowed for this connection and
 * nothing outside the test session is touched. Without LBBS_TEST_DB_* the test
 * prints SKIP, which is what CI (no MySQL server) sees.
 *
 * Copyright (C) 2004-2026  Leaflet <leaflet@leafok.com>
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "article_store.h"
#include "database.h"
#include "log.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int check_count = 0;
static int failed_count = 0;

#define CHECK(cond, what)                                        \
	do                                                           \
	{                                                            \
		check_count++;                                           \
		if (!(cond))                                             \
		{                                                        \
			failed_count++;                                      \
			printf("FAIL: %s (line %d)\n", (what), __LINE__);    \
		}                                                        \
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

static long query_long(MYSQL *db, const char *sql)
{
	MYSQL_RES *rs;
	MYSQL_ROW row;
	long value = -1;

	if (mysql_query(db, sql) != 0 || (rs = mysql_store_result(db)) == NULL)
	{
		printf("SQL error: %s\n  [%s]\n", mysql_error(db), sql);
		return -1;
	}
	if ((row = mysql_fetch_row(rs)) != NULL && row[0] != NULL)
	{
		value = atol(row[0]);
	}
	mysql_free_result(rs);

	return value;
}

static int create_temp_schema(MYSQL *db)
{
	static const char *ddl[] = {
		"CREATE TEMPORARY TABLE bbs_content ("
		"  CID int NOT NULL AUTO_INCREMENT,"
		"  AID int NOT NULL DEFAULT 0,"
		"  content longtext,"
		"  PRIMARY KEY (CID)) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4",
		"CREATE TEMPORARY TABLE bbs ("
		"  AID int NOT NULL AUTO_INCREMENT,"
		"  SID smallint NOT NULL DEFAULT 0,"
		"  TID mediumint NOT NULL DEFAULT 0,"
		"  UID mediumint NOT NULL DEFAULT 0,"
		"  username varchar(20) DEFAULT NULL,"
		"  nickname varchar(20) DEFAULT NULL,"
		"  title varchar(80) DEFAULT NULL,"
		"  CID int NOT NULL DEFAULT 0,"
		"  transship tinyint unsigned NOT NULL DEFAULT 0,"
		"  sub_dt datetime DEFAULT NULL,"
		"  sub_ip varchar(45) DEFAULT NULL,"
		"  reply_note tinyint unsigned NOT NULL DEFAULT 1,"
		"  exp mediumint NOT NULL DEFAULT 0,"
		"  last_reply_dt datetime DEFAULT NULL,"
		"  last_reply_UID mediumint NOT NULL DEFAULT 0,"
		"  last_reply_username varchar(20) DEFAULT NULL,"
		"  last_reply_nickname varchar(20) DEFAULT NULL,"
		"  icon smallint DEFAULT NULL,"
		"  length mediumint NOT NULL DEFAULT 0,"
		"  visible tinyint(1) unsigned NOT NULL DEFAULT 1,"
		"  reply_count smallint NOT NULL DEFAULT 0,"
		"  PRIMARY KEY (AID), UNIQUE KEY CID (CID)) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4",
		"CREATE TEMPORARY TABLE bbs_article_op ("
		"  MID int NOT NULL AUTO_INCREMENT,"
		"  AID int NOT NULL DEFAULT 0,"
		"  UID mediumint NOT NULL DEFAULT 0,"
		"  type char(1) NOT NULL DEFAULT '',"
		"  op_dt datetime DEFAULT NULL,"
		"  op_ip varchar(45) DEFAULT NULL,"
		"  PRIMARY KEY (MID)) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4",
		"CREATE TEMPORARY TABLE bbs_msg ("
		"  MID int NOT NULL AUTO_INCREMENT,"
		"  fromUID mediumint NOT NULL DEFAULT 0,"
		"  toUID mediumint NOT NULL DEFAULT 0,"
		"  content longtext,"
		"  send_dt datetime DEFAULT NULL,"
		"  send_ip varchar(45) DEFAULT NULL,"
		"  PRIMARY KEY (MID)) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4",
		"CREATE TEMPORARY TABLE user_pubinfo ("
		"  UID mediumint NOT NULL,"
		"  exp mediumint NOT NULL DEFAULT 0,"
		"  PRIMARY KEY (UID)) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4",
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
	MYSQL *db;
	article_store_req req;
	article_store_res root;
	article_store_res reply;
	char sql[1024];
	char msg[512];

	(void)argc;
	(void)argv;

	if (host == NULL || user == NULL || password == NULL || database == NULL)
	{
		printf("SKIP: set LBBS_TEST_DB_HOST/USER/PASSWORD/DATABASE to run the DB tier\n");
		return 0;
	}

	if (log_begin("~test_article_store.log", "~test_article_store_error.log") < 0)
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

	CHECK(run_sql(db, "SET SESSION sql_mode = 'STRICT_TRANS_TABLES,STRICT_ALL_TABLES'") == 0,
		  "enable strict SQL mode");
	CHECK(run_sql(db, "INSERT INTO user_pubinfo (UID, exp) VALUES (1, 100), (2, 50)") == 0,
		  "seed user_pubinfo");

	// New topic by UID 2, with quote characters to exercise escaping end to end
	memset(&req, 0, sizeof(req));
	req.sid = 1;
	req.tid = 0;
	req.uid = 2;
	req.sys_id = 99;
	req.username = "u2";
	req.nickname = "O'Brien";
	req.title = "store <test>";
	req.content = "hello 'world' and \\ backslash";
	req.content_len = -1;
	req.transship = 1;
	req.sub_ip = "1.2.3.4";
	req.reply_note = 1;
	req.exp_snapshot = 50;
	req.icon = 1;
	req.exp_delta = 15;
	req.notify = 0;

	CHECK(article_store_write(db, &req, &root) == 0, "article_store_write(post) == 0");
	CHECK(root.aid > 0, "post aid assigned");
	CHECK(root.cid > 0, "post cid assigned");

	snprintf(sql, sizeof(sql), "SELECT content FROM bbs_content WHERE CID = %d", root.cid);
	CHECK(strcmp(query_str(db, sql), req.content) == 0, "content round-trips byte-exactly");

	snprintf(sql, sizeof(sql),
			 "SELECT CONCAT_WS('|', SID, TID, UID, username, nickname, title, transship, reply_note, exp) "
			 "FROM bbs WHERE AID = %d", root.aid);
	CHECK(strcmp(query_str(db, sql), "1|0|2|u2|O'Brien|store <test>|1|1|50") == 0,
		  "post row columns match the former INSERT");
	CHECK(query_long(db, "SELECT exp FROM user_pubinfo WHERE UID = 2") == 65, "post exp +15");
	snprintf(sql, sizeof(sql), "SELECT COUNT(*) FROM bbs_article_op WHERE AID = %d AND UID = 2 AND type = 'A'",
			 root.aid);
	CHECK(query_long(db, sql) == 1, "post op-log row is type 'A'");

	// Reply by UID 1 to the topic; parent_tid keeps the caller's raw TID (0)
	memset(&req, 0, sizeof(req));
	req.sid = 1;
	req.tid = root.aid;
	req.parent_tid = 0;
	req.parent_aid = root.aid;
	req.uid = 1;
	req.sys_id = 99;
	req.username = "u1";
	req.nickname = "reader";
	req.title = "Re: store <test>";
	req.content = "reply body";
	req.content_len = -1;
	req.transship = 0;
	req.sub_ip = "5.6.7.8";
	req.reply_note = 1;
	req.exp_snapshot = 100;
	req.icon = 1;
	req.exp_delta = 3;
	req.notify = 1;

	CHECK(article_store_write(db, &req, &reply) == 0, "article_store_write(reply) == 0");

	snprintf(sql, sizeof(sql), "SELECT TID FROM bbs WHERE AID = %d", reply.aid);
	CHECK(query_long(db, sql) == root.aid, "reply TID points at the root");
	snprintf(sql, sizeof(sql),
			 "SELECT CONCAT_WS('|', reply_count, last_reply_UID, last_reply_username, last_reply_nickname) "
			 "FROM bbs WHERE AID = %d", root.aid);
	CHECK(strcmp(query_str(db, sql), "1|1|u1|reader") == 0, "root counters updated");
	CHECK(query_long(db, "SELECT exp FROM user_pubinfo WHERE UID = 1") == 103, "reply exp +3");

	snprintf(sql, sizeof(sql),
			 "SELECT content FROM bbs_msg WHERE fromUID = 99 AND toUID = 2 ORDER BY MID DESC LIMIT 1");
	strncpy(msg, query_str(db, sql), sizeof(msg) - 1);
	msg[sizeof(msg) - 1] = '\0';
	CHECK(strstr(msg, "[article ") != NULL, "reply notification sent to the root author");
	snprintf(sql, sizeof(sql), "[article %d]", reply.aid);
	CHECK(strstr(msg, sql) != NULL, "notification points at the reply");

	// Field width boundary: truncate by UTF-8 character to the bbs column widths
	{
		char long_user[64];
		char long_nick[128];
		char long_title[512];
		article_store_res long_res;

		memset(long_user, 'u', 25);
		long_user[25] = '\0';
		for (int i = 0; i < 21; i++)
		{
			memcpy(long_nick + i * 3, "\xE4\xB8\xAD", 3);
		}
		long_nick[21 * 3] = '\0';
		for (int i = 0; i < 85; i++)
		{
			memcpy(long_title + i * 3, "\xE4\xB8\xAD", 3);
		}
		long_title[85 * 3] = '\0';

		memset(&req, 0, sizeof(req));
		req.sid = 1;
		req.tid = 0;
		req.uid = 2;
		req.sys_id = 99;
		req.username = long_user;
		req.nickname = long_nick;
		req.title = long_title;
		req.content = "long fields body";
		req.content_len = -1;
		req.transship = 1;
		req.sub_ip = "1.2.3.4";
		req.reply_note = 1;
		req.exp_snapshot = 65;
		req.icon = 1;
		req.exp_delta = 0;
		req.notify = 0;

		CHECK(article_store_write(db, &req, &long_res) == 0,
			  "article_store_write(long fields) == 0 under strict SQL");
		snprintf(sql, sizeof(sql),
				 "SELECT CONCAT(CHAR_LENGTH(username), '/', CHAR_LENGTH(nickname), '/', "
				 "CHAR_LENGTH(title), '/', LENGTH(title)) FROM bbs WHERE AID = %d", long_res.aid);
		CHECK(strcmp(query_str(db, sql), "20/20/80/240") == 0,
			  "long fields truncate by character to column widths");
	}

	printf("article_store: %d of %d checks passed\n", check_count - failed_count, check_count);

	db_stmt_forget(db);
	mysql_close(db);
	log_end();
	unlink("~test_article_store.log");
	unlink("~test_article_store_error.log");

	return (failed_count == 0 ? 0 : 1);
}
