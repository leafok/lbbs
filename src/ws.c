/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * WebSocket transport (RFC 6455), server side only
 *
 * Copyright (C) 2004-2026  Leaflet <leaflet@leafok.com>
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "ws.h"
#include "log.h"
#include <ctype.h>
#include <errno.h>
#include <poll.h>
#include <arpa/inet.h>
#include <netinet/in.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <unistd.h>

enum _ws_constant_t
{
	WS_REQUEST_MAX = 8192,
	WS_HEADER_WAIT_MS = 100,
	WS_HEADER_WAIT_ROUNDS = 100, // 10 seconds
	WS_RD_BUF_SIZE = 8192,
	WS_MSG_MAX = 256 * 1024,
	WS_CTL_MAX = 125,
};

// The HTTP request and the first frames can arrive in the same read; the bytes behind the
// request header stay here for the frame parser
static unsigned char rd_buf[WS_RD_BUF_SIZE];
static size_t rd_len;

typedef struct _ws_sha1_ctx_t
{
	uint32_t h[5];
	uint64_t bytes;
	unsigned char block[64];
	size_t block_len;
} WS_SHA1_CTX;

static void ws_sha1_block(WS_SHA1_CTX *ctx, const unsigned char *p)
{
	uint32_t w[80];
	uint32_t a, b, c, d, e, t;
	int i;

	for (i = 0; i < 16; i++)
	{
		w[i] = ((uint32_t)p[i * 4] << 24) | ((uint32_t)p[i * 4 + 1] << 16) |
			   ((uint32_t)p[i * 4 + 2] << 8) | (uint32_t)p[i * 4 + 3];
	}
	for (i = 16; i < 80; i++)
	{
		t = w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16];
		w[i] = (t << 1) | (t >> 31);
	}

	a = ctx->h[0];
	b = ctx->h[1];
	c = ctx->h[2];
	d = ctx->h[3];
	e = ctx->h[4];

	for (i = 0; i < 80; i++)
	{
		uint32_t f, k;

		if (i < 20)
		{
			f = (b & c) | ((~b) & d);
			k = 0x5A827999U;
		}
		else if (i < 40)
		{
			f = b ^ c ^ d;
			k = 0x6ED9EBA1U;
		}
		else if (i < 60)
		{
			f = (b & c) | (b & d) | (c & d);
			k = 0x8F1BBCDCU;
		}
		else
		{
			f = b ^ c ^ d;
			k = 0xCA62C1D6U;
		}

		t = ((a << 5) | (a >> 27)) + f + e + k + w[i];
		e = d;
		d = c;
		c = (b << 30) | (b >> 2);
		b = a;
		a = t;
	}

	ctx->h[0] += a;
	ctx->h[1] += b;
	ctx->h[2] += c;
	ctx->h[3] += d;
	ctx->h[4] += e;
}

static void ws_sha1_init(WS_SHA1_CTX *ctx)
{
	ctx->h[0] = 0x67452301U;
	ctx->h[1] = 0xEFCDAB89U;
	ctx->h[2] = 0x98BADCFEU;
	ctx->h[3] = 0x10325476U;
	ctx->h[4] = 0xC3D2E1F0U;
	ctx->bytes = 0;
	ctx->block_len = 0;
}

static void ws_sha1_update(WS_SHA1_CTX *ctx, const void *data, size_t len)
{
	const unsigned char *p = (const unsigned char *)data;

	ctx->bytes += (uint64_t)len;

	while (len > 0)
	{
		size_t take = 64 - ctx->block_len;

		if (take > len)
		{
			take = len;
		}

		memcpy(ctx->block + ctx->block_len, p, take);
		ctx->block_len += take;
		p += take;
		len -= take;

		if (ctx->block_len == 64)
		{
			ws_sha1_block(ctx, ctx->block);
			ctx->block_len = 0;
		}
	}
}

