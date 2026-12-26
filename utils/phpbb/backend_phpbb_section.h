/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * backend_phpbb_section
 *   - phpBB topic topology operations on LBBS section lists
 *
 * Copyright (C) 2004-2005, 2025-2026  Ling YE <leaflet@leafok.com>
 */

#ifndef _BACKEND_PHPBB_SECTION_H_
#define _BACKEND_PHPBB_SECTION_H_

#include "section_list.h"
#include <stdint.h>

extern int backend_phpbb_locate_article_aid(const SECTION_LIST *p_section, const ARTICLE *p_article_cur,
											int direction, int step, int32_t *p_aid);
extern int backend_phpbb_reroot_topic(SECTION_LIST *p_section, int32_t new_root_aid);
extern int backend_phpbb_promote_topic_root(SECTION_LIST *p_section, int32_t new_root_aid);
extern int backend_phpbb_merge_topics(SECTION_LIST *p_section, int32_t dest_root_aid, int32_t src_root_aid);
extern int backend_phpbb_move_article(SECTION_LIST *p_section_src, SECTION_LIST *p_section_dest,
									  int32_t aid, int32_t dest_tid);

#endif //_BACKEND_PHPBB_SECTION_H_
