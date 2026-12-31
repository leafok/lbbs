/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * test_innbbsd_nntp
 *   - tester for the NNTP wire primitives (buffers only, no socket, no DB)
 *
 * Copyright (C) 2003-2008, 2026-2027  Ling YE <leaflet@leafok.com>
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "base64.h"
#include "innbbsd.h"
#include <stdio.h>
#include <string.h>

static int check_count = 0;
static int failed_count = 0;

static void check_long(const char *what, long got, long expected)
{
	check_count++;
	if (got != expected)
	{
		failed_count++;
		printf("FAILED: %s: got %ld, expected %ld\n", what, got, expected);
	}
}

static void check_bytes(const char *what, const char *got, size_t got_len,
						const char *expected, size_t expected_len)
{
	check_count++;
	if (got_len != expected_len || memcmp(got, expected, expected_len) != 0)
	{
		failed_count++;
		printf("FAILED: %s: got %zu bytes [%.*s], expected %zu bytes [%.*s]\n",
			   what, got_len, (int)got_len, got, expected_len, (int)expected_len, expected);
	}
}

static void test_find_line(void)
{
	size_t n = 0;

	check_long("find_line complete", nntp_find_line("200 ok\r\n", 8, 64, &n), NNTP_LINE_OK);
	check_long("find_line length", (long)n, 6);
	check_long("find_line partial CR", nntp_find_line("200 ok\r", 7, 64, &n), NNTP_LINE_INCOMPLETE);
	check_long("find_line partial", nntp_find_line("200", 3, 64, &n), NNTP_LINE_INCOMPLETE);
	check_long("find_line empty", nntp_find_line("", 0, 64, &n), NNTP_LINE_INCOMPLETE);
	check_long("find_line too long", nntp_find_line("abcdefrhij\r\n", 12, 5, &n), NNTP_LINE_TOO_LONG);
	check_long("find_line at limit", nntp_find_line("abcde\r\n", 7, 5, &n), NNTP_LINE_OK);
}

static void test_parse_code(void)
{
	check_long("code 200", nntp_parse_code("200 ready", 9), 200);
	check_long("code 335", nntp_parse_code("335", 3), 335);
	check_long("code short", nntp_parse_code("20", 2), -1);
	check_long("code alpha", nntp_parse_code("2a0", 3), -1);
	check_long("code empty", nntp_parse_code("", 0), -1);
}

static void test_stuff(void)
{
	char out[64];
	size_t n;

	n = nntp_stuff_body("hello\n.world", 12, out, sizeof(out));
	check_bytes("stuff dot after LF", out, n, "hello\r\n..world", 14);

	n = nntp_stuff_body("a\r\n.b\r\n", 7, out, sizeof(out));
	check_bytes("stuff dot after CRLF", out, n, "a\r\n..b\r\n", 8);

	n = nntp_stuff_body(".", 1, out, sizeof(out));
	check_bytes("stuff leading dot", out, n, "..", 2);

	n = nntp_stuff_body("", 0, out, sizeof(out));
	check_bytes("stuff empty", out, n, "", 0);

	n = nntp_stuff_body(".", 1, out, 2);
	check_long("stuff cap exact", (long)n, 2);
	check_long("stuff cap short", (long)nntp_stuff_body(".", 1, out, 1), -1);
}

static void test_unstuff(void)
{
	char out[64];
	size_t n;

	n = nntp_unstuff_body("..hello\r\n.dot\r\nplain\r\n", 22, out, sizeof(out));
	check_bytes("unstuff mixed", out, n, ".hello\n.dot\nplain\n", 18);

	n = nntp_unstuff_body("..\r\n", 4, out, sizeof(out));
	check_bytes("unstuff doubled dot line", out, n, ".\n", 2);

	n = nntp_unstuff_body("a\n..b\n", 6, out, sizeof(out));
	check_bytes("unstuff bare LF", out, n, "a\n.b\n", 5);

	n = nntp_unstuff_body(".\r\n", 3, out, sizeof(out));
	check_bytes("unstuff lone dot kept", out, n, ".\n", 2);

	check_long("unstuff cap short", (long)nntp_unstuff_body("..x", 3, out, 1), -1);
}

