/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * test_backend_leafok_user_list
 *   - tester for leafok MySQL user list and online user list backend
 *
 * Copyright (C) 2004-2005, 2025-2027  Ling YE <leaflet@leafok.com>
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "backend.h"
#include "backend_leafok_user_list.h"
#include "bbs.h"
#include "common.h"
#include "database.h"
#include "log.h"
#include "user_list.h"
#include <mysql.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

enum test_mysql_constant_t
{
	TEST_RESULT_MAX = 8,
	TEST_SQL_MAX = 8,
	TEST_SQL_LEN = 1024,
	TEST_ROW_MAX = 8,
	TEST_COL_MAX = 13,
	TEST_CELL_LEN = 128,
};

enum test_result_kind_t
{
	TEST_RESULT_STATIC = 1,
	TEST_RESULT_FULL_GEN,
	TEST_RESULT_ONLINE_GEN,
	TEST_RESULT_FAIL,
	TEST_RESULT_NULL,
};

typedef struct test_mysql_result_t
{
	int kind;
	int cols;
	int row_count;
	int row_pos;
	int long_intro;
	int guest_idx[8];
	int guest_count;
	int is_null[TEST_ROW_MAX][TEST_COL_MAX];
	char cells[TEST_ROW_MAX][TEST_COL_MAX][TEST_CELL_LEN];
	char *row[TEST_COL_MAX + 1];
} TEST_MYSQL_RESULT;

typedef struct test_mysql_state_t
{
	TEST_MYSQL_RESULT results[TEST_RESULT_MAX];
	int result_count;
	int result_pos;
	int pending_index;
	char queries[TEST_SQL_MAX][TEST_SQL_LEN];
	int query_count;
	int free_count;
	int close_count;
	char error[128];
} TEST_MYSQL_STATE;

static TEST_MYSQL_STATE test_mysql;
static MYSQL test_db;
static char gen_uid[32];
static char test_long_intro[BBS_user_intro_max_len + 1];

const int BBS_user_off_line = 600;

static int check_count = 0;
static int failed_count = 0;
static int log_count = 0;
static int error_log_count = 0;
static char last_log[512];
static int db_open_calls = 0;
static int db_open_null = 0;
static int query_info_calls = 0;
static int query_info_last_uid = -1;

static void copy_text(char *dst, size_t dst_size, const char *src)
{
	size_t n = 0;

	if (dst == NULL || dst_size == 0)
	{
		return;
	}
	if (src != NULL)
	{
		while (n + 1 < dst_size && src[n] != '\0')
		{
			n++;
		}
		memcpy(dst, src, n);
	}
	dst[n] = '\0';
}

static void fill_chars(char *dst, size_t n, char ch)
{
	size_t i;

	for (i = 0; i < n; i++)
	{
		dst[i] = ch;
	}
	dst[n] = '\0';
}

static void test_mysql_reset(void)
{
	memset(&test_mysql, 0, sizeof(test_mysql));
	test_mysql.pending_index = -1;
	snprintf(test_mysql.error, sizeof(test_mysql.error), "test mysql error");
}

static TEST_MYSQL_RESULT *test_mysql_push_kind(int kind)
{
	TEST_MYSQL_RESULT *res;

	if (test_mysql.result_count >= TEST_RESULT_MAX)
	{
		return NULL;
	}
	res = &test_mysql.results[test_mysql.result_count++];
	memset(res, 0, sizeof(*res));
	res->kind = kind;
	return res;
}

static TEST_MYSQL_RESULT *test_mysql_push_static(int cols)
{
	TEST_MYSQL_RESULT *res = test_mysql_push_kind(TEST_RESULT_STATIC);

	if (res != NULL)
	{
		res->cols = cols;
	}
	return res;
}

static void test_mysql_static_row(TEST_MYSQL_RESULT *res, ...)
{
	va_list ap;
	int c;

	if (res == NULL || res->row_count >= TEST_ROW_MAX)
	{
		return;
	}
	va_start(ap, res);
	for (c = 0; c < res->cols; c++)
	{
		const char *value = va_arg(ap, const char *);

		if (value == NULL)
		{
			res->is_null[res->row_count][c] = 1;
		}
		else
		{
			copy_text(res->cells[res->row_count][c], TEST_CELL_LEN, value);
		}
	}
	va_end(ap);
	res->row_count++;
}

static void test_mysql_push_fail(void)
{
	(void)test_mysql_push_kind(TEST_RESULT_FAIL);
}

static void test_mysql_push_null(void)
{
	(void)test_mysql_push_kind(TEST_RESULT_NULL);
}

