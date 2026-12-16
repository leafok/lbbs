/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * fuzz_str_process
 *   - libFuzzer driver for str_process measurements, splitting, filtering and SGR helpers
 *
 * Build:
 *   clang -g -O1 -fsanitize=fuzzer,address,undefined -DHAVE_CONFIG_H -I. -Iinclude -Isrc \
 *         tests/fuzz/fuzz_str_process.c src/str_process.c src/log.c -o fuzz_str_process
 *
 * Run:
 *   mkdir -p corpus_str_process && ./fuzz_str_process -max_total_time=60 -max_len=4096 corpus_str_process
 *
 * The input is a NUL-terminated byte string. The first three bytes choose the width, control-sequence
 * and UTF-8 width-mode parameters; the remaining bytes are fed to the string routines, with copies
 * for the in-place filter.
 */
#include "log.h"
#include "str_process.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

static char line_buf[8192];
static char filter_buf[8192];
static long offsets[64];
static int widths[64];
static char sgr_out[64];
static char tz_out[64];

int LLVMFuzzerInitialize(int *argc, char ***argv)
{
	(void)argc;
	(void)argv;
	log_begin("/dev/null", "/dev/null");
	return 0;
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
	size_t len;
	int skip_ctrl;
	int utf8_fixed_width;
	int max_display_len;
	int eol;
	int display_len;
	str_sgr_t sgr;
	size_t pos;
	int ret;

	if (size < 4)
	{
		return 0;
	}

	len = size - 3;
	if (len > sizeof(line_buf) - 1)
	{
		len = sizeof(line_buf) - 1;
	}
	memcpy(line_buf, data + 3, len);
	line_buf[len] = '\0';

	max_display_len = (int)(data[0] % 130);
	skip_ctrl = data[1] & 1;
	utf8_fixed_width = data[2] & 1;
	UTF8_fixed_width = utf8_fixed_width;

	(void)str_length_mode(line_buf, skip_ctrl, utf8_fixed_width);
	(void)split_line_mode(line_buf, max_display_len, &eol, &display_len, skip_ctrl, utf8_fixed_width);
	(void)split_data_lines_mode(line_buf, max_display_len, offsets, 64, skip_ctrl, widths, utf8_fixed_width);
	(void)str_utf8_prefix(line_buf, (size_t)(data[0] % 40));

	memcpy(filter_buf, line_buf, len + 1);
	(void)str_filter(filter_buf, skip_ctrl);

	pos = len > 0 ? (size_t)(data[1] % (unsigned int)(len + 1)) : 0;
	(void)str_sgr_scan(line_buf, pos, utf8_fixed_width, &sgr);
	(void)str_sgr_prefix(&sgr, sgr_out, sizeof(sgr_out));

	ret = str_tz_colon(line_buf, tz_out, (size_t)(data[0] % (sizeof(tz_out) + 1)));
	(void)ret;

	return 0;
}
