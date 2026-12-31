/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * innbbsd_store
 *   - shared article ingestion for the passive listener and the active pull:
 *     header interpretation, charset conversion, article_store writes and
 *     the innd_log / innd_conf bookkeeping
 *
 * Copyright (C) 2003-2008, 2026-2027  Ling YE <leaflet@leafok.com>
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "article_store.h"
#include "bbs.h"
#include "common.h"
#include "database.h"
#include "innbbsd.h"
#include "log.h"
#include "str_process.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

static int last_msgid(const char *refs, char *out, size_t cap)
{
	const char *last_open = NULL;
	const char *last_close = NULL;
	const char *p;

	for (p = refs; *p != '\0'; p++)
	{
		if (*p == '<')
		{
			last_open = p;
		}
		else if (*p == '>' && last_open != NULL && last_open < p)
		{
			last_close = p;
		}
	}

	if (last_open == NULL || last_close == NULL || last_close <= last_open + 1)
	{
		return 0;
	}

	// Keep the angle brackets: innd_log stores the Message-ID exactly as the
	// IHAVE argument carried it, brackets included.
	size_t n = (size_t)(last_close - last_open) + 1;
	if (n >= cap)
	{
		return 0;
	}
	memcpy(out, last_open, n);
	out[n] = '\0';

	return 1;
}

static void parse_from(const char *from, char *user, size_t ucap, char *nick, size_t ncap)
{
	const char *local;
	const char *local_end;
	const char *lt = strchr(from, '<');
	const char *gt = (lt != NULL ? strchr(lt + 1, '>') : NULL);
	const char *at;
	const char *disp = NULL;
	const char *disp_end = NULL;
	const char *lpar = strchr(from, '(');
	const char *rpar = (lpar != NULL ? strchr(lpar, ')') : NULL);
	size_t n;

	if (lt != NULL && gt != NULL && gt > lt + 1)
	{
		local = lt + 1;
		local_end = gt;
		at = memchr(local, '@', (size_t)(gt - local));
		if (at != NULL)
		{
			local_end = at;
		}
		disp = from;
		disp_end = lt;
	}
	else
	{
		local = from;
		at = strchr(from, '@');
		local_end = (at != NULL ? at : from + strlen(from));
	}

	while (local < local_end && (*local == ' ' || *local == '\t'))
	{
		local++;
	}
	while (local_end > local && (local_end[-1] == ' ' || local_end[-1] == '\t'))
	{
		local_end--;
	}

	n = (size_t)(local_end - local);
	if (n >= ucap)
	{
		n = ucap - 1;
	}
	memcpy(user, local, n);
	user[n] = '\0';

	if (disp != NULL)
	{
		while (disp < disp_end && (*disp == ' ' || *disp == '\t'))
		{
			disp++;
		}
		while (disp_end > disp && (disp_end[-1] == ' ' || disp_end[-1] == '\t'))
		{
			disp_end--;
		}
		n = (size_t)(disp_end - disp);
		if (n > 0 && n < ncap)
		{
			memcpy(nick, disp, n);
			nick[n] = '\0';
			return;
		}
	}

	if (lpar != NULL && rpar != NULL && rpar > lpar + 1)
	{
		n = (size_t)(rpar - lpar) - 1;
		if (n >= ncap)
		{
			n = ncap - 1;
		}
		memcpy(nick, lpar + 1, n);
		nick[n] = '\0';
		return;
	}

	strncpy(nick, user, ncap - 1);
	nick[ncap - 1] = '\0';
}

