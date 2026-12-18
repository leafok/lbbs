/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * innbbsd_main
 *   - entry point of the NNTP bridge daemon: arguments, daemonising,
 *     configuration and the startup preflight
 *
 * Copyright (C) 2003-2008, 2026  Leaflet <leaflet@leafok.com>
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "bbs.h"
#include "common.h"
#include "database.h"
#include "init.h"
#include "innbbsd.h"
#include "lml.h"
#include "log.h"
#include "trie_dict.h"
#include <errno.h>
#include <libgen.h>
#include <locale.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

struct arg_option_t
{
	const char *short_arg;
	const char *long_arg;
	const char *description;
	void (*handler)(void);
};

static void arg_foreground(void);
static void arg_check(void);
static void arg_display_log(void);
static void arg_display_error_log(void);
static void arg_help(void);
static void arg_version(void);
static void arg_compile_info(void);

// A small table of its own, deliberately not shared with main.c: the two
// binaries stay independent, each with its own version and compile config.
static const struct arg_option_t arg_options[] = {
	{"-f", "--foreground", "Run in foreground", arg_foreground},
	{"-h", "--help", "Display help message", arg_help},
	{"-v", "--version", "Display version information", arg_version},
	{NULL, "--check", "Validate configuration and database, then exit", arg_check},
	{NULL, "--display-log", "Display standard log information", arg_display_log},
	{NULL, "--display-error-log", "Display error log information", arg_display_error_log},
	{"-C", "--compile-config", "Display compile configuration", arg_compile_info}};

static const int arg_options_count = (int)(sizeof(arg_options) / sizeof(arg_options[0]));

static int daemon_service = 1;
static int check_only = 0;
static int std_log_redir = 0;
static int error_log_redir = 0;

static const char LOG_FILE_INNBBSD_INFO[] = "log/innbbsd.log";
static const char LOG_FILE_INNBBSD_ERROR[] = "log/innbbsd_error.log";

#if defined(__x86_64__)
#define INNBBSD_BUILD_ARCH "x86_64"
#elif defined(__aarch64__)
#define INNBBSD_BUILD_ARCH "aarch64"
#else
#define INNBBSD_BUILD_ARCH "i386"
#endif

static const char INNBBSD_APP_INFO[] = "innbbsd " INNBBSD_VERSION " build (" INNBBSD_BUILD_ARCH ") on " __DATE__ " " __TIME__;

// Its own shm: trie_dict_init() unlinks and recreates the object, so sharing
// bbsd's VAR_TRIE_DICT_SHM would wipe the daemon's tag/word dictionaries.
static const char VAR_TRIE_DICT_SHM_INNBBSD[] = "var/trie_dict_shm_innbbsd.~";

static void arg_foreground(void)
{
	daemon_service = 0;
}

static void arg_check(void)
{
	check_only = 1;
	daemon_service = 0; // a check must run in the foreground so its status is ours
}

static void arg_display_log(void)
{
	std_log_redir = 1;
}

static void arg_display_error_log(void)
{
	error_log_redir = 1;
}

static void arg_usage(void)
{
	fprintf(stderr, "Usage: innbbsd [-fhvC] [--check] [--display-log] [--display-error-log]\n\n");

	for (int i = 0; i < arg_options_count; i++)
	{
		fprintf(stderr, "%s%*s%s%*s%s\n",
				arg_options[i].short_arg ? arg_options[i].short_arg : "",
				8 - (arg_options[i].short_arg ? (int)strlen(arg_options[i].short_arg) : 0), "",
				arg_options[i].long_arg ? arg_options[i].long_arg : "",
				24 - (arg_options[i].long_arg ? (int)strlen(arg_options[i].long_arg) : 0), "",
				arg_options[i].description ? arg_options[i].description : "");
	}

	fprintf(stderr, "\n    If meet any bug, please report to <leaflet@leafok.com>\n\n");
}

static void arg_help(void)
{
	arg_usage();

	exit(0);
}

