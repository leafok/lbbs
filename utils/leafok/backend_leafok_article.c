/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * backend_leafok_article
 *   - leafok_bbs MySQL backend for LBBS
 *
 * Copyright (C) 2004-2005, 2025-2027  Ling YE <leaflet@leafok.com>
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "backend_leafok_article.h"
#include "article_store.h"
#include "bbs.h"
#include "common.h"
#include "database.h"
#include "log.h"
#include "str_process.h"
#include "user_priv.h"
#include <mysql.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

int backend_leafok_article_content(const ARTICLE *p_article, char *buf, size_t buf_size,
								   int *p_reply_note, int *p_locked, int check_lock)
{
	MYSQL *db = NULL;
	MYSQL_RES *rs = NULL;
	MYSQL_ROW row;
	char sql[SQL_BUFFER_LEN];
	int locked = 0;
	int ret = -1;

	if (p_article == NULL || buf == NULL || buf_size == 0)
	{
		log_error("NULL pointer error");
		return -1;
	}
	if (buf_size > 0)
	{
		buf[0] = '\0';
	}
	if (p_reply_note != NULL)
	{
		*p_reply_note = 0;
	}
	if (p_locked != NULL)
	{
		*p_locked = 0;
	}

	db = db_open();
	if (db == NULL)
	{
		log_error("db_open() error");
		return -1;
	}

	if (check_lock)
	{
		snprintf(sql, sizeof(sql), "SELECT `lock` FROM bbs WHERE AID = %d",
				 (p_article->tid == 0 ? p_article->aid : p_article->tid));
		if (mysql_query(db, sql) != 0)
		{
			log_error("Query article status error: %s", mysql_error(db));
			goto cleanup;
		}
		if ((rs = mysql_store_result(db)) == NULL)
		{
			log_error("Get article status data failed");
			goto cleanup;
		}
		if ((row = mysql_fetch_row(rs)) != NULL)
		{
			locked = atoi(row[0]) != 0 ? 1 : 0;
		}
		mysql_free_result(rs);
		rs = NULL;
		if (locked)
		{
			if (p_locked != NULL)
			{
				*p_locked = 1;
			}
			ret = 0;
			goto cleanup;
		}
	}

	snprintf(sql, sizeof(sql),
			 "SELECT bbs_content.content, reply_note "
			 "FROM bbs INNER JOIN bbs_content ON bbs.CID = bbs_content.CID "
			 "WHERE bbs.AID = %d",
			 p_article->aid);
	if (mysql_query(db, sql) != 0)
	{
		log_error("Query article content error: %s", mysql_error(db));
		goto cleanup;
	}
	if ((rs = mysql_use_result(db)) == NULL)
	{
		log_error("Get article content data failed");
		goto cleanup;
	}
	if ((row = mysql_fetch_row(rs)) == NULL)
	{
		log_error("Article content not found (aid=%d)", p_article->aid);
		goto cleanup;
	}

	strncpy(buf, row[0] != NULL ? row[0] : "", buf_size - 1);
	buf[buf_size - 1] = '\0';
	if (p_reply_note != NULL)
	{
		*p_reply_note = row[1] != NULL ? atoi(row[1]) : 0;
	}
	ret = 0;

cleanup:
	mysql_free_result(rs);
	mysql_close(db);
	return ret;
}

