/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * test_io
 *   - tester for io_buf_conv()
 *
 * Copyright (C) 2004-2005, 2025-2026  Ling YE <leaflet@leafok.com>
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "common.h"
#include "io.h"
#include "log.h"
#include <errno.h>
#include <fcntl.h>
#include <iconv.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <string.h>
#include <unistd.h>
#include <sys/socket.h>
#include <sys/wait.h>

// io_buf_conv(), io_screen_set_size() and the telnet input filter are pure buffer
// and state handling. igetch() reads its input stream, so its cases feed STDIN_FILENO
// from a pipe; the rest of io.c (prints/outc/iflush) needs a TTY to observe.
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

static void check_str(const char *actual, const char *expected, const char *what)
{
	check_count++;

	if (strcmp(actual, expected) != 0)
	{
		failed_count++;
		printf("FAILED: %s = [%s], expected [%s]\n", what, actual, expected);
	}
}

static void section_report(int n)
{
	printf("Completed testing #%d: %d of %d checks passed\n", n, check_count - failed_count, check_count);
}

// The buffer contract of io_buf_conv(): p_buf holds *p_buf_len bytes, the scan resumes
// at *p_buf_offset, and produced bytes land at p_conv[*p_conv_len .. conv_size). The
// helper runs one call and returns the exit code so a caller can inspect the mutated
// length and offset fields.
static void test_null(void)
{
	char in[8] = "abc";
	char out[8];
	int in_len = 3, in_off = 0, out_len = 0;
	iconv_t cd;
	int ret;

	printf("Testing #1 ...\n");

	cd = iconv_open("UTF-8", "UTF-8");
	check_true(cd != (iconv_t)(-1), "iconv_open(UTF-8, UTF-8) available on this host");

	if (cd == (iconv_t)(-1))
	{
		section_report(1);

		return;
	}

	ret = io_buf_conv(cd, NULL, &in_len, &in_off, out, sizeof(out), &out_len, 0);
	check_int(ret, -1, "io_buf_conv() rejects a NULL p_buf");
	ret = io_buf_conv(cd, in, NULL, &in_off, out, sizeof(out), &out_len, 0);
	check_int(ret, -1, "io_buf_conv() rejects a NULL p_buf_len");
	ret = io_buf_conv(cd, in, &in_len, NULL, out, sizeof(out), &out_len, 0);
	check_int(ret, -1, "io_buf_conv() rejects a NULL p_buf_offset");
	ret = io_buf_conv(cd, in, &in_len, &in_off, NULL, sizeof(out), &out_len, 0);
	check_int(ret, -1, "io_buf_conv() rejects a NULL p_conv");
	ret = io_buf_conv(cd, in, &in_len, &in_off, out, sizeof(out), NULL, 0);
	check_int(ret, -1, "io_buf_conv() rejects a NULL p_conv_len");
	ret = io_buf_conv((iconv_t)(-1), in, &in_len, &in_off, out, sizeof(out), &out_len, 0);
	check_int(ret, -1, "io_buf_conv() rejects an unusable iconv handle");

	iconv_close(cd);

	section_report(1);
}

static void test_ascii_identity(void)
{
	char in[16] = "hello";
	char out[16];
	int in_len = 5, in_off = 0, out_len = 0;
	iconv_t cd;
	int ret;

	printf("Testing #2 ...\n");

	cd = iconv_open("UTF-8", "UTF-8");
	if (cd == (iconv_t)(-1))
	{
		printf("SKIP: no UTF-8 iconv\n");
		section_report(2);

		return;
	}

	memset(out, 0, sizeof(out));
	ret = io_buf_conv(cd, in, &in_len, &in_off, out, sizeof(out), &out_len, 0);
	check_int(ret, 0, "UTF-8 to UTF-8 identity conversion");
	check_str(out, "hello", "the ASCII payload passes through unchanged");
	check_int(out_len, 5, "five bytes produced");
	// The function zero-folds p_buf_len and p_buf_offset after consuming the whole input, so a
	// caller can immediately refill the buffer without tracking state itself
	check_int(in_off, 0, "input offset is reset after full consumption");
	check_int(in_len, 0, "input length is reset after full consumption");

	iconv_close(cd);

	section_report(2);
}

static void test_wide_utf8(void)
{
	// 测试 = 0xE6 0xB5 0x8B 0xE8 0xAF 0x95
	char in[16] = "\xe6\xb5\x8b\xe8\xaf\x95";
	char out[16];
	int in_len = 6, in_off = 0, out_len = 0;
	iconv_t cd;
	int ret;

	printf("Testing #3 ...\n");

	cd = iconv_open("GBK", "UTF-8");
	if (cd == (iconv_t)(-1))
	{
		printf("SKIP: no UTF-8 to GBK iconv\n");
		section_report(3);

		return;
	}

	memset(out, 0, sizeof(out));
	ret = io_buf_conv(cd, in, &in_len, &in_off, out, sizeof(out), &out_len, 0);
	check_int(ret, 0, "UTF-8 to GBK conversion succeeded");
	check_true(out_len >= 2, "each CJK codepoint takes at least two GBK bytes");
	check_int(in_off, 0, "the full UTF-8 sequence is consumed and the offset resets");
	check_int(in_len, 0, "the full UTF-8 sequence is consumed and the length resets");

	iconv_close(cd);

	section_report(3);
}

static void test_incomplete_tail(void)
{
	// Only the first byte of a 3-byte UTF-8 sequence at the tail
	char in[16] = "\xe6\xb5\x8b\xe8";
	char out[16];
	int in_len = 4, in_off = 0, out_len = 0;
	iconv_t cd;
	int ret;

	printf("Testing #4 ...\n");

	cd = iconv_open("UTF-8", "UTF-8");
	if (cd == (iconv_t)(-1))
	{
		printf("SKIP: no UTF-8 iconv\n");
		section_report(4);

		return;
	}

	memset(out, 0, sizeof(out));
	ret = io_buf_conv(cd, in, &in_len, &in_off, out, sizeof(out), &out_len, 0);
	check_int(ret, 0, "io_buf_conv() returns 0 on an incomplete tail");
	check_true(in_len < 4, "the incomplete tail shrinks p_buf_len so a caller can compact");
	check_true(in_len > 0, "at least the truncated head byte is retained");
	check_int(in_off, 0, "the offset rewinds to zero after an incomplete tail");
	check_int(out_len, 3, "only the completed codepoint was emitted");

	iconv_close(cd);

	section_report(4);
}

static void test_control_pair(void)
{
	// KEY_CONTROL is 0xff, and the routine copies it and the next byte through unconverted
	char in[16];
	char out[16];
	int in_len, in_off = 0, out_len = 0;
	iconv_t cd;
	int ret;

	printf("Testing #5 ...\n");

	cd = iconv_open("UTF-8", "UTF-8");
	if (cd == (iconv_t)(-1))
	{
		printf("SKIP: no UTF-8 iconv\n");
		section_report(5);

		return;
	}

	in[0] = (char)KEY_CONTROL;
	in[1] = 'A';
	in[2] = 'b';
	in_len = 3;
	memset(out, 0, sizeof(out));

	ret = io_buf_conv(cd, in, &in_len, &in_off, out, sizeof(out), &out_len, 0);
	check_int(ret, 0, "a control pair followed by ordinary ASCII converts cleanly");
	check_true(out[0] == (char)KEY_CONTROL, "the KEY_CONTROL byte is passed through");
	check_true(out[1] == 'A', "the byte after KEY_CONTROL is passed through unconverted");
	check_true(out[2] == 'b', "the third byte returns to normal conversion");
	check_int(out_len, 3, "all three bytes produced");

	iconv_close(cd);

	section_report(5);
}