static void arg_version(void)
{
	fprintf(stderr, "%s\n", INNBBSD_APP_INFO);
	fprintf(stderr, "%s\n", COPYRIGHT_INFO);

	exit(0);
}

static void arg_compile_info(void)
{
	fprintf(stderr, "%s\n"
					"--enable-shared\t\t[%s]\n"
					"--enable-systemd\t[%s]\n"
					"--enable-debug\t\t[%s]\n"
					"--with-epoll\t\t[%s]\n"
					"--with-mariadb\t\t[%s]\n"
					"--with-sysv\t\t[%s]\n",
			INNBBSD_APP_INFO,
#ifdef _ENABLE_SHARED
			"yes",
#else
			"no",
#endif
#ifdef HAVE_SYSTEMD_SD_DAEMON_H
			"yes",
#else
			"no",
#endif
#ifdef _DEBUG
			"yes",
#else
			"no",
#endif
#ifdef HAVE_SYS_EPOLL_H
			"yes",
#else
			"no",
#endif
#ifdef HAVE_MARIADB_CLIENT
			"yes",
#else
			"no",
#endif
#ifdef HAVE_SYSTEM_V
			"yes"
#else
			"no"
#endif
	);

	exit(0);
}

static void arg_error(void)
{
	fprintf(stderr, "Invalid arguments\n");
	arg_usage();

	exit(1);
}

static int count_query(MYSQL *db, const char *sql, long *count)
{
	MYSQL_RES *rs;
	MYSQL_ROW row;

	*count = 0;

	if (mysql_query(db, sql) != 0)
	{
		log_error("Query error: %s [%s]", mysql_error(db), sql);
		return -1;
	}
	rs = mysql_store_result(db);
	if (rs == NULL)
	{
		log_error("mysql_store_result() failed: %s", mysql_error(db));
		return -1;
	}

	if ((row = mysql_fetch_row(rs)) != NULL && row[0] != NULL)
	{
		*count = atol(row[0]);
	}
	mysql_free_result(rs);

	return 0;
}

static int preflight(void)
{
	MYSQL *db;
	long count;
	char sql[INNBBSD_SQL_SHORT_BUF_LEN];

	if (INND_port == 0 && NEWS_server[0] == '\0')
	{
		log_error("Both innd_port and news_server are unset: nothing to do");
		return -1;
	}

	db = db_open();
	if (db == NULL)
	{
		log_error("db_open() error");
		return -1;
	}

	if (count_query(db, "SELECT COUNT(*) FROM innd_conf", &count) != 0)
	{
		mysql_close(db);
		return -1;
	}
	if (count == 0)
	{
		log_error("innd_conf has no row: configure at least one newsgroup");
		mysql_close(db);
		return -1;
	}

	snprintf(sql, sizeof(sql), "SELECT COUNT(*) FROM user_list WHERE UID = %d", INND_uid);
	if (count_query(db, sql, &count) != 0)
	{
		mysql_close(db);
		return -1;
	}
	if (count == 0)
	{
		// The old bridge never had this account either (articles carry their own
		// username/nickname), so this is a warning, not a refusal.
		log_error("Warning: innd_uid %d is not in user_list; inbound articles are still "
				  "stored under bbs.username/nickname",
				  INND_uid);
	}

	mysql_close(db);

	return 0;
}

