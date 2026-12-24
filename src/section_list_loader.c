/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * section_list_loader
 *   - load and query operations of section articles
 *
 * Copyright (C) 2004-2005, 2025-2026  Ling YE <leaflet@leafok.com>
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "article_cache.h"
#include "article_view_log.h"
#include "bbs.h"
#include "database.h"
#include "ip_mask.h"
#include "log.h"
#include "mail_unread.h"
#include "menu.h"
#include "section_list_loader.h"
#include "user_list.h"
#include "user_priv.h"
#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/param.h>
#include <unistd.h>

int section_list_loader_pid;

// How many passes in a row the same op-log row has blocked the queue on. This is an alarm threshold, not
// instance state: a restarted loader is allowed to give the queue one more grace window before it complains.
static int op_log_blocked_mid;
static int op_log_blocked_ticks;

static int load_article_attachments_from_db(MYSQL *db, int32_t article_aid, TEXT_META *meta)
{
	MYSQL_RES *rs = NULL;
	MYSQL_ROW row;
	char sql[SQL_BUFFER_LEN];

	text_meta_init(meta);

	snprintf(sql, sizeof(sql),
			 "SELECT AID, size, filename FROM upload_file "
			 "WHERE ref_AID = %d AND `check` = 1 AND deny = 0 AND deleted = 0 "
			 "ORDER BY AID LIMIT %d",
			 article_aid, TEXT_META_MAX_ATTACHMENTS);

	if (mysql_query(db, sql) != 0)
	{
		log_error("Query article attachments error: %s", mysql_error(db));
		return -1;
	}
	if ((rs = mysql_store_result(db)) == NULL)
	{
		log_error("Get article attachments data failed");
		return -1;
	}

	while ((row = mysql_fetch_row(rs)) != NULL)
	{
		if (row[0] != NULL && row[2] != NULL)
		{
			if (text_meta_add_attachment(meta, (int32_t)atoi(row[0]),
										 (row[1] != NULL ? strtol(row[1], NULL, 10) : 0),
										 row[2]) < 0)
			{
				log_error("text_meta_add_attachment(aid=%d, file_aid=%s) error", article_aid, row[0]);
				mysql_free_result(rs);
				return -1;
			}
		}
	}

	mysql_free_result(rs);

	return 0;
}

static int sync_article_meta_attachments_batch(MYSQL *db, const int32_t *article_aids, int article_aid_count)
{
	MYSQL_RES *rs = NULL;
	MYSQL_ROW row;
	char *sql = NULL;
	size_t sql_cap;
	size_t sql_len;
	int i;
	int ret = -1;

	if (db == NULL || article_aid_count < 0 || (article_aid_count > 0 && article_aids == NULL))
	{
		log_error("NULL pointer or invalid article aid count error");
		return -1;
	}
	if (article_aid_count == 0)
	{
		return 0;
	}

	sql_cap = 256 + (size_t)article_aid_count * 12;
	if ((sql = malloc(sql_cap)) == NULL)
	{
		log_error("malloc(attachment query) error: OOM");
		return -1;
	}

	sql_len = (size_t)snprintf(sql, sql_cap,
							   "SELECT ref_AID, AID, size, filename FROM upload_file "
							   "WHERE `check` = 1 AND deny = 0 AND deleted = 0 AND ref_AID IN (");
	for (i = 0; i < article_aid_count; i++)
	{
		sql_len += (size_t)snprintf(sql + sql_len, sql_cap - sql_len, "%s%d",
									(i == 0 ? "" : ","), article_aids[i]);
	}
	snprintf(sql + sql_len, sql_cap - sql_len, ") ORDER BY ref_AID, AID");

	if (mysql_query(db, sql) != 0)
	{
		log_error("Query article attachments error: %s", mysql_error(db));
		goto cleanup;
	}
	if ((rs = mysql_store_result(db)) == NULL)
	{
		log_error("Get article attachments data failed");
		goto cleanup;
	}
	row = mysql_fetch_row(rs);

	for (i = 0; i < article_aid_count; i++)
	{
		int32_t article_aid = article_aids[i];
		TEXT_META attachments_meta;
		ARTICLE *p_article;

		text_meta_init(&attachments_meta);

		while (row != NULL)
		{
			int32_t ref_aid = (row[0] != NULL ? atoi(row[0]) : 0);

			if (ref_aid < article_aid)
			{
				row = mysql_fetch_row(rs);
				continue;
			}
			if (ref_aid > article_aid)
			{
				break;
			}
			if (row[1] != NULL && row[3] != NULL &&
				attachments_meta.attachment_count < TEXT_META_MAX_ATTACHMENTS)
			{
				text_meta_add_attachment(&attachments_meta, (int32_t)atoi(row[1]),
										 (row[2] != NULL ? strtol(row[2], NULL, 10) : 0), row[3]);
			}
			row = mysql_fetch_row(rs);
		}

		p_article = article_block_find_by_aid(article_aid);
		if (p_article == NULL)
		{
			log_error("article_block_find_by_aid(%d) error after load", article_aid);
			continue;
		}
		if (article_cache_update_meta_attachments(VAR_ARTICLE_CACHE_DIR, p_article,
												  attachments_meta.attachments,
												  attachments_meta.attachment_count) < 0)
		{
			log_error("article_cache_update_meta_attachments(aid=%d) error", article_aid);
			goto cleanup;
		}
	}

	ret = 0;

cleanup:
	mysql_free_result(rs);
	free(sql);
	return ret;
}

static void loader_proc_sig_usr1_handler(int i)
{
	// Restart log
	if (log_restart() < 0)
	{
		log_error("Restart logging failed");
	}
}

