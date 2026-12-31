/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * innbbsd_nntp
 *   - NNTP wire primitives (buffers only: no fd, no epoll, no database)
 *
 * Copyright (C) 2003-2008, 2026-2027  Ling YE <leaflet@leafok.com>
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "base64.h"
#include "innbbsd.h"
#include <ctype.h>
#include <errno.h>
#include <iconv.h>
#include <time.h>
#include <stdlib.h>
#include <string.h>

// Header lines longer than this are treated as malformed. References and
// Path lines are the long ones in practice; RFC 3977 recommends 512 for
// commands, but received headers are often longer.
enum
{
	NNTP_HEADER_LINE_MAX = 2048,
};

static int ci_equal(const char *a, size_t a_len, const char *b, size_t b_len)
{
	if (a_len != b_len)
	{
		return 0;
	}

	for (size_t i = 0; i < a_len; i++)
	{
		unsigned char ca = (unsigned char)a[i];
		unsigned char cb = (unsigned char)b[i];

		if (ca >= 'A' && ca <= 'Z')
		{
			ca = (unsigned char)(ca + ('a' - 'A'));
		}
		if (cb >= 'A' && cb <= 'Z')
		{
			cb = (unsigned char)(cb + ('a' - 'A'));
		}
		if (ca != cb)
		{
			return 0;
		}
	}

	return 1;
}

int nntp_find_line(const char *buf, size_t len, size_t max_line, size_t *line_len)
{
	for (size_t i = 0; i < len; i++)
	{
		if (i + 1 < len && buf[i] == '\r' && buf[i + 1] == '\n')
		{
			*line_len = i;
			return NNTP_LINE_OK;
		}
		if (i >= max_line)
		{
			return NNTP_LINE_TOO_LONG;
		}
	}

	return NNTP_LINE_INCOMPLETE;
}

int nntp_parse_code(const char *line, size_t len)
{
	int code;

	if (len < 3 || line[0] < '0' || line[0] > '9' ||
		line[1] < '0' || line[1] > '9' || line[2] < '0' || line[2] > '9')
	{
		return -1;
	}

	code = (line[0] - '0') * 100 + (line[1] - '0') * 10 + (line[2] - '0');

	return code;
}

size_t nntp_stuff_body(const char *text, size_t len, char *out, size_t cap)
{
	size_t o = 0;
	int at_line_start = 1;

	for (size_t i = 0; i < len; i++)
	{
		char c = text[i];

		if (c == '\r' && i + 1 < len && text[i + 1] == '\n')
		{
			i++;
			c = '\n';
		}

		if (c == '\r' || c == '\n')
		{
			if (o + 2 > cap)
			{
				return (size_t)-1;
			}
			out[o++] = '\r';
			out[o++] = '\n';
			at_line_start = 1;
			continue;
		}

		if (at_line_start && c == '.')
		{
			if (o >= cap)
			{
				return (size_t)-1;
			}
			out[o++] = '.';
		}
		if (o >= cap)
		{
			return (size_t)-1;
		}
		out[o++] = c;
		at_line_start = 0;
	}

	return o;
}

size_t nntp_unstuff_body(const char *text, size_t len, char *out, size_t cap)
{
	size_t o = 0;
	int at_line_start = 1;

	for (size_t i = 0; i < len; i++)
	{
		char c = text[i];

		if (c == '\r' && i + 1 < len && text[i + 1] == '\n')
		{
			i++;
			c = '\n';
		}
		else if (c == '\r')
		{
			c = '\n';
		}

		if (c == '\n')
		{
			if (o >= cap)
			{
				return (size_t)-1;
			}
			out[o++] = '\n';
			at_line_start = 1;
			continue;
		}

		if (at_line_start && c == '.' && i + 1 < len && text[i + 1] == '.')
		{
			i++;
		}

		if (o >= cap)
		{
			return (size_t)-1;
		}
		out[o++] = c;
		at_line_start = 0;
	}

	return o;
}

