/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * test_backend_user_list
 *   - tester for common user list/online list load, reload and dispatch
 *
 * Copyright (C) 2004-2005, 2025-2027  Ling YE <leaflet@leafok.com>
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "backend.h"
#include "backend_leafok_user_list.h"
#include "backend_phpbb_user_list.h"
#include "bbs.h"
#include "log.h"
#include "user_list.h"
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int BBS_backend = BBS_backend_leafok;

static int check_count = 0;
static int failed_count = 0;
static int log_count = 0;
static int error_log_count = 0;
static char last_log[512];
static char calls[256];
static int call_len = 0;

static int raw_list_rc = 0;
static int raw_online_rc = 0;
static int raw_online_login_count = 0;
static int raw_seen_login_count = -99;
static int prepare_list_rc = 0;
static int prepare_online_rc = 0;
static int publish_list_rc = 0;
static int publish_online_rc = 0;
static int publish_online_login_count = -99;
static int list_state_preserved = 0;
static int online_state_preserved = 0;
static int online_login_was_cleared = 0;
static USER_LIST *seen_list = NULL;
static USER_ONLINE_LIST *seen_online = NULL;
static USER_LIST *fake_list = NULL;
static USER_ONLINE_LIST *fake_online = NULL;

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

static void record_call(const char *name)
{
	int n = snprintf(calls + call_len, sizeof(calls) - (size_t)call_len, "%s%s",
					 call_len > 0 ? "," : "", name);

	if (n > 0)
	{
		call_len += n;
	}
}

int backend_leafok_user_list_load(USER_LIST *p_list)
{
	record_call("leafok_user_list_load");
	seen_list = p_list;
	if (p_list != NULL)
	{
		list_state_preserved = (p_list->user_count == 123 && p_list->users[0].id == 99 &&
								p_list->user_intro_buf[0] == 'Z') ? 1 : 0;
		if (raw_list_rc == 0)
		{
			p_list->user_count = 0;
		}
	}
	return raw_list_rc;
}

int backend_phpbb_user_list_load(USER_LIST *p_list)
{
	record_call("phpbb_user_list_load");
	seen_list = p_list;
	if (p_list != NULL)
	{
		list_state_preserved = (p_list->user_count == 123 && p_list->users[0].id == 99 &&
								p_list->user_intro_buf[0] == 'Z') ? 1 : 0;
		if (raw_list_rc == 0)
		{
			p_list->user_count = 0;
		}
	}
	return raw_list_rc;
}

int backend_leafok_user_online_list_load(USER_ONLINE_LIST *p_online_list, int *p_login_count)
{
	record_call("leafok_user_online_list_load");
	seen_online = p_online_list;
	if (p_online_list != NULL)
	{
		online_state_preserved = (p_online_list->user_count == 123 && p_online_list->guest_count == 45 &&
								  p_online_list->users[0].id == 99) ? 1 : 0;
		if (raw_online_rc == 0)
		{
			p_online_list->user_count = 0;
			p_online_list->guest_count = 0;
		}
	}
	if (p_login_count != NULL)
	{
		raw_seen_login_count = *p_login_count;
		online_login_was_cleared = (*p_login_count == 0) ? 1 : 0;
		*p_login_count = raw_online_login_count;
	}
	else
	{
		raw_seen_login_count = -2;
		online_login_was_cleared = 0;
	}
	return raw_online_rc;
}

int backend_phpbb_user_online_list_load(USER_ONLINE_LIST *p_online_list, int *p_login_count)
{
	record_call("phpbb_user_online_list_load");
	seen_online = p_online_list;
	if (p_online_list != NULL)
	{
		online_state_preserved = (p_online_list->user_count == 123 && p_online_list->guest_count == 45 &&
								  p_online_list->users[0].id == 99) ? 1 : 0;
		if (raw_online_rc == 0)
		{
			p_online_list->user_count = 0;
			p_online_list->guest_count = 0;
		}
	}
	if (p_login_count != NULL)
	{
		raw_seen_login_count = *p_login_count;
		online_login_was_cleared = (*p_login_count == 0) ? 1 : 0;
		*p_login_count = raw_online_login_count;
	}
	else
	{
		raw_seen_login_count = -2;
		online_login_was_cleared = 0;
	}
	return raw_online_rc;
}