int main(int argc, char *argv[])
{
	char file_path_temp[FILE_PATH_LEN];
	int i;
	int j;
	int ret;
	struct sigaction act = {0};

	for (i = 1; i < argc; i++)
	{
		for (j = 0; j < arg_options_count; j++)
		{
			if ((arg_options[j].short_arg != NULL && strcmp(argv[i], arg_options[j].short_arg) == 0) ||
				(arg_options[j].long_arg != NULL && strcmp(argv[i], arg_options[j].long_arg) == 0))
			{
				arg_options[j].handler();
				break;
			}
		}
		if (j == arg_options_count)
		{
			arg_error();
			return 1;
		}
	}

	if (daemon_service)
	{
		init_daemon();
	}

	// Resolve conf/, log/ and data/ relative to the binary, as bbsd does.
	// Installed it is <prefix>/bin/innbbsd (one level down); in the source
	// tree it is utils/innbbsd/innbbsd (two levels down).
	strncpy(file_path_temp, argv[0], sizeof(file_path_temp) - 1);
	file_path_temp[sizeof(file_path_temp) - 1] = '\0';
	if (chdir(dirname(file_path_temp)) < 0)
	{
		fprintf(stderr, "chdir(%s) error: %d\n", dirname(file_path_temp), errno);
		return 1;
	}
	if (chdir("..") < 0)
	{
		fprintf(stderr, "chdir(..) error: %d\n", errno);
		return 1;
	}
	if (access("conf/bbsd.conf", R_OK) != 0 &&
		access("conf/bbsd.conf.default", R_OK) != 0)
	{
		if (chdir("..") < 0)
		{
			fprintf(stderr, "chdir(..) error: %d\n", errno);
			return 1;
		}
	}

	if (setlocale(LC_ALL, "en_US.UTF-8") == NULL)
	{
		fprintf(stderr, "setlocale(LC_ALL, en_US.UTF-8) error\n");
		return 1;
	}

	fprintf(stderr, "%s\n", INNBBSD_APP_INFO);

	if (log_begin(LOG_FILE_INNBBSD_INFO, LOG_FILE_INNBBSD_ERROR) < 0)
	{
		return 1;
	}

	if ((!daemon_service) && std_log_redir)
	{
		log_common_redir(STDERR_FILENO);
	}
	if ((!daemon_service) && error_log_redir)
	{
		log_error_redir(STDERR_FILENO);
	}

	log_common("Starting %s", INNBBSD_APP_INFO);

	if (load_conf(CONF_BBSD) < 0)
	{
		log_error("load_conf(%s) error", CONF_BBSD);
		log_end();
		return 1;
	}

	if (trie_dict_init(VAR_TRIE_DICT_SHM_INNBBSD, TRIE_NODE_PER_POOL) < 0)
	{
		log_error("trie_dict_init(%s) error", VAR_TRIE_DICT_SHM_INNBBSD);
		log_end();
		return 1;
	}

	if (lml_init() < 0)
	{
		log_error("lml_init() error");
		trie_dict_cleanup();
		log_end();
		return 1;
	}

	if (preflight() != 0)
	{
		lml_cleanup();
		trie_dict_cleanup();
		log_end();
		return 1;
	}

	if (check_only)
	{
		log_common("Configuration and database check passed");
		lml_cleanup();
		trie_dict_cleanup();
		log_end();
		return 0;
	}

	act.sa_handler = sig_term_handler;
	sigemptyset(&act.sa_mask);
	act.sa_flags = 0;
	sigaction(SIGTERM, &act, NULL);
	sigaction(SIGINT, &act, NULL);

	act.sa_handler = sig_hup_handler;
	sigaction(SIGHUP, &act, NULL);

	log_common("innbbsd ready: innd_port=%u news_server=%s news_port=%u innd_uid=%d "
			   "interval=%d out_mode=%s timeout=%d peer_idle=%d max_article=%d",
			   (unsigned int)INND_port,
			   (NEWS_server[0] == '\0' ? "(none)" : NEWS_server),
			   (unsigned int)NEWS_port, INND_uid, INND_interval,
			   (INND_out_mode == INND_out_mode_ihave ? "ihave" : "post"),
			   INND_timeout, INND_peer_idle, INND_max_article);

	if (INND_port != 0)
	{
		ret = innbbsd_passive_open(BBS_address, INND_port);
		if (ret < 0)
		{
			log_error("Cannot listen on %s:%u", BBS_address, (unsigned int)INND_port);
			lml_cleanup();
			trie_dict_cleanup();
			log_end();
			return 1;
		}
	}

	innbbsd_passive_run();

	log_common("Shutting down: closing peers and database");
	innbbsd_passive_shutdown();
	innbbsd_shutdown();

	log_common("innbbsd stopped");
	lml_cleanup();
	trie_dict_cleanup();
	log_end();

	return 0;
}
