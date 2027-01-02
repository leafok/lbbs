/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * test_backend_leafok_login
 *   - tester for leafok login, session and online-status backend
 *
 * Copyright (C) 2004-2005, 2025-2027  Ling YE <leaflet@leafok.com>
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "backend.h"
#include "backend_leafok_login.h"
#include "article_favor.h"
#include "article_view_log.h"
#include "bbs.h"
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
#include "user_register.h"
#include <ctype.h>
#include <mysql.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "fake_mysql.h"

#define mysql_query fake_mysql_query
#define mysql_store_result fake_mysql_store_result
#define mysql_use_result fake_mysql_use_result
#define mysql_fetch_row fake_mysql_fetch_row
#define mysql_free_result fake_mysql_free_result
#define mysql_close fake_mysql_close
#define mysql_error fake_mysql_error
#define mysql_insert_id fake_mysql_insert_id

#include <backend_leafok_login.c>

BBS_user_priv BBS_priv;
char BBS_username[BBS_username_max_len + 1];
char BBS_nickname[BBS_nickname_max_len + 1];
char BBS_user_tz[BBS_user_tz_max_len + 1];
int BBS_user_exp;
int BBS_sys_id;
time_t BBS_eula_tm;
int BBS_update_eula;
time_t BBS_login_tm;
int BBS_visit_count = 0;
time_t BBS_prev_login_tm = 0;
char BBS_prev_login_ip[BBS_login_ip_max_len + 1];
time_t BBS_last_access_tm;
char BBS_current_action[BBS_current_action_max_len + 1];
time_t BBS_current_action_tm;
const int BBS_current_action_refresh_interval = 60;
const int BBS_mail_check_interval = 60;
int BBS_mail_notify_flags;
time_t BBS_mail_check_tm;
int32_t BBS_mail_seen_private_mid;
int32_t BBS_mail_seen_reply_mid;
int32_t BBS_mail_seen_sysop_mid;
int32_t BBS_mail_slot_index;
uint32_t BBS_mail_slot_generation;
int BBS_register_pending;
const int BBS_login_retry_times = 3;
char hostaddr_client[IP_ADDR_LEN];
int SSH_v2;
volatile int SYS_server_exit;
ARTICLE_VIEW_LOG BBS_article_view_log;
ARTICLE_FAVOR BBS_article_favor;
SECTION_FAVOR BBS_section_favor;
USER_FRIEND BBS_user_friend;

static MYSQL session_db;
static MYSQL old_db;

static int check_count = 0;
static int failed_count = 0;
static int log_count = 0;
static int db_open_calls = 0;
static int db_open_null = 0;
static int load_priv_calls = 0;
static int load_priv_rc = 0;
static int load_priv_uid = -1;
static int view_load_calls = 0;
static int view_load_rc = 0;
static MYSQL *view_load_db = NULL;
static int view_load_uid = -1;
static int view_load_keep = -1;
static int favor_load_calls = 0;
static int favor_load_rc = 0;
static MYSQL *favor_load_db = NULL;
static int favor_load_uid = -1;
static int favor_load_keep = -1;
static int section_favor_load_calls = 0;
static int section_favor_load_rc = 0;
static MYSQL *section_favor_load_ptr_db = NULL;
static int section_favor_load_uid = -1;
static int section_favor_load_keep = -1;
static int friend_load_calls = 0;
static int friend_load_rc = 0;
static MYSQL *friend_load_db = NULL;
static int friend_load_uid = -1;
static int friend_load_keep = -1;
static int view_save_calls = 0;
static int view_save_rc = 0;
static MYSQL *view_save_db = NULL;
static int favor_save_calls = 0;
static int favor_save_rc = 0;
static MYSQL *favor_save_db = NULL;
static int section_favor_save_calls = 0;
static int section_favor_save_rc = 0;
static MYSQL *section_favor_save_db = NULL;
static int friend_save_calls = 0;
static int friend_save_rc = 0;
static MYSQL *friend_save_db = NULL;
static int user_register_calls = 0;
static int user_register_rc = 0;
static int mail_notify_calls = 0;
static int mail_notify_rc = 0;
static int mail_notify_ack_mail = -1;
static int mail_notify_ack_reply = -1;
static int ip_mask_calls = 0;
static int ip_mask_last_level = -1;
static char ip_mask_last_mask = '\0';

static char input_queue[16][32];
static int input_queue_len = 0;
static int input_pos = 0;
static int input_fail_at = -1;
static int input_calls = 0;
static int key_ex_script[8];
static int key_ex_len = 0;
static int key_ex_pos = 0;
static int key_ex_calls = 0;
static int key_ex_sec = -1;
static char key_ex_msg[256];
static char print_buf[8192];
static int clearscr_count = 0;
static int moveto_count = 0;
static int clrtoeol_count = 0;
static int iflush_count = 0;
static int press_count = 0;
static int display_file_count = 0;
static char display_file_name[128];
static int display_file_eof = -1;

static void reset_state(void);

static void reset_state_common(void)
{
	log_count = 0;
	db_open_calls = 0;
	db_open_null = 0;
	load_priv_calls = 0;
	load_priv_rc = 0;
	load_priv_uid = -1;
	view_load_calls = 0;
	view_load_rc = 0;
	view_load_db = NULL;
	view_load_uid = -1;
	view_load_keep = -1;
	favor_load_calls = 0;
	favor_load_rc = 0;
	favor_load_db = NULL;
	favor_load_uid = -1;
	favor_load_keep = -1;
	section_favor_load_calls = 0;
	section_favor_load_rc = 0;
	section_favor_load_ptr_db = NULL;
	section_favor_load_uid = -1;
	section_favor_load_keep = -1;
	friend_load_calls = 0;
	friend_load_rc = 0;
	friend_load_db = NULL;
	friend_load_uid = -1;
	friend_load_keep = -1;
	view_save_calls = 0;
	view_save_rc = 0;
	view_save_db = NULL;
	favor_save_calls = 0;
	favor_save_rc = 0;
	favor_save_db = NULL;
	section_favor_save_calls = 0;
	section_favor_save_rc = 0;
	section_favor_save_db = NULL;
	friend_save_calls = 0;
	friend_save_rc = 0;
	friend_save_db = NULL;
	user_register_calls = 0;
	user_register_rc = 0;
	mail_notify_calls = 0;
	mail_notify_rc = 0;
	mail_notify_ack_mail = -1;
	mail_notify_ack_reply = -1;
	ip_mask_calls = 0;
	ip_mask_last_level = -1;
	ip_mask_last_mask = '\0';
	input_queue_len = 0;
	input_pos = 0;
	input_fail_at = -1;
	input_calls = 0;
	key_ex_len = 0;
	key_ex_pos = 0;
	key_ex_calls = 0;
	key_ex_sec = -1;
	key_ex_msg[0] = '\0';
	print_buf[0] = '\0';
	clearscr_count = 0;
	moveto_count = 0;
	clrtoeol_count = 0;
	iflush_count = 0;
	press_count = 0;
	display_file_count = 0;
	display_file_name[0] = '\0';
	display_file_eof = -1;

	unsetenv("TZ");
	memset(&BBS_priv, 0, sizeof(BBS_priv));
	BBS_priv.uid = 42;
	BBS_priv.level = P_USER;
	BBS_priv.g_priv = S_DEFAULT;
	BBS_username[0] = '\0';
	BBS_nickname[0] = '\0';
	BBS_user_tz[0] = '\0';
	BBS_user_exp = 0;
	BBS_sys_id = 7;
	BBS_eula_tm = 0;
	BBS_update_eula = 0;
	BBS_login_tm = 0;
	BBS_last_access_tm = 0;
	BBS_current_action[0] = '\0';
	BBS_current_action_tm = time(NULL);
	BBS_mail_notify_flags = BBS_mail_notify_none;
	BBS_mail_check_tm = time(NULL);
	BBS_mail_seen_private_mid = 0;
	BBS_mail_seen_reply_mid = 0;
	BBS_mail_seen_sysop_mid = 0;
	BBS_mail_slot_index = -1;
	BBS_mail_slot_generation = 0;
	BBS_register_pending = 0;
	strncpy(hostaddr_client, "10.1.2.3", sizeof(hostaddr_client) - 1);
	SSH_v2 = 0;
	SYS_server_exit = 0;
	memset(&BBS_article_view_log, 0, sizeof(BBS_article_view_log));
	memset(&BBS_article_favor, 0, sizeof(BBS_article_favor));
	memset(&BBS_section_favor, 0, sizeof(BBS_section_favor));
	memset(&BBS_user_friend, 0, sizeof(BBS_user_friend));

	leafok_session_db = NULL;
	leafok_ssh_db = NULL;
	temp_passwd_pending = 0;
	temp_passwd_username[0] = '\0';
	temp_passwd_old[0] = '\0';
}

