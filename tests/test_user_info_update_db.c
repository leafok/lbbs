/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * test_user_info_update_db
 *   - DB-tier tester for user_intro_edit() and user_sign_edit()
 *
 * Copyright (C) 2004-2005, 2025-2026  Ling YE <leaflet@leafok.com>
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "bbs.h"
#include "bwf.h"
#include "common.h"
#include "database.h"
#include "editor.h"
#include "io.h"
#include "lml.h"
#include "log.h"
#include "screen.h"
#include "str_process.h"
#include "user_info_update.h"
#include "user_list.h"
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
#include <user_info_update.c>
#undef db_open
#undef mysql_close

static int key_script[8];
static int key_script_len = 0;
static int key_script_pos = 0;
static int press_count = 0;
static int display_count = 0;
static int cleanup_count = 0;
static char printed[1024];

static EDITOR_DATA dummy_editor;
static char loaded_text[8192];
static char save_text[8192];
static int save_fail = 0;
static int badwords_ret = 0;
static long split_lines_ret = 1;
static char get_data_text[16];
static int get_data_count = 0;

EDITOR_DATA *editor_data_load(const char *p_data)
{
	snprintf(loaded_text, sizeof(loaded_text), "%s", p_data != NULL ? p_data : "");
	memset(&dummy_editor, 0, sizeof(dummy_editor));
	return &dummy_editor;
}

long editor_data_save(const EDITOR_DATA *p_editor_data, char *p_data, size_t buf_len)
{
	(void)p_editor_data;
	if (save_fail)
	{
		return -1;
	}
	{
		size_t len = strlen(save_text);

		if (len + 1 > buf_len)
		{
			len = buf_len - 1;
		}
		memcpy(p_data, save_text, len);
		p_data[len] = '\0';
		return (long)len;
	}
}

void editor_data_cleanup(EDITOR_DATA *p_editor_data)
{
	(void)p_editor_data;
	cleanup_count++;
}

int editor_display(EDITOR_DATA *p_editor_data)
{
	(void)p_editor_data;
	display_count++;
	return 0;
}

int check_badwords(char *str, char c_replace)
{
	(void)str;
	(void)c_replace;
	return badwords_ret;
}

int lml_render(const char *str_in, char *str_out, int buf_len, int width, int quote_mode)
{
	int len = (int)strlen(str_in);

	(void)width;
	(void)quote_mode;
	if (len >= buf_len)
	{
		len = buf_len - 1;
	}
	memcpy(str_out, str_in, (size_t)len);
	str_out[len] = '\0';
	return len;
}

