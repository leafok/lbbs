/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * test_backend_leafok_article
 *   - tester for leafok_bbs article backend wrappers
 *
 * Copyright (C) 2004-2005, 2025-2027  Ling YE <leaflet@leafok.com>
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "backend.h"
#include "backend_leafok_article.h"
#include "article_store.h"
#include "bbs.h"
#include "common.h"
#include "database.h"
#include "log.h"
#include "str_process.h"
#include "user_priv.h"
#include <mysql.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "fake_mysql.h"

#define mysql_query fake_mysql_query
#define mysql_store_result fake_mysql_store_result
#define mysql_use_result fake_mysql_use_result
#define mysql_fetch_row fake_mysql_fetch_row
#define mysql_free_result fake_mysql_free_result
#define mysql_close fake_mysql_close
#define mysql_error fake_mysql_error
#define mysql_insert_id fake_mysql_insert_id

#include <backend_leafok_article.c>

BBS_user_priv BBS_priv;
char BBS_server[BBS_server_max_len + 1] = "bbs.example.test";
int BBS_sys_id;
char BBS_username[BBS_username_max_len + 1];
char BBS_nickname[BBS_nickname_max_len + 1];
int BBS_user_exp;
char hostaddr_client[IP_ADDR_LEN];

static int check_count = 0;
static int failed_count = 0;
static int log_count = 0;
static int db_open_calls = 0;
static int db_open_null = 0;
static int store_write_calls = 0;
static int store_write_rc = 0;
static int store_write_aid = 501;
static int store_write_cid = 601;
static int getpriv_rc = 0;
static int getpriv_calls = 0;
static int getpriv_last_sid = -1;
static int str_length_calls = 0;
static int str_length_skip = -1;
static int str_length_ret = 0;
static int tz_calls = 0;
static char last_tz[32];

static article_store_req last_req;
static char last_username[64];
static char last_nickname[64];
static char last_title[256];
static char last_content[256];
static char last_sub_ip[64];

static void reset_state_common(void);

static void reset_state(void)
{
	fake_mysql_reset();
	reset_state_common();
}

