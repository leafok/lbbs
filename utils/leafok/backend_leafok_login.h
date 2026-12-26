/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * backend_leafok_login
 *   - leafok_bbs MySQL login, session and online-status backend for LBBS
 *
 * Copyright (C) 2004-2005, 2025-2026  Ling YE <leaflet@leafok.com>
 */

#ifndef _BACKEND_LEAFOK_LOGIN_H_
#define _BACKEND_LEAFOK_LOGIN_H_

#include "backend.h"
#include <mysql.h>

extern int backend_leafok_login(void);
extern int backend_leafok_session_load(void);
extern int backend_leafok_session_save(void);
extern void backend_leafok_session_cleanup(void);
extern int backend_leafok_update_agreement(void);
extern int backend_leafok_ssh_auth(const char *username, const char *password);
extern void backend_leafok_ssh_cleanup(void);
extern int backend_leafok_user_online_update(const char *action);

extern int bbs_login_db(MYSQL *db);
extern int check_user_db(MYSQL *db, const char *username, const char *password);
extern int load_user_info(MYSQL *db, int BBS_uid);
extern int load_guest_info_db(MYSQL *db);
extern int user_password_change_required(void);
extern int user_change_temp_password(void);
extern int user_update_agreement(void);
extern int user_online_add(MYSQL *db);
extern int user_online_del(MYSQL *db);
extern int user_online_exp(MYSQL *db);
extern int user_online_update_db(MYSQL *db, const char *action);

#endif //_BACKEND_LEAFOK_LOGIN_H_
