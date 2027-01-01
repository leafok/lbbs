/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * test_backend_phpbb_login
 *   - tester for phpBB login, session and online-status backend wrappers
 *
 * Copyright (C) 2004-2005, 2025-2027  Ling YE <leaflet@leafok.com>
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "backend_phpbb_client.h"
#include "backend_phpbb_login.h"
#include "bbs.h"
#include "common.h"
#include "io.h"
#include "log.h"
#include "login.h"
#include "screen.h"
#include "user_priv.h"
#include "user_register.h"
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include <backend_phpbb_login.c>

struct bbs_backend_phpbb
{
	int dummy;
};

static struct bbs_backend_phpbb fake_backend;

BBS_user_priv BBS_priv;
ARTICLE_VIEW_LOG BBS_article_view_log;
ARTICLE_FAVOR BBS_article_favor;
USER_FRIEND BBS_user_friend;
char BBS_username[BBS_username_max_len + 1];
char BBS_nickname[BBS_nickname_max_len + 1];
char BBS_user_tz[BBS_user_tz_max_len + 1];
int BBS_user_exp;
time_t BBS_login_tm;
int BBS_visit_count = 0;
time_t BBS_prev_login_tm = 0;
char BBS_prev_login_ip[BBS_login_ip_max_len + 1];
time_t BBS_last_access_tm;
char BBS_current_action[BBS_current_action_max_len + 1];
time_t BBS_current_action_tm;
const int BBS_current_action_refresh_interval = 60;
const int BBS_login_retry_times = 3;
char hostaddr_client[IP_ADDR_LEN];
int port_client;
int SSH_v2;
volatile int SYS_server_exit;
int BBS_register_pending;
static BBS_BACKEND_USER test_user;

static int check_count = 0;
static int failed_count = 0;

static int shared_null = 0;
static int shared_calls = 0;
static int cleanup_shared_calls = 0;
static int auth_calls = 0;
static int auth_fail_remaining = 0;
static int auth_always_fail = 0;
static int boards_rc = 0;
static int boards_calls = 0;
static int32_t boards_last_uid = -1;
static char boards_last_ip[IP_ADDR_LEN];
static int view_load_calls = 0;
static int view_load_rc = 0;
static int32_t view_load_uid = -1;
static int view_save_calls = 0;
static int view_save_rc = 0;
static int32_t view_save_uid = -1;
static int view_save_count = 0;
static int32_t view_save_aids[16];
static const int32_t view_load_script[] = {10, 20, 30};
static int favor_load_calls = 0;
static int favor_load_rc = 0;
static int32_t favor_load_uid = -1;
static int favor_save_calls = 0;
static int favor_save_rc = 0;
static int32_t favor_save_uid = -1;
static int favor_save_add_count = -1;
static int favor_save_remove_count = -1;
static int32_t favor_save_adds[16];
static int32_t favor_save_removes[16];
static const int32_t favor_load_script[] = {100, 200, 300};
static int friend_load_calls = 0;
static int friend_load_rc = 0;
static int32_t friend_load_uid = -1;
static int friend_save_calls = 0;
static int friend_save_rc = 0;
static int32_t friend_save_uid = -1;
static int friend_save_add_count = -1;
static int friend_save_remove_count = -1;
static int32_t friend_save_adds[16];
static int32_t friend_save_removes[16];
static const int32_t friend_load_script[] = {50, 100, 150};
static int online_calls = 0;
static int online_rc = 0;
static int online_delete_calls = 0;
static int32_t online_last_uid = -1;
static char online_last_session[64];
static char online_last_action[64];
static int32_t online_last_forum_id = -1;
static int64_t online_last_start_time = 0;
static char online_last_ip[IP_ADDR_LEN];
static char online_out_session[64] = "sess123";
static char online_delete_last_session[64];
static char online_delete_last_ip[IP_ADDR_LEN];
static char sample_auth_password[128];

static const BBS_BACKEND_BOARD *board_script = NULL;
static int board_script_count = 0;

static const char *input_script[16];
static int input_script_len = 0;
static int input_pos = 0;
static int input_fail_at = -1;
static int input_echo_log[16];
static int input_echo_count = 0;
static char printed_buf[4096];
static int clearscr_calls = 0;
static int clrtoeol_calls = 0;
static int iflush_calls = 0;
static int press_any_calls = 0;
static int press_ex_calls = 0;
static int press_ex_sec = -1;
static char press_ex_msg[256];

