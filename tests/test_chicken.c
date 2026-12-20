/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * test_chicken
 *   - tester for the chicken game: data load/save, egg creation, commands and menu actions
 *
 * Copyright (C) 2004-2005, 2025-2026  Ling YE <leaflet@leafok.com>
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "bbs.h"
#include "bwf.h"
#include "chicken.h"
#include "common.h"
#include "io.h"
#include "log.h"
#include "login.h"
#include "money.h"
#include "screen.h"
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

static time_t test_time(time_t *p_t);
#define time test_time
#include "chicken.c"
#undef time

static int check_count = 0;
static int failed_count = 0;

#define CHECK(cond, what)                                      \
	do                                                         \
	{                                                          \
		check_count++;                                         \
		if (!(cond))                                           \
		{                                                      \
			failed_count++;                                    \
			printf("FAILED: %s (line %d)\n", (what), __LINE__); \
		}                                                      \
	} while (0)

static time_t test_now = 1700000000; // 2023-11-14 22:13:20 UTC

static time_t test_time(time_t *p_t)
{
	if (p_t != NULL)
	{
		*p_t = test_now;
	}
	return test_now;
}

static struct tm test_localtime(void)
{
	struct tm pt;
	time_t t = test_now;

	localtime_r(&t, &pt);
	return pt;
}

/* ---- stubs for the screen / IO / money / user dependencies ---- */

char BBS_username[BBS_username_max_len + 1] = "alice";
time_t BBS_last_access_tm = 0;
volatile int SYS_server_exit = 0;

static char out_buf[65536];
static char log_buf[8192];
static int log_error_count = 0;

static int outc_count = 0;
static char outc_last = 0;
static int iflush_count = 0;
static int moveto_count = 0;
static int clrtoeol_count = 0;
static int clrline_count = 0;
static int clrtobot_count = 0;
static int clearscr_count = 0;

static int press_any_key_calls = 0;
static int press_any_key_no_prompt_calls = 0;
static int press_any_key_no_prompt_last_sec = -1;
static int press_any_key_no_prompt_queue[16];
static int press_any_key_no_prompt_queue_len = 0;
static int press_any_key_no_prompt_queue_pos = 0;
static int press_any_key_no_prompt_default = 0;

static int igetch_reset_calls = 0;
static int igetch_t_calls = 0;
static int igetch_t_last_sec = -1;
static int key_queue[32];
static int key_queue_len = 0;
static int key_queue_pos = 0;

typedef struct get_data_script_t
{
	int ret;
	const char *text;
	int expect_empty;
	int saw_empty;
} GET_DATA_SCRIPT;

static GET_DATA_SCRIPT gd_script[16];
static int gd_script_len = 0;
static int gd_script_pos = 0;
static int get_data_calls = 0;
static int get_data_last_max_display_len = -1;

static int badwords_script[16];
static int badwords_script_len = 0;
static int badwords_script_pos = 0;
static int badwords_calls = 0;
static char badwords_last_input[CHICKEN_NAME_LEN + 1];

static int money_balance_value = 100;
static int money_refresh_ret = 0;
static int money_refresh_calls = 0;
static int money_withdraw_ret = 1;
static int money_withdraw_calls = 0;
static int money_withdraw_last = -1;
static int money_deposit_ret = 1;
static int money_deposit_calls = 0;
static int money_deposit_last = -1;

static int user_online_update_ret = 0;
static int user_online_update_calls = 0;
static char user_online_update_last[32];
static char user_online_update_last_action[32];

static char userfile_path[FILE_PATH_LEN] = "var/chicken/chicken.dat";
static int setuserfile_calls = 0;

static int resize_take_queue[16];
static int resize_take_queue_len = 0;
static int resize_take_queue_pos = 0;
static int resize_too_small_ret = 0;
static int screen_wait_min_size_ret = 0;
static int screen_wait_min_size_calls = 0;

static void out_append(const char *s)
{
	size_t used = strlen(out_buf);
	size_t add = strlen(s);

	if (used + add + 1 >= sizeof(out_buf))
	{
		add = sizeof(out_buf) - 1 - used;
	}
	memcpy(out_buf + used, s, add);
	out_buf[used + add] = '\0';
}

int prints(const char *format, ...)
{
	char tmp[2048];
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
	outc_count++;
	outc_last = c;
	return 0;
}

int iflush(void)
{
	iflush_count++;
	return 0;
}

void moveto(int row, int col)
{
	(void)row;
	(void)col;
	moveto_count++;
}

void clrtoeol(void)
{
	clrtoeol_count++;
}

void clrline(int line_begin, int line_end)
{
	(void)line_begin;
	(void)line_end;
	clrline_count++;
}

void clrtobot(int line_begin)
{
	(void)line_begin;
	clrtobot_count++;
}

void clearscr(void)
{
	clearscr_count++;
}

int press_any_key(void)
{
	press_any_key_calls++;
	return 0;
}

int press_any_key_no_prompt(int sec)
{
	press_any_key_no_prompt_calls++;
	press_any_key_no_prompt_last_sec = sec;
	if (press_any_key_no_prompt_queue_pos < press_any_key_no_prompt_queue_len)
	{
		return press_any_key_no_prompt_queue[press_any_key_no_prompt_queue_pos++];
	}
	return press_any_key_no_prompt_default;
}

