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
 * Copyright (C) 2004-2005, 2025-2026  Ling YE <leaflet@leafok.com>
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
		"  attachment_count smallint NOT NULL DEFAULT 0,"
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
		"  type enum('private','reply','sysop','mention','like') NOT NULL,"
		"  subject varchar(80) NOT NULL DEFAULT '',"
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

static int drop_temp_schema(MYSQL *db)
{
	static const char *tables[] = {"bbs_content", "bbs", "bbs_article_op", "bbs_msg", "user_pubinfo", NULL};
	char sql[64];

	for (int i = 0; tables[i] != NULL; i++)
	{
		snprintf(sql, sizeof(sql), "DROP TEMPORARY TABLE IF EXISTS %s", tables[i]);
		if (run_sql(db, sql) != 0)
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

	// Guard arguments
	CHECK(article_store_write(NULL, &req, &reply) == -1, "NULL connection is rejected");
	CHECK(article_store_write(db, NULL, &reply) == -1, "NULL request is rejected");
	CHECK(article_store_write(db, &req, NULL) == -1, "NULL result is rejected");
	{
		article_store_req bad = req;

		bad.username = NULL;
		CHECK(article_store_write(db, &bad, &reply) == -1, "NULL username is rejected");
		bad = req;
		bad.nickname = NULL;
		CHECK(article_store_write(db, &bad, &reply) == -1, "NULL nickname is rejected");
		bad = req;
		bad.title = NULL;
		CHECK(article_store_write(db, &bad, &reply) == -1, "NULL title is rejected");
		bad = req;
		bad.content = NULL;
		CHECK(article_store_write(db, &bad, &reply) == -1, "NULL content is rejected");
		bad = req;
		bad.sub_ip = NULL;
		CHECK(article_store_write(db, &bad, &reply) == -1, "NULL submission IP is rejected");
	}

	// Explicit content length and an epoch submission time
	memset(&req, 0, sizeof(req));
	req.sid = 1;
	req.uid = 2;
	req.sys_id = 99;
	req.username = "u2";
	req.nickname = "u2nick";
	req.title = "Epoch post";
	req.content = "abcdef";
	req.content_len = 6;
	req.sub_ip = "1.2.3.4";
	req.sub_epoch = 1700000000;
	req.exp_delta = 0;
	req.notify = 1;
	CHECK(article_store_write(db, &req, &reply) == 0, "explicit content length and epoch post succeeds");
	snprintf(sql, sizeof(sql), "SELECT content FROM bbs_content WHERE CID = %d", reply.cid);
	CHECK(strcmp(query_str(db, sql), "abcdef") == 0, "explicit content length stores the text");
	snprintf(sql, sizeof(sql), "SELECT UNIX_TIMESTAMP(sub_dt) FROM bbs WHERE AID = %d", reply.aid);
	CHECK(query_long(db, sql) == 1700000000, "sub_epoch is written as the submission time");
	CHECK(query_long(db, "SELECT exp FROM user_pubinfo WHERE UID = 2") == 65, "exp_delta 0 leaves exp unchanged");
	CHECK(query_long(db, "SELECT COUNT(*) FROM bbs_msg") == 1, "notify on a new topic sends no message");

	// Notification excludes the author, invisible roots and reply_note=0 roots
	{
		long msg_before = query_long(db, "SELECT COUNT(*) FROM bbs_msg");
		article_store_req self_req = req;
		article_store_res r;

		self_req.uid = 2; // root author replying to self
		self_req.tid = root.aid;
		self_req.parent_tid = 0;
		self_req.parent_aid = root.aid;
		self_req.notify = 1;
		CHECK(article_store_write(db, &self_req, &r) == 0, "self reply succeeds");
		CHECK(query_long(db, "SELECT COUNT(*) FROM bbs_msg") == msg_before, "self reply notifies nobody");

		CHECK(run_sql(db, "UPDATE bbs SET reply_note = 0 WHERE AID = 1") == 0, "disable root reply notification");
		self_req.uid = 1;
		CHECK(article_store_write(db, &self_req, &r) == 0, "reply to muted root succeeds");
		CHECK(query_long(db, "SELECT COUNT(*) FROM bbs_msg") == msg_before, "muted root is not notified");
		CHECK(run_sql(db, "UPDATE bbs SET reply_note = 1, visible = 0 WHERE AID = 1") == 0, "hide the root");
		CHECK(article_store_write(db, &self_req, &r) == 0, "reply to hidden root succeeds");
		CHECK(query_long(db, "SELECT COUNT(*) FROM bbs_msg") == msg_before, "hidden root is not notified");
		CHECK(run_sql(db, "UPDATE bbs SET visible = 1 WHERE AID = 1") == 0, "restore root visibility");
	}

	// A reply to a reply notifies both distinct authors in the thread
	{
		article_store_req r3 = req;
		article_store_req r4 = req;
		article_store_res res3;
		article_store_res res4;

		r3.uid = 3;
		r3.username = "u3";
		r3.nickname = "u3nick";
		r3.title = "Re: u3 reply";
		r3.tid = root.aid;
		r3.parent_tid = 0;
		r3.parent_aid = root.aid;
		r3.reply_note = 1;
		r3.notify = 0;
		CHECK(article_store_write(db, &r3, &res3) == 0, "third author reply succeeds");
		r4.uid = 1;
		r4.username = "u1";
		r4.nickname = "reader";
		r4.title = "Re: Re: u3 reply";
		r4.tid = root.aid;
		r4.parent_tid = root.aid;
		r4.parent_aid = res3.aid;
		r4.reply_note = 1;
		r4.notify = 1;
		CHECK(article_store_write(db, &r4, &res4) == 0, "nested reply succeeds");
		snprintf(sql, sizeof(sql),
				 "SELECT COUNT(DISTINCT toUID) FROM bbs_msg WHERE toUID IN (2, 3) AND content LIKE '%%[article %d]%%'",
				 res4.aid);
		CHECK(query_long(db, sql) == 2, "both thread authors are notified once");
	}

	// Failure rollbacks at each table remove the whole transaction
	CHECK(drop_temp_schema(db) == 0, "drop temporary schema");
	{
		article_store_req missing = req;
		article_store_res res;

		CHECK(create_temp_schema(db) == 0 && run_sql(db, "INSERT INTO user_pubinfo (UID, exp) VALUES (1, 100), (2, 50)") == 0,
			  "recreate schema");
		CHECK(run_sql(db, "ALTER TABLE bbs_content DROP COLUMN content") == 0, "break content table");
		missing.content_len = -1;
		missing.sub_epoch = 0;
		res.aid = 99;
		res.cid = 99;
		CHECK(article_store_write(db, &missing, &res) == -1, "broken content table fails");
		CHECK(res.aid == 0 && res.cid == 0, "failed write clears result ids");

		CHECK(drop_temp_schema(db) == 0 && create_temp_schema(db) == 0 &&
				  run_sql(db, "INSERT INTO user_pubinfo (UID, exp) VALUES (1, 100), (2, 50)") == 0,
			  "recreate schema for notify failure");
		{
			article_store_req post = missing;
			article_store_res proot;
			article_store_req preply = missing;

			post.uid = 2;
			post.reply_note = 1;
			post.notify = 0;
			CHECK(article_store_write(db, &post, &proot) == 0, "seed root for rollback");
			CHECK(run_sql(db, "ALTER TABLE bbs_msg DROP COLUMN content") == 0, "break message table");
			preply.uid = 1;
			preply.tid = proot.aid;
			preply.parent_tid = 0;
			preply.parent_aid = proot.aid;
			preply.reply_note = 1;
			preply.notify = 1;
			preply.exp_delta = 3;
			CHECK(article_store_write(db, &preply, &res) == -1, "notify failure returns -1");
			CHECK(res.aid == 0 && res.cid == 0, "notify failure clears result ids");
			CHECK(query_long(db, "SELECT COUNT(*) FROM bbs") == 1, "notify failure rolls back the reply row");
			CHECK(query_long(db, "SELECT reply_count FROM bbs WHERE AID = 1") == 0, "notify failure rolls back counters");
			CHECK(query_long(db, "SELECT exp FROM user_pubinfo WHERE UID = 1") == 100, "notify failure rolls back exp");
			CHECK(query_long(db, "SELECT COUNT(*) FROM bbs_article_op") == 1, "notify failure rolls back the op log");
		}

		CHECK(drop_temp_schema(db) == 0 && create_temp_schema(db) == 0 &&
				  run_sql(db, "INSERT INTO user_pubinfo (UID, exp) VALUES (1, 100), (2, 50)") == 0,
			  "recreate schema for op log failure");
		CHECK(run_sql(db, "ALTER TABLE bbs_article_op DROP COLUMN type") == 0, "break op log table");
		{
			article_store_req post = missing;
			article_store_res proot;

			post.uid = 2;
			post.exp_delta = 15;
			post.notify = 0;
			CHECK(article_store_write(db, &post, &proot) == -1, "op log failure returns -1");
			CHECK(query_long(db, "SELECT COUNT(*) FROM bbs") == 0, "op log failure rolls back the article");
			CHECK(query_long(db, "SELECT COUNT(*) FROM bbs_content") == 0, "op log failure rolls back content");
			CHECK(query_long(db, "SELECT exp FROM user_pubinfo WHERE UID = 2") == 50, "op log failure rolls back exp");
		}
	}

	printf("article_store: %d of %d checks passed\n", check_count - failed_count, check_count);

	db_stmt_forget(db);
	mysql_close(db);
	log_end();
	unlink("~test_article_store.log");
	unlink("~test_article_store_error.log");

	return (failed_count == 0 ? 0 : 1);
}
