/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * bbs_main
 *   - entry and major procedures of user interactive access
 *
 * Copyright (C) 2004-2005, 2025-2026  Ling YE <leaflet@leafok.com>
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "article_favor.h"
#include "article_view_log.h"
#include "bbs.h"
#include "bbs_cmd.h"
#include "bbs_main.h"
#include "bwf.h"
#include "common.h"
#include "database.h"
#include "deny_reg.h"
#include "editor.h"
#include "io.h"
#include "log.h"
#include "login.h"
#include "mail_unread.h"
#include "menu.h"
#include "screen.h"
#include "section_list.h"
#include "section_list_display.h"
#include "str_process.h"
#include "trie_dict.h"
#include "user_friend.h"
#include "user_register.h"
#include "user_list.h"
#include "user_priv.h"
#include <ctype.h>
#include <errno.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#if defined(__GLIBC__)
#include <malloc.h>
#endif

static void child_proc_sig_usr1_handler(int i)
{
	// Restart log
	if (log_restart() < 0)
	{
		log_error("Restart logging failed");
	}
}

int bbs_info(void)
{
	prints("\r\n欢迎光临 \033[1;33m%s \033[32m[%s] \033[37m(%s)\033[m\r\n",
		   BBS_name, BBS_server, APP_INFO);

	return iflush();
}

int bbs_welcome(void)
{
	int u_online = 0;
	int u_anonymous = 0;
	int u_total = 0;
	int u_login_count = 0;

	if (get_user_online_list_count(&u_online, &u_anonymous) < 0)
	{
		log_error("get_user_online_list_count() error");
		u_online = 0;
	}
	u_online += u_anonymous;
	u_online++; // current user
	if (BBS_priv.uid == 0)
	{
		u_anonymous++;
	}

	if (get_user_list_count(&u_total) < 0)
	{
		log_error("get_user_list_count() error");
		u_total = 0;
	}

	if (get_user_login_count(&u_login_count) < 0)
	{
		log_error("get_user_login_count() error");
		u_login_count = 0;
	}

	// Display logo
	display_file(DATA_WELCOME, 2);

	// Display welcome message
	prints("\r\033[1;35m欢迎光临\033[33m 【 %s 】 \033[35mBBS\r\n"
		   "\033[32m目前上站人数 [\033[36m%d/%d\033[32m] "
		   "匿名游客[\033[36m%d\033[32m] "
		   "注册用户数[\033[36m%d/%d\033[32m]\r\n"
		   "从 [\033[36m%s\033[32m] 起，累计访问人次: [\033[36m%d\033[32m]\033[m\r\n",
		   BBS_name, u_online, BBS_max_client, u_anonymous, u_total,
		   BBS_max_user_count, BBS_start_dt, u_login_count);

	iflush();

	return 0;
}

int bbs_logout_db(MYSQL *db)
{
	int own_db = 0;

	if (db == NULL)
	{
		db = db_open();
		if (db == NULL)
		{
			return -1;
		}
		own_db = 1;
	}

	if (user_online_exp(db) < 0)
	{
		if (own_db)
		{
			mysql_close(db);
		}
		return -2;
	}

	if (own_db)
	{
		mysql_close(db);
	}

	display_file(DATA_GOODBYE, 1);

	log_common("User [%s] (uid=%d) logout, idle for %ld seconds since last input",
			   BBS_username, BBS_priv.uid, time(NULL) - BBS_last_access_tm);

	return 0;
}

int bbs_session_cleanup_db(MYSQL *db)
{
	int own_db = 0;

	if (db == NULL)
	{
		db = db_open();
		if (db == NULL)
		{
			return -1;
		}
		own_db = 1;
	}

	if (user_online_del(db) < 0)
	{
		if (own_db)
		{
			mysql_close(db);
		}
		return -2;
	}

	if (own_db)
	{
		mysql_close(db);
	}

	return 0;
}

