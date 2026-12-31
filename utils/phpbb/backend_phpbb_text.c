/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * backend_phpbb_text
 *   - lightweight phpBB stored post text and BBCode to LML conversion
 *
 * Copyright (C) 2004-2005, 2025-2027  Ling YE <leaflet@leafok.com>
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "backend_phpbb_text.h"
#include <ctype.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

enum _phpbb_text_constant_t
{
	PHPBB_TEXT_FRAME_MAX = 32,
	PHPBB_TEXT_TAG_MAX_LEN = 2048,
	PHPBB_TEXT_TARGET_MAX = 2048,
	PHPBB_TEXT_ATTR_MAX = 2048,
};

enum _phpbb_text_frame_kind_t
{
	PHPBB_TEXT_FRAME_NORMAL = 0,
	PHPBB_TEXT_FRAME_URL,
	PHPBB_TEXT_FRAME_EMAIL,
	PHPBB_TEXT_FRAME_QUOTE,
};

typedef struct _phpbb_text_frame_t
{
	char name[16];
	char close_lml[16];
	int kind;
	size_t open_start;
	size_t content_start;
	char target[PHPBB_TEXT_TARGET_MAX];
} PHPBB_TEXT_FRAME;

typedef struct _phpbb_text_ctx_t
{
	char *dst;
	size_t dst_size;
	size_t o;
	PHPBB_TEXT_FRAME frames[PHPBB_TEXT_FRAME_MAX];
	int depth;
	int quote_depth;
	int at_line_start;
	int quote_skip_newline;
	int quote_skip_space;
} PHPBB_TEXT_CTX;

static void phpbb_text_append_raw_n(PHPBB_TEXT_CTX *ctx, const char *s, size_t n)
{
	size_t avail;

	if (ctx->dst_size == 0 || ctx->o + 1 >= ctx->dst_size || n == 0)
	{
		return;
	}
	avail = ctx->dst_size - 1 - ctx->o;
	if (n > avail)
	{
		n = avail;
	}
	memcpy(ctx->dst + ctx->o, s, n);
	ctx->o += n;
	ctx->dst[ctx->o] = '\0';
}

static void phpbb_text_append_quote_prefix(PHPBB_TEXT_CTX *ctx)
{
	int i;

	for (i = 0; i < ctx->quote_depth; i++)
	{
		phpbb_text_append_raw_n(ctx, ": ", 2);
	}
}

static void phpbb_text_append_n(PHPBB_TEXT_CTX *ctx, const char *s, size_t n)
{
	size_t i;

	for (i = 0; i < n; i++)
	{
		char c = s[i];

		if (ctx->quote_skip_newline)
		{
			ctx->quote_skip_newline = 0;
			if (c == '\n')
			{
				continue;
			}
		}
		if (ctx->quote_skip_space)
		{
			if (c == ' ' || c == '\t')
			{
				continue;
			}
			ctx->quote_skip_space = 0;
		}
		if (c == '\n')
		{
			if (ctx->at_line_start && ctx->quote_depth > 0)
			{
				phpbb_text_append_quote_prefix(ctx);
			}
			phpbb_text_append_raw_n(ctx, "\n", 1);
			ctx->at_line_start = 1;
		}
		else
		{
			if (ctx->at_line_start && ctx->quote_depth > 0)
			{
				phpbb_text_append_quote_prefix(ctx);
			}
			phpbb_text_append_raw_n(ctx, &s[i], 1);
			ctx->at_line_start = 0;
		}
	}
}

static void phpbb_text_append_str(PHPBB_TEXT_CTX *ctx, const char *s)
{
	phpbb_text_append_n(ctx, s, strlen(s));
}

static void phpbb_text_append_char(PHPBB_TEXT_CTX *ctx, char c)
{
	phpbb_text_append_n(ctx, &c, 1);
}

static void phpbb_text_copy(char *dst, size_t dst_size, const char *src)
{
	size_t n;

	if (dst_size == 0)
	{
		return;
	}
	if (src == NULL)
	{
		src = "";
	}
	n = strlen(src);
	if (n >= dst_size)
	{
		n = dst_size - 1;
	}
	memcpy(dst, src, n);
	dst[n] = '\0';
}

