/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * main
 *   - entry of server program
 *
 * Copyright (C) 2004-2005, 2025-2026  Ling YE <leaflet@leafok.com>
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "article_cache.h"
#include "bbs.h"
#include "bwf.h"
#include "common.h"
#include "database.h"
#include "deny_reg.h"
#include "file_loader.h"
#include "init.h"
#include "io.h"
#include "lml.h"
#include "log.h"
#include "mail_unread.h"
#include "menu.h"
#include "net_server.h"
#include "section_list_loader.h"
#include "user_list.h"
#include <errno.h>
#include <libgen.h>
#include <locale.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>

#ifdef __APPLE__
#define st_atim st_atimespec
#define st_mtim st_mtimespec
#define st_ctim st_ctimespec
#endif

typedef void (*arg_option_handler_t)(const char *value);

struct arg_option_t
{
	const char *short_arg;
	const char *long_arg;
	const char *description;
	int takes_value;
	arg_option_handler_t handler;
};
typedef struct arg_option_t ARG_OPTION;

static void arg_foreground(const char *value);
static void arg_help(const char *value);
static void arg_version(const char *value);
static void arg_display_log(const char *value);
static void arg_display_error_log(const char *value);
static void arg_compile_info(const char *value);
static void arg_config_dir(const char *value);
static void arg_data_dir(const char *value);
static void arg_log_dir(const char *value);
static void arg_error(void);

static const ARG_OPTION arg_options[] = {
	{"-f", "--foreground", "Run in foreground", 0, arg_foreground},
	{"-h", "--help", "Display help message", 0, arg_help},
	{"-v", "--version", "Display version information", 0, arg_version},
	{NULL, "--display-log", "Display standard log information", 0, arg_display_log},
	{NULL, "--display-error-log", "Display error log information", 0, arg_display_error_log},
	{"-C", "--compile-config", "Display compile configuration", 0, arg_compile_info},
	{NULL, "--config-dir", "Configuration directory [conf]", 1, arg_config_dir},
	{NULL, "--data-dir", "Data directory [var]", 1, arg_data_dir},
	{NULL, "--log-dir", "Log directory [log]", 1, arg_log_dir}};

static const int arg_options_count = sizeof(arg_options) / sizeof(ARG_OPTION);

enum _daemon_constant_t
{
	WAIT_LOADER_PROCESS_EXIT_TIMEOUT = 10, // second
	WAIT_LOADER_PROCESS_KILL_TIMEOUT = 5,  // second
};

static int daemon_service = 1;
static int std_log_redir = 0;
static int error_log_redir = 0;

static void arg_foreground(const char *value)
{
	(void)value;

	daemon_service = 0;
}

