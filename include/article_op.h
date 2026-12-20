/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * article_op
 *   - basic operations of articles
 *
 * Copyright (C) 2004-2005, 2025-2026  Ling YE <leaflet@leafok.com>
 */

#ifndef _ARTICLE_OP_H_
#define _ARTICLE_OP_H_

#include "section_list.h"
#include <stdint.h>

extern int display_article_meta(int32_t aid);
extern int article_excerption_set(SECTION_LIST *p_section, int32_t aid, int8_t set);

// The process-local view of an article's flag
extern int8_t article_excerption_of(const ARTICLE *p_article);

#endif //_ARTICLE_OP_H_
