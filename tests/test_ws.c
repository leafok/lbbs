/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * test_ws
 *   - tester for the WebSocket handshake and frame codec
 *
 * Copyright (C) 2004-2005, 2025-2026  Ling YE <leaflet@leafok.com>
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
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/wait.h>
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
		struct pollfd pfd;
		ssize_t n;

		pfd.fd = fd;
		pfd.events = POLLIN;
		pfd.revents = 0;
		if (poll(&pfd, 1, 2000) <= 0)
		{
			return -1;
		}

		n = read(fd, (unsigned char *)buf + got, len - got);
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

// A tester write that reports a short or failed write instead of dropping the result: with the
// fortified headers an ignored write result is a compile error
static void send_all(int fd, const void *buf, size_t len)
{
	const unsigned char *p = (const unsigned char *)buf;
	size_t sent = 0;

	while (sent < len)
	{
		ssize_t n = write(fd, p + sent, len - sent);

		if (n <= 0)
		{
			printf("FAIL: write() error (%d)\n", errno);
			failed_checks++;
			return;
		}
		sent += (size_t)n;
	}
}

static void send_draining(int tx_fd, int rx_fd, const unsigned char *buf, size_t len,
						  unsigned char *rxbuf, size_t rxbuf_len)
{
	size_t sent = 0;

	while (sent < len)
	{
		ssize_t n = write(tx_fd, buf + sent, len - sent);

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
			(void)ws_read(rx_fd, rxbuf, rxbuf_len);
		}
		else
		{
			break;
		}
	}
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

	send_all(sv[1], request, sizeof(request) - 1);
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

		send_all(sv[1], plain, sizeof(plain) - 1);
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

		send_all(sv[1], old_version, sizeof(old_version) - 1);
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
	send_all(sv[1], frame, len);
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
	send_all(sv[1], frame, len);
	len = build_frame(frame, 1, 0x0, 1, (const unsigned char *)"ize:100x30", 10);
	send_all(sv[1], frame, len);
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
	send_all(sv[1], frame, len);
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
	send_all(sv[1], frame, len);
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

	send_all(sv[1], request, strlen(request));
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
	handshake_with_header("X-Real-IP: not-an-address\r\nX-Forwarded-For: 198.51.100.9\r\n",
						  "198.51.100.9", "an invalid X-Real-IP falls back to X-Forwarded-For");
	handshake_with_header("X-Real-IP:   \r\nX-Forwarded-For: 198.51.100.9\r\n",
						  "198.51.100.9", "an empty X-Real-IP falls back to X-Forwarded-For");
	handshake_with_header("X-Forwarded-For: 198.51.100.7, not-an-address\r\n", "",
						  "an invalid last X-Forwarded-For entry leaves the address empty");
	handshake_with_header("X-Forwarded-For: 198.51.100.9\r\n", "198.51.100.9",
						  "a single X-Forwarded-For entry is used");
	handshake_with_header("X-Real-IP: 203.0.113.999\r\n", "",
						  "an out of range address is ignored");
	handshake_with_header("", "", "no header leaves the address empty");
}


// A frame whose payload spans two reads must resume the same frame: its header is consumed once
static void test_split_frames(void)
{
	int sv[2];
	unsigned char frame[64];
	unsigned char buf[64];
	size_t len;
	ssize_t ret;

	printf("Test #5: frames split across reads\n");

	ws_reset();
	if (socketpair(AF_UNIX, SOCK_STREAM, 0, sv) < 0)
	{
		printf("FAIL: socketpair() error (%d)\n", errno);
		failed_checks++;
		return;
	}
	set_nonblock(sv[0]);

	len = build_frame(frame, 1, 0x2, 1, (const unsigned char *)"0123456789", 10);
	send_all(sv[1], frame, 6 + 3);
	ret = ws_read(sv[0], buf, sizeof(buf));
	CHECK(ret == 0, "a partially arrived frame is not a message yet");
	send_all(sv[1], frame + 6 + 3, len - (6 + 3));
	ret = ws_read(sv[0], buf, sizeof(buf));
	CHECK(ret == 10 && memcmp(buf, "0123456789", 10) == 0,
		  "the rest of the payload resumes the same frame");
	close(sv[0]);
	close(sv[1]);

	// The same for a control frame
	ws_reset();
	if (socketpair(AF_UNIX, SOCK_STREAM, 0, sv) < 0)
	{
		printf("FAIL: socketpair() error (%d)\n", errno);
		failed_checks++;
		return;
	}
	set_nonblock(sv[0]);

	len = build_frame(frame, 1, 0x9, 1, (const unsigned char *)"hi", 2);
	send_all(sv[1], frame, len - 1);
	ret = ws_read(sv[0], buf, sizeof(buf));
	CHECK(ret == 0, "a partially arrived ping waits for its payload");
	send_all(sv[1], frame + len - 1, 1);
	ret = ws_read(sv[0], buf, sizeof(buf));
	CHECK(ret == 0, "the completed ping carries no keystrokes");
	ret = read_exact(sv[1], buf, 4);
	CHECK(ret == 4 && buf[0] == 0x8a && buf[1] == 0x02 && memcmp(buf + 2, "hi", 2) == 0,
		  "the split ping is answered with the same payload");
	close(sv[0]);
	close(sv[1]);
}