static TEST_MYSQL_RESULT *test_mysql_push_full_gen(int rows, int long_intro)
{
	TEST_MYSQL_RESULT *res = test_mysql_push_kind(TEST_RESULT_FULL_GEN);

	if (res != NULL)
	{
		res->cols = 13;
		res->row_count = rows;
		res->long_intro = long_intro;
	}
	return res;
}

static TEST_MYSQL_RESULT *test_mysql_push_online_gen(int rows, const int *guest_idx, int guest_count)
{
	TEST_MYSQL_RESULT *res = test_mysql_push_kind(TEST_RESULT_ONLINE_GEN);
	int i;

	if (res != NULL)
	{
		res->cols = 6;
		res->row_count = rows;
		res->guest_count = guest_count;
		for (i = 0; i < guest_count && i < 8; i++)
		{
			res->guest_idx[i] = guest_idx[i];
		}
	}
	return res;
}

static int test_mysql_query(MYSQL *db, const char *sql)
{
	int idx = test_mysql.query_count;

	(void)db;
	if (idx < TEST_SQL_MAX)
	{
		copy_text(test_mysql.queries[idx], TEST_SQL_LEN, sql != NULL ? sql : "");
	}
	test_mysql.query_count++;

	if (test_mysql.result_pos >= test_mysql.result_count)
	{
		test_mysql.pending_index = -1;
		return 0;
	}
	test_mysql.pending_index = test_mysql.result_pos++;
	if (test_mysql.results[test_mysql.pending_index].kind == TEST_RESULT_FAIL)
	{
		test_mysql.pending_index = -1;
		return 1;
	}
	return 0;
}

static MYSQL_RES *test_mysql_result_handle(MYSQL *db)
{
	TEST_MYSQL_RESULT *res;

	(void)db;
	if (test_mysql.pending_index < 0)
	{
		return NULL;
	}
	res = &test_mysql.results[test_mysql.pending_index];
	test_mysql.pending_index = -1;
	if (res->kind == TEST_RESULT_NULL)
	{
		return NULL;
	}
	res->row_pos = 0;
	return (MYSQL_RES *)res;
}

static MYSQL_RES *test_mysql_use_result(MYSQL *db)
{
	return test_mysql_result_handle(db);
}

static MYSQL_RES *test_mysql_store_result(MYSQL *db)
{
	return test_mysql_result_handle(db);
}

static MYSQL_ROW test_mysql_fetch_row(MYSQL_RES *res_arg)
{
	TEST_MYSQL_RESULT *res = (TEST_MYSQL_RESULT *)res_arg;
	int i;
	int c;

	if (res == NULL || res->kind == TEST_RESULT_FAIL || res->kind == TEST_RESULT_NULL)
	{
		return NULL;
	}
	if (res->row_pos >= res->row_count)
	{
		return NULL;
	}

	if (res->kind == TEST_RESULT_STATIC)
	{
		i = res->row_pos++;
		for (c = 0; c < res->cols; c++)
		{
			res->row[c] = res->is_null[i][c] ? NULL : res->cells[i][c];
		}
		res->row[res->cols] = NULL;
		return res->row;
	}

	if (res->kind == TEST_RESULT_FULL_GEN)
	{
		i = res->row_pos++;
		snprintf(gen_uid, sizeof(gen_uid), "%d", i + 1);
		res->row[0] = gen_uid;
		res->row[1] = "genuser";
		res->row[2] = "gennick";
		res->row[3] = "M";
		res->row[4] = "1";
		res->row[5] = "100";
		res->row[6] = "200";
		res->row[7] = "3";
		res->row[8] = "1700000000";
		res->row[9] = "1700000001";
		res->row[10] = "1700000002";
		res->row[11] = "1700000003";
		res->row[12] = res->long_intro ? test_long_intro : NULL;
		res->row[13] = NULL;
		return res->row;
	}

	if (res->kind == TEST_RESULT_ONLINE_GEN)
	{
		int guest = 0;

		i = res->row_pos++;
		for (c = 0; c < res->guest_count && c < 8; c++)
		{
			if (res->guest_idx[c] == i)
			{
				guest = 1;
				break;
			}
		}
		if (guest)
		{
			res->row[0] = "gsid";
			res->row[1] = "0";
			res->row[2] = "127.0.0.1";
			res->row[3] = "GUEST";
			res->row[4] = "100";
			res->row[5] = "200";
		}
		else
		{
			snprintf(gen_uid, sizeof(gen_uid), "%d", i + 1);
			res->row[0] = "sid";
			res->row[1] = gen_uid;
			res->row[2] = "10.0.0.1";
			res->row[3] = "READ";
			res->row[4] = "1700000100";
			res->row[5] = "1700000200";
		}
		res->row[6] = NULL;
		return res->row;
	}

	return NULL;
}

