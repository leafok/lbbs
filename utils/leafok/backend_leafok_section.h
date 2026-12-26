/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * backend_leafok_section
 *   - leafok topic topology operations on LBBS section lists
 *
 * Copyright (C) 2004-2005, 2025-2026  Ling YE <leaflet@leafok.com>
 */

#ifndef _BACKEND_LEAFOK_SECTION_H_
#define _BACKEND_LEAFOK_SECTION_H_

#include "section_list.h"
#include <stdint.h>

extern int backend_leafok_locate_article_aid(const SECTION_LIST *p_section, const ARTICLE *p_article_cur,
											 int direction, int step, int32_t *p_aid);

#endif //_BACKEND_LEAFOK_SECTION_H_
