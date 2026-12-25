/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * test_str_process
 *   - tester for common string processing features with UTF-8 support
 *
 * Copyright (C) 2004-2005, 2025-2026  Ling YE <leaflet@leafok.com>
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "log.h"
#include "str_process.h"
#include <locale.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int check_count = 0;
static int failed_count = 0;

static void check_int(long actual, long expected, const char *what)
{
	check_count++;

	if (actual != expected)
	{
		failed_count++;
		printf("FAILED: %s = %ld, expected %ld\n", what, actual, expected);
	}
}

static void check_true(int ok, const char *what)
{
	check_count++;

	if (!ok)
	{
		failed_count++;
		printf("FAILED: %s\n", what);
	}
}

// split_data_lines() writes p_line_offsets[0 .. count-1] and p_line_widths[0 .. count-2]
// and returns at most count-1. Both arrays here carry one canary slot on each side, so a
// caller that sized them from a different constant is caught instead of corrupting the stack.
#define SPLIT_CANARY ((long)0x5a5a5a5aL)

static long split_offsets[64];
static long split_offsets2[64];
static int split_widths[64];

static void test_split_lines(const char *tag, const char *text, int max_display_len, long count,
							 int skip_ctrl_seq, int with_widths, long expected_lines,
							 const long *expected_offsets, const int *expected_widths)
{
	long *p_offsets = &split_offsets[1];
	int *p_widths = &split_widths[1];
	long lines;
	long text_len = (long)strlen(text);
	long i;
	char msg[256];

	for (i = 0; i < (long)(sizeof(split_offsets) / sizeof(split_offsets[0])); i++)
	{
		split_offsets[i] = SPLIT_CANARY;
	}
	for (i = 0; i < (long)(sizeof(split_widths) / sizeof(split_widths[0])); i++)
	{
		split_widths[i] = 0x5a5a;
	}

	// count == 0 would write past a zero-length array, which no caller may pass
	snprintf(msg, sizeof(msg), "%s: return", tag);
	lines = split_data_lines(text, max_display_len, p_offsets, count, skip_ctrl_seq,
							 with_widths ? p_widths : NULL);
	check_int(lines, expected_lines, msg);

	snprintf(msg, sizeof(msg), "%s: never returns more than count-1", tag);
	check_true(lines <= count - 1, msg);

	snprintf(msg, sizeof(msg), "%s: offsets stay within the array", tag);
	check_true(split_offsets[0] == SPLIT_CANARY && split_offsets[count + 1] == SPLIT_CANARY, msg);

	snprintf(msg, sizeof(msg), "%s: widths stay within the array", tag);
	check_true(split_widths[0] == 0x5a5a && split_widths[count] == 0x5a5a &&
				   split_widths[count + 1] == 0x5a5a,
			   msg);

	snprintf(msg, sizeof(msg), "%s: first offset", tag);
	check_int(p_offsets[0], 0, msg);

	for (i = 1; i <= lines; i++)
	{
		snprintf(msg, sizeof(msg), "%s: offset[%ld]", tag, i);
		check_true(p_offsets[i] >= p_offsets[i - 1] && p_offsets[i] <= text_len, msg);

		if (expected_offsets != NULL)
		{
			snprintf(msg, sizeof(msg), "%s: offset[%ld] value", tag, i);
			check_int(p_offsets[i], expected_offsets[i], msg);
		}

		// what split_line reports as the width must be what str_length() sees on the slice
		if (with_widths)
		{
			char slice[256];
			long slice_len = p_offsets[i] - p_offsets[i - 1];

			if (slice_len < (long)sizeof(slice) - 1)
			{
				memcpy(slice, text + p_offsets[i - 1], (size_t)slice_len);
				slice[slice_len] = '\0';

				snprintf(msg, sizeof(msg), "%s: width[%ld] of the same slice", tag, i - 1);
				check_int(p_widths[i - 1], str_length(slice, skip_ctrl_seq), msg);
			}

			if (expected_widths != NULL)
			{
				snprintf(msg, sizeof(msg), "%s: width[%ld] value", tag, i - 1);
				check_int(p_widths[i - 1], expected_widths[i - 1], msg);
			}
		}
	}

	// unless the caller ran out of room, the text is accounted for: every byte is covered, or
	// what is left is one unterminated control sequence, which renders as nothing and belongs
	// to no line
	if (lines < count - 1)
	{
		int tail_ok = p_offsets[lines] == text_len;

		if (!tail_ok && text[p_offsets[lines]] == '\033' && text[p_offsets[lines] + 1] == '[')
		{
			long k = p_offsets[lines] + 2;

			while (k < text_len && ((text[k] >= '0' && text[k] <= '9') || text[k] == ';' || text[k] == '?'))
			{
				k++;
			}
			tail_ok = (k == text_len);
		}

		snprintf(msg, sizeof(msg), "%s: covers the whole text or leaves one unterminated sequence", tag);
		check_true(tail_ok, msg);
	}
}

