/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * backend_leafok_user_list
 *   - leafok_bbs MySQL user list and online user list backend for LBBS
 *
 * Copyright (C) 2004-2005, 2025-2027  Ling YE <leaflet@leafok.com>
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "backend_leafok_user_list.h"
#include "common.h"
#include "database.h"
#include "log.h"
#include "user_list.h"
#include <stdlib.h>
#include <string.h>

int backend_leafok_user_list_load(USER_LIST *p_list)
{
	MYSQL *db = NULL;
	MYSQL_RES *rs = NULL;
	MYSQL_ROW row;
	char sql[SQL_BUFFER_LEN];
	int ret = 0;
	int i;
	size_t intro_buf_offset;
	size_t intro_len;
	const char *intro;

	if (p_list == NULL)
	{
		log_error("NULL pointer error");
		return -1;
	}

	db = db_open();
	if (db == NULL)
	{
		log_error("db_open() error");
		return -1;
	}

	snprintf(sql, sizeof(sql),
			 "SELECT user_list.UID AS UID, username, nickname, gender, gender_pub, life, exp, visit_count, "
			 "UNIX_TIMESTAMP(signup_dt), UNIX_TIMESTAMP(last_login_dt), UNIX_TIMESTAMP(last_logout_dt), "
			 "UNIX_TIMESTAMP(birthday), `introduction` "
			 "FROM user_list INNER JOIN user_pubinfo ON user_list.UID = user_pubinfo.UID "
			 "INNER JOIN user_reginfo ON user_list.UID = user_reginfo.UID "
			 "WHERE enable ORDER BY username");

	if (mysql_query(db, sql) != 0)
	{
		log_error("Query user info error: %s", mysql_error(db));
		ret = -2;
		goto cleanup;
	}

	if ((rs = mysql_use_result(db)) == NULL)
	{
		log_error("Get user info data failed");
		ret = -2;
		goto cleanup;
	}

	intro_buf_offset = 0;
	i = 0;
	while ((row = mysql_fetch_row(rs)))
	{
		if (i >= BBS_max_user_count)
		{
			log_error("Too many users, exceed limit %d", BBS_max_user_count);
			break;
		}

		memset(&p_list->users[i], 0, sizeof(p_list->users[i]));
		p_list->users[i].id = i;
		p_list->users[i].uid = atoi(row[0]);
		strncpy(p_list->users[i].username, (row[1] == NULL ? "" : row[1]), sizeof(p_list->users[i].username) - 1);
		p_list->users[i].username[sizeof(p_list->users[i].username) - 1] = '\0';
		strncpy(p_list->users[i].nickname, (row[2] == NULL ? "" : row[2]), sizeof(p_list->users[i].nickname) - 1);
		p_list->users[i].nickname[sizeof(p_list->users[i].nickname) - 1] = '\0';
		p_list->users[i].gender = (row[3] == NULL ? '\0' : row[3][0]);
		p_list->users[i].gender_pub = (int8_t)(row[4] == NULL ? 0 : atoi(row[4]));
		p_list->users[i].life = (row[5] == NULL ? 0 : atoi(row[5]));
		p_list->users[i].exp = (row[6] == NULL ? 0 : atoi(row[6]));
		p_list->users[i].visit_count = (row[7] == NULL ? 0 : atoi(row[7]));
		p_list->users[i].signup_dt = db_row_time(row[8]);
		p_list->users[i].last_login_dt = db_row_time(row[9]);
		p_list->users[i].last_logout_dt = db_row_time(row[10]);
		p_list->users[i].birthday = db_row_time(row[11]);

		intro = (row[12] == NULL ? "" : row[12]);
		intro_len = strnlen(intro, BBS_user_intro_max_len);
		if (intro_buf_offset + intro_len + 1 <= sizeof(p_list->user_intro_buf))
		{
			memcpy(p_list->user_intro_buf + intro_buf_offset, intro, intro_len + 1);
			p_list->users[i].intro = p_list->user_intro_buf + intro_buf_offset;
			intro_buf_offset += (intro_len + 1);
		}
		else
		{
			log_error("OOM for user introduction: len=%zu, i=%d", intro_len, i);
			p_list->users[i].intro = "";
		}

		i++;
	}
	mysql_free_result(rs);
	rs = NULL;

	p_list->user_count = i;

	log_debug("Loaded %d users", p_list->user_count);

cleanup:
	mysql_free_result(rs);
	if (db != NULL)
	{
		mysql_close(db);
	}

	return ret;
}