static void test_mysql_free_result(MYSQL_RES *res)
{
	if (res != NULL)
	{
		test_mysql.free_count++;
	}
}

static void test_mysql_close(MYSQL *db)
{
	if (db != NULL)
	{
		test_mysql.close_count++;
	}
}

static const char *test_mysql_error(MYSQL *db)
{
	(void)db;
	return test_mysql.error;
}

#define mysql_query test_mysql_query
#define mysql_store_result test_mysql_store_result
#define mysql_use_result test_mysql_use_result
#define mysql_fetch_row test_mysql_fetch_row
#define mysql_free_result test_mysql_free_result
#define mysql_close test_mysql_close
#define mysql_error test_mysql_error

#include <backend_leafok_user_list.c>

static void reset_state(void)
{
	test_mysql_reset();
	db_open_calls = 0;
	db_open_null = 0;
	query_info_calls = 0;
	query_info_last_uid = -1;
	log_count = 0;
	error_log_count = 0;
	last_log[0] = '\0';
}

static void check_int(long actual, long expected, const char *what)
{
	check_count++;
	if (actual != expected)
	{
		failed_count++;
		printf("FAILED: %s = %ld, expected %ld\n", what, actual, expected);
	}
}

static void check_str(const char *actual, const char *expected, const char *what)
{
	check_count++;
	if (strcmp(actual, expected) != 0)
	{
		failed_count++;
		printf("FAILED: %s = [%s], expected [%s]\n", what, actual, expected);
	}
}

static void check_contains(const char *hay, const char *needle, const char *what)
{
	check_count++;
	if (strstr(hay, needle) == NULL)
	{
		failed_count++;
		printf("FAILED: %s: [%s] does not contain [%s]\n", what, hay, needle);
	}
}

static void check_query_has(int index, const char *needle, const char *what)
{
	check_count++;
	if (index < 0 || index >= test_mysql.query_count || index >= TEST_SQL_MAX ||
		strstr(test_mysql.queries[index], needle) == NULL)
	{
		failed_count++;
		printf("FAILED: %s: query %d does not contain [%s]\n", what, index, needle);
	}
}

int log_printf(enum log_level_t log_level, const char *app_file, int app_line, const char *format, ...)
{
	va_list ap;

	(void)app_file;
	(void)app_line;
	log_count++;
	if (log_level == LOG_LEVEL_ERROR)
	{
		error_log_count++;
		va_start(ap, format);
		vsnprintf(last_log, sizeof(last_log), format, ap);
		va_end(ap);
	}
	return 0;
}

MYSQL *db_open(void)
{
	db_open_calls++;
	return db_open_null ? NULL : &test_db;
}

int query_user_info_by_uid(int32_t uid, USER_INFO *p_user, char *p_intro_buf, size_t intro_buf_len)
{
	query_info_calls++;
	query_info_last_uid = (int)uid;
	(void)p_intro_buf;
	(void)intro_buf_len;
	if (p_user == NULL)
	{
		return -1;
	}
	if (uid == 900013)
	{
		return 0;
	}
	if (uid == 900014)
	{
		return -1;
	}
	memset(p_user, 0, sizeof(*p_user));
	p_user->id = 999;
	p_user->uid = uid;
	snprintf(p_user->username, sizeof(p_user->username), "u%d", (int)uid);
	snprintf(p_user->nickname, sizeof(p_user->nickname), "nick%d", (int)uid);
	p_user->gender = 'F';
	p_user->gender_pub = 0;
	p_user->life = 111;
	p_user->exp = 222;
	p_user->visit_count = 333;
	p_user->intro = "stub intro";
	return 1;
}

