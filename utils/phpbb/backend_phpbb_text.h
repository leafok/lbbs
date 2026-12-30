/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * backend_phpbb_text
 *   - lightweight phpBB stored post text and BBCode to LML conversion
 *
 * Copyright (C) 2004-2005, 2025-2026  Ling YE <leaflet@leafok.com>
 */

#ifndef _BACKEND_PHPBB_TEXT_H_
#define _BACKEND_PHPBB_TEXT_H_

#include <stddef.h>

// Convert phpBB stored post_text (s9e XML with BBCode source markers) to raw BBCode.
extern int bbs_backend_phpbb_post_text_to_bbcode(const char *src, char *dst, size_t dst_size);

// Convert lightweight phpBB BBCode input to LBBS LML.
extern int bbs_backend_phpbb_bbcode_to_lml(const char *src, char *dst, size_t dst_size);

// Convert phpBB stored post_text directly to LBBS LML.
extern int bbs_backend_phpbb_text_to_lml(const char *src, char *dst, size_t dst_size);

#endif //_BACKEND_PHPBB_TEXT_H_
