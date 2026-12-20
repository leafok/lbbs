/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * test_innbbsd_passive
 *   - drives the passive NNTP state machine over a socketpair against
 *     session-scoped TEMPORARY tables (no real schema is touched)
 *
 * Copyright (C) 2003-2008, 2026  Leaflet <leaflet@leafok.com>
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "article_store.h"
#include "bbs.h"
#include "common.h"
#include "database.h"
#include "init.h"
#include "innbbsd.h"
#include "log.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

// Globals the passive module reads; bbs.c/user_priv.c are deliberately not linked.
in_port_t INND_port = 0;
char BBS_address[BBS_address_max_len + 1] = "0.0.0.0";
char BBS_id[BBS_id_max_len + 1] = "TESTBBS";
char BBS_name[BBS_name_max_len + 1] = "Test BBS";
int BBS_sys_id = 1;
int INND_uid = 2333;
int INND_peer_idle = 60;
int INND_max_article = 65536;

volatile int SYS_server_exit = 0;
volatile int SYS_conf_reload = 0;
const char CONF_BBSD[] = "conf/bbsd.conf";

int load_conf(const char *conf_file)
{
	(void)conf_file;
	return 0;
}

void innbbsd_tick(void)
{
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

static MYSQL *db = NULL;
static int sv[2] = {-1, -1};
static char rbuf[8192];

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
		"  PRIMARY KEY (ID), KEY newsgroup (newsgroup))",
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
		"CREATE TEMPORARY TABLE bbs_content ("
		"  CID int NOT NULL AUTO_INCREMENT,"
		"  AID int NOT NULL DEFAULT 0,"
		"  content longtext,"
		"  PRIMARY KEY (CID))",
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
		"  m_del tinyint unsigned NOT NULL DEFAULT 0,"
		"  reply_count smallint NOT NULL DEFAULT 0,"
		"  PRIMARY KEY (AID), UNIQUE KEY CID (CID))",
		"CREATE TEMPORARY TABLE bbs_article_op ("
		"  MID int NOT NULL AUTO_INCREMENT,"
		"  AID int NOT NULL DEFAULT 0,"
		"  UID mediumint NOT NULL DEFAULT 0,"
		"  type char(1) NOT NULL DEFAULT '',"
		"  op_dt datetime DEFAULT NULL,"
		"  op_ip varchar(45) DEFAULT NULL,"
		"  PRIMARY KEY (MID))",
		"CREATE TEMPORARY TABLE bbs_msg ("
		"  MID int NOT NULL AUTO_INCREMENT,"
		"  type enum('private','reply','sysop','mention','like') NOT NULL,"
		"  subject varchar(80) NOT NULL DEFAULT '',"
		"  fromUID mediumint NOT NULL DEFAULT 0,"
		"  toUID mediumint NOT NULL DEFAULT 0,"
		"  content longtext,"
		"  send_dt datetime DEFAULT NULL,"
		"  send_ip varchar(45) DEFAULT NULL,"
		"  PRIMARY KEY (MID))",
		"CREATE TEMPORARY TABLE user_pubinfo ("
		"  UID mediumint NOT NULL,"
		"  exp mediumint NOT NULL DEFAULT 0,"
		"  PRIMARY KEY (UID))",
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

static int recv_until_fd(int rfd, const char *needle)
{
	size_t off = 0;

	rbuf[0] = '\0';
	for (;;)
	{
		ssize_t n = recv(rfd, rbuf + off, sizeof(rbuf) - 1 - off, 0);
		if (n <= 0)
		{
			return -1;
		}
		off += (size_t)n;
		rbuf[off] = '\0';
		if (strstr(rbuf, needle) != NULL)
		{
			return 0;
		}
	}
}

static int recv_until(const char *needle)
{
	return recv_until_fd(sv[1], needle);
}

static int recv_until_two(const char *a, const char *b)
{
	size_t off = 0;

	rbuf[0] = '\0';
	for (;;)
	{
		if (strstr(rbuf, a) != NULL && strstr(rbuf, b) != NULL)
		{
			return 0;
		}
		ssize_t n = recv(sv[1], rbuf + off, sizeof(rbuf) - 1 - off, 0);
		if (n <= 0)
		{
			return -1;
		}
		off += (size_t)n;
		rbuf[off] = '\0';
	}
}

static int open_conn(const char *ip)
{
	struct timeval tv = {3, 0};

	if (socketpair(AF_UNIX, SOCK_STREAM, 0, sv) != 0)
	{
		return -1;
	}
	setsockopt(sv[1], SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));

	if (innbbsd_passive_add(sv[0], ip) != 0)
	{
		return -1;
	}
	innbbsd_passive_write(sv[0]);

	return 0;
}

static int drive(const char *data, const char *expect)
{
	size_t len = strlen(data);

	if (send(sv[1], data, len, 0) != (ssize_t)len)
	{
		return -1;
	}
	innbbsd_passive_read(sv[0]);
	innbbsd_passive_write(sv[0]);

	if (recv_until(expect) != 0)
	{
		printf("response for [%s] did not contain [%s]: [%s]\n", data, expect, rbuf);
		return -1;
	}
	return 0;
}

static int drive_takethis(const char *msg_id, const char *article, const char *expect)
{
	char buf[4096];
	int n = snprintf(buf, sizeof(buf), "TAKETHIS %s\r\n%s", msg_id, article);

	if (n < 0 || (size_t)n >= sizeof(buf))
	{
		return -1;
	}

	return drive(buf, expect);
}

static void close_conn(void)
{
	innbbsd_passive_read(sv[0]);
	innbbsd_passive_write(sv[0]);
	close(sv[1]);
	sv[0] = -1;
	sv[1] = -1;
}

static const char ARTICLE_1[] =
	"From: A User <a-user@example.com>\r\n"
	"Newsgroups: test.group\r\n"
	"Subject: hello\r\n"
	"Date: Mon, 01 Jan 2024 00:00:00 +0000\r\n"
	"Message-ID: <m1@x>\r\n"
	"Path: news.example!other\r\n"
	"Organization: Other BBS\r\n"
	"\r\n"
	"body line\r\n"
	"..dot line\r\n"
	"ansi \x1b[1;31mred\x1b[0m text\r\n"
	".\r\n";

static const char ARTICLE_2[] =
	"From: B User <b@example.com>\r\n"
	"Newsgroups: test.group\r\n"
	"Subject: Re: hello\r\n"
	"Date: Mon, 01 Jan 2024 00:00:00 +0000\r\n"
	"Message-ID: <m2@x>\r\n"
	"References: <m1@x>\r\n"
	"Path: news.example!other\r\n"
	"Organization: Other BBS\r\n"
	"\r\n"
	"reply body\r\n"
	".\r\n";

static const char ARTICLE_CHECKGROUPS[] =
	"From: mod <m@example.com>\r\n"
	"Control: checkgroups\r\n"
	"Message-ID: <cg@x>\r\n"
	"Path: news.example!other\r\n"
	"Organization: Other BBS\r\n"
	"\r\n"
	"checkgroups body\r\n"
	".\r\n";

static const char ARTICLE_STREAM_1[] =
	"From: Stream User <stream@example.com>\r\n"
	"Newsgroups: test.group\r\n"
	"Subject: stream one\r\n"
	"Message-ID: <s1@x>\r\n"
	"Path: news.example!other\r\n"
	"Organization: Other BBS\r\n"
	"\r\n"
	"stream body 1\r\n"
	".\r\n";

static const char ARTICLE_STREAM_2[] =
	"From: Stream User <stream@example.com>\r\n"
	"Newsgroups: test.group\r\n"
	"Subject: stream two\r\n"
	"Message-ID: <s2@x>\r\n"
	"Path: news.example!other\r\n"
	"Organization: Other BBS\r\n"
	"\r\n"
	"stream body 2\r\n"
	".\r\n";

static const char ARTICLE_STREAM_3[] =
	"From: Stream User <stream@example.com>\r\n"
	"Newsgroups: test.group\r\n"
	"Subject: stream three\r\n"
	"Message-ID: <s3@x>\r\n"
	"Path: news.example!other\r\n"
	"Organization: Other BBS\r\n"
	"\r\n"
	"stream body 3\r\n"
	".\r\n";

static const char ARTICLE_GBK[] =
	"From: =?gb2312?Q?=D5=C5=C8=FD?= <zhang@example.com>\r\n"
	"Newsgroups: test.group\r\n"
	"Subject: =?gb2312?Q?=C4=E3=BA=C3?=\r\n"
	"Message-ID: <m9@x>\r\n"
	"Content-Type: text/plain; charset=\"gb2312\"\r\n"
	"Path: news.example!other\r\n"
	"Organization: Other BBS\r\n"
	"\r\n"
	"\xC4\xE3\xBA\xC3\r\n"
	".\r\n";

static const char ARTICLE_CANCEL[] =
	"From: mod <m@example.com>\r\n"
	"Newsgroups: test.group\r\n"
	"Subject: cmsg cancel <m1@x>\r\n"
	"Control: cancel <m1@x>\r\n"
	"Message-ID: <c1@x>\r\n"
	"Path: news.example!other\r\n"
	"Organization: Other BBS\r\n"
	"\r\n"
	"cancel\r\n"
	".\r\n";