static void test_screen_size(void)
{
	int rows_before = screen_rows;
	int cols_before = screen_cols;

	printf("Testing #7 ...\n");

	io_screen_take_resize();

	// A reported size stays pending until taken, so a reader mid-iteration never
	// sees a new grid
	check_int(io_screen_set_size(40, 100), 1, "io_screen_set_size(40, 100) reports a change");
	check_int(screen_rows, rows_before, "a reported height is not applied before the take");
	check_int(screen_cols, cols_before, "a reported width is not applied before the take");
	check_int(io_screen_take_resize(), 1, "taking the change raises one resize event");
	check_int(screen_rows, 40, "screen_rows follows a taken height");
	check_int(screen_cols, 100, "screen_cols follows a taken width");
	check_int(io_screen_too_small(), 0, "a 100x40 window is usable");
	check_int(io_screen_take_resize(), 0, "the resize event is consumed once");

	check_int(io_screen_set_size(10, 60), 1, "io_screen_set_size(10, 60) reports the change");
	check_int(screen_rows, 40, "a short window does not change the grid before the take");
	io_screen_take_resize();
	check_int(screen_rows, SCREEN_ROWS_MIN, "a short window is clamped to the minimum height");
	check_int(screen_cols, SCREEN_COLS_MIN, "a narrow window is clamped to the minimum width");
	check_int(io_screen_too_small(), 1, "the client size below the minimum is remembered");

	check_int(io_screen_set_size(300, 300), 1, "io_screen_set_size(300, 300) reports the change");
	io_screen_take_resize();
	check_int(screen_rows, SCREEN_ROWS_MAX, "an oversized height is clamped");
	check_int(screen_cols, SCREEN_COLS_MAX, "an oversized width is clamped");
	check_int(io_screen_too_small(), 0, "a large window is usable");

	check_int(io_screen_set_size(0, 0), 0, "an unreported zero size is ignored");
	check_int(screen_rows, SCREEN_ROWS_MAX, "an ignored size leaves the height alone");
	check_int(screen_cols, SCREEN_COLS_MAX, "an ignored size leaves the width alone");

	// A report that returns to the size in effect cancels the pending change
	check_int(io_screen_set_size(rows_before, cols_before), 1, "a new size is recorded");
	check_int(screen_rows, SCREEN_ROWS_MAX, "the recorded size is not applied before the take");
	check_int(io_screen_set_size(SCREEN_ROWS_MAX, SCREEN_COLS_MAX), 0,
			  "returning to the size in effect reports no change");
	check_int(io_screen_take_resize(), 0, "a cancelled change raises no event");
	check_int(screen_rows, SCREEN_ROWS_MAX, "a cancelled change leaves the grid alone");

	io_screen_set_size(rows_before, cols_before);
	io_screen_take_resize();

	section_report(7);
}

static void test_conv_init_cleanup(void)
{
	printf("Testing #6 ...\n");

	// io_conv_init() installs the stdio-side handles; both paths must be safe
	check_int(io_conv_init(NULL), -1, "io_conv_init(NULL) rejects a missing charset");
	check_int(io_conv_init("UTF-8"), 0, "io_conv_init(UTF-8) succeeds");
	check_int(io_conv_cleanup(), 0, "io_conv_cleanup() succeeds after a fresh install");
	check_int(io_conv_cleanup(), 0, "io_conv_cleanup() is idempotent");

	section_report(6);
}

static void test_telnet_filter(void)
{
	unsigned char buf[16];
	int rows_before = screen_rows;
	int cols_before = screen_cols;
	int len;

	printf("Testing #8 ...\n");

	io_screen_take_resize();

	memcpy(buf, "ab", 2);
	len = io_telnet_input_filter(buf, 2);
	check_int(len, 2, "plain bytes pass through the telnet filter");
	check_true(buf[0] == 'a' && buf[1] == 'b', "plain bytes are unchanged");

	buf[0] = 0xff;
	buf[1] = 0xff;
	buf[2] = 'x';
	len = io_telnet_input_filter(buf, 3);
	check_int(len, 2, "IAC IAC collapses to one literal 0xff");
	check_true(buf[0] == 0xff && buf[1] == 'x', "the literal 0xff is kept and the following byte follows it");

	buf[0] = 0xff; // IAC WILL NAWS
	buf[1] = 0xfb;
	buf[2] = 0x1f;
	buf[3] = 'k';
	len = io_telnet_input_filter(buf, 4);
	check_int(len, 1, "a WILL NAWS command is stripped");
	check_true(buf[0] == 'k', "the byte after the stripped command is kept");

	buf[0] = 0xff;
	check_int(io_telnet_input_filter(buf, 1), 0, "a lone IAC yields no data");
	buf[0] = 0xfd; // IAC DO ECHO
	buf[1] = 0x01;
	buf[2] = 'z';
	len = io_telnet_input_filter(buf, 3);
	check_int(len, 1, "a command split across chunks is still stripped");
	check_true(buf[0] == 'z', "data after a split command is kept");

	// SB NAWS 120 columns x 40 rows
	{
		unsigned char report[] = {0xff, 0xfa, 0x1f, 0x00, 0x78, 0x00, 0x28, 0xff, 0xf0};

		check_int(io_telnet_input_filter(report, (int)sizeof(report)), 0, "an SB NAWS report yields no keystrokes");
		check_int(screen_cols, cols_before, "SB NAWS does not apply the width before the take");
		check_int(io_screen_take_resize(), 1, "SB NAWS raises a resize event");
		check_int(screen_cols, 120, "taking the SB NAWS applies the width");
		check_int(screen_rows, 40, "taking the SB NAWS applies the height");
	}

	// A doubled 0xff inside SB NAWS and a report split across chunks: width 255, height 24
	{
		unsigned char head[] = {0xff, 0xfa, 0x1f, 0x00, 0xff, 0xff, 0x00, 0x18};
		unsigned char tail[] = {0xff, 0xf0, 'q'};

		check_int(io_telnet_input_filter(head, (int)sizeof(head)), 0, "the head of a split SB NAWS yields no data");
		len = io_telnet_input_filter(tail, (int)sizeof(tail));
		check_int(len, 1, "the tail of a split SB NAWS is not passed as data");
		check_true(tail[0] == 'q', "data after a split SB NAWS is kept");
		check_int(io_screen_take_resize(), 1, "the split SB NAWS raises a resize event");
		check_int(screen_cols, SCREEN_COLS_MAX, "a doubled 0xff in SB NAWS decodes to width 255 before clamping");
		check_int(screen_rows, 24, "the height of the split SB NAWS is decoded");
	}

	// SB TERMINAL-TYPE (option 24) is not NAWS: discarded, no resize
	{
		unsigned char report[] = {0xff, 0xfa, 0x18, 0x01, 'x', 0xff, 0xf0, 'r'};

		len = io_telnet_input_filter(report, (int)sizeof(report));
		check_int(len, 1, "a non-NAWS subnegotiation is discarded");
		check_true(report[0] == 'r', "data after a non-NAWS subnegotiation is kept");
		check_int(io_screen_take_resize(), 0, "a non-NAWS subnegotiation raises no resize");
	}

	// SB TERMINAL-TYPE IS whose name fills the whole subnegotiation buffer without a NUL:
	// the payload must stay terminated at the buffer limit instead of being read past it
	{
		unsigned char report[4 + 31 + 2];
		size_t pos = 0;

		report[pos++] = 0xff;
		report[pos++] = 0xfa;
		report[pos++] = 0x18; // TERMINAL-TYPE
		report[pos++] = 0x00; // IS
		memset(report + pos, 'A', 31);
		pos += 31;
		report[pos++] = 0xff;
		report[pos++] = 0xf0;

		len = io_telnet_input_filter(report, (int)sizeof(report));
		check_int(len, 0, "an SB TERMINAL-TYPE yields no keystrokes");
		check_int((long)strlen(io_client_term), 31, "a full-width terminal name without a closing NUL is truncated at the buffer");
		check_true(strncmp(io_client_term, "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA", 31) == 0, "the reported terminal name is kept");
		io_client_term[0] = '\0';
	}

	io_screen_set_size(rows_before, cols_before);
	io_screen_take_resize();

	section_report(8);
}

// igetch() reads STDIN_FILENO through epoll/poll, so a pipe can stand in for a
// terminal. A fresh pipe per case keeps the parser state inside io.c clean.
static int igetch_pipe_open(int *p_fd_write)
{
	int pfd[2];

	if (pipe(pfd) < 0)
	{
		printf("FAILED: pipe() error (%d)\n", errno);
		return -1;
	}

	if (dup2(pfd[0], STDIN_FILENO) < 0)
	{
		printf("FAILED: dup2() error (%d)\n", errno);
		close(pfd[0]);
		close(pfd[1]);
		return -1;
	}
	close(pfd[0]);

	// igetch() only uses the STDIN half of io_init(), which succeeds as long as STDIN
	// is a pipe. The STDOUT half cannot be set up when stdout is a regular file (e.g.
	// under `make check`), so its failure must not stop the case from running
	(void)io_init();

	if (io_conv_init("UTF-8") < 0)
	{
		printf("FAILED: io_conv_init() error\n");
		close(pfd[1]);
		return -1;
	}

	*p_fd_write = pfd[1];

	return 0;
}

static void igetch_pipe_write(int fd, const char *p_buf, size_t len)
{
	if (write(fd, p_buf, len) != (ssize_t)len)
	{
		printf("FAILED: write() error (%d)\n", errno);
	}
}

