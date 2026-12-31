/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * test_backend_phpbb_article
 *   - tester for phpBB article backend wrappers
 *
 * Copyright (C) 2004-2005, 2025-2027  Ling YE <leaflet@leafok.com>
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "backend_phpbb_article.h"
#include "backend_phpbb_client.h"
#include "backend_phpbb_text.h"
#include "bbs.h"
#include "common.h"
#include "log.h"
#include "user_priv.h"
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct bbs_backend_phpbb
{
	int dummy;
};

static struct bbs_backend_phpbb fake_backend;
BBS_user_priv BBS_priv;
char hostaddr_client[IP_ADDR_LEN];

static int check_count = 0;
static int failed_count = 0;
static int shared_null = 0;
static int last_uid = -1;
static int64_t last_post_id = -1;
static int64_t last_reply_to = -1;
static int32_t last_forum_id = -1;
static int last_sign_id = -99;
static int last_reply_note = -99;
static char last_subject[256];
static char last_message[256];
static char last_reason[256];
static char last_client_ip[64];
static int call_count = 0;

static int fetch_rc = 0;
static char fetch_err[128];
static char fetch_content[256];
static char last_fetch_content[256];
static int fetch_uses_null = 0;
static int fetch_reply_note = 0;
static int text_rc = 0;
static int write_rc = 0;
static char write_err[128];
static int64_t write_post_id = 777;
static int board_url_rc = 0;
static char board_url_err[128];
static char board_url_value[256];
static int board_url_calls = 0;

static void reset_state(void)
{
	shared_null = 0;
	last_uid = -1;
	last_post_id = -1;
	last_reply_to = -1;
	last_forum_id = -1;
	last_sign_id = -99;
	last_reply_note = -99;
	last_subject[0] = '\0';
	last_message[0] = '\0';
	last_reason[0] = '\0';
	last_client_ip[0] = '\0';
	call_count = 0;
	fetch_rc = 0;
	fetch_err[0] = '\0';
	strncpy(fetch_content, "stored", sizeof(fetch_content) - 1);
	last_fetch_content[0] = '\0';
	fetch_uses_null = 0;
	fetch_reply_note = 0;
	text_rc = 0;
	write_rc = 0;
	write_err[0] = '\0';
	write_post_id = 777;
	board_url_rc = 0;
	board_url_err[0] = '\0';
	snprintf(board_url_value, sizeof(board_url_value), "%s", "https://bbs.example.test/phpbb");
	board_url_calls = 0;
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
	return shared_null ? NULL : &fake_backend;
}

int bbs_backend_phpbb_fetch(BBS_BACKEND_PHPBB *backend, int64_t post_id,
							BBS_BACKEND_POST *post, char *err, size_t err_len)
{
	(void)backend;
	call_count++;
	last_post_id = post_id;
	memset(post, 0, sizeof(*post));
	post->post_id = post_id;
	if (fetch_rc != 0)
	{
		snprintf(err, err_len, "%s", fetch_err);
		return fetch_rc;
	}
	snprintf(last_fetch_content, sizeof(last_fetch_content), "%s", fetch_content);
	post->reply_note = fetch_reply_note;
	post->content = fetch_uses_null ? NULL : strdup(fetch_content);
	return 0;
}

int bbs_backend_phpbb_post_text_to_bbcode(const char *src, char *dst, size_t dst_size)
{
	call_count++;
	snprintf(last_message, sizeof(last_message), "%s", src != NULL ? src : "(null)");
	if (text_rc != 0)
	{
		return text_rc;
	}
	snprintf(dst, dst_size, "BBC[%s]", src != NULL ? src : "");
	return 0;
}

int bbs_backend_phpbb_board_url(BBS_BACKEND_PHPBB *backend, char *url, size_t url_len,
								char *err, size_t err_len)
{
	(void)backend;
	board_url_calls++;
	if (url == NULL || url_len == 0)
	{
		return -1;
	}
	url[0] = '\0';
	if (board_url_rc != 0)
	{
		snprintf(err, err_len, "%s", board_url_err);
		return board_url_rc;
	}
	snprintf(url, url_len, "%s", board_url_value);
	return 0;
}

int bbs_backend_phpbb_reply_post(BBS_BACKEND_PHPBB *backend, int32_t uid, int64_t post_id,
								 const char *subject, const char *message,
								 int sign_id, int reply_note, const char *client_ip,
								 BBS_BACKEND_REPLY *reply, char *err, size_t err_len)
{
	(void)backend;
	call_count++;
	last_uid = uid;
	last_reply_to = post_id;
	last_forum_id = -1;
	last_sign_id = sign_id;
	last_reply_note = reply_note;
	snprintf(last_subject, sizeof(last_subject), "%s", subject);
	snprintf(last_message, sizeof(last_message), "%s", message);
	snprintf(last_client_ip, sizeof(last_client_ip), "%s", client_ip);
	memset(reply, 0, sizeof(*reply));
	if (write_rc != 0)
	{
		snprintf(err, err_len, "%s", write_err);
		return write_rc;
	}
	reply->post_id = write_post_id;
	return 0;
}

