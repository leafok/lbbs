/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * test_article_del_db
 *   - DB-tier tester for article_del()
 *
 * Copyright (C) 2004-2005, 2025-2026  Ling YE <leaflet@leafok.com>
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "article_del.h"
#include "bbs.h"
#include "common.h"
#include "database.h"
#include "io.h"
#include "log.h"
#include "screen.h"
#include "section_list.h"
#include "user_priv.h"
#include <mysql.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static MYSQL *test_db = NULL;

#define db_open() test_db
#define mysql_close(conn) ((void)(conn))
#include <article_del.c>
#include <backend_leafok_article.c>
#undef db_open
#undef mysql_close
#include <backend_leafok_section.c>
#include <backend_phpbb_section.c>

// Section topology helpers are not exercised by the article delete tests.
ARTICLE *article_block_find_by_aid(int32_t aid)
{
	(void)aid;
	return NULL;
}

int section_list_move_topic(SECTION_LIST *p_section_src, SECTION_LIST *p_section_dest, int32_t aid)
{
	(void)p_section_src;
	(void)p_section_dest;
	(void)aid;
	return -1;
}

static int key_script[8];
static int key_script_len = 0;
static int key_script_pos = 0;
static int key_script_timeout = -1;
static int press_count = 0;
static char printed[512];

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
	va_list ap;
	size_t used = strlen(printed);
	int n;

	va_start(ap, format);
	n = vsnprintf(printed + used, sizeof(printed) - used, format, ap);
	va_end(ap);

	return n;
}

int iflush(void)
{
	return 0;
}

int igetch_t(int sec)
{
	key_script_timeout = sec;
	if (key_script_pos < key_script_len)
	{
		return key_script[key_script_pos++];
	}
	return KEY_TIMEOUT;
}