int load_section_config_from_db(int update_gen_ex)
{
	MYSQL *db = NULL;
	MYSQL_RES *rs = NULL, *rs2 = NULL;
	MYSQL_ROW row, row2;
	char sql[SQL_BUFFER_LEN];
	int32_t sid;
	char master_list[(BBS_username_max_len + 1) * 3 + 1];
	SECTION_LIST *p_section;
	char ex_menu_conf[FILE_PATH_LEN];
	int ret = 0;

	db = db_open();
	if (db == NULL)
	{
		log_error("db_open() error");
		ret = -1;
		goto cleanup;
	}

	snprintf(sql, sizeof(sql),
			 "SELECT section_config.SID, sname, section_config.title, section_config.CID, "
			 "read_user_level, write_user_level, section_config.enable * section_class.enable AS enable, "
			 "UNIX_TIMESTAMP(ex_menu_tm) AS ex_menu_tm "
			 "FROM section_config INNER JOIN section_class ON section_config.CID = section_class.CID "
			 "ORDER BY section_config.SID");

	if (mysql_query(db, sql) != 0)
	{
		log_error("Query section_list error: %s", mysql_error(db));
		ret = -2;
		goto cleanup;
	}
	if ((rs = mysql_store_result(db)) == NULL)
	{
		log_error("Get section_list data failed");
		ret = -2;
		goto cleanup;
	}

	// Every section's masters in one query instead of one per section: 61 round trips measured ~6.1ms,
	// the same rows ordered by (SID, rn) measured ~0.4ms, and rn <= 3 keeps the old per-section LIMIT 3.
	snprintf(sql, sizeof(sql),
			 "SELECT SID, username "
			 "FROM (SELECT section_master.SID AS SID, user_list.username AS username, "
			 "ROW_NUMBER() OVER (PARTITION BY section_master.SID "
			 "ORDER BY section_master.major DESC, section_master.begin_dt ASC) AS rn "
			 "FROM section_master INNER JOIN user_list ON section_master.UID = user_list.UID "
			 "WHERE section_master.enable AND (NOW() BETWEEN section_master.begin_dt AND section_master.end_dt)) AS masters "
			 "WHERE rn <= 3 ORDER BY SID, rn");

	if (mysql_query(db, sql) != 0)
	{
		log_error("Query section_master error: %s", mysql_error(db));
		ret = -3;
		goto cleanup;
	}
	if ((rs2 = mysql_store_result(db)) == NULL)
	{
		log_error("Get section_master data failed");
		ret = -3;
		goto cleanup;
	}
	row2 = mysql_fetch_row(rs2);

	ret = 0;
	while ((row = mysql_fetch_row(rs)))
	{
		sid = atoi(row[0]);

		master_list[0] = '\0';
		// section_config is read in ascending SID and so are the masters, so the two merge in one pass
		while (row2 != NULL && atoi(row2[0]) < sid)
		{
			row2 = mysql_fetch_row(rs2); // masters of a SID that section_config no longer lists
		}
		while (row2 != NULL && atoi(row2[0]) == sid)
		{
			strncat(master_list, row2[1], sizeof(master_list) - 1 - strnlen(master_list, sizeof(master_list)));
			strncat(master_list, " ", sizeof(master_list) - 1 - strnlen(master_list, sizeof(master_list)));
			row2 = mysql_fetch_row(rs2);
		}

		p_section = section_list_find_by_sid(sid);

		if (p_section == NULL)
		{
			p_section = section_list_create(sid, row[1], row[2], master_list);
			if (p_section == NULL)
			{
				log_error("section_list_create() error: load new section sid = %d sname = %s", sid, row[1]);
				ret = -4;
				break;
			}

			// acquire rw lock
			ret = section_list_rw_lock(p_section);
			if (ret < 0)
			{
				break;
			}
		}
		else
		{
			// acquire rw lock
			ret = section_list_rw_lock(p_section);
			if (ret < 0)
			{
				break;
			}

			if (section_list_update(p_section, row[1], row[2], master_list) < 0)
			{
				log_error("section_list_update(sid=%d) error", p_section->sid);
				if (section_list_rw_unlock(p_section) < 0)
				{
					log_error("section_list_rw_unlock(sid=%d) error", p_section->sid);
				}
				ret = -4;
				break;
			}
		}

		p_section->class_id = atoi(row[3]);
		p_section->read_user_level = atoi(row[4]);
		p_section->write_user_level = atoi(row[5]);
		p_section->enable = (int8_t)atoi(row[6]);

		// Update gen_ex menu set
		if (update_gen_ex && p_section->enable && db_row_time(row[7]) > p_section->ex_menu_tm)
		{
			snprintf(ex_menu_conf, sizeof(ex_menu_conf), "%s/%d", VAR_GEN_EX_MENU_DIR, p_section->sid);

			unload_menu(&(p_section->ex_menu_set));
			if (load_menu(&(p_section->ex_menu_set), ex_menu_conf) < 0)
			{
				log_error("load_menu(%s) error", ex_menu_conf);
				unload_menu(&(p_section->ex_menu_set));
			}
			else
			{
				p_section->ex_menu_set.allow_exit = 1; // Allow exit menu
				p_section->ex_menu_tm = db_row_time(row[7]);
				log_debug("Loaded gen_ex_menu of section %d [%s]", p_section->sid, p_section->sname);
			}
		}

		// release rw lock
		ret = section_list_rw_unlock(p_section);
		if (ret < 0)
		{
			break;
		}
	}

cleanup:
	mysql_free_result(rs2);
	mysql_free_result(rs);
	mysql_close(db);

	return ret;
}

