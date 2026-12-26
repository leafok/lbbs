/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * login
 *   - user authentication and online status manager
 *
 * Copyright (C) 2004-2005, 2025-2026  Ling YE <leaflet@leafok.com>
 */

#ifndef _LOGIN_H_
#define _LOGIN_H_

extern const int BBS_login_retry_times;

extern int user_online_update(const char *action);

extern int user_mail_notify_sync(int ack_mail, int ack_reply);

#endif //_LOGIN_H_
