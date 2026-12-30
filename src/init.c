/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * init
 *   - initializer of server daemon
 *
 * Copyright (C) 2004-2005, 2025-2026  Ling YE <leaflet@leafok.com>
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "bbs.h"
#include "common.h"
#include "database.h"
#include "init.h"
#include "io.h"
#include "log.h"
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/param.h>
#include <sys/stat.h>
#include <sys/types.h>

static const char CONF_DELIM_WITH_SPACE[] = " \t\r\n";

int init_daemon(void)
{
	int pid;

	pid = fork();

	if (pid > 0) // Parent process
	{
		_exit(0);
	}
	else if (pid < 0) // error
	{
		_exit(pid);
	}

	// Child process
	setsid();

	pid = fork();

	if (pid > 0) // Parent process
	{
		_exit(0);
	}
	else if (pid < 0) // error
	{
		_exit(pid);
	}

	// Child process
	umask(022);

	return 0;
}

int load_conf(const char *conf_file)
{
	char buffer[LINE_BUFFER_LEN];
	char *saveptr = NULL;
	char *p, *q, *r;
	char *y, *m, *d;
	int v;
	FILE *fin;

	// Load configuration
	if ((fin = fopen(conf_file, "r")) == NULL)
	{
		log_error("Open %s failed", conf_file);
		return -1;
	}

	while (fgets(buffer, sizeof(buffer), fin) != NULL)
	{
		p = strtok_r(buffer, CONF_DELIM_WITH_SPACE, &saveptr);
		if (p == NULL) // Blank line
		{
			continue;
		}

		if (*p == '#' || *p == '\r' || *p == '\n') // Comment or blank line
		{
			continue;
		}

		q = strtok_r(NULL, CONF_DELIM_WITH_SPACE, &saveptr);
		if (q == NULL) // Empty value
		{
			log_error("Skip empty value of config item: %s", p);
			continue;
		}

		// Check syntax
		r = strtok_r(NULL, CONF_DELIM_WITH_SPACE, &saveptr);
		if (r != NULL && r[0] != '#')
		{
			log_error("Skip config line with extra value %s = %s %s", p, q, r);
			continue;
		}

		if (strcasecmp(p, "bbs_id") == 0)
		{
			strncpy(BBS_id, q, sizeof(BBS_id) - 1);
			BBS_id[sizeof(BBS_id) - 1] = '\0';
		}
		else if (strcasecmp(p, "bbs_name") == 0)
		{
			strncpy(BBS_name, q, sizeof(BBS_name) - 1);
			BBS_name[sizeof(BBS_name) - 1] = '\0';
		}
		else if (strcasecmp(p, "bbs_server") == 0)
		{
			strncpy(BBS_server, q, sizeof(BBS_server) - 1);
			BBS_server[sizeof(BBS_server) - 1] = '\0';
		}
		else if (strcasecmp(p, "bbs_address") == 0)
		{
			strncpy(BBS_address, q, sizeof(BBS_address) - 1);
			BBS_address[sizeof(BBS_address) - 1] = '\0';
		}
		else if (strcasecmp(p, "bbs_port") == 0)
		{
			BBS_port[BBS_listener_telnet] = (in_port_t)atoi(q);
		}
		else if (strcasecmp(p, "bbs_ssh_port") == 0)
		{
			BBS_port[BBS_listener_ssh] = (in_port_t)atoi(q);
		}
		else if (strcasecmp(p, "bbs_ws_port") == 0)
		{
			BBS_port[BBS_listener_ws] = (in_port_t)atoi(q);
		}
		else if (strcasecmp(p, "bbs_editor_scroll_region") == 0)
		{
			BBS_editor_scroll_region = atoi(q);
			if (BBS_editor_scroll_region != 0 && BBS_editor_scroll_region != 1)
			{
				log_error("Ignore config bbs_editor_scroll_region with incorrect value %d", BBS_editor_scroll_region);
				BBS_editor_scroll_region = 0;
			}
		}
		else if (strcasecmp(p, "bbs_max_client") == 0)
		{
			BBS_max_client = atoi(q);
			if (BBS_max_client <= 0 || BBS_max_client > MAX_CLIENT_LIMIT)
			{
				log_error("Ignore config bbs_max_client with incorrect value %d", BBS_max_client);
				BBS_max_client = MAX_CLIENT_LIMIT;
			}
		}
		else if (strcasecmp(p, "bbs_max_client_per_ip") == 0)
		{
			BBS_max_client_per_ip = atoi(q);
			if (BBS_max_client_per_ip <= 0 || BBS_max_client_per_ip > MAX_CLIENT_PER_IP_LIMIT)
			{
				log_error("Ignore config bbs_max_client with incorrect value %d", BBS_max_client_per_ip);
				BBS_max_client_per_ip = MAX_CLIENT_PER_IP_LIMIT;
			}
		}
		else if (strcasecmp(p, "bbs_start_dt") == 0)
		{
			y = strtok_r(q, "-", &saveptr);
			m = strtok_r(NULL, "-", &saveptr);
			d = strtok_r(NULL, "-", &saveptr);

			if (y == NULL || m == NULL || d == NULL)
			{
				log_error("Ignore config bbs_start_dt with incorrect value");
				continue;
			}
			snprintf(BBS_start_dt, sizeof(BBS_start_dt), "%4s年%2s月%2s日", y, m, d);
		}
		else if (strcasecmp(p, "bbs_sys_id") == 0)
		{
			v = atoi(q);
			if (v <= 0)
			{
				log_error("Ignore config bbs_sys_id with incorrect value %d", v);
				continue;
			}
			BBS_sys_id = v;
		}
		else if (strcasecmp(p, "news_server") == 0)
		{
			strncpy(NEWS_server, q, sizeof(NEWS_server) - 1);
			NEWS_server[sizeof(NEWS_server) - 1] = '\0';
		}
		else if (strcasecmp(p, "news_port") == 0)
		{
			v = atoi(q);
			if (v < 1 || v > 65535)
			{
				log_error("Ignore config news_port with incorrect value %d", v);
				NEWS_port = NEWS_port_default;
			}
			else
			{
				NEWS_port = (in_port_t)v;
			}
		}
		else if (strcasecmp(p, "innd_port") == 0)
		{
			v = atoi(q);
			if (v < 0 || v > 65535)
			{
				log_error("Ignore config innd_port with incorrect value %d", v);
				INND_port = INND_port_default;
			}
			else
			{
				INND_port = (in_port_t)v;
			}
		}
		else if (strcasecmp(p, "innd_uid") == 0)
		{
			v = atoi(q);
			if (v <= 0)
			{
				log_error("Ignore config innd_uid with incorrect value %d", v);
				INND_uid = INND_uid_default;
			}
			else
			{
				INND_uid = v;
			}
		}
		else if (strcasecmp(p, "innd_interval") == 0)
		{
			v = atoi(q);
			if (v < INND_interval_min || v > INND_interval_max)
			{
				log_error("Ignore config innd_interval with incorrect value %d", v);
				INND_interval = INND_interval_default;
			}
			else
			{
				INND_interval = v;
			}
		}
		else if (strcasecmp(p, "innd_out_mode") == 0)
		{
			if (strcasecmp(q, "post") == 0)
			{
				INND_out_mode = INND_out_mode_post;
			}
			else if (strcasecmp(q, "ihave") == 0)
			{
				INND_out_mode = INND_out_mode_ihave;
			}
			else
			{
				log_error("Ignore config innd_out_mode with incorrect value %s", q);
				INND_out_mode = INND_out_mode_post;
			}
		}
		else if (strcasecmp(p, "innd_timeout") == 0)
		{
			v = atoi(q);
			if (v < INND_timeout_min || v > INND_timeout_max)
			{
				log_error("Ignore config innd_timeout with incorrect value %d", v);
				INND_timeout = INND_timeout_default;
			}
			else
			{
				INND_timeout = v;
			}
		}
		else if (strcasecmp(p, "innd_peer_idle") == 0)
		{
			v = atoi(q);
			if (v < INND_peer_idle_min || v > INND_peer_idle_max)
			{
				log_error("Ignore config innd_peer_idle with incorrect value %d", v);
				INND_peer_idle = INND_peer_idle_default;
			}
			else
			{
				INND_peer_idle = v;
			}
		}
		else if (strcasecmp(p, "innd_max_article") == 0)
		{
			v = atoi(q);
			if (v < INND_max_article_min || v > INND_max_article_max)
			{
				log_error("Ignore config innd_max_article with incorrect value %d", v);
				INND_max_article = INND_max_article_default;
			}
			else
			{
				INND_max_article = v;
			}
		}
		else if (strcasecmp(p, "db_use_tls") == 0)
		{
			if (strcmp(q, "0") == 0)
			{
				DB_use_tls = 0;
			}
			else if (strcmp(q, "1") == 0)
			{
				DB_use_tls = 1;
			}
			else
			{
				log_error("Ignore config db_use_tls with incorrect value %s", q);
				DB_use_tls = 0;
			}
		}
		else if (strcasecmp(p, "db_host") == 0)
		{
			strncpy(DB_host, q, sizeof(DB_host) - 1);
			DB_host[sizeof(DB_host) - 1] = '\0';
		}
		else if (strcasecmp(p, "db_username") == 0)
		{
			strncpy(DB_username, q, sizeof(DB_username) - 1);
			DB_username[sizeof(DB_username) - 1] = '\0';
		}
		else if (strcasecmp(p, "db_password") == 0)
		{
			strncpy(DB_password, q, sizeof(DB_password) - 1);
			DB_password[sizeof(DB_password) - 1] = '\0';
		}
		else if (strcasecmp(p, "db_database") == 0)
		{
			strncpy(DB_database, q, sizeof(DB_database) - 1);
			DB_database[sizeof(DB_database) - 1] = '\0';
		}
		else if (strcasecmp(p, "db_timezone") == 0)
		{
			strncpy(DB_timezone, q, sizeof(DB_timezone) - 1);
			DB_timezone[sizeof(DB_timezone) - 1] = '\0';
		}
		else if (strcasecmp(p, "backend") == 0)
		{
			if (strcasecmp(q, "leafok") == 0 || strcasecmp(q, "mysql") == 0)
			{
				BBS_backend = BBS_backend_leafok;
			}
			else if (strcasecmp(q, "phpbb") == 0)
			{
				BBS_backend = BBS_backend_phpbb;
			}
			else
			{
				log_error("Ignore config backend with incorrect value %s", q);
			}
		}
		else if (strcasecmp(p, "phpbb_worker") == 0)
		{
			strncpy(BBS_phpbb_worker, q, sizeof(BBS_phpbb_worker) - 1);
			BBS_phpbb_worker[sizeof(BBS_phpbb_worker) - 1] = '\0';
		}
		else if (strcasecmp(p, "phpbb_root") == 0)
		{
			strncpy(BBS_phpbb_root, q, sizeof(BBS_phpbb_root) - 1);
			BBS_phpbb_root[sizeof(BBS_phpbb_root) - 1] = '\0';
		}
		else if (strcasecmp(p, "phpbb_daemon") == 0)
		{
			strncpy(BBS_phpbb_daemon, q, sizeof(BBS_phpbb_daemon) - 1);
			BBS_phpbb_daemon[sizeof(BBS_phpbb_daemon) - 1] = '\0';
		}
		else if (strcasecmp(p, "phpbb_batch_limit") == 0)
		{
			v = atoi(q);
			if (v < 1 || v > 1000)
			{
				log_error("Ignore config phpbb_batch_limit with incorrect value %d", v);
			}
			else
			{
				BBS_phpbb_batch_limit = v;
			}
		}
		else if (strcasecmp(p, "phpbb_worker_count") == 0)
		{
			v = atoi(q);
			if (v < BBS_phpbb_worker_count_min || v > BBS_phpbb_worker_count_max)
			{
				log_error("Ignore config phpbb_worker_count with incorrect value %d", v);
			}
			else
			{
				BBS_phpbb_worker_count = v;
			}
		}
		else if (strcasecmp(p, "section_list_load_interval") == 0)
		{
			v = atoi(q);
			if (v < 1 || v > 3600)
			{
				log_error("Ignore config section_list_load_interval with incorrect value %d", v);
			}
			else
			{
				BBS_section_list_load_interval = v;
			}
		}
		else
		{
			log_error("Unknown config %s = %s", p, q);
		}
	}

	fclose(fin);

	return 0;
}