int backend_leafok_submit_article(const BBS_ARTICLE_SUBMIT_REQ *p_req)
{
	MYSQL *db = NULL;
	MYSQL_RES *rs = NULL;
	MYSQL_ROW row;
	char sql[SQL_BUFFER_LEN];
	char *content = NULL;
	long len_content;
	article_store_req store_req;
	article_store_res store_res;
	int ret = -1;

	if (p_req == NULL || p_req->p_section == NULL || p_req->title == NULL ||
		p_req->content == NULL || p_req->p_article_new == NULL)
	{
		log_error("NULL pointer error");
		return -1;
	}

	content = malloc(ARTICLE_CONTENT_MAX_LEN);
	if (content == NULL)
	{
		log_error("malloc(content) error: OOM");
		return -1;
	}
	len_content = snprintf(content, ARTICLE_CONTENT_MAX_LEN, "%s", p_req->content);
	if (len_content < 0)
	{
		log_error("Format content error");
		free(content);
		return -1;
	}
	if (len_content >= ARTICLE_CONTENT_MAX_LEN)
	{
		len_content = ARTICLE_CONTENT_MAX_LEN - 1;
	}

	db = db_open();
	if (db == NULL)
	{
		log_error("db_open() error");
		goto cleanup;
	}

	if (p_req->sign_id > 0)
	{
		snprintf(sql, sizeof(sql),
				 "SELECT sign_%d AS sign FROM user_pubinfo WHERE UID = %d",
				 p_req->sign_id, BBS_priv.uid);
		if (mysql_query(db, sql) != 0)
		{
			log_error("Query sign error: %s", mysql_error(db));
			goto cleanup;
		}
		if ((rs = mysql_use_result(db)) == NULL)
		{
			log_error("Get sign data failed");
			goto cleanup;
		}
		if ((row = mysql_fetch_row(rs)) != NULL && row[0] != NULL)
		{
			len_content += snprintf(content + len_content,
									ARTICLE_CONTENT_MAX_LEN - (size_t)len_content,
									"\n\n--\n%s\n", row[0]);
			if (len_content >= (long)ARTICLE_CONTENT_MAX_LEN)
			{
				len_content = (long)ARTICLE_CONTENT_MAX_LEN - 1;
			}
		}
		mysql_free_result(rs);
		rs = NULL;
	}

	memset(&store_req, 0, sizeof(store_req));
	store_req.sid = p_req->p_section->sid;
	if (p_req->p_reply_to != NULL)
	{
		store_req.tid = (p_req->p_reply_to->tid == 0 ? p_req->p_reply_to->aid : p_req->p_reply_to->tid);
		store_req.parent_tid = p_req->p_reply_to->tid;
		store_req.parent_aid = p_req->p_reply_to->aid;
		store_req.transship = 0;
		store_req.notify = 1;
	}
	else
	{
		store_req.tid = 0;
		store_req.parent_aid = 0;
		store_req.transship = p_req->transship;
		store_req.notify = 0;
	}
	store_req.uid = BBS_priv.uid;
	store_req.sys_id = BBS_sys_id;
	store_req.username = BBS_username;
	store_req.nickname = BBS_nickname;
	store_req.title = p_req->title;
	store_req.content = content;
	store_req.content_len = (int32_t)len_content;
	store_req.sub_ip = hostaddr_client;
	store_req.reply_note = p_req->reply_note;
	store_req.exp_snapshot = BBS_user_exp;
	store_req.icon = 1;
	store_req.exp_delta = checkpriv(&BBS_priv, p_req->p_section->sid, S_GETEXP)
							  ? (p_req->p_reply_to != NULL ? 3 : (p_req->transship ? 5 : 15))
							  : 0;

	if (article_store_write(db, &store_req, &store_res) != 0)
	{
		log_error("article_store_write() error");
		goto cleanup;
	}
	p_req->p_article_new->aid = store_res.aid;
	p_req->p_article_new->cid = store_res.cid;
	ret = BBS_BACKEND_RESULT_OK;

cleanup:
	mysql_free_result(rs);
	mysql_close(db);
	free(content);
	return ret;
}