int main(int argc, char *argv[])
{
	const char *host = getenv("LBBS_TEST_DB_HOST");
	const char *user = getenv("LBBS_TEST_DB_USER");
	const char *password = getenv("LBBS_TEST_DB_PASSWORD");
	const char *database = getenv("LBBS_TEST_DB_DATABASE");
	char sql[1024];
	long aid1;
	long aid2;

	(void)argc;
	(void)argv;

	if (host == NULL || user == NULL || password == NULL || database == NULL)
	{
		printf("SKIP: set LBBS_TEST_DB_HOST/USER/PASSWORD/DATABASE to run the passive tier\n");
		return 0;
	}

	if (log_begin("~test_innbbsd_passive.log", "~test_innbbsd_passive_error.log") < 0)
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

	if (create_temp_schema() != 0)
	{
		printf("SKIP: cannot create temporary tables (need CREATE TEMPORARY TABLES)\n");
		mysql_close(db);
		log_end();
		return 0;
	}

	innbbsd_passive_set_db(db);

	CHECK(run_sql("SET SESSION sql_mode = 'STRICT_TRANS_TABLES,STRICT_ALL_TABLES'") == 0,
		  "enable strict SQL mode");

	CHECK(run_sql("INSERT INTO innd_access (ip, control, ihave, enable) "
				  "VALUES ('10.9.8.7', 0, 1, 1)") == 0,
		  "seed innd_access");
	CHECK(run_sql("INSERT INTO innd_conf (ID, newsgroup, SID, `in`, `out`, passive_mode) "
				  "VALUES (1, 'test.group', 7, 1, 0, 1)") == 0,
		  "seed innd_conf");

	// Banner, MODE, LIST, unknown
	CHECK(open_conn("10.9.8.7") == 0 && recv_until("200") == 0, "banner 200");
	CHECK(drive("MODE STREAM\r\n", "203") == 0, "MODE STREAM -> 203");
	CHECK(drive("LIST\r\n", "215") == 0, "LIST -> 215");
	CHECK(strstr(rbuf, "test.group 0 1 y") != NULL, "LIST lists the group");
	CHECK(drive("FOO\r\n", "500") == 0, "unknown command -> 500");
	CHECK(drive("QUIT\r\n", "205") == 0, "QUIT -> 205");
	CHECK(!innbbsd_passive_alive(sv[0]), "QUIT closes after flush");
	close(sv[1]);

	// IHAVE article, reply and cancel on one connection
	CHECK(open_conn("10.9.8.7") == 0 && recv_until("200") == 0, "banner 200 (2)");
	CHECK(drive("MODE READER\r\n", "<posting ok>") == 0, "MODE READER -> 200 posting ok");

	CHECK(send(sv[1], "IHAVE <m1@x>\r\n", strlen("IHAVE <m1@x>\r\n"), 0) == (ssize_t)strlen("IHAVE <m1@x>\r\n"), "send IHAVE 1");
	innbbsd_passive_read(sv[0]);
	innbbsd_passive_write(sv[0]);
	CHECK(recv_until("335") == 0, "IHAVE -> 335");

	CHECK(drive(ARTICLE_1, "235") == 0, "article 1 -> 235");

	CHECK(query_long("SELECT COUNT(*) FROM bbs WHERE SID = 7 AND UID = 2333 AND transship = 1 "
					 "AND title = 'hello' AND visible = 1") == 1,
		  "article stored as transship");
	aid1 = query_long("SELECT AID FROM bbs WHERE SID = 7 AND title = 'hello' ORDER BY AID LIMIT 1");
	CHECK(aid1 > 0, "article 1 AID assigned");
	snprintf(sql, sizeof(sql),
			 "SELECT CONCAT(username, '/', nickname) FROM bbs WHERE AID = %ld", aid1);
	CHECK(strcmp(query_str(sql), "a-user/A User") == 0, "From split into username/nickname");

	snprintf(sql, sizeof(sql),
			 "SELECT content FROM bbs_content WHERE CID = (SELECT CID FROM bbs WHERE AID = %ld)", aid1);
	CHECK(strstr(query_str(sql), "[nolml]发信人：") != NULL, "content starts with the [nolml] header block");
	CHECK(strstr(query_str(sql), "body line") != NULL, "content has the body");
	CHECK(strstr(query_str(sql), "\n.dot line\n") != NULL, "dot-unstuffed body line");
	CHECK(strstr(query_str(sql), "ansi \x1b[1;31mred\x1b[0m text") != NULL,
		  "ANSI color sequence kept for LML rendering");
	snprintf(sql, sizeof(sql),
			 "SELECT COUNT(*) FROM bbs_article_op WHERE type = 'A' AND AID = %ld", aid1);
	CHECK(query_long(sql) == 1, "op-log row is type 'A'");
	CHECK(query_long("SELECT COUNT(*) FROM innd_log WHERE msg_id = '<m1@x>' AND dir = 'I'") == 1,
		  "innd_log inbound row");
	CHECK(strcmp(query_str("SELECT last_in_msg_id FROM innd_conf WHERE ID = 1"), "<m1@x>") == 0,
		  "innd_conf watermark advanced");

	// Reply by References links to the root
	CHECK(send(sv[1], "IHAVE <m2@x>\r\n", strlen("IHAVE <m2@x>\r\n"), 0) == (ssize_t)strlen("IHAVE <m2@x>\r\n"), "send IHAVE 2");
	innbbsd_passive_read(sv[0]);
	innbbsd_passive_write(sv[0]);
	CHECK(recv_until("335") == 0, "IHAVE 2 -> 335");
	CHECK(drive(ARTICLE_2, "235") == 0, "article 2 -> 235");

	aid2 = query_long("SELECT AID FROM bbs WHERE title = 'Re: hello' ORDER BY AID LIMIT 1");
	CHECK(aid2 > 0, "reply AID assigned");
	snprintf(sql, sizeof(sql), "SELECT TID FROM bbs WHERE AID = %ld", aid2);
	CHECK(query_long(sql) == aid1, "reply TID points at the root");
	snprintf(sql, sizeof(sql), "SELECT reply_count FROM bbs WHERE AID = %ld", aid1);
	CHECK(query_long(sql) == 1, "root reply_count incremented");
	snprintf(sql, sizeof(sql),
			 "SELECT COUNT(*) FROM bbs WHERE AID = %ld AND last_reply_UID = 2333 "
			 "AND last_reply_username = 'b'", aid1);
	CHECK(query_long(sql) == 1, "root carries the last-reply bookkeeping");
	snprintf(sql, sizeof(sql), "SELECT sub_dt FROM bbs WHERE AID = %ld", aid2);
	CHECK(strcmp(query_str(sql), "2024-01-01 00:00:00") == 0, "inbound Date header becomes sub_dt");

	// Cancel hides the first article and leaves an op-log tombstone
	CHECK(send(sv[1], "IHAVE <c1@x>\r\n", strlen("IHAVE <c1@x>\r\n"), 0) == (ssize_t)strlen("IHAVE <c1@x>\r\n"), "send IHAVE cancel");
	innbbsd_passive_read(sv[0]);
	innbbsd_passive_write(sv[0]);
	CHECK(recv_until("335") == 0, "IHAVE cancel -> 335");
	CHECK(drive(ARTICLE_CANCEL, "235") == 0, "cancel -> 235");
	snprintf(sql, sizeof(sql), "SELECT COUNT(*) FROM bbs WHERE AID = %ld AND visible = 0", aid1);
	CHECK(query_long(sql) == 1, "cancelled article hidden");
	snprintf(sql, sizeof(sql), "SELECT COUNT(*) FROM bbs WHERE AID = %ld AND m_del = 0", aid1);
	CHECK(query_long(sql) == 1, "upstream cancel is a user deletion");
	snprintf(sql, sizeof(sql),
			 "SELECT COUNT(*) FROM bbs_article_op WHERE AID = %ld AND type = 'D'", aid1);
	CHECK(query_long(sql) == 1, "cancel leaves a 'D' tombstone");
	(void)aid2;

	CHECK(drive("QUIT\r\n", "205") == 0, "QUIT before reusing a slot");
	close_conn();

	// Access denied and too-large body
	{
		struct timeval tv = {3, 0};

		CHECK(socketpair(AF_UNIX, SOCK_STREAM, 0, sv) == 0, "socketpair (denied)");
		setsockopt(sv[1], SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
		CHECK(innbbsd_passive_add(sv[0], "10.9.8.8") == 0, "add denied peer queues 502");
		innbbsd_passive_write(sv[0]);
		CHECK(recv_until("502") == 0, "unlisted IP -> 502");
		CHECK(!innbbsd_passive_alive(sv[0]), "denied peer closed");
		close(sv[1]);
	}

	{
		char big[512];

		memset(big, 'x', sizeof(big));
		memcpy(big + sizeof(big) - 2, "\r\n", 2);

		INND_max_article = 200;
		CHECK(open_conn("10.9.8.7") == 0 && recv_until("200") == 0, "banner 200 (big)");
		CHECK(send(sv[1], "IHAVE <big@x>\r\n", strlen("IHAVE <big@x>\r\n"), 0) == (ssize_t)strlen("IHAVE <big@x>\r\n"), "send IHAVE big");
		innbbsd_passive_read(sv[0]);
		innbbsd_passive_write(sv[0]);
		CHECK(recv_until("335") == 0, "IHAVE big -> 335");
		CHECK(send(sv[1], big, sizeof(big), 0) == (ssize_t)sizeof(big), "send oversized body");
		innbbsd_passive_read(sv[0]);
		innbbsd_passive_write(sv[0]);
		CHECK(recv_until("436") == 0, "oversized body -> 436");
		CHECK(!innbbsd_passive_alive(sv[0]), "oversized connection closed");
		close(sv[1]);
		INND_max_article = 65536;
	}

	// Complete article at and just over INND_max_article
	{
		char art[1024];
		size_t block_len = 0;
		size_t used = 0;
		snprintf(art, sizeof(art),
				 "From: Size <size@example.com>\r\n"
				 "Newsgroups: test.group\r\n"
				 "Subject: size exact\r\n"
				 "Message-ID: <maxexact@x>\r\n"
				 "Path: news.example!other\r\n"
				 "Organization: Other BBS\r\n"
				 "\r\n"
				 "body\r\n"
				 ".\r\n");
		CHECK(nntp_find_block_end(art, strlen(art), 0, &block_len, &used) == 1, "measure exact block");
		INND_max_article = (int)block_len;
		CHECK(open_conn("10.9.8.7") == 0 && recv_until("200") == 0, "banner 200 (max exact)");
		CHECK(drive_takethis("<maxexact@x>", art, "239 <maxexact@x>") == 0,
			  "article exactly at max_article accepted");
		CHECK(query_long("SELECT COUNT(*) FROM bbs WHERE title = 'size exact'") == 1,
			  "exact max article stored");
		CHECK(drive("QUIT\r\n", "205") == 0, "QUIT (max exact)");
		close(sv[1]);
		sv[0] = -1;
		sv[1] = -1;

		snprintf(art, sizeof(art),
				 "From: Size <size@example.com>\r\n"
				 "Newsgroups: test.group\r\n"
				 "Subject: size over\r\n"
				 "Message-ID: <maxover@x>\r\n"
				 "Path: news.example!other\r\n"
				 "Organization: Other BBS\r\n"
				 "\r\n"
				 "body\r\n"
				 ".\r\n");
		CHECK(nntp_find_block_end(art, strlen(art), 0, &block_len, &used) == 1, "measure over block");
		INND_max_article = (int)block_len - 1;
		CHECK(open_conn("10.9.8.7") == 0 && recv_until("200") == 0, "banner 200 (max over)");
		CHECK(drive_takethis("<maxover@x>", art, "439 <maxover@x>") == 0,
			  "complete article just over max_article rejected");
		CHECK(query_long("SELECT COUNT(*) FROM bbs WHERE title = 'size over'") == 0,
			  "over max complete article not stored");
		CHECK(!innbbsd_passive_alive(sv[0]), "over max complete article closes peer");
		close(sv[1]);
		sv[0] = -1;
		sv[1] = -1;
		INND_max_article = 65536;
	}

	// Too-long command line
	{
		char cmd[INNBBSD_CMD_LINE_MAX + 64];

		memset(cmd, 'x', sizeof(cmd));
		cmd[sizeof(cmd) - 2] = '\r';
		cmd[sizeof(cmd) - 1] = '\n';
		CHECK(open_conn("10.9.8.7") == 0 && recv_until("200") == 0, "banner 200 (line too long)");
		CHECK(send(sv[1], cmd, sizeof(cmd), 0) == (ssize_t)sizeof(cmd), "send long command line");
		innbbsd_passive_read(sv[0]);
		innbbsd_passive_write(sv[0]);
		CHECK(recv_until("500 Line too long") == 0, "line too long -> 500");
		CHECK(!innbbsd_passive_alive(sv[0]), "line too long closes peer");
		close(sv[1]);
		sv[0] = -1;
		sv[1] = -1;
	}

	// Unsupported charset is rejected without storing the article
	{
		char art[1024];

		snprintf(art, sizeof(art),
				 "From: Char <char@example.com>\r\n"
				 "Newsgroups: test.group\r\n"
				 "Subject: bad charset ihave\r\n"
				 "Message-ID: <badcs@x>\r\n"
				 "Content-Type: text/plain; charset=\"x-not-a-charset\"\r\n"
				 "Path: news.example!other\r\n"
				 "Organization: Other BBS\r\n"
				 "\r\n"
				 "body\r\n"
				 ".\r\n");
		CHECK(open_conn("10.9.8.7") == 0 && recv_until("200") == 0, "banner 200 (bad charset)");
		CHECK(drive("IHAVE <badcs@x>\r\n", "335") == 0, "IHAVE bad charset -> 335");
		CHECK(drive(art, "436 Unsupported charset") == 0, "bad charset IHAVE -> 436");
		CHECK(query_long("SELECT COUNT(*) FROM bbs WHERE title = 'bad charset ihave'") == 0,
			  "bad charset IHAVE not stored");
		CHECK(drive("QUIT\r\n", "205") == 0, "QUIT (bad charset ihave)");
		close(sv[1]);
		sv[0] = -1;
		sv[1] = -1;

		snprintf(art, sizeof(art),
				 "From: Char <char@example.com>\r\n"
				 "Newsgroups: test.group\r\n"
				 "Subject: bad charset takethis\r\n"
				 "Message-ID: <badct@x>\r\n"
				 "Content-Type: text/plain; charset=\"x-not-a-charset\"\r\n"
				 "Path: news.example!other\r\n"
				 "Organization: Other BBS\r\n"
				 "\r\n"
				 "body\r\n"
				 ".\r\n");
		CHECK(open_conn("10.9.8.7") == 0 && recv_until("200") == 0, "banner 200 (bad charset TAKETHIS)");
		CHECK(drive("MODE STREAM\r\n", "203") == 0, "MODE STREAM (bad charset)");
		CHECK(drive_takethis("<badct@x>", art, "439 <badct@x>") == 0,
			  "bad charset TAKETHIS -> 439");
		CHECK(query_long("SELECT COUNT(*) FROM bbs WHERE title = 'bad charset takethis'") == 0,
			  "bad charset TAKETHIS not stored");
		CHECK(drive("QUIT\r\n", "205") == 0, "QUIT (bad charset takethis)");
		close(sv[1]);
		sv[0] = -1;
		sv[1] = -1;
	}

	// Cancel delivered over streaming TAKETHIS uses the same tombstone path
	{
		char art[1024];
		long target_aid;

		snprintf(art, sizeof(art),
				 "From: Target <target@example.com>\r\n"
				 "Newsgroups: test.group\r\n"
				 "Subject: takethis cancel target\r\n"
				 "Message-ID: <targ@x>\r\n"
				 "Path: news.example!other\r\n"
				 "Organization: Other BBS\r\n"
				 "\r\n"
				 "target body\r\n"
				 ".\r\n");
		CHECK(open_conn("10.9.8.7") == 0 && recv_until("200") == 0, "banner 200 (TAKETHIS cancel)");
		CHECK(drive("MODE STREAM\r\n", "203") == 0, "MODE STREAM (TAKETHIS cancel)");
		CHECK(drive_takethis("<targ@x>", art, "239 <targ@x>") == 0, "target article stored");
		target_aid = query_long("SELECT AID FROM bbs WHERE title = 'takethis cancel target' ORDER BY AID DESC LIMIT 1");
		CHECK(target_aid > 0, "cancel target AID assigned");
		snprintf(art, sizeof(art),
				 "From: mod <mod@example.com>\r\n"
				 "Newsgroups: test.group\r\n"
				 "Subject: cmsg cancel <targ@x>\r\n"
				 "Control: cancel <targ@x>\r\n"
				 "Message-ID: <tcancel@x>\r\n"
				 "Path: news.example!other\r\n"
				 "Organization: Other BBS\r\n"
				 "\r\n"
				 "cancel\r\n"
				 ".\r\n");
		CHECK(drive_takethis("<tcancel@x>", art, "239 <tcancel@x>") == 0,
			  "cancel over TAKETHIS -> 239");
		snprintf(sql, sizeof(sql),
				 "SELECT COUNT(*) FROM bbs WHERE AID = %ld AND visible = 0 AND m_del = 0",
				 target_aid);
		CHECK(query_long(sql) == 1, "TAKETHIS cancel hides article as user deletion");
		snprintf(sql, sizeof(sql),
				 "SELECT COUNT(*) FROM bbs_article_op WHERE AID = %ld AND type = 'D'", target_aid);
		CHECK(query_long(sql) == 1, "TAKETHIS cancel leaves a D tombstone");
		CHECK(drive("QUIT\r\n", "205") == 0, "QUIT (TAKETHIS cancel)");
		close(sv[1]);
		sv[0] = -1;
		sv[1] = -1;
	}

	// Idle deadline closes a silent peer
	CHECK(open_conn("10.9.8.7") == 0 && recv_until("200") == 0, "banner 200 (idle)");
	INND_peer_idle = 1;
	innbbsd_passive_tick(time(NULL) + 5);
	CHECK(!innbbsd_passive_alive(sv[0]), "idle peer closed by tick");
	INND_peer_idle = 60;
	close(sv[1]);

	// Fragmented delivery: the same article in 7-byte pieces
	{
		const char *art = ARTICLE_2;
		size_t len = strlen(art);
		size_t off;

		CHECK(open_conn("10.9.8.7") == 0 && recv_until("200") == 0, "banner 200 (fragmented)");
		CHECK(send(sv[1], "IHAVE <m6@x>\r\n", strlen("IHAVE <m6@x>\r\n"), 0) ==
				  (ssize_t)strlen("IHAVE <m6@x>\r\n"),
			  "send IHAVE fragmented");
		innbbsd_passive_read(sv[0]);
		innbbsd_passive_write(sv[0]);
		CHECK(recv_until("335") == 0, "IHAVE fragmented -> 335");

		for (off = 0; off < len; off += 7)
		{
			size_t n = (len - off > 7 ? 7 : len - off);

			CHECK(send(sv[1], art + off, n, 0) == (ssize_t)n, "send fragment");
			innbbsd_passive_read(sv[0]);
			innbbsd_passive_write(sv[0]);
		}
		CHECK(recv_until("235") == 0, "fragmented article -> 235");
		CHECK(query_long("SELECT COUNT(*) FROM innd_log WHERE msg_id = '<m6@x>'") == 1,
			  "fragmented article logged");
		CHECK(drive("QUIT\r\n", "205") == 0, "QUIT (fragmented)");
		close(sv[1]);
	}

	// Two connections interleaved: neither blocks the other
	{
		int sa[2];
		int sb[2];
		struct timeval tv = {3, 0};
		const char *a1 = ARTICLE_1;
		const char *b1 = ARTICLE_2;
		size_t alen = strlen(a1);
		size_t blen = strlen(b1);

		CHECK(socketpair(AF_UNIX, SOCK_STREAM, 0, sa) == 0, "socketpair A");
		CHECK(socketpair(AF_UNIX, SOCK_STREAM, 0, sb) == 0, "socketpair B");
		setsockopt(sa[1], SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
		setsockopt(sb[1], SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));

		CHECK(innbbsd_passive_add(sa[0], "10.9.8.7") == 0, "add A");
		CHECK(innbbsd_passive_add(sb[0], "10.9.8.7") == 0, "add B");
		innbbsd_passive_write(sa[0]);
		innbbsd_passive_write(sb[0]);
		CHECK(recv_until_fd(sa[1], "200") == 0, "banner A");
		CHECK(recv_until_fd(sb[1], "200") == 0, "banner B");

		CHECK(send(sa[1], "IHAVE <m7@x>\r\n", strlen("IHAVE <m7@x>\r\n"), 0) ==
				  (ssize_t)strlen("IHAVE <m7@x>\r\n"),
			  "IHAVE A");
		CHECK(send(sb[1], "IHAVE <m8@x>\r\n", strlen("IHAVE <m8@x>\r\n"), 0) ==
				  (ssize_t)strlen("IHAVE <m8@x>\r\n"),
			  "IHAVE B");
		innbbsd_passive_read(sa[0]);
		innbbsd_passive_write(sa[0]);
		innbbsd_passive_read(sb[0]);
		innbbsd_passive_write(sb[0]);
		CHECK(recv_until_fd(sa[1], "335") == 0, "A -> 335");
		CHECK(recv_until_fd(sb[1], "335") == 0, "B -> 335");

		// Each connection stops in the middle of its body, then they alternate
		CHECK(send(sa[1], a1, alen / 2, 0) == (ssize_t)(alen / 2), "A first half");
		innbbsd_passive_read(sa[0]);
		CHECK(send(sb[1], b1, blen / 2, 0) == (ssize_t)(blen / 2), "B first half");
		innbbsd_passive_read(sb[0]);
		CHECK(innbbsd_passive_alive(sa[0]) && innbbsd_passive_alive(sb[0]),
			  "both connections stay open mid-body");

		CHECK(send(sa[1], a1 + alen / 2, alen - alen / 2, 0) == (ssize_t)(alen - alen / 2), "A rest");
		innbbsd_passive_read(sa[0]);
		innbbsd_passive_write(sa[0]);
		CHECK(recv_until_fd(sa[1], "235") == 0, "A completes -> 235");

		CHECK(send(sb[1], b1 + blen / 2, blen - blen / 2, 0) == (ssize_t)(blen - blen / 2), "B rest");
		innbbsd_passive_read(sb[0]);
		innbbsd_passive_write(sb[0]);
		CHECK(recv_until_fd(sb[1], "235") == 0, "B completes -> 235");
		CHECK(query_long("SELECT COUNT(*) FROM innd_log WHERE msg_id IN ('<m7@x>', '<m8@x>')") == 2,
			  "both interleaved articles logged");

		close(sa[1]);
		close(sb[1]);
		innbbsd_passive_tick(time(NULL) + 100);
	}

	// GB2312 headers and body become UTF-8
	{
		CHECK(open_conn("10.9.8.7") == 0 && recv_until("200") == 0, "banner 200 (gb2312)");
		CHECK(send(sv[1], "IHAVE <m9@x>\r\n", strlen("IHAVE <m9@x>\r\n"), 0) ==
				  (ssize_t)strlen("IHAVE <m9@x>\r\n"),
			  "send IHAVE gb2312");
		innbbsd_passive_read(sv[0]);
		innbbsd_passive_write(sv[0]);
		CHECK(recv_until("335") == 0, "IHAVE gb2312 -> 335");
		CHECK(drive(ARTICLE_GBK, "235") == 0, "gb2312 article -> 235");
		CHECK(strcmp(query_str("SELECT title FROM bbs WHERE title = '你好' ORDER BY AID DESC LIMIT 1"),
					 "你好") == 0,
			  "encoded Subject decoded to UTF-8");
		CHECK(strcmp(query_str("SELECT CONCAT(username, '/', nickname) FROM bbs "
							   "WHERE title = '你好' ORDER BY AID DESC LIMIT 1"),
					 "zhang/张三") == 0,
			  "encoded From decoded to UTF-8");
		CHECK(strstr(query_str("SELECT content FROM bbs_content WHERE CID = "
							   "(SELECT CID FROM bbs WHERE title = '你好')"),
					 "你好") != NULL,
			  "gb2312 body converted to UTF-8");
		CHECK(drive("QUIT\r\n", "205") == 0, "QUIT (gb2312)");
		close(sv[1]);
	}

	// Inbound reply to a human-authored root sends the reply notification
	run_sql("INSERT INTO bbs (AID, SID, TID, UID, username, nickname, title, CID, "
			"visible, reply_note, sub_dt) VALUES (900, 7, 0, 1, 'human', 'Human', "
			"'human root', 900, 1, 1, NOW())");
	run_sql("INSERT INTO bbs_content (CID, AID, content) VALUES (900, 900, 'x')");
	{
		static const char art[] =
			"From: N <n@example.com>\r\n"
			"Newsgroups: test.group\r\n"
			"Subject: Re: human root\r\n"
			"Date: Mon, 01 Jan 2024 00:00:00 +0000\r\n"
			"Message-ID: <n1@x>\r\n"
			"Path: news.example!other\r\n"
			"Organization: Other BBS\r\n"
			"\r\n"
			"reply to human\r\n"
			".\r\n";

		CHECK(open_conn("10.9.8.7") == 0 && recv_until("200") == 0, "banner 200 (notify)");
		CHECK(send(sv[1], "IHAVE <n1@x>\r\n", strlen("IHAVE <n1@x>\r\n"), 0) ==
				  (ssize_t)strlen("IHAVE <n1@x>\r\n"),
			  "send IHAVE notify");
		innbbsd_passive_read(sv[0]);
		innbbsd_passive_write(sv[0]);
		CHECK(recv_until("335") == 0, "IHAVE notify -> 335");
		CHECK(drive(art, "235") == 0, "reply to human -> 235");
		CHECK(query_long("SELECT reply_count FROM bbs WHERE AID = 900") == 1,
			  "human root reply_count bumped");
		CHECK(query_long("SELECT COUNT(*) FROM bbs_msg WHERE toUID = 1") == 1,
			  "reply notification sent to the human author");
		CHECK(drive("QUIT\r\n", "205") == 0, "QUIT (notify)");
		close(sv[1]);
	}

	// A repeated cancel is a no-op (the old innd_log.cancel flag)
	{
		static const char art[] =
			"From: mod <m@example.com>\r\n"
			"Newsgroups: test.group\r\n"
			"Subject: cmsg cancel <m1@x>\r\n"
			"Control: cancel <m1@x>\r\n"
			"Message-ID: <c2@x>\r\n"
			"Path: news.example!other\r\n"
			"Organization: Other BBS\r\n"
			"\r\n"
			"cancel\r\n"
			".\r\n";

		CHECK(open_conn("10.9.8.7") == 0 && recv_until("200") == 0, "banner 200 (cancel2)");
		CHECK(send(sv[1], "IHAVE <c2@x>\r\n", strlen("IHAVE <c2@x>\r\n"), 0) ==
				  (ssize_t)strlen("IHAVE <c2@x>\r\n"),
			  "send IHAVE cancel2");
		innbbsd_passive_read(sv[0]);
		innbbsd_passive_write(sv[0]);
		CHECK(recv_until("335") == 0, "IHAVE cancel2 -> 335");
		CHECK(drive(art, "235") == 0, "second cancel -> 235");
		snprintf(sql, sizeof(sql),
				 "SELECT COUNT(*) FROM bbs_article_op WHERE AID = %ld AND type = 'D'", aid1);
		CHECK(query_long(sql) == 1, "second cancel leaves no extra tombstone");
		CHECK(drive("QUIT\r\n", "205") == 0, "QUIT (cancel2)");
		close(sv[1]);
	}

	// A peer may only feed groups of its own server
	run_sql("INSERT INTO innd_access (ip, server, control, ihave, enable) "
			"VALUES ('10.9.8.9', 'A', 0, 1, 1)");
	run_sql("INSERT INTO innd_conf (ID, newsgroup, server, SID, `in`, `out`) "
			"VALUES (4, 'other.group', 'B', 7, 1, 0)");
	run_sql("INSERT INTO innd_conf (ID, newsgroup, server, SID, `in`, `out`) "
			"VALUES (5, 'a.group', 'A', 7, 1, 0)");
	{
		static const char art_b[] =
			"From: X <x@example.com>\r\n"
			"Newsgroups: other.group\r\n"
			"Subject: wrong server\r\n"
			"Message-ID: <sg1@x>\r\n"
			"Path: news.example!other\r\n"
			"Organization: Other BBS\r\n"
			"\r\n"
			"x\r\n"
			".\r\n";
		static const char art_a[] =
			"From: X <x@example.com>\r\n"
			"Newsgroups: a.group\r\n"
			"Subject: right server\r\n"
			"Message-ID: <sg2@x>\r\n"
			"Path: news.example!other\r\n"
			"Organization: Other BBS\r\n"
			"\r\n"
			"x\r\n"
			".\r\n";

		CHECK(open_conn("10.9.8.9") == 0 && recv_until("200") == 0, "banner 200 (scope)");
		CHECK(send(sv[1], "IHAVE <sg1@x>\r\n", strlen("IHAVE <sg1@x>\r\n"), 0) ==
				  (ssize_t)strlen("IHAVE <sg1@x>\r\n"), "IHAVE wrong-server group");
		innbbsd_passive_read(sv[0]);
		innbbsd_passive_write(sv[0]);
		CHECK(recv_until("335") == 0, "wrong-server IHAVE -> 335");
		CHECK(drive(art_b, "435") == 0, "group of another server is refused");
		CHECK(query_long("SELECT COUNT(*) FROM bbs WHERE title = 'wrong server'") == 0,
			  "wrong-server article not stored");
		CHECK(drive("QUIT\r\n", "205") == 0, "QUIT (scope 1)");
		close(sv[1]);

		CHECK(open_conn("10.9.8.9") == 0 && recv_until("200") == 0, "banner 200 (scope ok)");
		CHECK(send(sv[1], "IHAVE <sg2@x>\r\n", strlen("IHAVE <sg2@x>\r\n"), 0) ==
				  (ssize_t)strlen("IHAVE <sg2@x>\r\n"), "IHAVE own-server group");
		innbbsd_passive_read(sv[0]);
		innbbsd_passive_write(sv[0]);
		CHECK(recv_until("335") == 0, "own-server IHAVE -> 335");
		CHECK(drive(art_a, "235") == 0, "own-server group accepted");
		CHECK(query_long("SELECT COUNT(*) FROM innd_log WHERE msg_id = '<sg2@x>' "
						 "AND server = 'A'") == 1,
			  "inbound log carries the peer's server");
		CHECK(drive("QUIT\r\n", "205") == 0, "QUIT (scope 2)");
		close(sv[1]);
	}

	// checkgroups is acknowledged and dropped, as the 1.6.0 bridge did
	CHECK(open_conn("10.9.8.7") == 0 && recv_until("200") == 0, "banner 200 (checkgroups)");
	CHECK(send(sv[1], "IHAVE <cg@x>\r\n", strlen("IHAVE <cg@x>\r\n"), 0) ==
			  (ssize_t)strlen("IHAVE <cg@x>\r\n"),
		  "send IHAVE checkgroups");
	innbbsd_passive_read(sv[0]);
	innbbsd_passive_write(sv[0]);
	CHECK(recv_until("335") == 0, "IHAVE checkgroups -> 335");
	CHECK(drive(ARTICLE_CHECKGROUPS, "235") == 0, "checkgroups -> 235");
	CHECK(query_long("SELECT COUNT(*) FROM innd_log WHERE msg_id = '<cg@x>'") == 0,
		  "checkgroups stores nothing");
	CHECK(drive("QUIT\r\n", "205") == 0, "QUIT (checkgroups)");
	close(sv[1]);

	// Streaming feed: CHECK/TAKETHIS, including pipelined TAKETHIS bodies
	CHECK(open_conn("10.9.8.7") == 0 && recv_until("200") == 0, "banner 200 (streaming)");
	CHECK(drive("MODE STREAM\r\n", "203") == 0, "MODE STREAM (streaming) -> 203");
	CHECK(drive("CHECK <s1@x>\r\n", "238 <s1@x>") == 0, "CHECK new -> 238");
	CHECK(drive("CHECK <m1@x>\r\n", "438 <m1@x>") == 0, "CHECK existing -> 438");
	CHECK(drive("CHECK\r\n", "501") == 0, "CHECK without id -> 501");
	CHECK(drive_takethis("<s1@x>", ARTICLE_STREAM_1, "239 <s1@x>") == 0,
		  "TAKETHIS -> 239");
	CHECK(query_long("SELECT COUNT(*) FROM bbs WHERE SID = 7 AND title = 'stream one' "
					 "AND transship = 1") == 1,
		  "TAKETHIS article stored");
	CHECK(query_long("SELECT COUNT(*) FROM innd_log WHERE msg_id = '<s1@x>' AND dir = 'I'") == 1,
		  "TAKETHIS logged as inbound");
	CHECK(drive("CHECK <s1@x>\r\n", "438 <s1@x>") == 0, "CHECK stored -> 438");
	{
		long hello_before = query_long("SELECT COUNT(*) FROM bbs WHERE title = 'hello'");

		CHECK(drive_takethis("<m1@x>", ARTICLE_1, "439 <m1@x>") == 0,
			  "duplicate TAKETHIS -> 439");
		CHECK(query_long("SELECT COUNT(*) FROM bbs WHERE title = 'hello'") == hello_before,
			  "duplicate TAKETHIS does not store twice");
	}

	{
		char batch[4096];

		snprintf(batch, sizeof(batch), "TAKETHIS <s2@x>\r\n%sTAKETHIS <s3@x>\r\n%s",
				 ARTICLE_STREAM_2, ARTICLE_STREAM_3);
		CHECK(send(sv[1], batch, strlen(batch), 0) == (ssize_t)strlen(batch),
			  "send pipelined TAKETHIS");
		innbbsd_passive_read(sv[0]);
		innbbsd_passive_write(sv[0]);
		CHECK(recv_until_two("239 <s2@x>", "239 <s3@x>") == 0,
			  "pipelined TAKETHIS -> two 239 replies");
		CHECK(query_long("SELECT COUNT(*) FROM innd_log WHERE msg_id IN ('<s2@x>', '<s3@x>') "
						 "AND dir = 'I'") == 2,
			  "pipelined TAKETHIS stored both");
	}
	CHECK(drive("QUIT\r\n", "205") == 0, "QUIT (streaming)");
	close(sv[1]);

	// Streaming transfer commands share the peer's ihave permission
	CHECK(run_sql("INSERT INTO innd_access (ip, control, ihave, enable) "
				  "VALUES ('10.9.8.6', 0, 0, 1)") == 0,
		  "seed innd_access (denied)");
	CHECK(open_conn("10.9.8.6") == 0 && recv_until("200") == 0, "banner 200 (stream denied)");
	CHECK(drive("CHECK <deny@x>\r\n", "480") == 0, "CHECK denied -> 480");
	CHECK(drive_takethis("<deny@x>", ARTICLE_STREAM_1, "439 <deny@x>") == 0,
		  "TAKETHIS denied -> 439");
	CHECK(query_long("SELECT COUNT(*) FROM innd_log WHERE msg_id = '<deny@x>'") == 0,
		  "denied TAKETHIS stores nothing");
	CHECK(drive("QUIT\r\n", "205") == 0, "QUIT (stream denied)");
	close(sv[1]);

	// Boundary: maximum-length server and newsgroup names survive the copy buffers
	{
		char long_server[INNBBSD_SERVER_MAX_LEN + 1];
		char long_group[INNBBSD_NEWSGROUP_MAX_LEN + 1];
		char art[2048];
		char sql[2048];

		memset(long_server, 's', INNBBSD_SERVER_MAX_LEN);
		long_server[INNBBSD_SERVER_MAX_LEN] = '\0';
		memset(long_group, 'g', INNBBSD_NEWSGROUP_MAX_LEN);
		long_group[INNBBSD_NEWSGROUP_MAX_LEN] = '\0';
		snprintf(sql, sizeof(sql),
				 "INSERT INTO innd_access (ip, server, control, ihave, enable) "
				 "VALUES ('10.9.8.5', '%s', 0, 1, 1)", long_server);
		CHECK(run_sql(sql) == 0, "seed innd_access (long server)");
		snprintf(sql, sizeof(sql),
				 "INSERT INTO innd_conf (ID, newsgroup, server, SID, `in`, `out`, passive_mode) "
				 "VALUES (20, '%s', '%s', 12, 1, 0, 1)", long_group, long_server);
		CHECK(run_sql(sql) == 0, "seed innd_conf (long names)");
		snprintf(art, sizeof(art),
				 "From: L <l@example.com>\r\n"
				 "Newsgroups: %s\r\n"
				 "Subject: long names\r\n"
				 "Message-ID: <long@x>\r\n"
				 "Path: news.example!other\r\n"
				 "Organization: Other BBS\r\n"
				 "\r\n"
				 "long names body\r\n"
				 ".\r\n", long_group);
		CHECK(open_conn("10.9.8.5") == 0 && recv_until("200") == 0, "banner 200 (long names)");
		CHECK(drive("IHAVE <long@x>\r\n", "335") == 0, "IHAVE long names -> 335");
		CHECK(drive(art, "235") == 0, "long server/group article -> 235");
		CHECK(query_long("SELECT COUNT(*) FROM bbs WHERE SID = 12 AND title = 'long names'") == 1,
			  "long names article stored");
		snprintf(sql, sizeof(sql),
				 "SELECT COUNT(*) FROM innd_log WHERE msg_id = '<long@x>' AND server = '%s' AND SID = 12",
				 long_server);
		CHECK(query_long(sql) == 1, "innd_log keeps full 50-char server");
		CHECK(query_long("SELECT CHAR_LENGTH(server) FROM innd_log WHERE msg_id = '<long@x>'") ==
				  INNBBSD_SERVER_MAX_LEN,
			  "innd_log server length is 50");
		CHECK(drive("QUIT\r\n", "205") == 0, "QUIT (long names)");
		close(sv[1]);
		sv[0] = -1;
		sv[1] = -1;
	}

	// Boundary: an oversized escaped group list must not leave a trailing comma
	{
		char ng[1024];
		char art[2048];

		CHECK(run_sql("INSERT INTO innd_conf (ID, newsgroup, server, SID, `in`, `out`, passive_mode) "
					  "VALUES (21, 'a', 'A', 7, 1, 0, 1)") == 0,
			  "seed innd_conf (group boundary)");
		memcpy(ng, "a,", 2);
		memset(ng + 2, '\'', 1021);
		ng[1023] = '\0';
		snprintf(art, sizeof(art),
				 "From: G <g@example.com>\r\n"
				 "Newsgroups: %s\r\n"
				 "Subject: group list boundary\r\n"
				 "Message-ID: <glist@x>\r\n"
				 "Path: news.example!other\r\n"
				 "Organization: Other BBS\r\n"
				 "\r\n"
				 "group list body\r\n"
				 ".\r\n", ng);
		CHECK(open_conn("10.9.8.9") == 0 && recv_until("200") == 0, "banner 200 (group list)");
		CHECK(drive("IHAVE <glist@x>\r\n", "335") == 0, "IHAVE group list -> 335");
		CHECK(drive(art, "235") == 0, "oversized escaped group list still accepts first group");
		CHECK(query_long("SELECT COUNT(*) FROM bbs WHERE title = 'group list boundary' "
						 "AND SID = 7 AND transship = 1") == 1,
			  "group list boundary article stored");
		CHECK(drive("QUIT\r\n", "205") == 0, "QUIT (group list)");
		close(sv[1]);
		sv[0] = -1;
		sv[1] = -1;
	}

	// Streaming TAKETHIS oversize closes with a 439 reply
	{
		char buf[1024];

		INND_max_article = 200;
		CHECK(open_conn("10.9.8.7") == 0 && recv_until("200") == 0, "banner 200 (TAKETHIS big)");
		memset(buf, 'x', sizeof(buf));
		memcpy(buf, "TAKETHIS <bigt@x>\r\n", strlen("TAKETHIS <bigt@x>\r\n"));
		buf[sizeof(buf) - 1] = '\0';
		CHECK(send(sv[1], buf, sizeof(buf) - 1, 0) == (ssize_t)(sizeof(buf) - 1),
			  "send oversized TAKETHIS body");
		innbbsd_passive_read(sv[0]);
		innbbsd_passive_write(sv[0]);
		CHECK(recv_until("439 <bigt@x>") == 0, "oversized TAKETHIS -> 439");
		CHECK(!innbbsd_passive_alive(sv[0]), "oversized TAKETHIS closes peer");
		close(sv[1]);
		sv[0] = -1;
		sv[1] = -1;
		INND_max_article = 65536;
	}

	// Idle deadline also closes a peer in the middle of a body
	CHECK(open_conn("10.9.8.7") == 0 && recv_until("200") == 0, "banner 200 (body idle)");
	CHECK(drive("IHAVE <idlebody@x>\r\npartial body", "335") == 0, "IHAVE partial body -> 335");
	INND_peer_idle = 1;
	innbbsd_passive_tick(time(NULL) + 5);
	CHECK(!innbbsd_passive_alive(sv[0]), "idle peer closed mid-body");
	INND_peer_idle = 60;
	close(sv[1]);
	sv[0] = -1;
	sv[1] = -1;

	// Peer slot limit is enforced and a closed peer frees its slot
	{
		int pfd[INNBBSD_MAX_PEER_CONNECTIONS][2];
		int extra[2];

		for (int i = 0; i < INNBBSD_MAX_PEER_CONNECTIONS; i++)
		{
			CHECK(socketpair(AF_UNIX, SOCK_STREAM, 0, pfd[i]) == 0, "max peer socketpair");
			CHECK(innbbsd_passive_add(pfd[i][0], "10.9.8.7") == 0, "max peer add");
			innbbsd_passive_write(pfd[i][0]);
		}
		CHECK(socketpair(AF_UNIX, SOCK_STREAM, 0, extra) == 0, "extra peer socketpair");
		CHECK(innbbsd_passive_add(extra[0], "10.9.8.7") == -2, "fifth peer slot rejected");
		close(extra[0]);
		close(extra[1]);

		close(pfd[0][1]);
		innbbsd_passive_read(pfd[0][0]);
		innbbsd_passive_write(pfd[0][0]);
		CHECK(open_conn("10.9.8.7") == 0 && recv_until("200") == 0, "slot reused after close");
		CHECK(drive("QUIT\r\n", "205") == 0, "QUIT (slot reuse)");
		close(sv[1]);
		sv[0] = -1;
		sv[1] = -1;

		for (int i = 1; i < INNBBSD_MAX_PEER_CONNECTIONS; i++)
		{
			close(pfd[i][1]);
			innbbsd_passive_read(pfd[i][0]);
			innbbsd_passive_write(pfd[i][0]);
		}
	}

	// Field width boundaries under strict SQL mode
	{
		char subject81[ARTICLE_STORE_TITLE_MAX_LEN + 2];
		char user20[ARTICLE_STORE_USERNAME_MAX_LEN + 1];
		char nick20[ARTICLE_STORE_NICKNAME_MAX_LEN + 1];
		char user25[26];
		char nick25[26];
		char art[4096];
		char sql[2048];

		memset(subject81, 'A', ARTICLE_STORE_TITLE_MAX_LEN);
		subject81[ARTICLE_STORE_TITLE_MAX_LEN] = '\0';
		memset(user20, 'u', ARTICLE_STORE_USERNAME_MAX_LEN);
		user20[ARTICLE_STORE_USERNAME_MAX_LEN] = '\0';
		memset(nick20, 'n', ARTICLE_STORE_NICKNAME_MAX_LEN);
		nick20[ARTICLE_STORE_NICKNAME_MAX_LEN] = '\0';
		snprintf(art, sizeof(art),
				 "From: %s <%s@example.com>\r\n"
				 "Newsgroups: test.group\r\n"
				 "Subject: %s\r\n"
				 "Message-ID: <width80@x>\r\n"
				 "Path: news.example!other\r\n"
				 "Organization: Other BBS\r\n"
				 "\r\n"
				 "body\r\n"
				 ".\r\n", nick20, user20, subject81);
		CHECK(open_conn("10.9.8.7") == 0 && recv_until("200") == 0, "banner 200 (width 80)");
		CHECK(drive("IHAVE <width80@x>\r\n", "335") == 0, "IHAVE width80 -> 335");
		CHECK(drive(art, "235") == 0, "80-char title and 20-char names accepted");
		snprintf(sql, sizeof(sql),
				 "SELECT CONCAT(CHAR_LENGTH(b.title), '/', CHAR_LENGTH(b.username), '/', CHAR_LENGTH(b.nickname)) "
				 "FROM bbs b JOIN innd_log l ON l.AID = b.AID WHERE l.msg_id = '<width80@x>'");
		CHECK(strcmp(query_str(sql), "80/20/20") == 0, "exact field limits stored intact");
		CHECK(drive("QUIT\r\n", "205") == 0, "QUIT (width 80)");
		close(sv[1]);
		sv[0] = -1;
		sv[1] = -1;

		memset(subject81, 'B', ARTICLE_STORE_TITLE_MAX_LEN + 1);
		subject81[ARTICLE_STORE_TITLE_MAX_LEN + 1] = '\0';
		memset(user25, 'U', 25);
		user25[25] = '\0';
		memset(nick25, 'N', 25);
		nick25[25] = '\0';
		snprintf(art, sizeof(art),
				 "From: %s <%s@example.com>\r\n"
				 "Newsgroups: test.group\r\n"
				 "Subject: %s\r\n"
				 "Message-ID: <width81@x>\r\n"
				 "Path: news.example!other\r\n"
				 "Organization: Other BBS\r\n"
				 "\r\n"
				 "body\r\n"
				 ".\r\n", nick25, user25, subject81);
		CHECK(open_conn("10.9.8.7") == 0 && recv_until("200") == 0, "banner 200 (width 81)");
		CHECK(drive("IHAVE <width81@x>\r\n", "335") == 0, "IHAVE width81 -> 335");
		CHECK(drive(art, "235") == 0, "overlong ASCII fields are truncated and accepted");
		snprintf(sql, sizeof(sql),
				 "SELECT CONCAT(CHAR_LENGTH(b.title), '/', CHAR_LENGTH(b.username), '/', CHAR_LENGTH(b.nickname)) "
				 "FROM bbs b JOIN innd_log l ON l.AID = b.AID WHERE l.msg_id = '<width81@x>'");
		CHECK(strcmp(query_str(sql), "80/20/20") == 0, "ASCII fields truncate to column widths");
		snprintf(sql, sizeof(sql),
				 "SELECT content FROM bbs_content WHERE CID = (SELECT b.CID FROM bbs b JOIN innd_log l "
				 "ON l.AID = b.AID WHERE l.msg_id = '<width81@x>')");
		CHECK(strstr(query_str(sql), subject81) != NULL, "content keeps the full original subject");
		CHECK(drive("QUIT\r\n", "205") == 0, "QUIT (width 81)");
		close(sv[1]);
		sv[0] = -1;
		sv[1] = -1;

		// UTF-8: 81 x 3-byte Chinese chars in subject and 21 in the display name
		{
			char mb_title[81 * 3 + 1];
			char mb_nick[21 * 3 + 1];

			for (int i = 0; i < 81; i++)
			{
				memcpy(mb_title + i * 3, "\xE4\xB8\xAD", 3);
			}
			mb_title[81 * 3] = '\0';
			for (int i = 0; i < 21; i++)
			{
				memcpy(mb_nick + i * 3, "\xE4\xB8\xAD", 3);
			}
			mb_nick[21 * 3] = '\0';
			snprintf(art, sizeof(art),
					 "From: %s <mbuser@example.com>\r\n"
					 "Newsgroups: test.group\r\n"
					 "Subject: %s\r\n"
					 "Message-ID: <mbwidth@x>\r\n"
					 "Path: news.example!other\r\n"
					 "Organization: Other BBS\r\n"
					 "\r\n"
					 "body\r\n"
					 ".\r\n", mb_nick, mb_title);
			CHECK(open_conn("10.9.8.7") == 0 && recv_until("200") == 0, "banner 200 (UTF-8 width)");
			CHECK(drive("IHAVE <mbwidth@x>\r\n", "335") == 0, "IHAVE UTF-8 width -> 335");
			CHECK(drive(art, "235") == 0, "overlong UTF-8 fields are truncated and accepted");
			snprintf(sql, sizeof(sql),
					 "SELECT CONCAT(CHAR_LENGTH(b.title), '/', LENGTH(b.title), '/', "
					 "CHAR_LENGTH(b.nickname), '/', LENGTH(b.nickname)) "
					 "FROM bbs b JOIN innd_log l ON l.AID = b.AID WHERE l.msg_id = '<mbwidth@x>'");
			CHECK(strcmp(query_str(sql), "80/240/20/60") == 0,
				  "UTF-8 fields truncate by character, not byte");
			snprintf(sql, sizeof(sql),
					 "SELECT content FROM bbs_content WHERE CID = (SELECT b.CID FROM bbs b JOIN innd_log l "
					 "ON l.AID = b.AID WHERE l.msg_id = '<mbwidth@x>')");
			CHECK(strstr(query_str(sql), mb_title) != NULL, "UTF-8 content keeps the full subject");
			CHECK(drive("QUIT\r\n", "205") == 0, "QUIT (UTF-8 width)");
			close(sv[1]);
			sv[0] = -1;
			sv[1] = -1;
		}
	}

	// Long Path and Organization stay in the stored content
	{
		char long_path[400];
		char long_org[300];
		char art[2048];
		char sql[2048];

		memset(long_path, 'p', sizeof(long_path) - 1);
		long_path[sizeof(long_path) - 1] = '\0';
		memset(long_org, 'o', sizeof(long_org) - 1);
		long_org[sizeof(long_org) - 1] = '\0';
		snprintf(art, sizeof(art),
				 "From: Long Header <lh@example.com>\r\n"
				 "Newsgroups: test.group\r\n"
				 "Subject: long headers\r\n"
				 "Message-ID: <longhdr@x>\r\n"
				 "Path: %s\r\n"
				 "Organization: %s\r\n"
				 "\r\n"
				 "body\r\n"
				 ".\r\n", long_path, long_org);
		CHECK(open_conn("10.9.8.7") == 0 && recv_until("200") == 0, "banner 200 (long headers)");
		CHECK(drive("IHAVE <longhdr@x>\r\n", "335") == 0, "IHAVE long headers -> 335");
		CHECK(drive(art, "235") == 0, "long Path/Organization accepted");
		snprintf(sql, sizeof(sql),
				 "SELECT content FROM bbs_content WHERE CID = (SELECT b.CID FROM bbs b JOIN innd_log l "
				 "ON l.AID = b.AID WHERE l.msg_id = '<longhdr@x>')");
		CHECK(strstr(query_str(sql), long_path) != NULL, "content keeps the long Path");
		CHECK(strstr(query_str(sql), long_org) != NULL, "content keeps the long Organization");
		CHECK(drive("QUIT\r\n", "205") == 0, "QUIT (long headers)");
		close(sv[1]);
		sv[0] = -1;
		sv[1] = -1;
	}

	// Message-ID column width: 255 accepted, 256 rejected before any row is written
	{
		char mid255[INNBBSD_MSG_ID_MAX_LEN + 1];
		char mid256[INNBBSD_MSG_ID_MAX_LEN + 2];
		char cmd[INNBBSD_CMD_BUF_LEN];
		char art[2048];
		char sql[2048];

		mid255[0] = '<';
		memset(mid255 + 1, 'm', INNBBSD_MSG_ID_MAX_LEN - 2);
		mid255[INNBBSD_MSG_ID_MAX_LEN - 1] = '>';
		mid255[INNBBSD_MSG_ID_MAX_LEN] = '\0';
		snprintf(art, sizeof(art),
				 "From: Mid <mid@example.com>\r\n"
				 "Newsgroups: test.group\r\n"
				 "Subject: msgid boundary\r\n"
				 "Message-ID: %s\r\n"
				 "Path: news.example!other\r\n"
				 "Organization: Other BBS\r\n"
				 "\r\n"
				 "body\r\n"
				 ".\r\n", mid255);
		CHECK(open_conn("10.9.8.7") == 0 && recv_until("200") == 0, "banner 200 (msgid 255)");
		snprintf(cmd, sizeof(cmd), "IHAVE %s\r\n", mid255);
		CHECK(drive(cmd, "335") == 0, "IHAVE 255-char Message-ID -> 335");
		CHECK(drive(art, "235") == 0, "255-char Message-ID accepted");
		snprintf(sql, sizeof(sql),
				 "SELECT COUNT(*) FROM innd_log WHERE msg_id = '%s' AND CHAR_LENGTH(msg_id) = %d",
				 mid255, INNBBSD_MSG_ID_MAX_LEN);
		CHECK(query_long(sql) == 1, "255-char Message-ID stored intact");
		snprintf(sql, sizeof(sql), "SELECT COUNT(*) FROM bbs WHERE title = 'msgid boundary'");
		CHECK(query_long(sql) == 1, "article with 255-char Message-ID stored");
		CHECK(drive("QUIT\r\n", "205") == 0, "QUIT (msgid 255)");
		close(sv[1]);
		sv[0] = -1;
		sv[1] = -1;

		mid256[0] = '<';
		memset(mid256 + 1, 'n', INNBBSD_MSG_ID_MAX_LEN - 1);
		mid256[INNBBSD_MSG_ID_MAX_LEN] = '>';
		mid256[INNBBSD_MSG_ID_MAX_LEN + 1] = '\0';
		snprintf(art, sizeof(art),
				 "From: Mid <mid@example.com>\r\n"
				 "Newsgroups: test.group\r\n"
				 "Subject: msgid too long ihave\r\n"
				 "Message-ID: %s\r\n"
				 "Path: news.example!other\r\n"
				 "Organization: Other BBS\r\n"
				 "\r\n"
				 "body\r\n"
				 ".\r\n", mid256);
		CHECK(open_conn("10.9.8.7") == 0 && recv_until("200") == 0, "banner 200 (msgid 256)");
		snprintf(cmd, sizeof(cmd), "IHAVE %s\r\n", mid256);
		CHECK(drive(cmd, "335") == 0, "IHAVE 256-char Message-ID -> 335");
		CHECK(drive(art, "437 Message-ID too long") == 0, "IHAVE 256-char Message-ID -> 437");
		CHECK(query_long("SELECT COUNT(*) FROM bbs WHERE title = 'msgid too long ihave'") == 0,
			  "too-long IHAVE Message-ID writes no article");
		snprintf(sql, sizeof(sql), "SELECT COUNT(*) FROM innd_log WHERE msg_id = '%s'", mid256);
		CHECK(query_long(sql) == 0, "too-long IHAVE Message-ID writes no innd_log row");

		snprintf(art, sizeof(art),
				 "From: Mid <mid@example.com>\r\n"
				 "Newsgroups: test.group\r\n"
				 "Subject: msgid too long takethis\r\n"
				 "Message-ID: %s\r\n"
				 "Path: news.example!other\r\n"
				 "Organization: Other BBS\r\n"
				 "\r\n"
				 "body\r\n"
				 ".\r\n", mid256);
		CHECK(drive_takethis(mid256, art, "439 ") == 0, "TAKETHIS 256-char Message-ID -> 439");
		CHECK(query_long("SELECT COUNT(*) FROM bbs WHERE title = 'msgid too long takethis'") == 0,
			  "too-long TAKETHIS Message-ID writes no article");
		snprintf(sql, sizeof(sql), "SELECT COUNT(*) FROM innd_log WHERE msg_id = '%s'", mid256);
		CHECK(query_long(sql) == 0, "too-long TAKETHIS Message-ID writes no innd_log row");
		CHECK(drive("QUIT\r\n", "205") == 0, "QUIT (msgid 256)");
		close(sv[1]);
		sv[0] = -1;
		sv[1] = -1;
	}

	// Database outage during ingest: storage failure reply, then recovery on the same peer
	{
		char saved_host[sizeof(DB_host)];
		char saved_user[sizeof(DB_username)];
		char saved_pass[sizeof(DB_password)];
		char saved_db[sizeof(DB_database)];

		strncpy(saved_host, DB_host, sizeof(saved_host) - 1);
		saved_host[sizeof(saved_host) - 1] = '\0';
		strncpy(saved_user, DB_username, sizeof(saved_user) - 1);
		saved_user[sizeof(saved_user) - 1] = '\0';
		strncpy(saved_pass, DB_password, sizeof(saved_pass) - 1);
		saved_pass[sizeof(saved_pass) - 1] = '\0';
		strncpy(saved_db, DB_database, sizeof(saved_db) - 1);
		saved_db[sizeof(saved_db) - 1] = '\0';

		CHECK(open_conn("10.9.8.7") == 0 && recv_until("200") == 0, "banner 200 (DB outage)");
		innbbsd_passive_set_db(NULL);
		strncpy(DB_username, "no_such_user_cli", sizeof(DB_username) - 1);
		DB_username[sizeof(DB_username) - 1] = '\0';
		strncpy(DB_password, "bad", sizeof(DB_password) - 1);
		DB_password[sizeof(DB_password) - 1] = '\0';
		strncpy(DB_database, "no_such_db_cli", sizeof(DB_database) - 1);
		DB_database[sizeof(DB_database) - 1] = '\0';

		CHECK(drive("IHAVE <dbfail1@x>\r\n", "335") == 0, "IHAVE during DB outage -> 335");
		snprintf(sql, sizeof(sql),
				 "From: DB <db@example.com>\r\n"
				 "Newsgroups: test.group\r\n"
				 "Subject: db outage ihave\r\n"
				 "Message-ID: <dbfail1@x>\r\n"
				 "Path: news.example!other\r\n"
				 "Organization: Other BBS\r\n"
				 "\r\n"
				 "body\r\n"
				 ".\r\n");
		CHECK(drive(sql, "436 Storage failure") == 0, "IHAVE during DB outage -> 436");
		CHECK(query_long("SELECT COUNT(*) FROM bbs WHERE title = 'db outage ihave'") == 0,
			  "outage IHAVE stores nothing");

		CHECK(drive("MODE STREAM\r\n", "203") == 0, "MODE STREAM (DB outage)");
		snprintf(sql, sizeof(sql),
				 "From: DB <db@example.com>\r\n"
				 "Newsgroups: test.group\r\n"
				 "Subject: db outage takethis\r\n"
				 "Message-ID: <dbfail2@x>\r\n"
				 "Path: news.example!other\r\n"
				 "Organization: Other BBS\r\n"
				 "\r\n"
				 "body\r\n"
				 ".\r\n");
		CHECK(drive_takethis("<dbfail2@x>", sql, "439 <dbfail2@x>") == 0,
			  "TAKETHIS during DB outage -> 439");
		CHECK(query_long("SELECT COUNT(*) FROM bbs WHERE title = 'db outage takethis'") == 0,
			  "outage TAKETHIS stores nothing");

		strncpy(DB_host, saved_host, sizeof(DB_host) - 1);
		DB_host[sizeof(DB_host) - 1] = '\0';
		strncpy(DB_username, saved_user, sizeof(DB_username) - 1);
		DB_username[sizeof(DB_username) - 1] = '\0';
		strncpy(DB_password, saved_pass, sizeof(DB_password) - 1);
		DB_password[sizeof(DB_password) - 1] = '\0';
		strncpy(DB_database, saved_db, sizeof(DB_database) - 1);
		DB_database[sizeof(DB_database) - 1] = '\0';
		innbbsd_passive_set_db(db);

		snprintf(sql, sizeof(sql),
				 "From: DB <db@example.com>\r\n"
				 "Newsgroups: test.group\r\n"
				 "Subject: db recovered\r\n"
				 "Message-ID: <dbrecover@x>\r\n"
				 "Path: news.example!other\r\n"
				 "Organization: Other BBS\r\n"
				 "\r\n"
				 "body\r\n"
				 ".\r\n");
		CHECK(drive("IHAVE <dbrecover@x>\r\n", "335") == 0, "IHAVE after recovery -> 335");
		CHECK(drive(sql, "235") == 0, "IHAVE after recovery -> 235");
		CHECK(query_long("SELECT COUNT(*) FROM bbs WHERE title = 'db recovered'") == 1,
			  "article stored after DB recovery");
		CHECK(query_long("SELECT COUNT(*) FROM innd_log WHERE msg_id = '<dbrecover@x>' "
						 "AND dir = 'I'") == 1,
			  "innd_log written after DB recovery");
		CHECK(drive("QUIT\r\n", "205") == 0, "QUIT (DB outage)");
		close(sv[1]);
		sv[0] = -1;
		sv[1] = -1;
	}

	// Database write failure rolls back the article transaction
	{
		long content_before = query_long("SELECT COUNT(*) FROM bbs_content");
		char art[1024];

		CHECK(run_sql("DELETE FROM bbs") == 0, "clear temporary bbs rows");
		CHECK(run_sql("ALTER TABLE bbs MODIFY title varchar(5)") == 0,
			  "narrow temporary bbs to fail the write");
		CHECK(open_conn("10.9.8.7") == 0 && recv_until("200") == 0, "banner 200 (rollback)");
		CHECK(drive("MODE STREAM\r\n", "203") == 0, "MODE STREAM (rollback)");
		snprintf(art, sizeof(art),
				 "From: Roll <roll@example.com>\r\n"
				 "Newsgroups: test.group\r\n"
				 "Subject: rollback article\r\n"
				 "Message-ID: <rollback@x>\r\n"
				 "Path: news.example!other\r\n"
				 "Organization: Other BBS\r\n"
				 "\r\n"
				 "body\r\n"
				 ".\r\n");
		CHECK(drive_takethis("<rollback@x>", art, "439 <rollback@x>") == 0,
			  "failed write returns 439");
		CHECK(query_long("SELECT COUNT(*) FROM bbs_content") == content_before,
			  "bbs_content insert rolled back");
		CHECK(query_long("SELECT COUNT(*) FROM innd_log WHERE msg_id = '<rollback@x>'") == 0,
			  "failed write leaves no innd_log row");
		CHECK(run_sql("ALTER TABLE bbs MODIFY title varchar(80)") == 0,
			  "restore temporary bbs width");
		CHECK(drive("QUIT\r\n", "205") == 0, "QUIT (rollback)");
		close(sv[1]);
		sv[0] = -1;
		sv[1] = -1;
	}

	// Ordered shutdown: 421 to a live peer, then the slot is released
	CHECK(open_conn("10.9.8.7") == 0 && recv_until("200") == 0, "banner 200 (shutdown)");
	innbbsd_passive_shutdown();
	{
		struct timeval tv = {2, 0};

		setsockopt(sv[1], SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
		CHECK(recv_until("421") == 0, "shutdown sends 421");
	}
	CHECK(!innbbsd_passive_alive(sv[0]), "shutdown closes the peer");
	close(sv[1]);

	printf("innbbsd_passive: %d of %d checks passed\n", check_count - failed_count, check_count);

	db_stmt_forget(db);
	mysql_close(db);
	log_end();
	if (failed_count == 0)
	{
		unlink("~test_innbbsd_passive.log");
		unlink("~test_innbbsd_passive_error.log");
	}

	return (failed_count == 0 ? 0 : 1);
}