static void reset_state(void)
{
	fake_mysql_reset();
	reset_state_common();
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

static void check_query_has(int index, const char *needle, const char *what)
{
	check_int(fake_mysql_query_contains(index, needle), 1, what);
}

static void check_any_query_has(const char *needle, const char *what)
{
	check_int(fake_mysql_queries_contain(needle), 1, what);
}

static void check_no_query_has(const char *needle, const char *what)
{
	check_int(fake_mysql_queries_contain(needle), 0, what);
}

static void check_print_has(const char *needle, const char *what)
{
	check_int(strstr(print_buf, needle) != NULL ? 1 : 0, 1, what);
}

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

static void queue_input(const char *text)
{
	if (input_queue_len < 16)
	{
		copy_text(input_queue[input_queue_len], sizeof(input_queue[0]), text);
		input_queue_len++;
	}
}

static void set_keys_ex(const int *keys, int count)
{
	int i;

	for (i = 0; i < count && i < 8; i++)
	{
		key_ex_script[i] = keys[i];
	}
	key_ex_len = count;
	key_ex_pos = 0;
}

static void push_ok_n(int count)
{
	while (count-- > 0)
	{
		fake_mysql_push_ok(0);
	}
}

static void push_auth_prefix(void)
{
	FAKE_MYSQL_RESULT *res;

	fake_mysql_push_ok(0);
	fake_mysql_push_ok(0);
	res = fake_mysql_push_result(1);
	fake_mysql_result_row(res, "0");
	res = fake_mysql_push_result(1);
	fake_mysql_result_row(res, "0");
}

static void push_login_row(const char *uid, const char *username, const char *p_login,
						   const char *normal_pass, const char *temp_pass)
{
	FAKE_MYSQL_RESULT *res = fake_mysql_push_result(5);

	fake_mysql_result_row(res, uid, username, p_login, normal_pass, temp_pass);
}

static void push_user_info_row(const char *life, const char *last_login, const char *tz,
							   const char *exp, const char *nickname, const char *visit_count)
{
	FAKE_MYSQL_RESULT *res = fake_mysql_push_result(6);

	fake_mysql_result_row(res, life, last_login, tz, exp, nickname, visit_count);
}

char DATA_EULA[] = "data/eula.txt";
char DATA_LOGIN_ERROR[] = "data/login_error.txt";

int log_printf(enum log_level_t log_level, const char *app_file, int app_line, const char *format, ...)
{
	(void)log_level;
	(void)app_file;
	(void)app_line;
	(void)format;
	log_count++;
	return 0;
}

MYSQL *db_open(void)
{
	db_open_calls++;
	return db_open_null ? NULL : &fake_mysql.db;
}

size_t db_escape_string(MYSQL *db, char *dst, size_t dst_size, const char *src, size_t src_len)
{
	size_t i;
	size_t out = 0;

	(void)db;
	if (dst == NULL || dst_size == 0)
	{
		return 0;
	}
	for (i = 0; i < src_len && src != NULL; i++)
	{
		if (src[i] == '\'' || src[i] == '\\')
		{
			if (out + 2 >= dst_size)
			{
				break;
			}
			dst[out++] = '\\';
			dst[out++] = src[i];
		}
		else
		{
			if (out + 1 >= dst_size)
			{
				break;
			}
			dst[out++] = src[i];
		}
	}
	dst[out] = '\0';
	return out;
}

const char *ip_mask(char *s, int level, char mask)
{
	char *dot;

	ip_mask_calls++;
	ip_mask_last_level = level;
	ip_mask_last_mask = mask;
	dot = strrchr(s, '.');
	if (dot != NULL)
	{
		char *p = dot + 1;

		while (*p != '\0')
		{
			*p++ = mask;
		}
	}
	return s;
}

int load_priv(MYSQL *db, BBS_user_priv *p_priv, int uid)
{
	(void)db;
	load_priv_calls++;
	load_priv_uid = uid;
	if (load_priv_rc != 0)
	{
		return load_priv_rc;
	}
	memset(p_priv, 0, sizeof(*p_priv));
	p_priv->uid = uid;
	p_priv->level = (uid == 0 ? P_GUEST : P_USER);
	p_priv->g_priv = S_DEFAULT;
	return 0;
}

int article_view_log_load_db(MYSQL *db, int uid, ARTICLE_VIEW_LOG *p_view_log, int keep_inc)
{
	view_load_calls++;
	view_load_db = db;
	view_load_uid = uid;
	view_load_keep = keep_inc;
	(void)p_view_log;
	return view_load_rc;
}

int article_view_log_save_inc_db(MYSQL *db, const ARTICLE_VIEW_LOG *p_view_log)
{
	view_save_calls++;
	view_save_db = db;
	(void)p_view_log;
	return view_save_rc;
}

int article_favor_load_db(MYSQL *db, int uid, ARTICLE_FAVOR *p_favor, int keep_inc)
{
	favor_load_calls++;
	favor_load_db = db;
	favor_load_uid = uid;
	favor_load_keep = keep_inc;
	(void)p_favor;
	return favor_load_rc;
}

int article_favor_save_inc_db(MYSQL *db, const ARTICLE_FAVOR *p_favor)
{
	favor_save_calls++;
	favor_save_db = db;
	(void)p_favor;
	return favor_save_rc;
}

int section_favor_load_db(MYSQL *db, int uid, SECTION_FAVOR *p_favor, int keep_inc)
{
	section_favor_load_calls++;
	section_favor_load_ptr_db = db;
	section_favor_load_uid = uid;
	section_favor_load_keep = keep_inc;
	(void)p_favor;
	return section_favor_load_rc;
}

int section_favor_save_inc_db(MYSQL *db, const SECTION_FAVOR *p_favor)
{
	section_favor_save_calls++;
	section_favor_save_db = db;
	(void)p_favor;
	return section_favor_save_rc;
}

int user_friend_load_db(MYSQL *db, int uid, USER_FRIEND *p_friend, int keep_inc)
{
	friend_load_calls++;
	friend_load_db = db;
	friend_load_uid = uid;
	friend_load_keep = keep_inc;
	(void)p_friend;
	return friend_load_rc;
}

int user_friend_save_inc_db(MYSQL *db, const USER_FRIEND *p_friend)
{
	friend_save_calls++;
	friend_save_db = db;
	(void)p_friend;
	return friend_save_rc;
}

int user_register(void)
{
	user_register_calls++;
	return user_register_rc;
}

int user_mail_notify_sync(int ack_mail, int ack_reply)
{
	mail_notify_calls++;
	mail_notify_ack_mail = ack_mail;
	mail_notify_ack_reply = ack_reply;
	return mail_notify_rc;
}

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
	clrtoeol_count++;
}

