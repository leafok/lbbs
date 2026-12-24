/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * article_cache
 *   - convert article content from DB to local cache with LML conversion and line offset index
 *
 * Copyright (C) 2004-2005, 2025-2026  Ling YE <leaflet@leafok.com>
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "article_cache.h"
#include "lml.h"
#include "log.h"
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/mman.h>
#include <sys/stat.h>

enum _article_cache_constant_t
{
	ARTICLE_HEADER_MAX_LEN = 4096,
	ARTICLE_FOOTER_MAX_LEN = 4096,
	SUB_DT_MAX_LEN = 50,
};

static const char *BBS_article_footer_color[] = {
	"\033[31m",
	"\033[32m",
	"\033[33m",
	"\033[34m",
	"\033[35m",
	"\033[36m",
	"\033[37m",
};
static const int BBS_article_footer_color_count = 7;

static char *content_f; // static buffer in large size

const int ARTICLE_CACHE_WIDTHS[ARTICLE_CACHE_WIDTH_COUNT] = {80, 120, 160};

int article_cache_width_select(int cols)
{
	int width = ARTICLE_CACHE_WIDTH_DEFAULT;
	int i;

	for (i = 0; i < ARTICLE_CACHE_WIDTH_COUNT; i++)
	{
		if (cols >= ARTICLE_CACHE_WIDTHS[i])
		{
			width = ARTICLE_CACHE_WIDTHS[i];
		}
	}

	return width;
}

static int article_cache_width_valid(int cols)
{
	int i;

	for (i = 0; i < ARTICLE_CACHE_WIDTH_COUNT; i++)
	{
		if (cols == ARTICLE_CACHE_WIDTHS[i])
		{
			return 1;
		}
	}

	return 0;
}

static int article_cache_path(char *file_path, size_t buf_len, const char *cache_dir, const ARTICLE *p_article, int cols)
{
	if (file_path == NULL || cache_dir == NULL || p_article == NULL)
	{
		log_error("NULL pointer error");
		return -1;
	}

	// Caches are split into per-width subdirectories to keep each directory small
	snprintf(file_path, buf_len, "%s/%d/%d", cache_dir, cols, p_article->cid);

	return 0;
}

static int article_cache_meta_path(char *file_path, size_t buf_len, const char *cache_dir, const ARTICLE *p_article)
{
	if (file_path == NULL || cache_dir == NULL || p_article == NULL)
	{
		log_error("NULL pointer error");
		return -1;
	}

	snprintf(file_path, buf_len, "%s/%d.meta", cache_dir, p_article->cid);

	return 0;
}

int article_cache_meta_exists(const char *cache_dir, const ARTICLE *p_article)
{
	char meta_file[FILE_PATH_LEN];

	if (article_cache_meta_path(meta_file, sizeof(meta_file), cache_dir, p_article) < 0)
	{
		return -1;
	}

	return (access(meta_file, F_OK) == 0 ? 1 : 0);
}

int article_cache_generate_meta(const char *cache_dir, const ARTICLE *p_article, const char *content)
{
	char meta_file[FILE_PATH_LEN];
	TEXT_META meta;
	int ret = 0;

	if (cache_dir == NULL || p_article == NULL || content == NULL)
	{
		log_error("NULL pointer error");
		return -1;
	}

	if (article_cache_meta_path(meta_file, sizeof(meta_file), cache_dir, p_article) < 0)
	{
		return -1;
	}

	text_meta_init(&meta);
	text_meta_extract_articles(&meta, content);

	if (text_meta_save(meta_file, &meta) < 0)
	{
		log_error("text_meta_save(%s) error", meta_file);
		ret = -1;
	}

	return ret;
}

