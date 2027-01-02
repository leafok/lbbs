/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * database
 *   - configuration and function of DB connection
 *
 * Copyright (C) 2004-2005, 2025-2027  Ling YE <leaflet@leafok.com>
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "common.h"
#include "database.h"
#include "log.h"
#include <errno.h>
#include <fcntl.h>
#include <mysql.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

// Global declaration for database
char DB_ca_cert[FILE_PATH_LEN] = "conf/ca_cert.pem";
char DB_host[DB_host_max_len + 1];
char DB_username[DB_username_max_len + 1];
char DB_password[DB_password_max_len + 1];
char DB_database[DB_database_max_len + 1];
char DB_timezone[DB_timezone_max_len + 1];
int DB_use_tls = 0;
unsigned int DB_connect_timeout = DB_connect_timeout_second;
unsigned int DB_read_timeout = DB_io_timeout_second;
unsigned int DB_write_timeout = DB_io_timeout_second;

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

int db_set_timeouts(MYSQL *db)
{
#ifdef HAVE_MARIADB_CLIENT
	if (mysql_optionsv(db, MYSQL_OPT_CONNECT_TIMEOUT, &DB_connect_timeout) != 0 ||
		mysql_optionsv(db, MYSQL_OPT_READ_TIMEOUT, &DB_read_timeout) != 0 ||
		mysql_optionsv(db, MYSQL_OPT_WRITE_TIMEOUT, &DB_write_timeout) != 0)
#else
	if (mysql_options(db, MYSQL_OPT_CONNECT_TIMEOUT, &DB_connect_timeout) != 0 ||
		mysql_options(db, MYSQL_OPT_READ_TIMEOUT, &DB_read_timeout) != 0 ||
		mysql_options(db, MYSQL_OPT_WRITE_TIMEOUT, &DB_write_timeout) != 0)
#endif
	{
		log_error("Set database connection timeout error");
		return -1;
	}

	return 0;
}

MYSQL *db_open(void)
{
	MYSQL *db = NULL;
#ifdef HAVE_MARIADB_CLIENT
	my_bool verify_server_cert = 0;
#else
	unsigned int ssl_mode = DB_use_tls ? SSL_MODE_PREFERRED : SSL_MODE_DISABLED;
#endif
	char sql[SQL_SHORT_BUFFER_LEN];
	int fd;
	int have_ca_cert = 0;

	db = mysql_init(NULL);
	if (db == NULL)
	{
		log_error("mysql_init() failed");
		return NULL;
	}

	// Before anything else that can wait: without these the client blocks until the kernel gives
	// up on the peer, and no signal the process handles shortens that.
	if (db_set_timeouts(db) != 0)
	{
		mysql_close(db);
		return NULL;
	}

	if (DB_use_tls)
	{
		fd = open(DB_ca_cert, O_RDONLY);
		if (fd == -1)
		{
			if (errno != ENOENT)
			{
				log_error("open(%s) error: %d", DB_ca_cert, errno);
			}
		}
		else
		{
			close(fd);
			have_ca_cert = 1;
#ifndef HAVE_MARIADB_CLIENT
			ssl_mode = SSL_MODE_VERIFY_CA;
#endif
		}

		if (mysql_ssl_set(db, NULL, NULL, (have_ca_cert ? DB_ca_cert : NULL), NULL, NULL) != 0)
		{
			log_error("mysql_ssl_set() error");
			mysql_close(db);
			return NULL;
		}

#ifdef HAVE_MARIADB_CLIENT
		if (mysql_optionsv(db, MYSQL_OPT_SSL_VERIFY_SERVER_CERT, &verify_server_cert) != 0)
		{
			log_error("mysql_optionsv() error");
			mysql_close(db);
			return NULL;
		}
#else
		if (mysql_options(db, MYSQL_OPT_SSL_MODE, &ssl_mode) != 0)
		{
			log_error("mysql_options() error");
			mysql_close(db);
			return NULL;
		}
#endif
	}
#ifdef HAVE_MARIADB_CLIENT
	else
	{
		// MariaDB Connector/C >= 3.4 assumes TLS with server certificate verification
		// by default (DEFAULT_SSL_VERIFY_SERVER_CERT), so it would fail against a server
		// using a self-signed certificate even when db_use_tls is 0. Reset the default
		// to match the SSL_MODE_DISABLED behavior of the MySQL client library.
		if (mysql_optionsv(db, MYSQL_OPT_SSL_VERIFY_SERVER_CERT, &verify_server_cert) != 0)
		{
			log_error("mysql_optionsv() error");
			mysql_close(db);
			return NULL;
		}
	}
#else
	else
	{
		bool option_error = 0;
#if defined(MYSQL_VERSION_ID) && MYSQL_VERSION_ID >= 80000
		bool get_server_public_key = 1;
#endif

		if (mysql_options(db, MYSQL_OPT_SSL_MODE, &ssl_mode) != 0)
		{
			option_error = 1;
		}
#if defined(MYSQL_VERSION_ID) && MYSQL_VERSION_ID >= 80000
		else if (mysql_options(db, MYSQL_OPT_GET_SERVER_PUBLIC_KEY, &get_server_public_key) != 0)
		{
			option_error = 1;
		}
#endif
		if (option_error)
		{
			log_error("mysql_options() error");
			mysql_close(db);
			return NULL;
		}
	}
#endif

	if (mysql_real_connect(db, DB_host, DB_username, DB_password, DB_database,
						   0, NULL, 0) == NULL)
	{
		log_error("mysql_real_connect() error: %s", mysql_error(db));
		mysql_close(db);
		return NULL;
	}

	if (mysql_set_character_set(db, "utf8") != 0)
	{
		log_error("Set character set error: %s", mysql_error(db));
		mysql_close(db);
		return NULL;
	}

	snprintf(sql, sizeof(sql),
			 "SET time_zone = '%s'",
			 DB_timezone);

	if (mysql_query(db, sql) != 0)
	{
		log_error("Set timezone error: %s", mysql_error(db));
		mysql_close(db);
		return NULL;
	}

	return db;
}

