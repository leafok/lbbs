/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * test_user_register_db
 *   - DB-tier tester for terminal user registration
 *
 * Copyright (C) 2004-2005, 2025-2026  Ling YE <leaflet@leafok.com>
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "bbs.h"
#include "common.h"
#include "database.h"
#include "deny_reg.h"
#include "io.h"
#include "log.h"
#include "screen.h"
#include "str_process.h"
#include "user_register.h"
#include <errno.h>
#include <mysql.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/stat.h>

static MYSQL *test_db = NULL;

#define db_open() test_db
#define mysql_close(conn) ((void)(conn))
#include <user_register.c>
#undef db_open
#undef mysql_close

const char CONF_DENY_REG[] = "conf/deny_reg.conf";
const char DATA_EULA[] = "data/eula.txt";
char BBS_name[BBS_name_max_len + 1] = "TestBBS";
char BBS_server[BBS_server_max_len + 1] = "bbs.example.com";
int BBS_sys_id = 1;
char hostaddr_client[IP_ADDR_LEN] = "127.0.0.1";
volatile int SYS_server_exit = 0;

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
static int press_count = 0;
static int display_file_count = 0;
static char display_file_name[64];
static char out_buf[16384];
static char field_queue[32][128];
static int field_queue_len = 0;
static int field_pos = 0;
static int get_data_calls = 0;
static int get_data_rows[32];
static int get_data_cols[32];
static int print_count = 0;
static int print_rows[128];
static int last_move_row = -1;
static int last_move_col = -1;
static char last_prompt[128];
static int key_ex_script[16];
static int key_ex_len = 0;
static int key_ex_pos = 0;

static void out_append(const char *s)
{
	size_t used = strlen(out_buf);
	size_t n = strlen(s);

	if (used + n + 1 > sizeof(out_buf))
	{
		n = sizeof(out_buf) - 1 - used;
	}
	memcpy(out_buf + used, s, n);
	out_buf[used + n] = '\0';
}

void clearscr(void)
{
	clearscr_count++;
}

void clrtoeol(void)
{
}

void clrline(int line_begin, int line_end)
{
	last_move_row = line_end;
	last_move_col = 0;
}

void moveto(int row, int col)
{
	last_move_row = row;
	last_move_col = col;
}

int prints(const char *format, ...)
{
	char tmp[2048];
	va_list ap;
	int n;

	va_start(ap, format);
	n = vsnprintf(tmp, sizeof(tmp), format, ap);
	va_end(ap);
	if (n > 0)
	{
		if (print_count < 128)
		{
			print_rows[print_count++] = last_move_row;
		}
		out_append(tmp);
	}
	return n;
}

int iflush(void)
{
	return 0;
}

int press_any_key(void)
{
	press_count++;
	return 0;
}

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

int display_file(const char *filename, int eof_exit)
{
	(void)eof_exit;
	display_file_count++;
	snprintf(display_file_name, sizeof(display_file_name), "%s", filename != NULL ? filename : "");
	return 0;
}

int get_data(int row, int col, char *prompt, char *buffer, int buffer_length, int max_display_len)
{
	size_t len;

	(void)max_display_len;
	if (get_data_calls < 32)
	{
		get_data_rows[get_data_calls] = row;
		get_data_cols[get_data_calls] = col;
	}
	get_data_calls++;
	snprintf(last_prompt, sizeof(last_prompt), "%s", prompt != NULL ? prompt : "");
	if (field_pos >= field_queue_len)
	{
		return -1;
	}
	len = strlen(field_queue[field_pos]);
	if (len + 1 > (size_t)buffer_length)
	{
		len = (size_t)buffer_length - 1;
	}
	memcpy(buffer, field_queue[field_pos], len);
	buffer[len] = '\0';
	field_pos++;
	return (int)len;
}

int screen_wait_min_size(void)
{
	return 0;
}

int user_online_update(const char *action)
{
	(void)action;
	return 0;
}

static void queue_field(const char *text)
{
	snprintf(field_queue[field_queue_len], sizeof(field_queue[0]), "%s", text);
	field_queue_len++;
}

static void set_keys_ex(const int *keys, int count)
{
	memcpy(key_ex_script, keys, (size_t)count * sizeof(int));
	key_ex_len = count;
	key_ex_pos = 0;
}

static void reset_input(void)
{
	clearscr_count = 0;
	press_count = 0;
	display_file_count = 0;
	display_file_name[0] = '\0';
	out_buf[0] = '\0';
	field_queue_len = 0;
	field_pos = 0;
	get_data_calls = 0;
	print_count = 0;
	memset(get_data_rows, 0, sizeof(get_data_rows));
	memset(get_data_cols, 0, sizeof(get_data_cols));
	memset(print_rows, 0, sizeof(print_rows));
	last_move_row = -1;
	last_move_col = -1;
	last_prompt[0] = '\0';
	key_ex_len = 0;
	key_ex_pos = 0;
}

