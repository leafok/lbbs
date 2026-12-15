/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * innbbsd_store
 *   - shared article ingestion for the passive listener and the active pull:
 *     header interpretation, charset conversion, article_store writes and
 *     the innd_log / innd_conf bookkeeping
 *
 * Copyright (C) 2003-2008, 2026  Leaflet <leaflet@leafok.com>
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

static void resolve_parent(MYSQL *db, int sid, const char *subject, const char *refs,
						   int32_t *tid, int32_t *parent_aid)
{
	MYSQL_RES *rs;
	MYSQL_ROW row;
	char msg_id[INNBBSD_HEAD_LINE_MAX];
	char title[1024];
	char title_f[2048];
	char sql[INNBBSD_HEAD_LINE_MAX + 256];
	size_t n;

	*tid = 0;
	*parent_aid = 0;

	if (last_msgid(refs, msg_id, sizeof(msg_id)))
	{
		snprintf(sql, sizeof(sql),
				 "SELECT l.AID, b.TID FROM innd_log l INNER JOIN bbs b ON b.AID = l.AID "
				 "WHERE l.msg_id = '%s' AND l.dir = 'I' LIMIT 1",
				 msg_id);
		if (mysql_query(db, sql) == 0 && (rs = mysql_store_result(db)) != NULL)
		{
			if ((row = mysql_fetch_row(rs)) != NULL && row[0] != NULL)
			{
				*parent_aid = (int32_t)atol(row[0]);
				*tid = (row[1] != NULL && atol(row[1]) != 0)
						   ? (int32_t)atol(row[1])
						   : *parent_aid;
			}
			mysql_free_result(rs);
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
	n = strlen(title);
	db_escape_string(db, title_f, sizeof(title_f), title, n);

	snprintf(sql, sizeof(sql),
			 "SELECT AID, TID FROM bbs WHERE SID = %d AND TID = 0 AND visible "
			 "AND title = '%s' ORDER BY AID DESC LIMIT 1",
			 sid, title_f);
	if (mysql_query(db, sql) == 0 && (rs = mysql_store_result(db)) != NULL)
	{
		if ((row = mysql_fetch_row(rs)) != NULL && row[0] != NULL)
		{
			*parent_aid = (int32_t)atol(row[0]);
			*tid = (row[1] != NULL && atol(row[1]) != 0)
					   ? (int32_t)atol(row[1])
					   : *parent_aid;
		}
		mysql_free_result(rs);
	}
}

static int cancel_article(MYSQL *db, const char *peer_ip, const char *peer_server, const char *control)
{
	const char *id = strchr(control, '<');
	MYSQL_RES *rs;
	MYSQL_ROW row;
	char msg_id[INNBBSD_HEAD_LINE_MAX];
	char msg_f[1025];
	char ip_f[256];
	char server_f[128];
	char sql[2048];
	long aid = 0;
	int32_t tid = 0;

	if (id == NULL)
	{
		return INNBBSD_INGEST_NOCANCEL;
	}

	strncpy(msg_id, id, sizeof(msg_id) - 1);
	msg_id[sizeof(msg_id) - 1] = '\0';
	// Control: cancel <id> keeps the brackets, matching innd_log.msg_id
	// (the IHAVE argument is stored verbatim).

	db_escape_string(db, msg_f, sizeof(msg_f), msg_id, strlen(msg_id));
	db_escape_string(db, ip_f, sizeof(ip_f), peer_ip, strlen(peer_ip));
	db_escape_string(db, server_f, sizeof(server_f), peer_server, strlen(peer_server));

	snprintf(sql, sizeof(sql),
			 "SELECT AID FROM innd_log WHERE msg_id = '%s' AND server = '%s' "
			 "AND dir = 'I' AND AID <> 0 LIMIT 1",
			 msg_f, server_f);
	if (mysql_query(db, sql) != 0 || (rs = mysql_store_result(db)) == NULL)
	{
		return INNBBSD_INGEST_STORAGE;
	}
	if ((row = mysql_fetch_row(rs)) != NULL && row[0] != NULL)
	{
		aid = atol(row[0]);
	}
	mysql_free_result(rs);

	if (aid == 0)
	{
		return INNBBSD_INGEST_NOCANCEL;
	}

	{
		int already_hidden = 0;

		snprintf(sql, sizeof(sql), "SELECT TID, visible FROM bbs WHERE AID = %ld", aid);
		if (mysql_query(db, sql) == 0 && (rs = mysql_store_result(db)) != NULL)
		{
			if ((row = mysql_fetch_row(rs)) != NULL && row[0] != NULL)
			{
				tid = (int32_t)atol(row[0]);
				already_hidden = (row[1] != NULL && atoi(row[1]) == 0);
			}
			mysql_free_result(rs);
		}
		if (already_hidden)
		{
			// The 1.6.0 innd_log.cancel flag made a second cancel a no-op.
			return INNBBSD_INGEST_OK;
		}
	}

	snprintf(sql, sizeof(sql), "UPDATE bbs SET visible = 0 WHERE AID = %ld", aid);
	if (mysql_query(db, sql) != 0)
	{
		return INNBBSD_INGEST_STORAGE;
	}
	if (tid != 0)
	{
		snprintf(sql, sizeof(sql),
				 "UPDATE bbs SET reply_count = reply_count - 1 WHERE AID = %d", tid);
		mysql_query(db, sql);
	}
	snprintf(sql, sizeof(sql),
			 "INSERT INTO bbs_article_op(AID, UID, type, op_dt, op_ip) VALUES(%ld, %d, 'D', NOW(), '%s')",
			 aid, INND_uid, ip_f);
	mysql_query(db, sql);

	return INNBBSD_INGEST_OK;
}

static int collect_groups(MYSQL *db, const char *newsgroups, const char *server, int *conf_ids,
						  int *sids, int max, char *groups_copy, size_t copy_cap)
{
	char escaped[2048];
	char in_list[2048];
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
		db_escape_string(db, escaped, sizeof(escaped), tok, tn);
		if (in_list[0] != '\0')
		{
			strncat(in_list, ",", sizeof(in_list) - strlen(in_list) - 1);
		}
		if (strlen(in_list) + tn * 2 + 4 >= sizeof(in_list))
		{
			break;
		}
		strncat(in_list, "'", sizeof(in_list) - strlen(in_list) - 1);
		strncat(in_list, escaped, sizeof(in_list) - strlen(in_list) - 1);
		strncat(in_list, "'", sizeof(in_list) - strlen(in_list) - 1);
	}

	if (in_list[0] == '\0')
	{
		log_common("passive: empty group list in [%.80s]", groups_copy);
		return 0;
	}

	char server_f[128];
	char sql[4096];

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
	char newsgroups[1024] = "";
	char path[1024] = "";
	char org[512] = "";
	char from[1024] = "";
	char subject[1024] = "";
	char control[512] = "";
	char refs[INNBBSD_HEAD_LINE_MAX] = "";
	char ctype[512] = "";
	char charset[64] = "";
	char date_hdr[128] = "";
	char msg_id[512] = "";
	char from_dec[4096];
	char subject_dec[4096];
	const char *from_use;
	const char *subject_use;
	ssize_t dec_len;
	char* body = NULL;
	char* content = NULL;
	char groups_copy[1024];
	char header[4096];
	size_t head_len = 0;
	size_t body_off = 0;
	size_t body_raw_len;
	size_t body_len;
	size_t content_cap;
	int conf_ids[16];
	int sids[16];
	int count;
	int ret = INNBBSD_INGEST_STORAGE;
	char sql[2048];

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
		char msg_id_f[1025];
		char server_f[128];
		char dup_sql[2048];
		MYSQL_RES *dup_rs;

		db_escape_string(db, msg_id_f, sizeof(msg_id_f), msg_id, strlen(msg_id));
		db_escape_string(db, server_f, sizeof(server_f), peer_server, strlen(peer_server));
		snprintf(dup_sql, sizeof(dup_sql),
				 "SELECT 1 FROM innd_log WHERE server = '%s' AND msg_id = '%s' LIMIT 1",
				 server_f, msg_id_f);
		if (mysql_query(db, dup_sql) != 0)
		{
			log_error("passive: duplicate lookup error: %s", mysql_error(db));
			return INNBBSD_INGEST_STORAGE;
		}
		dup_rs = mysql_store_result(db);
		if (dup_rs == NULL)
		{
			log_error("passive: duplicate store_result error: %s", mysql_error(db));
			return INNBBSD_INGEST_STORAGE;
		}
		if (mysql_fetch_row(dup_rs) != NULL)
		{
			mysql_free_result(dup_rs);
			return INNBBSD_INGEST_SELF;
		}
		mysql_free_result(dup_rs);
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

	count = collect_groups(db, newsgroups, peer_server, conf_ids, sids, 16, groups_copy,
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

	char username[64];
	char nickname[128];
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
		char msg_id_f[1025];
		char server_f2[128];
		char subject_f[2048];

		resolve_parent(db, sids[i], subject_use, refs, &tid, &parent_aid);

		memset(&req, 0, sizeof(req));
		req.sid = sids[i];
		req.tid = tid;
		req.parent_tid = 0;
		req.parent_aid = parent_aid;
		req.uid = INND_uid;
		req.sys_id = BBS_sys_id;
		req.username = username;
		req.nickname = nickname;
		req.title = subject_use;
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

		db_escape_string(db, msg_id_f, sizeof(msg_id_f), msg_id, strlen(msg_id));
		db_escape_string(db, server_f2, sizeof(server_f2), peer_server, strlen(peer_server));
		snprintf(sql, sizeof(sql),
				 "INSERT INTO innd_log (msg_id, SID, server, AID, dir, code, attempts, dt) "
				 "VALUES ('%s', %d, '%s', %d, 'I', 0, 0, NOW()) "
				 "ON DUPLICATE KEY UPDATE AID = VALUES(AID)",
				 msg_id_f, sids[i], server_f2, res.aid);
		if (mysql_query(db, sql) != 0)
		{
			log_error("passive: innd_log insert error: %s", mysql_error(db));
			ret = INNBBSD_INGEST_STORAGE;
			goto cleanup;
		}

		db_escape_string(db, subject_f, sizeof(subject_f), subject_use, strlen(subject_use));
		(void)subject_f;
		snprintf(sql, sizeof(sql),
				 "UPDATE innd_conf SET last_in_msg_id = '%s', last_in_dt = NOW() WHERE ID = %d",
				 msg_id_f, conf_ids[i]);
		mysql_query(db, sql);
	}

	ret = INNBBSD_INGEST_OK;

cleanup:
	free(content);
	return ret;
}