static void igetch_pipe_teardown(void)
{
	igetch_reset(); // Drain whatever the case did not consume
	io_conv_cleanup();
	io_cleanup();
}

static void test_igetch_keys(void)
{
	int fd;

	printf("Testing #9 ...\n");

	if (igetch_pipe_open(&fd) < 0)
	{
		section_report(9);

		return;
	}

	igetch_pipe_write(fd, "A", 1);
	check_int(igetch(100), 'A', "a plain character is returned as is");

	igetch_pipe_write(fd, "\033[A", 3);
	check_int(igetch(100), KEY_UP, "ESC [ A is decoded from a single read");

	igetch_pipe_write(fd, "\033[2~", 4);
	check_int(igetch(100), KEY_INS, "ESC [ 2 ~ is decoded from a single read");

	igetch_pipe_write(fd, "\033[H", 3);
	check_int(igetch(100), KEY_HOME, "ESC [ H is Home (xterm)");

	igetch_pipe_write(fd, "\033[F", 3);
	check_int(igetch(100), KEY_END, "ESC [ F is End (xterm)");

	igetch_pipe_write(fd, "\033OH", 3);
	check_int(igetch(100), KEY_HOME, "ESC O H is Home in application cursor mode");

	igetch_pipe_write(fd, "\033OF", 3);
	check_int(igetch(100), KEY_END, "ESC O F is End in application cursor mode");

	igetch_pipe_write(fd, "\033[1~", 4);
	check_int(igetch(100), KEY_HOME, "ESC [ 1 ~ stays Home (vt220)");

	igetch_pipe_write(fd, "\033[4~", 4);
	check_int(igetch(100), KEY_END, "ESC [ 4 ~ stays End (vt220)");

	igetch_pipe_write(fd, "\033\033", 2);
	check_int(igetch(100), KEY_ESC, "ESC ESC is decoded as KEY_ESC");
	check_int(KEY_ESC_arg, KEY_ESC, "ESC ESC is carried in KEY_ESC_arg");

	igetch_pipe_write(fd, "\033", 1);
	check_int(igetch(100), KEY_ESC, "a lone ESC is still returned as KEY_ESC");

	close(fd);
	igetch_pipe_teardown();

	section_report(9);
}

static void test_igetch_split_sequence(void)
{
	int fd;

	printf("Testing #10 ...\n");

	if (igetch_pipe_open(&fd) < 0)
	{
		section_report(10);

		return;
	}

	igetch_pipe_write(fd, "\033[", 2);
	check_int(igetch(100), KEY_TIMEOUT, "an incomplete sequence is held instead of dropped");
	igetch_pipe_write(fd, "B", 1);
	check_int(igetch(100), KEY_DOWN, "the continuation completes ESC [ B");

	igetch_pipe_write(fd, "\033[", 2);
	check_int(igetch(100), KEY_TIMEOUT, "a split Home is held");
	igetch_pipe_write(fd, "H", 1);
	check_int(igetch(100), KEY_HOME, "the continuation completes ESC [ H");

	igetch_pipe_write(fd, "\033[1;", 4);
	check_int(igetch(100), KEY_TIMEOUT, "an incomplete parameter list is held");
	igetch_pipe_write(fd, "5A", 2);
	check_int(igetch(100), KEY_CTRL_UP, "the continuation completes ESC [ 1 ; 5 A");

	// A control pair is KEY_CONTROL (0xff) followed by two bytes, so it can be split too.
	// The lead byte reaches igetch() only as an escaped IAC IAC pair through the telnet
	// filter; a lone 0xff would start a telnet command and be stripped
	igetch_pipe_write(fd, "\xff\xff", 2);
	check_int(igetch(100), KEY_TIMEOUT, "an incomplete control pair is held");
	igetch_pipe_write(fd, "x", 1);
	check_int(igetch(100), KEY_TIMEOUT, "the control pair is still incomplete after one byte");
	igetch_pipe_write(fd, "y", 1);
	check_int(igetch(100), 0x7879, "the continuation completes the control pair");

	close(fd);
	igetch_pipe_teardown();

	section_report(10);
}

static void test_igetch_unknown_sequence(void)
{
	int fd;
	int ch;

	printf("Testing #11 ...\n");

	if (igetch_pipe_open(&fd) < 0)
	{
		section_report(11);

		return;
	}

	// SGR mouse report, whose payload must be dropped rather than replayed as keys
	igetch_pipe_write(fd, "\033[<0;10;5M", 11);
	check_int(igetch(100), 0, "an unknown control sequence yields no key");
	check_int(igetch(100), KEY_TIMEOUT, "the payload of an unknown sequence is not replayed");

	// X10 mouse report: ESC [ M plus exactly three payload bytes, one of them a letter
	igetch_pipe_write(fd, "\033[M\x28\x35\x41", 6);
	check_int(igetch(100), 0, "an X10 mouse report yields no key");
	check_int(igetch(100), KEY_TIMEOUT, "the payload of an X10 mouse report is not replayed");

	// Bracketed paste markers are dropped, but the pasted text in between survives
	igetch_pipe_write(fd, "\033[200~abc\033[201~", 15);
	check_int(igetch(100), 'a', "the text after a paste-start marker is kept");
	check_int(igetch(100), 'b', "the second pasted character is kept");
	check_int(igetch(100), 'c', "the last pasted character is kept");
	ch = igetch(100);
	check_true(ch == 0 || ch == KEY_NULL || ch == KEY_TIMEOUT, "the paste-end marker yields no key");

	close(fd);
	igetch_pipe_teardown();

	section_report(11);
}

static void test_igetch_sequence_expiry(void)
{
	int fd;

	printf("Testing #12 ...\n");

	if (igetch_pipe_open(&fd) < 0)
	{
		section_report(12);

		return;
	}

	igetch_pipe_write(fd, "\033[", 2);
	check_int(igetch(100), KEY_TIMEOUT, "an incomplete sequence is held");

	// KEY_SEQ_WAIT_MS in io.c is 100 ms, so wait well past it before typing the next key
	usleep(300 * 1000);

	igetch_pipe_write(fd, "A", 1);
	check_int(igetch(100), 'A', "a key typed after the wait window is not merged into ESC [ A");

	// igetch_reset() discards a held sequence as well
	igetch_pipe_write(fd, "\033[", 2);
	check_int(igetch(100), KEY_TIMEOUT, "an incomplete sequence is held again");
	igetch_reset();
	igetch_pipe_write(fd, "B", 1);
	check_int(igetch(100), 'B', "igetch_reset() drops the held sequence");

	close(fd);
	igetch_pipe_teardown();

	section_report(12);
}

static void test_igetch_eof(void)
{
	int fd;

	printf("Testing #13 ...\n");

	if (igetch_pipe_open(&fd) < 0)
	{
		section_report(13);

		return;
	}

	igetch_pipe_write(fd, "\033[", 2);
	check_int(igetch(100), KEY_TIMEOUT, "an incomplete sequence is held");

	// A held sequence must not hide a disconnect, which is reported as KEY_NULL
	close(fd);
	check_int(igetch(100), KEY_NULL, "EOF is reported even while a sequence is held");
	check_int(igetch(100), KEY_NULL, "EOF keeps being reported afterwards");

	igetch_pipe_teardown();

	section_report(13);
}

// The discard of an unknown sequence's payload must survive a split over reads, otherwise
// the payload of a fragmented mouse report leaks out on the read that follows it
static void test_igetch_split_unknown(void)
{
	int fd;

	printf("Testing #14 ...\n");

	if (igetch_pipe_open(&fd) < 0)
	{
		section_report(14);

		return;
	}

	// X10 mouse report split after ESC [ M: the three payload bytes arrive in a later read
	igetch_pipe_write(fd, "\033[M", 3);
	check_int(igetch(100), 0, "an incomplete X10 report yields no key");
	igetch_pipe_write(fd, "\x28\x35\x41", 3);
	check_int(igetch(100), 0, "the X10 payload split from its marker is dropped");
	check_int(igetch(100), KEY_TIMEOUT, "no X10 payload byte leaks as a key");

	// SGR mouse report split after ESC [ <: the parameter bytes and the final M are dropped
	igetch_pipe_write(fd, "\033[<0;10;5", 9);
	check_int(igetch(100), 0, "an incomplete SGR report yields no key");
	igetch_pipe_write(fd, "M", 1);
	check_int(igetch(100), 0, "the SGR body split from its marker is dropped");
	check_int(igetch(100), KEY_TIMEOUT, "the SGR body does not leak as keys");

	// A key typed after the wait window must not be swallowed by a truncated report
	igetch_pipe_write(fd, "\033[M", 3);
	check_int(igetch(100), 0, "an incomplete X10 report yields no key");
	usleep(300 * 1000); // well past KEY_SEQ_WAIT_MS in io.c
	igetch_pipe_write(fd, "z", 1);
	check_int(igetch(100), 'z', "a key after an expired discard is not swallowed");

	close(fd);
	igetch_pipe_teardown();

	section_report(14);
}

