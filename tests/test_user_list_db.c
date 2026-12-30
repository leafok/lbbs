/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * test_user_list_db
 *   - DB-tier tester for user list / online list loading and lookup
 *
 * Copyright (C) 2004-2005, 2025-2026  Ling YE <leaflet@leafok.com>
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "backend.h"
#include "bbs.h"
#include "common.h"
#include "database.h"
#include "log.h"
#include "trie_dict.h"
#include "user_list.h"
#include "user_priv.h"
#include "user_stat.h"
#include <mysql.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static MYSQL *test_db = NULL;

#define db_open() test_db
#define mysql_close(conn) ((void)(conn))
#include <user_list.c>
#include <backend_leafok_user_list.c>
#undef db_open
#undef mysql_close
#include <backend_user_list.c>

int backend_phpbb_user_list_load(USER_LIST *p_list)
{
	(void)p_list;
	return -1;
}

int backend_phpbb_user_online_list_load(USER_ONLINE_LIST *p_online_list, int *p_login_count)
{
	(void)p_online_list;
	(void)p_login_count;
	return -1;
}

static const char USER_SHM_FILE[] = "~test_ul_db_user.dat";
static const char TRIE_SHM_FILE[] = "~test_ul_db_trie.dat";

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

static int create_tables(MYSQL *db)
{
	static const char *ddl[] = {
		"DROP TEMPORARY TABLE IF EXISTS user_list, user_pubinfo, user_reginfo, user_online, user_login_log",
		"CREATE TEMPORARY TABLE user_list (UID mediumint NOT NULL PRIMARY KEY, username varchar(20) NOT NULL, "
		" enable tinyint NOT NULL DEFAULT 1) ENGINE=InnoDB",
		"CREATE TEMPORARY TABLE user_pubinfo (UID mediumint NOT NULL PRIMARY KEY, nickname varchar(40) DEFAULT NULL, "
		" gender char(1) DEFAULT NULL, gender_pub tinyint DEFAULT 0, life int DEFAULT NULL, exp int DEFAULT NULL, "
		" visit_count int DEFAULT NULL, last_login_dt datetime DEFAULT NULL, last_logout_dt datetime DEFAULT NULL, "
		" introduction mediumtext) ENGINE=InnoDB",
		"CREATE TEMPORARY TABLE user_reginfo (UID mediumint NOT NULL PRIMARY KEY, signup_dt datetime DEFAULT NULL, "
		" birthday datetime DEFAULT NULL) ENGINE=InnoDB",
		"CREATE TEMPORARY TABLE user_online (SID varchar(32) NOT NULL PRIMARY KEY, UID mediumint NOT NULL DEFAULT 0, "
		" ip varchar(45) DEFAULT NULL, current_action varchar(20) DEFAULT '', "
		" login_tm datetime DEFAULT NULL, last_tm datetime DEFAULT NULL) ENGINE=InnoDB",
		"CREATE TEMPORARY TABLE user_login_log (ID int NOT NULL AUTO_INCREMENT PRIMARY KEY) ENGINE=InnoDB",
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

static void seed_users(MYSQL *db)
{
	CHECK(run_sql(db, "INSERT INTO user_list (UID, username, enable) VALUES "
					  "(1, 'alice', 1), (2, 'bob', 1), (3, 'carol', 1), (4, 'dave', 0), "
					  "(5, 'alicia', 1), (6, 'amy', 1)") == 0,
		  "seed users");
	CHECK(run_sql(db, "INSERT INTO user_pubinfo (UID, nickname, gender, gender_pub, life, exp, visit_count, "
					  "last_login_dt, last_logout_dt, introduction) VALUES "
					  "(1, 'Alice', 'M', 1, 333, 100, 5, '2024-01-01 00:00:00', '2024-01-02 00:00:00', 'Hello intro'),"
					  "(2, 'Bob', 'F', 0, 10, 20, 1, '2024-02-01 00:00:00', NULL, NULL),"
					  "(3, 'Carol', 'M', 1, 30, 40, 2, NULL, NULL, ''),"
					  "(4, 'Dave', 'M', 1, 50, 60, 3, NULL, NULL, NULL),"
					  "(5, 'Alicia', 'F', 1, 60, 70, 4, NULL, NULL, NULL),"
					  "(6, 'Amy', 'F', 1, 70, 80, 6, NULL, NULL, NULL)") == 0,
		  "seed user_pubinfo");
	CHECK(run_sql(db, "INSERT INTO user_reginfo (UID, signup_dt, birthday) VALUES "
					  "(1, '2020-01-01 00:00:00', '1990-05-01 00:00:00'),"
					  "(2, '2021-01-01 00:00:00', NULL),"
					  "(3, '2022-01-01 00:00:00', NULL),"
					  "(4, '2023-01-01 00:00:00', NULL),"
					  "(5, '2023-02-01 00:00:00', NULL),"
					  "(6, '2023-03-01 00:00:00', NULL)") == 0,
		  "seed user_reginfo");
}

static void reset_db(MYSQL *db)
{
	CHECK(create_tables(db) == 0, "create temporary tables");
	seed_users(db);
}

static void setup_trie_and_pool(void)
{
	FILE *fp;

	if ((fp = fopen(TRIE_SHM_FILE, "w")) != NULL)
	{
		fclose(fp);
	}
	if ((fp = fopen(USER_SHM_FILE, "w")) != NULL)
	{
		fclose(fp);
	}
	trie_dict_init(TRIE_SHM_FILE, TRIE_NODE_PER_POOL);
	CHECK(user_list_pool_init(USER_SHM_FILE) == 0, "user list pool init");
}

static void cleanup_trie_and_pool(void)
{
	user_list_pool_cleanup();
	trie_dict_cleanup();
	unlink(USER_SHM_FILE);
	unlink(TRIE_SHM_FILE);
}

int main(int argc, char *argv[])
{
	const char *host = getenv("LBBS_TEST_DB_HOST");
	const char *user = getenv("LBBS_TEST_DB_USER");
	const char *password = getenv("LBBS_TEST_DB_PASSWORD");
	const char *database = getenv("LBBS_TEST_DB_DATABASE");
	MYSQL *db;
	USER_INFO users[20];
	USER_INFO u;
	USER_ONLINE_INFO online_users[20];
	USER_ONLINE_INFO ou;
	int32_t uid_list[10];
	char username_list[10][BBS_username_max_len + 1];
	char intro_buf[64];
	int user_count = 0;
	int page_count = 0;
	int guest_cnt = 0;
	int login_cnt = 0;
	int cnt = 0;

	(void)argc;
	(void)argv;

	if (host == NULL || user == NULL || password == NULL || database == NULL)
	{
		printf("SKIP: set LBBS_TEST_DB_HOST/USER/PASSWORD/DATABASE to run the DB tier\n");
		return 0;
	}

	if (log_begin("~test_user_list_db.log", "~test_user_list_db_error.log") < 0)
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

	printf("Testing #1: pool guards and user list load ...\n");
	setup_trie_and_pool();
	CHECK(user_list_pool_init(USER_SHM_FILE) == -1, "double pool init is refused");
	reset_db(db);

	CHECK(user_list_load(NULL) == -1, "NULL list is rejected by load");
	CHECK(user_online_list_load(NULL, &login_cnt) == -1, "NULL list is rejected by online load");
	CHECK(backend_leafok_user_list_load(NULL) == -1, "NULL list is rejected by leafok load");
	CHECK(backend_leafok_user_online_list_load(NULL, NULL) == -1, "NULL list is rejected by leafok online load");

	CHECK(user_list_pool_reload(0) == 0, "user list reload succeeds");
	CHECK(get_user_list_count(&cnt) == 0 && cnt == 5, "five enabled users are loaded");
	CHECK(get_user_list_count(NULL) == -1, "NULL user count pointer is rejected");
	CHECK(query_user_list(0, 20, users, &user_count, &page_count) == 0 && user_count == 5 && page_count == 1,
		  "query_user_list returns the loaded users");
	CHECK(strcmp(users[0].username, "alice") == 0 && strcmp(users[1].username, "alicia") == 0 &&
			  strcmp(users[2].username, "amy") == 0 && strcmp(users[3].username, "bob") == 0 &&
			  strcmp(users[4].username, "carol") == 0,
		  "users are ordered by username and disabled users are excluded");
	CHECK(users[0].uid == 1 && users[0].id == 0 && strcmp(users[0].nickname, "Alice") == 0 &&
			  users[0].gender == 'M' && users[0].gender_pub == 1 && users[0].life == 333 &&
			  users[0].exp == 100 && users[0].visit_count == 5,
		  "public fields are loaded");
	CHECK(users[0].signup_dt != 0 && users[0].last_login_dt != 0 && users[0].last_logout_dt != 0 &&
			  users[0].birthday != 0,
		  "timestamps are loaded");
	CHECK(strcmp(users[0].intro, "Hello intro") == 0 && users[3].intro != NULL && users[3].intro[0] == '\0',
		  "introductions are loaded and NULL becomes empty");

	printf("Testing #2: user lookup functions ...\n");
	CHECK(query_user_info_by_uid(1, &u, intro_buf, sizeof(intro_buf)) == 1 && u.uid == 1 &&
			  strcmp(intro_buf, "Hello intro") == 0 && strcmp(u.intro, "Hello intro") == 0,
		  "lookup by uid copies the introduction");
	CHECK(query_user_info_by_uid(2, &u, NULL, 0) == 1 && strcmp(u.username, "bob") == 0, "lookup by uid without intro buffer");
	CHECK(query_user_info_by_uid(4, &u, NULL, 0) == 0, "disabled user is not found");
	CHECK(query_user_info_by_uid(999, &u, NULL, 0) == 0, "missing uid is not found");
	CHECK(query_user_info_by_uid(1, NULL, NULL, 0) == -1, "NULL user output is rejected");
	CHECK(query_user_info_by_uid(0, &u, NULL, 0) == 0, "uid 0 is not found");

	CHECK(query_user_info_by_username("ali", 10, uid_list, username_list) == 2 &&
			  uid_list[0] == 1 && uid_list[1] == 5 && strcmp(username_list[0], "alice") == 0 &&
			  strcmp(username_list[1], "alicia") == 0,
		  "prefix lookup finds both alice and alicia");
	CHECK(query_user_info_by_username("AL", 10, uid_list, username_list) == 2, "prefix lookup is case insensitive");
	CHECK(query_user_info_by_username("a", 10, uid_list, username_list) == 3, "single-letter prefix finds three users");
	CHECK(query_user_info_by_username("a", 2, uid_list, username_list) == 2, "max_user_cnt truncates the result");
	CHECK(query_user_info_by_username("z", 10, uid_list, username_list) == 0, "unmatched prefix returns 0");
	CHECK(query_user_info_by_username("zzz", 10, uid_list, username_list) == 0, "prefix after all users returns 0");
	CHECK(query_user_info_by_username(NULL, 10, uid_list, username_list) == -1, "NULL prefix is rejected");
	CHECK(query_user_info_by_username("a", 10, NULL, username_list) == -1, "NULL uid list is rejected");
	CHECK(query_user_info_by_username("a", 10, uid_list, NULL) == -1, "NULL name list is rejected");

	CHECK(query_user_info(0, &u) == 1 && u.uid == 1, "lookup by sorted id works");
	CHECK(query_user_info(99, &u) == 0, "lookup by out-of-range id returns 0");
	CHECK(query_user_info(0, NULL) == -1, "NULL user is rejected by query_user_info");

	printf("Testing #3: reload changes ...\n");
	CHECK(run_sql(db, "DELETE FROM user_list WHERE UID = 5") == 0, "disable alicia");
	CHECK(run_sql(db, "UPDATE user_pubinfo SET nickname = 'Bobby' WHERE UID = 2") == 0, "rename bob");
	CHECK(user_list_pool_reload(0) == 0, "reload after count change");
	CHECK(query_user_info_by_uid(5, &u, NULL, 0) == 0, "removed user disappears");
	CHECK(query_user_info_by_uid(2, &u, NULL, 0) == 1 && strcmp(u.nickname, "Bobby") == 0, "changed nickname is visible");

	CHECK(run_sql(db, "UPDATE user_pubinfo SET nickname = 'Caz' WHERE UID = 3") == 0, "rename carol");
	CHECK(user_list_pool_reload(0) == 0, "reload without count or tail change");
	CHECK(query_user_info_by_uid(3, &u, NULL, 0) == 1 && strcmp(u.nickname, "Caz") == 0, "same-count reload updates fields");

	printf("Testing #4: online list load ...\n");
	reset_db(db);
	CHECK(user_list_pool_reload(0) == 0, "user list reload before online");
	CHECK(run_sql(db, "INSERT INTO user_online (SID, UID, ip, current_action, login_tm, last_tm) VALUES "
					  "('guest', 0, '1.1.1.1', 'LOGIN', DATE_SUB(NOW(), INTERVAL 200 SECOND), DATE_SUB(NOW(), INTERVAL 1 SECOND)),"
					  "('s-alice', 1, '2.2.2.2', 'LOGIN', DATE_SUB(NOW(), INTERVAL 120 SECOND), DATE_SUB(NOW(), INTERVAL 120 SECOND)),"
					  "('s-bob', 2, '3.3.3.3', '', DATE_SUB(NOW(), INTERVAL 100 SECOND), DATE_SUB(NOW(), INTERVAL 10 SECOND)),"
					  "('s-carol', 3, '4.4.4.4', 'VIEW_ARTICLE', DATE_SUB(NOW(), INTERVAL 60 SECOND), DATE_SUB(NOW(), INTERVAL 5 SECOND)),"
					  "('s-stale', 1, '5.5.5.5', 'LOGIN', DATE_SUB(NOW(), INTERVAL 2000 SECOND), DATE_SUB(NOW(), INTERVAL 1000 SECOND))") == 0,
		  "seed online rows");
	CHECK(run_sql(db, "INSERT INTO user_login_log (ID) VALUES (41), (42)") == 0, "seed login log");

	CHECK(user_list_pool_reload(1) == 0, "online reload succeeds");
	CHECK(get_user_online_list_count(&cnt, &guest_cnt) == 0 && cnt == 3 && guest_cnt == 1,
		  "online counts exclude stale rows and count guests");
	CHECK(get_user_online_list_count(NULL, &guest_cnt) == -1 &&
			  get_user_online_list_count(&cnt, NULL) == -1,
		  "NULL count pointers are rejected");
	CHECK(get_user_login_count(&login_cnt) == 0 && login_cnt == 42, "login count follows the last log id");
	CHECK(get_user_login_count(NULL) == -1, "NULL login count pointer is rejected");

	CHECK(query_user_online_list(0, 20, online_users, &user_count, &page_count) == 0 && user_count == 3 &&
			  page_count == 1,
		  "query_user_online_list returns the online users");
	CHECK(strcmp(online_users[0].session_id, "s-carol") == 0 && online_users[0].user_info.uid == 3 &&
			  online_users[0].current_action_title != NULL &&
			  strcmp(online_users[0].current_action_title, "阅读文章") == 0,
		  "newest session comes first with its action title");
	CHECK(strcmp(online_users[1].session_id, "s-bob") == 0 && strcmp(online_users[1].current_action, "") == 0 &&
			  online_users[1].current_action_title != NULL &&
			  online_users[1].current_action_title[0] == '\0',
		  "empty action gets an empty title");
	CHECK(strcmp(online_users[2].session_id, "s-alice") == 0 && strcmp(online_users[2].ip, "2.2.2.2") == 0 &&
			  online_users[2].login_tm != 0 && online_users[2].last_tm != 0,
		  "session fields are loaded");

	CHECK(query_user_online_info(0, &ou) == 1 && strcmp(ou.session_id, "s-carol") == 0, "online lookup by id");
	CHECK(query_user_online_info(99, &ou) == 0, "online lookup out of range returns 0");
	CHECK(query_user_online_info(0, NULL) == -1, "NULL online output is rejected");
	CHECK(query_user_online_info_by_uid(1, online_users, &user_count, 0) == 1 && user_count == 1 &&
			  strcmp(online_users[0].session_id, "s-alice") == 0,
		  "online lookup by uid finds only the fresh session");

	CHECK(run_sql(db, "DELETE FROM user_login_log") == 0, "clear login log");
	CHECK(user_list_pool_reload(1) == 0 && get_user_login_count(&login_cnt) == 0 && login_cnt == 0,
		  "empty login log resets the login count");

	printf("Testing #5: external online list publishing ...\n");
	{
		USER_ONLINE_LIST *src = calloc(1, sizeof(*src));
		CHECK(src != NULL, "allocate source online list");
		if (src != NULL)
		{
			src->guest_count = 7;
			src->user_count = 6;

			src->users[0].user_info.uid = 3;
			strcpy(src->users[0].user_info.username, "carol");
			strcpy(src->users[0].user_info.nickname, "Caz");
			src->users[0].user_info.intro = "stale";
			memset(src->users[0].session_id, 'S', sizeof(src->users[0].session_id));
			memset(src->users[0].ip, 'I', sizeof(src->users[0].ip));
			strcpy(src->users[0].current_action, "VIEW_ARTICLE");
			src->users[0].login_tm = 111;
			src->users[0].last_tm = 222;

			src->users[1].user_info.uid = 1;
			strcpy(src->users[1].user_info.username, "alice");
			strcpy(src->users[1].session_id, "s-alice");
			strcpy(src->users[1].ip, "2.2.2.2");
			src->users[1].login_tm = 10;
			src->users[1].last_tm = 50;

			src->users[2].user_info.uid = 0;
			strcpy(src->users[2].session_id, "s-guest");
			strcpy(src->users[2].current_action, "LOGIN");

			src->users[3].user_info.uid = 2;
			strcpy(src->users[3].user_info.username, "bob");
			strcpy(src->users[3].session_id, "s-unknown");
			strcpy(src->users[3].current_action, "NOT_REAL");

			src->users[4].user_info.uid = 5;
			strcpy(src->users[4].user_info.username, "alicia");
			strcpy(src->users[4].session_id, "s-alicia");
			strcpy(src->users[4].ip, "3.3.3.3");
			strcpy(src->users[4].current_action, "LOGIN");
			src->users[4].login_tm = 40;
			src->users[4].last_tm = 100;

			src->users[5].user_info.uid = 6;
			strcpy(src->users[5].session_id, "s-long-action");
			memset(src->users[5].current_action, 'A', sizeof(src->users[5].current_action));

			CHECK(user_list_pool_replace_online(NULL) == -1, "NULL source is rejected");
			src->user_count = -1;
			CHECK(user_list_pool_replace_online(src) == -1, "negative user count is rejected");
			src->user_count = BBS_max_user_online_count + 1;
			CHECK(user_list_pool_replace_online(src) == -1, "oversized user count is rejected");
			src->user_count = 6;
			src->guest_count = -1;
			CHECK(user_list_pool_replace_online(src) == -1, "negative guest count is rejected");
			src->guest_count = 7;

			CHECK(user_list_pool_replace_online(src) == 0, "external online list publish succeeds");
			CHECK(get_user_online_list_count(&cnt, &guest_cnt) == 0 && cnt == 5 && guest_cnt == 7,
				  "invalid rows are skipped and unknown actions are kept");
			CHECK(query_user_online_list(0, 20, online_users, &user_count, &page_count) == 0 &&
					  user_count == 5 && page_count == 1,
				  "published online list is queryable");

			CHECK(online_users[0].id == 0 && online_users[0].user_info.id == 0 &&
					  online_users[0].user_info.uid == 3 &&
					  strcmp(online_users[0].user_info.username, "carol") == 0 &&
					  strcmp(online_users[0].user_info.nickname, "Caz") == 0 &&
					  online_users[0].user_info.intro != NULL && online_users[0].user_info.intro[0] == '\0' &&
					  strcmp(online_users[0].current_action, "VIEW_ARTICLE") == 0 &&
					  online_users[0].current_action_title != NULL &&
					  strcmp(online_users[0].current_action_title, "阅读文章") == 0 &&
					  online_users[0].login_tm == 111 && online_users[0].last_tm == 222,
				  "published row keeps user fields and resolves action title");
			CHECK(strlen(online_users[0].session_id) == BBS_session_id_length &&
					  strlen(online_users[0].ip) == IP_ADDR_LEN - 1,
				  "session id and ip are truncated with NUL termination");
			CHECK(online_users[1].id == 1 && online_users[1].user_info.uid == 1 &&
					  strcmp(online_users[1].current_action, "") == 0 &&
					  online_users[1].current_action_title != NULL &&
					  online_users[1].current_action_title[0] == '\0',
				  "empty action gets an empty title");
			CHECK(online_users[2].id == 2 && online_users[2].user_info.uid == 2 &&
					  online_users[2].user_info.id == 2 &&
					  strcmp(online_users[2].user_info.username, "bob") == 0 &&
					  strcmp(online_users[2].session_id, "s-unknown") == 0 &&
					  strcmp(online_users[2].current_action, "NOT_REAL") == 0 &&
					  online_users[2].current_action_title == NULL,
				  "unknown action keeps user row with raw action and NULL title");
			CHECK(online_users[3].id == 3 && online_users[3].user_info.uid == 5 &&
					  online_users[3].user_info.id == 3 &&
					  strcmp(online_users[3].session_id, "s-alicia") == 0 &&
					  strcmp(online_users[3].ip, "3.3.3.3") == 0 &&
					  strcmp(online_users[3].current_action_title, "进入大厅") == 0,
				  "valid rows after kept rows are compacted");
			CHECK(online_users[4].id == 4 && online_users[4].user_info.uid == 6 &&
					  strcmp(online_users[4].session_id, "s-long-action") == 0 &&
					  strlen(online_users[4].current_action) == BBS_current_action_max_len &&
					  online_users[4].current_action_title == NULL,
				  "long action is truncated with NUL termination and kept");
			CHECK(query_user_online_info_by_uid(5, online_users, &user_count, 0) == 1 && user_count == 1 &&
					  strcmp(online_users[0].session_id, "s-alicia") == 0 &&
					  online_users[0].id == 3,
				  "published uid index finds the published row");
			CHECK(query_user_online_info_by_uid(2, online_users, &user_count, 0) == 1 && user_count == 1 &&
					  strcmp(online_users[0].session_id, "s-unknown") == 0 &&
					  online_users[0].current_action_title == NULL,
				  "unknown-action row is present in the index");

			src->user_count = 0;
			src->guest_count = 0;
			CHECK(user_list_pool_replace_online(src) == 0, "empty online list publish succeeds");
			CHECK(get_user_online_list_count(&cnt, &guest_cnt) == 0 && cnt == 0 && guest_cnt == 0,
				  "empty online list clears counts");
			free(src);
		}
	}

	printf("Testing #6: database failure paths ...\n");
	test_db = NULL;
	CHECK(user_list_pool_reload(0) == -1, "reload without connection returns -1");
	test_db = db;

	CHECK(run_sql(db, "DROP TEMPORARY TABLE user_list") == 0, "drop user_list");
	CHECK(user_list_pool_reload(0) == -2, "user list query failure returns -2");

	reset_db(db);
	CHECK(run_sql(db, "DROP TEMPORARY TABLE user_online") == 0, "drop user_online");
	CHECK(user_list_pool_reload(1) == -2, "online query failure returns -2");

	reset_db(db);
	CHECK(user_list_pool_reload(0) == 0, "user list reload again");
	CHECK(run_sql(db, "DROP TEMPORARY TABLE user_login_log") == 0, "drop user_login_log");
	CHECK(user_list_pool_reload(1) == -2, "login count failure returns -2");

	cleanup_trie_and_pool();
	CHECK(user_list_pool_reload(0) == -1, "reload after cleanup returns -1");
	{
		USER_ONLINE_LIST *empty_src = calloc(1, sizeof(*empty_src));
		CHECK(empty_src != NULL, "allocate empty source online list");
		if (empty_src != NULL)
		{
			CHECK(user_list_pool_replace_online(empty_src) == -1, "replace after cleanup returns -1");
			free(empty_src);
		}
	}

	mysql_close(db);

	printf("user_list_db: %d of %d checks passed\n", check_count - failed_count, check_count);

	log_end();
	unlink("~test_user_list_db.log");
	unlink("~test_user_list_db_error.log");

	return (failed_count == 0 ? 0 : 1);
}
