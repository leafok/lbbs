/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * text_meta
 *   - extract and store attachment/article links of a text document
 *
 * Copyright (C) 2004-2005, 2025-2026  Ling YE <leaflet@leafok.com>
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "text_meta.h"
#include "common.h"
#include "log.h"
#include "lml.h"
#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

void text_meta_init(TEXT_META *meta)
{
	if (meta == NULL)
	{
		return;
	}

	memset(meta, 0, sizeof(*meta));
}

static int text_meta_add_article(TEXT_META *meta, int32_t aid)
{
	int i;

	if (aid <= 0 || meta->article_count >= TEXT_META_MAX_ARTICLES)
	{
		return 0;
	}

	for (i = 0; i < meta->article_count; i++)
	{
		if (meta->article_aids[i] == aid)
		{
			return 0;
		}
	}

	meta->article_aids[meta->article_count++] = aid;

	return 1;
}

int text_meta_extract_articles(TEXT_META *meta, const char *text)
{
	int32_t aids[TEXT_META_MAX_ARTICLES];
	int count = 0;
	int added = 0;
	int i;

	if (meta == NULL || text == NULL)
	{
		return -1;
	}

	if (lml_extract_article_links(text, aids, TEXT_META_MAX_ARTICLES, &count) < 0)
	{
		log_error("lml_extract_article_links() error");
		return -1;
	}

	for (i = 0; i < count; i++)
	{
		added += text_meta_add_article(meta, aids[i]);
	}

	return added;
}

int text_meta_add_attachment(TEXT_META *meta, int32_t file_aid, long size, const char *filename)
{
	TEXT_META_ATTACHMENT *att;

	if (meta == NULL || filename == NULL)
	{
		return -1;
	}

	if (meta->attachment_count >= TEXT_META_MAX_ATTACHMENTS)
	{
		log_error("Too many attachments in text meta, limit %d", TEXT_META_MAX_ATTACHMENTS);
		return -1;
	}

	att = &meta->attachments[meta->attachment_count];
	att->file_aid = file_aid;
	att->size = size;
	strncpy(att->filename, filename, sizeof(att->filename) - 1);
	att->filename[sizeof(att->filename) - 1] = '\0';
	meta->attachment_count++;

	return 0;
}

static int text_meta_hex_value(char c)
{
	if (c >= '0' && c <= '9')
	{
		return c - '0';
	}
	if (c >= 'a' && c <= 'f')
	{
		return c - 'a' + 10;
	}
	if (c >= 'A' && c <= 'F')
	{
		return c - 'A' + 10;
	}

	return -1;
}

static int text_meta_hex_encode(const char *src, char *dst, size_t dst_len)
{
	static const char hex_chars[] = "0123456789abcdef";
	size_t src_len;
	size_t i;

	if (src == NULL || dst == NULL)
	{
		return -1;
	}

	src_len = strlen(src);
	if (dst_len < src_len * 2 + 1)
	{
		return -1;
	}

	for (i = 0; i < src_len; i++)
	{
		unsigned char c = (unsigned char)src[i];

		dst[i * 2] = hex_chars[c >> 4];
		dst[i * 2 + 1] = hex_chars[c & 0x0f];
	}
	dst[src_len * 2] = '\0';

	return 0;
}

static int text_meta_hex_decode(const char *src, char *dst, size_t dst_len)
{
	size_t src_len;
	size_t i;

	if (src == NULL || dst == NULL)
	{
		return -1;
	}

	src_len = strlen(src);
	if (src_len % 2 != 0 || src_len / 2 >= dst_len)
	{
		return -1;
	}

	for (i = 0; i < src_len / 2; i++)
	{
		int hi = text_meta_hex_value(src[i * 2]);
		int lo = text_meta_hex_value(src[i * 2 + 1]);

		if (hi < 0 || lo < 0)
		{
			return -1;
		}
		dst[i] = (char)((hi << 4) | lo);
	}
	dst[src_len / 2] = '\0';

	return 0;
}

int text_meta_save(const char *path, const TEXT_META *meta)
{
	FILE *fp;
	char tmp_path[FILE_PATH_LEN];
	char hex_filename[TEXT_META_FILENAME_MAX_LEN * 2 + 1];
	size_t i;

	if (path == NULL || meta == NULL)
	{
		log_error("NULL pointer error");
		return -1;
	}

	snprintf(tmp_path, sizeof(tmp_path), "%s.tmp", path);
	fp = fopen(tmp_path, "wb");
	if (fp == NULL)
	{
		log_error("fopen(%s, wb) error: %d", tmp_path, errno);
		return -1;
	}

	if (fprintf(fp, "META 1\n") < 0)
	{
		goto error;
	}

	for (i = 0; i < (size_t)meta->article_count; i++)
	{
		if (fprintf(fp, "L %d\n", meta->article_aids[i]) < 0)
		{
			goto error;
		}
	}

	for (i = 0; i < (size_t)meta->attachment_count; i++)
	{
		if (text_meta_hex_encode(meta->attachments[i].filename, hex_filename, sizeof(hex_filename)) < 0)
		{
			goto error;
		}
		if (fprintf(fp, "A %d %ld %s\n", meta->attachments[i].file_aid,
					meta->attachments[i].size, hex_filename) < 0)
		{
			goto error;
		}
	}

	if (fclose(fp) != 0)
	{
		log_error("fclose(%s) error: %d", tmp_path, errno);
		unlink(tmp_path);
		return -1;
	}

	if (rename(tmp_path, path) != 0)
	{
		log_error("rename(%s, %s) error: %d", tmp_path, path, errno);
		unlink(tmp_path);
		return -1;
	}

	return 0;

error:
	log_error("write(%s) error", tmp_path);
	fclose(fp);
	unlink(tmp_path);
	return -1;
}

int text_meta_load(const char *path, TEXT_META *meta)
{
	FILE *fp;
	char line[2048];

	if (path == NULL || meta == NULL)
	{
		log_error("NULL pointer error");
		return -1;
	}

	text_meta_init(meta);

	fp = fopen(path, "rb");
	if (fp == NULL)
	{
		if (errno == ENOENT)
		{
			return -2;
		}
		log_error("fopen(%s, rb) error: %d", path, errno);
		return -1;
	}

	while (fgets(line, sizeof(line), fp) != NULL)
	{
		if (line[0] == 'L')
		{
			long aid;

			if (sscanf(line + 1, "%ld", &aid) == 1)
			{
				text_meta_add_article(meta, (int32_t)aid);
			}
		}
		else if (line[0] == 'A')
		{
			long file_aid;
			long size;
			char hex_filename[1024];
			char filename[TEXT_META_FILENAME_MAX_LEN + 1];
			int parsed;

			hex_filename[0] = '\0';
			filename[0] = '\0';
			parsed = sscanf(line + 1, "%ld %ld %1023s", &file_aid, &size, hex_filename);
			if (parsed >= 2 && text_meta_hex_decode(hex_filename, filename, sizeof(filename)) == 0)
			{
				text_meta_add_attachment(meta, (int32_t)file_aid, size, filename);
			}
		}
	}

	if (fclose(fp) != 0)
	{
		log_error("fclose(%s) error: %d", path, errno);
		return -1;
	}

	return 0;
}