static void test_full_list_mapping(USER_LIST *list)
{
	TEST_MYSQL_RESULT *res;
	char long_username[BBS_username_max_len + 8];
	char long_nickname[BBS_nickname_max_len + 8];
	char expect_username[BBS_username_max_len + 1];
	char expect_nickname[BBS_nickname_max_len + 1];

	printf("Testing #1: full user list mapping ...\n");
	reset_state();
	fill_chars(long_username, (size_t)BBS_username_max_len + 4, 'u');
	fill_chars(long_nickname, (size_t)BBS_nickname_max_len + 4, 'n');
	fill_chars(expect_username, (size_t)BBS_username_max_len, 'u');
	fill_chars(expect_nickname, (size_t)BBS_nickname_max_len, 'n');

	res = test_mysql_push_static(13);
	test_mysql_static_row(res, "42", long_username, long_nickname, "M", "1", "100", "200", "3",
						  "1700000000", "1700000001", "1700000002", "1700000003", "hello intro");
	test_mysql_static_row(res, "7", (const char *)NULL, (const char *)NULL, (const char *)NULL,
						  (const char *)NULL, (const char *)NULL, (const char *)NULL, (const char *)NULL,
						  (const char *)NULL, (const char *)NULL, (const char *)NULL, (const char *)NULL,
						  (const char *)NULL);
	list->user_count = 99;
	list->users[0].id = 123;
	list->user_intro_buf[0] = 'Z';

	check_int(backend_leafok_user_list_load(list), 0, "full user list load succeeds");
	check_int(test_mysql.query_count, 1, "full user list runs one query");
	check_query_has(0, "SELECT user_list.UID AS UID, username, nickname, gender, gender_pub, life, exp, visit_count, "
					   "UNIX_TIMESTAMP(signup_dt), UNIX_TIMESTAMP(last_login_dt), UNIX_TIMESTAMP(last_logout_dt), "
					   "UNIX_TIMESTAMP(birthday), `introduction` FROM user_list "
					   "INNER JOIN user_pubinfo ON user_list.UID = user_pubinfo.UID "
					   "INNER JOIN user_reginfo ON user_list.UID = user_reginfo.UID "
					   "WHERE enable ORDER BY username",
				   "full user list query");
	check_int(db_open_calls, 1, "full user list opens db once");
	check_int(test_mysql.close_count, 1, "full user list closes db");
	check_int(test_mysql.free_count, 1, "full user list frees result");
	check_int(error_log_count, 0, "full user list logs no error");
	check_int(list->user_count, 2, "full user list row count");

	check_int(list->users[0].id, 0, "first user id assigned");
	check_int(list->users[0].uid, 42, "first user uid mapped");
	check_str(list->users[0].username, expect_username, "first user username truncated");
	check_str(list->users[0].nickname, expect_nickname, "first user nickname truncated");
	check_int(list->users[0].gender, 'M', "first user gender mapped");
	check_int(list->users[0].gender_pub, 1, "first user gender_pub mapped");
	check_int(list->users[0].life, 100, "first user life mapped");
	check_int(list->users[0].exp, 200, "first user exp mapped");
	check_int(list->users[0].visit_count, 3, "first user visit_count mapped");
	check_int((long)list->users[0].signup_dt, 1700000000L, "first user signup time mapped");
	check_int((long)list->users[0].last_login_dt, 1700000001L, "first user last login time mapped");
	check_int((long)list->users[0].last_logout_dt, 1700000002L, "first user last logout time mapped");
	check_int((long)list->users[0].birthday, 1700000003L, "first user birthday mapped");
	check_str(list->users[0].intro, "hello intro", "first user intro mapped");
	check_int(list->users[0].intro == list->user_intro_buf ? 1 : 0, 1, "first user intro points into intro buffer");
	check_int(list->user_intro_buf[11], 0, "first user intro is NUL terminated");

	check_int(list->users[1].id, 1, "second user id assigned");
	check_int(list->users[1].uid, 7, "second user uid mapped");
	check_str(list->users[1].username, "", "second user NULL username defaults to empty");
	check_str(list->users[1].nickname, "", "second user NULL nickname defaults to empty");
	check_int(list->users[1].gender, 0, "second user NULL gender defaults to NUL");
	check_int(list->users[1].gender_pub, 0, "second user NULL gender_pub defaults to zero");
	check_int(list->users[1].life, 0, "second user NULL life defaults to zero");
	check_int(list->users[1].exp, 0, "second user NULL exp defaults to zero");
	check_int(list->users[1].visit_count, 0, "second user NULL visit_count defaults to zero");
	check_int((long)list->users[1].signup_dt, 0, "second user NULL signup time defaults to zero");
	check_int((long)list->users[1].last_login_dt, 0, "second user NULL last login time defaults to zero");
	check_int((long)list->users[1].last_logout_dt, 0, "second user NULL last logout time defaults to zero");
	check_int((long)list->users[1].birthday, 0, "second user NULL birthday defaults to zero");
	check_str(list->users[1].intro, "", "second user NULL intro defaults to empty");
	check_int(list->users[1].intro == list->user_intro_buf + 12 ? 1 : 0, 1,
			  "second user intro follows first intro in buffer");
	check_int(list->users[0].intro != list->users[1].intro ? 1 : 0, 1, "user intros occupy distinct buffer positions");
}