static void test_block_end(void)
{
	size_t block = 0;
	size_t used = 0;

	check_long("block simple", nntp_find_block_end("abc\r\n.\r\n", 8, 0, &block, &used), 1);
	check_long("block simple len", (long)block, 5);
	check_long("block simple used", (long)used, 8);

	check_long("block empty", nntp_find_block_end(".\r\n", 3, 0, &block, &used), 1);
	check_long("block empty len", (long)block, 0);
	check_long("block empty used", (long)used, 3);

	check_long("block incomplete", nntp_find_block_end("abc\r\n", 5, 0, &block, &used), 0);
	check_long("block partial terminator", nntp_find_block_end("abc\r\n.\r", 7, 0, &block, &used), 0);
	check_long("block after status", nntp_find_block_end("200 ok\r\nabc\r\n.\r\n", 16, 8, &block, &used), 1);
	check_long("block after status len", (long)block, 5);
	check_long("block after status used", (long)used, 8);
}

static void test_block_end_fragmented(void)
{
	const char *full = "body line\r\n.dot line\r\n.\r\n";
	size_t full_len = strlen(full);
	size_t block = 0;
	size_t used = 0;
	size_t hits = 0;

	// Feed prefixes of the same buffer: only the full length may complete the block.
	for (size_t fed = 0; fed <= full_len; fed++)
	{
		if (nntp_find_block_end(full, fed, 0, &block, &used) == 1)
		{
			hits++;
			check_long("fragmented completion length", (long)block, (long)(full_len - 3));
			check_long("fragmented completion used", (long)used, (long)full_len);
		}
	}

	check_long("fragmented single completion", (long)hits, 1);
}

static void test_split(void)
{
	const char *article = "A: 1\r\nB: 2\r\n\r\nbody";
	size_t head_len = 0;
	size_t body_off = 0;

	check_long("split found", nntp_split_head_body(article, strlen(article), &head_len, &body_off), 1);
	check_long("split head_len", (long)head_len, 12);
	check_long("split body_off", (long)body_off, 14);
	check_bytes("split head bytes", article, head_len, "A: 1\r\nB: 2\r\n", 12);
	check_bytes("split body", article + body_off, 4, "body", 4);
	check_long("split incomplete", nntp_split_head_body("A: 1\r\n\r", 7, &head_len, &body_off), 0);
}

static void test_headers(void)
{
	const char *head =
		"From: a@b (Nick)\r\n"
		"Subject: hello\r\n"
		" world\r\n"
		"Message-ID: <1.2@x>\r\n";
	size_t head_len = strlen(head);
	size_t pos = 0;
	NNTP_HEADER hdr;
	char value[128];
	size_t n;

	check_long("header 1", nntp_next_header(head, head_len, &pos, &hdr), 1);
	check_bytes("header 1 name", hdr.name, hdr.name_len, "From", 4);
	check_bytes("header 1 value", hdr.value, hdr.value_len, "a@b (Nick)", 10);

	check_long("header 2", nntp_next_header(head, head_len, &pos, &hdr), 1);
	check_bytes("header 2 name", hdr.name, hdr.name_len, "Subject", 7);
	n = nntp_unfold(hdr.value, hdr.value_len, value, sizeof(value));
	check_bytes("header 2 unfolded", value, n, "hello world", 11);

	check_long("header 3", nntp_next_header(head, head_len, &pos, &hdr), 1);
	check_bytes("header 3 name", hdr.name, hdr.name_len, "Message-ID", 10);
	check_bytes("header 3 value", hdr.value, hdr.value_len, "<1.2@x>", 7);

	check_long("header end", nntp_next_header(head, head_len, &pos, &hdr), 0);

	check_long("get message-id", nntp_header_get(head, head_len, "message-id", value, sizeof(value)), 1);
	check_bytes("get message-id value", value, strlen(value), "<1.2@x>", 7);
	check_long("get subject folded", nntp_header_get(head, head_len, "SUBJECT", value, sizeof(value)), 1);
	check_bytes("get subject value", value, strlen(value), "hello world", 11);
	check_long("get missing", nntp_header_get(head, head_len, "Control", value, sizeof(value)), 0);
	check_long("get cap short", nntp_header_get(head, head_len, "From", value, 3), -1);

	pos = 0;
	check_long("header malformed", nntp_next_header("NoColon\r\n", 9, &pos, &hdr), -1);
	pos = 0;
	check_long("header blank ends", nntp_next_header("\r\n", 2, &pos, &hdr), 0);
}