int article_cache_update_meta_attachments(const char *cache_dir, const ARTICLE *p_article,
										   const TEXT_META_ATTACHMENT *attachments, int attachment_count)
{
	char meta_file[FILE_PATH_LEN];
	TEXT_META meta;
	int ret;
	int i;

	if (cache_dir == NULL || p_article == NULL || attachment_count < 0 ||
		attachment_count > TEXT_META_MAX_ATTACHMENTS ||
		(attachment_count > 0 && attachments == NULL))
	{
		log_error("NULL pointer or attachment count error");
		return -1;
	}

	if (article_cache_meta_path(meta_file, sizeof(meta_file), cache_dir, p_article) < 0)
	{
		return -1;
	}

	ret = text_meta_load(meta_file, &meta);
	if (ret == -2)
	{
		if (attachment_count == 0)
		{
			return 0;
		}
		text_meta_init(&meta);
	}
	else if (ret < 0)
	{
		return -1;
	}

	meta.attachment_count = 0;
	for (i = 0; i < attachment_count; i++)
	{
		if (text_meta_add_attachment(&meta, attachments[i].file_aid, attachments[i].size,
									 attachments[i].filename) < 0)
		{
			log_error("text_meta_add_attachment(aid=%d) error", p_article->aid);
			return -1;
		}
	}

	if (text_meta_save(meta_file, &meta) < 0)
	{
		log_error("text_meta_save(%s) error", meta_file);
		return -1;
	}

	return 0;
}

int article_cache_load_meta(const char *cache_dir, const ARTICLE *p_article, TEXT_META *meta)
{
	char meta_file[FILE_PATH_LEN];

	if (cache_dir == NULL || p_article == NULL || meta == NULL)
	{
		log_error("NULL pointer error");
		return -1;
	}

	if (article_cache_meta_path(meta_file, sizeof(meta_file), cache_dir, p_article) < 0)
	{
		return -1;
	}

	return text_meta_load(meta_file, meta);
}

static int article_cache_mkdir(const char *cache_dir, int cols)
{
	char dir_path[FILE_PATH_LEN];

	if (cache_dir == NULL)
	{
		log_error("NULL pointer error");
		return -1;
	}

	snprintf(dir_path, sizeof(dir_path), "%s/%d", cache_dir, cols);

	if (mkdir(dir_path, 0750) == -1 && errno != EEXIST)
	{
		log_error("mkdir(%s) error (%d)", dir_path, errno);
		return -2;
	}

	return 0;
}

int article_cache_generate(const char *cache_dir, const ARTICLE *p_article, const SECTION_LIST *p_section,
						   const char *content, const char *sub_ip)
{
	return article_cache_generate_width(cache_dir, p_article, p_section, content, sub_ip,
										ARTICLE_CACHE_WIDTH_DEFAULT);
}