int user_list_prepare(USER_LIST *p_list)
{
	(void)p_list;
	record_call("user_list_prepare");
	return prepare_list_rc;
}

int user_online_list_prepare(USER_ONLINE_LIST *p_online_list)
{
	(void)p_online_list;
	record_call("user_online_list_prepare");
	return prepare_online_rc;
}

USER_LIST *user_list_pool_get_new_list(void)
{
	record_call("get_new_list");
	return fake_list;
}

USER_ONLINE_LIST *user_list_pool_get_new_online_list(void)
{
	record_call("get_new_online_list");
	return fake_online;
}

int user_list_pool_publish_list(void)
{
	record_call("publish_list");
	return publish_list_rc;
}

int user_list_pool_publish_online_list(const int *p_login_count)
{
	record_call("publish_online_list");
	publish_online_login_count = (p_login_count != NULL ? *p_login_count : -99);
	return publish_online_rc;
}

static void reset_mocks(void)
{
	call_len = 0;
	calls[0] = '\0';
	log_count = 0;
	error_log_count = 0;
	last_log[0] = '\0';
	raw_list_rc = 0;
	raw_online_rc = 0;
	raw_online_login_count = 0;
	raw_seen_login_count = -99;
	prepare_list_rc = 0;
	prepare_online_rc = 0;
	publish_list_rc = 0;
	publish_online_rc = 0;
	publish_online_login_count = -99;
	list_state_preserved = 0;
	online_state_preserved = 0;
	online_login_was_cleared = 0;
	seen_list = NULL;
	seen_online = NULL;
	fake_list = NULL;
	fake_online = NULL;
}

static void test_dispatch(USER_LIST *list, USER_ONLINE_LIST *online)
{
	int i;

	printf("Testing #1: backend dispatch ...\n");
	for (i = 0; i < 2; i++)
	{
		int login_count;

		BBS_backend = i;
		reset_mocks();
		raw_list_rc = 5;
		check_int(bbs_backend_user_list_load(list), 5, "raw user list dispatch return");
		check_str(calls, i == 0 ? "leafok_user_list_load" : "phpbb_user_list_load", "raw user list target");
		check_int(seen_list == list ? 1 : 0, 1, "raw user list pointer forwarded");

		reset_mocks();
		raw_online_rc = 6;
		raw_online_login_count = 33;
		login_count = 7;
		check_int(bbs_backend_user_online_list_load(online, &login_count), 6, "raw online dispatch return");
		check_str(calls, i == 0 ? "leafok_user_online_list_load" : "phpbb_user_online_list_load",
				  "raw online target");
		check_int(seen_online == online ? 1 : 0, 1, "raw online list pointer forwarded");
		check_int(raw_seen_login_count, 7, "raw online login count pointer forwarded");
		check_int(login_count, 33, "raw online login count updated");

		reset_mocks();
		raw_online_rc = -3;
		check_int(bbs_backend_user_online_list_load(online, NULL), -3, "raw online dispatch with NULL login count");
		check_int(raw_seen_login_count, -2, "raw online NULL login count forwarded");
	}
	BBS_backend = BBS_backend_leafok;
}

