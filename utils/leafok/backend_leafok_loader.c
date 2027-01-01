/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * backend_leafok_loader
 *   - leafok_bbs MySQL loader passes for LBBS
 *
 * Copyright (C) 2004-2005, 2025-2027  Ling YE <leaflet@leafok.com>
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "backend_leafok_loader.h"
#include "article_cache.h"
#include "bbs.h"
#include "database.h"
#include "ip_mask.h"
#include "log.h"
#include "mail_unread.h"
#include "menu.h"
#include "section_list_loader.h"
#include "user_list.h"
#include "user_priv.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

// How many passes in a row the same op-log row has blocked the queue on. This is an alarm threshold, not
// instance state: a restarted loader is allowed to give the queue one more grace window before it complains.
static int op_log_blocked_mid;
static int op_log_blocked_ticks;

static int mail_unread_loaded;
static int32_t mail_unread_watermark;
static time_t tm_user_list_reload;
static time_t tm_user_online_list_reload;

static void copy_utf8_limit(char *dst, size_t dst_size, const char *src)
{
	const unsigned char *p = (const unsigned char *)(src != NULL ? src : "");
	size_t n = 0;

	if (dst_size == 0)
	{
		return;
	}

	dst[dst_size - 1] = '\0';

	while (*p != 0 && n + 1 < dst_size)
	{
		size_t clen = 1;
		unsigned char c = *p;

		if ((c & 0xe0) == 0xc0)
		{
			clen = 2;
		}
		else if ((c & 0xf0) == 0xe0)
		{
			clen = 3;
		}
		else if ((c & 0xf8) == 0xf0)
		{
			clen = 4;
		}
		if (n + clen >= dst_size)
		{
			break;
		}
		{
			size_t i;
			for (i = 1; i < clen; i++)
			{
				if ((p[i] & 0xc0) != 0x80)
				{
					clen = 1;
					break;
				}
			}
		}
		memcpy(dst + n, p, clen);
		n += clen;
		p += clen;
	}
	dst[n] = '\0';
}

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

