/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * test_text_meta
 *   - tester for article-link extraction and attachment metadata persistence
 *
 * Copyright (C) 2004-2005, 2025-2026  Ling YE <leaflet@leafok.com>
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "lml.h"
#include "log.h"
#include "text_meta.h"
#include "trie_dict.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static const char TRIE_DICT_SHM_FILE[] = "~test_text_meta_trie.dat";
static const char META_FILE[] = "~test_text_meta.meta";
static const char BAD_META_FILE[] = "~test_text_meta_bad.meta";
static const char MISSING_META_FILE[] = "~test_text_meta_missing.meta";
static const char BAD_SAVE_FILE[] = "~test_text_meta_missing_dir/x.meta";

static int check_count = 0;
static int failed_count = 0;

static void check_int(long long actual, long long expected, const char *what)
{
	check_count++;
	if (actual != expected)
	{
		failed_count++;
		printf("FAIL: %s: %lld != %lld\n", what, actual, expected);
	}
}

static void check_true(int ok, const char *what)
{
	check_count++;
	if (!ok)
	{
		failed_count++;
		printf("FAIL: %s\n", what);
	}
}

static void test_init_and_errors(void)
{
	TEXT_META meta;

	printf("Testing #1: init and argument errors ...\n");

	memset(&meta, 0x5a, sizeof(meta));
	text_meta_init(&meta);
	check_int(meta.attachment_count, 0, "init clears attachment count");
	check_int(meta.article_count, 0, "init clears article count");

	memset(&meta, 0x5a, sizeof(meta));
	{
		int saved_count = meta.attachment_count;

		text_meta_init(NULL);
		check_int(meta.attachment_count, saved_count, "init(NULL) leaves caller untouched");
	}

	check_int(text_meta_extract_articles(NULL, "[article 1]"), -1, "extract rejects NULL meta");
	check_int(text_meta_extract_articles(&meta, NULL), -1, "extract rejects NULL text");
	check_int(text_meta_add_attachment(NULL, 1, 2, "a"), -1, "add_attachment rejects NULL meta");
	check_int(text_meta_add_attachment(&meta, 1, 2, NULL), -1, "add_attachment rejects NULL filename");
	check_int(text_meta_save(NULL, &meta), -1, "save rejects NULL path");
	check_int(text_meta_save(META_FILE, NULL), -1, "save rejects NULL meta");
	check_int(text_meta_load(NULL, &meta), -1, "load rejects NULL path");
	check_int(text_meta_load(META_FILE, NULL), -1, "load rejects NULL meta");
	check_int(text_meta_save(BAD_SAVE_FILE, &meta), -1, "save into a missing directory fails");

	printf("Completed testing #1\n");
}

static void test_extract_articles(void)
{
	TEXT_META meta;
	char *text;
	char *p;
	int i;

	printf("Testing #2: article link extraction ...\n");

	text_meta_init(&meta);
	check_int(text_meta_extract_articles(&meta,
										 "x[article 34]y[ARTICLE 12]z[article 34]"
										 "[article 0][article x][article -5][article 56]"),
			  3, "extract adds three unique article links");
	check_int(meta.article_count, 3, "article count after extraction");
	check_true(meta.article_aids[0] == 12 && meta.article_aids[1] == 34 && meta.article_aids[2] == 56,
			   "article links are stored in sorted order");

	// A second pass appends only links not already present
	check_int(text_meta_extract_articles(&meta, "[article 56][article 7][article 12][article 99]"),
			  2, "extract skips already present links");
	check_int(meta.article_count, 5, "article count after second extraction");
	check_true(meta.article_aids[3] == 7 && meta.article_aids[4] == 99,
			   "new article links are appended");

	// The metadata capacity bounds the collected article links
	text_meta_init(&meta);
	text = malloc(4096);
	if (text != NULL)
	{
		p = text;
		for (i = 1; i <= TEXT_META_MAX_ARTICLES + 10; i++)
		{
			p += snprintf(p, (size_t)(text + 4096 - p), "[article %d]", i);
		}
		check_int(text_meta_extract_articles(&meta, text), TEXT_META_MAX_ARTICLES,
				  "extraction stops at the metadata article capacity");
		check_int(meta.article_count, TEXT_META_MAX_ARTICLES, "article count hits the limit");
		check_int(meta.article_aids[0], 1, "first bounded article link");
		check_int(meta.article_aids[TEXT_META_MAX_ARTICLES - 1], TEXT_META_MAX_ARTICLES,
				  "last bounded article link");
		free(text);
	}

	printf("Completed testing #2\n");
}