static void ws_sha1_final(WS_SHA1_CTX *ctx, unsigned char digest[20])
{
	uint64_t bits = ctx->bytes * 8;
	unsigned char pad[72];
	size_t pad_len;
	int i;

	pad[0] = 0x80;
	memset(pad + 1, 0, sizeof(pad) - 1);
	pad_len = (ctx->block_len < 56 ? 56 - ctx->block_len : 120 - ctx->block_len);

	ws_sha1_update(ctx, pad, pad_len);

	for (i = 7; i >= 0; i--)
	{
		pad[i] = (unsigned char)(bits >> ((7 - i) * 8));
	}
	ws_sha1_update(ctx, pad, 8);

	for (i = 0; i < 5; i++)
	{
		digest[i * 4] = (unsigned char)(ctx->h[i] >> 24);
		digest[i * 4 + 1] = (unsigned char)(ctx->h[i] >> 16);
		digest[i * 4 + 2] = (unsigned char)(ctx->h[i] >> 8);
		digest[i * 4 + 3] = (unsigned char)(ctx->h[i]);
	}
}

// Base64 of a 20 byte digest is always 28 characters, without padding concerns
static void ws_base64(const unsigned char *in, size_t len, char *out)
{
	static const char alphabet[] =
		"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
	size_t i, o = 0;

	for (i = 0; i + 2 < len; i += 3)
	{
		out[o++] = alphabet[in[i] >> 2];
		out[o++] = alphabet[((in[i] & 0x03) << 4) | (in[i + 1] >> 4)];
		out[o++] = alphabet[((in[i + 1] & 0x0f) << 2) | (in[i + 2] >> 6)];
		out[o++] = alphabet[in[i + 2] & 0x3f];
	}

	if (i < len)
	{
		out[o++] = alphabet[in[i] >> 2];
		if (i + 1 < len)
		{
			out[o++] = alphabet[((in[i] & 0x03) << 4) | (in[i + 1] >> 4)];
			out[o++] = alphabet[(in[i + 1] & 0x0f) << 2];
		}
		else
		{
			out[o++] = alphabet[(in[i] & 0x03) << 4];
			out[o++] = '=';
			out[o++] = '=';
			return;
		}
		out[o++] = '=';
	}

	out[o] = '\0';
}

static void ws_accept_key(const char *key, char out[29])
{
	static const char guid[] = "258EAFA5-E914-47DA-95CA-C5AB0DC85B11";
	WS_SHA1_CTX ctx;
	unsigned char digest[20];

	ws_sha1_init(&ctx);
	ws_sha1_update(&ctx, key, strlen(key));
	ws_sha1_update(&ctx, guid, sizeof(guid) - 1);
	ws_sha1_final(&ctx, digest);
	ws_base64(digest, sizeof(digest), out);
}

static int ws_contains_ci(const char *haystack, const char *needle)
{
	size_t n = strlen(needle);

	for (const char *p = haystack; *p != '\0'; p++)
	{
		if (strncasecmp(p, needle, n) == 0)
		{
			return 1;
		}
	}

	return 0;
}

static int ws_header_value(char *req, const char *name, char *out, size_t out_len)
{
	size_t name_len = strlen(name);
	char *line = strstr(req, "\r\n");

	if (line == NULL)
	{
		return 0;
	}
	line += 2;

	while (line[0] != '\0' && strncmp(line, "\r\n", 2) != 0)
	{
		char *next = strstr(line, "\r\n");
		char *end;
		size_t vlen;

		if (next == NULL)
		{
			break;
		}

		if (strncasecmp(line, name, name_len) == 0 && line[name_len] == ':')
		{
			char *v = line + name_len + 1;

			while (*v == ' ' || *v == '\t')
			{
				v++;
			}
			end = v;
			while (end < next && *end != '\r')
			{
				end++;
			}

			vlen = (size_t)(end - v);
			if (vlen >= out_len)
			{
				vlen = out_len - 1;
			}
			memcpy(out, v, vlen);
			out[vlen] = '\0';
			return 1;
		}

		line = next + 2;
	}

	return 0;
}

static int ws_write_all(int fd, const void *buf, size_t len)
{
	const unsigned char *p = (const unsigned char *)buf;

	while (len > 0)
	{
		ssize_t n = write(fd, p, len);

		if (n > 0)
		{
			p += n;
			len -= (size_t)n;
		}
		else if (n < 0 && errno == EINTR)
		{
			continue;
		}
		else
		{
			return -1;
		}
	}

	return 0;
}

