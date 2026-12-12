/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * test_ws
 *   - tester for the WebSocket handshake and frame codec
 *
 * Copyright (C) 2004-2026  Leaflet <leaflet@leafok.com>
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "log.h"
#include "ws.h"
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

static int failed_checks = 0;

#define CHECK(cond, msg)                       \
	do                                         \
	{                                          \
		if (!(cond))                           \
		{                                      \
			printf("FAIL: %s\n", (msg));       \
			failed_checks++;                   \
		}                                      \
	} while (0)

// Build a masked client frame in buf and return its length
static size_t build_frame(unsigned char *buf, int fin, int opcode, int masked,
						  const unsigned char *payload, size_t len)
{
	unsigned char mask[4] = {0x11, 0x22, 0x33, 0x44};
	size_t o = 0;

	buf[o++] = (unsigned char)((fin ? 0x80 : 0x00) | (opcode & 0x0f));
	if (len < 126)
	{
		buf[o++] = (unsigned char)((masked ? 0x80 : 0x00) | (unsigned char)len);
	}
	else
	{
		buf[o++] = (unsigned char)((masked ? 0x80 : 0x00) | 126);
		buf[o++] = (unsigned char)(len >> 8);
		buf[o++] = (unsigned char)(len & 0xff);
	}

	if (masked)
	{
		memcpy(buf + o, mask, sizeof(mask));
		o += sizeof(mask);
	}

	for (size_t i = 0; i < len; i++)
	{
		buf[o + i] = (unsigned char)(payload[i] ^ (masked ? mask[i & 0x03] : 0));
	}

	return o + len;
}

// A real loopback pair, so the handshake sees an AF_INET peer the way the proxy does
static int tcp_pair(int sv[2])
{
	struct sockaddr_in sin;
	socklen_t slen = (socklen_t)sizeof(sin);
	int srv;

	memset(&sin, 0, sizeof(sin));
	sin.sin_family = AF_INET;
	sin.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
	sin.sin_port = 0;

	srv = socket(AF_INET, SOCK_STREAM, 0);
	if (srv < 0)
	{
		return -1;
	}
	if (bind(srv, (struct sockaddr *)&sin, sizeof(sin)) < 0 ||
		listen(srv, 1) < 0 ||
		getsockname(srv, (struct sockaddr *)&sin, &slen) < 0)
	{
		close(srv);
		return -1;
	}

	sv[1] = socket(AF_INET, SOCK_STREAM, 0);
	if (sv[1] < 0)
	{
		close(srv);
		return -1;
	}
	if (connect(sv[1], (struct sockaddr *)&sin, slen) < 0)
	{
		close(sv[1]);
		close(srv);
		return -1;
	}

	sv[0] = accept(srv, NULL, NULL);
	if (sv[0] < 0)
	{
		close(sv[1]);
		close(srv);
		return -1;
	}
	close(srv);

	return 0;
}

static void set_nonblock(int fd)
{
	int fl = fcntl(fd, F_GETFL, 0);

	if (fl != -1)
	{
		(void)fcntl(fd, F_SETFL, fl | O_NONBLOCK);
	}
}

static int read_exact(int fd, void *buf, size_t len)
{
	size_t got = 0;

	while (got < len)
	{
		ssize_t n = read(fd, (unsigned char *)buf + got, len - got);

		if (n <= 0)
		{
			return -1;
		}
		got += (size_t)n;
	}

	return (int)got;
}

static int read_reply(int fd, char *buf, size_t len)
{
	ssize_t n = read(fd, buf, len - 1);

	if (n <= 0)
	{
		return -1;
	}

	buf[n] = '\0';
	return (int)n;
}