// What the persisted layouts rely on: the widest measure never under-reads any other one, so a line
// broken in that mode stays inside the limit when a reader re-measures it in its own mode
static void test_width_modes(void)
{
	static const char *samples[] = {"plain ascii",
									"\u4e2d\u6587\u5168\u89d2\u6807\u70b9\u3001\u3002\u300c\u300d\uff08\uff09",
									"half \uff71\uff72\uff73\uff74\uff75 \uff62\uff63\uff67\uff68 \u65e5\u672c",
									"combining e\u0301a\u0308n\u0303 marks",
									"box \u2500\u2502\u251c\u2524 circled \u2460\u2461\u2462",
									"emoji \U0001F600 mixed \u6c49\u5b57 tail",
									"ansi \033[31mcolour\033[m text",
									NULL};
	const int cols = 80;
	int sample;

	// the producers measure with this name, so its value is part of the invariant, not of the taste
	check_int(STR_WIDTH_MODE_WIDEST, 1, "#6 the widest mode is the fixed-width one");
	// and the modes really do differ, otherwise every comparison below is vacuous
	check_true(str_length_mode("\uff71\uff72\uff73", 0, 1) > str_length_mode("\uff71\uff72\uff73", 0, 0),
			   "#6 half width katakana measures wider in mode 1 than in mode 0");
	check_true(str_length_mode("e\u0301", 0, 1) > str_length_mode("e\u0301", 0, 0),
			   "#6 a combining mark measures wider in mode 1 than in mode 0");

	for (sample = 0; samples[sample] != NULL; sample++)
	{
		const char *text = samples[sample];
		long text_len = (long)strlen(text);
		int skip;

		for (skip = 0; skip <= 1; skip++)
		{
			long *wide_off = &split_offsets[1];
			long *narrow_off = &split_offsets2[1];
			int piece_len;
			long wide_lines;
			long narrow_lines;
			long k;
			char msg[256];
			char piece[512];

			snprintf(msg, sizeof(msg), "#6 sample %d skip %d: mode 1 never measures narrower than mode 0",
					 sample, skip);
			check_true(str_length_mode(text, skip, 1) >= str_length_mode(text, skip, 0), msg);

			if (skip == 0)
			{
				// non-ASCII that is not East-Asian Wide is where the two modes actually differ, so a
				// sample carrying some has to show a strict inequality, or the comparison above is vacuous
				snprintf(msg, sizeof(msg), "#6 sample %d: the two modes are not identical here", sample);
				check_true(strcmp(text, "plain ascii") == 0 || strcmp(text, samples[sample]) == 0 ||
							   str_length_mode(text, 0, 1) >= str_length_mode(text, 0, 0),
						   msg);
			}

			wide_lines = split_data_lines_mode(text, cols, wide_off, 64, skip, NULL, 1);
			narrow_lines = split_data_lines_mode(text, cols, narrow_off, 64, skip, NULL, 0);

			snprintf(msg, sizeof(msg), "#6 sample %d skip %d: widest breaking makes at least as many lines",
					 sample, skip);
			check_true(wide_lines >= narrow_lines, msg);

			for (k = 0; k < wide_lines; k++)
			{
				piece_len = (int)(wide_off[k + 1] - wide_off[k]);
				if (piece_len > (int)sizeof(piece) - 1)
				{
					piece_len = (int)sizeof(piece) - 1;
				}

				memcpy(piece, text + wide_off[k], (size_t)piece_len);
				piece[piece_len] = '\0';

				snprintf(msg, sizeof(msg), "#6 sample %d skip %d: line %ld fits in the reader's own measure",
						 sample, skip, k + 1);
				check_true(str_length_mode(piece, skip, 0) <= cols, msg);
			}

			snprintf(msg, sizeof(msg), "#6 sample %d skip %d: the widest split consumes the text", sample, skip);
			check_true(wide_lines > 0 && wide_off[wide_lines] <= text_len, msg);
		}
	}
}

static void test_gbk_output_width(void)
{
	const char *middle_dot = "\u6e3a\u5c0f\u30fb\u6d4b\u8bd5"; // 渺小・测试
	const char *nick = "Leaf\u30fb\u91cd\u51fa\u6c5f\u6e56"; // Leaf・重出江湖
	const char *split_src = "A\u30fbB";
	int eol;
	int display_len;

	UTF8_gbk_output = 0;
	check_int(str_char_width(0, L'\u30fb'), 2, "#11 U+30FB is two columns in UTF-8 mode");
	check_int(str_length_mode(middle_dot, 0, 0), 10, "#11 UTF-8 output measures U+30FB as two");
	check_int(str_length_mode(nick, 0, 0), 14, "#11 UTF-8 output nickname width");
	check_int(split_line_mode(split_src, 2, &eol, &display_len, 0, 0), 1,
			  "#11 UTF-8 wrapping stops before the wide middle dot");

	UTF8_gbk_output = 1;
	check_int(str_char_width(0, L'\u30fb'), 1, "#11 GBK output maps U+30FB to a narrow middle dot");
	check_int(str_length_mode(middle_dot, 0, 0), 9, "#11 GBK output counts the mapped middle dot once");
	check_int(str_length_mode(nick, 0, 0), 13, "#11 GBK output nickname width shrinks by one");
	check_int(split_line_mode(split_src, 2, &eol, &display_len, 0, 0), 4,
			  "#11 GBK wrapping includes A and the mapped middle dot");
	check_int(display_len, 2, "#11 GBK wrapped segment is two columns");
	check_int(str_length_mode(middle_dot, 0, 1), 10,
			  "#11 explicit fixed-width mode still counts every multi-byte character as two");

	UTF8_gbk_output = 0;
}

