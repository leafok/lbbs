/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * test_backend_phpbb_user_list
 *   - tester for phpBB user list backend mapping and limits
 *
 * Copyright (C) 2004-2005, 2025-2026  Ling YE <leaflet@leafok.com>
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "backend_phpbb_user_list.h"
#include "log.h"
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int check_count = 0;
static int failed_count = 0;
static int log_count = 0;
static int error_log_count = 0;
static char last_log[512];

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

static char shared_storage;
static char override_storage;
#define MOCK_SHARED ((BBS_BACKEND_PHPBB *)&shared_storage)
#define MOCK_OVERRIDE ((BBS_BACKEND_PHPBB *)&override_storage)

static BBS_BACKEND_PHPBB *shared_backend = NULL;
static BBS_BACKEND_PHPBB *last_full_backend = NULL;
static BBS_BACKEND_PHPBB *last_online_backend = NULL;

BBS_BACKEND_PHPBB *bbs_backend_phpbb_get_shared(void)
{
	return shared_backend;
}

static BBS_BACKEND_USER_LIST_ITEM full_script[4];
static int full_script_len = 0;
static int full_fail = 0;
static int full_overflow = 0;
static int full_null_item = 0;
static int full_calls = 0;

int bbs_backend_phpbb_user_list(BBS_BACKEND_PHPBB *backend,
								bbs_backend_user_list_item_cb cb, void *ctx,
								int *user_count, char *err, size_t err_len)
{
	int i;

	full_calls++;
	last_full_backend = backend;
	if (full_fail)
	{
		if (user_count != NULL)
		{
			*user_count = 0;
		}
		snprintf(err, err_len, "rpc failed");
		return -1;
	}
	if (full_null_item && cb != NULL)
	{
		(void)cb(ctx, NULL);
	}
	if (full_overflow)
	{
		BBS_BACKEND_USER_LIST_ITEM item;

		memset(&item, 0, sizeof(item));
		snprintf(item.username, sizeof(item.username), "user");
		for (i = 0; i < BBS_max_user_count + 1; i++)
		{
			item.uid = i + 1;
			if (cb != NULL && cb(ctx, &item) != 0)
			{
				snprintf(err, err_len, "callback aborted");
				return -1;
			}
		}
		if (user_count != NULL)
		{
			*user_count = BBS_max_user_count + 1;
		}
		return 0;
	}
	for (i = 0; i < full_script_len; i++)
	{
		if (cb != NULL && cb(ctx, &full_script[i]) != 0)
		{
			snprintf(err, err_len, "callback aborted");
			return -1;
		}
	}
	if (user_count != NULL)
	{
		*user_count = full_script_len;
	}
	return 0;
}

static BBS_BACKEND_ONLINE_USER online_script[4];
static int online_script_len = 0;
static int online_fail = 0;
static int online_overflow = 0;
static int online_null_item = 0;
static int online_guest_count = 0;
static int online_calls = 0;

int bbs_backend_phpbb_online_list(BBS_BACKEND_PHPBB *backend,
								  bbs_backend_online_user_cb cb, void *ctx,
								  int *user_count, int *guest_count,
								  char *err, size_t err_len)
{
	int i;

	online_calls++;
	last_online_backend = backend;
	if (online_fail)
	{
		if (user_count != NULL)
		{
			*user_count = 99;
		}
		if (guest_count != NULL)
		{
			*guest_count = 99;
		}
		snprintf(err, err_len, "online rpc failed");
		return -1;
	}
	if (online_null_item && cb != NULL)
	{
		(void)cb(ctx, NULL);
	}
	if (online_overflow)
	{
		BBS_BACKEND_ONLINE_USER item;

		memset(&item, 0, sizeof(item));
		snprintf(item.username, sizeof(item.username), "online");
		for (i = 0; i < BBS_max_user_online_count + 1; i++)
		{
			item.uid = i + 1;
			if (cb != NULL && cb(ctx, &item) != 0)
			{
				snprintf(err, err_len, "callback aborted");
				return -1;
			}
		}
		if (user_count != NULL)
		{
			*user_count = BBS_max_user_online_count + 1;
		}
		if (guest_count != NULL)
		{
			*guest_count = 3;
		}
		return 0;
	}
	for (i = 0; i < online_script_len; i++)
	{
		if (cb != NULL && cb(ctx, &online_script[i]) != 0)
		{
			snprintf(err, err_len, "callback aborted");
			return -1;
		}
	}
	if (user_count != NULL)
	{
		*user_count = online_script_len;
	}
	if (guest_count != NULL)
	{
		*guest_count = online_guest_count;
	}
	return 0;
}

