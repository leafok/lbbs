/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * backend_phpbb_loader
 *   - project phpBB snapshot/change events into LBBS shared-memory article lists
 *
 * Copyright (C) 2004-2005, 2025-2026  Ling YE <leaflet@leafok.com>
 */

#ifndef _BACKEND_PHPBB_LOADER_H_
#define _BACKEND_PHPBB_LOADER_H_

#include "backend_phpbb_client.h"

// Load phpBB forums as LBBS sections (forum_type == 1 only).
extern int phpbb_loader_load_sections(BBS_BACKEND_PHPBB *backend);

// Capture the current change cursor, then load all posts via snapshot.
// The captured cursor is kept for subsequent phpbb_loader_poll_changes().
extern int phpbb_loader_initial_snapshot(BBS_BACKEND_PHPBB *backend, int batch_limit);

// Apply pending post/topic changes since the last cursor.
extern int phpbb_loader_poll_changes(BBS_BACKEND_PHPBB *backend, int batch_limit);

// Loader backend entry points used by the generic loader orchestration.
extern int backend_phpbb_loader_init(void);
extern void backend_phpbb_loader_cleanup(void);
extern int backend_phpbb_loader_load_sections(int update_gen_ex);
extern int backend_phpbb_loader_initial_sync(void);
extern int backend_phpbb_loader_poll(void);

#endif //_BACKEND_PHPBB_LOADER_H_