static void drain_peer(int fd, unsigned char *buf, size_t *len, size_t cap)
{
	ssize_t k;

	while (*len < cap && (k = read(fd, buf + *len, cap - *len)) > 0)
	{
		*len += (size_t)k;
	}
}

// A control frame may not be written inside the payload of an unfinished data frame
static void test_control_order(void)
{
	int sv[2];
	int small = 4096;
	static unsigned char big[60000];
	static unsigned char got[400000];
	unsigned char frame[32];
	unsigned char buf[64];
	size_t got_len = 0;
	size_t pad_len = 0;
	size_t off;
	size_t i;
	ssize_t ret;
	int pong_at = -1;

	printf("Test #6: control frames wait for an open data frame\n");

	ws_reset();
	memset(big, 'A', sizeof(big));

	if (socketpair(AF_UNIX, SOCK_STREAM, 0, sv) < 0)
	{
		printf("FAIL: socketpair() error (%d)\n", errno);
		failed_checks++;
		return;
	}
	(void)setsockopt(sv[0], SOL_SOCKET, SO_SNDBUF, &small, sizeof(small));
	(void)setsockopt(sv[1], SOL_SOCKET, SO_RCVBUF, &small, sizeof(small));
	set_nonblock(sv[0]);
	set_nonblock(sv[1]);

	// Cygwin reports SO_SNDBUF back but still buffers far more than that on a socketpair, so
	// fill the transport by hand: only a full socket makes the frame stay unfinished everywhere
	{
		unsigned char pad[4096];
		ssize_t n;

		memset(pad, 'A', sizeof(pad));
		while ((n = write(sv[0], pad, sizeof(pad))) > 0)
		{
			pad_len += (size_t)n;
		}
		CHECK(n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK), "the transport buffer is full");
	}

	ret = ws_write(sv[0], big, sizeof(big));
	CHECK(ret >= 0 && (size_t)ret < sizeof(big), "the socket takes only part of the data frame");
	if (ret < 0)
	{
		close(sv[0]);
		close(sv[1]);
		return;
	}
	off = (size_t)ret;

	// Everything the socket took so far reaches the peer before the ping
	drain_peer(sv[1], got, &got_len, sizeof(got));

	(void)build_frame(frame, 1, 0x9, 1, (const unsigned char *)"hi", 2);
	send_all(sv[1], frame, 8);
	ret = ws_read(sv[0], buf, sizeof(buf));
	CHECK(ret == 0, "the ping is consumed while the data frame is open");

	{
		size_t before = got_len;

		drain_peer(sv[1], got, &got_len, sizeof(got));
		CHECK(got_len == before, "no control frame is written inside the open data frame");
	}

	// Finish the data frame, giving the socket room as the peer drains
	while (off < sizeof(big))
	{
		drain_peer(sv[1], got, &got_len, sizeof(got));

		ret = ws_write(sv[0], big + off, sizeof(big) - off);
		CHECK(ret > 0, "the rest of the frame is accepted as the peer drains");
		if (ret <= 0)
		{
			break;
		}
		off += (size_t)ret;
	}

	// A last call flushes whatever control bytes were still queued; the completed frame may
	// have filled the transport, so the peer drains once before the flush is tried again
	drain_peer(sv[1], got, &got_len, sizeof(got));
	(void)ws_write(sv[0], "Z", 1);
	drain_peer(sv[1], got, &got_len, sizeof(got));

	for (i = 4; i + 3 < got_len; i++)
	{
		if (got[i] == 0x8a && got[i + 1] == 0x02 && got[i + 2] == 'h' && got[i + 3] == 'i')
		{
			pong_at = (int)i;
			break;
		}
	}
	CHECK(got_len >= pad_len + 4 + sizeof(big), "the whole data frame reached the peer");
	CHECK(pong_at >= (int)(pad_len + 4 + sizeof(big)), "the pong follows the completed data frame");

	close(sv[0]);
	close(sv[1]);
}