int backend_leafok_update_article(const ARTICLE *p_article, ARTICLE *p_article_new,
								  const char *content, int reply_note, char *err, size_t err_len)
{
	MYSQL *db = NULL;
	MYSQL_RES *rs = NULL;
	char sql[SQL_BUFFER_LEN];
	char *buf = NULL;
	char *sql_content = NULL;
	char *escaped = NULL;
	long len_content;
	int content_display_length;
	time_t now;
	struct tm tm_modify_dt;
	char str_modify_dt[64];
	int ret = BBS_BACKEND_RESULT_ERROR;

	(void)err;
	(void)err_len;

	if (p_article == NULL || p_article_new == NULL || content == NULL)
	{
		log_error("NULL pointer error");
		return BBS_BACKEND_RESULT_ERROR;
	}

	buf = malloc(ARTICLE_CONTENT_MAX_LEN);
	if (buf == NULL)
	{
		log_error("malloc(content) error: OOM");
		return BBS_BACKEND_RESULT_ERROR;
	}
	len_content = snprintf(buf, ARTICLE_CONTENT_MAX_LEN, "%s", content);
	if (len_content < 0)
	{
		log_error("Format content error");
		goto cleanup;
	}
	if (len_content >= ARTICLE_CONTENT_MAX_LEN)
	{
		len_content = ARTICLE_CONTENT_MAX_LEN - 1;
	}

	time(&now);
	localtime_r(&now, &tm_modify_dt);
	{
		char date_str[24] = "";
		char tz_str[16] = "";
		char tz_fmt[16] = "";

		strftime(date_str, sizeof(date_str), "%Y-%m-%d %H:%M:%S", &tm_modify_dt);
		if (strftime(tz_str, sizeof(tz_str), "%z", &tm_modify_dt) == 0)
		{
			tz_str[0] = '\0';
		}
		str_tz_colon(tz_str, tz_fmt, sizeof(tz_fmt));
		snprintf(str_modify_dt, sizeof(str_modify_dt), "%s (UTC %s)", date_str, tz_fmt);
	}
	snprintf(buf + len_content, ARTICLE_CONTENT_MAX_LEN - (size_t)len_content,
			 "\n--\n※ 作者已于 %s 修改本文※\n", str_modify_dt);
	len_content = (long)strlen(buf);
	content_display_length = str_length(buf, 1);

	db = db_open();
	if (db == NULL)
	{
		log_error("db_open() error");
		goto cleanup;
	}
	if (mysql_query(db, "SET autocommit=0") != 0 ||
		mysql_query(db, "BEGIN") != 0)
	{
		log_error("Begin transaction error: %s", mysql_error(db));
		goto cleanup;
	}

	escaped = malloc((size_t)len_content * 2 + 1);
	if (escaped == NULL)
	{
		log_error("malloc(content_f) error: OOM");
		goto cleanup;
	}
	db_escape_string(db, escaped, (size_t)len_content * 2 + 1, buf, (size_t)len_content);

	sql_content = malloc(SQL_BUFFER_LEN + (size_t)len_content * 2 + 1);
	if (sql_content == NULL)
	{
		log_error("malloc(sql_content) error: OOM");
		goto cleanup;
	}
	snprintf(sql_content, SQL_BUFFER_LEN + (size_t)len_content * 2 + 1,
			 "INSERT INTO bbs_content(AID, content) values(%d, '%s')",
			 p_article->aid, escaped);
	if (mysql_query(db, sql_content) != 0)
	{
		log_error("Add article content error: %s", mysql_error(db));
		goto cleanup;
	}
	p_article_new->cid = (int32_t)mysql_insert_id(db);

	snprintf(sql, sizeof(sql),
			 "UPDATE bbs SET CID = %d, length = %d, reply_note = %d, excerption = 0 WHERE AID = %d",
			 p_article_new->cid, content_display_length, reply_note, p_article->aid);
	if (mysql_query(db, sql) != 0)
	{
		log_error("Update content error: %s", mysql_error(db));
		goto cleanup;
	}

	snprintf(sql, sizeof(sql),
			 "INSERT INTO bbs_article_op(AID, UID, type, op_dt, op_ip) VALUES(%d, %d, 'M', NOW(), '%s')",
			 p_article->aid, BBS_priv.uid, hostaddr_client);
	if (mysql_query(db, sql) != 0)
	{
		log_error("Add log error: %s", mysql_error(db));
		goto cleanup;
	}

	if (mysql_query(db, "COMMIT") != 0)
	{
		log_error("Commit transaction error: %s", mysql_error(db));
		goto cleanup;
	}
	ret = BBS_BACKEND_RESULT_OK;

cleanup:
	mysql_free_result(rs);
	mysql_close(db);
	free(sql_content);
	free(escaped);
	free(buf);
	return ret;
}