static void reset_mocks(void)
{
	memset(full_script, 0, sizeof(full_script));
	full_script_len = 0;
	full_fail = 0;
	full_overflow = 0;
	full_null_item = 0;
	full_calls = 0;
	last_full_backend = NULL;
	memset(online_script, 0, sizeof(online_script));
	online_script_len = 0;
	online_fail = 0;
	online_overflow = 0;
	online_null_item = 0;
	online_guest_count = 0;
	online_calls = 0;
	last_online_backend = NULL;
	log_count = 0;
	error_log_count = 0;
	last_log[0] = '\0';
	shared_backend = MOCK_SHARED;
	backend_phpbb_user_list_set_backend(NULL);
}

static void test_full_user_list(USER_LIST *list)
{
	int count = -1;

	reset_mocks();
	backend_phpbb_user_list_set_backend(MOCK_OVERRIDE);
	full_script[0].uid = 7;
	snprintf(full_script[0].username, sizeof(full_script[0].username), "alice");
	full_script[0].signup_dt = 1700000001;
	full_script[0].last_login_dt = 1700000002;
	full_script[0].birthday = 1700000003;
	full_script[0].exp = 5;
	full_script[1].uid = 9;
	snprintf(full_script[1].username, sizeof(full_script[1].username), "bob");
	full_script[1].exp = 0;
	full_script_len = 2;
	full_null_item = 1;
	list->user_count = 77;

	check_int(backend_phpbb_user_list_load(list), 0, "full user list load succeeds");
	check_int(last_full_backend == MOCK_OVERRIDE, 1, "override backend takes precedence");
	check_int(count, -1, "count output remains untouched");
	check_int(list->user_count, 2, "full user list count");
	check_int(log_count, 0, "valid full list logs nothing");
	check_int(list->users[0].id, 0, "first row id assigned");
	check_int(list->users[0].uid, 7, "first row uid mapped");
	check_str(list->users[0].username, "alice", "first row username mapped");
	check_str(list->users[0].nickname, "alice", "first row nickname copied from username");
	check_int(list->users[0].gender, 0, "gender defaults to NUL");
	check_int(list->users[0].gender_pub, 0, "gender_pub defaults to zero");
	check_int(list->users[0].life, 999, "life defaults to 999");
	check_int(list->users[0].exp, 5, "exp mapped");
	check_int(list->users[0].visit_count, 0, "visit_count defaults to zero");
	check_int((long)list->users[0].signup_dt, 1700000001L, "signup time mapped");
	check_int((long)list->users[0].last_login_dt, 1700000002L, "last login time mapped");
	check_int((long)list->users[0].last_logout_dt, 0, "last logout time defaults to zero");
	check_int((long)list->users[0].birthday, 1700000003L, "birthday mapped");
	check_str(list->users[0].intro, "", "intro defaults to empty");
	check_int(list->users[1].id, 1, "second row id assigned");
	check_int(list->users[1].uid, 9, "second row uid mapped");
	check_str(list->users[1].username, "bob", "second row username mapped");
	check_int(list->users[1].exp, 0, "second row zero exp mapped");
	check_int((long)list->users[1].birthday, 0, "second row zero birthday mapped");

	reset_mocks();
	backend_phpbb_user_list_set_backend(NULL);
	shared_backend = MOCK_OVERRIDE;
	list->user_count = 5;
	check_int(backend_phpbb_user_list_load(list), 0, "empty list succeeds via shared backend");
	check_int(last_full_backend == MOCK_OVERRIDE, 1, "shared backend used without override");
	check_int(list->user_count, 0, "empty script clears previous count");

	reset_mocks();
	shared_backend = NULL;
	list->user_count = 5;
	check_int(backend_phpbb_user_list_load(list), -1, "uninitialized backend rejected");
	check_int(full_calls, 0, "uninitialized backend performs no RPC");
	check_contains(last_log, "not initialized", "uninitialized backend is logged");

	check_int(backend_phpbb_user_list_load(NULL), -1, "NULL list rejected");
}