static void expect_protocol_error(const char *what, const unsigned char *frame, size_t len)
{
	int sv[2];
	unsigned char buf[64];
	ssize_t ret;

	ws_reset();
	if (socketpair(AF_UNIX, SOCK_STREAM, 0, sv) < 0)
	{
		printf("FAIL: socketpair() error (%d)\n", errno);
		failed_checks++;
		return;
	}
	set_nonblock(sv[0]);
	send_all(sv[1], frame, len);
	ret = ws_read(sv[0], buf, sizeof(buf));
	CHECK(ret == -1, what);
	close(sv[0]);
	close(sv[1]);
}

static void test_protocol_errors(void)
{
	unsigned char frame[32];
	static const unsigned char mask[4] = {1, 2, 3, 4};

	printf("Test #7: protocol errors\n");

	frame[0] = 0xc2; // FIN + RSV1 + binary
	frame[1] = 0x80;
	memcpy(frame + 2, mask, 4);
	expect_protocol_error("RSV without an extension is a protocol error", frame, 6);

	frame[0] = 0x09; // ping with FIN cleared
	frame[1] = 0x80;
	memcpy(frame + 2, mask, 4);
	expect_protocol_error("a fragmented control frame is a protocol error", frame, 6);

	frame[0] = 0x89; // ping with a 16-bit length of 200
	frame[1] = 0x80 | 126;
	frame[2] = 0;
	frame[3] = 200;
	memcpy(frame + 4, mask, 4);
	expect_protocol_error("an oversized control frame is a protocol error", frame, 8);

	frame[0] = 0x82; // binary with a 64-bit length whose high bit is set
	frame[1] = 0x80 | 127;
	memset(frame + 2, 0, 8);
	frame[2] = 0x80;
	memcpy(frame + 10, mask, 4);
	expect_protocol_error("a 64-bit length with its high bit set is a protocol error", frame, 14);

	// A close frame is answered and ends the stream
	ws_reset();
	{
		int sv[2];
		unsigned char buf[16];
		size_t len;
		ssize_t ret;

		if (socketpair(AF_UNIX, SOCK_STREAM, 0, sv) < 0)
		{
			printf("FAIL: socketpair() error (%d)\n", errno);
			failed_checks++;
			return;
		}
		set_nonblock(sv[0]);
		len = build_frame(frame, 1, 0x8, 1, (const unsigned char *)"bye", 3);
		send_all(sv[1], frame, len);
		ret = ws_read(sv[0], buf, sizeof(buf));
		CHECK(ret == -1, "a close frame ends the stream");
		ret = read_exact(sv[1], buf, 5);
		CHECK(ret == 5 && buf[0] == 0x88 && buf[1] == 0x03 && memcmp(buf + 2, "bye", 3) == 0,
			  "the close frame is echoed");
		close(sv[0]);
		close(sv[1]);
	}
}

// Frame bytes that arrive together with the upgrade request must not be lost
static void test_handshake_preload(void)
{
	int sv[2];
	unsigned char frame[16];
	unsigned char all[1024];
	unsigned char buf[16];
	char reply[512];
	size_t req_len;
	size_t frame_len;
	ssize_t ret;

	printf("Test #8: frames behind the handshake\n");

	ws_reset();
	if (tcp_pair(sv) < 0)
	{
		printf("FAIL: tcp_pair() error (%d)\n", errno);
		failed_checks++;
		return;
	}
	set_nonblock(sv[0]);

	req_len = (size_t)snprintf((char *)all, sizeof(all),
							   "GET /wss HTTP/1.1\r\n"
							   "Host: bbs.example.com\r\n"
							   "Upgrade: websocket\r\n"
							   "Connection: Upgrade\r\n"
							   "Sec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\n"
							   "Sec-WebSocket-Version: 13\r\n"
							   "\r\n");
	frame_len = build_frame(frame, 1, 0x2, 1, (const unsigned char *)"ok", 2);
	memcpy(all + req_len, frame, frame_len);
	send_all(sv[1], all, req_len + frame_len);

	ret = ws_handshake(sv[0], NULL, 0);
	CHECK(ret == 0, "the handshake accepts the request with a frame behind it");
	(void)read_reply(sv[1], reply, sizeof(reply));

	ret = ws_read(sv[0], buf, sizeof(buf));
	CHECK(ret == 2 && memcmp(buf, "ok", 2) == 0, "the frame behind the handshake is kept");

	close(sv[0]);
	close(sv[1]);
}

