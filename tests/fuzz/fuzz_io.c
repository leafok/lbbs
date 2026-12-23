/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * fuzz_io
 *   - libFuzzer driver for the telnet input filter (io_telnet_input_filter) and
 *     buffer conversion (io_buf_conv)
 *
 * Build:
 *   clang -g -O1 -fsanitize=fuzzer,address,undefined -DHAVE_CONFIG_H -I. -Iinclude -Isrc \
 *         tests/fuzz/fuzz_io.c src/base64.c src/common.c src/io.c src/log.c src/ws.c -lssh -o fuzz_io
 *
 * Run:
 *   mkdir -p corpus_io && ./fuzz_io -max_total_time=60 -max_len=4096 corpus_io
 *
 * Every input is fed in two chunks (the split comes from the first byte) so the filter's
 * persistent state is exercised across buffer boundaries: IAC, option and subnegotiation
 * sequences may be cut anywhere. The buffer is sized exactly to the chunk so ASan sees any
 * over-read or over-write of the in-place filter. The same bytes are then run through
 * io_buf_conv() with a persistent iconv handle and a tight output buffer, refilling it the
 * way iflush() does, to cover the E2BIG/EINVAL/EILSEQ and control-pair branches.
 */
#include "io.h"
#include "log.h"
#include <iconv.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static iconv_t cd_list[4];

int LLVMFuzzerInitialize(int *argc, char ***argv)
{
	(void)argc;
	(void)argv;

	log_begin("/dev/null", "/dev/null");

	cd_list[0] = iconv_open("UTF-8//IGNORE", "GBK");
	cd_list[1] = iconv_open("GBK//TRANSLIT", "UTF-8");
	cd_list[2] = iconv_open("UTF-8", "UTF-8");
	cd_list[3] = IO_ICONV_IDENTITY;
	if (cd_list[0] == (iconv_t)(-1) || cd_list[1] == (iconv_t)(-1) || cd_list[2] == (iconv_t)(-1))
	{
		perror("iconv_open");
		exit(1);
	}

	return 0;
}

static void fuzz_conv(const uint8_t *data, size_t size)
{
	iconv_t cd = cd_list[data[3 % size] % 4];
	char *in_buf;
	char *out_buf;
	size_t conv_size = (size_t)(data[2 % size] % 32) + 1;
	int in_len = (int)size;
	int in_off = 0;
	int conv_len = 0;
	int rounds;

	if ((in_buf = malloc(size)) == NULL || (out_buf = malloc(conv_size)) == NULL)
	{
		free(in_buf);
		free(out_buf);
		return;
	}
	memcpy(in_buf, data, size);

	if (cd != IO_ICONV_IDENTITY)
	{
		iconv(cd, NULL, NULL, NULL, NULL);
	}

	for (rounds = 0; rounds < 64; rounds++)
	{
		int prev_off = in_off;
		int prev_conv = conv_len;
		int ret = io_buf_conv(cd, in_buf, &in_len, &in_off, out_buf, conv_size, &conv_len);

		if (ret != 0 || in_len < 0 || in_len > (int)size || in_off < 0 || in_off > in_len ||
			conv_len < 0 || (size_t)conv_len > conv_size)
		{
			abort();
		}
		if (in_len == 0 || (in_off == prev_off && conv_len == prev_conv))
		{
			break;
		}
		conv_len = 0; // the caller flushes p_conv before it comes back
	}

	free(in_buf);
	free(out_buf);
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
	unsigned char *buf;
	size_t split;
	int n;

	if (size == 0 || size > 65536)
	{
		return 0;
	}

	if ((buf = malloc(size)) == NULL)
	{
		return 0;
	}
	memcpy(buf, data, size);

	split = (size > 1 ? (size_t)data[1] % size : size);
	n = io_telnet_input_filter(buf, (int)split);
	if (n < 0 || (size_t)n > split)
	{
		abort();
	}
	n = io_telnet_input_filter(buf + split, (int)(size - split));
	if (n < 0 || (size_t)n > size - split)
	{
		abort();
	}

	free(buf);

	if (size >= 3)
	{
		fuzz_conv(data, size);
	}

	return 0;
}
