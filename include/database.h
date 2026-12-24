/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * database
 *   - configuration and function of DB connection
 *
 * Copyright (C) 2004-2005, 2025-2026  Ling YE <leaflet@leafok.com>
 */

#ifndef _DATABASE_H_
#define _DATABASE_H_

#include "common.h"
#include <mysql.h>
#include <stdbool.h>
#include <stdlib.h>
#include <time.h>

#ifdef HAVE_MARIADB_CLIENT
typedef my_bool db_stmt_null_t;
#else
typedef bool db_stmt_null_t;
#endif

enum database_constant_t
{
    SQL_BUFFER_LEN = 10240,
    SQL_SHORT_BUFFER_LEN = 1024,
    SQL_BATCH_BUFFER_LEN = 4096,
    DB_host_max_len = 256,
    DB_username_max_len = 50,
    DB_password_max_len = 50,
    DB_database_max_len = 50,
    DB_timezone_max_len = 50,
    DB_connect_timeout_second = 3,
    DB_io_timeout_second = 10,
};

/* A child blocked in a database call never returns to its exit checkpoint, and a handler
   installed without SA_RESTART does not shorten that wait, so every network wait of a
   connection has to stay inside the window in which the parent escalates to SIGKILL
   (WAIT_CHILD_PROCESS_EXIT_TIMEOUT of net_server.c). */
// A time_t read out of a text column. atol() yields a long, which is 32 bits on a 32-bit platform and
// would silently clamp a date past 2038 there, so the text is parsed as the widest signed type.
static inline time_t db_row_time(const char *p_value)
{
	if (p_value == NULL)
	{
		return 0;
	}

	return (time_t)strtoll(p_value, NULL, 10);
}

extern unsigned int DB_connect_timeout;
extern unsigned int DB_read_timeout;
extern unsigned int DB_write_timeout;

// Database
extern char DB_ca_cert[FILE_PATH_LEN];
extern char DB_host[DB_host_max_len + 1];
extern char DB_username[DB_username_max_len + 1];
extern char DB_password[DB_password_max_len + 1];
extern char DB_database[DB_database_max_len + 1];
extern char DB_timezone[DB_timezone_max_len + 1];
extern int DB_use_tls;

extern MYSQL *db_open(void);

// Give a handle the waits above, before it connects; db_open() calls it for every connection
extern int db_set_timeouts(MYSQL *db);

// Escape one value for a quoted string literal of a SQL statement, see db_escape_string()
extern size_t db_escape_string(MYSQL *db, char *dst, size_t dst_size, const char *src, size_t src_len);

// Prepared statements cached per connection; sql must be a string literal with a stable lifetime
extern MYSQL_STMT *db_stmt_get(MYSQL *db, const char *sql);
extern void db_stmt_forget(MYSQL *db);
extern int db_stmt_execute(MYSQL_STMT *stmt, const char *what);
extern void db_stmt_bind_text(MYSQL_BIND *b, const char *s, unsigned long len);
extern void db_stmt_bind_int(MYSQL_BIND *b, int *v);
extern void db_stmt_bind_llong(MYSQL_BIND *b, long long *v);
extern void db_stmt_bind_result_int(MYSQL_BIND *b, int *v, db_stmt_null_t *is_null);
extern void db_stmt_bind_result_llong(MYSQL_BIND *b, long long *v, db_stmt_null_t *is_null);
extern void db_stmt_bind_result_text(MYSQL_BIND *b, char *buf, unsigned long cap,
                                     unsigned long *len, db_stmt_null_t *is_null);

#endif //_DATABASE_H_
