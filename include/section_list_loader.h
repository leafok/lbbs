/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * section_list_loader
 *   - load and query operations of section articles
 *
 * Copyright (C) 2004-2005, 2025-2026  Ling YE <leaflet@leafok.com>
 */

#ifndef _SECTION_LIST_LOADER_H_
#define _SECTION_LIST_LOADER_H_

#include "menu.h"
#include "section_list.h"
#include <mysql.h>

enum section_list_loader_constant_t
{
	ERR_UNKNOWN_SECTION = -101,
	LOAD_ARTICLE_COUNT_LIMIT = 1000,
	OP_LOG_BLOCKED_ALARM_TICKS = 60,
	APPEND_ARTICLES_RETRY = 1,
};

extern int section_list_loader_pid;

extern int load_section_config_from_db(int update_gen_ex);

// Input global_lock = 0 : lock / unlock corresponding section per article
//                     1 : lock / unlock all sections per invocation
// Return on success : 0 when the load is complete (count is returned through p_article_count)
//                     APPEND_ARTICLES_RETRY when the next call can continue loading
//           failure : lock / unlock error (-1)
//                   : unknown section found (ERR_UNKNOWN_SECTION)
extern int append_articles_from_db(int32_t start_aid, int global_lock, int article_count_limit,
								   int *p_article_count);

extern int set_last_article_op_log_from_db(void);

// Return on success : count of appended articles (>= 0)
//           failure : lock / unlock error (-1)
//                   : unknown section found (ERR_UNKNOWN_SECTION)
extern int apply_article_op_log_from_db(int op_count_limit);

extern int section_list_loader_launch(void);

// Return on success : 0
//           failure : error number (< 0)
extern int query_section_articles(SECTION_LIST *p_section, int page_id, int page_size, const ARTICLE *p_articles[],
								  int *p_article_count, int *p_page_count, int *p_ontop_start_offset);

// Input direction =  0 : locate p_article_cur
//                   -1 :        p_article_cur->p_topic_prior
//                    1 :        p_article_cur->p_topic_next
// Return on success : found (1)
//                   : not found (0)
//           failure : error number (< 0)
extern int locate_article_in_section(SECTION_LIST *p_section, const ARTICLE *p_article_cur, int direction, int step,
									 int *p_page_id, int *p_visible_offset, int *p_article_count);

extern int last_article_in_section(SECTION_LIST *p_section, const ARTICLE **pp_article);

// Return on success : found (1)
//                   : not found (0)
//           failure : error number (< 0)
extern int scan_unread_article_in_section(SECTION_LIST *p_section, const ARTICLE *p_article_cur, const ARTICLE **pp_article_unread);

extern int scan_article_in_section_by_uid(SECTION_LIST *p_section, const ARTICLE *p_article_cur,
										  int direction, int32_t uid, const ARTICLE **pp_article);
extern int scan_article_in_section_by_username(SECTION_LIST *p_section, const ARTICLE *p_article_cur,
											   int direction, const char *username, const ARTICLE **pp_article);
extern int scan_article_in_section_by_title(SECTION_LIST *p_section, const ARTICLE *p_article_cur,
											int direction, const char *title, const ARTICLE **pp_article);

extern int get_section_ex_menu_set(SECTION_LIST *p_section, MENU_SET *p_ex_menu_set);

#endif //_SECTION_LIST_LOADER_H_