int backend_leafok_delete_article(const ARTICLE *p_article, char *err, size_t err_len)
{
	MYSQL *db = NULL;
	MYSQL_RES *rs = NULL;
	MYSQL_ROW row;
	char sql[SQL_BUFFER_LEN];
	char msg_content[BBS_msg_max_len + 1];
	char esc_content[BBS_msg_max_len * 2 + 1];
	char esc_ip[IP_ADDR_LEN * 2 + 1];
	int article_visible = 0;
	int article_excerption = 0;
	int exp_change = 0;
	int committed = 0;
	int ret = BBS_BACKEND_RESULT_ERROR;

	(void)err;
	(void)err_len;

	if (p_article == NULL)
	{
		log_error("NULL pointer error");
		return BBS_BACKEND_RESULT_ERROR;
	}

	db = db_open();
	if (db == NULL)
	{
		log_error("db_open() error");
		return BBS_BACKEND_RESULT_ERROR;
	}

	if (mysql_query(db, "SET autocommit=0") != 0 ||
		mysql_query(db, "BEGIN") != 0)
	{
		log_error("Begin transaction error: %s", mysql_error(db));
		goto cleanup;
	}

	snprintf(sql, sizeof(sql),
			 "SELECT visible, excerption FROM bbs WHERE AID = %d FOR UPDATE",
			 p_article->aid);
	if (mysql_query(db, sql) != 0)
	{
		log_error("Query article status error: %s", mysql_error(db));
		goto cleanup;
	}
	if ((rs = mysql_use_result(db)) == NULL)
	{
		log_error("Get article status data failed");
		goto cleanup;
	}
	if ((row = mysql_fetch_row(rs)) != NULL)
	{
		article_visible = atoi(row[0]);
		article_excerption = atoi(row[1]);
	}
	mysql_free_result(rs);
	rs = NULL;

	if (!article_visible)
	{
		ret = BBS_BACKEND_RESULT_REFUSED;
		goto cleanup;
	}
	if (article_excerption)
	{
		ret = BBS_BACKEND_DELETE_EXCERPTION;
		goto cleanup;
	}

	snprintf(sql, sizeof(sql),
			 "UPDATE bbs SET visible = 0, reply_count = 0, m_del = %d "
			 "WHERE (AID = %d OR TID = %d) AND visible",
			 (p_article->uid == BBS_priv.uid ? 0 : 1),
			 p_article->aid, p_article->aid);
	if (mysql_query(db, sql) != 0)
	{
		log_error("Update article status error: %s", mysql_error(db));
		goto cleanup;
	}

	if (p_article->uid == BBS_priv.uid)
	{
		exp_change = (p_article->tid == 0 ? -20 : -5);
	}
	else
	{
		exp_change = (p_article->tid == 0 ? -50 : -15);
	}
	snprintf(sql, sizeof(sql),
			 "UPDATE user_pubinfo SET exp = exp + %d WHERE UID = %d",
			 exp_change, BBS_priv.uid);
	if (mysql_query(db, sql) != 0)
	{
		log_error("Update exp error: %s", mysql_error(db));
		goto cleanup;
	}

	if (p_article->uid != BBS_priv.uid)
	{
		int len_content = snprintf(msg_content, sizeof(msg_content),
								   "您所发表的[article %d]%d[/url]号文章，违反了本论坛的相关规定，现已被移至“回收站”。"
								   "[align right]执行人：[user %d]%s[/user][/align]",
								   p_article->aid, p_article->aid, BBS_priv.uid, BBS_username);
		if (len_content < 0)
		{
			log_error("Format message error");
			goto cleanup;
		}
		if ((size_t)len_content >= sizeof(msg_content))
		{
			len_content = (int)sizeof(msg_content) - 1;
		}
		esc_content[db_escape_string(db, esc_content, sizeof(esc_content), msg_content, (size_t)len_content)] = '\0';
		esc_ip[db_escape_string(db, esc_ip, sizeof(esc_ip), hostaddr_client, strlen(hostaddr_client))] = '\0';
		snprintf(sql, sizeof(sql),
				 "INSERT INTO bbs_msg(fromUID, toUID, subject, content, type, send_dt, send_ip) "
				 "VALUES(%d, %d, '', '%s', 'sysop', NOW(), '%s')",
				 BBS_sys_id, p_article->uid, esc_content, esc_ip);
		if (mysql_query(db, sql) != 0)
		{
			log_error("Add message error: %s", mysql_error(db));
			goto cleanup;
		}
	}

	snprintf(sql, sizeof(sql),
			 "INSERT INTO bbs_article_op(AID, UID, type, op_dt, op_ip) "
			 "VALUES(%d, %d, '%c', NOW(), '%s')",
			 p_article->aid, BBS_priv.uid,
			 (p_article->uid == BBS_priv.uid ? 'D' : 'X'),
			 hostaddr_client);
	if (mysql_query(db, sql) != 0)
	{
		log_error("Add log error: %s", mysql_error(db));
		goto cleanup;
	}

	if (p_article->tid != 0)
	{
		snprintf(sql, sizeof(sql),
				 "UPDATE bbs SET reply_count = reply_count - 1 WHERE AID = %d",
				 p_article->tid);
		if (mysql_query(db, sql) != 0)
		{
			log_error("Update article error: %s", mysql_error(db));
			goto cleanup;
		}
	}

	if (mysql_query(db, "COMMIT") != 0)
	{
		log_error("Commit transaction error: %s", mysql_error(db));
		goto cleanup;
	}
	committed = 1;
	ret = BBS_BACKEND_RESULT_OK;

cleanup:
	mysql_free_result(rs);
	if (db != NULL)
	{
		if (!committed)
		{
			(void)mysql_query(db, "ROLLBACK");
		}
		(void)mysql_query(db, "SET autocommit=1");
		mysql_close(db);
	}
	return ret;
}

