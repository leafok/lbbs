/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * compose
 *   - shared reply quoting and editor prompt helpers
 *
 * Copyright (C) 2004-2005, 2025-2026  Ling YE <leaflet@leafok.com>
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "bbs.h"
#include "compose.h"
#include "common.h"
#include "io.h"
#include "log.h"
#include "lml.h"
#include "screen.h"
#include "str_process.h"
#include <ctype.h>
#include <stdio.h>
#include <string.h>

int compose_quote_render(const char *content, char *out, size_t out_len)
{
	int len;

	if (content == NULL || out == NULL || out_len == 0)
	{
		log_error("NULL pointer or empty buffer error");
		return -1;
	}

	len = lml_render(content, out, (int)out_len, MAX_EDITOR_DATA_LINE_LENGTH - 3, 1);
	if (len < 0)
	{
		return -1;
	}
	out[len] = '\0';
	str_filter(out, 0);

	return len;
}

long compose_quote_build(char *out, size_t out_len, const char *quote_source,
						 const char *author_label, int full_quote)
{
	long line_offsets[MAX_EDITOR_DATA_LINES + 1];
	long quote_lines;
	long len;
	long i;

	if (out == NULL || out_len == 0 || quote_source == NULL || author_label == NULL)
	{
		log_error("NULL pointer or empty buffer error");
		return -1;
	}

	len = snprintf(out, out_len, "\n\n【 在 %s 的大作中提到: 】\n", author_label);
	if (len < 0 || (size_t)len >= out_len)
	{
		log_error("Format quote header error");
		return -1;
	}

	quote_lines = split_data_lines(quote_source,
								   MAX_EDITOR_DATA_LINE_LENGTH - 2, line_offsets,
								   (full_quote ? (int)MAX_EDITOR_DATA_LINES : (int)COMPOSE_QUOTE_DEFAULT_LINES) + 1,
								   0, NULL);
	for (i = 0; i < quote_lines; i++)
	{
		long line_len = line_offsets[i + 1] - line_offsets[i];

		if ((size_t)len + 2 + (size_t)line_len + 2 >= out_len)
		{
			break;
		}
		memcpy(out + len, ": ", 2);
		len += 2;
		memcpy(out + len, quote_source + line_offsets[i], (size_t)line_len);
		len += line_len;
		if (line_len <= 0 || out[len - 1] != '\n')
		{
			out[len++] = '\n';
		}
	}
	if (len == 0 || out[len - 1] != '\n')
	{
		if ((size_t)len + 2 >= out_len)
		{
			return -1;
		}
		out[len++] = '\n';
	}
	out[len] = '\0';

	return len;
}

int compose_editor_loop(EDITOR_DATA *p_editor_data, const char *send_prompt)
{
	int ch;

	if (p_editor_data == NULL || send_prompt == NULL)
	{
		log_error("NULL pointer error");
		return COMPOSE_EDITOR_ABORT;
	}

	for (;;)
	{
		editor_display(p_editor_data);

		clearscr();
		moveto(1, 1);
		prints("%s", send_prompt);
		iflush();

		for (ch = 0; !SYS_server_exit; ch = igetch_t(BBS_max_user_idle_time))
		{
			switch (toupper(ch))
			{
			case KEY_NULL:
			case KEY_TIMEOUT:
				return COMPOSE_EDITOR_ABORT;
			case CR:
			case 'S':
				return COMPOSE_EDITOR_SEND;
			case 'C':
				clearscr();
				moveto(1, 1);
				prints("取消...");
				press_any_key();
				return COMPOSE_EDITOR_CANCEL;
			case 'T':
				return COMPOSE_EDITOR_TITLE;
			case 'E':
				break;
			default:
				continue;
			}

			break;
		}

		if (SYS_server_exit)
		{
			return COMPOSE_EDITOR_ABORT;
		}
	}
}