static void test_add_and_persist(void)
{
	TEXT_META meta;
	TEXT_META loaded;
	TEXT_META full;
	char long_name[TEXT_META_FILENAME_MAX_LEN + 40];
	int i;

	printf("Testing #3: attachments, save and load ...\n");

	unlink(META_FILE);
	text_meta_init(&meta);
	check_int(text_meta_extract_articles(&meta, "[article 42][article 7]"), 2,
			  "seed article links for persistence");
	check_int(text_meta_add_attachment(&meta, 701, 123, "a b.bin"), 0,
			  "add attachment with spaces");
	check_int(text_meta_add_attachment(&meta, 702, 456, "line\nbreak.txt"), 0,
			  "add attachment with newline");
	check_int(text_meta_add_attachment(&meta, 703, 0, ""), 0,
			  "add attachment with empty filename");
	memset(long_name, 'x', sizeof(long_name) - 1);
	long_name[sizeof(long_name) - 1] = '\0';
	check_int(text_meta_add_attachment(&meta, 704, 789, long_name), 0,
			  "add attachment with an oversized filename");
	check_int((long long)strlen(meta.attachments[3].filename), TEXT_META_FILENAME_MAX_LEN,
			  "oversized filename is truncated to the field limit");

	check_int(text_meta_save(META_FILE, &meta), 0, "save metadata");

	memset(&loaded, 0x5a, sizeof(loaded));
	check_int(text_meta_load(META_FILE, &loaded), 0, "load metadata");
	check_int(loaded.article_count, 2, "loaded article link count");
	check_true(loaded.article_aids[0] == 7 && loaded.article_aids[1] == 42,
			   "loaded article links round-trip");
	check_int(loaded.attachment_count, 4, "loaded attachment count");
	check_true(loaded.attachments[0].file_aid == 701 && loaded.attachments[0].size == 123 &&
				   strcmp(loaded.attachments[0].filename, "a b.bin") == 0,
			   "attachment with spaces round-trips");
	check_true(loaded.attachments[1].file_aid == 702 && loaded.attachments[1].size == 456 &&
				   strcmp(loaded.attachments[1].filename, "line\nbreak.txt") == 0,
			   "attachment with newline round-trips");
	check_true(loaded.attachments[2].file_aid == 703 && loaded.attachments[2].size == 0 &&
				   strcmp(loaded.attachments[2].filename, "") == 0,
			   "attachment with empty filename round-trips");
	check_true(loaded.attachments[3].file_aid == 704 && loaded.attachments[3].size == 789 &&
				   strcmp(loaded.attachments[3].filename, long_name) != 0 &&
				   strlen(loaded.attachments[3].filename) == TEXT_META_FILENAME_MAX_LEN,
			   "truncated filename round-trips");

	// Attachment capacity
	text_meta_init(&full);
	for (i = 0; i < TEXT_META_MAX_ATTACHMENTS; i++)
	{
		check_int(text_meta_add_attachment(&full, 800 + i, i, "f"), 0,
				  "attachment added up to the limit");
	}
	check_int(text_meta_add_attachment(&full, 900, 1, "overflow"), -1,
			  "attachment beyond the limit is refused");
	check_int(full.attachment_count, TEXT_META_MAX_ATTACHMENTS, "attachment count stops at the limit");

	// Missing file
	unlink(MISSING_META_FILE);
	memset(&loaded, 0x5a, sizeof(loaded));
	check_int(text_meta_load(MISSING_META_FILE, &loaded), -2, "missing metadata reports -2");
	check_int(loaded.attachment_count, 0, "missing metadata leaves an initialized result");

	printf("Completed testing #3\n");
}

static void test_malformed_file(void)
{
	FILE *fp;
	TEXT_META meta;

	printf("Testing #4: malformed metadata lines ...\n");

	fp = fopen(BAD_META_FILE, "wb");
	check_true(fp != NULL, "open malformed metadata fixture");
	if (fp == NULL)
	{
		return;
	}
	fputs("META 1\n"
		  "L 42\n"
		  "L bad\n"
		  "L 42\n"
		  "X ignored\n"
		  "A 9 10 61620a\n"
		  "A 8 20 zz\n"
		  "A 7 30\n"
		  "A 6 40 666f6f\n",
		  fp);
	fclose(fp);

	text_meta_init(&meta);
	check_int(text_meta_load(BAD_META_FILE, &meta), 0, "load malformed metadata succeeds");
	check_int(meta.article_count, 1, "malformed and duplicate link lines are ignored");
	check_true(meta.article_count == 1 && meta.article_aids[0] == 42, "valid link line is loaded");
	check_int(meta.attachment_count, 3, "valid attachment lines are loaded");
	check_true(meta.attachments[0].file_aid == 9 && meta.attachments[0].size == 10 &&
				   strcmp(meta.attachments[0].filename, "ab\n") == 0,
			   "hex filename decodes");
	check_true(meta.attachments[1].file_aid == 7 && meta.attachments[1].size == 30 &&
				   strcmp(meta.attachments[1].filename, "") == 0,
			   "empty hex filename is preserved");
	check_true(meta.attachments[2].file_aid == 6 && meta.attachments[2].size == 40 &&
				   strcmp(meta.attachments[2].filename, "foo") == 0,
			   "invalid hex line is skipped and later lines still load");

	unlink(BAD_META_FILE);
	printf("Completed testing #4\n");
}

int main(int argc, char *argv[])
{
	FILE *fp;

	(void)argc;
	(void)argv;

	if (log_begin("~test_text_meta.log", "~test_text_meta_error.log") < 0)
	{
		printf("log_begin() failed\n");
		return -1;
	}
	log_common_redir(STDOUT_FILENO);
	log_error_redir(STDERR_FILENO);

	if ((fp = fopen(TRIE_DICT_SHM_FILE, "w")) == NULL)
	{
		printf("fopen(%s) failed\n", TRIE_DICT_SHM_FILE);
		log_end();
		return -1;
	}
	fclose(fp);

	if (trie_dict_init(TRIE_DICT_SHM_FILE, TRIE_NODE_PER_POOL) < 0)
	{
		printf("trie_dict_init() failed\n");
		log_end();
		return -1;
	}
	if (lml_init() < 0)
	{
		printf("lml_init() failed\n");
		trie_dict_cleanup();
		log_end();
		return -1;
	}

	test_init_and_errors();
	test_extract_articles();
	test_add_and_persist();
	test_malformed_file();

	printf("text_meta: %d of %d checks passed\n", check_count - failed_count, check_count);

	lml_cleanup();
	trie_dict_cleanup();
	unlink(TRIE_DICT_SHM_FILE);
	unlink(META_FILE);
	unlink(MISSING_META_FILE);
	unlink(BAD_META_FILE);
	unlink(BAD_SAVE_FILE);

	log_end();
	unlink("~test_text_meta.log");
	unlink("~test_text_meta_error.log");

	return (failed_count == 0 ? 0 : 1);
}
