/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * article_store
 *   - headless article write transaction shared by the interactive
 *     post/reply paths and the NNTP bridge (innbbsd)
 *
 * Copyright (C) 2004-2026  Leaflet <leaflet@leafok.com>
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "article_store.h"
#include "bbs.h"
#include "common.h"
#include "database.h"
#include "log.h"
#include "section_list.h"
#include "str_process.h"
#include <stdlib.h>
#include <stdio.h>
#include <string.h>

static int store_run(MYSQL *db, const char *sql, const char *what)
{
	if (mysql_query(db, sql) != 0)
	{
		log_error("%s: %s", what, mysql_error(db));
		return -1;
	}

	return 0;
}

int article_store_write(MYSQL *db, const article_store_req *req, article_store_res *res)
{
	char sql[SQL_BUFFER_LEN];
	char *sql_content = NULL;
	char *username_f = NULL;
	char *nickname_f = NULL;
	char *title_f = NULL;
	char *content_f = NULL;
	char *ip_f = NULL;
	char *msg = NULL;
	char *msg_f = NULL;
	MYSQL_RES *rs = NULL;
	MYSQL_ROW row;
	size_t username_len;
	size_t nickname_len;
	size_t title_len;
	size_t content_len;
	size_t ip_len;
	int content_display_length;
	char dt_expr[64];
	int len_msg;
	int ret = -1;

	if (db == NULL || req == NULL || res == NULL ||
		req->username == NULL || req->nickname == NULL ||
		req->title == NULL || req->content == NULL || req->sub_ip == NULL)
	{
		log_error("NULL pointer error");
		return -1;
	}

	res->aid = 0;
	res->cid = 0;

	username_len = strnlen(req->username, 60);
	nickname_len = strnlen(req->nickname, BBS_nickname_max_len);
	title_len = strnlen(req->title, 512);
	ip_len = strnlen(req->sub_ip, 45);
	content_len = (req->content_len >= 0 ? (size_t)req->content_len : strlen(req->content));

	content_display_length = str_length(req->content, 1);

	if (req->sub_epoch > 0)
	{
		snprintf(dt_expr, sizeof(dt_expr), "FROM_UNIXTIME(%lld)", (long long)req->sub_epoch);
	}
	else
	{
		strcpy(dt_expr, "NOW()");
	}

	username_f = malloc(username_len * 2 + 1);
	nickname_f = malloc(nickname_len * 2 + 1);
	title_f = malloc(title_len * 2 + 1);
	content_f = malloc(content_len * 2 + 1);
	ip_f = malloc(ip_len * 2 + 1);
	sql_content = malloc(SQL_BUFFER_LEN + content_len * 2 + 1);
	if (username_f == NULL || nickname_f == NULL || title_f == NULL ||
		content_f == NULL || ip_f == NULL || sql_content == NULL)
	{
		log_error("malloc() error: OOM");
		goto cleanup;
	}

	db_escape_string(db, username_f, username_len * 2 + 1, req->username, username_len);
	db_escape_string(db, nickname_f, nickname_len * 2 + 1, req->nickname, nickname_len);
	db_escape_string(db, title_f, title_len * 2 + 1, req->title, title_len);
	db_escape_string(db, content_f, content_len * 2 + 1, req->content, content_len);
	db_escape_string(db, ip_f, ip_len * 2 + 1, req->sub_ip, ip_len);

	// Begin transaction
	if (store_run(db, "SET autocommit=0", "SET autocommit=0 error") != 0)
	{
		goto cleanup;
	}
	if (store_run(db, "BEGIN", "Begin transaction error") != 0)
	{
		goto cleanup;
	}

	// Add content
	snprintf(sql_content, SQL_BUFFER_LEN + content_len * 2 + 1,
			 "INSERT INTO bbs_content(AID, content) values(0, '%s')",
			 content_f);

	if (store_run(db, sql_content, "Add article content error") != 0)
	{
		goto cleanup;
	}

	res->cid = (int32_t)mysql_insert_id(db);

	// Add article
	snprintf(sql, sizeof(sql),
			 "INSERT INTO bbs(SID, TID, UID, username, nickname, title, CID, transship, "
			 "sub_dt, sub_ip, reply_note, exp, last_reply_dt, icon, length) "
			 "VALUES(%d, %d, %d, '%s', '%s', '%s', %d, %d, %s, '%s', %d, %d, %s, %d, %d)",
			 req->sid, req->tid, req->uid, username_f, nickname_f, title_f,
			 res->cid, req->transship, dt_expr, ip_f,
			 req->reply_note, req->exp_snapshot, dt_expr, req->icon, content_display_length);

	if (store_run(db, sql, "Add article error") != 0)
	{
		goto cleanup;
	}

	res->aid = (int32_t)mysql_insert_id(db);

	// Update topic article
	if (req->tid != 0)
	{
		snprintf(sql, sizeof(sql),
				 "UPDATE bbs SET reply_count = reply_count + 1, "
				 "last_reply_dt = %s, last_reply_UID=%d, last_reply_username = '%s', "
				 "last_reply_nickname = '%s' WHERE AID = %d",
				 dt_expr, req->uid, username_f, nickname_f, req->tid);

		if (store_run(db, sql, "Update topic article error") != 0)
		{
			goto cleanup;
		}
	}

	// Link content to article
	snprintf(sql, sizeof(sql),
			 "UPDATE bbs_content SET AID = %d WHERE CID = %d",
			 res->aid, res->cid);

	if (store_run(db, sql, "Update content error") != 0)
	{
		goto cleanup;
	}

	// Notify the authors of the topic / article which is replyed.
	if (req->notify != 0 && req->tid != 0)
	{
		msg = malloc(BBS_msg_max_len);
		msg_f = malloc((size_t)BBS_msg_max_len * 2 + 1);
		if (msg == NULL || msg_f == NULL)
		{
			log_error("malloc() error: OOM");
			goto cleanup;
		}

		snprintf(sql, sizeof(sql),
				 "SELECT DISTINCT UID FROM bbs WHERE (AID = %d OR AID = %d) "
				 "AND visible AND reply_note AND UID <> %d",
				 req->parent_tid, req->parent_aid, req->uid);

		if (store_run(db, sql, "Read reply info error") != 0)
		{
			goto cleanup;
		}
		if ((rs = mysql_store_result(db)) == NULL)
		{
			log_error("Get reply info failed");
			goto cleanup;
		}

		while ((row = mysql_fetch_row(rs)))
		{
			len_msg = snprintf(msg, BBS_msg_max_len,
							   "有人回复了您所发表/回复的文章，快来"
							   "[article %d]看看[/article]《%s》吧！\n",
							   res->aid, req->title);
			db_escape_string(db, msg_f, (size_t)BBS_msg_max_len * 2 + 1,
							 msg, (size_t)len_msg);

			snprintf(sql, sizeof(sql),
					 "INSERT INTO bbs_msg(fromUID, toUID, content, send_dt, send_ip) "
					 "VALUES(%d, %d, '%s', NOW(), '%s')",
					 req->sys_id, atoi(row[0]), msg_f, ip_f);

			if (store_run(db, sql, "Insert msg error") != 0)
			{
				goto cleanup;
			}
		}
		mysql_free_result(rs);
		rs = NULL;
	}

	// Add exp
	if (req->exp_delta > 0)
	{
		snprintf(sql, sizeof(sql),
				 "UPDATE user_pubinfo SET exp = exp + %d WHERE UID = %d",
				 req->exp_delta, req->uid);

		if (store_run(db, sql, "Update exp error") != 0)
		{
			goto cleanup;
		}
	}

	// Add log
	snprintf(sql, sizeof(sql),
			 "INSERT INTO bbs_article_op(AID, UID, type, op_dt, op_ip)"
			 "VALUES(%d, %d, 'A', NOW(), '%s')",
			 res->aid, req->uid, ip_f);

	if (store_run(db, sql, "Add log error") != 0)
	{
		goto cleanup;
	}

	// Commit transaction
	if (store_run(db, "COMMIT", "Commit transaction error") != 0)
	{
		goto cleanup;
	}

	ret = 0;

cleanup:
	if (ret != 0)
	{
		mysql_query(db, "ROLLBACK");
		res->aid = 0;
		res->cid = 0;
	}

	// Leave the connection outside a transaction for callers that reuse it (innbbsd). A failure
	// here is logged but does not fail an already-committed article.
	if (mysql_query(db, "SET autocommit=1") != 0)
	{
		log_error("Restore autocommit error: %s", mysql_error(db));
	}

	if (rs != NULL)
	{
		mysql_free_result(rs);
	}
	free(msg);
	free(msg_f);
	free(ip_f);
	free(content_f);
	free(title_f);
	free(nickname_f);
	free(username_f);
	free(sql_content);

	return ret;
}