static void handshake_raw(const char *req, char *ip, size_t ip_len, int *p_ret, char *reply, size_t reply_len)
{
	int sv[2];

	if (tcp_pair(sv) < 0)
	{
		printf("FAIL: socketpair() error (%d)\n", errno);
		failed_checks++;
		*p_ret = -99;
		reply[0] = '\0';
		return;
	}
	send_all(sv[1], req, strlen(req));
	*p_ret = ws_handshake(sv[0], ip, ip_len);
	reply[0] = '\0';
	if (read_reply(sv[1], reply, reply_len) < 0)
	{
		reply[0] = '\0';
	}
	close(sv[0]);
	close(sv[1]);
}

static void test_handshake_edges(void)
{
	char reply[512];
	char ip[32];
	int ret;
	static char huge[9000];

	printf("Test #9: handshake edge cases\n");

	ws_reset();
	memset(huge, 'A', sizeof(huge));
	huge[sizeof(huge) - 1] = '\0';
	handshake_raw(huge, ip, sizeof(ip), &ret, reply, sizeof(reply));
	CHECK(ret == -1 && strstr(reply, "431 Request Header Fields Too Large") != NULL,
		  "a request header larger than the buffer is refused with 431");

	handshake_raw("POST / HTTP/1.1\r\n\r\n", ip, sizeof(ip), &ret, reply, sizeof(reply));
	CHECK(ret == -1 && strstr(reply, "405 Method Not Allowed") != NULL, "a POST is refused with 405");

	handshake_raw("GET / HTTP/1.1\r\n"
				  "Upgrade: websocket\r\n"
				  "Connection: Upgrade\r\n"
				  "Sec-WebSocket-Key:\r\n\r\n",
				  ip, sizeof(ip), &ret, reply, sizeof(reply));
	CHECK(ret == -1 && strstr(reply, "400 Bad Request") != NULL, "an empty key is refused with 400");

	handshake_raw("GET / HTTP/1.1\r\n"
				  "Upgrade: h2c\r\n"
				  "Connection: Upgrade\r\n"
				  "Sec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\n\r\n",
				  ip, sizeof(ip), &ret, reply, sizeof(reply));
	CHECK(ret == -1 && strstr(reply, "400 Bad Request") != NULL, "a non websocket upgrade is refused");

	handshake_raw("GET / HTTP/1.1\r\n"
				  "Upgrade: websocket\r\n"
				  "Connection: keep-alive\r\n"
				  "Sec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\n\r\n",
				  ip, sizeof(ip), &ret, reply, sizeof(reply));
	CHECK(ret == -1 && strstr(reply, "400 Bad Request") != NULL, "Connection without upgrade is refused");

	// Version is optional and header names are case-insensitive with optional whitespace
	handshake_raw("GET / HTTP/1.1\r\n"
				  "uPgRaDe:\twebsocket\r\n"
				  "cOnNeCtIoN:   Upgrade\r\n"
				  "sEc-WeBsOcKeT-kEy:   dGhlIHNhbXBsZSBub25jZQ==\r\n\r\n",
				  ip, sizeof(ip), &ret, reply, sizeof(reply));
	CHECK(ret == 0 && strstr(reply, "101 Switching Protocols") != NULL,
		  "mixed case headers without a version are accepted");
	CHECK(strstr(reply, "s3pPLMBiTxaQ9kYGzzhZRbK+xOo=") != NULL, "mixed case handshake keeps the RFC accept key");

	// A short key drives the other SHA1 padding branch
	handshake_raw("GET / HTTP/1.1\r\n"
				  "Upgrade: websocket\r\n"
				  "Connection: Upgrade\r\n"
				  "Sec-WebSocket-Key: a\r\n\r\n",
				  ip, sizeof(ip), &ret, reply, sizeof(reply));
	CHECK(ret == 0 && strstr(reply, "101 Switching Protocols") != NULL, "short key handshake is accepted");

	// A header value longer than the destination is truncated rather than overflowing
	{
		char long_req[1024];

		snprintf(long_req, sizeof(long_req),
				 "GET / HTTP/1.1\r\n"
				 "Upgrade: websocket\r\n"
				 "Connection: Upgrade,%0200d\r\n"
				 "Sec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\n\r\n",
				 0);
		handshake_raw(long_req, ip, sizeof(ip), &ret, reply, sizeof(reply));
		CHECK(ret == 0 && strstr(reply, "101 Switching Protocols") != NULL,
			  "a long Connection value is truncated to the accepted prefix");
	}
}