static void test_conv_output_full(void)
{
	char in[64];
	char out[16];
	char joined[128];
	size_t joined_len = 0;
	int in_len;
	int in_off;
	int out_len;
	int free_at_entry;
	int rounds = 0;
	int ret;
	iconv_t cd;

	printf("Testing #15 ...\n");

	cd = iconv_open("UTF-8", "UTF-8");
	if (cd == (iconv_t)(-1))
	{
		printf("SKIP: no UTF-8 iconv\n");
		section_report(15);

		return;
	}

	memset(in, 'a', sizeof(in));
	memset(out, 'z', sizeof(out));

	// The shape the reported failure comes from: converted bytes are still waiting to be
	// written, so only the tail of p_conv is free. Conversion has to stop at that capacity and
	// resume after a flush; failing here makes the caller drop the unconverted source.
	free_at_entry = 4;
	in_len = (int)sizeof(in);
	in_off = 0;
	out_len = (int)sizeof(out) - free_at_entry;

	ret = io_buf_conv(cd, in, &in_len, &in_off, out, sizeof(out), &out_len, 0);
	check_int(ret, 0, "io_buf_conv() stops at a full output buffer instead of failing");
	check_int(out_len, (int)sizeof(out), "the free space is filled to capacity");
	check_int(in_off, free_at_entry, "the source is consumed only as far as the output allowed");
	check_int(in_len, (int)sizeof(in), "the unconsumed tail is left in the source buffer");

	memcpy(joined + joined_len, out + (int)sizeof(out) - free_at_entry, (size_t)free_at_entry);
	joined_len += (size_t)free_at_entry;

	// Drain and refill, the way iflush() does, until the whole line has been converted
	while (in_off < in_len && rounds < 32)
	{
		out_len = 0;
		ret = io_buf_conv(cd, in, &in_len, &in_off, out, sizeof(out), &out_len, 0);
		check_int(ret, 0, "a resumed call converts the next buffer-full of input");
		if (out_len > 0)
		{
			memcpy(joined + joined_len, out, (size_t)out_len);
			joined_len += (size_t)out_len;
		}
		rounds++;
	}

	check_int(rounds, 4, "every round makes buffer-sized progress");
	check_int(in_len, 0, "the source lengths reset once it is fully converted");
	check_int((int)joined_len, (int)sizeof(in), "no input byte is lost while refilling the output buffer");
	check_true(memcmp(joined, in, sizeof(in)) == 0, "the refilled stream keeps the input in order");

	iconv_close(cd);

	section_report(15);
}

// A stalled peer must not cost display text. A child process makes the client socket (a socketpair)
// its STDIN and STDOUT, which is what net_server does for a real session, and the parent plays the
// slow peer by draining it in 4 KiB steps. Only stdout_buf (8 KiB), stdout_conv (16 KiB) and the
// socket buffer can hold bytes in flight, so the child's 64 KiB of prints() output cannot get
// through without the producer waiting at least once: a passing run is evidence for the wait, not
// only for the bytes. The child never prints, and it leaves through _exit(), so nothing of the
// tester's own stdout ends up in the socket. A broken wait shows up as the child burning its
// 3 second budget per overflow (elapsed_ms near 96000), which the elapsed check below catches.
static void test_output_backpressure(void)
{
	enum
	{
		CHUNK = 2048,
		CALLS = 32,
		DRINK = 4096,
		TOTAL = CHUNK * CALLS,
	};
	char sink[DRINK];
	char ack[64];
	char payload[CHUNK];
	int sv[2];
	int cv[2];
	pid_t pid;
	unsigned long received = 0;
	long kept = -1;
	long dropped = -1;
	long elapsed_ms = -1;
	int bufsize = 4096;
	int status = 0;
	int ret;

	printf("Testing #16 ...\n");

	if (socketpair(AF_UNIX, SOCK_STREAM, 0, sv) != 0)
	{
		printf("SKIP: socketpair error (%d)\n", errno);
		section_report(16);

		return;
	}

	if (pipe(cv) != 0)
	{
		close(sv[0]);
		close(sv[1]);
		printf("SKIP: pipe error (%d)\n", errno);
		section_report(16);

		return;
	}

	pid = fork();
	if (pid < 0)
	{
		close(sv[0]);
		close(sv[1]);
		close(cv[0]);
		close(cv[1]);
		printf("SKIP: fork error (%d)\n", errno);
		section_report(16);

		return;
	}

	if (pid == 0)
	{
		struct timespec t0;
		struct timespec t1;
		long kept_c = 0;
		long dropped_c = 0;
		long elapsed_c = 0;
		int i;

		close(sv[1]);
		close(cv[0]);

		if (dup2(sv[0], STDIN_FILENO) == -1 || dup2(sv[0], STDOUT_FILENO) == -1)
		{
			_exit(9);
		}

		(void)setsockopt(STDOUT_FILENO, SOL_SOCKET, SO_SNDBUF, &bufsize, sizeof(bufsize));

		// The registrations follow the file description, so the ones the other sections made on the
		// tester's stdout have to go before the socket can be watched
		io_cleanup();

		if (io_init() != 0 || io_conv_init("UTF-8") < 0)
		{
			_exit(8);
		}

		memset(payload, 'q', sizeof(payload));

		clock_gettime(CLOCK_MONOTONIC, &t0);

		for (i = 0; i < CALLS; i++)
		{
			ret = prints("%.*s", CHUNK, payload);
			if (ret == CHUNK)
			{
				kept_c++;
			}
			else if (ret < 0)
			{
				dropped_c++;
			}
		}

		iflush();

		clock_gettime(CLOCK_MONOTONIC, &t1);
		elapsed_c = (long)(t1.tv_sec - t0.tv_sec) * 1000L + (t1.tv_nsec - t0.tv_nsec) / 1000000L;

		snprintf(ack, sizeof(ack), "%ld %ld %ld\n", kept_c, dropped_c, elapsed_c);

		if (write(cv[1], ack, strlen(ack)) < 0)
		{
			// The parent reads this as a failure to match
		}

		close(cv[1]);
		_exit(0);
	}

	close(sv[0]);
	close(cv[1]);

	// Drain slowly, the way a client that is busy rendering a paste behaves
	for (;;)
	{
		struct timespec ts;
		int n = (int)read(sv[1], sink, DRINK);

		if (n <= 0)
		{
			break;
		}

		received += (unsigned long)n;

		ts.tv_sec = 0;
		ts.tv_nsec = 10000000L; // 10 ms
		nanosleep(&ts, NULL);
	}

	close(sv[1]);

	ret = (int)read(cv[0], ack, sizeof(ack) - 1);
	if (ret > 0)
	{
		ack[ret] = '\0';
		if (sscanf(ack, "%ld %ld %ld", &kept, &dropped, &elapsed_ms) != 3)
		{
			kept = -1;
			dropped = -1;
			elapsed_ms = -1;
		}
	}

	close(cv[0]);

	if (waitpid(pid, &status, 0) < 0)
	{
		status = -1;
	}

	check_true(status == 0, "the producing child exited cleanly");
	check_int(kept, CALLS, "every prints() call kept its bytes while the peer was slow");
	check_int(dropped, 0, "no print was dropped while the output buffer stayed full");
	check_int((long)received, TOTAL, "the stalled peer received every byte the producer buffered");
	check_true(elapsed_ms >= 0 && elapsed_ms < 20000, "the producer was not left waiting out its budget");

	section_report(16);
}