int igetch(int timeout)
{
	return igetch_t(timeout);
}

int igetch_t(int sec)
{
	igetch_t_calls++;
	igetch_t_last_sec = sec;
	if (key_queue_pos < key_queue_len)
	{
		return key_queue[key_queue_pos++];
	}
	return KEY_TIMEOUT;
}

void igetch_reset(void)
{
	igetch_reset_calls++;
}

int get_data(int row, int col, char *prompt, char *buffer, int buffer_length, int max_display_len)
{
	GET_DATA_SCRIPT *p;

	(void)row;
	(void)col;
	(void)prompt;
	get_data_calls++;
	get_data_last_max_display_len = max_display_len;

	if (gd_script_pos >= gd_script_len)
	{
		// Avoid an endless egg-creation prompt loop when a test script is short
		SYS_server_exit = 1;
		return -1;
	}

	p = &gd_script[gd_script_pos++];
	if (p->expect_empty)
	{
		p->saw_empty = (buffer[0] == '\0');
	}
	if (p->text != NULL)
	{
		snprintf(buffer, (size_t)buffer_length, "%s", p->text);
	}
	return p->ret;
}

int check_badwords(char *str, char c_replace)
{
	int ret;

	(void)c_replace;
	badwords_calls++;
	snprintf(badwords_last_input, sizeof(badwords_last_input), "%s", str);
	if (badwords_script_pos < badwords_script_len)
	{
		ret = badwords_script[badwords_script_pos++];
	}
	else
	{
		ret = 0;
	}
	return ret;
}

int money_balance(void)
{
	return money_balance_value;
}

int money_refresh(void)
{
	money_refresh_calls++;
	return money_refresh_ret;
}

int money_withdraw(int money)
{
	money_withdraw_calls++;
	money_withdraw_last = money;
	return money_withdraw_ret;
}

int money_deposit(int money)
{
	money_deposit_calls++;
	money_deposit_last = money;
	return money_deposit_ret;
}

int user_online_update(const char *action)
{
	user_online_update_calls++;
	if (action != NULL)
	{
		snprintf(user_online_update_last, sizeof(user_online_update_last), "%s", action);
		snprintf(user_online_update_last_action, sizeof(user_online_update_last_action), "%s", action);
	}
	else
	{
		user_online_update_last[0] = '\0';
	}
	return user_online_update_ret;
}

char *setuserfile(char *buf, size_t len, const char *filename)
{
	(void)filename;
	setuserfile_calls++;
	if (buf != NULL && len > 0)
	{
		snprintf(buf, len, "%s", userfile_path);
	}
	return buf;
}

int io_screen_take_resize(void)
{
	if (resize_take_queue_pos < resize_take_queue_len)
	{
		return resize_take_queue[resize_take_queue_pos++];
	}
	return 0;
}

int io_screen_too_small(void)
{
	return resize_too_small_ret;
}

int screen_wait_min_size(void)
{
	screen_wait_min_size_calls++;
	return screen_wait_min_size_ret;
}

int log_printf(enum log_level_t log_level, const char *app_file, int app_line, const char *format, ...)
{
	char tmp[1024];
	va_list ap;
	int n;
	size_t used;

	(void)app_file;
	(void)app_line;

	va_start(ap, format);
	n = vsnprintf(tmp, sizeof(tmp), format, ap);
	va_end(ap);

	if (log_level == LOG_LEVEL_ERROR)
	{
		log_error_count++;
	}
	if (n > 0)
	{
		used = strlen(log_buf);
		if (used + (size_t)n + 1 < sizeof(log_buf))
		{
			memcpy(log_buf + used, tmp, (size_t)n);
			log_buf[used + (size_t)n] = '\0';
		}
	}
	return n;
}

/* ---- script and workspace helpers ---- */

static void reset_stubs(void)
{
	out_buf[0] = '\0';
	log_buf[0] = '\0';
	log_error_count = 0;
	outc_count = 0;
	outc_last = 0;
	iflush_count = 0;
	moveto_count = 0;
	clrtoeol_count = 0;
	clrline_count = 0;
	clrtobot_count = 0;
	clearscr_count = 0;
	press_any_key_calls = 0;
	press_any_key_no_prompt_calls = 0;
	press_any_key_no_prompt_last_sec = -1;
	press_any_key_no_prompt_queue_len = 0;
	press_any_key_no_prompt_queue_pos = 0;
	press_any_key_no_prompt_default = 0;
	igetch_reset_calls = 0;
	igetch_t_calls = 0;
	igetch_t_last_sec = -1;
	key_queue_len = 0;
	key_queue_pos = 0;
	gd_script_len = 0;
	gd_script_pos = 0;
	get_data_calls = 0;
	get_data_last_max_display_len = -1;
	memset(gd_script, 0, sizeof(gd_script));
	badwords_script_len = 0;
	badwords_script_pos = 0;
	badwords_calls = 0;
	badwords_last_input[0] = '\0';
	money_balance_value = 100;
	money_refresh_ret = 0;
	money_refresh_calls = 0;
	money_withdraw_ret = 1;
	money_withdraw_calls = 0;
	money_withdraw_last = -1;
	money_deposit_ret = 1;
	money_deposit_calls = 0;
	money_deposit_last = -1;
	user_online_update_ret = 0;
	user_online_update_calls = 0;
	user_online_update_last[0] = '\0';
	user_online_update_last_action[0] = '\0';
	setuserfile_calls = 0;
	resize_take_queue_len = 0;
	resize_take_queue_pos = 0;
	resize_too_small_ret = 0;
	screen_wait_min_size_ret = 0;
	screen_wait_min_size_calls = 0;
}