int innbbsd_log_has_msg_id(MYSQL *db, const char *server, const char *msg_id)
{
	static const char sql[] = "SELECT 1 FROM innd_log WHERE server = ? AND msg_id = ? LIMIT 1";
	MYSQL_STMT *stmt = db_stmt_get(db, sql);
	MYSQL_BIND params[2];
	MYSQL_BIND result[1];
	int val = 0;
	db_stmt_null_t is_null = false;
	int found = 0;

	if (stmt == NULL)
	{
		return -1;
	}
	db_stmt_bind_text(&params[0], server, (unsigned long)strlen(server));
	db_stmt_bind_text(&params[1], msg_id, (unsigned long)strlen(msg_id));
	if (mysql_stmt_bind_param(stmt, params) != 0 ||
		db_stmt_execute(stmt, "passive: innd_log lookup error") != 0)
	{
		return -1;
	}
	db_stmt_bind_result_int(&result[0], &val, &is_null);
	if (mysql_stmt_bind_result(stmt, result) != 0 || mysql_stmt_store_result(stmt) != 0)
	{
		log_error("passive: innd_log result error: %s", mysql_stmt_error(stmt));
		return -1;
	}
	if (mysql_stmt_fetch(stmt) == 0 && !is_null)
	{
		found = 1;
	}
	mysql_stmt_free_result(stmt);

	return found;
}

static void resolve_parent(MYSQL *db, int sid, const char *subject, const char *refs,
						   int32_t *tid, int32_t *parent_aid)
{
	static const char ref_sql[] =
		"SELECT l.AID, b.TID FROM innd_log l INNER JOIN bbs b ON b.AID = l.AID "
		"WHERE l.msg_id = ? AND l.dir = 'I' LIMIT 1";
	static const char subject_sql[] =
		"SELECT AID, TID FROM bbs WHERE SID = ? AND TID = 0 AND visible "
		"AND title = ? ORDER BY AID DESC LIMIT 1";
	MYSQL_STMT *stmt;
	MYSQL_BIND params[2];
	MYSQL_BIND result[2];
	char msg_id[INNBBSD_HEAD_LINE_MAX];
	char title[INNBBSD_FIELD_BUF_LEN];
	int aid_val = 0;
	int tid_val = 0;
	db_stmt_null_t is_null[2] = {false, false};

	*tid = 0;
	*parent_aid = 0;

	if (last_msgid(refs, msg_id, sizeof(msg_id)))
	{
		stmt = db_stmt_get(db, ref_sql);
		if (stmt != NULL)
		{
			db_stmt_bind_text(&params[0], msg_id, (unsigned long)strlen(msg_id));
			if (mysql_stmt_bind_param(stmt, params) == 0 &&
				db_stmt_execute(stmt, "passive: parent lookup error") == 0)
			{
				db_stmt_bind_result_int(&result[0], &aid_val, &is_null[0]);
				db_stmt_bind_result_int(&result[1], &tid_val, &is_null[1]);
				if (mysql_stmt_bind_result(stmt, result) == 0 && mysql_stmt_store_result(stmt) == 0)
				{
					if (mysql_stmt_fetch(stmt) == 0 && !is_null[0])
					{
						*parent_aid = (int32_t)aid_val;
						*tid = (!is_null[1] && tid_val != 0) ? (int32_t)tid_val : *parent_aid;
					}
					mysql_stmt_free_result(stmt);
				}
			}
			if (*tid != 0)
			{
				return;
			}
		}
	}

	if (strncmp(subject, "Re: ", 4) != 0)
	{
		return;
	}

	strncpy(title, subject + 4, sizeof(title) - 1);
	title[sizeof(title) - 1] = '\0';
	stmt = db_stmt_get(db, subject_sql);
	if (stmt == NULL)
	{
		return;
	}
	db_stmt_bind_int(&params[0], &sid);
	db_stmt_bind_text(&params[1], title, (unsigned long)strlen(title));
	if (mysql_stmt_bind_param(stmt, params) != 0 ||
		db_stmt_execute(stmt, "passive: subject lookup error") != 0)
	{
		return;
	}
	db_stmt_bind_result_int(&result[0], &aid_val, &is_null[0]);
	db_stmt_bind_result_int(&result[1], &tid_val, &is_null[1]);
	if (mysql_stmt_bind_result(stmt, result) == 0 && mysql_stmt_store_result(stmt) == 0)
	{
		if (mysql_stmt_fetch(stmt) == 0 && !is_null[0])
		{
			*parent_aid = (int32_t)aid_val;
			*tid = (!is_null[1] && tid_val != 0) ? (int32_t)tid_val : *parent_aid;
		}
		mysql_stmt_free_result(stmt);
	}
}