int press_any_key(void)
{
	press_count++;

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

static void set_keys(const int *keys, int count)
{
	memcpy(key_script, keys, (size_t)count * sizeof(int));
	key_script_len = count;
	key_script_pos = 0;
}

static void reset_case_state(void)
{
	press_count = 0;
	printed[0] = '\0';
	key_script_len = 0;
	key_script_pos = 0;
	key_script_timeout = -1;
	SYS_server_exit = 0;
}

int main(int argc, char *argv[])
{
	const char *host = getenv("LBBS_TEST_DB_HOST");
	const char *user = getenv("LBBS_TEST_DB_USER");
	const char *password = getenv("LBBS_TEST_DB_PASSWORD");
	const char *database = getenv("LBBS_TEST_DB_DATABASE");
	SECTION_LIST section;
	ARTICLE article;
	MYSQL *db;
	const int key_y[] = {'Y'};
	const int key_n[] = {'N'};
	const int key_cr[] = {CR};
	const int key_esc[] = {KEY_ESC};
	const int key_null[] = {KEY_NULL};
	const int key_timeout[] = {KEY_TIMEOUT};
	const int key_bad_then_y[] = {'Q', 'Y'};

	(void)argc;
	(void)argv;

	if (host == NULL || user == NULL || password == NULL || database == NULL)
	{
		printf("SKIP: set LBBS_TEST_DB_HOST/USER/PASSWORD/DATABASE to run the DB tier\n");
		return 0;
	}

	if (log_begin("~test_article_del_db.log", "~test_article_del_db_error.log") < 0)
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

	CHECK(run_sql(db, "CREATE TEMPORARY TABLE bbs ("
					  "AID int NOT NULL PRIMARY KEY, TID mediumint NOT NULL DEFAULT 0, "
					  "UID mediumint NOT NULL DEFAULT 0, visible tinyint unsigned NOT NULL DEFAULT 1, "
					  "excerption tinyint unsigned NOT NULL DEFAULT 0, reply_count smallint NOT NULL DEFAULT 0, "
					  "attachment_count smallint NOT NULL DEFAULT 0, "
					  "m_del tinyint unsigned NOT NULL DEFAULT 0"
					  ") ENGINE=InnoDB") == 0,
		  "create temp bbs");
	CHECK(run_sql(db, "CREATE TEMPORARY TABLE bbs_article_op ("
					  "MID int NOT NULL AUTO_INCREMENT PRIMARY KEY, AID int NOT NULL DEFAULT 0, "
					  "UID mediumint NOT NULL DEFAULT 0, type char(1) NOT NULL DEFAULT '', "
					  "op_dt datetime DEFAULT NULL, op_ip varchar(45) DEFAULT NULL"
					  ") ENGINE=InnoDB") == 0,
		  "create temp bbs_article_op");
	CHECK(run_sql(db, "CREATE TEMPORARY TABLE bbs_msg ("
					  "MID int NOT NULL AUTO_INCREMENT PRIMARY KEY, "
					  "type enum('private','reply','sysop','mention','like') NOT NULL, "
					  "fromUID mediumint NOT NULL DEFAULT 0, toUID mediumint NOT NULL DEFAULT 0, "
					  "subject varchar(80) NOT NULL DEFAULT '', content longtext, "
					  "send_dt datetime NOT NULL DEFAULT CURRENT_TIMESTAMP, "
					  "send_ip varchar(20) NOT NULL DEFAULT ''"
					  ") ENGINE=InnoDB") == 0,
		  "create temp bbs_msg");
	CHECK(run_sql(db, "CREATE TEMPORARY TABLE user_pubinfo ("
					  "UID mediumint NOT NULL PRIMARY KEY, exp mediumint NOT NULL DEFAULT 0"
					  ") ENGINE=InnoDB") == 0,
		  "create temp user_pubinfo");

	memset(&BBS_priv, 0, sizeof(BBS_priv));
	BBS_priv.uid = 7;
	strncpy(BBS_username, "mod", sizeof(BBS_username) - 1);
	strncpy(hostaddr_client, "10.0.0.5", sizeof(hostaddr_client) - 1);
	memset(&section, 0, sizeof(section));
	section.sid = 1;

	CHECK(run_sql(db, "INSERT INTO user_pubinfo (UID, exp) VALUES (7, 100), (10, 50)") == 0, "seed users");
	CHECK(run_sql(db, "INSERT INTO bbs (AID, TID, UID, visible, excerption, reply_count) VALUES "
					  "(200, 0, 7, 1, 0, 2),"
					  "(201, 200, 7, 1, 0, 0),"
					  "(202, 0, 7, 1, 1, 0),"
					  "(203, 0, 7, 0, 0, 0),"
					  "(300, 0, 7, 1, 0, 2),"
					  "(301, 300, 7, 1, 0, 0),"
					  "(400, 0, 10, 1, 0, 0),"
					  "(401, 400, 10, 1, 0, 0),"
					  "(500, 0, 10, 1, 0, 1),"
					  "(501, 500, 10, 1, 0, 0)") == 0,
		  "seed articles");

	printf("Testing #1: argument and confirmation guards ...\n");
	reset_case_state();
	memset(&article, 0, sizeof(article));
	CHECK(article_del(NULL, &article) == -1, "NULL section is rejected");
	CHECK(article_del(&section, NULL) == -1, "NULL article is rejected");
	CHECK(press_count == 0, "argument errors do not prompt");

	reset_case_state();
	article.aid = 202;
	article.uid = 7;
	article.excerption = 1;
	CHECK(article_del(&section, &article) == 0, "excerpted article is refused");
	CHECK(press_count == 1 && strstr(printed, "无法被删除") != NULL, "refusal is shown");
	CHECK(key_script_pos == 0, "no confirmation is asked");

	reset_case_state();
	set_keys(key_n, 1);
	article.aid = 200;
	article.excerption = 0;
	CHECK(article_del(&section, &article) == 0, "N cancels");
	CHECK(query_long(db, "SELECT visible FROM bbs WHERE AID = 200") == 1, "N leaves the article visible");
	CHECK(key_script_timeout == BBS_max_user_idle_time, "confirmation uses the idle timeout");

	reset_case_state();
	set_keys(key_cr, 1);
	CHECK(article_del(&section, &article) == 0, "Enter cancels");
	reset_case_state();
	set_keys(key_esc, 1);
	CHECK(article_del(&section, &article) == 0, "ESC cancels");
	reset_case_state();
	set_keys(key_null, 1);
	CHECK(article_del(&section, &article) == 0, "closed input cancels");
	reset_case_state();
	set_keys(key_timeout, 1);
	CHECK(article_del(&section, &article) == 0, "timeout cancels");
	CHECK(query_long(db, "SELECT COUNT(*) FROM bbs_article_op") == 0, "no cancellation logged an operation");
	CHECK(query_long(db, "SELECT exp FROM user_pubinfo WHERE UID = 7") == 100, "no cancellation changed exp");

	reset_case_state();
	SYS_server_exit = 1;
	set_keys(key_y, 1);
	CHECK(article_del(&section, &article) == 0, "shutdown refuses before asking");
	CHECK(key_script_pos == 0, "no key read while shutting down");
	CHECK(query_long(db, "SELECT visible FROM bbs WHERE AID = 200") == 1, "shutdown leaves the article");
	SYS_server_exit = 0;

	printf("Testing #2: stale database state ...\n");
	reset_case_state();
	set_keys(key_y, 1);
	article.aid = 203;
	CHECK(article_del(&section, &article) == 0, "already deleted article reports so");
	CHECK(strstr(printed, "已被删除") != NULL, "already deleted message is shown");
	CHECK(query_long(db, "SELECT COUNT(*) FROM bbs_article_op") == 0, "no op logged for a deleted article");

	reset_case_state();
	set_keys(key_y, 1);
	article.aid = 999;
	CHECK(article_del(&section, &article) == 0, "missing article reports deleted");
	CHECK(strstr(printed, "已被删除") != NULL, "missing article message is shown");

	reset_case_state();
	set_keys(key_y, 1);
	article.aid = 202;
	article.excerption = 0;
	CHECK(article_del(&section, &article) == 0, "database excerption refusal wins over the stale copy");
	CHECK(strstr(printed, "无法被删除") != NULL, "excerption refusal is shown");
	CHECK(query_long(db, "SELECT visible FROM bbs WHERE AID = 202") == 1, "excerpted article stays visible");
	CHECK(query_long(db, "SELECT COUNT(*) FROM bbs_article_op WHERE AID = 202") == 0, "refusal logs nothing");

	printf("Testing #3: self delete of a root article hides the thread ...\n");
	reset_case_state();
	set_keys(key_bad_then_y, 2);
	article.aid = 200;
	article.tid = 0;
	article.uid = 7;
	article.excerption = 0;
	/* reset 202 visibility expectation only; commit the earlier read lock */
	CHECK(run_sql(db, "COMMIT") == 0, "close any open transaction");
	CHECK(article_del(&section, &article) == 1, "self delete succeeds");
	CHECK(key_script_pos == 2, "invalid key is skipped before Y");
	CHECK(query_long(db, "SELECT visible FROM bbs WHERE AID = 200") == 0, "root hidden");
	CHECK(query_long(db, "SELECT reply_count FROM bbs WHERE AID = 200") == 0, "root reply count cleared");
	CHECK(query_long(db, "SELECT m_del FROM bbs WHERE AID = 200") == 0, "self delete is not marked as moderator delete");
	CHECK(query_long(db, "SELECT visible FROM bbs WHERE AID = 201") == 0, "reply hidden with its root");
	CHECK(query_long(db, "SELECT m_del FROM bbs WHERE AID = 201") == 0, "reply is not moderator deleted");
	CHECK(query_long(db, "SELECT exp FROM user_pubinfo WHERE UID = 7") == 80, "root self delete costs 20 exp");
	CHECK(query_long(db, "SELECT COUNT(*) FROM bbs_article_op WHERE AID = 200 AND UID = 7 AND type = 'D' "
						 "AND op_ip = '10.0.0.5'") == 1,
		  "self delete logs D");
	CHECK(press_count == 1 && strstr(printed, "删除成功") != NULL, "success is shown");

	printf("Testing #4: self delete of a reply decrements the thread ...\n");
	reset_case_state();
	set_keys(key_y, 1);
	article.aid = 301;
	article.tid = 300;
	article.uid = 7;
	CHECK(article_del(&section, &article) == 1, "reply self delete succeeds");
	CHECK(query_long(db, "SELECT visible FROM bbs WHERE AID = 301") == 0, "reply hidden");
	CHECK(query_long(db, "SELECT visible FROM bbs WHERE AID = 300") == 1, "head remains");
	CHECK(query_long(db, "SELECT reply_count FROM bbs WHERE AID = 300") == 1, "head reply count decremented");
	CHECK(query_long(db, "SELECT exp FROM user_pubinfo WHERE UID = 7") == 75, "reply self delete costs 5 exp");
	CHECK(query_long(db, "SELECT COUNT(*) FROM bbs_article_op WHERE AID = 301 AND type = 'D'") == 1, "reply self delete logs D");
	CHECK(query_long(db, "SELECT COUNT(*) FROM bbs_msg WHERE type = 'sysop'") == 0,
		  "self delete sends no sysop notification");

	printf("Testing #5: moderator delete of another user's articles ...\n");
	reset_case_state();
	set_keys(key_y, 1);
	article.aid = 400;
	article.tid = 0;
	article.uid = 10;
	CHECK(article_del(&section, &article) == 1, "root moderator delete succeeds");
	CHECK(query_long(db, "SELECT visible FROM bbs WHERE AID = 400") == 0, "root hidden");
	CHECK(query_long(db, "SELECT m_del FROM bbs WHERE AID = 400") == 1, "root marked moderator deleted");
	CHECK(query_long(db, "SELECT visible FROM bbs WHERE AID = 401") == 0, "reply hidden with root");
	CHECK(query_long(db, "SELECT m_del FROM bbs WHERE AID = 401") == 1, "reply marked moderator deleted");
	CHECK(query_long(db, "SELECT exp FROM user_pubinfo WHERE UID = 7") == 25, "moderator root delete costs 50 exp");
	CHECK(query_long(db, "SELECT exp FROM user_pubinfo WHERE UID = 10") == 50, "author exp is untouched");
	CHECK(query_long(db, "SELECT COUNT(*) FROM bbs_article_op WHERE AID = 400 AND UID = 7 AND type = 'X'") == 1,
		  "moderator delete logs X");
	{
		char sql_buf[1024];

		snprintf(sql_buf, sizeof(sql_buf),
				 "SELECT COUNT(*) FROM bbs_msg WHERE type = 'sysop' AND fromUID = %d AND toUID = 10 "
				 "AND subject = '' AND send_ip = '10.0.0.5' "
				 "AND content = '您所发表的[article 400]400[/url]号文章，违反了本论坛的相关规定，"
				 "现已被移至“回收站”。[align right]执行人：[user 7]mod[/user][/align]'",
				 BBS_sys_id);
		CHECK(query_long(db, sql_buf) == 1, "moderator root delete notifies author");
	}

	reset_case_state();
	set_keys(key_y, 1);
	article.aid = 501;
	article.tid = 500;
	article.uid = 10;
	CHECK(article_del(&section, &article) == 1, "reply moderator delete succeeds");
	CHECK(query_long(db, "SELECT visible FROM bbs WHERE AID = 501") == 0, "reply hidden");
	CHECK(query_long(db, "SELECT m_del FROM bbs WHERE AID = 501") == 1, "reply marked moderator deleted");
	CHECK(query_long(db, "SELECT visible FROM bbs WHERE AID = 500") == 1, "head remains");
	CHECK(query_long(db, "SELECT reply_count FROM bbs WHERE AID = 500") == 0, "head reply count decremented");
	CHECK(query_long(db, "SELECT exp FROM user_pubinfo WHERE UID = 7") == 10, "moderator reply delete costs 15 exp");
	CHECK(query_long(db, "SELECT COUNT(*) FROM bbs_article_op WHERE AID = 501 AND type = 'X'") == 1,
		  "moderator reply delete logs X");
	{
		char sql_buf[1024];

		snprintf(sql_buf, sizeof(sql_buf),
				 "SELECT COUNT(*) FROM bbs_msg WHERE type = 'sysop' AND fromUID = %d AND toUID = 10 "
				 "AND subject = '' AND send_ip = '10.0.0.5' "
				 "AND content = '您所发表的[article 501]501[/url]号文章，违反了本论坛的相关规定，"
				 "现已被移至“回收站”。[align right]执行人：[user 7]mod[/user][/align]'",
				 BBS_sys_id);
		CHECK(query_long(db, sql_buf) == 1, "moderator reply delete notifies author");
	}

	printf("Testing #6: database failures ...\n");
	reset_case_state();
	set_keys(key_y, 1);
	test_db = NULL;
	article.aid = 300;
	article.tid = 0;
	article.uid = 7;
	article.excerption = 0;
	CHECK(article_del(&section, &article) == -1, "missing connection returns -1");
	test_db = db;

	CHECK(run_sql(db, "DROP TEMPORARY TABLE bbs_article_op") == 0, "drop op log to force insert error");
	reset_case_state();
	set_keys(key_y, 1);
	CHECK(article_del(&section, &article) == -1, "SQL failure propagates as -1");

	mysql_close(db);

	printf("article_del_db: %d of %d checks passed\n", check_count - failed_count, check_count);

	log_end();
	unlink("~test_article_del_db.log");
	unlink("~test_article_del_db_error.log");

	return (failed_count == 0 ? 0 : 1);
}
