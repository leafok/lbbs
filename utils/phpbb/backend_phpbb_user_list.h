/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * backend_phpbb_user_list
 *   - phpBB user list and online user list backend for LBBS
 *
 * Copyright (C) 2004-2005, 2025-2027  Ling YE <leaflet@leafok.com>
 */

#ifndef _BACKEND_PHPBB_USER_LIST_H_
#define _BACKEND_PHPBB_USER_LIST_H_

#include "backend.h"
#include "backend_phpbb_client.h"

extern void backend_phpbb_user_list_set_backend(BBS_BACKEND_PHPBB *backend);
extern int backend_phpbb_user_list_load(USER_LIST *p_list);
extern int backend_phpbb_user_online_list_load(USER_ONLINE_LIST *p_online_list, int *p_login_count);

#endif //_BACKEND_PHPBB_USER_LIST_H_
