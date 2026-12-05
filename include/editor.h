/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * editor
 *   - user interactive full-screen text editor
 *
 * Copyright (C) 2004-2026  Leaflet <leaflet@leafok.com>
 */

#ifndef _EDITOR_H_
#define _EDITOR_H_

#include "screen.h"

enum editor_constant_t
{
	MAX_EDITOR_DATA_LINES = 65536,
	MAX_EDITOR_DATA_LINE_LENGTH = 1024,
};

struct editor_data_t
{
	char *p_display_lines[MAX_EDITOR_DATA_LINES];
	long display_line_lengths[MAX_EDITOR_DATA_LINES]; // string length of display line
	int display_line_widths[MAX_EDITOR_DATA_LINES];	  // display width of display line
	long display_line_total;
	int cols; // width the display lines were split at
	// the width mode the display lines were split under, so the cursor maths cannot
	// disagree with the wrapping while the caller's own setting changes
	int utf8_fixed_width;
};
typedef struct editor_data_t EDITOR_DATA;

struct editor_ctx_t
{
	int reach_begin;
	int reach_end;
	long line_cursor;
	// copied from the document so the status hints name the width mode the display
	// lines were actually split under
	int utf8_fixed_width;
	char msg[MSG_EXT_MAX_LEN];
};
typedef struct editor_ctx_t EDITOR_CTX;

extern int editor_memory_pool_init(void);
extern void editor_memory_pool_cleanup(void);

extern EDITOR_DATA *editor_data_load(const char *p_data);
extern long editor_data_save(const EDITOR_DATA *p_editor_data, char *p_data, size_t buf_len);
extern void editor_data_cleanup(EDITOR_DATA *p_editor_data);

// Re-split the same text at another width, in place. On failure the text is kept at the
// previous width and -1 is returned; -2 means the text could not be re-loaded at all.
extern int editor_data_reload(EDITOR_DATA *p_editor_data, int cols);

extern int editor_display(EDITOR_DATA *p_editor_data);

extern int editor_data_insert(EDITOR_DATA *p_editor_data, long *p_display_line, long *p_offset,
							  const char *str, int str_len, long *p_last_updated_line);

extern int editor_data_delete(EDITOR_DATA *p_editor_data, long *p_display_line, long *p_offset,
							  long *p_last_updated_line, int del_line, int exclude_lf);

#endif //_EDITOR_H_