int load_section_config_from_db(int update_gen_ex)
{
	MYSQL *db = NULL;
	MYSQL_RES *rs = NULL, *rs2 = NULL;
	MYSQL_ROW row, row2;
	char sql[SQL_BUFFER_LEN];
	int32_t sid;
	char master_list[(BBS_username_max_len + 1) * 3 + 1];
	SECTION_CLASS classes[BBS_max_class];
	SECTION_LIST *p_section;
	char ex_menu_conf[FILE_PATH_LEN];
	int class_cnt = 0;
	int need_reorder = 0;
	int ret = 0;
	int ret_sync;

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
			 "UNIX_TIMESTAMP(ex_menu_tm) AS ex_menu_tm, "
			 "section_config.sort_order, section_class.cname, section_class.title, section_class.sort_order, "
			 "(SELECT COUNT(*) FROM bbs WHERE bbs.SID = section_config.SID AND bbs.visible AND bbs.gen_ex) AS ex_article_count "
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
		int created = 0;
		int old_class_id = 0;
		int old_section_sort_order = 0;
		int32_t class_id;
		int class_idx;

		sid = atoi(row[0]);
		class_id = atoi(row[3]);

		for (class_idx = 0; class_idx < class_cnt; class_idx++)
		{
			if (classes[class_idx].cid == class_id)
			{
				break;
			}
		}
		if (class_idx >= class_cnt)
		{
			if (class_cnt >= BBS_max_class)
			{
				log_error("section class count reach limit %d >= %d", class_cnt, BBS_max_class);
				ret = -5;
				break;
			}
			memset(&classes[class_idx], 0, sizeof(classes[class_idx]));
			classes[class_idx].cid = class_id;
			class_cnt++;
		}
		classes[class_idx].sort_order = (int32_t)(row[11] != NULL ? atoi(row[11]) : 0);
		copy_utf8_limit(classes[class_idx].name, sizeof(classes[class_idx].name), row[9]);
		copy_utf8_limit(classes[class_idx].title, sizeof(classes[class_idx].title), row[10]);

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
			created = 1;
			need_reorder = 1;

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

			old_class_id = p_section->class_id;
			old_section_sort_order = p_section->section_sort_order;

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

		p_section->class_id = class_id;
		p_section->read_user_level = atoi(row[4]);
		p_section->write_user_level = atoi(row[5]);
		p_section->enable = (int8_t)atoi(row[6]);
		p_section->section_sort_order = (int32_t)(row[8] != NULL ? atoi(row[8]) : 0);
		p_section->ex_article_count = (int32_t)(row[12] != NULL ? atoi(row[12]) : 0);
		if (!created &&
			(p_section->class_id != old_class_id ||
			 p_section->section_sort_order != old_section_sort_order))
		{
			need_reorder = 1;
		}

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

	// Only class table changes or a new section / changed section order require the shared
	// order index to be rebuilt; section_list_sync_classes takes the global lock only then.
	ret_sync = section_list_sync_classes(classes, class_cnt, need_reorder);
	if (ret_sync < 0)
	{
		log_error("section_list_sync_classes() error (%d)", ret_sync);
		if (ret >= 0)
		{
			ret = ret_sync;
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

int backend_leafok_loader_init(void)
{
	op_log_blocked_mid = 0;
	op_log_blocked_ticks = 0;
	mail_unread_loaded = 0;
	mail_unread_watermark = 0;
	tm_user_list_reload = time(NULL);
	tm_user_online_list_reload = tm_user_list_reload;

	return 0;
}

void backend_leafok_loader_cleanup(void)
{
}

int backend_leafok_loader_load_sections(int update_gen_ex)
{
	return load_section_config_from_db(update_gen_ex);
}

int backend_leafok_loader_initial_sync(void)
{
	int ret;
	int32_t last_aid;
	int32_t start_aid;
	int appended_count;

	if (user_list_reload() < 0)
	{
		log_error("user_list_reload() error");
		return -1;
	}
	if (user_online_list_reload() < 0)
	{
		log_error("user_online_list_reload() error");
		return -1;
	}

	// The boot seed is what keeps a restarted loader from walking the whole op log, so name the watermark
	// it picked and call out the consequence when it could not be read.
	if ((ret = set_last_article_op_log_from_db()) < 0)
	{
		log_error("set_last_article_op_log_from_db() error (%d): the op-log watermark stays at 0, "
				  "the section list loader will replay bbs_article_op from the beginning",
				  ret);
	}
	else
	{
		log_common("Op-log watermark seeded to %d", ret);
	}

	// Load section articles
	last_aid = 0;
	do
	{
		start_aid = last_aid + 1;

		if ((ret = append_articles_from_db(start_aid, 1, LOAD_ARTICLE_COUNT_LIMIT, &appended_count)) < 0)
		{
			log_error("append_articles_from_db(start_aid = %d, global_lock = 1, limit = %d) error (%d), refusing to start",
					  start_aid, LOAD_ARTICLE_COUNT_LIMIT, ret);
			return ret;
		}

		last_aid = article_block_last_aid();
	} while (ret == APPEND_ARTICLES_RETRY);

	// An article pool with no block yet reports -1, which here means nothing was loaded
	ret = article_block_article_count();
	log_common("Initially load %d articles, last_aid = %d", (ret < 0 ? 0 : ret), article_block_last_aid());

	if ((ret = user_stat_update()) < 0)
	{
		log_error("user_stat_update() error");
		return ret;
	}

	return 0;
}

int backend_leafok_loader_poll(void)
{
	int ret;
	int reload = 0;
	int article_count;
	int appended_count;
	int load_count;
	int32_t last_aid;
	int last_mid;
	int watermark;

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
				reload = 1;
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
		return (reload ? BBS_BACKEND_LOADER_POLL_RELOAD_SECTIONS : BBS_BACKEND_LOADER_POLL_OK);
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
				reload = 1;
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
		return (reload ? BBS_BACKEND_LOADER_POLL_RELOAD_SECTIONS : BBS_BACKEND_LOADER_POLL_OK);
	}

	// Reload user list
	if (time(NULL) - tm_user_list_reload >= BBS_user_list_load_interval)
	{
		if (user_list_reload() < 0)
		{
			log_error("user_list_reload() error");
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
		if (user_online_list_reload() < 0)
		{
			log_error("user_online_list_reload() error");
		}

		tm_user_online_list_reload = time(NULL);
	}

	return (reload ? BBS_BACKEND_LOADER_POLL_RELOAD_SECTIONS : BBS_BACKEND_LOADER_POLL_OK);
}