// A control pair (the KEY_CONTROL marker and the byte behind it) has to reach p_conv whole: the
// marker state is local to one io_buf_conv() call, so a call that copies only the marker and then
// stops would have the next call hand the payload to iconv instead. The pair is therefore started
// only when two bytes are free, and a stop never discards source bytes.
static void test_control_pair_atomicity(void)
{
	char in[8] = "ab\xff" "c"; // 分开写，否则 \xffc 会被当成一个越界的十六进制转义
	char out[8];
	char joined[16];
	size_t joined_len = 0;
	int in_len = 4, in_off = 0, out_len = 0;
	iconv_t cd;
	int ret;

	printf("Testing #17 ...\n");

	cd = iconv_open("UTF-8", "UTF-8");
	if (cd == (iconv_t)(-1))
	{
		printf("SKIP: no UTF-8 iconv\n");
		section_report(17);

		return;
	}

	memset(out, 0, sizeof(out));
	memset(joined, 0, sizeof(joined));

	// Three bytes of room: "ab" is copied, and the pair must not be started in the one byte left
	ret = io_buf_conv(cd, in, &in_len, &in_off, out, 3, &out_len, 0);
	check_int(ret, 0, "io_buf_conv() stops before a control pair instead of splitting it");
	check_int(out_len, 2, "only the bytes ahead of the marker are in p_conv");
	check_int(in_off, 2, "the marker is left in the source for the next call");
	check_true(memchr(out, 0xff, (size_t)out_len) == NULL, "no marker was emitted without its payload");

	memcpy(joined + joined_len, out, (size_t)out_len);
	joined_len += (size_t)out_len;

	// A resumed call with one byte left in p_conv must not start the pair either: this is the case the
	// pair-start guard exists for, and without it the marker goes out on its own. conv_size counts the
	// whole buffer, so three bytes of room with two already used leaves one.
	ret = io_buf_conv(cd, in, &in_len, &in_off, out, 3, &out_len, 0);
	check_int(ret, 0, "one byte of room does not start a control pair");
	check_int(out_len, 2, "p_conv kept exactly the bytes from before");
	check_int(in_off, 2, "the marker is still waiting in the source");

	// Simulate the caller flushing p_conv, then resume
	out_len = 0;
	memset(out, 0, sizeof(out));

	ret = io_buf_conv(cd, in, &in_len, &in_off, out, sizeof(out), &out_len, 0);
	check_int(ret, 0, "the resumed call converts the rest");
	check_int(out_len, 2, "the marker and its payload come out together");
	check_true(out[0] == (char)0xff && out[1] == 'c', "the pair keeps its order");

	memcpy(joined + joined_len, out, (size_t)out_len);
	joined_len += (size_t)out_len;

	check_int((int)joined_len, 4, "no byte is lost across the two calls");
	check_true(memcmp(joined, in, 4) == 0, "the resumed stream equals the input byte for byte");
	check_int(in_len, 0, "the source lengths reset once everything is converted");

	iconv_close(cd);

	section_report(17);
}

// The two subtractions in io_buf_conv() are size_t, so an inconsistent length pair would wrap into a
// huge room and copy past the end of p_conv. The guard is the invariant written down.
static void test_buffer_geometry(void)
{
	char in[8] = "abc";
	char out[4];
	int in_len;
	int in_off;
	int out_len;
	iconv_t cd;
	int ret;

	printf("Testing #18 ...\n");

	cd = iconv_open("UTF-8", "UTF-8");
	if (cd == (iconv_t)(-1))
	{
		printf("SKIP: no UTF-8 iconv\n");
		section_report(18);

		return;
	}

	// p_conv already holds more bytes than the caller says it can
	in_len = 3;
	in_off = 0;
	out_len = (int)sizeof(out) + 1;
	memset(out, 0, sizeof(out));

	ret = io_buf_conv(cd, in, &in_len, &in_off, out, sizeof(out), &out_len, 0);
	check_int(ret, -1, "io_buf_conv() rejects conv_len past conv_size");
	check_int(out_len, (int)sizeof(out) + 1, "the rejected call left the lengths untouched");

	// the source offset is already past the source length
	in_len = 1;
	in_off = 3;
	out_len = 0;

	ret = io_buf_conv(cd, in, &in_len, &in_off, out, sizeof(out), &out_len, 0);
	check_int(ret, -1, "io_buf_conv() rejects buf_offset past buf_len");

	// and a consistent call still converts
	in_len = 3;
	in_off = 0;
	out_len = 0;
	memset(out, 0, sizeof(out));

	ret = io_buf_conv(cd, in, &in_len, &in_off, out, sizeof(out), &out_len, 0);
	check_int(ret, 0, "io_buf_conv() still converts a consistent buffer pair");
	check_str(out, "abc", "the consistent call converted the payload");

	iconv_close(cd);

	section_report(18);
}

// Once the peer is known gone, printing must stop rendering into a buffer nobody will read, and a
// flush must not re-attempt a closed transport once per round. The latch is set inside iflush(), so
// this drives the socket side: the parent closes its end of the pair, the child fills the buffer
// until that death shows up as a print that did not reach the buffer, and the child's later calls
// are then checked for both the values they return and the error lines they add. Closing a client's
// window is ordinary behaviour and has to produce one report, not one per attempt.
//
// Which report that one is depends on how a hung-up descriptor is noticed: Linux answers POLLHUP, so
// iflush() latches before it writes, while Cygwin answers neither HUP nor ERR for a socketpair whose
// peer is closed, so the latch comes from the first write that answers EPIPE.
static void test_peer_gone_quiet_producer(void)
{
	enum
	{
		CHUNK = 2048,
		FILL = 64,
		BURST = 20,
		CAPTURE = 16 * 1024,
	};
	static const char *const reports[] = { "STDOUT error events", "write(STDOUT) error" };
	const size_t report_count = sizeof(reports) / sizeof(reports[0]);
	const char *capture_file = "~test_io_peer.log";
	char ack[64];
	char payload[CHUNK];
	char capture[CAPTURE];
	int sv[2];
	int cv[2];
	int tfd;
	pid_t pid;
	long zeros = -1;
	long dropped_at = -1;
	int status = 0;
	int found = 0;
	size_t used = 0;
	ssize_t r;

	printf("Testing #19 ...\n");

	if (socketpair(AF_UNIX, SOCK_STREAM, 0, sv) != 0)
	{
		printf("SKIP: socketpair error (%d)\n", errno);
		section_report(19);

		return;
	}

	if (pipe(cv) != 0)
	{
		close(sv[0]);
		close(sv[1]);
		printf("SKIP: pipe error (%d)\n", errno);
		section_report(19);

		return;
	}

	unlink(capture_file);
	tfd = open(capture_file, O_RDWR | O_CREAT | O_TRUNC, 0600);

	if (tfd < 0)
	{
		close(sv[0]);
		close(sv[1]);
		close(cv[0]);
		close(cv[1]);
		printf("SKIP: open(%s) error (%d)\n", capture_file, errno);
		section_report(19);

		return;
	}

	// The daemon ignores SIGPIPE (src/main.c), so a vanished peer has to surface as EPIPE here too
	if (signal(SIGPIPE, SIG_IGN) == SIG_ERR)
	{
		close(sv[0]);
		close(sv[1]);
		close(cv[0]);
		close(cv[1]);
		close(tfd);
		unlink(capture_file);
		printf("SKIP: signal(SIGPIPE) error (%d)\n", errno);
		section_report(19);

		return;
	}

	// Dropping the peer end before the fork is what makes every later write answer EPIPE: the child
	// then holds the only descriptor on its own side, so no amount of socket buffering hides it
	close(sv[1]);

	pid = fork();

	if (pid < 0)
	{
		close(sv[0]);
		close(cv[0]);
		close(cv[1]);
		close(tfd);
		unlink(capture_file);
		printf("SKIP: fork error (%d)\n", errno);
		section_report(19);

		return;
	}

	if (pid == 0)
	{
		int i;
		long zero_count = 0;
		long first_drop = -1;

		close(cv[0]);

		if (dup2(sv[0], STDIN_FILENO) == -1 || dup2(sv[0], STDOUT_FILENO) == -1)
		{
			_exit(9);
		}

		close(sv[0]);

		// The error log writes through the descriptor its FILE was built on, and log_error_redir()
		// moves that to whatever fd is handed to it, so retarget it after fd 2 for the counts to
		// land in the capture instead of the tester's terminal
		if (dup2(tfd, STDERR_FILENO) == -1)
		{
			_exit(9);
		}

		if (log_error_redir(STDERR_FILENO) < 0)
		{
			_exit(7);
		}

		// The epoll registrations follow the file description, so the ones made on the tester's own
		// stdio have to go before the socket can be watched
		io_cleanup();

		if (io_init() != 0 || io_conv_init("UTF-8") < 0)
		{
			_exit(8);
		}

		memset(payload, 'q', sizeof(payload));

		for (i = 0; i < FILL; i++)
		{
			// Not buffered is the death showing up: negative when the buffer overflowed on the way to
			// the latch, 0 when the latch was already set by the time this print was asked for
			if (prints("%.*s", CHUNK, payload) != CHUNK)
			{
				first_drop = i;
				break;
			}
		}

		iflush();

		for (i = 0; i < BURST; i++)
		{
			if (prints("%.*s", CHUNK, payload) == 0)
			{
				zero_count++;
			}

			iflush();
		}

		snprintf(ack, sizeof(ack), "%ld %ld\n", zero_count, first_drop);

		if (write(cv[1], ack, strlen(ack)) < 0)
		{
			// The parent reads this as a failure to match
		}

		close(cv[1]);
		_exit(0);
	}

	// Closing the peer end is what makes the child's writes answer EPIPE
	close(sv[0]);
	close(cv[1]);

	r = read(cv[0], ack, sizeof(ack) - 1);
	if (r > 0)
	{
		ack[r] = '\0';
		if (sscanf(ack, "%ld %ld", &zeros, &dropped_at) != 2)
		{
			zeros = -1;
			dropped_at = -1;
		}
	}

	close(cv[0]);

	if (waitpid(pid, &status, 0) < 0)
	{
		status = -1;
	}

	r = pread(tfd, capture, sizeof(capture) - 1, 0);
	if (r > 0)
	{
		used = (size_t)r;
		capture[used] = '\0';

		for (size_t k = 0; k < used; k++)
		{
			for (size_t m = 0; m < report_count; m++)
			{
				if (strncmp(&capture[k], reports[m], strlen(reports[m])) == 0)
				{
					found++;
					k += strlen(reports[m]) - 1;
					break;
				}
			}
		}
	}

	close(tfd);
	unlink(capture_file);

	check_true(status == 0, "the child exited cleanly after the peer vanished");
	check_true(used > 0, "the child log capture holds a report");
	check_true(dropped_at >= 0, "the dead peer did show up as a print that was not buffered");
	check_int(zeros, BURST, "every print after the latch returns 0 instead of buffering more");
	check_int(found, 1, "the vanished peer is reported once, not once per flush round");

	section_report(19);
}

