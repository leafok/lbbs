/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * test_base64
 *   - tester for base64_encode() / base64_decode()
 *
 * Copyright (C) 2004-2005, 2025-2026  Ling YE <leaflet@leafok.com>
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "base64.h"
#include <stdio.h>
#include <string.h>

static int check_count = 0;
static int failed_count = 0;

static void check_int(long long actual, long long expected, const char *what)
{
	check_count++;

	if (actual != expected)
	{
		failed_count++;
		printf("FAILED: %s = %lld, expected %lld\n", what, actual, expected);
	}
}

static void check_str(const char *actual, const char *expected, const char *what)
{
	check_count++;

	if (strcmp(actual, expected) != 0)
	{
		failed_count++;
		printf("FAILED: %s = [%s], expected [%s]\n", what, actual, expected);
	}
}

static void test_encode_vectors(void)
{
	char out[128];
	size_t len;

	printf("Testing #1: RFC 4648 encode vectors ...\n");

	len = base64_encode((const unsigned char *)"", 0, out, sizeof(out));
	check_int((long long)len, 0, "empty input length");
	check_str(out, "", "empty input output");

	len = base64_encode((const unsigned char *)"f", 1, out, sizeof(out));
	check_int((long long)len, 4, "single byte length");
	check_str(out, "Zg==", "single byte output");

	len = base64_encode((const unsigned char *)"fo", 2, out, sizeof(out));
	check_int((long long)len, 4, "two bytes length");
	check_str(out, "Zm8=", "two bytes output");

	len = base64_encode((const unsigned char *)"foo", 3, out, sizeof(out));
	check_int((long long)len, 4, "three bytes length");
	check_str(out, "Zm9v", "three bytes output");

	len = base64_encode((const unsigned char *)"foob", 4, out, sizeof(out));
	check_int((long long)len, 8, "four bytes length");
	check_str(out, "Zm9vYg==", "four bytes output");

	len = base64_encode((const unsigned char *)"foobar", 6, out, sizeof(out));
	check_int((long long)len, 8, "six bytes length");
	check_str(out, "Zm9vYmFy", "six bytes output");

	// Capacity must include the trailing NUL: exactly need bytes fails, need + 1 succeeds
	check_int((long long)base64_encode((const unsigned char *)"foo", 3, out, 4), -1,
			  "capacity without room for NUL is refused");
	len = base64_encode((const unsigned char *)"foo", 3, out, 5);
	check_int((long long)len, 4, "capacity of need + 1 succeeds");
	check_str(out, "Zm9v", "output at the exact capacity");
	check_int((long long)base64_encode((const unsigned char *)"", 0, out, 0), -1,
			  "zero capacity is refused even for empty input");
	len = base64_encode((const unsigned char *)"", 0, out, 1);
	check_int((long long)len, 0, "capacity 1 holds the empty output");
	check_str(out, "", "empty output is NUL terminated");

	// Every alphabet value through the three-byte path
	{
		unsigned char all[48];
		const char alphabet[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
		int i;

		for (i = 0; i < 48; i++)
		{
			all[i] = (unsigned char)((i * 7 + 3) & 0xff);
		}
		len = base64_encode(all, sizeof(all), out, sizeof(out));
		check_int((long long)len, 64, "48 bytes encode to 64 chars");
		check_int((long long)strlen(out), 64, "encoded length matches");

		// decoding the full alphabet exercises every value mapping, and re-encoding restores it
		{
			unsigned char decoded[64];
			char reencoded[128];
			ssize_t dlen = base64_decode(alphabet, sizeof(alphabet) - 1, decoded, sizeof(decoded));

			check_int((long long)dlen, 48, "all 64 alphabet symbols decode to 48 bytes");
			check_int((long long)base64_encode(decoded, (size_t)dlen, reencoded, sizeof(reencoded)), 64,
					  "re-encode length");
			check_str(reencoded, alphabet, "re-encoded alphabet round trip");
		}
	}
}

static void test_decode_vectors(void)
{
	unsigned char out[64];
	ssize_t len;

	printf("Testing #2: decode vectors ...\n");

	len = base64_decode("", 0, out, sizeof(out));
	check_int((long long)len, 0, "empty input decodes to 0 bytes");

	len = base64_decode("Zg==", 4, out, sizeof(out));
	check_int((long long)len, 1, "one byte length");
	check_int(out[0], 'f', "one byte value");

	len = base64_decode("Zm8=", 4, out, sizeof(out));
	check_int((long long)len, 2, "two bytes length");
	check_int(memcmp(out, "fo", 2), 0, "two bytes value");

	len = base64_decode("Zm9v", 4, out, sizeof(out));
	check_int((long long)len, 3, "three bytes length");
	check_int(memcmp(out, "foo", 3), 0, "three bytes value");

	len = base64_decode("Zm9vYmFy", 8, out, sizeof(out));
	check_int((long long)len, 6, "six bytes length");
	check_int(memcmp(out, "foobar", 6), 0, "six bytes value");

	// Whitespace is skipped anywhere; padding stops decoding and trailing bytes are ignored
	len = base64_decode(" Zm9v\r\n\tYmFy ", 12, out, sizeof(out));
	check_int((long long)len, 6, "whitespace ignored");
	check_int(memcmp(out, "foobar", 6), 0, "whitespace ignored value");

	len = base64_decode("Zg==tail", 8, out, sizeof(out));
	check_int((long long)len, 1, "padding stops decoding");
	check_int(out[0], 'f', "value before padding");

	// Unpadded final group
	len = base64_decode("Zm", 2, out, sizeof(out));
	check_int((long long)len, 1, "unpadded two chars decode to one byte");
	check_int(out[0], 'f', "unpadded two chars value");
	len = base64_decode("Zm8", 3, out, sizeof(out));
	check_int((long long)len, 2, "unpadded three chars decode to two bytes");
	check_int(memcmp(out, "fo", 2), 0, "unpadded three chars value");

	// Invalid input
	check_int((long long)base64_decode("!", 1, out, sizeof(out)), -1, "invalid character is rejected");
	check_int((long long)base64_decode("Zm9v!", 5, out, sizeof(out)), -1, "invalid character after a full quad");
	check_int((long long)base64_decode("Z", 1, out, sizeof(out)), -1, "single trailing symbol is rejected");
	check_int((long long)base64_decode("Zm9vA", 5, out, sizeof(out)), -1, "single symbol of a second quad is rejected");
	check_int((long long)base64_decode("\x00", 1, out, sizeof(out)), -1, "NUL byte is not base64");

	// Output capacity
	check_int((long long)base64_decode("Zm9v", 4, out, 2), -1, "quad that does not fit is rejected");
	len = base64_decode("Zm9v", 4, out, 3);
	check_int((long long)len, 3, "exact capacity succeeds");
	check_int((long long)base64_decode("Zg==", 4, out, 0), -1, "one byte needs one byte of room");
	check_int((long long)base64_decode("Zm8=", 4, out, 1), -1, "two bytes need two bytes of room");
	len = base64_decode("Zm8=", 4, out, 2);
	check_int((long long)len, 2, "two bytes fit exact capacity");
}

static void test_roundtrip(void)
{
	unsigned char in[64];
	unsigned char decoded[64];
	char encoded[128];
	size_t n;
	size_t i;
	ssize_t dlen;

	printf("Testing #3: round trips ...\n");

	for (i = 0; i < sizeof(in); i++)
	{
		in[i] = (unsigned char)((i * 37 + 11) & 0xff);
	}

	for (n = 0; n <= sizeof(in); n++)
	{
		size_t elen = base64_encode(in, n, encoded, sizeof(encoded));

		if (elen == (size_t)-1)
		{
			check_int(1, 0, "round trip encode failed");
			continue;
		}
		dlen = base64_decode(encoded, elen, decoded, sizeof(decoded));
		check_int((long long)dlen, (long long)n, "round trip length");
		if (dlen >= 0 && memcmp(in, decoded, (size_t)dlen) != 0)
		{
			check_int(1, 0, "round trip bytes differ");
		}
	}
	check_count++;
}

int main(int argc, char *argv[])
{
	(void)argc;
	(void)argv;

	test_encode_vectors();
	test_decode_vectors();
	test_roundtrip();

	printf("base64: %d of %d checks passed\n", check_count - failed_count, check_count);

	return (failed_count == 0 ? 0 : 1);
}
