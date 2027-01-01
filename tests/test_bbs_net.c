/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * test_bbs_net
 *   - tester for the relay helpers of the site hopper
 *
 * Copyright (C) 2004-2005, 2025-2027  Ling YE <leaflet@leafok.com>
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "bbs.h"
#include "bbs_net.h"
#include "common.h"
#include "io.h"
#include "log.h"
#include "login.h"
#include "menu.h"
#include "screen.h"
#include "str_process.h"
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <poll.h>
#include <signal.h>
#include <sys/socket.h>
#include <sys/wait.h>

// The helpers under test are static, so the module is taken in as source instead of linked.
// Everything the exercised paths reach past these helpers leaves the process, and none of that
// happens here: the definitions below answer them without connecting anywhere, without touching
// a terminal and without a database. The only real system calls left are the clock and the
// socketpair that carries the NAWS frames.
// The remote SSH keepalive is counted in place of libssh's call because the helper is exercised
// without a remote SSH server.
static int ssh_keepalive_calls = 0;
int test_ssh_send_keepalive(ssh_session session);
#define ssh_send_keepalive test_ssh_send_keepalive
#include <bbs_net.c>
#undef ssh_send_keepalive

int test_ssh_send_keepalive(ssh_session session)
{
	(void)session;
	ssh_keepalive_calls++;

	return SSH_OK;
}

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

static void check_str(const char *actual, const char *expected, const char *what)
{
	check_count++;

	if (strcmp(actual, expected) != 0)
	{
		failed_count++;
		printf("FAILED: %s = [%.40s], expected [%.40s]\n", what, actual, expected);
	}
}

static void check_bytes(const unsigned char *actual, const unsigned char *expected,
						size_t len, const char *what)
{
	check_count++;

	if (memcmp(actual, expected, len) != 0)
	{
		failed_count++;
		printf("FAILED: %s differs over %zu bytes\n", what, len);
	}
}

// What the relay would paint, one entry per prints(), stamped with the cursor from the last
// moveto(). The relay only ever draws the bar through these two calls, so nothing else needs a
// definition to observe.
#define RECORD_MAX 64
#define RECORD_LEN (LINE_BUFFER_LEN + 16)

static int record_count;
static int moveto_count;
static int iflush_count;
static int cursor_row;
static int cursor_col;
static int record_row[RECORD_MAX];
static int record_col[RECORD_MAX];
static char record[RECORD_MAX][RECORD_LEN];
static char top_left[LINE_BUFFER_LEN];
static char top_center[LINE_BUFFER_LEN];
static char bottom_msg[LINE_BUFFER_LEN];
static int show_bottom_calls;

static void record_reset(void)
{
	record_count = 0;
	moveto_count = 0;
	iflush_count = 0;
	cursor_row = 0;
	cursor_col = 0;
	top_left[0] = '\0';
	top_center[0] = '\0';
	bottom_msg[0] = '\0';
	show_bottom_calls = 0;
}

int show_top(const char *str_left, const char *str_center, const char *str_right)
{
	(void)str_right;
	snprintf(top_left, sizeof(top_left), "%s", str_left != NULL ? str_left : "");
	snprintf(top_center, sizeof(top_center), "%s", str_center != NULL ? str_center : "");
	return 0;
}

int show_bottom(const char *msg)
{
	show_bottom_calls++;
	snprintf(bottom_msg, sizeof(bottom_msg), "%s", msg != NULL ? msg : "");
	return 0;
}

void moveto(int row, int col)
{
	moveto_count++;
	cursor_row = row;
	cursor_col = col;
}

int prints(const char *format, ...)
{
	va_list ap;
	int len;

	if (record_count >= RECORD_MAX)
	{
		return 0;
	}

	va_start(ap, format);
	len = vsnprintf(record[record_count], RECORD_LEN, format, ap);
	va_end(ap);
	record_row[record_count] = cursor_row;
	record_col[record_count] = cursor_col;
	record_count++;

	return len;
}

void clearscr(void)
{
}

void clrtoeol(void)
{
}

int iflush(void)
{
	iflush_count++;

	return 0;
}

int screen_wait_min_size(void)
{
	return 0;
}

int press_any_key(void)
{
	return 0;
}

int igetch(int timeout)
{
	(void)timeout;

	return -1;
}

static int str_input_calls;
static int str_input_ret[2] = {-1, -1};
static char str_input_value[2][32];
static enum io_echo_t str_input_echo[2];

int str_input(char *buffer, int buffer_length, enum io_echo_t echo_mode)
{
	int idx = str_input_calls < 2 ? str_input_calls : 1;

	str_input_echo[idx] = echo_mode;
	str_input_calls++;

	if (str_input_ret[idx] < 0)
	{
		buffer[0] = '\0';
		return -1;
	}

	snprintf(buffer, (size_t)buffer_length, "%s", str_input_value[idx]);
	return (int)strlen(buffer);
}