static int cancel_article(MYSQL *db, const char *peer_ip, const char *peer_server, const char *control)
{
	static const char lookup_sql[] =
		"SELECT AID FROM innd_log WHERE msg_id = ? AND server = ? "
		"AND dir = 'I' AND AID <> 0 LIMIT 1";
	static const char state_sql[] = "SELECT TID, visible FROM bbs WHERE AID = ?";
	static const char hide_sql[] = "UPDATE bbs SET visible = 0, m_del = 0 WHERE AID = ?";
	static const char dec_sql[] = "UPDATE bbs SET reply_count = reply_count - 1 WHERE AID = ?";
	static const char op_sql[] =
		"INSERT INTO bbs_article_op(AID, UID, type, op_dt, op_ip) VALUES(?, ?, 'D', NOW(), ?)";
	const char *id = strchr(control, '<');
	MYSQL_STMT *stmt;
	MYSQL_BIND params[3];
	MYSQL_BIND result[2];
	char msg_id[INNBBSD_HEAD_LINE_MAX];
	int aid_val = 0;
	int tid_val = 0;
	int visible_val = 0;
	db_stmt_null_t is_null[2] = {false, false};
	int fetch_rc;

	if (id == NULL)
	{
		return INNBBSD_INGEST_NOCANCEL;
	}

	strncpy(msg_id, id, sizeof(msg_id) - 1);
	msg_id[sizeof(msg_id) - 1] = '\0';
	// Control: cancel <id> keeps the brackets, matching innd_log.msg_id
	// (the IHAVE argument is stored verbatim).

	stmt = db_stmt_get(db, lookup_sql);
	if (stmt == NULL)
	{
		return INNBBSD_INGEST_STORAGE;
	}
	db_stmt_bind_text(&params[0], msg_id, (unsigned long)strlen(msg_id));
	db_stmt_bind_text(&params[1], peer_server, (unsigned long)strlen(peer_server));
	if (mysql_stmt_bind_param(stmt, params) != 0 ||
		db_stmt_execute(stmt, "passive: cancel lookup error") != 0)
	{
		return INNBBSD_INGEST_STORAGE;
	}
	db_stmt_bind_result_int(&result[0], &aid_val, &is_null[0]);
	if (mysql_stmt_bind_result(stmt, result) != 0 || mysql_stmt_store_result(stmt) != 0)
	{
		mysql_stmt_free_result(stmt);
		return INNBBSD_INGEST_STORAGE;
	}
	fetch_rc = mysql_stmt_fetch(stmt);
	mysql_stmt_free_result(stmt);
	if (fetch_rc == 0)
	{
		if (is_null[0])
		{
			aid_val = 0;
		}
	}
	else if (fetch_rc == MYSQL_NO_DATA)
	{
		aid_val = 0;
	}
	else
	{
		return INNBBSD_INGEST_STORAGE;
	}

	if (aid_val == 0)
	{
		return INNBBSD_INGEST_NOCANCEL;
	}

	{
		int already_hidden = 0;

		stmt = db_stmt_get(db, state_sql);
		if (stmt == NULL)
		{
			return INNBBSD_INGEST_STORAGE;
		}
		db_stmt_bind_int(&params[0], &aid_val);
		if (mysql_stmt_bind_param(stmt, params) != 0 ||
			db_stmt_execute(stmt, "passive: cancel state error") != 0)
		{
			return INNBBSD_INGEST_STORAGE;
		}
		db_stmt_bind_result_int(&result[0], &tid_val, &is_null[0]);
		db_stmt_bind_result_int(&result[1], &visible_val, &is_null[1]);
		if (mysql_stmt_bind_result(stmt, result) == 0 && mysql_stmt_store_result(stmt) == 0)
		{
			if (mysql_stmt_fetch(stmt) == 0 && !is_null[0])
			{
				if (!is_null[1] && visible_val == 0)
				{
					already_hidden = 1;
				}
			}
			mysql_stmt_free_result(stmt);
		}
		if (already_hidden)
		{
			// The 1.6.0 innd_log.cancel flag made a second cancel a no-op.
			return INNBBSD_INGEST_OK;
		}
	}

	stmt = db_stmt_get(db, hide_sql);
	if (stmt == NULL)
	{
		return INNBBSD_INGEST_STORAGE;
	}
	db_stmt_bind_int(&params[0], &aid_val);
	if (mysql_stmt_bind_param(stmt, params) != 0 ||
		db_stmt_execute(stmt, "passive: cancel hide error") != 0)
	{
		return INNBBSD_INGEST_STORAGE;
	}
	if (tid_val != 0)
	{
		stmt = db_stmt_get(db, dec_sql);
		if (stmt != NULL)
		{
			db_stmt_bind_int(&params[0], &tid_val);
			if (mysql_stmt_bind_param(stmt, params) == 0)
			{
				(void)db_stmt_execute(stmt, "passive: cancel reply_count error");
			}
		}
	}
	stmt = db_stmt_get(db, op_sql);
	if (stmt != NULL)
	{
		db_stmt_bind_int(&params[0], &aid_val);
		db_stmt_bind_int(&params[1], &INND_uid);
		db_stmt_bind_text(&params[2], peer_ip, (unsigned long)strlen(peer_ip));
		if (mysql_stmt_bind_param(stmt, params) == 0)
		{
			(void)db_stmt_execute(stmt, "passive: cancel op insert error");
		}
	}

	return INNBBSD_INGEST_OK;
}