int nntp_find_block_end(const char *buf, size_t len, size_t start,
						size_t *block_len, size_t *consumed)
{
	if (start >= len)
	{
		return 0;
	}

	// An empty data block is a bare ".\r\n" right at `start`.
	if (len - start >= 3 && buf[start] == '.' && buf[start + 1] == '\r' && buf[start + 2] == '\n')
	{
		*block_len = 0;
		*consumed = 3;
		return 1;
	}

	for (size_t j = start; j + 4 < len; j++)
	{
		if (buf[j] == '\r' && buf[j + 1] == '\n' &&
			buf[j + 2] == '.' && buf[j + 3] == '\r' && buf[j + 4] == '\n')
		{
			// The CRLF before the dot belongs to the last content line.
			*block_len = j + 2 - start;
			*consumed = j + 5 - start;
			return 1;
		}
	}

	return 0;
}

int nntp_split_head_body(const char *article, size_t len, size_t *head_len, size_t *body_off)
{
	for (size_t i = 0; i + 3 < len; i++)
	{
		if (article[i] == '\r' && article[i + 1] == '\n' &&
			article[i + 2] == '\r' && article[i + 3] == '\n')
		{
			*head_len = i + 2;
			*body_off = i + 4;
			return 1;
		}
	}

	return 0;
}

int nntp_next_header(const char *head, size_t len, size_t *pos, NNTP_HEADER *out)
{
	size_t p = *pos;
	size_t line_len;
	size_t value_begin;
	size_t next;
	int ret;

	if (p >= len)
	{
		return 0;
	}
	if (head[p] == '\r' && p + 1 < len && head[p + 1] == '\n')
	{
		*pos = p + 2;
		return 0;
	}

	ret = nntp_find_line(head + p, len - p, (size_t)NNTP_HEADER_LINE_MAX, &line_len);
	if (ret == NNTP_LINE_INCOMPLETE)
	{
		return 0;
	}
	if (ret != NNTP_LINE_OK)
	{
		return -1;
	}

	const char *colon = memchr(head + p, ':', line_len);
	if (colon == NULL || colon == head + p)
	{
		return -1;
	}

	out->name = head + p;
	out->name_len = (size_t)(colon - (head + p));

	value_begin = p + out->name_len + 1;
	while (value_begin < p + line_len && (head[value_begin] == ' ' || head[value_begin] == '\t'))
	{
		value_begin++;
	}

	next = p + line_len + 2;
	while (next < len && (head[next] == ' ' || head[next] == '\t'))
	{
		ret = nntp_find_line(head + next, len - next, (size_t)NNTP_HEADER_LINE_MAX, &line_len);
		if (ret != NNTP_LINE_OK)
		{
			break;
		}
		next += line_len + 2;
	}

	// `next - 2` is the CRLF of the last physical line of this header.
	out->value = head + value_begin;
	out->value_len = (next >= 2 ? next - 2 : 0) - value_begin;

	*pos = next;
	return 1;
}

size_t nntp_unfold(const char *value, size_t len, char *out, size_t cap)
{
	size_t o = 0;

	for (size_t i = 0; i < len; i++)
	{
		if (value[i] == '\r' && i + 1 < len && value[i + 1] == '\n')
		{
			// Drop the CRLF; a folded continuation keeps its leading WSP.
			i++;
			continue;
		}
		if (value[i] == '\n')
		{
			continue;
		}
		if (o + 1 >= cap)
		{
			return (size_t)-1;
		}
		out[o++] = value[i];
	}

	if (o >= cap)
	{
		return (size_t)-1;
	}
	out[o] = '\0';

	return o;
}

int nntp_header_get(const char *head, size_t len, const char *name, char *out, size_t cap)
{
	size_t pos = 0;
	size_t name_len = strlen(name);
	NNTP_HEADER hdr;
	int ret;

	while ((ret = nntp_next_header(head, len, &pos, &hdr)) == 1)
	{
		if (ci_equal(hdr.name, hdr.name_len, name, name_len))
		{
			if (nntp_unfold(hdr.value, hdr.value_len, out, cap) == (size_t)-1)
			{
				return -1;
			}
			return 1;
		}
	}

	return (ret < 0 ? -1 : 0);
}


static int ci_str_eq_n(const char *a, const char *b, size_t n)
{
	for (size_t i = 0; i < n; i++)
	{
		unsigned char ca = (unsigned char)a[i];
		unsigned char cb = (unsigned char)b[i];

		if (ca >= 'A' && ca <= 'Z')
		{
			ca = (unsigned char)(ca + ('a' - 'A'));
		}
		if (cb >= 'A' && cb <= 'Z')
		{
			cb = (unsigned char)(cb + ('a' - 'A'));
		}
		if (ca != cb)
		{
			return 0;
		}
	}
	return 1;
}

