/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * test_backend_dispatch
 *   - tester for backend dispatch and feature/content helpers
 *
 * Copyright (C) 2004-2005, 2025-2026  Ling YE <leaflet@leafok.com>
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "backend.h"
#include "backend_leafok_article.h"
#include "backend_leafok_loader.h"
#include "backend_leafok_login.h"
#include "backend_leafok_section.h"
#include "backend_leafok_user_list.h"
#include "backend_phpbb_article.h"
#include "backend_phpbb_loader.h"
#include "backend_phpbb_login.h"
#include "backend_phpbb_section.h"
#include "backend_phpbb_text.h"
#include "backend_phpbb_user_list.h"
#include "bbs.h"
#include "login.h"
#include "log.h"
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int BBS_backend = BBS_backend_leafok;
char BBS_phpbb_worker[BBS_backend_path_max_len];
char BBS_phpbb_root[BBS_backend_path_max_len];
char BBS_phpbb_daemon[BBS_backend_path_max_len];
int BBS_phpbb_batch_limit = BBS_phpbb_batch_limit_default;
int BBS_phpbb_worker_count = BBS_phpbb_worker_count_default;

static char calls[256];
static int call_len = 0;
static int check_count = 0;
static int failed_count = 0;

static int raw_list_rc = 0;
static int raw_online_rc = 0;
static int raw_online_login_count = 0;
static int raw_seen_login_count = -1;
static int prepare_list_rc = 0;
static int prepare_online_rc = 0;
static int publish_list_rc = 0;
static int publish_online_rc = 0;
static int publish_online_login_count = -1;
static USER_LIST *fake_list = NULL;
static USER_ONLINE_LIST *fake_online = NULL;

static void record_call(const char *name);

int log_printf(enum log_level_t log_level, const char *app_file, int app_line, const char *format, ...)
{
	(void)log_level;
	(void)app_file;
	(void)app_line;
	(void)format;
	return 0;
}

int backend_leafok_user_list_load(USER_LIST *p_list)
{
	(void)p_list;
	record_call("leafok_user_list_load");
	return raw_list_rc;
}

int backend_phpbb_user_list_load(USER_LIST *p_list)
{
	(void)p_list;
	record_call("phpbb_user_list_load");
	return raw_list_rc;
}

int backend_leafok_user_online_list_load(USER_ONLINE_LIST *p_online_list, int *p_login_count)
{
	(void)p_online_list;
	record_call("leafok_user_online_list_load");
	if (p_login_count != NULL)
	{
		raw_seen_login_count = *p_login_count;
		*p_login_count = raw_online_login_count;
	}
	return raw_online_rc;
}