static void restore_original_cwd(const char *path)
{
	if (chdir(path) != 0)
	{
		printf("chdir(%s) failed\n", path);
	}
}

typedef int (*test_prompt_string_fn)(char *buf, size_t size);

static void check_prompt_accept(test_prompt_string_fn fn, const char *value, const char *what)
{
	char buf[128] = "";

	reset_input();
	queue_field(value);
	CHECK(fn(buf, sizeof(buf)) == 0, what);
	CHECK(get_data_calls == 1 && strcmp(buf, value) == 0, what);
}

static void check_prompt_reject(test_prompt_string_fn fn, const char *invalid, const char *fallback,
								const char *expected_err, const char *what)
{
	char buf[128] = "";

	reset_input();
	queue_field(invalid);
	queue_field(fallback);
	CHECK(fn(buf, sizeof(buf)) == 0, what);
	CHECK(get_data_calls == 2 && strcmp(buf, fallback) == 0, what);
	CHECK(strstr(out_buf, expected_err) != NULL, what);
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

static void reset_tables(MYSQL *db)
{
	CHECK(run_sql(db, "DROP TEMPORARY TABLE IF EXISTS user_list, user_reginfo, user_pubinfo, user_nickname, email") == 0,
		  "drop temporary registration tables");
	CHECK(run_sql(db,
				  "CREATE TEMPORARY TABLE user_list ("
				  " UID mediumint NOT NULL AUTO_INCREMENT PRIMARY KEY, username varchar(20) NOT NULL DEFAULT '', "
				  " password varchar(64) NOT NULL DEFAULT '', temp_password varchar(64) NOT NULL DEFAULT '', "
				  " enable tinyint UNSIGNED NOT NULL DEFAULT 1, verified tinyint UNSIGNED NOT NULL DEFAULT 0, "
				  " p_login tinyint UNSIGNED NOT NULL DEFAULT 1, p_post tinyint UNSIGNED NOT NULL DEFAULT 1, "
				  " p_msg tinyint UNSIGNED NOT NULL DEFAULT 1"
				  ") ENGINE=InnoDB DEFAULT CHARSET=utf8mb4") == 0,
		  "create user_list");
	CHECK(run_sql(db,
				  "CREATE TEMPORARY TABLE user_reginfo ("
				  " UID mediumint NOT NULL DEFAULT 0, name varchar(10) DEFAULT NULL, birthday datetime DEFAULT NULL, "
				  " signup_dt datetime DEFAULT NULL, signup_ip varchar(20) DEFAULT NULL, memo mediumtext"
				  ") ENGINE=InnoDB DEFAULT CHARSET=utf8mb4") == 0,
		  "create user_reginfo");
	CHECK(run_sql(db,
				  "CREATE TEMPORARY TABLE user_pubinfo ("
				  " UID mediumint NOT NULL PRIMARY KEY, nickname varchar(20) DEFAULT NULL, email varchar(30) DEFAULT NULL, "
				  " gender char(1) NOT NULL DEFAULT 'M', qq varchar(10) DEFAULT NULL, introduction mediumtext, "
				  " photo smallint DEFAULT 0, photo_enable tinyint(1) NOT NULL DEFAULT 0, photo_ext varchar(5) NOT NULL DEFAULT '', "
				  " life smallint NOT NULL DEFAULT 15, exp mediumint DEFAULT 0, visit_count mediumint NOT NULL DEFAULT 0, "
				  " gender_pub tinyint UNSIGNED NOT NULL DEFAULT 0, last_login_dt datetime DEFAULT NULL, "
				  " last_logout_dt datetime DEFAULT NULL, sign_1 mediumtext, sign_2 mediumtext, sign_3 mediumtext, "
				  " upload_limit int NOT NULL DEFAULT 1048576, login_notify_dt datetime DEFAULT NULL, "
				  " user_timezone varchar(50) NOT NULL DEFAULT '', game_money int NOT NULL DEFAULT 0"
				  ") ENGINE=InnoDB DEFAULT CHARSET=utf8mb4") == 0,
		  "create user_pubinfo");
	CHECK(run_sql(db,
				  "CREATE TEMPORARY TABLE user_nickname ("
				  " NID mediumint NOT NULL AUTO_INCREMENT PRIMARY KEY, UID mediumint NOT NULL DEFAULT 0, "
				  " nickname varchar(20) NOT NULL DEFAULT '', begin_dt datetime DEFAULT NULL, begin_reason char(1) DEFAULT NULL, "
				  " end_dt datetime DEFAULT NULL, end_reason char(1) DEFAULT NULL"
				  ") ENGINE=InnoDB DEFAULT CHARSET=utf8mb4") == 0,
		  "create user_nickname");
	CHECK(run_sql(db,
				  "CREATE TEMPORARY TABLE email ("
				  " ID int NOT NULL AUTO_INCREMENT PRIMARY KEY, fromemail varchar(30) DEFAULT NULL, "
				  " fromname varchar(30) DEFAULT NULL, toemail varchar(30) DEFAULT NULL, toname varchar(30) DEFAULT NULL, "
				  " subject varchar(80) DEFAULT NULL, body longtext, set_dt datetime DEFAULT NULL, "
				  " send_dt datetime DEFAULT NULL, complete tinyint UNSIGNED NOT NULL DEFAULT 0, "
				  " error tinyint UNSIGNED NOT NULL DEFAULT 0, error_msg varchar(255) DEFAULT NULL"
				  ") ENGINE=InnoDB DEFAULT CHARSET=utf8mb4") == 0,
		  "create email");
	CHECK(run_sql(db,
				  "INSERT INTO user_list (UID, username, password, temp_password, enable, verified, p_login, p_post, p_msg) "
				  "VALUES (1, 'sysop', SHA2('sysop', 256), '', 1, 1, 1, 1, 1)") == 0 &&
			  run_sql(db,
					  "INSERT INTO user_pubinfo (UID, nickname, email, gender, life, exp, visit_count, gender_pub, last_login_dt, user_timezone) "
					  "VALUES (1, 'Sysop', 'sysop@example.com', 'M', 333, 0, 0, 0, NOW(), '')") == 0,
		  "seed sysop user and email");
}

static void fill_valid_form(USER_REG_FORM *p_form)
{
	memset(p_form, 0, sizeof(*p_form));
	snprintf(p_form->username, sizeof(p_form->username), "validuser");
	snprintf(p_form->nickname, sizeof(p_form->nickname), "ValidNick");
	snprintf(p_form->realname, sizeof(p_form->realname), "TestName");
	p_form->gender = 'M';
	p_form->gender_pub = 1;
	p_form->gender_pub_text[0] = 'Y';
	p_form->gender_pub_text[1] = '\0';
	snprintf(p_form->email, sizeof(p_form->email), "valid@example.com");
	snprintf(p_form->birthday, sizeof(p_form->birthday), "2000-01-01");
	p_form->year = 2000;
	p_form->month = 1;
	p_form->day = 1;
	snprintf(p_form->qq, sizeof(p_form->qq), "123456");
}

int main(int argc, char *argv[])
{
	const char *host = getenv("LBBS_TEST_DB_HOST");
	const char *user = getenv("LBBS_TEST_DB_USER");
	const char *password = getenv("LBBS_TEST_DB_PASSWORD");
	const char *database = getenv("LBBS_TEST_DB_DATABASE");
	char orig_cwd[FILE_PATH_LEN];
	char workdir[64];
	char deny_path[FILE_PATH_LEN];
	USER_REG_ERRORS submit_err;
	char body_copy[4096];
	char temp_password[16];
	char *p;
	MYSQL *db;
	USER_REG_FORM form;
	int i;
	const int key_a[] = {'A'};
	const int key_d[] = {'D'};
	const int key_r_a[] = {'R', 'A'};

	(void)argc;
	(void)argv;

	if (host == NULL || user == NULL || password == NULL || database == NULL)
	{
		printf("SKIP: set LBBS_TEST_DB_HOST/USER/PASSWORD/DATABASE to run the registration DB tier\n");
		return 0;
	}

	if (log_begin("~test_user_register_db.log", "~test_user_register_db_error.log") < 0)
	{
		printf("log_begin() failed\n");
		return -1;
	}

	if (getcwd(orig_cwd, sizeof(orig_cwd)) == NULL)
	{
		printf("getcwd() failed\n");
		log_end();
		return -1;
	}
	if (snprintf(workdir, sizeof(workdir), "/tmp/lbbs-reg-test-%ld-XXXXXX", (long)getpid()) >= (int)sizeof(workdir) ||
		mkdtemp(workdir) == NULL)
	{
		printf("mkdtemp() failed\n");
		log_end();
		return -1;
	}
	snprintf(deny_path, sizeof(deny_path), "%s/conf", workdir);
	if (mkdir(deny_path, 0755) != 0)
	{
		printf("mkdir(conf) failed\n");
		rmdir(workdir);
		log_end();
		return -1;
	}
	snprintf(deny_path, sizeof(deny_path), "%s/conf/deny_reg.conf", workdir);
	{
		FILE *fp = fopen(deny_path, "w");

		if (fp == NULL)
		{
			printf("fopen(deny_reg.conf) failed\n");
			rmdir(workdir);
			log_end();
			return -1;
		}
		fputs("^admin\n^web\n系统\n", fp);
		fclose(fp);
	}
	if (chdir(workdir) != 0)
	{
		printf("chdir(workdir) failed\n");
		log_end();
		return -1;
	}
	if (deny_reg_load(CONF_DENY_REG) < 0 || deny_reg_compile() < 0)
	{
		printf("deny_reg load/compile failed\n");
		restore_original_cwd(orig_cwd);
		unlink(deny_path);
		snprintf(deny_path, sizeof(deny_path), "%s/conf", workdir);
		rmdir(deny_path);
		rmdir(workdir);
		log_end();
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
		deny_reg_cleanup();
		restore_original_cwd(orig_cwd);
		unlink(deny_path);
		snprintf(deny_path, sizeof(deny_path), "%s/conf", workdir);
		rmdir(deny_path);
		rmdir(workdir);
		log_end();
		return 0;
	}
	test_db = db;

	printf("Testing #1: field validation ...\n");
	reset_tables(db);
	check_prompt_reject(reg_prompt_username, "ab", "validuser", "不符合格式要求",
						"short username is rejected");
	check_prompt_reject(reg_prompt_username, "1abcde", "validuser", "不符合格式要求",
						"digit-leading username is rejected");
	check_prompt_reject(reg_prompt_username, "adminuser", "validuser", "用户名不可用",
						"deny-list username is rejected");
	check_prompt_reject(reg_prompt_username, "ADMINUSER", "validuser", "用户名不可用",
						"deny-list matching is case-insensitive like the web rule");
	check_prompt_reject(reg_prompt_username, "abcdefghijklm", "validuser", "不符合格式要求",
						"overlong username is rejected");
	check_prompt_reject(reg_prompt_username, "abc-def", "validuser", "不符合格式要求",
						"username with invalid character is rejected");
	check_prompt_accept(reg_prompt_username, "validuser", "valid username passes");
	check_prompt_accept(reg_prompt_username, "abcdefghijkl", "12-character username passes");

	check_prompt_reject(reg_prompt_nickname, "", "Nick", "不符合格式要求", "empty nickname is rejected");
	check_prompt_reject(reg_prompt_nickname, "a b", "Nick", "不符合格式要求",
						"nickname with space is rejected");
	check_prompt_reject(reg_prompt_nickname, "123456789012345678901", "Nick", "不符合格式要求",
						"overlong nickname is rejected");
	check_prompt_reject(reg_prompt_nickname, "webmaster", "Nick", "昵称不可用",
						"deny-list nickname is rejected");
	check_prompt_accept(reg_prompt_nickname, "12345678901234567890", "20-column nickname passes");
	check_prompt_accept(reg_prompt_nickname, "Nick", "valid nickname passes");

	check_prompt_reject(reg_prompt_realname, "", "张三", "不符合格式要求", "empty realname is rejected");
	check_prompt_reject(reg_prompt_realname, "a\tb", "张三", "不符合格式要求",
						"realname with tab is rejected");
	check_prompt_reject(reg_prompt_realname, "一二三四五六", "张三", "不符合格式要求",
						"overlong realname is rejected");
	check_prompt_accept(reg_prompt_realname, "一二三四五", "10-column realname passes");
	check_prompt_accept(reg_prompt_realname, "张三", "valid realname passes");

	check_prompt_reject(reg_prompt_email, "bad", "u@example.com", "不符合格式要求",
						"malformed email is rejected");
	check_prompt_reject(reg_prompt_email, "a@b", "u@example.com", "不符合格式要求",
						"email without dot domain is rejected");
	check_prompt_reject(reg_prompt_email, "a@b@c.com", "u@example.com", "不符合格式要求",
						"email with multiple @ is rejected");
	check_prompt_reject(reg_prompt_email, "u@example.com.", "u@example.com", "不符合格式要求",
						"email with trailing dot is rejected");
	check_prompt_reject(reg_prompt_email, "u@.example.com", "u@example.com", "不符合格式要求",
						"email with empty domain label is rejected");
	check_prompt_reject(reg_prompt_email, "aaaaaaaaaaaaaaaaaaaaaaaaaa@b.com", "u@example.com",
						"不符合格式要求", "overlong email is rejected");
	check_prompt_accept(reg_prompt_email, "u@example.com", "valid email passes");

	check_prompt_accept(reg_prompt_qq, "", "empty qq is allowed");
	check_prompt_reject(reg_prompt_qq, "1234", "123456", "不符合格式要求", "short qq is rejected");
	check_prompt_reject(reg_prompt_qq, "12345a", "123456", "不符合格式要求",
						"qq with non-digit is rejected");
	check_prompt_reject(reg_prompt_qq, "123456789012", "123456", "不符合格式要求",
						"overlong qq is rejected");
	check_prompt_accept(reg_prompt_qq, "123456", "valid qq passes");

	{
		char gender = '\0';

		reset_input();
		queue_field("X");
		queue_field("m");
		CHECK(reg_prompt_gender(&gender) == 0 && gender == 'M',
			  "prompt rejects invalid gender and accepts lowercase gender");
		CHECK(get_data_calls == 2 && strstr(out_buf, "未指定性别") != NULL,
			  "invalid gender shows its error while staying on the field");
		reset_input();
		queue_field("");
		queue_field("F");
		gender = '\0';
		CHECK(reg_prompt_gender(&gender) == 0 && gender == 'F',
			  "empty gender is rejected and re-prompted");
		CHECK(get_data_calls == 2, "empty gender requires another input");
	}

	{
		struct tm tm_now;
		time_t now = time(NULL);

		localtime_r(&now, &tm_now);
		reset_input();
		queue_field("2000-02-30");
		queue_field("2020-01-01");
		queue_field("2000/01/01");
		queue_field("2000-02-29");
		form.year = form.month = form.day = 0;
		CHECK(reg_prompt_birthday(&form) == 0 &&
				  form.year == 2000 && form.month == 2 && form.day == 29,
			  "birthday prompt rejects invalid dates and accepts a leap birthday");
		CHECK(get_data_calls == 4 && strstr(out_buf, "非法日期") != NULL &&
				  strstr(out_buf, "需年满16周岁才能使用本站服务") != NULL,
			  "birthday errors are shown while staying on the field");
	}

	{
		reset_input();
		queue_field("Q");
		queue_field("n");
		form.gender_pub_text[0] = 'Y';
		form.gender_pub_text[1] = '\0';
		form.gender_pub = 1;
		CHECK(reg_prompt_gender_pub(&form) == 0 &&
				  form.gender_pub == 0,
			  "public gender prompt rejects invalid input and accepts N");
		CHECK(get_data_calls == 2 && strstr(out_buf, "不符合格式要求") != NULL,
			  "invalid public gender is re-prompted in place");
	}

	printf("Testing #2: successful registration ...\n");
	reset_input();
	queue_field("validuser");
	queue_field("ValidNick");
	queue_field("TestName");
	queue_field("M");
	queue_field("Y");
	queue_field("valid@example.com");
	queue_field("2000-01-01");
	queue_field("123456");
	set_keys_ex(key_a, 1);
	CHECK(user_register() == 0, "registration succeeds");
	CHECK(get_data_calls == 8 && display_file_count == 1 && strcmp(display_file_name, DATA_EULA) == 0,
		  "all form fields and the EULA are visited");
	CHECK(get_data_calls == 8 && get_data_rows[0] == USER_REG_ROW_USERNAME &&
			  get_data_rows[1] == USER_REG_ROW_USERNAME + USER_REG_FIELD_STEP &&
			  get_data_rows[2] == USER_REG_ROW_USERNAME + 2 * USER_REG_FIELD_STEP &&
			  get_data_rows[3] == USER_REG_ROW_USERNAME + 3 * USER_REG_FIELD_STEP &&
			  get_data_rows[4] == USER_REG_ROW_USERNAME + 4 * USER_REG_FIELD_STEP &&
			  get_data_rows[5] == USER_REG_ROW_USERNAME + 5 * USER_REG_FIELD_STEP &&
			  get_data_rows[6] == USER_REG_ROW_USERNAME + 6 * USER_REG_FIELD_STEP &&
			  get_data_rows[7] == USER_REG_ROW_USERNAME + 7 * USER_REG_FIELD_STEP &&
			  get_data_cols[0] == USER_REG_COL && get_data_cols[7] == USER_REG_COL,
		  "form fields are rendered with one blank line between them");
	CHECK(strncmp(last_prompt, "QQ号码(可留空): ", strlen("QQ号码(可留空): ")) == 0,
		  "get_data receives the field label as its prompt");
	CHECK(press_count == 2, "EULA intro and success notice wait for a key");
	CHECK(strstr(out_buf, "注册成功") != NULL && strstr(out_buf, "查收邮件") != NULL,
		  "success notice says to check mail for the temporary password");

	CHECK(query_long(db, "SELECT COUNT(*) FROM user_list WHERE username = 'validuser' AND password = '' "
						 "AND enable = 1 AND verified = 0 AND p_login = 1") == 1,
		  "user_list row is created with an empty password and temp-password state");
	CHECK(query_long(db, "SELECT COUNT(*) FROM user_reginfo r JOIN user_list u ON u.UID = r.UID "
						 "WHERE u.username = 'validuser' AND r.name = 'TestName' "
						 "AND r.birthday = '2000-01-01 00:00:00' AND r.signup_ip = '127.0.0.1' "
						 "AND r.signup_dt IS NOT NULL") == 1,
		  "user_reginfo row is created");
	CHECK(query_long(db, "SELECT COUNT(*) FROM user_pubinfo p JOIN user_list u ON u.UID = p.UID "
						 "WHERE u.username = 'validuser' AND p.nickname = 'ValidNick' "
						 "AND p.email = 'valid@example.com' AND p.gender = 'M' AND p.gender_pub = 1 "
						 "AND p.qq = '123456' AND p.last_login_dt IS NOT NULL") == 1,
		  "user_pubinfo row is created");
	CHECK(query_long(db, "SELECT COUNT(*) FROM user_nickname n JOIN user_list u ON u.UID = n.UID "
						 "WHERE u.username = 'validuser' AND n.nickname = 'ValidNick' "
						 "AND n.begin_reason = 'R' AND n.begin_dt IS NOT NULL") == 1,
		  "user_nickname row is created");
	CHECK(query_long(db, "SELECT COUNT(*) FROM email WHERE toemail = 'valid@example.com' "
						 "AND toname = 'validuser' AND fromemail = 'sysop@example.com' "
						 "AND fromname = 'TestBBS' AND subject = 'TestBBS注册确认' AND complete = 0") == 1,
		  "registration email is queued with the sysop sender and subject");
	strncpy(body_copy, query_str(db, "SELECT body FROM email WHERE toemail = 'valid@example.com' ORDER BY ID DESC LIMIT 1"),
			sizeof(body_copy) - 1);
	body_copy[sizeof(body_copy) - 1] = '\0';
	CHECK(strstr(body_copy, "validuser") != NULL &&
			  strstr(body_copy, "    您的临时密码是：  ") != NULL &&
			  strstr(body_copy, "https://bbs.example.com/bbs/") != NULL &&
			  strstr(body_copy, "本邮件来自一个无人值守的信箱") != NULL,
		  "email body follows the web template");
	p = strstr(body_copy, "    您的临时密码是：  ");
	if (p != NULL)
	{
		p += strlen("    您的临时密码是：  ");
		memcpy(temp_password, p, 10);
		temp_password[10] = '\0';
		CHECK(strlen(temp_password) == 10 && strspn(temp_password, "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz") == 10,
			  "generated temporary password is 10 alphanumeric characters");
		CHECK(query_long(db, "SELECT COUNT(*) FROM user_list WHERE username = 'validuser' AND "
							 "temp_password = SHA2('PLACEHOLDER', 256)") == 0,
			  "temporary password is stored hashed rather than in clear text");
		{
			char sql[LINE_BUFFER_LEN];

			snprintf(sql, sizeof(sql),
					 "SELECT COUNT(*) FROM user_list WHERE username = 'validuser' AND temp_password = SHA2('%s', 256)",
					 temp_password);
			CHECK(query_long(db, sql) == 1, "stored temporary password hash matches the emailed password");
		}
	}
	else
	{
		CHECK(0, "temporary password line is present in email body");
	}

	printf("Testing #3: conflict and cancellation ...\n");
	fill_valid_form(&form);
	snprintf(form.username, sizeof(form.username), "validuser");
	snprintf(form.nickname, sizeof(form.nickname), "ValidNick");
	snprintf(form.email, sizeof(form.email), "valid@example.com");
	CHECK(run_sql(db, "INSERT INTO user_pubinfo (UID, nickname, email, gender, life, exp, visit_count, gender_pub, last_login_dt, user_timezone) "
					  "VALUES (50, 'DupA', 'valid@example.com', 'M', 15, 0, 0, 0, NOW(), ''), "
					  "(51, 'DupB', 'valid@example.com', 'M', 15, 0, 0, 0, NOW(), '')") == 0,
		  "seed two extra email users");
	reg_clear_errors(&submit_err);
	CHECK(user_register_submit(&form, &submit_err) == -1, "duplicate registration is rejected");
	CHECK(submit_err.mask == ((1u << USER_REG_FIELD_USERNAME) | (1u << USER_REG_FIELD_NICKNAME) |
							  (1u << USER_REG_FIELD_EMAIL)) &&
			  strcmp(submit_err.field[USER_REG_FIELD_USERNAME], "用户名已存在") == 0 &&
			  strcmp(submit_err.field[USER_REG_FIELD_NICKNAME], "昵称已存在") == 0 &&
			  strcmp(submit_err.field[USER_REG_FIELD_EMAIL], "该邮箱的使用次数已超过限制") == 0,
		  "duplicate fields are returned by field number with their messages");
	reset_input();
	reg_show_field_errors(&submit_err);
	CHECK(clearscr_count == 0, "field errors are displayed without clearing the screen");
	CHECK(strstr(out_buf, "用户名已存在") != NULL && strstr(out_buf, "昵称已存在") != NULL &&
			  strstr(out_buf, "该邮箱的使用次数已超过限制") != NULL,
		  "all field errors remain visible on screen");
	CHECK(print_count == 3 &&
			  print_rows[0] == USER_REG_ROW_USERNAME + USER_REG_FIELD_STEP * (int)USER_REG_FIELD_USERNAME + 1 &&
			  print_rows[1] == USER_REG_ROW_USERNAME + USER_REG_FIELD_STEP * (int)USER_REG_FIELD_NICKNAME + 1 &&
			  print_rows[2] == USER_REG_ROW_USERNAME + USER_REG_FIELD_STEP * (int)USER_REG_FIELD_EMAIL + 1,
		  "each error is printed on the line immediately below its field");
	CHECK(query_long(db, "SELECT COUNT(*) FROM user_list WHERE username = 'validuser'") == 1,
		  "conflict rollback leaves the user count unchanged");
	CHECK(query_long(db, "SELECT COUNT(*) FROM email") == 1, "conflict rollback leaves queued mail unchanged");

	// Conflict prompt: n exits the registration flow
	reset_input();
	set_keys_ex(key_a, 1);
	queue_field("validuser");
	queue_field("ValidNick");
	queue_field("TestName");
	queue_field("M");
	queue_field("Y");
	queue_field("valid@example.com");
	queue_field("2000-01-01");
	queue_field("123456");
	queue_field("n");
	CHECK(user_register() == -1, "conflict prompt n exits registration");
	CHECK(get_data_calls == 9 && get_data_rows[8] == 22 && get_data_cols[8] == 1,
		  "the continue prompt is read on row 22 column 1");
	CHECK(strncmp(last_prompt, "是否继续注册(Y/n)? ", strlen("是否继续注册(Y/n)? ")) == 0,
		  "the continue prompt asks whether to keep registering");
	CHECK(query_long(db, "SELECT COUNT(*) FROM user_list WHERE username = 'validuser'") == 1,
		  "exiting at the conflict prompt inserts no user");
	CHECK(query_long(db, "SELECT COUNT(*) FROM email") == 1, "exiting at the conflict prompt queues no mail");

	// Conflict prompt: y continues with only the conflicted fields re-entered
	reset_input();
	set_keys_ex(key_a, 1);
	queue_field("validuser");
	queue_field("ValidNick");
	queue_field("TestName");
	queue_field("M");
	queue_field("Y");
	queue_field("valid@example.com");
	queue_field("2000-01-01");
	queue_field("123456");
	queue_field("y");
	queue_field("newuser");
	queue_field("NewNick");
	queue_field("new@example.com");
	CHECK(user_register() == 0, "conflict prompt y continues registration");
	CHECK(get_data_calls == 12, "continuing re-prompts only the conflicted fields");
	CHECK(query_long(db, "SELECT COUNT(*) FROM user_list WHERE username = 'newuser'") == 1,
		  "corrected registration after conflict creates the user");

	reset_tables(db);
	reset_input();
	queue_field("canceluser");
	queue_field("CancelNick");
	queue_field("CancelName");
	queue_field("F");
	queue_field("N");
	queue_field("cancel@example.com");
	queue_field("2000-01-01");
	queue_field("123456");
	set_keys_ex(key_d, 1);
	CHECK(user_register() == -1, "declining the EULA cancels registration");
	CHECK(strstr(out_buf, "注册取消") != NULL, "declined EULA shows a cancellation notice");
	CHECK(query_long(db, "SELECT COUNT(*) FROM user_list WHERE username = 'canceluser'") == 0,
		  "declined registration inserts no user");

	reset_input();
	set_keys_ex(key_a, 1);
	queue_field("");
	queue_field("canceluser");
	queue_field("CancelNick");
	queue_field("CancelName");
	queue_field("F");
	queue_field("N");
	queue_field("cancel@example.com");
	queue_field("2000-01-01");
	queue_field("123456");
	CHECK(user_register() == 0, "empty required field is retried before valid registration");
	CHECK(get_data_calls == 9, "the invalid field is accepted again before moving on");
	CHECK(strstr(out_buf, "不符合格式要求") != NULL, "empty username reports a validation error");
	CHECK(query_long(db, "SELECT COUNT(*) FROM user_list WHERE username = 'canceluser'") == 1,
		  "valid input after a re-prompt creates the user");

	reset_tables(db);
	reset_input();
	set_keys_ex(key_a, 1);
	queue_field("1bad");
	queue_field("1bad");
	queue_field("1bad");
	queue_field("validuser");
	queue_field("ValidNick");
	queue_field("TestName");
	queue_field("M");
	queue_field("Y");
	queue_field("valid@example.com");
	queue_field("2000-01-01");
	queue_field("123456");
	CHECK(user_register() == 0, "repeated invalid input does not abort registration");
	CHECK(get_data_calls == 11, "the field stays in place until valid input is given");
	CHECK(strstr(out_buf, "注册成功") != NULL, "valid input after repeated errors completes registration");
	CHECK(query_long(db, "SELECT COUNT(*) FROM user_list WHERE username = 'validuser'") == 1,
		  "registration after repeated errors creates the user");

	reset_tables(db);
	reset_input();
	queue_field("admin1");
	queue_field("badname");
	queue_field("validnick");
	queue_field("TestName");
	queue_field("M");
	queue_field("Y");
	queue_field("retry@example.com");
	queue_field("2000-01-01");
	queue_field("123456");
	set_keys_ex(key_r_a, 2);
	CHECK(user_register() == 0, "validation errors re-prompt and EULA can be re-read before accept");
	CHECK(get_data_calls == 9, "the erroneous field is re-prompted before continuing");
	CHECK(strstr(out_buf, "用户名不可用") != NULL, "re-prompted field shows its validation error");
	CHECK(display_file_count == 2, "R displays the EULA again");
	CHECK(query_long(db, "SELECT COUNT(*) FROM user_list WHERE username = 'badname'") == 1,
		  "valid registration after retry creates the user");

	{
		static const char *valid_fields[USER_REG_FIELD_COUNT] = {
			"validuser", "ValidNick", "TestName", "M", "Y", "valid@example.com", "2000-01-01", "123456"};
		static const char *invalid_fields[USER_REG_FIELD_COUNT] = {
			"1bad", "a b", "a\tb", "X", "Q", "bad", "2000-02-30", "1234"};
		static const char *field_errors[USER_REG_FIELD_COUNT] = {
			"不符合格式要求", "不符合格式要求", "不符合格式要求", "未指定性别",
			"不符合格式要求", "不符合格式要求", "非法日期", "不符合格式要求"};
		int field;
		int i;

		// One invalid value per field, then corrected in place: registration succeeds
		for (field = 0; field < USER_REG_FIELD_COUNT; field++)
		{
			reset_tables(db);
			reset_input();
			set_keys_ex(key_a, 1);
			for (i = 0; i < field; i++)
			{
				queue_field(valid_fields[i]);
			}
			queue_field(invalid_fields[field]);
			queue_field(valid_fields[field]);
			for (i = field + 1; i < USER_REG_FIELD_COUNT; i++)
			{
				queue_field(valid_fields[i]);
			}
			CHECK(user_register() == 0, "a single invalid value is corrected and registration succeeds");
			CHECK(get_data_calls == USER_REG_FIELD_COUNT + 1,
				  "the invalid field alone is asked again immediately");
			CHECK(strstr(out_buf, field_errors[field]) != NULL, "the field error is shown while staying on the field");
			CHECK(query_long(db, "SELECT COUNT(*) FROM user_list WHERE username = 'validuser'") == 1,
				  "corrected field registration creates the user");
		}

	}

	printf("Testing #4: DB error rollback ...\n");
	reset_tables(db);
	reset_input();
	fill_valid_form(&form);
	CHECK(run_sql(db, "ALTER TABLE email DROP COLUMN body") == 0, "break temporary email table for failure path");
	reg_clear_errors(&submit_err);
	CHECK(user_register_submit(&form, &submit_err) == -2, "missing email table returns internal error");
	CHECK(submit_err.mask == 0 && strstr(submit_err.general, "内部错误") != NULL,
		  "internal error is reported with no field mask");
	CHECK(query_long(db, "SELECT COUNT(*) FROM user_list WHERE username = 'validuser'") == 0 &&
			  query_long(db, "SELECT COUNT(*) FROM user_pubinfo") == 1,
		  "failed email insert rolls back all user rows");
	(void)i;

	test_db = NULL;
	mysql_close(db);
	deny_reg_cleanup();
	log_end();

	restore_original_cwd(orig_cwd);
	snprintf(deny_path, sizeof(deny_path), "%s/conf/deny_reg.conf", workdir);
	unlink(deny_path);
	snprintf(deny_path, sizeof(deny_path), "%s/conf", workdir);
	rmdir(deny_path);
	rmdir(workdir);
	if (failed_count == 0)
	{
		unlink("~test_user_register_db.log");
		unlink("~test_user_register_db_error.log");
	}

	printf("user_register_db: %d of %d checks passed\n", check_count - failed_count, check_count);

	return (failed_count == 0 ? 0 : 1);
}