int article_cache_generate_width(const char *cache_dir, const ARTICLE *p_article, const SECTION_LIST *p_section,
								 const char *content, const char *sub_ip, int cols)
{
	char data_file[FILE_PATH_LEN];
	int fd;
	ARTICLE_CACHE cache;
	struct tm tm_sub_dt;
	char str_sub_dt[SUB_DT_MAX_LEN + 1];
	char header[ARTICLE_HEADER_MAX_LEN];
	size_t header_len;
	long header_line_cnt;
	size_t body_len;
	long body_line_cnt;
	long render_len;
	char footer[ARTICLE_FOOTER_MAX_LEN];
	size_t footer_len;
	long footer_line_cnt;
	long i;

	if (cache_dir == NULL || p_article == NULL || content == NULL)
	{
		log_error("NULL pointer error");
		return -1;
	}

	if (!article_cache_width_valid(cols))
	{
		log_error("Invalid article cache width %d", cols);
		return -1;
	}

	if (content_f == NULL && (content_f = malloc(ARTICLE_CONTENT_MAX_LEN)) == NULL)
	{
		log_error("malloc(content_f) error: OOM");
		return -1;
	}

	if (article_cache_path(data_file, sizeof(data_file), cache_dir, p_article, cols) < 0)
	{
		log_error("article_cache_path(dir=%s, cid=%d) error", cache_dir, p_article->cid);
		return -1;
	}

	if (article_cache_mkdir(cache_dir, cols) < 0)
	{
		return -2;
	}

	// The text of a content id never changes, so a cache that is already there is the document the
	// caller would write
	if ((fd = open(data_file, O_RDONLY)) != -1) // check data file
	{
		close(fd);
		if (article_cache_meta_exists(cache_dir, p_article) == 0 &&
			article_cache_generate_meta(cache_dir, p_article, content) < 0)
		{
			log_error("article_cache_generate_meta(aid=%d, cid=%d) error", p_article->aid, p_article->cid);
			return -6;
		}
		return 0;
	}

	if ((fd = open(data_file, O_WRONLY | O_CREAT | O_TRUNC, 0640)) == -1)
	{
		log_error("open(%s) error (%d)", data_file, errno);
		return -2;
	}

	memset(&cache, 0, sizeof(cache));

	// Generate article header / footer
	localtime_r(&(p_article->sub_dt), &tm_sub_dt);
	{
		char date_str[20] = "";
		char tz_str[16] = "";
		char tz_fmt[7] = "";

		strftime(date_str, sizeof(date_str), "%Y-%m-%d %H:%M:%S", &tm_sub_dt);
		if (strftime(tz_str, sizeof(tz_str), "%z", &tm_sub_dt) == 0)
		{
			tz_str[0] = '\0';
		}
		str_tz_colon(tz_str, tz_fmt, sizeof(tz_fmt));
		snprintf(str_sub_dt, sizeof(str_sub_dt), "%s UTC %s", date_str, tz_fmt);
	}

	snprintf(header, sizeof(header), "发布者: %s (%s), 版块: %s (%s)\n标  题: %s\n发布于: %s (%s)\n\n",
			 p_article->username, p_article->nickname, p_section->sname, p_section->stitle, p_article->title, BBS_name, str_sub_dt);

	snprintf(footer, sizeof(footer),
			 "\n--\n%s※ 来源: %s https://%s [FROM: %s]\033[m\n\n",
			 BBS_article_footer_color[p_article->aid % BBS_article_footer_color_count],
			 BBS_name, BBS_server, sub_ip);

	header_len = strnlen(header, sizeof(header));
	footer_len = strnlen(footer, sizeof(footer));

	header_line_cnt = split_data_lines_mode(header, cols, cache.line_offsets,
											MAX_SPLIT_FILE_LINES, 1, NULL,
											STR_WIDTH_MODE_WIDEST);

	if (header_len != cache.line_offsets[header_line_cnt])
	{
		log_debug("Header of article(aid=%d) is truncated from %ld to %ld\n, body_line=%ld, body_line_limit=%d",
				  p_article->aid, header_len, cache.line_offsets[header_line_cnt],
				  header_line_cnt, MAX_SPLIT_FILE_LINES);
		header_len = (size_t)cache.line_offsets[header_line_cnt];
	}

	// Both the rendered body and the line index written here are read back by every later viewer, so
	// this process must be measuring in the widest mode: a narrow measure would let a stored line run
	// past a wide reader's screen, and the cache outlives the process that made it.
	if (UTF8_fixed_width != STR_WIDTH_MODE_WIDEST)
	{
		log_error("article_cache_generate_width(cols=%d) runs with UTF8_fixed_width=%d, expected %d",
				  cols, UTF8_fixed_width, STR_WIDTH_MODE_WIDEST);
		return -5;
	}

	// Apply LML render to content body
	render_len = lml_render(content, content_f, ARTICLE_CONTENT_MAX_LEN, cols, 0);
	if (render_len < 0)
	{
		log_error("lml_render(aid=%d) error", p_article->aid);
		close(fd);
		return -4;
	}
	body_len = (size_t)render_len;
	cache.data_len = header_len + body_len;

	body_line_cnt = split_data_lines_mode(content_f, cols + 1, &(cache.line_offsets[header_line_cnt]),
										  MAX_SPLIT_FILE_LINES - header_line_cnt, 1, NULL,
										  STR_WIDTH_MODE_WIDEST);
	cache.line_total = header_line_cnt + body_line_cnt;

	if (body_len != (size_t)cache.line_offsets[cache.line_total])
	{
		log_debug("Body of article(aid=%d) is truncated from %ld to %ld, body_line=%ld, body_line_limit=%ld",
				  p_article->aid, body_len, cache.line_offsets[cache.line_total],
				  body_line_cnt, MAX_SPLIT_FILE_LINES - header_line_cnt);
		cache.data_len = header_len + (size_t)(cache.line_offsets[cache.line_total]);
	}

	for (i = header_line_cnt; i <= cache.line_total; i++)
	{
		cache.line_offsets[i] += (long)header_len;
	}

	footer_line_cnt = split_data_lines_mode(footer, cols, &(cache.line_offsets[cache.line_total]),
											MAX_SPLIT_FILE_LINES - cache.line_total, 1, NULL,
											STR_WIDTH_MODE_WIDEST);

	if (footer_len != cache.line_offsets[cache.line_total + footer_line_cnt])
	{
		log_debug("Footer of article(aid=%d) is truncated from %ld to %ld, footer_line=%ld, footer_line_limit=%ld",
				  p_article->aid, footer_len, cache.line_offsets[cache.line_total + footer_line_cnt],
				  footer_line_cnt, MAX_SPLIT_FILE_LINES - cache.line_total);
		footer_len = (size_t)(cache.line_offsets[cache.line_total + footer_line_cnt]);
	}

	for (i = 0; i <= footer_line_cnt; i++)
	{
		cache.line_offsets[cache.line_total + i] += (long)cache.data_len;
	}

	cache.data_len += footer_len;
	cache.line_total += footer_line_cnt;
	cache.mmap_len = sizeof(cache) - sizeof(long) * (MAX_SPLIT_FILE_LINES - (size_t)(cache.line_total) - 1) + cache.data_len;

	if (write(fd, &cache, cache.mmap_len - cache.data_len) == -1)
	{
		log_error("write(%s, cache) error (%d)", data_file, errno);
		close(fd);
		return -3;
	}
	if (write(fd, header, header_len) == -1)
	{
		log_error("write(%s, header) error (%d)", data_file, errno);
		close(fd);
		return -3;
	}
	if (write(fd, content_f, cache.data_len - header_len - footer_len) == -1)
	{
		log_error("write(%s, content) error (%d)", data_file, errno);
		close(fd);
		return -3;
	}
	if (write(fd, footer, footer_len) == -1)
	{
		log_error("write(%s, footer) error (%d)", data_file, errno);
		close(fd);
		return -3;
	}

	if (close(fd) == -1)
	{
		log_error("close(%s) error (%d)", data_file, errno);
		return -2;
	}

	if (article_cache_meta_exists(cache_dir, p_article) == 0 &&
		article_cache_generate_meta(cache_dir, p_article, content) < 0)
	{
		log_error("article_cache_generate_meta(aid=%d, cid=%d) error", p_article->aid, p_article->cid);
		return -6;
	}

	return 0;
}

