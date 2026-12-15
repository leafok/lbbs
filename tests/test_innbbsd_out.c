/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * test_innbbsd_out
 *   - drives the outbound tick against a scripted socketpair and session
 *     TEMPORARY tables (no real schema, no network)
 *
 * Copyright (C) 2003-2008, 2026  Leaflet <leaflet@leafok.com>
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "bbs.h"
#include "common.h"
#include "database.h"
#include "innbbsd.h"
#include "lml.h"
#include "log.h"
#include "trie_dict.h"
#include <arpa/inet.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

// Globals read by innbbsd.c and lml.c; bbs.c is deliberately not linked.
char BBS_id[BBS_id_max_len + 1] = "TESTBBS";
char BBS_name[BBS_name_max_len + 1] = "Test BBS";
char BBS_server[BBS_server_max_len + 1] = "bbs.example.com";
int BBS_sys_id = 1;
char NEWS_server[NEWS_server_max_len + 1] = "127.0.0.1";
in_port_t NEWS_port = 119;
in_port_t INND_port = 0;
int INND_uid = 2333;
int INND_interval = 60;
int INND_out_mode = 0;
int INND_timeout = 5;

volatile int SYS_server_exit = 0;
volatile int SYS_conf_reload = 0;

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

static MYSQL *db = NULL;

typedef struct
{
	int client;
	int server;
} SCRIPT;

static SCRIPT scripts[16];
static int script_count = 0;
static int script_index = 0;

static int hook_connect(const char *host, unsigned int port, void *ctx)
{
	(void)host;
	(void)port;
	(void)ctx;

	if (script_index >= script_count)
	{
		return -1;
	}
	return scripts[script_index++].client;
}

static int run_sql(const char *sql)
{
	if (mysql_query(db, sql) != 0)
	{
		printf("SQL error: %s\n  [%s]\n", mysql_error(db), sql);
		return -1;
	}
	return 0;
}

static long query_long(const char *sql)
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

