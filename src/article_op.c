/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * article_op
 *   - basic operations of articles
 *
 * Copyright (C) 2004-2005, 2025-2026  Ling YE <leaflet@leafok.com>
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "article_op.h"
#include "bbs.h"
#include "database.h"
#include "io.h"
#include "log.h"
#include "lru_cache.h"
#include "screen.h"
#include "user_priv.h"
#include <stdlib.h>

enum
{
	// a session toggles a handful of flags per screen, so this window never has to evict in practice
	EXCERPTION_CACHE_CAPACITY = 100,
	// the cached value carries the flag in the low byte and the op-log MID that makes the
	// shared-memory copy correct above it
	EXCERPTION_CACHE_MID_SHIFT = 8,
};

// Created on the first toggle, which always happens inside a forked session process, so no
// process ever inherits a populated cache and nothing is shared between processes
static LRU_CACHE *p_article_excerption_cache = NULL;

static int article_excerption_cache_set(int32_t aid, int mid, int8_t set)
{
	int64_t value;

	if (mid <= 0)
	{
		// nothing is queued for the loader to reconcile, so there is no lag to hide
		return 0;
	}

	if (p_article_excerption_cache == NULL)
	{
		p_article_excerption_cache = lru_cache_create(EXCERPTION_CACHE_CAPACITY);
		if (p_article_excerption_cache == NULL)
		{
			log_error("lru_cache_create(%d) error, the process-local flag view stays disabled", EXCERPTION_CACHE_CAPACITY);
			return -1;
		}
	}

	// the entry carries the MID whose replay makes the shared-memory copy correct, so it stops winning
	// the moment the loader passes it. The mids a process writes never decrease, so the expired entries
	// are exactly the ones at the queue head and the capacity reclaims them first
	value = ((int64_t)mid << EXCERPTION_CACHE_MID_SHIFT) | (set ? 1 : 0);

	if (lru_cache_set(p_article_excerption_cache, (uint64_t)aid, value) < 0)
	{
		log_error("lru_cache_set(aid=%d, mid=%d, set=%d) error", aid, mid, set);
		return -2;
	}

	return 0;
}

int8_t article_excerption_of(const ARTICLE *p_article)
{
	int64_t value = 0;
	int ret;

	if (p_article == NULL)
	{
		log_error("NULL pointer error");
		return 0;
	}

	if (p_article_excerption_cache != NULL)
	{
		ret = lru_cache_get(p_article_excerption_cache, (uint64_t)p_article->aid, &value);
		if (ret == 1)
		{
			// the entry only has to outlive the operation whose database change the loader has not
			// applied yet, so an expired entry just stops overriding and its node is reclaimed from the
			// queue head once the window is full
			if (section_list_last_article_op_log_mid() < (int)(value >> EXCERPTION_CACHE_MID_SHIFT))
			{
				return (int8_t)(value & 1);
			}
		}
		else if (ret < 0)
		{
			log_error("lru_cache_get(aid=%d) error, falling back to the shared-memory flag", p_article->aid);
		}
	}

	return p_article->excerption;
}

int display_article_meta(int32_t aid)
{
	clearscr();
	moveto(3, 1);
	prints("Web版 文章链接: ");
	moveto(4, 1);
	prints("https://%s/bbs/view_article.php?id=%d#%d", BBS_server, aid, aid);
	press_any_key();

	return 0;
}

