/***************************************************************************
						 database.c  -  description
							 -------------------
	Copyright            : (C) 2004-2025 by Leaflet
	Email                : leaflet@leafok.com
 ***************************************************************************/

/***************************************************************************
 *                                                                         *
 *   This program is free software; you can redistribute it and/or modify  *
 *   it under the terms of the GNU General Public License as published by  *
 *   the Free Software Foundation; either version 3 of the License, or     *
 *   (at your option) any later version.                                   *
 *                                                                         *
 ***************************************************************************/

#include "common.h"
#include "database.h"
#include "log.h"
#include <stdio.h>
#include <mysql/mysql.h>

// Global declaration for database
char DB_host[256];
char DB_username[50];
char DB_password[50];
char DB_database[50];
char DB_timezone[50];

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

	if (mysql_set_character_set(db, "gb2312") != 0)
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