static const char *query_str(const char *sql)
{
	static char value[8192];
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

static int create_temp_schema(void)
{
	static const char *ddl[] = {
		"CREATE TEMPORARY TABLE innd_state ("
		"  ID tinyint unsigned NOT NULL DEFAULT 1,"
		"  last_op_mid int unsigned NOT NULL DEFAULT 0,"
		"  last_run_dt datetime DEFAULT NULL,"
		"  last_error varchar(120) NOT NULL DEFAULT '',"
		"  PRIMARY KEY (ID))",
		"CREATE TEMPORARY TABLE innd_access ("
		"  ID smallint unsigned NOT NULL AUTO_INCREMENT,"
		"  ip varchar(45) NOT NULL DEFAULT '',"
		"  server varchar(50) NOT NULL DEFAULT '',"
		"  port smallint unsigned NOT NULL DEFAULT 0,"
		"  use_post tinyint unsigned NOT NULL DEFAULT 0,"
		"  use_ihave tinyint unsigned NOT NULL DEFAULT 0,"
		"  control tinyint unsigned NOT NULL DEFAULT 0,"
		"  ihave tinyint unsigned NOT NULL DEFAULT 0,"
		"  enable tinyint unsigned NOT NULL DEFAULT 1,"
		"  comment varchar(120) NOT NULL DEFAULT '',"
		"  PRIMARY KEY (ID), KEY ip (ip))",
		"CREATE TEMPORARY TABLE innd_conf ("
		"  ID int unsigned NOT NULL AUTO_INCREMENT,"
		"  newsgroup varchar(255) NOT NULL DEFAULT '',"
		"  server varchar(50) NOT NULL DEFAULT '',"
		"  SID smallint NOT NULL DEFAULT 0,"
		"  `in` tinyint unsigned NOT NULL DEFAULT 0,"
		"  `out` tinyint unsigned NOT NULL DEFAULT 0,"
		"  passive_mode tinyint unsigned NOT NULL DEFAULT 1,"
		"  cancel tinyint unsigned NOT NULL DEFAULT 0,"
		"  last_in_art_id int unsigned NOT NULL DEFAULT 0,"
		"  last_in_msg_id varchar(255) NOT NULL DEFAULT '',"
		"  last_in_dt datetime DEFAULT NULL,"
		"  PRIMARY KEY (ID))",
		"CREATE TEMPORARY TABLE innd_log ("
		"  ID int unsigned NOT NULL AUTO_INCREMENT,"
		"  msg_id varchar(255) NOT NULL DEFAULT '',"
		"  SID smallint NOT NULL DEFAULT 0,"
		"  server varchar(50) NOT NULL DEFAULT '',"
		"  AID int NOT NULL DEFAULT 0,"
		"  dir enum('I','O') NOT NULL DEFAULT 'I',"
		"  code smallint NOT NULL DEFAULT 0,"
		"  attempts tinyint unsigned NOT NULL DEFAULT 0,"
		"  dt datetime DEFAULT NULL,"
		"  PRIMARY KEY (ID), UNIQUE KEY server_msg (server, msg_id))",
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
		"  sub_ip varchar(45) DEFAULT NULL,"
		"  reply_note tinyint unsigned NOT NULL DEFAULT 1,"
		"  exp mediumint NOT NULL DEFAULT 0,"
		"  last_reply_dt datetime DEFAULT NULL,"
		"  last_reply_UID mediumint NOT NULL DEFAULT 0,"
		"  last_reply_username varchar(20) DEFAULT NULL,"
		"  last_reply_nickname varchar(20) DEFAULT NULL,"
		"  icon smallint DEFAULT NULL,"
		"  length mediumint NOT NULL DEFAULT 0,"
		"  reply_count smallint NOT NULL DEFAULT 0,"
		"  visible tinyint(1) unsigned NOT NULL DEFAULT 1,"
		"  m_del tinyint unsigned NOT NULL DEFAULT 0,"
		"  sub_dt datetime DEFAULT NULL,"
		"  PRIMARY KEY (AID), UNIQUE KEY CID (CID))",
		"CREATE TEMPORARY TABLE bbs_content ("
		"  CID int NOT NULL AUTO_INCREMENT,"
		"  AID int NOT NULL DEFAULT 0,"
		"  content longtext,"
		"  PRIMARY KEY (CID))",
		"CREATE TEMPORARY TABLE bbs_article_op ("
		"  MID int NOT NULL AUTO_INCREMENT,"
		"  AID int NOT NULL DEFAULT 0,"
		"  UID mediumint NOT NULL DEFAULT 0,"
		"  type char(1) NOT NULL DEFAULT '',"
		"  op_dt datetime DEFAULT NULL,"
		"  op_ip varchar(45) DEFAULT NULL,"
		"  PRIMARY KEY (MID))",
		NULL};

	for (int i = 0; ddl[i] != NULL; i++)
	{
		if (run_sql(ddl[i]) != 0)
		{
			return -1;
		}
	}
	return 0;
}

static int script_add(const char *responses)
{
	int sv[2];

	if (script_count >= (int)(sizeof(scripts) / sizeof(scripts[0])))
	{
		return -1;
	}
	if (socketpair(AF_UNIX, SOCK_STREAM, 0, sv) != 0)
	{
		return -1;
	}
	if (send(sv[1], responses, strlen(responses), 0) != (ssize_t)strlen(responses))
	{
		return -1;
	}
	scripts[script_count].client = sv[0];
	scripts[script_count].server = sv[1];
	script_count++;

	return 0;
}

static int collect_client_output(int index, char *buf, size_t cap)
{
	struct timeval tv = {1, 0};
	size_t off = 0;

	setsockopt(scripts[index].server, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
	buf[0] = '\0';
	for (;;)
	{
		ssize_t n = recv(scripts[index].server, buf + off, cap - 1 - off, 0);

		if (n <= 0)
		{
			break;
		}
		off += (size_t)n;
		buf[off] = '\0';
	}

	return (int)off;
}

static void script_reset(void)
{
	for (int i = 0; i < script_count; i++)
	{
		close(scripts[i].server);
	}
	script_count = 0;
	script_index = 0;
}

static void seed_article(long aid, int sid, int uid, const char *title, long cid,
						 const char *content)
{
	char sql[2048];

	snprintf(sql, sizeof(sql),
			 "INSERT INTO bbs (AID, SID, TID, UID, username, nickname, title, CID, "
			 "visible, sub_dt, sub_ip) VALUES (%ld, %d, 0, %d, 'alice', 'Alice', '%s', %ld, 1, "
			 "'2026-12-13 10:00:00', '1.2.3.4')", aid, sid, uid, title, cid);
	run_sql(sql);
	snprintf(sql, sizeof(sql),
			 "INSERT INTO bbs_content (CID, AID, content) VALUES (%ld, %ld, '%s')",
			 cid, aid, content);
	run_sql(sql);
}

int main(int argc, char *argv[])
{
	const char *host = getenv("LBBS_TEST_DB_HOST");
	const char *user = getenv("LBBS_TEST_DB_USER");
	const char *password = getenv("LBBS_TEST_DB_PASSWORD");
	const char *database = getenv("LBBS_TEST_DB_DATABASE");
	char out[16384];

	(void)argc;
	(void)argv;

	if (host == NULL || user == NULL || password == NULL || database == NULL)
	{
		printf("SKIP: set LBBS_TEST_DB_HOST/USER/PASSWORD/DATABASE to run the outbound tier\n");
		return 0;
	}

	if (log_begin("~test_innbbsd_out.log", "~test_innbbsd_out_error.log") < 0)
	{
		printf("log_begin() failed\n");
		return -1;
	}
	{
		FILE *fp = fopen("~test_innbbsd_out_trie.dat", "w");

		if (fp == NULL)
		{
			printf("cannot create trie shm placeholder\n");
			return -1;
		}
		fclose(fp);
		if (trie_dict_init("~test_innbbsd_out_trie.dat", TRIE_NODE_PER_POOL) < 0)
		{
			printf("trie_dict_init() failed\n");
			return -1;
		}
	}
	if (lml_init() < 0)
	{
		printf("lml_init() failed\n");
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
		lml_cleanup();
		log_end();
		return 0;
	}
	if (create_temp_schema() != 0)
	{
		printf("SKIP: cannot create temporary tables\n");
		mysql_close(db);
		lml_cleanup();
		log_end();
		return 0;
	}

	innbbsd_set_db(db);
	innbbsd_set_connect(hook_connect, NULL);

	CHECK(run_sql("INSERT INTO innd_conf (ID, newsgroup, SID, `in`, `out`) "
				  "VALUES (1, 'test.group', 7, 0, 1)") == 0,
		  "seed innd_conf");
	seed_article(100, 7, 1, "hello", 500, "line one\n.dot line\nline two");
	CHECK(run_sql("INSERT INTO bbs_article_op (MID, AID, UID, type) VALUES (10, 100, 1, 'A')") == 0,
		  "seed op A");

	// POST round: registration plus one successful article
	CHECK(script_add("200 hi\r\n200 reader\r\n340 go\r\n240 ok\r\n") == 0, "script POST");
	innbbsd_tick();
	collect_client_output(0, out, sizeof(out));
	CHECK(strstr(out, "POST\r\n") != NULL, "sent POST");
	CHECK(strstr(out, "Message-ID: <100.500@bbs.example.com>") != NULL, "Message-ID built");
	CHECK(strstr(out, "Newsgroups: test.group") != NULL, "Newsgroups header");
	CHECK(strstr(out, "Subject: hello") != NULL, "Subject header");
	CHECK(strstr(out, "From: alice@bbs.example.com (Alice)") != NULL, "From header");
	CHECK(strstr(out, "Path: TESTBBS!bbs.example.com") != NULL, "Path header");
	CHECK(strstr(out, "Organization: Test BBS") != NULL, "Organization header");
	CHECK(strstr(out, "X-Filename: 7/100") != NULL, "X-Filename header");
	CHECK(strstr(out, "※ 来源:．Test BBS bbs.example.com [FROM: 1.2.*]") != NULL,
		  "source signature with masked IP");
	CHECK(strstr(out, "line one") != NULL, "body present");
	CHECK(strstr(out, "\r\n..dot line\r\n") != NULL, "wire body dot-stuffed");
	CHECK(strstr(out, "\r\n.\r\n") != NULL, "terminator present");
	CHECK(query_long("SELECT COUNT(*) FROM innd_log WHERE msg_id = '<100.500@bbs.example.com>' "
					 "AND dir = 'O' AND code = 240 AND attempts = 0") == 1,
		  "post recorded as sent");
	CHECK(query_long("SELECT last_op_mid FROM innd_state WHERE ID = 1") == 10,
		  "watermark advanced to 10");

	// IHAVE round
	INND_out_mode = INND_out_mode_ihave;
	INND_interval = 0;
	seed_article(101, 7, 1, "second", 501, "second body");
	run_sql("INSERT INTO bbs_article_op (MID, AID, UID, type) VALUES (11, 101, 1, 'A')");
	CHECK(script_add("200\r\n203\r\n335\r\n235\r\n") == 0, "script IHAVE");
	innbbsd_tick();
	collect_client_output(1, out, sizeof(out));
	CHECK(strstr(out, "MODE STREAM\r\n") != NULL, "sent MODE STREAM");
	CHECK(strstr(out, "IHAVE <101.501@bbs.example.com>") != NULL, "sent IHAVE id");
	CHECK(query_long("SELECT code FROM innd_log WHERE msg_id = '<101.501@bbs.example.com>'") == 240,
		  "ihave recorded as sent");

	// Failing POST keeps the remote code and one attempt
	INND_out_mode = INND_out_mode_post;
	seed_article(102, 7, 1, "third", 502, "third");
	run_sql("INSERT INTO bbs_article_op (MID, AID, UID, type) VALUES (12, 102, 1, 'A')");
	CHECK(script_add("200\r\n200\r\n340\r\n440 no\r\n") == 0, "script failure");
	innbbsd_tick();
	collect_client_output(2, out, sizeof(out));
	CHECK(query_long("SELECT code FROM innd_log WHERE msg_id = '<102.502@bbs.example.com>'") == 440,
		  "remote rejection code kept");
	CHECK(query_long("SELECT attempts FROM innd_log WHERE msg_id = '<102.502@bbs.example.com>'") == 1,
		  "failure counts one attempt");

	// Exhausted rows are not fetched again
	run_sql("UPDATE innd_log SET attempts = 5 WHERE msg_id = '<102.502@bbs.example.com>'");
	{
		int before = script_count;
		innbbsd_tick();
		CHECK(script_count == before, "exhausted row needs no connection");
	}

	// Cancel registers only for an article we actually sent, then goes out
	run_sql("INSERT INTO bbs_article_op (MID, AID, UID, type) VALUES (13, 100, 1, 'D')");
	CHECK(script_add("200\r\n200\r\n340\r\n240\r\n") == 0, "script cancel");
	innbbsd_tick();
	collect_client_output(script_count - 1, out, sizeof(out));
	CHECK(strstr(out, "Control: cancel <100.500@bbs.example.com>") != NULL, "cancel control");
	CHECK(strstr(out, "Subject: cmsg cancel <100.500@bbs.example.com>") != NULL, "cancel subject");
	CHECK(strstr(out, "\r\n\r\ncancel <100.500@bbs.example.com>\r\n.\r\n") != NULL, "cancel body");
	CHECK(query_long("SELECT code FROM innd_log WHERE msg_id = '<cancel.100@bbs.example.com>'") == 240,
		  "cancel recorded");

	// Loop guard: an article attributed to the bridge itself is never sent
	seed_article(103, 7, 2333, "loop", 503, "loop");
	run_sql("INSERT INTO bbs_article_op (MID, AID, UID, type) VALUES (14, 103, 2333, 'A')");
	{
		int before = script_count;
		innbbsd_tick();
		CHECK(script_count == before, "self article needs no connection");
		CHECK(query_long("SELECT COUNT(*) FROM innd_log WHERE AID = 103") == 0,
			  "self article never queued");
		CHECK(query_long("SELECT last_op_mid FROM innd_state WHERE ID = 1") == 14,
			  "watermark still advances");
	}

	// Active pull: GROUP/HEAD/BODY for a passive_mode=0 group
	run_sql("INSERT INTO innd_conf (ID, newsgroup, SID, `in`, `out`, passive_mode, last_in_art_id) "
			"VALUES (2, 'pull.group', 8, 1, 0, 0, 9)");
	CHECK(script_add("200 hi\r\n200 reader\r\n211 2 10 11\r\n"
					 "221 10 <p1@x>\r\n"
					 "From: P User <p@example.com>\r\nNewsgroups: pull.group\r\n"
					 "Subject: pulled\r\nMessage-ID: <p1@x>\r\n"
					 "Path: news.example!other\r\nOrganization: Other BBS\r\n"
					 ".\r\n"
					 "222 10 <p1@x>\r\npulled body\r\n.\r\n"
					 "423 gone\r\n") == 0, "script pull");
	innbbsd_tick();
	collect_client_output(script_count - 1, out, sizeof(out));
	CHECK(strstr(out, "GROUP pull.group") != NULL, "sent GROUP");
	CHECK(strstr(out, "HEAD 10") != NULL && strstr(out, "BODY 10") != NULL, "sent HEAD/BODY");
	CHECK(query_long("SELECT COUNT(*) FROM bbs WHERE SID = 8 AND transship = 1 AND title = 'pulled'") == 1,
		  "pulled article stored");
	CHECK(strcmp(query_str("SELECT CONCAT(username, '/', nickname) FROM bbs WHERE title = 'pulled'"),
					 "p/P User") == 0,
		  "pulled From split");
	CHECK(query_long("SELECT COUNT(*) FROM innd_log WHERE msg_id = '<p1@x>' AND dir = 'I'") == 1,
		  "pulled article logged");
	CHECK(query_long("SELECT last_in_art_id FROM innd_conf WHERE ID = 2") == 11,
		  "pull watermark advanced past the missing number");

	// Cancel sweep for a passively fed group (innd_conf.cancel = 1)
	run_sql("INSERT INTO innd_log (msg_id, SID, AID, dir, code, attempts) "
			"VALUES ('<in1@x>', 7, 100, 'I', 0, 0)");
	run_sql("INSERT INTO innd_conf (ID, newsgroup, SID, `in`, `out`, cancel, passive_mode, "
			"last_in_art_id) VALUES (3, 'cancel.group', 7, 1, 0, 1, 1, 0)");
	CHECK(script_add("200 hi\r\n200 reader\r\n"
					 "211 0 0 0\r\n"
					 "211 2 5 6\r\n"
					 "221 5 <n5@x>\r\n"
					 "From: P <p@x>\r\nNewsgroups: cancel.group\r\nSubject: ordinary\r\n"
					 "Message-ID: <n5@x>\r\nPath: news.example!other\r\nOrganization: Other BBS\r\n"
					 ".\r\n"
					 "221 6 <c6@x>\r\n"
					 "From: mod <m@x>\r\nNewsgroups: cancel.group\r\n"
					 "Subject: cmsg cancel <in1@x>\r\nControl: cancel <in1@x>\r\n"
					 "Message-ID: <c6@x>\r\nPath: news.example!other\r\nOrganization: Other BBS\r\n"
					 ".\r\n"
					 "222 6 <c6@x>\r\ncancel body\r\n.\r\n") == 0,
			  "script cancel sweep");
	innbbsd_tick();
	collect_client_output(script_count - 1, out, sizeof(out));
	CHECK(strstr(out, "HEAD 5") != NULL && strstr(out, "HEAD 6") != NULL, "cancel sweep heads");
	CHECK(strstr(out, "BODY 5") == NULL, "non-cancel article is not fetched");
	CHECK(strstr(out, "BODY 6") != NULL, "cancel article body fetched");
	CHECK(query_long("SELECT COUNT(*) FROM bbs WHERE AID = 100 AND visible = 0") == 1,
		  "swept cancel hides the article");
	CHECK(query_long("SELECT COUNT(*) FROM bbs_article_op WHERE AID = 100 AND type = 'D'") >= 1,
		  "swept cancel leaves a tombstone");
	CHECK(query_long("SELECT last_in_art_id FROM innd_conf WHERE ID = 3") == 6,
		  "cancel sweep advances its watermark");

	// Multi-upstream: one article, two peers, one pending row per (server, article)
	run_sql("INSERT INTO innd_access (server, ip, port, use_post, use_ihave, enable) "
			"VALUES ('s1', '127.0.0.1', 119, 1, 0, 1)");
	run_sql("INSERT INTO innd_access (server, ip, port, use_post, use_ihave, enable) "
			"VALUES ('s2', '127.0.0.1', 119, 1, 0, 1)");
	run_sql("INSERT INTO innd_conf (ID, newsgroup, server, SID, `in`, `out`) "
			"VALUES (10, 's1.group', 's1', 9, 0, 1)");
	run_sql("INSERT INTO innd_conf (ID, newsgroup, server, SID, `in`, `out`) "
			"VALUES (11, 's2.group', 's2', 9, 0, 1)");
	seed_article(200, 9, 1, "multi", 600, "multi body");
	run_sql("INSERT INTO bbs_article_op (MID, AID, UID, type) VALUES (20, 200, 1, 'A')");
	CHECK(script_add("200\r\n200\r\n340\r\n240\r\n") == 0, "script multi A");
	CHECK(script_add("200\r\n200\r\n340\r\n240\r\n") == 0, "script multi B");
	innbbsd_tick();
	collect_client_output(script_count - 2, out, sizeof(out));
	CHECK(strstr(out, "Newsgroups: s1.group") != NULL, "first peer gets its group");
	collect_client_output(script_count - 1, out, sizeof(out));
	CHECK(strstr(out, "Newsgroups: s2.group") != NULL, "second peer gets its group");
	CHECK(query_long("SELECT COUNT(*) FROM innd_log WHERE msg_id = '<200.600@bbs.example.com>' "
					 "AND dir = 'O' AND code = 240") == 2,
		  "one pending row per upstream, same Message-ID");
	CHECK(query_long("SELECT COUNT(DISTINCT server) FROM innd_log "
					 "WHERE msg_id = '<200.600@bbs.example.com>'") == 2,
		  "both server names recorded");

	script_reset();
	printf("innbbsd_out: %d of %d checks passed\n", check_count - failed_count, check_count);
	(void)query_str;

	db_stmt_forget(db);
	mysql_close(db);
	lml_cleanup();
	trie_dict_cleanup();
	log_end();
	if (failed_count == 0)
	{
		unlink("~test_innbbsd_out.log");
		unlink("~test_innbbsd_out_error.log");
		unlink("~test_innbbsd_out_trie.dat");
	}

	return (failed_count == 0 ? 0 : 1);
}