static void test_full_list_errors(USER_LIST *list)
{
	printf("Testing #2: full user list failures ...\n");
	reset_state();
	check_int(backend_leafok_user_list_load(NULL), -1, "NULL full list rejected");
	check_int(db_open_calls, 0, "NULL full list skips db_open");
	check_int(test_mysql.query_count, 0, "NULL full list performs no query");
	check_int(error_log_count, 1, "NULL full list logs one error");
	check_contains(last_log, "NULL pointer error", "NULL full list log message");

	reset_state();
	db_open_null = 1;
	check_int(backend_leafok_user_list_load(list), -1, "full list db_open failure returns -1");
	check_int(db_open_calls, 1, "full list db_open failure opens once");
	check_int(test_mysql.query_count, 0, "full list db_open failure performs no query");
	check_int(test_mysql.close_count, 0, "full list db_open failure closes nothing");
	check_int(test_mysql.free_count, 0, "full list db_open failure frees nothing");
	check_contains(last_log, "db_open() error", "full list db_open failure log");

	reset_state();
	test_mysql_push_fail();
	check_int(backend_leafok_user_list_load(list), -2, "full list query failure returns -2");
	check_int(test_mysql.query_count, 1, "full list query failure query count");
	check_int(test_mysql.close_count, 1, "full list query failure closes db");
	check_int(test_mysql.free_count, 0, "full list query failure frees no result");
	check_contains(last_log, "Query user info error: test mysql error", "full list query failure log");

	reset_state();
	test_mysql_push_null();
	check_int(backend_leafok_user_list_load(list), -2, "full list NULL result returns -2");
	check_int(test_mysql.query_count, 1, "full list NULL result query count");
	check_int(test_mysql.close_count, 1, "full list NULL result closes db");
	check_int(test_mysql.free_count, 0, "full list NULL result frees no result");
	check_contains(last_log, "Get user info data failed", "full list NULL result log");

	reset_state();
	(void)test_mysql_push_static(13);
	list->user_count = 99;
	check_int(backend_leafok_user_list_load(list), 0, "empty full user list load succeeds");
	check_int(list->user_count, 0, "empty full user list clears previous count");
	check_int(test_mysql.query_count, 1, "empty full user list query count");
	check_int(test_mysql.close_count, 1, "empty full user list closes db");
	check_int(test_mysql.free_count, 1, "empty full user list frees result");
	check_int(error_log_count, 0, "empty full user list logs no error");
}

static void test_full_list_caps(USER_LIST *list)
{
	size_t full_stride = (size_t)BBS_user_intro_max_len + 1;

	printf("Testing #3: full user list limits and intro buffer ...\n");
	reset_state();
	test_mysql_push_full_gen(BBS_max_user_count + 1, 0);
	check_int(backend_leafok_user_list_load(list), 0, "overflowing full user list load succeeds");
	check_int(list->user_count, BBS_max_user_count, "full user list capped at maximum");
	check_int(list->users[0].id, 0, "first capped user id assigned");
	check_int(list->users[0].uid, 1, "first capped user uid mapped");
	check_str(list->users[0].username, "genuser", "first capped user username mapped");
	check_str(list->users[0].intro, "", "first capped user NULL intro defaults to empty");
	check_int(list->users[0].intro == list->user_intro_buf ? 1 : 0, 1, "first capped intro points into buffer");
	check_int(list->users[BBS_max_user_count - 1].id, BBS_max_user_count - 1, "last capped user id assigned");
	check_int(list->users[BBS_max_user_count - 1].uid, BBS_max_user_count, "last capped user uid mapped");
	check_int(list->users[BBS_max_user_count - 1].intro ==
			  list->user_intro_buf + (size_t)(BBS_max_user_count - 1) ? 1 : 0,
			  1, "last capped intro offset follows empty intros");
	check_int(error_log_count, 1, "full user list overflow logged once");
	check_contains(last_log, "Too many users, exceed limit 100000", "full user list overflow log");
	check_int(test_mysql.close_count, 1, "full user list cap closes db");
	check_int(test_mysql.free_count, 1, "full user list cap frees result");

	reset_state();
	fill_chars(test_long_intro, (size_t)BBS_user_intro_max_len, 'x');
	test_mysql_push_full_gen(6250, 1);
	check_int(backend_leafok_user_list_load(list), 0, "long intro full list load succeeds");
	check_int(list->user_count, 6250, "long intro user count");
	check_int(error_log_count, 2, "intro buffer overflow logged for each overflowing row");
	check_contains(last_log, "OOM for user introduction: len=4096, i=6249",
				   "intro buffer overflow log names length and index");
	check_int(list->users[0].intro == list->user_intro_buf ? 1 : 0, 1, "first long intro at buffer start");
	check_int((int)strlen(list->users[0].intro), BBS_user_intro_max_len, "first long intro length");
	check_int(list->users[6247].intro == list->user_intro_buf + (size_t)6247 * full_stride ? 1 : 0,
			  1, "last fitting intro offset");
	check_int((int)strlen(list->users[6247].intro), BBS_user_intro_max_len, "last fitting intro length");
	check_str(list->users[6248].intro, "", "first overflowing intro becomes empty");
	check_str(list->users[6249].intro, "", "second overflowing intro becomes empty");
	check_int(list->users[6247].intro[4095], 'x', "last fitting intro retains final data byte");
	check_int(list->users[6247].intro[4096], 0, "last fitting intro NUL terminated");
	check_int(test_mysql.close_count, 1, "long intro load closes db");
	check_int(test_mysql.free_count, 1, "long intro load frees result");
}

