/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * login
 *   - user authentication and online status manager
 *
 * Copyright (C) 2004-2005, 2025-2026  Ling YE <leaflet@leafok.com>
 */

#ifndef _LOGIN_H_
#define _LOGIN_H_

#include <mysql.h>

extern const int BBS_login_retry_times;

extern void login_fail(void);

extern int bbs_login_db(MYSQL *db);

extern int check_user_db(MYSQL *db, const char *username, const char *password);

extern int user_password_change_required(void);
extern int user_change_temp_password(void);

extern int load_user_info(MYSQL *db, int BBS_uid);

extern int load_guest_info_db(MYSQL *db);

extern int user_online_add(MYSQL *db);
extern int user_online_del(MYSQL *db);
extern int user_online_exp(MYSQL *db);

extern int user_online_update(const char *action);
extern int user_online_update_db(MYSQL *db, const char *action);

extern int user_mail_notify_sync(int ack_mail, int ack_reply);

extern int user_update_agreement(void);

#endif //_LOGIN_H_
