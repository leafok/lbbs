/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * fuzz_ws
 *   - libFuzzer driver for the WebSocket frame parser (ws_read)
 *
 * Build:
 *   clang -g -O1 -fsanitize=fuzzer,address,undefined -DHAVE_CONFIG_H -I. -Iinclude -Isrc \
 *         tests/fuzz/fuzz_ws.c src/ws.c src/base64.c src/log.c -o fuzz_ws
 *
 * Run:
 *   mkdir -p corpus_ws && ./fuzz_ws -max_total_time=60 -max_len=4096 corpus_ws
 *
 * One socketpair is created at start-up; every input is written to the peer and fed to
 * ws_read() through the server end, which is non-blocking the way a session's stdin is.
 * The parser state is reset between inputs, and both directions are drained so no byte of
 * one input is parsed as the next one's.
 */
#include "log.h"
#include "ws.h"
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

static int sv[2] = {-1, -1};

static void drain(int fd, size_t limit)
{
	unsigned char junk[512];
	size_t total = 0;

	while (total < limit)
	{
		ssize_t n = read(fd, junk, sizeof(junk));

		if (n <= 0)
		{
			break;
		}
		total += (size_t)n;
	}
}

int LLVMFuzzerInitialize(int *argc, char ***argv)
{
	int flags;

	(void)argc;
	(void)argv;

	log_begin("/dev/null", "/dev/null");

	if (socketpair(AF_UNIX, SOCK_STREAM, 0, sv) < 0)
	{
		perror("socketpair");
		exit(1);
	}

	// Both ends are non-blocking: the server end the way a session's stdin is, and the peer end so
	// draining a socket that holds no reply returns EAGAIN instead of waiting for one
	if ((flags = fcntl(sv[0], F_GETFL, 0)) == -1 || fcntl(sv[0], F_SETFL, flags | O_NONBLOCK) == -1 ||
		(flags = fcntl(sv[1], F_GETFL, 0)) == -1 || fcntl(sv[1], F_SETFL, flags | O_NONBLOCK) == -1)
	{
		perror("fcntl");
		exit(1);
	}

	return 0;
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
	unsigned char buf[512];
	size_t off = 0;
	ssize_t ret;
	int rounds;

	if (size == 0 || size > 65536)
	{
		return 0;
	}

	ws_reset();
	drain(sv[0], 1 << 20); // anything the previous input left unread
	drain(sv[1], 1 << 20); // control replies the previous input produced

	while (off < size)
	{
		ret = write(sv[1], data + off, size - off);
		if (ret <= 0)
		{
			if (ret < 0 && errno == EINTR)
			{
				continue;
			}
			// The peer buffer is full: read what ws_read can take before writing more
			break;
		}
		off += (size_t)ret;
	}

	for (rounds = 0; rounds < 1024; rounds++)
	{
		if (off < size)
		{
			ret = write(sv[1], data + off, size - off);
			if (ret > 0)
			{
				off += (size_t)ret;
			}
		}

		ret = ws_read(sv[0], buf, sizeof(buf));
		if (ret <= 0)
		{
			break;
		}
	}

	drain(sv[1], 1 << 20);

	return 0;
}
