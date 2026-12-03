/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * main
 *   - entry of server program
 *
 * Copyright (C) 2004-2025  Leaflet <leaflet@leafok.com>
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "bbs.h"
#include "bwf.h"
#include "common.h"
#include "file_loader.h"
#include "init.h"
#include "io.h"
#include "log.h"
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

static void app_help(void)
{
	fprintf(stderr, "Usage: bbsd [-fhv] [...]\n\n"
					"-f\t--foreground\t\tForce program run in foreground\n"
					"-h\t--help\t\t\tDisplay this help message\n"
					"-v\t--version\t\tDisplay version information\n"
					"\t--display-log\t\tDisplay standard log information\n"
					"\t--display-error-log\tDisplay error log information\n"
					"\n    If meet any bug, please report to <leaflet@leafok.com>\n\n");
}

static void arg_error(void)
{
	fprintf(stderr, "Invalid arguments\n");
	app_help();
}

enum _daemon_constant_t
{
	WAIT_LOADER_PROCESS_EXIT_TIMEOUT = 10, // second
	WAIT_LOADER_PROCESS_KILL_TIMEOUT = 5,  // second
};

int main(int argc, char *argv[])
{
	char file_path_temp[FILE_PATH_LEN];
	int daemon = 1;
	int std_log_redir = 0;
	int error_log_redir = 0;
	FILE *fp;
	int ret;
	int last_aid;
	int start_aid;
	struct sigaction act = {0};
	int i;
	int j;
	pid_t pid;
	int notify_loader_exit = 0;
	time_t tm_notify_loader_exit = 0;

	// Parse args
	for (i = 1; i < argc; i++)
	{
		switch (argv[i][0])
		{
		case '-':
			if (argv[i][1] != '-')
			{
				for (j = 1; j < strlen(argv[i]); j++)
				{
					switch (argv[i][j])
					{
					case 'f':
						daemon = 0;
						break;
					case 'h':
						app_help();
						return 0;
					case 'v':
						puts(APP_INFO);
						return 0;
					default:
						arg_error();
						return 1;
					}
				}
			}
			else
			{
				if (strcmp(argv[i] + 2, "foreground") == 0)
				{
					daemon = 0;
					break;
				}
				if (strcmp(argv[i] + 2, "help") == 0)
				{
					app_help();
					return 0;
				}
				if (strcmp(argv[i] + 2, "version") == 0)
				{
					puts(APP_INFO);
					return 0;
				}
				if (strcmp(argv[i] + 2, "display-log") == 0)
				{
					std_log_redir = 1;
				}
				if (strcmp(argv[i] + 2, "display-error-log") == 0)
				{
					error_log_redir = 1;
				}
			}
			break;
		}
	}

	// Initialize daemon
	if (daemon)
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

	// Initialize log
	if (log_begin(LOG_FILE_INFO, LOG_FILE_ERROR) < 0)
	{
		return -1;
	}

	if ((!daemon) && std_log_redir)
	{
		log_common_redir(STDERR_FILENO);
	}
	if ((!daemon) && error_log_redir)
	{
		log_error_redir(STDERR_FILENO);
	}

	log_common("Starting %s\n", APP_INFO);

	// Load configuration
	if (load_conf(CONF_BBSD) < 0)
	{
		return -2;
	}

	// Load BWF config
	if (bwf_load(CONF_BWF) < 0)
	{
		return -2;
	}

	// Check article cache dir
	ret = mkdir(VAR_ARTICLE_CACHE_DIR, 0750);
	if (ret == -1 && errno != EEXIST)
	{
		log_error("mkdir(%s) error (%d)\n", VAR_ARTICLE_CACHE_DIR, errno);
		goto cleanup;
	}

	// Check section aid location dir
	ret = mkdir(VAR_SECTION_AID_LOC_DIR, 0750);
	if (ret == -1 && errno != EEXIST)
	{
		log_error("mkdir(%s) error (%d)\n", VAR_SECTION_AID_LOC_DIR, errno);
		goto cleanup;
	}

	// Initialize data pools
	if ((fp = fopen(VAR_ARTICLE_BLOCK_SHM, "w")) == NULL)
	{
		log_error("fopen(%s) error\n", VAR_ARTICLE_BLOCK_SHM);
		goto cleanup;
	}
	fclose(fp);
	if ((fp = fopen(VAR_SECTION_LIST_SHM, "w")) == NULL)
	{
		log_error("fopen(%s) error\n", VAR_SECTION_LIST_SHM);
		goto cleanup;
	}
	fclose(fp);
	if ((fp = fopen(VAR_TRIE_DICT_SHM, "w")) == NULL)
	{
		log_error("fopen(%s) error\n", VAR_TRIE_DICT_SHM);
		goto cleanup;
	}
	fclose(fp);
	if ((fp = fopen(VAR_USER_LIST_SHM, "w")) == NULL)
	{
		log_error("fopen(%s) error\n", VAR_USER_LIST_SHM);
		goto cleanup;
	}
	fclose(fp);

	if (trie_dict_init(VAR_TRIE_DICT_SHM, TRIE_NODE_PER_POOL) < 0)
	{
		log_error("trie_dict_init(%s, %d) error\n", VAR_TRIE_DICT_SHM, TRIE_NODE_PER_POOL);
		goto cleanup;
	}
	if (article_block_init(VAR_ARTICLE_BLOCK_SHM, BBS_article_limit_per_section * BBS_max_section / BBS_article_count_per_block) < 0)
	{
		log_error("article_block_init(%s, %d) error\n", VAR_ARTICLE_BLOCK_SHM, BBS_article_limit_per_section * BBS_max_section / BBS_article_count_per_block);
		goto cleanup;
	}
	if (section_list_init(VAR_SECTION_LIST_SHM) < 0)
	{
		log_error("section_list_pool_init(%s) error\n", VAR_SECTION_LIST_SHM);
		goto cleanup;
	}

	// Load BBS cmd
	if (load_cmd() < 0)
	{
		goto cleanup;
	}

	// Load menus
	if (load_menu(&bbs_menu, CONF_MENU) < 0)
	{
		log_error("load_menu(%s) error\n", CONF_MENU);
		goto cleanup;
	}
	if (load_menu(&top10_menu, CONF_TOP10_MENU) < 0)
	{
		log_error("load_menu(%s) error\n", CONF_TOP10_MENU);
		goto cleanup;
	}
	top10_menu.allow_exit = 1;

	// Load data files
	if (file_loader_init() < 0)
	{
		log_error("file_loader_init() error\n");
		goto cleanup;
	}
	for (int i = 0; i < data_files_load_startup_count; i++)
	{
		if (load_file(data_files_load_startup[i]) < 0)
		{
			log_error("load_file(%s) error\n", data_files_load_startup[i]);
		}
	}

	// Load user_list and online_user_list
	if (user_list_pool_init(VAR_USER_LIST_SHM) < 0)
	{
		log_error("user_list_pool_init(%s) error\n", VAR_USER_LIST_SHM);
		goto cleanup;
	}
	if (user_list_pool_reload(0) < 0)
	{
		log_error("user_list_pool_reload(all_user) error\n");
		goto cleanup;
	}
	if (user_list_pool_reload(1) < 0)
	{
		log_error("user_list_pool_reload(online_user) error\n");
		goto cleanup;
	}

	// Load section config and gen_ex
	if ((ret = load_section_config_from_db(1)) < 0)
	{
		log_error("load_section_config_from_db(update_gen_ex = 1) error (%d), refusing to start\n", ret);
		goto cleanup;
	}

	set_last_article_op_log_from_db();
	last_aid = 0;

	// Load section articles
	do
	{
		start_aid = last_aid + 1;

		if ((ret = append_articles_from_db(start_aid, 1, LOAD_ARTICLE_COUNT_LIMIT)) < 0)
		{
			log_error("append_articles_from_db(start_aid = %d, global_lock = 1, limit = %d) error (%d), refusing to start\n",
					  start_aid, LOAD_ARTICLE_COUNT_LIMIT, ret);
			goto cleanup;
		}

		last_aid = article_block_last_aid();
	} while (ret == LOAD_ARTICLE_COUNT_LIMIT);

	log_common("Initially load %d articles, last_aid = %d\n", article_block_article_count(), article_block_last_aid());

	if ((ret = user_stat_update()) < 0)
	{
		log_error("user_stat_update() error\n");
		goto cleanup;
	}

	// Set signal handler
	act.sa_handler = sig_hup_handler;
	if (sigaction(SIGHUP, &act, NULL) == -1)
	{
		log_error("set signal action of SIGHUP error: %d\n", errno);
		goto cleanup;
	}
	act.sa_handler = sig_chld_handler;
	if (sigaction(SIGCHLD, &act, NULL) == -1)
	{
		log_error("set signal action of SIGCHLD error: %d\n", errno);
		goto cleanup;
	}
	act.sa_handler = sig_term_handler;
	if (sigaction(SIGTERM, &act, NULL) == -1)
	{
		log_error("set signal action of SIGTERM error: %d\n", errno);
		goto cleanup;
	}
	act.sa_handler = SIG_IGN;
	if (sigaction(SIGPIPE, &act, NULL) == -1)
	{
		log_error("set signal action of SIGPIPE error: %d\n", errno);
		goto cleanup;
	}

	// Launch section_list_loader process
	if (section_list_loader_launch() < 0)
	{
		log_error("section_list_loader_launch() error\n");
		goto cleanup;
	}

	// Initialize socket server
	net_server(BBS_address, BBS_port);

cleanup:
	// Cleanup loader process if still running
	while (SYS_loader_process_count > 0)
	{
		if (notify_loader_exit == 0)
		{
			if (kill(section_list_loader_pid, SIGTERM) < 0)
			{
				log_error("Send SIGTERM signal failed (%d)\n", errno);
			}
			notify_loader_exit = 1;
			tm_notify_loader_exit = time(NULL);
		}
		else if (notify_loader_exit == 1 && time(NULL) - tm_notify_loader_exit >= WAIT_LOADER_PROCESS_EXIT_TIMEOUT)
		{
			if (kill(section_list_loader_pid, SIGKILL) < 0)
			{
				log_error("Send SIGKILL signal failed (%d)\n", errno);
			}
			notify_loader_exit = 2;
			tm_notify_loader_exit = time(NULL);
		}
		else if (notify_loader_exit == 2 && time(NULL) - tm_notify_loader_exit >= WAIT_LOADER_PROCESS_KILL_TIMEOUT)
		{
			log_error("Main process prepare to exit without waiting for loader process any longer\n");
			break;
		}

		if ((pid = waitpid(section_list_loader_pid, &ret, WNOHANG)) < 0)
		{
			log_error("Error in waitpid(): %d\n", errno);
		}
		else if (pid == section_list_loader_pid)
		{
			SYS_loader_process_count = 0;

			if (WIFEXITED(ret))
			{
				log_common("section_list_loader process (%d) exited, status=%d\n", pid, WEXITSTATUS(ret));
			}
			else if (WIFSIGNALED(ret))
			{
				log_common("section_list_loader process (%d) was killed, status=%d\n", pid, WTERMSIG(ret));
			}
			else
			{
				log_common("section_list_loader process (%d) exited abnormally, status=%d\n", pid, ret);
			}
		}
		else if (pid > 0)
		{
			log_error("waitpid() returned unexpected pid: %d\n", pid);
		}

		if (SYS_loader_process_count > 0)
		{
			sleep(1); // second
		}
	}

	// Cleanup loaded data files
	file_loader_cleanup();

	// Cleanup menu
	unload_menu(&bbs_menu);
	unload_menu(&top10_menu);

	// Cleanup data pools
	section_list_cleanup();
	article_block_cleanup();
	trie_dict_cleanup();
	user_list_pool_cleanup();

	// Cleanup BWF
	bwf_unload();

	if (unlink(VAR_ARTICLE_BLOCK_SHM) < 0)
	{
		log_error("unlink(%s) error\n", VAR_ARTICLE_BLOCK_SHM);
	}
	if (unlink(VAR_SECTION_LIST_SHM) < 0)
	{
		log_error("unlink(%s) error\n", VAR_SECTION_LIST_SHM);
	}
	if (unlink(VAR_TRIE_DICT_SHM) < 0)
	{
		log_error("unlink(%s) error\n", VAR_TRIE_DICT_SHM);
	}
	if (unlink(VAR_USER_LIST_SHM) < 0)
	{
		log_error("unlink(%s) error\n", VAR_SECTION_LIST_SHM);
	}

	log_common("Main process exit normally\n");

	log_end();

	return 0;
}