long split_data_lines(const char *p_buf, int max_display_len, long *p_line_offsets, long line_offsets_count,
					  int skip_ctrl_seq, int *p_line_widths)
{
	(void)p_buf;
	(void)max_display_len;
	(void)skip_ctrl_seq;
	(void)p_line_widths;
	if (line_offsets_count > 0)
	{
		p_line_offsets[0] = 0;
	}
	return split_lines_ret;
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

int press_any_key(void)
{
	press_count++;
	return 0;
}

int get_data(int row, int col, char *prompt, char *buffer, int buffer_length, int max_display_len)
{
	(void)row;
	(void)col;
	(void)prompt;
	(void)max_display_len;
	get_data_count++;
	if (strlen(get_data_text) >= (size_t)buffer_length)
	{
		return -1;
	}
	strncpy(buffer, get_data_text, (size_t)buffer_length - 1);
	buffer[buffer_length - 1] = '\0';
	return 0;
}

int igetch_t(int sec)
{
	(void)sec;
	if (key_script_pos < key_script_len)
	{
		return key_script[key_script_pos++];
	}
	return KEY_TIMEOUT;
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

static char *query_str(MYSQL *db, const char *sql)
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

static void set_keys(const int *keys, int count)
{
	memcpy(key_script, keys, (size_t)count * sizeof(int));
	key_script_len = count;
	key_script_pos = 0;
}

static void reset_state(const char *save)
{
	press_count = 0;
	display_count = 0;
	cleanup_count = 0;
	printed[0] = '\0';
	loaded_text[0] = '\0';
	strncpy(save_text, save != NULL ? save : "", sizeof(save_text) - 1);
	save_text[sizeof(save_text) - 1] = '\0';
	save_fail = 0;
	badwords_ret = 0;
	split_lines_ret = 1;
	get_data_count = 0;
	get_data_text[0] = '\0';
	key_script_len = 0;
	key_script_pos = 0;
	SYS_server_exit = 0;
}

int main(int argc, char *argv[])
{
	const char *host = getenv("LBBS_TEST_DB_HOST");
	const char *user = getenv("LBBS_TEST_DB_USER");
	const char *password = getenv("LBBS_TEST_DB_PASSWORD");
	const char *database = getenv("LBBS_TEST_DB_DATABASE");
	MYSQL *db;
	const int key_s[] = {'S'};
	const int key_cr[] = {CR};
	const int key_c[] = {'C'};
	const int key_timeout[] = {KEY_TIMEOUT};
	const int key_s_then_c[] = {'S', 'C'};

	(void)argc;
	(void)argv;

	if (host == NULL || user == NULL || password == NULL || database == NULL)
	{
		printf("SKIP: set LBBS_TEST_DB_HOST/USER/PASSWORD/DATABASE to run the DB tier\n");
		return 0;
	}

	if (log_begin("~test_user_info_update_db.log", "~test_user_info_update_db_error.log") < 0)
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

	CHECK(run_sql(db, "CREATE TEMPORARY TABLE user_pubinfo ("
					  "UID mediumint NOT NULL PRIMARY KEY, introduction mediumtext, "
					  "sign_1 mediumtext, sign_2 mediumtext, sign_3 mediumtext"
					  ") ENGINE=InnoDB") == 0,
		  "create temp user_pubinfo");
	CHECK(run_sql(db, "INSERT INTO user_pubinfo (UID, introduction, sign_1, sign_2, sign_3) VALUES "
					  "(5, 'old intro', 'old s1', 'old s2', NULL)") == 0,
		  "seed user_pubinfo");

	printf("Testing #1: intro cancel and timeout ...\n");
	reset_state("new intro");
	set_keys(key_c, 1);
	CHECK(user_intro_edit(5) == 0, "intro cancel returns 0");
	CHECK(strcmp(loaded_text, "old intro") == 0, "stored introduction is loaded");
	CHECK(display_count == 1, "editor shown before the prompt");
	CHECK(cleanup_count == 1, "editor data released on cancel");
	CHECK(press_count == 1 && strstr(printed, "取消更改") != NULL, "cancel is reported");
	CHECK(strcmp(query_str(db, "SELECT introduction FROM user_pubinfo WHERE UID = 5"), "old intro") == 0,
		  "cancel leaves the introduction");

	reset_state("new intro");
	set_keys(key_timeout, 1);
	CHECK(user_intro_edit(5) == 0, "intro timeout returns 0");
	CHECK(strcmp(query_str(db, "SELECT introduction FROM user_pubinfo WHERE UID = 5"), "old intro") == 0,
		  "timeout leaves the introduction");

	printf("Testing #2: intro save ...\n");
	reset_state("new intro's value");
	set_keys(key_s, 1);
	CHECK(user_intro_edit(5) == 1, "intro save succeeds");
	CHECK(strcmp(query_str(db, "SELECT introduction FROM user_pubinfo WHERE UID = 5"), "new intro's value") == 0,
		  "introduction is escaped and stored");
	CHECK(press_count == 1 && strstr(printed, "说明档修改完成") != NULL, "save is reported");
	CHECK(cleanup_count == 1, "editor data released after save");

	reset_state("line limited intro");
	split_lines_ret = 11;
	set_keys(key_s_then_c, 2);
	CHECK(user_intro_edit(5) == 0, "too many intro lines returns to the editor and then cancels");
	CHECK(display_count == 2, "editor reopened after the line limit");
	CHECK(press_count == 2 && strstr(printed, "说明档长度超过限制") != NULL, "line limit is reported");
	CHECK(strcmp(query_str(db, "SELECT introduction FROM user_pubinfo WHERE UID = 5"), "new intro's value") == 0,
		  "line limit keeps the stored introduction");

	reset_state("bad words intro");
	badwords_ret = -1;
	set_keys(key_s, 1);
	CHECK(user_intro_edit(5) == -3, "bad words reject the introduction");
	CHECK(strcmp(query_str(db, "SELECT introduction FROM user_pubinfo WHERE UID = 5"), "new intro's value") == 0,
		  "bad words leave the introduction");

	reset_state("save fails");
	save_fail = 1;
	set_keys(key_s, 1);
	CHECK(user_intro_edit(5) == -3, "editor save failure is reported");
	CHECK(strcmp(query_str(db, "SELECT introduction FROM user_pubinfo WHERE UID = 5"), "new intro's value") == 0,
		  "save failure leaves the introduction");

	reset_state("shutdown intro");
	SYS_server_exit = 1;
	set_keys(key_s, 1);
	CHECK(user_intro_edit(5) == 0, "shutdown skips the intro update");
	CHECK(key_script_pos == 0, "shutdown reads no key");
	CHECK(strcmp(query_str(db, "SELECT introduction FROM user_pubinfo WHERE UID = 5"), "new intro's value") == 0,
		  "shutdown leaves the introduction");
	SYS_server_exit = 0;

	printf("Testing #3: sign selection ...\n");
	reset_state("new sign");
	strncpy(get_data_text, "0", sizeof(get_data_text) - 1);
	CHECK(user_sign_edit(5) == -1, "sign id 0 is rejected");
	strncpy(get_data_text, "4", sizeof(get_data_text) - 1);
	CHECK(user_sign_edit(5) == -1, "sign id 4 is rejected");
	CHECK(get_data_count == 2 && display_count == 0, "invalid sign ids never open the editor");

	printf("Testing #4: sign cancel, save and limits ...\n");
	reset_state("new sign");
	strncpy(get_data_text, "2", sizeof(get_data_text) - 1);
	set_keys(key_c, 1);
	CHECK(user_sign_edit(5) == 0, "sign cancel returns 0");
	CHECK(strcmp(loaded_text, "old s2") == 0, "chosen sign is loaded");
	CHECK(press_count == 1 && strstr(printed, "取消更改") != NULL, "sign cancel is reported");
	CHECK(strcmp(query_str(db, "SELECT sign_2 FROM user_pubinfo WHERE UID = 5"), "old s2") == 0,
		  "cancel leaves the sign");

	reset_state("new sign \\ value");
	strncpy(get_data_text, "2", sizeof(get_data_text) - 1);
	set_keys(key_cr, 1);
	CHECK(user_sign_edit(5) == 1, "Enter saves the sign");
	CHECK(strcmp(query_str(db, "SELECT sign_2 FROM user_pubinfo WHERE UID = 5"), "new sign \\ value") == 0,
		  "sign is escaped and stored");
	CHECK(strcmp(query_str(db, "SELECT sign_1 FROM user_pubinfo WHERE UID = 5"), "old s1") == 0,
		  "other signs are untouched");
	CHECK(press_count == 1 && strstr(printed, "签名档修改完成") != NULL, "sign save is reported");

	reset_state("");
	strncpy(get_data_text, "3", sizeof(get_data_text) - 1);
	set_keys(key_s, 1);
	CHECK(user_sign_edit(5) == 1, "NULL sign loads as empty text and saves");
	CHECK(strcmp(loaded_text, "") == 0, "NULL sign starts empty");
	CHECK(strcmp(query_str(db, "SELECT sign_3 FROM user_pubinfo WHERE UID = 5"), "") == 0,
		  "empty sign is stored");

	reset_state("line limited sign");
	strncpy(get_data_text, "1", sizeof(get_data_text) - 1);
	split_lines_ret = 11;
	set_keys(key_s_then_c, 2);
	CHECK(user_sign_edit(5) == 0, "too many sign lines returns to the editor and then cancels");
	CHECK(display_count == 2, "sign editor reopened after the line limit");
	CHECK(press_count == 2 && strstr(printed, "签名档长度超过限制") != NULL, "sign line limit is reported");
	CHECK(strcmp(query_str(db, "SELECT sign_1 FROM user_pubinfo WHERE UID = 5"), "old s1") == 0,
		  "sign line limit keeps the stored sign");

	reset_state("bad words sign");
	strncpy(get_data_text, "1", sizeof(get_data_text) - 1);
	badwords_ret = -1;
	set_keys(key_s, 1);
	CHECK(user_sign_edit(5) == -3, "bad words reject the sign");
	CHECK(strcmp(query_str(db, "SELECT sign_1 FROM user_pubinfo WHERE UID = 5"), "old s1") == 0,
		  "bad words leave the sign");

	printf("Testing #5: database failures ...\n");
	reset_state("x");
	test_db = NULL;
	set_keys(key_s, 1);
	CHECK(user_intro_edit(5) == -1, "intro edit without a connection returns -1");
	reset_state("x");
	strncpy(get_data_text, "1", sizeof(get_data_text) - 1);
	set_keys(key_s, 1);
	CHECK(user_sign_edit(5) == -1, "sign edit without a connection returns -1");
	test_db = db;

	CHECK(run_sql(db, "DROP TEMPORARY TABLE user_pubinfo") == 0, "drop user_pubinfo to force query error");
	reset_state("x");
	set_keys(key_s, 1);
	CHECK(user_intro_edit(5) == -2, "intro query failure returns -2");

	mysql_close(db);

	printf("user_info_update_db: %d of %d checks passed\n", check_count - failed_count, check_count);

	log_end();
	unlink("~test_user_info_update_db.log");
	unlink("~test_user_info_update_db_error.log");

	return (failed_count == 0 ? 0 : 1);
}