int article_excerption_set(SECTION_LIST *p_section, int32_t aid, int8_t set)
{
	MYSQL *db = NULL;
	MYSQL_RES *rs = NULL;
	MYSQL_ROW row;
	char sql[SQL_BUFFER_LEN];
	int ret = 0;
	int uid = 0;
	int tid = 0;
	int sid = 0;
	int mid = 0;
	int8_t transship = 0;
	int8_t excerption = 0;

	if (p_section == NULL)
	{
		log_error("NULL pointer error");
		ret = -1;
		goto cleanup;
	}

	if (set)
	{
		set = 1;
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
			 "SELECT UID, TID, SID, transship, excerption FROM bbs "
			 "WHERE AID = %d AND visible FOR UPDATE",
			 aid);
	if (mysql_query(db, sql) != 0)
	{
		log_error("Query article error: %s", mysql_error(db));
		ret = -2;
		goto cleanup;
	}

	if ((rs = mysql_store_result(db)) == NULL)
	{
		log_error("Get article data failed");
		ret = -2;
		goto cleanup;
	}

	if ((row = mysql_fetch_row(rs)))
	{
		uid = atoi(row[0]);
		tid = atoi(row[1]);
		sid = atoi(row[2]);
		transship = (int8_t)atoi(row[3]);
		excerption = (int8_t)atoi(row[4]);
	}
	else
	{
		log_error("Article not found: aid=%d", aid);
		ret = -2;
		goto cleanup;
	}
	mysql_free_result(rs);
	rs = NULL;

	if (p_section->sid != sid)
	{
		log_error("Inconsistent SID of article (aid=%d): %d!=%d", aid, p_section->sid, sid);
		ret = -2;
		goto cleanup;
	}

	// Check if already set
	if (excerption != set)
	{
		snprintf(sql, sizeof(sql),
				 "UPDATE bbs SET excerption = %d WHERE AID = %d",
				 set, aid);
		if (mysql_query(db, sql) != 0)
		{
			log_error("Set excerption error: %s", mysql_error(db));
			ret = -2;
			goto cleanup;
		}

		// Clear gen_ex if unset excerption
		if (set == 0)
		{
			snprintf(sql, sizeof(sql),
					 "UPDATE bbs SET gen_ex = 0, static = 0 WHERE AID = %d OR TID = %d",
					 aid, aid);

			if (mysql_query(db, sql) != 0)
			{
				log_error("Set gen_ex error: %s", mysql_error(db));
				ret = -2;
				goto cleanup;
			}

			// Delete ex_dir path if head of thread
			if (tid == 0)
			{
				snprintf(sql, sizeof(sql),
						 "DELETE FROM ex_file WHERE AID = %d",
						 aid);

				if (mysql_query(db, sql) != 0)
				{
					log_error("Delete ex_file error: %s", mysql_error(db));
					ret = -2;
					goto cleanup;
				}
			}
		}

		// Change UID of attachments
		snprintf(sql, sizeof(sql),
				 "UPDATE upload_file SET UID = %d "
				 "WHERE ref_AID = %d AND deleted = 0",
				 (set ? 0 : uid), aid);
		if (mysql_query(db, sql) != 0)
		{
			log_error("Set attachment status error: %s", mysql_error(db));
			ret = -2;
			goto cleanup;
		}

		// Modify exp
		if (checkpriv(&BBS_priv, sid, S_GETEXP)) // Except in test section
		{
			snprintf(sql, sizeof(sql),
					 "UPDATE user_pubinfo SET exp = exp + %d WHERE UID = %d",
					 (set ? 1 : -1) * (tid == 0 ? (transship ? 20 : 50) : 10), uid);

			if (mysql_query(db, sql) != 0)
			{
				log_error("Change exp error: %s", mysql_error(db));
				ret = -2;
				goto cleanup;
			}
		}

		// Add log
		snprintf(sql, sizeof(sql),
				 "INSERT INTO bbs_article_op(AID, UID, type, op_dt, op_ip) "
				 "VALUES(%d, %d, '%c', NOW(), '%s')",
				 aid, BBS_priv.uid, (set ? 'E' : 'O'), hostaddr_client);

		if (mysql_query(db, sql) != 0)
		{
			log_error("Add log error: %s", mysql_error(db));
			ret = -2;
			goto cleanup;
		}

		// the loader stops at this MID once it has made the shared-memory copy correct
		mid = (int)mysql_insert_id(db);
	}

	if (mid == 0)
	{
		// The database already held the flag, so no operation of ours is queued: expire with whatever
		// reconciliation the loader has pending, which is where a differing shared-memory copy comes from
		int watermark = section_list_last_article_op_log_mid();

		mid = (watermark < 0 ? 0 : watermark + 1);
	}

	if (article_excerption_cache_set(aid, mid, set) < 0)
	{
		log_error("article_excerption_cache_set(aid=%d, mid=%d, set=%d) error", aid, mid, set);
		ret = -3;

		goto cleanup;
	}

	// Commit transaction
	if (mysql_query(db, "COMMIT") != 0)
	{
		log_error("Mysqli error: %s", mysql_error(db));

		// Cleanup cache to avoid data inconsistency

		if (p_article_excerption_cache != NULL &&
			lru_cache_del(p_article_excerption_cache, (uint64_t)aid) < 0)
		{
			log_error("lru_cache_del(aid=%d) error", aid);
			ret = -3;

			goto cleanup;
		}

		ret = 0;
	}
	else
	{
		ret = 1; // Success
	}

cleanup:
	mysql_free_result(rs);
	mysql_close(db);

	return ret;
}