static void test_decode(void)
{
	char out[256];
	ssize_t n;
	char gb2312[] = {(char)0xC4, (char)0xE3, (char)0xBA, (char)0xC3, 0};

	n = nntp_decode_header("=?UTF-8?B?5L2g5aW9?=", strlen("=?UTF-8?B?5L2g5aW9?="), out, sizeof(out));
	check_bytes("decode B utf-8", out, (size_t)n, "\xE4\xBD\xA0\xE5\xA5\xBD", 6);

	n = nntp_decode_header("=?gb2312?Q?=C4=E3=BA=C3?=", strlen("=?gb2312?Q?=C4=E3=BA=C3?="), out, sizeof(out));
	check_bytes("decode Q gb2312", out, (size_t)n, "\xE4\xBD\xA0\xE5\xA5\xBD", 6);

	n = nntp_decode_header("=?UTF-8?Q?a_b?=", strlen("=?UTF-8?Q?a_b?="), out, sizeof(out));
	check_bytes("decode Q underscore", out, (size_t)n, "a b", 3);

	n = nntp_decode_header("a =?UTF-8?B?5L2g?= =?UTF-8?B?5aW9?= b", strlen("a =?UTF-8?B?5L2g?= =?UTF-8?B?5aW9?= b"), out, sizeof(out));
	check_bytes("decode adjacent words", out, (size_t)n, "a \xE4\xBD\xA0\xE5\xA5\xBD b", 10);

	n = nntp_decode_header("=?nope?Q?abc?=", strlen("=?nope?Q?abc?="), out, sizeof(out));
	check_bytes("decode unknown charset kept", out, (size_t)n, "=?nope?Q?abc?=", strlen("=?nope?Q?abc?="));

	n = nntp_decode_header("plain text", strlen("plain text"), out, sizeof(out));
	check_bytes("decode plain", out, (size_t)n, "plain text", 10);

	n = nntp_to_utf8(gb2312, 4, "gb2312", out, sizeof(out));
	check_bytes("to_utf8 gb2312", out, (size_t)n, "\xE4\xBD\xA0\xE5\xA5\xBD", 6);

	n = nntp_to_utf8("abc", 3, "utf-8", out, sizeof(out));
	check_bytes("to_utf8 passthrough", out, (size_t)n, "abc", 3);

	check_long("to_utf8 unknown", (long)nntp_to_utf8("abc", 3, "x-unknown-9", out, sizeof(out)), -2);

	check_long("content charset quoted", nntp_content_charset("text/plain; charset=\"gb2312\"", out, sizeof(out)), 1);
	check_bytes("content charset value", out, strlen(out), "gb2312", 6);
	check_long("content charset bare", nntp_content_charset("text/plain;charset=big5", out, sizeof(out)), 1);
	check_bytes("content charset bare value", out, strlen(out), "big5", 4);
	check_long("content charset absent", nntp_content_charset("text/plain", out, sizeof(out)), 0);
}