static int ci_str_eq(const char *a, const char *b)
{
	while (*a != '\0' && *b != '\0')
	{
		unsigned char ca = (unsigned char)*a++;
		unsigned char cb = (unsigned char)*b++;

		if (ca >= 'A' && ca <= 'Z')
		{
			ca = (unsigned char)(ca + ('a' - 'A'));
		}
		if (cb >= 'A' && cb <= 'Z')
		{
			cb = (unsigned char)(cb + ('a' - 'A'));
		}
		if (ca != cb)
		{
			return 0;
		}
	}

	return (*a == '\0' && *b == '\0');
}

ssize_t nntp_to_utf8(const char *in, size_t in_len, const char *charset, char *out, size_t cap)
{
	iconv_t cd;
	char *ip;
	char *op;
	size_t il;
	size_t ol;

	if (charset == NULL || charset[0] == '\0' ||
		ci_str_eq(charset, "utf-8") || ci_str_eq(charset, "utf8") ||
		ci_str_eq(charset, "us-ascii") || ci_str_eq(charset, "ascii"))
	{
		if (in_len >= cap)
		{
			return -1;
		}
		memcpy(out, in, in_len);
		out[in_len] = '\0';
		return (ssize_t)in_len;
	}

	cd = iconv_open("UTF-8", charset);
	if (cd == (iconv_t)-1)
	{
		return -2;
	}

	ip = (char *)in;
	op = out;
	il = in_len;
	ol = cap;

	while (il > 0)
	{
		if (iconv(cd, &ip, &il, &op, &ol) == (size_t)-1)
		{
			if (errno == E2BIG)
			{
				iconv_close(cd);
				return -1;
			}
			if (errno == EINTR)
			{
				continue;
			}
			iconv_close(cd);
			return -2;
		}
	}
	iconv_close(cd);

	if (ol == 0)
	{
		return -1;
	}
	*op = '\0';

	return (ssize_t)(cap - ol);
}

static int hex_value(int c)
{
	if (c >= '0' && c <= '9')
	{
		return c - '0';
	}
	if (c >= 'A' && c <= 'F')
	{
		return c - 'A' + 10;
	}
	if (c >= 'a' && c <= 'f')
	{
		return c - 'a' + 10;
	}
	return -1;
}

static ssize_t decode_q(const char *in, size_t len, char *out, size_t cap)
{
	size_t o = 0;

	for (size_t i = 0; i < len; i++)
	{
		int hi;
		int lo;

		if (o + 1 > cap)
		{
			return -1;
		}
		if (in[i] == '_')
		{
			out[o++] = ' ';
			continue;
		}
		if (in[i] == '=' && i + 2 < len)
		{
			hi = hex_value((unsigned char)in[i + 1]);
			lo = hex_value((unsigned char)in[i + 2]);
			if (hi >= 0 && lo >= 0)
			{
				out[o++] = (char)((hi << 4) | lo);
				i += 2;
				continue;
			}
		}
		out[o++] = in[i];
	}

	return (ssize_t)o;
}