static void reset_chicken_state(void)
{
	int i;

	weight = 50;
	satis = 5;
	day = 1;
	month = 1;
	age = 6;
	oo = 0;
	happy = 1;
	clean = 0;
	tiredstrong = 0;
	play = 0;
	winn = 0;
	losee = 0;
	last = 0;
	chictime = 0;
	agetmp = 1;
	food = 10;
	zfood = 5;
	angery = 0;
	sick = 0;
	birth = 0;
	bank = 0;
	gold = 0;
	ran = 0;
	q_mon = 0;
	p_mon = 0;
	for (i = 0; i < 9; i++)
	{
		x[i] = 0;
	}
	cfp = NULL;
	snprintf(chicken_name, sizeof(chicken_name), "%s", "chick");
	snprintf(BBS_username, sizeof(BBS_username), "%s", "alice");
	BBS_last_access_tm = 0;
	SYS_server_exit = 0;
	test_now = 1700000000;
	snprintf(fname, sizeof(fname), "%s", "var/chicken/chicken.dat");
}

static void queue_key(int key)
{
	if (key_queue_len < (int)(sizeof(key_queue) / sizeof(key_queue[0])))
	{
		key_queue[key_queue_len++] = key;
	}
}

static void queue_keys(const int *keys, int count)
{
	for (int i = 0; i < count; i++)
	{
		queue_key(keys[i]);
	}
}

static void queue_press_any_key(int key)
{
	if (press_any_key_no_prompt_queue_len < (int)(sizeof(press_any_key_no_prompt_queue) / sizeof(press_any_key_no_prompt_queue[0])))
	{
		press_any_key_no_prompt_queue[press_any_key_no_prompt_queue_len++] = key;
	}
}

static void add_get_data(int ret, const char *text, int expect_empty)
{
	if (gd_script_len < (int)(sizeof(gd_script) / sizeof(gd_script[0])))
	{
		gd_script[gd_script_len].ret = ret;
		gd_script[gd_script_len].text = text;
		gd_script[gd_script_len].expect_empty = expect_empty;
		gd_script[gd_script_len].saw_empty = -1;
		gd_script_len++;
	}
}

static void add_badwords(int ret)
{
	if (badwords_script_len < (int)(sizeof(badwords_script) / sizeof(badwords_script[0])))
	{
		badwords_script[badwords_script_len++] = ret;
	}
}

static void add_resize_take(int ret)
{
	if (resize_take_queue_len < (int)(sizeof(resize_take_queue) / sizeof(resize_take_queue[0])))
	{
		resize_take_queue[resize_take_queue_len++] = ret;
	}
}

static int write_text_file(const char *path, const char *text)
{
	FILE *fp;
	int ret = 0;

	if ((fp = fopen(path, "w")) == NULL)
	{
		return -1;
	}
	if (fputs(text, fp) < 0)
	{
		ret = -1;
	}
	fclose(fp);
	return ret;
}

static long read_text_file(const char *path, char *buf, size_t buf_size)
{
	FILE *fp;
	size_t n;

	if ((fp = fopen(path, "r")) == NULL)
	{
		return -1;
	}
	n = fread(buf, 1, buf_size - 1, fp);
	fclose(fp);
	buf[n] = '\0';
	return (long)n;
}

static int file_exists(const char *path)
{
	return access(path, F_OK) == 0;
}

static char workspace_dir[FILE_PATH_LEN];
static char old_cwd[FILE_PATH_LEN];

static int setup_workspace(void)
{
	char tmpl[] = "/tmp/lbbs_test_chicken_XXXXXX";

	if (mkdtemp(tmpl) == NULL)
	{
		return -1;
	}
	snprintf(workspace_dir, sizeof(workspace_dir), "%s", tmpl);
	if (getcwd(old_cwd, sizeof(old_cwd)) == NULL)
	{
		return -1;
	}
	if (chdir(workspace_dir) != 0)
	{
		return -1;
	}
	if (mkdir("var", 0700) != 0)
	{
		return -1;
	}
	if (mkdir("var/chicken", 0700) != 0)
	{
		return -1;
	}
	return 0;
}

static void cleanup_workspace(void)
{
	unlink("var/chicken/chicken.dat");
	unlink("var/chicken/log");
	rmdir("var/chicken");
	rmdir("var");
	if (chdir(old_cwd) == 0)
	{
		rmdir(workspace_dir);
	}
}

/* ---- tests ---- */