static void test_user_list_load(USER_LIST *list)
{
	printf("Testing #2: user_list_load ...\n");
	reset_mocks();
	BBS_backend = BBS_backend_leafok;
	list->user_count = 123;
	list->users[0].id = 99;
	list->user_intro_buf[0] = 'Z';
	check_int(user_list_load(list), 0, "user list load succeeds");
	check_str(calls, "leafok_user_list_load,user_list_prepare", "user list load call order");
	check_int(list_state_preserved, 1, "user list state left intact before backend load");
	check_int(seen_list == list ? 1 : 0, 1, "user list pointer forwarded to backend");
	check_int(list->user_count, 0, "empty backend leaves list count zero");
	check_int(list->users[0].id, 99, "stale user row left to backend");
	check_int(list->user_intro_buf[0], 'Z', "user intro buffer left to backend");
	check_int(error_log_count, 0, "successful user list load logs no error");

	reset_mocks();
	check_int(user_list_load(NULL), -1, "NULL user list rejected");
	check_str(calls, "", "NULL user list performs no backend call");
	check_int(error_log_count, 1, "NULL user list logs one error");
	check_contains(last_log, "NULL pointer error", "NULL user list log message");

	reset_mocks();
	raw_list_rc = -2;
	check_int(user_list_load(list), -2, "negative backend error propagates");
	check_str(calls, "leafok_user_list_load", "backend failure skips prepare");
	check_contains(last_log, "bbs_backend_user_list_load() error (-2)", "backend negative error log");

	reset_mocks();
	raw_list_rc = 5;
	check_int(user_list_load(list), -1, "positive backend result maps to -1");
	check_str(calls, "leafok_user_list_load", "positive backend failure skips prepare");
	check_contains(last_log, "bbs_backend_user_list_load() error (5)", "backend positive error log");

	reset_mocks();
	prepare_list_rc = -1;
	check_int(user_list_load(list), -2, "prepare failure maps to -2");
	check_str(calls, "leafok_user_list_load,user_list_prepare", "prepare failure after backend load");
	check_contains(last_log, "user_list_prepare() error", "prepare failure log");

	reset_mocks();
	BBS_backend = BBS_backend_phpbb;
	check_int(user_list_load(list), 0, "phpbb user list load succeeds");
	check_str(calls, "phpbb_user_list_load,user_list_prepare", "phpbb user list backend target");
	BBS_backend = BBS_backend_leafok;
}

static void test_user_list_reload(USER_LIST *list)
{
	printf("Testing #3: user_list_reload ...\n");
	reset_mocks();
	fake_list = NULL;
	check_int(user_list_reload(), -1, "reload without shadow list fails");
	check_str(calls, "get_new_list", "reload without shadow skips load");
	check_int(error_log_count, 0, "missing shadow list reload logs no error");

	reset_mocks();
	fake_list = list;
	list->user_count = 123;
	list->users[0].id = 99;
	list->user_intro_buf[0] = 'Z';
	check_int(user_list_reload(), 0, "user list reload succeeds");
	check_str(calls, "get_new_list,leafok_user_list_load,user_list_prepare,publish_list",
			  "user list reload call order");
	check_int(list_state_preserved, 1, "reload list state left intact before backend load");
	check_int(seen_list == list ? 1 : 0, 1, "reload forwards shadow list");

	reset_mocks();
	fake_list = list;
	publish_list_rc = -3;
	check_int(user_list_reload(), -3, "user list reload propagates publish result");
	check_str(calls, "get_new_list,leafok_user_list_load,user_list_prepare,publish_list",
			  "publish result still after full reload chain");

	reset_mocks();
	fake_list = list;
	raw_list_rc = -2;
	check_int(user_list_reload(), -2, "reload propagates backend failure");
	check_str(calls, "get_new_list,leafok_user_list_load", "failed reload skips prepare and publish");

	reset_mocks();
	fake_list = list;
	prepare_list_rc = -1;
	check_int(user_list_reload(), -2, "reload maps prepare failure to -2");
	check_str(calls, "get_new_list,leafok_user_list_load,user_list_prepare",
			  "failed reload prepare skips publish");
}