static void test_full_user_list_truncation(USER_LIST *list)
{
	int i;

	reset_mocks();
	snprintf(full_script[0].username, sizeof(full_script[0].username), "abcdefghijk\xe4\xb8\xad");
	full_script[0].uid = 1;
	snprintf(full_script[1].username, sizeof(full_script[1].username), "abcdefghi\xe4\xb8\xad");
	full_script[1].uid = 2;
	full_script_len = 2;
	check_int(backend_phpbb_user_list_load(list), 0, "UTF-8 user list load succeeds");
	check_str(list->users[0].username, "abcdefghijk", "username truncates before partial UTF-8 sequence");
	check_str(list->users[0].nickname, "abcdefghijk\xe4\xb8\xad", "nickname keeps the full UTF-8 name");
	check_str(list->users[1].username, "abcdefghi\xe4\xb8\xad", "username keeps UTF-8 sequence at exact boundary");
	check_int((int)strlen(list->users[0].username), 11, "truncated username byte length");
	check_int((int)strlen(list->users[1].username), 12, "boundary username byte length");

	reset_mocks();
	full_script_len = 3;
	for (i = 0; i < full_script_len; i++)
	{
		full_script[i].uid = i + 1;
	}
	full_fail = 1;
	list->user_count = 9;
	check_int(backend_phpbb_user_list_load(list), -2, "full list RPC failure maps to -2");
	check_int(list->user_count, 0, "RPC failure leaves count cleared");
	check_contains(last_log, "rpc failed", "full list RPC failure logs backend message");
}

static void test_full_user_list_cap(USER_LIST *list)
{
	reset_mocks();
	full_overflow = 1;
	check_int(backend_phpbb_user_list_load(list), 0, "overflowing full list load succeeds");
	check_int(list->user_count, BBS_max_user_count, "full user list capped at maximum");
	check_int(list->users[0].uid, 1, "first capped row retained");
	check_int(list->users[BBS_max_user_count - 1].uid, BBS_max_user_count,
			  "last capped row retained");
	check_int(log_count, 1, "overflow logged once");
	check_contains(last_log, "too many users", "overflow log names the user limit");
}