// Telnet sub-negotiation is protocol, not data: on an SSH channel those bytes arrive as ordinary
// text and a UTF-8 client renders the invalid 0xff as a bad glyph. io_telnet_negotiate() is the only
// place allowed to send one, so both transports are pinned here - the SSH path must emit nothing,
// the telnet path must emit the option unchanged.
static void test_telnet_negotiate_transport(void)
{
	const unsigned char option[6] = { 0xff, 0xfb, 0x01, 0xff, 0xfb, 0x03 };
	const char *out_file = "~test_io_negot.bin";
	char ack[64];
	unsigned char got[16];
	int pf[2];
	pid_t pid;
	long rc_ssh = -1;
	long size_ssh = -1;
	long rc_tel = -1;
	long size_tel = -1;
	int status = 0;
	ssize_t r;
	int fd;

	printf("Testing #20 ...\n");

	if (pipe(pf) != 0)
	{
		printf("SKIP: pipe error (%d)\n", errno);
		section_report(20);

		return;
	}

	unlink(out_file);
	fd = open(out_file, O_RDWR | O_CREAT | O_TRUNC, 0600);

	if (fd < 0)
	{
		close(pf[0]);
		close(pf[1]);
		printf("SKIP: open(%s) error (%d)\n", out_file, errno);
		section_report(20);

		return;
	}

	pid = fork();

	if (pid < 0)
	{
		close(pf[0]);
		close(pf[1]);
		close(fd);
		unlink(out_file);
		printf("SKIP: fork error (%d)\n", errno);
		section_report(20);

		return;
	}

	if (pid == 0)
	{
		long n_ssh;
		long n_tel;

		close(pf[0]);

		if (dup2(fd, STDOUT_FILENO) == -1)
		{
			_exit(9);
		}

		close(fd);

		// Only teardown: the negotiation writes past the buffered path, and io_init() would try to
		// register this regular file in epoll, which is what it refuses. Without the registration the
		// wrapper writes straight out and the file offset measures exactly what it wrote.
		io_cleanup();

		SSH_v2 = 1;
		n_ssh = io_telnet_negotiate(option, sizeof(option));

		snprintf(ack, sizeof(ack), "%ld %ld", n_ssh, (long)lseek(STDOUT_FILENO, 0, SEEK_END));

		if (write(pf[1], ack, strlen(ack)) < 0)
		{
			// The parent reads this as a failure to match
		}

		SSH_v2 = 0;
		n_tel = io_telnet_negotiate(option, sizeof(option));

		snprintf(ack, sizeof(ack), "|%ld %ld\n", n_tel, (long)lseek(STDOUT_FILENO, 0, SEEK_END));

		if (write(pf[1], ack, strlen(ack)) < 0)
		{
			// The parent reads this as a failure to match
		}

		close(pf[1]);
		_exit(0);
	}

	close(pf[1]);

	// Two writes from the child can arrive split, so collect until the terminator or EOF
	r = 0;
	while ((size_t)r < sizeof(ack) - 1)
	{
		ssize_t n = read(pf[0], ack + r, sizeof(ack) - 1 - (size_t)r);

		if (n <= 0)
		{
			break;
		}

		r += (int)n;
		if (memchr(ack, '\n', (size_t)r) != NULL)
		{
			break;
		}
	}

	if (r > 0)
	{
		ack[r] = '\0';
		if (sscanf(ack, "%ld %ld|%ld %ld", &rc_ssh, &size_ssh, &rc_tel, &size_tel) != 4)
		{
			rc_ssh = -1;
			size_ssh = -1;
			rc_tel = -1;
			size_tel = -1;
		}
	}

	close(pf[0]);

	if (waitpid(pid, &status, 0) < 0)
	{
		status = -1;
	}

	r = pread(fd, got, sizeof(got), 0);
	if (r < (ssize_t)sizeof(option))
	{
		memset(got, 0, sizeof(got));
	}

	close(fd);
	unlink(out_file);

	check_true(status == 0, "the negotiating child exited cleanly");
	check_int(rc_ssh, 0, "the SSH path reports success for a negotiation");
	check_int(size_ssh, 0, "the SSH path writes no negotiation bytes");
	check_int(rc_tel, 0, "the telnet path reports success for a negotiation");
	check_int(size_tel, (long)sizeof(option), "the telnet path writes the option bytes");
	check_true(memcmp(got, option, sizeof(option)) == 0, "the telnet option reaches the stream unchanged");

	section_report(20);
}

// A CRLF pair can be cut between two converted buffers: the CR ends one and the LF opens the
// next. The pair must still become one line break; a lookahead confined to its own buffer turns
// it into two, which inserts a blank line into whatever text the user typed or pasted.
static void test_igetch_crlf_split(void)
{
	int fd;

	printf("Testing #21 ...\n");

	if (igetch_pipe_open(&fd) < 0)
	{
		section_report(21);

		return;
	}

	igetch_pipe_write(fd, "a\r\nb", 4);
	check_int(igetch(100), 'a', "a character before a CRLF comes through");
	check_int(igetch(100), CR, "CR LF inside one buffer is a single line break");
	check_int(igetch(100), 'b', "the character after a CRLF comes through");

	// The second write opens with the LF of the first write's CR
	igetch_pipe_write(fd, "c\r", 2);
	check_int(igetch(100), 'c', "a character before a split CRLF comes through");
	check_int(igetch(100), CR, "the CR that ends a buffer is returned at once");
	igetch_pipe_write(fd, "\nd", 2);
	check_int(igetch(100), 'd', "the LF that opens the next buffer completes the CRLF instead of making a second break");

	// CR CR LF is two breaks, and the pair belongs to the second CR
	igetch_pipe_write(fd, "\r\r\n", 3);
	check_int(igetch(100), CR, "the first CR of CR CR LF is a break of its own");
	check_int(igetch(100), CR, "the CR LF behind it is the second break");

	igetch_pipe_write(fd, "\n", 1);
	check_int(igetch(100), CR, "a lone LF is converted to a break");

	// A byte that is not LF ends the pairing, so the LF behind it is a break again
	igetch_pipe_write(fd, "e\r", 2);
	check_int(igetch(100), 'e', "a character before a trailing CR comes through");
	check_int(igetch(100), CR, "a trailing CR is returned at once");
	igetch_pipe_write(fd, "h\n", 2);
	check_int(igetch(100), 'h', "a character opening the next buffer is not swallowed");
	check_int(igetch(100), CR, "the LF behind a non-LF byte is a break of its own");

	// The pair must not survive the flush between screens either: the drain below consumes this
	// CR as the last byte of a buffer, so only the reset behind the drain can end the pair
	igetch_pipe_write(fd, "g\r", 2);
	igetch_reset();
	igetch_pipe_write(fd, "\ni", 2);
	check_int(igetch(100), CR, "a flush ends a pair left pending by its drain, so the LF is a break");
	check_int(igetch(100), 'i', "input after the flushed pair continues");

	close(fd);
	igetch_pipe_teardown();

	section_report(21);
}