static void ws_reply_error(int fd, const char *status)
{
	char reply[128];
	int len;

	len = snprintf(reply, sizeof(reply),
				   "HTTP/1.1 %s\r\nConnection: close\r\nContent-Length: 0\r\n\r\n", status);
	if (len > 0)
	{
		(void)ws_write_all(fd, reply, (size_t)len);
	}
}

// The forwarded address is only trusted when the peer is the local proxy: the WS port is
// not public, and any client that could reach it directly could forge the header
static int ws_peer_is_local(int fd)
{
	struct sockaddr_storage ss;
	socklen_t slen = (socklen_t)sizeof(ss);

	if (getpeername(fd, (struct sockaddr *)&ss, &slen) != 0)
	{
		return 0;
	}
	if (ss.ss_family != AF_INET)
	{
		return 0;
	}

	{
		const struct sockaddr_in *sin = (const struct sockaddr_in *)&ss;

		return (ntohl(sin->sin_addr.s_addr) == INADDR_LOOPBACK);
	}
}

static int ws_parse_ip(const char *s, char *out, size_t out_len)
{
	const char *begin = s;
	const char *end = s + strlen(s);
	char tmp[INET_ADDRSTRLEN];
	size_t n;
	struct in_addr addr;

	while (*begin == ' ' || *begin == '\t')
	{
		begin++;
	}
	while (end > begin && (end[-1] == ' ' || end[-1] == '\t'))
	{
		end--;
	}

	n = (size_t)(end - begin);
	if (n == 0 || n >= sizeof(tmp) || n >= out_len)
	{
		return 0;
	}

	memcpy(tmp, begin, n);
	tmp[n] = '\0';

	if (inet_pton(AF_INET, tmp, &addr) != 1)
	{
		return 0;
	}

	memcpy(out, tmp, n + 1);

	return 1;
}

// The proxy names the visitor in X-Real-IP; X-Forwarded-For is a list the client may have
// started, so only its last entry (the one our proxy appended) means anything
static void ws_client_ip(int fd, char *req, char *out, size_t out_len)
{
	char value[256];
	char *last;

	out[0] = '\0';

	if (!ws_peer_is_local(fd))
	{
		return;
	}
	if (ws_header_value(req, "X-Real-IP", value, sizeof(value)) && ws_parse_ip(value, out, out_len))
	{
		return;
	}
	if (!ws_header_value(req, "X-Forwarded-For", value, sizeof(value)))
	{
		return;
	}

	last = strrchr(value, ',');
	if (ws_parse_ip(last != NULL ? last + 1 : value, out, out_len))
	{
		return;
	}

	out[0] = '\0';
}

