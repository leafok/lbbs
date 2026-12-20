/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * lml
 *   - LML render
 *
 * Copyright (C) 2004-2005, 2025-2026  Ling YE <leaflet@leafok.com>
 */

#ifndef _LML_H_
#define _LML_H_

#include <stddef.h>
#include <stdint.h>
#include <time.h>

extern clock_t lml_total_exec_duration; // For testing purpose

extern int lml_init(void);
extern void lml_cleanup(void);

extern int lml_render(const char *str_in, char *str_out, int buf_len, int width, int quote_mode);

// Scan the text through the LML parser without producing rendered output; returns 0 on success
extern int lml_extract_article_links(const char *str_in, int32_t *p_article_aids,
                                     int article_aid_capacity, int *p_article_aid_count);

#endif //_LML_H_