// glibc's "//IGNORE" consumes the whole input and still reports EILSEQ for the bytes it
// dropped: in_buf is already at the end, so the error path must not re-arm in_bytes from it
// and copy bytes past the source buffer
static void test_ignore_invalid_input(void)
{
	unsigned char *in;
	char out[16];
	int in_len = 4;
	int in_off = 0;
	int out_len = 0;
	int ret;
	iconv_t cd;

	printf("Testing #22 ...\n");

	cd = iconv_open("UTF-8//IGNORE", "GBK");
	if (cd == (iconv_t)(-1))
	{
		printf("SKIP: no UTF-8//IGNORE from GBK\n");
		section_report(22);

		return;
	}

	if ((in = malloc(4)) == NULL)
	{
		iconv_close(cd);
		section_report(22);

		return;
	}
	in[0] = 0x00;
	in[1] = 'P';
	in[2] = 0xff;
	in[3] = 0xff;

	memset(out, 0, sizeof(out));
	ret = io_buf_conv(cd, (char *)in, &in_len, &in_off, out, sizeof(out), &out_len, 0);
	check_int(ret, 0, "io_buf_conv() succeeds on invalid input with //IGNORE");
	check_int(out_len, 2, "the valid bytes before the invalid ones are converted");
	check_true(out[0] == 0x00 && out[1] == 'P', "the converted bytes are the valid prefix");
	check_int(in_len, 0, "the source length resets once the input is consumed");
	check_int(in_off, 0, "the source offset resets once the input is consumed");

	free(in);
	iconv_close(cd);

	section_report(22);
}

static void test_resize_during_reset(void)
{
	int fd;
	int rows_before;
	int cols_before;
	int new_rows;
	int new_cols;

	printf("Testing #24 ...\n");

	if (igetch_pipe_open(&fd) < 0)
	{
		section_report(24);
		return;
	}

	io_screen_take_resize();
	rows_before = screen_rows;
	cols_before = screen_cols;
	new_rows = (rows_before == 40 ? 41 : 40);
	new_cols = (cols_before == 100 ? 101 : 100);

	check_int(io_screen_set_size(new_rows, new_cols), 1, "a resize is queued before the flush");
	igetch_reset();
	check_int(screen_rows, new_rows, "the flush applies the queued resize");
	check_int(screen_cols, new_cols, "the flush applies the queued width");
	check_int(io_screen_take_resize(), 1, "a resize seen during igetch_reset() is replayed once");
	check_int(io_screen_take_resize(), 0, "the replayed resize is consumed once");

	io_screen_set_size(rows_before, cols_before);
	io_screen_take_resize();
	igetch_pipe_teardown();

	section_report(24);
}

static void test_igetch_extended_keys(void)
{
	static const struct
	{
		const char *seq;
		int key;
		const char *what;
	} keys[] = {
		{"\033[C", KEY_RIGHT, "ESC [ C is Right"},
		{"\033[D", KEY_LEFT, "ESC [ D is Left"},
		{"\033[3~", KEY_DEL, "ESC [ 3 ~ is Delete"},
		{"\033[5~", KEY_PGUP, "ESC [ 5 ~ is PageUp"},
		{"\033[6~", KEY_PGDN, "ESC [ 6 ~ is PageDown"},
		{"\033OP", KEY_F1, "xterm F1"},
		{"\033OQ", KEY_F2, "xterm F2"},
		{"\033OR", KEY_F3, "xterm F3"},
		{"\033OS", KEY_F4, "xterm F4"},
		{"\033[11~", KEY_F1, "Fterm F1"},
		{"\033[12~", KEY_F2, "Fterm F2"},
		{"\033[13~", KEY_F3, "Fterm F3"},
		{"\033[14~", KEY_F4, "Fterm F4"},
		{"\033[15~", KEY_F5, "Fterm F5"},
		{"\033[17~", KEY_F6, "Fterm F6"},
		{"\033[18~", KEY_F7, "Fterm F7"},
		{"\033[19~", KEY_F8, "Fterm F8"},
		{"\033[20~", KEY_F9, "Fterm F9"},
		{"\033[21~", KEY_F10, "Fterm F10"},
		{"\033[22~", KEY_F11, "Fterm F11"},
		{"\033[23~", KEY_F11, "xterm F11 alternate"},
		{"\033[24~", KEY_F12, "xterm F12"},
		{"\033[V", KEY_SHIFT_F1, "Fterm Shift-F1"},
		{"\033[Z", KEY_SHIFT_F2, "Fterm Shift-F2"},
		{"\033[a", KEY_SHIFT_F3, "Fterm Shift-F3"},
		{"\033[b", KEY_SHIFT_F4, "Fterm Shift-F4"},
		{"\033[c", KEY_SHIFT_F5, "Fterm Shift-F5"},
		{"\033[d", KEY_SHIFT_F6, "Fterm Shift-F6"},
		{"\033[e", KEY_SHIFT_F7, "Fterm Shift-F7"},
		{"\033[f", KEY_SHIFT_F8, "Fterm Shift-F8"},
		{"\033[g", KEY_SHIFT_F9, "Fterm Shift-F9"},
		{"\033[h", KEY_SHIFT_F10, "Fterm Shift-F10"},
		{"\033[k", KEY_CTRL_F1, "Fterm Ctrl-F1"},
		{"\033[l", KEY_CTRL_F2, "Fterm Ctrl-F2"},
		{"\033[m", KEY_CTRL_F3, "Fterm Ctrl-F3"},
		{"\033[p", KEY_CTRL_F6, "Fterm Ctrl-F6"},
		{"\033[q", KEY_CTRL_F7, "Fterm Ctrl-F7"},
		{"\033[r", KEY_CTRL_F8, "Fterm Ctrl-F8"},
		{"\033[s", KEY_CTRL_F9, "Fterm Ctrl-F9"},
		{"\033[t", KEY_CTRL_F10, "Fterm Ctrl-F10"},
		{"\033[1;5A", KEY_CTRL_UP, "xterm Ctrl-Up"},
		{"\033[1;5B", KEY_CTRL_DOWN, "xterm Ctrl-Down"},
		{"\033[1;5C", KEY_CTRL_RIGHT, "xterm Ctrl-Right"},
		{"\033[1;5D", KEY_CTRL_LEFT, "xterm Ctrl-Left"},
		{"\033[1;5F", KEY_CTRL_END, "xterm Ctrl-End"},
		{"\033[1;5H", KEY_CTRL_HOME, "xterm Ctrl-Home"},
		{"\033[1;5P", KEY_CTRL_F1, "xterm Ctrl-F1"},
		{"\033[1;5Q", KEY_CTRL_F2, "xterm Ctrl-F2"},
		{"\033[1;5R", KEY_CTRL_F3, "xterm Ctrl-F3"},
		{"\033[15;5~", KEY_CTRL_F5, "xterm Ctrl-F5"},
		{"\033[17;5~", KEY_CTRL_F6, "xterm Ctrl-F6"},
		{"\033[18;5~", KEY_CTRL_F7, "xterm Ctrl-F7"},
		{"\033[19;5~", KEY_CTRL_F8, "xterm Ctrl-F8"},
		{"\033[20;5~", KEY_CTRL_F9, "xterm Ctrl-F9"},
		{"\033[21;5~", KEY_CTRL_F10, "xterm Ctrl-F10"},
		{"\033[23;5~", KEY_CTRL_F11, "xterm Ctrl-F11"},
		{"\033[24;5~", KEY_CTRL_F12, "xterm Ctrl-F12"},
		{"\033[1;2P", KEY_SHIFT_F1, "xterm Shift-F1"},
		{"\033[1;2Q", KEY_SHIFT_F2, "xterm Shift-F2"},
		{"\033[1;2R", KEY_SHIFT_F3, "xterm Shift-F3"},
		{"\033[1;2S", KEY_SHIFT_F4, "xterm Shift-F4"},
		{"\033[15;2~", KEY_SHIFT_F5, "xterm Shift-F5"},
		{"\033[17;2~", KEY_SHIFT_F6, "xterm Shift-F6"},
		{"\033[18;2~", KEY_SHIFT_F7, "xterm Shift-F7"},
		{"\033[19;2~", KEY_SHIFT_F8, "xterm Shift-F8"},
		{"\033[20;2~", KEY_SHIFT_F9, "xterm Shift-F9"},
		{"\033[21;2~", KEY_SHIFT_F10, "xterm Shift-F10"},
		{"\033[23;2~", KEY_SHIFT_F11, "xterm Shift-F11"},
		{"\033[24;2~", KEY_SHIFT_F12, "xterm Shift-F12"},
		{NULL, 0, NULL}};
	int fd;
	int i;

	printf("Testing #23 ...\n");

	if (igetch_pipe_open(&fd) < 0)
	{
		section_report(23);
		return;
	}

	for (i = 0; keys[i].seq != NULL; i++)
	{
		igetch_pipe_write(fd, keys[i].seq, strlen(keys[i].seq));
		check_int(igetch(100), keys[i].key, keys[i].what);
	}

	close(fd);
	igetch_pipe_teardown();

	section_report(23);
}