static void test_online_mapping(USER_ONLINE_LIST *online)
{
	TEST_MYSQL_RESULT *res;
	char long_sid[BBS_session_id_length + 12];
	char long_ip[IP_ADDR_LEN + 12];
	char long_action[BBS_current_action_max_len + 12];
	char expect_sid[BBS_session_id_length + 1];
	char expect_ip[IP_ADDR_LEN];
	char expect_action[BBS_current_action_max_len + 1];

	printf("Testing #4: online user list mapping ...\n");
	reset_state();
	fill_chars(long_sid, (size_t)BBS_session_id_length + 8, 's');
	fill_chars(long_ip, (size_t)IP_ADDR_LEN + 10, 'i');
	fill_chars(long_action, (size_t)BBS_current_action_max_len + 10, 'a');
	fill_chars(expect_sid, (size_t)BBS_session_id_length, 's');
	fill_chars(expect_ip, (size_t)IP_ADDR_LEN - 1, 'i');
	fill_chars(expect_action, (size_t)BBS_current_action_max_len, 'a');

	res = test_mysql_push_static(6);
	test_mysql_static_row(res, "sid0", "0", "1.2.3.4", "VISIT", "100", "200");
	test_mysql_static_row(res, "sid1", (const char *)NULL, (const char *)NULL, (const char *)NULL,
						  (const char *)NULL, (const char *)NULL);
	test_mysql_static_row(res, "sid2", "900013", "1.2.3.4", "READ", "10", "20");
	test_mysql_static_row(res, "sid3", "900014", "1.2.3.4", "READ", "10", "20");
	test_mysql_static_row(res, long_sid, "21", long_ip, long_action, "1700000100", "1700000200");
	test_mysql_static_row(res, (const char *)NULL, "22", (const char *)NULL, (const char *)NULL,
						  (const char *)NULL, (const char *)NULL);
	online->user_count = 99;
	online->guest_count = 88;
	online->users[0].id = 77;

	check_int(backend_leafok_user_online_list_load(online, NULL), 0, "online list load succeeds");
	check_int(test_mysql.query_count, 1, "online list runs one query without login count");
	check_query_has(0, "SELECT SID, UID, ip, current_action, UNIX_TIMESTAMP(login_tm), "
					   "UNIX_TIMESTAMP(last_tm) FROM user_online "
					   "WHERE last_tm >= SUBDATE(NOW(), INTERVAL 600 SECOND) "
					   "ORDER BY last_tm DESC",
				   "online list query");
	check_int(test_mysql.close_count, 1, "online list closes db");
	check_int(test_mysql.free_count, 1, "online list frees result");
	check_int(error_log_count, 2, "online list logs skipped user errors");
	check_contains(last_log, "query_user_info_by_uid(900014) error", "online list user info error log");
	check_int(online->user_count, 2, "online list skips guests and invalid users");
	check_int(online->guest_count, 2, "online list counts guest uid 0 and NULL");
	check_int(query_info_calls, 4, "online list queries user info for non-guest rows");
	check_int(query_info_last_uid, 22, "online list last user info query uid");

	check_int(online->users[0].id, 0, "first online user id assigned");
	check_str(online->users[0].session_id, expect_sid, "online session id truncated to field size");
	check_str(online->users[0].ip, expect_ip, "online ip truncated to field size");
	check_str(online->users[0].current_action, expect_action, "online action truncated to field size");
	check_int(online->users[0].current_action_title == NULL ? 1 : 0, 1, "online action title stays NULL");
	check_int(online->users[0].user_info.id, 0, "online embedded user info id assigned");
	check_int(online->users[0].user_info.uid, 21, "online embedded user uid mapped");
	check_str(online->users[0].user_info.username, "u21", "online embedded username mapped");
	check_str(online->users[0].user_info.nickname, "nick21", "online embedded nickname mapped");
	check_int(online->users[0].user_info.gender, 'F', "online embedded gender mapped");
	check_int(online->users[0].user_info.gender_pub, 0, "online embedded gender_pub mapped");
	check_int(online->users[0].user_info.life, 111, "online embedded life mapped");
	check_int(online->users[0].user_info.exp, 222, "online embedded exp mapped");
	check_int(online->users[0].user_info.visit_count, 333, "online embedded visit_count mapped");
	check_str(online->users[0].user_info.intro, "", "online embedded intro defaults to empty");
	check_int((long)online->users[0].login_tm, 1700000100L, "online login time mapped");
	check_int((long)online->users[0].last_tm, 1700000200L, "online last time mapped");

	check_int(online->users[1].id, 1, "second online user id assigned");
	check_str(online->users[1].session_id, "", "second online NULL session id defaults to empty");
	check_str(online->users[1].ip, "", "second online NULL ip defaults to empty");
	check_str(online->users[1].current_action, "", "second online NULL action defaults to empty");
	check_int(online->users[1].current_action_title == NULL ? 1 : 0, 1, "second online action title stays NULL");
	check_int(online->users[1].user_info.id, 1, "second online embedded user info id assigned");
	check_int(online->users[1].user_info.uid, 22, "second online embedded user uid mapped");
	check_str(online->users[1].user_info.username, "u22", "second online embedded username mapped");
	check_str(online->users[1].user_info.intro, "", "second online embedded intro defaults to empty");
	check_int((long)online->users[1].login_tm, 0, "second online NULL login time defaults to zero");
	check_int((long)online->users[1].last_tm, 0, "second online NULL last time defaults to zero");
}