int article_cache_generate_all(const char *cache_dir, const ARTICLE *p_article, const SECTION_LIST *p_section,
							   const char *content, const char *sub_ip)
{
	int ret;
	int i;

	for (i = 0; i < ARTICLE_CACHE_WIDTH_COUNT; i++)
	{
		ret = article_cache_generate_width(cache_dir, p_article, p_section, content, sub_ip,
										   ARTICLE_CACHE_WIDTHS[i]);
		if (ret < 0)
		{
			log_error("article_cache_generate_width(cols=%d) error: %d", ARTICLE_CACHE_WIDTHS[i], ret);
			return ret;
		}
	}

	return 0;
}

void article_cache_cleanup(void)
{
	if (content_f)
	{
		free(content_f);
		content_f = NULL;
	}
}

static int article_cache_load_file(ARTICLE_CACHE *p_cache, const ARTICLE *p_article, const char *data_file)
{
	int fd;
	struct stat sb;
	void *p_mmap;
	size_t mmap_len;

	if ((fd = open(data_file, O_RDONLY)) == -1)
	{
		// A cache that is not generated yet is a normal miss, not an error: a wider bucket
		// is probed before it exists and the loader fills it in later
		if (errno == ENOENT)
		{
			log_debug("open(%s) error (%d)", data_file, errno);
		}
		else
		{
			log_error("open(%s) error (%d)", data_file, errno);
		}
		return -2;
	}

	if (fstat(fd, &sb) < 0)
	{
		log_error("fstat(fd) error (%d)", errno);
		close(fd);
		return -2;
	}

	mmap_len = (size_t)sb.st_size;

	p_mmap = mmap(NULL, mmap_len, PROT_READ, MAP_SHARED, fd, 0L);
	if (p_mmap == MAP_FAILED)
	{
		log_error("mmap(%s) error (%d)", data_file, errno);
		close(fd);
		return -2;
	}

	if (close(fd) == -1)
	{
		log_error("close(%s) error (%d)", data_file, errno);
		munmap(p_mmap, mmap_len);
		return -2;
	}

	if (((ARTICLE_CACHE *)p_mmap)->mmap_len != mmap_len)
	{
		log_error("Inconsistent mmap len of article (cid=%d), %zu != %zu", p_article->cid,
				  ((ARTICLE_CACHE *)p_mmap)->mmap_len, mmap_len);
		munmap(p_mmap, mmap_len);
		return -3;
	}

	memset(p_cache, 0, sizeof(*p_cache));
	memcpy((void *)p_cache, p_mmap, (size_t)(((ARTICLE_CACHE *)p_mmap)->mmap_len - ((ARTICLE_CACHE *)p_mmap)->data_len));

	p_cache->p_mmap = p_mmap;
	p_cache->p_data = (char *)p_mmap + (p_cache->mmap_len - p_cache->data_len);

	return 0;
}

