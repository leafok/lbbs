/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * backend_leafok_loader
 *   - leafok_bbs MySQL loader passes for LBBS
 *
 * Copyright (C) 2004-2005, 2025-2026  Ling YE <leaflet@leafok.com>
 */

#ifndef _BACKEND_LEAFOK_LOADER_H_
#define _BACKEND_LEAFOK_LOADER_H_

#include "backend.h"
#include <stdint.h>

extern int load_section_config_from_db(int update_gen_ex);
extern int append_articles_from_db(int32_t start_aid, int global_lock, int article_count_limit,
								   int *p_article_count);
extern int set_last_article_op_log_from_db(void);
extern int apply_article_op_log_from_db(int op_count_limit);

extern int backend_leafok_loader_init(void);
extern void backend_leafok_loader_cleanup(void);
extern int backend_leafok_loader_load_sections(int update_gen_ex);
extern int backend_leafok_loader_initial_sync(void);
extern int backend_leafok_loader_poll(void);

#endif //_BACKEND_LEAFOK_LOADER_H_