static size_t phpbb_text_encode_utf8(uint32_t cp, char *out)
{
	if (cp < 0x80u)
	{
		out[0] = (char)cp;
		return 1;
	}
	if (cp < 0x800u)
	{
		out[0] = (char)(0xc0u | (cp >> 6));
		out[1] = (char)(0x80u | (cp & 0x3fu));
		return 2;
	}
	if (cp < 0x10000u)
	{
		out[0] = (char)(0xe0u | (cp >> 12));
		out[1] = (char)(0x80u | ((cp >> 6) & 0x3fu));
		out[2] = (char)(0x80u | (cp & 0x3fu));
		return 3;
	}
	if (cp <= 0x10ffffu)
	{
		out[0] = (char)(0xf0u | (cp >> 18));
		out[1] = (char)(0x80u | ((cp >> 12) & 0x3fu));
		out[2] = (char)(0x80u | ((cp >> 6) & 0x3fu));
		out[3] = (char)(0x80u | (cp & 0x3fu));
		return 4;
	}
	out[0] = '?';
	return 1;
}

static void phpbb_text_append_cp(PHPBB_TEXT_CTX *ctx, uint32_t cp)
{
	char buf[4];
	size_t n = phpbb_text_encode_utf8(cp, buf);

	phpbb_text_append_n(ctx, buf, n);
}

static int phpbb_text_hex_value(char c)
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

static int phpbb_text_parse_entity(const char *p, size_t *p_used, uint32_t *p_cp)
{
	size_t used;
	uint32_t cp;

	if (p[0] != '&')
	{
		return 0;
	}
	if (strncmp(p, "&amp;", 5) == 0)
	{
		*p_used = 5;
		*p_cp = '&';
		return 1;
	}
	if (strncmp(p, "&lt;", 4) == 0)
	{
		*p_used = 4;
		*p_cp = '<';
		return 1;
	}
	if (strncmp(p, "&gt;", 4) == 0)
	{
		*p_used = 4;
		*p_cp = '>';
		return 1;
	}
	if (strncmp(p, "&quot;", 6) == 0)
	{
		*p_used = 6;
		*p_cp = '"';
		return 1;
	}
	if (strncmp(p, "&#039;", 6) == 0 || strncmp(p, "&#39;", 5) == 0 || strncmp(p, "&apos;", 6) == 0)
	{
		*p_used = (p[2] == '0' ? 6 : (p[2] == '3' ? 5 : 6));
		*p_cp = '\'';
		return 1;
	}
	if (strncmp(p, "&nbsp;", 6) == 0)
	{
		*p_used = 6;
		*p_cp = ' ';
		return 1;
	}
	if (p[1] == '#')
	{
		size_t i = 2;
		int base = 10;
		int digits = 0;

		if (p[i] == 'x' || p[i] == 'X')
		{
			base = 16;
			i++;
		}
		cp = 0;
		while (p[i] != '\0' && p[i] != ';')
		{
			int d;

			if (p[i] >= '0' && p[i] <= '9' && base == 10)
			{
				d = p[i] - '0';
			}
			else if (base == 16)
			{
				d = phpbb_text_hex_value(p[i]);
				if (d < 0)
				{
					break;
				}
			}
			else
			{
				break;
			}
			if (cp > 0x10ffffu / (uint32_t)base)
			{
				break;
			}
			cp = cp * (uint32_t)base + (uint32_t)d;
			if (cp > 0x10ffffu)
			{
				break;
			}
			digits++;
			i++;
		}
		if (digits > 0 && p[i] == ';')
		{
			used = i + 1;
			*p_used = used;
			*p_cp = cp;
			return 1;
		}
	}
	return 0;
}

static void phpbb_text_decode_into(char *dst, size_t dst_size, const char *src, size_t len)
{
	size_t i = 0;
	size_t o = 0;

	if (dst_size == 0)
	{
		return;
	}
	while (i < len && o + 1 < dst_size)
	{
		if (src[i] == '&')
		{
			size_t used = 0;
			uint32_t cp = 0;

			if (phpbb_text_parse_entity(src + i, &used, &cp) && used <= len - i)
			{
				char buf[4];
				size_t n = phpbb_text_encode_utf8(cp, buf);
				size_t k;

				for (k = 0; k < n && o + 1 < dst_size; k++)
				{
					dst[o++] = buf[k];
				}
				i += used;
				continue;
			}
		}
		dst[o++] = src[i++];
	}
	dst[o] = '\0';
}