int bbs_backend_phpbb_post(BBS_BACKEND_PHPBB *backend, int32_t uid, int32_t forum_id,
						   const char *subject, const char *message,
						   int sign_id, int reply_note, const char *client_ip,
						   BBS_BACKEND_REPLY *reply, char *err, size_t err_len)
{
	(void)backend;
	call_count++;
	last_uid = uid;
	last_forum_id = forum_id;
	last_sign_id = sign_id;
	last_reply_note = reply_note;
	snprintf(last_subject, sizeof(last_subject), "%s", subject);
	snprintf(last_message, sizeof(last_message), "%s", message);
	snprintf(last_client_ip, sizeof(last_client_ip), "%s", client_ip);
	memset(reply, 0, sizeof(*reply));
	if (write_rc != 0)
	{
		snprintf(err, err_len, "%s", write_err);
		return write_rc;
	}
	reply->post_id = write_post_id;
	return 0;
}

int bbs_backend_phpbb_edit(BBS_BACKEND_PHPBB *backend, int32_t uid, int64_t post_id,
						   const char *subject, const char *message,
						   int reply_note, const char *client_ip,
						   BBS_BACKEND_REPLY *reply, char *err, size_t err_len)
{
	(void)backend;
	call_count++;
	last_uid = uid;
	last_post_id = post_id;
	last_reply_note = reply_note;
	snprintf(last_subject, sizeof(last_subject), "%s", subject);
	snprintf(last_message, sizeof(last_message), "%s", message);
	snprintf(last_client_ip, sizeof(last_client_ip), "%s", client_ip);
	memset(reply, 0, sizeof(*reply));
	if (write_rc != 0)
	{
		snprintf(err, err_len, "%s", write_err);
		return write_rc;
	}
	reply->post_id = write_post_id;
	return 0;
}

int bbs_backend_phpbb_delete(BBS_BACKEND_PHPBB *backend, int32_t uid, int64_t post_id,
							 const char *reason, const char *client_ip,
							 BBS_BACKEND_REPLY *reply, char *err, size_t err_len)
{
	(void)backend;
	call_count++;
	last_uid = uid;
	last_post_id = post_id;
	snprintf(last_reason, sizeof(last_reason), "%s", reason);
	snprintf(last_client_ip, sizeof(last_client_ip), "%s", client_ip);
	memset(reply, 0, sizeof(*reply));
	if (write_rc != 0)
	{
		snprintf(err, err_len, "%s", write_err);
		return write_rc;
	}
	reply->post_id = write_post_id;
	return 0;
}

