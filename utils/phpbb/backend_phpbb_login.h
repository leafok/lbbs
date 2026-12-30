/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * backend_phpbb_login
 *   - phpBB backend login and session operations for LBBS
 *
 * Copyright (C) 2004-2005, 2025-2026  Ling YE <leaflet@leafok.com>
 */

#ifndef _BACKEND_PHPBB_LOGIN_H_
#define _BACKEND_PHPBB_LOGIN_H_

extern int backend_phpbb_login(void);
extern int backend_phpbb_session_load(void);
extern int backend_phpbb_session_save(void);
extern void backend_phpbb_session_cleanup(void);
extern int backend_phpbb_update_agreement(void);
extern int backend_phpbb_ssh_auth(const char *username, const char *password);
extern void backend_phpbb_ssh_cleanup(void);
extern int backend_phpbb_user_online_update(const char *action);

#endif //_BACKEND_PHPBB_LOGIN_H_