static void phpbb_text_trim(char *s)
{
	size_t len;
	size_t start = 0;
	size_t end;

	while (s[start] != '\0' && isspace((unsigned char)s[start]))
	{
		start++;
	}
	len = strlen(s);
	while (len > start && isspace((unsigned char)s[len - 1]))
	{
		len--;
	}
	if (start > 0)
	{
		memmove(s, s + start, len - start);
	}
	end = len - start;
	s[end] = '\0';
}

static void phpbb_text_unquote(char *s)
{
	size_t len = strlen(s);

	if (len >= 2 && ((s[0] == '"' && s[len - 1] == '"') || (s[0] == '\'' && s[len - 1] == '\'')))
	{
		memmove(s, s + 1, len - 2);
		s[len - 2] = '\0';
		phpbb_text_trim(s);
	}
}

static void phpbb_frame_push(PHPBB_TEXT_CTX *ctx, const char *name, const char *close_lml,
							 int kind, size_t open_start, const char *target)
{
	PHPBB_TEXT_FRAME *frame;

	if (ctx->depth >= PHPBB_TEXT_FRAME_MAX)
	{
		return;
	}
	frame = &ctx->frames[ctx->depth++];
	memset(frame, 0, sizeof(*frame));
	phpbb_text_copy(frame->name, sizeof(frame->name), name);
	phpbb_text_copy(frame->close_lml, sizeof(frame->close_lml), close_lml);
	frame->kind = kind;
	frame->open_start = open_start;
	frame->content_start = ctx->o;
	if (target != NULL)
	{
		phpbb_text_copy(frame->target, sizeof(frame->target), target);
	}
}

static void phpbb_frame_close(PHPBB_TEXT_CTX *ctx, const char *name)
{
	int idx = -1;
	int j;
	int k;

	for (j = ctx->depth - 1; j >= 0; j--)
	{
		if (strcmp(ctx->frames[j].name, name) == 0)
		{
			idx = j;
			break;
		}
	}
	if (idx < 0)
	{
		return;
	}

	{
		PHPBB_TEXT_FRAME *frame = &ctx->frames[idx];

		if (frame->kind == PHPBB_TEXT_FRAME_URL || frame->kind == PHPBB_TEXT_FRAME_EMAIL)
		{
			if (frame->close_lml[0] != '\0')
			{
				size_t content_len = ctx->o - frame->content_start;
				size_t target_len = strlen(frame->target);

				if (content_len == 0 ||
					(content_len == target_len &&
					 memcmp(ctx->dst + frame->content_start, frame->target, content_len) == 0))
				{
					ctx->o = frame->open_start;
					ctx->dst[ctx->o] = '\0';
					ctx->at_line_start = (ctx->o == 0 || ctx->dst[ctx->o - 1] == '\n');
					phpbb_text_append_str(ctx, frame->target);
				}
				else
				{
					phpbb_text_append_str(ctx, frame->close_lml);
				}
			}
		}
		else if (frame->kind == PHPBB_TEXT_FRAME_QUOTE)
		{
			if (!ctx->at_line_start)
			{
				phpbb_text_append_raw_n(ctx, "\n", 1);
				ctx->at_line_start = 1;
			}
			if (ctx->quote_depth > 0)
			{
				ctx->quote_depth--;
			}
			ctx->quote_skip_newline = 0;
			ctx->quote_skip_space = 1;
		}
		else if (frame->close_lml[0] != '\0')
		{
			phpbb_text_append_str(ctx, frame->close_lml);
		}
	}

	for (k = idx; k + 1 < ctx->depth; k++)
	{
		ctx->frames[k] = ctx->frames[k + 1];
	}
	ctx->depth--;
}

static void phpbb_open_simple(PHPBB_TEXT_CTX *ctx, const char *name,
							  const char *open_lml, const char *close_lml)
{
	size_t open_start = ctx->o;

	phpbb_text_append_str(ctx, open_lml);
	phpbb_frame_push(ctx, name, close_lml, PHPBB_TEXT_FRAME_NORMAL, open_start, NULL);
}