int main(void)
{
	ARTICLE article;
	ARTICLE article_new;
	SECTION_LIST section;
	BBS_ARTICLE_SUBMIT_REQ req;
	char buf[256];
	char err[128];
	int reply_note;
	int locked;

	memset(&article, 0, sizeof(article));
	memset(&article_new, 0, sizeof(article_new));
	memset(&section, 0, sizeof(section));
	memset(&req, 0, sizeof(req));
	BBS_priv.uid = 42;
	strncpy(hostaddr_client, "10.1.2.3", sizeof(hostaddr_client) - 1);

	printf("Testing #1: article content ...\n");
	reset_state();
	strncpy(buf, "keep", sizeof(buf) - 1);
	reply_note = 5;
	locked = 7;
	check_int(backend_phpbb_article_content(NULL, buf, sizeof(buf), &reply_note, &locked, 0), -1, "NULL article rejected");
	check_int(backend_phpbb_article_content(&article, NULL, sizeof(buf), NULL, NULL, 0), -1, "NULL buffer rejected");
	check_int(backend_phpbb_article_content(&article, buf, 0, NULL, NULL, 0), -1, "zero buffer rejected");
	check_int(call_count, 0, "argument errors do not call the backend");

	strncpy(buf, "keep", sizeof(buf) - 1);
	reply_note = 5;
	locked = 7;
	article.lock = 1;
	check_int(backend_phpbb_article_content(&article, buf, sizeof(buf), &reply_note, &locked, 1), 0, "locked article returns 0");
	check_str(buf, "", "locked article clears output");
	check_int(reply_note, 0, "locked article clears reply_note");
	check_int(locked, 1, "locked article reports locked");
	check_int(call_count, 0, "locked article skips fetch");

	reset_state();
	article.lock = 1;
	check_int(backend_phpbb_article_content(&article, buf, sizeof(buf), &reply_note, &locked, 0), 0, "lock ignored when not checking");
	check_str(buf, "BBC[stored]", "fetched content is converted");
	check_int(last_post_id, 0, "article aid passed to fetch");
	check_int(locked, 0, "lock output reset when lock ignored");

	reset_state();
	article.lock = 0;
	check_int(backend_phpbb_article_content(&article, buf, sizeof(buf), NULL, NULL, 1), 0, "NULL optional outputs accepted");
	check_str(buf, "BBC[stored]", "content loaded with optional outputs NULL");

	reset_state();
	fetch_reply_note = 1;
	reply_note = 0;
	check_int(backend_phpbb_article_content(&article, buf, sizeof(buf), &reply_note, &locked, 0), 0, "reply note fetched");
	check_int(reply_note, 1, "fetched reply note parsed");

	reset_state();
	shared_null = 1;
	check_int(backend_phpbb_article_content(&article, buf, sizeof(buf), NULL, NULL, 0), -1, "missing shared backend rejected");

	reset_state();
	fetch_rc = -1;
	strncpy(fetch_err, "fetch failed", sizeof(fetch_err) - 1);
	check_int(backend_phpbb_article_content(&article, buf, sizeof(buf), NULL, NULL, 0), -1, "fetch failure propagates");
	check_str(buf, "", "fetch failure leaves output empty");

	reset_state();
	fetch_uses_null = 1;
	check_int(backend_phpbb_article_content(&article, buf, sizeof(buf), NULL, NULL, 0), 0, "NULL fetched content treated as empty");
	check_str(buf, "BBC[]", "NULL fetched content converts empty string");

	reset_state();
	text_rc = -1;
	check_int(backend_phpbb_article_content(&article, buf, sizeof(buf), NULL, NULL, 0), -1, "text conversion failure propagates");

	printf("Testing #2: submit article ...\n");
	reset_state();
	check_int(backend_phpbb_submit_article(NULL), BBS_BACKEND_RESULT_ERROR, "NULL request rejected");
	section.sid = 2;
	req.p_section = &section;
	check_int(backend_phpbb_submit_article(&req), BBS_BACKEND_RESULT_ERROR, "NULL article_new rejected");
	req.p_article_new = &article_new;
	check_int(backend_phpbb_submit_article(&req), BBS_BACKEND_RESULT_ERROR, "NULL title rejected");
	req.title = "Title";
	check_int(backend_phpbb_submit_article(&req), BBS_BACKEND_RESULT_ERROR, "NULL content rejected");
	req.content = "Body";
	check_int(call_count, 0, "invalid requests do not call the backend");

	reset_state();
	strncpy(req.error, "old error", sizeof(req.error) - 1);
	req.sign_id = 2;
	req.reply_note = 1;
	check_int(backend_phpbb_submit_article(&req), BBS_BACKEND_RESULT_OK, "new topic succeeds");
	check_str(req.error, "", "previous error cleared on success");
	check_int(article_new.aid, 777, "new article aid populated");
	check_int(last_uid, 42, "current uid passed for new topic");
	check_int(last_forum_id, 2, "section sid passed as forum id");
	check_int(last_sign_id, 2, "sign id passed for new topic");
	check_int(last_reply_note, 1, "reply note passed for new topic");
	check_str(last_subject, "Title", "subject passed for new topic");
	check_str(last_message, "Body", "message passed for new topic");
	check_str(last_client_ip, "10.1.2.3", "client ip passed for new topic");

	reset_state();
	article.aid = 55;
	article.tid = 10;
	req.p_reply_to = &article;
	req.sign_id = 1;
	req.reply_note = 0;
	article_new.aid = 0;
	check_int(backend_phpbb_submit_article(&req), BBS_BACKEND_RESULT_OK, "reply succeeds");
	check_int(last_reply_to, 55, "reply targets p_reply_to aid");
	check_int(last_forum_id, -1, "reply does not pass forum id");
	check_int(last_sign_id, 1, "sign id passed for reply");
	check_int(last_reply_note, 0, "reply note passed for reply");
	check_int(article_new.aid, 777, "reply article aid populated");

	reset_state();
	req.p_reply_to = NULL;
	shared_null = 1;
	strncpy(req.error, "old", sizeof(req.error) - 1);
	check_int(backend_phpbb_submit_article(&req), BBS_BACKEND_RESULT_ERROR, "missing backend fails submit");
	check_str(req.error, "backend create failed", "backend create failure reported");

	reset_state();
	write_rc = -1;
	strncpy(write_err, "post denied", sizeof(write_err) - 1);
	article_new.aid = 123;
	check_int(backend_phpbb_submit_article(&req), BBS_BACKEND_RESULT_ERROR, "post failure returns error");
	check_str(req.error, "post denied", "post error copied into request");
	check_int(article_new.aid, 123, "aid untouched on post failure");

	printf("Testing #3: update article ...\n");
	reset_state();
	req.p_reply_to = NULL;
	check_int(backend_phpbb_update_article(NULL, &article_new, "x", 0, err, sizeof(err)), BBS_BACKEND_RESULT_ERROR, "NULL article rejected");
	check_int(backend_phpbb_update_article(&article, &article_new, NULL, 0, err, sizeof(err)), BBS_BACKEND_RESULT_ERROR, "NULL content rejected");
	article.lock = 1;
	check_int(backend_phpbb_update_article(&article, &article_new, "x", 0, err, sizeof(err)), BBS_BACKEND_RESULT_REFUSED, "locked article refused");
	check_int(call_count, 0, "refused update does not call backend");

	reset_state();
	article.lock = 0;
	article.aid = 88;
	strncpy(article.title, "Old title", sizeof(article.title) - 1);
	check_int(backend_phpbb_update_article(&article, &article_new, "New body", 3, err, sizeof(err)), BBS_BACKEND_RESULT_OK, "update succeeds");
	check_int(last_uid, 42, "current uid passed for update");
	check_int(last_post_id, 88, "article aid passed for update");
	check_int(last_reply_note, 3, "reply note passed for update");
	check_str(last_subject, "Old title", "article title passed for update");
	check_str(last_message, "New body", "new content passed for update");
	check_str(last_client_ip, "10.1.2.3", "client ip passed for update");

	reset_state();
	shared_null = 1;
	check_int(backend_phpbb_update_article(&article, &article_new, "x", 0, err, sizeof(err)), BBS_BACKEND_RESULT_ERROR, "missing backend fails update");

	reset_state();
	write_rc = -1;
	strncpy(write_err, "edit denied", sizeof(write_err) - 1);
	check_int(backend_phpbb_update_article(&article, &article_new, "x", 0, err, sizeof(err)), BBS_BACKEND_RESULT_ERROR, "edit failure returns error");
	check_str(err, "edit denied", "edit error propagated");

	printf("Testing #4: attachment url ...\n");
	reset_state();
	check_int(backend_phpbb_attachment_url(501, NULL, 64), -1, "NULL url buffer rejected");
	check_int(backend_phpbb_attachment_url(501, buf, 0), -1, "zero url buffer rejected");
	check_int(board_url_calls, 0, "invalid url arguments skip backend");

	reset_state();
	strncpy(buf, "keep", sizeof(buf) - 1);
	check_int(backend_phpbb_attachment_url(501, buf, sizeof(buf)), 0, "attachment url succeeds");
	check_str(buf, "https://bbs.example.test/phpbb/download/file.php?id=501", "phpBB attachment url built");
	check_int(board_url_calls, 1, "board url fetched");

	reset_state();
	shared_null = 1;
	check_int(backend_phpbb_attachment_url(501, buf, sizeof(buf)), -1, "missing backend fails attachment url");
	check_str(buf, "", "missing backend clears url");

	reset_state();
	board_url_rc = -1;
	strncpy(board_url_err, "board url failed", sizeof(board_url_err) - 1);
	check_int(backend_phpbb_attachment_url(501, buf, sizeof(buf)), -1, "board url failure propagates");
	check_str(buf, "", "board url failure clears url");

	reset_state();
	check_int(backend_phpbb_attachment_url(501, buf, 16), -1, "short url buffer rejected");
	check_str(buf, "", "short url buffer clears output");

	printf("Testing #5: delete article ...\n");
	reset_state();
	check_int(backend_phpbb_delete_article(NULL, err, sizeof(err)), BBS_BACKEND_RESULT_ERROR, "NULL article rejected");
	check_int(call_count, 0, "invalid delete does not call backend");

	reset_state();
	article.aid = 99;
	check_int(backend_phpbb_delete_article(&article, err, sizeof(err)), BBS_BACKEND_RESULT_OK, "delete succeeds");
	check_int(last_uid, 42, "current uid passed for delete");
	check_int(last_post_id, 99, "article aid passed for delete");
	check_str(last_reason, "", "empty delete reason passed");
	check_str(last_client_ip, "10.1.2.3", "client ip passed for delete");

	reset_state();
	shared_null = 1;
	check_int(backend_phpbb_delete_article(&article, err, sizeof(err)), BBS_BACKEND_RESULT_ERROR, "missing backend fails delete");

	reset_state();
	write_rc = -1;
	strncpy(write_err, "delete denied", sizeof(write_err) - 1);
	check_int(backend_phpbb_delete_article(&article, err, sizeof(err)), BBS_BACKEND_RESULT_ERROR, "delete failure returns error");
	check_str(err, "delete denied", "delete error propagated");

	printf("backend_phpbb_article: %d of %d checks passed\n", check_count - failed_count, check_count);
	return failed_count == 0 ? 0 : 1;
}
