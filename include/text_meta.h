/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * text_meta
 *   - extract and store attachment/article links of a text document
 *
 * Copyright (C) 2004-2005, 2025-2026  Ling YE <leaflet@leafok.com>
 */

#ifndef _TEXT_META_H_
#define _TEXT_META_H_

#include <stddef.h>
#include <stdint.h>

enum text_meta_constant_t
{
	TEXT_META_MAX_ATTACHMENTS = 64,
	TEXT_META_MAX_ARTICLES = 256,
	TEXT_META_FILENAME_MAX_LEN = 255,
};

struct text_meta_attachment_t
{
	int32_t file_aid;
	long size;
	char filename[TEXT_META_FILENAME_MAX_LEN + 1];
};
typedef struct text_meta_attachment_t TEXT_META_ATTACHMENT;

struct text_meta_t
{
	TEXT_META_ATTACHMENT attachments[TEXT_META_MAX_ATTACHMENTS];
	int attachment_count;
	int32_t article_aids[TEXT_META_MAX_ARTICLES];
	int article_count;
};
typedef struct text_meta_t TEXT_META;

extern void text_meta_init(TEXT_META *meta);
extern int text_meta_extract_articles(TEXT_META *meta, const char *text);
extern int text_meta_add_attachment(TEXT_META *meta, int32_t file_aid, long size, const char *filename);

// Return 0 on success, -2 when the file does not exist, another negative on error
extern int text_meta_save(const char *path, const TEXT_META *meta);
extern int text_meta_load(const char *path, TEXT_META *meta);

#endif //_TEXT_META_H_
