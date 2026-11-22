/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * user_info_update
 *   - update user information
 *
 * Copyright (C) 2004-2025  Leaflet <leaflet@leafok.com>
 *
 * Author:                  ytht <2391669999@qq.com>
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "bbs.h"
#include "bwf.h"
#include "database.h"
#include "editor.h"
#include "io.h"
#include "lml.h"
#include "log.h"
#include "screen.h"
#include "str_process.h"
#include "user_list.h"
#include "user_priv.h"
#include <ctype.h>
#include <stdlib.h>
#include <sys/param.h>

int user_intro_edit(int uid)
{
	MYSQL *db = NULL;
	MYSQL_RES *rs = NULL;
	MYSQL_ROW row;
	char sql_intro[SQL_BUFFER_LEN + 2 * BBS_user_intro_max_len + 1];
	EDITOR_DATA *p_editor_data = NULL;
	int ret = 0;
	int ch = 0;
	char intro[BBS_user_intro_max_len + 1];
	char intro_f[BBS_user_intro_max_len * 2 + 1];
	long len_intro = 0L;
	long line_offsets[BBS_user_intro_max_line + 2];
	long lines = 0L;

	db = db_open();
	if (db == NULL)
	{
		log_error("db_open() error\n");
		ret = -1;
		goto cleanup;
	}

	snprintf(sql_intro, sizeof(sql_intro), "SELECT introduction FROM user_pubinfo WHERE UID=%d", uid);
	if (mysql_query(db, sql_intro) != 0)
	{
		log_error("Query user_pubinfo error: %s\n", mysql_error(db));
		ret = -2;
		goto cleanup;
	}
	if ((rs = mysql_store_result(db)) == NULL)
	{
		log_error("Get user_intro data failed\n");
		ret = -2;
		goto cleanup;
	}
	if ((row = mysql_fetch_row(rs)))
	{
		p_editor_data = editor_data_load(row[0] ? row[0] : "");
	}
	else
	{
		log_error("mysql_fetch_row() failed\n");
		ret = -2;
		goto cleanup;
	}
	mysql_free_result(rs);
	rs = NULL;
	mysql_close(db);
	db = NULL;

	for (ch = 'E'; !SYS_server_exit;)
	{
		if (ch == 'E')
		{
			editor_display(p_editor_data);
		}

		clearscr();
		moveto(1, 1);
		prints("(S)保存, (C)取消 or (E)再编辑? [S]: ");
		iflush();

		ch = igetch_t(BBS_max_user_idle_time);
		switch (toupper(ch))
		{
		case KEY_NULL:
		case KEY_TIMEOUT:
			goto cleanup;
		case CR:
		case 'S':
			len_intro = editor_data_save(p_editor_data, intro, BBS_user_intro_max_len);
			if (len_intro < 0)
			{
				log_error("editor_data_save() error\n");
				ret = -3;
				goto cleanup;
			}

			if (check_badwords(intro, '*') < 0)
			{
				log_error("check_badwords(introduction) error\n");
				ret = -3;
				goto cleanup;
			}

			lml_render(intro, intro_f, sizeof(intro_f), SCREEN_COLS, 0);

			lines = split_data_lines(intro_f, SCREEN_COLS + 1, line_offsets, BBS_user_intro_max_line + 2, 1, NULL);
			if (lines > BBS_user_intro_max_line)
			{
				clearscr();
				moveto(1, 1);
				prints("说明档长度超过限制 (%d行)，请返回修改", BBS_user_intro_max_line);
				press_any_key();

				ch = 'E';
				continue;
			}
			break;
		case 'C':
			clearscr();
			moveto(1, 1);
			prints("取消更改...");
			press_any_key();
			goto cleanup;
		case 'E':
			ch = 'E';
			continue;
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
		log_error("db_open() error\n");
		ret = -1;
		goto cleanup;
	}

	// Secure SQL parameters
	db_escape_string(db, intro_f, sizeof(intro_f), intro, (size_t)len_intro);

	// Update user intro
	snprintf(sql_intro, sizeof(sql_intro),
			 "UPDATE user_pubinfo SET introduction = '%s' WHERE UID=%d",
			 intro_f, uid);

	if (mysql_query(db, sql_intro) != 0)
	{
		log_error("Update user_pubinfo error: %s\n", mysql_error(db));
		ret = -2;
		goto cleanup;
	}

	mysql_close(db);
	db = NULL;

	clearscr();
	moveto(1, 1);
	prints("说明档修改完成，会在%d秒内生效", BBS_user_list_load_interval);
	press_any_key();
	ret = 1; // Success

cleanup:
	mysql_free_result(rs);
	mysql_close(db);

	// Cleanup buffers
	editor_data_cleanup(p_editor_data);

	return ret;
}