static void test_handshake(void)
{
	int sv[2];
	char request[] =
		"GET /wss HTTP/1.1\r\n"
		"Host: bbs.example.com\r\n"
		"Upgrade: websocket\r\n"
		"Connection: keep-alive, Upgrade\r\n"
		"Sec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\n"
		"Sec-WebSocket-Version: 13\r\n"
		"X-Real-IP: 203.0.113.9\r\n"
		"\r\n";
	char reply[1024];
	int ret;

	printf("Test #1: handshake\n");

	if (socketpair(AF_UNIX, SOCK_STREAM, 0, sv) < 0)
	{
		printf("FAIL: socketpair() error (%d)\n", errno);
		failed_checks++;
		return;
	}

	(void)write(sv[1], request, sizeof(request) - 1);
	{
		char ip[32] = "x";

		ret = ws_handshake(sv[0], ip, sizeof(ip));
		CHECK(ret == 0, "a valid upgrade request must be accepted");
		CHECK(ip[0] == '\0', "a header from a non-local peer is ignored");
	}
	ret = read_reply(sv[1], reply, sizeof(reply));
	CHECK(ret > 0, "the handshake must answer");
	CHECK(strstr(reply, "101 Switching Protocols") != NULL, "the answer must be 101");
	CHECK(strstr(reply, "Sec-WebSocket-Accept: s3pPLMBiTxaQ9kYGzzhZRbK+xOo=") != NULL,
		  "the accept key must match RFC 6455's example");
	close(sv[0]);
	close(sv[1]);

	if (socketpair(AF_UNIX, SOCK_STREAM, 0, sv) < 0)
	{
		printf("FAIL: socketpair() error (%d)\n", errno);
		failed_checks++;
		return;
	}

	{
		static const char plain[] = "GET /wss HTTP/1.1\r\nHost: x\r\n\r\n";

		(void)write(sv[1], plain, sizeof(plain) - 1);
	}
	{
		char ip[32] = "";

		ret = ws_handshake(sv[0], ip, sizeof(ip));
		CHECK(ret == -1, "a plain GET without Upgrade must be refused");
	}
	ret = read_reply(sv[1], reply, sizeof(reply));
	CHECK(ret > 0 && strstr(reply, "400 Bad Request") != NULL, "the refusal must be a 400");
	close(sv[0]);
	close(sv[1]);

	if (socketpair(AF_UNIX, SOCK_STREAM, 0, sv) < 0)
	{
		printf("FAIL: socketpair() error (%d)\n", errno);
		failed_checks++;
		return;
	}

	{
		static const char old_version[] =
			"GET /wss HTTP/1.1\r\n"
			"Upgrade: websocket\r\n"
			"Connection: Upgrade\r\n"
			"Sec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\n"
			"Sec-WebSocket-Version: 8\r\n"
			"\r\n";

		(void)write(sv[1], old_version, sizeof(old_version) - 1);
	}
	{
		char ip[32] = "";

		ret = ws_handshake(sv[0], ip, sizeof(ip));
		CHECK(ret == -1, "a version other than 13 must be refused");
	}
	ret = read_reply(sv[1], reply, sizeof(reply));
	CHECK(ret > 0 && strstr(reply, "426 Upgrade Required") != NULL, "the version refusal must be a 426");
	close(sv[0]);
	close(sv[1]);
}

static void test_write(void)
{
	int sv[2];
	unsigned char raw[512];
	unsigned char big[200];
	int ret;

	printf("Test #2: server frames\n");

	memset(big, 'a', sizeof(big));

	ws_reset();

	if (socketpair(AF_UNIX, SOCK_STREAM, 0, sv) < 0)
	{
		printf("FAIL: socketpair() error (%d)\n", errno);
		failed_checks++;
		return;
	}

	ret = (int)ws_write(sv[0], "hello", 5);
	CHECK(ret == 5, "ws_write must report the payload length");
	ret = read_exact(sv[1], raw, 7);
	CHECK(ret == 7 && raw[0] == 0x82 && raw[1] == 0x05, "a short binary frame header");
	CHECK(memcmp(raw + 2, "hello", 5) == 0, "the payload must follow the header");

	ret = (int)ws_write(sv[0], big, sizeof(big));
	CHECK(ret == (int)sizeof(big), "a long payload must be reported whole");
	ret = read_exact(sv[1], raw, sizeof(big) + 4);
	CHECK(ret == (int)sizeof(big) + 4, "a 200 byte frame needs an extended length");
	CHECK(raw[0] == 0x82 && raw[1] == 0x7e && raw[2] == 0x00 && raw[3] == (unsigned char)sizeof(big),
		  "the 16 bit length must be big-endian");
	CHECK(memcmp(raw + 4, big, sizeof(big)) == 0, "the long payload must arrive intact");

	close(sv[0]);
	close(sv[1]);
}