static int collect_groups(MYSQL *db, const char *newsgroups, const char *server, int *conf_ids,
						  int *sids, int max, char *groups_copy, size_t copy_cap)
{
	char escaped[INNBBSD_ESCAPE_BUF_LEN];
	char in_list[INNBBSD_GROUP_LIST_BUF_LEN];
	char *saveptr = NULL;
	char *tok;
	int n = 0;
	MYSQL_RES *rs;
	MYSQL_ROW row;

	size_t ng_len = strlen(newsgroups);
	if (ng_len >= copy_cap)
	{
		return 0;
	}
	memcpy(groups_copy, newsgroups, ng_len + 1);

	size_t used = 0;
	in_list[0] = '\0';
	for (tok = strtok_r(groups_copy, ",", &saveptr); tok != NULL;
		 tok = strtok_r(NULL, ",", &saveptr))
	{
		while (*tok == ' ' || *tok == '\t')
		{
			tok++;
		}
		size_t tn = strlen(tok);
		while (tn > 0 && (tok[tn - 1] == ' ' || tok[tn - 1] == '\t'))
		{
			tok[--tn] = '\0';
		}
		if (tn == 0)
		{
			continue;
		}
		size_t esc_len = db_escape_string(db, escaped, sizeof(escaped), tok, tn);
		escaped[esc_len] = '\0';
		size_t sep_len = (used > 0 ? 1 : 0);
		if (used + sep_len + esc_len + 3 > sizeof(in_list))
		{
			break;
		}
		if (sep_len != 0)
		{
			in_list[used++] = ',';
		}
		in_list[used++] = '\'';
		memcpy(in_list + used, escaped, esc_len);
		used += esc_len;
		in_list[used++] = '\'';
		in_list[used] = '\0';
	}

	if (in_list[0] == '\0')
	{
		log_common("passive: empty group list in [%.80s]", groups_copy);
		return 0;
	}

	char server_f[INNBBSD_SQL_SERVER_BUF_LEN];
	char sql[INNBBSD_SQL_LONG_BUF_LEN];

	db_escape_string(db, server_f, sizeof(server_f), server, strlen(server));
	snprintf(sql, sizeof(sql),
			 "SELECT ID, SID FROM innd_conf WHERE `in` = 1 AND server = '%s' "
			 "AND newsgroup IN (%s) ORDER BY ID",
			 server_f, in_list);
	if (mysql_query(db, sql) != 0 || (rs = mysql_store_result(db)) == NULL)
	{
		log_error("passive: group query error: %s [%s]", mysql_error(db), sql);
		return 0;
	}
	while ((row = mysql_fetch_row(rs)) != NULL && n < max)
	{
		if (row[0] != NULL && row[1] != NULL)
		{
			conf_ids[n] = atoi(row[0]);
			sids[n] = atoi(row[1]);
			n++;
		}
	}
	mysql_free_result(rs);

	return n;
}

