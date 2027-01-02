/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * test_login_db
 *   - DB-tier tester for login.c (authentication, user info, online tracking)
 *
 * Copyright (C) 2004-2005, 2025-2027  Ling YE <leaflet@leafok.com>
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "article_favor.h"
#include "article_view_log.h"
#include "bbs.h"
#include "backend_leafok_login.h"
#include "common.h"
#include "database.h"
#include "io.h"
#include "ip_mask.h"
#include "log.h"
#include "login.h"
#include "mail_unread.h"
#include "screen.h"
#include "section_favor.h"
#include "user_friend.h"
#include "user_priv.h"
#include <mysql.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static MYSQL *test_db = NULL;
static const char MAIL_UNREAD_SHM_FILE[] = "~test_login_db_mail_unread.dat";

#define db_open() test_db
#define mysql_close(conn) ((void)(conn))
#include <login.c>
#include <backend_leafok_login.c>
#undef db_open
#undef mysql_close

ARTICLE_VIEW_LOG BBS_article_view_log;
ARTICLE_FAVOR BBS_article_favor;
SECTION_FAVOR BBS_section_favor;
USER_FRIEND BBS_user_friend;
int BBS_register_pending = 0;

int article_view_log_load_db(MYSQL *db, int uid, ARTICLE_VIEW_LOG *p_view_log, int keep_inc)
{
	(void)db;
	(void)uid;
	(void)p_view_log;
	(void)keep_inc;
	return 0;
}

int article_view_log_save_inc_db(MYSQL *db, const ARTICLE_VIEW_LOG *p_view_log)
{
	(void)db;
	(void)p_view_log;
	return 0;
}

int article_view_log_unload(ARTICLE_VIEW_LOG *p_view_log)
{
	(void)p_view_log;
	return 0;
}

int article_favor_load_db(MYSQL *db, int uid, ARTICLE_FAVOR *p_favor, int keep_inc)
{
	(void)db;
	(void)uid;
	(void)p_favor;
	(void)keep_inc;
	return 0;
}

int article_favor_save_inc_db(MYSQL *db, const ARTICLE_FAVOR *p_favor)
{
	(void)db;
	(void)p_favor;
	return 0;
}

int article_favor_unload(ARTICLE_FAVOR *p_favor)
{
	if (p_favor == NULL)
	{
		return -1;
	}
	p_favor->aid_base_cnt = 0;
	p_favor->aid_inc_cnt = 0;
	return 0;
}

int section_favor_load_db(MYSQL *db, int uid, SECTION_FAVOR *p_favor, int keep_inc)
{
	(void)db;
	(void)uid;
	(void)p_favor;
	(void)keep_inc;
	return 0;
}

int section_favor_save_inc_db(MYSQL *db, const SECTION_FAVOR *p_favor)
{
	(void)db;
	(void)p_favor;
	return 0;
}

int section_favor_unload(SECTION_FAVOR *p_favor)
{
	if (p_favor == NULL)
	{
		return -1;
	}
	p_favor->sid_base_cnt = 0;
	p_favor->sid_inc_cnt = 0;
	return 0;
}

int user_friend_load_db(MYSQL *db, int uid, USER_FRIEND *p_friend, int keep_inc)
{
	(void)db;
	(void)uid;
	(void)p_friend;
	(void)keep_inc;
	return 0;
}

int user_friend_save_inc_db(MYSQL *db, const USER_FRIEND *p_friend)
{
	(void)db;
	(void)p_friend;
	return 0;
}

int user_friend_unload(USER_FRIEND *p_friend)
{
	if (p_friend == NULL)
	{
		return -1;
	}
	p_friend->fuid_base_cnt = 0;
	p_friend->fuid_inc_cnt = 0;
	return 0;
}

static int user_register_calls = 0;
static int user_register_ret = 0;

