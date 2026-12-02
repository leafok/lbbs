/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * database
 *   - configuration and function of DB connection
 *
 * Copyright (C) 2004-2026  Leaflet <leaflet@leafok.com>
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
	unsigned int ssl_mode = SSL_MODE_PREFERRED;
#endif
	char sql[SQL_BUFFER_LEN];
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