static void test_write_edges(void)
{
	int sv[2];
	int small = 4096;
	static unsigned char big[70000];
	static unsigned char got[80000];
	unsigned char hdr[16];
	ssize_t ret;

	printf("Test #10: outbound frame edges\n");

	// 64-bit payload length header
	ws_reset();
	memset(big, 'B', sizeof(big));
	if (socketpair(AF_UNIX, SOCK_STREAM, 0, sv) < 0)
	{
		printf("FAIL: socketpair() error (%d)\n", errno);
		failed_checks++;
		return;
	}
	{
		int buf_size = 262144;

		(void)setsockopt(sv[0], SOL_SOCKET, SO_SNDBUF, &buf_size, sizeof(buf_size));
		(void)setsockopt(sv[1], SOL_SOCKET, SO_RCVBUF, &buf_size, sizeof(buf_size));
	}
	{
		pid_t reader = fork();
		int status = 0;

		if (reader == 0)
		{
			close(sv[0]);
			if (read_exact(sv[1], hdr, 10) != 10 ||
				hdr[0] != 0x82 || hdr[1] != 127 ||
				hdr[2] != 0 || hdr[3] != 0 || hdr[4] != 0 || hdr[5] != 0 || hdr[6] != 0 ||
				hdr[7] != 0x01 || hdr[8] != 0x11 || hdr[9] != 0x70)
			{
				_exit(2);
			}
			if (read_exact(sv[1], got, sizeof(big)) != (int)sizeof(big) ||
				memcmp(got, big, sizeof(big)) != 0)
			{
				_exit(3);
			}
			close(sv[1]);
			_exit(0);
		}
		close(sv[1]);
		ret = ws_write(sv[0], big, sizeof(big));
		CHECK(ret == (ssize_t)sizeof(big), "a 70000 byte frame is written whole");
		if (reader > 0)
		{
			(void)waitpid(reader, &status, 0);
		}
		CHECK(WIFEXITED(status) && WEXITSTATUS(status) == 0,
			  "the 64-bit header and payload arrive intact");
		close(sv[0]);
	}

	// Empty payload
	ws_reset();
	if (socketpair(AF_UNIX, SOCK_STREAM, 0, sv) < 0)
	{
		printf("FAIL: socketpair() error (%d)\n", errno);
		failed_checks++;
		return;
	}
	ret = ws_write(sv[0], big, 0);
	CHECK(ret == 0, "an empty payload writes one empty frame");
	CHECK(read_exact(sv[1], hdr, 2) == 2 && hdr[0] == 0x82 && hdr[1] == 0,
		  "the empty frame has a two byte header");
	close(sv[0]);
	close(sv[1]);

	// Peer closed: write fails instead of crashing
	ws_reset();
	if (socketpair(AF_UNIX, SOCK_STREAM, 0, sv) < 0)
	{
		printf("FAIL: socketpair() error (%d)\n", errno);
		failed_checks++;
		return;
	}
	close(sv[1]);
	ret = ws_write(sv[0], "x", 1);
	CHECK(ret == -1, "writing to a closed peer returns -1");
	close(sv[0]);

	// A queued pong write failing on a closed peer is reported by the next ws_write
	ws_reset();
	if (socketpair(AF_UNIX, SOCK_STREAM, 0, sv) < 0)
	{
		printf("FAIL: socketpair() error (%d)\n", errno);
		failed_checks++;
		return;
	}
	set_nonblock(sv[0]);
	{
		unsigned char frame[32];
		unsigned char buf[8];
		size_t len = build_frame(frame, 1, 0x9, 1, (const unsigned char *)"hi", 2);

		send_all(sv[1], frame, len);
		close(sv[1]);
		ret = ws_read(sv[0], buf, sizeof(buf));
		CHECK(ret == -1, "a ping before EOF still ends on the closed stream");
		CHECK(ws_write(sv[0], "x", 1) == -1, "a failed control flush makes the next frame write fail");
	}
	close(sv[0]);

	// Control frame queue overflow drops the fifth answer while a data frame is open
	ws_reset();
	if (socketpair(AF_UNIX, SOCK_STREAM, 0, sv) < 0)
	{
		printf("FAIL: socketpair() error (%d)\n", errno);
		failed_checks++;
		return;
	}
	(void)setsockopt(sv[0], SOL_SOCKET, SO_SNDBUF, &small, sizeof(small));
	(void)setsockopt(sv[1], SOL_SOCKET, SO_RCVBUF, &small, sizeof(small));
	set_nonblock(sv[0]);
	set_nonblock(sv[1]);
	{
		static unsigned char pad_out[300000];
		static unsigned char data[60000];
		unsigned char ping[160];
		unsigned char pong_payload[125];
		unsigned char buf[16];
		unsigned char pad[4096];
		size_t got_len = 0;
		size_t data_off = 0;
		size_t ping_len;
		ssize_t n;
		int i;
		int pongs = 0;

		memset(pad, 'A', sizeof(pad));
		while ((n = write(sv[0], pad, sizeof(pad))) > 0)
		{
		}
		memset(data, 'C', sizeof(data));
		/* keep the data payload in the peer-visible stream so the pong position can be checked */
		ret = ws_write(sv[0], data, sizeof(data));
		CHECK(ret >= 0 && (size_t)ret < sizeof(data), "the data frame is only partly written");
		data_off = ret > 0 ? (size_t)ret : 0;

		memset(pong_payload, 'P', sizeof(pong_payload));
		ping_len = build_frame(ping, 1, 0x9, 1, pong_payload, sizeof(pong_payload));
		for (i = 0; i < 5; i++)
		{
			send_all(sv[1], ping, ping_len);
			ret = ws_read(sv[0], buf, sizeof(buf));
			CHECK(ret == 0, "a ping while the data frame is open is consumed");
		}

		/* finish the data frame; queued pongs flush only after it */
		{
			int rounds = 0;

			while (data_off < sizeof(data) && rounds < 1000)
			{
				drain_peer(sv[1], pad_out, &got_len, sizeof(pad_out));
				ret = ws_write(sv[0], data + data_off, sizeof(data) - data_off);
				rounds++;
				if (ret < 0)
				{
					break;
				}
				if (ret > 0)
				{
					data_off += (size_t)ret;
				}
			}
		}
		drain_peer(sv[1], pad_out, &got_len, sizeof(pad_out));
		(void)ws_write(sv[0], "Z", 1);
		drain_peer(sv[1], pad_out, &got_len, sizeof(pad_out));

		for (i = 4; i + 1 < (int)got_len; i++)
		{
			if (pad_out[i] == 0x8a && pad_out[i + 1] == 0x7d)
			{
				pongs++;
			}
		}
		CHECK(pongs == 4, "four queued pongs are flushed and the fifth ping is dropped");
	}
	close(sv[0]);
	close(sv[1]);
}

