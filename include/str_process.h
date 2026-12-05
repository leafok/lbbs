/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * str_process
 *   - common string processing features with UTF-8 support
 *
 * Copyright (C) 2004-2026  Leaflet <leaflet@leafok.com>
 */

#ifndef _STR_PROCESS_H_
#define _STR_PROCESS_H_

#include <stdio.h>
#include <wchar.h>

enum str_process_constant_t
{
	MAX_SPLIT_FILE_LINES = 65536,
};

extern int UTF8_fixed_width;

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

extern int str_length(const char *str, int skip_ctrl_seq);

extern int split_line(const char *buffer, int max_display_len, int *p_eol, int *p_display_len, int skip_ctrl_seq);

// p_line_widths may be NULL. Otherwise, the widths of each line will be store into the pointed array
extern long split_data_lines(const char *p_buf, int max_display_len, long *p_line_offsets, long line_offsets_count,
							 int skip_ctrl_seq, int *p_line_widths);

extern int str_filter(char *buffer, int skip_ctrl_seq);

#endif //_STR_PROCESS_H_