static void arg_usage(void)
{
	fprintf(stderr, "Usage: bbsd [-fhvC] [--config-dir DIR] [--data-dir DIR] [--log-dir DIR] [...]\n\n");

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

static void arg_help(const char *value)
{
	(void)value;

	arg_usage();

	exit(0);
}

static void arg_version(const char *value)
{
	(void)value;

	fprintf(stderr, "%s\n", APP_INFO);
	fprintf(stderr, "%s\n", COPYRIGHT_INFO);

	exit(0);
}

static void arg_display_log(const char *value)
{
	(void)value;

	std_log_redir = 1;
}

static void arg_display_error_log(const char *value)
{
	(void)value;

	error_log_redir = 1;
}

static void arg_compile_info(const char *value)
{
	(void)value;

	fprintf(stderr, "%s\n"
					"--enable-shared\t\t[%s]\n"
					"--enable-systemd\t[%s]\n"
					"--enable-debug\t\t[%s]\n"
					"--with-epoll\t\t[%s]\n"
					"--with-mariadb\t\t[%s]\n"
					"--with-sysv\t\t[%s]\n",
			APP_INFO,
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

static void arg_dir_set(char *dst, const char *value)
{
	if (value == NULL || value[0] == '\0' || strlen(value) >= FILE_PATH_LEN)
	{
		arg_error();
	}

	snprintf(dst, FILE_PATH_LEN, "%s", value);
}

static void arg_config_dir(const char *value)
{
	arg_dir_set(BBS_config_dir, value);
}

static void arg_data_dir(const char *value)
{
	arg_dir_set(BBS_data_dir, value);
}

static void arg_log_dir(const char *value)
{
	arg_dir_set(BBS_log_dir, value);
}

static void arg_error(void)
{
	fprintf(stderr, "Invalid arguments\n");
	arg_usage();

	exit(1);
}

int main(int argc, char *argv[])
{
	char file_path_temp[FILE_PATH_LEN];
	FILE *fp;
	int ret;
	int last_aid;
	int start_aid;
	int appended_count;
	struct sigaction act = {0};
	int i;
	int j;
	struct stat file_stat;
	pid_t pid;
	int notify_loader_exit = 0;
	time_t tm_notify_loader_exit = 0;
	int startup_failed = 1; // Flipped once the server actually runs; every goto cleanup below is a refusal
	int server_status = 0;	// net_server's code, kept because ret is reused as the waitpid status below

	// Parse args
	for (i = 1; i < argc; i++)
	{
		for (j = 0; j < arg_options_count; j++)
		{
			if (arg_options[j].short_arg && strcmp(argv[i], arg_options[j].short_arg) == 0)
			{
				arg_options[j].handler(NULL);
				break;
			}
			else if (arg_options[j].long_arg && strcmp(argv[i], arg_options[j].long_arg) == 0)
			{
				// A value-taking option consumes the next argument as its directory
				arg_options[j].handler(arg_options[j].takes_value ? argv[++i] : NULL);
				break;
			}
		}
		if (j == arg_options_count)
		{
			arg_error();
			return -1;
		}
	}

	// Initialize daemon
	if (daemon_service)
	{
		init_daemon();
	}

	// Change current dir
	strncpy(file_path_temp, argv[0], sizeof(file_path_temp) - 1);
	file_path_temp[sizeof(file_path_temp) - 1] = '\0';

	if (chdir(dirname(file_path_temp)) < 0)
	{
		fprintf(stderr, "chdir(%s) error: %d\n", dirname(file_path_temp), errno);
		return -1;
	}
	if (chdir("..") < 0)
	{
		fprintf(stderr, "chdir(..) error: %d\n", errno);
		return -1;
	}

	// Apply the specified locale
	if (setlocale(LC_ALL, "en_US.UTF-8") == NULL)
	{
		fprintf(stderr, "setlocale(LC_ALL, en_US.UTF-8) error\n");
		return -1;
	}

	fprintf(stderr, "%s\n", APP_INFO);

	// Rebase the conf/, var/, data/ and log/ paths onto the directories given on the command line, after
	// the chdir to the install root so the shipped data files resolve, and before anything opens one.
	// Before log_begin() the failure detail paths_init() reports only reaches stderr
	if (paths_init() < 0)
	{
		return -2;
	}

	// Initialize log
	if (log_begin(LOG_FILE_INFO, LOG_FILE_ERROR) < 0)
	{
		return -1;
	}

	if ((!daemon_service) && std_log_redir)
	{
		log_common_redir(STDERR_FILENO);
	}
	if ((!daemon_service) && error_log_redir)
	{
		log_error_redir(STDERR_FILENO);
	}

	log_common("Starting %s", APP_INFO);
	log_common("Configuration directory %s, data directory %s, log directory %s",
			   BBS_config_dir, BBS_data_dir, BBS_log_dir);

	// The default CA certificate lives with the rest of the configuration
	snprintf(DB_ca_cert, sizeof(DB_ca_cert), "%.*s/ca_cert.pem", FILE_PATH_LEN - 14, BBS_config_dir);

	// Load configuration
	if (load_conf(CONF_BBSD) < 0)
	{
		return -2;
	}

	// Load BWF config
	if (bwf_load(CONF_BWF) < 0 || bwf_compile() < 0)
	{
		return -2;
	}

	// Load reserved word regular expressions
	if (deny_reg_load(CONF_DENY_REG) < 0 || deny_reg_compile() < 0)
	{
		return -2;
	}

	// Get EULA modification tm
	if (stat(DATA_EULA, &file_stat) == -1)
	{
		log_error("stat(%s) error (%d)", DATA_EULA, errno);
		goto cleanup;
	}
	BBS_eula_tm = file_stat.st_mtim.tv_sec;

	// Check article cache dir
	ret = mkdir(VAR_ARTICLE_CACHE_DIR, 0750);
	if (ret == -1 && errno != EEXIST)
	{
		log_error("mkdir(%s) error (%d)", VAR_ARTICLE_CACHE_DIR, errno);
		goto cleanup;
	}

	// Check per-width article cache dirs
	for (i = 0; i < ARTICLE_CACHE_WIDTH_COUNT; i++)
	{
		snprintf(file_path_temp, sizeof(file_path_temp), "%s/%d", VAR_ARTICLE_CACHE_DIR, ARTICLE_CACHE_WIDTHS[i]);

		ret = mkdir(file_path_temp, 0750);
		if (ret == -1 && errno != EEXIST)
		{
			log_error("mkdir(%s) error (%d)", file_path_temp, errno);
			goto cleanup;
		}
	}

	// Check section aid location dir
	ret = mkdir(VAR_SECTION_AID_LOC_DIR, 0750);
	if (ret == -1 && errno != EEXIST)
	{
		log_error("mkdir(%s) error (%d)", VAR_SECTION_AID_LOC_DIR, errno);
		goto cleanup;
	}

	// Check the editor draft dir
	ret = mkdir(VAR_EDIT_TEMP_DIR, 0750);
	if (ret == -1 && errno != EEXIST)
	{
		log_error("mkdir(%s) error (%d)", VAR_EDIT_TEMP_DIR, errno);
		goto cleanup;
	}

	// Take the install directory before the pools are set up: the anchor truncation below, the pool
	// objects and the semaphore sets all belong to a bbsd that may still be running from here, and the
	// common cleanup would unlink them again. Returning keeps cleanup out of the refused start-up.
	if (bbsd_instance_lock(VAR_BBSD_LOCK) < 0)
	{
		int lock_errno = errno;
		char install_dir[FILE_PATH_LEN];

		// Which of the two refusals happened is only in the errno that bbsd_instance_lock() leaves
		// behind. No pid can be named for the contended case: the lock belongs to an open file
		// description that every child of the running instance inherits, so a pid written at acquire
		// time -- and the one /proc/locks prints -- is the process that first took it, which can be gone
		// while the lock is still held. fuser(1) lists the processes that actually carry it.
		if (lock_errno == EWOULDBLOCK)
		{
			if (getcwd(install_dir, sizeof(install_dir)) == NULL)
			{
				install_dir[0] = '?';
				install_dir[1] = '\0';
			}

			log_error("bbsd_instance_lock(%s) error (%d): another bbsd is running from this install directory (%s), "
					  "refusing to start; fuser(1) on that file lists the processes holding the lock",
					  VAR_BBSD_LOCK, lock_errno, install_dir);
		}
		else
		{
			log_error("bbsd_instance_lock(%s) error (%d): cannot open the install directory lock, refusing to start",
					  VAR_BBSD_LOCK, lock_errno);
		}

		return -2;
	}

	// Initialize data pools
	if ((fp = fopen(VAR_ARTICLE_BLOCK_SHM, "w")) == NULL)
	{
		log_error("fopen(%s) error", VAR_ARTICLE_BLOCK_SHM);
		goto cleanup;
	}
	fclose(fp);
	if ((fp = fopen(VAR_SECTION_LIST_SHM, "w")) == NULL)
	{
		log_error("fopen(%s) error", VAR_SECTION_LIST_SHM);
		goto cleanup;
	}
	fclose(fp);
	if ((fp = fopen(VAR_TRIE_DICT_SHM, "w")) == NULL)
	{
		log_error("fopen(%s) error", VAR_TRIE_DICT_SHM);
		goto cleanup;
	}
	fclose(fp);
	if ((fp = fopen(VAR_USER_LIST_SHM, "w")) == NULL)
	{
		log_error("fopen(%s) error", VAR_USER_LIST_SHM);
		goto cleanup;
	}
	fclose(fp);
	if ((fp = fopen(VAR_MAIL_UNREAD_SHM, "w")) == NULL)
	{
		log_error("fopen(%s) error", VAR_MAIL_UNREAD_SHM);
		goto cleanup;
	}
	fclose(fp);

	if (trie_dict_init(VAR_TRIE_DICT_SHM, TRIE_NODE_PER_POOL) < 0)
	{
		log_error("trie_dict_init(%s, %d) error", VAR_TRIE_DICT_SHM, TRIE_NODE_PER_POOL);
		goto cleanup;
	}
	if (article_block_init(VAR_ARTICLE_BLOCK_SHM, (int)BBS_article_limit_per_section * BBS_max_section / BBS_article_count_per_block) < 0)
	{
		log_error("article_block_init(%s, %d) error", VAR_ARTICLE_BLOCK_SHM, (int)BBS_article_limit_per_section * BBS_max_section / BBS_article_count_per_block);
		goto cleanup;
	}
	if (section_list_init(VAR_SECTION_LIST_SHM) < 0)
	{
		log_error("section_list_pool_init(%s) error", VAR_SECTION_LIST_SHM);
		goto cleanup;
	}

	// Init LML module
	if (lml_init() < 0)
	{
		log_error("lml_init() error");
		goto cleanup;
	}

	// Load BBS cmd
	if (load_cmd() < 0)
	{
		log_error("load_cmd() error");
		goto cleanup;
	}

	// Load menus
	if (load_menu(&bbs_menu, CONF_MENU) < 0)
	{
		log_error("load_menu(bbs_menu) error");
		goto cleanup;
	}
	if (load_menu(&top10_menu, CONF_TOP10_MENU) < 0)
	{
		log_error("load_menu(top10_menu) error");
		goto cleanup;
	}
	top10_menu.allow_exit = 1;

	// Load data files
	for (int i = 0; i < data_files_load_startup_count; i++)
	{
		if (load_file(data_files_load_startup[i]) < 0)
		{
			log_error("load_file(%s) error", data_files_load_startup[i]);
		}
	}

	// Load user_list and online_user_list
	if (user_list_pool_init(VAR_USER_LIST_SHM) < 0)
	{
		log_error("user_list_pool_init(%s) error", VAR_USER_LIST_SHM);
		goto cleanup;
	}
	if (user_list_pool_reload(0) < 0)
	{
		log_error("user_list_pool_reload(all_user) error");
		goto cleanup;
	}
	if (user_list_pool_reload(1) < 0)
	{
		log_error("user_list_pool_reload(online_user) error");
		goto cleanup;
	}
	if (mail_unread_pool_init(VAR_MAIL_UNREAD_SHM) < 0)
	{
		log_error("mail_unread_pool_init(%s) error", VAR_MAIL_UNREAD_SHM);
		goto cleanup;
	}

	// Load section config and gen_ex
	if ((ret = load_section_config_from_db(1)) < 0)
	{
		log_error("load_section_config_from_db(update_gen_ex = 1) error (%d), refusing to start", ret);
		goto cleanup;
	}

	// The boot seed is what keeps a restarted loader from walking the whole op log, so name the watermark
	// it picked and call out the consequence when it could not be read.
	if ((ret = set_last_article_op_log_from_db()) < 0)
	{
		log_error("set_last_article_op_log_from_db() error (%d): the op-log watermark stays at 0, "
				  "the section list loader will replay bbs_article_op from the beginning",
				  ret);
	}
	else
	{
		log_common("Op-log watermark seeded to %d", ret);
	}
	last_aid = 0;

	// Load section articles
	do
	{
		start_aid = last_aid + 1;

		if ((ret = append_articles_from_db(start_aid, 1, LOAD_ARTICLE_COUNT_LIMIT, &appended_count)) < 0)
		{
			log_error("append_articles_from_db(start_aid = %d, global_lock = 1, limit = %d) error (%d), refusing to start",
					  start_aid, LOAD_ARTICLE_COUNT_LIMIT, ret);
			goto cleanup;
		}

		last_aid = article_block_last_aid();
	} while (ret == APPEND_ARTICLES_RETRY);

	// An article pool with no block yet reports -1, which here means nothing was loaded
	ret = article_block_article_count();
	log_common("Initially load %d articles, last_aid = %d", (ret < 0 ? 0 : ret), article_block_last_aid());

	if ((ret = user_stat_update()) < 0)
	{
		log_error("user_stat_update() error");
		goto cleanup;
	}

	// Set signal handler
	act.sa_handler = sig_hup_handler;
	if (sigaction(SIGHUP, &act, NULL) == -1)
	{
		log_error("set signal action of SIGHUP error: %d", errno);
		goto cleanup;
	}
	act.sa_handler = sig_chld_handler;
	if (sigaction(SIGCHLD, &act, NULL) == -1)
	{
		log_error("set signal action of SIGCHLD error: %d", errno);
		goto cleanup;
	}
	act.sa_handler = sig_term_handler;
	if (sigaction(SIGTERM, &act, NULL) == -1)
	{
		log_error("set signal action of SIGTERM error: %d", errno);
		goto cleanup;
	}
	act.sa_handler = SIG_IGN;
	if (sigaction(SIGPIPE, &act, NULL) == -1)
	{
		log_error("set signal action of SIGPIPE error: %d", errno);
		goto cleanup;
	}
	act.sa_handler = SIG_IGN;
	if (sigaction(SIGUSR1, &act, NULL) == -1)
	{
		log_error("set signal action of SIGUSR1 error: %d", errno);
		goto cleanup;
	}

	// Launch section_list_loader process
	if (section_list_loader_launch() < 0)
	{
		log_error("section_list_loader_launch() error");
		goto cleanup;
	}

	// Initialize socket server
	server_status = net_server(BBS_address, BBS_port);
	startup_failed = (server_status < 0 ? 1 : 0);

cleanup:
	// Cleanup loader process if still running
	while (SYS_loader_process_count > 0)
	{
		if (notify_loader_exit == 0)
		{
			if (kill(section_list_loader_pid, SIGTERM) < 0)
			{
				log_error("Send SIGTERM signal failed (%d)", errno);
			}
			notify_loader_exit = 1;
			tm_notify_loader_exit = time(NULL);
		}
		else if (notify_loader_exit == 1 && time(NULL) - tm_notify_loader_exit >= WAIT_LOADER_PROCESS_EXIT_TIMEOUT)
		{
			if (kill(section_list_loader_pid, SIGKILL) < 0)
			{
				log_error("Send SIGKILL signal failed (%d)", errno);
			}
			notify_loader_exit = 2;
			tm_notify_loader_exit = time(NULL);
		}
		else if (notify_loader_exit == 2 && time(NULL) - tm_notify_loader_exit >= WAIT_LOADER_PROCESS_KILL_TIMEOUT)
		{
			log_error("Main process prepare to exit without waiting for loader process any longer");
			SYS_shutdown_incomplete = 1;
			break;
		}

		if ((pid = waitpid(section_list_loader_pid, &ret, WNOHANG)) < 0)
		{
			log_error("Error in waitpid(): %d", errno);
		}
		else if (pid == section_list_loader_pid)
		{
			SYS_loader_process_count = 0;

			if (WIFEXITED(ret))
			{
				log_common("section_list_loader process (%d) exited, status=%d", pid, WEXITSTATUS(ret));
			}
			else if (WIFSIGNALED(ret))
			{
				log_common("section_list_loader process (%d) was killed, status=%d", pid, WTERMSIG(ret));
			}
			else
			{
				log_common("section_list_loader process (%d) exited abnormally, status=%d", pid, ret);
			}
		}
		else if (pid > 0)
		{
			log_error("waitpid() returned unexpected pid: %d", pid);
		}

		if (SYS_loader_process_count > 0)
		{
			sleep(1); // second
		}
	}

	// Cleanup loaded data files
	for (int i = 0; i < data_files_load_startup_count; i++)
	{
		if (unload_file(data_files_load_startup[i]) < 0)
		{
			log_error("unload_file(%s) error", data_files_load_startup[i]);
		}
	}

	// Cleanup menu
	unload_menu(&bbs_menu);
	unload_menu(&top10_menu);

	// Cleanup LML module
	lml_cleanup();

	// Cleanup compiled filters
	bwf_cleanup();
	deny_reg_cleanup();

	// Cleanup data pools
	section_list_cleanup();
	article_block_cleanup();
	trie_dict_cleanup();
	user_list_pool_cleanup();
	mail_unread_pool_cleanup();

	// An init failure before the ftok anchors are created reaches this tail, so a missing anchor is not an error
	if (unlink(VAR_ARTICLE_BLOCK_SHM) < 0 && errno != ENOENT)
	{
		log_error("unlink(%s) error (%d)", VAR_ARTICLE_BLOCK_SHM, errno);
	}
	if (unlink(VAR_SECTION_LIST_SHM) < 0 && errno != ENOENT)
	{
		log_error("unlink(%s) error (%d)", VAR_SECTION_LIST_SHM, errno);
	}
	if (unlink(VAR_TRIE_DICT_SHM) < 0 && errno != ENOENT)
	{
		log_error("unlink(%s) error (%d)", VAR_TRIE_DICT_SHM, errno);
	}
	if (unlink(VAR_USER_LIST_SHM) < 0 && errno != ENOENT)
	{
		log_error("unlink(%s) error (%d)", VAR_USER_LIST_SHM, errno);
	}
	if (unlink(VAR_MAIL_UNREAD_SHM) < 0 && errno != ENOENT)
	{
		log_error("unlink(%s) error (%d)", VAR_MAIL_UNREAD_SHM, errno);
	}

	// The children still hold the inherited descriptor, so this only drops the main process' reference
	bbsd_instance_unlock();

	if (startup_failed)
	{
		if (server_status)
		{
			// The server ran and gave up on its loader or listener, which is not a refusal to start
			log_error("Main process exit after the socket server returned (%d)", server_status);
			if (!error_log_redir)
			{
				fprintf(stderr, "bbsd: server failed, see %s\n", LOG_FILE_ERROR);
				fflush(stderr);
			}
		}
		else
		{
			log_error("Main process exit after startup failure");
			if (!error_log_redir)
			{
				// A supervisor that restarts on any exit status must be able to tell refusal from shutdown
				fprintf(stderr, "bbsd: startup failed, see %s\n", LOG_FILE_ERROR);
				fflush(stderr);
			}
		}
	}
	else if (SYS_shutdown_incomplete)
	{
		// The stop was requested and honoured, but the escalation abandoned a process on the way out
		log_error("Main process exit with a child process left unresolved");
	}
	else
	{
		log_common("Main process exit normally");
	}

	log_end();

	return (startup_failed ? 1 : 0);
}