int backend_phpbb_user_online_list_load(USER_ONLINE_LIST *p_online_list, int *p_login_count)
{
	(void)p_online_list;
	record_call("phpbb_user_online_list_load");
	if (p_login_count != NULL)
	{
		raw_seen_login_count = *p_login_count;
		*p_login_count = raw_online_login_count;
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
	publish_online_login_count = (p_login_count != NULL ? *p_login_count : -1);
	return publish_online_rc;
}

static void reset_calls(void)
{
	call_len = 0;
	calls[0] = '\0';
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

static void check_str(const char *actual, const char *expected, const char *what)
{
	check_count++;
	if (strcmp(actual, expected) != 0)
	{
		failed_count++;
		printf("FAILED: %s = [%s], expected [%s]\n", what, actual, expected);
	}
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

int backend_leafok_article_content(const ARTICLE *p_article, char *buf, size_t buf_size,
								   int *p_reply_note, int *p_locked, int check_lock)
{
	(void)p_article;
	(void)buf;
	(void)buf_size;
	(void)p_reply_note;
	(void)p_locked;
	(void)check_lock;
	record_call("leafok_article_content");
	return 11;
}

int backend_phpbb_article_content(const ARTICLE *p_article, char *buf, size_t buf_size,
								  int *p_reply_note, int *p_locked, int check_lock)
{
	(void)p_article;
	(void)buf;
	(void)buf_size;
	(void)p_reply_note;
	(void)p_locked;
	(void)check_lock;
	record_call("phpbb_article_content");
	return 12;
}

int backend_leafok_submit_article(const BBS_ARTICLE_SUBMIT_REQ *p_req)
{
	(void)p_req;
	record_call("leafok_submit_article");
	return 21;
}

int backend_phpbb_submit_article(BBS_ARTICLE_SUBMIT_REQ *p_req)
{
	(void)p_req;
	record_call("phpbb_submit_article");
	return 22;
}

int backend_leafok_update_article(const ARTICLE *p_article, ARTICLE *p_article_new,
								  const char *content, int reply_note, char *err, size_t err_len)
{
	(void)p_article;
	(void)p_article_new;
	(void)content;
	(void)reply_note;
	(void)err;
	(void)err_len;
	record_call("leafok_update_article");
	return 31;
}

int backend_phpbb_update_article(const ARTICLE *p_article, ARTICLE *p_article_new,
								 const char *content, int reply_note, char *err, size_t err_len)
{
	(void)p_article;
	(void)p_article_new;
	(void)content;
	(void)reply_note;
	(void)err;
	(void)err_len;
	record_call("phpbb_update_article");
	return 32;
}

int backend_leafok_delete_article(const ARTICLE *p_article, char *err, size_t err_len)
{
	(void)p_article;
	(void)err;
	(void)err_len;
	record_call("leafok_delete_article");
	return 41;
}

int backend_phpbb_delete_article(const ARTICLE *p_article, char *err, size_t err_len)
{
	(void)p_article;
	(void)err;
	(void)err_len;
	record_call("phpbb_delete_article");
	return 42;
}

int backend_leafok_attachment_url(int32_t file_aid, char *buf, size_t buf_size)
{
	(void)file_aid;
	(void)buf;
	(void)buf_size;
	record_call("leafok_attachment_url");
	return 53;
}

int backend_phpbb_attachment_url(int32_t file_aid, char *buf, size_t buf_size)
{
	(void)file_aid;
	(void)buf;
	(void)buf_size;
	record_call("phpbb_attachment_url");
	return 54;
}

int backend_leafok_locate_article_aid(const SECTION_LIST *p_section, const ARTICLE *p_article_cur,
									  int direction, int step, int32_t *p_aid)
{
	(void)p_section;
	(void)p_article_cur;
	(void)direction;
	(void)step;
	(void)p_aid;
	record_call("leafok_locate_article_aid");
	return 51;
}

int backend_phpbb_locate_article_aid(const SECTION_LIST *p_section, const ARTICLE *p_article_cur,
									 int direction, int step, int32_t *p_aid)
{
	(void)p_section;
	(void)p_article_cur;
	(void)direction;
	(void)step;
	(void)p_aid;
	record_call("phpbb_locate_article_aid");
	return 52;
}

int backend_leafok_loader_init(void)
{
	record_call("leafok_loader_init");
	return 61;
}

void backend_leafok_loader_cleanup(void)
{
	record_call("leafok_loader_cleanup");
}

int backend_leafok_loader_load_sections(int update_gen_ex)
{
	record_call("leafok_loader_load_sections");
	return 62 + update_gen_ex;
}

int backend_leafok_loader_initial_sync(void)
{
	record_call("leafok_loader_initial_sync");
	return 63;
}

int backend_leafok_loader_poll(void)
{
	record_call("leafok_loader_poll");
	return 64;
}

int backend_phpbb_loader_init(void)
{
	record_call("phpbb_loader_init");
	return 71;
}

void backend_phpbb_loader_cleanup(void)
{
	record_call("phpbb_loader_cleanup");
}

int backend_phpbb_loader_load_sections(int update_gen_ex)
{
	record_call("phpbb_loader_load_sections");
	return 72 + update_gen_ex;
}

int backend_phpbb_loader_initial_sync(void)
{
	record_call("phpbb_loader_initial_sync");
	return 73;
}

int backend_phpbb_loader_poll(void)
{
	record_call("phpbb_loader_poll");
	return 74;
}

int backend_leafok_login(void)
{
	record_call("leafok_login");
	return 81;
}

int backend_phpbb_login(void)
{
	record_call("phpbb_login");
	return 82;
}

int backend_leafok_session_load(void)
{
	record_call("leafok_session_load");
	return 83;
}

int backend_phpbb_session_load(void)
{
	record_call("phpbb_session_load");
	return 84;
}

int backend_leafok_session_save(void)
{
	record_call("leafok_session_save");
	return 85;
}

int backend_phpbb_session_save(void)
{
	record_call("phpbb_session_save");
	return 86;
}

void backend_leafok_session_cleanup(void)
{
	record_call("leafok_session_cleanup");
}

void backend_phpbb_session_cleanup(void)
{
	record_call("phpbb_session_cleanup");
}

int backend_leafok_update_agreement(void)
{
	record_call("leafok_update_agreement");
	return 87;
}

int backend_phpbb_update_agreement(void)
{
	record_call("phpbb_update_agreement");
	return 88;
}

int backend_leafok_ssh_auth(const char *username, const char *password)
{
	(void)username;
	(void)password;
	record_call("leafok_ssh_auth");
	return 89;
}

int backend_phpbb_ssh_auth(const char *username, const char *password)
{
	(void)username;
	(void)password;
	record_call("phpbb_ssh_auth");
	return 90;
}

void backend_leafok_ssh_cleanup(void)
{
	record_call("leafok_ssh_cleanup");
}

void backend_phpbb_ssh_cleanup(void)
{
	record_call("phpbb_ssh_cleanup");
}

int backend_leafok_user_online_update(const char *action)
{
	(void)action;
	record_call("leafok_user_online_update");
	return 91;
}

int backend_phpbb_user_online_update(const char *action)
{
	(void)action;
	record_call("phpbb_user_online_update");
	return 92;
}

int bbs_backend_phpbb_bbcode_to_lml(const char *src, char *dst, size_t dst_size)
{
	size_t n;

	record_call("phpbb_bbcode_to_lml");
	if (src == NULL || dst == NULL || dst_size == 0)
	{
		return -1;
	}
	n = strlen(src);
	if (n >= dst_size)
	{
		n = dst_size - 1;
	}
	memcpy(dst, src, n);
	dst[n] = '\0';
	return 0;
}

int main(void)
{
	ARTICLE article;
	BBS_ARTICLE_SUBMIT_REQ req;
	char buf[16];
	int reply_note = 0;
	int locked = 0;
	int32_t aid = 0;
	int i;

	memset(&article, 0, sizeof(article));
	memset(&req, 0, sizeof(req));
	memset(&aid, 0, sizeof(aid));

	printf("Testing #1: article dispatch ...\n");
	for (i = 0; i < 2; i++)
	{
		BBS_backend = i;
		reset_calls();
		check_int(bbs_backend_article_content(&article, buf, sizeof(buf), &reply_note, &locked, 1),
				  i == 0 ? 11 : 12, "article_content return");
		check_str(calls, i == 0 ? "leafok_article_content" : "phpbb_article_content", "article_content target");
		reset_calls();
		check_int(bbs_backend_submit_article(&req), i == 0 ? 21 : 22, "submit_article return");
		check_str(calls, i == 0 ? "leafok_submit_article" : "phpbb_submit_article", "submit_article target");
		reset_calls();
		check_int(bbs_backend_update_article(&article, &article, "x", 0, buf, sizeof(buf)),
				  i == 0 ? 31 : 32, "update_article return");
		check_str(calls, i == 0 ? "leafok_update_article" : "phpbb_update_article", "update_article target");
		reset_calls();
		check_int(bbs_backend_delete_article(&article, buf, sizeof(buf)), i == 0 ? 41 : 42, "delete_article return");
		check_str(calls, i == 0 ? "leafok_delete_article" : "phpbb_delete_article", "delete_article target");
		reset_calls();
		check_int(bbs_backend_attachment_url(7, buf, sizeof(buf)), i == 0 ? 53 : 54, "attachment_url return");
		check_str(calls, i == 0 ? "leafok_attachment_url" : "phpbb_attachment_url", "attachment_url target");
		reset_calls();
		check_int(bbs_backend_locate_article_aid(NULL, NULL, 1, 1, &aid), i == 0 ? 51 : 52, "locate return");
		check_str(calls, i == 0 ? "leafok_locate_article_aid" : "phpbb_locate_article_aid", "locate target");
	}

	printf("Testing #2: loader dispatch ...\n");
	for (i = 0; i < 2; i++)
	{
		BBS_backend = i;
		reset_calls();
		check_int(bbs_backend_loader_init(), i == 0 ? 61 : 71, "loader_init return");
		check_str(calls, i == 0 ? "leafok_loader_init" : "phpbb_loader_init", "loader_init target");
		reset_calls();
		bbs_backend_loader_cleanup();
		check_str(calls, i == 0 ? "leafok_loader_cleanup" : "phpbb_loader_cleanup", "loader_cleanup target");
		reset_calls();
		check_int(bbs_backend_loader_load_sections(3), i == 0 ? 65 : 75, "loader_load_sections return");
		check_str(calls, i == 0 ? "leafok_loader_load_sections" : "phpbb_loader_load_sections", "loader_load_sections target");
		reset_calls();
		check_int(bbs_backend_loader_initial_sync(), i == 0 ? 63 : 73, "loader_initial_sync return");
		check_str(calls, i == 0 ? "leafok_loader_initial_sync" : "phpbb_loader_initial_sync", "loader_initial_sync target");
		reset_calls();
		check_int(bbs_backend_loader_poll(), i == 0 ? 64 : 74, "loader_poll return");
		check_str(calls, i == 0 ? "leafok_loader_poll" : "phpbb_loader_poll", "loader_poll target");
	}

	printf("Testing #3: session dispatch ...\n");
	for (i = 0; i < 2; i++)
	{
		BBS_backend = i;
		reset_calls();
		check_int(bbs_backend_login(), i == 0 ? 81 : 82, "login return");
		check_str(calls, i == 0 ? "leafok_login" : "phpbb_login", "login target");
		reset_calls();
		check_int(bbs_backend_session_load(), i == 0 ? 83 : 84, "session_load return");
		check_str(calls, i == 0 ? "leafok_session_load" : "phpbb_session_load", "session_load target");
		reset_calls();
		check_int(bbs_backend_session_save(), i == 0 ? 85 : 86, "session_save return");
		check_str(calls, i == 0 ? "leafok_session_save" : "phpbb_session_save", "session_save target");
		reset_calls();
		bbs_backend_session_cleanup();
		check_str(calls, i == 0 ? "leafok_session_cleanup" : "phpbb_session_cleanup", "session_cleanup target");
		reset_calls();
		check_int(bbs_backend_update_agreement(), i == 0 ? 87 : 88, "update_agreement return");
		check_str(calls, i == 0 ? "leafok_update_agreement" : "phpbb_update_agreement", "update_agreement target");
		reset_calls();
		check_int(bbs_backend_ssh_auth("u", "p"), i == 0 ? 89 : 90, "ssh_auth return");
		check_str(calls, i == 0 ? "leafok_ssh_auth" : "phpbb_ssh_auth", "ssh_auth target");
		reset_calls();
		bbs_backend_ssh_cleanup();
		check_str(calls, i == 0 ? "leafok_ssh_cleanup" : "phpbb_ssh_cleanup", "ssh_cleanup target");
		reset_calls();
		check_int(user_online_update("f1"), i == 0 ? 91 : 92, "online_update return");
		check_str(calls, i == 0 ? "leafok_user_online_update" : "phpbb_user_online_update", "online_update target");
	}

	printf("Testing #4: feature and content conversion ...\n");
	BBS_backend = BBS_backend_leafok;
	check_int(bbs_backend_feature_available(BBS_BACKEND_FEATURE_FAVOR), 1, "leafok favorite available");
	check_int(bbs_backend_feature_available(BBS_BACKEND_FEATURE_USER_ONLINE), 1, "leafok online list available");
	check_int(bbs_backend_feature_available(BBS_BACKEND_FEATURE_USER_LIST), 1, "leafok user list available");
	check_int(bbs_backend_feature_available(BBS_BACKEND_FEATURE_MAIL), 1, "leafok feature available");
	BBS_backend = BBS_backend_phpbb;
	check_int(bbs_backend_feature_available(BBS_BACKEND_FEATURE_FAVOR), 1, "phpbb favorite available");
	check_int(bbs_backend_feature_available(BBS_BACKEND_FEATURE_USER_ONLINE), 1, "phpbb online list available");
	check_int(bbs_backend_feature_available(BBS_BACKEND_FEATURE_USER_LIST), 1, "phpbb user list available");
	check_int(bbs_backend_feature_available(BBS_BACKEND_FEATURE_MAIL), 0, "phpbb feature unavailable");
	check_int(bbs_backend_feature_available(BBS_BACKEND_FEATURE_FRIEND), 0, "phpbb friend unavailable");
	check_int(bbs_backend_feature_available(BBS_BACKEND_FEATURE_USER_SEARCH), 0, "phpbb user search unavailable");
	check_int(bbs_backend_feature_available(BBS_BACKEND_FEATURE_PROFILE_EDIT), 0, "phpbb profile edit unavailable");
	check_int(bbs_backend_feature_available(BBS_BACKEND_FEATURE_EXCERPTION), 0, "phpbb excerption unavailable");
	check_int(bbs_backend_feature_available(BBS_BACKEND_FEATURE_TOP10), 0, "phpbb top10 unavailable");

	memset(buf, 'X', sizeof(buf));
	BBS_backend = BBS_backend_leafok;
	check_int(bbs_backend_content_to_lml("hello", buf, sizeof(buf)), 0, "leafok content copy returns 0");
	check_str(buf, "hello", "leafok content copied");
	buf[0] = '\0';
	check_int(bbs_backend_content_to_lml("0123456789abcdef", buf, sizeof(buf)), 0, "leafok content truncates");
	check_str(buf, "0123456789abcde", "leafok content truncated to buffer");
	check_int(bbs_backend_content_to_lml(NULL, buf, sizeof(buf)), -1, "NULL content rejected");
	check_int(bbs_backend_content_to_lml("x", NULL, sizeof(buf)), -1, "NULL buffer rejected");
	check_int(bbs_backend_content_to_lml("x", buf, 0), -1, "zero buffer rejected");

	BBS_backend = BBS_backend_phpbb;
	reset_calls();
	check_int(bbs_backend_content_to_lml("hi", buf, sizeof(buf)), 0, "phpbb content conversion returns 0");
	check_str(buf, "hi", "phpbb content conversion output");
	check_str(calls, "phpbb_bbcode_to_lml", "phpbb conversion target");

	printf("Testing #5: user list dispatch and common wrappers ...\n");
	fake_list = calloc(1, sizeof(*fake_list));
	fake_online = calloc(1, sizeof(*fake_online));
	if (fake_list == NULL || fake_online == NULL)
	{
		printf("allocation failed\n");
		return 1;
	}
	for (i = 0; i < 2; i++)
	{
		int login_count = 7;

		BBS_backend = i;
		reset_calls();
		raw_list_rc = 5;
		check_int(bbs_backend_user_list_load(fake_list), 5, "raw user list dispatch return");
		check_str(calls, i == 0 ? "leafok_user_list_load" : "phpbb_user_list_load", "raw user list target");
		reset_calls();
		raw_online_rc = 6;
		raw_online_login_count = 33;
		raw_seen_login_count = -1;
		check_int(bbs_backend_user_online_list_load(fake_online, &login_count), 6, "raw online dispatch return");
		check_str(calls, i == 0 ? "leafok_user_online_list_load" : "phpbb_user_online_list_load", "raw online target");
		check_int(login_count, 33, "raw online login count forwarded");
	}

	BBS_backend = BBS_backend_leafok;
	raw_list_rc = 0;
	prepare_list_rc = 0;
	reset_calls();
	check_int(user_list_load(fake_list), 0, "common user list load succeeds");
	check_str(calls, "leafok_user_list_load,user_list_prepare", "common user list load order");
	raw_list_rc = -2;
	prepare_list_rc = 0;
	reset_calls();
	check_int(user_list_load(fake_list), -2, "raw user list failure propagates");
	check_str(calls, "leafok_user_list_load", "raw failure skips prepare");
	raw_list_rc = 4;
	reset_calls();
	check_int(user_list_load(fake_list), -1, "positive raw user list failure maps to -1");
	raw_list_rc = 0;
	prepare_list_rc = -1;
	reset_calls();
	check_int(user_list_load(fake_list), -2, "prepare failure maps to -2");
	check_str(calls, "leafok_user_list_load,user_list_prepare", "prepare failure after raw load");

	prepare_list_rc = 0;
	raw_list_rc = 0;
	publish_list_rc = 0;
	fake_list = NULL;
	reset_calls();
	check_int(user_list_reload(), -1, "reload without shadow list fails");
	check_str(calls, "get_new_list", "reload without shadow skips load");
	fake_list = calloc(1, sizeof(*fake_list));
	if (fake_list == NULL)
	{
		printf("allocation failed\n");
		return 1;
	}
	reset_calls();
	check_int(user_list_reload(), 0, "common user list reload succeeds");
	check_str(calls, "get_new_list,leafok_user_list_load,user_list_prepare,publish_list", "common user list reload order");
	raw_list_rc = -2;
	reset_calls();
	check_int(user_list_reload(), -2, "common user list reload propagates load failure");
	check_str(calls, "get_new_list,leafok_user_list_load", "failed reload skips prepare and publish");
	raw_list_rc = 0;

	{
		int login_count = 99;

		raw_online_rc = 0;
		raw_online_login_count = 55;
		raw_seen_login_count = -1;
		prepare_online_rc = 0;
		reset_calls();
		check_int(user_online_list_load(fake_online, &login_count), 0, "common online list load succeeds");
		check_str(calls, "leafok_user_online_list_load,user_online_list_prepare", "common online load order");
		check_int(raw_seen_login_count, 0, "online load clears login count before backend call");
		check_int(login_count, 55, "online load publishes backend login count");
		raw_online_rc = -2;
		reset_calls();
		check_int(user_online_list_load(fake_online, &login_count), -2, "raw online failure propagates");
		check_str(calls, "leafok_user_online_list_load", "raw online failure skips prepare");
		raw_online_rc = 0;
		prepare_online_rc = -1;
		reset_calls();
		check_int(user_online_list_load(fake_online, &login_count), -2, "online prepare failure maps to -2");
		check_int(user_online_list_load(fake_online, NULL), -2, "online load allows NULL login pointer");
	}

	prepare_online_rc = 0;
	raw_online_rc = 0;
	raw_online_login_count = 66;
	publish_online_rc = 0;
	publish_online_login_count = -1;
	fake_online = NULL;
	reset_calls();
	check_int(user_online_list_reload(), -1, "online reload without shadow list fails");
	check_str(calls, "get_new_online_list", "online reload without shadow skips load");
	fake_online = calloc(1, sizeof(*fake_online));
	if (fake_online == NULL)
	{
		printf("allocation failed\n");
		return 1;
	}
	reset_calls();
	check_int(user_online_list_reload(), 0, "common online list reload succeeds");
	check_str(calls, "get_new_online_list,leafok_user_online_list_load,user_online_list_prepare,publish_online_list",
			  "common online list reload order");
	check_int(publish_online_login_count, 66, "online reload publishes login count");
	raw_online_rc = -2;
	reset_calls();
	check_int(user_online_list_reload(), -2, "common online reload propagates load failure");
	check_str(calls, "get_new_online_list,leafok_user_online_list_load", "failed online reload skips publish");
	raw_online_rc = 0;

	reset_calls();
	check_int(user_list_pool_reload(0), 0, "pool reload full list succeeds");
	check_str(calls, "get_new_list,leafok_user_list_load,user_list_prepare,publish_list", "pool reload full target");
	reset_calls();
	check_int(user_list_pool_reload(1), 0, "pool reload online list succeeds");
	check_str(calls, "get_new_online_list,leafok_user_online_list_load,user_online_list_prepare,publish_online_list",
			  "pool reload online target");

	free(fake_list);
	free(fake_online);
	fake_list = NULL;
	fake_online = NULL;

	printf("backend_dispatch: %d of %d checks passed\n", check_count - failed_count, check_count);
	return failed_count == 0 ? 0 : 1;
}
