/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * str_process
 *   - common string processing features with UTF-8 support
 *
 * Copyright (C) 2004-2005, 2025-2026  Ling YE <leaflet@leafok.com>
 */

#ifndef _STR_PROCESS_H_
#define _STR_PROCESS_H_

#include <stdio.h>
#include <wchar.h>
#include <stddef.h>

enum str_process_constant_t
{
	MAX_SPLIT_FILE_LINES = 65536,
};

extern int UTF8_fixed_width;

// Non-zero when the session output charset is GBK. In variable-width mode U+30FB is
// emitted as U+00B7 (GBK A1 A4), so it measures one column instead of wcwidth()'s two.
extern int UTF8_gbk_output;

// Layout that is stored and later shown to other processes is measured in this mode: a fixed-width
// measure counts every non-ASCII character as two columns, which is the largest value wcwidth() can
// return, so any reader's own measure of the same text is equal or narrower and a stored line can
// never run past the reader's screen.
#define STR_WIDTH_MODE_WIDEST 1

// Columns one decoded character occupies under a width mode: a fixed-width terminal counts every
// non-ASCII character as two, a variable-width one asks wcwidth(). Every site that measures text goes
// through these two, so the fallback for an undecodable character is decided once.
extern int str_char_width(int utf8_fixed_width, wchar_t wc);
extern int str_char_width_undecoded(int utf8_fixed_width);

// The same three measurements with the width mode supplied by the caller, so a document keeps being
// laid out under the mode it was built with instead of whatever the process setting says now
extern int str_length_mode(const char *str, int skip_ctrl_seq, int utf8_fixed_width);
extern int split_line_mode(const char *buffer, int max_display_len, int *p_eol, int *p_display_len, int skip_ctrl_seq, int utf8_fixed_width);
extern long split_data_lines_mode(const char *p_buf, int max_display_len, long *p_line_offsets, long line_offsets_count,
								  int skip_ctrl_seq, int *p_line_widths, int utf8_fixed_width);

// A string that carries SGR colour sequences can be written only in part, as long as the writer
// starts at an atom boundary and restores the attributes that the skipped prefix established.
enum
{
	// no opinion: the terminal sits at its default because a writer ended with a reset
	STR_SGR_DEFAULT = -1,
	STR_SGR_PARAMS_MAX = 8,
};

typedef struct
{
	int fg;	  // 0..7, or STR_SGR_DEFAULT
	int bg;	  // 0..7, or STR_SGR_DEFAULT
	int bold; // 1 for bold, otherwise STR_SGR_DEFAULT
} str_sgr_t;

extern int str_sgr_scan(const char *p_text, size_t byte_pos, int utf8_fixed_width, str_sgr_t *p_sgr);
extern int str_sgr_prefix(const str_sgr_t *p_sgr, char *p_out, size_t out_size);

// Returns the byte length of the longest prefix with at most max_chars UTF-8 code points
extern size_t str_utf8_prefix(const char *str, size_t max_chars);

extern int str_length(const char *str, int skip_ctrl_seq);

extern int split_line(const char *buffer, int max_display_len, int *p_eol, int *p_display_len, int skip_ctrl_seq);

// p_line_widths may be NULL. Otherwise, the widths of each line will be store into the pointed array
extern long split_data_lines(const char *p_buf, int max_display_len, long *p_line_offsets, long line_offsets_count,
							 int skip_ctrl_seq, int *p_line_widths);

extern int str_filter(char *buffer, int skip_ctrl_seq);

// strftime("%z") writes an offset as +HHMM while the web side prints +HH:MM; insert the colon
// when the value is an offset and copy anything else (a zone name, an offset that has one) as is
// Returns 0 on success, or -1 when out is NULL, out_len is 0, or the result does not fit
extern int str_tz_colon(const char *tz, char *out, size_t out_len);

// Collapse two or more leading "Re: " prefixes into a single "Re: ... " prefix
// Returns 0 on success, or -1 when an argument is NULL or the result does not fit
extern int str_rewrite_reply_title(const char *title, char *out, size_t out_len);

#endif //_STR_PROCESS_H_