static void phpbb_quote_parse_author(const char *param, char *out, size_t out_size)
{
	const char *p = param;
	size_t o = 0;

	if (out_size == 0)
	{
		return;
	}
	out[0] = '\0';
	if (param == NULL)
	{
		return;
	}
	while (*p != '\0' && isspace((unsigned char)*p))
	{
		p++;
	}
	if (*p == '"' || *p == '\'')
	{
		char quote = *p++;

		while (*p != '\0' && *p != quote)
		{
			if (*p == '\\' && p[1] != '\0')
			{
				p++;
			}
			if (o + 1 < out_size)
			{
				out[o++] = *p;
			}
			p++;
		}
	}
	else
	{
		while (*p != '\0' && !isspace((unsigned char)*p))
		{
			if (o + 1 < out_size)
			{
				out[o++] = *p;
			}
			p++;
		}
	}
	out[o] = '\0';
	phpbb_text_trim(out);
}

static void phpbb_quote_break_line(PHPBB_TEXT_CTX *ctx)
{
	size_t start;
	size_t end;

	if (ctx->at_line_start)
	{
		return;
	}
	start = ctx->o;
	while (start > 0 && ctx->dst[start - 1] != '\n')
	{
		start--;
	}
	end = ctx->o;
	while (end > start && (ctx->dst[end - 1] == ' ' || ctx->dst[end - 1] == '\t'))
	{
		end--;
	}
	ctx->o = end;
	ctx->dst[end] = '\0';
	if (end == start)
	{
		ctx->at_line_start = 1;
		return;
	}
	phpbb_text_append_raw_n(ctx, "\n", 1);
	ctx->at_line_start = 1;
}

static void phpbb_open_quote(PHPBB_TEXT_CTX *ctx, const char *param)
{
	char author[256];
	char header[512];
	int depth_before;

	phpbb_quote_parse_author(param, author, sizeof(author));
	if (author[0] == '\0')
	{
		snprintf(author, sizeof(author), "%s", "未知用户");
	}
	phpbb_quote_break_line(ctx);
	if (ctx->quote_depth > 0)
	{
		phpbb_text_append_quote_prefix(ctx);
	}
	snprintf(header, sizeof(header), "【 在 %s 的大作中提到: 】\n", author);
	phpbb_text_append_raw_n(ctx, header, strlen(header));
	ctx->at_line_start = 1;
	ctx->quote_skip_newline = 1;
	ctx->quote_skip_space = 0;
	depth_before = ctx->depth;
	phpbb_frame_push(ctx, "quote", "", PHPBB_TEXT_FRAME_QUOTE, ctx->o, NULL);
	if (ctx->depth > depth_before)
	{
		ctx->quote_depth++;
	}
}

static int phpbb_color_lookup(const char *param, char *out, size_t out_size)
{
	static const char *names[][2] = {
		{"red", "red"},
		{"green", "green"},
		{"lime", "green"},
		{"yellow", "yellow"},
		{"blue", "blue"},
		{"navy", "blue"},
		{"magenta", "magenta"},
		{"pink", "magenta"},
		{"fuchsia", "magenta"},
		{"cyan", "cyan"},
		{"aqua", "cyan"},
		{"teal", "cyan"},
		{"black", "black"},
		{"white", ""},
		{"gray", ""},
		{"grey", ""},
	};
	char value[64];
	size_t i;

	if (param == NULL || out_size == 0)
	{
		return 0;
	}
	phpbb_text_copy(value, sizeof(value), param);
	phpbb_text_trim(value);
	phpbb_text_unquote(value);
	for (i = 0; i < sizeof(value); i++)
	{
		if (value[i] == '\0')
		{
			break;
		}
		value[i] = (char)tolower((unsigned char)value[i]);
	}
	if (value[0] == '\0')
	{
		return 0;
	}

	if (value[0] == '#')
	{
		const char *hex = value + 1;
		size_t hlen = strlen(hex);
		unsigned int r = 0;
		unsigned int g = 0;
		unsigned int b = 0;
		size_t j;

		if (hlen == 3)
		{
			int h0 = phpbb_text_hex_value(hex[0]);
			int h1 = phpbb_text_hex_value(hex[1]);
			int h2 = phpbb_text_hex_value(hex[2]);

			if (h0 < 0 || h1 < 0 || h2 < 0)
			{
				return 0;
			}
			r = (unsigned int)(h0 * 17);
			g = (unsigned int)(h1 * 17);
			b = (unsigned int)(h2 * 17);
		}
		else if (hlen == 6)
		{
			int v[6];

			for (j = 0; j < 6; j++)
			{
				v[j] = phpbb_text_hex_value(hex[j]);
				if (v[j] < 0)
				{
					return 0;
				}
			}
			r = (unsigned int)(v[0] * 16 + v[1]);
			g = (unsigned int)(v[2] * 16 + v[3]);
			b = (unsigned int)(v[4] * 16 + v[5]);
		}
		else
		{
			return 0;
		}
		{
			int maxc = (int)(r > g ? (r > b ? r : b) : (g > b ? g : b));
			int minc = (int)(r < g ? (r < b ? r : b) : (g < b ? g : b));
			unsigned int best = 0;
			unsigned int best_dist = 0xffffffffu;
			static const unsigned int palette[][4] = {
				{255, 0, 0, 0},
				{0, 255, 0, 1},
				{255, 255, 0, 2},
				{0, 0, 255, 3},
				{255, 0, 255, 4},
				{0, 255, 255, 5},
			};
			static const char *palette_names[] = {"red", "green", "yellow", "blue", "magenta", "cyan"};

			if (maxc - minc < 48 || minc > 200)
			{
				return 0;
			}
			for (j = 0; j < sizeof(palette) / sizeof(palette[0]); j++)
			{
				int dr = (int)r - (int)palette[j][0];
				int dg = (int)g - (int)palette[j][1];
				int db = (int)b - (int)palette[j][2];
				unsigned int dist = (unsigned int)(dr * dr + dg * dg + db * db);

				if (dist < best_dist)
				{
					best_dist = dist;
					best = (unsigned int)palette[j][3];
				}
			}
			snprintf(out, out_size, "%s", palette_names[best]);
			return 1;
		}
	}

	for (i = 0; i < sizeof(names) / sizeof(names[0]); i++)
	{
		if (strcmp(value, names[i][0]) == 0)
		{
			if (names[i][1][0] == '\0')
			{
				return 0;
			}
			snprintf(out, out_size, "%s", names[i][1]);
			return 1;
		}
	}
	return 0;
}