int bbs_center(void)
{
	int ch;
	int loop;
	time_t t_last_action;

	BBS_last_access_tm = t_last_action = time(NULL);

	if (user_online_update("MENU") < 0)
	{
		log_error("user_online_update(MENU) error");
	}

	clearscr();

	show_top("", BBS_name, "");
	show_active_board();
	show_bottom("");
	display_menu(&bbs_menu);
	iflush();

	for (loop = 1; !SYS_server_exit && loop;)
	{
		ch = igetch(100);

		if (ch != KEY_NULL && ch != KEY_TIMEOUT)
		{
			BBS_last_access_tm = time(NULL);
			log_debug("Debug: BBS_last_access_tm is updated");
		}

		if (user_online_update("MENU") < 0)
		{
			log_error("user_online_update(MENU) error");
		}

		if (bbs_menu.choose_step == 0 && time(NULL) - t_last_action >= 10)
		{
			t_last_action = time(NULL);

			show_top("", BBS_name, "");
			show_active_board();
			show_bottom("");
			display_menu_cursor(&bbs_menu, 1);
			iflush();
		}

		switch (ch)
		{
		case KEY_NULL: // broken pipe
			log_debug("KEY_NULL");
			loop = 0;
			break;
		case KEY_TIMEOUT:
			if (time(NULL) - BBS_last_access_tm >= BBS_max_user_idle_time)
			{
				log_debug("User input timeout");
				loop = 0;
				break;
			}
			continue;
		case KEY_RESIZE:
			if (screen_wait_min_size() < 0)
			{
				loop = 0;
				break;
			}

			t_last_action = time(NULL);
			clearscr();
			show_top("", BBS_name, "");
			show_active_board();
			show_bottom("");
			display_menu(&bbs_menu);
			iflush();
			break;
		case CR:
		default:
			switch (menu_control(&bbs_menu, ch))
			{
			case EXITBBS:
			case EXITMENU:
				loop = 0;
				break;
			case REDRAW:
				t_last_action = time(NULL);
				clearscr();
				show_top("", BBS_name, "");
				show_active_board();
				show_bottom("");
				display_menu(&bbs_menu);
				break;
			case NOREDRAW:
			case UNKNOWN_CMD:
			default:
				break;
			}
			iflush();
		}
	}

	return 0;
}

int bbs_charset_select(void)
{
	char msg[LINE_BUFFER_LEN];
	int ch;

	snprintf(msg, sizeof(msg),
			 "\rChoose character set in 5 seconds, (U)UTF-8, (G)GBK [U]: ");

	while (!SYS_server_exit)
	{
		ch = press_any_key_ex(msg, 5);
		switch (toupper(ch))
		{
		case KEY_NULL:
			return -1;
		case KEY_RESIZE:
			if (screen_wait_min_size() < 0)
			{
				return -1;
			}
			clearscr();
			continue;
		case KEY_TIMEOUT:
		case CR:
		case 'U':
			break;
		case 'G':
			if (io_conv_init("GBK") < 0)
			{
				log_error("io_conv_init(%s) error", "GBK");
				return -1;
			}
			break;
		default:
			continue;
		}

		break;
	}

	snprintf(msg, sizeof(msg),
			 "\r请在5秒内选择宽字符显示规则, (V)变宽, (F)定宽? [V]: ");

	while (!SYS_server_exit)
	{
		ch = press_any_key_ex(msg, 5);
		switch (toupper(ch))
		{
		case KEY_NULL:
			return -1;
		case KEY_RESIZE:
			if (screen_wait_min_size() < 0)
			{
				return -1;
			}
			clearscr();
			continue;
		case KEY_TIMEOUT:
		case CR:
		case 'V':
			UTF8_fixed_width = 0;
			break;
		case 'F':
			UTF8_fixed_width = 1;
			break;
		default:
			continue;
		}

		break;
	}

	// GBK output maps U+30FB to U+00B7 (A1 A4), which a variable-width terminal
	// draws one column wide instead of U+30FB's two columns.
	UTF8_gbk_output = (strcasecmp(stdio_charset, "GBK") == 0);

	return 0;
}