int backend_leafok_user_online_list_load(USER_ONLINE_LIST *p_online_list, int *p_login_count)
{
	MYSQL *db = NULL;
	MYSQL_RES *rs = NULL;
	MYSQL_ROW row;
	char sql[SQL_BUFFER_LEN];
	int ret = 0;
	int i;
	int guest_cnt;
	int too_many_logged = 0;
	int uid;
	USER_INFO user_info;

	if (p_online_list == NULL)
	{
		log_error("NULL pointer error");
		return -1;
	}

	db = db_open();
	if (db == NULL)
	{
		log_error("db_open() error");
		return -1;
	}

	snprintf(sql, sizeof(sql),
			 "SELECT SID, UID, ip, current_action, UNIX_TIMESTAMP(login_tm), "
			 "UNIX_TIMESTAMP(last_tm) FROM user_online "
			 "WHERE last_tm >= SUBDATE(NOW(), INTERVAL %d SECOND) "
			 "ORDER BY last_tm DESC",
			 BBS_user_off_line);

	if (mysql_query(db, sql) != 0)
	{
		log_error("Query user online error: %s", mysql_error(db));
		ret = -2;
		goto cleanup;
	}

	if ((rs = mysql_use_result(db)) == NULL)
	{
		log_error("Get user online data failed");
		ret = -2;
		goto cleanup;
	}

	i = 0;
	guest_cnt = 0;
	while ((row = mysql_fetch_row(rs)))
	{
		uid = atoi((row[1] == NULL ? "0" : row[1]));
		if (uid == 0) // guest
		{
			guest_cnt++;
			continue;
		}
		if (i >= BBS_max_user_online_count)
		{
			if (!too_many_logged)
			{
				log_error("Too many online users, exceed limit %d", BBS_max_user_online_count);
				too_many_logged = 1;
			}
			continue;
		}
		if (query_user_info_by_uid(uid, &user_info, NULL, 0) <= 0)
		{
			log_error("query_user_info_by_uid(%d) error", uid);
			continue;
		}

		memset(&p_online_list->users[i], 0, sizeof(p_online_list->users[i]));
		p_online_list->users[i].id = i;
		p_online_list->users[i].user_info = user_info;
		p_online_list->users[i].user_info.id = i;
		p_online_list->users[i].user_info.intro = "";
		strncpy(p_online_list->users[i].session_id, (row[0] == NULL ? "" : row[0]),
				sizeof(p_online_list->users[i].session_id) - 1);
		p_online_list->users[i].session_id[sizeof(p_online_list->users[i].session_id) - 1] = '\0';
		strncpy(p_online_list->users[i].ip, (row[2] == NULL ? "" : row[2]),
				sizeof(p_online_list->users[i].ip) - 1);
		p_online_list->users[i].ip[sizeof(p_online_list->users[i].ip) - 1] = '\0';
		strncpy(p_online_list->users[i].current_action, (row[3] == NULL ? "" : row[3]),
				sizeof(p_online_list->users[i].current_action) - 1);
		p_online_list->users[i].current_action[sizeof(p_online_list->users[i].current_action) - 1] = '\0';
		p_online_list->users[i].current_action_title = NULL;
		p_online_list->users[i].login_tm = db_row_time(row[4]);
		p_online_list->users[i].last_tm = db_row_time(row[5]);
		i++;
	}
	mysql_free_result(rs);
	rs = NULL;

	p_online_list->user_count = i;
	p_online_list->guest_count = guest_cnt;

	if (p_login_count != NULL)
	{
		if (mysql_query(db, "SELECT ID FROM user_login_log ORDER BY ID DESC LIMIT 1") != 0)
		{
			log_error("Query user_login_log error: %s", mysql_error(db));
			ret = -2;
			goto cleanup;
		}
		if ((rs = mysql_store_result(db)) == NULL)
		{
			log_error("Get user_login_log data failed");
			ret = -2;
			goto cleanup;
		}
		if ((row = mysql_fetch_row(rs)) != NULL)
		{
			*p_login_count = atoi(row[0]);
		}
		else
		{
			*p_login_count = 0;
		}
		mysql_free_result(rs);
		rs = NULL;
	}

cleanup:
	mysql_free_result(rs);
	if (db != NULL)
	{
		mysql_close(db);
	}

	return ret;
}
