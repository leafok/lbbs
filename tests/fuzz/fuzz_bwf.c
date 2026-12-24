/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * fuzz_bwf
 *   - libFuzzer driver for the bad words filter (bwf_load / bwf_compile / check_badwords)
 *
 * Build:
 *   clang -g -O1 -fsanitize=fuzzer,address,undefined -DHAVE_CONFIG_H -I. -Iinclude -Isrc \
 *         tests/fuzz/fuzz_bwf.c src/bwf.c src/log.c -lpcre2-8 -o fuzz_bwf
 *
 * Run:
 *   mkdir -p corpus_bwf && ./fuzz_bwf -max_total_time=60 -max_len=4096 -timeout=5 corpus_bwf
 *
 * The whole input is written out as the word-list file, and its first 4096 bytes are also
 * checked as text, so one input drives pattern parsing, PCRE2 compilation and matching.
 */
#include "bwf.h"
#include "log.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static char pat_path[64];
static char text_buf[4097];

int LLVMFuzzerInitialize(int *argc, char ***argv)
{
	(void)argc;
	(void)argv;

	log_begin("/dev/null", "/dev/null");

	snprintf(pat_path, sizeof(pat_path), "/tmp/fuzz_bwf_pat_%d.txt", (int)getpid());

	return 0;
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
	FILE *fp;
	size_t len;

	if (size == 0)
	{
		return 0;
	}

	if ((fp = fopen(pat_path, "wb")) == NULL)
	{
		abort();
	}
	if (fwrite(data, 1, size, fp) != size)
	{
		fclose(fp);
		abort();
	}
	fclose(fp);

	if (bwf_load(pat_path) == 0 && bwf_compile() == 0)
	{
		len = size < sizeof(text_buf) - 1 ? size : sizeof(text_buf) - 1;
		memcpy(text_buf, data, len);
		text_buf[len] = '\0';
		check_badwords(text_buf, '*');
	}

	bwf_cleanup();

	return 0;
}
