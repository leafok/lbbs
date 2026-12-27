/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * backend_leafok_user_list
 *   - leafok_bbs MySQL user list and online user list backend for LBBS
 *
 * Copyright (C) 2004-2005, 2025-2026  Ling YE <leaflet@leafok.com>
 */

#ifndef _BACKEND_LEAFOK_USER_LIST_H_
#define _BACKEND_LEAFOK_USER_LIST_H_

#include "backend.h"

extern int backend_leafok_user_list_load(USER_LIST *p_list);
extern int backend_leafok_user_online_list_load(USER_ONLINE_LIST *p_online_list, int *p_login_count);

#endif //_BACKEND_LEAFOK_USER_LIST_H_