int article_cache_load(ARTICLE_CACHE *p_cache, const char *cache_dir, const ARTICLE *p_article)
{
	return article_cache_load_width(p_cache, cache_dir, p_article, ARTICLE_CACHE_WIDTH_DEFAULT);
}

int article_cache_load_width(ARTICLE_CACHE *p_cache, const char *cache_dir, const ARTICLE *p_article, int cols)
{
	char data_file[FILE_PATH_LEN];
	int ret;

	if (p_cache == NULL || cache_dir == NULL || p_article == NULL)
	{
		log_error("NULL pointer error");
		return -1;
	}

	if (!article_cache_width_valid(cols))
	{
		log_error("Invalid article cache width %d", cols);
		return -1;
	}

	if (article_cache_path(data_file, sizeof(data_file), cache_dir, p_article, cols) < 0)
	{
		log_error("article_cache_path(dir=%s, cid=%d) error", cache_dir, p_article->cid);
		return -1;
	}

	ret = article_cache_load_file(p_cache, p_article, data_file);

	// A wider bucket that is not generated yet falls back to the classic bucket
	if (ret == -2 && cols != ARTICLE_CACHE_WIDTH_DEFAULT)
	{
		if (article_cache_path(data_file, sizeof(data_file), cache_dir, p_article, ARTICLE_CACHE_WIDTH_DEFAULT) < 0)
		{
			return -1;
		}

		ret = article_cache_load_file(p_cache, p_article, data_file);

		if (ret == 0)
		{
			log_debug("Cache of cid=%d for %d columns missing, falling back to %d columns",
					  p_article->cid, cols, ARTICLE_CACHE_WIDTH_DEFAULT);
		}
	}

	return ret;
}

int article_cache_unload(ARTICLE_CACHE *p_cache)
{
	if (p_cache == NULL || p_cache->p_mmap == NULL)
	{
		log_error("NULL pointer error");
		return -1;
	}

	if (munmap(p_cache->p_mmap, p_cache->mmap_len) < 0)
	{
		log_error("munmap() error (%d)", errno);
		return -2;
	}

	p_cache->p_mmap = NULL;
	p_cache->p_data = NULL;

	return 0;
}