static void test_load_and_save(void)
{
	struct tm pt = test_localtime();
	char text[512];
	char read_buf[1024];
	char expected[512];
	int birth_month;
	int birth_day;
	int raw_age;
	int expected_age;
	long n;

	printf("Testing #1: load_chicken / save_chicken ...\n");

	reset_chicken_state();
	reset_stubs();

	snprintf(text, sizeof(text),
			 "%d %d %d %d %d %d %d %d %d %d %d %d %d %d %s ",
			 80, pt.tm_mday, pt.tm_mon + 1, 7, 0, 0, 5, 6, 4, 0, 2, 3, 9, 4, "cluck");
	CHECK(write_text_file("var/chicken/chicken.dat", text) == 0, "fixture is written");
	CHECK(load_chicken() == 0, "load_chicken() succeeds on existing file");
	CHECK(weight == 80 && day == pt.tm_mday && month == pt.tm_mon + 1 && satis == 7,
		  "load_chicken() reads the stored fields");
	CHECK(oo == 0 && happy == 5 && clean == 6 && tiredstrong == 4 && food == 9 && zfood == 4,
		  "load_chicken() reads the stored counters");
	CHECK(winn == 2 && losee == 3 && strcmp(chicken_name, "cluck") == 0, "load_chicken() reads name and record");
	CHECK(last == 0, "load_chicken() does not mark a new egg for an existing record");
	CHECK(age == 0, "a chicken born today has age 0");

	// A birthday later in the year belongs to the previous year: the record has no year
	birth_month = pt.tm_mon + 1 < 12 ? pt.tm_mon + 2 : 1;
	birth_day = pt.tm_mday < 31 ? pt.tm_mday + 1 : 1;
	raw_age = (pt.tm_mon + 1 - birth_month) * 31 + (pt.tm_mday - birth_day);
	expected_age = raw_age < 0 ? raw_age + 12 * 31 : raw_age;
	snprintf(text, sizeof(text),
			 "%d %d %d %d %d %d %d %d %d %d %d %d %d %d %s ",
			 80, birth_day, birth_month, 7, 0, 0, 5, 6, 4, 0, 2, 3, 9, 4, "cluck");
	CHECK(write_text_file("var/chicken/chicken.dat", text) == 0, "fixture with future birthday is written");
	CHECK(load_chicken() == 0, "load_chicken() succeeds for a future birthday");
	CHECK(age == expected_age, "load_chicken() wraps a negative age into the previous year");
	CHECK(raw_age < 0, "the age-wrap fixture actually exercises a negative raw age");

	// A short record is reported and does not crash
	CHECK(write_text_file("var/chicken/chicken.dat", "1 2 3") == 0, "short fixture is written");
	reset_stubs();
	CHECK(load_chicken() == 0, "load_chicken() tolerates a truncated record");
	CHECK(log_error_count == 1, "load_chicken() reports a truncated record");

	// save_chicken() truncates the old tail when the new record is shorter
	reset_chicken_state();
	weight = 33;
	day = 4;
	month = 5;
	satis = 6;
	age = 7;
	oo = 8;
	happy = 9;
	clean = 1;
	tiredstrong = 2;
	play = 3;
	winn = 4;
	losee = 5;
	food = 6;
	zfood = 7;
	snprintf(chicken_name, sizeof(chicken_name), "%s", "abc");
	memset(text, 'x', 300);
	text[300] = '\0';
	CHECK(write_text_file("var/chicken/chicken.dat", text) == 0, "long old record is written");
	CHECK(save_chicken() == 0, "save_chicken() succeeds");
	n = read_text_file("var/chicken/chicken.dat", read_buf, sizeof(read_buf));
	snprintf(expected, sizeof(expected),
			 "%d %d %d %d %d %d %d %d %d %d %d %d %d %d %s ",
			 33, 4, 5, 6, 7, 8, 9, 1, 2, 3, 4, 5, 6, 7, "abc");
	CHECK(n == (long)strlen(expected), "save_chicken() truncates the previous tail");
	CHECK(strcmp(read_buf, expected) == 0, "save_chicken() writes the exact record");

	// A missing file is reported instead of calling fprintf(NULL)
	snprintf(fname, sizeof(fname), "%s", "var/chicken/missing.dat");
	reset_stubs();
	CHECK(save_chicken() == -1, "save_chicken() fails when the record cannot be opened");
	CHECK(log_error_count == 1, "save_chicken() reports the open failure");
}