enum db_stmt_cache_constant_t
{
	DB_STMT_MAX_CONNECTIONS = 8,
	DB_STMT_MAX_STATEMENTS = 64,
};

typedef struct
{
	const char *sql;
	MYSQL_STMT *stmt;
} DB_STMT_ENTRY;

typedef struct
{
	MYSQL *db;
	unsigned long thread_id;
	int count;
	DB_STMT_ENTRY entries[DB_STMT_MAX_STATEMENTS];
} DB_STMT_CONN;

static DB_STMT_CONN db_stmt_conns[DB_STMT_MAX_CONNECTIONS];

static void db_stmt_reset_conn(DB_STMT_CONN *conn)
{
	for (int i = 0; i < conn->count; i++)
	{
		if (conn->entries[i].stmt != NULL)
		{
			(void)mysql_stmt_close(conn->entries[i].stmt);
		}
	}
	memset(conn, 0, sizeof(*conn));
}

void db_stmt_forget(MYSQL *db)
{
	if (db == NULL)
	{
		return;
	}
	for (int i = 0; i < DB_STMT_MAX_CONNECTIONS; i++)
	{
		if (db_stmt_conns[i].db == db)
		{
			db_stmt_reset_conn(&db_stmt_conns[i]);
		}
	}
}

MYSQL_STMT *db_stmt_get(MYSQL *db, const char *sql)
{
	DB_STMT_CONN *conn = NULL;
	unsigned long thread_id;
	MYSQL_STMT *stmt;

	if (db == NULL || sql == NULL)
	{
		return NULL;
	}
	thread_id = mysql_thread_id(db);

	for (int i = 0; i < DB_STMT_MAX_CONNECTIONS; i++)
	{
		if (db_stmt_conns[i].db == db)
		{
			conn = &db_stmt_conns[i];
			if (conn->thread_id != thread_id)
			{
				db_stmt_reset_conn(conn);
				conn->db = db;
				conn->thread_id = thread_id;
			}
			break;
		}
	}
	if (conn == NULL)
	{
		for (int i = 0; i < DB_STMT_MAX_CONNECTIONS; i++)
		{
			if (db_stmt_conns[i].db == NULL)
			{
				conn = &db_stmt_conns[i];
				conn->db = db;
				conn->thread_id = thread_id;
				conn->count = 0;
				break;
			}
		}
	}
	if (conn == NULL)
	{
		log_error("db_stmt_get() connection cache full");
		return NULL;
	}

	for (int i = 0; i < conn->count; i++)
	{
		if (strcmp(conn->entries[i].sql, sql) == 0)
		{
			return conn->entries[i].stmt;
		}
	}
	if (conn->count >= DB_STMT_MAX_STATEMENTS)
	{
		log_error("db_stmt_get() statement cache full");
		return NULL;
	}

	stmt = mysql_stmt_init(db);
	if (stmt == NULL)
	{
		log_error("mysql_stmt_init() error: %s", mysql_error(db));
		return NULL;
	}
	if (mysql_stmt_prepare(stmt, sql, (unsigned long)strlen(sql)) != 0)
	{
		log_error("mysql_stmt_prepare() error: %s [%s]", mysql_stmt_error(stmt), sql);
		(void)mysql_stmt_close(stmt);
		return NULL;
	}
	conn->entries[conn->count].sql = sql;
	conn->entries[conn->count].stmt = stmt;
	conn->count++;

	return stmt;
}

int db_stmt_execute(MYSQL_STMT *stmt, const char *what)
{
	if (stmt == NULL)
	{
		return -1;
	}
	if (mysql_stmt_execute(stmt) != 0)
	{
		log_error("%s: %s", what, mysql_stmt_error(stmt));
		return -1;
	}

	return 0;
}

void db_stmt_bind_text(MYSQL_BIND *b, const char *s, unsigned long len)
{
	memset(b, 0, sizeof(*b));
	b->buffer_type = MYSQL_TYPE_STRING;
	b->buffer = (void *)s;
	b->buffer_length = len;
	b->length = &b->buffer_length;
}

void db_stmt_bind_int(MYSQL_BIND *b, int *v)
{
	memset(b, 0, sizeof(*b));
	b->buffer_type = MYSQL_TYPE_LONG;
	b->buffer = v;
}

void db_stmt_bind_llong(MYSQL_BIND *b, long long *v)
{
	memset(b, 0, sizeof(*b));
	b->buffer_type = MYSQL_TYPE_LONGLONG;
	b->buffer = v;
}

void db_stmt_bind_result_int(MYSQL_BIND *b, int *v, db_stmt_null_t *is_null)
{
	memset(b, 0, sizeof(*b));
	b->buffer_type = MYSQL_TYPE_LONG;
	b->buffer = v;
	b->is_null = is_null;
}

void db_stmt_bind_result_llong(MYSQL_BIND *b, long long *v, db_stmt_null_t *is_null)
{
	memset(b, 0, sizeof(*b));
	b->buffer_type = MYSQL_TYPE_LONGLONG;
	b->buffer = v;
	b->is_null = is_null;
}

void db_stmt_bind_result_text(MYSQL_BIND *b, char *buf, unsigned long cap,
							  unsigned long *len, db_stmt_null_t *is_null)
{
	memset(b, 0, sizeof(*b));
	b->buffer_type = MYSQL_TYPE_STRING;
	b->buffer = buf;
	b->buffer_length = cap;
	b->length = len;
	b->is_null = is_null;
}
