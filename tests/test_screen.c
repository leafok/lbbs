/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * test_screen
 *   - tester for screen.c input, pager, line input and header/footer helpers
 *
 * Copyright (C) 2004-2005, 2025-2027  Ling YE <leaflet@leafok.com>
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "bbs.h"
#include "common.h"
#include "file_loader.h"
#include "io.h"
#include "log.h"
#include "screen.h"
#include "str_process.h"
#include "text_meta.h"
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

int screen_rows = 24;
int screen_cols = 80;
volatile int SYS_server_exit = 0;
char BBS_username[BBS_username_max_len + 1] = "alice";
time_t BBS_login_tm = 0;
time_t BBS_last_access_tm = 0;
int BBS_mail_notify_flags = BBS_mail_notify_none;

char DATA_ACTIVE_BOARD[] = "data/active_board.txt";
char DATA_ARTICLE_HELP[] = "data/article_help.txt";
char DATA_READER_HELP[] = "data/reader_help.txt";

int link_page_show(const TEXT_META *meta)
{
	(void)meta;
	return 0;
}

static int check_count = 0;
static int failed_count = 0;

#define CHECK(cond, what)                                     \
	do                                                        \
	{                                                         \
		check_count++;                                        \
		if (!(cond))                                          \
		{                                                     \
			failed_count++;                                   \
			printf("FAIL: %s (line %d)\n", (what), __LINE__); \
		}                                                     \
	} while (0)

static char out_buf[131072];
static int iflush_count = 0;
static int outc_bell_count = 0;

static void out_append(const char *s)
{
	size_t used = strlen(out_buf);
	size_t n = strlen(s);

	if (used + n + 1 > sizeof(out_buf))
	{
		n = sizeof(out_buf) - 1 - used;
	}
	memcpy(out_buf + used, s, n);
	out_buf[used + n] = '\0';
}

int prints(const char *format, ...)
{
	char tmp[8192];
	va_list ap;
	int n;

	va_start(ap, format);
	n = vsnprintf(tmp, sizeof(tmp), format, ap);
	va_end(ap);
	if (n > 0)
	{
		out_append(tmp);
	}
	return n;
}

int outc(char c)
{
	if (c == '\a')
	{
		outc_bell_count++;
	}
	else
	{
		char s[2] = {c, '\0'};

		out_append(s);
	}
	return 0;
}

int iflush(void)
{
	iflush_count++;
	return 0;
}

static int key_queue[64];
static int key_len = 0;
static int key_pos = 0;
static int igetch_calls = 0;
static int igetch_reset_count = 0;
static int last_igetch_timeout = -1;
static int resize_rows_after_key = 0;

int igetch(int timeout)
{
	int key;

	igetch_calls++;
	last_igetch_timeout = timeout;
	if (key_pos < key_len)
	{
		key = key_queue[key_pos++];
		if (key == KEY_RESIZE && resize_rows_after_key > 0)
		{
			screen_rows = resize_rows_after_key;
			resize_rows_after_key = 0;
		}
		return key;
	}
	return KEY_TIMEOUT;
}

int igetch_t(int sec)
{
	return igetch(sec);
}

void igetch_reset(void)
{
	igetch_reset_count++;
}

static int too_small_queue[8];
static int too_small_len = 0;
static int too_small_pos = 0;
static int too_small_default = 0;

int io_screen_too_small(void)
{
	if (too_small_pos < too_small_len)
	{
		return too_small_queue[too_small_pos++];
	}
	return too_small_default;
}

static unsigned char echo_neg_buf[16];
static size_t echo_neg_len = 0;
static int echo_neg_count = 0;

int io_telnet_negotiate(const unsigned char *p_buf, size_t len)
{
	echo_neg_count++;
	echo_neg_len = len < sizeof(echo_neg_buf) ? len : sizeof(echo_neg_buf);
	memcpy(echo_neg_buf, p_buf, echo_neg_len);
	return 0;
}

// File shm and online-update stubs
static int shm_fail = 0;
static int detach_fail = 0;
static int detach_count = 0;
static int variant_exists = 0;
static int variant_name_calls = 0;
static char last_shm_name[128];
static const char *shm_data = NULL;
static size_t shm_data_len = 0;
static long shm_line_total = 0;
static const long *shm_offsets = NULL;
static void *const fake_shm_handle = (void *)1;