static void test_online_errors(USER_ONLINE_LIST *online)
{
	int login_count;

	printf("Testing #5: online user list failures and login count ...\n");
	reset_state();
	check_int(backend_leafok_user_online_list_load(NULL, NULL), -1, "NULL online list rejected");
	check_int(db_open_calls, 0, "NULL online list skips db_open");
	check_int(test_mysql.query_count, 0, "NULL online list performs no query");
	check_int(error_log_count, 1, "NULL online list logs one error");
	check_contains(last_log, "NULL pointer error", "NULL online list log message");

	reset_state();
	db_open_null = 1;
	check_int(backend_leafok_user_online_list_load(online, NULL), -1, "online list db_open failure returns -1");
	check_int(db_open_calls, 1, "online list db_open failure opens once");
	check_int(test_mysql.query_count, 0, "online list db_open failure performs no query");
	check_int(test_mysql.close_count, 0, "online list db_open failure closes nothing");
	check_contains(last_log, "db_open() error", "online list db_open failure log");

	reset_state();
	test_mysql_push_fail();
	check_int(backend_leafok_user_online_list_load(online, NULL), -2, "online list query failure returns -2");
	check_int(test_mysql.query_count, 1, "online list query failure query count");
	check_int(test_mysql.close_count, 1, "online list query failure closes db");
	check_int(test_mysql.free_count, 0, "online list query failure frees no result");
	check_contains(last_log, "Query user online error: test mysql error", "online list query failure log");

	reset_state();
	test_mysql_push_null();
	check_int(backend_leafok_user_online_list_load(online, NULL), -2, "online list NULL result returns -2");
	check_int(test_mysql.query_count, 1, "online list NULL result query count");
	check_int(test_mysql.close_count, 1, "online list NULL result closes db");
	check_int(test_mysql.free_count, 0, "online list NULL result frees no result");
	check_contains(last_log, "Get user online data failed", "online list NULL result log");

	reset_state();
	online->user_count = 77;
	online->guest_count = 88;
	(void)test_mysql_push_static(6);
	check_int(backend_leafok_user_online_list_load(online, NULL), 0, "empty online list load succeeds");
	check_int(online->user_count, 0, "empty online list clears previous count");
	check_int(online->guest_count, 0, "empty online list clears previous guest count");
	check_int(test_mysql.query_count, 1, "empty online list query count");
	check_int(test_mysql.free_count, 1, "empty online list frees result");
	check_int(test_mysql.close_count, 1, "empty online list closes db");
	check_int(error_log_count, 0, "empty online list logs no error");

	reset_state();
	(void)test_mysql_push_static(6);
	{
		TEST_MYSQL_RESULT *login_res = test_mysql_push_static(1);

		test_mysql_static_row(login_res, "88");
	}
	login_count = 77;
	check_int(backend_leafok_user_online_list_load(online, &login_count), 0,
			  "online list with login count succeeds");
	check_int(login_count, 88, "online login count read from login log");
	check_int(test_mysql.query_count, 2, "online login count adds second query");
	check_query_has(1, "SELECT ID FROM user_login_log ORDER BY ID DESC LIMIT 1",
					"online login count query");
	check_int(test_mysql.free_count, 2, "online login count frees both results");
	check_int(test_mysql.close_count, 1, "online login count closes db");
	check_int(error_log_count, 0, "online login count logs no error");

	reset_state();
	(void)test_mysql_push_static(6);
	(void)test_mysql_push_static(1);
	login_count = 77;
	check_int(backend_leafok_user_online_list_load(online, &login_count), 0,
			  "online list with empty login log succeeds");
	check_int(login_count, 0, "empty login log sets login count zero");
	check_int(test_mysql.query_count, 2, "empty login log runs second query");
	check_int(test_mysql.free_count, 2, "empty login log frees both results");
	check_int(test_mysql.close_count, 1, "empty login log closes db");

	reset_state();
	(void)test_mysql_push_static(6);
	test_mysql_push_fail();
	login_count = 77;
	check_int(backend_leafok_user_online_list_load(online, &login_count), -2,
			  "login log query failure returns -2");
	check_int(login_count, 77, "login log query failure leaves login count untouched");
	check_int(test_mysql.query_count, 2, "login log query failure query count");
	check_int(test_mysql.free_count, 1, "login log query failure frees only online result");
	check_int(test_mysql.close_count, 1, "login log query failure closes db");
	check_contains(last_log, "Query user_login_log error: test mysql error", "login log query failure log");

	reset_state();
	(void)test_mysql_push_static(6);
	test_mysql_push_null();
	login_count = 77;
	check_int(backend_leafok_user_online_list_load(online, &login_count), -2,
			  "login log NULL result returns -2");
	check_int(login_count, 77, "login log NULL result leaves login count untouched");
	check_int(test_mysql.query_count, 2, "login log NULL result query count");
	check_int(test_mysql.free_count, 1, "login log NULL result frees only online result");
	check_int(test_mysql.close_count, 1, "login log NULL result closes db");
	check_contains(last_log, "Get user_login_log data failed", "login log NULL result log");
}