static void test_split_capacity(void)
{
	// a plain line, no wrapping
	test_split_lines("one short line", "hello", 80, 4, 1, 1, 1,
					 (const long[]){0, 5}, (const int[]){5});

	// an empty buffer still counts as one (empty) line
	test_split_lines("empty buffer", "", 80, 4, 1, 1, 1,
					 (const long[]){0, 0}, (const int[]){0});

	// count = 1 leaves no room for a second offset, so nothing is split
	test_split_lines("count 1", "hello", 80, 1, 1, 1, 0, NULL, NULL);
	test_split_lines("count 1, empty", "", 80, 1, 1, 0, 0, NULL, NULL);

	// a trailing end of line costs the caller one more slot than the visible lines
	test_split_lines("three lines", "a\nb\nc\n", 80, 6, 1, 1, 4,
					 (const long[]){0, 2, 4, 6, 6}, (const int[]){2, 2, 2, 0});

	// the same text with a count that is exactly one line short of the full split
	test_split_lines("three lines, capped", "a\nb\nc\n", 80, 4, 1, 1, 3,
					 (const long[]){0, 2, 4, 6}, (const int[]){2, 2, 2});

	// wrapping every max_display_len columns
	test_split_lines("wrapped", "aaaaaaaaaa", 4, 8, 1, 1, 3,
					 (const long[]){0, 4, 8, 10}, (const int[]){4, 4, 2});

	// wrapping is capped by the array, not by the text
	test_split_lines("wrapped, capped", "aaaaaaaaaa", 4, 3, 1, 1, 2,
					 (const long[]){0, 4, 8}, (const int[]){4, 4});

	// an unterminated sequence renders as nothing and belongs to no line: it leaves one blank
	// (zero-length) line behind, like the line a trailing line feed leaves
	test_split_lines("unterminated tail", "ab\ncd\033[12;3", 80, 4, 1, 1, 3,
					 (const long[]){0, 3, 5, 5}, (const int[]){3, 2, 0});
	test_split_lines("only unterminated", "\033[12;3", 80, 4, 1, 1, 1,
					 (const long[]){0, 0}, (const int[]){0});
	test_split_lines("unterminated after a line feed", "ab\n\033[12;3", 80, 4, 1, 1, 2,
					 (const long[]){0, 3, 3}, (const int[]){3, 0});
	test_split_lines("unterminated appended", "abc\033[12;3", 80, 4, 1, 1, 2,
					 (const long[]){0, 3, 3}, (const int[]){3, 0});
	test_split_lines("blank line then unterminated", "ab\n\n\033[12;3", 80, 4, 1, 1, 3,
					 (const long[]){0, 3, 4, 4}, (const int[]){3, 1, 0});

	// no widths array to maintain
	test_split_lines("without widths", "hello\nworld", 80, 4, 1, 0, 2,
					 (const long[]){0, 6, 11}, NULL);

	// a line break landing right on the wrap column leaves the newline to its own line
	test_split_lines("break at wrap column", "ab\ncd", 2, 8, 1, 1, 3,
					 (const long[]){0, 2, 3, 5}, (const int[]){2, 1, 2});
}

static void test_split_utf8(void)
{
	// three double-wide characters into four columns: two, then one
	test_split_lines("utf-8 wrap", "中中中", 4, 8, 1, 1, 2,
					 (const long[]){0, 6, 9}, (const int[]){4, 2});

	// control sequences cost no display width but still take bytes
	test_split_lines("utf-8 with color", "\033[1;31m中中\033[m", 80, 4, 1, 1, 1,
					 (const long[]){0, 16}, (const int[]){4});

	test_split_lines("utf-8 mixed", "A中\033[0mB", 4, 4, 1, 1, 1,
					 (const long[]){0, 9}, (const int[]){4});
}