int backend_leafok_attachment_url(int32_t file_aid, char *buf, size_t buf_size)
{
	static const char prefix[] = "https://";
	static const char suffix[] = "/bbs/dl_file.php?aid=";
	char aid_str[16];
	int aid_len;
	size_t server_len;
	size_t total_len;
	size_t pos = 0;

	if (buf == NULL || buf_size == 0)
	{
		log_error("NULL pointer error");
		return -1;
	}
	buf[0] = '\0';
	aid_len = snprintf(aid_str, sizeof(aid_str), "%d", (int)file_aid);
	if (aid_len < 0 || (size_t)aid_len >= sizeof(aid_str))
	{
		log_error("Attachment id format error");
		return -1;
	}
	server_len = strnlen(BBS_server, sizeof(BBS_server));
	total_len = (sizeof(prefix) - 1) + server_len + (sizeof(suffix) - 1) + (size_t)aid_len;
	if (total_len >= buf_size)
	{
		log_error("Attachment URL buffer too small");
		buf[0] = '\0';
		return -1;
	}
	memcpy(buf + pos, prefix, sizeof(prefix) - 1);
	pos += sizeof(prefix) - 1;
	memcpy(buf + pos, BBS_server, server_len);
	pos += server_len;
	memcpy(buf + pos, suffix, sizeof(suffix) - 1);
	pos += sizeof(suffix) - 1;
	memcpy(buf + pos, aid_str, (size_t)aid_len);
	pos += (size_t)aid_len;
	buf[pos] = '\0';
	return 0;
}