static void test_online_list_cap(USER_ONLINE_LIST *online)
{
	int guest_idx[2] = {10000, 10002};

	printf("Testing #6: online user list cap ...\n");
	reset_state();
	test_mysql_push_online_gen(10004, guest_idx, 2);
	check_int(backend_leafok_user_online_list_load(online, NULL), 0, "overflowing online list load succeeds");
	check_int(online->user_count, BBS_max_user_online_count, "online user list capped at maximum");
	check_int(online->guest_count, 2, "online guests after cap still counted");
	check_int(query_info_calls, BBS_max_user_online_count, "online cap skips user info lookup past limit");
	check_int(error_log_count, 1, "online overflow logged once");
	check_contains(last_log, "Too many online users, exceed limit 10000", "online overflow log");
	check_int(online->users[0].id, 0, "first capped online id assigned");
	check_str(online->users[0].session_id, "sid", "first capped online session id mapped");
	check_str(online->users[0].ip, "10.0.0.1", "first capped online ip mapped");
	check_str(online->users[0].current_action, "READ", "first capped online action mapped");
	check_int(online->users[0].current_action_title == NULL ? 1 : 0, 1, "first capped action title NULL");
	check_int(online->users[0].user_info.id, 0, "first capped embedded user id assigned");
	check_int(online->users[0].user_info.uid, 1, "first capped online uid mapped");
	check_int((long)online->users[0].login_tm, 1700000100L, "first capped online login time mapped");
	check_int((long)online->users[0].last_tm, 1700000200L, "first capped online last time mapped");
	check_int(online->users[BBS_max_user_online_count - 1].id, BBS_max_user_online_count - 1,
			  "last capped online id assigned");
	check_int(online->users[BBS_max_user_online_count - 1].user_info.id, BBS_max_user_online_count - 1,
			  "last capped embedded user id assigned");
	check_int(online->users[BBS_max_user_online_count - 1].user_info.uid, BBS_max_user_online_count,
			  "last capped online uid mapped");
	check_int(test_mysql.query_count, 1, "online cap query count");
	check_int(test_mysql.close_count, 1, "online cap closes db");
	check_int(test_mysql.free_count, 1, "online cap frees result");
}

int main(void)
{
	USER_LIST *list;
	USER_ONLINE_LIST *online;

	list = calloc(1, sizeof(*list));
	online = calloc(1, sizeof(*online));
	if (list == NULL || online == NULL)
	{
		printf("allocation failed\n");
		free(list);
		free(online);
		return 1;
	}

	test_full_list_mapping(list);
	test_full_list_errors(list);
	test_full_list_caps(list);
	test_online_mapping(online);
	test_online_errors(online);
	test_online_list_cap(online);

	free(list);
	free(online);

	printf("backend_leafok_user_list: %d of %d checks passed\n", check_count - failed_count, check_count);
	return failed_count == 0 ? 0 : 1;
}