int append_articles_from_db(int32_t start_aid, int global_lock, int article_count_limit, int *p_article_count)
{
	MYSQL *db = NULL;
	MYSQL_RES *rs = NULL;
	MYSQL_ROW row;
	char sql[SQL_BUFFER_LEN];
	ARTICLE article;
	ARTICLE *p_topic;
	SECTION_LIST *p_section = NULL;
	int32_t last_sid = 0;
	char sub_ip[IP_ADDR_LEN];
	int32_t attachment_aids[LOAD_ARTICLE_COUNT_LIMIT];
	int attachment_aid_count = 0;
	int article_count = 0;
	int ret = 0;
	int ret_unlock = 0;
	int i;

	*p_article_count = 0;

	db = db_open();
	if (db == NULL)
	{
		log_error("db_open() error");
		ret = -1;
		goto cleanup;
	}

	snprintf(sql, sizeof(sql),
			 "SELECT bbs.AID, TID, SID, bbs.CID, UID, visible, excerption, ontop, `lock`, "
			 "transship, attachment_count, username, nickname, title, UNIX_TIMESTAMP(sub_dt) AS sub_dt, "
			 "sub_ip, bbs_content.content "
			 "FROM bbs INNER JOIN bbs_content ON bbs.CID = bbs_content.CID "
			 "WHERE bbs.AID >= %d ORDER BY bbs.AID LIMIT %d",
			 start_aid, article_count_limit);

	if (mysql_query(db, sql) != 0)
	{
		log_error("Query article list error: %s", mysql_error(db));
		ret = -2;
		goto cleanup;
	}
	if ((rs = mysql_use_result(db)) == NULL)
	{
		log_error("Get article list data failed");
		ret = -2;
		goto cleanup;
	}

	// acquire global lock
	if (global_lock && (ret = section_list_rw_lock(NULL)) < 0)
	{
		log_error("section_list_rw_lock(sid = 0) error");
		goto cleanup;
	}

	while ((row = mysql_fetch_row(rs)))
	{
		// One article costs a full cache write set, so the exit signal is honored at the article
		// boundary instead of after the whole batch. Interrupting is not a failure: the partial
		// count is returned and the loader loop tests SYS_server_exit itself.
		if (SYS_server_exit)
		{
			break;
		}

		memset(&article, 0, sizeof(ARTICLE));

		// copy data of article
		i = 0;

		article.aid = atoi(row[i++]);
		article.tid = atoi(row[i++]);
		article.sid = atoi(row[i++]);
		article.cid = atoi(row[i++]);
		article.uid = atoi(row[i++]);
		article.visible = (int8_t)atoi(row[i++]);
		article.excerption = (int8_t)atoi(row[i++]);
		article.ontop = (int8_t)atoi(row[i++]);
		article.lock = (int8_t)atoi(row[i++]);
		article.transship = (int8_t)atoi(row[i++]);
		article.attachment_count = atoi(row[i++]);

		strncpy(article.username, row[i++], sizeof(article.username) - 1);
		article.username[sizeof(article.username) - 1] = '\0';
		strncpy(article.nickname, row[i++], sizeof(article.nickname) - 1);
		article.nickname[sizeof(article.nickname) - 1] = '\0';
		strncpy(article.title, row[i++], sizeof(article.title) - 1);
		article.title[sizeof(article.title) - 1] = '\0';

		article.sub_dt = db_row_time(row[i++]);

		strncpy(sub_ip, row[i++], sizeof(sub_ip) - 1);
		sub_ip[sizeof(sub_ip) - 1] = '\0';
		ip_mask(sub_ip, 1, '*');

		if (article.attachment_count > 0 &&
			article.attachment_count + attachment_aid_count >= LOAD_ARTICLE_COUNT_LIMIT)
		{
			ret = APPEND_ARTICLES_RETRY;
			break;
		}

		// release lock of last section if different from current one
		if (!global_lock && article.sid != last_sid && last_sid != 0)
		{
			if ((ret = section_list_rw_unlock(p_section)) < 0)
			{
				log_error("section_list_rw_unlock(sid=%d) error", p_section->sid);
				break;
			}

			last_sid = 0; // Nothing is held any more, until the current section is locked below
		}

		if ((p_section = section_list_find_by_sid(article.sid)) == NULL)
		{
			log_error("section_list_find_by_sid(%d) error: unknown section "
					  "(no section_config row, or its CID has no section_class row)",
					  article.sid);
			ret = ERR_UNKNOWN_SECTION; // Unknown section found
			break;
		}

		if (article.visible != 0 && article.tid != 0)
		{
			// Check if topic article is visible
			p_topic = article_block_find_by_aid(article.tid);
			if (p_topic == NULL || p_topic->visible == 0)
			{
				// log_error("Set article (aid = %d) as invisible due to invisible or non-existing topic head", article.aid);
				article.tid = 0;
				article.visible = 0;
			}
		}

		// acquire lock of current section if different from last one
		if (!global_lock && article.sid != last_sid)
		{
			if ((ret = section_list_rw_lock(p_section)) < 0)
			{
				log_error("section_list_rw_lock(sid=0) error");
				break;
			}
		}

		// append article to section list
		last_sid = article.sid;

		if (section_list_append_article(p_section, &article) < 0)
		{
			log_error("section_list_append_article(sid=%d, aid=%d) error",
					  p_section->sid, article.aid);
			ret = -3;
			break;
		}

		article_count++;

		if (article_cache_generate_all(VAR_ARTICLE_CACHE_DIR, &article, p_section, row[i++], sub_ip) < 0)
		{
			log_error("article_cache_generate_all(aid=%d, cid=%d) error", article.aid, article.cid);
			ret = -4;
			break;
		}

		if (article.attachment_count > 0)
		{
			attachment_aids[attachment_aid_count++] = article.aid;
		}
	}

	// release lock of last section
	if (!global_lock && p_section != NULL && last_sid != 0)
	{
		if ((ret_unlock = section_list_rw_unlock(p_section)) < 0)
		{
			log_error("section_list_rw_unlock(sid=%d) error", p_section->sid);
			if (ret >= 0)
			{
				ret = ret_unlock;
			}
		}
	}

	// release global lock
	if (global_lock)
	{
		if ((ret_unlock = section_list_rw_unlock(NULL)) < 0)
		{
			log_error("section_list_rw_unlock(sid=0) error");
			if (ret >= 0)
			{
				ret = ret_unlock;
			}
		}
	}

	if (rs != NULL)
	{
		mysql_free_result(rs);
		rs = NULL;
	}

	if (sync_article_meta_attachments_batch(db, attachment_aids, attachment_aid_count) < 0)
	{
		log_error("sync_article_meta_attachments_batch() error");
		if (ret >= 0)
		{
			ret = -5;
		}
	}

	if (ret == 0 && !SYS_server_exit && article_count_limit > 0 && article_count == article_count_limit)
	{
		ret = APPEND_ARTICLES_RETRY;
	}

cleanup:
	mysql_free_result(rs);
	mysql_close(db);

	article_cache_cleanup();

	*p_article_count = article_count;
	return ret;
}

int set_last_article_op_log_from_db(void)
{
	MYSQL *db = NULL;
	MYSQL_RES *rs = NULL;
	MYSQL_ROW row;
	char sql[SQL_BUFFER_LEN];
	int ret = 0;

	db = db_open();
	if (db == NULL)
	{
		log_error("db_open() error");
		ret = -1;
		goto cleanup;
	}

	snprintf(sql, sizeof(sql),
			 "SELECT MID FROM bbs_article_op ORDER BY MID DESC LIMIT 1");

	if (mysql_query(db, sql) != 0)
	{
		log_error("Query article op error: %s", mysql_error(db));
		ret = -2;
		goto cleanup;
	}
	if ((rs = mysql_store_result(db)) == NULL)
	{
		log_error("Get article op data failed");
		ret = -2;
		goto cleanup;
	}

	if ((row = mysql_fetch_row(rs)))
	{
		section_list_set_last_article_op_log_mid(atoi(row[0]));
	}

cleanup:
	mysql_free_result(rs);
	mysql_close(db);

	return (ret < 0 ? ret : section_list_last_article_op_log_mid());
}