static void test_create_egg(void)
{
	struct tm pt = test_localtime();
	char expected[512];
	char read_buf[1024];
	long n;

	printf("Testing #2: create_a_egg ...\n");

	reset_chicken_state();
	reset_stubs();
	unlink("var/chicken/chicken.dat");
	unlink("var/chicken/log");
	snprintf(BBS_username, sizeof(BBS_username), "%s", "alice");
	add_get_data(5, "chirp", 0);
	add_badwords(0);

	CHECK(create_a_egg() == 0, "create_a_egg() succeeds with a fresh name");
	CHECK(strcmp(chicken_name, "chirp") == 0, "create_a_egg() stores the entered name");
	CHECK(get_data_calls == 1, "create_a_egg() asks for the name once");
	CHECK(get_data_last_max_display_len == CHICKEN_NAME_LEN / 2, "create_a_egg() limits the name display width");

	snprintf(expected, sizeof(expected),
			 "%d %d %d %d %d %d %d %d %d %d %d %d %d %d %s ",
			 pt.tm_hour * 2, pt.tm_mday, pt.tm_mon + 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 10, 5, "chirp");
	n = read_text_file("var/chicken/chicken.dat", read_buf, sizeof(read_buf));
	CHECK(n == (long)strlen(expected) && strcmp(read_buf, expected) == 0,
		  "create_a_egg() writes the initial record");
	n = read_text_file("var/chicken/log", read_buf, sizeof(read_buf));
	CHECK(n > 0 && strstr(read_buf, "alice") != NULL && strstr(read_buf, "chirp") != NULL,
		  "create_a_egg() appends a log line");

	// A masked bad word is retried with an empty prompt buffer, not the masked text
	unlink("var/chicken/chicken.dat");
	unlink("var/chicken/log");
	reset_stubs();
	chicken_name[0] = '\0';
	add_get_data(3, "bad", 0);
	add_get_data(4, "good", 1);
	add_badwords(1);
	add_badwords(0);
	CHECK(create_a_egg() == 0, "create_a_egg() retries after a bad-word hit");
	CHECK(get_data_calls == 2, "create_a_egg() asks again after a bad word");
	CHECK(gd_script[1].saw_empty == 1, "the retry starts with an empty name buffer");
	CHECK(strcmp(chicken_name, "good") == 0, "create_a_egg() accepts the second name");
	CHECK(badwords_calls == 2, "create_a_egg() checks both names");

	// Failing to create the record file is reported
	reset_stubs();
	reset_chicken_state();
	add_get_data(2, "x", 0);
	add_badwords(0);
	snprintf(fname, sizeof(fname), "%s", "var/chicken/no_such_dir/chicken.dat");
	CHECK(create_a_egg() == -2, "create_a_egg() fails when the record cannot be opened");
	CHECK(log_error_count == 1, "create_a_egg() logs the record open failure");
}

static void test_ask_command(void)
{
	char inbuf[2];

	printf("Testing #3: ask_command ...\n");

	reset_stubs();
	queue_key('z');
	inbuf[0] = '\0';
	CHECK(ask_command(inbuf) == 'z', "ask_command() returns a printable key");
	CHECK(strcmp(inbuf, "z") == 0, "ask_command() stores the key in the buffer");
	CHECK(igetch_reset_calls == 1, "ask_command() flushes pending input first");
	CHECK(igetch_t_calls == 1 && igetch_t_last_sec == 60, "ask_command() waits one idle slice");
	CHECK(outc_count == 1 && outc_last == 'z' && iflush_count == 1, "ask_command() echoes the key");

	reset_stubs();
	queue_key(KEY_RESIZE);
	CHECK(ask_command(inbuf) == KEY_RESIZE, "ask_command() returns KEY_RESIZE");

	reset_stubs();
	queue_key(KEY_TIMEOUT);
	CHECK(ask_command(inbuf) == -1, "ask_command() returns -1 on timeout");

	reset_stubs();
	queue_key(KEY_NULL);
	CHECK(ask_command(inbuf) == -1, "ask_command() returns -1 on a broken pipe");

	reset_stubs();
	queue_key(CR);
	CHECK(ask_command(inbuf) == 0, "ask_command() returns 0 on Enter");

	reset_stubs();
	queue_key(KEY_ESC);
	CHECK(ask_command(inbuf) == 0, "ask_command() returns 0 on Escape");

	reset_stubs();
	queue_key(LF);
	queue_key('\0');
	queue_key('q');
	CHECK(ask_command(inbuf) == 'q', "ask_command() skips LF and NUL keys");

	reset_stubs();
	queue_key(Ctrl('A'));
	queue_key('R');
	CHECK(ask_command(inbuf) == 'R', "ask_command() ignores control characters");

	reset_stubs();
	SYS_server_exit = 1;
	CHECK(ask_command(inbuf) == -1, "ask_command() exits when the server is stopping");
	SYS_server_exit = 0;
}