int prints(const char *format, ...)
{
	va_list ap;
	size_t used = strlen(print_buf);
	int n;

	if (used >= sizeof(print_buf))
	{
		return 0;
	}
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

int press_any_key_ex(const char *msg, int sec)
{
	key_ex_calls++;
	key_ex_sec = sec;
	copy_text(key_ex_msg, sizeof(key_ex_msg), msg != NULL ? msg : "");
	if (key_ex_pos < key_ex_len)
	{
		return key_ex_script[key_ex_pos++];
	}
	return KEY_NULL;
}

int display_file(const char *filename, int eof_exit)
{
	display_file_count++;
	copy_text(display_file_name, sizeof(display_file_name), filename != NULL ? filename : "");
	display_file_eof = eof_exit;
	return 0;
}

int str_input(char *buffer, int buffer_length, enum io_echo_t echo_mode)
{
	const char *s;
	size_t len;

	input_calls++;
	(void)echo_mode;
	if (input_pos == input_fail_at)
	{
		input_pos++;
		return -1;
	}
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

static void test_password_helpers(void)
{
	printf("Testing #1: password helpers ...\n");
	reset_state();
	check_int(user_password_change_required(), 0, "no pending temp password");
	check_int(user_change_temp_password(), -1, "change without pending fails");
	check_int(db_open_calls, 0, "change without pending skips db_open");

	check_int(user_new_password_valid("Abc123", NULL), 1, "minimal valid password accepted");
	check_int(user_new_password_valid("Abcdef123456", ""), 1, "maximal valid password accepted");
	check_int(user_new_password_valid("Abc123", "alice"), 1, "password not containing username accepted");
	check_int(user_new_password_valid("Xyz123", "abc"), 1, "different username accepted");
	check_int(user_new_password_valid("Ab1", "alice"), 0, "too short rejected");
	check_int(user_new_password_valid("Abcdef1234567", "alice"), 0, "too long rejected");
	check_int(user_new_password_valid("abcdef1", "alice"), 0, "missing upper rejected");
	check_int(user_new_password_valid("ABCDEF1", "alice"), 0, "missing lower rejected");
	check_int(user_new_password_valid("Abcdefg", "alice"), 0, "missing digit rejected");
	check_int(user_new_password_valid("Abc!123", "alice"), 0, "non-alnum rejected");
	check_int(user_new_password_valid("Abc 123", "alice"), 0, "space rejected");
	check_int(user_new_password_valid("Xabc12", "ABC"), 0, "username matched case-insensitively rejected");
	check_int(user_new_password_valid("Xabc12", "xyz"), 1, "unrelated username accepted");
}

static void test_mail_watermark(void)
{
	FAKE_MYSQL_RESULT *res;

	printf("Testing #2: mail watermark ...\n");
	reset_state();
	BBS_priv.uid = 42;
	BBS_mail_seen_private_mid = 99;
	BBS_mail_seen_reply_mid = 99;
	BBS_mail_seen_sysop_mid = 99;
	BBS_mail_slot_index = 5;
	BBS_mail_slot_generation = 7;
	BBS_mail_notify_flags = BBS_mail_notify_mail;
	BBS_mail_check_tm = 123;
	fake_mysql_push_fail();
	check_int(user_mail_watermark_load(&fake_mysql.db), -1, "mail watermark query failure returns -1");
	check_int(BBS_mail_seen_private_mid, 0, "failure resets private mid");
	check_int(BBS_mail_seen_reply_mid, 0, "failure resets reply mid");
	check_int(BBS_mail_seen_sysop_mid, 0, "failure resets sysop mid");
	check_int(BBS_mail_slot_index, -1, "failure resets slot index");
	check_int(BBS_mail_slot_generation, 0, "failure resets slot generation");
	check_int(BBS_mail_notify_flags, BBS_mail_notify_none, "failure resets notify flags");
	check_int(BBS_mail_check_tm, 0, "failure resets check time");
	check_any_query_has("toUID = 42", "mail watermark query uses uid");
	check_any_query_has("ROW_NUMBER() OVER", "mail watermark query uses window function");

	reset_state();
	BBS_priv.uid = 42;
	fake_mysql_push_null();
	check_int(user_mail_watermark_load(&fake_mysql.db), -1, "mail watermark NULL result returns -1");

	reset_state();
	BBS_priv.uid = 42;
	fake_mysql_push_empty();
	check_int(user_mail_watermark_load(&fake_mysql.db), 0, "empty mail watermark succeeds");
	check_int(BBS_mail_seen_private_mid, 0, "empty result leaves private mid zero");
	check_int(BBS_mail_seen_reply_mid, 0, "empty result leaves reply mid zero");
	check_int(BBS_mail_seen_sysop_mid, 0, "empty result leaves sysop mid zero");

	reset_state();
	BBS_priv.uid = 42;
	res = fake_mysql_push_result(4);
	fake_mysql_result_row(res, "private", "15", "0", "0");
	fake_mysql_result_row(res, "private", "10", "0", "0");
	fake_mysql_result_row(res, "reply", "20", "1", "0");
	fake_mysql_result_row(res, "reply", "18", "1", "1");
	fake_mysql_result_row(res, "sysop", "30", (const char *)NULL, "1");
	fake_mysql_result_row(res, "sysop", "31", "0", (const char *)NULL);
	fake_mysql_result_row(res, "unknown", "40", "0", "0");
	fake_mysql_result_row(res, (const char *)NULL, "50", "0", "0");
	fake_mysql_result_row(res, "private", (const char *)NULL, "0", "0");
	check_int(user_mail_watermark_load(&fake_mysql.db), 0, "mail watermark rows succeed");
	check_int(BBS_mail_seen_private_mid, 15, "private read watermark uses max");
	check_int(BBS_mail_seen_reply_mid, 18, "reply unread skipped but deleted used");
	check_int(BBS_mail_seen_sysop_mid, 31, "sysop deleted and read watermarks used");
}

static void test_check_user_db(void)
{
	const char *bad_usernames[] = {"", "a", "ab", "1abc", "ab-cd", "abcdefghijklm"};
	const char *bad_passwords[] = {"", "abcd", "abc!de", "Abcdef1234567"};
	int i;

	printf("Testing #3: check_user_db ...\n");
	reset_state();
	check_int(check_user_db(NULL, "alice", "Pass123"), -1, "NULL db rejected");

	for (i = 0; i < (int)(sizeof(bad_usernames) / sizeof(bad_usernames[0])); i++)
	{
		reset_state();
		check_int(check_user_db(&fake_mysql.db, bad_usernames[i], "Pass123"), 1, "bad username format rejected");
		check_int(fake_mysql.query_count, 0, "bad username performs no query");
		check_print_has("用户名或密码格式错误", "bad username prints format error");
	}
	for (i = 0; i < (int)(sizeof(bad_passwords) / sizeof(bad_passwords[0])); i++)
	{
		reset_state();
		check_int(check_user_db(&fake_mysql.db, "alice", bad_passwords[i]), 1, "bad password format rejected");
		check_int(fake_mysql.query_count, 0, "bad password performs no query");
		check_print_has("用户名或密码格式错误", "bad password prints format error");
	}

	reset_state();
	fake_mysql_push_ok(0);
	fake_mysql_push_ok(0);
	{
		FAKE_MYSQL_RESULT *res = fake_mysql_push_result(1);

		fake_mysql_result_row(res, "10");
	}
	check_int(check_user_db(&fake_mysql.db, "alice", "Pass123"), 1, "source lockout returns 1");
	check_query_has(2, "user_err_login_log", "source lockout queries err log");
	check_query_has(2, "LIKE '10.1.2.%'", "source lockout masks client ip");
	check_int(ip_mask_calls, 1, "ip_mask called once");
	check_int(ip_mask_last_level, 1, "ip_mask level");
	check_int(ip_mask_last_mask, '%', "ip_mask mask char");
	check_print_has("来源存在多次失败登陆尝试", "source lockout message printed");
	check_any_query_has("ROLLBACK", "source lockout rolls back");
	check_any_query_has("SET autocommit=1", "source lockout restores autocommit");

	reset_state();
	fake_mysql_push_ok(0);
	fake_mysql_push_ok(0);
	{
		FAKE_MYSQL_RESULT *res = fake_mysql_push_result(1);

		fake_mysql_result_row(res, "0");
	}
	{
		FAKE_MYSQL_RESULT *res = fake_mysql_push_result(1);

		fake_mysql_result_row(res, "3");
	}
	check_int(check_user_db(&fake_mysql.db, "alice", "Pass123"), 1, "account lockout returns 1");
	check_query_has(3, "username = 'alice'", "account lockout query uses username");
	check_print_has("账户存在多次失败登陆尝试", "account lockout message printed");
	check_any_query_has("ROLLBACK", "account lockout rolls back");

	reset_state();
	fake_mysql_push_ok(0);
	fake_mysql_push_ok(0);
	fake_mysql_push_fail();
	check_int(check_user_db(&fake_mysql.db, "alice", "Pass123"), -1, "source count query failure returns -1");
	check_any_query_has("ROLLBACK", "source count failure rolls back");

	reset_state();
	fake_mysql_push_ok(0);
	fake_mysql_push_ok(0);
	fake_mysql_push_null();
	check_int(check_user_db(&fake_mysql.db, "alice", "Pass123"), -1, "source count result NULL returns -1");

	reset_state();
	push_auth_prefix();
	fake_mysql_push_fail();
	check_int(check_user_db(&fake_mysql.db, "alice", "Pass123"), -1, "login query failure returns -1");
	check_any_query_has("ROLLBACK", "login query failure rolls back");

	reset_state();
	push_auth_prefix();
	fake_mysql_push_null();
	check_int(check_user_db(&fake_mysql.db, "alice", "Pass123"), -1, "login result NULL returns -1");

	reset_state();
	push_auth_prefix();
	fake_mysql_push_empty();
	fake_mysql_push_ok(0);
	fake_mysql_push_ok(0);
	check_int(check_user_db(&fake_mysql.db, "alice", "Pass123"), 1, "wrong password returns 1");
	check_query_has(4, "SELECT UID, username, p_login", "login user query");
	check_query_has(5, "INSERT INTO user_err_login_log(username, password, login_dt, login_ip) VALUES('alice', 'Pass123'", "failed login logged");
	check_query_has(6, "COMMIT", "failed login commits");
	check_query_has(7, "SET autocommit=1", "failed login restores autocommit");
	check_print_has("错误的用户名或密码", "wrong password message printed");

	reset_state();
	push_auth_prefix();
	fake_mysql_push_empty();
	fake_mysql_push_fail();
	check_int(check_user_db(&fake_mysql.db, "alice", "Pass123"), -1, "err login insert failure returns -1");
	check_any_query_has("ROLLBACK", "err login insert failure rolls back");

	reset_state();
	push_auth_prefix();
	fake_mysql_push_empty();
	fake_mysql_push_ok(0);
	fake_mysql_push_fail();
	check_int(check_user_db(&fake_mysql.db, "alice", "Pass123"), -1, "err login commit failure returns -1");
	check_any_query_has("ROLLBACK", "err login commit failure rolls back");

	reset_state();
	push_auth_prefix();
	push_login_row("42", "alice", "0", "1", "0");
	fake_mysql_push_empty();
	fake_mysql_push_ok(0);
	fake_mysql_push_ok(0);
	check_int(check_user_db(&fake_mysql.db, "alice", "Pass123"), 1, "p_login=0 login returns 1");
	check_print_has("您目前无权登陆", "p_login=0 message printed");
	check_any_query_has("INSERT INTO user_login_log", "p_login=0 still logs login");

	reset_state();
	queue_input("alice");
	queue_input("Pass123");
	BBS_eula_tm = 0;
	push_auth_prefix();
	push_login_row("42", "alice", "1", "1", "0");
	{
		FAKE_MYSQL_RESULT *res = fake_mysql_push_result(1);

		fake_mysql_result_row(res, "10.1.2.3");
	}
	fake_mysql_push_ok(0);
	fake_mysql_push_ok(0);
	fake_mysql_push_ok(0);
	push_user_info_row("999", "1000", "UTC", "123", "Alice", "313");
	fake_mysql_push_empty();
	fake_mysql_push_ok(0);
	fake_mysql_push_ok(0);
	fake_mysql_push_ok(0);
	fake_mysql_push_ok(0);
	check_int(check_user_db(&fake_mysql.db, "alice", "Pass123"), 0, "successful login returns 0");
	check_int(load_priv_calls, 1, "successful login loads priv");
	check_int(load_priv_uid, 42, "load_priv uid");
	check_str(BBS_username, "alice", "login sets username");
	check_str(BBS_nickname, "Alice", "login sets nickname");
	check_str(BBS_user_tz, "UTC", "login sets timezone");
	check_int(BBS_user_exp, 123, "login sets exp");
	check_int(BBS_priv.uid, 42, "login sets priv uid");
	check_int(BBS_login_tm > 0, 1, "login sets login time");
	check_int(BBS_last_access_tm > 0, 1, "login sets last access time");
	check_int(BBS_visit_count, 314, "login sets visit count");
	check_int(BBS_prev_login_tm, 1000, "login sets previous login time");
	check_str(BBS_prev_login_ip, "10.1.2.3", "login sets previous login ip");
	check_query_has(5, "SELECT login_ip FROM user_login_log WHERE UID = 42", "previous login query");
	check_query_has(6, "INSERT INTO user_login_log(UID, login_dt, login_ip) VALUES(42", "login log inserted");
	check_query_has(9, "SELECT life, UNIX_TIMESTAMP(last_login_dt), user_timezone, exp, nickname, visit_count", "user info query");
	check_query_has(10, "toUID = 42", "mail watermark query uses loaded uid");
	check_query_has(11, "UPDATE user_pubinfo SET visit_count = visit_count + 1", "visit count updated");
	check_query_has(12, "INSERT INTO visit_log", "visit log added");
	check_query_has(13, "DELETE FROM user_online", "old online row deleted");
	check_query_has(14, "INSERT INTO user_online", "online row inserted");
	check_str(getenv("TZ") != NULL ? getenv("TZ") : "", ":UTC", "TZ env updated");

	reset_state();
	queue_input("alice");
	queue_input("Pass123");
	push_auth_prefix();
	push_login_row("42", "alice", "1", "0", "1");
	fake_mysql_push_ok(0);
	check_int(check_user_db(&fake_mysql.db, "alice", "Pass123"), 3, "temp password login returns 3");
	check_int(BBS_priv.uid, 42, "temp login leaves priv uid default");
	check_str(BBS_username, "alice", "temp login stores username");
	check_int(user_password_change_required(), 1, "temp login marks pending");
	check_str(temp_passwd_username, "alice", "temp login stores temp username");
	check_str(temp_passwd_old, "Pass123", "temp login stores old password");
	check_query_has(5, "COMMIT", "temp login commits before returning 3");
	check_query_has(6, "SET autocommit=1", "temp login restores autocommit");
	check_no_query_has("INSERT INTO user_login_log", "temp login does not log login yet");
}

static void prepare_temp_pending(const char *username, const char *old_password)
{
	temp_passwd_pending = 1;
	copy_text(temp_passwd_username, sizeof(temp_passwd_username), username);
	copy_text(temp_passwd_old, sizeof(temp_passwd_old), old_password);
}

static void test_change_temp_password(void)
{
	FAKE_MYSQL_RESULT *res;

	printf("Testing #4: change temp password ...\n");
	reset_state();
	prepare_temp_pending("alice", "Pass123");
	input_fail_at = 0;
	check_int(user_change_temp_password(), -1, "input failure aborts change");
	check_int(user_password_change_required(), 0, "input failure clears pending");
	check_int(db_open_calls, 0, "input failure skips db_open");
	check_str(temp_passwd_username, "", "input failure clears pending username");
	check_str(temp_passwd_old, "", "input failure clears pending password");

	reset_state();
	prepare_temp_pending("alice", "Pass123");
	SYS_server_exit = 1;
	check_int(user_change_temp_password(), -1, "server exit aborts change");
	check_int(user_password_change_required(), 0, "server exit clears pending");
	check_int(db_open_calls, 0, "server exit skips db_open");

	reset_state();
	prepare_temp_pending("alice", "Pass123");
	queue_input("short");
	queue_input("NewPass1");
	queue_input("WrongPass1");
	queue_input("NewPass1");
	queue_input("NewPass1");
	fake_mysql_push_ok(0);
	fake_mysql_push_ok(0);
	res = fake_mysql_push_result(1);
	fake_mysql_result_row(res, "42");
	fake_mysql_push_ok(0);
	fake_mysql_push_ok(0);
	fake_mysql_push_ok(0);
	fake_mysql_push_ok(0);
	check_int(user_change_temp_password(), 0, "password change succeeds after validation loop");
	check_int(input_calls, 5, "invalid and mismatched inputs retried");
	check_int(press_count, 1, "password change waits for key");
	check_int(db_open_calls, 1, "password change opens db");
	check_int(fake_mysql.close_count, 1, "password change closes db");
	check_int(user_password_change_required(), 0, "successful change clears pending");
	check_str(temp_passwd_username, "", "successful change clears pending username");
	check_str(temp_passwd_old, "", "successful change clears pending password");
	check_query_has(0, "SET autocommit=0", "change disables autocommit");
	check_query_has(1, "BEGIN", "change begins transaction");
	check_query_has(2, "SELECT UID FROM user_list WHERE username = 'alice' AND temp_password = SHA2('Pass123', 256) AND enable FOR UPDATE", "change validates old password");
	check_query_has(3, "UPDATE user_pubinfo SET life = GREATEST(150, life) WHERE UID = 42", "change updates life");
	check_query_has(4, "UPDATE user_list SET password = SHA2('NewPass1', 256), temp_password = '', verified = 1 WHERE UID = 42", "change updates password");
	check_query_has(5, "INSERT INTO user_login_log(UID, login_dt, login_ip) VALUES (42, NOW(), '10.1.2.3')", "change logs login");
	check_query_has(6, "COMMIT", "change commits");
	check_query_has(7, "SET autocommit=1", "change restores autocommit");
	check_print_has("密码修改成功", "success message printed");

	reset_state();
	prepare_temp_pending("alice", "OldPass1");
	queue_input("NewPass1");
	queue_input("NewPass1");
	fake_mysql_push_ok(0);
	fake_mysql_push_ok(0);
	fake_mysql_push_empty();
	check_int(user_change_temp_password(), -1, "stale temp password returns -1");
	check_int(user_password_change_required(), 0, "stale password clears pending");
	check_int(fake_mysql.close_count, 1, "stale password closes db");
	check_query_has(3, "ROLLBACK", "stale password rolls back");
	check_query_has(4, "SET autocommit=1", "stale password restores autocommit");
	check_print_has("临时密码已失效", "stale password message printed");
	check_int(press_count, 1, "stale password waits for key");

	reset_state();
	prepare_temp_pending("alice", "OldPass1");
	queue_input("NewPass1");
	queue_input("NewPass1");
	fake_mysql_push_ok(0);
	fake_mysql_push_ok(0);
	res = fake_mysql_push_result(1);
	fake_mysql_result_row(res, "42");
	fake_mysql_push_fail();
	check_int(user_change_temp_password(), -1, "update failure returns -1");
	check_int(user_password_change_required(), 0, "update failure clears pending");
	check_int(fake_mysql.close_count, 1, "update failure closes db");
	check_any_query_has("ROLLBACK", "update failure rolls back");
	check_any_query_has("SET autocommit=1", "update failure restores autocommit");

	reset_state();
	prepare_temp_pending("alice", "OldPass1");
	queue_input("NewPass1");
	queue_input("NewPass1");
	fake_mysql_push_ok(0);
	fake_mysql_push_ok(0);
	res = fake_mysql_push_result(1);
	fake_mysql_result_row(res, "42");
	fake_mysql_push_ok(0);
	fake_mysql_push_ok(0);
	fake_mysql_push_ok(0);
	fake_mysql_push_fail();
	check_int(user_change_temp_password(), -1, "commit failure returns -1");
	check_int(user_password_change_required(), 0, "commit failure clears pending");
	check_any_query_has("ROLLBACK", "commit failure rolls back");

	reset_state();
	prepare_temp_pending("alice", "OldPass1");
	queue_input("NewPass1");
	queue_input("NewPass1");
	db_open_null = 1;
	check_int(user_change_temp_password(), -1, "db_open failure returns -1");
	check_int(user_password_change_required(), 0, "db_open failure clears pending");
	check_int(fake_mysql.query_count, 0, "db_open failure performs no query");
}

static void test_bbs_login_db(void)
{
	printf("Testing #5: bbs_login_db ...\n");
	reset_state();
	check_int(bbs_login_db(NULL), -1, "NULL db rejected");

	reset_state();
	SYS_server_exit = 1;
	check_int(bbs_login_db(&fake_mysql.db), -1, "server exit ends login");
	check_int(display_file_count, 1, "failed login shows error file");
	check_str(display_file_name, DATA_LOGIN_ERROR, "failed login file name");

	reset_state();
	queue_input("guest");
	push_ok_n(3);
	check_int(bbs_login_db(&fake_mysql.db), 0, "guest login succeeds");
	check_str(BBS_username, "guest", "guest username set");
	check_str(BBS_nickname, "Guest", "guest nickname set");
	check_int(BBS_user_exp, 0, "guest exp zero");
	check_int(load_priv_calls, 1, "guest loads priv");
	check_int(load_priv_uid, 0, "guest priv uid zero");
	check_any_query_has("INSERT INTO visit_log", "guest adds visit log");
	check_any_query_has("INSERT INTO user_online", "guest adds online row");

	reset_state();
	queue_input("new");
	check_int(bbs_login_db(&fake_mysql.db), -1, "register request ends login");
	check_int(user_register_calls, 1, "register request calls user_register");
	check_int(load_priv_calls, 0, "register request skips priv load");

	reset_state();
	queue_input("");
	queue_input("guest");
	push_ok_n(3);
	check_int(bbs_login_db(&fake_mysql.db), 0, "empty username retries login");
	check_int(input_calls, 2, "empty username consumes one attempt");
	check_str(BBS_username, "guest", "retry guest login succeeds");

	reset_state();
	input_fail_at = 0;
	queue_input("");
	queue_input("guest");
	push_ok_n(3);
	check_int(bbs_login_db(&fake_mysql.db), 0, "input failure retries login");
	check_int(input_calls, 2, "input failure consumes one attempt");
	check_str(BBS_username, "guest", "guest login after input failure");

	reset_state();
	check_int(bbs_login_db(&fake_mysql.db), -1, "all login attempts fail");
	check_int(input_calls, 3, "login retries bounded");
	check_int(display_file_count, 1, "exhausted login shows error file");
}

static void test_login_wrapper(void)
{
	printf("Testing #6: backend_leafok_login ...\n");
	reset_state();
	db_open_null = 1;
	check_int(backend_leafok_login(), -1, "wrapper db_open failure returns -1");

	reset_state();
	SSH_v2 = 1;
	prepare_temp_pending("alice", "OldPass1");
	input_fail_at = 0;
	check_int(backend_leafok_login(), -1, "SSH pending temp password returns -1");
	check_int(user_password_change_required(), 0, "wrapper temp change clears pending");
	check_int(fake_mysql.close_count, 1, "wrapper closes db after temp change");
	check_int(leafok_session_db == NULL ? 1 : 0, 1, "failed temp login leaves no session db");

	reset_state();
	SSH_v2 = 1;
	BBS_register_pending = 1;
	check_int(backend_leafok_login(), -1, "SSH register pending returns -1");
	check_int(BBS_register_pending, 0, "register pending flag cleared");
	check_int(user_register_calls, 1, "register pending calls user_register");
	check_int(fake_mysql.close_count, 1, "register pending closes db");
	check_int(leafok_session_db == NULL ? 1 : 0, 1, "register pending leaves no session db");

	reset_state();
	SSH_v2 = 1;
	strncpy(BBS_username, "alice", sizeof(BBS_username) - 1);
	check_int(backend_leafok_login(), 0, "SSH login succeeds");
	check_int(key_ex_calls, 1, "SSH welcome prompt shown");
	check_int(key_ex_sec, 60, "SSH welcome timeout");
	check_int(strstr(key_ex_msg, "alice") != NULL ? 1 : 0, 1, "SSH welcome contains username");
	check_int(leafok_session_db == &fake_mysql.db ? 1 : 0, 1, "SSH login stores session db");
	check_int(fake_mysql.close_count, 0, "SSH login keeps new db open");

	reset_state();
	SSH_v2 = 1;
	strncpy(BBS_username, "alice", sizeof(BBS_username) - 1);
	leafok_session_db = &old_db;
	check_int(backend_leafok_login(), 0, "second SSH login succeeds");
	check_int(fake_mysql.close_count, 1, "second SSH login closes previous session db");
	check_int(leafok_session_db == &fake_mysql.db ? 1 : 0, 1, "second SSH login replaces session db");

	reset_state();
	SSH_v2 = 0;
	SYS_server_exit = 1;
	check_int(backend_leafok_login(), -1, "non-SSH login failure returns -1");
	check_int(fake_mysql.close_count, 1, "non-SSH failure closes db");
	check_int(display_file_count, 1, "non-SSH failure shows error file");
	check_int(leafok_session_db == NULL ? 1 : 0, 1, "non-SSH failure leaves no session db");

	reset_state();
	SSH_v2 = 0;
	queue_input("guest");
	push_ok_n(3);
	check_int(backend_leafok_login(), 0, "non-SSH guest login succeeds");
	check_str(BBS_username, "guest", "non-SSH guest username set");
	check_int(leafok_session_db == &fake_mysql.db ? 1 : 0, 1, "non-SSH login stores session db");
	check_int(fake_mysql.close_count, 0, "non-SSH login keeps new db open");

	reset_state();
	SSH_v2 = 0;
	queue_input("new");
	check_int(backend_leafok_login(), -1, "non-SSH register ends login");
	check_int(user_register_calls, 1, "non-SSH register calls user_register");
	check_int(fake_mysql.close_count, 1, "non-SSH register closes db");
	check_int(leafok_session_db == NULL ? 1 : 0, 1, "non-SSH register leaves no session db");
}

static void test_session_load(void)
{
	printf("Testing #7: session_load ...\n");
	reset_state();
	check_int(backend_leafok_session_load(), -1, "load without session db returns -1");
	check_int(view_load_calls, 0, "missing session db skips view load");

	reset_state();
	BBS_priv.uid = 42;
	leafok_session_db = &session_db;
	view_load_rc = -1;
	check_int(backend_leafok_session_load(), -1, "view load failure returns -1");
	check_int(view_load_calls, 1, "view load attempted");
	check_int(view_load_db == &session_db ? 1 : 0, 1, "view load db");
	check_int(view_load_uid, 42, "view load uid");
	check_int(view_load_keep, 0, "view load keep_inc");
	check_int(favor_load_calls, 0, "view failure skips favor");
	check_int(section_favor_load_calls, 0, "view failure skips section favor");
	check_int(friend_load_calls, 0, "view failure skips friend");
	check_int(fake_mysql.close_count, 0, "view failure leaves session db open");
	check_int(leafok_session_db == &session_db ? 1 : 0, 1, "view failure keeps session db");

	reset_state();
	BBS_priv.uid = 42;
	leafok_session_db = &session_db;
	favor_load_rc = -1;
	check_int(backend_leafok_session_load(), -1, "favor load failure returns -1");
	check_int(view_load_calls, 1, "view load before favor failure");
	check_int(favor_load_calls, 1, "favor load attempted");
	check_int(section_favor_load_calls, 0, "favor failure skips section favor");
	check_int(friend_load_calls, 0, "favor failure skips friend");
	check_int(leafok_session_db == &session_db ? 1 : 0, 1, "favor failure keeps session db");

	reset_state();
	BBS_priv.uid = 42;
	leafok_session_db = &session_db;
	section_favor_load_rc = -1;
	check_int(backend_leafok_session_load(), -1, "section favor load failure returns -1");
	check_int(favor_load_calls, 1, "favor load before section favor failure");
	check_int(section_favor_load_calls, 1, "section favor load attempted");
	check_int(friend_load_calls, 0, "section favor failure skips friend");
	check_int(leafok_session_db == &session_db ? 1 : 0, 1, "section favor failure keeps session db");

	reset_state();
	BBS_priv.uid = 42;
	leafok_session_db = &session_db;
	friend_load_rc = -1;
	check_int(backend_leafok_session_load(), -1, "friend load failure returns -1");
	check_int(favor_load_calls, 1, "favor load before friend failure");
	check_int(section_favor_load_calls, 1, "section favor load before friend failure");
	check_int(friend_load_calls, 1, "friend load attempted");
	check_int(leafok_session_db == &session_db ? 1 : 0, 1, "friend failure keeps session db");

	reset_state();
	BBS_priv.uid = 42;
	leafok_session_db = &session_db;
	BBS_current_action[0] = '\0';
	BBS_current_action_tm = 0;
	BBS_mail_check_tm = time(NULL);
	fake_mysql_push_ok(0);
	check_int(backend_leafok_session_load(), 0, "session load succeeds");
	check_int(view_load_keep, 0, "session load view keep_inc 0");
	check_int(favor_load_keep, 0, "session load favor keep_inc 0");
	check_int(section_favor_load_keep, 0, "session load section favor keep_inc 0");
	check_int(friend_load_keep, 0, "session load friend keep_inc 0");
	check_int(favor_load_uid, 42, "favor load uid");
	check_int(section_favor_load_uid, 42, "section favor load uid");
	check_int(friend_load_uid, 42, "friend load uid");
	check_int(fake_mysql.close_count, 1, "session load closes db");
	check_int(leafok_session_db == NULL ? 1 : 0, 1, "session load clears session db");
	check_str(BBS_current_action, "MENU", "session load updates action");
	check_int(BBS_current_action_tm > 0, 1, "session load updates action time");
	check_query_has(0, "current_action = 'MENU'", "session load updates online action");

	reset_state();
	BBS_priv.uid = 42;
	leafok_session_db = &session_db;
	BBS_current_action[0] = '\0';
	BBS_current_action_tm = 0;
	BBS_mail_check_tm = time(NULL);
	fake_mysql_push_fail();
	check_int(backend_leafok_session_load(), 0, "online update failure still succeeds");
	check_int(fake_mysql.close_count, 1, "online failure closes db");
	check_int(leafok_session_db == NULL ? 1 : 0, 1, "online failure clears session db");
	check_int(log_count > 0 ? 1 : 0, 1, "online failure logged");
}

static void test_session_save_cleanup(void)
{
	int pid = (int)getpid();
	char expected_sid[64];

	snprintf(expected_sid, sizeof(expected_sid), "Telnet_Process_%d", pid);

	printf("Testing #8: session_save and cleanup ...\n");
	reset_state();
	BBS_priv.uid = 42;
	db_open_null = 1;
	check_int(backend_leafok_session_save(), -1, "session save db_open failure returns -1");
	check_int(view_save_calls, 0, "save failure skips view save");

	reset_state();
	BBS_priv.uid = 42;
	fake_mysql_push_ok(0);
	check_int(backend_leafok_session_save(), 0, "session save succeeds");
	check_int(view_save_calls, 1, "save view called");
	check_int(favor_save_calls, 1, "save favor called");
	check_int(section_favor_save_calls, 1, "save section favor called");
	check_int(friend_save_calls, 1, "save friend called");
	check_int(view_save_db == &fake_mysql.db ? 1 : 0, 1, "view save db");
	check_int(favor_save_db == &fake_mysql.db ? 1 : 0, 1, "favor save db");
	check_int(section_favor_save_db == &fake_mysql.db ? 1 : 0, 1, "section favor save db");
	check_int(friend_save_db == &fake_mysql.db ? 1 : 0, 1, "friend save db");
	check_int(fake_mysql.close_count, 1, "save closes db");
	check_query_has(0, "UPDATE user_pubinfo SET exp = exp + FLOOR", "save updates exp");
	check_query_has(0, "WHERE UID = 42", "save exp uses uid");

	reset_state();
	BBS_priv.uid = 42;
	view_save_rc = -1;
	favor_save_rc = -1;
	section_favor_save_rc = -1;
	friend_save_rc = -1;
	fake_mysql_push_fail();
	check_int(backend_leafok_session_save(), 0, "save helper failures still succeed");
	check_int(view_save_calls, 1, "failing save still calls view");
	check_int(favor_save_calls, 1, "failing save still calls favor");
	check_int(section_favor_save_calls, 1, "failing save still calls section favor");
	check_int(friend_save_calls, 1, "failing save still calls friend");
	check_int(fake_mysql.close_count, 1, "failing save closes db");
	check_int(log_count > 0 ? 1 : 0, 1, "save failures logged");

	reset_state();
	db_open_null = 1;
	backend_leafok_session_cleanup();
	check_int(db_open_calls, 1, "cleanup without session tries db_open");
	check_int(fake_mysql.close_count, 0, "cleanup without db closes nothing");

	reset_state();
	BBS_priv.uid = 42;
	fake_mysql_push_ok(0);
	backend_leafok_session_cleanup();
	check_int(db_open_calls, 1, "cleanup opens own db");
	check_int(fake_mysql.close_count, 1, "cleanup closes own db");
	check_int(leafok_session_db == NULL ? 1 : 0, 1, "cleanup own db leaves session null");
	check_query_has(0, expected_sid, "cleanup deletes process online row");

	reset_state();
	BBS_priv.uid = 42;
	leafok_session_db = &session_db;
	fake_mysql_push_ok(0);
	backend_leafok_session_cleanup();
	check_int(db_open_calls, 0, "cleanup reuses session db");
	check_int(fake_mysql.close_count, 1, "cleanup closes session db");
	check_int(leafok_session_db == NULL ? 1 : 0, 1, "cleanup clears session db");
	check_query_has(0, expected_sid, "cleanup session db deletes online row");

	reset_state();
	BBS_priv.uid = 42;
	leafok_session_db = &session_db;
	fake_mysql_push_fail();
	backend_leafok_session_cleanup();
	check_int(fake_mysql.close_count, 1, "cleanup delete failure still closes db");
	check_int(leafok_session_db == NULL ? 1 : 0, 1, "cleanup delete failure clears session db");
	check_int(log_count > 0 ? 1 : 0, 1, "cleanup delete failure logged");

	reset_state();
	fake_mysql_push_fail();
	backend_leafok_session_cleanup();
	check_int(fake_mysql.close_count, 1, "cleanup own db delete failure still closes");
	check_int(leafok_session_db == NULL ? 1 : 0, 1, "cleanup own failure leaves session null");
}

static void test_ssh_auth(void)
{
	printf("Testing #9: ssh auth and cleanup ...\n");
	reset_state();
	db_open_null = 1;
	check_int(backend_leafok_ssh_auth("guest", ""), -1, "ssh db_open failure returns -1");
	check_int(leafok_ssh_db == NULL ? 1 : 0, 1, "ssh db_open failure leaves sql db null");

	reset_state();
	push_ok_n(3);
	check_int(backend_leafok_ssh_auth("guest", ""), 0, "ssh guest succeeds");
	check_str(BBS_username, "guest", "ssh guest username");
	check_str(BBS_nickname, "Guest", "ssh guest nickname");
	check_int(BBS_user_exp, 0, "ssh guest exp");
	check_int(load_priv_calls, 1, "ssh guest loads priv");
	check_int(load_priv_uid, 0, "ssh guest priv uid");
	check_int(db_open_calls, 1, "ssh guest opens db");
	check_int(leafok_ssh_db == &fake_mysql.db ? 1 : 0, 1, "ssh guest keeps db");
	check_int(fake_mysql.close_count, 0, "ssh guest db open");

	push_ok_n(3);
	check_int(backend_leafok_ssh_auth("guest", ""), 0, "second ssh guest succeeds");
	check_int(db_open_calls, 1, "second ssh guest reuses db");
	check_int(fake_mysql.close_count, 0, "second ssh guest keeps db");

	backend_leafok_ssh_cleanup();
	check_int(fake_mysql.close_count, 1, "ssh cleanup closes db");
	check_int(leafok_ssh_db == NULL ? 1 : 0, 1, "ssh cleanup clears db");
	backend_leafok_ssh_cleanup();
	check_int(fake_mysql.close_count, 1, "second ssh cleanup is no-op");

	reset_state();
	load_priv_rc = -1;
	check_int(backend_leafok_ssh_auth("guest", ""), -1, "ssh guest priv failure returns -1");
	check_int(fake_mysql.close_count, 1, "ssh guest priv failure closes db");
	check_int(leafok_ssh_db == NULL ? 1 : 0, 1, "ssh guest priv failure clears db");

	reset_state();
	fake_mysql_push_fail();
	check_int(backend_leafok_ssh_auth("alice", "Pass123"), -1, "ssh auth query failure returns -1");
	check_int(fake_mysql.close_count, 1, "ssh auth failure closes db");
	check_int(leafok_ssh_db == NULL ? 1 : 0, 1, "ssh auth failure clears db");
	check_any_query_has("SET autocommit=0", "ssh auth started transaction");

	reset_state();
	SSH_v2 = 1;
	push_auth_prefix();
	push_login_row("42", "alice", "1", "0", "1");
	fake_mysql_push_ok(0);
	check_int(backend_leafok_ssh_auth("alice", "Pass123"), 0, "ssh temp password returns 0");
	check_int(user_password_change_required(), 1, "ssh temp password marks pending");
	check_int(leafok_ssh_db == &fake_mysql.db ? 1 : 0, 1, "ssh temp password keeps db");
	check_int(fake_mysql.close_count, 0, "ssh temp password does not close db");
	check_query_has(5, "COMMIT", "ssh temp password commits");
	SYS_server_exit = 1;
	check_int(user_change_temp_password(), -1, "clear pending temp password");
	SYS_server_exit = 0;
	backend_leafok_ssh_cleanup();
	check_int(fake_mysql.close_count, 1, "ssh cleanup after temp path");

	reset_state();
	SSH_v2 = 1;
	BBS_eula_tm = 1000;
	push_auth_prefix();
	push_login_row("42", "alice", "1", "1", "0");
	fake_mysql_push_empty();
	push_ok_n(3);
	push_user_info_row("999", "100", "UTC", "50", "Alice", "0");
	check_int(backend_leafok_ssh_auth("alice", "Pass123"), 0, "ssh agreement required returns 0");
	check_int(BBS_update_eula, 1, "ssh agreement sets update flag");
	check_int(load_priv_calls, 1, "ssh agreement loads priv");
	check_int(load_priv_uid, 42, "ssh agreement priv uid");
	check_str(BBS_username, "alice", "ssh agreement username");
	check_str(BBS_nickname, "Alice", "ssh agreement nickname");
	check_str(BBS_user_tz, "UTC", "ssh agreement timezone");
	check_int(BBS_user_exp, 50, "ssh agreement exp");
	check_int(leafok_ssh_db == &fake_mysql.db ? 1 : 0, 1, "ssh agreement keeps db");
	check_int(fake_mysql.close_count, 0, "ssh agreement does not close db");
	check_query_has(9, "FROM user_pubinfo WHERE UID = 42", "ssh agreement user info query");

	reset_state();
	push_auth_prefix();
	fake_mysql_push_empty();
	fake_mysql_push_ok(0);
	fake_mysql_push_ok(0);
	check_int(backend_leafok_ssh_auth("alice", "Pass123"), 1, "ssh bad password returns 1");
	check_int(leafok_ssh_db == &fake_mysql.db ? 1 : 0, 1, "ssh bad password keeps db");
	check_int(fake_mysql.close_count, 0, "ssh bad password does not close db");
	check_query_has(5, "INSERT INTO user_err_login_log", "ssh bad password err log query");
	backend_leafok_ssh_cleanup();
	check_int(fake_mysql.close_count, 1, "ssh cleanup after bad password");
}

static void test_online_helpers(void)
{
	printf("Testing #10: online helpers ...\n");
	reset_state();
	BBS_priv.uid = 42;
	push_ok_n(3);
	check_int(user_online_add(&fake_mysql.db), 0, "online add succeeds");
	check_query_has(0, "INSERT INTO visit_log(dt, IP) VALUES(NOW(), '10.1.2.3')", "visit log query");
	check_query_has(1, "DELETE FROM user_online WHERE SID = 'Telnet_Process_", "online add deletes old row");
	check_query_has(2, "INSERT INTO user_online(SID, UID, ip, current_action, login_tm, last_tm)", "online insert query");
	check_query_has(2, "42, '10.1.2.3', 'LOGIN', NOW(), NOW()", "online insert values");

	reset_state();
	fake_mysql_push_fail();
	check_int(user_online_add(&fake_mysql.db), -1, "visit log failure returns -1");
	check_int(fake_mysql.query_count, 1, "visit log failure stops queries");

	reset_state();
	fake_mysql_push_ok(0);
	fake_mysql_push_fail();
	check_int(user_online_add(&fake_mysql.db), -2, "online delete failure returns -2");
	check_int(fake_mysql.query_count, 2, "online delete failure stops queries");

	reset_state();
	push_ok_n(2);
	fake_mysql_push_fail();
	check_int(user_online_add(&fake_mysql.db), -3, "online insert failure returns -3");
	check_int(fake_mysql.query_count, 3, "online insert failure queries");

	reset_state();
	fake_mysql_push_ok(0);
	check_int(user_online_del(&fake_mysql.db), 0, "online del succeeds");
	check_query_has(0, "DELETE FROM user_online WHERE SID = 'Telnet_Process_", "online del query");
	reset_state();
	fake_mysql_push_fail();
	check_int(user_online_del(&fake_mysql.db), -1, "online del failure returns -1");

	reset_state();
	BBS_priv.uid = 42;
	fake_mysql_push_ok(0);
	check_int(user_online_exp(&fake_mysql.db), 0, "online exp succeeds");
	check_query_has(0, "UPDATE user_pubinfo SET exp = exp + FLOOR", "online exp query");
	check_query_has(0, "WHERE UID = 42", "online exp uses uid");
	reset_state();
	fake_mysql_push_fail();
	check_int(user_online_exp(&fake_mysql.db), -1, "online exp failure returns -1");

	reset_state();
	strncpy(BBS_current_action, "MENU", sizeof(BBS_current_action) - 1);
	BBS_current_action_tm = time(NULL);
	BBS_mail_check_tm = time(NULL);
	check_int(user_online_update_db(NULL, "MENU"), 0, "online update no change returns 0");
	check_int(fake_mysql.query_count, 0, "online update no change performs no query");

	reset_state();
	BBS_current_action[0] = '\0';
	BBS_current_action_tm = 0;
	BBS_mail_check_tm = time(NULL);
	fake_mysql_push_ok(0);
	check_int(user_online_update_db(&fake_mysql.db, "MENU"), 1, "online update action succeeds");
	check_str(BBS_current_action, "MENU", "online update stores action");
	check_int(BBS_current_action_tm > 0, 1, "online update stores action time");
	check_query_has(0, "UPDATE user_online SET current_action = 'MENU', last_tm = NOW()", "online update query");
	check_int(mail_notify_calls, 0, "action-only update skips mail notify");

	reset_state();
	BBS_current_action[0] = '\0';
	BBS_current_action_tm = 0;
	BBS_mail_check_tm = 0;
	mail_notify_rc = 0;
	fake_mysql_push_ok(0);
	check_int(user_online_update_db(&fake_mysql.db, "MENU"), 1, "online update action and mail succeeds");
	check_int(mail_notify_calls, 1, "mail notify called");
	check_int(mail_notify_ack_mail, 0, "mail notify ack_mail");
	check_int(mail_notify_ack_reply, 0, "mail notify ack_reply");
	check_int(BBS_mail_check_tm > 0, 1, "mail check time updated");
	check_int(BBS_current_action_tm > 0, 1, "action time updated");

	reset_state();
	BBS_current_action[0] = '\0';
	BBS_current_action_tm = 0;
	BBS_mail_check_tm = 0;
	mail_notify_rc = -1;
	check_int(user_online_update_db(&fake_mysql.db, "MENU"), -3, "mail notify failure returns -3");
	check_int(mail_notify_calls, 1, "mail notify attempted");
	check_int(fake_mysql.query_count, 0, "mail notify failure skips action query");
	check_int(BBS_current_action_tm > 0, 1, "action time updated before mail failure");

	reset_state();
	BBS_current_action[0] = '\0';
	BBS_current_action_tm = 0;
	BBS_mail_check_tm = time(NULL);
	check_int(user_online_update_db(NULL, "MENU"), -1, "action due with NULL db returns -1");
	check_str(BBS_current_action, "MENU", "NULL db still updates action");
	check_int(fake_mysql.query_count, 0, "NULL db performs no query");

	reset_state();
	BBS_current_action[0] = '\0';
	BBS_current_action_tm = 0;
	BBS_mail_check_tm = time(NULL);
	fake_mysql_push_fail();
	check_int(user_online_update_db(&fake_mysql.db, "MENU'x"), -2, "online update SQL failure returns -2");
	check_str(BBS_current_action, "MENU'x", "failed update still stores action");
	check_query_has(0, "current_action = 'MENU\\'x'", "online update escapes action");

	reset_state();
	BBS_current_action[0] = '\0';
	BBS_current_action_tm = 0;
	BBS_mail_check_tm = time(NULL);
	fake_mysql_push_ok(0);
	check_int(user_online_update_db(&fake_mysql.db, NULL), 1, "NULL action due succeeds");
	check_str(BBS_current_action, "", "NULL action keeps previous action");
	check_int(BBS_current_action_tm > 0, 1, "NULL action updates action time");

	reset_state();
	BBS_current_action[0] = '\0';
	BBS_current_action_tm = 0;
	BBS_mail_check_tm = time(NULL);
	BBS_priv.uid = 42;
	fake_mysql_push_ok(0);
	check_int(backend_leafok_user_online_update("MENU"), 1, "online wrapper action succeeds");
	check_int(db_open_calls, 1, "online wrapper opens db for action");
	check_int(fake_mysql.close_count, 1, "online wrapper closes db");
	check_str(BBS_current_action, "MENU", "online wrapper updates action");
	check_query_has(0, "current_action = 'MENU'", "online wrapper action query");

	reset_state();
	BBS_current_action[0] = '\0';
	BBS_current_action_tm = 0;
	BBS_mail_check_tm = time(NULL);
	db_open_null = 1;
	check_int(backend_leafok_user_online_update("MENU"), -1, "online wrapper db_open failure returns -1");
	check_int(db_open_calls, 1, "online wrapper db_open attempted");
	check_int(fake_mysql.query_count, 0, "online wrapper db_open failure no query");

	reset_state();
	BBS_current_action[0] = '\0';
	BBS_current_action_tm = 0;
	BBS_mail_check_tm = time(NULL);
	fake_mysql_push_fail();
	check_int(backend_leafok_user_online_update("MENU"), -2, "online wrapper SQL failure returns -2");
	check_int(fake_mysql.close_count, 1, "online wrapper SQL failure closes db");

	reset_state();
	strncpy(BBS_current_action, "MENU", sizeof(BBS_current_action) - 1);
	BBS_current_action_tm = time(NULL);
	BBS_mail_check_tm = time(NULL);
	check_int(backend_leafok_user_online_update("MENU"), 0, "online wrapper no change returns 0");
	check_int(db_open_calls, 0, "online wrapper no change skips db");

	reset_state();
	strncpy(BBS_current_action, "MENU", sizeof(BBS_current_action) - 1);
	BBS_current_action_tm = time(NULL);
	BBS_mail_check_tm = 0;
	mail_notify_rc = 0;
	check_int(backend_leafok_user_online_update("MENU"), 1, "online wrapper mail-only returns 1");
	check_int(db_open_calls, 0, "online wrapper mail-only skips db");
	check_int(mail_notify_calls, 1, "online wrapper mail-only notifies");
}

static void test_update_agreement(void)
{
	int keys[2];

	printf("Testing #11: update agreement ...\n");
	reset_state();
	keys[0] = 'D';
	set_keys_ex(keys, 1);
	check_int(backend_leafok_update_agreement(), 0, "agreement rejection returns 0");
	check_int(display_file_count, 1, "agreement rejection displays eula");
	check_str(display_file_name, DATA_EULA, "agreement file name");
	check_int(press_count, 2, "agreement rejection waits twice");
	check_int(key_ex_calls, 1, "agreement rejection asks once");
	check_int(strstr(key_ex_msg, "(A)接受") != NULL ? 1 : 0, 1, "agreement prompt text");
	check_int(db_open_calls, 0, "agreement rejection skips db");

	reset_state();
	keys[0] = 'A';
	set_keys_ex(keys, 1);
	BBS_priv.uid = 42;
	fake_mysql_push_ok(0);
	check_int(backend_leafok_update_agreement(), 1, "agreement acceptance returns 1");
	check_int(display_file_count, 1, "agreement acceptance displays eula");
	check_int(press_count, 2, "agreement acceptance waits twice");
	check_int(fake_mysql.close_count, 1, "agreement acceptance closes db");
	check_query_has(0, "UPDATE user_pubinfo SET visit_count = visit_count + 1, last_login_dt = NOW() WHERE UID = 42", "agreement update query");
	check_print_has("您已接受《用户许可协议》", "agreement acceptance message");

	reset_state();
	keys[0] = 'R';
	keys[1] = 'A';
	set_keys_ex(keys, 2);
	fake_mysql_push_ok(0);
	check_int(backend_leafok_update_agreement(), 1, "agreement reread then accept returns 1");
	check_int(display_file_count, 2, "agreement reread displays eula again");
	check_int(key_ex_calls, 2, "agreement reread asks twice");
	check_int(fake_mysql.close_count, 1, "agreement reread closes db");

	reset_state();
	keys[0] = KEY_TIMEOUT;
	set_keys_ex(keys, 1);
	check_int(backend_leafok_update_agreement(), 0, "agreement timeout rejects");
	check_int(display_file_count, 1, "agreement timeout displays eula");

	reset_state();
	keys[0] = KEY_NULL;
	set_keys_ex(keys, 1);
	check_int(backend_leafok_update_agreement(), -1, "agreement closed input returns -1");

	reset_state();
	keys[0] = 'A';
	set_keys_ex(keys, 1);
	db_open_null = 1;
	check_int(backend_leafok_update_agreement(), -1, "agreement db_open failure returns -1");
	check_int(fake_mysql.close_count, 0, "agreement db_open failure closes nothing");

	reset_state();
	keys[0] = 'A';
	set_keys_ex(keys, 1);
	fake_mysql_push_fail();
	check_int(backend_leafok_update_agreement(), -1, "agreement query failure returns -1");
	check_int(fake_mysql.close_count, 1, "agreement query failure closes db");

	reset_state();
	SYS_server_exit = 1;
	check_int(backend_leafok_update_agreement(), 0, "agreement server exit returns 0");
	check_int(display_file_count, 1, "agreement server exit still shows eula");
	check_int(key_ex_calls, 0, "agreement server exit skips prompt");
	check_int(db_open_calls, 0, "agreement server exit skips db");
}

int main(void)
{
	test_password_helpers();
	test_mail_watermark();
	test_check_user_db();
	test_change_temp_password();
	test_bbs_login_db();
	test_login_wrapper();
	test_session_load();
	test_session_save_cleanup();
	test_ssh_auth();
	test_online_helpers();
	test_update_agreement();

	printf("backend_leafok_login: %d of %d checks passed\n", check_count - failed_count, check_count);
	return failed_count == 0 ? 0 : 1;
}