static void test_read_edges(void)
{
	int sv[2];
	unsigned char frame[300];
	unsigned char buf[300];
	unsigned char big_frame[1 << 16];

	printf("Test #11: inbound frame edges\n");

	// EOF with nothing buffered
	ws_reset();
	if (socketpair(AF_UNIX, SOCK_STREAM, 0, sv) < 0)
	{
		printf("FAIL: socketpair() error (%d)\n", errno);
		failed_checks++;
		return;
	}
	set_nonblock(sv[0]);
	close(sv[1]);
	CHECK(ws_read(sv[0], buf, sizeof(buf)) == -1, "EOF ends the stream");
	close(sv[0]);

	// 16-bit length header split across reads
	ws_reset();
	if (socketpair(AF_UNIX, SOCK_STREAM, 0, sv) < 0)
	{
		printf("FAIL: socketpair() error (%d)\n", errno);
		failed_checks++;
		return;
	}
	set_nonblock(sv[0]);
	{
		size_t len = build_frame(frame, 1, 0x2, 1, big_frame, 130);

		memset(big_frame, 'Q', 130);
		len = build_frame(frame, 1, 0x2, 1, big_frame, 130);
		send_all(sv[1], frame, 3);
		CHECK(ws_read(sv[0], buf, sizeof(buf)) == 0, "a split 16-bit header waits");
		send_all(sv[1], frame + 3, len - 3);
		CHECK(ws_read(sv[0], buf, sizeof(buf)) == 130 && memcmp(buf, big_frame, 130) == 0,
			  "the 16-bit length frame resumes after the split header");
	}
	close(sv[0]);
	close(sv[1]);

	// 64-bit length header split across reads
	ws_reset();
	if (socketpair(AF_UNIX, SOCK_STREAM, 0, sv) < 0)
	{
		printf("FAIL: socketpair() error (%d)\n", errno);
		failed_checks++;
		return;
	}
	set_nonblock(sv[0]);
	{
		unsigned char f[64];
		static const unsigned char mask[4] = {0x12, 0x34, 0x56, 0x78};
		const unsigned char payload[] = "hello";
		size_t i;

		f[0] = 0x82;
		f[1] = 0x80 | 127;
		memset(f + 2, 0, 8);
		f[9] = 5;
		memcpy(f + 10, mask, 4);
		for (i = 0; i < sizeof(payload) - 1; i++)
		{
			f[14 + i] = (unsigned char)(payload[i] ^ mask[i & 3]);
		}
		send_all(sv[1], f, 11);
		CHECK(ws_read(sv[0], buf, sizeof(buf)) == 0, "a split 64-bit header waits");
		send_all(sv[1], f + 11, 14 - 11 + sizeof(payload) - 1);
		CHECK(ws_read(sv[0], buf, sizeof(buf)) == 5 && memcmp(buf, "hello", 5) == 0,
			  "the 64-bit length frame resumes after the split header");
		(void)big_frame;
	}
	close(sv[0]);
	close(sv[1]);

	// Protocol errors: reserved opcode, continuation without message, new message mid-fragment
	{
		size_t len;

		len = build_frame(frame, 1, 0x3, 1, (const unsigned char *)"x", 1);
		expect_protocol_error("an unsupported data opcode is a protocol error", frame, len);

		len = build_frame(frame, 1, 0x0, 1, (const unsigned char *)"x", 1);
		expect_protocol_error("a continuation without a message is a protocol error", frame, len);

		ws_reset();
		if (socketpair(AF_UNIX, SOCK_STREAM, 0, sv) < 0)
		{
			printf("FAIL: socketpair() error (%d)\n", errno);
			failed_checks++;
			return;
		}
		set_nonblock(sv[0]);
		{
			size_t n1 = build_frame(frame, 0, 0x2, 1, (const unsigned char *)"a", 1);
			size_t n2 = build_frame(frame + n1, 1, 0x1, 1, (const unsigned char *)"b", 1);

			send_all(sv[1], frame, n1 + n2);
			CHECK(ws_read(sv[0], buf, sizeof(buf)) == -1, "a new data message inside a fragment is refused");
		}
		close(sv[0]);
		close(sv[1]);
	}

	// A message crossing WS_MSG_MAX is refused
	ws_reset();
	if (socketpair(AF_UNIX, SOCK_STREAM, 0, sv) < 0)
	{
		printf("FAIL: socketpair() error (%d)\n", errno);
		failed_checks++;
		return;
	}
	set_nonblock(sv[0]);
	set_nonblock(sv[1]);
	{
		unsigned char hdr[14];
		static const unsigned char mask[4] = {1, 2, 3, 4};
		uint64_t plen = 262145;
		int i;
		unsigned char chunk[8192];

		memset(hdr, 0, sizeof(hdr));
		hdr[0] = 0x82;
		hdr[1] = 0x80 | 127;
		for (i = 0; i < 8; i++)
		{
			hdr[2 + i] = (unsigned char)(plen >> (56 - i * 8));
		}
		memcpy(hdr + 10, mask, 4);
		send_draining(sv[1], sv[0], hdr, 14, buf, sizeof(buf));
		memset(chunk, 'M', sizeof(chunk));
		for (i = 0; i < 4; i++)
		{
			size_t sent = 0;

			while (sent < 65536)
			{
				size_t take = (65536 - sent) < sizeof(chunk) ? (65536 - sent) : sizeof(chunk);
				send_draining(sv[1], sv[0], chunk, take, buf, sizeof(buf));
				sent += take;
			}
			CHECK(ws_read(sv[0], buf, 16) == 0, "a growing oversized message waits for more bytes");
		}
		send_draining(sv[1], sv[0], chunk, 1, buf, sizeof(buf));
		CHECK(ws_read(sv[0], buf, sizeof(buf)) == -1, "a message larger than the limit is refused");
	}
	close(sv[0]);
	close(sv[1]);

	// Pong and unknown control frames are ignored; empty messages carry nothing
	ws_reset();
	if (socketpair(AF_UNIX, SOCK_STREAM, 0, sv) < 0)
	{
		printf("FAIL: socketpair() error (%d)\n", errno);
		failed_checks++;
		return;
	}
	set_nonblock(sv[0]);
	{
		size_t l1 = build_frame(frame, 1, 0xa, 1, (const unsigned char *)"p", 1);
		size_t l2 = build_frame(frame + l1, 1, 0xb, 1, (const unsigned char *)"q", 1);
		size_t l3 = build_frame(frame + l1 + l2, 1, 0x2, 1, (const unsigned char *)"", 0);
		size_t l4 = build_frame(frame + l1 + l2 + l3, 1, 0x2, 1, (const unsigned char *)"ok", 2);

		send_all(sv[1], frame, l1 + l2 + l3 + l4);
		CHECK(ws_read(sv[0], buf, sizeof(buf)) == 2 && memcmp(buf, "ok", 2) == 0,
			  "pong, unknown control and empty frames are skipped");
	}
	close(sv[0]);
	close(sv[1]);

	// Close with an empty payload is still echoed with an empty close frame
	ws_reset();
	if (socketpair(AF_UNIX, SOCK_STREAM, 0, sv) < 0)
	{
		printf("FAIL: socketpair() error (%d)\n", errno);
		failed_checks++;
		return;
	}
	set_nonblock(sv[0]);
	{
		unsigned char reply[4];
		size_t len = build_frame(frame, 1, 0x8, 1, (const unsigned char *)"", 0);

		send_all(sv[1], frame, len);
		CHECK(ws_read(sv[0], buf, sizeof(buf)) == -1, "an empty close ends the stream");
		CHECK(read_exact(sv[1], reply, 2) == 2 && reply[0] == 0x88 && reply[1] == 0x00,
			  "the empty close is echoed");
	}
	close(sv[0]);
	close(sv[1]);
}