static void test_game_outcomes(void)
{
	struct tm pt = test_localtime();
	int old_winn;
	int old_losee;
	int old_happy;
	int ret;

	printf("Testing #4: pressany / guess / win / tie / lose / situ ...\n");

	reset_stubs();
	press_any_key_no_prompt_default = 'x';
	CHECK(pressany(0) == 'x', "pressany() returns the pressed key");
	CHECK(press_any_key_no_prompt_calls == 1 && press_any_key_no_prompt_last_sec == 60,
		  "pressany() waits with the standard prompt");
	CHECK(strstr(out_buf, cstate[0]) != NULL, "pressany() prints the selected state line");

	reset_stubs();
	winn = 0;
	CHECK(win_c() == 0 && winn == 1, "win_c() counts a win");
	reset_stubs();
	winn = 2;
	losee = 3;
	CHECK(tie() == 0 && winn == 2 && losee == 3, "tie() leaves the counters unchanged");
	reset_stubs();
	happy = 4;
	losee = 1;
	CHECK(lose() == 0 && losee == 2 && happy == 6, "lose() counts a loss and raises happiness");

	reset_stubs();
	winn = 3;
	losee = 1;
	CHECK(situ() == 0, "situ() succeeds with a winning record");
	CHECK(strstr(out_buf, cstate[4]) != NULL, "situ() shows the winning-state message");
	CHECK(strstr(out_buf, "3胜 1负") != NULL && strstr(out_buf, "1胜 3负") != NULL,
		  "situ() prints both win/loss perspectives");

	reset_stubs();
	winn = 0;
	losee = 2;
	CHECK(situ() == 0, "situ() succeeds with a losing record");
	CHECK(strstr(out_buf, cstate[3]) != NULL, "situ() shows the losing-state message");

	reset_stubs();
	press_any_key_no_prompt_default = 'x';
	old_winn = winn;
	old_losee = losee;
	old_happy = happy;
	CHECK(guess() == -1, "guess() rejects an invalid choice");
	CHECK(winn == old_winn && losee == old_losee && happy == old_happy,
		  "an invalid guess changes no counters");
	CHECK(press_any_key_calls == 0, "an invalid guess does not wait for the result");

	for (int i = 0; i < 3; i++)
	{
		const int choice = '1' + i;

		reset_stubs();
		winn = 0;
		losee = 0;
		happy = 0;
		press_any_key_no_prompt_default = choice;
		ret = guess();
		CHECK(ret == 0, "guess() accepts rock / paper / scissors");
		CHECK((winn == 1 && losee == 0) || (winn == 0 && losee == 1) || (winn == 0 && losee == 0),
			  "guess() produces exactly one outcome");
		CHECK((losee == 1 && happy == 2) || (losee == 0 && happy == 0),
			  "guess() raises happiness only when the chicken wins");
		CHECK(press_any_key_no_prompt_calls == 1 && press_any_key_calls == 1,
			  "guess() waits for the choice and then for the result");
	}

	(void)pt;
}

static int expected_sell_value(int i_happy, int i_satis, int i_weight, int i_age)
{
	struct tm pt = test_localtime();

	return i_happy * 10 + i_satis * 7 + (pt.tm_sec % 9) * 10 + i_weight + i_age * 10;
}

static void test_sell_and_death(void)
{
	char read_buf[1024];
	long n;
	int expected_sel;

	printf("Testing #5: sell / death ...\n");

	reset_chicken_state();
	reset_stubs();
	unlink("var/chicken/chicken.dat");
	unlink("var/chicken/log");
	happy = 3;
	satis = 4;
	weight = 20;
	age = 6;
	expected_sel = expected_sell_value(happy, satis, weight, age);
	snprintf(chicken_name, sizeof(chicken_name), "%s", "oldhen");

	add_get_data(-1, NULL, 0);
	CHECK(sell() == -1, "sell() returns -1 on input timeout");
	CHECK(money_deposit_calls == 0, "sell() does not deposit on timeout");

	reset_stubs();
	add_get_data(1, "n", 0);
	CHECK(sell() == -1, "sell() returns -1 when the sale is declined");
	CHECK(money_deposit_calls == 0, "sell() does not deposit when declined");

	reset_stubs();
	add_get_data(1, "y", 0);
	money_deposit_ret = 0;
	CHECK(sell() == -2, "sell() returns -2 when the deposit fails");
	CHECK(money_deposit_calls == 1 && money_deposit_last == expected_sel,
		  "sell() computes and attempts to deposit the sale value");
	CHECK(log_error_count == 1, "sell() logs a deposit failure");

	// Successful sale removes the old chicken and creates a new egg
	reset_stubs();
	unlink("var/chicken/chicken.dat");
	unlink("var/chicken/log");
	add_get_data(1, "y", 0);
	add_get_data(4, "newbie", 0);
	add_badwords(0);
	money_deposit_ret = 1;
	happy = 3;
	satis = 4;
	weight = 20;
	age = 6;
	snprintf(chicken_name, sizeof(chicken_name), "%s", "oldhen");
	expected_sel = expected_sell_value(happy, satis, weight, age);
	CHECK(sell() == 0, "sell() succeeds after confirmation");
	CHECK(money_deposit_calls == 1 && money_deposit_last == expected_sel,
		  "sell() deposits the computed sale value");
	CHECK(get_data_calls == 2, "sell() asks to confirm and then names the replacement egg");
	CHECK(strcmp(chicken_name, "newbie") == 0, "sell() loads the replacement egg");
	CHECK(file_exists("var/chicken/chicken.dat"), "sell() writes the replacement egg record");
	n = read_text_file("var/chicken/log", read_buf, sizeof(read_buf));
	CHECK(n > 0 && strstr(read_buf, "oldhen") != NULL && strstr(read_buf, "newbie") != NULL,
		  "sell() logs both the sale and the new egg");

	// Death logs the old name, removes the record and creates a new egg
	reset_chicken_state();
	reset_stubs();
	unlink("var/chicken/log");
	unlink("var/chicken/chicken.dat");
	CHECK(write_text_file("var/chicken/chicken.dat", "old record") == 0, "old record is written");
	snprintf(chicken_name, sizeof(chicken_name), "%s", "oldhen");
	snprintf(BBS_username, sizeof(BBS_username), "%s", "bob");
	add_get_data(4, "newborn", 0);
	add_badwords(0);
	CHECK(death() == 0, "death() succeeds");
	CHECK(press_any_key_calls == 1, "death() waits for a key");
	n = read_text_file("var/chicken/log", read_buf, sizeof(read_buf));
	CHECK(n > 0 && strstr(read_buf, "oldhen") != NULL && strstr(read_buf, "bob") != NULL,
		  "death() logs the dead chicken and the user");
	n = read_text_file("var/chicken/chicken.dat", read_buf, sizeof(read_buf));
	CHECK(n > 0 && strstr(read_buf, "newborn") != NULL && strstr(read_buf, "old record") == NULL,
		  "death() replaces the record with a new egg");
	CHECK(strcmp(chicken_name, "newborn") == 0, "death() loads the replacement egg");
}