int ws_handshake(int fd, char *client_ip, size_t client_ip_len)
{
	char req[WS_REQUEST_MAX];
	size_t len = 0;
	char *header_end = NULL;
	int round;
	char upgrade[64] = "";
	char connection[128] = "";
	char key[128] = "";
	char version[16] = "";
	char accept[29];
	char reply[256];
	int reply_len;

	if (client_ip != NULL && client_ip_len > 0)
	{
		client_ip[0] = '\0';
	}

	for (round = 0; round < WS_HEADER_WAIT_ROUNDS && !header_end; round++)
	{
		struct pollfd pfd;
		ssize_t n;

		pfd.fd = fd;
		pfd.events = POLLIN;
		pfd.revents = 0;

		n = poll(&pfd, 1, WS_HEADER_WAIT_MS);
		if (n < 0)
		{
			if (errno == EINTR)
			{
				continue;
			}
			log_error("ws: poll() error (%d)", errno);
			return -1;
		}
		if (n == 0)
		{
			continue;
		}
		if (pfd.revents & (POLLHUP | POLLERR | POLLNVAL))
		{
			return -1;
		}
		if (!(pfd.revents & POLLIN))
		{
			continue;
		}

		if (len >= sizeof(req) - 1)
		{
			ws_reply_error(fd, "431 Request Header Fields Too Large");
			return -1;
		}

		n = read(fd, req + len, sizeof(req) - 1 - len);
		if (n <= 0)
		{
			if (n < 0 && (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK))
			{
				continue;
			}
			return -1;
		}

		len += (size_t)n;
		req[len] = '\0';
		header_end = strstr(req, "\r\n\r\n");
	}

	if (header_end == NULL)
	{
		ws_reply_error(fd, "408 Request Timeout");
		return -1;
	}

	if (strncmp(req, "GET ", 4) != 0)
	{
		ws_reply_error(fd, "405 Method Not Allowed");
		return -1;
	}

	if (!ws_header_value(req, "Upgrade", upgrade, sizeof(upgrade)) ||
		!ws_header_value(req, "Connection", connection, sizeof(connection)) ||
		!ws_header_value(req, "Sec-WebSocket-Key", key, sizeof(key)) ||
		key[0] == '\0')
	{
		ws_reply_error(fd, "400 Bad Request");
		return -1;
	}

	if (strcasecmp(upgrade, "websocket") != 0 || !ws_contains_ci(connection, "upgrade"))
	{
		ws_reply_error(fd, "400 Bad Request");
		return -1;
	}

	// The version is optional in old clients, but a value that is neither absent nor 13 is refused
	if (ws_header_value(req, "Sec-WebSocket-Version", version, sizeof(version)) && strcmp(version, "13") != 0)
	{
		ws_reply_error(fd, "426 Upgrade Required");
		return -1;
	}

	ws_accept_key(key, accept);

	reply_len = snprintf(reply, sizeof(reply),
						 "HTTP/1.1 101 Switching Protocols\r\n"
						 "Upgrade: websocket\r\n"
						 "Connection: Upgrade\r\n"
						 "Sec-WebSocket-Accept: %s\r\n\r\n",
						 accept);
	if (reply_len <= 0 || reply_len >= (int)sizeof(reply))
	{
		return -1;
	}

	if (ws_write_all(fd, reply, (size_t)reply_len) < 0)
	{
		return -1;
	}

	// Frames that arrived in the same read as the request already belong to the frame stream
	{
		size_t header_len = (size_t)(header_end - req) + 4;

		rd_len = len - header_len;
		if (rd_len > 0)
		{
			memcpy(rd_buf, req + header_len, rd_len);
		}
	}

	if (client_ip != NULL && client_ip_len > 0)
	{
		ws_client_ip(fd, req, client_ip, client_ip_len);
	}

	return 0;
}

// ---- outbound frames ----

static unsigned char out_hdr[10];
static size_t out_hdr_len;
static size_t out_hdr_off;
static int out_in_frame;

static size_t ws_frame_header(unsigned char *hdr, int opcode, size_t len)
{
	size_t n = 2;

	hdr[0] = (unsigned char)(0x80 | (opcode & 0x0f));

	if (len < 126)
	{
		hdr[1] = (unsigned char)len;
	}
	else if (len <= 0xffff)
	{
		hdr[1] = 126;
		hdr[2] = (unsigned char)(len >> 8);
		hdr[3] = (unsigned char)(len & 0xff);
		n = 4;
	}
	else
	{
		hdr[1] = 127;
		for (int i = 0; i < 8; i++)
		{
			hdr[2 + i] = (unsigned char)((uint64_t)len >> ((7 - i) * 8));
		}
		n = 10;
	}

	return n;
}

// Control frames are queued and written only between data frames: a control frame may not
// appear inside the payload of an unfinished data frame, and the socket may take only part of
// a frame at a time
enum
{
	WS_CTL_OUT_MAX = 4 * (2 + WS_CTL_MAX),
};

static unsigned char ctl_out_buf[WS_CTL_OUT_MAX];
static size_t ctl_out_len;
static size_t ctl_out_off;

// 0 = nothing queued, 1 = bytes remain queued (not writable yet), -1 = the peer is gone
static int ws_flush_control(int fd)
{
	while (ctl_out_off < ctl_out_len)
	{
		ssize_t n = write(fd, ctl_out_buf + ctl_out_off, ctl_out_len - ctl_out_off);

		if (n > 0)
		{
			ctl_out_off += (size_t)n;
		}
		else if (n < 0 && errno == EINTR)
		{
			continue;
		}
		else if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK))
		{
			return 1;
		}
		else
		{
			return -1;
		}
	}

	ctl_out_len = 0;
	ctl_out_off = 0;

	return 0;
}

