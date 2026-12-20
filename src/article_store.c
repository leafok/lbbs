/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * article_store
 *   - headless article write transaction shared by the interactive
 *     post/reply paths and the NNTP bridge (innbbsd)
 *
 * Copyright (C) 2004-2005, 2025-2026  Ling YE <leaflet@leafok.com>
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
	static const char content_sql[] =
		"INSERT INTO bbs_content(AID, content) VALUES(0, ?)";
	static const char article_now_sql[] =
		"INSERT INTO bbs(SID, TID, UID, username, nickname, title, CID, transship, "
		"sub_dt, sub_ip, reply_note, exp, last_reply_dt, icon, length) "
		"VALUES(?, ?, ?, ?, ?, ?, ?, ?, NOW(), ?, ?, ?, NOW(), ?, ?)";
	static const char article_epoch_sql[] =
		"INSERT INTO bbs(SID, TID, UID, username, nickname, title, CID, transship, "
		"sub_dt, sub_ip, reply_note, exp, last_reply_dt, icon, length) "
		"VALUES(?, ?, ?, ?, ?, ?, ?, ?, FROM_UNIXTIME(?), ?, ?, ?, FROM_UNIXTIME(?), ?, ?)";
	static const char topic_now_sql[] =
		"UPDATE bbs SET reply_count = reply_count + 1, last_reply_dt = NOW(), "
		"last_reply_UID = ?, last_reply_username = ?, last_reply_nickname = ? WHERE AID = ?";
	static const char topic_epoch_sql[] =
		"UPDATE bbs SET reply_count = reply_count + 1, last_reply_dt = FROM_UNIXTIME(?), "
		"last_reply_UID = ?, last_reply_username = ?, last_reply_nickname = ? WHERE AID = ?";
	static const char link_content_sql[] =
		"UPDATE bbs_content SET AID = ? WHERE CID = ?";
	static const char reply_uids_sql[] =
		"SELECT DISTINCT UID FROM bbs WHERE (AID = ? OR AID = ?) "
		"AND visible AND reply_note AND UID <> ?";
	static const char msg_insert_sql[] =
		"INSERT INTO bbs_msg(type, fromUID, toUID, subject, content, send_dt, send_ip) "
		"VALUES('reply', ?, ?, '', ?, NOW(), ?)";
	static const char exp_update_sql[] =
		"UPDATE user_pubinfo SET exp = exp + ? WHERE UID = ?";
	static const char op_insert_sql[] =
		"INSERT INTO bbs_article_op(AID, UID, type, op_dt, op_ip) "
		"VALUES(?, ?, 'A', NOW(), ?)";
	char *msg = NULL;
	int *notify_uids = NULL;
	size_t notify_count = 0;
	size_t notify_cap = 0;
	MYSQL_STMT *stmt;
	MYSQL_BIND params[20];
	MYSQL_BIND msg_params[4];
	MYSQL_BIND result[1];
	size_t username_len;
	size_t nickname_len;
	size_t title_len;
	size_t content_len;
	size_t ip_len;
	unsigned long msg_len;
	int content_display_length;
	int sid_val;
	int tid_val;
	int uid_val;
	int cid_val;
	int aid_val;
	int transship_val;
	int reply_note_val;
	int exp_snapshot_val;
	int icon_val;
	int parent_tid_val;
	int parent_aid_val;
	int sys_id_val;
	int exp_delta_val;
	int to_uid_view = 0;
	long long epoch_val = 0;
	db_stmt_null_t uid_is_null = false;
	int fetch_rc;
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

	username_len = str_utf8_prefix(req->username, ARTICLE_STORE_USERNAME_MAX_LEN);
	nickname_len = str_utf8_prefix(req->nickname, ARTICLE_STORE_NICKNAME_MAX_LEN);
	title_len = str_utf8_prefix(req->title, ARTICLE_STORE_TITLE_MAX_LEN);
	ip_len = strnlen(req->sub_ip, ARTICLE_STORE_IP_MAX_LEN);
	content_len = (req->content_len >= 0 ? (size_t)req->content_len : strlen(req->content));

	content_display_length = str_length(req->content, 1);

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
	stmt = db_stmt_get(db, content_sql);
	if (stmt == NULL)
	{
		goto cleanup;
	}
	db_stmt_bind_text(&params[0], req->content, (unsigned long)content_len);
	if (mysql_stmt_bind_param(stmt, params) != 0 ||
		db_stmt_execute(stmt, "Add article content error") != 0)
	{
		goto cleanup;
	}

	cid_val = (int)mysql_stmt_insert_id(stmt);
	res->cid = (int32_t)cid_val;

	// Add article
	stmt = db_stmt_get(db, (req->sub_epoch > 0 ? article_epoch_sql : article_now_sql));
	if (stmt == NULL)
	{
		goto cleanup;
	}
	sid_val = (int)req->sid;
	tid_val = (int)req->tid;
	uid_val = (int)req->uid;
	transship_val = (int)req->transship;
	reply_note_val = (int)req->reply_note;
	exp_snapshot_val = (int)req->exp_snapshot;
	icon_val = (int)req->icon;
	db_stmt_bind_int(&params[0], &sid_val);
	db_stmt_bind_int(&params[1], &tid_val);
	db_stmt_bind_int(&params[2], &uid_val);
	db_stmt_bind_text(&params[3], req->username, (unsigned long)username_len);
	db_stmt_bind_text(&params[4], req->nickname, (unsigned long)nickname_len);
	db_stmt_bind_text(&params[5], req->title, (unsigned long)title_len);
	db_stmt_bind_int(&params[6], &cid_val);
	db_stmt_bind_int(&params[7], &transship_val);
	if (req->sub_epoch > 0)
	{
		epoch_val = (long long)req->sub_epoch;
		db_stmt_bind_llong(&params[8], &epoch_val);
		db_stmt_bind_text(&params[9], req->sub_ip, (unsigned long)ip_len);
		db_stmt_bind_int(&params[10], &reply_note_val);
		db_stmt_bind_int(&params[11], &exp_snapshot_val);
		db_stmt_bind_llong(&params[12], &epoch_val);
		db_stmt_bind_int(&params[13], &icon_val);
		db_stmt_bind_int(&params[14], &content_display_length);
	}
	else
	{
		db_stmt_bind_text(&params[8], req->sub_ip, (unsigned long)ip_len);
		db_stmt_bind_int(&params[9], &reply_note_val);
		db_stmt_bind_int(&params[10], &exp_snapshot_val);
		db_stmt_bind_int(&params[11], &icon_val);
		db_stmt_bind_int(&params[12], &content_display_length);
	}
	if (mysql_stmt_bind_param(stmt, params) != 0 ||
		db_stmt_execute(stmt, "Add article error") != 0)
	{
		goto cleanup;
	}

	aid_val = (int)mysql_stmt_insert_id(stmt);
	res->aid = (int32_t)aid_val;

	// Update topic article
	if (req->tid != 0)
	{
		stmt = db_stmt_get(db, (req->sub_epoch > 0 ? topic_epoch_sql : topic_now_sql));
		if (stmt == NULL)
		{
			goto cleanup;
		}
		tid_val = (int)req->tid;
		uid_val = (int)req->uid;
		if (req->sub_epoch > 0)
		{
			epoch_val = (long long)req->sub_epoch;
			db_stmt_bind_llong(&params[0], &epoch_val);
			db_stmt_bind_int(&params[1], &uid_val);
			db_stmt_bind_text(&params[2], req->username, (unsigned long)username_len);
			db_stmt_bind_text(&params[3], req->nickname, (unsigned long)nickname_len);
			db_stmt_bind_int(&params[4], &tid_val);
		}
		else
		{
			db_stmt_bind_int(&params[0], &uid_val);
			db_stmt_bind_text(&params[1], req->username, (unsigned long)username_len);
			db_stmt_bind_text(&params[2], req->nickname, (unsigned long)nickname_len);
			db_stmt_bind_int(&params[3], &tid_val);
		}
		if (mysql_stmt_bind_param(stmt, params) != 0 ||
			db_stmt_execute(stmt, "Update topic article error") != 0)
		{
			goto cleanup;
		}
	}

	// Link content to article
	stmt = db_stmt_get(db, link_content_sql);
	if (stmt == NULL)
	{
		goto cleanup;
	}
	aid_val = (int)res->aid;
	cid_val = (int)res->cid;
	db_stmt_bind_int(&params[0], &aid_val);
	db_stmt_bind_int(&params[1], &cid_val);
	if (mysql_stmt_bind_param(stmt, params) != 0 ||
		db_stmt_execute(stmt, "Update content error") != 0)
	{
		goto cleanup;
	}

	// Notify the authors of the topic / article which is replyed.
	if (req->notify != 0 && req->tid != 0)
	{
		msg = malloc(BBS_msg_max_len);
		if (msg == NULL)
		{
			log_error("malloc() error: OOM");
			goto cleanup;
		}

		stmt = db_stmt_get(db, reply_uids_sql);
		if (stmt == NULL)
		{
			goto cleanup;
		}
		parent_tid_val = (int)req->parent_tid;
		parent_aid_val = (int)req->parent_aid;
		uid_val = (int)req->uid;
		db_stmt_bind_int(&params[0], &parent_tid_val);
		db_stmt_bind_int(&params[1], &parent_aid_val);
		db_stmt_bind_int(&params[2], &uid_val);
		if (mysql_stmt_bind_param(stmt, params) != 0 ||
			db_stmt_execute(stmt, "Read reply info error") != 0)
		{
			goto cleanup;
		}
		db_stmt_bind_result_int(&result[0], &to_uid_view, &uid_is_null);
		if (mysql_stmt_bind_result(stmt, result) != 0 || mysql_stmt_store_result(stmt) != 0)
		{
			log_error("Get reply info failed");
			goto cleanup;
		}
		while ((fetch_rc = mysql_stmt_fetch(stmt)) == 0)
		{
			if (uid_is_null)
			{
				continue;
			}
			if (notify_count == notify_cap)
			{
				size_t new_cap = (notify_cap == 0 ? 8 : notify_cap * 2);
				int *new_uids = realloc(notify_uids, new_cap * sizeof(int));

				if (new_uids == NULL)
				{
					log_error("malloc() error: OOM");
					mysql_stmt_free_result(stmt);
					goto cleanup;
				}
				notify_uids = new_uids;
				notify_cap = new_cap;
			}
			notify_uids[notify_count++] = to_uid_view;
		}
		mysql_stmt_free_result(stmt);
		if (fetch_rc != MYSQL_NO_DATA)
		{
			log_error("Read reply info fetch error: %s", mysql_stmt_error(stmt));
			goto cleanup;
		}

		stmt = db_stmt_get(db, msg_insert_sql);
		if (stmt == NULL)
		{
			goto cleanup;
		}
		sys_id_val = (int)req->sys_id;
		for (size_t i = 0; i < notify_count; i++)
		{
			int len_msg = snprintf(msg, BBS_msg_max_len,
								   "有人回复了您所发表/回复的文章，快来"
								   "[article %d]看看[/article]《%s》吧！\n",
								   (int)res->aid, req->title);
			if (len_msg < 0)
			{
				continue;
			}
			if ((size_t)len_msg >= BBS_msg_max_len)
			{
				len_msg = BBS_msg_max_len - 1;
			}
			msg_len = (unsigned long)len_msg;
			to_uid_view = notify_uids[i];
			db_stmt_bind_int(&msg_params[0], &sys_id_val);
			db_stmt_bind_int(&msg_params[1], &to_uid_view);
			db_stmt_bind_text(&msg_params[2], msg, msg_len);
			db_stmt_bind_text(&msg_params[3], req->sub_ip, (unsigned long)ip_len);
			if (mysql_stmt_bind_param(stmt, msg_params) != 0 ||
				db_stmt_execute(stmt, "Insert msg error") != 0)
			{
				goto cleanup;
			}
		}
	}

	// Add exp
	if (req->exp_delta > 0)
	{
		stmt = db_stmt_get(db, exp_update_sql);
		if (stmt == NULL)
		{
			goto cleanup;
		}
		exp_delta_val = (int)req->exp_delta;
		uid_val = (int)req->uid;
		db_stmt_bind_int(&params[0], &exp_delta_val);
		db_stmt_bind_int(&params[1], &uid_val);
		if (mysql_stmt_bind_param(stmt, params) != 0 ||
			db_stmt_execute(stmt, "Update exp error") != 0)
		{
			goto cleanup;
		}
	}

	// Add log
	stmt = db_stmt_get(db, op_insert_sql);
	if (stmt == NULL)
	{
		goto cleanup;
	}
	aid_val = (int)res->aid;
	uid_val = (int)req->uid;
	db_stmt_bind_int(&params[0], &aid_val);
	db_stmt_bind_int(&params[1], &uid_val);
	db_stmt_bind_text(&params[2], req->sub_ip, (unsigned long)ip_len);
	if (mysql_stmt_bind_param(stmt, params) != 0 ||
		db_stmt_execute(stmt, "Add log error") != 0)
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
		(void)mysql_query(db, "ROLLBACK");
		res->aid = 0;
		res->cid = 0;
	}

	// Leave the connection outside a transaction for callers that reuse it (innbbsd). A failure
	// here is logged but does not fail an already-committed article.
	if (mysql_query(db, "SET autocommit=1") != 0)
	{
		log_error("Restore autocommit error: %s", mysql_error(db));
	}

	free(notify_uids);
	free(msg);

	return ret;
}
