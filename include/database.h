/***************************************************************************
						  database.h  -  description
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

#ifndef _DATABASE_H_
#define _DATABASE_H_

#include <mysql/mysql.h>

#define SQL_BUFFER_LEN 10240

// Database
extern char DB_host[256];
extern char DB_username[50];
extern char DB_password[50];
extern char DB_database[50];
extern char DB_timezone[50];

extern MYSQL *db_open();

// Escape one value for a quoted string literal of a SQL statement, see db_escape_string()
extern size_t db_escape_string(MYSQL *db, char *dst, size_t dst_size, const char *src, size_t src_len);

#endif //_DATABASE_H_