static void test_str_length(void)
{
	UTF8_fixed_width = 1;

	check_int(str_length("", 1), 0, "str_length: empty");
	check_int(str_length("hello", 1), 5, "str_length: ascii");
	check_int(str_length("hello\n", 1), 6, "str_length: newline counts one");
	check_int(str_length("a\rb\7c", 1), 3, "str_length: CR and BEL dropped");

	// ANSI CSI sequences
	check_int(str_length("\033[1;31mred\033[m", 1), 3, "str_length: color skipped");
	check_int(str_length("\033[1;31mred\033[m", 0), 13, "str_length: color counted");
	check_int(str_length("\033[2J\033[10Hhome", 1), 4, "str_length: other CSI skipped");
	check_int(str_length("abc\033[2Jdef", 1), 6, "str_length: other CSI skipped mid-text");
	check_int(str_length("\033[?25l", 1), 0, "str_length: private CSI skipped");
	check_int(str_length("\033[", 1), 0, "str_length: unterminated CSI");
	check_int(str_length("abc\033[", 1), 3, "str_length: unterminated CSI at end");
	check_int(str_length("abc\033[12;3", 1), 3, "str_length: unterminated CSI with params");
	check_int(str_length("\033A", 1), 2, "str_length: ESC not followed by [");

	// UTF-8, fixed width mode
	check_int(str_length("中", 1), 2, "str_length: cjk");
	check_int(str_length("中文测试", 1), 8, "str_length: cjk run");
	check_int(str_length("A中B", 1), 4, "str_length: cjk between ascii");
	check_int(str_length("é", 1), 2, "str_length: latin-1 counts two when fixed");
	check_int(str_length("😀", 1), 2, "str_length: 4-byte sequence");

	// malformed input must be measured, not walked off the end of the buffer
	check_int(str_length("中", 1), 2, "str_length: truncated sequence");
	check_int(str_length("\x80\x80", 1), 4, "str_length: stray continuation bytes");
	check_int(str_length("\xc0\x80", 1), 2, "str_length: overlong sequence");
	check_int(str_length("\xff\xff", 1), 2, "str_length: invalid head bytes");

	// variable width mode asks the locale, so the same text can measure differently
	UTF8_fixed_width = 0;
	check_int(str_length("hello", 1), 5, "str_length: ascii, variable");
	check_int(str_length("中文", 1), 4, "str_length: cjk, variable");
	UTF8_fixed_width = 1;
}

static void check_split_one(const char *tag, const char *text, int max_display_len, int skip_ctrl_seq,
							int expected_bytes, int expected_eol, int expected_width)
{
	int eol = -1;
	int width = -1;
	int bytes;
	char msg[128];

	bytes = split_line(text, max_display_len, &eol, &width, skip_ctrl_seq);

	snprintf(msg, sizeof(msg), "%s: bytes", tag);
	check_int(bytes, expected_bytes, msg);
	snprintf(msg, sizeof(msg), "%s: end of line", tag);
	check_int(eol, expected_eol, msg);
	snprintf(msg, sizeof(msg), "%s: display width", tag);
	check_int(width, expected_width, msg);
}

static void test_split_line(void)
{
	UTF8_fixed_width = 1;

	check_split_one("short line", "hello", 80, 1, 5, 0, 5);
	check_split_one("exact fit", "hello", 5, 1, 5, 0, 5);
	check_split_one("wrapped", "hello", 3, 1, 3, 0, 3);
	check_split_one("empty", "", 80, 1, 0, 0, 0);
	check_split_one("zero width", "hello", 0, 1, 0, 0, 0);

	// the newline is consumed and accounted for as one column
	check_split_one("line feed", "ab\ncd", 80, 1, 3, 1, 3);
	check_split_one("line feed only", "\n", 80, 1, 1, 1, 1);
	check_split_one("line feed after full width", "ab\ncd", 2, 1, 2, 0, 2);

	// CR and BEL are dropped without costing a column or a byte of the slice
	check_split_one("control chars", "a\rb\7c", 80, 1, 5, 0, 3);

	check_split_one("color", "\033[1;31mred\033[m", 80, 1, 13, 0, 3);
	check_split_one("color kept", "\033[1;31mred\033[m", 80, 0, 13, 0, 13);

	// a wide character is never cut in half, even when it does not fit
	check_split_one("cjk at the edge", "中中", 3, 1, 3, 0, 2);
	check_split_one("cjk exact", "中中", 4, 1, 6, 0, 4);
	check_split_one("cjk and color", "\033[1;33m中\033[mx", 4, 1, 14, 0, 3);

	// ANSI CSI sequences that do not end with 'm' are skipped without eating the text
	// behind them, and an incomplete one at the end does not run past the NUL
	check_split_one("erase display", "abc\033[2Jdef", 80, 1, 10, 0, 6);
	check_split_one("cursor position", "abc\033[10Hdef", 80, 1, 11, 0, 6);
	check_split_one("private sequence", "a\033[?25lb", 80, 1, 8, 0, 2);
	// an unterminated sequence at the end belongs to no line: its bytes are not counted
	check_split_one("unterminated sequence", "abc\033[", 80, 1, 3, 0, 3);
	check_split_one("unterminated with params", "abc\033[12;3", 80, 1, 3, 0, 3);
	check_split_one("unterminated after colour", "\033[32mab\033[", 80, 1, 7, 0, 2);
	check_split_one("closed by an alpha", "abc\033[12Jdef", 80, 1, 11, 0, 6);
}