// Legacy GBK output maps U+30FB (KATAKANA MIDDLE DOT) to U+00B7 so glibc's
// GBK//TRANSLIT emits A1 A4 for Cterm instead of turning the character into '?'
static void test_gbk_legacy_output(void)
{
	char in[32];
	char out[32];
	int in_len;
	int in_off;
	int out_len;
	int ret;
	iconv_t cd;

	printf("Testing #25 ...\n");

	cd = iconv_open("GBK//TRANSLIT", "UTF-8");
	if (cd == (iconv_t)(-1))
	{
		printf("SKIP: no UTF-8 to GBK//TRANSLIT iconv\n");
		section_report(25);

		return;
	}

	// The whole three-byte sequence is mapped to GBK A1 A4 when legacy_gbk is enabled
	memcpy(in, "\xe3\x83\xbb", 4);
	in_len = 3;
	in_off = 0;
	out_len = 0;
	memset(out, 0, sizeof(out));
	iconv(cd, NULL, NULL, NULL, NULL);
	ret = io_buf_conv(cd, in, &in_len, &in_off, out, sizeof(out), &out_len, 1);
	check_int(ret, 0, "legacy GBK output maps U+30FB");
	check_int(out_len, 2, "U+30FB becomes two GBK bytes");
	check_true((unsigned char)out[0] == 0xa1 && (unsigned char)out[1] == 0xa4,
			   "U+30FB maps to the GBK middle dot A1 A4");
	check_int(in_len, 0, "the mapped sequence is consumed");
	check_int(in_off, 0, "the mapped sequence resets the input offset");

	// The mapping applies inside a longer run, not just at offset zero
	memcpy(in, "a\xe3\x83\xbb" "b", 6);
	in_len = 5;
	in_off = 0;
	out_len = 0;
	memset(out, 0, sizeof(out));
	iconv(cd, NULL, NULL, NULL, NULL);
	ret = io_buf_conv(cd, in, &in_len, &in_off, out, sizeof(out), &out_len, 1);
	check_int(ret, 0, "legacy GBK output maps U+30FB inside a run");
	check_int(out_len, 4, "the surrounding ASCII joins the mapped character");
	check_true(out[0] == 'a' && (unsigned char)out[1] == 0xa1 &&
			   (unsigned char)out[2] == 0xa4 && out[3] == 'b',
			   "only U+30FB is rewritten inside a mixed run");

	// U+2015 is encodable in GBK at A844, but legacy GB2312 terminals expect A1AA
	memcpy(in, "\xe2\x80\x95", 4);
	in_len = 3;
	in_off = 0;
	out_len = 0;
	memset(out, 0, sizeof(out));
	iconv(cd, NULL, NULL, NULL, NULL);
	ret = io_buf_conv(cd, in, &in_len, &in_off, out, sizeof(out), &out_len, 1);
	check_int(ret, 0, "legacy GBK output maps U+2015");
	check_int(out_len, 2, "U+2015 becomes two GBK bytes");
	check_true((unsigned char)out[0] == 0xa1 && (unsigned char)out[1] == 0xaa,
			   "U+2015 maps to the GB2312/legacy horizontal bar A1 AA");
	check_int(in_len, 0, "the mapped U+2015 sequence is consumed");

	// Without the legacy flag the input is left for iconv's own transliteration, whose
	// output for U+30FB differs between iconv implementations
	memcpy(in, "\xe3\x83\xbb", 4);
	in_len = 3;
	in_off = 0;
	out_len = 0;
	memset(out, 0, sizeof(out));
	iconv(cd, NULL, NULL, NULL, NULL);
	ret = io_buf_conv(cd, in, &in_len, &in_off, out, sizeof(out), &out_len, 0);
	check_int(ret, 0, "non-legacy output still converts U+30FB");
	check_true(out_len > 0, "non-legacy transliteration emits output");
	check_true((unsigned char)in[0] == 0xe3 && (unsigned char)in[1] == 0x83 &&
			   (unsigned char)in[2] == 0xbb,
			   "non-legacy output leaves the internal UTF-8 unchanged");

	// A sequence split across two source buffers is mapped once its tail arrives
	memcpy(in, "\xe6\xb5\x8b\xe3\x83", 6);
	in_len = 5;
	in_off = 0;
	out_len = 0;
	memset(out, 0, sizeof(out));
	iconv(cd, NULL, NULL, NULL, NULL);
	ret = io_buf_conv(cd, in, &in_len, &in_off, out, sizeof(out), &out_len, 1);
	check_int(ret, 0, "a split U+30FB leaves the incomplete tail for the next call");
	check_int(out_len, 2, "the complete character before the split is converted");
	check_int(in_len, 2, "the incomplete UTF-8 tail stays in the source");
	check_int(in_off, 0, "the incomplete tail is compacted to the source start");
	check_true((unsigned char)in[0] == 0xe3 && (unsigned char)in[1] == 0x83,
			   "the incomplete tail keeps its original bytes");

	in[in_len++] = (char)0xbb;
	out_len = 0;
	memset(out, 0, sizeof(out));
	iconv(cd, NULL, NULL, NULL, NULL);
	ret = io_buf_conv(cd, in, &in_len, &in_off, out, sizeof(out), &out_len, 1);
	check_int(ret, 0, "the completed split U+30FB maps on the next call");
	check_int(out_len, 2, "the completed split character becomes two GBK bytes");
	check_true((unsigned char)out[0] == 0xa1 && (unsigned char)out[1] == 0xa4,
			   "the completed split maps to GBK A1 A4");
	check_int(in_len, 0, "the completed split sequence is consumed");

	// KEY_CONTROL pairs pass through without being scanned as UTF-8
	in[0] = (char)KEY_CONTROL;
	in[1] = 'A';
	memcpy(in + 2, "\xe3\x83\xbb", 3);
	in_len = 5;
	in_off = 0;
	out_len = 0;
	memset(out, 0, sizeof(out));
	iconv(cd, NULL, NULL, NULL, NULL);
	ret = io_buf_conv(cd, in, &in_len, &in_off, out, sizeof(out), &out_len, 1);
	check_int(ret, 0, "legacy GBK output keeps a control pair intact");
	check_int(out_len, 4, "the control pair plus the mapped sequence produce four bytes");
	check_true((unsigned char)out[0] == KEY_CONTROL && out[1] == 'A' &&
			   (unsigned char)out[2] == 0xa1 && (unsigned char)out[3] == 0xa4,
			   "the control pair precedes the mapped middle dot");

	iconv_close(cd);
	section_report(25);
}

int main(void)
{
	if (log_begin("~test_io.log", "~test_io_error.log") < 0)
	{
		printf("Open log error\n");

		return -1;
	}

	log_common_redir(STDOUT_FILENO);
	log_error_redir(STDERR_FILENO);

	// A few iconv handles are opened and closed per test; keep them off the shared stdio pair
	test_null();
	test_ascii_identity();
	test_wide_utf8();
	test_incomplete_tail();
	test_control_pair();
	test_conv_init_cleanup();
	test_screen_size();
	test_telnet_filter();
	test_igetch_keys();
	test_igetch_split_sequence();
	test_igetch_unknown_sequence();
	test_igetch_sequence_expiry();
	test_igetch_eof();
	test_igetch_split_unknown();
	test_conv_output_full();
	test_output_backpressure();
	test_control_pair_atomicity();
	test_buffer_geometry();
	test_peer_gone_quiet_producer();
	test_telnet_negotiate_transport();
	test_igetch_crlf_split();
	test_ignore_invalid_input();
	test_gbk_legacy_output();
	test_igetch_extended_keys();
	test_resize_during_reset();

	if (failed_count > 0)
	{
		printf("Failed: %d of %d checks\n", failed_count, check_count);

		return -1;
	}

	printf("Done\n");

	log_end();
	unlink("~test_io.log");
	unlink("~test_io_error.log");
	return 0;
}