static void phpbb_open_color(PHPBB_TEXT_CTX *ctx, const char *param)
{
	char color[16];
	size_t open_start = ctx->o;

	if (phpbb_color_lookup(param, color, sizeof(color)))
	{
		char open_lml[32];

		snprintf(open_lml, sizeof(open_lml), "[color %s]", color);
		phpbb_text_append_str(ctx, open_lml);
		phpbb_frame_push(ctx, "color", "[/color]", PHPBB_TEXT_FRAME_NORMAL, open_start, NULL);
	}
	else
	{
		phpbb_frame_push(ctx, "color", "", PHPBB_TEXT_FRAME_NORMAL, open_start, NULL);
	}
}

static void phpbb_open_url(PHPBB_TEXT_CTX *ctx, const char *param)
{
	char target[PHPBB_TEXT_TARGET_MAX];
	size_t open_start = ctx->o;

	target[0] = '\0';
	if (param != NULL)
	{
		snprintf(target, sizeof(target), "%s", param);
		phpbb_text_trim(target);
		phpbb_text_unquote(target);
	}
	if (target[0] != '\0')
	{
		char open_lml[PHPBB_TEXT_TARGET_MAX + 16];

		snprintf(open_lml, sizeof(open_lml), "[url %s]", target);
		phpbb_text_append_str(ctx, open_lml);
		phpbb_frame_push(ctx, "url", "[/url]", PHPBB_TEXT_FRAME_URL, open_start, target);
	}
	else
	{
		phpbb_frame_push(ctx, "url", "", PHPBB_TEXT_FRAME_URL, open_start, NULL);
	}
}

static void phpbb_open_email(PHPBB_TEXT_CTX *ctx, const char *param)
{
	char target[PHPBB_TEXT_TARGET_MAX];
	size_t open_start = ctx->o;

	target[0] = '\0';
	if (param != NULL)
	{
		snprintf(target, sizeof(target), "%s", param);
		phpbb_text_trim(target);
		phpbb_text_unquote(target);
	}
	if (target[0] != '\0')
	{
		char open_lml[PHPBB_TEXT_TARGET_MAX + 16];

		snprintf(open_lml, sizeof(open_lml), "[email %s]", target);
		phpbb_text_append_str(ctx, open_lml);
		phpbb_frame_push(ctx, "email", "[/email]", PHPBB_TEXT_FRAME_EMAIL, open_start, target);
	}
	else
	{
		phpbb_frame_push(ctx, "email", "", PHPBB_TEXT_FRAME_EMAIL, open_start, NULL);
	}
}