static void test_parse_date(void)
{
	int64_t epoch = 0;

	check_long("date utc", nntp_parse_date("Mon, 01 Jan 2024 00:00:00 +0000", &epoch), 1);
	check_long("date utc epoch", (long)epoch, 1704067200L);

	epoch = 0;
	check_long("date +0800", nntp_parse_date("Mon, 01 Jan 2024 08:00:00 +0800", &epoch), 1);
	check_long("date +0800 epoch", (long)epoch, 1704067200L);

	epoch = 0;
	check_long("date GMT", nntp_parse_date("01 Jan 2024 00:00:00 GMT", &epoch), 1);
	check_long("date GMT epoch", (long)epoch, 1704067200L);

	check_long("date invalid", nntp_parse_date("not a date", &epoch), 0);
}

static void test_base64(void)
{
	char enc[64];
	unsigned char dec[64];
	unsigned char raw[5] = {0x00, 0xFF, 0x10, 0x20, 0x30};
	ssize_t n;
	size_t e;

	e = base64_encode((const unsigned char *)"hello", 5, enc, sizeof(enc));
	check_bytes("b64 encode hello", enc, e, "aGVsbG8=", 8);

	e = base64_encode((const unsigned char *)"a", 1, enc, sizeof(enc));
	check_bytes("b64 encode one", enc, e, "YQ==", 4);

	e = base64_encode((const unsigned char *)"", 0, enc, sizeof(enc));
	check_bytes("b64 encode empty", enc, e, "", 0);

	n = base64_decode("aGVsbG8=", 8, dec, sizeof(dec));
	check_bytes("b64 decode hello", (const char *)dec, (size_t)n, "hello", 5);

	n = base64_decode("aGVs bG8=\r\n", 12, dec, sizeof(dec));
	check_bytes("b64 decode whitespace", (const char *)dec, (size_t)n, "hello", 5);

	e = base64_encode(raw, sizeof(raw), enc, sizeof(enc));
	n = base64_decode(enc, e, dec, sizeof(dec));
	check_long("b64 roundtrip length", (long)n, (long)sizeof(raw));
	check_bytes("b64 roundtrip bytes", (const char *)dec, (size_t)n, (const char *)raw, sizeof(raw));

	check_long("b64 decode invalid", (long)base64_decode("a$", 2, dec, sizeof(dec)), -1);
	check_long("b64 decode dangling", (long)base64_decode("A", 1, dec, sizeof(dec)), -1);
	check_long("b64 decode short output", (long)base64_decode("aGVsbG8=", 8, dec, 3), -1);
	check_long("b64 encode short output", (long)base64_encode((const unsigned char *)"hello", 5, enc, 8), -1);
}

int main(int argc, char *argv[])
{
	(void)argc;
	(void)argv;

	printf("Testing #1 ...\n");
	test_find_line();
	test_parse_code();
	printf("Completed testing #1: %d of %d checks passed\n", check_count - failed_count, check_count);

	printf("Testing #2 ...\n");
	test_stuff();
	test_unstuff();
	printf("Completed testing #2: %d of %d checks passed\n", check_count - failed_count, check_count);

	printf("Testing #3 ...\n");
	test_block_end();
	test_block_end_fragmented();
	printf("Completed testing #3: %d of %d checks passed\n", check_count - failed_count, check_count);

	printf("Testing #4 ...\n");
	test_split();
	test_headers();
	printf("Completed testing #4: %d of %d checks passed\n", check_count - failed_count, check_count);

	printf("Testing #5 ...\n");
	test_decode();
	printf("Completed testing #5: %d of %d checks passed\n", check_count - failed_count, check_count);

	printf("Testing #6 ...\n");
	test_parse_date();
	printf("Completed testing #6: %d of %d checks passed\n", check_count - failed_count, check_count);

	printf("Testing #7 ...\n");
	test_base64();
	printf("Completed testing #7: %d of %d checks passed\n", check_count - failed_count, check_count);

	if (failed_count > 0)
	{
		printf("Failed: %d of %d checks\n", failed_count, check_count);

		return -1;
	}

	printf("Done\n");

	return 0;
}