ssize_t nntp_decode_header(const char *in, size_t in_len, char *out, size_t cap)
{
	size_t i = 0;
	size_t o = 0;
	int last_decoded = 0;

	while (i < in_len)
	{
		if (in[i] == '=' && i + 2 < in_len && in[i + 1] == '?')
		{
			size_t cs_start = i + 2;
			size_t cs_end = cs_start;
			size_t data_start;
			size_t data_end;
			char charset[INNBBSD_CHARSET_BUF_LEN];
			ssize_t raw_len = -1;

			while (cs_end < in_len && in[cs_end] != '?')
			{
				cs_end++;
			}
			if (cs_end + 3 < in_len && in[cs_end + 2] == '?')
			{
				size_t cs_n = cs_end - cs_start;
				char enc = in[cs_end + 1];

				data_start = cs_end + 3;
				data_end = data_start;
				while (data_end + 1 < in_len &&
					   !(in[data_end] == '?' && in[data_end + 1] == '='))
				{
					data_end++;
				}

				if (data_end + 1 < in_len && cs_n > 0 && cs_n < sizeof(charset))
				{
					memcpy(charset, in + cs_start, cs_n);
					charset[cs_n] = '\0';

					if (enc == 'B' || enc == 'b')
					{
						raw_len = base64_decode(in + data_start, data_end - data_start,
												(unsigned char *)out + o, cap - o);
					}
					else if (enc == 'Q' || enc == 'q')
					{
						raw_len = decode_q(in + data_start, data_end - data_start,
										   out + o, cap - o);
					}

					if (raw_len >= 0)
					{
						// Convert in place: the decoded bytes may expand when they become UTF-8.
						char *tmp = malloc((size_t)raw_len + 1);
						ssize_t conv;

						if (tmp == NULL)
						{
							return -1;
						}
						memcpy(tmp, out + o, (size_t)raw_len);
						tmp[raw_len] = '\0';
						conv = nntp_to_utf8(tmp, (size_t)raw_len, charset, out + o, cap - o);
						free(tmp);

						if (conv < 0)
						{
							// Keep the word literal; the caller still gets valid UTF-8.
							raw_len = -1;
						}
						else
						{
							o += (size_t)conv;
							i = data_end + 2;
							last_decoded = 1;
							continue;
						}
					}
				}
			}
		}

		if (last_decoded && (in[i] == ' ' || in[i] == '\t'))
		{
			size_t j = i;

			while (j < in_len && (in[j] == ' ' || in[j] == '\t'))
			{
				j++;
			}
			if (j + 1 < in_len && in[j] == '=' && in[j + 1] == '?')
			{
				i = j;
				continue;
			}
		}

		if (o + 1 >= cap)
		{
			return -1;
		}
		out[o++] = in[i++];
		last_decoded = 0;
	}

	out[o] = '\0';

	return (ssize_t)o;
}

int nntp_content_charset(const char *ctype, char *out, size_t cap)
{
	const char *p;

	for (p = ctype; *p != '\0'; p++)
	{
		if ((p == ctype || p[-1] == ';' || p[-1] == ' ' || p[-1] == '\t') &&
			ci_str_eq_n(p, "charset", 7))
		{
			p += 7;
			while (*p == ' ' || *p == '\t')
			{
				p++;
			}
			if (*p != '=')
			{
				continue;
			}
			p++;
			while (*p == ' ' || *p == '\t')
			{
				p++;
			}

			size_t n = 0;
			if (*p == '"')
			{
				p++;
				while (*p != '\0' && *p != '"' && n + 1 < cap)
				{
					out[n++] = *p++;
				}
			}
			else
			{
				while (*p != '\0' && *p != ';' && *p != ' ' && *p != '\t' && n + 1 < cap)
				{
					out[n++] = *p++;
				}
			}
			out[n] = '\0';
			return (n > 0);
		}
	}

	return 0;
}

int nntp_parse_date(const char *date, int64_t *epoch)
{
	struct tm tmv;
	const char *end;
	time_t base;
	long offset = 0;

	memset(&tmv, 0, sizeof(tmv));
	end = strptime(date, "%a, %d %b %Y %H:%M:%S", &tmv);
	if (end == NULL)
	{
		end = strptime(date, "%d %b %Y %H:%M:%S", &tmv);
	}
	if (end == NULL)
	{
		return 0;
	}

	base = timegm(&tmv);
	if (base == (time_t)-1)
	{
		return 0;
	}

	while (*end == ' ' || *end == '\t')
	{
		end++;
	}
	if ((*end == '+' || *end == '-') && isdigit((unsigned char)end[1]) &&
		isdigit((unsigned char)end[2]) && isdigit((unsigned char)end[3]) &&
		isdigit((unsigned char)end[4]))
	{
		long hh = (end[1] - '0') * 10 + (end[2] - '0');
		long mm = (end[3] - '0') * 10 + (end[4] - '0');

		offset = hh * 3600 + mm * 60;
		if (*end == '-')
		{
			offset = -offset;
		}
	}
	// "GMT" / "UT" / a missing zone are treated as UTC (offset 0)

	*epoch = (int64_t)base - offset;
	return 1;
}