static int run_select_menu(int key)
{
	int keys[2];

	keys[0] = key;
	keys[1] = 'q';
	queue_keys(keys, 2);
	return select_menu();
}

static void test_select_menu_actions(void)
{
	struct tm pt = test_localtime();

	printf("Testing #6: select_menu actions ...\n");

	reset_chicken_state();
	reset_stubs();
	age = 2;
	weight = 10;
	food = 2;
	tiredstrong = 3;
	satis = 2;
	CHECK(run_select_menu('1') == 0, "menu feed command returns");
	CHECK(food == 1 && tiredstrong == 4 && satis == 3 && weight == 13,
		  "feeding consumes food and grows a young chicken by 5-age");
	CHECK(strstr(out_buf, cstate[0]) != NULL, "feeding uses the eating animation line");

	reset_stubs();
	food = 0;
	weight = 10;
	run_select_menu('1');
	CHECK(food == 0 && weight == 10, "feeding without food changes nothing");
	CHECK(strstr(out_buf, cstate[5]) != NULL, "feeding without food shows the no-food line");

	reset_stubs();
	zfood = 1;
	weight = 10;
	happy = 1;
	tiredstrong = 3;
	run_select_menu('2');
	CHECK(zfood == 0 && weight == 12 && happy == 2 && tiredstrong == 4,
		  "snack consumes a snack and raises weight/happiness/fatigue");

	reset_stubs();
	clean = 9;
	tiredstrong = 3;
	run_select_menu('3');
	CHECK(clean == 0 && tiredstrong == 8, "cleaning resets dirt and raises fatigue");

	reset_stubs();
	tiredstrong = 1;
	satis = 1;
	winn = 0;
	losee = 0;
	happy = 0;
	queue_press_any_key('1');
	run_select_menu('4');
	CHECK(tiredstrong == 2, "playing rock-paper-scissors raises fatigue by one");
	CHECK(satis == 1 + (pt.tm_sec % 2), "playing chicken raises satisfaction by the second parity");
	CHECK(press_any_key_no_prompt_calls >= 1, "playing waits for the choice");

	reset_stubs();
	winn = 3;
	losee = 1;
	run_select_menu('5');
	CHECK(strstr(out_buf, cstate[4]) != NULL, "situ command uses the winning-state message");
	CHECK(winn == 3 && losee == 1, "situ command does not change the record");

	reset_stubs();
	food = 10;
	money_withdraw_ret = 1;
	run_select_menu('6');
	CHECK(money_withdraw_calls == 1 && money_withdraw_last == 20 && food == 15,
		  "buying food withdraws 20 and adds 5 food");

	reset_stubs();
	food = 10;
	money_withdraw_ret = 0;
	run_select_menu('6');
	CHECK(food == 10, "buying food with insufficient candy changes nothing");
	CHECK(strstr(out_buf, "糖果不足") != NULL, "buying food reports insufficient candy");

	reset_stubs();
	zfood = 5;
	money_withdraw_ret = 1;
	run_select_menu('7');
	CHECK(money_withdraw_calls == 1 && money_withdraw_last == 30 && zfood == 10,
		  "buying snacks withdraws 30 and adds 5 snacks");

	reset_stubs();
	oo = 1;
	happy = 2;
	tiredstrong = 9;
	run_select_menu('8');
	CHECK(oo == 0 && happy == 5 && tiredstrong == 0, "taking a pill consumes it, clears fatigue and raises mood");
	CHECK(strstr(out_buf, cstate[6]) != NULL, "taking a pill shows the recovery animation");

	reset_stubs();
	oo = 0;
	tiredstrong = 9;
	run_select_menu('8');
	CHECK(oo == 0 && tiredstrong == 9, "taking a pill without stock changes nothing");

	reset_stubs();
	tiredstrong = 9;
	money_withdraw_ret = 1;
	run_select_menu('t');
	CHECK(money_withdraw_calls == 1 && money_withdraw_last == 50 && tiredstrong == 0,
		  "the t command withdraws 50 and clears fatigue");

	reset_stubs();
	tiredstrong = 9;
	money_withdraw_ret = 0;
	run_select_menu('t');
	CHECK(tiredstrong == 9, "the t command with insufficient candy changes nothing");

	reset_stubs();
	age = 4;
	money_deposit_ret = 1;
	run_select_menu('9');
	CHECK(money_deposit_calls == 0, "selling a young chicken is refused");

	reset_stubs();
	snprintf(chicken_name, sizeof(chicken_name), "%s", "old");
	add_get_data(4, "new", 0);
	add_badwords(0);
	run_select_menu('c');
	CHECK(strcmp(chicken_name, "new") == 0 && get_data_calls == 1, "renaming accepts a new name");

	reset_stubs();
	snprintf(chicken_name, sizeof(chicken_name), "%s", "old");
	add_get_data(4, "bad", 0);
	add_badwords(1);
	run_select_menu('c');
	CHECK(strcmp(chicken_name, "old") == 0, "renaming rejects a bad-word name");

	reset_stubs();
	snprintf(chicken_name, sizeof(chicken_name), "%s", "old");
	add_get_data(-1, NULL, 0);
	run_select_menu('c');
	CHECK(strcmp(chicken_name, "old") == 0, "renaming keeps the old name on input timeout");

	reset_stubs();
	add_resize_take(1);
	screen_wait_min_size_ret = -1;
	CHECK(select_menu() == 0, "a resize on a still too-small screen exits the menu");
	CHECK(screen_wait_min_size_calls == 1 && igetch_t_calls == 0,
		  "the too-small path returns before asking for a command");

	reset_stubs();
	add_resize_take(1);
	screen_wait_min_size_ret = 0;
	queue_key('q');
	CHECK(select_menu() == 0, "a resize redraws and then continues to the command prompt");
	CHECK(screen_wait_min_size_calls == 1 && clearscr_count >= 1, "the resize path waits and redraws");

	reset_stubs();
	screen_wait_min_size_ret = -1;
	queue_key(KEY_RESIZE);
	CHECK(select_menu() == 0, "ask_command reporting KEY_RESIZE on a too-small screen exits");
	CHECK(screen_wait_min_size_calls == 1 && igetch_t_calls == 1, "the in-command resize path is taken");

	reset_stubs();
	screen_wait_min_size_ret = 0;
	queue_key(KEY_RESIZE);
	queue_key('q');
	CHECK(select_menu() == 0, "ask_command reporting KEY_RESIZE redraws and continues");
	CHECK(screen_wait_min_size_calls == 1 && igetch_t_calls == 2, "the redraw path asks for the next command");
}