int article_view_log_unload(ARTICLE_VIEW_LOG *p_view_log)
{
	if (p_view_log == NULL)
	{
		return -1;
	}
	if (p_view_log->aid_base != NULL)
	{
		free(p_view_log->aid_base);
		p_view_log->aid_base = NULL;
	}
	p_view_log->aid_base_cnt = 0;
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

static void reset_state(void)
{
	article_view_log_unload(&BBS_article_view_log);
	memset(&BBS_article_view_log, 0, sizeof(BBS_article_view_log));
	article_favor_unload(&BBS_article_favor);
	memset(&BBS_article_favor, 0, sizeof(BBS_article_favor));
	user_friend_unload(&BBS_user_friend);
	memset(&BBS_user_friend, 0, sizeof(BBS_user_friend));
	view_load_calls = 0;
	view_load_rc = 0;
	view_load_uid = -1;
	view_save_calls = 0;
	view_save_rc = 0;
	view_save_uid = -1;
	view_save_count = 0;
	memset(view_save_aids, 0, sizeof(view_save_aids));
	favor_load_calls = 0;
	favor_load_rc = 0;
	favor_load_uid = -1;
	favor_save_calls = 0;
	favor_save_rc = 0;
	favor_save_uid = -1;
	favor_save_add_count = -1;
	favor_save_remove_count = -1;
	memset(favor_save_adds, 0, sizeof(favor_save_adds));
	memset(favor_save_removes, 0, sizeof(favor_save_removes));
	friend_load_calls = 0;
	friend_load_rc = 0;
	friend_load_uid = -1;
	friend_save_calls = 0;
	friend_save_rc = 0;
	friend_save_uid = -1;
	friend_save_add_count = -1;
	friend_save_remove_count = -1;
	memset(friend_save_adds, 0, sizeof(friend_save_adds));
	memset(friend_save_removes, 0, sizeof(friend_save_removes));
	shared_null = 0;
	shared_calls = 0;
	cleanup_shared_calls = 0;
	auth_calls = 0;
	auth_fail_remaining = 0;
	auth_always_fail = 0;
	boards_rc = 0;
	boards_calls = 0;
	boards_last_uid = -1;
	boards_last_ip[0] = '\0';
	online_calls = 0;
	online_rc = 0;
	online_delete_calls = 0;
	online_last_uid = -1;
	online_last_session[0] = '\0';
	online_last_action[0] = '\0';
	online_last_forum_id = -1;
	online_last_start_time = 0;
	online_last_ip[0] = '\0';
	strncpy(online_out_session, "sess123", sizeof(online_out_session) - 1);
	online_delete_last_session[0] = '\0';
	online_delete_last_ip[0] = '\0';
	sample_auth_password[0] = '\0';
	input_script_len = 0;
	input_pos = 0;
	input_fail_at = -1;
	input_echo_count = 0;
	printed_buf[0] = '\0';
	clearscr_calls = 0;
	clrtoeol_calls = 0;
	iflush_calls = 0;
	press_any_calls = 0;
	press_ex_calls = 0;
	press_ex_sec = -1;
	press_ex_msg[0] = '\0';
	SSH_v2 = 0;
	SYS_server_exit = 0;
	BBS_register_pending = 0;
	memset(&BBS_priv, 0, sizeof(BBS_priv));
	BBS_username[0] = '\0';
	BBS_nickname[0] = '\0';
	BBS_user_tz[0] = '\0';
	BBS_user_exp = 99;
	BBS_login_tm = 0;
	BBS_last_access_tm = 0;
	BBS_current_action[0] = '\0';
	BBS_current_action_tm = 0;
	memset(&test_user, 0, sizeof(test_user));
	test_user.uid = 42;
	strncpy(test_user.username, "alice", sizeof(test_user.username) - 1);
	strncpy(test_user.email, "alice@example.com", sizeof(test_user.email) - 1);
	strncpy(test_user.timezone, "Asia/Shanghai", sizeof(test_user.timezone) - 1);
	test_user.user_type = 0;
	test_user.group_id = 2;
	test_user.user_posts = 7;
	strncpy(hostaddr_client, "10.1.2.3", sizeof(hostaddr_client) - 1);
	port_client = 4242;
	phpbb_ssh_authenticated = 0;
	phpbb_online_session_id[0] = '\0';
	phpbb_online_forum_id = 0;
	phpbb_online_start_tm = 0;
	board_script = NULL;
	board_script_count = 0;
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

static void check_true(int ok, const char *what)
{
	check_count++;
	if (!ok)
	{
		failed_count++;
		printf("FAILED: %s\n", what);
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

static void set_inputs(int count, ...)
{
	va_list ap;
	int i;

	input_script_len = count;
	input_pos = 0;
	input_fail_at = -1;
	va_start(ap, count);
	for (i = 0; i < count && i < 16; i++)
	{
		input_script[i] = va_arg(ap, const char *);
	}
	va_end(ap);
	if (count > 16)
	{
		input_script_len = 16;
	}
}

static void reset_printed_only(void)
{
	printed_buf[0] = '\0';
}

static int find_board_priv(int sid)
{
	int i;

	for (i = 0; i < BBS_priv.s_count; i++)
	{
		if (BBS_priv.s_priv_list[i].sid == sid)
		{
			return BBS_priv.s_priv_list[i].s_priv;
		}
	}
	return -1;
}

int log_printf(enum log_level_t log_level, const char *app_file, int app_line, const char *format, ...)
{
	(void)log_level;
	(void)app_file;
	(void)app_line;
	(void)format;
	return 0;
}

BBS_BACKEND_PHPBB *bbs_backend_phpbb_get_shared(void)
{
	shared_calls++;
	return shared_null ? NULL : &fake_backend;
}

void bbs_backend_phpbb_cleanup_shared(void)
{
	cleanup_shared_calls++;
}

int bbs_backend_phpbb_auth(BBS_BACKEND_PHPBB *backend, const char *username, const char *password,
						   const char *client_ip, BBS_BACKEND_USER *out_user,
						   char *err, size_t err_len)
{
	char saved[128];

	(void)backend;
	auth_calls++;
	snprintf(sample_auth_password, sizeof(sample_auth_password), "%s", password != NULL ? password : "");
	strncpy(saved, sample_auth_password, sizeof(saved) - 1);
	saved[sizeof(saved) - 1] = '\0';
	(void)saved;
	if (auth_always_fail || auth_fail_remaining > 0)
	{
		if (auth_fail_remaining > 0)
		{
			auth_fail_remaining--;
		}
		snprintf(err, err_len, "auth_failed: invalid password");
		return -1;
	}
	*out_user = test_user;
	(void)username;
	(void)client_ip;
	return 0;
}

int bbs_backend_phpbb_boards(BBS_BACKEND_PHPBB *backend, int32_t uid, const char *client_ip,
							 bbs_backend_board_cb cb, void *ctx, int *count,
							 char *err, size_t err_len)
{
	int i;

	(void)backend;
	boards_calls++;
	boards_last_uid = uid;
	snprintf(boards_last_ip, sizeof(boards_last_ip), "%s", client_ip != NULL ? client_ip : "");
	if (count != NULL)
	{
		*count = 0;
	}
	if (boards_rc != 0)
	{
		snprintf(err, err_len, "boards_failed: db error");
		return boards_rc;
	}
	for (i = 0; i < board_script_count; i++)
	{
		if (cb != NULL && cb(ctx, &board_script[i]) != 0)
		{
			snprintf(err, err_len, "callback_aborted");
			return -1;
		}
	}
	if (count != NULL)
	{
		*count = board_script_count;
	}
	return 0;
}

int bbs_backend_phpbb_online_update(BBS_BACKEND_PHPBB *backend, int32_t uid,
									const char *session_id, const char *current_action,
									int32_t forum_id, int64_t start_time, const char *client_ip,
									char *out_session_id, size_t out_session_id_len,
									char *err, size_t err_len)
{
	(void)backend;
	online_calls++;
	online_last_uid = uid;
	snprintf(online_last_session, sizeof(online_last_session), "%s", session_id != NULL ? session_id : "");
	snprintf(online_last_action, sizeof(online_last_action), "%s", current_action != NULL ? current_action : "");
	online_last_forum_id = forum_id;
	online_last_start_time = start_time;
	snprintf(online_last_ip, sizeof(online_last_ip), "%s", client_ip != NULL ? client_ip : "");
	if (online_rc != 0)
	{
		snprintf(err, err_len, "online_failed: db error");
		return online_rc;
	}
	if (out_session_id != NULL && out_session_id_len > 0)
	{
		snprintf(out_session_id, out_session_id_len, "%s", online_out_session);
	}
	return 0;
}

int bbs_backend_phpbb_view_log_load(BBS_BACKEND_PHPBB *backend, int32_t uid,
									int32_t **aids, int *count,
									char *err, size_t err_len)
{
	int i;
	int n = (int)(sizeof(view_load_script) / sizeof(view_load_script[0]));

	(void)backend;
	view_load_calls++;
	view_load_uid = uid;
	*aids = NULL;
	*count = 0;
	if (view_load_rc != 0)
	{
		snprintf(err, err_len, "view_log_failed: load error");
		return view_load_rc;
	}
	*aids = malloc(sizeof(int32_t) * (size_t)n);
	if (*aids == NULL)
	{
		snprintf(err, err_len, "oom: out of memory");
		return -1;
	}
	for (i = 0; i < n; i++)
	{
		(*aids)[i] = view_load_script[i];
	}
	*count = n;
	return 0;
}

int bbs_backend_phpbb_view_log_save(BBS_BACKEND_PHPBB *backend, int32_t uid,
									const int32_t *aids, int count,
									char *err, size_t err_len)
{
	int i;

	(void)backend;
	view_save_calls++;
	view_save_uid = uid;
	view_save_count = count;
	for (i = 0; i < count && i < (int)(sizeof(view_save_aids) / sizeof(view_save_aids[0])); i++)
	{
		view_save_aids[i] = aids[i];
	}
	if (view_save_rc != 0)
	{
		snprintf(err, err_len, "view_log_save_failed: db error");
		return view_save_rc;
	}
	return 0;
}

int bbs_backend_phpbb_favorite_load(BBS_BACKEND_PHPBB *backend, int32_t uid,
									int32_t **aids, int *count,
									char *err, size_t err_len)
{
	int i;
	int n = (int)(sizeof(favor_load_script) / sizeof(favor_load_script[0]));

	(void)backend;
	favor_load_calls++;
	favor_load_uid = uid;
	*aids = NULL;
	*count = 0;
	if (favor_load_rc != 0)
	{
		snprintf(err, err_len, "favorite_load_failed: load error");
		return favor_load_rc;
	}
	*aids = malloc(sizeof(int32_t) * (size_t)n);
	if (*aids == NULL)
	{
		snprintf(err, err_len, "oom: out of memory");
		return -1;
	}
	for (i = 0; i < n; i++)
	{
		(*aids)[i] = favor_load_script[i];
	}
	*count = n;
	return 0;
}

int bbs_backend_phpbb_favorite_save(BBS_BACKEND_PHPBB *backend, int32_t uid,
									const int32_t *adds, int add_count,
									const int32_t *removes, int remove_count,
									char *err, size_t err_len)
{
	int i;

	(void)backend;
	favor_save_calls++;
	favor_save_uid = uid;
	favor_save_add_count = add_count;
	favor_save_remove_count = remove_count;
	for (i = 0; i < add_count && i < (int)(sizeof(favor_save_adds) / sizeof(favor_save_adds[0])); i++)
	{
		favor_save_adds[i] = adds[i];
	}
	for (i = 0; i < remove_count && i < (int)(sizeof(favor_save_removes) / sizeof(favor_save_removes[0])); i++)
	{
		favor_save_removes[i] = removes[i];
	}
	if (favor_save_rc != 0)
	{
		snprintf(err, err_len, "favorite_save_failed: db error");
		return favor_save_rc;
	}
	return 0;
}

int bbs_backend_phpbb_friend_load(BBS_BACKEND_PHPBB *backend, int32_t uid,
								  int32_t **uids, int *count,
								  char *err, size_t err_len)
{
	int i;
	int n = (int)(sizeof(friend_load_script) / sizeof(friend_load_script[0]));

	(void)backend;
	friend_load_calls++;
	friend_load_uid = uid;
	*uids = NULL;
	*count = 0;
	if (friend_load_rc != 0)
	{
		snprintf(err, err_len, "friend_load_failed: load error");
		return friend_load_rc;
	}
	*uids = malloc(sizeof(int32_t) * (size_t)n);
	if (*uids == NULL)
	{
		snprintf(err, err_len, "oom: out of memory");
		return -1;
	}
	for (i = 0; i < n; i++)
	{
		(*uids)[i] = friend_load_script[i];
	}
	*count = n;
	return 0;
}

int bbs_backend_phpbb_friend_save(BBS_BACKEND_PHPBB *backend, int32_t uid,
								  const int32_t *adds, int add_count,
								  const int32_t *removes, int remove_count,
								  char *err, size_t err_len)
{
	int i;

	(void)backend;
	friend_save_calls++;
	friend_save_uid = uid;
	friend_save_add_count = add_count;
	friend_save_remove_count = remove_count;
	for (i = 0; i < add_count && i < (int)(sizeof(friend_save_adds) / sizeof(friend_save_adds[0])); i++)
	{
		friend_save_adds[i] = adds[i];
	}
	for (i = 0; i < remove_count && i < (int)(sizeof(friend_save_removes) / sizeof(friend_save_removes[0])); i++)
	{
		friend_save_removes[i] = removes[i];
	}
	if (friend_save_rc != 0)
	{
		snprintf(err, err_len, "friend_save_failed: db error");
		return friend_save_rc;
	}
	return 0;
}

int bbs_backend_phpbb_online_delete(BBS_BACKEND_PHPBB *backend, int32_t uid,
									const char *session_id, const char *client_ip,
									char *err, size_t err_len)
{
	(void)backend;
	(void)err;
	(void)err_len;
	online_delete_calls++;
	online_last_uid = uid;
	snprintf(online_delete_last_session, sizeof(online_delete_last_session), "%s", session_id != NULL ? session_id : "");
	snprintf(online_delete_last_ip, sizeof(online_delete_last_ip), "%s", client_ip != NULL ? client_ip : "");
	return 0;
}

int setpriv(BBS_user_priv *p_priv, int sid, int priv, int is_favor)
{
	int i;

	if (sid == 0)
	{
		p_priv->g_priv = priv;
		return 0;
	}
	for (i = 0; i < p_priv->s_count; i++)
	{
		if (p_priv->s_priv_list[i].sid == sid)
		{
			p_priv->s_priv_list[i].s_priv = priv;
			p_priv->s_priv_list[i].is_favor = is_favor;
			return 0;
		}
	}
	if (p_priv->s_count >= BBS_max_section)
	{
		return -1;
	}
	p_priv->s_priv_list[p_priv->s_count].sid = sid;
	p_priv->s_priv_list[p_priv->s_count].s_priv = priv;
	p_priv->s_priv_list[p_priv->s_count].is_favor = is_favor;
	p_priv->s_count++;
	return 0;
}

void clearscr(void)
{
	clearscr_calls++;
}

void clrtoeol(void)
{
	clrtoeol_calls++;
}

int prints(const char *format, ...)
{
	va_list ap;
	size_t used = strlen(printed_buf);
	int n;

	va_start(ap, format);
	n = vsnprintf(printed_buf + used, sizeof(printed_buf) - used, format, ap);
	va_end(ap);
	return n;
}

int iflush(void)
{
	iflush_calls++;
	return 0;
}

int press_any_key(void)
{
	press_any_calls++;
	return 0;
}

int press_any_key_ex(const char *msg, int sec)
{
	const char *src = msg != NULL ? msg : "";
	size_t n = strlen(src);

	press_ex_calls++;
	press_ex_sec = sec;
	if (n >= sizeof(press_ex_msg))
	{
		n = sizeof(press_ex_msg) - 1;
	}
	memcpy(press_ex_msg, src, n);
	press_ex_msg[n] = '\0';
	return 0;
}

int str_input(char *buffer, int buffer_length, enum io_echo_t echo_mode)
{
	int idx = input_pos++;

	if (input_echo_count < 16)
	{
		input_echo_log[input_echo_count++] = (int)echo_mode;
	}
	if (idx == input_fail_at)
	{
		return -1;
	}
	if (idx >= input_script_len || buffer == NULL || buffer_length <= 0)
	{
		return -1;
	}
	snprintf(buffer, (size_t)buffer_length, "%s", input_script[idx]);
	return 0;
}

static void set_guest_boards(void)
{
	static BBS_BACKEND_BOARD guest_boards[1];

	memset(guest_boards, 0, sizeof(guest_boards));
	guest_boards[0].board_id = 2;
	guest_boards[0].parent_id = 1;
	guest_boards[0].type = 1;
	guest_boards[0].can_read = 1;
	board_script = guest_boards;
	board_script_count = 1;
}

static void set_user_boards(void)
{
	static BBS_BACKEND_BOARD user_boards[2];

	memset(user_boards, 0, sizeof(user_boards));
	user_boards[0].board_id = 2;
	user_boards[0].parent_id = 1;
	user_boards[0].type = 1;
	user_boards[0].can_read = 1;
	user_boards[0].can_reply = 1;
	user_boards[1].board_id = 3;
	user_boards[1].parent_id = 1;
	user_boards[1].type = 1;
	user_boards[1].can_moderate = 1;
	board_script = user_boards;
	board_script_count = 2;
}

int main(void)
{
	time_t now;
	char small[6];

	printf("Testing #1: UTF-8 copy helper ...\n");
	reset_state();
	check_int(login_copy_utf8(small, 0, "abc"), -1, "zero destination rejected");
	check_int(login_copy_utf8(small, sizeof(small), NULL), 0, "NULL source treated as empty");
	check_str(small, "", "NULL source produces empty string");
	check_int(login_copy_utf8(small, sizeof(small), "abcde"), 0, "fits buffer");
	check_str(small, "abcde", "ASCII copied");
	check_int(login_copy_utf8(small, sizeof(small), "ab中"), 0, "UTF-8 boundary is respected");
	check_str(small, "ab中", "multi-byte character fits");
	check_int(login_copy_utf8(small, 5, "abcd中"), 0, "multi-byte character truncated whole");
	check_str(small, "abcd", "truncation does not split UTF-8 character");
	check_int(login_copy_utf8(small, sizeof(small), "a\xe4\xb8x"), 0, "invalid continuation copied byte-wise");
	check_str(small, "a\xe4\xb8x", "malformed UTF-8 is preserved");

	printf("Testing #2: register pending and 'new' ...\n");
	reset_state();
	SSH_v2 = 1;
	BBS_register_pending = 1;
	check_int(backend_phpbb_login(), -1, "pending registration is rejected");
	check_int(BBS_register_pending, 0, "pending flag cleared");
	check_int(clearscr_calls, 1, "screen cleared for registration message");
	check_int(press_any_calls, 1, "waits for key after registration message");
	check_int(shared_calls, 0, "no backend created for pending registration");
	check_true(strstr(printed_buf, "当前站点使用 phpBB 帐号") != NULL, "web registration message shown");

	reset_state();
	set_inputs(1, "new");
	check_int(backend_phpbb_login(), -1, "'new' login rejected");
	check_int(shared_calls, 1, "backend created before prompt");
	check_int(press_any_calls, 1, "waits for key after 'new' message");
	check_true(strstr(printed_buf, "当前站点使用 phpBB 帐号") != NULL, "web login message shown for new");

	reset_state();
	shared_null = 1;
	check_int(backend_phpbb_login(), -1, "missing shared backend fails login");
	check_int(shared_calls, 1, "shared backend requested");

	printf("Testing #3: guest login ...\n");
	reset_state();
	set_guest_boards();
	set_inputs(1, "guest");
	check_int(backend_phpbb_login(), 0, "guest login succeeds");
	check_str(BBS_username, "guest", "guest username set");
	check_str(BBS_nickname, "Guest", "guest nickname set");
	check_int(BBS_user_exp, 0, "guest exp is zero");
	check_str(BBS_user_tz, "", "guest timezone cleared");
	check_int(BBS_priv.uid, 0, "guest uid is zero");
	check_int(BBS_priv.level, P_GUEST, "guest level is P_GUEST");
	check_int(BBS_priv.g_priv, S_DEFAULT, "guest global priv is S_DEFAULT");
	check_int(BBS_priv.s_count, 1, "guest has one board privilege");
	check_int(find_board_priv(2), S_LIST | S_GETEXP, "guest can list board 2");
	check_int(boards_last_uid, 0, "boards loaded as guest uid");
	check_str(boards_last_ip, "10.1.2.3", "client ip passed to boards");
	check_true(BBS_login_tm > 0 && BBS_last_access_tm == BBS_login_tm, "guest login timestamps set");
	check_true(phpbb_online_start_tm > 0, "online start timestamp reset");
	check_true(input_echo_count >= 1 && input_echo_log[0] == DOECHO, "username input uses echo");

	printf("Testing #4: regular login flow ...\n");
	reset_state();
	set_user_boards();
	strncpy(test_user.username, "abcdefghijk中", sizeof(test_user.username) - 1);
	strncpy(test_user.timezone, "Zone/Long_Timezone", sizeof(test_user.timezone) - 1);
	set_inputs(2, "alice", "secret");
	check_int(backend_phpbb_login(), 0, "authenticated login succeeds");
	check_int(auth_calls, 1, "auth called once");
	check_str(sample_auth_password, "secret", "password passed to auth");
	check_str(BBS_username, "abcdefghijk", "username truncated on UTF-8 boundary");
	check_str(BBS_nickname, "abcdefghijk中", "nickname keeps UTF-8 character when buffer allows");
	check_str(BBS_user_tz, "Zone/Long_Timezone", "timezone copied");
	check_int(BBS_user_exp, 0, "user exp zeroed");
	check_int(BBS_priv.uid, 42, "uid loaded");
	check_int(BBS_priv.level, P_USER | P_MAN_S, "moderator board elevates level");
	check_int(BBS_priv.g_priv, S_DEFAULT, "user global priv is S_DEFAULT");
	check_int(BBS_priv.s_count, 2, "two board privileges loaded");
	check_int(find_board_priv(2), S_LIST | S_GETEXP | S_POST, "board 2 read/reply rights");
	check_int(find_board_priv(3), S_MAN_S | S_POST, "board 3 moderator rights");
	check_true(BBS_login_tm > 0 && BBS_last_access_tm == BBS_login_tm, "user login timestamps set");
	check_true(input_echo_count >= 2 && input_echo_log[0] == DOECHO && input_echo_log[1] == NOECHO,
			   "username echoed and password hidden");

	reset_state();
	set_user_boards();
	test_user.is_admin = 1;
	set_inputs(2, "alice", "secret");
	check_int(backend_phpbb_login(), 0, "admin login succeeds");
	check_int(BBS_priv.level, P_USER | P_MAN_S | P_ADMIN_M, "admin level granted");
	check_int(BBS_priv.g_priv, S_ALL, "admin global priv is S_ALL");
	check_int((BBS_priv.g_priv & S_ADMIN), S_ADMIN, "admin has S_ADMIN bits");
	check_true(checklevel2(&BBS_priv, P_ADMIN_M), "admin meets M_ADMIN level requirement");

	reset_state();
	set_user_boards();
	auth_always_fail = 1;
	set_inputs(6, "alice", "bad1", "alice", "bad2", "alice", "bad3");
	check_int(backend_phpbb_login(), -1, "all failed auth attempts end login");
	check_int(auth_calls, BBS_login_retry_times, "auth retried configured number of times");
	check_true(strstr(printed_buf, "错误的用户名或密码") != NULL, "auth failure message shown");

	reset_state();
	set_user_boards();
	auth_fail_remaining = 1;
	set_inputs(4, "alice", "bad", "alice", "secret");
	check_int(backend_phpbb_login(), 0, "login succeeds after an auth retry");
	check_int(auth_calls, 2, "two auth attempts made");

	reset_state();
	set_user_boards();
	set_inputs(3, "", "alice", "secret");
	check_int(backend_phpbb_login(), 0, "empty username retried then login succeeds");
	check_int(auth_calls, 1, "empty username skips auth");

	reset_state();
	set_user_boards();
	set_inputs(2, "alice", "secret");
	input_fail_at = 0;
	check_int(backend_phpbb_login(), -1, "input failure retries then exhausts login");
	check_int(auth_calls, 0, "failed input never calls auth");

	reset_state();
	set_user_boards();
	boards_rc = -1;
	set_inputs(6, "alice", "secret", "alice", "secret", "alice", "secret");
	check_int(backend_phpbb_login(), -1, "permission load failure prevents login");
	check_int(boards_calls, BBS_login_retry_times, "permission load retried with login");
	check_true(strstr(printed_buf, "读取权限失败") != NULL, "permission failure message shown");

	printf("Testing #5: SSH authentication and welcome ...\n");
	reset_state();
	set_user_boards();
	check_int(backend_phpbb_ssh_auth(NULL, "p"), 1, "NULL username rejected");
	check_int(backend_phpbb_ssh_auth("u", NULL), 1, "NULL password rejected");
	check_int(shared_calls, 0, "NULL arguments do not create backend");
	check_int(backend_phpbb_ssh_auth("alice", "secret"), 0, "SSH regular authentication succeeds");
	check_int(phpbb_ssh_authenticated, 1, "SSH authenticated flag set");
	check_str(BBS_username, "alice", "SSH auth loads username");
	check_int(BBS_priv.uid, 42, "SSH auth loads uid");
	check_int(BBS_priv.level, P_USER | P_MAN_S, "SSH auth loads board privileges");
	check_true(phpbb_online_start_tm > 0, "SSH auth resets online start");

	reset_state();
	set_user_boards();
	test_user.is_admin = 1;
	check_int(backend_phpbb_ssh_auth("admin", "secret"), 0, "SSH admin authentication succeeds");
	check_int(BBS_priv.level, P_USER | P_MAN_S | P_ADMIN_M, "SSH admin level granted");
	check_int(BBS_priv.g_priv, S_ALL, "SSH admin global priv is S_ALL");

	SSH_v2 = 1;
	reset_printed_only();
	check_int(backend_phpbb_login(), 0, "welcome flow after SSH auth succeeds");
	check_int(phpbb_ssh_authenticated, 0, "SSH authenticated flag consumed");
	check_int(press_ex_calls, 1, "welcome key prompt shown");
	check_int(press_ex_sec, 60, "welcome prompt timeout");
	check_true(strstr(press_ex_msg, "alice") != NULL, "welcome message includes username");
	check_int(shared_calls, 1, "welcome flow does not recreate backend");

	reset_state();
	set_guest_boards();
	check_int(backend_phpbb_ssh_auth("GUEST", ""), 0, "SSH guest authentication succeeds");
	check_int(phpbb_ssh_authenticated, 1, "SSH guest sets authenticated flag");
	check_str(BBS_username, "guest", "SSH guest username loaded");
	check_int(BBS_priv.uid, 0, "SSH guest uid is zero");

	reset_state();
	auth_always_fail = 1;
	check_int(backend_phpbb_ssh_auth("alice", "bad"), 1, "SSH auth failure returns 1");
	check_int(phpbb_ssh_authenticated, 0, "failed SSH auth leaves flag clear");

	reset_state();
	shared_null = 1;
	check_int(backend_phpbb_ssh_auth("alice", "secret"), -1, "SSH auth backend failure returns -1");
	check_int(backend_phpbb_ssh_auth("guest", ""), -1, "SSH guest backend failure returns -1");

	reset_state();
	set_guest_boards();
	boards_rc = -1;
	check_int(backend_phpbb_ssh_auth("guest", ""), -1, "SSH guest privilege failure returns -1");
	check_int(phpbb_ssh_authenticated, 0, "failed guest privileges leave flag clear");

	reset_state();
	set_user_boards();
	boards_rc = -1;
	check_int(backend_phpbb_ssh_auth("alice", "secret"), -1, "SSH user privilege failure returns -1");
	check_int(phpbb_ssh_authenticated, 0, "failed user privileges leave flag clear");

	printf("Testing #6: session view log hooks ...\n");
	reset_state();
	check_int(backend_phpbb_session_load(), 0, "guest session_load returns 0");
	check_int(view_load_calls, 0, "guest session_load does not call worker");
	check_int(view_load_uid, -1, "guest session_load leaves worker uid untouched");
	check_int(BBS_article_view_log.uid, 0, "guest view log uid is zero");
	check_int(BBS_article_view_log.aid_base_cnt, 0, "guest view log has empty base");
	check_true(BBS_article_view_log.save_inc != NULL, "session installs view log save hook");
	check_int(favor_load_calls, 0, "guest session_load does not call favorite worker");
	check_int(BBS_article_favor.uid, 0, "guest favorite uid is zero");
	check_int(BBS_article_favor.aid_base_cnt, 0, "guest favorite has empty base");
	check_true(BBS_article_favor.save_inc != NULL, "session installs favorite save hook");
	check_int(friend_load_calls, 0, "guest session_load does not call friend worker");
	check_int(BBS_user_friend.uid, 0, "guest friend uid is zero");
	check_int(BBS_user_friend.fuid_base_cnt, 0, "guest friend has empty base");
	check_int(backend_phpbb_session_save(), 0, "guest session_save returns 0");
	check_int(view_save_calls, 0, "guest session_save does not call worker");
	check_int(favor_save_calls, 0, "guest session_save does not call favorite worker");
	check_int(friend_save_calls, 0, "guest session_save does not call friend worker");
	check_int(backend_phpbb_update_agreement(), 0, "update_agreement returns 0");
	backend_phpbb_ssh_cleanup();

	reset_state();
	BBS_priv.uid = 42;
	check_int(backend_phpbb_session_load(), 0, "user session_load succeeds");
	check_int(view_load_calls, 1, "user session_load calls worker once");
	check_int(view_load_uid, 42, "user view log uid passed to worker");
	check_int(BBS_article_view_log.uid, 42, "user view log uid set");
	check_int(BBS_article_view_log.aid_base_cnt, 3, "user view log base count loaded");
	check_int(BBS_article_view_log.aid_base != NULL ? BBS_article_view_log.aid_base[0] : 0, 10,
			  "user view log first base aid");
	check_int(BBS_article_view_log.aid_base != NULL ? BBS_article_view_log.aid_base[2] : 0, 30,
			  "user view log last base aid");
	check_int(BBS_article_view_log.aid_inc_cnt, 0, "user view log starts with empty inc");
	check_true(BBS_article_view_log.save_inc != NULL, "user session installs save hook");
	check_int(favor_load_calls, 1, "user session_load calls favorite worker once");
	check_int(favor_load_uid, 42, "user favorite uid passed to worker");
	check_int(BBS_article_favor.uid, 42, "user favorite uid set");
	check_int(BBS_article_favor.aid_base_cnt, 3, "user favorite base count loaded");
	check_int(BBS_article_favor.aid_base[0], 100, "user favorite first base aid");
	check_int(BBS_article_favor.aid_base[2], 300, "user favorite last base aid");
	check_int(BBS_article_favor.aid_inc_cnt, 0, "user favorite starts with empty inc");
	check_true(BBS_article_favor.save_inc != NULL, "user session installs favorite save hook");
	check_int(friend_load_calls, 1, "user session_load calls friend worker once");
	check_int(friend_load_uid, 42, "user friend uid passed to worker");
	check_int(BBS_user_friend.uid, 42, "user friend uid set");
	check_int(BBS_user_friend.fuid_base_cnt, 3, "user friend base count loaded");
	check_int(BBS_user_friend.fuid_base[0], 50, "user friend first base uid");
	check_int(BBS_user_friend.fuid_base[2], 150, "user friend last base uid");
	check_int(BBS_user_friend.fuid_inc_cnt, 0, "user friend starts with empty inc");

	BBS_article_view_log.aid_inc[0] = 101;
	BBS_article_view_log.aid_inc[1] = 202;
	BBS_article_view_log.aid_inc[2] = 303;
	BBS_article_view_log.aid_inc_cnt = 3;
	check_int(backend_phpbb_session_save(), 0, "user session_save succeeds");
	check_int(view_save_calls, 1, "user session_save calls worker once");
	check_int(view_save_uid, 42, "user view log save uid passed");
	check_int(view_save_count, 3, "user view log save count passed");
	check_int(view_save_aids[0], 101, "user view log save first aid passed");
	check_int(view_save_aids[2], 303, "user view log save last aid passed");
	check_int(favor_save_calls, 0, "empty favorite inc skips favorite worker");

	check_int(BBS_article_view_log.save_inc(&BBS_article_view_log), 0, "save hook calls worker");
	check_int(view_save_calls, 2, "save hook increments worker call count");

	view_save_calls = 0;
	view_save_count = -1;
	BBS_article_view_log.aid_inc_cnt = 0;
	check_int(backend_phpbb_session_save(), 0, "empty inc session_save is a no-op");
	check_int(view_save_calls, 0, "empty inc session_save skips worker");
	check_int(view_save_count, -1, "empty inc session_save leaves save state untouched");
	check_int(friend_save_calls, 0, "empty inc session_save skips friend worker");

	BBS_article_favor.aid_inc[0] = 50;
	BBS_article_favor.aid_inc[1] = 100;
	BBS_article_favor.aid_inc[2] = 250;
	BBS_article_favor.aid_inc[3] = 300;
	BBS_article_favor.aid_inc[4] = 400;
	BBS_article_favor.aid_inc_cnt = 5;
	check_int(backend_phpbb_session_save(), 0, "favorite save succeeds");
	check_int(favor_save_calls, 1, "favorite save calls worker once");
	check_int(favor_save_uid, 42, "favorite save uid passed");
	check_int(favor_save_add_count, 3, "favorite save add count");
	check_int(favor_save_remove_count, 2, "favorite save remove count");
	check_int(favor_save_adds[0], 50, "favorite save first add");
	check_int(favor_save_adds[1], 250, "favorite save second add");
	check_int(favor_save_adds[2], 400, "favorite save third add");
	check_int(favor_save_removes[0], 100, "favorite save first remove");
	check_int(favor_save_removes[1], 300, "favorite save second remove");
	check_int(BBS_article_favor.save_inc(&BBS_article_favor), 0, "favorite save hook calls worker");
	check_int(favor_save_calls, 2, "favorite save hook increments worker call count");

	BBS_user_friend.fuid_inc[0] = 20;
	BBS_user_friend.fuid_inc[1] = 50;
	BBS_user_friend.fuid_inc[2] = 75;
	BBS_user_friend.fuid_inc[3] = 100;
	BBS_user_friend.fuid_inc[4] = 150;
	BBS_user_friend.fuid_inc[5] = 200;
	BBS_user_friend.fuid_inc_cnt = 6;
	check_int(backend_phpbb_session_save(), 0, "friend save succeeds");
	check_int(friend_save_calls, 1, "friend save calls worker once");
	check_int(friend_save_uid, 42, "friend save uid passed");
	check_int(friend_save_add_count, 3, "friend save add count");
	check_int(friend_save_remove_count, 3, "friend save remove count");
	check_int(friend_save_adds[0], 20, "friend save first add");
	check_int(friend_save_adds[1], 75, "friend save second add");
	check_int(friend_save_adds[2], 200, "friend save third add");
	check_int(friend_save_removes[0], 50, "friend save first remove");
	check_int(friend_save_removes[1], 100, "friend save second remove");
	check_int(friend_save_removes[2], 150, "friend save third remove");
	check_int(backend_phpbb_session_save(), 0, "repeated friend save succeeds");
	check_int(friend_save_calls, 2, "repeated friend save calls worker again");

	BBS_article_view_log.aid_inc[0] = 707;
	BBS_article_view_log.aid_inc_cnt = 1;
	view_save_calls = 0;
	favor_save_calls = 0;
	view_save_rc = -1;
	check_int(backend_phpbb_session_save(), -1, "view failure fails session_save with favorite pending");
	check_int(view_save_calls, 1, "failed view save still called worker");
	check_int(favor_save_calls, 1, "favorite save still attempted after view failure");

	BBS_article_view_log.aid_inc_cnt = 0;
	view_save_rc = 0;
	view_save_calls = 0;
	favor_save_calls = 0;
	favor_save_rc = -1;
	check_int(backend_phpbb_session_save(), -1, "favorite failure fails session_save");
	check_int(favor_save_calls, 1, "failed favorite save called worker");
	check_int(favor_save_adds[0], 50, "failed favorite save still passed add");

	BBS_article_view_log.aid_inc_cnt = 0;
	BBS_article_favor.aid_inc_cnt = 0;
	favor_save_rc = 0;
	friend_save_calls = 0;
	friend_save_rc = -1;
	check_int(backend_phpbb_session_save(), -1, "friend failure fails session_save");
	check_int(friend_save_calls, 1, "failed friend save called worker");
	check_int(friend_save_adds[0], 20, "failed friend save still passed add");

	reset_state();
	BBS_priv.uid = 42;
	view_load_rc = -1;
	check_int(backend_phpbb_session_load(), -1, "view log load failure fails session_load");
	check_int(view_load_calls, 1, "failed view log load still called worker");
	check_int(BBS_article_view_log.uid, 42, "failed view log load keeps uid");
	check_int(BBS_article_view_log.aid_base == NULL, 1, "failed view log load leaves base NULL");
	check_int(BBS_article_view_log.aid_base_cnt, 0, "failed view log load leaves base count zero");
	check_int(favor_load_calls, 0, "view log load failure skips favorite load");

	reset_state();
	BBS_priv.uid = 42;
	favor_load_rc = -1;
	check_int(backend_phpbb_session_load(), -1, "favorite load failure fails session_load");
	check_int(favor_load_calls, 1, "failed favorite load called worker");
	check_int(BBS_article_favor.uid, 42, "failed favorite load keeps uid");
	check_int(BBS_article_favor.aid_base_cnt, 0, "failed favorite load leaves base count zero");
	article_view_log_unload(&BBS_article_view_log);

	reset_state();
	BBS_priv.uid = 42;
	friend_load_rc = -1;
	check_int(backend_phpbb_session_load(), -1, "friend load failure fails session_load");
	check_int(friend_load_calls, 1, "failed friend load called worker");
	check_int(BBS_user_friend.uid, 42, "failed friend load keeps uid");
	check_int(BBS_user_friend.fuid_base_cnt, 0, "failed friend load leaves base count zero");

	reset_state();
	BBS_priv.uid = 42;
	check_int(backend_phpbb_session_load(), 0, "session_load for save failure succeeds");
	BBS_article_view_log.aid_inc[0] = 404;
	BBS_article_view_log.aid_inc_cnt = 1;
	view_save_rc = -1;
	check_int(backend_phpbb_session_save(), -1, "view log save failure fails session_save");
	check_int(view_save_calls, 1, "failed view log save called worker");
	check_int(view_save_aids[0], 404, "failed view log save still passed aid");

	reset_state();
	shared_null = 1;
	BBS_priv.uid = 42;
	check_int(backend_phpbb_session_load(), -1, "missing shared backend fails session_load");
	check_int(view_load_calls, 0, "missing backend skips view log load");
	check_int(favor_load_calls, 0, "missing backend skips favorite load");
	check_int(friend_load_calls, 0, "missing backend skips friend load");
	reset_state();
	shared_null = 1;
	BBS_article_view_log.uid = 42;
	BBS_article_view_log.aid_inc[0] = 505;
	BBS_article_view_log.aid_inc_cnt = 1;
	check_int(backend_phpbb_session_save(), -1, "missing shared backend fails session_save");
	check_int(view_save_calls, 0, "missing backend skips view log save");
	reset_state();
	shared_null = 1;
	BBS_article_favor.uid = 42;
	BBS_article_favor.aid_inc[0] = 606;
	BBS_article_favor.aid_inc_cnt = 1;
	check_int(backend_phpbb_session_save(), -1, "missing shared backend fails favorite session_save");
	check_int(favor_save_calls, 0, "missing backend skips favorite save");
	reset_state();
	shared_null = 1;
	BBS_user_friend.uid = 42;
	BBS_user_friend.fuid_inc[0] = 707;
	BBS_user_friend.fuid_inc_cnt = 1;
	check_int(backend_phpbb_session_save(), -1, "missing shared backend fails friend session_save");
	check_int(friend_save_calls, 0, "missing backend skips friend save");

	printf("Testing #7: online status updates ...\n");
	reset_state();
	BBS_priv.uid = 42;
	now = time(NULL);
	strncpy(BBS_current_action, "MENU", sizeof(BBS_current_action) - 1);
	BBS_current_action_tm = now;
	check_int(backend_phpbb_user_online_update("MENU"), 0, "unchanged action within interval is skipped");
	check_int(online_calls, 0, "skipped update does not call backend");
	check_int(BBS_current_action_tm, now, "skipped update leaves timestamp");

	check_int(backend_phpbb_user_online_update(NULL), 0, "NULL action within interval is skipped");
	check_int(online_calls, 0, "NULL action skip does not call backend");

	check_int(backend_phpbb_user_online_update(""), 1, "empty action is due");
	check_int(online_calls, 1, "due update calls backend");
	check_int(online_last_uid, 42, "online uid passed");
	check_str(online_last_session, "", "online initial session is empty");
	check_str(online_last_action, "", "online empty action passed");
	check_int(online_last_forum_id, 0, "online forum id starts at 0");
	check_true(online_last_start_time > 0, "online start time initialized");
	check_str(online_last_ip, "10.1.2.3", "online client ip passed");
	check_str(phpbb_online_session_id, "sess123", "session id saved from worker");
	check_int(BBS_current_action_tm, now, "action timestamp set");

	BBS_current_action_tm = now - BBS_current_action_refresh_interval - 1;
	check_int(backend_phpbb_user_online_update("f12"), 1, "forum action due");
	check_int(online_calls, 2, "forum action calls backend");
	check_str(online_last_action, "f12", "forum action forwarded");
	check_int(online_last_forum_id, 12, "forum id parsed from action");
	check_str(online_last_session, "sess123", "saved session id passed back");
	strncpy(online_out_session, "sess456", sizeof(online_out_session) - 1);
	BBS_current_action_tm = now - 120;
	check_int(backend_phpbb_user_online_update("f12"), 1, "same forum action after refresh interval");
	check_str(phpbb_online_session_id, "sess456", "session id updated from worker response");

	BBS_current_action_tm = now - 120;
	check_int(backend_phpbb_user_online_update("MENU"), 1, "MENU action resets forum");
	check_int(online_last_forum_id, 0, "MENU resets forum id");
	check_str(online_last_action, "MENU", "MENU action forwarded");

	BBS_current_action_tm = now - 120;
	check_int(backend_phpbb_user_online_update("f9x"), 1, "malformed forum action accepted as action");
	check_int(online_last_forum_id, 0, "malformed forum action keeps forum id");

	BBS_current_action_tm = now - 120;
	online_out_session[0] = '\0';
	check_int(backend_phpbb_user_online_update("f9"), 1, "empty session response handled");
	check_str(phpbb_online_session_id, "sess456", "empty session response keeps saved id");

	reset_state();
	shared_null = 1;
	BBS_priv.uid = 42;
	check_int(backend_phpbb_user_online_update("MENU"), -1, "missing backend fails online update");

	reset_state();
	BBS_priv.uid = 42;
	online_rc = -1;
	check_int(backend_phpbb_user_online_update("MENU"), -1, "worker failure fails online update");

	printf("Testing #8: session cleanup ...\n");
	reset_state();
	BBS_priv.uid = 42;
	strncpy(phpbb_online_session_id, "sess123", sizeof(phpbb_online_session_id) - 1);
	check_int(backend_phpbb_user_online_update("f12"), 1, "seed online state via update");
	strncpy(phpbb_online_session_id, "sess123", sizeof(phpbb_online_session_id) - 1);
	backend_phpbb_session_cleanup();
	check_int(online_delete_calls, 1, "cleanup deletes active online session");
	check_int(online_last_uid, 42, "cleanup passes current uid");
	check_str(online_delete_last_session, "sess123", "cleanup passes saved session id");
	check_str(online_delete_last_ip, "10.1.2.3", "cleanup passes client ip");
	check_int(cleanup_shared_calls, 1, "cleanup releases shared backend");
	check_str(phpbb_online_session_id, "", "cleanup clears session id");
	check_int(phpbb_online_forum_id, 0, "cleanup clears forum id");
	check_int(phpbb_online_start_tm, 0, "cleanup clears start time");
	backend_phpbb_session_cleanup();
	check_int(online_delete_calls, 1, "second cleanup skips online delete");
	check_int(cleanup_shared_calls, 2, "second cleanup still releases shared backend");

	reset_state();
	strncpy(phpbb_online_session_id, "sess123", sizeof(phpbb_online_session_id) - 1);
	shared_null = 1;
	backend_phpbb_session_cleanup();
	check_int(online_delete_calls, 0, "cleanup skips delete when backend missing");
	check_int(cleanup_shared_calls, 1, "cleanup releases backend even if missing");
	check_str(phpbb_online_session_id, "", "cleanup still clears session id");

	printf("backend_phpbb_login: %d of %d checks passed\n", check_count - failed_count, check_count);
	return failed_count == 0 ? 0 : 1;
}
