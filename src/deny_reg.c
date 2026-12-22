/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * deny_reg
 *   - reserved word regular expression filter
 *
 * Copyright (C) 2004-2005, 2025-2026  Ling YE <leaflet@leafok.com>
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#define PCRE2_CODE_UNIT_WIDTH 8

#include "deny_reg.h"
#include "log.h"
#include <errno.h>
#include <pcre2.h>
#include <stdio.h>
#include <string.h>

#ifdef __APPLE__
#define mempcpy(dest, src, n) ((void *)((char *)memcpy(dest, src, n) + (n)))
#endif

enum _deny_reg_constant_t
{
	DENY_REG_max_pattern_len = 64,
	DENY_REG_max_pattern_cnt = 1000,
};

static const char *const deny_reg_regex_patterns[DENY_REG_REGEX_COUNT] = {
	"^[A-Za-z][A-Za-z0-9_]{4,11}$",
	"^[A-Za-z0-9_.-]+@([A-Za-z0-9-]+[.])+[A-Za-z0-9-]+$",
	"^[0-9]{5,11}$",
};

static char deny_reg_pattern_str[(DENY_REG_max_pattern_len + 1) * DENY_REG_max_pattern_cnt];
static int deny_reg_pattern_cnt = 0;
static pcre2_code *deny_reg_code = NULL;
static pcre2_code *deny_reg_regex_codes[DENY_REG_REGEX_COUNT] = {NULL};

int deny_reg_load(const char *filename)
{
	FILE *fp;
	char line[DENY_REG_max_pattern_len + 1];
	size_t len_line;
	char *p = deny_reg_pattern_str;
	int line_id = 0;

	deny_reg_pattern_cnt = 0;

	if (filename == NULL)
	{
		log_error("NULL pointer error");
		return -1;
	}

	if ((fp = fopen(filename, "r")) == NULL)
	{
		log_error("fopen(%s) error: %d", filename, errno);
		return -2;
	}

	while (fgets(line, sizeof(line), fp) != NULL)
	{
		len_line = strnlen(line, sizeof(line) - 1);
		if (len_line == 0 || (!feof(fp) && line[len_line - 1] != '\n'))
		{
			log_error("Data line %d (len=%zu) is truncated", line_id, len_line);
			deny_reg_pattern_str[0] = '\0';
			fclose(fp);
			return -3;
		}

		while (len_line > 0 && (line[len_line - 1] == '\n' || line[len_line - 1] == '\r'))
		{
			line[len_line - 1] = '\0';
			len_line--;
		}

		if (len_line == 0)
		{
			continue;
		}

		if (p > deny_reg_pattern_str)
		{
			*p++ = '|';
		}

		if (len_line + 2 > sizeof(deny_reg_pattern_str) - 1 - (size_t)(p - deny_reg_pattern_str))
		{
			log_error("Data in %s exceed length limit %zu", filename, sizeof(deny_reg_pattern_str) - 1);
			deny_reg_pattern_str[0] = '\0';
			fclose(fp);
			return -3;
		}

		*p++ = '(';
		p = mempcpy(p, line, strnlen(line, sizeof(deny_reg_pattern_str) - 1 - (size_t)(p - deny_reg_pattern_str)));
		*p++ = ')';
		line_id++;
	}

	*p = '\0';
	deny_reg_pattern_cnt = line_id;

	fclose(fp);

	log_debug("Debug: deny_reg_pattern_str: %s", deny_reg_pattern_str);

	return 0;
}

int deny_reg_compile(void)
{
	int errorcode;
	PCRE2_SIZE erroroffset;
	int i;

	deny_reg_cleanup();

	deny_reg_code = pcre2_compile((PCRE2_SPTR)deny_reg_pattern_str, PCRE2_ZERO_TERMINATED, PCRE2_CASELESS, &errorcode, &erroroffset, NULL);
	if (deny_reg_code == NULL)
	{
		log_error("pcre2_compile() error: %d", errorcode);
		return -1;
	}

	for (i = 0; i < DENY_REG_REGEX_COUNT; i++)
	{
		deny_reg_regex_codes[i] = pcre2_compile((PCRE2_SPTR)deny_reg_regex_patterns[i],
												PCRE2_ZERO_TERMINATED, PCRE2_CASELESS,
												&errorcode, &erroroffset, NULL);
		if (deny_reg_regex_codes[i] == NULL)
		{
			log_error("pcre2_compile(regex %d) error: %d", i, errorcode);
			deny_reg_cleanup();
			return -1;
		}
	}

	return 0;
}

void deny_reg_cleanup(void)
{
	int i;

	if (deny_reg_code != NULL)
	{
		pcre2_code_free(deny_reg_code);
		deny_reg_code = NULL;
	}
	for (i = 0; i < DENY_REG_REGEX_COUNT; i++)
	{
		if (deny_reg_regex_codes[i] != NULL)
		{
			pcre2_code_free(deny_reg_regex_codes[i]);
			deny_reg_regex_codes[i] = NULL;
		}
	}
}

static int deny_reg_match_code(const pcre2_code *code, const char *str)
{
	pcre2_match_data *match_data;
	int ret;

	match_data = pcre2_match_data_create_from_pattern(code, NULL);
	if (match_data == NULL)
	{
		log_error("pcre2_match_data_create_from_pattern() error: OOM");
		return -1;
	}

	ret = pcre2_match(code, (PCRE2_SPTR)str, PCRE2_ZERO_TERMINATED, 0, 0, match_data, NULL);
	pcre2_match_data_free(match_data);

	if (ret >= 0)
	{
		return 1;
	}
	if (ret == PCRE2_ERROR_NOMATCH)
	{
		return 0;
	}

	log_error("pcre2_match() error: %d", ret);
	return -1;
}

int check_deny_reg(const char *str)
{
	if (deny_reg_code == NULL)
	{
		log_error("Deny reg not loaded");
		return -1;
	}
	if (deny_reg_pattern_cnt == 0)
	{
		return 0;
	}

	return deny_reg_match_code(deny_reg_code, str);
}

int check_deny_reg_regex(int regex_id, const char *str)
{
	if (regex_id < 0 || regex_id >= DENY_REG_REGEX_COUNT || deny_reg_regex_codes[regex_id] == NULL)
	{
		log_error("Deny reg regex %d not loaded", regex_id);
		return -1;
	}

	return deny_reg_match_code(deny_reg_regex_codes[regex_id], str);
}