int file_variant_name(const char *filename, char *p_variant, size_t variant_size)
{
	variant_name_calls++;
	snprintf(p_variant, variant_size, "%s.eaw", filename);
	return 0;
}

int file_shm_exists(const char *filename)
{
	(void)filename;
	return variant_exists;
}

void *get_file_shm_readonly(const char *filename, size_t *p_data_len, long *p_line_total, const void **pp_data,
							const long **pp_line_offsets)
{
	snprintf(last_shm_name, sizeof(last_shm_name), "%s", filename);
	if (shm_fail)
	{
		return NULL;
	}
	if (p_data_len != NULL)
	{
		*p_data_len = shm_data_len;
	}
	if (p_line_total != NULL)
	{
		*p_line_total = shm_line_total;
	}
	if (pp_data != NULL)
	{
		*pp_data = shm_data;
	}
	if (pp_line_offsets != NULL)
	{
		*pp_line_offsets = shm_offsets;
	}
	return fake_shm_handle;
}

int detach_file_shm(void *p_shm)
{
	(void)p_shm;
	detach_count++;
	return detach_fail ? -1 : 0;
}

static char online_action[32];
static int online_update_count = 0;
static int online_update_ret = 0;

int user_online_update(const char *action)
{
	online_update_count++;
	snprintf(online_action, sizeof(online_action), "%s", action != NULL ? action : "(null)");
	return online_update_ret;
}

int log_printf(enum log_level_t log_level, const char *app_file, int app_line, const char *format, ...)
{
	(void)log_level;
	(void)app_file;
	(void)app_line;
	(void)format;
	return 0;
}

static void set_keys(const int *keys, int count)
{
	memcpy(key_queue, keys, (size_t)count * sizeof(int));
	key_len = count;
	key_pos = 0;
}

static void push_key(int key)
{
	key_queue[key_len++] = key;
}

static void reset_case(void)
{
	out_buf[0] = '\0';
	iflush_count = 0;
	outc_bell_count = 0;
	key_len = 0;
	key_pos = 0;
	igetch_calls = 0;
	igetch_reset_count = 0;
	last_igetch_timeout = -1;
	resize_rows_after_key = 0;
	too_small_len = 0;
	too_small_pos = 0;
	too_small_default = 0;
	echo_neg_len = 0;
	echo_neg_count = 0;
	shm_fail = 0;
	detach_fail = 0;
	detach_count = 0;
	variant_exists = 0;
	variant_name_calls = 0;
	last_shm_name[0] = '\0';
	shm_data = NULL;
	shm_data_len = 0;
	shm_line_total = 0;
	shm_offsets = NULL;
	online_action[0] = '\0';
	online_update_count = 0;
	online_update_ret = 0;
	screen_rows = 24;
	screen_cols = 80;
	UTF8_fixed_width = 1;
	SYS_server_exit = 0;
	BBS_username[0] = '\0';
	snprintf(BBS_username, sizeof(BBS_username), "alice");
	BBS_login_tm = time(NULL);
	BBS_last_access_tm = 0;
	BBS_mail_notify_flags = BBS_mail_notify_none;
}

static void push_utf8_zhong(void)
{
	push_key(0xe4);
	push_key(0xb8);
	push_key(0xad);
}

static int input_events[16];
static int input_event_count = 0;
static char input_last_buffer[32];
static int input_cr_continue = 0;
static int input_esc_continue = 0;
static int input_stop_key = -1;

static int test_input_handler(char *buffer, int key, void *p_ctx)
{
	(void)p_ctx;
	if (input_event_count < 16)
	{
		input_events[input_event_count++] = key;
	}
	snprintf(input_last_buffer, sizeof(input_last_buffer), "%s", buffer);
	if (key == input_stop_key)
	{
		return 0;
	}
	if (key == CR)
	{
		return input_cr_continue;
	}
	if (key == KEY_ESC)
	{
		return input_esc_continue;
	}
	return 1;
}

static void reset_input_events(void)
{
	input_event_count = 0;
	input_last_buffer[0] = '\0';
	input_cr_continue = 0;
	input_esc_continue = 0;
	input_stop_key = -1;
}

static char page_data[1024];
static long page_offsets[64];

static long build_lines(int count)
{
	long off = 0;

	page_offsets[0] = 0;
	for (int i = 0; i < count; i++)
	{
		off += snprintf(page_data + off, sizeof(page_data) - (size_t)off, "L%02d\n", i);
		page_offsets[i + 1] = off;
	}
	return count;
}