int apply_article_op_log_from_db(int op_count_limit)
{
	MYSQL *db = NULL;
	MYSQL_RES *rs = NULL, *rs2 = NULL;
	MYSQL_ROW row, row2;
	char sql[SQL_BUFFER_LEN];
	ARTICLE *p_article;
	SECTION_LIST *p_section = NULL;
	SECTION_LIST *p_section_dest;
	char sub_ip[IP_ADDR_LEN];
	int32_t last_sid = 0;
	int32_t sid_dest;
	int32_t old_cid = 0;
	int op_count = 0;
	int watermark;
	int ret = 0;
	int ret_unlock = 0;

	watermark = section_list_last_article_op_log_mid();
	if (watermark < 0)
	{
		log_error("section_list_last_article_op_log_mid() error (%d): the section list pool is not attached", watermark);
		ret = -1;
		goto cleanup;
	}

	db = db_open();
	if (db == NULL)
	{
		log_error("db_open() error");
		ret = -1;
		goto cleanup;
	}

	snprintf(sql, sizeof(sql),
			 "SELECT MID, AID, type FROM bbs_article_op "
			 "WHERE MID > %d AND type NOT IN ('A') "
			 "ORDER BY MID LIMIT %d",
			 watermark, op_count_limit);

	if (mysql_query(db, sql) != 0)
	{
		log_error("Query article log error: %s", mysql_error(db));
		ret = -2;
		goto cleanup;
	}
	if ((rs = mysql_store_result(db)) == NULL)
	{
		log_error("Get article log data failed");
		ret = -2;
		goto cleanup;
	}

	while ((row = mysql_fetch_row(rs)))
	{
		// A row costs either an O(N) page recalculation or a query plus a cache regeneration, so
		// the exit signal is honored between operations, never in the middle of one. The watermark
		// advances per operation, so an interrupted pass resumes where it stopped.
		if (SYS_server_exit)
		{
			break;
		}

		p_article = article_block_find_by_aid(atoi(row[1]));
		if (p_article == NULL) // related article has not been appended yet
		{
			// The article pass and this one read through separate snapshots, so an op committed after the
			// article pass took its snapshot is seen here before its article is in the pool, and resolves
			// on the next tick. Only a row that keeps blocking after every ordering explanation is
			// exhausted is an incident, so the early passes stay quiet and a stalled one repeats.
			if (atoi(row[0]) != op_log_blocked_mid)
			{
				op_log_blocked_mid = atoi(row[0]);
				op_log_blocked_ticks = 0;
			}
			op_log_blocked_ticks++;

			if (op_log_blocked_ticks >= OP_LOG_BLOCKED_ALARM_TICKS)
			{
				log_error("article_block_find_by_aid(%d) error: article of op-log (mid = %d, type = %c) is still not loaded after %d passes, "
						  "op-log processing is stalled here (last_aid = %d)",
						  atoi(row[1]), atoi(row[0]), row[2][0], op_log_blocked_ticks, article_block_last_aid());
			}

			ret = -2;
			break;
		}

		// release lock of last section if different from current one
		if (p_article->sid != last_sid && last_sid != 0)
		{
			if ((ret = section_list_rw_unlock(p_section)) < 0)
			{
				log_error("section_list_rw_unlock(sid = %d) error", p_section->sid);
				break;
			}

			last_sid = 0; // Nothing is held any more, until the current section is locked below
		}

		if ((p_section = section_list_find_by_sid(p_article->sid)) == NULL)
		{
			log_error("section_list_find_by_sid(%d) error: unknown section "
					  "(no section_config row, or its CID has no section_class row)",
					  p_article->sid);
			ret = ERR_UNKNOWN_SECTION; // Unknown section found
			break;
		}

		// acquire lock of current section if different from last one
		if (p_article->sid != last_sid)
		{
			if ((ret = section_list_rw_lock(p_section)) < 0)
			{
				log_error("section_list_rw_lock(sid = 0) error");
				break;
			}
		}

		last_sid = p_article->sid;

		switch (row[2][0])
		{
		case 'A': // Add article
			log_error("Operation type=A should not be found");
			break;
		case 'D': // Delete article
		case 'X': // Delete article by Admin
			if (section_list_set_article_visible(p_section, atoi(row[1]), 0) < 0)
			{
				log_error("section_list_set_article_visible(sid=%d, aid=%d, visible=0) error", p_section->sid, atoi(row[1]));
			}
			if (section_list_calculate_page(p_section, atoi(row[1])) < 0)
			{
				log_error("section_list_calculate_page(aid=%d) error", atoi(row[1]));
			}
			break;
		case 'S': // Restore article
			if (section_list_set_article_visible(p_section, atoi(row[1]), 1) < 0)
			{
				log_error("section_list_set_article_visible(sid=%d, aid=%d, visible=1) error", p_section->sid, atoi(row[1]));
			}
			if (section_list_calculate_page(p_section, atoi(row[1])) < 0)
			{
				log_error("section_list_calculate_page(aid=%d) error", atoi(row[1]));
			}
			break;
		case 'L': // Lock article
			p_article->lock = 1;
			break;
		case 'U': // Unlock article
			p_article->lock = 0;
			break;
		case 'M': // Modify article
			snprintf(sql, sizeof(sql),
					 "SELECT bbs.CID, sub_ip, bbs_content.content "
					 "FROM bbs INNER JOIN bbs_content ON bbs.CID = bbs_content.CID "
					 "WHERE bbs.AID = %d",
					 p_article->aid);

			if (mysql_query(db, sql) != 0)
			{
				log_error("Query article error: %s", mysql_error(db));
				ret = -3;
				break;
			}
			if ((rs2 = mysql_use_result(db)) == NULL)
			{
				log_error("Get article data failed");
				ret = -3;
				break;
			}
			if ((row2 = mysql_fetch_row(rs2)))
			{
				old_cid = p_article->cid;
				p_article->cid = atoi(row2[0]);

				strncpy(sub_ip, row2[1], sizeof(sub_ip) - 1);
				sub_ip[sizeof(sub_ip) - 1] = '\0';
				ip_mask(sub_ip, 1, '*');

				if (article_cache_generate_all(VAR_ARTICLE_CACHE_DIR, p_article, p_section, row2[2], sub_ip) < 0)
				{
					log_error("article_cache_generate_all(aid=%d, cid=%d) error", p_article->aid, p_article->cid);
					ret = -4;
				}
			}
			else
			{
				// Unlike the missing-from-pool case above, this branch cannot resolve on a later tick: the web
				// side writes the row and inserts this op in one transaction, so the op is only readable once
				// its row is, and an empty join here means the row is gone. The pass stops at this MID, so the
				// watermark never passes it and every op behind it is blocked.
				log_error("op-log (mid = %d, aid = %d, type = %c) has no bbs/bbs_content row to re-read, "
						  "op-log processing is stalled here",
						  atoi(row[0]), p_article->aid, row[2][0]);

				p_article->cid = 0;
				ret = -4;
			}
			mysql_free_result(rs2);
			rs2 = NULL;

			if (ret == 0 && p_article->cid > 0 && p_article->attachment_count > 0)
			{
				ARTICLE old_article = *p_article;
				TEXT_META attachments_meta;

				old_article.cid = old_cid;
				if (article_cache_load_meta(VAR_ARTICLE_CACHE_DIR, &old_article, &attachments_meta) < 0 ||
					attachments_meta.attachment_count != p_article->attachment_count)
				{
					if (load_article_attachments_from_db(db, p_article->aid, &attachments_meta) < 0)
					{
						log_error("load_article_attachments_from_db(aid=%d) error", p_article->aid);
						ret = -5;
					}
				}
				if (ret == 0 &&
					article_cache_update_meta_attachments(VAR_ARTICLE_CACHE_DIR, p_article,
														  attachments_meta.attachments,
														  attachments_meta.attachment_count) < 0)
				{
					log_error("article_cache_update_meta_attachments(aid=%d) error", p_article->aid);
					ret = -5;
				}
			}

			p_article->excerption = 0; // Set excerption = 0 implicitly in case of rare condition
			break;
		case 'T': // Move article
			snprintf(sql, sizeof(sql),
					 "SELECT SID FROM bbs WHERE AID = %d",
					 p_article->aid);

			if (mysql_query(db, sql) != 0)
			{
				log_error("Query article error: %s", mysql_error(db));
				ret = -3;
				break;
			}
			if ((rs2 = mysql_store_result(db)) == NULL)
			{
				log_error("Get article data failed");
				ret = -3;
				break;
			}
			if ((row2 = mysql_fetch_row(rs2)))
			{
				sid_dest = atoi(row2[0]);
			}
			else
			{
				// Same reasoning as the empty 'M' result: no snapshot explains this away, and the article is
				// already in the pool, so its row was there when it loaded.
				log_error("op-log (mid = %d, aid = %d, type = %c) has no bbs row to read the destination SID from, "
						  "op-log processing is stalled here",
						  atoi(row[0]), p_article->aid, row[2][0]);

				sid_dest = 0;
				ret = -4;
			}
			mysql_free_result(rs2);
			rs2 = NULL;

			if (sid_dest > 0 && sid_dest != p_article->sid)
			{
				p_section_dest = section_list_find_by_sid(sid_dest);
				if (p_section_dest == NULL)
				{
					log_error("section_list_find_by_sid(%d) error: unknown section "
							  "(no section_config row, or its CID has no section_class row) "
							  "(op-log mid = %d, aid = %d, type = %c)",
							  sid_dest, atoi(row[0]), p_article->aid, row[2][0]);
					ret = ERR_UNKNOWN_SECTION; // Unknown section found
					break;
				}
				// acquire lock of dest section
				if ((ret = section_list_rw_lock(p_section_dest)) < 0)
				{
					log_error("section_list_rw_lock(sid = %d) error", p_section_dest->sid);
					break;
				}
				// Move topic
				if ((ret = section_list_move_topic(p_section, p_section_dest, p_article->aid)) < 0)
				{
					log_error("section_list_move_topic(src_sid=%d, dest_sid=%d, aid=%d) error (%d), retry in the next loop",
							  p_section->sid, p_section_dest->sid, p_article->aid, ret);
				}
				// release lock of dest section
				if (section_list_rw_unlock(p_section_dest) < 0)
				{
					log_error("section_list_rw_unlock(sid = %d) error", p_section_dest->sid);
					ret = -1;
				}
			}
			break;
		case 'C': // Change attachment count
		{
			TEXT_META attachments_meta;

			if (load_article_attachments_from_db(db, p_article->aid, &attachments_meta) < 0)
			{
				log_error("load_article_attachments_from_db(aid=%d) error", p_article->aid);
				ret = -5;
				break;
			}

			p_article->attachment_count = attachments_meta.attachment_count;

			if (article_cache_update_meta_attachments(VAR_ARTICLE_CACHE_DIR, p_article,
													  attachments_meta.attachments,
													  attachments_meta.attachment_count) < 0)
			{
				log_error("article_cache_update_meta_attachments(aid=%d) error", p_article->aid);
				ret = -5;
			}
			break;
		}
		case 'E': // Set article as excerption
			p_article->excerption = 1;
			break;
		case 'O': // Unset article as excerption
			p_article->excerption = 0;
			break;
		case 'F': // Set article on top
		case 'V': // Unset article on top
			p_article->ontop = (row[2][0] == 'F' ? 1 : 0);
			if (section_list_update_article_ontop(p_section, p_article) < 0)
			{
				log_error("section_list_update_article_ontop(sid=%d, aid=%d) error",
						  p_section->sid, p_article->aid);
			}
			break;
		case 'Z': // Set article as transship
			p_article->transship = 1;
			break;
		default:
			// log_error("Operation type=%s unknown, mid=%s", row[2], row[0]);
			break;
		}

		if (ret < 0)
		{
			break;
		}

		// Update MID with last successfully proceeded article_op_log
		section_list_set_last_article_op_log_mid(atoi(row[0]));
		op_log_blocked_mid = 0;
		op_log_blocked_ticks = 0;

		op_count++;
	}

	// release lock of last section
	if (p_section != NULL && last_sid != 0)
	{
		if ((ret_unlock = section_list_rw_unlock(p_section)) < 0)
		{
			log_error("section_list_rw_unlock(sid = %d) error", p_section->sid);
			if (ret >= 0)
			{
				ret = ret_unlock;
			}
		}
	}

cleanup:
	mysql_free_result(rs2);
	mysql_free_result(rs);
	mysql_close(db);

	return (ret < 0 ? ret : op_count);
}