static void phpbb_append_bullet(PHPBB_TEXT_CTX *ctx)
{
	if (ctx->o > 0 && ctx->dst[ctx->o - 1] != '\n')
	{
		phpbb_text_append_char(ctx, '\n');
	}
	phpbb_text_append_str(ctx, "- ");
}

static int phpbb_bbcode_tag_known(const char *name)
{
	static const char *names[] = {
		"b",
		"bold",
		"i",
		"italic",
		"u",
		"underline",
		"s",
		"strike",
		"url",
		"email",
		"img",
		"quote",
		"color",
		"size",
		"list",
		"*",
		"code",
		"center",
		"left",
		"right",
		"spoiler",
		"hide",
		"media",
		"youtube",
		"flash",
		"attachment",
		"sup",
		"sub",
		"table",
		"tr",
		"td",
		"th",
		"font",
		"plain",
		"nolml",
		NULL,
	};
	size_t i;

	for (i = 0; names[i] != NULL; i++)
	{
		if (strcmp(name, names[i]) == 0)
		{
			return 1;
		}
	}
	return 0;
}

static int phpbb_parse_bbcode_tag(const char *src, size_t start, size_t *p_next,
								  char *name, size_t name_size,
								  char *param, size_t param_size, int *p_closing)
{
	const char *p = src + start;
	const char *end;
	size_t body_len;
	size_t n = 0;
	size_t pos = 0;

	if (p[0] != '[')
	{
		return 0;
	}
	end = p + 1;
	while (*end != '\0' && *end != ']' && *end != '\n' && *end != '\r' &&
		   (size_t)(end - p) <= PHPBB_TEXT_TAG_MAX_LEN)
	{
		end++;
	}
	if (*end != ']')
	{
		return 0;
	}
	body_len = (size_t)(end - (p + 1));
	if (body_len == 0)
	{
		return 0;
	}
	if (p[1] == '/')
	{
		*p_closing = 1;
		pos = 1;
		while (pos < body_len && isspace((unsigned char)p[1 + pos]))
		{
			pos++;
		}
	}
	else
	{
		*p_closing = 0;
	}
	while (pos < body_len && n + 1 < name_size)
	{
		unsigned char c = (unsigned char)p[1 + pos];

		if (isalnum(c) || c == '_' || c == '*')
		{
			name[n++] = (char)tolower(c);
			pos++;
		}
		else
		{
			break;
		}
	}
	name[n] = '\0';
	if (n == 0)
	{
		return 0;
	}
	if (param_size > 0)
	{
		param[0] = '\0';
	}
	if (!*p_closing && pos < body_len)
	{
		unsigned char c = (unsigned char)p[1 + pos];

		if (c == '=' || isspace(c))
		{
			while (pos < body_len && isspace((unsigned char)p[1 + pos]))
			{
				pos++;
			}
			if (pos < body_len && p[1 + pos] == '=')
			{
				pos++;
			}
			while (pos < body_len && isspace((unsigned char)p[1 + pos]))
			{
				pos++;
			}
			if (pos < body_len && param_size > 0)
			{
				phpbb_text_decode_into(param, param_size, p + 1 + pos, body_len - pos);
				phpbb_text_trim(param);
			}
		}
	}
	*p_next = (size_t)(end - src) + 1;
	return 1;
}

static const char *phpbb_find_ci(const char *src, size_t start, const char *needle)
{
	size_t n = strlen(needle);
	const char *p;

	for (p = src + start; *p != '\0'; p++)
	{
		if (*p == '[' && strncasecmp(p, needle, n) == 0)
		{
			return p;
		}
	}
	return NULL;
}

static void phpbb_append_plain_range(PHPBB_TEXT_CTX *ctx, const char *src, size_t start, size_t end)
{
	size_t i = start;

	while (i < end)
	{
		if (src[i] == '\r')
		{
			i++;
			continue;
		}
		if (src[i] == '&')
		{
			size_t used = 0;
			uint32_t cp = 0;

			if (phpbb_text_parse_entity(src + i, &used, &cp) && i + used <= end)
			{
				phpbb_text_append_cp(ctx, cp);
				i += used;
				continue;
			}
		}
		phpbb_text_append_char(ctx, src[i]);
		i++;
	}
}

