/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * fuzz_lml
 *   - libFuzzer driver for lml_render()
 *
 * Build:
 *   clang -g -O1 -fsanitize=fuzzer,address,undefined -DHAVE_CONFIG_H -I. -Iinclude -Isrc \
 *         tests/fuzz/fuzz_lml.c src/lml.c src/log.c src/str_process.c src/trie_dict.c -o fuzz_lml
 *
 * Run:
 *   mkdir -p corpus_lml && ./fuzz_lml -max_total_time=60 -max_len=4096 corpus_lml
 *
 * The input is used verbatim as the LML text (up to 4096 bytes). One render is made in quote
 * mode for width 80 (the article reader's width) and one in normal mode at a width taken from
 * the first byte (0 means "no limit" inside lml_render), so both wrapping branches are reached.
 */
#include "lml.h"
#include "log.h"
#include "str_process.h"
#include "trie_dict.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

enum
{
	FUZZ_IN_MAX = 4096,
	FUZZ_OUT_MAX = 4 * 1024 * 1024,
};

static char in_buf[FUZZ_IN_MAX + 1];
static char out_buf[FUZZ_OUT_MAX];
static char small_buf[64];

int LLVMFuzzerInitialize(int *argc, char ***argv)
{
	char trie_file[64];
	FILE *fp;

	(void)argc;
	(void)argv;

	log_begin("/dev/null", "/dev/null");

	snprintf(trie_file, sizeof(trie_file), "/tmp/fuzz_lml_trie_%d.dat", (int)getpid());
	if ((fp = fopen(trie_file, "w")) != NULL)
	{
		fclose(fp);
	}

	if (trie_dict_init(trie_file, TRIE_NODE_PER_POOL) < 0)
	{
		fprintf(stderr, "trie_dict_init() failed\n");
		exit(1);
	}

	if (lml_init() < 0)
	{
		fprintf(stderr, "lml_init() failed\n");
		exit(1);
	}

	UTF8_fixed_width = STR_WIDTH_MODE_WIDEST;

	return 0;
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
	size_t len;
	int width;

	if (size == 0)
	{
		return 0;
	}

	len = size < FUZZ_IN_MAX ? size : FUZZ_IN_MAX;
	memcpy(in_buf, data, len);
	in_buf[len] = '\0';

	width = (size > 1 ? data[1] : 0);

	lml_render(in_buf, out_buf, (int)sizeof(out_buf), 80, 1);
	lml_render(in_buf, out_buf, (int)sizeof(out_buf), width, 0);
	// A tight output buffer reaches the truncation branch of CHECK_AND_APPEND_OUTPUT
	lml_render(in_buf, small_buf, (int)sizeof(small_buf), width, data[0] & 1);

	return 0;
}