static int handler_msg(int *p_key, DISPLAY_CTX *p_ctx)
{
	if (*p_key == 0)
	{
		snprintf(p_ctx->msg, sizeof(p_ctx->msg), "help hint");
		return 0;
	}
	if (*p_key == 99)
	{
		return 99;
	}
	return 0;
}

int main(int argc, char *argv[])
{
	char buf[64];
	int keys[64];
	int n;

	(void)argc;
	(void)argv;

	printf("Testing #1: raw screen helpers ...\n");
	reset_case();
	moveto(2, 3);
	CHECK(strcmp(out_buf, "\033[2;3H") == 0, "moveto emits absolute position");
	out_buf[0] = '\0';
	moveto(-1, 0);
	CHECK(strcmp(out_buf, "\r") == 0, "moveto(-1) emits carriage return");
	out_buf[0] = '\0';
	clrtoeol();
	CHECK(strcmp(out_buf, "\033[K") == 0, "clrtoeol clears the line");
	out_buf[0] = '\0';
	clrline(2, 3);
	CHECK(strstr(out_buf, "\033[2;0H\033[K\033[3;0H\033[K") != NULL, "clrline walks the range");
	out_buf[0] = '\0';
	clrtobot(5);
	CHECK(strcmp(out_buf, "\033[5;0H\033[J\033[5;0H") == 0, "clrtobot jumps to the row and clears below");
	out_buf[0] = '\0';
	clrregion(3, 3);
	CHECK(strcmp(out_buf, "\033[3;0H\033[1M") == 0, "clrregion emits one delete-line");
	out_buf[0] = '\0';
	clrregion(4, 3);
	CHECK(out_buf[0] == '\0', "empty clrregion writes nothing");
	out_buf[0] = '\0';
	clearscr();
	CHECK(strcmp(out_buf, "\033[2J\033[1;1H") == 0, "clearscr clears and homes");
	CHECK(screen_list_rows() == 20, "screen_list_rows is rows minus headers/footer");

	printf("Testing #2: screen_wait_min_size guard ...\n");
	reset_case();
	CHECK(screen_wait_min_size() == 0 && igetch_calls == 0, "large enough screen returns immediately");
	reset_case();
	too_small_queue[0] = 1;
	too_small_queue[1] = 0;
	too_small_len = 2;
	push_key(CR);
	CHECK(screen_wait_min_size() == 0, "waiting returns after the screen grows");
	CHECK(strstr(out_buf, "终端窗口过小") != NULL && igetch_calls == 1, "too-small notice is shown once");
	reset_case();
	too_small_default = 1;
	push_key(KEY_NULL);
	CHECK(screen_wait_min_size() == -1, "KEY_NULL during resize waits returns -1");
	reset_case();
	too_small_default = 1;
	SYS_server_exit = 1;
	CHECK(screen_wait_min_size() == -1, "shutdown during resize wait returns -1");
	reset_case();
	too_small_default = 1;
	push_key(KEY_RESIZE);
	push_key(KEY_RESIZE);
	push_key(KEY_NULL);
	{
		const char *p = out_buf;
		int notice_count = 0;

		CHECK(screen_wait_min_size() == -1, "still-too-small resizes keep waiting");
		while ((p = strstr(p, "终端窗口过小")) != NULL)
		{
			notice_count++;
			p++;
		}
		CHECK(notice_count == 1, "resizing while still too small does not repaint the notice");
	}

	printf("Testing #3: press_any_key helpers ...\n");
	reset_case();
	keys[0] = 'A';
	set_keys(keys, 1);
	CHECK(press_any_key() == 'A', "press_any_key returns the pressed key");
	CHECK(strstr(out_buf, "按任意键继续") != NULL && igetch_reset_count == 1, "press_any_key shows the hint");
	reset_case();
	set_keys(keys, 0);
	push_key(0);
	push_key('B');
	CHECK(press_any_key_no_prompt(5) == 'B' && igetch_calls == 2, "press_any_key_no_prompt ignores a zero key");
	reset_case();
	push_key(KEY_TIMEOUT);
	CHECK(press_any_key_no_prompt(60) == KEY_TIMEOUT, "press_any_key_no_prompt returns timeout");

	printf("Testing #4: echo negotiation ...\n");
	reset_case();
	set_input_echo(1);
	CHECK(echo_neg_count == 1 && echo_neg_len == 3 && echo_neg_buf[0] == 0xff && echo_neg_buf[1] == 0xfc &&
			  echo_neg_buf[2] == 0x01 && iflush_count == 1,
		  "echo on sends WONT ECHO");
	reset_case();
	set_input_echo(0);
	CHECK(echo_neg_count == 1 && echo_neg_len == 6 && echo_neg_buf[1] == 0xfb && echo_neg_buf[2] == 0x01 &&
			  iflush_count == 1,
		  "echo off sends WILL ECHO and WILL SGA");

	printf("Testing #5: str_input editing ...\n");
	reset_case();
	push_key('a');
	push_key('b');
	push_key('c');
	push_key(CR);
	CHECK(str_input(buf, sizeof(buf), DOECHO) == 3 && strcmp(buf, "abc") == 0, "plain input is accepted");
	CHECK(strstr(out_buf, "abc") != NULL, "DOECHO shows typed characters");

	reset_case();
	push_key('x');
	push_key('y');
	push_key(CR);
	CHECK(str_input(buf, sizeof(buf), NOECHO) == 2 && strcmp(buf, "xy") == 0, "NOECHO still records input");
	CHECK(strstr(out_buf, "**") != NULL && strstr(out_buf, "xy") == NULL, "NOECHO masks characters");

	reset_case();
	push_key('a');
	push_key('b');
	push_key(KEY_ESC);
	CHECK(str_input(buf, sizeof(buf), DOECHO) == 0 && buf[0] == '\0', "ESC clears the input");

	reset_case();
	push_key(KEY_TIMEOUT);
	CHECK(str_input(buf, sizeof(buf), DOECHO) == -1, "timeout returns -1");
	reset_case();
	push_key(KEY_NULL);
	CHECK(str_input(buf, sizeof(buf), DOECHO) == -1, "KEY_NULL returns -1");

	reset_case();
	push_key(LF);
	push_key(3);
	push_key('a');
	push_key(BACKSPACE);
	push_key('b');
	push_key(CR);
	CHECK(str_input(buf, sizeof(buf), DOECHO) == 1 && strcmp(buf, "b") == 0, "LF/control/backspace are handled");
	CHECK(outc_bell_count == 0, "valid backspace does not ring");
	reset_case();
	push_key(BACKSPACE);
	push_key('a');
	push_key(CR);
	CHECK(str_input(buf, sizeof(buf), DOECHO) == 1 && strcmp(buf, "a") == 0, "backspace at zero is ignored");

	reset_case();
	push_utf8_zhong();
	push_key(CR);
	CHECK(str_input(buf, sizeof(buf), DOECHO) == 3 && strcmp(buf, "\xe4\xb8\xad") == 0, "UTF-8 input is stored");
	CHECK(strstr(out_buf, "\xe4\xb8\xad") != NULL, "DOECHO echoes the UTF-8 character");
	reset_case();
	push_utf8_zhong();
	push_key(BACKSPACE);
	push_key(CR);
	CHECK(str_input(buf, sizeof(buf), NOECHO) == 0 && buf[0] == '\0', "backspace removes a UTF-8 character");
	reset_case();
	push_key(0xe4);
	push_key(KEY_TIMEOUT);
	push_key('a');
	push_key(CR);
	CHECK(str_input(buf, sizeof(buf), DOECHO) == 1 && strcmp(buf, "a") == 0, "incomplete UTF-8 is dropped");

	reset_case();
	push_key('a');
	push_key('b');
	push_key('c');
	push_key(CR);
	CHECK(str_input(buf, 3, DOECHO) == 2 && strcmp(buf, "ab") == 0, "buffer limit refuses extra characters");
	CHECK(outc_bell_count == 1, "buffer limit rings the bell");

	reset_case();
	reset_input_events();
	push_key('a');
	push_key('b');
	push_key(BACKSPACE);
	push_key('c');
	push_key(CR);
	CHECK(str_input_ex(buf, sizeof(buf), DOECHO, test_input_handler, NULL) == 2 && strcmp(buf, "ac") == 0,
		  "str_input_ex accepts input with callback");
	CHECK(input_event_count == 5 && input_events[0] == 'a' && input_events[1] == 'b' &&
			  input_events[2] == BACKSPACE && input_events[3] == 'c' && input_events[4] == CR,
		  "callback receives keys in order including edits and CR");

	reset_case();
	reset_input_events();
	input_cr_continue = 1;
	push_key('a');
	push_key(CR);
	push_key('b');
	push_key('c');
	push_key(BACKSPACE);
	push_key(KEY_ESC);
	CHECK(str_input_ex(buf, sizeof(buf), DOECHO, test_input_handler, NULL) == 0 && buf[0] == '\0',
		  "callback can continue on CR and Esc clears the input");
	CHECK(input_event_count == 6 && input_events[1] == CR && input_events[4] == BACKSPACE &&
			  input_events[5] == KEY_ESC && input_last_buffer[0] == '\0',
		  "callback sees CR continuation, backspace and cleared Esc");

	reset_case();
	reset_input_events();
	input_esc_continue = 1;
	push_key('a');
	push_key(KEY_ESC);
	push_key('b');
	push_key(CR);
	CHECK(str_input_ex(buf, sizeof(buf), DOECHO, test_input_handler, NULL) == 1 && strcmp(buf, "b") == 0,
		  "callback can continue after Esc clears the input");

	reset_case();
	reset_input_events();
	input_esc_continue = 1;
	push_key('a');
	push_key('b');
	push_key('c');
	push_key(KEY_ESC);
	push_key('x');
	push_key('y');
	push_key(CR);
	CHECK(str_input_ex(buf, 4, DOECHO, test_input_handler, NULL) == 2 && strcmp(buf, "xy") == 0,
		  "Esc continuation resets the tracked display width");

	reset_case();
	reset_input_events();
	input_stop_key = Ctrl('C');
	push_key('a');
	push_key('b');
	push_key(Ctrl('C'));
	CHECK(str_input_ex(buf, sizeof(buf), DOECHO, test_input_handler, NULL) == 2 && strcmp(buf, "ab") == 0,
		  "handler can stop input on Ctrl-C");
	CHECK(input_event_count == 3 && input_events[0] == 'a' && input_events[1] == 'b' &&
			  input_events[2] == Ctrl('C'),
		  "callback receives Ctrl-C as the last key");

	reset_case();
	reset_input_events();
	push_key(3);
	push_key(KEY_UP);
	push_key('a');
	push_key(CR);
	CHECK(str_input_ex(buf, sizeof(buf), DOECHO, test_input_handler, NULL) == 1 && strcmp(buf, "a") == 0,
		  "callback receives non-editing keys without changing the input");
	CHECK(input_event_count == 4 && input_events[0] == 3 && input_events[1] == KEY_UP &&
			  input_events[2] == 'a' && input_events[3] == CR,
		  "handler is invoked for every non-timeout key");

	reset_case();
	reset_input_events();
	input_stop_key = 'b';
	push_key('a');
	push_key('b');
	push_key('c');
	push_key(CR);
	CHECK(str_input_ex(buf, sizeof(buf), DOECHO, test_input_handler, NULL) == 2 && strcmp(buf, "ab") == 0,
		  "callback returning zero stops input");
	CHECK(input_event_count == 2 && input_events[0] == 'a' && input_events[1] == 'b',
		  "stopped input does not read later keys");

	reset_case();
	push_key('a');
	push_key('b');
	push_key(CR);
	CHECK(str_input_ex(buf, sizeof(buf), DOECHO, NULL, NULL) == 2 && strcmp(buf, "ab") == 0,
		  "str_input_ex without callback behaves like str_input");

	printf("Testing #6: get_data editing and navigation ...\n");
	reset_case();
	snprintf(buf, sizeof(buf), "abc");
	push_key('X');
	push_key(CR);
	CHECK(get_data(1, 1, "p: ", buf, sizeof(buf), 10) == 4 && strcmp(buf, "abcX") == 0, "typing appends at end");

	reset_case();
	snprintf(buf, sizeof(buf), "abc");
	push_key(KEY_HOME);
	push_key('Z');
	push_key(CR);
	CHECK(get_data(1, 1, "p: ", buf, sizeof(buf), 10) == 4 && strcmp(buf, "Zabc") == 0, "Home moves to start");

	reset_case();
	snprintf(buf, sizeof(buf), "abc");
	push_key(KEY_LEFT);
	push_key(KEY_LEFT);
	push_key('M');
	push_key(CR);
	CHECK(get_data(1, 1, "p: ", buf, sizeof(buf), 10) == 4 && strcmp(buf, "aMbc") == 0, "Left moves the cursor");

	reset_case();
	snprintf(buf, sizeof(buf), "abc");
	push_key(KEY_LEFT);
	push_key(KEY_LEFT);
	push_key(KEY_LEFT);
	push_key(KEY_END);
	push_key('Y');
	push_key(CR);
	CHECK(get_data(1, 1, "p: ", buf, sizeof(buf), 10) == 4 && strcmp(buf, "abcY") == 0, "End moves to end");

	reset_case();
	snprintf(buf, sizeof(buf), "abc");
	push_key(BACKSPACE);
	push_key(CR);
	CHECK(get_data(1, 1, "p: ", buf, sizeof(buf), 10) == 2 && strcmp(buf, "ab") == 0, "backspace deletes last char");

	reset_case();
	snprintf(buf, sizeof(buf), "abc");
	push_key(KEY_HOME);
	push_key(KEY_DEL);
	push_key(CR);
	CHECK(get_data(1, 1, "p: ", buf, sizeof(buf), 10) == 2 && strcmp(buf, "bc") == 0, "Delete removes at cursor");

	reset_case();
	snprintf(buf, sizeof(buf), "\xe4\xb8\xad" "a");
	push_key(BACKSPACE);
	push_key(BACKSPACE);
	push_key(CR);
	CHECK(get_data(1, 1, "p: ", buf, sizeof(buf), 10) == 0 && buf[0] == '\0',
		  "backspace removes ASCII then the whole UTF-8 character");

	reset_case();
	snprintf(buf, sizeof(buf), "\xe4\xb8\xad" "a");
	push_key(KEY_HOME);
	push_key(KEY_DEL);
	push_key(CR);
	CHECK(get_data(1, 1, "p: ", buf, sizeof(buf), 10) == 1 && strcmp(buf, "a") == 0,
		  "Delete removes the whole UTF-8 character");

	reset_case();
	snprintf(buf, sizeof(buf), "ab");
	push_key(KEY_HOME);
	push_utf8_zhong();
	push_key(CR);
	CHECK(get_data(1, 1, "p: ", buf, sizeof(buf), 10) == 5 && strcmp(buf, "\xe4\xb8\xad" "ab") == 0,
		  "UTF-8 can be inserted in the middle");

	reset_case();
	snprintf(buf, sizeof(buf), "abc");
	push_key(KEY_ESC);
	CHECK(get_data(1, 1, "p: ", buf, sizeof(buf), 10) == 0 && buf[0] == '\0', "ESC clears get_data");

	reset_case();
	snprintf(buf, sizeof(buf), "abc");
	push_key(KEY_TIMEOUT);
	CHECK(get_data(1, 1, "p: ", buf, sizeof(buf), 10) == -1, "timeout returns -1");

	reset_case();
	snprintf(buf, sizeof(buf), "abc");
	push_key(KEY_UP);
	push_key('Q');
	push_key(KEY_DOWN);
	push_key('R');
	push_key(CR);
	CHECK(get_data(1, 1, "p: ", buf, sizeof(buf), 10) == 5 && strcmp(buf, "QabcR") == 0,
		  "Up/Down alias Home/End");

	reset_case();
	snprintf(buf, sizeof(buf), "abc");
	push_key(KEY_RESIZE);
	push_key('x');
	push_key(CR);
	CHECK(get_data(1, 1, "p: ", buf, sizeof(buf), 10) == 4 && strcmp(buf, "abcx") == 0, "resize redraws and continues");

	reset_case();
	snprintf(buf, sizeof(buf), "abc");
	too_small_default = 1;
	push_key(KEY_RESIZE);
	push_key(KEY_NULL);
	CHECK(get_data(1, 1, "p: ", buf, sizeof(buf), 10) == -1, "resize failure stops get_data");

	reset_case();
	screen_rows = 24;
	snprintf(buf, sizeof(buf), "abc");
	resize_rows_after_key = 30;
	push_key(KEY_RESIZE);
	push_key('x');
	push_key(CR);
	CHECK(get_data(screen_rows, 1, "p: ", buf, sizeof(buf), 10) == 4 && strcmp(buf, "abcx") == 0,
		  "resize keeps a bottom-row prompt with its buffer");
	CHECK(strstr(out_buf, "\033[30;1H") != NULL, "bottom-row prompt moves to the new bottom row");
	CHECK(strstr(out_buf, "\033[24;1H\033[K") != NULL, "old bottom-row prompt is cleared");

	reset_case();
	snprintf(buf, sizeof(buf), "ab");
	push_key('c');
	push_key(CR);
	CHECK(get_data(1, 1, "p: ", buf, 3, 10) == 2 && strcmp(buf, "ab") == 0 && outc_bell_count == 1,
		  "get_data buffer limit rings the bell");

	reset_case();
	buf[0] = '\0';
	push_utf8_zhong();
	push_key(CR);
	CHECK(get_data(1, 1, "p: ", buf, sizeof(buf), 1) == 0 && outc_bell_count == 1,
		  "wide character over the display limit is refused");

	printf("Testing #7: display_data_ex pager ...\n");
	reset_case();
	n = (int)build_lines(30);
	keys[0] = KEY_DOWN;
	keys[1] = KEY_PGUP;
	keys[2] = KEY_HOME;
	keys[3] = KEY_END;
	keys[4] = KEY_UP;
	keys[5] = KEY_PGUP;
	keys[6] = KEY_SPACE;
	keys[7] = KEY_PGDN;
	keys[8] = 0;
	keys[9] = 'x';
	keys[10] = KEY_LEFT;
	set_keys(keys, 11);
	n = (int)display_data_ex(page_data, n, page_offsets, 0, handler_msg, DATA_ARTICLE_HELP, NULL);
	CHECK(n == KEY_LEFT, "pager exits on Left");
	CHECK(strstr(out_buf, "L00") != NULL && strstr(out_buf, "help hint") != NULL, "pager draws data and handler hint");
	CHECK(BBS_last_access_tm > 0 && online_update_count > 0, "pager refreshes access and online action");

	reset_case();
	n = (int)build_lines(40);
	keys[0] = Ctrl('F');
	keys[1] = Ctrl('B');
	keys[2] = KEY_LEFT;
	set_keys(keys, 3);
	CHECK(display_data_ex(page_data, (long)n, page_offsets, 0, handler_msg, DATA_ARTICLE_HELP, NULL) == KEY_LEFT,
		  "pager exits on Left after Ctrl-F/B");
	CHECK(strstr(out_buf, "L39") != NULL, "Ctrl-F pages down");
	{
		const char *p_first = strstr(out_buf, "L00");
		CHECK(p_first != NULL && strstr(p_first + 1, "L00") != NULL, "Ctrl-B pages back up");
	}

	reset_case();
	n = (int)build_lines(3);
	push_key('K');
	CHECK(display_data_ex(page_data, n, page_offsets, 1, handler_msg, DATA_ARTICLE_HELP, NULL) == 'K',
		  "eof_exit=1 waits for a key and returns it");
	CHECK(strstr(out_buf, "按任意键继续") != NULL, "eof_exit=1 shows the wait prompt");
	CHECK(strstr(out_buf, "L02") != NULL, "short data is drawn before EOF");

	reset_case();
	n = (int)build_lines(3);
	CHECK(display_data_ex(page_data, n, page_offsets, 2, handler_msg, DATA_ARTICLE_HELP, NULL) == 0,
		  "eof_exit=2 exits without a key");

	reset_case();
	n = (int)build_lines(3);
	push_key(KEY_ESC);
	CHECK(display_data_ex(page_data, n, page_offsets, 0, handler_msg, DATA_ARTICLE_HELP, NULL) == KEY_ESC,
		  "eof_exit=0 waits for navigation and exits on ESC");

	reset_case();
	n = (int)build_lines(10);
	push_key(99);
	CHECK(display_data_ex(page_data, n, page_offsets, 0, handler_msg, DATA_ARTICLE_HELP, NULL) == 99,
		  "extended handler can stop the pager");

	reset_case();
	n = (int)build_lines(30);
	{
		long line_start = 5;

		push_key(KEY_RESIZE);
		CHECK(display_data_ex(page_data, n, page_offsets, 0, handler_msg, DATA_ARTICLE_HELP, &line_start) == KEY_RESIZE,
			  "resize returns KEY_RESIZE");
		CHECK(line_start == 5, "resize reports the top line");
	}

	reset_case();
	n = (int)build_lines(30);
	{
		long line_start = 3;

		too_small_default = 1;
		push_key(KEY_NULL);
		CHECK(display_data_ex(page_data, n, page_offsets, 0, handler_msg, DATA_ARTICLE_HELP, &line_start) == KEY_NULL,
			  "initial too-small screen returns KEY_NULL");
	}

	printf("Testing #8: display_file and header/footer ...\n");
	reset_case();
	n = (int)build_lines(3);
	shm_data = page_data;
	shm_data_len = (size_t)page_offsets[n];
	shm_line_total = n;
	shm_offsets = page_offsets;
	CHECK(display_file("welcome.txt", 2) == 0, "display_file draws and returns on eof_exit=2");
	CHECK(strcmp(last_shm_name, "welcome.txt") == 0 && detach_count == 1, "file shm is opened and detached");
	CHECK(online_update_count == 1 && strcmp(online_action, "VIEW_FILE") == 0, "display_file updates online action");

	reset_case();
	n = (int)build_lines(3);
	shm_data = page_data;
	shm_data_len = (size_t)page_offsets[n];
	shm_line_total = n;
	shm_offsets = page_offsets;
	UTF8_fixed_width = 0;
	variant_exists = 1;
	CHECK(display_file("welcome.txt", 2) == 0, "variable-width variant display succeeds");
	CHECK(strcmp(last_shm_name, "welcome.txt.eaw") == 0 && variant_name_calls == 1, "EAW variant is selected");

	reset_case();
	shm_fail = 1;
	CHECK(display_file("missing.txt", 2) == KEY_NULL, "missing shm returns KEY_NULL");

	reset_case();
	screen_cols = 80;
	CHECK(show_top("Left", "Mid", "Right") == 0, "show_top succeeds");
	CHECK(strstr(out_buf, "Left") != NULL && strstr(out_buf, "Mid") != NULL && strstr(out_buf, "Right") != NULL,
		  "show_top prints all three fields");
	CHECK(strstr(out_buf, "\033[5m") == NULL, "normal top text does not blink");

	reset_case();
	screen_cols = 100;
	CHECK(show_top("L", "M", "R") == 0 && strstr(out_buf, "L") != NULL, "show_top scales to wide screens");

	reset_case();
	BBS_mail_notify_flags = BBS_mail_notify_mail;
	CHECK(show_top("Left", "Mid", "Right") == 0 && strstr(out_buf, "[有新的信件]") != NULL &&
			  strstr(out_buf, "\033[5m[有新的信件]\033[m\033[1;44m") != NULL && strstr(out_buf, "Mid") == NULL,
		  "show_top blinks the new mail hint in the middle");

	reset_case();
	BBS_mail_notify_flags = BBS_mail_notify_reply;
	CHECK(show_top("Left", "Mid", "Right") == 0 && strstr(out_buf, "[有新的文章回复]") != NULL &&
			  strstr(out_buf, "\033[5m[有新的文章回复]\033[m\033[1;44m") != NULL && strstr(out_buf, "Mid") == NULL,
		  "show_top blinks the reply hint in the middle");

	reset_case();
	BBS_mail_notify_flags = BBS_mail_notify_mail | BBS_mail_notify_reply;
	CHECK(show_top("Left", "Mid", "Right") == 0 && strstr(out_buf, "[有新的信件/文章回复]") != NULL &&
			  strstr(out_buf, "\033[5m[有新的信件/文章回复]\033[m\033[1;44m") != NULL && strstr(out_buf, "Mid") == NULL,
		  "show_top blinks both unread categories in the middle");

	reset_case();
	snprintf(BBS_username, sizeof(BBS_username), "alice");
	BBS_login_tm = time(NULL) - 100;
	CHECK(show_bottom("hello") == 0, "show_bottom succeeds");
	CHECK(strstr(out_buf, "hello") != NULL && strstr(out_buf, "alice") != NULL && strstr(out_buf, "时间[") != NULL,
		  "show_bottom shows message, user and clock");
	reset_case();
	snprintf(BBS_username, sizeof(BBS_username), "alice");
	BBS_login_tm = time(NULL) - 2 * 24 * 3600;
	CHECK(show_bottom(NULL) == 0 && strstr(out_buf, "用户[") != NULL, "show_bottom accepts NULL message");

	reset_case();
	shm_fail = 1;
	CHECK(show_active_board() == KEY_NULL, "active board reports missing shm");
	reset_case();
	n = (int)build_lines(12);
	shm_data = page_data;
	shm_data_len = (size_t)page_offsets[n];
	shm_line_total = n;
	shm_offsets = page_offsets;
	CHECK(show_active_board() == 0 && strstr(out_buf, "L00") != NULL, "active board draws its lines");
	out_buf[0] = '\0';
	CHECK(show_active_board() == 0, "active board redraws inside the interval");

	printf("screen: %d of %d checks passed\n", check_count - failed_count, check_count);

	return (failed_count == 0 ? 0 : 1);
}
