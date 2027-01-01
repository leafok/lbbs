/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * section_list_display
 *   - user interactive feature of section articles list
 *
 * Copyright (C) 2004-2005, 2025-2027  Ling YE <leaflet@leafok.com>
 */

#ifndef _SECTION_LIST_DISPLAY_H_
#define _SECTION_LIST_DISPLAY_H_

#include "section_list.h"

extern int section_list_display(const char *sname, int32_t aid);

// Interactive section-name prefix search: 1 and p_sname set when a section is chosen,
// 0 on cancel / no match, < 0 on error.
extern int section_list_search_select(char *p_sname, size_t sname_size);
extern int section_list_search(void);

extern int section_list_group_display(void);
extern int section_list_all_display(void);
extern int section_list_favor_display(void);
extern int section_list_ex_group_display(void);

extern int section_list_ex_dir_display(SECTION_LIST *p_section);

extern int section_aid_locations_save(int uid);
extern int section_aid_locations_load(int uid);

#endif //_SECTION_LIST_DISPLAY_H_