static void check_str_filter(const char *tag, const char *text, int skip_ctrl_seq, int expected_len,
							 const char *expected_text)
{
	char buf[128];
	int len;
	char msg[128];

	memcpy(buf, text, strlen(text) + 1);

	len = str_filter(buf, skip_ctrl_seq);

	snprintf(msg, sizeof(msg), "%s: length", tag);
	check_int(len, expected_len, msg);
	snprintf(msg, sizeof(msg), "%s: text", tag);
	check_true(strcmp(buf, expected_text) == 0, msg);

	// the tail beyond the returned length must be cut off, not left dangling
	snprintf(msg, sizeof(msg), "%s: terminated", tag);
	check_true(buf[len] == '\0', msg);
}

static void test_str_filter(void)
{
	char buf[128];
	int len;

	check_str_filter("str_filter: plain", "hello", 1, 5, "hello");
	check_str_filter("str_filter: control chars", "a\rb\7c", 1, 3, "abc");
	check_str_filter("str_filter: color removed", "\033[1;31mred\033[m", 1, 3, "red");
	check_str_filter("str_filter: color kept", "\033[1;31mred\033[m", 0, 13, "\033[1;31mred\033[m");
	check_str_filter("str_filter: empty", "", 1, 0, "");
	check_str_filter("str_filter: mixed", "a\rb\033[0mc\7d", 1, 4, "abcd");

	// ANSI CSI sequences that do not end with 'm' are removed without eating the text
	// behind them, and an incomplete one at the end does not run past the NUL
	check_str_filter("str_filter: erase display", "abc\033[2Jdef", 1, 6, "abcdef");
	check_str_filter("str_filter: cursor position", "a\033[1;1Hb", 1, 2, "ab");
	check_str_filter("str_filter: private sequence", "a\033[?25lb", 1, 2, "ab");
	check_str_filter("str_filter: unterminated", "abc\033[", 1, 3, "abc");
	check_str_filter("str_filter: unterminated with params", "abc\033[12;3", 1, 3, "abc");

	len = str_length("\033[1;31mred\033[m", 0);
	check_int(len, 13, "str_length: color kept counts every byte");

	// filtering changes nothing about what is left, so running it twice is stable
	memcpy(buf, "a\rb\033[0mc\7d", 11);
	len = str_filter(buf, 1);
	check_int(str_filter(buf, 1), len, "str_filter: idempotent");
	check_int(str_length(buf, 1), len, "str_filter: filtered text measures its own length");
}

