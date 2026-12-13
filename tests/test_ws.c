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
#include <poll.h>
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
	test_split_frames();
	test_control_order();
	test_protocol_errors();
	test_handshake_preload();

	log_end();

	unlink("~test_ws.log");
	unlink("~test_ws_error.log");

	printf("%d check(s) failed\n", failed_checks);

	return (failed_checks == 0 ? 0 : -1);
}
