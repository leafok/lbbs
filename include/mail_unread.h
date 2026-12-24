/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * mail_unread
 *   - loader-built shared map of maximum unread mail IDs by user and type
 *
 * Copyright (C) 2004-2005, 2025-2026  Ling YE <leaflet@leafok.com>
 */

#ifndef _MAIL_UNREAD_H_
#define _MAIL_UNREAD_H_

#include "bbs.h"
#include <mysql.h>
#include <stdint.h>

enum mail_unread_constant_t
{
	MAIL_UNREAD_MAX_USERS = 1 << 18,
};

struct mail_unread_mids_t
{
	int32_t mid_private;
	int32_t mid_reply;
	int32_t mid_sysop;
};
typedef struct mail_unread_mids_t MAIL_UNREAD_MIDS;

extern int mail_unread_pool_init(const char *filename);
extern void mail_unread_pool_cleanup(void);
extern int set_mail_unread_pool_shm_readonly(void);
extern int detach_mail_unread_pool_shm(void);

// Loader operations. *p_watermark is the highest bbs_msg MID already consumed by the loader.
extern int mail_unread_load_all(MYSQL *db, int32_t *p_watermark);
extern int mail_unread_load_incremental(MYSQL *db, int32_t *p_watermark);

// Session lookup in shared memory.
// Return 1 when found, 0 when absent, or <0 on error.
extern int mail_unread_find_slot(int32_t uid, int32_t *p_slot);
// Return 1 when read, 0 when the slot index is invalid, or <0 on error.
extern int mail_unread_read_slot(int32_t slot, MAIL_UNREAD_MIDS *p_mids);
// Return 0 on success, or <0 on error.
extern int mail_unread_get_generation(uint32_t *p_generation);
extern int mail_unread_get(int32_t uid, MAIL_UNREAD_MIDS *p_mids);

#endif //_MAIL_UNREAD_H_