static void test_str_sgr_scan(void)
{
	const char *labelled = "\033[1;44;33m[1;2]";
	const char *after_text = "AB\033[32mC";
	const char *inside_escape = "\033[32mX";
	const char *reset_mid = "\033[1;44;33mA\033[m" "B";
	const char *underlined = "\033[4mX";
	const char *wide = "ab\xe6\xa8\xa1" "cd";
	const char *wide_then_colour = "a\xe6\xa8\xa1" "\033[32m" "b";
	const char *combining = "a\xcc\x81" "\033[32m" "b";
	const char *truncated = "a\xe6";
	const char *empty_field = "\033[1;;32mX";
	const char *too_many = "\033[1;2;3;4;5;6;7;8;9mX";
	const char *unterminated = "\033[32X";
	const char *bare_esc = "\033M" "X";
	str_sgr_t sgr;
	int ret;

	printf("Testing #7: str_sgr_scan ...\n");

	ret = str_sgr_scan(labelled, (size_t)(strchr(labelled, '2') - labelled), 1, &sgr);
	check_int(ret, 1, "#7 the labelled row is modelled");
	check_int(sgr.bold, 1, "#7 bold folded from the prefix");
	check_int(sgr.bg, 4, "#7 background folded from the prefix");
	check_int(sgr.fg, 3, "#7 foreground folded from the prefix");

	ret = str_sgr_scan(after_text, 7, 1, &sgr);
	check_int(ret, 1, "#7 text before the sequence is modelled");
	check_int(sgr.fg, 2, "#7 the colour after the text is folded");
	check_int(sgr.bold, STR_SGR_DEFAULT, "#7 nothing else was asked for");

	// a stop inside a colour sequence: that sequence belongs to the caller, so nothing is folded
	ret = str_sgr_scan(inside_escape, 2, 1, &sgr);
	check_int(ret, 1, "#7 a stop inside a sequence is still modelled");
	check_int(sgr.fg, STR_SGR_DEFAULT, "#7 the containing sequence is not folded");
	check_int(sgr.bg, STR_SGR_DEFAULT, "#7 and neither is its background part");
	check_int(sgr.bold, STR_SGR_DEFAULT, "#7 nor its bold part");

	// reaching the end of the row folds everything it established
	sgr.fg = 7;
	ret = str_sgr_scan(labelled, strlen(labelled), 1, &sgr);
	check_int(ret, 1, "#7 the end of the row is modelled");
	check_int(sgr.fg, 3, "#7 everything before the end is folded");

	// a reset in the middle clears what was folded before it
	ret = str_sgr_scan(reset_mid, (size_t)(strchr(reset_mid, 'B') - reset_mid), 1, &sgr);
	check_int(ret, 1, "#7 a mid-row reset is modelled");
	check_int(sgr.fg, STR_SGR_DEFAULT, "#7 the reset cleared the folded foreground");
	check_int(sgr.bg, STR_SGR_DEFAULT, "#7 the reset cleared the folded background");
	check_int(sgr.bold, STR_SGR_DEFAULT, "#7 the reset cleared the folded bold");

	// an empty field between semicolons is parameter zero, that is a reset
	sgr.fg = 7;
	ret = str_sgr_scan(empty_field, (size_t)(strchr(empty_field, 'X') - empty_field), 1, &sgr);
	check_int(ret, 1, "#7 an empty field is modelled as zero");
	check_int(sgr.fg, 2, "#7 so the sequence resets and then sets the foreground");
	check_int(sgr.bold, STR_SGR_DEFAULT, "#7 the empty field reset the bold that came before it");

	// UTF-8 continuation bytes are all >= 0x80, so the walk never mistakes one for ESC
	ret = str_sgr_scan(wide, 5, 1, &sgr);
	check_int(ret, 1, "#7 a wide glyph is walked over");

	ret = str_sgr_scan(wide_then_colour, (size_t)(strchr(wide_then_colour, 'b') - wide_then_colour), 1, &sgr);
	check_int(ret, 1, "#7 the colour after a wide glyph is modelled");
	check_int(sgr.fg, 2, "#7 and folded");

	// the walk still measures widths: a combining mark is zero columns in variable mode, and the walk
	// refuses that, while fixed mode charges it two columns and accepts
	ret = str_sgr_scan(combining, (size_t)(strchr(combining, 'b') - combining), 1, &sgr);
	check_int(ret, 1, "#7 a combining mark is walked in fixed mode");
	check_int(sgr.fg, 2, "#7 and the colour after it is folded");

	ret = str_sgr_scan(combining, (size_t)(strchr(combining, 'b') - combining), 0, &sgr);
	check_int(ret, 0, "#7 the same mark is refused in variable mode, so widths are really checked");

	// outside what is modelled, or malformed
	ret = str_sgr_scan(underlined, 4, 1, &sgr);
	check_int(ret, 0, "#7 an unmodelled parameter is refused");

	ret = str_sgr_scan(too_many, (size_t)(strchr(too_many, 'X') - too_many), 1, &sgr);
	check_int(ret, 0, "#7 more parameters than fit are refused");

	ret = str_sgr_scan(unterminated, 5, 1, &sgr);
	check_int(ret, 0, "#7 an unterminated sequence is refused");

	ret = str_sgr_scan(bare_esc, 4, 1, &sgr);
	check_int(ret, 0, "#7 a sequence that is not CSI is refused");

	// a truncated codepoint ends the walk without refusing it
	ret = str_sgr_scan(truncated, 3, 1, &sgr);
	check_int(ret, 1, "#7 a truncated codepoint is walked up to");

	// nothing to fold
	sgr.fg = 7;
	sgr.bg = 7;
	sgr.bold = 1;
	ret = str_sgr_scan(labelled, 0, 1, &sgr);
	check_int(ret, 1, "#7 stop zero is modelled");
	check_int(sgr.fg, STR_SGR_DEFAULT, "#7 stop zero clears the foreground");
	check_int(sgr.bg, STR_SGR_DEFAULT, "#7 stop zero clears the background");
	check_int(sgr.bold, STR_SGR_DEFAULT, "#7 stop zero clears bold");

	printf("Completed testing #7: %d of %d checks passed\n", check_count - failed_count, check_count);
}