static long long test_monotonic_ms(void)
{
	struct timespec ts;

	if (clock_gettime(CLOCK_MONOTONIC, &ts) == -1)
	{
		return 0;
	}

	return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static int relay_client_rows = SCREEN_ROWS;
static int relay_client_cols = SCREEN_COLS;
static long long relay_resize_at_ms = -1;
static int relay_resize_fired;
static int relay_resize_rows = SCREEN_ROWS;
static int relay_resize_cols = SCREEN_COLS;

int io_screen_take_resize(void)
{
	if (!relay_resize_fired && relay_resize_at_ms >= 0 && test_monotonic_ms() >= relay_resize_at_ms)
	{
		relay_resize_fired = 1;
		relay_client_rows = relay_resize_rows;
		relay_client_cols = relay_resize_cols;
		return 1;
	}

	return 0;
}

int io_screen_set_size(int rows, int cols)
{
	(void)rows;
	(void)cols;

	return 0;
}

void io_screen_get_client_size(int *rows, int *cols)
{
	*rows = relay_client_rows;
	*cols = relay_client_cols;
}

int io_telnet_input_filter(unsigned char *buf, int len)
{
	(void)buf;

	return len;
}

// The relay hands the filtered text to this for charset conversion; a plain copy is enough here
// because these tests are about which bytes survive the telnet filter, not about conversion
static int io_buf_conv_calls;

int io_buf_conv(iconv_t cd, char *p_buf, int *p_buf_len, int *p_buf_offset,
				char *p_conv, size_t conv_size, int *p_conv_len, int legacy_gbk)
{
	size_t len;

	(void)cd;
	(void)p_buf_offset;
	(void)legacy_gbk;

	io_buf_conv_calls++;
	len = (size_t)*p_buf_len < conv_size - 1 ? (size_t)*p_buf_len : conv_size - 1;
	memcpy(p_conv, p_buf, len);
	*p_conv_len = (int)len;
	*p_buf_len = 0;

	return 0;
}

int user_online_update(const char *action)
{
	(void)action;

	return 1;
}

int display_menu(MENU_SET *p_menu_set)
{
	(void)p_menu_set;

	return 0;
}

int menu_control(MENU_SET *p_menu_set, int key)
{
	(void)p_menu_set;
	(void)key;

	return 0;
}

// Globals the module expects from src/bbs.c, src/common.c, src/io.c and src/screen.c
volatile int SYS_server_exit = 0;
int SSH_v2 = 0;
int WS_v2 = 0;
ssh_session SSH_session = NULL;
ssh_channel SSH_channel = NULL;
ssh_event SSH_event = NULL;
char BBS_name[BBS_name_max_len + 1] = "Test BBS";
char BBS_address[BBS_address_max_len + 1] = "fenglin.test";
char BBS_username[BBS_username_max_len + 1] = "tester";
char stdio_charset[CHARSET_MAX_LEN + 1] = "UTF-8";
time_t BBS_last_access_tm = 0;
char CONF_BBSNET[] = "conf/bbsnet.conf";
char SSH_KNOWN_HOSTS_FILE[] = "~test_bbs_net_known_hosts";

// Feed a stream through the remote filter in chunks of at most one call each, collecting the
// text the way the relay would forward it. The filter works in place on the buffer it is given,
// so each chunk needs its own copy of the source bytes.
static int run_filter(const unsigned char *src, int len, int chunk, unsigned char *dst, int dst_size,
					  int *p_state, int *p_cmd, int *p_naws)
{
	int out_len = 0;
	int i = 0;

	while (i < len)
	{
		unsigned char part[LINE_BUFFER_LEN];
		int take = len - i < chunk ? len - i : chunk;
		int keep;

		if (take > (int)sizeof(part) || out_len + take > dst_size)
		{
			return -1;
		}

		memcpy(part, src + i, (size_t)take);
		keep = bbsnet_remote_filter(part, take, p_state, p_cmd, p_naws);
		memcpy(dst + out_len, part, (size_t)keep);
		out_len += keep;
		i += take;
	}

	return out_len;
}

static void test_remote_filter_text(void)
{
	unsigned char buf[] = "hello\r\n";
	int state = BBSNET_TELNET_DATA;
	int cmd = 0;
	int naws = 0;
	int out_len;

	printf("Testing #1: text without commands ...\n");

	out_len = bbsnet_remote_filter(buf, (int)sizeof(buf) - 1, &state, &cmd, &naws);

	check_int(out_len, 7, "passthrough length");
	check_str((char *)buf, "hello\r\n", "passthrough text");
	check_int(state, BBSNET_TELNET_DATA, "state after text");
	check_int(cmd, 0, "command after text");
	check_int(naws, 0, "naws after text");
}

static void test_remote_filter_commands(void)
{
	unsigned char will[] = {0xff, TELNET_WILL, 0x01};
	unsigned char dont[] = {0xff, TELNET_DONT, TELNET_OPT_NAWS};
	unsigned char do_naws[] = {0xff, TELNET_DO, TELNET_OPT_NAWS};
	unsigned char sb_naws[] = {0xff, TELNET_SB, TELNET_OPT_NAWS, 0x00, 0x50, 0x00, 0x18,
							   0xff, TELNET_SE};
	unsigned char escaped[] = {'a', 0xff, 0xff, 'b'};
	int state;
	int cmd;
	int naws;
	int out_len;

	printf("Testing #2: telnet commands are dropped ...\n");

	state = BBSNET_TELNET_DATA;
	cmd = 0;
	naws = 0;
	out_len = bbsnet_remote_filter(will, (int)sizeof(will), &state, &cmd, &naws);
	check_int(out_len, 0, "WILL ECHO length");
	check_int(cmd, TELNET_WILL, "WILL ECHO command");
	check_int(naws, 0, "WILL must not claim a resize request");
	check_int(state, BBSNET_TELNET_DATA, "WILL ECHO state");

	state = BBSNET_TELNET_DATA;
	naws = 0;
	out_len = bbsnet_remote_filter(dont, (int)sizeof(dont), &state, &cmd, &naws);
	check_int(out_len, 0, "DONT NAWS length");
	check_int(naws, 0, "DONT NAWS must not claim a resize request");

	state = BBSNET_TELNET_DATA;
	naws = 0;
	out_len = bbsnet_remote_filter(do_naws, (int)sizeof(do_naws), &state, &cmd, &naws);
	check_int(out_len, 0, "DO NAWS length");
	check_int(naws, 1, "DO NAWS detected");

	// The whole negotiation, option byte and payload included, is not text either
	state = BBSNET_TELNET_DATA;
	naws = 0;
	out_len = bbsnet_remote_filter(sb_naws, (int)sizeof(sb_naws), &state, &cmd, &naws);
	check_int(out_len, 0, "subnegotiation length");
	check_int(state, BBSNET_TELNET_DATA, "subnegotiation ended at SE");

	// 0xff 0xff is one literal 0xff in the stream, not a command: the relay must forward the
	// byte it escaped and forget the escape
	state = BBSNET_TELNET_DATA;
	out_len = bbsnet_remote_filter(escaped, (int)sizeof(escaped), &state, &cmd, &naws);
	escaped[out_len] = '\0';
	check_int(out_len, 2, "escaped 0xff length");
	check_str((char *)escaped, "ab", "escaped 0xff leaves the text around it");
	check_int(state, BBSNET_TELNET_DATA, "escaped 0xff state");
}

static void test_remote_filter_chunked(void)
{
	static const unsigned char raw[] = {'h', 0xff, TELNET_DO, TELNET_OPT_NAWS, 'i',
										0xff, TELNET_SB, TELNET_OPT_NAWS, 0x00, 0x14, 0x00, 0x0c,
										0xff, TELNET_SE, '!'};
	unsigned char once[sizeof(raw)];
	unsigned char stream[sizeof(raw) + 1];
	int state = BBSNET_TELNET_DATA;
	int cmd = 0;
	int naws = 0;
	int part_state = BBSNET_TELNET_DATA;
	int part_cmd = 0;
	int part_naws = 0;
	int out_len;
	int part_len;

	printf("Testing #3: the filter survives a split stream ...\n");

	// The command bytes arrive in the middle of text, which is what a read boundary looks like
	memcpy(once, raw, sizeof(raw));
	out_len = bbsnet_remote_filter(once, (int)sizeof(raw), &state, &cmd, &naws);
	once[out_len] = '\0';
	part_len = run_filter(raw, (int)sizeof(raw), 1, stream, (int)sizeof(stream),
						  &part_state, &part_cmd, &part_naws);

	check_int(part_len, out_len, "byte-at-a-time length");
	check_int(part_state, state, "byte-at-a-time state");
	check_int(part_naws, naws, "byte-at-a-time naws");
	stream[part_len] = '\0';
	check_bytes(stream, once, (size_t)out_len, "byte-at-a-time text");
	check_str((char *)stream, "hi!", "byte-at-a-time text is the plain text");

	// Two commands, one of them a subnegotiation, and only the three text bytes come out
	check_int(out_len, 3, "whole stream text length");
	check_str((char *)once, "hi!", "commands never reach the text");

	part_state = BBSNET_TELNET_DATA;
	part_cmd = 0;
	part_naws = 0;
	part_len = run_filter(raw, (int)sizeof(raw), 4, stream, (int)sizeof(stream),
						  &part_state, &part_cmd, &part_naws);
	check_int(part_len, out_len, "four-byte-chunk length");
	stream[part_len] = '\0';
	check_str((char *)stream, "hi!", "four-byte-chunk text");
	check_int(part_naws, 1, "four-byte-chunk naws");

	// A subnegotiation still open at the end of a chunk must not leak its payload as text
	{
		unsigned char open[] = {'x', 0xff, TELNET_SB, TELNET_OPT_NAWS, 0x00};
		unsigned char tail[sizeof(open)];
		unsigned char mid[] = {'x', 0xff, TELNET_SB, TELNET_OPT_NAWS, 0x00, 0xff, TELNET_DO,
							   TELNET_OPT_NAWS, 0xff, TELNET_SE, 'y'};
		unsigned char held[sizeof(mid)];
		int tail_state = BBSNET_TELNET_DATA;
		int held_state = BBSNET_TELNET_DATA;

		memcpy(tail, open, sizeof(open));
		out_len = bbsnet_remote_filter(tail, (int)sizeof(open), &tail_state, &part_cmd, &part_naws);
		tail[out_len] = '\0';
		check_int(out_len, 1, "open subnegotiation length");
		check_str((char *)tail, "x", "open subnegotiation holds its bytes back");
		check_int(tail_state, BBSNET_TELNET_SB, "open subnegotiation stays across the chunk");

		// Only SE closes it. A server that sends a bare IAC inside the payload, instead of the
		// escaped pair the protocol asks for, must not have the rest of the payload dumped onto
		// the screen or read as a negotiation of its own.
		memcpy(held, mid, sizeof(mid));
		part_naws = 0;
		out_len = bbsnet_remote_filter(held, (int)sizeof(mid), &held_state, &part_cmd, &part_naws);
		held[out_len] = '\0';
		check_int(out_len, 2, "IAC inside a payload length");
		check_str((char *)held, "xy", "only SE closes the subnegotiation");
		check_int(part_naws, 0, "the payload is not a negotiation");
		check_int(held_state, BBSNET_TELNET_DATA, "the payload ends at SE");
	}
}

static void test_naws_payload(void)
{
	unsigned char buf[4] = {0};

	printf("Testing #4: NAWS payload is columns then rows, big endian ...\n");

	bbsnet_naws_payload(buf, 24, 80);
	check_int(buf[0], 0x00, "columns high");
	check_int(buf[1], 80, "columns low");
	check_int(buf[2], 0x00, "rows high");
	check_int(buf[3], 24, "rows low");

	// A client wider than 255 columns must not fold onto itself: the remote site would be
	// resized to a grid neither side asked for
	bbsnet_naws_payload(buf, 512, 300);
	check_int((buf[0] << 8) | buf[1], 300, "columns over 255");
	check_int((buf[2] << 8) | buf[3], 512, "rows over 255");
}

static int read_all(int fd, unsigned char *buf, size_t len)
{
	size_t got = 0;
	ssize_t r;

	while (got < len)
	{
		r = recv(fd, buf + got, len - got, 0);
		if (r <= 0)
		{
			return -1;
		}
		got += (size_t)r;
	}

	return (int)got;
}

static void test_naws_frames(void)
{
	int sv[2];
	unsigned char buf[32];
	static const unsigned char answer[12] = {0xff, 0xfb, TELNET_OPT_NAWS, 0xff, 0xfa, TELNET_OPT_NAWS,
											 0x00, 0x50, 0x00, 0x18, 0xff, 0xf0};
	static const unsigned char report[9] = {0xff, 0xfa, TELNET_OPT_NAWS,
											0x00, 0x50, 0x00, 0x18, 0xff, 0xf0};
	int ret;

	printf("Testing #5: the NAWS frames on the wire ...\n");

	if (socketpair(AF_UNIX, SOCK_STREAM, 0, sv) != 0)
	{
		printf("SKIP: socketpair() failed (%d)\n", errno);
		return;
	}

	// Answering DO NAWS is WILL NAWS plus the window size in the same write, so the server
	// never sees the agreement without a size to go with it
	ret = bbsnet_answer_naws(sv[0], 24, 80);
	check_int(ret, 0, "answer_naws write result");
	check_int(read_all(sv[1], buf, sizeof(answer)), (int)sizeof(answer), "answer_naws frame length");
	check_bytes(buf, answer, sizeof(answer), "answer_naws frame");

	ret = bbsnet_report_naws(sv[0], 24, 80);
	check_int(ret, 0, "report_naws write result");
	check_int(read_all(sv[1], buf, sizeof(report)), (int)sizeof(report), "report_naws frame length");
	check_bytes(buf, report, sizeof(report), "report_naws frame");

	// The size that was asked for, in the order the peer decodes it
	ret = bbsnet_report_naws(sv[0], 50, 200);
	check_int(ret, 0, "large report_naws write result");
	check_int(read_all(sv[1], buf, sizeof(report)), (int)sizeof(report), "large report_naws length");
	check_int((buf[3] << 8) | buf[4], 200, "report_naws carries columns first");
	check_int((buf[5] << 8) | buf[6], 50, "report_naws carries rows second");

	close(sv[0]);
	close(sv[1]);
}

// The filled part of a progress-bar line is the text between the highlight colour and the rest
static int bar_filled(const char *line)
{
	const char *p = strstr(line, "\033[46m");
	int len = 0;

	if (p == NULL)
	{
		return -1;
	}

	p += sizeof("\033[46m") - 1;
	while (p[len] != '\0' && memcmp(p + len, "\033[44m", sizeof("\033[44m") - 1) != 0)
	{
		len++;
	}

	return len;
}

// The percentage the bar prints inside its frame, which is where a clamp of the argument shows.
// The colour escape splits the digits at the fill boundary, so they are read from a copy that
// has the sequences taken out.
static int bar_percent(const char *line)
{
	char plain[RECORD_LEN];
	const char *p = line;
	const char *q;
	int out = 0;
	int digits = 0;
	int value = 0;

	while (*p != '\0' && out < (int)sizeof(plain) - 1)
	{
		if (*p == '\033' && *(p + 1) == '[')
		{
			p += 2;
			while (*p != '\0' && *p != 'm')
			{
				p++;
			}
			if (*p == 'm')
			{
				p++;
			}
			continue;
		}

		plain[out++] = *p++;
	}
	plain[out] = '\0';

	q = strchr(plain, '%');
	if (q == NULL)
	{
		return -1;
	}

	while (digits < 3 && q > plain && *(q - 1) >= '0' && *(q - 1) <= '9')
	{
		q--;
		digits++;
	}

	while (digits > 0)
	{
		value = value * 10 + (*q - '0');
		q++;
		digits--;
	}

	return value;
}

static void test_progress_bar(void)
{
	char dashes[LINE_BUFFER_LEN];
	char want[RECORD_LEN];

	printf("Testing #6: the progress bar geometry ...\n");

	memset(dashes, '-', 20);
	dashes[20] = '\0';
	snprintf(want, sizeof(want), " %s \r\n", dashes);

	record_reset();
	progress_bar(50, 20);

	check_int(record_count, 3, "bar lines");
	check_int(moveto_count, 1, "bar moves once");
	check_int(record_row[0], 4, "bar starts at row 4");
	check_int(record_col[0], 1, "bar starts at column 1");
	check_str(record[0], want, "rule is a blank, 20 dashes, a blank");
	check_str(record[2], want, "the bar closes with the same rule");
	check_int(bar_filled(record[1]), 10, "half of 20 filled");
	check_int(bar_percent(record[1]), 50, "the bar labels its percent");
	check_int(iflush_count, 1, "bar is flushed");

	record_reset();
	progress_bar(0, 20);
	check_int(bar_filled(record[1]), 0, "0 percent fills nothing");
	check_int(bar_percent(record[1]), 0, "0 percent is labelled 0");

	record_reset();
	progress_bar(100, 20);
	check_int(bar_filled(record[1]), 20, "100 percent fills the bar");
	check_int(bar_percent(record[1]), 100, "100 percent is labelled 100");

	// The clamps: a percentage outside the range and a bar too narrow to frame itself
	record_reset();
	progress_bar(-10, 20);
	check_int(bar_filled(record[1]), 0, "negative percent fills nothing");
	check_int(bar_percent(record[1]), 0, "negative percent is labelled 0");

	record_reset();
	progress_bar(150, 20);
	check_int(bar_filled(record[1]), 20, "percent over 100 fills the bar");
	check_int(bar_percent(record[1]), 100, "percent over 100 is labelled 100");

	record_reset();
	progress_bar(50, 1);
	memset(dashes, '-', 4);
	dashes[4] = '\0';
	snprintf(want, sizeof(want), " %s \r\n", dashes);
	check_str(record[0], want, "a bar below 4 wide is drawn 4 wide");
	check_int(bar_filled(record[1]), 2, "a bar below 4 wide still halves");

	// The other end of the same guard: a bar asked for wider than the line it is drawn on has to
	// be cut down, otherwise the dashes run past the buffer
	record_reset();
	memset(dashes, '-', LINE_BUFFER_LEN - 3);
	dashes[LINE_BUFFER_LEN - 3] = '\0';
	snprintf(want, sizeof(want), " %s \r\n", dashes);
	progress_bar(50, LINE_BUFFER_LEN);
	check_str(record[0], want, "a bar over the line width is cut to fit");
	check_int(bar_filled(record[1]), (LINE_BUFFER_LEN - 3) / 2, "an over-wide bar still halves");

	// The rounding of the width follows len * percent / 100 for every width the caller passes
	record_reset();
	progress_bar(33, 10);
	check_int(bar_filled(record[1]), 3, "33 percent of 10 is 3");

	record_reset();
	progress_bar(50, PROGRESS_BAR_LEN);
	check_int(bar_filled(record[1]), 15, "half of the default bar is 15");
}

static void test_connect_timeout(void)
{
	struct timespec ts_begin;
	struct timespec ts_now;
	int progress_last = 0;
	int ret;

	printf("Testing #7: the connect deadline ...\n");

	if (clock_gettime(CLOCK_REALTIME, &ts_now) == -1)
	{
		printf("SKIP: clock_gettime() failed (%d)\n", errno);
		return;
	}

	// A start two seconds in the past against a 500 ms budget is already overdue
	ts_begin = ts_now;
	ts_begin.tv_sec -= 2;
	progress_last = 0;
	record_reset();
	ret = connect_timeout(&ts_begin, &ts_now, 500, &progress_last, PROGRESS_BAR_LEN);
	check_int(ret, 1, "overdue deadline returns 1");
	check_int(record_count, 4, "overdue deadline redraws and reports");
	check_str(record[record_count - 1], "\033[1;31m连接超时！\033[m\r\n", "timeout message");

	ts_begin = ts_now;
	progress_last = 0;
	record_reset();
	ret = connect_timeout(&ts_begin, &ts_now, 60000, &progress_last, PROGRESS_BAR_LEN);
	check_int(ret, 0, "fresh deadline keeps waiting");
	check_int(progress_last, 1, "first progress step is 1 percent");
	check_int(record_count, 3, "fresh deadline draws the bar once");

	// The bar is only redrawn when the percentage moves, so a second call in the same percent
	// must leave the screen alone
	record_reset();
	ret = connect_timeout(&ts_begin, &ts_now, 60000, &progress_last, PROGRESS_BAR_LEN);
	check_int(ret, 0, "second call still waiting");
	check_int(record_count, 0, "no redraw while the percent is unchanged");

	// A budget already spent to the last millisecond is overdue, not a zero-width bar
	ts_begin = ts_now;
	ts_begin.tv_sec -= 1;
	progress_last = 0;
	record_reset();
	ret = connect_timeout(&ts_begin, &ts_now, 1000, &progress_last, PROGRESS_BAR_LEN);
	check_int(ret, 1, "elapsed budget returns 1");
	check_int(bar_filled(record[1]), PROGRESS_BAR_LEN, "overdue bar is full");
}

// The relay and the session side share one question after a write hands back nothing: is the peer
// gone, or is the transport refusing more data for now. Both call sites depend on the answer being
// the same, so it is pinned here as a table. Getting it wrong on the SSH rows ends a session whose
// client is merely slow to drain, and getting it wrong on the socket row spins against a dead peer.
static void test_write_peer_gone_rule(void)
{
	printf("Testing #8: a write of nothing is flow control on a channel, gone on a socket ...\n");

	// A socket that accepts nothing has no reader left, whatever the flags say
	check_int(io_write_peer_gone(0, 0, 0), 1, "a socket writing nothing is gone");
	check_int(io_write_peer_gone(0, 1, 0), 1, "the channel flags do not soften a socket");

	// An SSH channel with a full window writes nothing without being closed at all
	check_int(io_write_peer_gone(1, 0, 0), 0, "a channel with no room is not a lost peer");

	// Either flag on its own is the peer being gone
	check_int(io_write_peer_gone(1, 1, 0), 1, "an EOF channel is a lost peer");
	check_int(io_write_peer_gone(1, 0, 1), 1, "a closed channel is a lost peer");
	check_int(io_write_peer_gone(1, 1, 1), 1, "both flags are a lost peer");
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

static int write_conf(const char *path, const char *text)
{
	FILE *fp = fopen(path, "w");

	if (fp == NULL)
	{
		return -1;
	}
	if (fputs(text, fp) == EOF)
	{
		fclose(fp);
		return -1;
	}
	return fclose(fp) == 0 ? 0 : -1;
}

static void test_bbsnet_conf(void)
{
	static const char *path = "~test_bbs_net.conf";
	char conf[8192];
	char long_org[ORG_NAME_MAX_LEN + 2];
	char long_site[SITE_NAME_MAX_LEN + 2];
	char long_host[HOSTNAME_MAX_LEN + 2];
	size_t off = 0;
	MENU *pm;
	MENU_ITEM *it;

	printf("Testing #9: bbsnet.conf parsing ...\n");
	unload_bbsnet_conf();
	check_int(load_bbsnet_conf("/nonexistent/bbsnet.conf"), -2, "missing config returns -2");
	check_true(bbsnet_menu.p_menu_pool == NULL && bbsnet_menu.p_menu_item_pool == NULL,
			   "missing config releases the pools");

	memset(long_org, 'o', sizeof(long_org) - 1);
	long_org[sizeof(long_org) - 1] = '\0';
	memset(long_site, 's', sizeof(long_site) - 1);
	long_site[sizeof(long_site) - 1] = '\0';
	memset(long_host, 'h', sizeof(long_host) - 1);
	long_host[sizeof(long_host) - 1] = '\0';

	off += (size_t)snprintf(conf + off, sizeof(conf) - off,
							"# comment\n\n"
							"org1 site1 host1 23 N UTF-8\n"
							"org2 site2 host2 2323 Y GBK\n"
							"org3 site3 host3 22 S UTF-8\n"
							"org4 site4 host4 23 Z UTF-8\n"
							"org5 site5 host5 23 s UTF-8\n"
							"org6 site6 host6 23 y UTF-8\n"
							"org7 site7 host7 23 N UTF-8 extra\n"
							"%s site host 23 N UTF-8\n"
							"org %s host 23 N UTF-8\n"
							"org site %s 23 N UTF-8\n"
							"org site host abc N UTF-8\n"
							"org site host 0 N UTF-8\n"
							"org site host 65536 N UTF-8\n"
							"org site host 123456 N UTF-8\n"
							"org site host\n"
							"org site host 23\n"
							"org site host 23 N\n"
							"org site host 23 N UTF-8 extra1 extra2\n",
							long_org, long_site, long_host);
	check_int(write_conf(path, conf), 0, "write config fixture");
	check_int(load_bbsnet_conf(path), 0, "valid entries load with errors skipped");
	unlink(path);

	check_int(bbsnet_menu.menu_item_count, 8, "eight valid entries are loaded");
	pm = (MENU *)bbsnet_menu.p_menu_pool;
	it = (MENU_ITEM *)bbsnet_menu.p_menu_item_pool;
	check_true(pm != NULL && it != NULL, "menu and item pools exist");
	if (pm != NULL && it != NULL)
	{
		check_int(pm->item_count, 8, "menu carries eight items");
		check_str(bbsnet_conf[0].org_name, "org1", "org name loaded");
		check_str(bbsnet_conf[0].site_name, "site1", "site name loaded");
		check_str(bbsnet_conf[0].host_name, "host1", "host name loaded");
		check_str(bbsnet_conf[0].port, "23", "port string loaded");
		check_str(bbsnet_conf[0].charset, "UTF-8", "charset loaded");
		check_int(bbsnet_conf[0].tunnel, BBSNET_TUNNEL_TELNET, "N selects telnet");
		check_int(bbsnet_conf[1].tunnel, BBSNET_TUNNEL_SSH, "Y selects SSH");
		check_int(bbsnet_conf[2].tunnel, BBSNET_TUNNEL_SSH_LOCAL_ONLY, "S selects SSH local only");
		check_int(bbsnet_conf[3].tunnel, BBSNET_TUNNEL_TELNET, "unknown tunnel character falls back to telnet");
		check_int(bbsnet_conf[4].tunnel, BBSNET_TUNNEL_TELNET, "lowercase s stays telnet");
		check_int(bbsnet_conf[5].tunnel, BBSNET_TUNNEL_SSH, "lowercase y selects SSH");
		check_str(bbsnet_conf[6].org_name, "org7", "extra fields are ignored");
		check_str(it[0].name, "A", "first hot key is A");
		check_str(it[0].action, "0", "first action id is 0");
		check_true(strstr(it[0].text, "site1") != NULL, "menu text carries the site name");
		check_int(it[0].row, 4, "first station row starts under the top rule");
		check_int(it[5].row, 4 + 5 / STATION_PER_LINE, "row follows station index");
		check_int(it[5].col, 5 + (5 % STATION_PER_LINE) * STATION_COL_SPACING,
				  "column follows station index");
		check_str(it[6].name, "G", "seventh hot key is G");
	}

	// More entries than MAXSTATION stop at the table limit
	off = 0;
	for (int i = 0; i < MAXSTATION + 3 && off + 64 < sizeof(conf); i++)
	{
		off += (size_t)snprintf(conf + off, sizeof(conf) - off, "o%s%d s%d h%d 23 N UTF-8\n",
								"x", i, i, i);
	}
	check_int(write_conf(path, conf), 0, "write overflow config fixture");
	check_int(load_bbsnet_conf(path), 0, "overflow config loads up to the limit");
	unlink(path);
	check_int(bbsnet_menu.menu_item_count, MAXSTATION, "station count is capped");
	pm = (MENU *)bbsnet_menu.p_menu_pool;
	it = (MENU_ITEM *)bbsnet_menu.p_menu_item_pool;
	if (pm != NULL && it != NULL)
	{
		check_int(pm->item_count, MAXSTATION, "menu item count is capped");
		check_str(it[25].name, "Z", "the 26th hot key is Z");
		check_str(it[26].name, "a", "hot key case flips after the uppercase stations");
		check_str(it[MAXSTATION - 1].name, "s", "last hot key is s");
		check_int(it[MAXSTATION - 1].row, 4 + (MAXSTATION - 1) / STATION_PER_LINE,
				  "all stations fit in three columns above the bottom frame");
		check_true(it[MAXSTATION - 1].row <= 18, "the last station row stays above the bottom rule");
	}
	unload_bbsnet_conf();
	check_true(bbsnet_menu.menu_count == 0 && bbsnet_menu.p_menu_pool == NULL &&
				   bbsnet_menu.p_menu_item_pool == NULL,
			   "unload releases the menu pools");
	unload_bbsnet_conf();
}

static void set_site(int tunnel, const char *host, const char *port, const char *charset)
{
	memset(&bbsnet_conf[0], 0, sizeof(bbsnet_conf[0]));
	strcpy(bbsnet_conf[0].org_name, "org");
	strcpy(bbsnet_conf[0].site_name, "site");
	snprintf(bbsnet_conf[0].host_name, sizeof(bbsnet_conf[0].host_name), "%s", host);
	snprintf(bbsnet_conf[0].port, sizeof(bbsnet_conf[0].port), "%s", port);
	bbsnet_conf[0].tunnel = (int8_t)tunnel;
	snprintf(bbsnet_conf[0].charset, sizeof(bbsnet_conf[0].charset), "%s", charset);
}

static void reset_str_input(void)
{
	str_input_calls = 0;
	memset(str_input_ret, 0, sizeof(str_input_ret));
	memset(str_input_value, 0, sizeof(str_input_value));
	memset(str_input_echo, 0, sizeof(str_input_echo));
	str_input_ret[0] = -1;
	str_input_ret[1] = -1;
}

static void test_bbsnet_display(void)
{
	static const char *path = "~test_bbs_net_display.conf";

	printf("Testing #10: site hopper display and selection ...\n");

	unload_bbsnet_conf();
	check_int(write_conf(path, "org1 site1 host1 23 N UTF-8\norg2 site2 host2 22 Y GBK\n"), 0,
			  "write display config");
	check_int(load_bbsnet_conf(path), 0, "display config loads");
	unlink(path);

	bbsnet_menu.menu_item_pos[0] = 1;
	record_reset();
	bbsnet_refresh();
	check_int(record_count, 33, "refresh draws the full frame");
	check_str(record[0], " ------------------------------------------------------------------------------ ", "frame top rule");
	check_str(record[32], " ------------------------------------------------------------------------------ ", "frame bottom rule");
	check_str(top_left, "站点穿梭", "title bar names the site hopper");
	check_str(top_center, "Test BBS", "title bar carries the BBS name");
	check_int(show_bottom_calls, 1, "refresh fills the bottom status row");
	check_str(bottom_msg, " [\033[1;32mCtrl-C \033[33m退出]", "status bar carries the exit hint");

	record_reset();
	bbsnet_selchange();
	check_int(record_count, 4, "selection change redraws two lines");
	check_true(strstr(record[0], "org2") != NULL && strstr(record[0], "site2") != NULL &&
				   strstr(record[0], "SSH") != NULL,
			   "selection line carries the selected site and tunnel type");
	check_true(strstr(record[2], "host2") != NULL && strstr(record[2], "22") != NULL &&
				   strstr(record[2], "GBK") != NULL,
			   "address line carries host, port and charset");
	check_str(record[1], "|", "selection line closes with the border");
	check_str(record[3], "|", "address line closes with the border");
	check_int(cursor_row, 5, "cursor parks on the selected station row");
	check_int(cursor_col, 1, "cursor parks inside Cterm's menu column range");

	unload_bbsnet_conf();
}

static void test_bbsnet_connect_guards(void)
{
	char saved_addr[sizeof(BBS_address)];
	int saved_server_exit = SYS_server_exit;
	int saved_ssh_v2 = SSH_v2;

	printf("Testing #11: bbsnet_connect input and setup guards ...\n");

	memcpy(saved_addr, BBS_address, sizeof(BBS_address));
	strcpy(BBS_address, "127.0.0.1");
	reset_str_input();

	// SSH-local-only station requires a local SSH login
	SSH_v2 = 0;
	set_site(BBSNET_TUNNEL_SSH_LOCAL_ONLY, "127.0.0.1", "22", "UTF-8");
	record_reset();
	check_int(bbsnet_connect(0), 0, "SSH-local-only refuses on a telnet login");
	check_true(record_count > 0 && strstr(record[0], "只有在以SSH方式登陆本站时") != NULL,
			   "SSH-local-only refusal message");

	// Prompt aborts: EOF, empty user, EOF on password, empty password
	set_site(BBSNET_TUNNEL_SSH, "bad host", "22", "UTF-8");
	reset_str_input();
	check_int(bbsnet_connect(0), -1, "username read failure aborts");
	check_int(str_input_calls, 1, "username failure stops before password");

	reset_str_input();
	str_input_ret[0] = 0;
	check_int(bbsnet_connect(0), 0, "empty username cancels");
	check_int(str_input_calls, 1, "empty username stops before password");

	reset_str_input();
	str_input_ret[0] = 0;
	strcpy(str_input_value[0], "user");
	check_int(bbsnet_connect(0), -1, "password read failure aborts");
	check_int(str_input_calls, 2, "password failure follows username");

	reset_str_input();
	str_input_ret[0] = 0;
	str_input_ret[1] = 0;
	strcpy(str_input_value[0], "user");
	check_int(bbsnet_connect(0), 0, "empty password cancels");
	check_int(str_input_calls, 2, "empty password follows username");

	// Both credentials supplied: the flow reaches remote host resolution and fails cleanly
	reset_str_input();
	str_input_ret[0] = 0;
	str_input_ret[1] = 0;
	strcpy(str_input_value[0], "user");
	strcpy(str_input_value[1], "secret");
	record_reset();
	check_int(bbsnet_connect(0), -1, "unresolvable remote host aborts the connection");
	check_int(str_input_calls, 2, "both prompts are used");
	check_int(str_input_echo[0], DOECHO, "username prompt echoes");
	check_int(str_input_echo[1], NOECHO, "password prompt hides input");
	check_true(record_count >= 2 && strstr(record[record_count - 2], "查找主机名失败") != NULL, "remote host failure message");
	check_str(record[record_count - 1], "\033[m", "cleanup resets terminal attributes");

	// Local address resolution failure
	strcpy(BBS_address, "bad host");
	set_site(BBSNET_TUNNEL_TELNET, "127.0.0.1", "23", "UTF-8");
	record_reset();
	check_int(bbsnet_connect(0), -1, "unresolvable local bind address aborts");

	// Remote address resolution failure on a telnet station
	strcpy(BBS_address, "127.0.0.1");
	set_site(BBSNET_TUNNEL_TELNET, "bad host", "23", "UTF-8");
	record_reset();
	check_int(bbsnet_connect(0), -1, "telnet station with unresolvable host aborts");
	check_true(record_count >= 2 && strstr(record[record_count - 2], "查找主机名失败") != NULL, "telnet host failure message");
	check_str(record[record_count - 1], "\033[m", "telnet failure cleanup resets terminal attributes");

	// Local bind to an address the host does not own fails before connecting
	strcpy(BBS_address, "203.0.113.1");
	set_site(BBSNET_TUNNEL_TELNET, "127.0.0.1", "23", "UTF-8");
	record_reset();
	check_int(bbsnet_connect(0), -1, "unbindable local address aborts");

	// A pending server shutdown stops the connect wait and unwinds the setup
	strcpy(BBS_address, "127.0.0.1");
	set_site(BBSNET_TUNNEL_TELNET, "127.0.0.1", "1", "UTF-8");
	SYS_server_exit = 1;
	record_reset();
	check_int(bbsnet_connect(0), -1, "server exit aborts the connect wait");
	SYS_server_exit = saved_server_exit;

	memcpy(BBS_address, saved_addr, sizeof(BBS_address));
	SSH_v2 = saved_ssh_v2;
}

static int open_local_listener(int *p_port)
{
	int fd;
	int one = 1;
	struct sockaddr_in sin;
	socklen_t len = sizeof(sin);

	if ((fd = socket(AF_INET, SOCK_STREAM, 0)) < 0)
	{
		return -1;
	}
	setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
	memset(&sin, 0, sizeof(sin));
	sin.sin_family = AF_INET;
	sin.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
	sin.sin_port = 0;
	if (bind(fd, (struct sockaddr *)&sin, sizeof(sin)) < 0 || listen(fd, 1) < 0 ||
		getsockname(fd, (struct sockaddr *)&sin, &len) < 0)
	{
		close(fd);
		return -1;
	}
	*p_port = ntohs(sin.sin_port);

	return fd;
}

static int relay_child_read(int fd, void *buf, size_t len, int timeout_ms)
{
	size_t got = 0;
	struct pollfd pfd;

	pfd.fd = fd;
	pfd.events = POLLIN;
	while (got < len)
	{
		pfd.revents = 0;
		if (poll(&pfd, 1, timeout_ms) <= 0)
		{
			return -1;
		}
		if (pfd.revents & (POLLERR | POLLHUP))
		{
			return -1;
		}
		if (pfd.revents & POLLIN)
		{
			ssize_t r = read(fd, (char *)buf + got, len - got);
			if (r <= 0)
			{
				return -1;
			}
			got += (size_t)r;
		}
	}

	return 0;
}

static int wait_child_timeout(pid_t pid, int *p_status, int timeout_ms)
{
	long long deadline;

	if (pid <= 0)
	{
		return -1;
	}
	deadline = test_monotonic_ms() + timeout_ms;
	while (1)
	{
		pid_t r = waitpid(pid, p_status, WNOHANG);

		if (r == pid)
		{
			return 1;
		}
		if (r < 0 && errno != EINTR)
		{
			return -1;
		}
		if (test_monotonic_ms() >= deadline)
		{
			break;
		}
		usleep(20 * 1000);
	}
	kill(pid, SIGKILL);
	(void)waitpid(pid, p_status, 0);
	return 0;
}

static void test_bbsnet_telnet_relay(void)
{
	char saved_addr[sizeof(BBS_address)];
	char port_str[8];
	char out[64];
	int listen_fd;
	int port;
	int in_pipe[2];
	int out_pipe[2];
	int save0;
	int save1;
	pid_t child;
	pid_t feeder;
	int status = 0;
	int feeder_status = 0;
	int ret;
	ssize_t n;
	size_t out_len = 0;

	printf("Testing #12: telnet relay forwards both directions ...\n");

	relay_client_rows = SCREEN_ROWS;
	relay_client_cols = SCREEN_COLS;
	relay_resize_at_ms = -1;
	relay_resize_fired = 0;

	if ((listen_fd = open_local_listener(&port)) < 0)
	{
		printf("SKIP: cannot create local listener (%d)\n", errno);
		return;
	}
	snprintf(port_str, sizeof(port_str), "%d", port);
	memcpy(saved_addr, BBS_address, sizeof(BBS_address));
	strcpy(BBS_address, "127.0.0.1");
	set_site(BBSNET_TUNNEL_TELNET, "127.0.0.1", port_str, "UTF-8");

	if (pipe(in_pipe) != 0 || pipe(out_pipe) != 0)
	{
		close(listen_fd);
		memcpy(BBS_address, saved_addr, sizeof(BBS_address));
		printf("SKIP: cannot create pipes (%d)\n", errno);
		return;
	}
	if ((save0 = dup(STDIN_FILENO)) < 0 || (save1 = dup(STDOUT_FILENO)) < 0)
	{
		close(listen_fd);
		close(in_pipe[0]);
		close(in_pipe[1]);
		close(out_pipe[0]);
		close(out_pipe[1]);
		memcpy(BBS_address, saved_addr, sizeof(BBS_address));
		printf("SKIP: cannot duplicate stdio (%d)\n", errno);
		return;
	}

	child = fork();
	if (child == 0)
	{
		char buf[2];
		int conn;

		alarm(10);
		close(in_pipe[0]);
		close(in_pipe[1]);
		close(out_pipe[0]);
		close(out_pipe[1]);
		conn = accept(listen_fd, NULL, NULL);

		if (conn < 0)
		{
			_exit(2);
		}
		if (relay_child_read(conn, buf, sizeof(buf), 5000) != 0 || memcmp(buf, "hi", 2) != 0)
		{
			close(conn);
			_exit(3);
		}
		if (write(conn, "hello\r\n", 7) != 7)
		{
			close(conn);
			_exit(4);
		}
		// Let the relay drain the bytes before close; some poll() implementations report
		// POLLHUP together with POLLIN and would drop the tail otherwise
		usleep(500 * 1000);
		close(conn);
		_exit(0);
	}
	close(listen_fd);
	feeder = fork();
	if (feeder == 0)
	{
		close(in_pipe[0]);
		close(out_pipe[0]);
		close(out_pipe[1]);
		usleep(300 * 1000);
		if (write(in_pipe[1], "hi", 2) != 2)
		{
			_exit(5);
		}
		close(in_pipe[1]);
		_exit(0);
	}

	dup2(in_pipe[0], STDIN_FILENO);
	dup2(out_pipe[1], STDOUT_FILENO);
	close(in_pipe[0]);
	close(out_pipe[1]);
	record_reset();
	io_buf_conv_calls = 0;
	ret = bbsnet_connect(0);
	close(in_pipe[1]);

	dup2(save0, STDIN_FILENO);
	dup2(save1, STDOUT_FILENO);
	close(save0);
	close(save1);
	while ((n = read(out_pipe[0], out + out_len, sizeof(out) - 1 - out_len)) > 0)
	{
		out_len += (size_t)n;
	}
	out[out_len] = '\0';
	close(out_pipe[0]);

	if (child > 0)
	{
		(void)wait_child_timeout(child, &status, 10000);
	}
	if (feeder > 0)
	{
		(void)wait_child_timeout(feeder, &feeder_status, 10000);
	}
	memcpy(BBS_address, saved_addr, sizeof(BBS_address));

	check_int(ret, 1, "relay returns normal disconnect");
	check_true(WIFEXITED(status) && WEXITSTATUS(status) == 0, "relay peer received input and exited cleanly");
	check_true(WIFEXITED(feeder_status) && WEXITSTATUS(feeder_status) == 0, "feeder delivered the client input");
	check_str(out, "hello\r\n", "remote output reached the client");
	check_int(io_buf_conv_calls, 0, "UTF-8 relay bypasses the conversion buffers");
}

static int run_connect_redirected(int *p_ret, char *out, size_t outsz)
{
	int in_pipe[2];
	int out_pipe[2];
	int save0;
	int save1;
	int ret;
	ssize_t n;
	size_t out_len = 0;

	if (pipe(in_pipe) != 0 || pipe(out_pipe) != 0)
	{
		return -1;
	}
	if ((save0 = dup(STDIN_FILENO)) < 0 || (save1 = dup(STDOUT_FILENO)) < 0)
	{
		close(in_pipe[0]);
		close(in_pipe[1]);
		close(out_pipe[0]);
		close(out_pipe[1]);
		return -1;
	}

	dup2(in_pipe[0], STDIN_FILENO);
	dup2(out_pipe[1], STDOUT_FILENO);
	close(in_pipe[0]);
	close(out_pipe[1]);
	ret = bbsnet_connect(0);
	dup2(save0, STDIN_FILENO);
	dup2(save1, STDOUT_FILENO);
	close(save0);
	close(save1);
	close(in_pipe[1]);

	while (out_len + 1 < outsz &&
		   (n = read(out_pipe[0], out + out_len, outsz - 1 - out_len)) > 0)
	{
		out_len += (size_t)n;
	}
	out[out_len] = '\0';
	close(out_pipe[0]);
	*p_ret = ret;

	return 0;
}

static void test_bbsnet_connect_failures(void)
{
	char saved_addr[sizeof(BBS_address)];
	char port_str[8];
	char out[64];
	int listen_fd;
	int port;
	int saved_ssh_v2 = SSH_v2;
	int status = 0;
	int ret = 0;
	pid_t child;

	printf("Testing #13: bbsnet_connect failure paths ...\n");
	memcpy(saved_addr, BBS_address, sizeof(BBS_address));
	strcpy(BBS_address, "127.0.0.1");
	relay_client_rows = SCREEN_ROWS;
	relay_client_cols = SCREEN_COLS;
	relay_resize_at_ms = -1;
	relay_resize_fired = 0;

	// A charset iconv cannot open fails after the remote connection was established
	if ((listen_fd = open_local_listener(&port)) >= 0)
	{
		snprintf(port_str, sizeof(port_str), "%d", port);
		child = fork();
		if (child == 0)
		{
			int conn;

			alarm(10);
			conn = accept(listen_fd, NULL, NULL);
			if (conn >= 0)
			{
				close(conn);
			}
			_exit(0);
		}
		close(listen_fd);
		set_site(BBSNET_TUNNEL_TELNET, "127.0.0.1", port_str, "NO-SUCH-CHARSET");
		record_reset();
		check_int(run_connect_redirected(&ret, out, sizeof(out)), 0, "charset failure run");
		if (child > 0)
		{
			(void)wait_child_timeout(child, &status, 10000);
		}
		check_int(ret, -1, "unknown remote charset aborts the connection");
		check_true(WIFEXITED(status) && WEXITSTATUS(status) == 0, "charset failure peer exits cleanly");
	}

	// An SSH station pointing at a non-SSH listener fails while connecting
	if ((listen_fd = open_local_listener(&port)) >= 0)
	{
		snprintf(port_str, sizeof(port_str), "%d", port);
		child = fork();
		if (child == 0)
		{
			int conn;

			alarm(10);
			conn = accept(listen_fd, NULL, NULL);
			if (conn >= 0)
			{
				if (write(conn, "not an ssh server\r\n", 19) != 19)
				{
					close(conn);
					_exit(7);
				}
				usleep(200 * 1000);
				close(conn);
			}
			_exit(0);
		}
		close(listen_fd);
		reset_str_input();
		str_input_ret[0] = 0;
		str_input_ret[1] = 0;
		strcpy(str_input_value[0], "user");
		strcpy(str_input_value[1], "secret");
		set_site(BBSNET_TUNNEL_SSH, "127.0.0.1", port_str, "UTF-8");
		record_reset();
		check_int(run_connect_redirected(&ret, out, sizeof(out)), 0, "SSH failure run");
		if (child > 0)
		{
			(void)wait_child_timeout(child, &status, 10000);
		}
		check_int(ret, -1, "non-SSH server aborts an SSH connection");
		check_int(str_input_calls, 2, "SSH failure used both prompts");
		check_true(WIFEXITED(status) && WEXITSTATUS(status) == 0, "SSH failure peer exits cleanly");
	}

	// SSH-local-only is allowed when the local login itself is SSH
	SSH_v2 = 1;
	reset_str_input();
	str_input_ret[0] = 0;
	str_input_ret[1] = 0;
	strcpy(str_input_value[0], "user");
	strcpy(str_input_value[1], "secret");
	set_site(BBSNET_TUNNEL_SSH_LOCAL_ONLY, "bad host", "22", "UTF-8");
	record_reset();
	check_int(bbsnet_connect(0), -1, "SSH-local-only proceeds from a local SSH login");
	check_int(str_input_calls, 2, "SSH-local-only prompted for credentials");
	SSH_v2 = saved_ssh_v2;

	memcpy(BBS_address, saved_addr, sizeof(BBS_address));
}

static void test_bbsnet_telnet_naws(void)
{
	static const unsigned char expected_answer[12] = {0xff, 0xfb, TELNET_OPT_NAWS,
													  0xff, 0xfa, TELNET_OPT_NAWS,
													  0x00, 80, 0x00, 24, 0xff, 0xf0};
	static const unsigned char expected_report[9] = {0xff, 0xfa, TELNET_OPT_NAWS,
													 0x00, 100, 0x00, 30, 0xff, 0xf0};
	char saved_addr[sizeof(BBS_address)];
	char port_str[8];
	char out[64];
	int listen_fd;
	int port;
	int in_pipe[2];
	int out_pipe[2];
	int save0;
	int save1;
	pid_t child;
	int status = 0;
	int ret;
	ssize_t n;
	size_t out_len = 0;

	printf("Testing #14: telnet NAWS answer and resize report ...\n");

	relay_client_rows = 24;
	relay_client_cols = 80;
	relay_resize_rows = 30;
	relay_resize_cols = 100;
	relay_resize_fired = 0;
	relay_resize_at_ms = test_monotonic_ms() + 1000;

	if ((listen_fd = open_local_listener(&port)) < 0)
	{
		printf("SKIP: cannot create local listener (%d)\n", errno);
		return;
	}
	snprintf(port_str, sizeof(port_str), "%d", port);
	memcpy(saved_addr, BBS_address, sizeof(BBS_address));
	strcpy(BBS_address, "127.0.0.1");
	set_site(BBSNET_TUNNEL_TELNET, "127.0.0.1", port_str, "UTF-8");

	if (pipe(in_pipe) != 0 || pipe(out_pipe) != 0)
	{
		close(listen_fd);
		memcpy(BBS_address, saved_addr, sizeof(BBS_address));
		printf("SKIP: cannot create pipes (%d)\n", errno);
		return;
	}
	if ((save0 = dup(STDIN_FILENO)) < 0 || (save1 = dup(STDOUT_FILENO)) < 0)
	{
		close(listen_fd);
		close(in_pipe[0]);
		close(in_pipe[1]);
		close(out_pipe[0]);
		close(out_pipe[1]);
		memcpy(BBS_address, saved_addr, sizeof(BBS_address));
		printf("SKIP: cannot duplicate stdio (%d)\n", errno);
		return;
	}

	child = fork();
	if (child == 0)
	{
		unsigned char do_naws[3] = {0xff, 0xfd, TELNET_OPT_NAWS};
		unsigned char answer[12];
		unsigned char report[9];
		int conn;

		alarm(10);
		close(in_pipe[0]);
		close(in_pipe[1]);
		close(out_pipe[0]);
		close(out_pipe[1]);
		conn = accept(listen_fd, NULL, NULL);
		if (conn < 0)
		{
			_exit(2);
		}
		if (write(conn, do_naws, sizeof(do_naws)) != (ssize_t)sizeof(do_naws))
		{
			close(conn);
			_exit(3);
		}
		if (relay_child_read(conn, answer, sizeof(answer), 5000) != 0 ||
			memcmp(answer, expected_answer, sizeof(answer)) != 0)
		{
			close(conn);
			_exit(4);
		}
		if (relay_child_read(conn, report, sizeof(report), 5000) != 0 ||
			memcmp(report, expected_report, sizeof(report)) != 0)
		{
			close(conn);
			_exit(5);
		}
		if (write(conn, "done\r\n", 6) != 6)
		{
			close(conn);
			_exit(6);
		}
		usleep(500 * 1000);
		close(conn);
		_exit(0);
	}
	close(listen_fd);

	dup2(in_pipe[0], STDIN_FILENO);
	dup2(out_pipe[1], STDOUT_FILENO);
	close(in_pipe[0]);
	close(out_pipe[1]);
	record_reset();
	ret = bbsnet_connect(0);
	close(in_pipe[1]);

	dup2(save0, STDIN_FILENO);
	dup2(save1, STDOUT_FILENO);
	close(save0);
	close(save1);
	while ((n = read(out_pipe[0], out + out_len, sizeof(out) - 1 - out_len)) > 0)
	{
		out_len += (size_t)n;
	}
	out[out_len] = '\0';
	close(out_pipe[0]);

	if (child > 0)
	{
		(void)wait_child_timeout(child, &status, 15000);
	}
	memcpy(BBS_address, saved_addr, sizeof(BBS_address));

	check_int(ret, 1, "NAWS relay returns normal disconnect");
	check_true(WIFEXITED(status) && WEXITSTATUS(status) == 0, "NAWS peer saw answer and resize report");
	check_str(out, "done\r\n", "NAWS relay still forwards remote output");
	relay_resize_at_ms = -1;
	relay_resize_fired = 0;
}

static void test_bbsnet_ssh_keepalive(void)
{
	long long last_ms = 5000;

	printf("Testing #15: SSH keepalive scheduling ...\n");
	check_int(bbsnet_ssh_keepalive_due(5000, &last_ms), 0, "keepalive not due at the baseline");
	check_int(bbsnet_ssh_keepalive_due(5000 + SSH_KEEPALIVE_INTERVAL_MS - 1, &last_ms), 0,
			  "keepalive not due just before the interval");
	check_int(last_ms, 5000, "not-due checks keep the baseline time");
	check_int(bbsnet_ssh_keepalive_due(5000 + SSH_KEEPALIVE_INTERVAL_MS, &last_ms), 1,
			  "keepalive due at the interval");
	check_int(last_ms, 5000 + SSH_KEEPALIVE_INTERVAL_MS, "due check advances the keepalive time");
	check_int(bbsnet_ssh_keepalive_due(5000 + SSH_KEEPALIVE_INTERVAL_MS + 1, &last_ms), 0,
			  "keepalive not due right after a send");
	check_int(bbsnet_ssh_keepalive_due(4000, &last_ms), 0, "backward time does not trigger keepalive");

	ssh_keepalive_calls = 0;
	bbsnet_ssh_keepalive(NULL);
	check_int(ssh_keepalive_calls, 2, "keepalive helper issues two libssh calls");
}

int main(int argc, char *argv[])
{
	(void)argc;
	(void)argv;
	signal(SIGPIPE, SIG_IGN);

	if (log_begin("~test_bbs_net.log", "~test_bbs_net_error.log") < 0)
	{
		printf("Open log error\n");
		return -1;
	}

	log_common_redir(STDOUT_FILENO);
	log_error_redir(STDERR_FILENO);

	test_remote_filter_text();
	test_remote_filter_commands();
	test_remote_filter_chunked();
	test_naws_payload();
	test_naws_frames();
	test_progress_bar();
	test_connect_timeout();
	test_write_peer_gone_rule();
	test_bbsnet_conf();
	test_bbsnet_display();
	test_bbsnet_connect_guards();
	test_bbsnet_telnet_relay();
	test_bbsnet_connect_failures();
	test_bbsnet_telnet_naws();
	test_bbsnet_ssh_keepalive();

	if (failed_count > 0)
	{
		printf("Failed: %d of %d checks\n", failed_count, check_count);

		log_end();
		unlink("~test_bbs_net.log");
		unlink("~test_bbs_net_error.log");

		return -1;
	}

	printf("Done\n");

	log_end();
	unlink("~test_bbs_net.log");
	unlink("~test_bbs_net_error.log");

	return 0;
}
