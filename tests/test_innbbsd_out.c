/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * test_innbbsd_out
 *   - drives the outbound tick against a scripted socketpair and session
 *     TEMPORARY tables (no real schema, no network)
 *
 * Copyright (C) 2003-2008, 2026-2027  Ling YE <leaflet@leafok.com>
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

static SCRIPT scripts[32];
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
		"  attachment_count smallint NOT NULL DEFAULT 0,"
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

static int script_add_fin(const char *responses)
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
	if (responses[0] != '\0' &&
		send(sv[1], responses, strlen(responses), 0) != (ssize_t)strlen(responses))
	{
		close(sv[0]);
		close(sv[1]);
		return -1;
	}
	if (shutdown(sv[1], SHUT_WR) != 0)
	{
		close(sv[0]);
		close(sv[1]);
		return -1;
	}
	scripts[script_count].client = sv[0];
	scripts[script_count].server = sv[1];
	script_count++;

	return 0;
}

static int script_add_timeout(void)
{
	int sv[2];
	struct timeval tv = {1, 0};

	if (script_count >= (int)(sizeof(scripts) / sizeof(scripts[0])))
	{
		return -1;
	}
	if (socketpair(AF_UNIX, SOCK_STREAM, 0, sv) != 0)
	{
		return -1;
	}
	setsockopt(sv[0], SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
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

	// Active pull failures leave the watermark and store untouched
	run_sql("INSERT INTO innd_conf (ID, newsgroup, SID, `in`, `out`, passive_mode, last_in_art_id) "
			"VALUES (4, 'pull.eof', 14, 1, 0, 0, 5)");

	// EOF mid-HEAD
	CHECK(script_add_fin("200 hi\r\n200 reader\r\n211 0 0 0\r\n211 2 6 7\r\n"
						 "221 6 <peof@x>\r\n"
						 "From: P <p@example.com>\r\nNewsgroups: pull.eof\r\nSubject: eof\r\n"
						 "Message-ID: <peof@x>\r\nPath: news.example!other\r\nOrganization: Other BBS\r\n"
						 "\r\n") == 0,
		  "script pull HEAD EOF");
	innbbsd_tick();
	CHECK(query_long("SELECT last_in_art_id FROM innd_conf WHERE ID = 4") == 5,
		  "pull HEAD EOF keeps watermark");
	CHECK(query_long("SELECT COUNT(*) FROM bbs WHERE SID = 14") == 0,
		  "pull HEAD EOF stores nothing");

	// Non-211 GROUP response
	CHECK(script_add("200 hi\r\n200 reader\r\n211 0 0 0\r\n500 group failed\r\n211 0 0 0\r\n") == 0,
		  "script pull bad GROUP");
	innbbsd_tick();
	CHECK(query_long("SELECT last_in_art_id FROM innd_conf WHERE ID = 4") == 5,
		  "pull bad GROUP keeps watermark");
	CHECK(query_long("SELECT COUNT(*) FROM bbs WHERE SID = 14") == 0,
		  "pull bad GROUP stores nothing");

	// EOF mid-BODY after a complete HEAD
	CHECK(script_add_fin("200 hi\r\n200 reader\r\n211 0 0 0\r\n211 2 6 7\r\n"
						 "221 6 <pbeof@x>\r\n"
						 "From: P <p@example.com>\r\nNewsgroups: pull.eof\r\nSubject: body eof\r\n"
						 "Message-ID: <pbeof@x>\r\nPath: news.example!other\r\nOrganization: Other BBS\r\n"
						 ".\r\n"
						 "222 6 <pbeof@x>\r\npartial body") == 0,
		  "script pull BODY EOF");
	innbbsd_tick();
	CHECK(query_long("SELECT last_in_art_id FROM innd_conf WHERE ID = 4") == 5,
		  "pull BODY EOF keeps watermark");
	CHECK(query_long("SELECT COUNT(*) FROM bbs WHERE SID = 14") == 0,
		  "pull BODY EOF stores nothing");

	// Active pull recovers after the database is temporarily unavailable
	{
		char saved_user[sizeof(DB_username)];
		char saved_pass[sizeof(DB_password)];
		char saved_db[sizeof(DB_database)];
		int before = script_count;

		strncpy(saved_user, DB_username, sizeof(saved_user) - 1);
		saved_user[sizeof(saved_user) - 1] = '\0';
		strncpy(saved_pass, DB_password, sizeof(saved_pass) - 1);
		saved_pass[sizeof(saved_pass) - 1] = '\0';
		strncpy(saved_db, DB_database, sizeof(saved_db) - 1);
		saved_db[sizeof(saved_db) - 1] = '\0';

		innbbsd_set_db(NULL);
		strncpy(DB_username, "no_such_user_cli", sizeof(DB_username) - 1);
		DB_username[sizeof(DB_username) - 1] = '\0';
		strncpy(DB_password, "bad", sizeof(DB_password) - 1);
		DB_password[sizeof(DB_password) - 1] = '\0';
		strncpy(DB_database, "no_such_db_cli", sizeof(DB_database) - 1);
		DB_database[sizeof(DB_database) - 1] = '\0';
		innbbsd_tick();
		CHECK(script_count == before, "pull DB outage needs no connection");
		CHECK(query_long("SELECT last_in_art_id FROM innd_conf WHERE ID = 4") == 5,
			  "pull DB outage keeps watermark");

		strncpy(DB_username, saved_user, sizeof(DB_username) - 1);
		DB_username[sizeof(DB_username) - 1] = '\0';
		strncpy(DB_password, saved_pass, sizeof(DB_password) - 1);
		DB_password[sizeof(DB_password) - 1] = '\0';
		strncpy(DB_database, saved_db, sizeof(DB_database) - 1);
		DB_database[sizeof(DB_database) - 1] = '\0';
		innbbsd_set_db(db);

		CHECK(script_add("200 hi\r\n200 reader\r\n211 0 0 0\r\n211 2 6 6\r\n"
						 "221 6 <pdbpull@x>\r\n"
						 "From: P <p@example.com>\r\nNewsgroups: pull.eof\r\nSubject: db outage pull\r\n"
						 "Message-ID: <pdbpull@x>\r\nPath: news.example!other\r\nOrganization: Other BBS\r\n"
						 ".\r\n"
						 "222 6 <pdbpull@x>\r\nbody after outage\r\n.\r\n"
						 "211 0 0 0\r\n") == 0,
			  "script pull after DB recovery");
		innbbsd_tick();
		collect_client_output(script_count - 1, out, sizeof(out));
		CHECK(query_long("SELECT last_in_art_id FROM innd_conf WHERE ID = 4") == 6,
			  "pull advances after DB recovery");
		CHECK(query_long("SELECT COUNT(*) FROM bbs WHERE SID = 14 AND title = 'db outage pull'") == 1,
			  "pulled article stored after DB recovery");
	}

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

	// Connection failure increments attempts, and a later round recovers
	{
		int before = script_count;

		seed_article(202, 7, 1, "connect fail", 602, "connect fail body");
		run_sql("INSERT INTO bbs_article_op (MID, AID, UID, type) VALUES (22, 202, 1, 'A')");
		innbbsd_tick();
		CHECK(script_count == before, "connect failure uses no scripted socket");
		CHECK(query_long("SELECT attempts FROM innd_log "
						 "WHERE msg_id = '<202.602@bbs.example.com>'") == 1,
			  "connect failure counts one attempt");
		CHECK(query_long("SELECT code FROM innd_log "
						 "WHERE msg_id = '<202.602@bbs.example.com>'") == 0,
			  "connect failure keeps code 0");
		CHECK(script_add("200\r\n200\r\n340\r\n240\r\n") == 0, "script connect retry");
		innbbsd_tick();
		collect_client_output(script_count - 1, out, sizeof(out));
		CHECK(query_long("SELECT code FROM innd_log "
						 "WHERE msg_id = '<202.602@bbs.example.com>'") == 240,
			  "later round sends after connect failure");
		CHECK(query_long("SELECT attempts FROM innd_log "
						 "WHERE msg_id = '<202.602@bbs.example.com>'") == 1,
			  "success does not reset attempts");
	}

	// EOF and malformed greeting fail immediately without crashing
	{
		seed_article(203, 7, 1, "greet eof", 603, "eof body");
		run_sql("INSERT INTO bbs_article_op (MID, AID, UID, type) VALUES (23, 203, 1, 'A')");
		CHECK(script_add_fin("") == 0, "script greeting EOF");
		innbbsd_tick();
		CHECK(query_long("SELECT attempts FROM innd_log "
						 "WHERE msg_id = '<203.603@bbs.example.com>'") == 1,
			  "greeting EOF counts one attempt");
		CHECK(query_long("SELECT code FROM innd_log "
						 "WHERE msg_id = '<203.603@bbs.example.com>'") == 0,
			  "greeting EOF leaves code 0");
		run_sql("UPDATE innd_log SET attempts = 5 WHERE msg_id = '<203.603@bbs.example.com>'");
	}
	{
		seed_article(204, 7, 1, "bad greeting", 604, "bad greeting body");
		run_sql("INSERT INTO bbs_article_op (MID, AID, UID, type) VALUES (24, 204, 1, 'A')");
		CHECK(script_add("garbage\r\n") == 0, "script malformed greeting");
		innbbsd_tick();
		CHECK(query_long("SELECT attempts FROM innd_log "
						 "WHERE msg_id = '<204.604@bbs.example.com>'") == 1,
			  "malformed greeting counts one attempt");
		CHECK(query_long("SELECT code FROM innd_log "
						 "WHERE msg_id = '<204.604@bbs.example.com>'") == 0,
			  "malformed greeting leaves code 0");
		run_sql("UPDATE innd_log SET attempts = 5 WHERE msg_id = '<204.604@bbs.example.com>'");
	}

	// Read timeout fails the round and counts one attempt
	{
		seed_article(205, 7, 1, "read timeout", 605, "timeout body");
		run_sql("INSERT INTO bbs_article_op (MID, AID, UID, type) VALUES (25, 205, 1, 'A')");
		CHECK(script_add_timeout() == 0, "script silent server");
		innbbsd_tick();
		CHECK(query_long("SELECT attempts FROM innd_log "
						 "WHERE msg_id = '<205.605@bbs.example.com>'") == 1,
			  "read timeout counts one attempt");
		CHECK(query_long("SELECT code FROM innd_log "
						 "WHERE msg_id = '<205.605@bbs.example.com>'") == 0,
			  "read timeout leaves code 0");
		run_sql("UPDATE innd_log SET attempts = 5 WHERE msg_id = '<205.605@bbs.example.com>'");
	}

	// Disconnect after POST 340 fails the send and counts one attempt
	{
		seed_article(206, 7, 1, "mid round eof", 606, "mid round body");
		run_sql("INSERT INTO bbs_article_op (MID, AID, UID, type) VALUES (26, 206, 1, 'A')");
		CHECK(script_add_fin("200\r\n200\r\n340\r\n") == 0, "script mid-round EOF");
		innbbsd_tick();
		CHECK(query_long("SELECT attempts FROM innd_log "
						 "WHERE msg_id = '<206.606@bbs.example.com>'") == 1,
			  "mid-round EOF counts one attempt");
		CHECK(query_long("SELECT code FROM innd_log "
						 "WHERE msg_id = '<206.606@bbs.example.com>'") == 0,
			  "mid-round EOF leaves code 0");
		run_sql("UPDATE innd_log SET attempts = 5 WHERE msg_id = '<206.606@bbs.example.com>'");
	}

	// Boundary: a 50-char server and 255-char newsgroup survive outbound copies
	{
		char long_server[INNBBSD_SERVER_MAX_LEN + 1];
		char long_group[INNBBSD_NEWSGROUP_MAX_LEN + 1];
		char sql[2048];
		char expected[512];

		memset(long_server, 's', INNBBSD_SERVER_MAX_LEN);
		long_server[INNBBSD_SERVER_MAX_LEN] = '\0';
		memset(long_group, 'g', INNBBSD_NEWSGROUP_MAX_LEN);
		long_group[INNBBSD_NEWSGROUP_MAX_LEN] = '\0';
		snprintf(sql, sizeof(sql),
				 "INSERT INTO innd_access (server, ip, port, use_post, use_ihave, enable) "
				 "VALUES ('%s', '127.0.0.1', 119, 1, 0, 1)", long_server);
		run_sql(sql);
		snprintf(sql, sizeof(sql),
				 "INSERT INTO innd_conf (ID, newsgroup, server, SID, `in`, `out`, passive_mode) "
				 "VALUES (12, '%s', '%s', 10, 0, 1, 1)", long_group, long_server);
		run_sql(sql);
		seed_article(207, 10, 1, "long outbound", 607, "long outbound body");
		run_sql("INSERT INTO bbs_article_op (MID, AID, UID, type) VALUES (27, 207, 1, 'A')");
		CHECK(script_add("200\r\n200\r\n340\r\n240\r\n") == 0, "script long names");
		innbbsd_tick();
		collect_client_output(script_count - 1, out, sizeof(out));
		snprintf(expected, sizeof(expected), "Newsgroups: %s\r\n", long_group);
		CHECK(strstr(out, expected) != NULL, "outbound Newsgroups keeps 255 chars");
		snprintf(sql, sizeof(sql),
				 "SELECT COUNT(*) FROM innd_log WHERE msg_id = '<207.607@bbs.example.com>' "
				 "AND server = '%s' AND dir = 'O' AND code = 240", long_server);
		CHECK(query_long(sql) == 1, "outbound innd_log keeps full 50-char server");
		CHECK(query_long("SELECT CHAR_LENGTH(server) FROM innd_log "
						 "WHERE msg_id = '<207.607@bbs.example.com>'") == INNBBSD_SERVER_MAX_LEN,
			  "outbound server length is max");
	}

	// Outbound tick survives a database outage and sends the pending row after recovery
	{
		char saved_user[sizeof(DB_username)];
		char saved_pass[sizeof(DB_password)];
		char saved_db[sizeof(DB_database)];
		int before = script_count;

		seed_article(208, 7, 1, "db outage outbound", 608, "body after db outage");
		run_sql("INSERT INTO bbs_article_op (MID, AID, UID, type) VALUES (28, 208, 1, 'A')");

		strncpy(saved_user, DB_username, sizeof(saved_user) - 1);
		saved_user[sizeof(saved_user) - 1] = '\0';
		strncpy(saved_pass, DB_password, sizeof(saved_pass) - 1);
		saved_pass[sizeof(saved_pass) - 1] = '\0';
		strncpy(saved_db, DB_database, sizeof(saved_db) - 1);
		saved_db[sizeof(saved_db) - 1] = '\0';

		innbbsd_set_db(NULL);
		strncpy(DB_username, "no_such_user_cli", sizeof(DB_username) - 1);
		DB_username[sizeof(DB_username) - 1] = '\0';
		strncpy(DB_password, "bad", sizeof(DB_password) - 1);
		DB_password[sizeof(DB_password) - 1] = '\0';
		strncpy(DB_database, "no_such_db_cli", sizeof(DB_database) - 1);
		DB_database[sizeof(DB_database) - 1] = '\0';
		innbbsd_tick();
		CHECK(script_count == before, "outbound DB outage needs no connection");
		CHECK(query_long("SELECT COUNT(*) FROM innd_log "
						 "WHERE msg_id = '<208.608@bbs.example.com>'") == 0,
			  "outbound DB outage queues no log row");
		CHECK(query_long("SELECT last_op_mid FROM innd_state WHERE ID = 1") == 27,
			  "outbound DB outage keeps watermark");

		strncpy(DB_username, saved_user, sizeof(DB_username) - 1);
		DB_username[sizeof(DB_username) - 1] = '\0';
		strncpy(DB_password, saved_pass, sizeof(DB_password) - 1);
		DB_password[sizeof(DB_password) - 1] = '\0';
		strncpy(DB_database, saved_db, sizeof(DB_database) - 1);
		DB_database[sizeof(DB_database) - 1] = '\0';
		innbbsd_set_db(db);

		CHECK(script_add("200\r\n200\r\n340\r\n240\r\n") == 0, "script outbound after DB recovery");
		innbbsd_tick();
		collect_client_output(script_count - 1, out, sizeof(out));
		CHECK(query_long("SELECT code FROM innd_log "
						 "WHERE msg_id = '<208.608@bbs.example.com>'") == 240,
			  "outbound row sent after DB recovery");
		CHECK(query_long("SELECT last_op_mid FROM innd_state WHERE ID = 1") == 28,
			  "outbound watermark advances after DB recovery");
	}

	// Self inbound ops do not consume the outbound scan batch
	{
		char sql[8192];
		size_t used = 0;
		long local_mid;

		used += (size_t)snprintf(sql + used, sizeof(sql) - used,
								 "INSERT INTO bbs_article_op (AID, UID, type) VALUES ");
		for (int i = 0; i < 60; i++)
		{
			used += (size_t)snprintf(sql + used, sizeof(sql) - used, "%s(103, 2333, 'A')",
									 i == 0 ? "" : ",");
		}
		CHECK(run_sql(sql) == 0, "seed 60 self inbound ops");

		seed_article(209, 7, 1, "after self ops", 609, "outbound after self ops");
		run_sql("INSERT INTO bbs_article_op (AID, UID, type) VALUES (209, 1, 'A')");
		local_mid = query_long("SELECT MAX(MID) FROM bbs_article_op");

		CHECK(script_add("200\r\n200\r\n340\r\n240\r\n") == 0, "script after self ops");
		innbbsd_tick();
		collect_client_output(script_count - 1, out, sizeof(out));
		CHECK(strstr(out, "Message-ID: <209.609@bbs.example.com>") != NULL,
			  "local op after 60 self ops sent in one tick");
		CHECK(query_long("SELECT code FROM innd_log "
						 "WHERE msg_id = '<209.609@bbs.example.com>'") == 240,
			  "local op after self ops recorded as sent");
		CHECK(query_long("SELECT last_op_mid FROM innd_state WHERE ID = 1") == local_mid,
			  "watermark advances past self ops and local op");
		CHECK(query_long("SELECT COUNT(*) FROM innd_log WHERE AID = 103 AND dir = 'O'") == 0,
			  "self inbound ops never queued");
	}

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
