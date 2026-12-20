/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * mail
 *   - user interactive feature to read / send / delete private messages
 *
 * Copyright (C) 2004-2005, 2025-2026  Ling YE <leaflet@leafok.com>
 */

#ifndef _MAIL_H_
#define _MAIL_H_

#include <stdint.h>

enum mail_constant_t
{
	MAIL_SUBJECT_MAX_CHARS = 80,
	MAIL_SUBJECT_BUF_LEN = MAIL_SUBJECT_MAX_CHARS * 4 + 1,
	MAIL_PREVIEW_CHARS = 128,
	MAIL_PREVIEW_BUF_LEN = MAIL_PREVIEW_CHARS * 4 + 1,
};

extern int mail_inbox_view(void);
extern int mail_sent_view(void);
extern int mail_reply_articles_view(void);
extern int mail_compose_view(void);
extern int mail_compose_to_user(int32_t uid);

#endif //_MAIL_H_
