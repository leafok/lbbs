/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * base64
 *   - encode/decode shared by the WebSocket handshake and RFC 2047
 *
 * Copyright (C) 2004-2005, 2025-2026  Ling YE <leaflet@leafok.com>
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "base64.h"

static const char b64_alphabet[] =
	"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

static int b64_value(int c)
{
	if (c >= 'A' && c <= 'Z')
	{
		return c - 'A';
	}
	if (c >= 'a' && c <= 'z')
	{
		return c - 'a' + 26;
	}
	if (c >= '0' && c <= '9')
	{
		return c - '0' + 52;
	}
	if (c == '+')
	{
		return 62;
	}
	if (c == '/')
	{
		return 63;
	}
	return -1;
}

size_t base64_encode(const unsigned char *in, size_t len, char *out, size_t cap)
{
	size_t need = ((len + 2) / 3) * 4;
	size_t i;
	size_t o = 0;

	if (need + 1 > cap)
	{
		return (size_t)-1;
	}

	for (i = 0; i + 2 < len; i += 3)
	{
		out[o++] = b64_alphabet[in[i] >> 2];
		out[o++] = b64_alphabet[((in[i] & 0x03) << 4) | (in[i + 1] >> 4)];
		out[o++] = b64_alphabet[((in[i + 1] & 0x0f) << 2) | (in[i + 2] >> 6)];
		out[o++] = b64_alphabet[in[i + 2] & 0x3f];
	}

	if (i < len)
	{
		out[o++] = b64_alphabet[in[i] >> 2];
		if (i + 1 < len)
		{
			out[o++] = b64_alphabet[((in[i] & 0x03) << 4) | (in[i + 1] >> 4)];
			out[o++] = b64_alphabet[(in[i + 1] & 0x0f) << 2];
			out[o++] = '=';
		}
		else
		{
			out[o++] = b64_alphabet[(in[i] & 0x03) << 4];
			out[o++] = '=';
			out[o++] = '=';
		}
	}

	out[o] = '\0';
	return o;
}

ssize_t base64_decode(const char *in, size_t len, unsigned char *out, size_t cap)
{
	int quad[4];
	int qn = 0;
	size_t o = 0;

	for (size_t i = 0; i < len; i++)
	{
		int v;

		if (in[i] == ' ' || in[i] == '\t' || in[i] == '\r' || in[i] == '\n')
		{
			continue;
		}
		if (in[i] == '=')
		{
			break;
		}
		v = b64_value((unsigned char)in[i]);
		if (v < 0)
		{
			return -1;
		}
		quad[qn++] = v;
		if (qn == 4)
		{
			if (o + 3 > cap)
			{
				return -1;
			}
			out[o++] = (unsigned char)((quad[0] << 2) | (quad[1] >> 4));
			out[o++] = (unsigned char)(((quad[1] & 0x0f) << 4) | (quad[2] >> 2));
			out[o++] = (unsigned char)(((quad[2] & 0x03) << 6) | quad[3]);
			qn = 0;
		}
	}

	if (qn == 2)
	{
		if (o + 1 > cap)
		{
			return -1;
		}
		out[o++] = (unsigned char)((quad[0] << 2) | (quad[1] >> 4));
	}
	else if (qn == 3)
	{
		if (o + 2 > cap)
		{
			return -1;
		}
		out[o++] = (unsigned char)((quad[0] << 2) | (quad[1] >> 4));
		out[o++] = (unsigned char)(((quad[1] & 0x0f) << 4) | (quad[2] >> 2));
	}
	else if (qn == 1)
	{
		return -1;
	}

	return (ssize_t)o;
}
