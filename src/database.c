/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * database
 *   - configuration and function of DB connection
 *
 * Copyright (C) 2004-2025  Leaflet <leaflet@leafok.com>
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "common.h"
#include "database.h"
#include "log.h"
#include <stdio.h>
#include <mysql/mysql.h>

// Global declaration for database
char DB_host[DB_host_max_len + 1];
char DB_username[DB_username_max_len + 1];
char DB_password[DB_password_max_len + 1];
char DB_database[DB_database_max_len + 1];
char DB_timezone[DB_timezone_max_len + 1];

/* The only entry point for placing a value between the quotes of a SQL string literal.
   mysql_real_escape_string() can turn every source byte into two, so a caller that knows
   its value in advance declares the destination as char x_f[max_len * 2 + 1]; a source
   longer than the room available is cut short instead of running past the buffer. */
size_t db_escape_string(MYSQL *db, char *dst, size_t dst_size, const char *src, size_t src_len)
{
	size_t keep = (dst_size - 1) / 2;

	if (src_len > keep)
	{
		src_len = keep;
	}

	return (size_t)mysql_real_escape_string(db, dst, src, (unsigned long)src_len);
}

MYSQL *db_open(void)
{
	MYSQL *db = NULL;
	char sql[SQL_BUFFER_LEN];

	db = mysql_init(NULL);
	if (db == NULL)
	{
		log_error("mysql_init() failed\n");
		return NULL;
	}

	if (mysql_real_connect(db, DB_host, DB_username, DB_password, DB_database,
						   0, NULL, 0) == NULL)
	{
		log_error("mysql_real_connect() error: %s\n", mysql_error(db));
		mysql_close(db);
		return NULL;
	}

	if (mysql_set_character_set(db, "utf8") != 0)
	{
		log_error("Set character set error: %s\n", mysql_error(db));
		mysql_close(db);
		return NULL;
	}

	snprintf(sql, sizeof(sql),
			 "SET time_zone = '%s'",
			 DB_timezone);

	if (mysql_query(db, sql) != 0)
	{
		log_error("Set timezone error: %s\n", mysql_error(db));
		mysql_close(db);
		return NULL;
	}

	return db;
}