static void test_chicken_main(void)
{
	struct tm pt = test_localtime();
	char text[512];

	printf("Testing #7: chicken_main ...\n");

	reset_chicken_state();
	reset_stubs();
	unlink("var/chicken/chicken.dat");
	unlink("var/chicken/log");
	snprintf(text, sizeof(text),
			 "%d %d %d %d %d %d %d %d %d %d %d %d %d %d %s ",
			 60, pt.tm_mday, pt.tm_mon + 1, 6, 0, 0, 4, 3, 2, 0, 1, 1, 8, 3, "mainchick");
	CHECK(write_text_file("var/chicken/chicken.dat", text) == 0, "main fixture is written");
	snprintf(userfile_path, sizeof(userfile_path), "%s", "var/chicken/chicken.dat");
	queue_key('q');
	CHECK(chicken_main() == 0, "chicken_main() runs and exits on q");
	CHECK(money_refresh_calls == 1, "chicken_main() refreshes money");
	CHECK(setuserfile_calls == 1, "chicken_main() resolves the user record path");
	CHECK(user_online_update_calls == 2 && strcmp(user_online_update_last_action, "CHICKEN") == 0 &&
			  user_online_update_last[0] == '\0',
		  "chicken_main() updates the online action and menu input");
	CHECK(file_exists("var/chicken/chicken.dat"), "chicken_main() saves the record on exit");

	reset_stubs();
	money_refresh_ret = -1;
	CHECK(chicken_main() == -1, "chicken_main() propagates a money refresh failure");

	reset_chicken_state();
	reset_stubs();
	snprintf(userfile_path, sizeof(userfile_path), "%s", "var/chicken/no_such_dir/chicken.dat");
	add_get_data(2, "egg", 0);
	add_badwords(0);
	CHECK(chicken_main() == -2, "chicken_main() propagates a load failure");
	CHECK(log_error_count >= 1, "chicken_main() logs the load failure");
}

int main(int argc, char *argv[])
{
	(void)argc;
	(void)argv;

	setenv("TZ", "UTC", 1);
	tzset();

	if (setup_workspace() < 0)
	{
		printf("Cannot create temporary workspace\n");
		return -1;
	}

	test_load_and_save();
	test_create_egg();
	test_ask_command();
	test_game_outcomes();
	test_sell_and_death();
	test_select_menu_actions();
	test_chicken_main();

	cleanup_workspace();

	printf("chicken: %d of %d checks passed\n", check_count - failed_count, check_count);
	return (failed_count == 0 ? 0 : 1);
}
