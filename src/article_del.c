/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * article_del
 *   - user interactive feature to delete article
 *
 * Copyright (C) 2004-2005, 2025-2026  Ling YE <leaflet@leafok.com>
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "article_del.h"
#include "bbs.h"
#include "database.h"
#include "io.h"
#include "log.h"
#include "screen.h"
#include "user_priv.h"
#include <ctype.h>
#include <stdlib.h>
#include <string.h>

int article_del(const SECTION_LIST *p_section, const ARTICLE *p_article)
{
	MYSQL *db = NULL;
	MYSQL_RES *rs = NULL;
	MYSQL_ROW row;
	char sql[SQL_BUFFER_LEN];
	char msg_content[BBS_msg_max_len + 1];
	char esc_content[BBS_msg_max_len * 2 + 1];
	char esc_ip[IP_ADDR_LEN * 2 + 1];
	int ret = 0;
	int ch;
	int article_visible = 0;
	int article_excerption = 0;
	int exp_change = 0;

	if (p_section == NULL || p_article == NULL)
	{
		log_error("NULL pointer error");
		return -1;
	}

	if (p_article->excerption) // Delete is not allowed
	{
		clearscr();
		moveto(1, 1);
		prints("该文章无法被删除，请联系版主。");
		press_any_key();

		return 0;
	}

	clearscr();
	moveto(1, 1);
	prints("真的要删除文章？(Y)是, (N)否 [N]: ");
	iflush();

	for (ch = 0; !SYS_server_exit; ch = igetch_t(BBS_max_user_idle_time))
	{
		switch (toupper(ch))
		{
		case KEY_NULL:
		case KEY_TIMEOUT:
			goto cleanup;
		case CR:
		case KEY_ESC:
		case 'N':
			return 0;
		case 'Y':
			break;
		default: // Invalid selection
			continue;
		}

		break;
	}

	if (SYS_server_exit) // Do not save data on shutdown
	{
		goto cleanup;
	}

	db = db_open();
	if (db == NULL)
	{
		log_error("db_open() error");
		ret = -1;
		goto cleanup;
	}

	// Begin transaction
	if (mysql_query(db, "SET autocommit=0") != 0)
	{
		log_error("SET autocommit=0 error: %s", mysql_error(db));
		ret = -1;
		goto cleanup;
	}

	if (mysql_query(db, "BEGIN") != 0)
	{
		log_error("Begin transaction error: %s", mysql_error(db));
		ret = -1;
		goto cleanup;
	}

	snprintf(sql, sizeof(sql),
			 "SELECT visible, excerption FROM bbs WHERE AID = %d FOR UPDATE",
			 p_article->aid);

	if (mysql_query(db, sql) != 0)
	{
		log_error("Query article status error: %s", mysql_error(db));
		ret = -1;
		goto cleanup;
	}
	if ((rs = mysql_use_result(db)) == NULL)
	{
		log_error("Get article status data failed");
		ret = -1;
		goto cleanup;
	}

	if ((row = mysql_fetch_row(rs)))
	{
		article_visible = atoi(row[0]);
		article_excerption = atoi(row[1]);
	}
	mysql_free_result(rs);
	rs = NULL;

	if (!article_visible) // Already deleted
	{
		mysql_close(db);
		db = NULL;

		clearscr();
		moveto(1, 1);
		prints("该文章已被删除，请稍后刷新列表。");
		press_any_key();

		goto cleanup;
	}

	if (article_excerption) // Delete is not allowed
	{
		clearscr();
		moveto(1, 1);
		prints("该文章无法被删除，请联系版主。");
		press_any_key();

		goto cleanup;
	}

	// Update article(s)
	snprintf(sql, sizeof(sql),
			 "UPDATE bbs SET visible = 0, reply_count = 0, m_del = %d "
			 "WHERE (AID = %d OR TID = %d) AND visible",
			 (p_article->uid == BBS_priv.uid ? 0 : 1),
			 p_article->aid, p_article->aid);

	if (mysql_query(db, sql) != 0)
	{
		log_error("Update article status error: %s", mysql_error(db));
		ret = -1;
		goto cleanup;
	}

	// Update exp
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
		ret = -1;
		goto cleanup;
	}

	if (p_article->uid != BBS_priv.uid) // Delete by admin
	{
		int len_content;

		len_content = snprintf(msg_content, sizeof(msg_content),
							   "您所发表的[article %d]%d[/url]号文章，违反了本论坛的相关规定，现已被移至“回收站”。"
							   "[align right]执行人：[user %d]%s[/user][/align]",
							   p_article->aid, p_article->aid, BBS_priv.uid, BBS_username);
		if (len_content < 0)
		{
			log_error("Format message error");
			ret = -1;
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
			ret = -1;
			goto cleanup;
		}
	}

	// Add log
	snprintf(sql, sizeof(sql),
			 "INSERT INTO bbs_article_op(AID, UID, type, op_dt, op_ip)"
			 "VALUES(%d, %d, '%c', NOW(), '%s')",
			 p_article->aid, BBS_priv.uid,
			 (p_article->uid == BBS_priv.uid ? 'D' : 'X'),
			 hostaddr_client);

	if (mysql_query(db, sql) != 0)
	{
		log_error("Add log error: %s", mysql_error(db));
		ret = -1;
		goto cleanup;
	}

	// Set reply count
	if (p_article->tid != 0)
	{
		snprintf(sql, sizeof(sql),
				 "UPDATE bbs SET reply_count = reply_count - 1 WHERE AID = %d",
				 p_article->tid);

		if (mysql_query(db, sql) != 0)
		{
			log_error("Update article error: %s", mysql_error(db));
			ret = -1;
			goto cleanup;
		}
	}

	// Commit transaction
	if (mysql_query(db, "COMMIT") != 0)
	{
		log_error("Commit transaction error: %s", mysql_error(db));
		ret = -1;
		goto cleanup;
	}

	mysql_close(db);
	db = NULL;

	clearscr();
	moveto(1, 1);
	prints("删除成功，请在%d秒后刷新列表。", BBS_section_list_load_interval);
	press_any_key();
	ret = 1; // Success

cleanup:
	mysql_free_result(rs);
	mysql_close(db);

	return ret;
}