static void section_list_ex_menu_set_cleanup(void)
{
	int i;

	for (i = 0; i < p_section_list_pool->section_count; i++)
	{
		if (p_section_list_pool->sections[i].ex_menu_tm > 0)
		{
			unload_menu(&(p_section_list_pool->sections[i].ex_menu_set));
		}
	}
}

static int load_unread_mail_from_db(int load_all, int32_t *p_watermark)
{
	MYSQL *db;
	int ret;

	db = db_open();
	if (db == NULL)
	{
		log_error("db_open() error");
		return -1;
	}

	if (load_all)
	{
		ret = mail_unread_load_all(db, p_watermark);
	}
	else
	{
		ret = mail_unread_load_incremental(db, p_watermark);
	}
	if (ret < 0)
	{
		log_error("mail_unread_load_%s() error (%d)", load_all ? "all" : "incremental", ret);
	}

	mysql_close(db);

	return ret;
}

int section_list_loader_launch(void)
{
	struct sigaction act = {0};
	int pid;
	int ret;
	int32_t last_aid;
	int article_count;
	int appended_count;
	int load_count;
	int last_mid;
	int watermark;
	int mail_unread_loaded = 0;
	int32_t mail_unread_watermark = 0;
	time_t tm_section_list_reload = 0;
	time_t tm_user_list_reload = time(NULL);
	time_t tm_user_online_list_reload = time(NULL);

	if (SYS_loader_process_count > 0 || section_list_loader_pid != 0)
	{
		log_error("section_list_loader already running, pid = %d", section_list_loader_pid);
		return -2;
	}

	pid = fork();

	if (pid > 0) // Parent process
	{
		SYS_loader_process_count = 1;
		section_list_loader_pid = pid;
		log_common("Section list loader process (pid = %d) start", pid);
		return 0;
	}
	else if (pid < 0) // Error
	{
		log_error("fork() error (%d)", errno);
		return -1;
	}

	// Child process
	SYS_child_process_count = 0;

	// Detach menu in shared memory
	detach_menu_shm(&bbs_menu);
	detach_menu_shm(&top10_menu);

	// Set signal handler
	act.sa_handler = SIG_IGN;
	if (sigaction(SIGHUP, &act, NULL) == -1)
	{
		log_error("set signal action of SIGHUP error: %d", errno);
	}
	act.sa_handler = SIG_DFL;
	if (sigaction(SIGCHLD, &act, NULL) == -1)
	{
		log_error("set signal action of SIGCHLD error: %d", errno);
	}
	act.sa_handler = loader_proc_sig_usr1_handler;
	if (sigaction(SIGUSR1, &act, NULL) == -1)
	{
		log_error("set signal action of SIGUSR1 error: %d", errno);
	}

	// Do section data loader periodically
	while (!SYS_server_exit)
	{
		tm_section_list_reload = time(NULL);

		if (SYS_conf_reload)
		{
			SYS_conf_reload = 0;

			// Load section config
			if (load_section_config_from_db(0) < 0)
			{
				log_error("load_section_config_from_db(0) error");
			}
			else
			{
				log_common("Reload section config successfully");
			}
		}

		if (!mail_unread_loaded)
		{
			if (load_unread_mail_from_db(1, &mail_unread_watermark) == 0)
			{
				mail_unread_loaded = 1;
				log_common("Unread mail map loaded, last_mid = %d", mail_unread_watermark);
			}
		}
		else
		{
			(void)load_unread_mail_from_db(0, &mail_unread_watermark);
		}

		// Load section articles
		article_count = article_block_article_count();

		do
		{
			last_aid = article_block_last_aid();

			if ((ret = append_articles_from_db(last_aid + 1, 0, LOAD_ARTICLE_COUNT_LIMIT, &appended_count)) < 0)
			{
				log_error("append_articles_from_db(start_aid = %d, global_lock = 0, limit = %d) error (%d)",
						  last_aid + 1, LOAD_ARTICLE_COUNT_LIMIT, ret);

				if (ret == ERR_UNKNOWN_SECTION)
				{
					SYS_conf_reload = 1; // Force reload section_list
				}
			}
		} while (ret == APPEND_ARTICLES_RETRY && !SYS_server_exit);

		load_count = article_block_article_count() - article_count;
		if (load_count > 0)
		{
			log_common("Incrementally load %d articles, last_aid = %d", load_count, article_block_last_aid());
		}

		if (SYS_server_exit)
		{
			break; // Skip the remaining stages, the loop exits and the exit tail runs
		}

		// Load article_op log
		last_mid = section_list_last_article_op_log_mid();

		do
		{
			if ((ret = apply_article_op_log_from_db(LOAD_ARTICLE_COUNT_LIMIT)) < 0)
			{
				log_error("apply_article_op_log_from_db(limit = %d) error (%d), next pass resumes after mid = %d",
						  LOAD_ARTICLE_COUNT_LIMIT, ret, section_list_last_article_op_log_mid());

				if (ret == ERR_UNKNOWN_SECTION)
				{
					SYS_conf_reload = 1; // Force reload section_list
				}
			}
		} while (ret == LOAD_ARTICLE_COUNT_LIMIT && !SYS_server_exit);

		watermark = section_list_last_article_op_log_mid();
		if (watermark > last_mid)
		{
			log_common("Proceeded %d article logs, last_mid = %d", watermark - last_mid, watermark);
		}

		if (SYS_server_exit)
		{
			break; // Skip the user-list reloads, the loop exits and the exit tail runs
		}

		// Reload user list
		if (time(NULL) - tm_user_list_reload >= BBS_user_list_load_interval)
		{
			if (user_list_pool_reload(0) < 0)
			{
				log_error("user_list_pool_reload(all_user) error");
			}

			if (user_stat_update() < 0)
			{
				log_error("user_stat_update() error");
			}

			tm_user_list_reload = time(NULL);
		}

		// Reload user online list
		if (time(NULL) - tm_user_online_list_reload >= BBS_user_online_list_load_interval)
		{
			if (user_list_pool_reload(1) < 0)
			{
				log_error("user_list_pool_reload(online_user) error");
			}

			tm_user_online_list_reload = time(NULL);
		}

		// Wait for BBS_section_list_load_interval seconds. This is the loop's floor, not a tail a failed
		// pass may skip: a section the section_class join drops never reloads, so retrying without it spins
		// on the same failure forever.
		while (!SYS_server_exit && time(NULL) - tm_section_list_reload < BBS_section_list_load_interval)
		{
			sleep(1);
		}
	}

	// Child process exit

	article_cache_cleanup();

	// gen_ex_menu cleanup
	section_list_ex_menu_set_cleanup();

	// Detach data pools shm
	detach_mail_unread_pool_shm();
	detach_section_list_shm();
	detach_article_block_shm();
	detach_trie_dict_shm();
	detach_user_list_pool_shm();

	log_common("Section list loader process exit normally");
	log_end();

	section_list_loader_pid = 0;

	lbbs_gcov_flush();
	_exit(0);

	return 0;
}