int bbs_main(void)
{
	struct sigaction act = {0};
	char msg[LINE_BUFFER_LEN];
	MYSQL *db = NULL;

	// Set signal handler
	act.sa_handler = SIG_IGN;
	if (sigaction(SIGHUP, &act, NULL) == -1)
	{
		log_error("set signal action of SIGHUP error: %d", errno);
		goto cleanup;
	}
	act.sa_handler = SIG_DFL;
	if (sigaction(SIGCHLD, &act, NULL) == -1)
	{
		log_error("set signal action of SIGCHLD error: %d", errno);
		goto cleanup;
	}
	act.sa_handler = child_proc_sig_usr1_handler;
	if (sigaction(SIGUSR1, &act, NULL) == -1)
	{
		log_error("set signal action of SIGUSR1 error: %d", errno);
		goto cleanup;
	}

	// Set data pools in shared memory readonly
	if (set_trie_dict_shm_readonly() < 0)
	{
		goto cleanup;
	}
	if (set_article_block_shm_readonly() < 0)
	{
		goto cleanup;
	}
	if (set_section_list_shm_readonly() < 0)
	{
		goto cleanup;
	}
	if (set_user_list_pool_shm_readonly() < 0)
	{
		goto cleanup;
	}
	if (set_mail_unread_pool_shm_readonly() < 0)
	{
		goto cleanup;
	}

	// Load menu in shared memory
	if (set_menu_shm_readonly(&bbs_menu) < 0)
	{
		goto cleanup;
	}

	// Set default charset
	if (io_conv_init(BBS_default_charset) < 0)
	{
		log_error("io_conv_init(%s) error", BBS_default_charset);
		goto cleanup;
	}

	set_input_echo(0);

	// Apply the initial terminal size reported before the session loop started
	(void)io_screen_take_resize();

	// Wait until the client reports a usable terminal size
	if (screen_wait_min_size() < 0)
	{
		goto cleanup;
	}

	// Set user charset. A WebSocket terminal is UTF-8 by definition, and its user cannot
	// answer the prompt before the first screen arrives
	if (WS_v2)
	{
		// The browser renderer measures every character by its Unicode East Asian width, which
		// is the telnet prompt's default (V, variable). Counting every non-ASCII character as
		// two columns would put narrow ones (accents, Greek, em dashes) one column too wide
		UTF8_fixed_width = 0;
	}
	else if (bbs_charset_select() < 0)
	{
		goto cleanup;
	}

	// System info
	if (bbs_info() < 0)
	{
		goto cleanup;
	}

	// Welcome
	if (bbs_welcome() < 0)
	{
		goto cleanup;
	}

	// One connection covers authentication, post-login loads and the initial action update
	if ((db = db_open()) == NULL)
	{
		log_error("db_open() error");
		goto cleanup;
	}

	// User login
	if (SSH_v2)
	{
		if (user_password_change_required())
		{
			user_change_temp_password();
			goto cleanup;
		}
		if (BBS_register_pending)
		{
			BBS_register_pending = 0;
			user_register();
			goto cleanup;
		}
		snprintf(msg, sizeof(msg), "\033[1m%s 欢迎使用ssh方式访问 \033[1;33m按任意键继续...\033[m", BBS_username);
		press_any_key_ex(msg, 60);
	}
	else if (bbs_login_db(db) < 0)
	{
		goto cleanup;
	}
	log_common("User [%s] (uid=%d) login from %s:%d",
			   BBS_username, BBS_priv.uid, hostaddr_client, port_client);

	// Check EULA update status
	if (BBS_update_eula)
	{
		user_update_agreement();
		goto cleanup;
	}

	// Load section aid locations
	if (section_aid_locations_load(BBS_priv.uid) < 0)
	{
		log_error("article_view_log_load() error");
		goto cleanup;
	}

	// Load article view log
	if (article_view_log_load_db(db, BBS_priv.uid, &BBS_article_view_log, 0) < 0)
	{
		log_error("article_view_log_load() error");
		goto cleanup;
	}

	// Load article favorite
	if (article_favor_load_db(db, BBS_priv.uid, &BBS_article_favor, 0) < 0)
	{
		log_error("article_favor_load() error");
		goto cleanup;
	}

	// Load user friends
	if (user_friend_load_db(db, BBS_priv.uid, &BBS_user_friend, 0) < 0)
	{
		log_error("user_friend_load() error");
		goto cleanup;
	}

	if (user_online_update_db(db, "MENU") < 0)
	{
		log_error("user_online_update_db(MENU) error");
	}

	mysql_close(db);
	db = NULL;
#if defined(__GLIBC__)
	(void)malloc_trim(0);
#endif

	// Editor memory pools are initialized lazily by editor_data_load()

	clearscr();

	// BBS Top 10
	display_file(VAR_BBS_TOP, 1);

	// Main
	bbs_center();

	// Logout and the saves before session cleanup share one connection
	if ((db = db_open()) == NULL)
	{
		log_error("db_open() error");
	}

	// Logout
	bbs_logout_db(db);

	// Save section aid locations
	if (section_aid_locations_save(BBS_priv.uid) < 0)
	{
		log_error("article_view_log_save() error");
	}

	// Save incremental article view log
	if (article_view_log_save_inc_db(db, &BBS_article_view_log) < 0)
	{
		log_error("article_view_log_save_inc() error");
	}

	// Save incremental article favorite
	if (article_favor_save_inc_db(db, &BBS_article_favor) < 0)
	{
		log_error("article_favor_save_inc() error");
	}

	// Save incremental user friends
	if (user_friend_save_inc_db(db, &BBS_user_friend) < 0)
	{
		log_error("user_friend_save_inc() error");
	}

cleanup:
	// Cleanup session
	bbs_session_cleanup_db(db);

	if (db != NULL)
	{
		mysql_close(db);
		db = NULL;
	}

	// Cleanup iconv
	io_conv_cleanup();

	// Cleanup editor memory pool
	editor_memory_pool_cleanup();

	// Unload article view log
	article_view_log_unload(&BBS_article_view_log);

	// Unload article favor
	article_favor_unload(&BBS_article_favor);

	// Unload user friends
	user_friend_unload(&BBS_user_friend);

	// Detach menu in shared memory
	detach_menu_shm(&bbs_menu);
	detach_menu_shm(&top10_menu);

	// Detach data pools shm
	detach_mail_unread_pool_shm();
	detach_user_list_pool_shm();
	detach_section_list_shm();
	detach_article_block_shm();
	detach_trie_dict_shm();

	return 0;
}
