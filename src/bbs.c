/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * bbs
 *   - BBS related common definitions
 *
 * Copyright (C) 2004-2005, 2025-2027  Ling YE <leaflet@leafok.com>
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "bbs.h"
#include "common.h"
#include "user_priv.h"
#include <limits.h>
#include <stdio.h>
#include <signal.h>
#include <time.h>

enum _bbs_port_constant_t
{
	BBS_port_default = 23,
	BBS_ssh_port_default = 22,
	BBS_ws_port_default = 0, // disabled until configured
};

// BBS enviroment
char BBS_id[BBS_id_max_len + 1] = "Example BBS";
char BBS_name[BBS_name_max_len + 1] = "Example Site Name";
char BBS_server[BBS_server_max_len + 1] = "bbs.example.com";
char BBS_address[BBS_address_max_len + 1] = "0.0.0.0";
in_port_t BBS_port[BBS_listener_count] = {BBS_port_default, BBS_ssh_port_default, BBS_ws_port_default};
int BBS_editor_scroll_region = 0; // Cterm/Fterm DECSTBM support is unverified
int BBS_max_client = MAX_CLIENT_LIMIT;
int BBS_max_client_per_ip = MAX_CLIENT_PER_IP_LIMIT;
char BBS_start_dt[BBS_start_dt_max_len + 1] = "2000年 1月 1日";
int BBS_sys_id = 1;

// NNTP bridge (innbbsd); no upstream and no listener until configured
char NEWS_server[NEWS_server_max_len + 1] = "";
in_port_t NEWS_port = NEWS_port_default;
in_port_t INND_port = INND_port_default;
int INND_uid = INND_uid_default;
int INND_interval = INND_interval_default;
int INND_out_mode = INND_out_mode_post;
int INND_timeout = INND_timeout_default;
int INND_peer_idle = INND_peer_idle_default;
int INND_max_article = INND_max_article_default;

int BBS_backend = BBS_backend_leafok;
char BBS_phpbb_worker[BBS_backend_path_max_len] = "";
char BBS_phpbb_root[BBS_backend_path_max_len] = "";
char BBS_phpbb_daemon[BBS_backend_path_max_len] = "";
int BBS_phpbb_batch_limit = BBS_phpbb_batch_limit_default;
int BBS_phpbb_worker_count = BBS_phpbb_worker_count_default;

int BBS_section_list_load_interval = 1; // second

// User
const int BBS_user_list_load_interval = 60;		  // 1 minute
const int BBS_user_online_list_load_interval = 5; // 5 seconds
const int BBS_user_off_line = 900;				  // 15 minutes

char BBS_username[BBS_username_max_len + 1];
char BBS_nickname[BBS_nickname_max_len + 1];
char BBS_user_tz[BBS_user_tz_max_len + 1];
int BBS_user_exp;

time_t BBS_eula_tm;
int BBS_update_eula = 0;

time_t BBS_login_tm;
time_t BBS_last_access_tm;
int BBS_visit_count = 0;
time_t BBS_prev_login_tm = 0;
char BBS_prev_login_ip[BBS_login_ip_max_len + 1];

char BBS_current_action[BBS_current_action_max_len + 1];
time_t BBS_current_action_tm;

const int BBS_current_action_refresh_interval = 60; // 1 minute

int BBS_mail_notify_flags = BBS_mail_notify_none;
time_t BBS_mail_check_tm = 0;
const int BBS_mail_check_interval = 60; // 1 minute
int32_t BBS_mail_seen_private_mid = 0;
int32_t BBS_mail_seen_reply_mid = 0;
int32_t BBS_mail_seen_sysop_mid = 0;
int32_t BBS_mail_slot_index = -1;
uint32_t BBS_mail_slot_generation = 0;

static const int astro_dates[] = {
	21, 20, 21, 21, 22, 22, 23, 24, 24, 24, 23, 22};

static const char *astro_names[] = {
	"摩羯", "水瓶", "双鱼", "白羊", "金牛", "双子", "巨蟹", "狮子", "处女", "天秤", "天蝎", "射手", "摩羯"};

static const int BBS_user_level_points[] = {
	INT_MIN, // 0
	50,		 // 1
	200,	 // 2
	500,	 // 3
	1000,	 // 4
	2000,	 // 5
	5000,	 // 6
	10000,	 // 7
	20000,	 // 8
	30000,	 // 9
	50000,	 // 10
	60000,	 // 11
	70000,	 // 12
	80000,	 // 13
	90000,	 // 14
	100000,	 // 15
};

static const char *BBS_user_level_names[] = {
	"新手上路", // 0
	"初来乍练", // 1
	"白手起家", // 2
	"略懂一二", // 3
	"小有作为", // 4
	"对答如流", // 5
	"精于此道", // 6
	"博大精深", // 7
	"登峰造极", // 8
	"论坛砥柱", // 9
	"☆☆☆☆☆",	// 10
	"★☆☆☆☆",	// 11
	"★★☆☆☆",	// 12
	"★★★☆☆",	// 13
	"★★★★☆",	// 14
	"★★★★★",	// 15
};

static const int BBS_user_level_cnt = sizeof(BBS_user_level_names) / sizeof(const char *);

const char *get_astro_name(time_t birthday)
{
	struct tm tm_birth;

	gmtime_r(&birthday, &tm_birth);

	if (tm_birth.tm_mday < astro_dates[tm_birth.tm_mon])
	{
		return astro_names[tm_birth.tm_mon];
	}

	return astro_names[tm_birth.tm_mon + 1];
}

int get_user_level(int point)
{
	int left;
	int right;
	int mid;

	left = 0;
	right = BBS_user_level_cnt - 1;

	while (left < right)
	{
		mid = (left + right) / 2;
		if (point < BBS_user_level_points[mid])
		{
			right = mid - 1;
		}
		else if (point > BBS_user_level_points[mid])
		{
			left = mid + 1;
		}
		else // if (point == user_level_points[mid])
		{
			left = mid;
			break;
		}
	}

	if (point < BBS_user_level_points[left])
	{
		left--;
	}

	return left;
}

const char *get_user_level_name(int level)
{
	return BBS_user_level_names[level];
}

char *setuserfile(char *buf, size_t len, const char *filename)
{
	snprintf(buf, len, "%s/%d", filename, BBS_priv.uid);
	return buf;
}
