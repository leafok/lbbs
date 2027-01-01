/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * screen
 *   - advanced telnet-based user interactive input / output features
 *
 * Copyright (C) 2004-2005, 2025-2027  Ling YE <leaflet@leafok.com>
 */

#ifndef _SCREEN_H_
#define _SCREEN_H_

#include "io.h"
#include <stddef.h>

extern const char CTRL_SEQ_CLR_LINE[];

enum display_constant_t
{
   MSG_EXT_MAX_LEN = 400,
   SCREEN_LIST_ROWS_MAX = SCREEN_ROWS_MAX - 4,
};

struct display_ctx_t
{
   int reach_begin;
   int reach_end;
   long line_top;
   long line_bottom;
   char msg[MSG_EXT_MAX_LEN];
};
typedef struct display_ctx_t DISPLAY_CTX;

typedef int (*display_data_key_handler)(int *p_key, DISPLAY_CTX *p_ctx);

extern void moveto(int row, int col);
extern void clrtoeol(void);
extern void clrline(int line_begin, int line_end);
extern void clrtobot(int line_begin);
extern void clrregion(int line_begin, int line_end);
extern void clearscr(void);
extern int screen_wait_min_size(void);
extern int screen_list_rows(void);

extern int press_any_key(void);
extern int press_any_key_ex(const char *msg, int sec);
extern int press_any_key_no_prompt(int sec);

extern void set_input_echo(int echo);

typedef int (*str_input_handler)(char *buffer, int key, void *p_ctx);

extern int str_input(char *buffer, int buffer_length, enum io_echo_t echo_mode);
// Like str_input(), but calls handler(buffer, key, p_ctx) for every non-timeout key after
// applying any buffer change; a non-zero return continues waiting for input, zero stops it.
extern int str_input_ex(char *buffer, int buffer_length, enum io_echo_t echo_mode,
                        str_input_handler handler, void *p_ctx);
extern int get_data(int row, int col, char *prompt, char *buffer, int buffer_length, int max_display_len);
// Like get_data(), but when p_resized is non-NULL a KEY_RESIZE returns the current buffer
// length with *p_resized set instead of redrawing the input line internally, so the caller
// can redraw a fixed layout and call get_data_ex() again with the same buffer.
extern int get_data_ex(int row, int col, char *prompt, char *buffer, int buffer_length,
                       int max_display_len, int *p_resized);

// eof_exit = 0 : Do not exit at EOF
//            1 : Prompt for any key at EOF, then exit
//            2 : Exit at EOF without prompt
extern int display_data(const void *p_data, long display_line_total, const long *p_line_offsets, int eof_exit,
                        display_data_key_handler key_handler, const char *help_filename);

// Like display_data(), but also reports the top line: on entry *p_line_start is the line
// shown first, and KEY_RESIZE returns after storing the line that was on top so that a
// caller can re-split its data at the new width and resume from the same place.
extern int display_data_ex(const void *p_data, long display_line_total, const long *p_line_offsets, int eof_exit,
                           display_data_key_handler key_handler, const char *help_filename, long *p_line_start);

extern int display_file(const char *filename, int eof_exit);

extern int display_file_key_handler(int *p_key, DISPLAY_CTX *p_ctx);

extern int show_top(const char *str_left, const char *str_center, const char *str_right);
extern int show_bottom(const char *msg);

extern int show_active_board(void);

#endif //_SCREEN_H_