static void ws_queue_control(int fd, int opcode, const void *payload, size_t len)
{
	unsigned char frame[2 + WS_CTL_MAX];
	size_t hdr_len;
	size_t frame_len;

	if (len > WS_CTL_MAX)
	{
		return;
	}

	hdr_len = ws_frame_header(frame, opcode, len);
	memcpy(frame + hdr_len, payload, len);
	frame_len = hdr_len + len;

	if (frame_len > sizeof(ctl_out_buf) - ctl_out_len)
	{
		// A full queue means the client is not reading; the answer to this ping can wait for
		// the next one, and the close echo repeats what the client already said
		log_debug("ws: control frame dropped, %zu bytes already queued", ctl_out_len);
		return;
	}

	memcpy(ctl_out_buf + ctl_out_len, frame, frame_len);
	ctl_out_len += frame_len;

	if (!out_in_frame)
	{
		(void)ws_flush_control(fd);
	}
}

ssize_t ws_write(int fd, const void *buf, size_t len)
{
	const unsigned char *p = (const unsigned char *)buf;
	size_t sent = 0;

	if (!out_in_frame)
	{
		// A queued control frame goes first: it belongs before this data frame, not inside it
		if (ws_flush_control(fd) < 0)
		{
			return -1;
		}
		if (ctl_out_off < ctl_out_len)
		{
			return 0; // Not writable yet; the caller retries the same payload
		}

		out_hdr_len = ws_frame_header(out_hdr, 0x2, len);
		out_hdr_off = 0;
		out_in_frame = 1;
	}

	while (out_hdr_off < out_hdr_len)
	{
		ssize_t n = write(fd, out_hdr + out_hdr_off, out_hdr_len - out_hdr_off);

		if (n > 0)
		{
			out_hdr_off += (size_t)n;
		}
		else if (n < 0 && errno == EINTR)
		{
			continue;
		}
		else if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK))
		{
			return (ssize_t)sent;
		}
		else
		{
			return -1;
		}
	}

	while (sent < len)
	{
		ssize_t n = write(fd, p + sent, len - sent);

		if (n > 0)
		{
			sent += (size_t)n;
		}
		else if (n < 0 && errno == EINTR)
		{
			continue;
		}
		else if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK))
		{
			return (ssize_t)sent;
		}
		else
		{
			return -1;
		}
	}

	out_in_frame = 0;
	(void)ws_flush_control(fd);

	return (ssize_t)sent;
}

// ---- inbound frames ----

static unsigned char *msg_buf = NULL;
static size_t msg_len;
static int msg_active;
static int msg_opcode;

static unsigned char *app_buf = NULL;
static size_t app_len;
static size_t app_off;

static int pending_rows;
static int pending_cols;

static unsigned char ctl_buf[WS_CTL_MAX];
static size_t ctl_len;
static size_t frame_off; // payload bytes of the current frame already consumed

// The frame whose payload is still arriving: a frame header is consumed once, so a read that
// ends in the middle of a payload resumes there instead of reading payload bytes as a header
static int frame_open;
static unsigned long long frame_left;
static int frame_fin;
static int frame_control;
static int frame_opcode;
static unsigned char frame_mask[4];

// 1 = data read, 0 = nothing to read yet, -1 = peer gone
static int ws_fill(int fd)
{
	for (;;)
	{
		ssize_t n = read(fd, rd_buf + rd_len, sizeof(rd_buf) - rd_len);

		if (n > 0)
		{
			rd_len += (size_t)n;
			return 1;
		}
		if (n == 0)
		{
			errno = ECONNRESET;
			return -1;
		}
		if (errno == EINTR)
		{
			continue;
		}
		if (errno == EAGAIN || errno == EWOULDBLOCK)
		{
			return 0;
		}
		return -1;
	}
}

static void ws_rd_consume(size_t n)
{
	if (n >= rd_len)
	{
		rd_len = 0;
		return;
	}

	memmove(rd_buf, rd_buf + n, rd_len - n);
	rd_len -= n;
}