static void test_online_list(USER_ONLINE_LIST *list)
{
	int login_count = 77;

	reset_mocks();
	backend_phpbb_user_list_set_backend(MOCK_OVERRIDE);
	online_script_len = 4;
	online_script[0].uid = 0;
	snprintf(online_script[0].username, sizeof(online_script[0].username), "guest");
	online_script[1].uid = -3;
	snprintf(online_script[1].username, sizeof(online_script[1].username), "bad");
	online_script[2].uid = 11;
	snprintf(online_script[2].username, sizeof(online_script[2].username), "alice");
	snprintf(online_script[2].session_id, sizeof(online_script[2].session_id),
			 "0123456789012345678901234567890123456789");
	snprintf(online_script[2].ip, sizeof(online_script[2].ip), "127.0.0.1");
	snprintf(online_script[2].current_action, sizeof(online_script[2].current_action), "VIEW_ARTICLE");
	online_script[2].login_tm = 1700000100;
	online_script[2].last_tm = 1700000200;
	online_script[3].uid = 12;
	snprintf(online_script[3].username, sizeof(online_script[3].username), "bob");
	online_script[3].login_tm = 1700000300;
	online_script[3].last_tm = 1700000400;
	online_guest_count = 5;
	online_null_item = 1;
	list->user_count = 55;
	list->guest_count = 66;

	check_int(backend_phpbb_user_online_list_load(list, &login_count), 0, "online list load succeeds");
	check_int(last_online_backend == MOCK_OVERRIDE, 1, "online list uses override backend");
	check_int(login_count, 0, "online list clears login count");
	check_int(list->user_count, 2, "online list skips non-positive uid rows");
	check_int(list->guest_count, 5, "online guest count mapped");
	check_int(log_count, 0, "valid online list logs nothing");
	check_int(list->users[0].id, 0, "online first row id assigned");
	check_int(list->users[0].user_info.id, 0, "online first embedded user id assigned");
	check_int(list->users[0].user_info.uid, 11, "online first uid mapped");
	check_str(list->users[0].user_info.username, "alice", "online first username mapped");
	check_str(list->users[0].user_info.nickname, "alice", "online first nickname mapped");
	check_str(list->users[0].user_info.intro, "", "online first intro defaults to empty");
	check_str(list->users[0].session_id, "01234567890123456789012345678901",
			  "online session id truncated to field size");
	check_str(list->users[0].ip, "127.0.0.1", "online ip mapped");
	check_str(list->users[0].current_action, "VIEW_ARTICLE", "online action mapped");
	check_int(list->users[0].current_action_title == NULL, 1, "online action title stays NULL");
	check_int((long)list->users[0].login_tm, 1700000100L, "online login time mapped");
	check_int((long)list->users[0].last_tm, 1700000200L, "online last time mapped");
	check_int(list->users[1].id, 1, "online second row id assigned");
	check_int(list->users[1].user_info.uid, 12, "online second uid mapped");
	check_str(list->users[1].user_info.username, "bob", "online second username mapped");

	reset_mocks();
	backend_phpbb_user_list_set_backend(NULL);
	login_count = 77;
	list->user_count = 9;
	list->guest_count = 9;
	check_int(backend_phpbb_user_online_list_load(list, NULL), 0, "empty online list accepts NULL login output");
	check_int(list->user_count, 0, "empty online list clears user count");
	check_int(list->guest_count, 0, "empty online list clears guest count");

	reset_mocks();
	shared_backend = NULL;
	login_count = 77;
	check_int(backend_phpbb_user_online_list_load(list, &login_count), -1,
			  "uninitialized online backend rejected");
	check_int(login_count, 77, "uninitialized online backend leaves login count untouched");
	check_int(online_calls, 0, "uninitialized online backend performs no RPC");
	check_contains(last_log, "not initialized", "uninitialized online backend is logged");

	check_int(backend_phpbb_user_online_list_load(NULL, NULL), -1, "NULL online list rejected");

	reset_mocks();
	online_fail = 1;
	login_count = 77;
	list->user_count = 9;
	list->guest_count = 9;
	check_int(backend_phpbb_user_online_list_load(list, &login_count), -2,
			  "online list RPC failure maps to -2");
	check_int(login_count, 0, "online RPC failure keeps login count cleared");
	check_int(list->user_count, 0, "online RPC failure keeps user count cleared");
	check_int(list->guest_count, 0, "online RPC failure keeps guest count cleared");
	check_contains(last_log, "online rpc failed", "online RPC failure logs backend message");
}

static void test_online_list_cap(USER_ONLINE_LIST *list)
{
	reset_mocks();
	online_overflow = 1;
	online_guest_count = 3;
	check_int(backend_phpbb_user_online_list_load(list, NULL), 0, "overflowing online list load succeeds");
	check_int(list->user_count, BBS_max_user_online_count, "online user list capped at maximum");
	check_int(list->guest_count, 3, "online overflow keeps guest count");
	check_int(list->users[0].user_info.uid, 1, "first online capped row retained");
	check_int(list->users[BBS_max_user_online_count - 1].user_info.uid, BBS_max_user_online_count,
			  "last online capped row retained");
	check_int(log_count, 1, "online overflow logged once");
	check_contains(last_log, "too many online users", "online overflow log names the limit");
}

int main(void)
{
	USER_LIST *list;
	USER_ONLINE_LIST *online_list;

	list = calloc(1, sizeof(*list));
	online_list = calloc(1, sizeof(*online_list));
	if (list == NULL || online_list == NULL)
	{
		printf("allocation failed\n");
		free(list);
		free(online_list);
		return 1;
	}

	printf("Testing #1: full user list mapping ...\n");
	test_full_user_list(list);

	printf("Testing #2: UTF-8 truncation and failures ...\n");
	test_full_user_list_truncation(list);

	printf("Testing #3: full user list cap ...\n");
	test_full_user_list_cap(list);

	printf("Testing #4: online user list mapping ...\n");
	test_online_list(online_list);

	printf("Testing #5: online user list cap ...\n");
	test_online_list_cap(online_list);

	free(list);
	free(online_list);

	printf("backend_phpbb_user_list: %d of %d checks passed\n", check_count - failed_count, check_count);
	return failed_count == 0 ? 0 : 1;
}