int innbbsd_ingest(MYSQL *db, const char *peer_ip, const char *peer_server,
				   const char *block, size_t blen, const char *fallback_msgid)
{
	char newsgroups[INNBBSD_FIELD_BUF_LEN] = "";
	char path[INNBBSD_FIELD_BUF_LEN] = "";
	char org[INNBBSD_ORG_BUF_LEN] = "";
	char from[INNBBSD_FIELD_BUF_LEN] = "";
	char subject[INNBBSD_FIELD_BUF_LEN] = "";
	char control[INNBBSD_CONTROL_BUF_LEN] = "";
	char refs[INNBBSD_HEAD_LINE_MAX] = "";
	char ctype[INNBBSD_CTYPE_BUF_LEN] = "";
	char charset[INNBBSD_CHARSET_BUF_LEN] = "";
	char date_hdr[INNBBSD_DATE_BUF_LEN] = "";
	char msg_id[INNBBSD_MSG_ID_BUF_LEN] = "";
	char from_dec[INNBBSD_DECODED_BUF_LEN];
	char subject_dec[INNBBSD_DECODED_BUF_LEN];
	const char *from_use;
	const char *subject_use;
	ssize_t dec_len;
	char* body = NULL;
	char* content = NULL;
	char groups_copy[INNBBSD_FIELD_BUF_LEN];
	char title_use[ARTICLE_STORE_TITLE_BUF_LEN];
	char header[INNBBSD_HEADER_BUF_LEN];
	size_t head_len = 0;
	size_t body_off = 0;
	size_t body_raw_len;
	size_t body_len;
	size_t content_cap;
	int conf_ids[INNBBSD_GROUP_BATCH];
	int sids[INNBBSD_GROUP_BATCH];
	int count;
	int ret = INNBBSD_INGEST_STORAGE;

	if (db == NULL)
	{
		return INNBBSD_INGEST_STORAGE;
	}

	if (!nntp_split_head_body(block, blen, &head_len, &body_off))
	{
		return INNBBSD_INGEST_EMPTY;
	}

	nntp_header_get(block, head_len, "Newsgroups", newsgroups, sizeof(newsgroups));
	nntp_header_get(block, head_len, "Path", path, sizeof(path));
	nntp_header_get(block, head_len, "Organization", org, sizeof(org));
	nntp_header_get(block, head_len, "From", from, sizeof(from));
	nntp_header_get(block, head_len, "Subject", subject, sizeof(subject));
	nntp_header_get(block, head_len, "Control", control, sizeof(control));
	nntp_header_get(block, head_len, "References", refs, sizeof(refs));
	nntp_header_get(block, head_len, "Content-Type", ctype, sizeof(ctype));
	nntp_header_get(block, head_len, "Date", date_hdr, sizeof(date_hdr));
	nntp_header_get(block, head_len, "Message-ID", msg_id, sizeof(msg_id));

	// The IHAVE argument is authoritative when the caller has one (the legacy
	// bridge keyed innd_log by it); the header is the fallback for the pull path.
	if (fallback_msgid != NULL && fallback_msgid[0] != '\0')
	{
		strncpy(msg_id, fallback_msgid, sizeof(msg_id) - 1);
		msg_id[sizeof(msg_id) - 1] = '\0';
	}
	if (msg_id[0] == '\0')
	{
		return INNBBSD_INGEST_EMPTY;
	}
	if (strlen(msg_id) > INNBBSD_MSG_ID_MAX_LEN)
	{
		return INNBBSD_INGEST_TOOLONG;
	}

	from_use = from;
	subject_use = subject;
	dec_len = nntp_decode_header(from, strlen(from), from_dec, sizeof(from_dec));
	if (dec_len >= 0)
	{
		from_use = from_dec;
	}
	dec_len = nntp_decode_header(subject, strlen(subject), subject_dec, sizeof(subject_dec));
	if (dec_len >= 0)
	{
		subject_use = subject_dec;
	}
	{
		size_t title_len = str_utf8_prefix(subject_use, ARTICLE_STORE_TITLE_MAX_LEN);

		memcpy(title_use, subject_use, title_len);
		title_use[title_len] = '\0';
	}

	if (strcmp(org, BBS_name) == 0)
	{
		return INNBBSD_INGEST_SELF;
	}
	size_t id_len = strlen(BBS_id);
	size_t path_len = strlen(path);
	if (id_len > 0 && path_len >= id_len &&
		strcmp(path + path_len - id_len, BBS_id) == 0)
	{
		return INNBBSD_INGEST_SELF;
	}

	// Duplicate Message-ID for this peer or local article echoed by the feed
	{
		int has = innbbsd_log_has_msg_id(db, peer_server, msg_id);

		if (has < 0)
		{
			return INNBBSD_INGEST_STORAGE;
		}
		if (has > 0)
		{
			return INNBBSD_INGEST_SELF;
		}
	}

	if (strncasecmp(control, "cancel", 6) == 0)
	{
		return cancel_article(db, peer_ip, peer_server, control);
	}
	if (strncasecmp(control, "checkgroups", 11) == 0)
	{
		// The hierarchy description is not ours to act on; acknowledge and drop,
		// as the 1.6.0 bridge did.
		return INNBBSD_INGEST_OK;
	}

	count = collect_groups(db, newsgroups, peer_server, conf_ids, sids, INNBBSD_GROUP_BATCH, groups_copy,
						   sizeof(groups_copy));
	if (count == 0)
	{
		log_common("passive: no allowed newsgroup in [%s]", newsgroups);
		return INNBBSD_INGEST_NOGROUP;
	}

	body_raw_len = blen - body_off;
	body = malloc(body_raw_len + 1);
	if (body == NULL)
	{
		return INNBBSD_INGEST_STORAGE;
	}
	body_len = nntp_unstuff_body(block + body_off, body_raw_len, body, body_raw_len + 1);
	if (body_len == (size_t)-1)
	{
		free(body);
		return INNBBSD_INGEST_STORAGE;
	}

	if (nntp_content_charset(ctype, charset, sizeof(charset)))
	{
		size_t conv_cap = body_len * 3 + 1;
		char *conv = malloc(conv_cap);
		ssize_t conv_len;

		if (conv == NULL)
		{
			free(body);
			return INNBBSD_INGEST_STORAGE;
		}
		conv_len = nntp_to_utf8(body, body_len, charset, conv, conv_cap);
		if (conv_len < 0)
		{
			log_error("passive: cannot convert body from charset [%s]", charset);
			free(conv);
			free(body);
			return INNBBSD_INGEST_CHARSET;
		}
		free(body);
		body = conv;
		body_len = (size_t)conv_len;
	}

	char username[INNBBSD_FROM_USER_BUF_LEN];
	char nickname[INNBBSD_FROM_NICK_BUF_LEN];
	parse_from(from_use, username, sizeof(username), nickname, sizeof(nickname));

	header[0] = '\0';
	int hl = snprintf(header, sizeof(header),
					  "[nolml]发信人：%s，信区：%s\n标  题：%s\n发信站：%s\n转信站：%s!%s\n\n",
					  from_use, newsgroups, subject_use, org, BBS_id, path);
	if (hl < 0 || (size_t)hl >= sizeof(header))
	{
		hl = (int)sizeof(header) - 1;
	}
	content_cap = (size_t)hl + body_len + 1;
	content = malloc(content_cap);
	if (content == NULL)
	{
		free(body);
		return INNBBSD_INGEST_STORAGE;
	}
	memcpy(content, header, (size_t)hl);
	memcpy(content + (size_t)hl, body, body_len);
	content[(size_t)hl + body_len] = '\0';
	free(body);

	for (int i = 0; i < count; i++)
	{
		article_store_req req;
		article_store_res res;
		int32_t tid = 0;
		int32_t parent_aid = 0;
		int sid_val = sids[i];
		int aid_val;
		int conf_id = conf_ids[i];
		MYSQL_STMT *stmt;
		MYSQL_BIND params[4];
		static const char log_insert_sql[] =
			"INSERT INTO innd_log (msg_id, SID, server, AID, dir, code, attempts, dt) "
			"VALUES (?, ?, ?, ?, 'I', 0, 0, NOW()) "
			"ON DUPLICATE KEY UPDATE AID = VALUES(AID)";
		static const char conf_update_sql[] =
			"UPDATE innd_conf SET last_in_msg_id = ?, last_in_dt = NOW() WHERE ID = ?";

		resolve_parent(db, sids[i], title_use, refs, &tid, &parent_aid);

		memset(&req, 0, sizeof(req));
		req.sid = sids[i];
		req.tid = tid;
		req.parent_tid = 0;
		req.parent_aid = parent_aid;
		req.uid = INND_uid;
		req.sys_id = BBS_sys_id;
		req.username = username;
		req.nickname = nickname;
		req.title = title_use;
		req.content = content;
		req.content_len = (int32_t)((size_t)hl + body_len);
		req.transship = 1;
		req.sub_ip = peer_ip;
		req.reply_note = 1;
		req.exp_snapshot = 0;
		req.icon = 1;
		req.exp_delta = 0;
		req.notify = (tid != 0 ? 1 : 0);
		if (date_hdr[0] != '\0')
		{
			int64_t epoch = 0;

			if (nntp_parse_date(date_hdr, &epoch) && epoch > 0)
			{
				req.sub_epoch = epoch;
			}
		}

		if (article_store_write(db, &req, &res) != 0)
		{
			log_error("passive: article_store_write() error");
			ret = INNBBSD_INGEST_STORAGE;
			goto cleanup;
		}

		stmt = db_stmt_get(db, log_insert_sql);
		if (stmt == NULL)
		{
			ret = INNBBSD_INGEST_STORAGE;
			goto cleanup;
		}
		aid_val = res.aid;
		db_stmt_bind_text(&params[0], msg_id, (unsigned long)strlen(msg_id));
		db_stmt_bind_int(&params[1], &sid_val);
		db_stmt_bind_text(&params[2], peer_server, (unsigned long)strlen(peer_server));
		db_stmt_bind_int(&params[3], &aid_val);
		if (mysql_stmt_bind_param(stmt, params) != 0 ||
			db_stmt_execute(stmt, "passive: innd_log insert error") != 0)
		{
			ret = INNBBSD_INGEST_STORAGE;
			goto cleanup;
		}

		stmt = db_stmt_get(db, conf_update_sql);
		if (stmt != NULL)
		{
			db_stmt_bind_text(&params[0], msg_id, (unsigned long)strlen(msg_id));
			db_stmt_bind_int(&params[1], &conf_id);
			if (mysql_stmt_bind_param(stmt, params) == 0)
			{
				(void)db_stmt_execute(stmt, "passive: innd_conf update error");
			}
		}
	}

	ret = INNBBSD_INGEST_OK;

cleanup:
	free(content);
	return ret;
}