static int ws_parse_resize(const unsigned char *s, size_t n, int *cols, int *rows)
{
	size_t i = 7;
	long a = 0, b = 0;
	int digits = 0;

	if (n <= 7 || strncmp((const char *)s, "resize:", 7) != 0)
	{
		return 0;
	}

	while (i < n && isdigit(s[i]))
	{
		a = a * 10 + (s[i] - '0');
		i++;
		digits++;
		if (a > 10000)
		{
			return 0;
		}
	}
	if (!digits || i >= n || (s[i] != 'x' && s[i] != ','))
	{
		return 0;
	}

	i++;
	digits = 0;
	while (i < n && isdigit(s[i]))
	{
		b = b * 10 + (s[i] - '0');
		i++;
		digits++;
		if (b > 10000)
		{
			return 0;
		}
	}
	if (!digits || i != n)
	{
		return 0;
	}

	*cols = (int)a;
	*rows = (int)b;

	return 1;
}

// Parse frames as far as the buffered bytes allow. The state of a frame whose payload is still
// arriving survives a return of 0: its header is consumed once and the next call resumes at the
// payload, instead of reading payload bytes as a new header.
// 1 = a data message is ready in app_buf, 0 = need more bytes, -1 = peer gone or protocol error
static int ws_parse(int fd)
{
	for (;;)
	{
		if (!frame_open)
		{
			unsigned char opcode;
			int fin;
			unsigned long long left;
			unsigned char mask[4];
			size_t need;

			if (rd_len < 2)
			{
				int r = ws_fill(fd);

				if (r <= 0)
				{
					return r;
				}
				continue;
			}

			fin = (rd_buf[0] & 0x80) ? 1 : 0;
			opcode = rd_buf[0] & 0x0f;

			if (rd_buf[0] & 0x70) // RSV1-3, with no extension negotiated
			{
				log_error("ws: reserved frame bit set");
				errno = ECONNRESET;
				return -1;
			}

			if (!(rd_buf[1] & 0x80))
			{
				// A client frame must be masked
				log_error("ws: unmasked client frame");
				errno = ECONNRESET;
				return -1;
			}

			left = rd_buf[1] & 0x7f;
			need = 2;

			if (left == 126)
			{
				if (rd_len < 4)
				{
					int r = ws_fill(fd);
					if (r <= 0)
					{
						return r;
					}
					continue;
				}
				left = ((unsigned long long)rd_buf[2] << 8) | rd_buf[3];
				need = 4;
			}
			else if (left == 127)
			{
				if (rd_len < 10)
				{
					int r = ws_fill(fd);
					if (r <= 0)
					{
						return r;
					}
					continue;
				}
				left = 0;
				for (int i = 0; i < 8; i++)
				{
					left = (left << 8) | rd_buf[2 + i];
				}
				if (left & 0x8000000000000000ULL) // RFC 6455: the high bit must be 0
				{
					log_error("ws: frame length with its high bit set");
					errno = ECONNRESET;
					return -1;
				}
				need = 10;
			}

			if (rd_len < need + 4)
			{
				int r = ws_fill(fd);
				if (r <= 0)
				{
					return r;
				}
				continue;
			}

			memcpy(mask, rd_buf + need, 4);
			ws_rd_consume(need + 4);

			if (opcode >= 0x8)
			{
				// Control frames are short and never fragmented
				if (!fin)
				{
					log_error("ws: fragmented control frame");
					errno = ECONNRESET;
					return -1;
				}
				if (left > WS_CTL_MAX)
				{
					log_error("ws: oversized control frame (%llu)", left);
					errno = ECONNRESET;
					return -1;
				}
				ctl_len = 0;
			}
			else
			{
				if (opcode != 0x0 && opcode != 0x1 && opcode != 0x2)
				{
					log_error("ws: unsupported opcode %d", (int)opcode);
					errno = ECONNRESET;
					return -1;
				}

				if (opcode != 0x0)
				{
					if (msg_active)
					{
						log_error("ws: new message inside a fragmented one");
						errno = ECONNRESET;
						return -1;
					}
					if (msg_buf == NULL)
					{
						msg_buf = malloc(WS_MSG_MAX);
						if (msg_buf == NULL)
						{
							log_error("ws: malloc(%d) error", WS_MSG_MAX);
							errno = ENOMEM;
							return -1;
						}
					}
					msg_active = 1;
					msg_opcode = (int)opcode;
					msg_len = 0;
				}
				else if (!msg_active)
				{
					log_error("ws: continuation without a message");
					errno = ECONNRESET;
					return -1;
				}
			}

			frame_opcode = (int)opcode;
			frame_control = (opcode >= 0x8);
			frame_fin = fin;
			frame_left = left;
			memcpy(frame_mask, mask, 4);
			frame_off = 0;
			frame_open = 1;
		}

		while (frame_left > 0)
		{
			size_t take = rd_len < frame_left ? rd_len : (size_t)frame_left;

			if (take == 0)
			{
				int r = ws_fill(fd);

				if (r < 0)
				{
					frame_open = 0;
					frame_left = 0;
					msg_active = 0;
					return -1;
				}
				if (r == 0)
				{
					return 0;
				}
				continue;
			}

			if (frame_control)
			{
				for (size_t i = 0; i < take; i++)
				{
					ctl_buf[ctl_len + i] = (unsigned char)(rd_buf[i] ^ frame_mask[(frame_off + i) & 0x03]);
				}
				ctl_len += take;
			}
			else
			{
				if (msg_len + take > WS_MSG_MAX)
				{
					log_error("ws: message larger than %d bytes", WS_MSG_MAX);
					frame_open = 0;
					frame_left = 0;
					msg_active = 0;
					errno = ECONNRESET;
					return -1;
				}

				for (size_t i = 0; i < take; i++)
				{
					msg_buf[msg_len + i] = (unsigned char)(rd_buf[i] ^ frame_mask[(frame_off + i) & 0x03]);
				}
				msg_len += take;
			}

			frame_off += take;
			frame_left -= take;
			ws_rd_consume(take);
		}

		frame_open = 0;

		if (frame_control)
		{
			if (frame_opcode == 0x8) // close
			{
				ws_queue_control(fd, 0x8, ctl_buf, ctl_len);
				errno = ECONNRESET;
				return -1;
			}
			if (frame_opcode == 0x9) // ping
			{
				ws_queue_control(fd, 0xa, ctl_buf, ctl_len);
			}
			// 0xa (pong) and unknown control frames are ignored
			continue;
		}

		if (!frame_fin)
		{
			continue;
		}

		msg_active = 0;

		if (msg_opcode == 0x1 && ws_parse_resize(msg_buf, msg_len, &pending_cols, &pending_rows))
		{
			continue;
		}

		app_buf = msg_buf;
		app_len = msg_len;
		app_off = 0;

		if (app_len == 0)
		{
			continue;
		}

		return 1;
	}
}