int user_register(void)
{
	user_register_calls++;
	return user_register_ret;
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

static int clearscr_count = 0;
static int moveto_count = 0;
static int press_count = 0;
static int iflush_count = 0;
static char print_buf[16384];

void clearscr(void)
{
	clearscr_count++;
}

void moveto(int row, int col)
{
	(void)row;
	(void)col;
	moveto_count++;
}

void clrtoeol(void)
{
}

int prints(const char *format, ...)
{
	va_list ap;
	size_t used = strlen(print_buf);
	int n;

	va_start(ap, format);
	n = vsnprintf(print_buf + used, sizeof(print_buf) - used, format, ap);
	va_end(ap);
	return n;
}

int iflush(void)
{
	iflush_count++;
	return 0;
}

int press_any_key(void)
{
	press_count++;
	return 0;
}

static int key_ex_script[8];
static int key_ex_len = 0;
static int key_ex_pos = 0;

int press_any_key_ex(const char *msg, int sec)
{
	(void)msg;
	(void)sec;
	if (key_ex_pos < key_ex_len)
	{
		return key_ex_script[key_ex_pos++];
	}
	return KEY_NULL;
}

static char input_queue[12][32];
static int input_queue_len = 0;
static int input_pos = 0;

int str_input(char *buffer, int buffer_length, enum io_echo_t echo_mode)
{
	size_t len;
	const char *s;

	(void)echo_mode;
	if (input_pos >= input_queue_len)
	{
		return -1;
	}
	s = input_queue[input_pos++];
	len = strlen(s);
	if (len + 1 > (size_t)buffer_length)
	{
		len = (size_t)buffer_length - 1;
	}
	memcpy(buffer, s, len);
	buffer[len] = '\0';
	return (int)len;
}

static int display_file_count = 0;
static char display_file_name[128];
static int display_file_eof = -1;

int display_file(const char *filename, int eof_exit)
{
	display_file_count++;
	snprintf(display_file_name, sizeof(display_file_name), "%s", filename != NULL ? filename : "");
	display_file_eof = eof_exit;
	return 0;
}

static void queue_input(const char *text)
{
	snprintf(input_queue[input_queue_len], sizeof(input_queue[0]), "%s", text);
	input_queue_len++;
}

static void set_keys_ex(const int *keys, int count)
{
	memcpy(key_ex_script, keys, (size_t)count * sizeof(int));
	key_ex_len = count;
	key_ex_pos = 0;
}

static void reset_state(void)
{
	clearscr_count = 0;
	moveto_count = 0;
	press_count = 0;
	iflush_count = 0;
	print_buf[0] = '\0';
	key_ex_len = 0;
	key_ex_pos = 0;
	input_queue_len = 0;
	input_pos = 0;
	display_file_count = 0;
	display_file_name[0] = '\0';
	display_file_eof = -1;
	BBS_username[0] = '\0';
	BBS_nickname[0] = '\0';
	BBS_user_tz[0] = '\0';
	BBS_user_exp = 0;
	BBS_current_action[0] = '\0';
	BBS_current_action_tm = 0;
	BBS_mail_notify_flags = BBS_mail_notify_none;
	BBS_mail_check_tm = 0;
	BBS_mail_seen_private_mid = 0;
	BBS_mail_seen_reply_mid = 0;
	BBS_mail_seen_sysop_mid = 0;
	BBS_mail_slot_index = -1;
	BBS_mail_slot_generation = 0;
	BBS_last_access_tm = 0;
	BBS_login_tm = 0;
	BBS_eula_tm = 0;
	BBS_update_eula = 0;
	SSH_v2 = 0;
	WS_v2 = 0;
	SYS_server_exit = 0;
	user_register_calls = 0;
	user_register_ret = 0;
	strncpy(hostaddr_client, "127.0.0.1", sizeof(hostaddr_client) - 1);
	hostaddr_client[sizeof(hostaddr_client) - 1] = '\0';
	memset(&BBS_priv, 0, sizeof(BBS_priv));
}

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

static char *query_str(MYSQL *db, const char *sql)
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

static void clean_connection(MYSQL *db)
{
	(void)mysql_query(db, "ROLLBACK");
	(void)mysql_query(db, "SET autocommit=1");
}

static int create_tables(MYSQL *db)
{
	static const char *ddl[] = {
		"DROP TEMPORARY TABLE IF EXISTS user_list, user_pubinfo, user_login_log, user_err_login_log, "
		"visit_log, user_online, admin_config, section_master, section_config, section_class, "
		"ban_user_list, bbs_msg",
		"CREATE TEMPORARY TABLE user_list ("
		" UID mediumint NOT NULL PRIMARY KEY, username varchar(20) NOT NULL, password varchar(64) NOT NULL, "
		" temp_password varchar(64) NOT NULL DEFAULT '', "
		" enable tinyint NOT NULL DEFAULT 1, verified tinyint NOT NULL DEFAULT 1, "
		" p_login tinyint NOT NULL DEFAULT 1, p_post tinyint NOT NULL DEFAULT 1, p_msg tinyint NOT NULL DEFAULT 1"
		") ENGINE=InnoDB DEFAULT CHARSET=utf8mb4",
		"CREATE TEMPORARY TABLE user_pubinfo ("
		" UID mediumint NOT NULL PRIMARY KEY, life int DEFAULT NULL, last_login_dt datetime DEFAULT NULL, "
		" last_logout_dt datetime DEFAULT NULL, user_timezone varchar(50) DEFAULT NULL, "
		" exp int DEFAULT NULL, nickname varchar(40) DEFAULT NULL, visit_count int NOT NULL DEFAULT 0"
		") ENGINE=InnoDB DEFAULT CHARSET=utf8mb4",
		"CREATE TEMPORARY TABLE user_login_log ("
		" ID int NOT NULL AUTO_INCREMENT PRIMARY KEY, UID mediumint NOT NULL, login_dt datetime DEFAULT NULL, "
		" login_ip varchar(20) DEFAULT NULL"
		") ENGINE=InnoDB DEFAULT CHARSET=utf8mb4",
		"CREATE TEMPORARY TABLE user_err_login_log ("
		" ID int NOT NULL AUTO_INCREMENT PRIMARY KEY, username varchar(20) DEFAULT NULL, "
		" password varchar(20) DEFAULT NULL, login_dt datetime DEFAULT NULL, login_ip varchar(20) DEFAULT NULL"
		") ENGINE=InnoDB DEFAULT CHARSET=utf8mb4",
		"CREATE TEMPORARY TABLE visit_log ("
		" ID int NOT NULL AUTO_INCREMENT PRIMARY KEY, dt datetime DEFAULT NULL, IP varchar(20) DEFAULT NULL"
		") ENGINE=InnoDB DEFAULT CHARSET=utf8mb4",
		"CREATE TEMPORARY TABLE bbs_msg ("
		" MID int NOT NULL AUTO_INCREMENT PRIMARY KEY, type enum('private','reply','sysop','mention','like') NOT NULL, "
		" fromUID mediumint NOT NULL DEFAULT 0, toUID mediumint NOT NULL DEFAULT 0, "
		" subject varchar(80) NOT NULL DEFAULT '', content longtext, "
		" send_dt datetime NOT NULL DEFAULT CURRENT_TIMESTAMP, send_ip varchar(20) NOT NULL DEFAULT '', "
		" new tinyint UNSIGNED NOT NULL DEFAULT 1, deleted tinyint UNSIGNED NOT NULL DEFAULT 0, "
		" s_deleted tinyint UNSIGNED NOT NULL DEFAULT 0"
		") ENGINE=InnoDB DEFAULT CHARSET=utf8mb4",
		"CREATE TEMPORARY TABLE user_online ("
		" SID varchar(40) NOT NULL PRIMARY KEY, UID mediumint NOT NULL DEFAULT 0, ip varchar(20) DEFAULT NULL, "
		" current_action varchar(20) DEFAULT NULL, login_tm datetime DEFAULT NULL, last_tm datetime DEFAULT NULL"
		") ENGINE=InnoDB DEFAULT CHARSET=utf8mb4",
		"CREATE TEMPORARY TABLE admin_config ("
		" UID mediumint NOT NULL, enable tinyint NOT NULL DEFAULT 1, begin_dt datetime DEFAULT NULL, "
		" end_dt datetime DEFAULT NULL, major tinyint NOT NULL DEFAULT 0"
		") ENGINE=InnoDB DEFAULT CHARSET=utf8mb4",
		"CREATE TEMPORARY TABLE section_master ("
		" SID smallint NOT NULL, UID mediumint NOT NULL, enable tinyint NOT NULL DEFAULT 1, "
		" begin_dt datetime DEFAULT NULL, end_dt datetime DEFAULT NULL, major tinyint NOT NULL DEFAULT 0"
		") ENGINE=InnoDB DEFAULT CHARSET=utf8mb4",
		"CREATE TEMPORARY TABLE section_config ("
		" SID smallint NOT NULL PRIMARY KEY, CID smallint NOT NULL, enable tinyint NOT NULL DEFAULT 1, "
		" exp_get tinyint NOT NULL DEFAULT 0, read_user_level int NOT NULL DEFAULT 0, write_user_level int NOT NULL DEFAULT 0"
		") ENGINE=InnoDB DEFAULT CHARSET=utf8mb4",
		"CREATE TEMPORARY TABLE section_class ("
		" CID smallint NOT NULL PRIMARY KEY, enable tinyint NOT NULL DEFAULT 1"
		") ENGINE=InnoDB DEFAULT CHARSET=utf8mb4",
		"CREATE TEMPORARY TABLE ban_user_list ("
		" SID smallint NOT NULL, UID mediumint NOT NULL, enable tinyint NOT NULL DEFAULT 1, "
		" ban_dt datetime DEFAULT NULL, unban_dt datetime DEFAULT NULL"
		") ENGINE=InnoDB DEFAULT CHARSET=utf8mb4",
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

static int seed_base(MYSQL *db)
{
	if (run_sql(db, "INSERT INTO user_list (UID, username, password, enable, verified, p_login, p_post, p_msg) VALUES "
					"(1, 'alice', SHA2('secret', 256), 1, 1, 1, 1, 1),"
					"(2, 'bob', SHA2('secret', 256), 1, 1, 0, 1, 1),"
					"(3, 'carol', SHA2('secret', 256), 0, 1, 1, 1, 1),"
					"(4, 'admin', SHA2('secret', 256), 1, 1, 1, 1, 1),"
					"(5, 'dead', SHA2('secret', 256), 1, 1, 1, 1, 1),"
					"(6, 'nullu', SHA2('secret', 256), 1, 1, 1, 1, 1)") != 0)
	{
		return -1;
	}
	if (run_sql(db, "INSERT INTO user_pubinfo (UID, life, last_login_dt, user_timezone, exp, nickname, visit_count) VALUES "
					"(1, 333, NOW(), '', 100, 'Alice', 5),"
					"(2, 333, NOW(), '', 50, 'Bob', 0),"
					"(3, 333, NOW(), '', 50, 'Carol', 0),"
					"(4, 333, NOW(), '', 10, 'Admin', 0),"
					"(5, 1, DATE_SUB(NOW(), INTERVAL 10 DAY), '', 10, 'Dead', 0),"
					"(6, 0, NULL, NULL, NULL, NULL, 0)") != 0)
	{
		return -1;
	}
	if (run_sql(db, "INSERT INTO admin_config (UID, enable, begin_dt, end_dt, major) VALUES "
					"(4, 1, DATE_SUB(NOW(), INTERVAL 1 DAY), DATE_ADD(NOW(), INTERVAL 1 DAY), 1)") != 0)
	{
		return -1;
	}
	if (run_sql(db, "INSERT INTO section_class (CID, enable) VALUES (1, 1)") != 0 ||
		run_sql(db, "INSERT INTO section_config (SID, CID, enable, exp_get, read_user_level, write_user_level) "
					"VALUES (1, 1, 1, 1, 0, 0)") != 0)
	{
		return -1;
	}
	return 0;
}

static void reset_tables(MYSQL *db)
{
	clean_connection(db);
	CHECK(create_tables(db) == 0, "create temporary tables");
	CHECK(seed_base(db) == 0, "seed temporary tables");
}

// bbsd fills these in with paths_init(); this tester links common.c but never runs it, so it pins
// the install-layout screen names login.c passes to the display stub
static void path_stubs_set(void)
{
	snprintf(DATA_LOGIN_ERROR, FILE_PATH_LEN, "data/login_error.txt");
	snprintf(DATA_EULA, FILE_PATH_LEN, "data/eula.txt");
}

int main(int argc, char *argv[])
{
	const char *host = getenv("LBBS_TEST_DB_HOST");
	const char *user = getenv("LBBS_TEST_DB_USER");
	const char *password = getenv("LBBS_TEST_DB_PASSWORD");
	const char *database = getenv("LBBS_TEST_DB_DATABASE");
	MYSQL *db;
	char sid[64];
	char expected[256];

	const int key_a[] = {'A'};
	const int key_d[] = {'D'};
	const int key_cr[] = {CR};
	const int key_timeout[] = {KEY_TIMEOUT};
	const int key_null[] = {KEY_NULL};
	const int key_r_a[] = {'R', 'A'};
	const int key_x_d[] = {'X', 'D'};

	(void)argc;
	(void)argv;

	path_stubs_set();

	if (host == NULL || user == NULL || password == NULL || database == NULL)
	{
		printf("SKIP: set LBBS_TEST_DB_HOST/USER/PASSWORD/DATABASE to run the DB tier\n");
		return 0;
	}

	if (log_begin("~test_login_db.log", "~test_login_db_error.log") < 0)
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
	snprintf(sid, sizeof(sid), "Telnet_Process_%d", (int)getpid());

	if (mail_unread_pool_init(MAIL_UNREAD_SHM_FILE) < 0)
	{
		printf("mail_unread_pool_init() failed\n");
		mysql_close(db);
		log_end();
		return -1;
	}

	printf("Testing #1: format validation and missing connection ...\n");
	reset_tables(db);
	reset_state();
	CHECK(check_user_db(test_db, "ab", "secret") == 1 && strstr(print_buf, "格式错误") != NULL, "short username is rejected");
	reset_state();
	CHECK(check_user_db(test_db, "1abc", "secret") == 1, "username starting with a digit is rejected");
	reset_state();
	CHECK(check_user_db(test_db, "bad-name", "secret") == 1, "username with punctuation is rejected");
	reset_state();
	CHECK(check_user_db(test_db, "abcdefghijklm", "secret") == 1, "too-long username is rejected");
	reset_state();
	CHECK(check_user_db(test_db, "alice", "abc") == 1, "short password is rejected");
	reset_state();
	CHECK(check_user_db(test_db, "alice", "secret!") == 1, "password with punctuation is rejected");
	reset_state();
	CHECK(check_user_db(test_db, "alice", "abcdefghijklm") == 1, "too-long password is rejected");
	CHECK(query_long(db, "SELECT COUNT(*) FROM user_err_login_log") == 0, "format rejection writes no error row");

	reset_state();
	test_db = NULL;
	CHECK(check_user_db(test_db, "alice", "secret") == -1, "missing connection returns -1");
	test_db = db;
	clean_connection(db);

	printf("Testing #2: successful login and online tracking ...\n");
	reset_tables(db);
	reset_state();
	CHECK(check_user_db(test_db, "alice", "secret") == 0, "valid credentials log in");
	CHECK(strcmp(BBS_username, "alice") == 0, "session username is set");
	CHECK(BBS_priv.uid == 1 && BBS_priv.level == P_USER, "user privilege is loaded");
	CHECK((BBS_priv.g_priv & (S_DEFAULT | S_POST | S_MSG)) == (S_DEFAULT | S_POST | S_MSG),
		  "p_post and p_msg are reflected in the global privileges");
	CHECK(strcmp(BBS_nickname, "Alice") == 0 && BBS_user_exp == 100, "public info is loaded");
	CHECK(BBS_login_tm > 0 && BBS_last_access_tm > 0, "login timestamps are set");
	CHECK(query_long(db, "SELECT COUNT(*) FROM user_login_log WHERE UID = 1 AND login_ip = '127.0.0.1'") == 1,
		  "successful login is logged");
	CHECK(query_long(db, "SELECT COUNT(*) FROM visit_log WHERE IP = '127.0.0.1'") == 1, "visit is logged");
	CHECK(query_long(db, "SELECT visit_count FROM user_pubinfo WHERE UID = 1") == 6, "visit count is bumped");
	snprintf(expected, sizeof(expected), "SELECT COUNT(*) FROM user_online WHERE SID = '%s' AND UID = 1 "
										 "AND current_action = 'LOGIN'", sid);
	CHECK(query_long(db, expected) == 1, "online row is inserted");
	clean_connection(db);

	reset_state();
	CHECK(user_online_update("READ") == 1, "first action update writes");
	CHECK(strcmp(BBS_current_action, "READ") == 0, "current action is remembered");
	snprintf(expected, sizeof(expected), "SELECT current_action FROM user_online WHERE SID = '%s'", sid);
	CHECK(strcmp(query_str(db, expected), "READ") == 0, "action update reaches user_online");
	CHECK(user_online_update("READ") == 0, "same action inside the interval is skipped");
	CHECK(user_online_update(NULL) == 0, "NULL action inside the interval is skipped");
	BBS_current_action_tm = time(NULL) - 1000;
	CHECK(user_online_update(NULL) == 1, "NULL action refreshes after the interval");
	CHECK(user_online_update("A'B") == 1, "action with quote is escaped");
	CHECK(strcmp(query_str(db, expected), "A'B") == 0, "escaped action reaches user_online");
	BBS_current_action_tm = time(NULL) - 1000;
	test_db = NULL;
	CHECK(user_online_update("NEXT") == -1, "action update without connection returns -1");
	test_db = db;

	CHECK(user_online_del(db) == 0, "online row deletion succeeds");
	snprintf(expected, sizeof(expected), "SELECT COUNT(*) FROM user_online WHERE SID = '%s'", sid);
	CHECK(query_long(db, expected) == 0, "own online row is removed");

	// Foreign online row must survive deleting our own
	CHECK(run_sql(db, "INSERT INTO user_online (SID, UID, current_action) VALUES ('other', 2, 'IDLE')") == 0,
		  "seed foreign online row");
	CHECK(user_online_add(db) == 0, "online add succeeds");
	CHECK(query_long(db, expected) == 1 && query_long(db, "SELECT COUNT(*) FROM user_online WHERE SID = 'other'") == 1,
		  "online add keeps other sessions");
	clean_connection(db);

	printf("Testing #3: check_user failure paths ...\n");
	reset_tables(db);
	reset_state();
	CHECK(check_user_db(test_db, "alice", "wrongpass") == 1 && strstr(print_buf, "错误的用户名或密码") != NULL,
		  "wrong password is rejected");
	CHECK(query_long(db, "SELECT COUNT(*) FROM user_err_login_log WHERE username = 'alice' "
						  "AND login_ip = '127.0.0.1'") == 1, "wrong password is logged");
	CHECK(query_long(db, "SELECT COUNT(*) FROM user_login_log") == 0 &&
			   query_long(db, "SELECT COUNT(*) FROM user_online") == 0,
		  "failed login writes no login log or online row");
	clean_connection(db);

	reset_state();
	CHECK(check_user_db(test_db, "carol", "secret") == 1, "disabled account is rejected");
	CHECK(query_long(db, "SELECT COUNT(*) FROM user_err_login_log WHERE username = 'carol'") == 1,
		  "disabled account looks like wrong password");
	clean_connection(db);

	reset_state();
	CHECK(check_user_db(test_db, "bob", "secret") == 1 && strstr(print_buf, "无权登陆") != NULL, "p_login=0 is refused");
	CHECK(query_long(db, "SELECT COUNT(*) FROM user_login_log WHERE UID = 2") == 1,
		  "p_login=0 still logs the login attempt");
	CHECK(query_long(db, "SELECT COUNT(*) FROM user_online WHERE UID = 2") == 0,
		  "p_login=0 gets no online row");
	clean_connection(db);

	// Two errors are allowed; the third locks the account
	CHECK(run_sql(db, "DELETE FROM user_err_login_log") == 0, "clear earlier failure log");
	CHECK(run_sql(db, "INSERT INTO user_err_login_log (username, password, login_dt, login_ip) VALUES "
					  "('alice', 'bad', NOW(), '10.0.0.1'), ('alice', 'bad', NOW(), '10.0.0.1')") == 0,
		  "seed two account failures");
	CHECK(run_sql(db, "UPDATE user_pubinfo SET last_login_dt = DATE_SUB(NOW(), INTERVAL 1 HOUR) WHERE UID = 1") == 0,
		  "move last login before the failures");
	reset_state();
	CHECK(check_user_db(test_db, "alice", "secret") == 0, "two failures still allow login");
	clean_connection(db);
	CHECK(run_sql(db, "DELETE FROM user_err_login_log") == 0, "clear failure log");
	CHECK(run_sql(db, "INSERT INTO user_err_login_log (username, password, login_dt, login_ip) VALUES "
					  "('alice', 'bad', NOW(), '10.0.0.1'), ('alice', 'bad', NOW(), '10.0.0.1'), "
					  "('alice', 'bad', NOW(), '10.0.0.1')") == 0,
		  "seed three account failures");
	reset_state();
	CHECK(check_user_db(test_db, "alice", "secret") == 1 && strstr(print_buf, "账户存在多次失败登陆尝试") != NULL,
		  "three failures lock the account");
	clean_connection(db);

	// Ten failures from the same /24 block every account
	reset_tables(db);
	CHECK(run_sql(db, "INSERT INTO user_err_login_log (username, password, login_dt, login_ip) VALUES "
					  "('x1', 'bad', NOW(), '127.0.0.1'), ('x2', 'bad', NOW(), '127.0.0.1'), "
					  "('x3', 'bad', NOW(), '127.0.0.1'), ('x4', 'bad', NOW(), '127.0.0.1'), "
					  "('x5', 'bad', NOW(), '127.0.0.1'), ('x6', 'bad', NOW(), '127.0.0.1'), "
					  "('x7', 'bad', NOW(), '127.0.0.1'), ('x8', 'bad', NOW(), '127.0.0.1'), "
					  "('x9', 'bad', NOW(), '127.0.0.1'), ('x10', 'bad', NOW(), '127.0.0.1')") == 0,
		  "seed ten source failures");
	reset_state();
	CHECK(check_user_db(test_db, "alice", "secret") == 1 && strstr(print_buf, "来源存在多次失败登陆尝试") != NULL,
		  "ten source failures block login");
	CHECK(query_long(db, "SELECT COUNT(*) FROM user_login_log") == 0, "source block writes no login log");
	clean_connection(db);

	reset_tables(db);
	reset_state();
	CHECK(check_user_db(test_db, "dead", "secret") == 1 && strstr(print_buf, "永远离开了我们的世界") != NULL,
		  "expired account is refused");
	clean_connection(db);

	// EULA update is reported as status 2
	reset_tables(db);
	reset_state();
	BBS_eula_tm = time(NULL) + 1000;
	CHECK(check_user_db(test_db, "alice", "secret") == 2, "login before the agreement update returns 2");
	clean_connection(db);
	BBS_eula_tm = 0;

	// Manager accounts are refused on telnet and allowed over SSH
	reset_tables(db);
	reset_state();
	CHECK(check_user_db(test_db, "admin", "secret") == 1 && strstr(print_buf, "必须使用SSH方式登录") != NULL,
		  "manager is refused on telnet");
	clean_connection(db);
	SSH_v2 = 1;
	reset_state();
	SSH_v2 = 1;
	CHECK(check_user_db(test_db, "admin", "secret") == 0, "manager logs in over SSH");
	CHECK((BBS_priv.level & P_ADMIN_M) != 0, "manager privilege level is loaded");
	clean_connection(db);
	SSH_v2 = 0;

	// SQL failure paths leave the connection cleanable
	CHECK(run_sql(db, "DROP TEMPORARY TABLE user_err_login_log") == 0, "drop failure log");
	reset_state();
	CHECK(check_user_db(test_db, "alice", "secret") == -1, "failure log query error returns -1");
	clean_connection(db);

	reset_tables(db);
	CHECK(run_sql(db, "DROP TEMPORARY TABLE user_login_log") == 0, "drop login log");
	reset_state();
	CHECK(check_user_db(test_db, "alice", "secret") == -1, "login log insert error returns -1");
	clean_connection(db);

	reset_tables(db);
	CHECK(run_sql(db, "DROP TEMPORARY TABLE visit_log") == 0, "drop visit log");
	reset_state();
	CHECK(check_user_db(test_db, "alice", "secret") == -1, "online add failure fails login");
	clean_connection(db);

	printf("Testing #4: load_user_info ...\n");
	reset_tables(db);
	CHECK(load_user_info(db, 999) == -1, "missing public info returns -1");
	reset_state();
	CHECK(load_user_info(db, 1) == 0, "normal public info loads");
	CHECK(strcmp(BBS_nickname, "Alice") == 0 && BBS_user_exp == 100 && strcmp(BBS_user_tz, "") == 0,
		  "public fields are loaded");
	reset_state();
	CHECK(load_user_info(db, 6) == 0, "NULL public fields load as defaults");
	CHECK(BBS_user_exp == 0 && BBS_nickname[0] == '\0' && BBS_user_tz[0] == '\0',
		  "NULL fields become zero and empty strings");
	reset_state();
	CHECK(load_user_info(db, 5) == -3, "expired life returns -3");
	CHECK(run_sql(db, "UPDATE user_pubinfo SET life = 333 WHERE UID = 5") == 0, "make dead user immortal");
	CHECK(load_user_info(db, 5) == 0, "immortal life with an old login is not dead");
	reset_state();
	BBS_eula_tm = time(NULL) + 1000;
	CHECK(load_user_info(db, 1) == -2, "old login relative to EULA returns -2");
	BBS_eula_tm = 0;
	reset_state();
	CHECK(run_sql(db, "DROP TEMPORARY TABLE admin_config") == 0, "drop admin_config");
	CHECK(load_user_info(db, 1) == -1, "privilege load failure returns -1");

	printf("Testing #5: load_guest_info ...\n");
	reset_tables(db);
	reset_state();
	CHECK(load_guest_info_db(test_db) == 0, "guest login succeeds");
	CHECK(strcmp(BBS_username, "guest") == 0 && strcmp(BBS_nickname, "Guest") == 0 && BBS_user_exp == 0,
		  "guest identity is set");
	CHECK(BBS_priv.uid == 0 && BBS_priv.level == P_GUEST, "guest privilege is set");
	snprintf(expected, sizeof(expected), "SELECT COUNT(*) FROM user_online WHERE SID = '%s' AND UID = 0", sid);
	CHECK(query_long(db, expected) == 1, "guest online row is inserted");
	CHECK(query_long(db, "SELECT COUNT(*) FROM visit_log") >= 1, "guest visit is logged");
	clean_connection(db);

	reset_state();
	test_db = NULL;
	CHECK(load_guest_info_db(test_db) == -1, "guest login without connection fails");
	test_db = db;

	reset_tables(db);
	CHECK(run_sql(db, "DROP TEMPORARY TABLE admin_config") == 0, "drop admin_config for guest");
	reset_state();
	CHECK(load_guest_info_db(test_db) == -1, "guest privilege load failure fails login");
	clean_connection(db);

	reset_tables(db);
	CHECK(run_sql(db, "DROP TEMPORARY TABLE visit_log") == 0, "drop visit_log for guest");
	reset_state();
	CHECK(load_guest_info_db(test_db) == -1, "guest online add failure fails login");
	clean_connection(db);

	printf("Testing #6: bbs_login_db ...\n");
	reset_tables(db);
	reset_state();
	queue_input("guest");
	CHECK(bbs_login_db(test_db) == 0 && strcmp(BBS_username, "guest") == 0, "guest username logs in");
	clean_connection(db);

	reset_tables(db);
	reset_state();
	queue_input("new");
	CHECK(bbs_login_db(test_db) == -1 && user_register_calls == 1 && user_register_ret == 0,
		  "successful registration ends the session");
	CHECK(display_file_count == 0, "successful registration does not show the login error notice");
	CHECK(query_long(db, "SELECT COUNT(*) FROM user_login_log") == 0, "new username writes no login");

	reset_tables(db);
	reset_state();
	user_register_ret = -1;
	queue_input("new");
	CHECK(bbs_login_db(test_db) == -1 && user_register_calls == 1 && display_file_count == 0,
		  "cancelled registration also ends the session without a login error");

	reset_tables(db);
	reset_state();
	CHECK(bbs_login_db(test_db) == -1 && display_file_count == 1 && strcmp(display_file_name, DATA_LOGIN_ERROR) == 0,
		  "input EOF ends login and shows the login error notice");

	reset_tables(db);
	reset_state();
	queue_input("alice");
	queue_input("secret");
	CHECK(bbs_login_db(test_db) == 0 && strcmp(BBS_username, "alice") == 0, "scripted password login succeeds");
	CHECK(BBS_login_tm > 0, "bbs_login sets login time");
	clean_connection(db);

	reset_tables(db);
	reset_state();
	queue_input("alice");
	queue_input("wrongpass");
	queue_input("alice");
	queue_input("secret");
	CHECK(bbs_login_db(test_db) == 0 && strcmp(BBS_username, "alice") == 0, "failed attempt is followed by a successful retry");
	CHECK(query_long(db, "SELECT COUNT(*) FROM user_err_login_log WHERE username = 'alice'") == 1,
		  "first failed attempt is recorded");
	clean_connection(db);

	reset_tables(db);
	reset_state();
	queue_input("alice");
	queue_input("wrongpass");
	queue_input("alice");
	queue_input("wrongpass");
	queue_input("alice");
	queue_input("wrongpass");
	CHECK(bbs_login_db(test_db) == -1 && display_file_count == 1 && strcmp(display_file_name, DATA_LOGIN_ERROR) == 0,
		  "three wrong passwords show the login error notice");
	CHECK(input_pos == 6, "all three attempts were consumed");
	clean_connection(db);

	reset_tables(db);
	reset_state();
	BBS_eula_tm = time(NULL) + 1000;
	queue_input("alice");
	queue_input("secret");
	CHECK(bbs_login_db(test_db) == 0 && BBS_update_eula == 1, "EULA-required login sets the update flag");
	clean_connection(db);
	BBS_eula_tm = 0;

	reset_state();
	SYS_server_exit = 1;
	CHECK(bbs_login_db(test_db) == -1 && input_pos == 0 && display_file_count == 1, "shutdown skips login and shows error");
	SYS_server_exit = 0;

	printf("Testing #6b: temporary password change ...\n");
	reset_tables(db);
	reset_state();
	CHECK(run_sql(db, "UPDATE user_list SET password = '', temp_password = SHA2('tempPass1', 256), verified = 0 "
					  "WHERE UID = 1") == 0 &&
			  run_sql(db, "UPDATE user_pubinfo SET life = 10, last_login_dt = NOW() WHERE UID = 1") == 0,
		  "seed temporary password user");
	CHECK(check_user_db(test_db, "alice", "tempPass1") == 3, "temporary password requests a password change");
	CHECK(user_password_change_required() == 1, "temporary password change is marked pending");
	CHECK(query_long(db, "SELECT COUNT(*) FROM user_online WHERE UID = 1") == 0,
		  "temporary password does not add an online session");
	queue_input("weak");
	queue_input("NewPass1");
	queue_input("WrongPass1");
	queue_input("NewPass1");
	queue_input("NewPass1");
	CHECK(user_change_temp_password() == 0, "temporary password change succeeds");
	CHECK(user_password_change_required() == 0, "pending change is cleared");
	CHECK(strstr(print_buf, "密码修改成功") != NULL, "successful password change is reported");
	CHECK(strstr(print_buf, "新密码不符合格式或复杂性要求") != NULL, "weak password error is shown");
	CHECK(strstr(print_buf, "再次输入新密码") != NULL, "confirmation prompt is shown");
	CHECK(strstr(print_buf, "两次输入的密码不一致") != NULL, "confirmation mismatch error is shown");
	CHECK(input_pos == 5, "invalid new password is re-prompted in place and mismatch restarts both fields");
	CHECK(query_long(db, "SELECT COUNT(*) FROM user_list WHERE UID = 1 AND "
					  "password = SHA2('NewPass1', 256) AND temp_password = '' AND verified = 1") == 1,
		  "password, temporary password and verified flag are updated");
	CHECK(query_long(db, "SELECT life FROM user_pubinfo WHERE UID = 1") == 150,
		  "verified temporary-password user gets life 150");
	CHECK(query_long(db, "SELECT COUNT(*) FROM user_login_log WHERE UID = 1") == 1,
		  "temporary password change writes the login log");
	clean_connection(db);

	reset_tables(db);
	reset_state();
	CHECK(user_change_temp_password() == -1, "password change without pending state is refused");

	reset_tables(db);
	reset_state();
	CHECK(run_sql(db, "UPDATE user_list SET password = '', temp_password = SHA2('tempPass1', 256) "
					  "WHERE UID = 1") == 0,
		  "seed temporary password for login wrapper");
	queue_input("alice");
	queue_input("tempPass1");
	queue_input("NewPass1");
	queue_input("NewPass1");
	CHECK(bbs_login_db(test_db) == -1, "temporary-password login ends after password change");
	CHECK(query_long(db, "SELECT COUNT(*) FROM user_list WHERE UID = 1 AND "
					  "password = SHA2('NewPass1', 256) AND temp_password = ''") == 1,
		  "login wrapper changes the temporary password");
	clean_connection(db);

	printf("Testing #7: online helpers edge paths ...\n");
	reset_tables(db);
	reset_state();
	BBS_priv.uid = 1;
	CHECK(user_online_add(db) == 0, "online add inserts");
	snprintf(expected, sizeof(expected), "SELECT COUNT(*) FROM user_online WHERE SID = '%s'", sid);
	CHECK(query_long(db, expected) == 1, "online row exists");
	CHECK(run_sql(db, "DROP TEMPORARY TABLE visit_log") == 0, "drop visit log");
	CHECK(user_online_add(db) == -1, "visit log failure returns -1");
	reset_tables(db);
	CHECK(run_sql(db, "DROP TEMPORARY TABLE user_online") == 0, "drop online table");
	CHECK(user_online_add(db) == -2, "online clean-up failure returns -2");
	CHECK(run_sql(db, "CREATE TEMPORARY TABLE user_online (SID varchar(5) NOT NULL PRIMARY KEY, "
					  "UID mediumint NOT NULL DEFAULT 0, ip varchar(20) DEFAULT NULL, current_action varchar(20), "
					  "login_tm datetime, last_tm datetime) ENGINE=InnoDB") == 0,
		  "recreate online table with a too-short SID");
	CHECK(user_online_add(db) == -3, "online insert failure returns -3");
	clean_connection(db);

	reset_tables(db);
	reset_state();
	BBS_priv.uid = 1;
	CHECK(run_sql(db, "UPDATE user_pubinfo SET last_login_dt = DATE_SUB(NOW(), INTERVAL 100 MINUTE), "
					  "last_logout_dt = NULL, exp = 10 WHERE UID = 1") == 0,
		  "seed old login for exp");
	CHECK(user_online_exp(db) == 0, "online exp update succeeds");
	CHECK(query_long(db, "SELECT exp FROM user_pubinfo WHERE UID = 1") == 30, "online exp grants 20 points in 100 minutes");
	CHECK(query_long(db, "SELECT COUNT(*) FROM user_pubinfo WHERE UID = 1 AND last_logout_dt IS NOT NULL") == 1,
		  "online exp stamps last_logout_dt");
	clean_connection(db);

	CHECK(run_sql(db, "DROP TEMPORARY TABLE user_pubinfo") == 0, "drop user_pubinfo");
	CHECK(user_online_exp(db) == -1, "online exp query failure returns -1");

	reset_tables(db);
	reset_state();
	BBS_priv.uid = 1;
	CHECK(user_online_add(db) == 0, "re-seed online row");
	CHECK(run_sql(db, "DROP TEMPORARY TABLE user_online") == 0, "drop online table for action failure");
	BBS_current_action_tm = time(NULL) - 1000;
	CHECK(user_online_update("READ") == -2, "action update SQL failure returns -2");
	clean_connection(db);

	printf("Testing #8: user_update_agreement ...\n");
	reset_tables(db);
	reset_state();
	BBS_priv.uid = 1;
	set_keys_ex(key_a, 1);
	CHECK(user_update_agreement() == 1, "agreement acceptance returns 1");
	CHECK(display_file_count == 1 && strcmp(display_file_name, DATA_EULA) == 0, "agreement text is shown");
	CHECK(query_long(db, "SELECT visit_count FROM user_pubinfo WHERE UID = 1") == 6,
		  "acceptance bumps visit count");
	CHECK(strstr(print_buf, "接受") != NULL, "acceptance is reported");
	clean_connection(db);

	reset_tables(db);
	reset_state();
	BBS_priv.uid = 1;
	set_keys_ex(key_d, 1);
	CHECK(user_update_agreement() == 0, "agreement rejection returns 0");
	CHECK(query_long(db, "SELECT visit_count FROM user_pubinfo WHERE UID = 1") == 5,
		  "rejection leaves visit count unchanged");
	clean_connection(db);

	reset_tables(db);
	reset_state();
	BBS_priv.uid = 1;
	set_keys_ex(key_cr, 1);
	CHECK(user_update_agreement() == 0, "Enter takes the default reject");
	reset_state();
	BBS_priv.uid = 1;
	set_keys_ex(key_timeout, 1);
	CHECK(user_update_agreement() == 0, "timeout takes the default reject");
	reset_state();
	BBS_priv.uid = 1;
	set_keys_ex(key_null, 1);
	CHECK(user_update_agreement() == -1, "closed input returns -1");

	reset_tables(db);
	reset_state();
	BBS_priv.uid = 1;
	set_keys_ex(key_r_a, 2);
	CHECK(user_update_agreement() == 1, "R redraws then A accepts");
	CHECK(display_file_count == 2, "agreement is displayed again after R");
	CHECK(query_long(db, "SELECT visit_count FROM user_pubinfo WHERE UID = 1") == 6,
		  "accepted after R updates visit count");
	clean_connection(db);

	reset_tables(db);
	reset_state();
	BBS_priv.uid = 1;
	set_keys_ex(key_x_d, 2);
	CHECK(user_update_agreement() == 0, "invalid key is ignored before D");
	CHECK(query_long(db, "SELECT visit_count FROM user_pubinfo WHERE UID = 1") == 5,
		  "reject after invalid key leaves visit count");

	reset_tables(db);
	reset_state();
	BBS_priv.uid = 1;
	set_keys_ex(key_a, 1);
	test_db = NULL;
	CHECK(user_update_agreement() == -1, "acceptance without connection returns -1");
	test_db = db;

	reset_tables(db);
	reset_state();
	BBS_priv.uid = 1;
	CHECK(run_sql(db, "DROP TEMPORARY TABLE user_pubinfo") == 0, "drop user_pubinfo for agreement");
	set_keys_ex(key_a, 1);
	CHECK(user_update_agreement() == -1, "agreement SQL failure returns -1");
	clean_connection(db);

	reset_tables(db);
	reset_state();
	BBS_priv.uid = 1;
	SYS_server_exit = 1;
	CHECK(user_update_agreement() == 0 && key_ex_pos == 0, "shutdown stops agreement before the question");
	SYS_server_exit = 0;

	printf("Testing #9: shared unread mail flags ...\n");
	reset_tables(db);
	reset_state();
	BBS_priv.uid = 1;
	{
		int32_t watermark = 0;

		CHECK(run_sql(db, "INSERT INTO bbs_msg(type, fromUID, toUID, new, deleted) VALUES "
						  "('private', 2, 1, 1, 0), ('sysop', 1, 1, 1, 0), ('reply', 1, 1, 1, 0), "
						  "('reply', 1, 1, 0, 0), ('private', 2, 1, 1, 1), ('private', 2, 2, 1, 0), "
						  "('mention', 1, 1, 1, 0)") == 0,
			  "seed unread mail fixtures");
		CHECK(mail_unread_load_all(db, &watermark) == 0 && watermark == 7,
			  "unread mail snapshot seeds the shared map and watermark");
		CHECK(user_online_update("MAIL") == 1, "first action update also refreshes mail flags");
		CHECK(BBS_mail_check_tm > 0, "mail check timestamp is recorded");
		CHECK(BBS_mail_notify_flags == (BBS_mail_notify_mail | BBS_mail_notify_reply),
			  "unread ordinary mail and reply notices set their flags");
		CHECK(BBS_mail_slot_index >= 0 && BBS_mail_slot_generation > 0,
			  "first lookup caches the shared slot index and generation");
		BBS_mail_check_tm = time(NULL) - BBS_mail_check_interval - 1;
		BBS_mail_notify_flags = BBS_mail_notify_none;
		test_db = NULL;
		CHECK(user_online_update("MAIL") == 1, "mail refresh after the interval needs no DB connection");
		CHECK(BBS_mail_notify_flags == (BBS_mail_notify_mail | BBS_mail_notify_reply),
			  "periodic refresh restores the unread flags from shared memory");
		test_db = db;
		CHECK(user_online_update("MAIL") == 0 && BBS_mail_notify_flags == (BBS_mail_notify_mail | BBS_mail_notify_reply),
			  "mail check stays inside the interval when the action is unchanged");
		CHECK(user_mail_notify_sync(1, 0) == 0 && BBS_mail_notify_flags == BBS_mail_notify_reply,
			  "entering the inbox acknowledges ordinary mail");
		CHECK(BBS_mail_seen_private_mid == 1 && BBS_mail_seen_sysop_mid == 2 && BBS_mail_seen_reply_mid == 0,
			  "ordinary mail acknowledgement records the shared max MIDs");
		CHECK(user_mail_notify_sync(0, 1) == 0 && BBS_mail_notify_flags == BBS_mail_notify_none,
			  "entering the reply list acknowledges the reply notice");
		CHECK(BBS_mail_seen_reply_mid == 3, "reply acknowledgement records the shared max MID");
		CHECK(run_sql(db, "INSERT INTO bbs_msg(type, fromUID, toUID, new, deleted) "
						  "VALUES ('reply', 1, 1, 1, 0)") == 0,
			  "seed a newer unread reply");
		CHECK(mail_unread_load_incremental(db, &watermark) == 0 && watermark == 8,
			  "incremental loader advances the watermark");
		BBS_mail_check_tm = time(NULL) - BBS_mail_check_interval - 1;
		CHECK(user_online_update("MAIL") == 1 && BBS_mail_notify_flags == BBS_mail_notify_reply,
			  "new unread reply raises only the reply flag");
		CHECK(run_sql(db, "UPDATE bbs_msg SET new = 0 WHERE toUID = 1") == 0 &&
				  run_sql(db, "INSERT INTO bbs_msg(type, fromUID, toUID, new, deleted) "
							  "VALUES ('private', 1, 2, 1, 0)") == 0,
			  "move the unread mail to uid 2 at slot 0");
		watermark = 8;
		CHECK(mail_unread_load_all(db, &watermark) == 0 && watermark == 9,
			  "reload map with uid 2 taking the old cached slot");
		BBS_mail_check_tm = time(NULL) - BBS_mail_check_interval - 1;
		BBS_mail_notify_flags = BBS_mail_notify_none;
		CHECK(user_online_update("MAIL") == 1 && BBS_mail_notify_flags == BBS_mail_notify_none,
			  "a reused slot from a new generation does not notify the old uid");
		CHECK(BBS_mail_slot_index == -1, "reused slot invalidates the cached slot index");
	}

	reset_tables(db);
	reset_state();
	BBS_priv.uid = 1;
	CHECK(run_sql(db, "INSERT INTO bbs_msg(type, fromUID, toUID, new, deleted) "
					  "VALUES ('mention', 1, 1, 1, 0)") == 0,
		  "seed mention only");
	{
		int32_t watermark = 0;

		CHECK(mail_unread_load_all(db, &watermark) == 0, "reload map with unsupported type only");
		CHECK(user_online_update("MAIL") == 1 && BBS_mail_notify_flags == BBS_mail_notify_none,
			  "unsupported notification types do not raise mail flags");
		CHECK(BBS_mail_slot_index == -1, "generation change drops the cached slot when uid is absent");
	}

	reset_tables(db);
	reset_state();
	BBS_priv.uid = 1;
	CHECK(user_online_update("MAIL") == 1 && BBS_mail_notify_flags == BBS_mail_notify_none,
		  "empty shared map keeps flags clear");

	printf("Testing #10: login unread mail watermark ...\n");
	reset_tables(db);
	reset_state();
	BBS_mail_seen_private_mid = 42;
	BBS_mail_seen_reply_mid = 42;
	BBS_mail_seen_sysop_mid = 42;
	BBS_mail_slot_index = 7;
	BBS_mail_notify_flags = BBS_mail_notify_mail;
	CHECK(run_sql(db, "INSERT INTO bbs_msg(MID, type, fromUID, toUID, new, deleted) VALUES "
					  "(1, 'private', 2, 1, 1, 0), (5, 'private', 2, 1, 0, 0), "
					  "(2, 'reply', 1, 1, 1, 0), (6, 'reply', 1, 1, 1, 0), "
					  "(3, 'sysop', 1, 1, 1, 0), (7, 'sysop', 1, 1, 0, 0), "
					  "(10, 'private', 2, 2, 0, 0), (11, 'mention', 1, 1, 0, 0)") == 0,
		  "seed login mail watermark rows");
	CHECK(check_user_db(test_db, "alice", "secret") == 0, "login succeeds with mail history");
	CHECK(BBS_mail_seen_private_mid == 5, "read max private MID becomes the process watermark");
	CHECK(BBS_mail_seen_sysop_mid == 7, "read max sysop MID becomes the process watermark");
	CHECK(BBS_mail_seen_reply_mid == 0, "unread max reply MID does not become a watermark");
	CHECK(BBS_mail_slot_index == -1 && BBS_mail_notify_flags == BBS_mail_notify_none,
		  "login clears cached slot and notification flags");
	{
		int32_t watermark = 0;

		CHECK(mail_unread_load_all(db, &watermark) == 0, "load shared map after login");
		CHECK(user_online_update("MAIL") == 1 && BBS_mail_notify_flags == BBS_mail_notify_reply,
			  "login watermark suppresses older read private mail but keeps unread reply");
	}

	reset_tables(db);
	reset_state();
	BBS_priv.uid = 0;
	BBS_mail_notify_flags = BBS_mail_notify_mail;
	CHECK(user_online_update("GUEST") == 1 && BBS_mail_notify_flags == BBS_mail_notify_none,
		  "guest sessions clear any mail flags");

	mail_unread_pool_cleanup();
	clean_connection(db);
	mysql_close(db);
	setenv("TZ", "UTC", 1);
	tzset();

	printf("login_db: %d of %d checks passed\n", check_count - failed_count, check_count);

	log_end();
	unlink("~test_login_db.log");
	unlink("~test_login_db_error.log");

	return (failed_count == 0 ? 0 : 1);
}