int bbs_backend_phpbb_post_text_to_bbcode(const char *src, char *dst, size_t dst_size)
{
	PHPBB_TEXT_CTX ctx;
	size_t i = 0;

	if (dst_size == 0)
	{
		return -1;
	}
	dst[0] = '\0';
	if (src == NULL)
	{
		return 0;
	}

	memset(&ctx, 0, sizeof(ctx));
	ctx.dst = dst;
	ctx.dst_size = dst_size;
	ctx.at_line_start = 1;

	while (src[i] != '\0' && ctx.o + 1 < dst_size)
	{
		if (src[i] == '<')
		{
			const char *end = strchr(src + i + 1, '>');

			if (end != NULL)
			{
				size_t len = (size_t)(end - (src + i + 1));
				char tag[32];
				size_t tlen = (len < sizeof(tag) - 1) ? len : sizeof(tag) - 1;
				size_t j;

				memcpy(tag, src + i + 1, tlen);
				tag[tlen] = '\0';
				if (tlen > 0 && tag[0] == '/')
				{
					memmove(tag, tag + 1, tlen);
					tlen--;
					tag[tlen] = '\0';
				}
				for (j = 0; j < tlen; j++)
				{
					tag[j] = (char)tolower((unsigned char)tag[j]);
				}
				i = (size_t)(end - src) + 1;
				if (strncmp(tag, "br", 2) == 0 &&
					(tag[2] == '\0' || tag[2] == '/' || tag[2] == ' '))
				{
					phpbb_text_append_char(&ctx, '\n');
					if (src[i] == '\r')
					{
						i++;
					}
					if (src[i] == '\n')
					{
						i++;
					}
				}
				continue;
			}
		}
		else if (src[i] == '&')
		{
			size_t used = 0;
			uint32_t cp = 0;

			if (phpbb_text_parse_entity(src + i, &used, &cp))
			{
				phpbb_text_append_cp(&ctx, cp);
				i += used;
				continue;
			}
		}
		else if (src[i] == '\r')
		{
			i++;
			continue;
		}

		phpbb_text_append_char(&ctx, src[i]);
		i++;
	}

	return 0;
}