static void send_text_and_read(const char *text, int *p_ret)
{
	int sv[2];
	unsigned char frame[256];
	unsigned char buf[256];
	size_t len;

	ws_reset();
	if (socketpair(AF_UNIX, SOCK_STREAM, 0, sv) < 0)
	{
		printf("FAIL: socketpair() error (%d)\n", errno);
		failed_checks++;
		*p_ret = -99;
		return;
	}
	set_nonblock(sv[0]);
	len = build_frame(frame, 1, 0x1, 1, (const unsigned char *)text, strlen(text));
	send_all(sv[1], frame, len);
	*p_ret = (int)ws_read(sv[0], buf, sizeof(buf));
	close(sv[0]);
	close(sv[1]);
}

static void test_resize_messages(void)
{
	static const char *bad[] = {
		"resize:", "resize:10001x30", "resize:100x10001", "resize:x30",
		"resize:100x", "resize:100-30", "resize:100x30z", "resize:0x0", NULL};
	int ret;
	int rows = -1, cols = -1;
	int i;

	printf("Test #12: resize control messages\n");

	for (i = 0; bad[i] != NULL; i++)
	{
		send_text_and_read(bad[i], &ret);
		if (i == 7)
		{
			CHECK(ret == 0, "a zero size resize is consumed as control");
			CHECK(ws_take_resize(&rows, &cols) == 0, "a zero size resize is not applied");
		}
		else
		{
			CHECK(ret == (int)strlen(bad[i]), bad[i]);
			CHECK(ws_take_resize(&rows, &cols) == 0, "a malformed resize is ignored");
		}
	}

	send_text_and_read("resize:120,40", &ret);
	CHECK(ret == 0, "a comma separated resize is consumed");
	CHECK(ws_take_resize(&rows, &cols) == 1 && cols == 120 && rows == 40,
		  "the comma separated resize is applied");

	// A resize in a binary message is data, not control
	ws_reset();
	{
		int sv[2];
		unsigned char frame[64];
		unsigned char buf[64];
		size_t len;

		if (socketpair(AF_UNIX, SOCK_STREAM, 0, sv) < 0)
		{
			printf("FAIL: socketpair() error (%d)\n", errno);
			failed_checks++;
			return;
		}
		set_nonblock(sv[0]);
		len = build_frame(frame, 1, 0x2, 1, (const unsigned char *)"resize:120x40", 13);
		send_all(sv[1], frame, len);
		ret = (int)ws_read(sv[0], buf, sizeof(buf));
		CHECK(ret == 13 && memcmp(buf, "resize:120x40", 13) == 0,
			  "a resize-like binary payload is delivered as data");
		CHECK(ws_take_resize(&rows, &cols) == 0, "a binary payload does not change the size");
		close(sv[0]);
		close(sv[1]);
	}

	// ws_reset drops a pending resize
	send_text_and_read("resize:100x30", &ret);
	CHECK(ws_take_resize(&rows, &cols) == 1, "the valid resize is pending");
	ws_reset();
	CHECK(ws_take_resize(&rows, &cols) == 0, "ws_reset clears a pending resize");
}

int main(void)
{
	printf("Testing WebSocket transport ...\n");

	(void)signal(SIGPIPE, SIG_IGN);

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
	test_split_frames();
	test_control_order();
	test_protocol_errors();
	test_handshake_preload();
	test_handshake_edges();
	test_write_edges();
	test_read_edges();
	test_resize_messages();

	log_end();

	unlink("~test_ws.log");
	unlink("~test_ws_error.log");

	printf("%d check(s) failed\n", failed_checks);

	return (failed_checks == 0 ? 0 : -1);
}
