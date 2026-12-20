/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * article_cache
 *   - convert article content from DB to local cache with LML conversion and line offset index
 *
 * Copyright (C) 2004-2005, 2025-2026  Ling YE <leaflet@leafok.com>
 */

#ifndef _ARTICLE_CACHE_H_
#define _ARTICLE_CACHE_H_

#include "common.h"
#include "section_list.h"
#include "str_process.h"
#include "text_meta.h"

// The article is cached once per display width so a viewer can pick the file that matches
// its terminal, in a directory of its own. A screen wider than the last bucket reuses it.
enum article_cache_width_t
{
	ARTICLE_CACHE_WIDTH_DEFAULT = 80,
	ARTICLE_CACHE_WIDTH_COUNT = 3,
};

struct article_cache_t
{
	void *p_mmap;
	size_t mmap_len;
	char *p_data;
	size_t data_len;
	long line_total;
	long line_offsets[MAX_SPLIT_FILE_LINES];
};
typedef struct article_cache_t ARTICLE_CACHE;

extern const int ARTICLE_CACHE_WIDTHS[ARTICLE_CACHE_WIDTH_COUNT];

// Largest cached width that fits the terminal, never below the classic 80
extern int article_cache_width_select(int cols);

// The text of a content id never changes, so a bucket that is cached already is left as it is
extern int article_cache_generate(const char *cache_dir, const ARTICLE *p_article, const SECTION_LIST *p_section,
								  const char *content, const char *sub_ip);
extern int article_cache_generate_width(const char *cache_dir, const ARTICLE *p_article, const SECTION_LIST *p_section,
										const char *content, const char *sub_ip, int cols);
extern int article_cache_generate_all(const char *cache_dir, const ARTICLE *p_article, const SECTION_LIST *p_section,
									  const char *content, const char *sub_ip);
extern void article_cache_cleanup(void);

extern int article_cache_load(ARTICLE_CACHE *p_cache, const char *cache_dir, const ARTICLE *p_article);
extern int article_cache_load_width(ARTICLE_CACHE *p_cache, const char *cache_dir, const ARTICLE *p_article, int cols);
extern int article_cache_unload(ARTICLE_CACHE *p_cache);

// Attachment/article-link metadata generated alongside the cache
extern int article_cache_meta_exists(const char *cache_dir, const ARTICLE *p_article);
extern int article_cache_generate_meta(const char *cache_dir, const ARTICLE *p_article, const char *content);
extern int article_cache_update_meta_attachments(const char *cache_dir, const ARTICLE *p_article,
                                                 const TEXT_META_ATTACHMENT *attachments, int attachment_count);
extern int article_cache_load_meta(const char *cache_dir, const ARTICLE *p_article, TEXT_META *meta);

#endif //_ARTICLE_CACHE_H_
