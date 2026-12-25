/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * io
 *   - basic terminal-based user input / output features
 *
 * Copyright (C) 2004-2005, 2025-2026  Ling YE <leaflet@leafok.com>
 */

#ifndef _IO_H_
#define _IO_H_

#include <iconv.h>
#include <stdio.h>

enum io_key_t
{
    CR = '\r',
    LF = '\n',
    BACKSPACE = '\b',
    BELL = '\7',
    KEY_TAB = '\t',
    KEY_ESC = '\033',
    KEY_SPACE = '\040',

    // Expand key
    KEY_NULL = 0xffff,
    KEY_TIMEOUT = 0xfffe,
    KEY_RESIZE = 0xfffd,
    KEY_CONTROL = 0xff,
    KEY_BACKSPACE = 0x7f,
    KEY_UP = 0x0101,
    KEY_DOWN = 0x0102,
    KEY_RIGHT = 0x0103,
    KEY_LEFT = 0x0104,
    KEY_HOME = 0x0201,
    KEY_INS = 0x0202,
    KEY_DEL = 0x0203,
    KEY_END = 0x0204,
    KEY_PGUP = 0x0205,
    KEY_PGDN = 0x0206,

    KEY_F1 = 0x0207,
    KEY_F2 = 0x0208,
    KEY_F3 = 0x0209,
    KEY_F4 = 0x020a,
    KEY_F5 = 0x020b,
    KEY_F6 = 0x020c,
    KEY_F7 = 0x020d,
    KEY_F8 = 0x020e,
    KEY_F9 = 0x020f,
    KEY_F10 = 0x0210,
    KEY_F11 = 0x0211,
    KEY_F12 = 0x0212,

    KEY_SHIFT_F1 = 0x0213,
    KEY_SHIFT_F2 = 0x0214,
    KEY_SHIFT_F3 = 0x0215,
    KEY_SHIFT_F4 = 0x0216,
    KEY_SHIFT_F5 = 0x0217,
    KEY_SHIFT_F6 = 0x0218,
    KEY_SHIFT_F7 = 0x0219,
    KEY_SHIFT_F8 = 0x021a,
    KEY_SHIFT_F9 = 0x021b,
    KEY_SHIFT_F10 = 0x021c,
    KEY_SHIFT_F11 = 0x021d,
    KEY_SHIFT_F12 = 0x021e,

    KEY_CTRL_F1 = 0x021f,
    KEY_CTRL_F2 = 0x0220,
    KEY_CTRL_F3 = 0x0221,
    KEY_CTRL_F4 = 0x0222,
    KEY_CTRL_F5 = 0x0223,
    KEY_CTRL_F6 = 0x0224,
    KEY_CTRL_F7 = 0x0225,
    KEY_CTRL_F8 = 0x0226,
    KEY_CTRL_F9 = 0x0227,
    KEY_CTRL_F10 = 0x0228,
    KEY_CTRL_F11 = 0x0229,
    KEY_CTRL_F12 = 0x022a,

    KEY_CTRL_UP = 0x0230,
    KEY_CTRL_DOWN = 0x0231,
    KEY_CTRL_RIGHT = 0x0232,
    KEY_CTRL_LEFT = 0x0233,
    KEY_CTRL_HOME = 0x0234,
    KEY_CTRL_END = 0x0235,
};

#define Ctrl(C) ((C) - 'A' + 1)

enum io_echo_t
{
    NOECHO = 0,
    DOECHO = 1,
};

enum io_iconv_t
{
    CHARSET_MAX_LEN = 20,
};

enum io_screen_limit_t
{
    SCREEN_ROWS_MIN = 24,
    SCREEN_COLS_MIN = 80,
    SCREEN_ROWS_MAX = 200,
    SCREEN_COLS_MAX = 240,
};

// Working terminal size of this session. Values below the minimum or above the
// maximum are clamped, and io_screen_too_small() reports the unclamped client size.
// The size changes only inside io_screen_take_resize(), right before igetch()
// reports KEY_RESIZE, so a reader never observes a new grid mid-iteration.
extern int screen_rows;
extern int screen_cols;

extern const char BBS_default_charset[CHARSET_MAX_LEN + 1];
extern char stdio_charset[CHARSET_MAX_LEN + 1];

// Identity conversion handle: callers bypass the conversion buffers and copy bytes directly
#define IO_ICONV_IDENTITY ((iconv_t)(-2))

extern int io_screen_set_size(int rows, int cols);
extern int io_screen_take_resize(void);
extern int io_screen_too_small(void);

// Last terminal size reported by the client, without clamping. Relaying
// sessions forward this so a remote end can apply its own minimum size.
extern void io_screen_get_client_size(int *rows, int *cols);

// Strip telnet commands from a raw input chunk in place, returning the number of bytes kept.
// An SB NAWS subnegotiation updates the screen size through io_screen_set_size().
extern int io_telnet_input_filter(unsigned char *buf, int len);

// The terminal type the client announced, empty when it announced nothing. The bound matches the
// telnet subnegotiation buffer, which is the longest name that can arrive.
enum
{
    TERMINAL_NAME_MAX = 32,
};

extern char io_client_term[TERMINAL_NAME_MAX];
extern void io_client_term_set(const char *p_name);

extern int io_telnet_negotiate(const unsigned char *p_buf, size_t len);

extern int io_init(void);
extern void io_cleanup(void);

extern int prints(const char *format, ...);
extern int outc(char c);
extern int iflush(void);

extern int igetch(int timeout);
extern int igetch_t(int sec);
extern void igetch_reset(void);

// Set when igetch() returns KEY_ESC for an ESC x pair: the byte x that followed
// ESC. KEY_ESC itself for ESC ESC, 0 for a plain ESC.
extern int KEY_ESC_arg;

// legacy_gbk: map U+30FB to U+00B7 and U+2015 to U+2014 before UTF-8 to GBK output
extern int io_buf_conv(iconv_t cd, char *p_buf, int *p_buf_len, int *p_buf_offset, char *p_conv, size_t conv_size, int *p_conv_len, int legacy_gbk);

// A write that produced no bytes has to answer the same question in io.c and in the bbsnet relay:
// is the peer gone, or is the transport merely refusing more data for now. An SSH channel that is
// neither at EOF nor closed only has a full window - libssh reports that as a zero-length write
// rather than an error - so its caller keeps the queue and waits to be writable again. A socket
// that accepts nothing has no peer left.
static inline int io_write_peer_gone(int is_ssh, int channel_eof, int channel_closed)
{
    if (is_ssh == 0)
    {
        return 1;
    }

    return (channel_eof != 0 || channel_closed != 0) ? 1 : 0;
}
extern int io_conv_init(const char *charset);
extern int io_conv_cleanup(void);

#endif //_IO_H_
