/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * bbs
 *   - BBS related common definitions
 *
 * Copyright (C) 2004-2005, 2025-2027  Ling YE <leaflet@leafok.com>
 */

#ifndef _BBS_H_
#define _BBS_H_

#include <time.h>
#include <netinet/in.h>
#include <stdint.h>

enum bbs_const_t
{
    BBS_max_section = 200,
    BBS_max_class = 30,
    BBS_section_name_max_len = 20,
    BBS_section_title_max_len = 40,
    BBS_section_class_name_max_len = 20,
    BBS_section_class_title_max_len = 40,
    BBS_username_max_len = 12,
    BBS_password_max_len = 12,
    BBS_nickname_max_len = 40,
    BBS_user_tz_max_len = 50,
    BBS_login_ip_max_len = 50,

    BBS_msg_max_len = 1024,

    BBS_id_max_len = 20,
    BBS_name_max_len = 50,
    BBS_server_max_len = 255,
    BBS_address_max_len = 50,
    BBS_start_dt_max_len = 50,

    // The listener set: telnet, SSH and WebSocket share one port array and one event loop
    BBS_listener_telnet = 0,
    BBS_listener_ssh = 1,
    BBS_listener_ws = 2,
    BBS_listener_count = 3,

    BBS_max_user_count = 100000,
    BBS_max_user_online_count = 10000,

    BBS_max_user_idle_time = 600, // 10 minutes

    BBS_current_action_max_len = 20,

    // NNTP bridge (innbbsd)
    NEWS_server_max_len = 255,
    NEWS_port_default = 119,

    INND_port_default = 7777,
    INND_uid_default = 2333,
    INND_interval_default = 60,
    INND_interval_min = 5,
    INND_interval_max = 3600,
    INND_timeout_default = 8,
    INND_timeout_min = 1,
    INND_timeout_max = 120,
    INND_peer_idle_default = 60,
    INND_peer_idle_min = 5,
    INND_peer_idle_max = 3600,
    INND_max_article_default = 65536,
    INND_max_article_min = 1024,
    INND_max_article_max = 4 * 1024 * 1024,

    INND_out_mode_post = 0,
    INND_out_mode_ihave = 1,

    BBS_backend_leafok = 0,
    BBS_backend_phpbb = 1,
    BBS_backend_path_max_len = 4096,
    BBS_phpbb_batch_limit_default = 1000,
    BBS_phpbb_worker_count_default = 4,
    BBS_phpbb_worker_count_min = 1,
    BBS_phpbb_worker_count_max = 64,
};

// Backend
extern int BBS_backend;
extern char BBS_phpbb_worker[BBS_backend_path_max_len];
extern char BBS_phpbb_root[BBS_backend_path_max_len];
extern char BBS_phpbb_daemon[BBS_backend_path_max_len];
extern int BBS_phpbb_batch_limit;
extern int BBS_phpbb_worker_count;

// BBS
extern int BBS_section_list_load_interval;

extern char BBS_id[BBS_id_max_len + 1];
extern char BBS_name[BBS_name_max_len + 1];
extern char BBS_server[BBS_server_max_len + 1];
extern char BBS_address[BBS_address_max_len + 1];
extern in_port_t BBS_port[BBS_listener_count];
extern int BBS_editor_scroll_region;
extern int BBS_max_client;
extern int BBS_max_client_per_ip;
extern char BBS_start_dt[BBS_start_dt_max_len + 1];
extern int BBS_sys_id;

// NNTP bridge
extern char NEWS_server[NEWS_server_max_len + 1];
extern in_port_t NEWS_port;
extern in_port_t INND_port;
extern int INND_uid;
extern int INND_interval;
extern int INND_out_mode;
extern int INND_timeout;
extern int INND_peer_idle;
extern int INND_max_article;

// User
extern const int BBS_user_list_load_interval;
extern const int BBS_user_online_list_load_interval;

// Session
extern const int BBS_user_off_line;

extern char BBS_username[BBS_username_max_len + 1];
extern char BBS_nickname[BBS_nickname_max_len + 1];
extern char BBS_user_tz[BBS_user_tz_max_len + 1];
extern int BBS_user_exp;

extern time_t BBS_eula_tm;
extern int BBS_update_eula;

extern time_t BBS_login_tm;
extern time_t BBS_last_access_tm;
extern int BBS_visit_count;
extern time_t BBS_prev_login_tm;
extern char BBS_prev_login_ip[BBS_login_ip_max_len + 1];

extern char BBS_current_action[BBS_current_action_max_len + 1];
extern time_t BBS_current_action_tm;
extern const int BBS_current_action_refresh_interval;

// Unread mail flags shown by show_top() in the middle of the top row
enum bbs_mail_notify_t
{
    BBS_mail_notify_none = 0,
    BBS_mail_notify_mail = 1 << 0,
    BBS_mail_notify_reply = 1 << 1,
};

extern int BBS_mail_notify_flags;
extern time_t BBS_mail_check_tm;
extern const int BBS_mail_check_interval;
extern int32_t BBS_mail_seen_private_mid;
extern int32_t BBS_mail_seen_reply_mid;
extern int32_t BBS_mail_seen_sysop_mid;
extern int32_t BBS_mail_slot_index;
extern uint32_t BBS_mail_slot_generation;

extern const char *get_astro_name(time_t birthday);
extern int get_user_level(int point);
extern const char *get_user_level_name(int level);

extern char *setuserfile(char *buf, size_t len, const char *filename);

#endif //_BBS_H_