static void test_user_online_list_load(USER_ONLINE_LIST *online)
{
	int login_count;

	printf("Testing #4: user_online_list_load ...\n");
	reset_mocks();
	login_count = 77;
	check_int(user_online_list_load(NULL, &login_count), -1, "NULL online list rejected");
	check_int(login_count, 77, "NULL online list leaves login count untouched");
	check_str(calls, "", "NULL online list performs no backend call");
	check_int(error_log_count, 1, "NULL online list logs one error");
	check_contains(last_log, "NULL pointer error", "NULL online list log message");

	reset_mocks();
	raw_online_login_count = 55;
	online->user_count = 123;
	online->guest_count = 45;
	online->users[0].id = 99;
	login_count = 77;
	check_int(user_online_list_load(online, &login_count), 0, "online list load succeeds");
	check_str(calls, "leafok_user_online_list_load,user_online_list_prepare",
			  "online list load call order");
	check_int(online_state_preserved, 1, "online list state left intact before backend load");
	check_int(online_login_was_cleared, 1, "online login count cleared before backend load");
	check_int(raw_seen_login_count, 0, "backend sees cleared online login count");
	check_int(seen_online == online ? 1 : 0, 1, "online list pointer forwarded to backend");
	check_int(login_count, 55, "online backend login count propagated");
	check_int(online->user_count, 0, "empty online backend leaves count zero");
	check_int(online->guest_count, 0, "empty online backend leaves guest count zero");
	check_int(online->users[0].id, 99, "stale online row left to backend");
	check_int(error_log_count, 0, "successful online list load logs no error");

	reset_mocks();
	raw_online_login_count = 44;
	check_int(user_online_list_load(online, NULL), 0, "online list load allows NULL login count");
	check_int(raw_seen_login_count, -2, "NULL online login count forwarded to backend");
	check_str(calls, "leafok_user_online_list_load,user_online_list_prepare",
			  "NULL login count online load call order");

	reset_mocks();
	raw_online_rc = -2;
	login_count = 77;
	check_int(user_online_list_load(online, &login_count), -2, "online negative backend error propagates");
	check_str(calls, "leafok_user_online_list_load", "online backend failure skips prepare");
	check_int(raw_seen_login_count, 0, "online login count cleared before failing backend");
	check_int(login_count, 0, "online backend failure leaves cleared login count");
	check_contains(last_log, "bbs_backend_user_online_list_load() error (-2)",
				   "online backend negative error log");

	reset_mocks();
	raw_online_rc = 4;
	login_count = 77;
	check_int(user_online_list_load(online, &login_count), -1, "online positive backend result maps to -1");
	check_str(calls, "leafok_user_online_list_load", "online positive backend failure skips prepare");
	check_contains(last_log, "bbs_backend_user_online_list_load() error (4)",
				   "online backend positive error log");

	reset_mocks();
	raw_online_login_count = 66;
	prepare_online_rc = -1;
	login_count = 77;
	check_int(user_online_list_load(online, &login_count), -2, "online prepare failure maps to -2");
	check_str(calls, "leafok_user_online_list_load,user_online_list_prepare",
			  "online prepare failure after backend load");
	check_int(login_count, 66, "online prepare failure keeps backend login count");
	check_contains(last_log, "user_online_list_prepare() error", "online prepare failure log");

	reset_mocks();
	BBS_backend = BBS_backend_phpbb;
	raw_online_login_count = 12;
	login_count = 77;
	check_int(user_online_list_load(online, &login_count), 0, "phpbb online list load succeeds");
	check_str(calls, "phpbb_user_online_list_load,user_online_list_prepare",
			  "phpbb online list backend target");
	check_int(login_count, 12, "phpbb online login count propagated");
	BBS_backend = BBS_backend_leafok;
}