// Page layout: pages of page_size consecutive visible articles, followed by the
// ontop article copies. BBS_article_limit_per_page is just the historical size
// of the loader-built page groups used to index into the article list.
int query_section_articles(SECTION_LIST *p_section, int page_id, int page_size, const ARTICLE *p_articles[],
						   int *p_article_count, int *p_page_count, int *p_ontop_start_offset)
{
	ARTICLE *p_article;
	int ret = 0;
	int32_t start_index;
	int32_t visible_count;
	int32_t total_count;
	int normal_count;
	int page_item_count;
	int skip;
	int steps;
	int i;

	if (p_section == NULL || p_articles == NULL || p_article_count == NULL || p_page_count == NULL ||
		p_ontop_start_offset == NULL || page_size <= 0)
	{
		log_error("Invalid parameter error");
		return -1;
	}

	// acquire lock of section
	if ((ret = section_list_rd_lock(p_section)) < 0)
	{
		log_error("section_list_rd_lock(sid = %d) error", p_section->sid);
		return -2;
	}

	visible_count = p_section->visible_article_count;
	total_count = visible_count + p_section->ontop_article_count;

	*p_page_count = (int)((total_count + page_size - 1) / page_size);
	*p_article_count = 0;
	*p_ontop_start_offset = page_size;

	start_index = (int32_t)page_id * page_size;

	if (total_count == 0)
	{
		// empty section
	}
	else if (page_id < 0 || page_id >= *p_page_count)
	{
		log_debug("Invalid page_id=%d, not in range [0, %d)", page_id, *p_page_count);
		ret = -3;
	}
	else
	{
		page_item_count = (int)MIN((int32_t)page_size, total_count - start_index);
		normal_count = (int)MIN((int32_t)page_item_count, MAX((int32_t)0, visible_count - start_index));

		if (normal_count > 0)
		{
			p_article = p_section->p_page_first_article[start_index / BBS_article_limit_per_page];
			for (skip = (int)(start_index % BBS_article_limit_per_page), steps = p_section->article_count;
				 skip > 0 && steps > 0; steps--)
			{
				if (p_article->visible)
				{
					skip--;
				}
				p_article = p_article->p_next;
			}

			while (*p_article_count < normal_count && steps > 0)
			{
				if (p_article->visible)
				{
					p_articles[*p_article_count] = p_article;
					(*p_article_count)++;
				}
				p_article = p_article->p_next;
				steps--;
			}

			if (*p_article_count != normal_count)
			{
				log_error("Inconsistent visible article count %d detected in section %d page %d",
						  *p_article_count, p_section->sid, page_id);
			}
		}

		*p_ontop_start_offset = *p_article_count;

		// Append ontop articles
		i = (int)MAX((int32_t)0, start_index - visible_count);
		while (*p_article_count < page_item_count && i < p_section->ontop_article_count)
		{
			p_articles[*p_article_count] = p_section->p_ontop_articles[i++];
			(*p_article_count)++;
		}
	}

	// release lock of section
	if (section_list_rd_unlock(p_section) < 0)
	{
		log_error("section_list_rd_unlock(sid = %d) error", p_section->sid);
		ret = -2;
	}

	return ret;
}