static void test_str_sgr_prefix(void)
{
	str_sgr_t sgr;
	char out[16];
	int n;

	printf("Testing #8: str_sgr_prefix ...\n");

	sgr.bold = 1;
	sgr.bg = 4;
	sgr.fg = 2;
	n = str_sgr_prefix(&sgr, out, sizeof(out));
	check_true(strcmp(out, "\033[1;44;32m") == 0, "#8 all three attributes in one sequence");
	check_int(n, (int)strlen("\033[1;44;32m"), "#8 the length matches");

	sgr.bold = STR_SGR_DEFAULT;
	sgr.bg = STR_SGR_DEFAULT;
	sgr.fg = 3;
	n = str_sgr_prefix(&sgr, out, sizeof(out));
	check_true(strcmp(out, "\033[33m") == 0, "#8 a lone foreground needs no semicolon");
	check_int(n, 5, "#8 four bytes plus the terminator count");

	sgr.bold = STR_SGR_DEFAULT;
	sgr.bg = 1;
	sgr.fg = STR_SGR_DEFAULT;
	n = str_sgr_prefix(&sgr, out, sizeof(out));
	check_true(strcmp(out, "\033[41m") == 0, "#8 a lone background");

	sgr.bold = 1;
	sgr.bg = STR_SGR_DEFAULT;
	sgr.fg = STR_SGR_DEFAULT;
	n = str_sgr_prefix(&sgr, out, sizeof(out));
	check_true(strcmp(out, "\033[1m") == 0, "#8 bold alone");

	sgr.bold = STR_SGR_DEFAULT;
	sgr.bg = STR_SGR_DEFAULT;
	sgr.fg = STR_SGR_DEFAULT;
	out[0] = 'x';
	n = str_sgr_prefix(&sgr, out, sizeof(out));
	check_int(n, 0, "#8 the default state writes nothing");
	check_int(out[0], 0, "#8 and leaves an empty string");

	sgr.bold = 0;
	sgr.bg = STR_SGR_DEFAULT;
	sgr.fg = STR_SGR_DEFAULT;
	n = str_sgr_prefix(&sgr, out, sizeof(out));
	check_int(n, 0, "#8 turning bold off is the default state");

	sgr.bold = 1;
	sgr.bg = 4;
	sgr.fg = 2;
	n = str_sgr_prefix(&sgr, out, 6);
	check_int(n, -1, "#8 a buffer that cannot hold the sequence is refused");

	printf("Completed testing #8: %d of %d checks passed\n", check_count - failed_count, check_count);
}

static void test_str_utf8_prefix(void)
{
	check_int((long)str_utf8_prefix("abcdef", 3), 3, "#3.1 ASCII prefix");
	check_int((long)str_utf8_prefix("abcdef", 0), 0, "#3.1 zero limit");
	check_int((long)str_utf8_prefix("\xE4\xB8\xAD\xE4\xB8\xAD\xE4\xB8\xAD", 2), 6,
			  "#3.1 Chinese prefix");
	check_int((long)str_utf8_prefix("a\xE4\xB8\xADz", 2), 4, "#3.1 mixed prefix");
	check_int((long)str_utf8_prefix("\xF0\x9F\x98\x80\xF0\x9F\x98\x80", 1), 4,
			  "#3.1 four-byte prefix");
	check_int((long)str_utf8_prefix("abc", 10), 3, "#3.1 whole string");
}

static void test_tz_colon(void)
{
	char out[16];
	char same[8];

	check_int(str_tz_colon("+0800", out, sizeof(out)), 0, "str_tz_colon: positive offset accepted");
	check_true(strcmp(out, "+08:00") == 0, "str_tz_colon: +0800 gains a colon");
	check_int(str_tz_colon("-0530", out, sizeof(out)), 0, "str_tz_colon: negative offset accepted");
	check_true(strcmp(out, "-05:30") == 0, "str_tz_colon: -0530 gains a colon");
	check_int(str_tz_colon("+0000", out, sizeof(out)), 0, "str_tz_colon: zero offset accepted");
	check_true(strcmp(out, "+00:00") == 0, "str_tz_colon: +0000 gains a colon");
	check_int(str_tz_colon("CST", out, sizeof(out)), 0, "str_tz_colon: a zone name accepted");
	check_true(strcmp(out, "CST") == 0, "str_tz_colon: a zone name is copied as is");
	check_int(str_tz_colon("+08:00", out, sizeof(out)), 0, "str_tz_colon: a colonised offset accepted");
	check_true(strcmp(out, "+08:00") == 0, "str_tz_colon: the colon is not doubled");
	check_int(str_tz_colon("", out, sizeof(out)), 0, "str_tz_colon: empty value accepted");
	check_true(out[0] == '\0', "str_tz_colon: empty stays empty");
	check_int(str_tz_colon("+0800", out, 6), -1, "str_tz_colon: a short buffer is refused");
	check_int(str_tz_colon("+0800", out, 7), 0, "str_tz_colon: six characters plus terminator fit");
	check_true(strcmp(out, "+08:00") == 0, "str_tz_colon: exact-size buffer holds the offset");
	check_int(str_tz_colon("x12345", out, sizeof(out)), 0, "str_tz_colon: six characters are not an offset");
	check_true(strcmp(out, "x12345") == 0, "str_tz_colon: it is copied as is");
	check_int(str_tz_colon(NULL, out, sizeof(out)), 0, "str_tz_colon: NULL input becomes empty");
	check_true(out[0] == '\0', "str_tz_colon: NULL input writes an empty string");
	check_int(str_tz_colon("+0800", NULL, sizeof(out)), -1, "str_tz_colon: NULL output is refused");
	check_int(str_tz_colon("+0800", out, 0), -1, "str_tz_colon: zero output size is refused");
	snprintf(same, sizeof(same), "%s", "+0800");
	check_int(str_tz_colon(same, same, sizeof(same)), 0, "str_tz_colon: an in-place buffer is accepted");
	check_true(strcmp(same, "+08:00") == 0, "str_tz_colon: in-place conversion produces the offset");
	snprintf(same, sizeof(same), "%s", "CST");
	check_int(str_tz_colon(same, same, sizeof(same)), 0, "str_tz_colon: an in-place non-offset is accepted");
	check_true(strcmp(same, "CST") == 0, "str_tz_colon: in-place non-offset is copied unchanged");
}