int bbs_backend_phpbb_bbcode_to_lml(const char *src, char *dst, size_t dst_size)
{
	PHPBB_TEXT_CTX ctx;
	size_t i = 0;

	if (dst_size == 0)
	{
		return -1;
	}
	dst[0] = '\0';
	if (src == NULL)
	{
		return 0;
	}

	memset(&ctx, 0, sizeof(ctx));
	ctx.dst = dst;
	ctx.dst_size = dst_size;
	ctx.at_line_start = 1;

	while (src[i] != '\0' && ctx.o + 1 < dst_size)
	{
		if (src[i] == '&')
		{
			size_t used = 0;
			uint32_t cp = 0;

			if (phpbb_text_parse_entity(src + i, &used, &cp))
			{
				phpbb_text_append_cp(&ctx, cp);
				i += used;
				continue;
			}
		}
		else if (src[i] == '\r')
		{
			i++;
			continue;
		}
		else if (src[i] == '[')
		{
			char name[32];
			char param[PHPBB_TEXT_ATTR_MAX];
			int closing = 0;
			size_t next = 0;

			if (phpbb_parse_bbcode_tag(src, i, &next, name, sizeof(name),
									   param, sizeof(param), &closing) &&
				phpbb_bbcode_tag_known(name))
			{
				if (closing)
				{
					if (strcmp(name, "b") == 0 || strcmp(name, "bold") == 0)
					{
						phpbb_frame_close(&ctx, "b");
					}
					else if (strcmp(name, "i") == 0 || strcmp(name, "italic") == 0)
					{
						phpbb_frame_close(&ctx, "i");
					}
					else if (strcmp(name, "u") == 0 || strcmp(name, "underline") == 0)
					{
						phpbb_frame_close(&ctx, "u");
					}
					else if (strcmp(name, "quote") == 0)
					{
						phpbb_frame_close(&ctx, "quote");
					}
					else if (strcmp(name, "color") == 0)
					{
						phpbb_frame_close(&ctx, "color");
					}
					else if (strcmp(name, "url") == 0)
					{
						phpbb_frame_close(&ctx, "url");
					}
					else if (strcmp(name, "email") == 0)
					{
						phpbb_frame_close(&ctx, "email");
					}
					else if (strcmp(name, "s") == 0 || strcmp(name, "strike") == 0)
					{
						phpbb_frame_close(&ctx, "s");
					}
					else if (strcmp(name, "list") == 0)
					{
						if (ctx.o > 0 && ctx.dst[ctx.o - 1] != '\n')
						{
							phpbb_text_append_char(&ctx, '\n');
						}
					}
					else if (strcmp(name, "code") == 0)
					{
					}
					i = next;
					continue;
				}

				if (strcmp(name, "b") == 0 || strcmp(name, "bold") == 0)
				{
					phpbb_open_simple(&ctx, "b", "[b]", "[/b]");
				}
				else if (strcmp(name, "i") == 0 || strcmp(name, "italic") == 0)
				{
					phpbb_open_simple(&ctx, "i", "[i]", "[/i]");
				}
				else if (strcmp(name, "u") == 0 || strcmp(name, "underline") == 0)
				{
					phpbb_open_simple(&ctx, "u", "[u]", "[/u]");
				}
				else if (strcmp(name, "s") == 0 || strcmp(name, "strike") == 0)
				{
					phpbb_frame_push(&ctx, "s", "", PHPBB_TEXT_FRAME_NORMAL, ctx.o, NULL);
				}
				else if (strcmp(name, "quote") == 0)
				{
					phpbb_open_quote(&ctx, param);
				}
				else if (strcmp(name, "color") == 0)
				{
					phpbb_open_color(&ctx, param);
				}
				else if (strcmp(name, "url") == 0)
				{
					phpbb_open_url(&ctx, param);
				}
				else if (strcmp(name, "email") == 0)
				{
					phpbb_open_email(&ctx, param);
				}
				else if (strcmp(name, "img") == 0)
				{
					char inner[PHPBB_TEXT_TARGET_MAX];
					const char *close;
					size_t inner_len;

					inner[0] = '\0';
					if (param[0] != '\0')
					{
						snprintf(inner, sizeof(inner), "%s", param);
					}
					else
					{
						close = phpbb_find_ci(src, next, "[/img]");
						if (close != NULL)
						{
							size_t close_pos = (size_t)(close - src);

							phpbb_text_decode_into(inner, sizeof(inner), src + next, close_pos - next);
							phpbb_text_trim(inner);
							next = close_pos + 6;
						}
					}
					inner_len = strlen(inner);
					if (inner_len > 0)
					{
						phpbb_text_append_str(&ctx, "[image ");
						phpbb_text_append_str(&ctx, inner);
						phpbb_text_append_char(&ctx, ']');
					}
				}
				else if (strcmp(name, "code") == 0)
				{
					const char *close = phpbb_find_ci(src, next, "[/code]");
					size_t close_pos = (close != NULL) ? (size_t)(close - src) : strlen(src);

					phpbb_append_plain_range(&ctx, src, next, close_pos);
					next = (close != NULL) ? close_pos + 7 : close_pos;
				}
				else if (strcmp(name, "*") == 0)
				{
					phpbb_append_bullet(&ctx);
				}
				else if (strcmp(name, "list") == 0)
				{
					if (ctx.o > 0 && ctx.dst[ctx.o - 1] != '\n')
					{
						phpbb_text_append_char(&ctx, '\n');
					}
				}
				i = next;
				continue;
			}
			else if (phpbb_parse_bbcode_tag(src, i, &next, name, sizeof(name),
											param, sizeof(param), &closing))
			{
				phpbb_text_append_n(&ctx, src + i, next - i);
				i = next;
				continue;
			}
		}

		phpbb_text_append_char(&ctx, src[i]);
		i++;
	}

	return 0;
}

int bbs_backend_phpbb_text_to_lml(const char *src, char *dst, size_t dst_size)
{
	char *bbcode;
	size_t len;
	int rc;

	if (dst_size == 0)
	{
		return -1;
	}
	dst[0] = '\0';
	if (src == NULL)
	{
		return 0;
	}

	len = strlen(src);
	bbcode = malloc(len + 1);
	if (bbcode == NULL)
	{
		return -1;
	}
	rc = bbs_backend_phpbb_post_text_to_bbcode(src, bbcode, len + 1);
	if (rc == 0)
	{
		rc = bbs_backend_phpbb_bbcode_to_lml(bbcode, dst, dst_size);
	}
	free(bbcode);
	return rc;
}