static void reset_state_common(void)
{
	log_count = 0;
	db_open_calls = 0;
	db_open_null = 0;
	store_write_calls = 0;
	store_write_rc = 0;
	store_write_aid = 501;
	store_write_cid = 601;
	getpriv_rc = 0;
	getpriv_calls = 0;
	getpriv_last_sid = -1;
	str_length_calls = 0;
	str_length_skip = -1;
	str_length_ret = 0;
	tz_calls = 0;
	last_tz[0] = '\0';
	memset(&last_req, 0, sizeof(last_req));
	last_username[0] = '\0';
	last_nickname[0] = '\0';
	last_title[0] = '\0';
	last_content[0] = '\0';
	last_sub_ip[0] = '\0';
	memset(&BBS_priv, 0, sizeof(BBS_priv));
	BBS_priv.uid = 42;
	BBS_sys_id = 7;
	strncpy(BBS_username, "alice", sizeof(BBS_username) - 1);
	strncpy(BBS_nickname, "Alice", sizeof(BBS_nickname) - 1);
	BBS_user_exp = 100;
	strncpy(hostaddr_client, "10.1.2.3", sizeof(hostaddr_client) - 1);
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

int getpriv(BBS_user_priv *p_priv, int sid, int *p_is_favor)
{
	(void)p_priv;
	getpriv_calls++;
	getpriv_last_sid = sid;
	if (p_is_favor != NULL)
	{
		*p_is_favor = 0;
	}
	return getpriv_rc;
}

int str_length(const char *str, int skip_ctrl_seq)
{
	(void)str;
	str_length_calls++;
	str_length_skip = skip_ctrl_seq;
	return str_length_ret;
}

int str_tz_colon(const char *tz, char *out, size_t out_len)
{
	tz_calls++;
	snprintf(last_tz, sizeof(last_tz), "%s", tz != NULL ? tz : "");
	snprintf(out, out_len, "TESTTZ");
	return 0;
}

int article_store_write(MYSQL *db, const article_store_req *req, article_store_res *res)
{
	(void)db;
	store_write_calls++;
	if (store_write_rc != 0)
	{
		return store_write_rc;
	}
	last_req = *req;
	snprintf(last_username, sizeof(last_username), "%s", req->username != NULL ? req->username : "");
	snprintf(last_nickname, sizeof(last_nickname), "%s", req->nickname != NULL ? req->nickname : "");
	snprintf(last_title, sizeof(last_title), "%s", req->title != NULL ? req->title : "");
	snprintf(last_content, sizeof(last_content), "%s", req->content != NULL ? req->content : "");
	snprintf(last_sub_ip, sizeof(last_sub_ip), "%s", req->sub_ip != NULL ? req->sub_ip : "");
	last_req.username = last_username;
	last_req.nickname = last_nickname;
	last_req.title = last_title;
	last_req.content = last_content;
	last_req.sub_ip = last_sub_ip;
	res->aid = store_write_aid;
	res->cid = store_write_cid;
	return 0;
}

static void init_article(ARTICLE *p_article, int32_t aid, int32_t tid, int32_t uid)
{
	memset(p_article, 0, sizeof(*p_article));
	p_article->aid = aid;
	p_article->tid = tid;
	p_article->uid = uid;
	p_article->visible = 1;
	strncpy(p_article->title, "Old title", sizeof(p_article->title) - 1);
}

static void test_article_content(void)
{
	ARTICLE article;
	char buf[16];
	int reply_note;
	int locked;

	init_article(&article, 10, 0, 2);

	printf("Testing #1: article_content ...\n");
	reset_state();
	check_int(backend_leafok_article_content(NULL, buf, sizeof(buf), &reply_note, &locked, 1), -1, "NULL article rejected");
	check_int(backend_leafok_article_content(&article, NULL, sizeof(buf), &reply_note, &locked, 1), -1, "NULL buffer rejected");
	check_int(backend_leafok_article_content(&article, buf, 0, &reply_note, &locked, 1), -1, "zero buffer rejected");
	check_int(db_open_calls, 0, "argument errors skip db_open");

	reset_state();
	db_open_null = 1;
	strncpy(buf, "keep", sizeof(buf) - 1);
	reply_note = 5;
	locked = 7;
	check_int(backend_leafok_article_content(&article, buf, sizeof(buf), &reply_note, &locked, 1), -1, "db_open failure returns -1");
	check_str(buf, "", "db_open failure clears buffer");
	check_int(reply_note, 0, "db_open failure clears reply_note");
	check_int(locked, 0, "db_open failure clears locked");

	reset_state();
	fake_mysql_push_fail();
	check_int(backend_leafok_article_content(&article, buf, sizeof(buf), &reply_note, &locked, 1), -1, "lock query failure returns -1");
	check_query_has(0, "SELECT `lock` FROM bbs WHERE AID = 10", "root lock query uses aid");
	check_int(fake_mysql.close_count, 1, "lock query failure closes db");

	reset_state();
	fake_mysql_push_null();
	check_int(backend_leafok_article_content(&article, buf, sizeof(buf), &reply_note, &locked, 1), -1, "lock result NULL returns -1");

	reset_state();
	{
		FAKE_MYSQL_RESULT *res = fake_mysql_push_result(1);
		fake_mysql_result_row(res, "1");
	}
	check_int(backend_leafok_article_content(&article, buf, sizeof(buf), &reply_note, &locked, 1), 0, "locked article returns 0");
	check_str(buf, "", "locked article returns empty content");
	check_int(reply_note, 0, "locked article leaves reply_note 0");
	check_int(locked, 1, "locked article sets locked");
	check_int(fake_mysql.query_count, 1, "locked article skips content query");
	check_int(fake_mysql.free_count, 1, "locked article frees status result");

	reset_state();
	init_article(&article, 10, 5, 2);
	{
		FAKE_MYSQL_RESULT *res = fake_mysql_push_result(1);
		fake_mysql_result_row(res, "0");
	}
	{
		FAKE_MYSQL_RESULT *res = fake_mysql_push_result(2);
		fake_mysql_result_row(res, "hello", "7");
	}
	check_int(backend_leafok_article_content(&article, buf, sizeof(buf), &reply_note, &locked, 1), 0, "unlocked reply returns 0");
	check_query_has(0, "SELECT `lock` FROM bbs WHERE AID = 5", "reply lock query uses tid");
	check_query_has(1, "WHERE bbs.AID = 10", "content query uses aid");
	check_str(buf, "hello", "content copied");
	check_int(reply_note, 7, "reply_note copied");
	check_int(locked, 0, "unlocked article leaves locked 0");

	reset_state();
	fake_mysql_push_fail();
	check_int(backend_leafok_article_content(&article, buf, sizeof(buf), &reply_note, &locked, 0), -1, "content query failure returns -1");
	check_int(fake_mysql.query_count, 1, "check_lock=0 issues only content query");
	check_str(buf, "", "content query failure leaves buffer empty");

	reset_state();
	fake_mysql_push_null();
	check_int(backend_leafok_article_content(&article, buf, sizeof(buf), &reply_note, &locked, 0), -1, "content result NULL returns -1");

	reset_state();
	fake_mysql_push_empty();
	check_int(backend_leafok_article_content(&article, buf, sizeof(buf), &reply_note, &locked, 0), -1, "missing content row returns -1");
	check_str(buf, "", "missing content row leaves buffer empty");

	reset_state();
	{
		FAKE_MYSQL_RESULT *res = fake_mysql_push_result(2);
		fake_mysql_result_row(res, (const char *)NULL, (const char *)NULL);
	}
	check_int(backend_leafok_article_content(&article, buf, sizeof(buf), &reply_note, &locked, 0), 0, "NULL cells accepted");
	check_str(buf, "", "NULL content cell becomes empty");
	check_int(reply_note, 0, "NULL reply_note cell becomes 0");

	reset_state();
	{
		FAKE_MYSQL_RESULT *res = fake_mysql_push_result(2);
		fake_mysql_result_row(res, "abcdef", "3");
	}
	check_int(backend_leafok_article_content(&article, buf, 5, &reply_note, &locked, 0), 0, "short buffer returns 0");
	check_str(buf, "abcd", "content truncated to buffer size");
	check_int(reply_note, 3, "reply_note loaded with short buffer");

	reset_state();
	{
		FAKE_MYSQL_RESULT *res = fake_mysql_push_result(2);
		fake_mysql_result_row(res, "only", "1");
	}
	check_int(backend_leafok_article_content(&article, buf, sizeof(buf), NULL, NULL, 0), 0, "optional outputs NULL accepted");
	check_str(buf, "only", "content loaded with NULL optional outputs");
}

static void test_submit_article(void)
{
	SECTION_LIST section;
	ARTICLE reply_to;
	ARTICLE article_new;
	BBS_ARTICLE_SUBMIT_REQ req;
	FAKE_MYSQL_RESULT *res;

	memset(&section, 0, sizeof(section));
	section.sid = 3;
	init_article(&reply_to, 55, 0, 2);
	init_article(&article_new, 0, 0, 0);
	memset(&req, 0, sizeof(req));
	req.p_section = &section;
	req.p_article_new = &article_new;
	req.title = "Title";
	req.content = "Body";

	printf("Testing #2: submit_article ...\n");
	reset_state();
	check_int(backend_leafok_submit_article(NULL), -1, "NULL request rejected");
	req.p_section = NULL;
	check_int(backend_leafok_submit_article(&req), -1, "NULL section rejected");
	req.p_section = &section;
	req.title = NULL;
	check_int(backend_leafok_submit_article(&req), -1, "NULL title rejected");
	req.title = "Title";
	req.content = NULL;
	check_int(backend_leafok_submit_article(&req), -1, "NULL content rejected");
	req.content = "Body";
	req.p_article_new = NULL;
	check_int(backend_leafok_submit_article(&req), -1, "NULL article_new rejected");
	req.p_article_new = &article_new;
	check_int(db_open_calls, 0, "invalid submit skips db_open");

	reset_state();
	db_open_null = 1;
	check_int(backend_leafok_submit_article(&req), -1, "db_open failure returns -1");
	check_int(store_write_calls, 0, "db_open failure skips store write");

	reset_state();
	req.sign_id = 0;
	req.transship = 1;
	req.reply_note = 1;
	req.p_reply_to = NULL;
	getpriv_rc = 0;
	check_int(backend_leafok_submit_article(&req), BBS_BACKEND_RESULT_OK, "new topic succeeds");
	check_int(store_write_calls, 1, "new topic writes article");
	check_int(last_req.sid, 3, "new topic sid");
	check_int(last_req.tid, 0, "new topic tid");
	check_int(last_req.parent_tid, 0, "new topic parent_tid");
	check_int(last_req.parent_aid, 0, "new topic parent_aid");
	check_int(last_req.uid, 42, "new topic uid");
	check_int(last_req.sys_id, 7, "new topic sys_id");
	check_int(last_req.content_len, 4, "new topic content_len");
	check_int(last_req.transship, 1, "new topic transship");
	check_int(last_req.notify, 0, "new topic notify");
	check_int(last_req.reply_note, 1, "new topic reply_note");
	check_int(last_req.exp_snapshot, 100, "new topic exp_snapshot");
	check_int(last_req.icon, 1, "new topic icon");
	check_int(last_req.exp_delta, 0, "no S_GETEXP yields zero exp delta");
	check_int(last_req.sub_epoch, 0, "new topic sub_epoch default");
	check_str(last_username, "alice", "new topic username");
	check_str(last_nickname, "Alice", "new topic nickname");
	check_str(last_title, "Title", "new topic title");
	check_str(last_content, "Body", "new topic content");
	check_str(last_sub_ip, "10.1.2.3", "new topic sub_ip");
	check_int(article_new.aid, 501, "article_new aid set");
	check_int(article_new.cid, 601, "article_new cid set");
	check_int(getpriv_calls, 1, "new topic checks priv once");
	check_int(getpriv_last_sid, 3, "priv checked for request section");

	reset_state();
	getpriv_rc = S_GETEXP;
	req.transship = 0;
	req.reply_note = 0;
	check_int(backend_leafok_submit_article(&req), BBS_BACKEND_RESULT_OK, "new normal topic succeeds");
	check_int(last_req.exp_delta, 15, "new topic exp delta 15");

	reset_state();
	getpriv_rc = S_GETEXP;
	req.transship = 1;
	check_int(backend_leafok_submit_article(&req), BBS_BACKEND_RESULT_OK, "new transship topic succeeds");
	check_int(last_req.exp_delta, 5, "transship exp delta 5");

	reset_state();
	req.transship = 0;
	req.reply_note = 0;
	req.p_reply_to = &reply_to;
	req.sign_id = 0;
	getpriv_rc = S_GETEXP;
	check_int(backend_leafok_submit_article(&req), BBS_BACKEND_RESULT_OK, "reply to root succeeds");
	check_int(last_req.tid, 55, "reply to root tid uses aid");
	check_int(last_req.parent_tid, 0, "reply to root parent_tid");
	check_int(last_req.parent_aid, 55, "reply to root parent_aid");
	check_int(last_req.transship, 0, "reply transship forced 0");
	check_int(last_req.notify, 1, "reply notify set");
	check_int(last_req.exp_delta, 3, "reply exp delta 3");

	reset_state();
	reply_to.tid = 55;
	reply_to.aid = 66;
	req.p_reply_to = &reply_to;
	getpriv_rc = S_GETEXP;
	check_int(backend_leafok_submit_article(&req), BBS_BACKEND_RESULT_OK, "reply to reply succeeds");
	check_int(last_req.tid, 55, "nested reply tid uses topic root");
	check_int(last_req.parent_tid, 55, "nested reply parent_tid");
	check_int(last_req.parent_aid, 66, "nested reply parent_aid");
	check_int(last_req.notify, 1, "nested reply notify");

	reset_state();
	req.p_reply_to = NULL;
	req.sign_id = 2;
	req.content = "--signed--";
	res = fake_mysql_push_result(1);
	fake_mysql_result_row(res, "SIGN");
	check_int(backend_leafok_submit_article(&req), BBS_BACKEND_RESULT_OK, "signed submit succeeds");
	check_query_has(0, "SELECT sign_2 AS sign FROM user_pubinfo WHERE UID = 42", "sign query");
	check_str(last_content, "--signed--\n\n--\nSIGN\n", "sign appended to content");
	check_int(last_req.content_len, (long)strlen("--signed--\n\n--\nSIGN\n"), "signed content_len");
	check_int(store_write_calls, 1, "signed submit writes once");

	reset_state();
	req.sign_id = 1;
	req.content = "Body";
	res = fake_mysql_push_result(1);
	fake_mysql_result_row(res, (const char *)NULL);
	check_int(backend_leafok_submit_article(&req), BBS_BACKEND_RESULT_OK, "NULL sign cell succeeds");
	check_str(last_content, "Body", "NULL sign not appended");

	reset_state();
	res = fake_mysql_push_result(1);
	fake_mysql_result_row(res, "ONLY");
	check_int(backend_leafok_submit_article(&req), BBS_BACKEND_RESULT_OK, "sign-only result succeeds");
	check_str(last_content, "Body\n\n--\nONLY\n", "single sign row appended");

	reset_state();
	req.sign_id = 2;
	fake_mysql_push_fail();
	check_int(backend_leafok_submit_article(&req), -1, "sign query failure returns -1");
	check_int(store_write_calls, 0, "sign query failure skips store write");
	check_any_query_has("SELECT sign_2 AS sign", "sign failure queried sign");

	reset_state();
	fake_mysql_push_null();
	check_int(backend_leafok_submit_article(&req), -1, "sign result NULL returns -1");
	check_int(store_write_calls, 0, "sign result NULL skips store write");

	reset_state();
	fake_mysql_push_empty();
	check_int(backend_leafok_submit_article(&req), BBS_BACKEND_RESULT_OK, "empty sign result succeeds");
	check_str(last_content, "Body", "empty sign result leaves content unchanged");

	reset_state();
	req.sign_id = 0;
	store_write_rc = -1;
	article_new.aid = 123;
	article_new.cid = 456;
	check_int(backend_leafok_submit_article(&req), -1, "store write failure returns -1");
	check_int(article_new.aid, 123, "article_new aid untouched on store failure");
	check_int(article_new.cid, 456, "article_new cid untouched on store failure");
	check_int(fake_mysql.close_count, 1, "store failure still closes db");
}

static void test_update_article(void)
{
	ARTICLE article;
	ARTICLE article_new;
	char err[64];

	init_article(&article, 10, 0, 2);

	printf("Testing #3: update_article ...\n");
	reset_state();
	memset(&article_new, 0, sizeof(article_new));
	check_int(backend_leafok_update_article(NULL, &article_new, "New body", 1, err, sizeof(err)), BBS_BACKEND_RESULT_ERROR, "NULL article rejected");
	check_int(backend_leafok_update_article(&article, NULL, "New body", 1, err, sizeof(err)), BBS_BACKEND_RESULT_ERROR, "NULL new article rejected");
	check_int(backend_leafok_update_article(&article, &article_new, NULL, 1, err, sizeof(err)), BBS_BACKEND_RESULT_ERROR, "NULL content rejected");
	check_int(db_open_calls, 0, "invalid update skips db_open");

	reset_state();
	db_open_null = 1;
	article_new.cid = 0;
	check_int(backend_leafok_update_article(&article, &article_new, "New body", 1, err, sizeof(err)), BBS_BACKEND_RESULT_ERROR, "db_open failure returns error");
	check_int(article_new.cid, 0, "db_open failure leaves cid");

	reset_state();
	fake_mysql_push_fail();
	check_int(backend_leafok_update_article(&article, &article_new, "New body", 1, err, sizeof(err)), BBS_BACKEND_RESULT_ERROR, "autocommit failure returns error");
	check_int(fake_mysql.query_count, 1, "autocommit failure stops queries");
	check_int(fake_mysql.close_count, 1, "autocommit failure closes db");

	reset_state();
	fake_mysql_push_ok(0);
	fake_mysql_push_fail();
	check_int(backend_leafok_update_article(&article, &article_new, "New body", 1, err, sizeof(err)), BBS_BACKEND_RESULT_ERROR, "BEGIN failure returns error");
	check_query_has(0, "SET autocommit=0", "update disables autocommit");
	check_query_has(1, "BEGIN", "update begins transaction");
	check_int(fake_mysql.query_count, 2, "BEGIN failure stops queries");

	reset_state();
	fake_mysql_push_ok(0);
	fake_mysql_push_ok(0);
	fake_mysql_push_fail();
	check_int(backend_leafok_update_article(&article, &article_new, "New body", 1, err, sizeof(err)), BBS_BACKEND_RESULT_ERROR, "content insert failure returns error");
	check_query_has(2, "INSERT INTO bbs_content(AID, content)", "content insert issued");
	check_int(article_new.cid, 0, "failed insert leaves cid");

	reset_state();
	article_new.cid = 0;
	fake_mysql_push_ok(0);
	fake_mysql_push_ok(0);
	fake_mysql_push_ok(777);
	fake_mysql_push_fail();
	check_int(backend_leafok_update_article(&article, &article_new, "New body", 1, err, sizeof(err)), BBS_BACKEND_RESULT_ERROR, "bbs update failure returns error");
	check_int(article_new.cid, 777, "cid captured before bbs update");
	check_query_has(3, "UPDATE bbs SET CID = 777", "bbs update uses inserted cid");

	reset_state();
	article_new.cid = 0;
	fake_mysql_push_ok(0);
	fake_mysql_push_ok(0);
	fake_mysql_push_ok(777);
	fake_mysql_push_ok(0);
	fake_mysql_push_fail();
	check_int(backend_leafok_update_article(&article, &article_new, "New body", 1, err, sizeof(err)), BBS_BACKEND_RESULT_ERROR, "op log failure returns error");
	check_query_has(4, "INSERT INTO bbs_article_op", "op log insert issued");

	reset_state();
	article_new.cid = 0;
	fake_mysql_push_ok(0);
	fake_mysql_push_ok(0);
	fake_mysql_push_ok(777);
	fake_mysql_push_ok(0);
	fake_mysql_push_ok(0);
	fake_mysql_push_fail();
	check_int(backend_leafok_update_article(&article, &article_new, "New body", 1, err, sizeof(err)), BBS_BACKEND_RESULT_ERROR, "commit failure returns error");
	check_query_has(5, "COMMIT", "commit attempted");

	reset_state();
	article_new.cid = 0;
	str_length_ret = 123;
	fake_mysql_push_ok(0);
	fake_mysql_push_ok(0);
	fake_mysql_push_ok(777);
	fake_mysql_push_ok(0);
	fake_mysql_push_ok(0);
	fake_mysql_push_ok(0);
	check_int(backend_leafok_update_article(&article, &article_new, "It's ok", 2, err, sizeof(err)), BBS_BACKEND_RESULT_OK, "update succeeds");
	check_int(article_new.cid, 777, "update sets new cid");
	check_int(fake_mysql.query_count, 6, "update success query count");
	check_int(str_length_calls, 1, "display length computed once");
	check_int(str_length_skip, 1, "display length skips control sequences");
	check_int(tz_calls, 1, "timezone formatted once");
	check_query_has(0, "SET autocommit=0", "update autocommit query");
	check_query_has(1, "BEGIN", "update begin query");
	check_query_has(2, "INSERT INTO bbs_content(AID, content) values(10, 'It\\'s ok", "update escapes content");
	check_any_query_has("修改本文", "update appends modify banner");
	check_any_query_has("(UTC TESTTZ)", "update banner uses formatted timezone");
	check_query_has(3, "UPDATE bbs SET CID = 777, length = 123, reply_note = 2, excerption = 0 WHERE AID = 10", "update bbs query");
	check_query_has(4, "INSERT INTO bbs_article_op(AID, UID, type, op_dt, op_ip) VALUES(10, 42, 'M', NOW(), '10.1.2.3')", "update op log query");
	check_query_has(5, "COMMIT", "update commits");
	check_int(fake_mysql.close_count, 1, "update closes db");
}

static void push_delete_prefix(const char *visible, const char *excerption)
{
	FAKE_MYSQL_RESULT *res;

	fake_mysql_push_ok(0);
	fake_mysql_push_ok(0);
	res = fake_mysql_push_result(2);
	fake_mysql_result_row(res, visible, excerption);
}

static void push_delete_success_self_root(void)
{
	push_delete_prefix("1", "0");
	fake_mysql_push_ok(0);
	fake_mysql_push_ok(0);
	fake_mysql_push_ok(0);
	fake_mysql_push_ok(0);
}

static void test_delete_article(void)
{
	ARTICLE article;
	char err[64];

	printf("Testing #4: delete_article ...\n");
	reset_state();
	check_int(backend_leafok_delete_article(NULL, err, sizeof(err)), BBS_BACKEND_RESULT_ERROR, "NULL article rejected");
	check_int(db_open_calls, 0, "invalid delete skips db_open");

	reset_state();
	init_article(&article, 10, 0, 42);
	db_open_null = 1;
	check_int(backend_leafok_delete_article(&article, err, sizeof(err)), BBS_BACKEND_RESULT_ERROR, "db_open failure returns error");

	reset_state();
	fake_mysql_push_fail();
	check_int(backend_leafok_delete_article(&article, err, sizeof(err)), BBS_BACKEND_RESULT_ERROR, "begin failure returns error");
	check_query_has(0, "SET autocommit=0", "delete disables autocommit");
	check_any_query_has("ROLLBACK", "begin failure rolls back");
	check_any_query_has("SET autocommit=1", "begin failure restores autocommit");
	check_int(fake_mysql.close_count, 1, "begin failure closes db");

	reset_state();
	fake_mysql_push_ok(0);
	fake_mysql_push_ok(0);
	fake_mysql_push_fail();
	check_int(backend_leafok_delete_article(&article, err, sizeof(err)), BBS_BACKEND_RESULT_ERROR, "status query failure returns error");
	check_query_has(2, "SELECT visible, excerption FROM bbs WHERE AID = 10 FOR UPDATE", "status query");
	check_any_query_has("ROLLBACK", "status query failure rolls back");

	reset_state();
	fake_mysql_push_ok(0);
	fake_mysql_push_ok(0);
	fake_mysql_push_null();
	check_int(backend_leafok_delete_article(&article, err, sizeof(err)), BBS_BACKEND_RESULT_ERROR, "status result NULL returns error");

	reset_state();
	push_delete_prefix("0", "0");
	check_int(backend_leafok_delete_article(&article, err, sizeof(err)), BBS_BACKEND_RESULT_REFUSED, "invisible article refused");
	check_no_query_has("UPDATE bbs SET visible", "invisible article not updated");
	check_any_query_has("ROLLBACK", "invisible refusal rolls back");

	reset_state();
	push_delete_prefix("1", "1");
	check_int(backend_leafok_delete_article(&article, err, sizeof(err)), BBS_BACKEND_DELETE_EXCERPTION, "excerption article returns special result");
	check_no_query_has("UPDATE bbs SET visible", "excerption article not updated");
	check_any_query_has("ROLLBACK", "excerption refusal rolls back");

	reset_state();
	article.uid = 42;
	article.tid = 0;
	article.aid = 10;
	push_delete_success_self_root();
	check_int(backend_leafok_delete_article(&article, err, sizeof(err)), BBS_BACKEND_RESULT_OK, "self root delete succeeds");
	check_query_has(3, "UPDATE bbs SET visible = 0, reply_count = 0, m_del = 0 WHERE (AID = 10 OR TID = 10) AND visible", "self root bbs update");
	check_query_has(4, "UPDATE user_pubinfo SET exp = exp + -20 WHERE UID = 42", "self root exp penalty");
	check_query_has(5, "INSERT INTO bbs_article_op(AID, UID, type, op_dt, op_ip) VALUES(10, 42, 'D', NOW(), '10.1.2.3')", "self root op type D");
	check_no_query_has("INSERT INTO bbs_msg", "self delete sends no message");
	check_no_query_has("reply_count = reply_count - 1", "root delete has no reply_count decrement");
	check_query_has(6, "COMMIT", "self root commits");
	check_query_has(7, "SET autocommit=1", "self root restores autocommit");
	check_no_query_has("ROLLBACK", "self root does not roll back");

	reset_state();
	article.uid = 42;
	article.tid = 55;
	article.aid = 66;
	push_delete_prefix("1", "0");
	fake_mysql_push_ok(0);
	fake_mysql_push_ok(0);
	fake_mysql_push_ok(0);
	fake_mysql_push_ok(0);
	fake_mysql_push_ok(0);
	fake_mysql_push_ok(0);
	check_int(backend_leafok_delete_article(&article, err, sizeof(err)), BBS_BACKEND_RESULT_OK, "self reply delete succeeds");
	check_query_has(3, "UPDATE bbs SET visible = 0, reply_count = 0, m_del = 0 WHERE (AID = 66 OR TID = 66) AND visible", "self reply bbs update");
	check_query_has(4, "UPDATE user_pubinfo SET exp = exp + -5 WHERE UID = 42", "self reply exp penalty");
	check_query_has(5, "INSERT INTO bbs_article_op(AID, UID, type, op_dt, op_ip) VALUES(66, 42, 'D', NOW(), '10.1.2.3')", "self reply op type D");
	check_query_has(6, "UPDATE bbs SET reply_count = reply_count - 1 WHERE AID = 55", "self reply decrements root reply_count");
	check_query_has(7, "COMMIT", "self reply commits");
	check_query_has(8, "SET autocommit=1", "self reply restores autocommit");

	reset_state();
	article.uid = 99;
	article.tid = 0;
	article.aid = 10;
	push_delete_prefix("1", "0");
	fake_mysql_push_ok(0);
	fake_mysql_push_ok(0);
	fake_mysql_push_ok(0);
	fake_mysql_push_ok(0);
	fake_mysql_push_ok(0);
	fake_mysql_push_ok(0);
	check_int(backend_leafok_delete_article(&article, err, sizeof(err)), BBS_BACKEND_RESULT_OK, "moderator root delete succeeds");
	check_query_has(3, "UPDATE bbs SET visible = 0, reply_count = 0, m_del = 1 WHERE (AID = 10 OR TID = 10) AND visible", "moderator delete sets m_del 1");
	check_query_has(4, "UPDATE user_pubinfo SET exp = exp + -50 WHERE UID = 42", "moderator root exp penalty");
	check_query_has(5, "INSERT INTO bbs_msg(fromUID, toUID, subject, content, type, send_dt, send_ip)", "moderator sends bbs_msg");
	check_query_has(5, "VALUES(7, 99, '',", "moderator message recipients");
	check_query_has(5, "[article 10]10[/url]", "moderator message article link");
	check_query_has(5, "[user 42]alice[/user]", "moderator message operator");
	check_query_has(5, "'sysop', NOW(), '10.1.2.3'", "moderator message metadata");
	check_query_has(6, "INSERT INTO bbs_article_op(AID, UID, type, op_dt, op_ip) VALUES(10, 42, 'X', NOW(), '10.1.2.3')", "moderator op type X");
	check_query_has(7, "COMMIT", "moderator commits");
	check_query_has(8, "SET autocommit=1", "moderator restores autocommit");

	reset_state();
	article.uid = 99;
	article.tid = 55;
	article.aid = 66;
	push_delete_prefix("1", "0");
	fake_mysql_push_ok(0);
	fake_mysql_push_ok(0);
	fake_mysql_push_ok(0);
	fake_mysql_push_ok(0);
	fake_mysql_push_ok(0);
	fake_mysql_push_ok(0);
	fake_mysql_push_ok(0);
	check_int(backend_leafok_delete_article(&article, err, sizeof(err)), BBS_BACKEND_RESULT_OK, "moderator reply delete succeeds");
	check_query_has(4, "UPDATE user_pubinfo SET exp = exp + -15 WHERE UID = 42", "moderator reply exp penalty");
	check_query_has(7, "UPDATE bbs SET reply_count = reply_count - 1 WHERE AID = 55", "moderator reply decrements root reply_count");
	check_query_has(8, "COMMIT", "moderator reply commits");

	reset_state();
	article.uid = 42;
	article.tid = 0;
	article.aid = 10;
	push_delete_prefix("1", "0");
	fake_mysql_push_fail();
	check_int(backend_leafok_delete_article(&article, err, sizeof(err)), BBS_BACKEND_RESULT_ERROR, "bbs update failure returns error");
	check_any_query_has("ROLLBACK", "bbs update failure rolls back");
	check_no_query_has("INSERT INTO bbs_article_op", "bbs update failure skips op log");
	check_any_query_has("SET autocommit=1", "bbs update failure restores autocommit");

	reset_state();
	push_delete_prefix("1", "0");
	fake_mysql_push_ok(0);
	fake_mysql_push_fail();
	check_int(backend_leafok_delete_article(&article, err, sizeof(err)), BBS_BACKEND_RESULT_ERROR, "exp update failure returns error");
	check_any_query_has("ROLLBACK", "exp update failure rolls back");
	check_no_query_has("INSERT INTO bbs_article_op", "exp update failure skips op log");

	reset_state();
	article.uid = 99;
	article.tid = 0;
	article.aid = 10;
	push_delete_prefix("1", "0");
	fake_mysql_push_ok(0);
	fake_mysql_push_ok(0);
	fake_mysql_push_fail();
	check_int(backend_leafok_delete_article(&article, err, sizeof(err)), BBS_BACKEND_RESULT_ERROR, "message insert failure returns error");
	check_any_query_has("ROLLBACK", "message insert failure rolls back");
	check_no_query_has("INSERT INTO bbs_article_op", "message insert failure skips op log");

	reset_state();
	article.uid = 42;
	article.tid = 0;
	article.aid = 10;
	push_delete_prefix("1", "0");
	fake_mysql_push_ok(0);
	fake_mysql_push_ok(0);
	fake_mysql_push_fail();
	check_int(backend_leafok_delete_article(&article, err, sizeof(err)), BBS_BACKEND_RESULT_ERROR, "op log failure returns error");
	check_any_query_has("ROLLBACK", "op log failure rolls back");

	reset_state();
	article.uid = 42;
	article.tid = 55;
	article.aid = 66;
	push_delete_prefix("1", "0");
	fake_mysql_push_ok(0);
	fake_mysql_push_ok(0);
	fake_mysql_push_ok(0);
	fake_mysql_push_fail();
	check_int(backend_leafok_delete_article(&article, err, sizeof(err)), BBS_BACKEND_RESULT_ERROR, "reply_count update failure returns error");
	check_any_query_has("ROLLBACK", "reply_count update failure rolls back");

	reset_state();
	article.uid = 42;
	article.tid = 0;
	article.aid = 10;
	push_delete_prefix("1", "0");
	fake_mysql_push_ok(0);
	fake_mysql_push_ok(0);
	fake_mysql_push_ok(0);
	fake_mysql_push_fail();
	check_int(backend_leafok_delete_article(&article, err, sizeof(err)), BBS_BACKEND_RESULT_ERROR, "commit failure returns error");
	check_query_has(6, "COMMIT", "commit attempted before failure");
	check_any_query_has("ROLLBACK", "commit failure rolls back");
	check_any_query_has("SET autocommit=1", "commit failure restores autocommit");
}

static void test_attachment_url(void)
{
	char url[256];
	char small[8];

	printf("Testing #5: attachment_url ...\n");
	strncpy(BBS_server, "bbs.example.test", sizeof(BBS_server) - 1);
	check_int(backend_leafok_attachment_url(123, NULL, sizeof(url)), -1, "NULL url buffer rejected");
	check_int(backend_leafok_attachment_url(123, url, 0), -1, "zero url buffer rejected");

	url[0] = '\0';
	check_int(backend_leafok_attachment_url(123, url, sizeof(url)), 0, "leafok attachment url succeeds");
	check_str(url, "https://bbs.example.test/bbs/dl_file.php?aid=123", "leafok attachment url built");

	strncpy(BBS_server, "bbs2.example.test", sizeof(BBS_server) - 1);
	check_int(backend_leafok_attachment_url(456, url, sizeof(url)), 0, "leafok attachment url uses current server");
	check_str(url, "https://bbs2.example.test/bbs/dl_file.php?aid=456", "leafok attachment url updates");

	small[0] = 'X';
	check_int(backend_leafok_attachment_url(123, small, sizeof(small)), -1, "short url buffer rejected");
	check_str(small, "", "short url buffer cleared");
}

int main(void)
{
	test_article_content();
	test_submit_article();
	test_update_article();
	test_delete_article();
	test_attachment_url();

	printf("backend_leafok_article: %d of %d checks passed\n", check_count - failed_count, check_count);
	return failed_count == 0 ? 0 : 1;
}