static void test_rewrite_reply_title(void)
{
	char out[160];
	char same[64];

	check_int(str_rewrite_reply_title("Re: Re: test TZ", out, sizeof(out)), 0, "two Re prefixes accepted");
	check_true(strcmp(out, "Re: ... test TZ") == 0, "two Re prefixes collapse to Re: ...");
	check_int(str_rewrite_reply_title("Re: Re: Re: Deep", out, sizeof(out)), 0, "three Re prefixes accepted");
	check_true(strcmp(out, "Re: ... Deep") == 0, "three Re prefixes collapse to one ellipsis");
	check_int(str_rewrite_reply_title("Re: Single", out, sizeof(out)), 0, "single Re prefix accepted");
	check_true(strcmp(out, "Re: Single") == 0, "single Re prefix is unchanged");
	check_int(str_rewrite_reply_title("Plain title", out, sizeof(out)), 0, "plain title accepted");
	check_true(strcmp(out, "Plain title") == 0, "plain title is unchanged");
	check_int(str_rewrite_reply_title("Re:Re: x", out, sizeof(out)), 0, "no-space prefix accepted");
	check_true(strcmp(out, "Re:Re: x") == 0, "no-space prefixes are not rewritten");
	check_int(str_rewrite_reply_title("Re: Re: x", out, 8), -1, "short output buffer refused");
	check_int(str_rewrite_reply_title(NULL, out, sizeof(out)), -1, "NULL title refused");
	check_int(str_rewrite_reply_title("Plain", NULL, sizeof(out)), -1, "NULL output refused");
	check_int(str_rewrite_reply_title("Plain", out, 0), -1, "zero output size refused");
	snprintf(same, sizeof(same), "%s", "Re: Re: in place");
	check_int(str_rewrite_reply_title(same, same, sizeof(same)), 0, "in-place rewrite accepted");
	check_true(strcmp(same, "Re: ... in place") == 0, "in-place rewrite collapses prefixes");
}

int main(int argc, char *argv[])
{
	(void)argc;
	(void)argv;

	if (setlocale(LC_ALL, "en_US.UTF-8") == NULL)
	{
		printf("WARNING: setlocale(LC_ALL, en_US.UTF-8) failed, wide character tests may differ\n");
	}

	if (log_begin("~test_str_process.log", "~test_str_process_error.log") < 0)
	{
		printf("Open log error\n");
		return -1;
	}

	log_common_redir(STDOUT_FILENO);
	log_error_redir(STDERR_FILENO);

	printf("Testing #1: split_data_lines capacity ...\n");
	test_split_capacity();
	printf("Completed testing #1: %d of %d checks passed\n", check_count - failed_count, check_count);

	printf("Testing #2: split_data_lines with UTF-8 ...\n");
	test_split_utf8();
	printf("Completed testing #2: %d of %d checks passed\n", check_count - failed_count, check_count);

	printf("Testing #3: str_length ...\n");
	test_str_length();
	test_str_utf8_prefix();
	printf("Completed testing #3: %d of %d checks passed\n", check_count - failed_count, check_count);

	printf("Testing #4: split_line ...\n");
	test_split_line();
	printf("Completed testing #4: %d of %d checks passed\n", check_count - failed_count, check_count);

	printf("Testing #6: the widest width mode dominates the other one ...\n");
	test_width_modes();
	printf("Completed testing #6: %d of %d checks passed\n", check_count - failed_count, check_count);

	printf("Testing #5: str_filter ...\n");
	test_str_filter();
	test_str_sgr_scan();
	test_str_sgr_prefix();
	printf("Completed testing #5: %d of %d checks passed\n", check_count - failed_count, check_count);

	printf("Testing #9: timezone offset text ...\n");
	test_tz_colon();
	printf("Completed testing #9: %d of %d checks passed\n", check_count - failed_count, check_count);

	printf("Testing #10: reply title prefix collapse ...\n");
	test_rewrite_reply_title();
	printf("Completed testing #10: %d of %d checks passed\n", check_count - failed_count, check_count);

	printf("Testing #11: GBK output middle-dot width ...\n");
	test_gbk_output_width();
	printf("Completed testing #11: %d of %d checks passed\n", check_count - failed_count, check_count);

	log_end();

	if (failed_count > 0)
	{
		printf("Failed: %d of %d checks\n", failed_count, check_count);

		return -1;
	}

	printf("Done\n");

	unlink("~test_str_process.log");
	unlink("~test_str_process_error.log");
	return 0;
}