ssize_t ws_read(int fd, void *buf, size_t len)
{
	for (;;)
	{
		if (app_off < app_len)
		{
			size_t n = len < (app_len - app_off) ? len : (app_len - app_off);

			memcpy(buf, app_buf + app_off, n);
			app_off += n;

			if (app_off >= app_len)
			{
				app_len = 0;
				app_off = 0;
				app_buf = NULL;
			}

			return (ssize_t)n;
		}

		{
			int r = ws_parse(fd);

			if (r < 0)
			{
				return -1;
			}
			if (r == 0)
			{
				return 0;
			}
		}
	}
}

void ws_reset(void)
{
	rd_len = 0;
	app_buf = NULL;
	app_len = 0;
	app_off = 0;
	msg_active = 0;
	msg_len = 0;
	frame_off = 0;
	frame_open = 0;
	frame_left = 0;
	frame_fin = 0;
	frame_control = 0;
	frame_opcode = 0;
	memset(frame_mask, 0, sizeof(frame_mask));
	pending_rows = 0;
	pending_cols = 0;
	ctl_out_len = 0;
	ctl_out_off = 0;
	out_hdr_len = 0;
	out_hdr_off = 0;
	out_in_frame = 0;
}

int ws_read_pending(void)
{
	return (app_off < app_len);
}

int ws_take_resize(int *rows, int *cols)
{
	if (pending_rows <= 0 || pending_cols <= 0)
	{
		return 0;
	}

	*rows = pending_rows;
	*cols = pending_cols;
	pending_rows = 0;
	pending_cols = 0;

	return 1;
}