static void test_user_online_list_reload(USER_ONLINE_LIST *online)
{
	printf("Testing #5: user_online_list_reload ...\n");
	reset_mocks();
	fake_online = NULL;
	check_int(user_online_list_reload(), -1, "online reload without shadow list fails");
	check_str(calls, "get_new_online_list", "online reload without shadow skips load");
	check_int(error_log_count, 0, "missing shadow online reload logs no error");

	reset_mocks();
	fake_online = online;
	raw_online_login_count = 66;
	online->user_count = 123;
	online->guest_count = 45;
	online->users[0].id = 99;
	check_int(user_online_list_reload(), 0, "online list reload succeeds");
	check_str(calls, "get_new_online_list,leafok_user_online_list_load,user_online_list_prepare,publish_online_list",
			  "online list reload call order");
	check_int(online_state_preserved, 1, "online reload leaves shadow list state intact");
	check_int(online_login_was_cleared, 1, "online reload clears local login count before backend");
	check_int(raw_seen_login_count, 0, "online reload backend sees cleared login count");
	check_int(publish_online_login_count, 66, "online reload publishes backend login count");

	reset_mocks();
	fake_online = online;
	raw_online_login_count = 66;
	publish_online_rc = -4;
	check_int(user_online_list_reload(), -4, "online reload propagates publish result");
	check_str(calls, "get_new_online_list,leafok_user_online_list_load,user_online_list_prepare,publish_online_list",
			  "publish result still after full online reload chain");
	check_int(publish_online_login_count, 66, "publish receives login count before return");

	reset_mocks();
	fake_online = online;
	raw_online_rc = -2;
	check_int(user_online_list_reload(), -2, "online reload propagates backend failure");
	check_str(calls, "get_new_online_list,leafok_user_online_list_load",
			  "failed online reload skips prepare and publish");

	reset_mocks();
	fake_online = online;
	raw_online_login_count = 66;
	prepare_online_rc = -1;
	check_int(user_online_list_reload(), -2, "online reload maps prepare failure to -2");
	check_str(calls, "get_new_online_list,leafok_user_online_list_load,user_online_list_prepare",
			  "failed online reload prepare skips publish");
	check_int(publish_online_login_count, -99, "failed online reload publish not called");
}

static void test_pool_reload(USER_LIST *list, USER_ONLINE_LIST *online)
{
	printf("Testing #6: user_list_pool_reload ...\n");
	reset_mocks();
	fake_list = list;
	check_int(user_list_pool_reload(0), 0, "pool reload full list succeeds");
	check_str(calls, "get_new_list,leafok_user_list_load,user_list_prepare,publish_list",
			  "pool reload full list target");

	reset_mocks();
	fake_online = online;
	raw_online_login_count = 71;
	check_int(user_list_pool_reload(1), 0, "pool reload online list succeeds");
	check_str(calls, "get_new_online_list,leafok_user_online_list_load,user_online_list_prepare,publish_online_list",
			  "pool reload online list target");
	check_int(publish_online_login_count, 71, "pool reload online publishes login count");

	reset_mocks();
	fake_online = online;
	raw_online_login_count = 72;
	check_int(user_list_pool_reload(-1), 0, "pool reload truthy flag selects online list");
	check_str(calls, "get_new_online_list,leafok_user_online_list_load,user_online_list_prepare,publish_online_list",
			  "pool reload nonzero selects online list");

	reset_mocks();
	fake_list = list;
	raw_list_rc = -2;
	check_int(user_list_pool_reload(0), -2, "pool reload propagates full list failure");
	check_str(calls, "get_new_list,leafok_user_list_load", "failed pool reload full skips prepare and publish");

	reset_mocks();
	fake_online = online;
	raw_online_rc = -3;
	check_int(user_list_pool_reload(1), -3, "pool reload propagates online list failure");
	check_str(calls, "get_new_online_list,leafok_user_online_list_load",
			  "failed pool reload online skips prepare and publish");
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

	test_dispatch(list, online);
	test_user_list_load(list);
	test_user_list_reload(list);
	test_user_online_list_load(online);
	test_user_online_list_reload(online);
	test_pool_reload(list, online);

	fake_list = NULL;
	fake_online = NULL;
	free(list);
	free(online);

	printf("backend_user_list: %d of %d checks passed\n", check_count - failed_count, check_count);
	return failed_count == 0 ? 0 : 1;
}