static void test_read(void)
{
	int sv[2];
	unsigned char frame[512];
	unsigned char buf[64];
	size_t len;
	ssize_t ret;
	int rows = 0, cols = 0;

	printf("Test #3: client frames\n");

	// The session's stdin is nonblocking; ws_read waits by returning 0

	ws_reset();

	if (socketpair(AF_UNIX, SOCK_STREAM, 0, sv) < 0)
	{
		printf("FAIL: socketpair() error (%d)\n", errno);
		failed_checks++;
		return;
	}
	set_nonblock(sv[0]);

	len = build_frame(frame, 1, 0x2, 1, (const unsigned char *)"ab", 2);
	(void)write(sv[1], frame, len);
	ret = ws_read(sv[0], buf, 1);
	CHECK(ret == 1 && buf[0] == 'a', "a short read returns the head of the message");
	CHECK(ws_read_pending() != 0, "the rest of the message is still pending");
	ret = ws_read(sv[0], buf, 1);
	CHECK(ret == 1 && buf[0] == 'b', "the pending tail follows without new socket data");
	CHECK(ws_read_pending() == 0, "the message is drained");
	close(sv[0]);
	close(sv[1]);

	ws_reset();

	if (socketpair(AF_UNIX, SOCK_STREAM, 0, sv) < 0)
	{
		printf("FAIL: socketpair() error (%d)\n", errno);
		failed_checks++;
		return;
	}
	set_nonblock(sv[0]);

	len = build_frame(frame, 0, 0x1, 1, (const unsigned char *)"res", 3);
	(void)write(sv[1], frame, len);
	len = build_frame(frame, 1, 0x0, 1, (const unsigned char *)"ize:100x30", 10);
	(void)write(sv[1], frame, len);
	ret = ws_read(sv[0], buf, sizeof(buf));
	CHECK(ret == 0, "a resize control message is not keystrokes");
	CHECK(ws_take_resize(&rows, &cols) == 1 && rows == 30 && cols == 100,
		  "the fragmented resize must be applied");
	CHECK(ws_take_resize(&rows, &cols) == 0, "a resize is consumed once");
	close(sv[0]);
	close(sv[1]);

	ws_reset();

	if (socketpair(AF_UNIX, SOCK_STREAM, 0, sv) < 0)
	{
		printf("FAIL: socketpair() error (%d)\n", errno);
		failed_checks++;
		return;
	}
	set_nonblock(sv[0]);

	len = build_frame(frame, 1, 0x2, 0, (const unsigned char *)"x", 1);
	(void)write(sv[1], frame, len);
	ret = ws_read(sv[0], buf, sizeof(buf));
	CHECK(ret == -1, "an unmasked client frame is a protocol error");
	close(sv[0]);
	close(sv[1]);

	ws_reset();

	if (socketpair(AF_UNIX, SOCK_STREAM, 0, sv) < 0)
	{
		printf("FAIL: socketpair() error (%d)\n", errno);
		failed_checks++;
		return;
	}
	set_nonblock(sv[0]);

	len = build_frame(frame, 1, 0x9, 1, (const unsigned char *)"hi", 2);
	(void)write(sv[1], frame, len);
	ret = ws_read(sv[0], buf, sizeof(buf));
	CHECK(ret == 0, "a ping carries no keystrokes");
	ret = read_exact(sv[1], buf, 4);
	CHECK(ret == 4 && buf[0] == 0x8a && buf[1] == 0x02 && memcmp(buf + 2, "hi", 2) == 0,
		  "a ping must be answered with the same payload");
	close(sv[0]);
	close(sv[1]);
}

static void handshake_with_header(const char *extra, const char *expect, const char *what)
{
	int sv[2];
	char request[1024];
	char ip[32];
	int ret;

	if (tcp_pair(sv) < 0)
	{
		printf("FAIL: tcp_pair() error (%d)\n", errno);
		failed_checks++;
		return;
	}

	snprintf(request, sizeof(request),
			 "GET /wss HTTP/1.1\r\n"
			 "Host: bbs.example.com\r\n"
			 "Upgrade: websocket\r\n"
			 "Connection: Upgrade\r\n"
			 "Sec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\n"
			 "Sec-WebSocket-Version: 13\r\n"
			 "%s"
			 "\r\n",
			 extra);

	(void)write(sv[1], request, strlen(request));
	ret = ws_handshake(sv[0], ip, sizeof(ip));
	CHECK(ret == 0, what);
	CHECK(strcmp(ip, expect) == 0, what);

	close(sv[0]);
	close(sv[1]);
}

static void test_forwarded_ip(void)
{
	printf("Test #4: forwarded visitor address\n");

	handshake_with_header("X-Real-IP: 203.0.113.9\r\n", "203.0.113.9",
						  "X-Real-IP names the visitor");
	handshake_with_header("X-Real-IP:   203.0.113.9  \r\n", "203.0.113.9",
						  "surrounding blanks are trimmed");
	handshake_with_header("X-Forwarded-For: 198.51.100.7, 198.51.100.9\r\n", "198.51.100.9",
						  "the last X-Forwarded-For entry is the proxy's own");
	handshake_with_header("X-Real-IP: 203.0.113.9\r\nX-Forwarded-For: 198.51.100.7\r\n", "203.0.113.9",
						  "X-Real-IP wins over the list");
	handshake_with_header("X-Real-IP: not-an-address\r\n", "",
						  "an invalid address is ignored");
	handshake_with_header("", "", "no header leaves the address empty");
}

int main(void)
{
	printf("Testing WebSocket transport ...\n");

	if (log_begin("~test_ws.log", "~test_ws_error.log") < 0)
	{
		printf("Open log error\n");
		return -1;
	}
	log_common_redir(STDOUT_FILENO);
	log_error_redir(STDERR_FILENO);

	test_handshake();
	test_write();
	test_read();
	test_forwarded_ip();

	log_end();

	printf("%d check(s) failed\n", failed_checks);

	return (failed_checks == 0 ? 0 : -1);
}
