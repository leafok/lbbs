/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * backend_text
 *   - dispatch backend content conversion to LML
 *
 * Copyright (C) 2004-2005, 2025-2026  Ling YE <leaflet@leafok.com>
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "backend.h"
#include "backend_phpbb_text.h"
#include "bbs.h"
#include <string.h>

int bbs_backend_content_to_lml(const char *content, char *buf, size_t buf_size)
{
	size_t len;

	if (content == NULL || buf == NULL || buf_size == 0)
	{
		return -1;
	}
	if (BBS_backend == BBS_backend_phpbb)
	{
		return bbs_backend_phpbb_bbcode_to_lml(content, buf, buf_size);
	}
	len = strlen(content);
	if (len >= buf_size)
	{
		len = buf_size - 1;
	}
	memcpy(buf, content, len);
	buf[len] = '\0';
	return 0;
}