int locate_article_in_section(SECTION_LIST *p_section, const ARTICLE *p_article_cur, int direction, int step,
							  int *p_page_id, int *p_visible_offset, int *p_article_count)
{
	const ARTICLE *p_article = NULL;
	const ARTICLE *p_article_last = NULL;
	ARTICLE *p_tmp;
	int32_t aid = 0;
	int page_id = 0;
	int offset = 0;
	int ret = 0;
	int i;

	if (p_section == NULL || p_article_cur == NULL || p_page_id == NULL || p_visible_offset == NULL || p_article_count == NULL)
	{
		log_error("NULL pointer error");
		return -1;
	}

	// acquire lock of section
	if ((ret = section_list_rd_lock(p_section)) < 0)
	{
		log_error("section_list_rd_lock(sid = %d) error", p_section->sid);
		return -2;
	}

	if (direction == 0)
	{
		aid = p_article_cur->aid;
	}
	else if (direction == 1)
	{
		for (p_article_last = p_article_cur, p_article = p_article_cur->p_topic_next;
			 step > 0 && p_article->aid > p_article_cur->aid;
			 p_article = p_article->p_topic_next)
		{
			if (p_article->visible)
			{
				step--;
				p_article_last = p_article;
			}
		}
		p_article = p_article_last;

		aid = (p_article->aid > p_article_cur->aid && p_article->visible ? p_article->aid : 0);
	}
	else if (direction == -1)
	{
		for (p_article_last = p_article_cur, p_article = p_article_cur->p_topic_prior;
			 step > 0 && p_article->aid < p_article_cur->aid;
			 p_article = p_article->p_topic_prior)
		{
			if (p_article->visible)
			{
				step--;
				p_article_last = p_article;
			}
		}
		p_article = p_article_last;

		aid = (p_article->aid < p_article_cur->aid && p_article->visible ? p_article->aid : 0);
	}

	p_article = NULL;

	if (aid > 0)
	{
		p_article = section_list_find_article_with_offset(p_section, aid, &page_id, &offset, &p_tmp);
		if (p_article != NULL)
		{
			*p_article_count = (page_id >= p_section->page_count - 1 ? p_section->last_page_visible_article_count : BBS_article_limit_per_page);

			p_article = p_section->p_page_first_article[page_id];
			for (i = 0; i < *p_article_count && p_article != NULL;)
			{
				if (p_article->visible)
				{
					if (p_article->aid == aid)
					{
						*p_page_id = page_id;
						*p_visible_offset = i;
						break;
					}
					i++;
					if (i >= *p_article_count)
					{
						log_error("Visible article (aid=%d) not found in page %d", aid, page_id);
						p_article = NULL;
						break;
					}
				}

				p_article = p_article->p_next;
				if (p_article == p_section->p_page_first_article[page_id])
				{
					log_error("Dead loop detected at page=%d, article_count=%d", page_id, *p_article_count);
					break;
				}
			}

			// Include ontop articles
			*p_article_count = section_list_page_article_count_with_ontop(p_section, page_id);
		}
	}

	// release lock of section
	if (section_list_rd_unlock(p_section) < 0)
	{
		log_error("section_list_rd_unlock(sid = %d) error", p_section->sid);
		ret = -2;
	}

	return (ret < 0 ? ret : (p_article == NULL ? 0 : 1));
}

int last_article_in_section(SECTION_LIST *p_section, const ARTICLE **pp_article)
{
	int ret = 0;

	const ARTICLE *p_article;

	if (p_section == NULL || pp_article == NULL)
	{
		log_error("NULL pointer error");
		return -1;
	}

	*pp_article = NULL;

	// acquire lock of section
	if ((ret = section_list_rd_lock(p_section)) < 0)
	{
		log_error("section_list_rd_lock(sid = %d) error", p_section->sid);
		return -2;
	}

	for (p_article = p_section->p_article_tail;
		 p_article && p_article != p_section->p_article_head && !p_article->visible;
		 p_article = p_article->p_prior)
		;

	if (p_article && p_article->visible)
	{
		*pp_article = p_article;
		ret = 1;
	}

	// release lock of section
	if (section_list_rd_unlock(p_section) < 0)
	{
		log_error("section_list_rd_unlock(sid = %d) error", p_section->sid);
		ret = -2;
	}

	return ret;
}

