/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * user_list_display
 *   - user interactive list of (online) users
 *
 * Copyright (C) 2004-2005, 2025-2026  Ling YE <leaflet@leafok.com>
 */

#ifndef _USER_LIST_DISPLAY_H_
#define _USER_LIST_DISPLAY_H_

#include "user_list.h"

extern int user_list_display(int online_user);

// Interactive username-prefix search shared by the user list and mail compose.
// Keeps prompting until a user is selected (1, p_uid/p_username set), cancelled or not found (0),
// or an error occurs (<0).
extern int user_list_search_select(int32_t *p_uid, char *p_username, size_t username_size);
extern int user_list_search(void);

#endif //_USER_LIST_DISPLAY_H_