int scan_unread_article_in_section(SECTION_LIST *p_section, const ARTICLE *p_article_cur, const ARTICLE **pp_article_unread)
{
	ARTICLE *p_article;
	int ret = 0;

	if (p_section == NULL || p_article_cur == NULL || pp_article_unread == NULL)
	{
		log_error("NULL pointer error");
		return -1;
	}

	if (p_article_cur->sid != p_section->sid)
	{
		log_error("Inconsistent SID");
		return -1;
	}

	// acquire lock of section
	if ((ret = section_list_rd_lock(p_section)) < 0)
	{
		log_error("section_list_rd_lock(sid = %d) error", p_section->sid);
		return -2;
	}

	*pp_article_unread = NULL;

	for (p_article = p_article_cur->p_next; p_article != NULL && p_article != p_article_cur; p_article = p_article->p_next)
	{
		if (p_article->visible && p_article->uid != BBS_priv.uid && !article_view_log_is_viewed(p_article->aid, &BBS_article_view_log))
		{
			*pp_article_unread = p_article;
			break;
		}
	}

	// release lock of section
	if (section_list_rd_unlock(p_section) < 0)
	{
		log_error("section_list_rd_unlock(sid = %d) error", p_section->sid);
		return -2;
	}

	return (p_article != NULL && p_article != p_article_cur ? 1 : 0);
}

int scan_article_in_section_by_uid(SECTION_LIST *p_section, const ARTICLE *p_article_cur,
								   int direction, int32_t uid, const ARTICLE **pp_article)
{
	ARTICLE *p_article;
	int ret = 0;

	if (p_section == NULL || p_article_cur == NULL || pp_article == NULL)
	{
		log_error("NULL pointer error");
		return -1;
	}

	if (p_article_cur->sid != p_section->sid)
	{
		log_error("Inconsistent SID");
		return -1;
	}

	// acquire lock of section
	if ((ret = section_list_rd_lock(p_section)) < 0)
	{
		log_error("section_list_rd_lock(sid = %d) error", p_section->sid);
		return -2;
	}

	*pp_article = NULL;

	if (direction >= 0)
	{
		for (p_article = p_article_cur->p_next; p_article != NULL && p_article != p_article_cur; p_article = p_article->p_next)
		{
			if (p_article->visible && p_article->uid == uid)
			{
				*pp_article = p_article;
				break;
			}
		}
	}
	else // direction < 0
	{
		for (p_article = p_article_cur->p_prior; p_article != NULL && p_article != p_article_cur; p_article = p_article->p_prior)
		{
			if (p_article->visible && p_article->uid == uid)
			{
				*pp_article = p_article;
				break;
			}
		}
	}

	// release lock of section
	if (section_list_rd_unlock(p_section) < 0)
	{
		log_error("section_list_rd_unlock(sid = %d) error", p_section->sid);
		return -2;
	}

	return (p_article != NULL && p_article != p_article_cur ? 1 : 0);
}

int scan_article_in_section_by_username(SECTION_LIST *p_section, const ARTICLE *p_article_cur,
										int direction, const char *username, const ARTICLE **pp_article)
{
	ARTICLE *p_article;
	int ret = 0;

	if (p_section == NULL || p_article_cur == NULL || username == NULL || pp_article == NULL)
	{
		log_error("NULL pointer error");
		return -1;
	}

	if (p_article_cur->sid != p_section->sid)
	{
		log_error("Inconsistent SID");
		return -1;
	}

	// acquire lock of section
	if ((ret = section_list_rd_lock(p_section)) < 0)
	{
		log_error("section_list_rd_lock(sid = %d) error", p_section->sid);
		return -2;
	}

	*pp_article = NULL;

	if (direction >= 0)
	{
		for (p_article = p_article_cur->p_next; p_article != NULL && p_article != p_article_cur; p_article = p_article->p_next)
		{
			if (p_article->visible && strcasecmp(p_article->username, username) == 0)
			{
				*pp_article = p_article;
				break;
			}
		}
	}
	else // direction < 0
	{
		for (p_article = p_article_cur->p_prior; p_article != NULL && p_article != p_article_cur; p_article = p_article->p_prior)
		{
			if (p_article->visible && strcasecmp(p_article->username, username) == 0)
			{
				*pp_article = p_article;
				break;
			}
		}
	}

	// release lock of section
	if (section_list_rd_unlock(p_section) < 0)
	{
		log_error("section_list_rd_unlock(sid = %d) error", p_section->sid);
		return -2;
	}

	return (p_article != NULL && p_article != p_article_cur ? 1 : 0);
}

int scan_article_in_section_by_title(SECTION_LIST *p_section, const ARTICLE *p_article_cur,
									 int direction, const char *title, const ARTICLE **pp_article)
{
	ARTICLE *p_article;
	int ret = 0;

	if (p_section == NULL || p_article_cur == NULL || title == NULL || pp_article == NULL)
	{
		log_error("NULL pointer error");
		return -1;
	}

	if (p_article_cur->sid != p_section->sid)
	{
		log_error("Inconsistent SID");
		return -1;
	}

	// acquire lock of section
	if ((ret = section_list_rd_lock(p_section)) < 0)
	{
		log_error("section_list_rd_lock(sid = %d) error", p_section->sid);
		return -2;
	}

	*pp_article = NULL;

	if (direction >= 0)
	{
		for (p_article = p_article_cur->p_next; p_article != NULL && p_article != p_article_cur; p_article = p_article->p_next)
		{
			if (p_article->visible && strcasestr(p_article->title, title) != NULL)
			{
				*pp_article = p_article;
				break;
			}
		}
	}
	else // direction < 0
	{
		for (p_article = p_article_cur->p_prior; p_article != NULL && p_article != p_article_cur; p_article = p_article->p_prior)
		{
			if (p_article->visible && strcasestr(p_article->title, title) != NULL)
			{
				*pp_article = p_article;
				break;
			}
		}
	}

	// release lock of section
	if (section_list_rd_unlock(p_section) < 0)
	{
		log_error("section_list_rd_unlock(sid = %d) error", p_section->sid);
		return -2;
	}

	return (p_article != NULL && p_article != p_article_cur ? 1 : 0);
}

int get_section_ex_menu_set(SECTION_LIST *p_section, MENU_SET *p_ex_menu_set)
{
	int ret = 0;

	if (p_section == NULL || p_ex_menu_set == NULL)
	{
		log_error("NULL pointer error");
		return -1;
	}

	// acquire lock of section
	if ((ret = section_list_rd_lock(p_section)) < 0)
	{
		log_error("section_list_rd_lock(sid = %d) error", p_section->sid);
		return -2;
	}

	memcpy(p_ex_menu_set, &(p_section->ex_menu_set), sizeof(p_section->ex_menu_set));

	// release lock of section
	if (section_list_rd_unlock(p_section) < 0)
	{
		log_error("section_list_rd_unlock(sid = %d) error", p_section->sid);
		ret = -2;
	}

	return ret;
}
