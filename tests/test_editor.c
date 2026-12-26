/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * test_editor
 *   - tester for the editor data model and the full-screen editor loop
 *
 * Copyright (C) 2004-2005, 2025-2026  Ling YE <leaflet@leafok.com>
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "bbs.h"
#include "common.h"
#include "editor.h"
#include "io.h"
#include "lml.h"
#include "text_meta.h"
#include "log.h"
#include "screen.h"
#include "str_process.h"
#include "trie_dict.h"
#include <errno.h>
#include <fcntl.h>
#include <locale.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <sys/stat.h>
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

static void check_str(const char *actual, const char *expected, const char *what)
{
	check_count++;

	if (strcmp(actual, expected) != 0)
	{
		failed_count++;

		// The documents here run to a thousand characters, so a mismatch shows its size and
		// its head instead of filling the log with the whole text
		printf("FAILED: %s = [%.40s] (%zu bytes), expected [%.40s] (%zu bytes)\n",
			   what, actual, strlen(actual), expected, strlen(expected));
	}
}

// src/screen.c, src/io.c, src/login.c and src/common.c are not linked in: editor.c only
// reaches them through the entry points stubbed below, which record what the display layer
// is asked to do and hand back a scripted sequence of keystrokes.
volatile int SYS_server_exit = 0;
time_t BBS_last_access_tm = 0;
int BBS_backend = BBS_backend_leafok;
int BBS_editor_scroll_region = 0;
// The recovery files are named after the logged-in user; empty keeps every test off the disk
char BBS_username[BBS_username_max_len + 1] = "";

const char DATA_EDITOR_HELP[] = "data/editor_help.txt";
const char VAR_EDIT_TEMP_DIR[] = "var/edit_temp";
const char DATA_ARTICLE_HELP[] = "data/article_help.txt";
const char DATA_READER_HELP[] = "data/reader_help.txt";

// Backing file of the LML tag dictionary, removed when the suite ends
static const char TRIE_SHM_FILE[] = "~test_editor_trie.dat";

// src/io.c owns this global; editor.c reads it for the escaped byte of an ESC pair
int KEY_ESC_arg = 0;

// The editor reads the working size; these tests pin it to the classic 80x24.
int screen_rows = SCREEN_ROWS;
int screen_cols = SCREEN_COLS;

static int moveto_count;
static int moveto_row;
static int moveto_col;
static int prints_count;
// The editor is allowed to repaint only the columns that changed, so the status-line assertions ask
// what the bottom row shows instead of what the last write contained. This keeps the cursor of the
// emitted stream and the cells of row screen_rows.
static char status_cells[SCREEN_COLS_MAX][5];
static int status_scroll_count = 0;
static int status_region_bottom = 0;
static unsigned long status_out_bytes;
static int status_paint_count;
static unsigned long body_out_bytes;
static int region_set_count;
static int body_lf_at_region_bottom;
static int region_reset_count;
static int status_model_row = -1;
static int status_model_col = 1;

static void status_model_reset(void)
{
	int i;

	for (i = 0; i < SCREEN_COLS_MAX; i++)
	{
		status_cells[i][0] = '\0';
	}

	status_model_row = 1;
	status_model_col = 1;
	status_region_bottom = 0;
}

static void status_model_feed(const char *p_text)
{
	const char *p = p_text;

	while (*p != '\0')
	{
		unsigned char ch = (unsigned char)(*p);

		if (ch == 0x1b && p[1] == '[')
		{
			int nums[2] = { 0, 0 };
			int ni = 0;
			const char *q = p + 2;

			while ((*q >= '0' && *q <= '9') || *q == ';')
			{
				if (*q == ';')
				{
					if (ni < 1)
					{
						ni++;
					}
				}
				else
				{
					nums[ni] = nums[ni] * 10 + (*q - '0');
				}

				q++;
			}

			if (*q == 'H')
			{
				status_model_row = nums[0] > 0 ? nums[0] : 1;
				status_model_col = nums[1] > 0 ? nums[1] : 1;
			}
			else if (*q == 'r')
			{
				if (nums[1] > 0)
				{
					status_region_bottom = nums[1];
					region_set_count++;
				}
				else
				{
					status_region_bottom = 0;
					region_reset_count++;
				}
			}
			else if (*q == 'K' && status_model_row == screen_rows)
			{
				int c = status_model_col - 1;

				for (; c < SCREEN_COLS_MAX; c++)
				{
					status_cells[c][0] = '\0';
				}
			}

			p = (*q != '\0') ? q + 1 : q;
			continue;
		}

		if (ch == 0x1b)
		{
			p++;
			continue;
		}

		if (ch == '\r')
		{
			status_model_col = 1;
			p++;
			continue;
		}

		if (ch == '\n')
		{
			int bottom = status_region_bottom > 0 ? status_region_bottom : screen_rows;

			status_model_col = 1;

			if (status_model_row >= bottom)
			{
				// The region scrolled. Only a region that reaches the last screen row takes the
				// status row with it, which is what an unscrolled region is there to prevent.
				if (bottom == screen_rows)
				{
					int c;

					for (c = 0; c < SCREEN_COLS_MAX; c++)
					{
						status_cells[c][0] = '\0';
					}

					status_model_row = screen_rows;
				}

				status_scroll_count++;
			}
			else
			{
				status_model_row++;
			}

			p++;
			continue;
		}

		{
			int bytes = 1;
			int width = 1;

			if ((ch & 0xf8) == 0xf0)
			{
				bytes = 4;
			}
			else if ((ch & 0xf0) == 0xe0)
			{
				bytes = 3;
			}
			else if ((ch & 0xe0) == 0xc0)
			{
				bytes = 2;
			}

			if (bytes > 1)
			{
				wchar_t wc = (wchar_t)(ch & (0xff >> (bytes + 1)));
				int i;

				for (i = 1; i < bytes; i++)
				{
					wc = (wc << 6) | (wchar_t)((unsigned char)p[i] & 0x3f);
				}

				width = str_char_width(1, wc);
				if (width < 1)
				{
					width = 1;
				}
			}

			if (status_model_row == screen_rows
				&& status_model_col >= 1 && status_model_col <= SCREEN_COLS_MAX)
			{
				int c = status_model_col - 1;

				if (bytes < (int)sizeof(status_cells[c]))
				{
					memcpy(status_cells[c], p, (size_t)bytes);
					status_cells[c][bytes] = '\0';
				}

				if (width == 2 && c + 1 < SCREEN_COLS_MAX)
				{
					status_cells[c + 1][0] = 0x01;   // right half of a wide glyph
				}
			}

			status_model_col += width;
			p += bytes;
		}
	}
}

static const char *status_row_text(void)
{
	static char out[SCREEN_COLS_MAX * 5 + 1];
	size_t n = 0;
	int i;

	for (i = 0; i < SCREEN_COLS_MAX; i++)
	{
		char *g = status_cells[i];
		size_t room = sizeof(out) - n;

		if (room < 2)
		{
			break;
		}

		if ((unsigned char)g[0] == 0x01)
		{
			continue;
		}

		if (g[0] == '\0')
		{
			out[n++] = ' ';
			continue;
		}

		n += (size_t)snprintf(out + n, room, "%s", g);
	}

	out[n] = '\0';

	return out;
}

// Whether the bottom row's last painted column carries this text, ignoring the blanks the
// untouched cells render as. The row is laid out as "[mode] message ... [row,col] 第line/total行",
// so a field that closes the row has to sit at the very end of it.
static int status_row_ends_with(const char *p_suffix)
{
	const char *row = status_row_text();
	size_t n = strlen(row);
	size_t suffix_len = strlen(p_suffix);

	while (n > 0 && row[n - 1] == ' ')
	{
		n--;
	}

	return (n >= suffix_len && strncmp(row + n - suffix_len, p_suffix, suffix_len) == 0);
}

static char printed_last[2 * LINE_BUFFER_LEN];
static char printed_all[64 * 1024];
static size_t printed_all_len;
static int prompt_fg_count;
static int prompt_bg_count;
static int prompt_bad_count;
static int prompt_row;
static int prompt_restored;
static int clrline_count;
static int clrregion_count;
static int clrregion_rows;
static int clrregion_overrun;
static int clrtoeol_count;
static int iflush_count;
static int display_file_count;
static char display_file_name[FILE_NAME_LEN];
static int online_update_count;
// The preview pager: how many times it was entered and with what layout, plus the top line and
// bytes of the last call, and the scripted KEY_RESIZE the caller has to survive
static int pager_count;
static long pager_total;
static long pager_start;
static int pager_resize_left;
static long pager_resize_to;
static char pager_head[256];
static char pager_data[4096];
static const char *pager_help;

void moveto(int row, int col)
{
	moveto_count++;
	moveto_row = row;
	moveto_col = col;

	// the stub keeps coordinates rather than bytes, so the bottom-row model follows them directly
	if (row >= 0)
	{
		status_model_row = row;
		status_model_col = col > 0 ? col : 1;
	}
	else
	{
		status_model_col = 1;
	}
}

void clrtoeol(void)
{
	clrtoeol_count++;

	if (status_model_row == screen_rows)
	{
		int c = status_model_col - 1;

		for (; c < SCREEN_COLS_MAX; c++)
		{
			status_cells[c][0] = '\0';
		}
	}
}

void clrline(int line_begin, int line_end)
{
	clrline_count++;

	if (line_begin <= screen_rows && screen_rows <= line_end)
	{
		int c;

		for (c = 0; c < SCREEN_COLS_MAX; c++)
		{
			status_cells[c][0] = '\0';
		}
	}
}

// The Delete Line primitive: the model has no body grid, so the stub records the range instead of
// drawing it. Reaching the status row is the mistake worth catching — the whole point of this
// primitive over clrtobot() is that the region bounds keep the hint line alive.
void clrregion(int line_begin, int line_end)
{
	clrregion_count++;
	clrregion_rows += line_end - line_begin + 1;

	if (line_end >= screen_rows)
	{
		clrregion_overrun++;
	}
}

static int clearscr_count;

void clearscr(void)
{
	clearscr_count++;

	status_model_reset();
}

static int wait_min_size_count;
static int wait_min_size_result;

int screen_wait_min_size(void)
{
	wait_min_size_count++;

	return wait_min_size_result;
}

int prints(const char *format, ...)
{
	va_list ap;
	int len;

	va_start(ap, format);
	vsnprintf(printed_last, sizeof(printed_last), format, ap);
	va_end(ap);

	len = (int)strlen(printed_last);

	// A row paint ending with the line's own newline, issued on the region's bottom row, would scroll
	// the text area. The deliberate scroll emits a lone newline, so length >= 2 tells them apart.
	if (status_region_bottom > 0 && moveto_row == status_region_bottom && len >= 2 &&
		printed_last[len - 1] == '\n')
	{
		body_lf_at_region_bottom++;
	}

	if (moveto_row == screen_rows)
	{
		status_out_bytes += (unsigned long)len;
		status_paint_count++;
	}
	else
	{
		body_out_bytes += (unsigned long)len;
	}

	status_model_feed(printed_last);
	if (printed_all_len + (size_t)len < sizeof(printed_all))
	{
		memcpy(printed_all + printed_all_len, printed_last, (size_t)len);
		printed_all_len += (size_t)len;
	}

	prints_count++;

	// The colour questions and their refusal take the message part of the status bar until
	// the question is over, so they are counted as they pass instead of being read back from
	// printed_last at the end; the row they were printed on tells the status bar apart from
	// the text, and prompt_restored catches the standard hints coming back afterwards
	if (strstr(printed_last, "前景颜色?") != NULL)
	{
		prompt_fg_count++;
		prompt_row = moveto_row;
	}
	if (strstr(printed_last, "背景颜色?") != NULL)
	{
		prompt_bg_count++;
		prompt_row = moveto_row;
	}
	if (strstr(printed_last, "选项错误") != NULL)
	{
		prompt_bad_count++;
		prompt_row = moveto_row;
	}
	if ((prompt_fg_count + prompt_bg_count + prompt_bad_count) > 0 &&
		strstr(printed_last, "Ctrl-X") != NULL)
	{
		prompt_restored = 1; // The standard hints are back on the status bar
	}

	return 0;
}

int iflush(void)
{
	iflush_count++;

	return 0;
}

int display_file(const char *filename, int eof_exit)
{
	(void)eof_exit;

	display_file_count++;
	snprintf(display_file_name, sizeof(display_file_name), "%s", filename);

	return 0;
}

// The real handler fills the pager's bottom-line hint; the stub only has to link
int display_file_key_handler(int *p_key, DISPLAY_CTX *p_ctx)
{
	(void)p_key;
	(void)p_ctx;

	return 0;
}

int link_page_show(const TEXT_META *meta)
{
	(void)meta;

	return 0;
}

// The pager of src/screen.c is not linked in. The preview hands it the rendered text and its
// line table, so the stub records the layout and the bytes of the first page, and can answer
// KEY_RESIZE with a scripted top line to drive the re-render loop.
int display_data_ex(const void *p_data, long display_line_total, const long *p_line_offsets, int eof_exit,
					display_data_key_handler key_handler, const char *help_filename, long *p_line_start)
{
	long top = (p_line_start != NULL) ? *p_line_start : 0;
	size_t len;

	(void)eof_exit;
	(void)key_handler;

	if (display_line_total <= 0)
	{
		return 0;
	}

	pager_count++;
	pager_total = display_line_total;
	pager_help = help_filename;

	if (top < 0)
	{
		top = 0;
	}
	if (top >= display_line_total)
	{
		top = display_line_total - 1;
	}
	pager_start = top;

	len = (size_t)(p_line_offsets[top + 1] - p_line_offsets[top]);
	if (len >= sizeof(pager_head))
	{
		len = sizeof(pager_head) - 1;
	}
	memcpy(pager_head, (const char *)p_data + p_line_offsets[top], len);
	pager_head[len] = '\0';

	len = (size_t)p_line_offsets[display_line_total];
	if (len >= sizeof(pager_data))
	{
		len = sizeof(pager_data) - 1;
	}
	memcpy(pager_data, p_data, len);
	pager_data[len] = '\0';

	if (pager_resize_left > 0)
	{
		pager_resize_left--;
		if (p_line_start != NULL)
		{
			*p_line_start = pager_resize_to;
		}

		return KEY_RESIZE;
	}

	return 0;
}

int user_online_update(const char *action)
{
	(void)action;

	online_update_count++;

	return 0;
}

// The editor asks for one key at a time, either with the idle timeout (igetch_t) or with a
// short per-byte timeout while a multi-byte character is still arriving (igetch). Both draw
// from the same scripted queue. An exhausted queue answers KEY_NULL, which the editor reads
// as "the user stopped typing" and returns from, so a wrong key handling cannot hang the run:
// the loop only ever consumes what was queued.
#define KEY_QUEUE_SIZE 512

static int key_queue[KEY_QUEUE_SIZE];
static int key_queue_arg[KEY_QUEUE_SIZE];
static int key_queue_rows[KEY_QUEUE_SIZE];
static int key_queue_cols[KEY_QUEUE_SIZE];
static int key_queue_len;
static int key_queue_pos;

static void reset_keys(void)
{
	key_queue_len = 0;
	key_queue_pos = 0;
}

// io.c applies a pending client size inside igetch(), right before it returns the
// KEY_RESIZE that announces it. The stub applies the size queued with the key when the
// key is taken, so keys pushed before the resize still run on the old grid
static void queue_resize(int rows, int cols)
{
	if (key_queue_len > 0 && key_queue[key_queue_len - 1] == KEY_RESIZE)
	{
		key_queue_rows[key_queue_len - 1] = rows;
		key_queue_cols[key_queue_len - 1] = cols;
	}
}

// The input layer hands an ESC pair over in one of two shapes: one KEY_ESC with the escaped
// byte in KEY_ESC_arg, scripted with push_esc(), or a lone KEY_ESC answered with 0 followed by
// the escaped byte in a later read, scripted with push_esc(0) and a plain push_key()
static void push_key_arg(int key, int arg)
{
	check_count++;

	if (key_queue_len >= KEY_QUEUE_SIZE)
	{
		failed_count++;
		printf("FAILED: the key queue holds more than %d keys\n", KEY_QUEUE_SIZE);

		return;
	}

	key_queue[key_queue_len] = key;
	key_queue_arg[key_queue_len] = arg;
	key_queue_rows[key_queue_len] = 0;
	key_queue_cols[key_queue_len] = 0;
	key_queue_len++;
}

static void push_key(int key)
{
	push_key_arg(key, 0);
}

static void push_esc(int arg)
{
	push_key_arg(KEY_ESC, arg);
}

// Type a printable string, one keystroke per character
static void push_keys(const char *str)
{
	for (; *str != '\0'; str++)
	{
		push_key((unsigned char)*str);
	}
}

static int next_key(void)
{
	int key;

	if (key_queue_pos >= key_queue_len)
	{
		return KEY_NULL;
	}

	key = key_queue[key_queue_pos];

	// A plain key leaves KEY_ESC_arg alone, as the input layer does; only an ESC byte
	// rewrites it, with 0 for an ESC that was read alone
	if (key == KEY_ESC)
	{
		KEY_ESC_arg = key_queue_arg[key_queue_pos];
	}

	key_queue_pos++;

	if (key == KEY_RESIZE && key_queue_rows[key_queue_pos - 1] > 0)
	{
		screen_rows = key_queue_rows[key_queue_pos - 1];
		screen_cols = key_queue_cols[key_queue_pos - 1];
	}

	return key;
}

int igetch(int timeout)
{
	(void)timeout;

	return next_key();
}

int igetch_t(int sec)
{
	(void)sec;

	return next_key();
}

static void reset_screen_log(void)
{
	moveto_count = 0;
	status_model_reset();
	status_scroll_count = 0;
	moveto_row = -1;
	moveto_col = -1;
	prints_count = 0;
	memset(printed_last, 0, sizeof(printed_last));
	printed_all[0] = '\0';
	printed_all_len = 0;
	prompt_fg_count = 0;
	prompt_bg_count = 0;
	prompt_bad_count = 0;
	prompt_row = -1;
	prompt_restored = 0;
	clrline_count = 0;
	clrregion_count = 0;
	clrregion_rows = 0;
	clrregion_overrun = 0;
	clrtoeol_count = 0;
	status_out_bytes = 0;
	status_paint_count = 0;
	body_out_bytes = 0;
	region_set_count = 0;
	region_reset_count = 0;
	body_lf_at_region_bottom = 0;
	clearscr_count = 0;
	wait_min_size_count = 0;
	iflush_count = 0;
	display_file_count = 0;
	memset(display_file_name, 0, sizeof(display_file_name));
	online_update_count = 0;
	pager_count = 0;
	pager_total = 0;
	pager_start = -1;
	pager_resize_left = 0;
	pager_resize_to = 0;
	pager_head[0] = '\0';
	pager_data[0] = '\0';
	pager_help = ""; // Not NULL: a check on a pager that never ran must report, not crash
}

static int utf8_fixed_width_saved;

static void use_fixed_width(int fixed)
{
	utf8_fixed_width_saved = UTF8_fixed_width;
	UTF8_fixed_width = fixed;
}

static void restore_fixed_width(void)
{
	UTF8_fixed_width = utf8_fixed_width_saved;
}

static void fill_chars(char *buf, size_t count, char c)
{
	memset(buf, (unsigned char)c, count);
	buf[count] = '\0';
}

// text with `run` inserted at `at`, which is what typing into a line has to produce
static void splice_text(char *out, size_t out_len, const char *text, size_t at, const char *run)
{
	snprintf(out, out_len, "%.*s%s%s", (int)at, text, run, text + at);
}

// text with the byte at `at` (a line feed) dropped and `run` put in its place, which is what
// joining two lines has to produce
static void cut_text(char *out, size_t out_len, const char *text, size_t at, const char *run)
{
	snprintf(out, out_len, "%.*s%s%s", (int)at, text, run, text + at + 1);
}

// ---------------------------------------------------------------------------
// the model: display lines are windows into data lines, data lines are pool blocks
// ---------------------------------------------------------------------------

// Asking for a display line the model does not have answers with a sentinel instead of
// dereferencing NULL, so one broken display_line_total still leaves the checks after it to run.
#define NO_LINE ((long)-1)

static char *dl_ptr(const EDITOR_DATA *p_ed, long i)
{
	if (p_ed == NULL || i < 0 || i >= p_ed->display_line_total || p_ed->p_display_lines[i] == NULL)
	{
		return NULL;
	}

	return p_ed->p_display_lines[i];
}

static long dl_len(const EDITOR_DATA *p_ed, long i)
{
	if (p_ed == NULL || i < 0 || i >= p_ed->display_line_total)
	{
		return NO_LINE;
	}

	return p_ed->display_line_lengths[i];
}

static long dl_width(const EDITOR_DATA *p_ed, long i)
{
	if (p_ed == NULL || i < 0 || i >= p_ed->display_line_total)
	{
		return NO_LINE;
	}

	return p_ed->display_line_widths[i];
}

static long dl_total(const EDITOR_DATA *p_ed)
{
	if (p_ed == NULL)
	{
		return NO_LINE;
	}

	return p_ed->display_line_total;
}

static const char *dl_text(const EDITOR_DATA *p_ed, long i)
{
	return dl_ptr(p_ed, i) != NULL ? dl_ptr(p_ed, i) : "";
}

static int model_blocks;
static int model_worst_content;
static int model_bad_span;
static int model_bad_nul;
static int model_bad_over;
static int model_bad_break;

// A display line continues the data line of its predecessor when it starts exactly where that
// one ends, and a data line is one pool block of MAX_EDITOR_DATA_LINE_LENGTH bytes. Blocks are
// handed out one after another inside a chunk, so two of them are exactly that far apart and
// the two cases cannot be confused.
static void model_scan(const EDITOR_DATA *p_ed)
{
	char *p_block = NULL;
	int ends_line;
	long content = 0;
	long i;

	model_blocks = 0;
	model_worst_content = 0;
	model_bad_span = 0;
	model_bad_nul = 0;
	model_bad_over = 0;
	model_bad_break = 0;

	if (p_ed == NULL)
	{
		return;
	}

	for (i = 0; i < p_ed->display_line_total; i++)
	{
		if (p_ed->p_display_lines[i] == NULL || p_ed->display_line_lengths[i] < 0 ||
			p_ed->display_line_widths[i] < 0)
		{
			model_bad_span++;

			continue;
		}

		if (i == 0 || p_ed->p_display_lines[i] != p_ed->p_display_lines[i - 1] + p_ed->display_line_lengths[i - 1])
		{
			p_block = p_ed->p_display_lines[i];
			content = 0;
			model_blocks++;
		}

		content += p_ed->display_line_lengths[i];

		if (p_block == NULL || p_ed->p_display_lines[i] < p_block ||
			p_ed->p_display_lines[i] + p_ed->display_line_lengths[i] > p_block + MAX_EDITOR_DATA_LINE_LENGTH)
		{
			model_bad_span++;
		}

		ends_line = p_ed->display_line_lengths[i] > 0 &&
					p_ed->p_display_lines[i][p_ed->display_line_lengths[i] - 1] == '\n';

		if (ends_line && i + 1 < p_ed->display_line_total &&
			p_ed->p_display_lines[i + 1] == p_block + content)
		{
			// The line feed that ends a data line is the last byte of that data line, so the
			// text behind it belongs to the block of the next one
			model_bad_break++;
		}

		if (i + 1 == p_ed->display_line_total || ends_line ||
			p_ed->p_display_lines[i + 1] != p_ed->p_display_lines[i] + p_ed->display_line_lengths[i])
		{
			// A data line that does not end on a line feed can still have the cursor on its
			// last byte, where a split writes a line feed and a terminator, so it keeps room
			// for two bytes. One that ends on a line feed only has to keep its terminator.
			if (content > MAX_EDITOR_DATA_LINE_LENGTH - (ends_line ? 1 : 2))
			{
				model_bad_over++;
			}

			if (content > model_worst_content)
			{
				model_worst_content = (int)content;
			}

			// The rest of the block past the text of the data line is its own terminator
			if (content < MAX_EDITOR_DATA_LINE_LENGTH && p_block != NULL && p_block[content] != '\0')
			{
				model_bad_nul++;
			}
		}
	}
}

// The counts of model_scan(), read through these so that no check can compare a value that
// an earlier document left behind
static int data_lines(const EDITOR_DATA *p_ed)
{
	model_scan(p_ed);

	return model_blocks;
}

static int widest_data_line(const EDITOR_DATA *p_ed)
{
	model_scan(p_ed);

	return model_worst_content;
}

// Checks that must hold whatever splitting the editor picked for the text
static void check_model(const EDITOR_DATA *p_ed, const char *what)
{
	char tag[160];

	model_scan(p_ed);

	snprintf(tag, sizeof(tag), "%s: display_line_total is a model", what);
	check_true(dl_total(p_ed) >= 1 && p_ed->display_line_total <= MAX_EDITOR_DATA_LINES, tag);

	snprintf(tag, sizeof(tag), "%s: every display line lies inside its data line", what);
	check_int(model_bad_span, 0, tag);

	// A data line that fills its block leaves no room for the line feed and the terminator
	// that splitting it at the end has to write behind its text, and those two bytes land in
	// the neighbouring block.
	snprintf(tag, sizeof(tag), "%s: every data line keeps its split reserve", what);
	check_int(model_bad_over, 0, tag);

	snprintf(tag, sizeof(tag), "%s: every data line is terminated inside its block", what);
	check_int(model_bad_nul, 0, tag);

	snprintf(tag, sizeof(tag), "%s: a line feed ends its data line", what);
	check_int(model_bad_break, 0, tag);
}

// The model can hold the whole document pool, so the buffers of a round trip are sized for it
#define JOIN_BUF_LEN (MAX_EDITOR_DATA_LINES + MAX_EDITOR_DATA_LINE_LENGTH + 2)

static char joined[JOIN_BUF_LEN];
static char saved[JOIN_BUF_LEN];

// The saved text is what the caller writes back to a file or the database, so it has to be
// exactly the concatenation of the display lines
static const char *save_joined(const EDITOR_DATA *p_ed, const char *what)
{
	long joined_len = 0;
	long len;
	long ret;
	long i;

	joined[0] = '\0';
	saved[0] = '\0';

	if (p_ed != NULL)
	{
		for (i = 0; i < p_ed->display_line_total; i++)
		{
			len = p_ed->display_line_lengths[i];

			if (len < 0 || joined_len + len >= (long)sizeof(joined))
			{
				joined_len = -1;

				break;
			}

			memcpy(joined + joined_len, p_ed->p_display_lines[i], (size_t)len);
			joined_len += len;
		}

		if (joined_len >= 0)
		{
			joined[joined_len] = '\0';
		}
	}

	ret = editor_data_save(p_ed, saved, sizeof(saved));

	check_int(ret, joined_len, "editor_data_save() of the whole model");

	if (ret >= 0 && joined_len >= 0)
	{
		check_str(saved, joined, what);
	}

	return saved;
}

// ---------------------------------------------------------------------------

static void test_pool_lifecycle(void)
{
	char buf[64];
	EDITOR_DATA *p_ed;
	long display_line = 0;
	long offset = 0;
	long last_updated = 0;
	int ret;

	printf("Testing #1 ...\n");

	// The pools live in statics of editor.c, so cleaning up before the first init has nothing
	// to release and must not crash on the way to it
	editor_memory_pool_cleanup();
	check_int(editor_memory_pool_init(), 0, "editor_memory_pool_init() on a fresh run");
	check_int(editor_memory_pool_init(), -1, "editor_memory_pool_init() of a second run");
	check_int(editor_memory_pool_init(), -1, "editor_memory_pool_init() of a third run");

	// A refused re-init leaves the working pair of pools alone
	p_ed = editor_data_load("alive");
	check_true(p_ed != NULL, "editor_data_load() after a refused re-init");
	check_str(dl_text(p_ed, 0), "alive", "the text of the first document");

	// One document at a time: the editor record comes from a pool of one block
	check_true(editor_data_load("second") == NULL, "editor_data_load() while a document is open");

	editor_data_cleanup(p_ed);
	p_ed = editor_data_load("second");
	check_true(p_ed != NULL, "editor_data_load() after the document was released");
	check_str(dl_text(p_ed, 0), "second", "the text of the second document");
	editor_data_cleanup(p_ed);

	// Closing the pools releases the blocks underneath a document; editor_data_load() must bring
	// them back lazily so a session that never opens the editor pays nothing at login
	editor_memory_pool_cleanup();
	p_ed = editor_data_load("pools closed");
	check_true(p_ed != NULL, "editor_data_load() re-initializes the pools on first use");
	editor_data_cleanup(p_ed);
	editor_memory_pool_cleanup();
	check_int(editor_memory_pool_init(), 0, "editor_memory_pool_init() after a double cleanup");

	// NULL arguments are refused before anything of theirs is read or written
	check_true(editor_data_load(NULL) == NULL, "editor_data_load(NULL)");
	editor_data_cleanup(NULL);
	check_int(editor_data_save(NULL, buf, sizeof(buf)), -1, "editor_data_save(NULL document)");

	display_line = 0;
	offset = 0;
	last_updated = 0;
	ret = editor_data_insert(NULL, &display_line, &offset, "x", 1, &last_updated);
	check_int(ret, -1, "editor_data_insert(NULL document)");
	ret = editor_data_delete(NULL, &display_line, &offset, &last_updated, 0, 0);
	check_int(ret, -1, "editor_data_delete(NULL document)");

	p_ed = editor_data_load("abc");
	check_true(p_ed != NULL, "editor_data_load() of three characters");
	check_int(editor_data_save(p_ed, NULL, sizeof(buf)), -1, "editor_data_save() into a NULL buffer");
	check_int(editor_data_insert(p_ed, &display_line, &offset, "x", 1, NULL), -1,
			  "editor_data_insert() with a NULL last_updated_line");
	check_int(editor_data_delete(p_ed, &display_line, &offset, NULL, 0, 0), -1,
			  "editor_data_delete() with a NULL last_updated_line");
	check_int(editor_data_save(p_ed, buf, sizeof(buf)), 3, "editor_data_save() of three characters");
	check_str(buf, "abc", "the buffer of editor_data_save()");
	editor_data_cleanup(p_ed);

	printf("Completed testing #1: %d of %d checks passed\n", check_count - failed_count, check_count);
}

static void test_load_save(void)
{
	char buf[64];
	EDITOR_DATA *p_ed;
	long ret;

	printf("Testing #2 ...\n");

	// An empty text is one empty line, which is what a new post starts on
	p_ed = editor_data_load("");
	check_true(p_ed != NULL, "editor_data_load(\"\")");
	check_int(dl_total(p_ed), 1, "an empty text has one display line");
	check_int(dl_len(p_ed, 0), 0, "an empty text has an empty line");
	check_int(dl_width(p_ed, 0), 0, "an empty text has a line of no width");
	check_true(dl_ptr(p_ed, 0) != NULL, "an empty text still owns a data line");
	check_int(editor_data_save(p_ed, buf, sizeof(buf)), 0, "editor_data_save() of an empty text");
	check_str(buf, "", "the buffer of an empty save");
	check_model(p_ed, "an empty text");
	editor_data_cleanup(p_ed);

	// Without a line feed the text is one line and the editor shows no line of its own behind
	p_ed = editor_data_load("abc");
	check_int(dl_total(p_ed), 1, "editor_data_load(\"abc\") display lines");
	check_int(dl_len(p_ed, 0), 3, "the length of abc");
	check_int(dl_width(p_ed, 0), 3, "the width of abc");
	check_str(dl_text(p_ed, 0), "abc", "the text of abc");
	check_int(data_lines(p_ed), 1, "abc is one data line");
	check_model(p_ed, "abc");
	editor_data_cleanup(p_ed);

	// A line feed belongs to the line it ends, and the caller adds it back on save, so the
	// trailing one of the text is dropped from that last line
	p_ed = editor_data_load("abc\n");
	check_int(dl_total(p_ed), 2, "editor_data_load(\"abc\\n\") display lines");
	check_int(dl_len(p_ed, 0), 4, "the length of the line with its break");
	check_int(dl_width(p_ed, 0), 4, "the width of the line with its break");
	check_str(dl_text(p_ed, 0), "abc\n", "the text of the line with its break");
	check_int(dl_len(p_ed, 1), 0, "the line the trailing break opens");
	check_int(data_lines(p_ed), 2, "abc and the line after it are two data lines");
	check_str(save_joined(p_ed, "the round trip of abc\\n"), "abc\n", "the round trip of abc\\n");
	check_model(p_ed, "abc with a trailing break");
	editor_data_cleanup(p_ed);

	p_ed = editor_data_load("ab\ncd");
	check_int(dl_total(p_ed), 2, "editor_data_load(\"ab\\ncd\") display lines");
	check_int(dl_len(p_ed, 0), 3, "the length of ab with its break");
	check_int(dl_len(p_ed, 1), 2, "the length of the last line");
	check_int(data_lines(p_ed), 2, "two lines are two data lines");
	check_str(save_joined(p_ed, "the round trip of ab and cd"), "ab\ncd", "the round trip of ab and cd");
	check_model(p_ed, "ab and cd");
	editor_data_cleanup(p_ed);

	p_ed = editor_data_load("one\ntwo\nthree");
	check_int(dl_total(p_ed), 3, "editor_data_load() of three lines");
	check_int(data_lines(p_ed), 3, "three lines are three data lines");
	check_str(save_joined(p_ed, "the round trip of three lines"), "one\ntwo\nthree", "the round trip of three lines");
	check_model(p_ed, "three lines");
	editor_data_cleanup(p_ed);

	// Tabs are folded into a single space on the way in, so no data line ever holds one
	p_ed = editor_data_load("a\tb\n\tc");
	check_int(dl_total(p_ed), 2, "editor_data_load() of text with tabs");
	check_int(dl_len(p_ed, 0), 4, "a tab counts as one character of its line");
	check_str(dl_text(p_ed, 0), "a b\n", "a tab becomes a space");
	check_int(dl_len(p_ed, 1), 2, "a tab at the start of the last line becomes a space");
	check_str(dl_text(p_ed, 1), " c", "a tab at the start of a line becomes a space");
	check_str(save_joined(p_ed, "the round trip of text with tabs"), "a b\n c", "the round trip of text with tabs");
	check_true(dl_ptr(p_ed, 0) != NULL && dl_ptr(p_ed, 1) != NULL &&
				   strchr(dl_ptr(p_ed, 0), '\t') == NULL && strchr(dl_ptr(p_ed, 1), '\t') == NULL,
			   "no tab is stored in the model");
	check_model(p_ed, "text with tabs");
	editor_data_cleanup(p_ed);

	// A carriage return or a bell is skipped by the splitter: the byte stays in the line but
	// takes no column of it
	p_ed = editor_data_load("a\r\nb\rc");
	check_int(dl_total(p_ed), 2, "editor_data_load() of CRLF text");
	check_int(dl_len(p_ed, 0), 3, "a carriage return stays in the length");
	check_int(dl_width(p_ed, 0), 2, "a carriage return takes no width");
	check_int(dl_len(p_ed, 1), 3, "a carriage return inside a line stays in the length");
	check_int(dl_width(p_ed, 1), 2, "a carriage return inside a line takes no width");
	check_str(save_joined(p_ed, "the round trip of CRLF text"), "a\r\nb\rc", "the round trip of CRLF text");
	check_model(p_ed, "CRLF text");
	editor_data_cleanup(p_ed);

	use_fixed_width(1);

	// Fixed width mode counts one multi-byte character as two columns
	p_ed = editor_data_load("中文");
	check_int(dl_total(p_ed), 1, "editor_data_load() of two CJK characters");
	check_int(dl_len(p_ed, 0), 6, "the bytes of two CJK characters");
	check_int(dl_width(p_ed, 0), 4, "the width of two CJK characters");
	check_str(save_joined(p_ed, "the round trip of CJK text"), "中文", "the round trip of CJK text");
	check_model(p_ed, "CJK text");
	editor_data_cleanup(p_ed);

	p_ed = editor_data_load("a中b文c");
	check_int(dl_len(p_ed, 0), 9, "the bytes of mixed CJK and ASCII");
	check_int(dl_width(p_ed, 0), 7, "the width of mixed CJK and ASCII");
	check_model(p_ed, "mixed CJK and ASCII");
	editor_data_cleanup(p_ed);

	restore_fixed_width();

	// The editor measures a line with its control sequences in it, which is why it shows an
	// escape byte as a star instead of letting it move the cursor
	p_ed = editor_data_load("\033[32mred\033[m");
	check_int(dl_total(p_ed), 1, "editor_data_load() of coloured text");
	check_int(dl_len(p_ed, 0), 11, "the bytes of coloured text");
	check_int(dl_width(p_ed, 0), 11, "coloured text keeps the width of its sequences");
	check_str(save_joined(p_ed, "the round trip of coloured text"), "\033[32mred\033[m",
			  "the round trip of coloured text");
	check_model(p_ed, "coloured text");
	editor_data_cleanup(p_ed);

	// The save buffer is owned by the caller: a text that does not fit is cut at the last
	// whole display line, with the terminator inside the buffer, and a buffer that fits the
	// text exactly is filled completely
	p_ed = editor_data_load("Hello\nWorld");
	check_int(dl_total(p_ed), 2, "editor_data_load() of two lines for the buffer checks");

	ret = editor_data_save(p_ed, buf, 12);
	check_int(ret, 11, "editor_data_save() into a buffer with room for the terminator");
	check_str(buf, "Hello\nWorld", "the buffer of an exact save");

	ret = editor_data_save(p_ed, buf, 11);
	check_int(ret, -2, "editor_data_save() one byte short of the text");
	check_str(buf, "Hello\n", "a short save stops after the last whole display line");

	buf[5] = '#';
	buf[6] = '#';
	ret = editor_data_save(p_ed, buf, 5);
	check_int(ret, -2, "editor_data_save() short of even the first line");
	check_str(buf, "", "a save that fits no line writes no line");
	check_int(buf[5], '#', "a refused save leaves the bytes past its terminator alone");
	check_int(buf[6], '#', "a refused save writes one terminator byte only");

	check_model(p_ed, "two lines for the buffer checks");
	editor_data_cleanup(p_ed);

	printf("Completed testing #2: %d of %d checks passed\n", check_count - failed_count, check_count);
}

static void test_wrapping(void)
{
	char text[MAX_EDITOR_DATA_LINE_LENGTH * 2];
	EDITOR_DATA *p_ed;
	long i;
	long pos;

	printf("Testing #3 ...\n");

	// A line exactly as wide as the screen is one display line, one wider wraps
	fill_chars(text, (size_t)SCREEN_COLS, 'x');
	p_ed = editor_data_load(text);
	check_int(dl_total(p_ed), 1, "a screen wide line is one display line");
	check_int(dl_len(p_ed, 0), SCREEN_COLS, "the length of a screen wide line");
	check_int(dl_width(p_ed, 0), SCREEN_COLS, "the width of a screen wide line");
	check_int(data_lines(p_ed), 1, "a screen wide line is one data line");
	check_model(p_ed, "a screen wide line");
	editor_data_cleanup(p_ed);

	fill_chars(text, (size_t)SCREEN_COLS + 1, 'x');
	p_ed = editor_data_load(text);
	check_int(dl_total(p_ed), 2, "one character past the screen width wraps");
	check_int(dl_len(p_ed, 0), SCREEN_COLS, "the head of the wrap takes the whole screen width");
	check_int(dl_len(p_ed, 1), 1, "the tail of the wrap is one character");
	check_int(data_lines(p_ed), 1, "a wrapped line is still one data line");
	check_str(save_joined(p_ed, "the round trip of the wrap"), text, "the round trip of the wrap");
	check_model(p_ed, "one character past the screen width");
	editor_data_cleanup(p_ed);

	// Two whole screens and a piece, all of it inside one data line
	fill_chars(text, 200, 'x');
	p_ed = editor_data_load(text);
	check_int(dl_total(p_ed), 3, "a 200 character line is three display lines");
	check_int(dl_len(p_ed, 0), 80, "the first display line of a 200 character line");
	check_int(dl_len(p_ed, 1), 80, "the second display line of a 200 character line");
	check_int(dl_len(p_ed, 2), 40, "the last display line of a 200 character line");
	check_int(data_lines(p_ed), 1, "a 200 character line is one data line");
	check_true(dl_ptr(p_ed, 1) == dl_ptr(p_ed, 0) + 80 && dl_ptr(p_ed, 2) == dl_ptr(p_ed, 1) + 80,
			   "display lines of one data line follow each other in it");
	check_str(save_joined(p_ed, "the round trip of a 200 character line"), text,
			  "the round trip of a 200 character line");
	check_model(p_ed, "a 200 character line");
	editor_data_cleanup(p_ed);

	// A data line is one pool block, so a logical line past the room of a block is broken
	// into several data lines that the reader of the document cannot tell apart
	fill_chars(text, MAX_EDITOR_DATA_LINE_LENGTH - 2, 'a');
	p_ed = editor_data_load(text);
	check_int(dl_total(p_ed), 13, "a 1022 character line is thirteen display lines");
	check_int(dl_len(p_ed, 12), 62, "the last display line of a 1022 character line");
	check_int(data_lines(p_ed), 1, "a 1022 character line fits one data line");
	check_int(widest_data_line(p_ed), MAX_EDITOR_DATA_LINE_LENGTH - 2,
			  "a 1022 character line fills its block up to the reserve");
	check_str(save_joined(p_ed, "the round trip of a 1022 character line"), text,
			  "the round trip of a 1022 character line");
	check_model(p_ed, "a 1022 character line");
	editor_data_cleanup(p_ed);

	fill_chars(text, MAX_EDITOR_DATA_LINE_LENGTH - 1, 'a');
	p_ed = editor_data_load(text);
	check_int(dl_total(p_ed), 13, "a 1023 character line is thirteen display lines");
	check_int(data_lines(p_ed), 2, "a 1023 character line does not fit one data line");
	check_str(save_joined(p_ed, "the round trip of a 1023 character line"), text,
			  "the round trip of a 1023 character line");
	check_model(p_ed, "a 1023 character line");
	editor_data_cleanup(p_ed);

	fill_chars(text, 2000, 'b');
	p_ed = editor_data_load(text);
	check_int(dl_total(p_ed), 25, "a 2000 character line is twenty five display lines");
	check_int(data_lines(p_ed), 3, "a 2000 character line needs three data lines");
	check_str(save_joined(p_ed, "the round trip of a 2000 character line"), text,
			  "the round trip of a 2000 character line");
	check_model(p_ed, "a 2000 character line");
	editor_data_cleanup(p_ed);

	// Long lines, short lines and wrapped lines in one document, which is what an article is
	pos = 0;

	for (i = 0; i < 30; i++)
	{
		fill_chars(text + pos, (size_t)(13 * (i % 9) + 1), 'c');
		pos += (long)strlen(text + pos);
		text[pos++] = '\n';
	}

	text[pos] = '\0';
	p_ed = editor_data_load(text);
	check_str(save_joined(p_ed, "the round trip of the article text"), text, "the round trip of the article text");
	check_true(data_lines(p_ed) >= 30, "the article text opens one data line per line at least");
	check_model(p_ed, "the article text");
	editor_data_cleanup(p_ed);

	// Loading and releasing the same document over and over has to hand back exactly the
	// blocks it took, or the pools run out and the editor stops opening documents at all
	for (i = 0; i < 60; i++)
	{
		p_ed = editor_data_load("one\ntwo\nthree\n");

		if (p_ed == NULL)
		{
			check_true(0, "editor_data_load() of the pool churn loop");

			break;
		}

		check_int(data_lines(p_ed), 4, "three lines with a trailing break are four data lines");
		editor_data_cleanup(p_ed);
	}

	p_ed = editor_data_load("one\ntwo\nthree\n");
	check_true(p_ed != NULL, "editor_data_load() after the pool churn loop");
	check_model(p_ed, "the document after the pool churn loop");
	editor_data_cleanup(p_ed);

	printf("Completed testing #3: %d of %d checks passed\n", check_count - failed_count, check_count);
}

static void test_insert_in_place(void)
{
	char expect[128];
	char run[64];
	EDITOR_DATA *p_ed;
	long display_line;
	long offset;
	long last_updated;
	int ret;

	printf("Testing #4 ...\n");

	p_ed = editor_data_load("Hello World\nsecond line\n");
	check_true(p_ed != NULL, "editor_data_load() for the in place inserts");
	check_int(dl_total(p_ed), 3, "the in place inserts start on three display lines");
	check_int(data_lines(p_ed), 3, "the in place inserts start on three data lines");

	// A run that keeps the data line inside its block is written into the line itself and the
	// display lines of that line are measured again
	display_line = 0;
	offset = 5;
	last_updated = 0;
	ret = editor_data_insert(p_ed, &display_line, &offset, ",", 1, &last_updated);
	check_int(ret, 0, "editor_data_insert() of one comma");
	check_str(dl_text(p_ed, 0), "Hello, World\n", "the data line after the comma");
	check_int(dl_len(p_ed, 0), 13, "the length after the comma");
	check_int(dl_width(p_ed, 0), 13, "the width after the comma");
	check_int(display_line, 0, "the cursor stays on the edited display line");
	check_int(offset, 6, "the cursor moves behind the inserted comma");
	check_int(last_updated, 0, "last_updated_line of the comma");
	check_int(dl_total(p_ed), 3, "the comma adds no display line");
	check_str(save_joined(p_ed, "the round trip after the comma"), "Hello, World\nsecond line\n",
			  "the round trip after the comma");
	check_model(p_ed, "after the comma");

	// The same at the very start of a line
	display_line = 1;
	offset = 0;
	last_updated = 0;
	ret = editor_data_insert(p_ed, &display_line, &offset, "> ", 2, &last_updated);
	check_int(ret, 0, "editor_data_insert() of a quote at the start of a line");
	check_str(dl_text(p_ed, 1), "> second line\n", "the data line after the quote");
	check_int(display_line, 1, "the cursor after the quote");
	check_int(offset, 2, "the offset after the quote");
	check_str(save_joined(p_ed, "the round trip after the quote"), "Hello, World\n> second line\n",
			  "the round trip after the quote");
	check_model(p_ed, "after the quote");

	// Typing in front of the line feed of a line, which is where the cursor sits at the end
	// of a line that has one
	display_line = 0;
	offset = 12;
	last_updated = 0;
	ret = editor_data_insert(p_ed, &display_line, &offset, "!", 1, &last_updated);
	check_int(ret, 0, "editor_data_insert() at the end of a display line");
	check_str(dl_text(p_ed, 0), "Hello, World!\n", "the data line after the exclamation mark");
	check_int(dl_len(p_ed, 0), 14, "the length after the exclamation mark");
	check_int(offset, 13, "the cursor after the exclamation mark");
	check_str(save_joined(p_ed, "the round trip after the exclamation mark"),
			  "Hello, World!\n> second line\n", "the round trip after the exclamation mark");
	check_model(p_ed, "after the exclamation mark");

	// Inserting into the trailing empty line of the text
	display_line = 2;
	offset = 0;
	last_updated = 0;
	ret = editor_data_insert(p_ed, &display_line, &offset, "tail", 4, &last_updated);
	check_int(ret, 0, "editor_data_insert() into the trailing empty line");
	check_str(dl_text(p_ed, 2), "tail", "the trailing line holds the inserted run");
	check_int(dl_len(p_ed, 2), 4, "the length of the trailing line after the insert");
	check_str(save_joined(p_ed, "the round trip of the trailing insert"), "Hello, World!\n> second line\ntail",
			  "the round trip of the trailing insert");
	check_model(p_ed, "after the trailing insert");

	// A multi-byte character goes in as one unit and is measured as two columns
	use_fixed_width(1);

	display_line = 1;
	offset = 1;
	last_updated = 0;
	ret = editor_data_insert(p_ed, &display_line, &offset, "中", 3, &last_updated);
	check_int(ret, 0, "editor_data_insert() of one CJK character");
	check_str(dl_text(p_ed, 1), ">中 second line\n", "the data line after the CJK character");
	check_int(dl_len(p_ed, 1), 17, "the bytes of the line with the CJK character");
	check_int(dl_width(p_ed, 1), 16, "the columns of the line with the CJK character");
	check_int(offset, 4, "the cursor behind the CJK character");
	check_model(p_ed, "after the CJK character");
	restore_fixed_width();

	editor_data_cleanup(p_ed);

	// A run at the end of a wrapped line pushes the break of its data line onto a display
	// line of its own
	fill_chars(run, 20, 'T');
	p_ed = editor_data_load("aaaaaaaaaaaaaaaa\nbbbb\n");
	check_int(dl_total(p_ed), 3, "editor_data_load() of the wrap insert text");

	display_line = 0;
	offset = 16;
	last_updated = 0;
	ret = editor_data_insert(p_ed, &display_line, &offset, run, 20, &last_updated);
	check_int(ret, 0, "editor_data_insert() of twenty characters at the end of a wrapped line");
	check_int(dl_len(p_ed, 0), 37, "the run goes in front of the line feed of its line");
	check_int(dl_width(p_ed, 0), 37, "the width after the run at the end of the line");
	check_str(dl_text(p_ed, 0), "aaaaaaaaaaaaaaaaTTTTTTTTTTTTTTTTTTTT\n", "the display line of the inserted run");
	check_int(dl_len(p_ed, 1), 5, "the line behind the run is not moved");
	check_int(dl_total(p_ed), 3, "the wrap insert adds no display line");
	check_int(display_line, 0, "the cursor stays on the display line of the run");
	check_int(offset, 36, "the cursor sits behind the inserted run");
	check_str(save_joined(p_ed, "the round trip of the wrap insert"),
			  "aaaaaaaaaaaaaaaaTTTTTTTTTTTTTTTTTTTT\nbbbb\n", "the round trip of the wrap insert");
	check_model(p_ed, "the wrap insert");
	editor_data_cleanup(p_ed);

	// The same run at the start of a line, where the text it pushes out wraps
	p_ed = editor_data_load("aaaaaaaaaaaaaaaa\nbbbb\n");
	display_line = 0;
	offset = 0;
	last_updated = 0;
	ret = editor_data_insert(p_ed, &display_line, &offset, run, 20, &last_updated);
	check_int(ret, 0, "editor_data_insert() of twenty characters at the start of a line");
	check_int(display_line, 0, "the cursor of the run at the start of a line");
	check_int(offset, 20, "the offset of the run at the start of a line");
	check_int(dl_len(p_ed, 0), 37, "the run and the head of the line share a display line");
	snprintf(expect, sizeof(expect), "%saaaaaaaaaaaaaaaa\n", run);
	check_str(dl_text(p_ed, 0), expect, "the run comes before the text it pushed");
	check_int(dl_total(p_ed), 3, "the run at the start of a line adds no display line");
	snprintf(expect, sizeof(expect), "%saaaaaaaaaaaaaaaa\nbbbb\n", run);
	check_str(save_joined(p_ed, "the round trip of the run at the start"), expect,
			  "the round trip of the run at the start");
	check_model(p_ed, "the run at the start of a line");
	editor_data_cleanup(p_ed);

	// An insert into an empty document gives it its first line
	p_ed = editor_data_load("");
	check_int(dl_total(p_ed), 1, "editor_data_load(\"\") for the first insert");
	display_line = 0;
	offset = 0;
	last_updated = 0;
	ret = editor_data_insert(p_ed, &display_line, &offset, "start", 5, &last_updated);
	check_int(ret, 0, "editor_data_insert() into an empty document");
	check_str(dl_text(p_ed, 0), "start", "the first text of an empty document");
	check_int(dl_width(p_ed, 0), 5, "the width of the first text");
	check_int(dl_total(p_ed), 1, "the first insert adds no display line");
	check_str(save_joined(p_ed, "the round trip of the first insert"), "start", "the round trip of the first insert");
	check_model(p_ed, "the first insert");
	editor_data_cleanup(p_ed);

	printf("Completed testing #4: %d of %d checks passed\n", check_count - failed_count, check_count);
}

static void test_insert_line_break(void)
{
	char text[MAX_EDITOR_DATA_LINE_LENGTH * 2];
	char expect[MAX_EDITOR_DATA_LINE_LENGTH * 3];
	EDITOR_DATA *p_ed;
	long display_line;
	long offset;
	long last_updated;
	int ret;

	printf("Testing #5 ...\n");

	// A carriage return always takes a data line of its own: the head of the line ends on the
	// break and everything behind the cursor moves into a new line
	p_ed = editor_data_load("abcdef\n");
	check_true(p_ed != NULL, "editor_data_load() for the break inserts");
	check_int(dl_total(p_ed), 2, "the break inserts start on two display lines");
	check_int(data_lines(p_ed), 2, "the break inserts start on two data lines");

	display_line = 0;
	offset = 3;
	last_updated = 0;
	ret = editor_data_insert(p_ed, &display_line, &offset, "\r", 1, &last_updated);
	check_int(ret, 0, "editor_data_insert() of a break in mid line");
	check_str(dl_text(p_ed, 0), "abc\n", "the head keeps the break");
	check_str(dl_text(p_ed, 1), "def\n", "the tail moves into a line of its own");
	check_int(display_line, 1, "the cursor moves onto the new line");
	check_int(offset, 0, "the cursor sits at the start of the new line");
	check_int(dl_total(p_ed), 3, "a break in mid line adds one display line");
	check_int(data_lines(p_ed), 3, "a break in mid line adds one data line");
	check_str(save_joined(p_ed, "the round trip of a break in mid line"), "abc\ndef\n",
			  "the round trip of a break in mid line");
	check_model(p_ed, "a break in mid line");

	// Breaking at the start of a line pushes the whole line down
	display_line = 1;
	offset = 0;
	last_updated = 0;
	ret = editor_data_insert(p_ed, &display_line, &offset, "\r", 1, &last_updated);
	check_int(ret, 0, "editor_data_insert() of a break at the start of a line");
	check_str(dl_text(p_ed, 1), "\n", "the break at the start leaves an empty line");
	check_str(dl_text(p_ed, 2), "def\n", "the line pushed down keeps its text");
	check_int(display_line, 2, "the cursor moves onto the text pushed down");
	check_int(offset, 0, "the cursor stays at the start of the text");
	check_str(save_joined(p_ed, "the round trip of a break at the start"), "abc\n\ndef\n",
			  "the round trip of a break at the start");
	check_model(p_ed, "a break at the start of a line");

	// Breaking at the end of a line, where the cursor sits past the last byte
	display_line = 2;
	offset = 4;
	last_updated = 0;
	ret = editor_data_insert(p_ed, &display_line, &offset, "\r", 1, &last_updated);
	check_int(ret, 0, "editor_data_insert() of a break at the end of a line");
	check_int(offset, 0, "the cursor sits at the start of the line the break opens");
	check_str(save_joined(p_ed, "the round trip of a break at the end"), "abc\n\ndef\n\n",
			  "the round trip of a break at the end");
	check_model(p_ed, "a break at the end of a line");

	// And breaking the empty line that the trailing break of the text opened
	display_line = 3;
	offset = 0;
	last_updated = 0;
	ret = editor_data_insert(p_ed, &display_line, &offset, "\r", 1, &last_updated);
	check_int(ret, 0, "editor_data_insert() of a break on the last empty line");
	check_str(save_joined(p_ed, "the round trip of a break on the last line"), "abc\n\ndef\n\n\n",
			  "the round trip of a break on the last line");
	check_model(p_ed, "a break on the last empty line");
	editor_data_cleanup(p_ed);

	// Breaking a line of the text that has no break of its own: the tail keeps its text and
	// the head ends on the break the insert writes
	p_ed = editor_data_load("0123456789");
	check_int(dl_total(p_ed), 1, "editor_data_load() of ten digits");

	display_line = 0;
	offset = 5;
	last_updated = 0;
	ret = editor_data_insert(p_ed, &display_line, &offset, "\r", 1, &last_updated);
	check_int(ret, 0, "editor_data_insert() of a break inside a line with no break");
	check_str(dl_text(p_ed, 0), "01234\n", "the head of the break inside a line");
	check_str(dl_text(p_ed, 1), "56789", "the tail of the break inside a line");
	check_int(dl_width(p_ed, 0), 6, "the width of the head of the break inside a line");
	check_int(dl_width(p_ed, 1), 5, "the width of the tail of the break inside a line");
	check_int(display_line, 1, "the cursor of the break inside a line");
	check_int(dl_total(p_ed), 2, "a break inside a line adds one display line");
	check_str(save_joined(p_ed, "the round trip of the break inside a line"), "01234\n56789",
			  "the round trip of the break inside a line");
	check_model(p_ed, "a break inside a line with no break");
	editor_data_cleanup(p_ed);

	// Breaking a logical line of thirty characters, which had no display line of its own
	p_ed = editor_data_load("012345678901234567890123456789");
	check_int(dl_total(p_ed), 1, "editor_data_load() of thirty characters");

	display_line = 0;
	offset = 10;
	last_updated = 0;
	ret = editor_data_insert(p_ed, &display_line, &offset, "\r", 1, &last_updated);
	check_int(ret, 0, "editor_data_insert() of a break in a thirty character line");
	check_str(dl_text(p_ed, 0), "0123456789\n", "the head of the break in a thirty character line");
	check_str(dl_text(p_ed, 1), "01234567890123456789", "the tail of the break in a thirty character line");
	check_str(save_joined(p_ed, "the round trip of the break in a thirty character line"),
			  "0123456789\n01234567890123456789", "the round trip of the break in a thirty character line");
	check_model(p_ed, "a break in a thirty character line");
	editor_data_cleanup(p_ed);

	// Breaking a wrapped line: the display lines of the tail are rebuilt from the new data
	// line and the head is cut short
	fill_chars(text, 200, 'w');
	p_ed = editor_data_load(text);
	check_int(dl_total(p_ed), 3, "editor_data_load() of a 200 character line for a break");

	display_line = 1;
	offset = 40;
	last_updated = 0;
	ret = editor_data_insert(p_ed, &display_line, &offset, "\r", 1, &last_updated);
	check_int(ret, 0, "editor_data_insert() of a break inside a wrapped line");
	splice_text(expect, sizeof(expect), text, 120, "\n");
	check_str(save_joined(p_ed, "the round trip of the break inside a wrapped line"), expect,
			  "the round trip of the break inside a wrapped line");
	check_int(dl_len(p_ed, 1), 41, "the display line of the break is cut to the break");
	check_int(data_lines(p_ed), 2, "the break inside a wrapped line opens a data line");
	check_model(p_ed, "a break inside a wrapped line");
	editor_data_cleanup(p_ed);

	printf("Completed testing #5: %d of %d checks passed\n", check_count - failed_count, check_count);
}

static void test_insert_over_length(void)
{
	char text[MAX_EDITOR_DATA_LINE_LENGTH * 2];
	char run[64];
	char expect[MAX_EDITOR_DATA_LINE_LENGTH * 3];
	EDITOR_DATA *p_ed;
	long display_line;
	long offset;
	long last_updated;
	int ret;

	printf("Testing #6 ...\n");

	// A run that pushes the data line past the room of its block: everything behind the
	// cursor moves into a new data line and the line the cursor was on ends on the run
	fill_chars(text, MAX_EDITOR_DATA_LINE_LENGTH - 2, 'y');
	p_ed = editor_data_load(text);
	check_true(p_ed != NULL, "editor_data_load() of a 1022 character line");
	check_int(dl_total(p_ed), 13, "a 1022 character line is thirteen display lines");
	check_int(data_lines(p_ed), 1, "a 1022 character line fits one data line");

	fill_chars(run, 20, 'T');
	display_line = 6;
	offset = 20;
	last_updated = 0;
	ret = editor_data_insert(p_ed, &display_line, &offset, run, 20, &last_updated);
	check_int(ret, 0, "editor_data_insert() of twenty characters past the room of a block");
	check_int(display_line, 6, "the cursor of the run that pushes the tail out");
	check_int(offset, 40, "the offset of the run that pushes the tail out");
	check_int(dl_len(p_ed, 6), 41, "the edited display line holds its head, the run and the break");
	check_str(dl_text(p_ed, 6), "yyyyyyyyyyyyyyyyyyyyTTTTTTTTTTTTTTTTTTTT\n", "the run sits inside the edited line");
	check_int(dl_total(p_ed), 14, "the run that pushes the tail out adds one display line");
	check_int(data_lines(p_ed), 2, "the run that pushes the tail out opens a data line");
	check_int(dl_len(p_ed, 7), 80, "the tail of the line keeps the screen width");
	splice_text(expect, sizeof(expect), text, 500, "TTTTTTTTTTTTTTTTTTTT\n");
	check_str(save_joined(p_ed, "the round trip of the run that pushes the tail out"), expect,
			  "the round trip of the run that pushes the tail out");
	check_model(p_ed, "the run that pushes the tail out");
	editor_data_cleanup(p_ed);

	// Typing into the end of a data line that already has the reserve: the run itself does
	// not fit behind the text, so it starts the new data line
	fill_chars(text, MAX_EDITOR_DATA_LINE_LENGTH - 2, 'a');
	p_ed = editor_data_load(text);
	display_line = 12;
	offset = 62;
	last_updated = 0;
	ret = editor_data_insert(p_ed, &display_line, &offset, "xyz", 3, &last_updated);
	check_int(ret, 0, "editor_data_insert() at the end of a full block line");
	check_int(display_line, 13, "the cursor moves onto the data line the run opened");
	check_int(offset, 3, "the cursor sits behind the run on the new data line");
	check_str(dl_text(p_ed, 13), "xyz", "the run survives the split of a full block line");
	check_int(dl_len(p_ed, 12), 63, "the head line of the split ends on its break");
	check_int(data_lines(p_ed), 2, "the split of a full block line opens a data line");
	snprintf(expect, sizeof(expect), "%s\nxyz", text);
	check_str(save_joined(p_ed, "the round trip of the split of a full block line"), expect,
			  "a split of a full block line breaks the line where it ran out of room");
	check_model(p_ed, "the split of a full block line");
	editor_data_cleanup(p_ed);

	// The same position asked for with a break instead of a run
	fill_chars(text, MAX_EDITOR_DATA_LINE_LENGTH - 2, 'a');
	p_ed = editor_data_load(text);
	display_line = 12;
	offset = 62;
	last_updated = 0;
	ret = editor_data_insert(p_ed, &display_line, &offset, "\r", 1, &last_updated);
	check_int(ret, 0, "editor_data_insert() of a break at the end of a full block line");
	check_int(display_line, 13, "the cursor moves onto the line the break opened");
	check_int(offset, 0, "the cursor sits at the start of the line the break opened");
	check_int(data_lines(p_ed), 2, "the break at the end of a full block line opens a data line");
	snprintf(expect, sizeof(expect), "%s\n", text);
	check_str(save_joined(p_ed, "the round trip of the break at the end of a full block line"), expect,
			  "the round trip of the break at the end of a full block line");
	check_model(p_ed, "the break at the end of a full block line");
	editor_data_cleanup(p_ed);

	// A run longer than the reserve is written into the data line the cursor was on and its
	// own tail moves out, which is the other branch of the same room check
	fill_chars(text, MAX_EDITOR_DATA_LINE_LENGTH - 2, 'b');
	p_ed = editor_data_load(text);
	fill_chars(run, 59, 'R');
	display_line = 0;
	offset = 0;
	last_updated = 0;
	ret = editor_data_insert(p_ed, &display_line, &offset, run, 59, &last_updated);
	check_int(ret, 0, "editor_data_insert() of a fifty nine character run at the start of a block");
	check_int(display_line, 0, "the cursor of the fifty nine character run");
	check_int(offset, 59, "the cursor sits behind the fifty nine character run");
	check_int(dl_len(p_ed, 0), 60, "the run and the break share the first display line");
	snprintf(expect, sizeof(expect), "%s\n", run);
	check_str(dl_text(p_ed, 0), expect, "the fifty nine character run is typed out in full");
	check_int(dl_total(p_ed), 14, "the fifty nine character run adds one display line");
	check_int(data_lines(p_ed), 2, "the fifty nine character run moves the rest into a data line");
	snprintf(expect, sizeof(expect), "%s\n%s", run, text);
	check_str(save_joined(p_ed, "the round trip of the fifty nine character run"), expect,
			  "the round trip of the fifty nine character run");
	check_model(p_ed, "the fifty nine character run");
	editor_data_cleanup(p_ed);

	// Breaking a wrapped line inside a full block: the head display line ends on the break
	// and the rest of the block, wrap lines and all, moves into a new data line
	fill_chars(text, MAX_EDITOR_DATA_LINE_LENGTH - 2, 'c');
	p_ed = editor_data_load(text);
	display_line = 5;
	offset = 40;
	last_updated = 0;
	ret = editor_data_insert(p_ed, &display_line, &offset, "\r", 1, &last_updated);
	check_int(ret, 0, "editor_data_insert() of a break inside a full block line");
	check_int(dl_len(p_ed, 5), 41, "the display line of the break keeps its head");
	snprintf(expect, sizeof(expect), "%.*s\n", 40, text + 400);
	check_str(dl_text(p_ed, 5), expect, "the break inside a full block line ends its data line");
	check_int(data_lines(p_ed), 2, "the break inside a full block line opens a data line");
	splice_text(expect, sizeof(expect), text, 440, "\n");
	check_str(save_joined(p_ed, "the round trip of the break inside a full block line"), expect,
			  "the round trip of the break inside a full block line");
	check_model(p_ed, "the break inside a full block line");
	editor_data_cleanup(p_ed);

	printf("Completed testing #6: %d of %d checks passed\n", check_count - failed_count, check_count);
}

static void test_data_line_capacity(void)
{
	// The capacity tests build several logical lines of just over one block each
	char text[(MAX_EDITOR_DATA_LINE_LENGTH + 2) * 5];
	char expect[(MAX_EDITOR_DATA_LINE_LENGTH + 2) * 5 + 16];
	static char multi_block_text[MAX_EDITOR_DATA_LINE_LENGTH * 10 + 2];
	EDITOR_DATA *p_ed;
	long display_line;
	long offset;
	long last_updated;
	long len;
	long span;
	long span_max = 0;
	int i;
	int ret;

	printf("Testing #7 ...\n");

	// A data line has to keep two bytes spare: splitting it at the end writes a line feed and
	// a terminator behind the text it already holds, and past the block those two bytes land
	// in the neighbouring data line, quietly overwriting the first character of the document
	// part that got the block next.
	for (len = MAX_EDITOR_DATA_LINE_LENGTH - 3; len <= MAX_EDITOR_DATA_LINE_LENGTH + 1; len++)
	{
		fill_chars(text, (size_t)len, 'a');
		p_ed = editor_data_load(text);

		if (p_ed == NULL)
		{
			check_true(0, "editor_data_load() of the capacity loop");

			continue;
		}

		check_str(save_joined(p_ed, "the round trip of the capacity loop"), text,
				  "the round trip of the capacity loop");
		check_model(p_ed, "the capacity loop");

		// Type one character at the end of the last display line. A line that fills its block up
		// to the reserve is broken there, so the text grows by the character and by at most one
		// line feed, and none of the text it already had may change. A line that ran past its
		// block has the rest in a block of its own, which has room, and is not broken.
		display_line = dl_total(p_ed) - 1;
		offset = dl_len(p_ed, display_line);

		if (offset < 0)
		{
			check_true(0, "the last display line of the capacity loop");
			editor_data_cleanup(p_ed);

			continue;
		}

		last_updated = 0;
		ret = editor_data_insert(p_ed, &display_line, &offset, "z", 1, &last_updated);
		check_int(ret, 0, "editor_data_insert() at the end of a line of the capacity loop");

		snprintf(expect, sizeof(expect), "%s%sz", text,
				 len == MAX_EDITOR_DATA_LINE_LENGTH - 2 ? "\n" : "");
		check_str(save_joined(p_ed, "the round trip after typing at the end of the capacity loop"), expect,
				  "the round trip after typing at the end of the capacity loop");
		check_model(p_ed, "after typing at the end of the capacity loop");

		// And the same position asked for with a break, which ends the line there
		display_line = dl_total(p_ed) - 1;
		offset = dl_len(p_ed, display_line);
		last_updated = 0;
		ret = editor_data_insert(p_ed, &display_line, &offset, "\r", 1, &last_updated);
		check_int(ret, 0, "editor_data_insert() of a break at the end of a line of the capacity loop");
		snprintf(expect, sizeof(expect), "%s%sz\n", text,
				 len == MAX_EDITOR_DATA_LINE_LENGTH - 2 ? "\n" : "");
		check_str(save_joined(p_ed, "the round trip after the break of the capacity loop"), expect,
				  "the round trip after the break of the capacity loop");
		check_model(p_ed, "after the break of the capacity loop");

		editor_data_cleanup(p_ed);
	}

	// Several over-long logical lines in a row, so the data line that a stray terminator
	// would land in belongs to the same document and its first character can be read back
	for (i = 1; i <= 4; i++)
	{
		size_t pos = 0;
		size_t split_len = 0;
		static char split[(MAX_EDITOR_DATA_LINE_LENGTH + 2) * 4 + 8];
		int j;

		for (j = 0; j < i; j++)
		{
			fill_chars(text + pos, MAX_EDITOR_DATA_LINE_LENGTH + 1, 'd');
			pos += strlen(text + pos);
			text[pos++] = '\n';
		}

		text[pos] = '\0';

		// The load terminates every block that an over-long closed line spills into, so
		// the round trip reads back each source line as its first twelve display lines
		// (SCREEN_COLS * 12 = 960 bytes) plus a line feed the load injected, plus the tail
		// of the source line (its own '\n'-terminated remainder).
		for (j = 0; j < i; j++)
		{
			const size_t line_len = (size_t)MAX_EDITOR_DATA_LINE_LENGTH + 2;
			const size_t split_at = (size_t)SCREEN_COLS * 12;
			size_t base = (size_t)j * line_len;

			memcpy(split + split_len, text + base, split_at);
			split_len += split_at;
			split[split_len++] = '\n';
			memcpy(split + split_len, text + base + split_at, line_len - split_at);
			split_len += line_len - split_at;
		}
		split[split_len] = '\0';

		p_ed = editor_data_load(text);

		if (p_ed == NULL)
		{
			check_true(0, "editor_data_load() of the multi line capacity text");

			continue;
		}

		check_str(save_joined(p_ed, "the round trip of the multi line capacity text"), split,
				  "the round trip of the multi line capacity text");
		check_int(data_lines(p_ed), i * 2 + 1, "every over-long line of the capacity text takes two data lines");
		check_model(p_ed, "the multi line capacity text");

		display_line = dl_total(p_ed) - 1;
		offset = dl_len(p_ed, display_line);
		last_updated = 0;
		ret = editor_data_insert(p_ed, &display_line, &offset, "tail", 4, &last_updated);
		check_int(ret, 0, "editor_data_insert() at the end of the multi line capacity text");
		snprintf(expect, sizeof(expect), "%stail", split);
		check_str(save_joined(p_ed, "the round trip after typing at the end of the multi line capacity text"),
				  expect, "the round trip after typing at the end of the multi line capacity text");
		check_model(p_ed, "after typing at the end of the multi line capacity text");

		display_line = dl_total(p_ed) - 1;
		offset = dl_len(p_ed, display_line);
		last_updated = 0;
		ret = editor_data_insert(p_ed, &display_line, &offset, "\r", 1, &last_updated);
		check_int(ret, 0, "editor_data_insert() of a break at the end of the multi line capacity text");
		snprintf(expect, sizeof(expect), "%stail\n", split);
		check_str(save_joined(p_ed, "the round trip after the break at the end of the multi line capacity text"),
				  expect, "the round trip after the break at the end of the multi line capacity text");
		check_model(p_ed, "after the break at the end of the multi line capacity text");

		editor_data_cleanup(p_ed);
	}

	// A logical line longer than one data block is stored in several of them, and every block
	// has to come back to the pool when the document is released: a release that keeps one
	// behind marches forward through the pool until the editor cannot open a document at all.
	// The pools start fresh here, so the blocks of a document that is loaded and released
	// over and over stay in the handful of blocks it needs.
	editor_memory_pool_cleanup();
	check_int(editor_memory_pool_init(), 0, "editor_memory_pool_init() for the release cycle");

	fill_chars(multi_block_text, MAX_EDITOR_DATA_LINE_LENGTH * 10, 'a');

	for (i = 0; i < 200; i++)
	{
		p_ed = editor_data_load(multi_block_text);

		if (p_ed == NULL)
		{
			check_true(0, "editor_data_load() in the release cycle");

			break;
		}

		if (i == 0)
		{
			check_int(data_lines(p_ed), 11, "a ten thousand character line takes eleven data blocks");
		}

		span = p_ed->p_display_lines[p_ed->display_line_total - 1] - p_ed->p_display_lines[0];

		if (span < 0)
		{
			span = -span;
		}

		if (span > span_max)
		{
			span_max = span;
		}

		editor_data_cleanup(p_ed);
	}

	check_true(span_max < 64 * MAX_EDITOR_DATA_LINE_LENGTH,
			   "the data blocks of a multi block line come back to the pool");

	printf("Completed testing #7: %d of %d checks passed\n", check_count - failed_count, check_count);
}

static void test_delete(void)
{
	char text[MAX_EDITOR_DATA_LINE_LENGTH * 2];
	char expect[MAX_EDITOR_DATA_LINE_LENGTH * 3];
	EDITOR_DATA *p_ed;
	long display_line;
	long offset;
	long last_updated;
	int ret;

	printf("Testing #8 ...\n");

	// A display line that ends a data line carries the line feed in its length and its width,
	// so the position past its text is one byte further than the last character. Fresh
	// documents throughout: no case here depends on the shape a previous one left behind.
	p_ed = editor_data_load("Hello\nWorld\nthird");
	check_true(p_ed != NULL, "editor_data_load() for the first delete");
	check_int(dl_total(p_ed), 3, "three lines are three display lines");
	check_int(dl_len(p_ed, 0), 6, "a line feed is part of the length of its line");
	check_int(dl_width(p_ed, 0), 6, "a line feed takes one column of its line");
	check_int(data_lines(p_ed), 3, "three lines are three data lines");

	display_line = 0;
	offset = 6;
	last_updated = 0;
	ret = editor_data_delete(p_ed, &display_line, &offset, &last_updated, 0, 0);
	check_int(ret, 0, "editor_data_delete() with the cursor past the text of its line");
	check_int(display_line, 0, "the cursor of a refused delete");
	check_int(offset, 6, "the offset of a refused delete");
	check_str(save_joined(p_ed, "the round trip of a refused delete"), "Hello\nWorld\nthird",
			  "the round trip of a refused delete");
	check_model(p_ed, "a refused delete");
	editor_data_cleanup(p_ed);

	// One character in mid line moves the rest of the data line one byte back
	p_ed = editor_data_load("Hello\nWorld\nthird");
	display_line = 0;
	offset = 0;
	last_updated = 0;
	ret = editor_data_delete(p_ed, &display_line, &offset, &last_updated, 0, 0);
	check_int(ret, 1, "editor_data_delete() of one character");
	check_str(dl_text(p_ed, 0), "ello\n", "the character is gone from the data line");
	check_int(dl_len(p_ed, 0), 5, "the length after the character delete");
	check_int(dl_width(p_ed, 0), 5, "the width after the character delete");
	check_int(display_line, 0, "the cursor of the character delete");
	check_int(offset, 0, "the offset of the character delete");
	check_int(data_lines(p_ed), 3, "the character delete releases no data line");
	check_str(save_joined(p_ed, "the round trip of the character delete"), "ello\nWorld\nthird",
			  "the round trip of the character delete");
	check_model(p_ed, "the character delete");
	editor_data_cleanup(p_ed);

	// The line feed at the end of a line joins the line behind it into the data line
	p_ed = editor_data_load("Hello\nWorld\nthird");
	display_line = 0;
	offset = 5;
	last_updated = 0;
	ret = editor_data_delete(p_ed, &display_line, &offset, &last_updated, 0, 0);
	check_int(ret, 1, "editor_data_delete() of a line feed");
	check_str(dl_text(p_ed, 0), "HelloWorld\n", "the two lines join into one data line");
	check_int(dl_len(p_ed, 0), 11, "the length of the joined line");
	check_int(dl_total(p_ed), 2, "the join drops one display line");
	check_int(data_lines(p_ed), 2, "the join releases one data line");
	check_int(display_line, 0, "the cursor of the join");
	check_int(offset, 5, "the offset of the join");
	check_true(last_updated >= 0, "the joined line is reported as updated");
	cut_text(expect, sizeof(expect), "Hello\nWorld\nthird", 5, "");
	check_str(save_joined(p_ed, "the round trip of the join"), expect, "the round trip of the join");
	check_model(p_ed, "the join");
	editor_data_cleanup(p_ed);

	// Ctrl-K removes the rest of the display line, line feed included, and pulls the next
	// line up into the block that was left behind
	p_ed = editor_data_load("one\ntwo\nthree");
	display_line = 0;
	offset = 0;
	last_updated = 0;
	ret = editor_data_delete(p_ed, &display_line, &offset, &last_updated, 1, 1);
	check_int(ret, 3, "editor_data_delete() of the whole first line excluding line feed");
	check_str(dl_text(p_ed, 0), "\n", "the line feed remains after deleting the text");
	check_int(dl_total(p_ed), 3, "the line feed keeps the display line");
	check_int(data_lines(p_ed), 3, "the text delete keeps the data line structure");
	check_str(save_joined(p_ed, "the round trip of the line delete"), "\ntwo\nthree",
			  "the round trip of the line delete");
	check_model(p_ed, "the line delete");
	editor_data_cleanup(p_ed);

	// Ctrl-K from the middle of a line keeps what is in front of the cursor
	p_ed = editor_data_load("one\ntwo\nthree");
	display_line = 0;
	offset = 2;
	last_updated = 0;
	ret = editor_data_delete(p_ed, &display_line, &offset, &last_updated, 1, 1);
	check_int(ret, 1, "editor_data_delete() of the rest of a line");
	check_str(dl_text(p_ed, 0), "on\n", "the head of the line is kept and the line feed remains");
	check_str(save_joined(p_ed, "the round trip of the rest of the line"), "on\ntwo\nthree",
			  "the round trip of the rest of the line");
	check_model(p_ed, "the rest of the line");
	editor_data_cleanup(p_ed);

	// Ctrl-Y at the last line of the document empties it, since there is nothing to join
	p_ed = editor_data_load("one\ntwo\nthree");
	display_line = 2;
	offset = 0;
	last_updated = 0;
	ret = editor_data_delete(p_ed, &display_line, &offset, &last_updated, 1, 0);
	check_int(ret, 5, "editor_data_delete() of the last line of the document");
	check_int(dl_len(p_ed, 2), 0, "the last display line is emptied");
	check_int(dl_total(p_ed), 3, "the last line keeps its display line");
	check_int(data_lines(p_ed), 3, "the emptied line still owns its data line");
	check_str(save_joined(p_ed, "the round trip of the emptied last line"), "one\ntwo\n",
			  "the round trip of the emptied last line");
	check_model(p_ed, "the emptied last line");
	editor_data_cleanup(p_ed);

	// Deleting the line feed of an empty line pulls the line behind it up into that line
	p_ed = editor_data_load("\nabc\ndef\n");
	check_int(dl_total(p_ed), 4, "editor_data_load() of empty and full lines");

	display_line = 0;
	offset = 0;
	last_updated = 0;
	ret = editor_data_delete(p_ed, &display_line, &offset, &last_updated, 0, 0);
	check_int(ret, 1, "editor_data_delete() of the line feed of an empty line");
	check_str(dl_text(p_ed, 0), "abc\n", "an empty line pulled up takes the text of the next one");
	check_int(dl_total(p_ed), 3, "the pull up drops one display line");
	check_str(save_joined(p_ed, "the round trip after pulling a line up"), "abc\ndef\n",
			  "the round trip after pulling a line up");
	check_model(p_ed, "pulling a line up");
	editor_data_cleanup(p_ed);

	// Deleting the line feed of the last line of the text, where only the empty line behind
	// it goes away
	p_ed = editor_data_load("short\n");
	check_int(dl_total(p_ed), 2, "editor_data_load() of a line with a trailing break");

	display_line = 0;
	offset = 5;
	last_updated = 0;
	ret = editor_data_delete(p_ed, &display_line, &offset, &last_updated, 0, 0);
	check_int(ret, 1, "editor_data_delete() of the trailing line feed of the text");
	check_str(dl_text(p_ed, 0), "short", "the last line loses its break");
	check_int(dl_total(p_ed), 1, "the display line the trailing break opened goes with it");
	check_int(data_lines(p_ed), 1, "the data line of the trailing break is released");
	check_str(save_joined(p_ed, "the round trip of the deleted trailing break"), "short",
			  "the round trip of the deleted trailing break");
	check_model(p_ed, "the deleted trailing break");
	editor_data_cleanup(p_ed);

	// Deleting inside a line of more than one display line re-measures them
	p_ed = editor_data_load("012345678901234567890123456789");
	check_int(dl_total(p_ed), 1, "editor_data_load() of thirty characters for the delete");

	display_line = 0;
	offset = 0;
	last_updated = 0;
	ret = editor_data_delete(p_ed, &display_line, &offset, &last_updated, 0, 0);
	check_int(ret, 1, "editor_data_delete() of the first of thirty characters");
	check_int(dl_len(p_ed, 0), 29, "the length of the line after the delete");
	check_int(dl_width(p_ed, 0), 29, "the width of the line after the delete");
	check_str(dl_text(p_ed, 0), "12345678901234567890123456789", "the first character is gone");

	display_line = 0;
	offset = 20;
	last_updated = 0;
	ret = editor_data_delete(p_ed, &display_line, &offset, &last_updated, 1, 1);
	check_int(ret, 9, "editor_data_delete() of the rest of a twenty nine character line");
	check_str(save_joined(p_ed, "the round trip of the rest of a twenty nine character line"),
			  "12345678901234567890", "the round trip of the rest of a twenty nine character line");
	check_model(p_ed, "the rest of a twenty nine character line");
	editor_data_cleanup(p_ed);

	// A wrapped line: Ctrl-K removes the rest of the screen line and the text behind it moves
	// up into its display line, so the document keeps everything but those seventy characters
	fill_chars(text, 200, 'x');
	p_ed = editor_data_load(text);
	check_int(dl_total(p_ed), 3, "editor_data_load() of a 200 character line for the delete");

	display_line = 1;
	offset = 10;
	last_updated = 0;
	ret = editor_data_delete(p_ed, &display_line, &offset, &last_updated, 1, 1);
	check_int(ret, 70, "editor_data_delete() of the rest of a wrapped display line");
	check_int(dl_len(p_ed, 0), 80, "the display line before the delete keeps its width");
	check_int(dl_len(p_ed, 1), 50, "the tail of the wrapped line moves up into its own display line");
	check_int(dl_total(p_ed), 2, "the wrapped delete drops one display line");
	fill_chars(expect, 130, 'x');
	check_str(save_joined(p_ed, "the round trip of the wrapped delete"), expect,
			  "the round trip of the wrapped delete");
	check_model(p_ed, "the wrapped delete");
	editor_data_cleanup(p_ed);

	// A multi-byte character is deleted as one unit, not as one byte of it
	use_fixed_width(1);
	p_ed = editor_data_load("a中b");
	check_int(dl_len(p_ed, 0), 5, "editor_data_load() of mixed text for the wide delete");
	check_int(dl_width(p_ed, 0), 4, "the width of mixed text before the wide delete");

	display_line = 0;
	offset = 1;
	last_updated = 0;
	ret = editor_data_delete(p_ed, &display_line, &offset, &last_updated, 0, 0);
	check_int(ret, 3, "editor_data_delete() removes all three bytes of a CJK character");
	check_str(save_joined(p_ed, "the round trip of the wide delete"), "ab", "the round trip of the wide delete");
	check_int(dl_width(p_ed, 0), 2, "the width after the wide delete");
	check_model(p_ed, "the wide delete");

	display_line = 0;
	offset = 0;
	last_updated = 0;
	ret = editor_data_delete(p_ed, &display_line, &offset, &last_updated, 0, 0);
	check_int(ret, 1, "editor_data_delete() of an ASCII character next to the wide one");
	check_str(save_joined(p_ed, "the round trip after deleting ASCII"), "b", "the round trip after deleting ASCII");
	check_model(p_ed, "after deleting ASCII");
	editor_data_cleanup(p_ed);
	restore_fixed_width();

	// Pulling a line up into a data line that has no room left for it is refused: the text
	// stays where it is instead of running past the block and eating the reserve that a split
	// of that line at its end needs
	fill_chars(text, MAX_EDITOR_DATA_LINE_LENGTH - 3, 'g');
	snprintf(text + strlen(text), sizeof(text) - strlen(text), "%s", "\nef");
	p_ed = editor_data_load(text);
	check_true(p_ed != NULL, "editor_data_load() of a full line and a short one");
	check_int(dl_total(p_ed), 14, "a full line and a short one are fourteen display lines");
	check_int(data_lines(p_ed), 2, "a full line and a short one are two data lines");
	check_int(widest_data_line(p_ed), MAX_EDITOR_DATA_LINE_LENGTH - 2, "the full line fills its block up to the reserve");

	display_line = 12;
	offset = 61;
	last_updated = 0;
	ret = editor_data_delete(p_ed, &display_line, &offset, &last_updated, 0, 0);
	check_int(ret, 0, "editor_data_delete() of a line feed that has no room to join");
	check_str(save_joined(p_ed, "the round trip of the refused join"), text, "the round trip of the refused join");
	check_int(dl_total(p_ed), 14, "the refused join keeps the display lines");
	check_model(p_ed, "the refused join");
	editor_data_cleanup(p_ed);

	// One character less is room enough, and the joined line still fits its block
	fill_chars(text, MAX_EDITOR_DATA_LINE_LENGTH - 4, 'g');
	snprintf(text + strlen(text), sizeof(text) - strlen(text), "%s", "\nef");
	p_ed = editor_data_load(text);
	check_int(dl_total(p_ed), 14, "editor_data_load() of a nearly full line and a short one");
	check_int(data_lines(p_ed), 2, "a nearly full line and a short one are two data lines");

	display_line = 12;
	offset = 60;
	last_updated = 0;
	ret = editor_data_delete(p_ed, &display_line, &offset, &last_updated, 0, 0);
	check_int(ret, 1, "editor_data_delete() of a line feed with room to join");
	cut_text(expect, sizeof(expect), text, 1020, "");
	check_str(save_joined(p_ed, "the round trip of the join into a full block"), expect,
			  "the round trip of the join into a full block");
	check_int(dl_total(p_ed), 13, "the join into a full block drops one display line");
	check_int(data_lines(p_ed), 1, "the join into a full block releases one data line");
	check_int(widest_data_line(p_ed), MAX_EDITOR_DATA_LINE_LENGTH - 2, "the joined line keeps its reserve");
	check_model(p_ed, "the join into a full block");
	editor_data_cleanup(p_ed);

	// A character of any length has to go away whole. The byte count comes from the lead byte, and a
	// measurement that is right for one, two and three bytes but wrong for four would leave the tail of
	// an emoji behind, so each length is deleted from its own fresh document.
	{
		static const char *multi[] = {"a\xf0\x9f\x98\x80"
									  "b\n",
									  "a\xe4\xb8\xad"
									  "b\n",
									  "a\xc3\xa9"
									  "b\n",
									  NULL};
		static const char reduced[] = "ab\n";
		static const int bytes[] = {4, 3, 2};
		int k;

		for (k = 0; multi[k] != NULL; k++)
		{
			p_ed = editor_data_load(multi[k]);
			check_true(p_ed != NULL, "editor_data_load() for a multi-byte delete");

			display_line = 0;
			offset = 1;
			last_updated = 0;
			ret = editor_data_delete(p_ed, &display_line, &offset, &last_updated, 0, 0);
			// the return value is the number of bytes removed, so it names the sequence length
			check_int(ret, bytes[k], "editor_data_delete() removes the whole multi-byte character");
			check_str(save_joined(p_ed, "the text after a multi-byte delete"), reduced,
					  "a whole multi-byte character is deleted, not just its lead byte");
			check_model(p_ed, "after a multi-byte delete");

			editor_data_cleanup(p_ed);
		}
	}

	printf("Completed testing #8: %d of %d checks passed\n", check_count - failed_count, check_count);
}

static void test_display_line_limit(void)
{
	static char text[MAX_EDITOR_DATA_LINES + 2];
	EDITOR_DATA *p_ed;
	long display_line;
	long offset;
	long last_updated;
	long i;
	long ret;

	printf("Testing #9 ...\n");

	// MAX_EDITOR_DATA_LINES display lines fill the model, one data line per line of the text,
	// and the splitter stops one line short of the size of its offset array
	for (i = 0; i < MAX_EDITOR_DATA_LINES; i++)
	{
		text[i] = '\n';
	}

	text[MAX_EDITOR_DATA_LINES] = '\0';
	p_ed = editor_data_load(text);
	check_true(p_ed != NULL, "editor_data_load() of the whole model");

	if (p_ed == NULL)
	{
		printf("Completed testing #9: %d of %d checks passed\n", check_count - failed_count, check_count);

		return;
	}

	check_int(dl_total(p_ed), MAX_EDITOR_DATA_LINES, "the model holds every line of the text");
	check_model(p_ed, "the whole model");
	check_str(save_joined(p_ed, "the round trip of the whole model"), text + 1,
			  "the round trip of the whole model");

	// Splitting a line takes a data block and a display line, and with the model full the
	// insert is refused before either of them is taken
	display_line = 0;
	offset = 1;
	last_updated = 0;
	ret = editor_data_insert(p_ed, &display_line, &offset, "\r", 1, &last_updated);
	check_int(ret, -2, "editor_data_insert() of a break with the model full");

	display_line = 0;
	offset = 0;
	last_updated = 0;
	ret = editor_data_insert(p_ed, &display_line, &offset, "\r", 1, &last_updated);
	check_int(ret, -2, "editor_data_insert() of a break at the start of a line with the model full");
	check_int(dl_total(p_ed), MAX_EDITOR_DATA_LINES, "a refused break leaves the model alone");
	check_str(save_joined(p_ed, "the round trip of the whole model after a refused break"), text + 1,
			  "the round trip of the whole model after a refused break");

	// Writing into the last display line of a full model is allowed, since it needs no new
	// display line: the empty line the trailing break opened is the one that takes it
	display_line = MAX_EDITOR_DATA_LINES - 1;
	offset = 0;
	last_updated = 0;
	ret = editor_data_insert(p_ed, &display_line, &offset, "x", 1, &last_updated);
	check_int(ret, 0, "editor_data_insert() into the last display line of the model");
	check_str(dl_text(p_ed, MAX_EDITOR_DATA_LINES - 1), "x", "the last display line of the model takes the character");
	check_int(dl_total(p_ed), MAX_EDITOR_DATA_LINES, "the model stays at its limit");
	check_model(p_ed, "after the insert into the last display line");

	// A character in front of the first break pushes one more display line out of the line,
	// and with no display line left to take it ends the line there and cuts the last one back
	// to the width that still fits its block
	display_line = 0;
	offset = 0;
	last_updated = 0;
	ret = editor_data_insert(p_ed, &display_line, &offset, "y", 1, &last_updated);
	check_int(ret, 0, "editor_data_insert() into the first line of the full model");
	check_int(dl_total(p_ed), MAX_EDITOR_DATA_LINES, "the model is still at its limit");
	check_str(dl_text(p_ed, 0), "y\n", "the first display line keeps its text and its break");
	check_int(dl_len(p_ed, MAX_EDITOR_DATA_LINES - 1), 1, "the last display line is not pushed out of the model");
	check_model(p_ed, "after the inserts of the full model");

	// Saving a model at its limit must not run past the buffer the caller owns
	save_joined(p_ed, "the full model after the inserts of the limit test");
	check_true(p_ed != NULL && p_ed->display_line_total == MAX_EDITOR_DATA_LINES, "the model is still at its limit");

	editor_data_cleanup(p_ed);

	// The document opens again after all those data lines were released, which is what proves
	// that cleanup handed every block back to the pool
	p_ed = editor_data_load("back again\n");
	check_true(p_ed != NULL, "editor_data_load() after the full model was released");
	check_model(p_ed, "back again");
	editor_data_cleanup(p_ed);

	printf("Completed testing #9: %d of %d checks passed\n", check_count - failed_count, check_count);
}

// editor_data_load() splits a document at the whole screen width, but once the model holds all
// MAX_EDITOR_DATA_LINES display lines editor_data_insert() splits the last one at one column
// short of it: a line feed is worth a column of the line it ends, and the next display line has
// to start inside the screen. The two do not agree, and a keystroke that shows the difference
// is answered with a return of 0.
static void test_last_line_reserve(void)
{
	static char text[MAX_EDITOR_DATA_LINES + (int)SCREEN_COLS + 2];
	static char expect[MAX_EDITOR_DATA_LINES + (int)SCREEN_COLS + 2];
	char cut[SCREEN_COLS + 2];
	EDITOR_DATA *p_ed;
	long display_line;
	long offset;
	long last_updated;
	long i;
	long ret;

	printf("Testing #10 ...\n");

	fill_chars(cut, (size_t)SCREEN_COLS - 1, 'x');

	// 65535 breaks and one line of 80 characters: the model is full and its last display line
	// still fills the screen, since loading counts the break as the end of a line and not as a
	// column of the one behind it
	for (i = 0; i < MAX_EDITOR_DATA_LINES - 1; i++)
	{
		text[i] = '\n';
	}

	fill_chars(text + MAX_EDITOR_DATA_LINES - 1, (size_t)SCREEN_COLS, 'x');
	p_ed = editor_data_load(text);
	check_true(p_ed != NULL, "editor_data_load() of a screen wide last line");

	if (p_ed == NULL)
	{
		printf("Completed testing #10: %d of %d checks passed\n", check_count - failed_count, check_count);

		return;
	}

	check_int(dl_total(p_ed), MAX_EDITOR_DATA_LINES, "the model of a screen wide last line is full");
	check_int(dl_len(p_ed, MAX_EDITOR_DATA_LINES - 1), SCREEN_COLS,
			  "editor_data_load() keeps every column of the screen wide last line");
	check_int(dl_width(p_ed, MAX_EDITOR_DATA_LINES - 1), SCREEN_COLS,
			  "the screen wide last line is measured at the screen width");
	check_model(p_ed, "the model of a screen wide last line");
	check_str(save_joined(p_ed, "the round trip of a screen wide last line"), text,
			  "a screen wide last line saves as it loaded");

	// The first keystroke anywhere in the file would need one display line more than the model
	// has, and with none left to take the overflow the guard ends the document at the column
	// that still fits: the 80th character is dropped from a line that was never touched
	display_line = 0;
	offset = 0;
	last_updated = 0;
	ret = editor_data_insert(p_ed, &display_line, &offset, "y", 1, &last_updated);
	check_int(ret, 0, "editor_data_insert() into the first line of the full model");
	check_int(dl_len(p_ed, MAX_EDITOR_DATA_LINES - 1), SCREEN_COLS - 1,
			  "an edit at the top cuts the last display line one column short");
	check_int(dl_width(p_ed, MAX_EDITOR_DATA_LINES - 1), SCREEN_COLS - 1,
			  "the cut last display line is one column short of the screen");
	check_str(dl_text(p_ed, MAX_EDITOR_DATA_LINES - 1), cut, "the character lost is the last one of the document");
	check_model(p_ed, "the full model after an edit at the top");

	expect[0] = 'y';

	for (i = 0; i < MAX_EDITOR_DATA_LINES - 1; i++)
	{
		expect[1 + i] = '\n';
	}

	fill_chars(expect + MAX_EDITOR_DATA_LINES, (size_t)SCREEN_COLS - 1, 'x');
	check_str(save_joined(p_ed, "the round trip after the cut last display line"), expect,
			  "the lost column is gone from the saved document too");
	editor_data_cleanup(p_ed);

	// Reloaded, a keystroke at the screen edge of the last line of the full model is cut back the
	// same way, and the cursor that asked for the 80th column is pulled to the 79th
	p_ed = editor_data_load(text);
	check_true(p_ed != NULL, "editor_data_load() again of a screen wide last line");

	if (p_ed == NULL)
	{
		printf("Completed testing #10: %d of %d checks passed\n", check_count - failed_count, check_count);

		return;
	}

	display_line = MAX_EDITOR_DATA_LINES - 1;
	offset = SCREEN_COLS;
	last_updated = 0;
	ret = editor_data_insert(p_ed, &display_line, &offset, "y", 1, &last_updated);
	check_int(ret, 0, "editor_data_insert() at the screen edge of the last line of the full model");
	check_int(offset, SCREEN_COLS - 1, "the cursor of the dropped character is pulled back one column");
	check_int(display_line, MAX_EDITOR_DATA_LINES - 1, "the dropped character stays on the last display line");
	check_int(dl_len(p_ed, MAX_EDITOR_DATA_LINES - 1), SCREEN_COLS - 1,
			  "the typed character is not in the last display line");
	check_str(dl_text(p_ed, MAX_EDITOR_DATA_LINES - 1), cut,
			  "the keystroke at the screen edge costs the document its last character");

	// One more keystroke at the reserve column is refused in the same silent way: the width the
	// last display line can hold is 79 columns, not 80 minus one character of slack
	display_line = MAX_EDITOR_DATA_LINES - 1;
	offset = SCREEN_COLS - 1;
	last_updated = 0;
	ret = editor_data_insert(p_ed, &display_line, &offset, "z", 1, &last_updated);
	check_int(ret, 0, "editor_data_insert() into the reserve column of the last line");
	check_int(offset, SCREEN_COLS - 1, "the cursor does not move into the reserve column");
	check_int(dl_len(p_ed, MAX_EDITOR_DATA_LINES - 1), SCREEN_COLS - 1, "the reserve column takes no character");
	check_str(dl_text(p_ed, MAX_EDITOR_DATA_LINES - 1), cut, "the reserve column keeps the character it had");
	check_model(p_ed, "the full model after the keystrokes at its edge");
	editor_data_cleanup(p_ed);

	// One display line short of the model the overflow has somewhere to go, so the same
	// document keeps its 80th column and the same keystroke wraps onto the free display line
	for (i = 0; i < MAX_EDITOR_DATA_LINES - 2; i++)
	{
		text[i] = '\n';
	}

	fill_chars(text + MAX_EDITOR_DATA_LINES - 2, (size_t)SCREEN_COLS, 'x');
	p_ed = editor_data_load(text);
	check_true(p_ed != NULL, "editor_data_load() one display line short of the model");

	if (p_ed == NULL)
	{
		printf("Completed testing #10: %d of %d checks passed\n", check_count - failed_count, check_count);

		return;
	}

	check_int(dl_total(p_ed), MAX_EDITOR_DATA_LINES - 1, "one display line of the model is left free");
	check_int(dl_len(p_ed, MAX_EDITOR_DATA_LINES - 2), SCREEN_COLS,
			  "the short model keeps its screen wide last line");
	check_model(p_ed, "the model one display line short");
	check_str(save_joined(p_ed, "the round trip one display line short"), text,
			  "the short document saves as it loaded");

	display_line = 0;
	offset = 0;
	last_updated = 0;
	ret = editor_data_insert(p_ed, &display_line, &offset, "y", 1, &last_updated);
	check_int(ret, 0, "editor_data_insert() into the first line of the short model");
	check_int(dl_len(p_ed, MAX_EDITOR_DATA_LINES - 2), SCREEN_COLS,
			  "an edit at the top costs the short model no column");
	check_model(p_ed, "the short model after an edit at the top");

	// Typing at the screen edge of a line that is not the last of a full model grows the
	// logical line and re-wraps it, so the character lands on a display line of its own without
	// a break of its own: the 80 columns stay one line and the document keeps all of them
	display_line = MAX_EDITOR_DATA_LINES - 2;
	offset = SCREEN_COLS;
	last_updated = 0;
	ret = editor_data_insert(p_ed, &display_line, &offset, "w", 1, &last_updated);
	check_int(ret, 0, "editor_data_insert() at the screen edge of the last line of the short model");
	check_int(dl_total(p_ed), MAX_EDITOR_DATA_LINES, "the wrap takes the display line that was free");
	check_int(dl_len(p_ed, MAX_EDITOR_DATA_LINES - 2), SCREEN_COLS,
			  "the wrapped line keeps its 80 columns and ends on the screen edge");
	check_int(dl_width(p_ed, MAX_EDITOR_DATA_LINES - 2), SCREEN_COLS,
			  "the wrapped line is measured at the screen width");
	check_str(dl_text(p_ed, MAX_EDITOR_DATA_LINES - 1), "w", "the typed character is on the new display line");
	check_model(p_ed, "the model after the wrap of the short document");

	expect[0] = 'y';

	for (i = 0; i < MAX_EDITOR_DATA_LINES - 2; i++)
	{
		expect[1 + i] = '\n';
	}

	fill_chars(expect + MAX_EDITOR_DATA_LINES - 1, (size_t)SCREEN_COLS, 'x');
	expect[MAX_EDITOR_DATA_LINES - 1 + SCREEN_COLS] = 'w';
	expect[MAX_EDITOR_DATA_LINES + (int)SCREEN_COLS] = '\0';
	check_str(save_joined(p_ed, "the round trip of the wrapped short document"), expect,
			  "the wrap keeps every character of the document");
	editor_data_cleanup(p_ed);

	printf("Completed testing #10: %d of %d checks passed\n", check_count - failed_count, check_count);
}

static void test_display_typing(void)
{
	char text[MAX_EDITOR_DATA_LINE_LENGTH * 2];
	char expect[MAX_EDITOR_DATA_LINE_LENGTH * 3];
	EDITOR_DATA *p_ed;
	int ret;

	printf("Testing #11 ...\n");

	// Typing is one batch of keys between two status lines, so the cursor the editor leaves
	// behind only shows up in the moveto of the next status line. Key 0 asks for that line
	// without changing anything.
	p_ed = editor_data_load("");
	check_true(p_ed != NULL, "editor_data_load() for the typing runs");

	reset_keys();
	reset_screen_log();
	push_keys("Hi there");
	push_key(0);
	push_key(Ctrl('W'));
	ret = editor_display(p_ed);
	check_int(ret, Ctrl('W'), "editor_display() returns the key that left it");
	check_str(save_joined(p_ed, "the text typed into an empty document"), "Hi there",
			  "the text typed into an empty document");
	check_int(moveto_row, 1, "the cursor of a one line document sits on the first row");
	check_int(moveto_col, 9, "the cursor sits behind the typed text");
	check_true(prints_count > 0, "editor_display() prints the document");
	check_true(clrtoeol_count > 0, "editor_display() clears each row before printing it");
	check_true(clrline_count > 0, "editor_display() clears the rows it draws on");
	check_true(iflush_count > 0, "editor_display() flushes the screen");
	check_true(online_update_count > 0, "editor_display() keeps the user record updated");
	check_model(p_ed, "after typing");
	editor_data_cleanup(p_ed);

	// The end of the document, then typing there
	p_ed = editor_data_load("one\ntwo");
	reset_keys();
	push_key(KEY_END);
	push_keys("!x");
	push_key(0);
	push_key(Ctrl('W'));
	ret = editor_display(p_ed);
	check_int(ret, Ctrl('W'), "editor_display() typing at the end of the document");
	check_str(save_joined(p_ed, "the text typed at the end of the document"), "one\ntwo!x",
			  "the text typed at the end of the document");
	check_int(moveto_row, 2, "the cursor row at the end of the document");
	check_int(moveto_col, 6, "the cursor column behind the text typed at the end");
	check_model(p_ed, "typing at the end of the document");
	editor_data_cleanup(p_ed);

	// Ctrl-E only goes as far as the end of the line the cursor is on
	p_ed = editor_data_load("one\ntwo");
	reset_keys();
	push_key(Ctrl('E'));
	push_keys("!x");
	push_key(Ctrl('W'));
	ret = editor_display(p_ed);
	check_int(ret, Ctrl('W'), "editor_display() typing after Ctrl-E");
	check_str(save_joined(p_ed, "the text typed after Ctrl-E"), "one!x\ntwo",
			  "Ctrl-E keeps the cursor on the line it started from");
	check_model(p_ed, "after Ctrl-E typing");
	editor_data_cleanup(p_ed);

	// A tab asks for the next tab stop, which the editor fills with spaces
	p_ed = editor_data_load("ab");
	reset_keys();
	push_key('\t');
	push_key('x');
	push_key(Ctrl('W'));
	ret = editor_display(p_ed);
	check_int(ret, Ctrl('W'), "editor_display() typing a tab at the start of a line");
	check_str(save_joined(p_ed, "the text typed with a tab"), "    xab", "a tab asks for the next tab stop");
	check_model(p_ed, "after a tab");

	// Enter opens a line and the text goes on there
	reset_keys();
	push_key(KEY_END);
	push_key(CR);
	push_keys("cd");
	push_key(Ctrl('W'));
	ret = editor_display(p_ed);
	check_int(ret, Ctrl('W'), "editor_display() typing a break");
	check_str(save_joined(p_ed, "the text typed after a break"), "    xab\ncd", "a break opens a new line");
	check_model(p_ed, "after a break");

	// Backspace walks back over the text, and a third one takes the break with it
	editor_data_cleanup(p_ed);
	p_ed = editor_data_load("ab\ncd");
	reset_keys();
	push_key(KEY_END);
	push_key(BACKSPACE);
	push_key(BACKSPACE);
	push_key('Z');
	push_key(Ctrl('W'));
	ret = editor_display(p_ed);
	check_int(ret, Ctrl('W'), "editor_display() typing after two backspaces");
	check_str(save_joined(p_ed, "the text after two backspaces"), "ab\nZ", "the text after two backspaces");
	check_model(p_ed, "after two backspaces");
	editor_data_cleanup(p_ed);

	p_ed = editor_data_load("ab\ncd");
	reset_keys();
	push_key(KEY_END);
	push_key(BACKSPACE);
	push_key(BACKSPACE);
	push_key(BACKSPACE);
	push_key('Z');
	push_key(Ctrl('W'));
	ret = editor_display(p_ed);
	check_int(ret, Ctrl('W'), "editor_display() typing after a third backspace");
	check_str(save_joined(p_ed, "the text after the third backspace"), "abZ",
			  "the third backspace takes the break and joins the lines");
	check_int(dl_total(p_ed), 1, "the joined lines are one display line");
	check_model(p_ed, "after the third backspace");
	editor_data_cleanup(p_ed);

	// Backspace at the very start of the document is refused
	p_ed = editor_data_load("ab\ncd");
	reset_keys();
	push_key(KEY_HOME);
	push_key(BACKSPACE);
	push_key(BACKSPACE);
	push_key('Q');
	push_key(Ctrl('W'));
	ret = editor_display(p_ed);
	check_int(ret, Ctrl('W'), "editor_display() with backspace at the document start");
	check_str(save_joined(p_ed, "the text of backspace at the document start"), "Qab\ncd",
			  "backspace at the document start deletes nothing");
	check_model(p_ed, "backspace at the document start");
	editor_data_cleanup(p_ed);

	// Del removes the character behind the cursor
	p_ed = editor_data_load("ab\ncd");
	reset_keys();
	push_key(KEY_HOME);
	push_key(KEY_DEL);
	push_key(Ctrl('W'));
	ret = editor_display(p_ed);
	check_int(ret, Ctrl('W'), "editor_display() with Del");
	check_str(save_joined(p_ed, "the text after Del"), "b\ncd", "the text after Del");
	check_model(p_ed, "after Del");

	// Ctrl-K removes the rest of the line and Ctrl-Y the whole line
	reset_keys();
	push_key(KEY_HOME);
	push_key(Ctrl('K'));
	push_key(Ctrl('W'));
	ret = editor_display(p_ed);
	check_int(ret, Ctrl('W'), "editor_display() with Ctrl-K");
	check_str(save_joined(p_ed, "the text after Ctrl-K"), "\ncd", "Ctrl-K takes the rest of the line excluding the line feed");
	check_model(p_ed, "after Ctrl-K");

	reset_keys();
	push_key(KEY_HOME);
	push_key(Ctrl('Y'));
	push_key(Ctrl('W'));
	ret = editor_display(p_ed);
	check_int(ret, Ctrl('W'), "editor_display() with Ctrl-Y");
	check_str(save_joined(p_ed, "the text after Ctrl-Y"), "cd", "Ctrl-Y on the empty first line removes it leaving the second line");
	check_model(p_ed, "after Ctrl-Y");
	editor_data_cleanup(p_ed);

	// Insert toggles overwrite mode: the character under the cursor goes away with the one
	// that replaces it, and the status line names the mode
	p_ed = editor_data_load("abcd");
	reset_keys();
	push_key(KEY_RIGHT);
	push_key(KEY_INS);
	push_key('X');
	push_key(0);
	push_key(Ctrl('W'));
	ret = editor_display(p_ed);
	check_int(ret, Ctrl('W'), "editor_display() typing in overwrite mode");
	check_str(save_joined(p_ed, "the text typed in overwrite mode"), "aXcd", "the text typed in overwrite mode");
	check_int(moveto_col, 3, "the cursor moves one column past the overwritten character");
	check_true(strstr(status_row_text(), "替换") != NULL, "the status line names the overwrite mode");
	check_model(p_ed, "overwrite typing");
	editor_data_cleanup(p_ed);

	// Switching mode shares the leading UTF-8 byte between the two mode words: the partial
	// redraw has to begin at the character boundary instead of a continuation byte
	p_ed = editor_data_load("abcd");
	reset_keys();
	reset_screen_log();
	push_key(KEY_INS);
	push_key(Ctrl('W'));
	ret = editor_display(p_ed);
	check_int(ret, Ctrl('W'), "editor_display() exits after switching to overwrite mode");
	check_true(strncmp(status_row_text(), "[替换]", 8) == 0,
			   "the status line redraws the overwrite mode field as whole characters");
	check_model(p_ed, "after switching to overwrite mode");
	editor_data_cleanup(p_ed);

	// A multi-byte character arrives as its bytes and is stored as one character
	use_fixed_width(1);
	p_ed = editor_data_load("a");
	reset_keys();
	push_key(Ctrl('E'));
	push_key(0xe4);
	push_key(0xb8);
	push_key(0xad);
	push_key(0);
	push_key(Ctrl('W'));
	ret = editor_display(p_ed);
	check_int(ret, Ctrl('W'), "editor_display() typing a CJK character");
	check_str(save_joined(p_ed, "the text typed as a CJK character"), "a中",
			  "the bytes of one CJK character are stored as one");
	check_int(dl_width(p_ed, 0), 3, "the width after a CJK character");
	check_int(moveto_col, 4, "the cursor moves two columns for a CJK character");
	check_model(p_ed, "after a CJK character");

	// Half a character is dropped, and the timeout that ended it leaves the editor
	reset_keys();
	push_key(Ctrl('E'));
	push_key(0xe4);
	push_key(KEY_TIMEOUT);
	push_key('b');
	ret = editor_display(p_ed);
	check_int(ret, KEY_TIMEOUT, "editor_display() returns on the timeout of an incomplete character");
	check_str(save_joined(p_ed, "the text after an incomplete CJK character"), "a中",
			  "an incomplete character is not stored");
	check_model(p_ed, "after an incomplete CJK character");
	restore_fixed_width();
	editor_data_cleanup(p_ed);

	// Typing at the end of a document whose line does not fit one data block: the text past
	// the first block went to one of its own, which has room, so the line only gains what is
	// typed into it
	fill_chars(text, MAX_EDITOR_DATA_LINE_LENGTH + 7, 'a');
	p_ed = editor_data_load(text);
	check_true(p_ed != NULL, "editor_data_load() of a line past one block for typing");
	check_int(data_lines(p_ed), 2, "a line past one block takes two data lines");

	reset_keys();
	push_key(KEY_END);
	push_keys("tail");
	push_key(Ctrl('W'));
	ret = editor_display(p_ed);
	check_int(ret, Ctrl('W'), "editor_display() typing at the end of a line past one block");
	snprintf(expect, sizeof(expect), "%stail", text);
	check_str(save_joined(p_ed, "the text typed at the end of a line past one block"), expect,
			  "typing at the end of a line past one block does not break it");
	check_model(p_ed, "after typing at the end of a line past one block");

	reset_keys();
	push_key(KEY_END);
	push_key(CR);
	push_keys("sec");
	push_key(Ctrl('W'));
	ret = editor_display(p_ed);
	check_int(ret, Ctrl('W'), "editor_display() breaking a line past one block");
	snprintf(expect, sizeof(expect), "%stail\nsec", text);
	check_str(save_joined(p_ed, "the text after breaking a line past one block"), expect,
			  "the text after breaking a line past one block");
	check_model(p_ed, "after breaking a line past one block");

	// Backspace at the start of such a document deletes nothing
	reset_keys();
	push_key(KEY_HOME);
	push_key(BACKSPACE);
	push_key(Ctrl('W'));
	ret = editor_display(p_ed);
	check_int(ret, Ctrl('W'), "editor_display() with backspace in a line past one block");
	check_model(p_ed, "after backspace in a line past one block");
	editor_data_cleanup(p_ed);

	// An empty key queue is the user stopping to type: the editor returns KEY_NULL and leaves
	// the document exactly as it was
	p_ed = editor_data_load("idle");
	reset_keys();
	reset_screen_log();
	ret = editor_display(p_ed);
	check_int(ret, KEY_NULL, "editor_display() returns KEY_NULL when the input ends");
	check_str(save_joined(p_ed, "the text of an idle editor"), "idle", "the text of an idle editor");
	check_model(p_ed, "idle");

	// A timeout is reported the same way, and Ctrl-W and Ctrl-X both leave
	reset_keys();
	push_key(KEY_TIMEOUT);
	ret = editor_display(p_ed);
	check_int(ret, KEY_TIMEOUT, "editor_display() returns the timeout it was given");

	reset_keys();
	push_key(Ctrl('X'));
	ret = editor_display(p_ed);
	check_int(ret, Ctrl('X'), "editor_display() leaves on Ctrl-X");
	editor_data_cleanup(p_ed);

	// When the server starts to shut down the editor must not sit in its loop
	p_ed = editor_data_load("exit");
	reset_keys();
	push_keys("nope");
	SYS_server_exit = 1;
	ret = editor_display(p_ed);
	check_int(ret, 0, "editor_display() returns before reading a key when the server exits");
	SYS_server_exit = 0;
	check_str(save_joined(p_ed, "the text of an exited editor session"), "exit",
			  "nothing is typed while the server exits");
	editor_data_cleanup(p_ed);

	printf("Completed testing #11: %d of %d checks passed\n", check_count - failed_count, check_count);
}

static void test_display_navigation(void)
{
	char text[(SCREEN_ROWS + 12) * (SCREEN_COLS + 1)];
	char *p_pos;
	EDITOR_DATA *p_ed;
	EDITOR_DATA *p_var;
	long i;
	int ret;

	printf("Testing #12 ...\n");

	// A document taller than the screen, which the editor scrolls as the cursor moves
	p_pos = text;

	for (i = 0; i < SCREEN_ROWS + 10; i++)
	{
		p_pos += snprintf(p_pos, (size_t)(text + sizeof(text) - p_pos), "line %02ld\n", i);
	}

	*p_pos = '\0';
	p_ed = editor_data_load(text);
	check_true(p_ed != NULL, "editor_data_load() of the scrolling document");
	check_int(dl_total(p_ed), SCREEN_ROWS + 11, "the trailing line feed opens one more display line");

	reset_keys();
	reset_screen_log();
	push_key(KEY_DOWN);
	push_key(KEY_DOWN);
	push_key(KEY_DOWN);
	push_key(0);
	push_key(Ctrl('W'));
	ret = editor_display(p_ed);
	check_int(ret, Ctrl('W'), "editor_display() with three down keys");
	check_int(moveto_row, 4, "the cursor row after three down keys");
	check_int(moveto_col, 1, "the cursor column after three down keys");
	check_str(save_joined(p_ed, "the scrolling document is not changed by navigation"), text,
			  "the scrolling document is not changed by navigation");

	// The page keys move a screen full at a time and stop at both ends of the document
	reset_keys();
	push_key(KEY_PGDN);
	push_key(KEY_PGDN);
	push_key(KEY_PGUP);
	push_key(0);
	push_key(Ctrl('W'));
	ret = editor_display(p_ed);
	check_int(ret, Ctrl('W'), "editor_display() with page keys");
	check_true(moveto_row >= 1 && moveto_row < SCREEN_ROWS, "the cursor row after the page keys sits on the screen");
	check_str(save_joined(p_ed, "the scrolling document after the page keys"), text,
			  "the scrolling document after the page keys");

	reset_keys();
	push_key(KEY_HOME);
	push_key(KEY_PGUP);
	push_key(KEY_PGUP);
	push_key(0);
	push_key(Ctrl('W'));
	ret = editor_display(p_ed);
	check_int(ret, Ctrl('W'), "editor_display() with page keys at the document start");
	check_int(moveto_row, 1, "the cursor of the document start after paging up");
	check_int(moveto_col, 1, "the column of the document start after paging up");

	reset_keys();
	push_key(KEY_END);
	push_key(KEY_PGDN);
	push_key(KEY_PGDN);
	push_key(Ctrl('W'));
	ret = editor_display(p_ed);
	check_int(ret, Ctrl('W'), "editor_display() with page keys at the document end");
	check_str(save_joined(p_ed, "the scrolling document after paging to the end"), text,
			  "the scrolling document after paging to the end");
	check_model(p_ed, "the scrolling document");

	// Ctrl-T and Ctrl-B move to the top and the bottom row of the screen
	reset_keys();
	push_key(KEY_END);
	push_key(Ctrl('T'));
	push_key(Ctrl('B'));
	push_key(Ctrl('T'));
	push_key(0);
	push_key(Ctrl('W'));
	ret = editor_display(p_ed);
	check_int(ret, Ctrl('W'), "editor_display() with Ctrl-T and Ctrl-B");
	check_int(moveto_row, 1, "Ctrl-T leaves the cursor on the first row of the screen");
	check_str(save_joined(p_ed, "the scrolling document after Ctrl-T and Ctrl-B"), text,
			  "the scrolling document after Ctrl-T and Ctrl-B");
	editor_data_cleanup(p_ed);

	// The arrows walk the display lines of a wrapped line
	p_ed = editor_data_load("0123456789");
	check_int(dl_total(p_ed), 1, "editor_data_load() of ten digits for the arrows");

	reset_keys();
	push_key(Ctrl('E'));
	push_key(KEY_LEFT);
	push_key(KEY_RIGHT);
	push_key(Ctrl('A'));
	push_key(Ctrl('E'));
	push_key(KEY_UP);
	push_key(KEY_DOWN);
	push_key(Ctrl('W'));
	ret = editor_display(p_ed);
	check_int(ret, Ctrl('W'), "editor_display() with the arrow keys");
	check_str(save_joined(p_ed, "the ten digits are not changed by the arrows"), "0123456789",
			  "the ten digits are not changed by the arrows");
	check_model(p_ed, "after the arrows");

	// The Ctrl-arrow keys go to the start and the end of a line
	reset_keys();
	push_key(KEY_CTRL_RIGHT);
	push_key(KEY_CTRL_LEFT);
	push_key(Ctrl('W'));
	ret = editor_display(p_ed);
	check_int(ret, Ctrl('W'), "editor_display() with the Ctrl-arrow keys");
	check_str(save_joined(p_ed, "the ten digits are not changed by the Ctrl-arrows"), "0123456789",
			  "the ten digits are not changed by the Ctrl-arrows");

	// The help screen is asked for by both F1 and Ctrl-Q, and the refresh key redraws the text
	reset_keys();
	push_key(KEY_F1);
	push_key(KEY_F5);
	push_key(Ctrl('Q'));
	push_key(Ctrl('W'));
	ret = editor_display(p_ed);
	check_int(ret, Ctrl('W'), "editor_display() with the help and refresh keys");
	check_int(display_file_count, 2, "F1 and Ctrl-Q each read the help screen");

	// The help screen is a pager too: with the scrolling region on, its last line feed on the
	// page's bottom margin would scroll the first row away, so the region has to be off while
	// it runs and re-applied afterwards
	BBS_editor_scroll_region = 1;
	reset_keys();
	reset_screen_log();
	push_key(KEY_F1);
	push_key(Ctrl('W'));
	ret = editor_display(p_ed);
	check_int(ret, Ctrl('W'), "editor_display() exits after help with the region on");
	check_int(display_file_count, 1, "the help screen is read once");
	check_int(region_reset_count, 2, "the help pager opens with the region reset, and the exit resets it");
	check_int(region_set_count, 2, "the editor re-applies the region after the help screen");
	BBS_editor_scroll_region = 0;
	check_str(display_file_name, DATA_EDITOR_HELP, "the help screen asked for the editor help file");
	check_model(p_ed, "after the help keys");

	// A key the editor does not know is ignored
	reset_keys();
	push_key(KEY_F12);
	push_key('q');
	push_key(Ctrl('W'));
	ret = editor_display(p_ed);
	check_int(ret, Ctrl('W'), "editor_display() with an unknown key");
	check_str(save_joined(p_ed, "the text after an unknown key"), "q0123456789",
			  "the key after an unknown one is still typed");
	editor_data_cleanup(p_ed);

	// A wrapped line: the arrows walk its display lines and nothing is written
	fill_chars(text, 200, 'w');
	p_ed = editor_data_load(text);
	check_int(dl_total(p_ed), 3, "editor_data_load() of a 200 character line for the arrows");

	reset_keys();
	push_key(KEY_DOWN);
	push_key(KEY_DOWN);
	push_key(KEY_RIGHT);
	push_key(KEY_UP);
	push_key(KEY_LEFT);
	push_key(Ctrl('W'));
	ret = editor_display(p_ed);
	check_int(ret, Ctrl('W'), "editor_display() with arrows on a wrapped line");
	check_str(save_joined(p_ed, "the 200 character line is not changed by the arrows"), text,
			  "the 200 character line is not changed by the arrows");
	check_model(p_ed, "arrows on a wrapped line");
	editor_data_cleanup(p_ed);

	// An empty document: every cursor key and delete key is refused, the model stays one line
	p_ed = editor_data_load("");
	reset_keys();
	push_key(Ctrl('E'));
	push_key(KEY_DOWN);
	push_key(KEY_UP);
	push_key(KEY_LEFT);
	push_key(KEY_RIGHT);
	push_key(BACKSPACE);
	push_key(KEY_DEL);
	push_key(Ctrl('K'));
	push_key(Ctrl('Y'));
	push_key(KEY_HOME);
	push_key(KEY_END);
	push_key(Ctrl('W'));
	ret = editor_display(p_ed);
	check_int(ret, Ctrl('W'), "editor_display() of an empty document");
	check_str(save_joined(p_ed, "the empty document stays empty"), "", "the empty document stays empty");
	check_model(p_ed, "an empty document");

	// The bottom line of the editor says where the cursor is, counts the lines and names the
	// modes the user is in
	reset_screen_log();
	reset_keys();
	push_keys("ab");
	push_key(0);
	push_key(Ctrl('W'));
	ret = editor_display(p_ed);
	check_int(ret, Ctrl('W'), "editor_display() typing into the empty document");
	check_str(save_joined(p_ed, "the text typed into the empty document"), "ab",
			  "the text typed into the empty document");
	check_true(strstr(status_row_text(), "第") != NULL, "the status line counts the lines");
	check_true(strstr(status_row_text(), "插入") != NULL, "the status line names the insert mode");
	check_true(strstr(status_row_text(), "定宽") != NULL, "the status line names the fixed width mode");
	check_true(strstr(status_row_text(), "Ctrl-X") != NULL, "the status line offers Ctrl-X as the exit key");
	check_true(strstr(status_row_text(), "[1,3]") != NULL,
			   "the status line reports the cursor at the first row, third column");
	check_model(p_ed, "after typing into the empty document");

	// Variable width mode is what the status line reports for a document split that way. The pool
	// holds one document at a time, so the scrolling document is released before this one is built
	use_fixed_width(0);
	editor_data_cleanup(p_ed);
	p_var = editor_data_load(text);
	check_true(p_var != NULL, "editor_data_load() in variable width mode");
	reset_keys();
	push_key(0);
	push_key(Ctrl('W'));
	ret = editor_display(p_var);
	check_int(ret, Ctrl('W'), "editor_display() of the variable width document");
	check_true(strstr(status_row_text(), "变宽") != NULL, "the status line names the variable width mode");
	restore_fixed_width();
	editor_data_cleanup(p_var);

	printf("Completed testing #12: %d of %d checks passed\n", check_count - failed_count, check_count);
}

// ---------------------------------------------------------------------------
// #13: a logical line over one data block, and the line feed that ends a data line
// ---------------------------------------------------------------------------

// The first display line at or after `from` whose text ends on a line feed
static long line_feed_at(const EDITOR_DATA *p_ed, long from)
{
	long i;

	for (i = from; i < dl_total(p_ed); i++)
	{
		if (dl_len(p_ed, i) > 0 && dl_ptr(p_ed, i)[dl_len(p_ed, i) - 1] == '\n')
		{
			return i;
		}
	}

	return NO_LINE;
}

// The last display line of the data line that `at` is in, which ends on a line feed or where
// the block it is stored in runs out
static long data_line_end(const EDITOR_DATA *p_ed, long at)
{
	long i = at;

	while (i + 1 < dl_total(p_ed) && dl_ptr(p_ed, i + 1) == dl_ptr(p_ed, i) + dl_len(p_ed, i) &&
		   dl_len(p_ed, i) > 0 && dl_ptr(p_ed, i)[dl_len(p_ed, i) - 1] != '\n')
	{
		i++;
	}

	return i;
}

static void test_data_line_blocks(void)
{
	static char text[MAX_EDITOR_DATA_LINE_LENGTH * 2 + 8];
	static char want[MAX_EDITOR_DATA_LINE_LENGTH * 2 + 24];
	static char expect[MAX_EDITOR_DATA_LINE_LENGTH * 2 + 40];
	const char *p_saved;
	EDITOR_DATA *p_ed;
	long display_line;
	long offset;
	long last_updated;
	long feed_line;
	long end_line;
	int ret;

	printf("Testing #13 ...\n");

	// A logical line longer than one block is stored in several of them, and editing it may
	// only move the text of the block the cursor sits in: the copies that ran to the end of
	// the logical line wrote past that block and lost the text the blocks behind it held.
	memset(text, (int)'a', 2000);
	text[2000] = '\n';
	strcpy(text + 2001, "tail");
	p_ed = editor_data_load(text);
	check_true(p_ed != NULL, "editor_data_load() of a logical line over one block");
	check_int(data_lines(p_ed), 4, "a logical line over one block takes a data line per block");
	check_model(p_ed, "the logical line over one block");

	// The load terminates each block that the closed over-long line spills into: the
	// 2001-byte source line (2000 'a's + '\n') fits into three blocks, and the two full
	// blocks (SCREEN_COLS * 12 = 960 bytes each) each gain a line feed at their end.
	{
		const size_t split_at = (size_t)SCREEN_COLS * 12;
		const size_t closed_len = 2001;
		size_t w = 0;
		size_t src = 0;
		while (src + split_at < closed_len)
		{
			memcpy(want + w, text + src, split_at);
			w += split_at;
			want[w++] = '\n';
			src += split_at;
		}
		memcpy(want + w, text + src, (size_t)strlen(text) - src);
		w += (size_t)strlen(text) - src;
		want[w] = '\0';
	}

	display_line = 1;
	offset = 10;
	last_updated = 0;
	ret = editor_data_insert(p_ed, &display_line, &offset, "x", 1, &last_updated);
	check_int(ret, 0, "editor_data_insert() inside a logical line over one block");
	splice_text(expect, sizeof(expect), want, 90, "x");
	check_str(save_joined(p_ed, "the text typed inside a logical line over one block"), expect,
			  "typing inside a logical line over one block only adds the character");
	check_int(display_line, 1, "the cursor stays on the display line it typed into");
	check_int(offset, 11, "the cursor sits behind the character it typed");
	check_model(p_ed, "typing inside a logical line over one block");

	editor_data_cleanup(p_ed);

	// The character at the end of a block belongs to the block behind it, and so does the
	// display line the cursor has to move to for the delete that takes it. The line is left
	// unclosed here on purpose: a closed line spills a terminator into the block boundary
	// at load time, and the boundary character then stops belonging to either block.
	memset(text, (int)'a', 2000);
	text[2000] = '\0';
	p_ed = editor_data_load(text);
	check_true(p_ed != NULL, "editor_data_load() of an unclosed logical line over one block");
	check_int(data_lines(p_ed), 3, "an unclosed logical line over one block keeps a byte-free boundary in each block");
	end_line = data_line_end(p_ed, 1);
	display_line = end_line;
	offset = dl_len(p_ed, end_line);
	last_updated = 0;
	ret = editor_data_delete(p_ed, &display_line, &offset, &last_updated, 0, 0);
	check_int(ret, 1, "editor_data_delete() at the end of a data block");
	check_int(display_line, end_line + 1, "the cursor moves to the block the character came from");
	check_int(offset, 0, "the cursor sits at the start of that block");
	snprintf(expect, sizeof(expect), "%.*s%s", (int)(SCREEN_COLS * 12), text, text + SCREEN_COLS * 12 + 1);
	check_str(save_joined(p_ed, "the text after deleting at the end of a data block"), expect,
			  "deleting at the end of a data block takes the first character of the next one");
	check_model(p_ed, "deleting at the end of a data block");

	editor_data_cleanup(p_ed);

	// A data line that ends on a line feed keeps its terminator as the only byte behind its
	// text, so it takes the character a line without one has to break for, and the last line
	// of a document and the lines before it then hold the same amount of text.
	fill_chars(text, MAX_EDITOR_DATA_LINE_LENGTH - 3, 'a');
	text[MAX_EDITOR_DATA_LINE_LENGTH - 3] = '\n';
	strcpy(text + MAX_EDITOR_DATA_LINE_LENGTH - 2, "tail");
	p_ed = editor_data_load(text);
	check_true(p_ed != NULL, "editor_data_load() of a line feed at the reserve of a block");
	feed_line = line_feed_at(p_ed, 0);
	check_int(feed_line, 12, "the line feed ends the display line the block ran out on");
	check_int(dl_len(p_ed, feed_line), MAX_EDITOR_DATA_LINE_LENGTH - 2 - SCREEN_COLS * 12,
			  "the display line that ends the data line holds the rest of it");
	check_int(widest_data_line(p_ed), MAX_EDITOR_DATA_LINE_LENGTH - 2,
			  "a data line that ends on a line feed is full to its one byte reserve");
	check_model(p_ed, "the line feed at the reserve of a block");

	display_line = feed_line;
	offset = 5;
	last_updated = 0;
	ret = editor_data_insert(p_ed, &display_line, &offset, "z", 1, &last_updated);
	check_int(ret, 0, "editor_data_insert() in front of the line feed of a full data line");
	// The offset is relative to the display line, which is the last of the block and so sits
	// behind its twelve whole ones
	splice_text(want, sizeof(want), text, SCREEN_COLS * 12 + 5, "z");
	check_str(save_joined(p_ed, "the text typed in front of that line feed"), want,
			  "typing in front of the line feed only adds the character");
	check_int(widest_data_line(p_ed), MAX_EDITOR_DATA_LINE_LENGTH - 1,
			  "the data line that ends on a line feed holds the extra character");
	check_model(p_ed, "typing in front of the line feed of a full data line");
	editor_data_cleanup(p_ed);

	// Behind that line feed the text belongs to the logical line after it, which is the byte
	// the line feed leaves free, so it goes to a data line of its own without a line feed of
	// its own in front of it
	p_ed = editor_data_load(text);
	feed_line = line_feed_at(p_ed, 0);
	display_line = feed_line;
	offset = 5;
	last_updated = 0;
	editor_data_insert(p_ed, &display_line, &offset, "z", 1, &last_updated);
	feed_line = line_feed_at(p_ed, 0);
	end_line = dl_total(p_ed);
	display_line = feed_line;
	offset = dl_len(p_ed, feed_line);
	last_updated = 0;
	ret = editor_data_insert(p_ed, &display_line, &offset, "q", 1, &last_updated);
	check_int(ret, 0, "editor_data_insert() behind the line feed of a full data line");
	p_saved = save_joined(p_ed, "the text typed behind that line feed");
	snprintf(expect, sizeof(expect), "%.*s%s%s", (int)(strstr(want, "tail") - want), want, "q", strstr(want, "tail"));
	check_str(p_saved, expect, "typing behind the line feed starts the next line without an empty one");
	check_true(strstr(p_saved, "\n\n") == NULL, "typing behind the line feed invents no empty line");
	check_int(dl_total(p_ed), end_line + 1, "the character typed takes one display line of its own");
	check_model(p_ed, "typing behind the line feed of a full data line");
	editor_data_cleanup(p_ed);

	// A break asked for at that place does want the empty line, and it is the data line that
	// starts with the line feed the block already ends on
	p_ed = editor_data_load(text);
	feed_line = line_feed_at(p_ed, 0);
	display_line = feed_line;
	offset = 5;
	last_updated = 0;
	editor_data_insert(p_ed, &display_line, &offset, "z", 1, &last_updated);
	feed_line = line_feed_at(p_ed, 0);
	display_line = feed_line;
	offset = dl_len(p_ed, feed_line);
	last_updated = 0;
	ret = editor_data_insert(p_ed, &display_line, &offset, "\r", 1, &last_updated);
	check_int(ret, 0, "editor_data_insert() of a break behind the line feed of a full data line");
	snprintf(expect, sizeof(expect), "%.*s%s%s", (int)(strstr(want, "tail") - want), want, "\n", strstr(want, "tail"));
	check_str(save_joined(p_ed, "the text after the break behind that line feed"), expect,
			  "the break behind the line feed asks for an empty line");
	check_int(dl_len(p_ed, display_line), 1, "the empty line is the line feed of the new data line");
	check_model(p_ed, "the break behind the line feed of a full data line");
	editor_data_cleanup(p_ed);

	// The same fixture without the preceding typing: the caret directly behind the line feed of
	// a data line that is full to its reserve, which is what the one-byte relaxation has to
	// keep in bounds
	p_ed = editor_data_load(text);
	feed_line = line_feed_at(p_ed, 0);
	display_line = feed_line;
	offset = dl_len(p_ed, feed_line);
	last_updated = 0;
	ret = editor_data_insert(p_ed, &display_line, &offset, "q", 1, &last_updated);
	check_int(ret, 0, "editor_data_insert() directly behind the line feed of a full data line");
	p_saved = save_joined(p_ed, "the text typed directly behind that line feed");
	snprintf(expect, sizeof(expect), "%.*s%s%s", (int)(strstr(text, "tail") - text), text, "q", strstr(text, "tail"));
	check_str(p_saved, expect, "typing directly behind the line feed starts the next line");
	check_true(strstr(p_saved, "\n\n") == NULL, "typing directly behind the line feed invents no empty line");
	check_model(p_ed, "typing directly behind the line feed of a full data line");
	editor_data_cleanup(p_ed);

	printf("Completed testing #13: %d of %d checks passed\n", check_count - failed_count, check_count);
}

// The reserve-column guard walks by whole codepoints, so a wide character that cannot fit into
// the cut costs three bytes and two columns and the document loses it on the next save. This
// is the article #472407 shape: '车' sits at columns 78-79 of the last display line and the
// first keystroke anywhere in the file drops it.
static void test_last_line_reserve_wide(void)
{
	static char text[MAX_EDITOR_DATA_LINES + SCREEN_COLS * 3 + 8];
	static const char car[] = "\xe8\xbd\xa6"; // 车 U+8F66: 3 bytes, 2 columns
	const char *p_saved;
	EDITOR_DATA *p_ed;
	long display_line;
	long offset;
	long last_updated;
	long last;
	long ret;

	printf("Testing #14 ...\n");

	// (a) Wide character at the screen edge, no ASCII behind it: cut drops it whole
	memset(text, (int)'\n', (size_t)MAX_EDITOR_DATA_LINES - 1);
	fill_chars(text + MAX_EDITOR_DATA_LINES - 1, (size_t)SCREEN_COLS - 2, 'a');
	memcpy(text + (MAX_EDITOR_DATA_LINES - 1) + (SCREEN_COLS - 2), car, 3);
	text[(MAX_EDITOR_DATA_LINES - 1) + SCREEN_COLS + 1] = '\0';
	p_ed = editor_data_load(text);
	check_true(p_ed != NULL, "editor_data_load() of a wide tail at the model's limit");

	if (p_ed == NULL)
	{
		printf("Completed testing #14: %d of %d checks passed\n", check_count - failed_count, check_count);

		return;
	}

	last = dl_total(p_ed) - 1;
	check_int(dl_total(p_ed), MAX_EDITOR_DATA_LINES, "a wide tail at the screen edge fills the model");
	check_int(dl_len(p_ed, last), SCREEN_COLS + 1,
			  "a wide tail takes three bytes for the last two columns");
	check_int(dl_width(p_ed, last), SCREEN_COLS, "the wide tail reaches the screen width");
	p_saved = save_joined(p_ed, "the round trip of a wide tail at the screen edge");
	check_true(strstr(p_saved, car) != NULL,
			   "the loaded wide tail is in the saved document");
	check_model(p_ed, "the model of a wide tail at the screen edge");

	display_line = 0;
	offset = 0;
	last_updated = 0;
	ret = editor_data_insert(p_ed, &display_line, &offset, "x", 1, &last_updated);
	check_int(ret, 0, "editor_data_insert() at the top of the wide-tail model");
	check_int(dl_len(p_ed, last), SCREEN_COLS - 2,
			  "the reserve cut drops the whole wide character, not one byte of it");
	check_int(dl_width(p_ed, last), SCREEN_COLS - 2,
			  "the cut costs two columns when the last character is two wide");
	check_true(strstr(dl_text(p_ed, last), car) == NULL,
			   "the last display line no longer holds the wide character");
	check_model(p_ed, "the wide-tail model after the reserve cut");
	p_saved = save_joined(p_ed, "the round trip after the wide tail is cut");
	check_true(strstr(p_saved, car) == NULL,
			   "the wide character is gone from the saved document too");
	editor_data_cleanup(p_ed);

	// Reload the truncated save: the character stays gone, since the document itself lost it
	p_ed = editor_data_load(p_saved);
	check_true(p_ed != NULL, "editor_data_load() of the truncated wide-tail document");

	if (p_ed == NULL)
	{
		printf("Completed testing #14: %d of %d checks passed\n", check_count - failed_count, check_count);

		return;
	}

	last = dl_total(p_ed) - 1;
	check_true(strstr(dl_text(p_ed, last), car) == NULL,
			   "the reloaded last display line is still missing the wide character");
	check_model(p_ed, "the reloaded truncated wide-tail document");
	editor_data_cleanup(p_ed);

	// (b) Wide character in the middle of the last display line, ASCII after it: the cut
	// reaches the wide character (fits inside SCREEN_COLS - 1), only the trailing ASCII is lost
	memset(text, (int)'\n', (size_t)MAX_EDITOR_DATA_LINES - 1);
	fill_chars(text + MAX_EDITOR_DATA_LINES - 1, (size_t)SCREEN_COLS - 3, 'a');
	memcpy(text + (MAX_EDITOR_DATA_LINES - 1) + (SCREEN_COLS - 3), car, 3);
	text[(MAX_EDITOR_DATA_LINES - 1) + SCREEN_COLS] = 'z';
	text[(MAX_EDITOR_DATA_LINES - 1) + SCREEN_COLS + 1] = '\0';
	p_ed = editor_data_load(text);
	check_true(p_ed != NULL, "editor_data_load() of an interior wide character at the model's limit");

	if (p_ed == NULL)
	{
		printf("Completed testing #14: %d of %d checks passed\n", check_count - failed_count, check_count);

		return;
	}

	last = dl_total(p_ed) - 1;
	check_int(dl_len(p_ed, last), SCREEN_COLS + 1,
			  "an interior wide character plus its ASCII tail takes three bytes over the last column");
	check_int(dl_width(p_ed, last), SCREEN_COLS,
			  "the interior wide character reaches the screen width with its ASCII tail");

	display_line = 0;
	offset = 0;
	last_updated = 0;
	ret = editor_data_insert(p_ed, &display_line, &offset, "y", 1, &last_updated);
	check_int(ret, 0, "editor_data_insert() at the top of the interior-wide model");
	check_int(dl_len(p_ed, last), SCREEN_COLS,
			  "the cut preserves the wide character and drops the ASCII tail");
	check_int(dl_width(p_ed, last), SCREEN_COLS - 1,
			  "the cut costs one column when the last character is one wide");
	check_true(strstr(dl_text(p_ed, last), car) != NULL,
			   "the interior wide character survives the reserve cut");
	// The dl ends on the last continuation byte of the wide character, and the head is three
	// bytes back: no UTF-8 sequence is left dangling across the boundary
	check_true(dl_text(p_ed, last)[dl_len(p_ed, last) - 1] == (char)0xa6,
			   "the dl ends on a continuation byte, not mid-codepoint");
	check_true(dl_text(p_ed, last)[dl_len(p_ed, last) - 3] == (char)0xe8,
			   "the wide character begins three bytes from the end of the dl");
	check_model(p_ed, "the interior-wide model after the reserve cut");
	editor_data_cleanup(p_ed);

	// (c) Two wide characters at the tail: cut keeps the first, drops the second whole. Proves
	// the walk stops on the codepoint boundary and never splits one
	memset(text, (int)'\n', (size_t)MAX_EDITOR_DATA_LINES - 1);
	fill_chars(text + MAX_EDITOR_DATA_LINES - 1, (size_t)SCREEN_COLS - 4, 'a');
	memcpy(text + (MAX_EDITOR_DATA_LINES - 1) + (SCREEN_COLS - 4), car, 3);
	memcpy(text + (MAX_EDITOR_DATA_LINES - 1) + (SCREEN_COLS - 1), car, 3);
	text[(MAX_EDITOR_DATA_LINES - 1) + SCREEN_COLS + 2] = '\0';
	p_ed = editor_data_load(text);
	check_true(p_ed != NULL, "editor_data_load() of two wide characters at the model's limit");

	if (p_ed == NULL)
	{
		printf("Completed testing #14: %d of %d checks passed\n", check_count - failed_count, check_count);

		return;
	}

	last = dl_total(p_ed) - 1;
	check_int(dl_len(p_ed, last), SCREEN_COLS + 2,
			  "two wide characters take six bytes for the last four columns");
	check_int(dl_width(p_ed, last), SCREEN_COLS,
			  "the two wide characters together reach the screen width");

	display_line = 0;
	offset = 0;
	last_updated = 0;
	ret = editor_data_insert(p_ed, &display_line, &offset, "q", 1, &last_updated);
	check_int(ret, 0, "editor_data_insert() at the top of the double-wide model");
	check_int(dl_len(p_ed, last), SCREEN_COLS - 1,
			  "the cut stops on the codepoint boundary between the two wide characters");
	check_int(dl_width(p_ed, last), SCREEN_COLS - 2,
			  "the cut keeps the first wide character and drops the second whole");
	check_model(p_ed, "the double-wide model after the reserve cut");
	editor_data_cleanup(p_ed);

	printf("Completed testing #14: %d of %d checks passed\n", check_count - failed_count, check_count);
}

static void test_resize_reflow(void)
{
	char text[MAX_EDITOR_DATA_LINE_LENGTH * 4];
	EDITOR_DATA *p_ed;
	long cjk_len;
	int ret;
	int i;

	printf("Testing #15 ...\n");

	// Re-splitting keeps the text itself: 100 characters are two display lines at 80
	// columns (80 + 20) and one at 100
	fill_chars(text, 100, 'x');

	p_ed = editor_data_load(text);
	check_int(p_ed->cols, 80, "a loaded document knows the width it was split at");
	check_int(dl_total(p_ed), 2, "the 100 character line wraps once at 80 columns");
	check_int(dl_len(p_ed, 0), 80, "the head of the 100 character line");

	check_int(editor_data_reload(p_ed, 100), 0, "editor_data_reload(100) succeeds");
	check_int(p_ed->cols, 100, "the document follows the new width");
	check_int(dl_total(p_ed), 1, "the whole 100 character line fits at 100 columns");
	check_int(dl_len(p_ed, 0), 100, "the wide split keeps the 100 characters whole");
	check_str(save_joined(p_ed, "the text after widening"), text, "the text after widening");
	check_model(p_ed, "widened to 100");

	check_int(editor_data_reload(p_ed, 80), 0, "editor_data_reload(80) succeeds");
	check_int(dl_len(p_ed, 0), 80, "the narrow split breaks the line back at 80 columns");
	check_str(save_joined(p_ed, "the text after narrowing"), text, "the text after narrowing");
	check_model(p_ed, "narrowed to 80");

	check_int(editor_data_reload(p_ed, 50), 0, "a width below the minimum is ignored");
	check_int(p_ed->cols, 80, "the ignored width leaves the split alone");
	check_int(editor_data_reload(p_ed, 300), 0, "a width above the maximum is ignored");
	check_int(editor_data_reload(p_ed, 80), 0, "reloading at the same width is a no-op");
	editor_data_cleanup(p_ed);

	// Wide characters are measured in display columns, so the same 60 characters take 120
	// columns: two lines at 80, one line at 160 and at 240
	use_fixed_width(1);

	cjk_len = 0;
	for (i = 0; i < 60; i++)
	{
		memcpy(text + cjk_len, "\xe6\xb5\x8b", 3);
		cjk_len += 3;
	}
	text[cjk_len] = '\0';

	p_ed = editor_data_load(text);
	check_int(dl_total(p_ed), 2, "120 display columns wrap into two lines at 80");
	check_int(dl_len(p_ed, 0), 120, "the head of the wide wrap is 40 characters");
	check_int(dl_len(p_ed, 1), 60, "the tail of the wide wrap is 20 characters");

	check_int(editor_data_reload(p_ed, 160), 0, "editor_data_reload(160) succeeds for wide text");
	check_int(dl_total(p_ed), 1, "120 display columns fit one line at 160");
	check_int(dl_len(p_ed, 0), 180, "the whole wide text is one display line");
	check_str(save_joined(p_ed, "the wide text after widening"), text, "the wide text after widening");
	check_model(p_ed, "wide text widened to 160");

	check_int(editor_data_reload(p_ed, 240), 0, "editor_data_reload(240) succeeds");
	check_int(dl_total(p_ed), 1, "the wide text still fits at 240");

	check_int(editor_data_reload(p_ed, 80), 0, "editor_data_reload(80) succeeds");
	check_int(dl_len(p_ed, 0), 120, "the wide text wraps back at 40 characters");
	check_str(save_joined(p_ed, "the wide text after narrowing"), text, "the wide text after narrowing");
	check_model(p_ed, "wide text narrowed to 80");
	editor_data_cleanup(p_ed);

	restore_fixed_width();

	// A live session that is told the width changed comes back on the same byte of text
	p_ed = editor_data_load("one\ntwo\nthree");
	reset_keys();
	reset_screen_log();
	push_key(KEY_END);
	screen_cols = 100;
	push_key(KEY_RESIZE);
	push_key(Ctrl('W'));
	ret = editor_display(p_ed);
	check_int(ret, Ctrl('W'), "editor_display() exits after a resize");
	check_int(p_ed->cols, 100, "the editor follows the resize to 100 columns");
	check_int(wait_min_size_count, 1, "the editor asks for a usable terminal size after the resize");
	check_int(clearscr_count, 1, "the editor clears the old screen after the resize");
	check_int(moveto_row, 3, "the cursor stays on the line it was on");
	check_int(moveto_col, 6, "the cursor stays behind the same text");
	check_str(save_joined(p_ed, "the text after the resize"), "one\ntwo\nthree", "the resize keeps the text");
	check_model(p_ed, "after a live resize");
	editor_data_cleanup(p_ed);

	// A shrink that leaves the cursor row off the new grid scrolls the view so that the
	// line under the cursor stays visible on the last row
	screen_cols = SCREEN_COLS;

	for (i = 0; i < 50; i++)
	{
		text[2 * i] = 'x';
		text[2 * i + 1] = '\n';
	}
	text[100] = '\0';

	p_ed = editor_data_load(text);
	check_true(p_ed != NULL, "editor_data_load() for the shrink run");

	screen_rows = 40;
	reset_keys();
	reset_screen_log();
	push_key(Ctrl('B'));
	push_key(KEY_RESIZE);
	queue_resize(SCREEN_ROWS, SCREEN_COLS);
	push_key(Ctrl('W'));
	ret = editor_display(p_ed);
	check_int(ret, Ctrl('W'), "editor_display() exits after a shrink");
	check_int(moveto_row, SCREEN_ROWS - 1, "the cursor line of a shrink is on the last visible row");
	check_int(moveto_col, 1, "the cursor column survives the shrink");
	check_str(save_joined(p_ed, "the text after a shrink"), text, "a shrink keeps the text");
	check_model(p_ed, "after a shrink");
	editor_data_cleanup(p_ed);

	// A grow is navigated on the new grid: a Down steps onto the row the old grid lacked
	p_ed = editor_data_load(text);
	check_true(p_ed != NULL, "editor_data_load() for the grow run");

	reset_keys();
	reset_screen_log();
	push_key(Ctrl('B'));
	push_key(KEY_RESIZE);
	queue_resize(40, SCREEN_COLS);
	push_key(KEY_DOWN);
	push_key(Ctrl('W'));
	ret = editor_display(p_ed);
	check_int(ret, Ctrl('W'), "editor_display() exits after a grow");
	check_int(moveto_row, SCREEN_ROWS, "a Down after a grow steps onto a newly visible row");
	check_str(save_joined(p_ed, "the text after a grow"), text, "a grow keeps the text");
	check_model(p_ed, "after a grow");
	editor_data_cleanup(p_ed);
	screen_rows = SCREEN_ROWS;

	// Shrinking with the cursor on the last line and growing back leaves no blank rows:
	// the view scrolls up so the last line sits on the new bottom row, a Down is refused
	// there instead of stepping onto a line past the text, and a Left reads the last data
	// line (a cursor step past the text made the editor read a NULL line and crash)
	text[2 * 49 + 1] = '\0'; // The same 50 lines, the last one without a closing line feed
	screen_rows = 40;
	p_ed = editor_data_load(text);
	check_true(p_ed != NULL, "editor_data_load() for the end-of-text run");

	reset_keys();
	reset_screen_log();
	push_key(KEY_END);
	push_key(KEY_RESIZE);
	queue_resize(SCREEN_ROWS, SCREEN_COLS);
	push_key(KEY_RESIZE);
	queue_resize(40, SCREEN_COLS);
	push_key(KEY_DOWN);
	push_key(KEY_LEFT);
	push_key(Ctrl('W'));
	ret = editor_display(p_ed);
	check_int(ret, Ctrl('W'), "editor_display() exits after a grow at the text end");
	check_int(moveto_row, 40 - 1, "the last line sits on the new bottom row after the grow");
	check_int(moveto_col, 1, "Left on the last line starts from its first column");
	check_str(save_joined(p_ed, "the text after a grow at the end"), text,
			  "a grow at the text end keeps the text");
	check_model(p_ed, "after a grow at the text end");
	editor_data_cleanup(p_ed);
	screen_rows = SCREEN_ROWS;

	// A resize the display layer will not accept (client too narrow, or gone) ends the session
	p_ed = editor_data_load("one\ntwo");
	reset_keys();
	reset_screen_log();
	wait_min_size_result = -1;
	push_key(KEY_RESIZE);
	ret = editor_display(p_ed);
	wait_min_size_result = 0;
	check_int(ret, KEY_NULL, "editor_display() exits when no usable size can be reached");
	check_int(wait_min_size_count, 1, "the editor asks for a usable terminal size before redrawing");
	editor_data_cleanup(p_ed);
	screen_cols = SCREEN_COLS;

	printf("Completed testing #15: %d of %d checks passed\n", check_count - failed_count, check_count);
}

// ESC commands of the Firebird BBS editor: ESC F / ESC B ask for a foreground or background
// colour and insert the ANSI sequence of the chosen digit, ESC R inserts the default colour,
// ESC ESC inserts a literal ESC byte. The questions take the message part of the status bar,
// and the standard hints come back once the question is over. Both shapes the input layer can
// hand an ESC pair over in are scripted: one round (KEY_ESC with KEY_ESC_arg) and split (lone
// KEY_ESC, then the byte).
static void test_display_esc(void)
{
	EDITOR_DATA *p_ed;
	int ret;

	printf("Testing #16 ...\n");

	// ESC F then 5 inserts the foreground sequence and the text behind it
	p_ed = editor_data_load("");
	reset_keys();
	reset_screen_log();
	push_esc('F');
	push_key('5');
	push_keys("Hi");
	push_key(Ctrl('W'));
	ret = editor_display(p_ed);
	check_int(ret, Ctrl('W'), "editor_display() exits after ESC F 5");
	check_str(save_joined(p_ed, "the text after ESC F 5"), "\033[35mHi",
			  "ESC F 5 inserts the foreground colour sequence");
	check_int(dl_len(p_ed, 0), 7, "the colour sequence is stored byte by byte");
	check_int(dl_width(p_ed, 0), 7, "every byte of the colour sequence is one column");
	check_int(prompt_fg_count, 1, "ESC F asks for the foreground colour");
	check_int(prompt_row, SCREEN_ROWS, "the question takes the message part of the status bar");
	check_int(prompt_restored, 1, "the standard hints come back after the question is answered");
	check_int(prompt_bad_count, 0, "ESC F 5 is a valid colour digit");
	check_model(p_ed, "after ESC F 5");
	editor_data_cleanup(p_ed);

	// ESC b takes the same digits for the background (the lowercase form of the command)
	p_ed = editor_data_load("");
	reset_keys();
	reset_screen_log();
	push_esc('b');
	push_key('4');
	push_key(Ctrl('W'));
	ret = editor_display(p_ed);
	check_int(ret, Ctrl('W'), "editor_display() exits after ESC b 4");
	check_str(save_joined(p_ed, "the text after ESC b 4"), "\033[44m",
			  "ESC b 4 inserts the background colour sequence");
	check_int(prompt_bg_count, 1, "ESC b asks for the background colour");
	check_model(p_ed, "after ESC b 4");
	editor_data_cleanup(p_ed);

	// ESC R restores the default colour without asking anything
	p_ed = editor_data_load("");
	reset_keys();
	reset_screen_log();
	push_esc('R');
	push_key(Ctrl('W'));
	ret = editor_display(p_ed);
	check_int(ret, Ctrl('W'), "editor_display() exits after ESC R");
	check_str(save_joined(p_ed, "the text after ESC R"), "\033[0m",
			  "ESC R inserts the default colour sequence");
	check_int(prompt_fg_count + prompt_bg_count + prompt_bad_count, 0, "ESC R asks nothing");
	editor_data_cleanup(p_ed);

	// A digit outside 0-7 is refused; the refusal stays in the status bar until a key dismisses
	// it, and that dismissing key is thrown away
	p_ed = editor_data_load("");
	reset_keys();
	reset_screen_log();
	push_esc('F');
	push_key('9');
	push_keys("AHi"); // A dismisses the refusal, Hi is typed behind it
	push_key(Ctrl('W'));
	ret = editor_display(p_ed);
	check_int(ret, Ctrl('W'), "editor_display() exits after ESC F 9");
	check_str(save_joined(p_ed, "the text after an out of range colour"), "Hi",
			  "an out of range colour inserts nothing, and its dismissal key is thrown away");
	check_int(prompt_bad_count, 1, "an out of range colour is refused");
	check_int(prompt_row, SCREEN_ROWS, "the refusal is shown in the message part of the status bar");
	check_int(prompt_restored, 1, "the standard hints come back after the refusal is dismissed");
	editor_data_cleanup(p_ed);

	// The refusal differs from the question inside a colour sequence (the digit of 32m/31m), so the
	// row has to be repainted from the sequence's ESC, not from the differing digit: otherwise the
	// digits behind the boundary reach the screen as text ("1m选项错误"). Leaving the queue empty
	// behind the wrong answer makes the refusal the last row painted, which is the frame to read.
	p_ed = editor_data_load("");
	reset_keys();
	reset_screen_log();
	push_esc('b');
	push_key('9');
	ret = editor_display(p_ed);
	check_int(ret, KEY_NULL, "editor_display() returns when the input ends on a refusal");
	check_true(strstr(status_row_text(), "| 选项错误") != NULL,
			   "the refusal is on the status bar");
	check_true(strstr(status_row_text(), "[1,1] 第1/1行") != NULL,
			   "the right part of the row survives the repaint");
	check_true(strstr(status_row_text(), "1m") == NULL,
			   "the digits of the diverging sequence do not reach the row as text");
	check_str(save_joined(p_ed, "the text after a refused background colour"), "",
			  "a refused background colour inserts nothing");
	editor_data_cleanup(p_ed);

	// ESC ESC inserts an ESC byte of its own, and typing goes on behind it
	p_ed = editor_data_load("ab");
	reset_keys();
	reset_screen_log();
	push_key(Ctrl('E'));
	push_esc(KEY_ESC);
	push_key('X');
	push_key(Ctrl('W'));
	ret = editor_display(p_ed);
	check_int(ret, Ctrl('W'), "editor_display() exits after ESC ESC");
	check_str(save_joined(p_ed, "the text after ESC ESC"), "ab\033X", "ESC ESC inserts a literal ESC byte");
	check_int(prompt_fg_count + prompt_bg_count + prompt_bad_count, 0, "ESC ESC asks nothing");
	check_model(p_ed, "after ESC ESC");
	editor_data_cleanup(p_ed);

	// The same commands when the escaped key arrives in a later read
	p_ed = editor_data_load("");
	reset_keys();
	reset_screen_log();
	push_esc(0);
	push_key('F');
	push_key('5');
	push_key(Ctrl('W'));
	ret = editor_display(p_ed);
	check_int(ret, Ctrl('W'), "editor_display() exits after a split ESC F 5");
	check_str(save_joined(p_ed, "the text after a split ESC F 5"), "\033[35m",
			  "a split ESC F 5 inserts the same sequence");
	check_int(prompt_fg_count, 1, "a split ESC F asks for the foreground colour");
	editor_data_cleanup(p_ed);

	p_ed = editor_data_load("ab");
	reset_keys();
	reset_screen_log();
	push_key(Ctrl('E'));
	push_esc(0);
	push_esc(0);
	push_key('X');
	push_key(Ctrl('W'));
	ret = editor_display(p_ed);
	check_int(ret, Ctrl('W'), "editor_display() exits after a split ESC ESC");
	check_str(save_joined(p_ed, "the text after a split ESC ESC"), "ab\033X",
			  "a split ESC ESC inserts a literal ESC byte");
	editor_data_cleanup(p_ed);

	// An ESC key of no command is swallowed, not inserted
	p_ed = editor_data_load("");
	reset_keys();
	reset_screen_log();
	push_esc('Q');
	push_keys("Z");
	push_key(Ctrl('W'));
	ret = editor_display(p_ed);
	check_int(ret, Ctrl('W'), "editor_display() exits after ESC Q");
	check_str(save_joined(p_ed, "the text after ESC Q"), "Z", "an unknown ESC command inserts nothing");
	editor_data_cleanup(p_ed);

	// ESC cancels a pending colour selection, and the key after it is an ESC command itself
	p_ed = editor_data_load("");
	reset_keys();
	reset_screen_log();
	push_esc('F');
	push_esc(0);
	push_key('5');
	push_key('x');
	push_key(Ctrl('W'));
	ret = editor_display(p_ed);
	check_int(ret, Ctrl('W'), "editor_display() exits after a cancelled colour selection");
	check_str(save_joined(p_ed, "the text after a cancelled colour selection"), "x",
			  "ESC cancels the selection, so the digit is no colour argument");
	check_int(prompt_fg_count, 1, "the cancelled selection asked once");
	check_int(prompt_bad_count, 0, "the digit behind the cancel is no colour argument");
	check_int(prompt_restored, 1, "the standard hints come back after the selection is cancelled");
	editor_data_cleanup(p_ed);

	// The same cancel when the input layer hands the ESC pair over in one round: the escaped
	// key that came with the cancel is swallowed, but the keys after it are plain input again
	p_ed = editor_data_load("");
	reset_keys();
	reset_screen_log();
	push_esc('F');
	push_esc('x');
	push_keys("y");
	push_key(Ctrl('W'));
	ret = editor_display(p_ed);
	check_int(ret, Ctrl('W'), "editor_display() exits after a one-round cancel");
	check_str(save_joined(p_ed, "the text after a one-round cancel"), "y",
			  "the key after a one-round cancel is typed, not held as an escaped key");
	check_int(prompt_fg_count, 1, "the one-round cancel asked once");
	check_int(prompt_bad_count, 0, "the one-round cancel leaves no refusal behind");
	check_int(prompt_restored, 1, "the standard hints come back after a one-round cancel");
	editor_data_cleanup(p_ed);

	// A resize between the command and its digit keeps the selection pending
	p_ed = editor_data_load("one");
	reset_keys();
	reset_screen_log();
	push_esc('B');
	screen_cols = 100;
	push_key(KEY_RESIZE);
	push_key('2');
	push_key(Ctrl('W'));
	ret = editor_display(p_ed);
	screen_cols = SCREEN_COLS;
	check_int(ret, Ctrl('W'), "editor_display() exits after a resized ESC B 2");
	check_str(save_joined(p_ed, "the text after a resized ESC B 2"), "\033[42mone",
			  "the pending colour survives a resize");
	check_int(prompt_bg_count, 2, "the resize redraws the pending background colour question");
	editor_data_cleanup(p_ed);

	// A resize while the refusal is shown repaints it, and the key after it still dismisses
	p_ed = editor_data_load("one");
	reset_keys();
	reset_screen_log();
	push_esc('F');
	push_key('9');
	screen_cols = 100;
	push_key(KEY_RESIZE);
	push_key('A');
	push_key(Ctrl('W'));
	ret = editor_display(p_ed);
	screen_cols = SCREEN_COLS;
	check_int(ret, Ctrl('W'), "editor_display() exits after a resized refusal");
	check_str(save_joined(p_ed, "the text after a resized refusal"), "one",
			  "a resized refusal inserts nothing");
	check_int(prompt_bad_count, 2, "the resize redraws the refusal");
	check_int(prompt_restored, 1, "the standard hints come back after the resized refusal is dismissed");
	editor_data_cleanup(p_ed);

	// A timeout between the command and its digit drops the selection and leaves the editor
	p_ed = editor_data_load("");
	reset_keys();
	reset_screen_log();
	push_esc('F');
	push_key(KEY_TIMEOUT);
	ret = editor_display(p_ed);
	check_int(ret, KEY_TIMEOUT, "editor_display() returns on a timeout during a colour selection");
	check_str(save_joined(p_ed, "the text after a timed out colour selection"), "",
			  "a timed out colour selection inserts nothing");
	check_int(prompt_fg_count, 1, "the colour question came before the timeout");
	editor_data_cleanup(p_ed);

	// ESC and then an idle timeout: nothing is inserted and the timeout still ends the editor
	p_ed = editor_data_load("");
	reset_keys();
	reset_screen_log();
	push_esc(0);
	push_key(KEY_TIMEOUT);
	ret = editor_display(p_ed);
	check_int(ret, KEY_TIMEOUT, "editor_display() returns on a timeout after a lone ESC");
	check_str(save_joined(p_ed, "the text after ESC and a timeout"), "",
			  "ESC and a timeout insert nothing");
	editor_data_cleanup(p_ed);

	printf("Completed testing #16: %d of %d checks passed\n", check_count - failed_count, check_count);
}

// A wide client window has room for far more literal ESC bytes on a display line than the
// renderer's buffer can hold once every ESC has become a coloured '*', so the line has to be
// printed in chunks instead of being expanded into that buffer as a whole
static void test_display_wide_esc(void)
{
	static const char esc_display[] = "\033[32m*\033[m";
	const char *haystack;
	EDITOR_DATA *p_ed;
	char text[SCREEN_COLS_MAX + 2];
	int ret;
	int esc_count;
	int saved_cols = screen_cols;

	printf("Testing #17 ...\n");

	memset(text, '\033', (size_t)SCREEN_COLS_MAX);
	text[SCREEN_COLS_MAX] = '\n';
	text[SCREEN_COLS_MAX + 1] = '\0';

	screen_cols = SCREEN_COLS_MAX;
	p_ed = editor_data_load(text);
	check_true(p_ed != NULL, "editor_data_load() for the wide ESC line");

	reset_keys();
	reset_screen_log();
	push_key(Ctrl('W'));
	ret = editor_display(p_ed);
	check_int(ret, Ctrl('W'), "editor_display() leaves a wide line of ESC bytes");

	esc_count = 0;
	for (haystack = printed_all; (haystack = strstr(haystack, esc_display)) != NULL;
		 haystack += sizeof(esc_display) - 1)
	{
		esc_count++;
	}
	check_int(esc_count, SCREEN_COLS_MAX, "every ESC of the wide line is drawn as a '*'");
	check_true(printed_all_len >= (size_t)SCREEN_COLS_MAX * (sizeof(esc_display) - 1),
			   "the whole wide line reaches the terminal");
	// The expanded line goes to prints() as whole chunks, not once per ESC: a run of this
	// size needs only a handful of calls, far below one per ESC byte
	check_true(prints_count <= SCREEN_COLS_MAX / 8, "the wide line is not printed once per ESC");

	editor_data_cleanup(p_ed);
	screen_cols = saved_cols;

	printf("Completed testing #17: %d of %d checks passed\n", check_count - failed_count, check_count);
}

// CR, BEL and zero-width characters cost no display column, so a line made only of them used
// to grow past the editor data line block; split_line() now bounds such a line by its bytes
static void test_load_zero_width(void)
{
	const int char_count = 2000;
	char *text;
	EDITOR_DATA *p_ed;
	int i;

	printf("Testing #18 ...\n");

	use_fixed_width(0);

	text = malloc((size_t)char_count * 3 + 1);
	check_true(text != NULL, "malloc() for the zero-width line");

	if (text != NULL)
	{
		// U+200B ZERO WIDTH SPACE: three bytes and no column each
		for (i = 0; i < char_count; i++)
		{
			memcpy(text + i * 3, "\xe2\x80\x8b", 3);
		}
		text[char_count * 3] = '\0';

		p_ed = editor_data_load(text);
		check_true(p_ed != NULL, "editor_data_load() accepts a line of zero-width characters");
		check_model(p_ed, "a line of zero-width characters");
		check_str(save_joined(p_ed, "the zero-width line round trip"), text,
				  "a long line of zero-width characters is kept whole");

		editor_data_cleanup(p_ed);
		free(text);
	}

	// A control character that costs no column must be bounded the same way
	text = malloc((size_t)char_count * 3 + 1);
	check_true(text != NULL, "malloc() for the BEL line");

	if (text != NULL)
	{
		memset(text, '\7', (size_t)char_count * 3);
		text[char_count * 3] = '\0';

		p_ed = editor_data_load(text);
		check_true(p_ed != NULL, "editor_data_load() accepts a line of BEL characters");
		check_model(p_ed, "a line of BEL characters");
		check_str(save_joined(p_ed, "the BEL line round trip"), text,
				  "a long line of BEL characters is kept whole");

		editor_data_cleanup(p_ed);
		free(text);
	}

	restore_fixed_width();

	printf("Completed testing #18: %d of %d checks passed\n", check_count - failed_count, check_count);
}

// One run of the same keys over a document built in build_fixed and displayed while the global says
// run_fixed, reported as the column the cursor was last drawn at. Only one document is held at a
// time, because the line pool has room for a single one.
static int width_probe_col(const char *text, int build_fixed, int run_fixed, const int *steps)
{
	EDITOR_DATA *p_ed;
	int saved = UTF8_fixed_width;
	int col = -1;
	int i;

	use_fixed_width(build_fixed);
	p_ed = editor_data_load(text);
	restore_fixed_width();

	UTF8_fixed_width = run_fixed;
	if (p_ed != NULL)
	{
		reset_keys();
		reset_screen_log();
		for (i = 0; steps[i] >= 0; i++)
		{
			push_key(steps[i]);
		}
		editor_display(p_ed);
		col = moveto_col;
		editor_data_cleanup(p_ed);
	}
	UTF8_fixed_width = saved;

	return col;
}

// The model records the width mode its display lines were split under, so a later change of the
// global cannot make the cursor disagree with the wrapping that is already in the model
// A line carrying more escape markers than the render buffer can hold expanded has to be emitted in
// pieces, and the pieces have to arrive in order and complete: this is the case that drives the flush in
// editor_render_put(), which a line of ordinary bytes can never reach
static void test_render_flush(void)
{
	// EDITOR_ESC_DISPLAY_STR from src/editor.c, spelled out because the constant is private there
	static const char marker[] = "\033[32m*\033[m";
	static char dense[512];
	static char expected[7 * sizeof(dense)];
	EDITOR_DATA *p_ed;
	int markers = 200;
	int saved_rows = screen_rows;
	int saved_cols = screen_cols;
	int prints_before;
	int ret;
	int i;

	printf("Testing #20 ...");

	// editor_render_line's comment allows up to 11 bytes per marker; the string in use is shorter,
	// and everything below is driven by its real length
	check_true((int)sizeof(marker) - 1 <= 11, "#20 the marker stays within the documented expansion");
	check_true(markers * ((int)sizeof(marker) - 1) > (int)MAX_EDITOR_DATA_LINE_LENGTH,
			   "#20 the expanded line is longer than the render buffer");

	for (i = 0; i < markers; i++)
	{
		dense[i] = '\033';
	}
	dense[markers] = '\n';
	dense[markers + 1] = '\0';

	for (i = 0; i < markers; i++)
	{
		memcpy(expected + (size_t)i * (sizeof(marker) - 1), marker, sizeof(marker) - 1);
	}
	expected[(size_t)markers * (sizeof(marker) - 1)] = '\0';

	// 200 markers need 2200 bytes of room, which only exists at a wide grid because each marker occupies
	// one column of the data line
	screen_rows = SCREEN_ROWS;
	screen_cols = SCREEN_COLS_MAX;
	p_ed = editor_data_load(dense);
	check_true(p_ed != NULL, "#20 the marker-heavy document loads");
	if (p_ed == NULL)
	{
		screen_rows = saved_rows;
		screen_cols = saved_cols;
		printf("Completed testing #20: %d of %d checks passed\n", check_count - failed_count, check_count);
		return;
	}

	check_int(p_ed->display_line_lengths[0], markers + 1, "#20 the whole marker run is one display line");

	reset_keys();
	reset_screen_log();
	push_key(0);
	push_key(Ctrl('W'));
	prints_before = prints_count;
	ret = editor_display(p_ed);
	check_int(ret, Ctrl('W'), "#20 the marker document runs to the quit key");

	// the expanded line is longer than the render buffer, so it cannot have been emitted in one call,
	// and printed_all is the concatenation of the calls, so a lost or reordered piece breaks the match
	check_true(prints_count - prints_before > 2, "#20 the line was emitted in more than one piece");
	check_true(strstr(printed_all, expected) != NULL, "#20 every marker survived the flush in order");

	editor_data_cleanup(p_ed);
	screen_rows = saved_rows;
	screen_cols = saved_cols;

	printf("Completed testing #20: %d of %d checks passed\n", check_count - failed_count, check_count);
}

static void test_width_snapshot(void)
{
	static const char mix[] = "\uff71\uff72\uff73\uff74\uff75\uff76\uff77\uff78 0123456789\n"
							  "\uff62\uff63\uff64 half width hooks and \u3042\u3044 full width\n";
	static const int steps[] = {KEY_RIGHT, KEY_RIGHT, KEY_RIGHT, KEY_RIGHT, KEY_RIGHT, KEY_RIGHT,
								0, Ctrl('W'), -1};
	EDITOR_DATA *p_ed;
	int col_var;
	int col_flipped;
	int col_built_fixed;
	int saved = UTF8_fixed_width;
	int ret;

	printf("Testing #19 ...\n");

	use_fixed_width(0);
	p_ed = editor_data_load(mix);
	restore_fixed_width();
	check_true(p_ed != NULL, "#19 the variable document loads");
	if (p_ed != NULL)
	{
		check_int(p_ed->utf8_fixed_width, 0, "#19 the model records the mode it was split under");
		editor_data_cleanup(p_ed);
	}

	col_var = width_probe_col(mix, 0, 0, steps);
	col_flipped = width_probe_col(mix, 0, 1, steps);
	col_built_fixed = width_probe_col(mix, 1, 1, steps);
	check_true(col_var >= 0 && col_flipped >= 0 && col_built_fixed >= 0, "#19 all three runs finished");
	check_int(col_flipped, col_var, "#19 a later global change does not move the cursor differently");
	check_true(col_built_fixed != col_var, "#19 the two width models do place the cursor differently");

	// re-splitting rebuilds the display lines, so it takes the mode that was in effect then
	use_fixed_width(0);
	p_ed = editor_data_load(mix);
	restore_fixed_width();
	check_true(p_ed != NULL, "#19 the reload document loads");
	if (p_ed != NULL)
	{
		UTF8_fixed_width = 1;
		ret = editor_data_reload(p_ed, 100);
		UTF8_fixed_width = saved;
		check_int(ret, 0, "#19 editor_data_reload() to a wider grid");
		check_int(p_ed->utf8_fixed_width, 1, "#19 the reload takes the mode it re-split under");
		check_int(p_ed->cols, 100, "#19 the reload records the new grid width");
		editor_data_cleanup(p_ed);
	}

	printf("Completed testing #19: %d of %d checks passed\n", check_count - failed_count, check_count);
}

// The document cannot grow past the data-line array. Standing at that edge must refuse the key and
// leave the text exactly as it was, and it must be reportable without a 67 MB document.
static void test_line_limit_refusal(void)
{
	EDITOR_DATA *p_ed = NULL;
	long line_total_saved = 0;
	long last_updated_line = 0;
	long display_line = 0;
	long offset = 0;
	int ret;

	printf("Testing #21 ...");

	p_ed = editor_data_load("abcd");
	check_true(p_ed != NULL, "#21 editor_data_load() for the line limit");

	if (p_ed == NULL)
	{
		printf("Completed testing #21: %d of %d checks passed\n", check_count - failed_count, check_count);

		return;
	}

	line_total_saved = p_ed->display_line_total;

	// The limit branch returns before it touches any line, so publishing the count is enough to stand
	// at the edge; filling the array for real would cost 65536 pool blocks
	p_ed->display_line_total = MAX_EDITOR_DATA_LINES;

	ret = editor_data_insert(p_ed, &display_line, &offset, "\r", 1, &last_updated_line);
	check_int(ret, -2, "#21 a CR at the line limit is refused");

	p_ed->display_line_total = line_total_saved;

	check_str(save_joined(p_ed, "#21 the text after the refused insert"), "abcd",
			  "#21 the refused insert changed nothing");
	check_model(p_ed, "#21 the model after the refused insert");

	editor_data_cleanup(p_ed);

	printf("Completed testing #21: %d of %d checks passed\n", check_count - failed_count, check_count);
}

// A navigation key clears down to the status row. The next draw then has to repaint the row even
// when its text is identical to what was drawn before the clear, which is the only moment where the
// cache invalidation is observable.
static void test_status_row_cleared(void)
{
	EDITOR_DATA *p_ed = NULL;
	char text[4096];
	int i;
	int ret;

	text[0] = '\0';

	printf("Testing #22 ...");

	for (i = 0; i < 200; i++)
	{
		strcat(text, "line\r\n");
	}

	p_ed = editor_data_load(text);
	check_true(p_ed != NULL, "#22 editor_data_load() for the cleared status row");

	if (p_ed == NULL)
	{
		printf("Completed testing #22: %d of %d checks passed\n", check_count - failed_count, check_count);

		return;
	}

	check_true(p_ed->display_line_total > screen_rows,
			   "#22 the document is taller than the screen so HOME moves the view");

	reset_keys();
	reset_screen_log();
	push_key(0);
	push_key(KEY_HOME);
	push_key(KEY_HOME);
	push_key(KEY_END);
	push_key(KEY_END);
	push_key(Ctrl('W'));

	ret = editor_display(p_ed);
	check_int(ret, Ctrl('W'), "#22 editor_display() returns the exit key");

	check_true(strstr(status_row_text(), "Ctrl-X") != NULL,
			   "#22 the hints are back after a key that cleared the status row");

	{
		const char *row = status_row_text();

		while (*row == ' ')
		{
			row++;
		}

		check_true(status_row_text()[0] == '[', "#22 column one itself is repainted, not skipped");
		check_true(strstr(row, "] 第") != NULL, "#22 and the fields stay adjacent after the clear");
	}
	check_true(strstr(status_row_text(), "\u7b2c") != NULL || strstr(status_row_text(), "\347\254\254") != NULL,
			   "#22 the row counter is present after the clears");

	editor_data_cleanup(p_ed);

	printf("Completed testing #22: %d of %d checks passed\n", check_count - failed_count, check_count);
}

// The position and line-counter fields grow a digit as the document gets longer, which shifts every
// column after them. That is where a partial repaint goes wrong if it trusts byte offsets, so the row
// has to stay contiguous through a growth and a shrink.
static void test_status_row_growth(void)
{
	EDITOR_DATA *p_ed = NULL;
	char text[2048];
	const char *row;
	int i;
	int ret;

	text[0] = '\0';

	printf("Testing #23 ...");

	for (i = 0; i < 12; i++)
	{
		strcat(text, "x\r\n");
	}

	p_ed = editor_data_load(text);
	check_true(p_ed != NULL, "#23 editor_data_load() for the growing status fields");

	if (p_ed == NULL)
	{
		printf("Completed testing #23: %d of %d checks passed\n", check_count - failed_count, check_count);

		return;
	}

	check_true(p_ed->display_line_total > 10, "#23 the document is long enough to grow the counter");

	reset_keys();
	reset_screen_log();
	push_key(0);
	push_key(KEY_END);
	push_key(KEY_HOME);
	push_key(KEY_END);
	push_key(Ctrl('W'));

	ret = editor_display(p_ed);
	check_int(ret, Ctrl('W'), "#23 editor_display() returns the exit key");

	row = status_row_text();
	while (*row == ' ')
	{
		row++;
	}

	check_true(row[0] == '[', "#23 the row still starts with the position bracket");
	check_true(strstr(row, "] 第") != NULL, "#23 the position bracket and the line counter stay adjacent");
	check_true(strncmp(row, "[插入]", 8) == 0, "#23 the mode field opens the row");
	check_true(status_row_ends_with("行"), "#23 the line counter closes the row");
	check_true(strstr(row, "| 退出[Ctrl-X]") != NULL, "#23 the exit hint survives the partial repaint");

	editor_data_cleanup(p_ed);

	printf("Completed testing #23: %d of %d checks passed\n", check_count - failed_count, check_count);
}

// Typing or KEY_DOWN on the second to last row scrolls the screen, which carries the status row away
// without any clear call. The row cache has to be dropped there, or the next repaint only writes the
// columns it thinks changed and leaves the scrolled-in bottom row half empty.
static void test_status_row_scroll(void)
{
	EDITOR_DATA *p_ed = NULL;
	char text[8192];
	const char *row;
	int i;
	int ret;

	text[0] = '\0';

	printf("Testing #24 ...");

	for (i = 0; i < screen_rows + 8; i++)
	{
		strcat(text, "line\r\n");
	}

	p_ed = editor_data_load(text);
	check_true(p_ed != NULL, "#24 editor_data_load() for the scrolling status row");

	if (p_ed == NULL)
	{
		printf("Completed testing #24: %d of %d checks passed\n", check_count - failed_count, check_count);

		return;
	}

	check_true(p_ed->display_line_total > screen_rows, "#24 the document is taller than the screen");

	reset_keys();
	reset_screen_log();
	push_key(0);

	// walking the caret down past the last text row is what makes the screen scroll
	for (i = 0; i < screen_rows; i++)
	{
		push_key(KEY_DOWN);
	}

	push_key('z');
	push_key(Ctrl('W'));

	ret = editor_display(p_ed);
	check_int(ret, Ctrl('W'), "#24 editor_display() returns the exit key");
	check_true(status_scroll_count > 0, "#24 the walk really scrolled the screen");

	row = status_row_text();
	while (*row == ' ')
	{
		row++;
	}

	check_true(status_row_text()[0] == '[', "#24 column one itself is there after scrolling");
	check_true(strstr(row, "] 第") != NULL, "#24 the position and the line counter stay adjacent");
	check_true(strncmp(row, "[插入]", 8) == 0, "#24 the mode field opens the row");
	check_true(status_row_ends_with("行"), "#24 the line counter closes the row");
	check_true(strncmp(&status_cells[screen_cols - 2][0], "行", 3) == 0 &&
			   status_cells[screen_cols - 1][0] == 0x01,
			   "#24 the line counter ends on the last column");
	check_true(strstr(row, "| 退出[Ctrl-X]") != NULL, "#24 the exit hint survived the scroll");

	editor_data_cleanup(p_ed);

	printf("Completed testing #24: %d of %d checks passed\n", check_count - failed_count, check_count);
}

// Keeping the status row out of the scroll region is what lets the cached-row path survive a
// scroll: with the switch off every line typed repaints the whole row, with it on the row is
// untouched by the scroll and only the changed tail goes out. The same key script is run both ways
// so the difference is measured rather than asserted in the abstract.
static void test_scroll_region_savings(void)
{
	char text[512];
	EDITOR_DATA *p_ed;
	unsigned long status_off = 0;
	unsigned long status_on = 0;
	int scroll_off = 0;
	int scroll_on = 0;
	int set_off = 0;
	int set_on = 0;
	int reset_on = 0;
	int ret;
	int i;

	printf("Testing #25 ...\n");

	memset(text, 0, sizeof(text));
	for (i = 0; i < 40; i++)
	{
		strcat(text, "xy\r\n");
	}

	p_ed = editor_data_load("");
	check_true(p_ed != NULL, "#25 editor_data_load() for the scroll region run");

	if (p_ed == NULL)
	{
		printf("Completed testing #25: %d of %d checks passed\n", check_count - failed_count, check_count);

		return;
	}

	BBS_editor_scroll_region = 0;
	reset_keys();
	reset_screen_log();
	push_keys(text);
	push_key(Ctrl('W'));
	ret = editor_display(p_ed);
	check_int(ret, Ctrl('W'), "#25 the plain run left the editor");
	status_off = status_out_bytes;
	scroll_off = status_scroll_count;
	set_off = region_set_count;

	editor_data_cleanup(p_ed);
	p_ed = editor_data_load("");

	BBS_editor_scroll_region = 1;
	reset_keys();
	reset_screen_log();
	push_keys(text);
	push_key(Ctrl('W'));
	ret = editor_display(p_ed);
	check_int(ret, Ctrl('W'), "#25 the region run left the editor");
	status_on = status_out_bytes;
	scroll_on = status_scroll_count;
	set_on = region_set_count;
	reset_on = region_reset_count;

	BBS_editor_scroll_region = 0;
	editor_data_cleanup(p_ed);

	check_true(scroll_off > 10, "#25 the plain run really scrolled");
	check_true(scroll_on > 10, "#25 the region run really scrolled as well");
	check_int(set_off, 0, "#25 the plain run sets no scroll region");
	check_int(set_on, 1, "#25 the region is set exactly once");
	check_int(reset_on, 1, "#25 the region is reset exactly once on the way out");
	check_true(status_off > status_on, "#25 the region cuts the status row traffic");
	/* The ratio was larger before the line-change break went away: without a break both modes
	   already paint only at drained input, so what the region still buys is the fewer row-24
	   operations, not a halved byte count. The byte-level win of painting is measured on the wire. */
	check_true(status_on < status_off, "#25 the region still writes fewer status row bytes");

	printf("Completed testing #25: %d of %d checks passed\n", check_count - failed_count, check_count);
}

// With the scroll region in place the status row is no longer erased by a scroll, so a draining
// paste needs no repaint of it at all. The point of this test is that the bytes go away while the
// row still ends up showing the same thing: the merged run must not be allowed to hide a stale
// head, because nothing repaints it as a safety net any more.

// A stored display line ends with its own newline, so each row paint used to put one more line feed
// on the scroll region's bottom row - and a line feed there scrolls the whole text area up by one.
// One repaint therefore shifted every row a line, and repeating the navigation piled it up.

static void test_region_bottom_no_scroll(void)
{
	char text[512];
	EDITOR_DATA *p_ed;
	int ret;
	int i;

	printf("Testing #26 ...\n");

	memset(text, 0, sizeof(text));
	for (i = 0; i < 60; i++)
	{
		strcat(text, "ab\r\n");
	}

	p_ed = editor_data_load(text);
	check_true(p_ed != NULL, "#26 editor_data_load() for the region bottom row");

	if (p_ed == NULL)
	{
		printf("Completed testing #26: %d of %d checks passed\n", check_count - failed_count, check_count);

		return;
	}

	BBS_editor_scroll_region = 1;
	reset_keys();
	reset_screen_log();
	push_keys("x\r\n");
	push_key(KEY_PGUP);
	push_key(KEY_PGUP);
	push_key(KEY_PGUP);
	push_key(Ctrl('W'));
	ret = editor_display(p_ed);
	BBS_editor_scroll_region = 0;

	check_int(ret, Ctrl('W'), "#26 editor_display() exits after the repeated PgUp");
	check_int(body_lf_at_region_bottom, 0, "#26 no row paint put a newline on the region bottom row");
	check_true(region_set_count == 1, "#26 the region was set once");
	check_true(region_reset_count == 1, "#26 the region was reset once");

	editor_data_cleanup(p_ed);

	printf("Completed testing #26: %d of %d checks passed\n", check_count - failed_count, check_count);
}

static void test_status_paint_merged(void)
{
	char text[512];
	char row_plain[SCREEN_COLS_MAX * 5 + 1];
	char row_merged[SCREEN_COLS_MAX * 5 + 1];
	EDITOR_DATA *p_ed;
	unsigned long bytes_plain = 0;
	unsigned long bytes_merged = 0;
	int paints_plain = 0;
	int paints_merged = 0;
	int region_calls_plain = 0;
	int ret;
	int i;

	printf("Testing #27 ...\n");

	memset(text, 0, sizeof(text));
	for (i = 0; i < 60; i++)
	{
		strcat(text, "ab\r\n");
	}

	p_ed = editor_data_load("");
	check_true(p_ed != NULL, "#27 editor_data_load() for the unmerged run");

	BBS_editor_scroll_region = 0;
	reset_keys();
	reset_screen_log();
	push_keys(text);
	push_key(0); // both runs end on a quiescent repaint, not on a draw during teardown
	push_key(Ctrl('W'));
	ret = editor_display(p_ed);
	check_int(ret, Ctrl('W'), "#27 the unmerged run exits on the exit key");
	bytes_plain = status_out_bytes;
	paints_plain = status_paint_count;
	region_calls_plain = clrregion_count;
	snprintf(row_plain, sizeof(row_plain), "%s", status_row_text());
	editor_data_cleanup(p_ed);

	p_ed = editor_data_load("");
	check_true(p_ed != NULL, "#27 editor_data_load() for the merged run");

	BBS_editor_scroll_region = 1;
	reset_keys();
	reset_screen_log();
	push_keys(text);
	push_key(0); // both runs end on a quiescent repaint, not on a draw during teardown
	push_key(Ctrl('W'));
	ret = editor_display(p_ed);
	check_int(ret, Ctrl('W'), "#27 the merged run exits on the exit key");
	bytes_merged = status_out_bytes;
	paints_merged = status_paint_count;
	snprintf(row_merged, sizeof(row_merged), "%s", status_row_text());
	BBS_editor_scroll_region = 0;
	editor_data_cleanup(p_ed);

	check_true(bytes_plain > 0, "#27 the unmerged run really wrote the status row");
	check_true(paints_plain > 20, "#27 the plain run paints the row many more times");

	check_true(bytes_merged > 0, "#27 the merged run still writes the row at least once");
	check_true(bytes_merged <= bytes_plain, "#27 merging does not write more status bytes than before");
	check_true(paints_merged <= 5, "#27 the merged run paints the row only a handful of times");
	check_true(paints_merged < paints_plain, "#27 fewer status paints than without the region");
	check_str(row_merged, row_plain, "#27 the row still shows the same thing after merging");

	// The tail clear is the part that must stay region-bounded: no call at all without the switch,
	// and with it none of the ranges may reach the status row. Both would be silent regressions in
	// the byte budget, and the second one would blank the hint line the whole feature exists to keep.
	check_true(region_calls_plain == 0, "#27 the unmerged run never calls the region clear");
	check_true(clrregion_count > 0, "#27 the merged run does clear a tail");
	check_true(clrregion_overrun == 0, "#27 no region clear reaches the status row");
	check_true(clrregion_rows * 2 < clrregion_count * (screen_rows - 1),
			   "#27 the average clear is well under half the text area");

	printf("Completed testing #27: %d of %d checks passed\n", check_count - failed_count, check_count);
}

// One keystroke at a time is how interactive typing arrives, especially over telnet where each key
// is its own segment. A burst of separately drained keys must not be treated as a bulk change: the
// page re-anchor (and with it a whole-page clear) belongs to rounds that actually moved a display
// line. Without that, every keystroke cleared and repainted the page.
static void test_single_key_no_page_clear(void)
{
	char text[512];
	EDITOR_DATA *p_ed;
	int i;

	printf("Testing #28 ...\n");

	memset(text, 0, sizeof(text));
	for (i = 0; i < 10; i++)
	{
		strcat(text, "hello\r\n");
	}

	p_ed = editor_data_load(text);
	check_true(p_ed != NULL, "#28 editor_data_load() for single key arrival");

	if (p_ed == NULL)
	{
		printf("Completed testing #28: %d of %d checks passed\n", check_count - failed_count, check_count);

		return;
	}

	BBS_editor_scroll_region = 1;
	reset_keys();
	reset_screen_log();
	push_key(KEY_END);
	for (i = 0; i < 20; i++)
	{
		push_key('z');
		push_key(KEY_NULL); // the key is handled alone, as a single typed character would be
	}
	push_key(Ctrl('W'));
	editor_display(p_ed);
	BBS_editor_scroll_region = 0;

	check_true(status_paint_count > 10, "#28 each drained key still updates the row");
	check_true(clrline_count <= 5, "#28 a single key does not clear the page");
	check_true(clrtoeol_count <= 60, "#28 a single key repaints its own row only");

	editor_data_cleanup(p_ed);

	printf("Completed testing #28: %d of %d checks passed\n", check_count - failed_count, check_count);
}

// The error stream of the tester is redirected onto stderr by main(), so a capture of stderr is a
// capture of log_error(). log_printf() flushes every line, which is what lets a test read the
// stream back while it runs instead of waiting for log_end().
static int log_lines_with(const char *path, const char *needle)
{
	char line[LINE_BUFFER_LEN + 2];
	FILE *fp;
	int count = 0;

	fp = fopen(path, "r");

	if (fp == NULL)
	{
		return -1;
	}

	while (fgets(line, sizeof(line), fp) != NULL)
	{
		if (strstr(line, needle) != NULL)
		{
			count++;
		}
	}

	fclose(fp);

	return count;
}

// Both cap reports share one clock keyed on whole seconds of clock time, so a test that has to be
// heard waits for the next second rather than for a fixed delay
static void wait_for_next_second(void)
{
	struct timespec nap;
	time_t now_tm;
	int i;

	nap.tv_sec = 0;
	nap.tv_nsec = 20 * 1000 * 1000;
	now_tm = time(NULL);

	for (i = 0; i < 60 && time(NULL) == now_tm; i++)
	{
		nanosleep(&nap, NULL);
	}
}

// editor_data_insert() has two walls at MAX_EDITOR_DATA_LINES: the one in front of the data line split
// answers -2 and names the limit it hit, the one inside the display line loop answers 0 and keeps the
// document but drops the tail of the re-wrapped line, so only its own report can show that a full
// document lost characters. It used to be log_debug, invisible in a release build, and both walls used to
// share one clock, which let whichever spoke first swallow the other.
static long refuse_cr_at_limit(void)
{
	EDITOR_DATA *p_ed;
	long line_total_saved;
	long display_line = 0;
	long offset = 1;
	long last_updated = 0;
	long ret;

	// The pool of the documents holds one EDITOR_DATA at a time, so a refusal of the first wall has
	// to be its own document: publishing the count is enough to stand at the edge, since the wall
	// returns before it touches any line
	p_ed = editor_data_load("abcd");

	if (p_ed == NULL)
	{
		return -1;
	}

	line_total_saved = p_ed->display_line_total;
	p_ed->display_line_total = MAX_EDITOR_DATA_LINES;
	ret = editor_data_insert(p_ed, &display_line, &offset, "\r", 1, &last_updated);
	p_ed->display_line_total = line_total_saved;
	editor_data_cleanup(p_ed);

	return ret;
}

// A model of 65535 breaks and a last display line of last_width columns, so the document is full and the
// caller's cursor is where it is told. Typed at the edge of the last line the keystroke needs a display
// line the model does not have (the second wall cuts the line and drops the tail) or one it has left to
// the over-length clamp (one column short, the clamp throws the byte away); away from the last line it
// loses nothing and the limit only has to keep its grid. Neither loss is re-enterable on the same
// document -- the keystroke leaves the last line one column short -- so every attempt gets a fresh model,
// which also releases the single EDITOR_DATA the pool hands out.
static long event_at_cap(long *p_ret, long display_line, long offset, long last_width, const char *p_str,
						 long str_len)
{
	static char text[MAX_EDITOR_DATA_LINES + (int)SCREEN_COLS + 2];
	EDITOR_DATA *p_ed;
	long last_updated = 0;
	long len_after = -1;
	long i;

	for (i = 0; i < MAX_EDITOR_DATA_LINES - 1; i++)
	{
		text[i] = '\n';
	}

	fill_chars(text + MAX_EDITOR_DATA_LINES - 1, (size_t)last_width, 'x');
	text[MAX_EDITOR_DATA_LINES - 1 + last_width] = '\0';

	p_ed = editor_data_load(text);

	if (p_ed == NULL)
	{
		*p_ret = -1;

		return -1;
	}

	*p_ret = editor_data_insert(p_ed, &display_line, &offset, p_str, (int)str_len, &last_updated);
	len_after = dl_len(p_ed, MAX_EDITOR_DATA_LINES - 1);
	editor_data_cleanup(p_ed);

	return len_after;
}

static long keystroke_at_cap(long *p_ret, long display_line, long offset, long last_width, char ch)
{
	return event_at_cap(p_ret, display_line, offset, last_width, &ch, 1);
}

// Count how many bytes of a display line are `ch`, which says what a wall kept without trusting the bytes
// past the line's own length: a display line that continues into the next one is not NUL-terminated at
// display_line_lengths[i], so a text read of it runs on.
static long dl_count(const EDITOR_DATA *p_ed, long i, char ch)
{
	const char *p = dl_ptr(p_ed, i);
	long len = dl_len(p_ed, i);
	long count = 0;
	long k;

	if (p == NULL || len < 0)
	{
		return -1;
	}

	for (k = 0; k < len; k++)
	{
		if (p[k] == ch)
		{
			count++;
		}
	}

	return count;
}

// A document that sits exactly on MAX_EDITOR_DATA_LINES with one row carrying row_text and every other line
// empty. The text goes in front of the break that ends its line, so the row is mid-document and the lines
// below it stay where they are. A row of SCREEN_COLS characters costs two display lines, its own text and
// the break that ends it, so the loaded document is one line longer than the cap and the tail is cut back
// to MAX_EDITOR_DATA_LINES: the last line of the model is empty and every row up to it is a line of its own.
// The pool holds one EDITOR_DATA at a time, so the caller cleans up before loading the next one.
static EDITOR_DATA *load_cap_document(long row_line, const char *row_text)
{
	static char text[MAX_EDITOR_DATA_LINES + MAX_EDITOR_DATA_LINE_LENGTH + 2];
	size_t row_len = strlen(row_text);
	char *p = text;
	long i;

	if (row_line < 0 || row_line >= MAX_EDITOR_DATA_LINES - 1 || row_len >= MAX_EDITOR_DATA_LINE_LENGTH
		|| MAX_EDITOR_DATA_LINES - 1 + (long)row_len >= (long)sizeof(text))
	{
		return NULL;
	}

	for (i = 0; i < MAX_EDITOR_DATA_LINES - 1; i++)
	{
		if (i == row_line)
		{
			memcpy(p, row_text, row_len);
			p += row_len;
		}

		*p++ = '\n';
	}

	*p = '\0';

	return editor_data_load(text);
}

// The same cap built the other way round: `tail_rows` rows of row_text at the very end of the document, the
// last of them with no break after it. load_cap_document() ends its text with a break, so a row wide enough
// to need a line of its own pushes the load past the cap and the tail is cut back to an empty last line --
// which is what a pasted document is NOT. Here every row above the tail is a lone break costing one display
// line each, so the model holds exactly MAX_EDITOR_DATA_LINES and its last line is a row the clamp has to cut.
static EDITOR_DATA *load_cap_tail(long tail_rows, const char *row_text)
{
	static char text[MAX_EDITOR_DATA_LINES + MAX_EDITOR_DATA_LINE_LENGTH + 2];
	size_t row_len = strlen(row_text);
	char *p = text;
	long i;

	if (tail_rows < 1 || tail_rows > MAX_EDITOR_DATA_LINES - 1
		|| MAX_EDITOR_DATA_LINES - tail_rows + tail_rows * ((long)row_len + 1) > (long)sizeof(text))
	{
		return NULL;
	}

	for (i = 0; i < MAX_EDITOR_DATA_LINES - tail_rows; i++)
	{
		*p++ = '\n';
	}

	for (i = 0; i < tail_rows; i++)
	{
		memcpy(p, row_text, row_len);
		p += row_len;

		if (i + 1 < tail_rows)
		{
			*p++ = '\n';
		}
	}

	*p = '\0';

	return editor_data_load(text);
}

static void test_line_limit_logging(void)
{
	const char *capture_file = "~test_editor_limit.log";
	const char *needle_split = "Split line error";
	char needle_trunc[160];
	long burst_len = -1;
	long i;
	long ret;
	time_t second_of_pair = 0;
	int stderr_saved = -1;
	int capture_fd = -1;
	int trunc_before = 0;
	int split_before = 0;
	int refused_count = 0;
	int burst_count = 0;

	printf("Testing #29 ...\n");

	unlink(capture_file);
	capture_fd = open(capture_file, O_RDWR | O_CREAT | O_TRUNC, 0600);

	if (capture_fd < 0)
	{
		printf("SKIP: open(%s) error (%d)\n", capture_file, errno);
		printf("Completed testing #29: %d of %d checks passed\n", check_count - failed_count, check_count);

		return;
	}

	// main() put the error log on stderr, so moving stderr onto the capture file moves the error log
	// with it, and log_printf() flushes every line, so nothing has to be closed to read it back
	stderr_saved = dup(STDERR_FILENO);

	if (stderr_saved < 0 || dup2(capture_fd, STDERR_FILENO) < 0)
	{
		printf("SKIP: dup2(%s) error (%d)\n", capture_file, errno);
		close(capture_fd);
		unlink(capture_file);
		printf("Completed testing #29: %d of %d checks passed\n", check_count - failed_count, check_count);

		return;
	}

	log_error_redir(STDERR_FILENO);

	snprintf(needle_trunc, sizeof(needle_trunc),
			 "Insert truncated at limit, display_line_total(%ld) of %d drops 1 of 2 split lines at display_line(%ld)",
			 (long)MAX_EDITOR_DATA_LINES, (int)MAX_EDITOR_DATA_LINES, (long)MAX_EDITOR_DATA_LINES - 1);

	// Anything an earlier test reported belongs to a second before this one now that the clock has
	// advanced, so the keystroke below is the only one that can be counted. Without the wait, the
	// truncation of the last-line reserve test shares the second with it, which is what the plain run does.
	wait_for_next_second();
	second_of_pair = time(NULL);
	ret = refuse_cr_at_limit();
	check_int(ret, -2, "#29 a CR at the line limit is refused");
	check_int(log_lines_with(capture_file, needle_split), 1,
			  "#29 the refusal branch names the limit it hit at error level");

	burst_len = keystroke_at_cap(&ret, MAX_EDITOR_DATA_LINES - 1, SCREEN_COLS, SCREEN_COLS, 'y');
	check_int((long)time(NULL), (long)second_of_pair,
			  "#29 the refusal and the truncation fell in the same second worth comparing");
	check_int(ret, 0, "#29 a keystroke past the second wall is answered with 0");
	check_int(burst_len, (int)SCREEN_COLS - 1, "#29 the keystroke costs the document its last column");

	// 81 characters over an 80 column screen are two split lines and the second one has nowhere to
	// go, so the report names the tail it dropped instead of only saying the model is full
	check_int(log_lines_with(capture_file, needle_trunc), 1, "#29 the second wall reports the dropped tail at error level");

	// the two cap events do not share a clock, so neither one is the line a paste at the limit never sees
	check_int(log_lines_with(capture_file, needle_split), 1,
			  "#29 the refusal report survives a truncation in the same second");

	// one line a second for the refusal as well, because every following byte of a paste meets this wall too
	wait_for_next_second();
	split_before = log_lines_with(capture_file, needle_split);

	for (i = 0; i < 12; i++)
	{
		if (refuse_cr_at_limit() == -2)
		{
			refused_count++;
		}
	}

	check_int(refused_count, 12, "#29 every refusal of the burst hit the same wall");
	check_true(log_lines_with(capture_file, needle_split) - split_before <= 1,
			   "#29 the refusal clock holds it to one line a second");

	// Each attempt brings its own full model, so one line a second here is the clock and not the fact
	// that a cut document cannot be cut again
	wait_for_next_second();
	trunc_before = log_lines_with(capture_file, needle_trunc);

	for (i = 0; i < 12; i++)
	{
		if (keystroke_at_cap(&ret, MAX_EDITOR_DATA_LINES - 1, SCREEN_COLS, SCREEN_COLS, 'y')
			== (int)SCREEN_COLS - 1 && ret == 0)
		{
			burst_count++;
		}
	}

	check_int(burst_count, 12, "#29 every truncation of the burst met the wall");
	check_true(log_lines_with(capture_file, needle_trunc) - trunc_before <= 1,
			   "#29 the clock holds the truncation reports to one line a second");

	dup2(stderr_saved, STDERR_FILENO);
	log_error_redir(STDERR_FILENO);
	close(stderr_saved);
	close(capture_fd);
	unlink(capture_file);

	printf("Completed testing #29: %d of %d checks passed\n", check_count - failed_count, check_count);
}

// The over-length clamp throws away the byte it just accepted, and nothing said so. It has its own clock
// because it is a third event: a keystroke at the screen edge loses a column to the clamp without ever
// asking for a display line, and the keystroke the second wall cuts in half loses one to both. One clock
// for two events is how the quieter of them went unheard, so these checks pin that a single keystroke can
// report twice -- and that a document sitting at the limit without losing a character reports nothing.
static void test_clamp_logging(void)
{
	const char *capture_file = "~test_editor_limit.log";
	const char *needle_clamp_any = "Last line clamped at limit";
	char needle_clamp[200];
	char needle_clamp_cjk[200];
	char needle_trunc[160];
	long last_len = -1;
	long clamp_before = 0;
	long trunc_before = 0;
	long i;
	long ret;
	int stderr_saved = -1;
	int capture_fd = -1;
	int burst_count = 0;

	printf("Testing #30 ...\n");

	unlink(capture_file);
	capture_fd = open(capture_file, O_RDWR | O_CREAT | O_TRUNC, 0600);

	if (capture_fd < 0)
	{
		printf("SKIP: open(%s) error (%d)\n", capture_file, errno);
		printf("Completed testing #30: %d of %d checks passed\n", check_count - failed_count, check_count);

		return;
	}

	stderr_saved = dup(STDERR_FILENO);

	if (stderr_saved < 0 || dup2(capture_fd, STDERR_FILENO) < 0)
	{
		printf("SKIP: dup2(%s) error (%d)\n", capture_file, errno);
		close(capture_fd);
		unlink(capture_file);
		printf("Completed testing #30: %d of %d checks passed\n", check_count - failed_count, check_count);

		return;
	}

	log_error_redir(STDERR_FILENO);

	snprintf(needle_clamp, sizeof(needle_clamp),
			 "Last line clamped at limit, display_line_total(%ld) of %d cut display_line(%ld) to %d"
			 " columns, 1 bytes dropped (bound %d columns)",
			 (long)MAX_EDITOR_DATA_LINES, (int)MAX_EDITOR_DATA_LINES, (long)MAX_EDITOR_DATA_LINES - 1,
			 (int)SCREEN_COLS - 1, (int)SCREEN_COLS - 1);
	snprintf(needle_trunc, sizeof(needle_trunc),
			 "Insert truncated at limit, display_line_total(%ld) of %d drops 1 of 2 split lines at display_line(%ld)",
			 (long)MAX_EDITOR_DATA_LINES, (int)MAX_EDITOR_DATA_LINES, (long)MAX_EDITOR_DATA_LINES - 1);
	snprintf(needle_clamp_cjk, sizeof(needle_clamp_cjk),
			 "Last line clamped at limit, display_line_total(%ld) of %d cut display_line(%ld) to %d"
			 " columns, %d bytes dropped (bound %d columns)",
			 (long)MAX_EDITOR_DATA_LINES, (int)MAX_EDITOR_DATA_LINES, (long)MAX_EDITOR_DATA_LINES - 1,
			 (int)SCREEN_COLS - 2, 3, (int)SCREEN_COLS - 1);

	wait_for_next_second();
	last_len = keystroke_at_cap(&ret, MAX_EDITOR_DATA_LINES - 1, SCREEN_COLS - 1, SCREEN_COLS - 1, 'z');
	check_int(ret, 0, "#30 a clamped keystroke is answered with 0");
	check_int(last_len, (int)SCREEN_COLS - 1, "#30 the clamp puts the last line back one column short");
	check_int(log_lines_with(capture_file, needle_clamp), 1, "#30 the clamp reports the byte it threw away");
	check_int(log_lines_with(capture_file, needle_clamp_any), 1,
			  "#30 the clamp names itself once for the one loss");
	check_int(log_lines_with(capture_file, needle_trunc), 0,
			  "#30 a keystroke whose line still fits the screen leaves the second wall out");

	// the keystroke the second wall cuts in half loses its last column to the clamp too, and the two
	// reports both appear because the events do not share a clock
	wait_for_next_second();
	clamp_before = log_lines_with(capture_file, needle_clamp_any);
	trunc_before = log_lines_with(capture_file, needle_trunc);
	keystroke_at_cap(&ret, MAX_EDITOR_DATA_LINES - 1, SCREEN_COLS, SCREEN_COLS, 'y');
	check_int(log_lines_with(capture_file, needle_trunc) - trunc_before, 1,
			  "#30 the second wall still reports its own tail");
	check_int(log_lines_with(capture_file, needle_clamp_any) - clamp_before, 1,
			  "#30 the clamp reports its byte from the same keystroke and the same second");

	// a document at the limit that loses no character is not an event worth a line
	wait_for_next_second();
	clamp_before = log_lines_with(capture_file, needle_clamp_any);
	trunc_before = log_lines_with(capture_file, needle_trunc);
	last_len = keystroke_at_cap(&ret, MAX_EDITOR_DATA_LINES - 1, 0, (long)SCREEN_COLS / 2, 'w');
	check_int(ret, 0, "#30 an insert away from the screen edge is answered with 0");
	check_int(last_len, (int)SCREEN_COLS / 2 + 1, "#30 the insert away from the screen edge is kept");
	check_int(log_lines_with(capture_file, needle_clamp_any) - clamp_before, 0,
			  "#30 the clamp says nothing when it had nothing to drop");
	check_int(log_lines_with(capture_file, needle_trunc) - trunc_before, 0,
			  "#30 the second wall says nothing when the line needs no new display line");

	// the other order in one second: the quieter event goes first, so it cannot be the one left standing
	wait_for_next_second();
	clamp_before = log_lines_with(capture_file, needle_clamp_any);
	trunc_before = log_lines_with(capture_file, needle_trunc);
	keystroke_at_cap(&ret, MAX_EDITOR_DATA_LINES - 1, SCREEN_COLS - 1, SCREEN_COLS - 1, 'z');
	keystroke_at_cap(&ret, MAX_EDITOR_DATA_LINES - 1, SCREEN_COLS, SCREEN_COLS, 'y');
	check_int(log_lines_with(capture_file, needle_clamp_any) - clamp_before, 1,
			  "#30 the clamp report survives the same second as the truncation report");
	check_int(log_lines_with(capture_file, needle_trunc) - trunc_before, 1,
			  "#30 the truncation report survives the same second as the clamp report");

	// one line a second for the clamp on its own
	clamp_before = log_lines_with(capture_file, needle_clamp_any);

	for (i = 0; i < 12; i++)
	{
		if (keystroke_at_cap(&ret, MAX_EDITOR_DATA_LINES - 1, SCREEN_COLS - 1, SCREEN_COLS - 1, 'z')
			== (int)SCREEN_COLS - 1 && ret == 0)
		{
			burst_count++;
		}
	}

	check_int(burst_count, 12, "#30 every clamp of the burst lost its byte");
	check_true(log_lines_with(capture_file, needle_clamp_any) - clamp_before <= 1,
			   "#30 the clamp clock holds it to one line a second");

	// The live shape, where the two column numbers in the message differ: a full width character cannot
	// start at the bound, so the line stops one column short of it and the whole character is the loss.
	// Every event above is single width, so kept columns equals the bound there and only this one tells a
	// message that reports the kept width apart from one that repeats the bound.
	wait_for_next_second();
	last_len = event_at_cap(&ret, MAX_EDITOR_DATA_LINES - 1, (long)SCREEN_COLS - 2, (long)SCREEN_COLS - 2,
							"车", 3);
	check_int(ret, 0, "#30 a double width keystroke at the cap is answered with 0");
	check_int(last_len, (int)SCREEN_COLS - 2, "#30 the double width character is the part that does not fit");
	check_int(log_lines_with(capture_file, needle_clamp_cjk), 1,
			  "#30 the clamp reports the columns it kept and the bytes it dropped");

	dup2(stderr_saved, STDERR_FILENO);
	log_error_redir(STDERR_FILENO);
	close(stderr_saved);
	close(capture_fd);
	unlink(capture_file);

	printf("Completed testing #30: %d of %d checks passed\n", check_count - failed_count, check_count);
}

// The cap is a property of the document, not of its last line. Both walls are reached from an upper row too:
// the second one cuts a row that needs a display line the full document does not have, and the first one
// answers every CR, wherever in the row it is typed, because the split guard fires on the character rather
// than on the length. #29 and #30 drive their events at display_line == MAX-1, which is also where the
// over-length clamp lives, so neither of those facts was on record.
static void test_cap_above_last_line(void)
{
	const char *capture_file = "~test_editor_cap.log";
	const char *needle_split = "Split line error";
	const char *needle_clamp = "Last line clamped at limit";
	char needle_trunc[170];
	static char snap_before[JOIN_BUF_LEN];
	char wide_row[SCREEN_COLS + 1];
	char full_row[SCREEN_COLS];
	char short_row[SCREEN_COLS];
	EDITOR_DATA *p_ed;
	long row_line = 100;
	long last_updated = 0;
	long display_line;
	long offset;
	long ret;
	int stderr_saved = -1;
	int capture_fd = -1;
	int split_before = 0;
	int trunc_before = 0;
	int clamp_before = 0;

	printf("Testing #31 ...\n");

	unlink(capture_file);
	capture_fd = open(capture_file, O_RDWR | O_CREAT | O_TRUNC, 0600);

	if (capture_fd < 0)
	{
		printf("SKIP: open(%s) error (%d)\n", capture_file, errno);
		printf("Completed testing #31: %d of %d checks passed\n", check_count - failed_count, check_count);

		return;
	}

	stderr_saved = dup(STDERR_FILENO);

	if (stderr_saved < 0 || dup2(capture_fd, STDERR_FILENO) < 0)
	{
		printf("SKIP: dup2(%s) error (%d)\n", capture_file, errno);
		close(capture_fd);
		unlink(capture_file);
		printf("Completed testing #31: %d of %d checks passed\n", check_count - failed_count, check_count);

		return;
	}

	log_error_redir(STDERR_FILENO);

	fill_chars(wide_row, (size_t)SCREEN_COLS, 'x');
	fill_chars(full_row, (size_t)SCREEN_COLS - 1, 'x');
	fill_chars(short_row, (size_t)SCREEN_COLS - 2, 'x');

	snprintf(needle_trunc, sizeof(needle_trunc),
			 "Insert truncated at limit, display_line_total(%ld) of %d drops 1 of 2 split lines at display_line(%ld)",
			 (long)MAX_EDITOR_DATA_LINES, (int)MAX_EDITOR_DATA_LINES, row_line);

	wait_for_next_second();

	// Phase A: a row of SCREEN_COLS characters spends its whole display line on the text and hands its own break
	// to the line below, so a character typed after the last column has somewhere to go a hundred rows above the
	// end of the document. Nothing has to grow, so neither wall speaks and the keystroke is kept.
	trunc_before = log_lines_with(capture_file, needle_trunc);
	p_ed = load_cap_document(row_line, wide_row);
	check_true(p_ed != NULL, "#31 a full document with an upper wide row loads");

	if (p_ed != NULL)
	{
		check_int(dl_len(p_ed, row_line), SCREEN_COLS, "#31 A the wide row fills its display line");
		check_int(dl_len(p_ed, row_line + 1), 1, "#31 A the break of that row owns the display line below");

		display_line = row_line;
		offset = SCREEN_COLS;
		ret = editor_data_insert(p_ed, &display_line, &offset, "y", 1, &last_updated);
		check_int(ret, 0, "#31 A the character above the last line is accepted");
		check_int(dl_len(p_ed, row_line), SCREEN_COLS, "#31 A the row keeps the columns it had");
		check_int(dl_count(p_ed, row_line, 'y'), 0, "#31 A the character does not push into the row");
		check_int(dl_len(p_ed, row_line + 1), 2, "#31 A the break line takes the character in front of its break");
		check_int(dl_count(p_ed, row_line + 1, 'y'), 1, "#31 A the character is kept in the document");
		check_int(dl_total(p_ed), MAX_EDITOR_DATA_LINES, "#31 A the document stays on the cap");
		check_int(log_lines_with(capture_file, needle_trunc) - trunc_before, 0,
				  "#31 A an edit landing on an existing display line is not the second wall");
		check_int(display_line, row_line + 1, "#31 A the caller is told the cursor moved onto the break line");
		check_int(offset, 1, "#31 A and one column past the character it typed there");
		check_model(p_ed, "A full document with one character moved onto a break line");
		editor_data_cleanup(p_ed);
	}

	// Phase B: one character short of that, the row carries its break inside its own display line, so the typed
	// character makes it need a line the full document does not have anywhere. The second wall answers with a
	// success, re-terminates the row at the bound and drops the tail: the character is gone and the report at
	// :647 is the only trace of it, naming the row it cut rather than the last line of the document.
	trunc_before = log_lines_with(capture_file, needle_trunc);
	clamp_before = log_lines_with(capture_file, needle_clamp);
	p_ed = load_cap_document(row_line, full_row);
	check_true(p_ed != NULL, "#31 a full document with an upper full row loads");

	if (p_ed != NULL)
	{
		check_int(dl_len(p_ed, row_line), SCREEN_COLS, "#31 B the row and its break share one display line");
		check_int(dl_count(p_ed, row_line, 'x'), SCREEN_COLS - 1, "#31 B the last column of that line is the break");
		strcpy(snap_before, save_joined(p_ed, "#31 B the document before the cut"));

		display_line = row_line;
		offset = SCREEN_COLS - 1;
		ret = editor_data_insert(p_ed, &display_line, &offset, "y", 1, &last_updated);
		check_int(ret, 0, "#31 B the second wall is a success the caller cannot see");
		check_int(dl_len(p_ed, row_line), SCREEN_COLS, "#31 B the cut row keeps the width it had");
		check_int(dl_count(p_ed, row_line, 'x'), SCREEN_COLS - 1, "#31 B the cut row keeps the text it had");
		check_int(dl_count(p_ed, row_line, 'y'), 0, "#31 B the typed character is the one that was dropped");
		check_int(dl_len(p_ed, row_line + 1), 1, "#31 B the row below the cut is untouched");
		check_int(dl_count(p_ed, row_line + 1, 'y'), 0, "#31 B nothing of the drop moved down either");
		check_int(dl_total(p_ed), MAX_EDITOR_DATA_LINES, "#31 B the document stays on the cap");
		check_str(save_joined(p_ed, "#31 B the document after the cut"), snap_before,
				  "#31 B the drop leaves the document byte for byte what the load produced");
		check_int(log_lines_with(capture_file, needle_trunc) - trunc_before, 1,
				  "#31 B the second wall names the row it cut above the last line");
		check_int(log_lines_with(capture_file, needle_clamp) - clamp_before, 0,
				  "#31 B the clamp stays out of a cut that is not the last line's");
		check_int(display_line, row_line, "#31 B the cursor of the cut row cannot follow the drop");
		check_int(offset, SCREEN_COLS - 1, "#31 B it is pulled back onto the break that closes the row");
		check_model(p_ed, "B full document with one row cut mid-way");
		editor_data_cleanup(p_ed);
	}

	// Phase C: the same keystroke with a column to spare reaches neither wall, so what B lost is the missing
	// display line and not merely an edit above the last row.
	trunc_before = log_lines_with(capture_file, needle_trunc);
	p_ed = load_cap_document(row_line, short_row);
	check_true(p_ed != NULL, "#31 a full document with an upper short row loads");

	if (p_ed != NULL)
	{
		check_int(dl_len(p_ed, row_line), SCREEN_COLS - 1, "#31 C the short row leaves a column free");

		display_line = row_line;
		offset = SCREEN_COLS - 2;
		ret = editor_data_insert(p_ed, &display_line, &offset, "y", 1, &last_updated);
		check_int(ret, 0, "#31 C the character with room to spare is accepted");
		check_int(dl_len(p_ed, row_line), SCREEN_COLS, "#31 C the row grows into the free column");
		check_int(dl_count(p_ed, row_line, 'x'), SCREEN_COLS - 2, "#31 C the row keeps the text it had");
		check_int(dl_count(p_ed, row_line, 'y'), 1, "#31 C the character stays where it was typed");
		check_int(dl_len(p_ed, row_line + 1), 1, "#31 C the row below the edit is untouched");
		check_int(dl_total(p_ed), MAX_EDITOR_DATA_LINES, "#31 C the document stays on the cap");
		check_int(log_lines_with(capture_file, needle_trunc) - trunc_before, 0,
				  "#31 C the second wall stays quiet when the row has room for the character");
		check_int(display_line, row_line, "#31 C the cursor of a row with room stays on its row");
		check_int(offset, SCREEN_COLS - 1, "#31 C and one column past the character it typed");
		check_model(p_ed, "C full document with one row grown inside its grid");
		editor_data_cleanup(p_ed);
	}

	// Both ends of the same row, each in its own second so each one has to speak for itself: the guard
	// branches on the CR, so the refusal is the answer at offset 0 and at the row's end alike, and it
	// returns before the document or the caller's cursor is written to.
	p_ed = load_cap_document(row_line, wide_row);
	check_true(p_ed != NULL, "#31 a full document for the refusal pair loads");

	if (p_ed != NULL)
	{
		// save_joined() is sized for the whole document pool, so the text of a full document fits the snapshot
		strcpy(snap_before, save_joined(p_ed, "#31 the document before the refusals"));

		wait_for_next_second();
		split_before = log_lines_with(capture_file, needle_split);
		display_line = row_line;
		offset = 0;
		ret = editor_data_insert(p_ed, &display_line, &offset, "\r", 1, &last_updated);
		check_int(ret, -2, "#31 a CR at the head of a row in a full document is refused");
		check_int(display_line, row_line, "#31 the refusal leaves the caller's display line where it was");
		check_int(offset, 0, "#31 the refusal leaves the caller's offset where it was");
		check_str(save_joined(p_ed, "#31 the document after the head refusal"), snap_before,
				  "#31 the refusal from the head of the row changes no byte");

		wait_for_next_second();
		display_line = row_line;
		offset = dl_len(p_ed, row_line);
		ret = editor_data_insert(p_ed, &display_line, &offset, "\r", 1, &last_updated);
		check_int(ret, -2, "#31 the same CR at the tail of the row meets the same wall");
		check_str(save_joined(p_ed, "#31 the document after the tail refusal"), snap_before,
				  "#31 the refusal from the tail of the row changes no byte either");
		check_int(log_lines_with(capture_file, needle_split) - split_before, 2,
				  "#31 each position reported once in its own second");
		check_model(p_ed, "a full document that refused two newlines");
		editor_data_cleanup(p_ed);
	}

	dup2(stderr_saved, STDERR_FILENO);
	log_error_redir(STDERR_FILENO);
	close(stderr_saved);
	close(capture_fd);
	unlink(capture_file);

	printf("Completed testing #31: %d of %d checks passed\n", check_count - failed_count, check_count);
}

// editor_display() deletes before it inserts when the user is in 替换 mode (KEY_INS flips it), so a CR that
// the first wall then refuses has already taken the character under the cursor with it. The same keystroke
// in insert mode, which is what the editor opens in, loses nothing. These two halves are pinned together so
// the difference cannot be reduced to one of them by an accident of the harness.
static void test_overwrite_enter_at_cap(void)
{
	const char *capture_file = "~test_editor_cap.log";
	const char *needle_split = "Split line error";
	EDITOR_DATA *p_ed;
	long ret;
	int stderr_saved = -1;
	int capture_fd = -1;
	int split_before = 0;

	printf("Testing #32 ...\n");

	unlink(capture_file);
	capture_fd = open(capture_file, O_RDWR | O_CREAT | O_TRUNC, 0600);

	if (capture_fd < 0)
	{
		printf("SKIP: open(%s) error (%d)\n", capture_file, errno);
		printf("Completed testing #32: %d of %d checks passed\n", check_count - failed_count, check_count);

		return;
	}

	stderr_saved = dup(STDERR_FILENO);

	if (stderr_saved < 0 || dup2(capture_fd, STDERR_FILENO) < 0)
	{
		printf("SKIP: dup2(%s) error (%d)\n", capture_file, errno);
		close(capture_fd);
		unlink(capture_file);
		printf("Completed testing #32: %d of %d checks passed\n", check_count - failed_count, check_count);

		return;
	}

	log_error_redir(STDERR_FILENO);

	wait_for_next_second();
	split_before = log_lines_with(capture_file, needle_split);

	// insert mode: the Enter is refused and the row is what it was
	p_ed = load_cap_document(0, "ab");
	check_true(p_ed != NULL, "#32 a full document whose first row has text loads");

	if (p_ed != NULL)
	{
		reset_keys();
		push_key(CR);
		push_key(Ctrl('W'));
		ret = editor_display(p_ed);
		check_int(ret, Ctrl('W'), "#32 editor_display() on an insert-mode Enter at the cap");
		check_str(dl_text(p_ed, 0), "ab\n", "#32 the insert-mode Enter leaves the row alone");
		check_int(log_lines_with(capture_file, needle_split) - split_before, 1,
				  "#32 the insert-mode refusal reports the limit it hit");
		check_model(p_ed, "a full document that refused an insert-mode Enter");
		editor_data_cleanup(p_ed);
	}

	// 替换 mode: the character under the cursor goes first and the split it was meant to make never arrives
	wait_for_next_second();
	split_before = log_lines_with(capture_file, needle_split);
	p_ed = load_cap_document(0, "ab");
	check_true(p_ed != NULL, "#32 the document for the overwrite Enter loads");

	if (p_ed != NULL)
	{
		reset_keys();
		push_key(KEY_INS);
		push_key(CR);
		push_key(Ctrl('W'));
		ret = editor_display(p_ed);
		check_int(ret, Ctrl('W'), "#32 editor_display() on an overwrite-mode Enter at the cap");
		check_str(dl_text(p_ed, 0), "b\n", "#32 the overwrite Enter loses the character under the cursor");
		check_int(dl_total(p_ed), MAX_EDITOR_DATA_LINES, "#32 the lost character does not shorten the document");
		check_int(log_lines_with(capture_file, needle_split) - split_before, 1,
				  "#32 the overwrite refusal reports the same wall and nothing about the character");
		check_model(p_ed, "a full document that refused an overwrite Enter");
		editor_data_cleanup(p_ed);
	}

	dup2(stderr_saved, STDERR_FILENO);
	log_error_redir(STDERR_FILENO);
	close(stderr_saved);
	close(capture_fd);
	unlink(capture_file);

	printf("Completed testing #32: %d of %d checks passed\n", check_count - failed_count, check_count);
}

// Which of the two walls a lost character reports says where the caret was, and only that: the over-length
// clamp names display_line_total - 1 whatever the caller asked about, while the truncation branch can only
// name the row the insert edited, because the allocation branch that could name another row returns at :537
// once the document is full. So a burst typed on the last line has to speak the clamp and never the
// truncation, and the same burst two rows higher -- where every row of a pasted document is a full one, which
// is the shape of a live ":647 at display_line(65533)" -- has to speak the truncation naming that row.
// The status bar confirms the placement once the burst settles, but not during it: editor_draw_status() has
// one call site (:1811), behind the repaint gate at :1800, and a keystroke that stays on its own line never
// opens that gate. That is why these phases read the reports rather than the bar mid-burst.
static void test_cap_burst_names_the_caret_row(void)
{
	const char *capture_file = "~test_editor_cap.log";
	const char *needle_split = "Split line error";
	const char *needle_clamp = "Last line clamped at limit";
	const char *needle_wall2 = "Insert truncated at limit";
	char needle_trunc[170];
	char tail_row[SCREEN_COLS];
	EDITOR_DATA *p_ed;
	long last_row = (long)MAX_EDITOR_DATA_LINES - 1;
	long row_up = (long)MAX_EDITOR_DATA_LINES - 3;
	long ret;
	int stderr_saved = -1;
	int capture_fd = -1;
	int clamp_before = 0;
	int trunc_before = 0;
	int split_before = 0;
	int i;

	printf("Testing #33 ...\n");

	unlink(capture_file);
	capture_fd = open(capture_file, O_RDWR | O_CREAT | O_TRUNC, 0600);

	if (capture_fd < 0)
	{
		printf("SKIP: open(%s) error (%d)\n", capture_file, errno);
		printf("Completed testing #33: %d of %d checks passed\n", check_count - failed_count, check_count);

		return;
	}

	stderr_saved = dup(STDERR_FILENO);

	if (stderr_saved < 0 || dup2(capture_fd, STDERR_FILENO) < 0)
	{
		printf("SKIP: dup2(%s) error (%d)\n", capture_file, errno);
		close(capture_fd);
		unlink(capture_file);
		printf("Completed testing #33: %d of %d checks passed\n", check_count - failed_count, check_count);

		return;
	}

	log_error_redir(STDERR_FILENO);

	fill_chars(tail_row, (size_t)SCREEN_COLS - 1, 'x');

	snprintf(needle_trunc, sizeof(needle_trunc),
			 "Insert truncated at limit, display_line_total(%ld) of %d drops 1 of 2 split lines at display_line(%ld)",
			 (long)MAX_EDITOR_DATA_LINES, (int)MAX_EDITOR_DATA_LINES, row_up);

	// Phase A: KEY_END puts the caret one column past the last row, which is the only row of the document that
	// has no break to give away. Every keystroke there makes that row one column too wide, so the clamp cuts it
	// back and the typed character is gone -- and because the row never needs a display line of its own, the
	// truncation branch is silent. Twelve keystrokes on one line, so twelve characters lost to one report.
	wait_for_next_second();
	clamp_before = log_lines_with(capture_file, needle_clamp);
	trunc_before = log_lines_with(capture_file, needle_wall2);
	split_before = log_lines_with(capture_file, needle_split);
	p_ed = load_cap_tail(4, tail_row);
	check_true(p_ed != NULL, "#33 a cap document with a full-width tail loads");

	if (p_ed != NULL)
	{
		check_int(dl_total(p_ed), MAX_EDITOR_DATA_LINES, "#33 the tail document sits exactly on the cap");
		check_int(dl_len(p_ed, last_row), SCREEN_COLS - 1, "#33 its last row is one column short of a line");

		reset_keys();
		reset_screen_log();
		push_key(KEY_END);

		for (i = 0; i < 12; i++)
		{
			push_key('a');
		}

		push_key(Ctrl('W'));
		ret = editor_display(p_ed);
		check_int(ret, Ctrl('W'), "#33 editor_display() on a burst at the last row of a full document");
		check_int(dl_total(p_ed), MAX_EDITOR_DATA_LINES, "#33 the burst never grows the document");
		check_int(dl_len(p_ed, last_row), SCREEN_COLS - 1, "#33 the last row keeps the columns the bound allows");
		check_int(dl_count(p_ed, last_row, 'a'), 0, "#33 and none of the twelve characters survives in it");
		check_int(dl_len(p_ed, row_up), SCREEN_COLS, "#33 the row two above stays a full row");
		check_int(log_lines_with(capture_file, needle_clamp) - clamp_before, 1,
				  "#33 A the clamp reports the burst on the last row once");
		check_int(log_lines_with(capture_file, needle_wall2) - trunc_before, 0,
				  "#33 A no truncation of any row, which is what a caret that walked up would confess");
		check_int(log_lines_with(capture_file, needle_split) - split_before, 0,
				  "#33 A and the refusal has no part in a burst of printable characters");
		check_true(strstr(status_row_text(), "[23,80] 第65536/65536行") != NULL,
				   "#33 A the settled bar keeps the caret on the last line at the column KEY_END left it");
		check_model(p_ed, "a cap document typed over its last row");
		editor_data_cleanup(p_ed);
	}

	// Phase B: two rows up, on a row that carries its break inside its own display line. The same keystroke now
	// needs a line the full document does not have, so the truncation branch speaks -- naming this row rather
	// than the last line of the document, which is what makes a live display_line(65533) a caret position and
	// not a shortened document. The clamp is quiet here even though it still runs on every insert: the last row
	// is unchanged, so it has nothing to cut.
	wait_for_next_second();
	clamp_before = log_lines_with(capture_file, needle_clamp);
	trunc_before = log_lines_with(capture_file, needle_wall2);
	split_before = log_lines_with(capture_file, needle_split);
	p_ed = load_cap_tail(4, tail_row);
	check_true(p_ed != NULL, "#33 the document for the raised caret loads");

	if (p_ed != NULL)
	{
		reset_keys();
		reset_screen_log();
		push_key(KEY_END);
		push_key(KEY_UP);
		push_key(KEY_UP);

		for (i = 0; i < 12; i++)
		{
			push_key('b');
		}

		push_key(Ctrl('W'));
		ret = editor_display(p_ed);
		check_int(ret, Ctrl('W'), "#33 editor_display() on a burst two rows above the end");
		check_int(dl_total(p_ed), MAX_EDITOR_DATA_LINES, "#33 the burst does not shorten the document either");
		check_int(dl_len(p_ed, row_up), SCREEN_COLS, "#33 the cut row keeps the width it had");
		check_int(dl_count(p_ed, row_up, 'x'), SCREEN_COLS - 1, "#33 the cut row keeps the text it had");
		check_int(dl_count(p_ed, row_up, 'b'), 0, "#33 the typed character is the one the cut dropped");
		check_int(dl_count(p_ed, row_up + 1, 'b'), 0, "#33 nothing of the drop moved down either");
		check_int(dl_len(p_ed, last_row), SCREEN_COLS - 1, "#33 the last row of the document is untouched");
		check_int(log_lines_with(capture_file, needle_wall2) - trunc_before, 1,
				  "#33 B the truncation is the only one this burst reports");
		check_int(log_lines_with(capture_file, needle_trunc), 1,
				  "#33 B and it names the row the caret is on, twelve keystrokes to one report");
		check_int(log_lines_with(capture_file, needle_clamp) - clamp_before, 0,
				  "#33 B the clamp is quiet while a cut happens two rows above it");
		check_int(log_lines_with(capture_file, needle_split) - split_before, 0,
				  "#33 B the refusal stays out of this wall as well");
		check_true(strstr(status_row_text(), "[21,80] 第65534/65536行") != NULL,
				   "#33 B the bar reads one past the display line the truncation reported, two rows up");
		check_model(p_ed, "a cap document typed two rows above its end");
		editor_data_cleanup(p_ed);
	}

	// Phase C: KEY_END again after that. If the placement came up short the burst below would fall into the
	// truncation of phase B, so this is the half that says a live ":647" cannot be what KEY_END leaves behind.
	wait_for_next_second();
	clamp_before = log_lines_with(capture_file, needle_clamp);
	trunc_before = log_lines_with(capture_file, needle_wall2);
	p_ed = load_cap_tail(4, tail_row);
	check_true(p_ed != NULL, "#33 the document for the second placement loads");

	if (p_ed != NULL)
	{
		reset_keys();
		reset_screen_log();
		push_key(KEY_END);
		push_key(KEY_UP);
		push_key(KEY_UP);
		push_key(KEY_END);

		for (i = 0; i < 12; i++)
		{
			push_key('c');
		}

		push_key(Ctrl('W'));
		ret = editor_display(p_ed);
		check_int(ret, Ctrl('W'), "#33 editor_display() after the caret was put back with KEY_END");
		check_int(dl_len(p_ed, last_row), SCREEN_COLS - 1, "#33 the last row is the one cut again");
		check_int(dl_count(p_ed, last_row, 'c'), 0, "#33 and it keeps none of what was typed there");
		check_int(dl_count(p_ed, row_up, 'c'), 0, "#33 nothing of the burst reached the row two above it");
		check_int(log_lines_with(capture_file, needle_wall2) - trunc_before, 0,
				  "#33 C KEY_END ends on the last line, which is the only way into the clamp");
		check_int(log_lines_with(capture_file, needle_clamp) - clamp_before, 1,
				  "#33 C and the burst is back to the clamp alone");
		check_true(strstr(status_row_text(), "[23,80] 第65536/65536行") != NULL,
				   "#33 C the bar agrees that the second KEY_END came back to the last line");
		check_model(p_ed, "a cap document placed at its end twice");
		editor_data_cleanup(p_ed);
	}

	dup2(stderr_saved, STDERR_FILENO);
	log_error_redir(STDERR_FILENO);
	close(stderr_saved);
	close(capture_fd);
	unlink(capture_file);

	printf("Completed testing #33: %d of %d checks passed\n", check_count - failed_count, check_count);
}

// ESC P previews the buffer the way the article reader will show it: LML rendered into ANSI,
// escape sequences not counted as columns, through the same pager the reader uses. The pager
// has to start three rows above the line the caret is on, and the document must be untouched.
static void test_ansi_preview(void)
{
	static char text[4096];
	char before[4096];
	char after[4096];
	EDITOR_DATA *p_ed;
	long before_len;
	int ret;
	int i, n;

	printf("Testing #34 ...\n");

	// 30 lines, the eleventh carrying an LML colour tag, so the rendered text is not the source
	n = 0;
	for (i = 1; i <= 30; i++)
	{
		if (i == 11)
		{
			n += snprintf(text + n, sizeof(text) - (size_t)n, "[color red]red line[/color]\n");
		}
		else
		{
			n += snprintf(text + n, sizeof(text) - (size_t)n, "line %02d\n", i);
		}
	}

	// The preview mirrors the editor's window: with the caret ten rows down but the window still
	// at the top of the document, the pager starts at the first line and the whole first page is
	// the same text the editor was showing
	p_ed = editor_data_load(text);
	check_true(p_ed != NULL, "#34 the preview fixture loads");
	before_len = editor_data_save(p_ed, before, sizeof(before));
	check_true(before_len > 0, "#34 the preview fixture serializes");

	reset_keys();
	reset_screen_log();
	for (i = 0; i < 10; i++)
	{
		push_key(KEY_DOWN);
	}
	push_esc('P');
	push_key(Ctrl('W'));
	ret = editor_display(p_ed);
	check_int(ret, Ctrl('W'), "#34 editor_display() exits after the preview");
	check_int(pager_count, 1, "#34 ESC P enters the pager once");
	check_str(pager_help, DATA_READER_HELP, "#34 the preview uses the page reader help page");
	check_int(pager_total, 31, "#34 the rendered text keeps 30 lines and the empty tail");
	check_int(pager_start, 0, "#34 the pager starts at the top of the editor's window");
	check_str(pager_head, "line 01\n", "#34 the first page begins with the first line");
	check_true(strstr(pager_data, "\033[1;31m") != NULL, "#34 the LML colour tag is rendered to ANSI");
	check_true(strstr(pager_data, "[color red]") == NULL, "#34 the tag itself does not reach the pager");
	check_int(editor_data_save(p_ed, after, sizeof(after)), before_len, "#34 the preview keeps the document length");
	check_str(after, before, "#34 the preview does not change the document");
	editor_data_cleanup(p_ed);

	// A caret at the top starts the preview at the top instead of a negative row
	p_ed = editor_data_load(text);
	reset_keys();
	reset_screen_log();
	push_esc('P');
	push_key(Ctrl('W'));
	ret = editor_display(p_ed);
	check_int(ret, Ctrl('W'), "#34 editor_display() exits after a preview from the top");
	check_int(pager_start, 0, "#34 a caret on the first rows starts the preview at the top");
	editor_data_cleanup(p_ed);

	// A scrolled window previews from the line the editor is showing, not from the caret: page
	// down moves the window to the last page (top line 8 of 31) and leaves the caret on its first row
	p_ed = editor_data_load(text);
	reset_keys();
	reset_screen_log();
	push_key(KEY_PGDN);
	push_esc('P');
	push_key(Ctrl('W'));
	ret = editor_display(p_ed);
	check_int(ret, Ctrl('W'), "#34 editor_display() exits after previewing a scrolled window");
	check_int(pager_start, 8, "#34 a scrolled window starts the pager at its first line");
	check_str(pager_head, "line 09\n", "#34 the first page is the window's first line");
	editor_data_cleanup(p_ed);

	// With the scrolling region set, a full first page ends with a line feed on the region's
	// bottom margin; that scrolls the region and pushes the first line off the screen, so the
	// pager has to run with the region off and the editor re-applies it afterwards
	p_ed = editor_data_load(text);
	BBS_editor_scroll_region = 1;
	reset_keys();
	reset_screen_log();
	push_esc('P');
	push_key(Ctrl('W'));
	ret = editor_display(p_ed);
	check_int(ret, Ctrl('W'), "#34 editor_display() exits after a preview with the region on");
	check_int(pager_count, 1, "#34 a region-on preview still enters the pager");
	check_int(region_reset_count, 2, "#34 the pager opens with the region reset, and the exit resets it");
	check_int(region_set_count, 2, "#34 the editor re-applies the region after the pager");
	BBS_editor_scroll_region = 0;
	editor_data_cleanup(p_ed);

	// A resize inside the preview re-renders and resumes at the line the pager reported
	p_ed = editor_data_load(text);
	reset_keys();
	reset_screen_log();
	for (i = 0; i < 10; i++)
	{
		push_key(KEY_DOWN);
	}
	pager_resize_left = 1;
	pager_resize_to = 5;
	push_esc('P');
	push_key(Ctrl('W'));
	ret = editor_display(p_ed);
	check_int(ret, Ctrl('W'), "#34 editor_display() exits after a resized preview");
	check_int(pager_count, 2, "#34 a resize inside the preview re-enters the pager");
	check_int(pager_start, 5, "#34 the re-render resumes at the line the pager reported");
	editor_data_cleanup(p_ed);

	// The same command when the escaped key arrives in a later read
	p_ed = editor_data_load(text);
	reset_keys();
	reset_screen_log();
	push_esc(0);
	push_key('P');
	push_key(Ctrl('W'));
	ret = editor_display(p_ed);
	check_int(ret, Ctrl('W'), "#34 editor_display() exits after a split ESC P");
	check_int(pager_count, 1, "#34 a split ESC P previews too");
	editor_data_cleanup(p_ed);

	// An empty document still previews, and typing behind the preview goes on
	p_ed = editor_data_load("");
	reset_keys();
	reset_screen_log();
	push_esc('P');
	push_keys("X");
	push_key(Ctrl('W'));
	ret = editor_display(p_ed);
	check_int(ret, Ctrl('W'), "#34 editor_display() exits after previewing an empty document");
	check_int(pager_count, 1, "#34 an empty document still previews");
	check_int(pager_start, 0, "#34 an empty document starts at its only line");
	check_str(save_joined(p_ed, "typed after the preview"), "X", "#34 typing continues after the preview");
	editor_data_cleanup(p_ed);

	// Under the phpBB backend the editor keeps BBCode: the preview maps it to LML before
	// rendering, so the colours and link annotation match what the reader will show
	{
		BBS_backend = BBS_backend_phpbb;
		p_ed = editor_data_load("[b]bold[/b]\n[color=red]red[/color]\n[url=http://example.com]site[/url]");
		check_true(p_ed != NULL, "#34 the phpBB preview fixture loads");
		reset_keys();
		reset_screen_log();
		push_esc('P');
		push_key(Ctrl('W'));
		ret = editor_display(p_ed);
		check_int(ret, Ctrl('W'), "#34 editor_display() exits after a phpBB preview");
		check_int(pager_count, 1, "#34 phpBB ESC P enters the pager once");
		check_true(strstr(pager_data, "\033[1mbold\033[22m") != NULL,
				   "#34 phpBB BBCode bold is rendered to ANSI");
		check_true(strstr(pager_data, "\033[1;31mred\033[m") != NULL,
				   "#34 phpBB BBCode colour is rendered to ANSI");
		check_true(strstr(pager_data, "[b]") == NULL && strstr(pager_data, "[color=") == NULL &&
					   strstr(pager_data, "[url=") == NULL,
				   "#34 phpBB BBCode tags do not reach the pager");
		check_true(strstr(pager_data, "site（链接: http://example.com）") != NULL,
				   "#34 phpBB BBCode URL is rendered via LML");
		BBS_backend = BBS_backend_leafok;
		editor_data_cleanup(p_ed);
	}

	// ANSI sequences take no columns in the preview layout: 8 bytes of sequence plus 78 columns of
	// text is one line here, while the editor's own layout (which counts them) already wrapped it
	{
		char ansi_text[256];
		int m;

		m = snprintf(ansi_text, sizeof(ansi_text), "\033[1;31m");
		for (i = 0; i < 78; i++)
		{
			ansi_text[m + i] = 'x';
		}
		ansi_text[m + 78] = '\n';
		ansi_text[m + 79] = '\0';

		p_ed = editor_data_load(ansi_text);
		check_true(p_ed != NULL, "#34 the ANSI fixture loads");
		reset_keys();
		reset_screen_log();
		push_esc('P');
		push_key(Ctrl('W'));
		ret = editor_display(p_ed);
		check_int(ret, Ctrl('W'), "#34 editor_display() exits after previewing an ANSI line");
		check_int(pager_total, 2, "#34 escape sequences take no columns in the preview layout");
		check_true(strncmp(pager_head, "\033[1;31m", 7) == 0, "#34 the sequence reaches the pager as is");
		editor_data_cleanup(p_ed);
	}

	printf("Completed testing #34: %d of %d checks passed\n", check_count - failed_count, check_count);
}


// ESC block editing: the head is the caret (with any SGR sequence right in front of it), the
// tail is the character before the caret, so a block is the byte range [head, tail). Marked
// bytes are drawn in reverse video; C copies the range and V types it back through the input
// queue, so the paste takes the same path as a terminal paste. A paste that would cross the
// line cap is refused whole and says so on the status bar.
static void test_block_edit(void)
{
	static char cap_text[MAX_EDITOR_DATA_LINES + (int)SCREEN_COLS + 2];
	EDITOR_DATA *p_ed;
	long last_len;
	int ret;
	long i;

	printf("Testing #35 ...\n");

	// From line 0 column 1 to line 1 column 1 the tail is the line feed, so the range is "aaa\n"
	p_ed = editor_data_load("aaa\nbbb\nccc\n");
	check_true(p_ed != NULL, "#35 the block fixture loads");
	reset_keys();
	reset_screen_log();
	push_esc('h');
	push_key(KEY_DOWN);
	push_esc('t');
	push_key(Ctrl('W'));
	ret = editor_display(p_ed);
	check_int(ret, Ctrl('W'), "#35 editor_display() exits after marking a block");
	check_str(save_joined(p_ed, "#35 marking"), "aaa\nbbb\nccc\n", "#35 marking changes nothing");
	check_true(strstr(printed_all, "\033[7m") != NULL, "#35 the marked bytes are drawn in reverse video");
	check_true(strstr(printed_all, "\033[27m") != NULL, "#35 reverse video is switched off again");
	editor_data_cleanup(p_ed);

	// ESC d deletes a marked block with the cursor inside it; the range may span lines
	p_ed = editor_data_load("aaa\nbbb\nccc\n");
	reset_keys();
	reset_screen_log();
	push_esc('h');
	push_key(KEY_DOWN);
	push_key(KEY_DOWN);
	push_esc('t');
	push_key(KEY_UP); // Put the cursor strictly inside [0, 8)
	push_esc('d');
	push_key(Ctrl('W'));
	ret = editor_display(p_ed);
	check_int(ret, Ctrl('W'), "#35 editor_display() exits after deleting a block");
	check_str(save_joined(p_ed, "#35 block delete"), "ccc\n",
			  "#35 ESC d deletes the marked byte range across lines");
	check_true(strstr(status_row_text(), "块已删除") != NULL,
			   "#35 the block deletion is reported on the status bar");
	editor_data_cleanup(p_ed);

	// The cursor at the block end is inside the selection: delete a partial line range
	p_ed = editor_data_load("abcdef\n");
	reset_keys();
	reset_screen_log();
	push_key(KEY_RIGHT); // Caret before 'b'
	push_esc('h');
	push_key(KEY_RIGHT);
	push_key(KEY_RIGHT);
	push_key(KEY_RIGHT); // Caret before 'e', block [1, 4) = "bcd"
	push_esc('t');
	push_esc('d');
	push_key(Ctrl('W'));
	ret = editor_display(p_ed);
	check_int(ret, Ctrl('W'), "#35 editor_display() exits after a partial-line block delete");
	check_str(save_joined(p_ed, "#35 partial block delete"), "aef\n",
			  "#35 ESC d deletes characters, not whole lines");
	editor_data_cleanup(p_ed);

	// Refuse when the caret is outside the marked range
	p_ed = editor_data_load("aaa\nbbb\nccc\n");
	reset_keys();
	reset_screen_log();
	push_esc('h');
	push_key(KEY_DOWN);
	push_esc('t');
	push_key(KEY_DOWN); // Outside [0, 4)
	push_esc('d');
	push_key(Ctrl('W'));
	ret = editor_display(p_ed);
	check_int(ret, Ctrl('W'), "#35 editor_display() exits after a refused block delete");
	check_str(save_joined(p_ed, "#35 refused block delete"), "aaa\nbbb\nccc\n",
			  "#35 ESC d refuses when the cursor is outside the block");
	check_true(strstr(status_row_text(), "光标不在块内") != NULL,
			   "#35 the outside-block refusal is reported on the status bar");
	editor_data_cleanup(p_ed);

	// A later successful block command clears the previous refusal from the status bar
	p_ed = editor_data_load("aaa\nbbb\nccc\n");
	reset_keys();
	reset_screen_log();
	push_esc('h');
	push_key(KEY_DOWN);
	push_esc('t');
	push_key(KEY_DOWN);
	push_esc('d');
	push_esc('c');
	push_key(Ctrl('W'));
	ret = editor_display(p_ed);
	check_int(ret, Ctrl('W'), "#35 editor_display() exits after an error then a successful block command");
	check_true(strstr(status_row_text(), "光标不在块内") == NULL,
			   "#35 a successful block command clears the previous refusal");
	check_true(strstr(status_row_text(), "Ctrl-X") != NULL,
			   "#35 the status bar returns to the normal hint after the refusal is cleared");
	check_model(p_ed, "#35 after a refused block delete followed by a successful copy");
	editor_data_cleanup(p_ed);

	// Copy that range and paste it at the end of the document
	p_ed = editor_data_load("aaa\nbbb\nccc\n");
	reset_keys();
	reset_screen_log();
	push_esc('h');
	push_key(KEY_DOWN);
	push_esc('t');
	push_esc('c');
	push_key(KEY_END);
	push_esc('v');
	push_key(Ctrl('W'));
	ret = editor_display(p_ed);
	check_int(ret, Ctrl('W'), "#35 editor_display() exits after copy and paste");
	check_str(save_joined(p_ed, "#35 paste"), "aaa\nbbb\nccc\naaa\n",
			  "#35 the copied range is typed back at the caret");
	check_model(p_ed, "#35 after pasting the block");
	editor_data_cleanup(p_ed);

	// A pasted block with multi-byte characters reads its continuation bytes from the paste
	// queue too, not from the terminal; copy, delete and paste back the block with only the
	// exit key queued behind it
	use_fixed_width(1);
	p_ed = editor_data_load("卡车ab\n测试cd\n");
	reset_keys();
	reset_screen_log();
	push_esc('h');
	push_key(KEY_DOWN);
	push_esc('t');
	push_esc('c');
	push_esc('d');
	push_esc('v');
	push_key(Ctrl('W'));
	ret = editor_display(p_ed);
	check_int(ret, Ctrl('W'), "#35 editor_display() exits after pasting a multi-byte block back");
	check_str(save_joined(p_ed, "#35 multi-byte block paste"), "卡车ab\n测试cd\n",
			  "#35 the multi-byte block is pasted back unchanged after being deleted");
	check_model(p_ed, "#35 after pasting a multi-byte block back");
	restore_fixed_width();
	editor_data_cleanup(p_ed);

	// A zero-length block copy clears the previous clipboard, so a following paste does nothing
	p_ed = editor_data_load("abc");
	reset_keys();
	reset_screen_log();
	push_esc('h');
	push_key(KEY_RIGHT);
	push_esc('t');
	push_esc('c');
	push_esc('h');
	push_esc('t');
	push_esc('c');
	push_esc('v');
	push_key(Ctrl('W'));
	ret = editor_display(p_ed);
	check_int(ret, Ctrl('W'), "#35 editor_display() exits after copying an empty block");
	check_str(save_joined(p_ed, "#35 empty block copy"), "abc",
			  "#35 copying an empty block clears the previous clipboard");
	check_model(p_ed, "#35 after copying an empty block");
	editor_data_cleanup(p_ed);

	// The clipboard is process state, not editor state: a block copied while editing one text
	// pastes into the next editor call of the same session
	p_ed = editor_data_load("one\ntwo\n");
	reset_keys();
	reset_screen_log();
	push_esc('h');
	push_key(KEY_DOWN);
	push_esc('t');
	push_esc('c');
	push_key(Ctrl('W'));
	ret = editor_display(p_ed);
	check_int(ret, Ctrl('W'), "#35 editor_display() exits after copying in a first call");
	editor_data_cleanup(p_ed);

	p_ed = editor_data_load("THREE\n");
	reset_keys();
	reset_screen_log();
	push_key(KEY_END);
	push_esc('v');
	push_key(Ctrl('W'));
	ret = editor_display(p_ed);
	check_int(ret, Ctrl('W'), "#35 editor_display() exits after pasting in a second call");
	check_str(save_joined(p_ed, "#35 cross call"), "THREE\none\n",
			  "#35 the clipboard survives from one editor call to the next");
	editor_data_cleanup(p_ed);

	// The tail is the character before the caret: stopping at column 2 of the second line keeps
	// its first character and leaves the second one out
	p_ed = editor_data_load("aaa\nbbb\nccc\n");
	reset_keys();
	reset_screen_log();
	push_esc('h');
	push_key(KEY_DOWN);
	push_key(KEY_RIGHT);
	push_esc('t');
	push_esc('c');
	push_key(KEY_END);
	push_esc('v');
	push_key(Ctrl('W'));
	ret = editor_display(p_ed);
	check_int(ret, Ctrl('W'), "#35 editor_display() exits after a tail before the caret");
	check_str(save_joined(p_ed, "#35 tail"), "aaa\nbbb\nccc\naaa\nb",
			  "#35 the range ends at the character before the caret");
	editor_data_cleanup(p_ed);

	// The head is exactly the caret: a colour sequence in front of it is not pulled in — the
	// caret can be put on the sequence's own '*' column when the copy is to start with it
	p_ed = editor_data_load("ab\033[31mcd");
	reset_keys();
	reset_screen_log();
	for (i = 0; i < 7; i++)
	{
		push_key(KEY_RIGHT); // Column of 'c': a b ESC [ 3 1 m c
	}
	push_esc('h');
	push_key(KEY_END);
	push_esc('t');
	push_esc('c');
	push_key(KEY_END);
	push_esc('v');
	push_key(Ctrl('W'));
	ret = editor_display(p_ed);
	check_int(ret, Ctrl('W'), "#35 editor_display() exits after a block copy");
	check_str(save_joined(p_ed, "#35 head"), "ab\033[31mcdcd",
			  "#35 the block head is the caret and does not swallow the sequence before it");
	editor_data_cleanup(p_ed);

	// Both ends are the caret itself: a sequence is part of the block exactly when the caret is
	// put on its own column, no scan absorbs one from either side
	p_ed = editor_data_load("ab\033[0m\033[0mcd");
	reset_keys();
	reset_screen_log();
	for (i = 0; i < 2; i++)
	{
		push_key(KEY_RIGHT); // Column of the first ESC: a b ESC
	}
	push_esc('h');
	push_key(KEY_END);
	push_esc('t');
	push_esc('c');
	push_key(KEY_END);
	push_esc('v');
	push_key(Ctrl('W'));
	ret = editor_display(p_ed);
	check_int(ret, Ctrl('W'), "#35 editor_display() exits after a block that starts on a sequence");
	check_str(save_joined(p_ed, "#35 sgr caret"), "ab\033[0m\033[0mcd\033[0m\033[0mcd",
			  "#35 the block covers the sequence from the caret column on, with no scan");
	check_true(strstr(printed_all, "\033[32m*\033[m\033[7m") != NULL,
			   "#35 the '*' substitution of an ESC inside the block re-arms reverse video after its reset");
	editor_data_cleanup(p_ed);

	// A resize reflows the display lines, but the block is a byte range: it survives, and a tail
	// set after the reflow extends it over the whole document
	p_ed = editor_data_load("aaa\nbbb\nccc\nddd\n");
	reset_keys();
	reset_screen_log();
	push_esc('h');
	push_key(KEY_RESIZE);
	queue_resize(SCREEN_ROWS, SCREEN_COLS);
	push_key(KEY_END);
	push_esc('t');
	push_esc('c');
	push_key(KEY_END);
	push_esc('v');
	push_key(Ctrl('W'));
	ret = editor_display(p_ed);
	check_int(ret, Ctrl('W'), "#35 editor_display() exits after a resize inside a block");
	check_str(save_joined(p_ed, "#35 resize"), "aaa\nbbb\nccc\nddd\naaa\nbbb\nccc\nddd\n",
			  "#35 the mark survives a reflow and grows with the later tail");
	editor_data_cleanup(p_ed);

	// Marks follow an insertion before them, so a copy still reads the text that was marked
	p_ed = editor_data_load("aaa\nbbb\nccc\n");
	reset_keys();
	reset_screen_log();
	push_key(KEY_DOWN);
	push_esc('h');
	push_key(KEY_DOWN);
	push_esc('t');
	push_key(KEY_HOME);
	push_keys("X");
	push_esc('c');
	push_key(KEY_END);
	push_esc('v');
	push_key(Ctrl('W'));
	ret = editor_display(p_ed);
	check_int(ret, Ctrl('W'), "#35 editor_display() exits after an edit inside a marked document");
	check_str(save_joined(p_ed, "#35 shift"), "Xaaa\nbbb\nccc\nbbb\n",
			  "#35 an insertion before the block moves the marks with the text");
	editor_data_cleanup(p_ed);

	// A whole run of queued insertions before the block shifts the marks by its total length
	// before a following block command reads them
	p_ed = editor_data_load("aaa\nbbb\nccc\n");
	reset_keys();
	reset_screen_log();
	push_key(KEY_DOWN);
	push_esc('h');
	push_key(KEY_DOWN);
	push_esc('t');
	push_key(KEY_HOME);
	push_keys("XYZ");
	push_esc('c');
	push_key(KEY_END);
	push_esc('v');
	push_key(Ctrl('W'));
	ret = editor_display(p_ed);
	check_int(ret, Ctrl('W'), "#35 editor_display() exits after a queued insertion before a block");
	check_str(save_joined(p_ed, "#35 queued shift"), "XYZaaa\nbbb\nccc\nbbb\n",
			  "#35 queued insertions before the block move the marks by their total length");
	check_model(p_ed, "#35 after a queued insertion before a block");
	editor_data_cleanup(p_ed);

	// Pasting inside the marked block grows the block so the following delete removes the
	// pasted text together with the original selection
	p_ed = editor_data_load("abcdef");
	reset_keys();
	reset_screen_log();
	push_key(KEY_RIGHT);
	push_esc('h');
	for (i = 0; i < 3; i++)
	{
		push_key(KEY_RIGHT);
	}
	push_esc('t');
	push_esc('c');
	push_key(KEY_LEFT);
	push_esc('v');
	push_esc('d');
	push_key(Ctrl('W'));
	ret = editor_display(p_ed);
	check_int(ret, Ctrl('W'), "#35 editor_display() exits after pasting inside a block");
	check_str(save_joined(p_ed, "#35 paste inside"), "aef",
			  "#35 pasting inside a block grows the selection to include the pasted text");
	check_model(p_ed, "#35 after pasting inside a block");
	editor_data_cleanup(p_ed);

	// The same growth counts a line feed in the pasted block as one byte
	p_ed = editor_data_load("aaa\nbbb\nccc\n");
	reset_keys();
	reset_screen_log();
	push_key(KEY_DOWN);
	push_esc('h');
	push_key(KEY_DOWN);
	push_esc('t');
	push_esc('c');
	push_key(KEY_UP);
	push_key(KEY_RIGHT);
	push_esc('v');
	push_esc('d');
	push_key(Ctrl('W'));
	ret = editor_display(p_ed);
	check_int(ret, Ctrl('W'), "#35 editor_display() exits after pasting lines inside a block");
	check_str(save_joined(p_ed, "#35 paste lines inside"), "aaa\nccc\n",
			  "#35 pasting lines inside a block grows the selection by the pasted bytes");
	check_model(p_ed, "#35 after pasting lines inside a block");
	editor_data_cleanup(p_ed);

	// A pending insertion before a Backspace in the same input burst is committed before the
	// deletion adjusts the block, so the delete takes the right range afterwards
	p_ed = editor_data_load("abcdef");
	reset_keys();
	reset_screen_log();
	push_key(KEY_RIGHT);
	push_key(KEY_RIGHT);
	push_esc('h');
	push_key(KEY_RIGHT);
	push_key(KEY_RIGHT);
	push_esc('t');
	push_key(KEY_LEFT);
	push_keys("X");
	push_key(BACKSPACE);
	push_esc('d');
	push_key(Ctrl('W'));
	ret = editor_display(p_ed);
	check_int(ret, Ctrl('W'), "#35 editor_display() exits after typing then deleting inside a block");
	check_str(save_joined(p_ed, "#35 pending delete"), "abef",
			  "#35 the deletion sees the block shifted by the pending insertion");
	check_model(p_ed, "#35 after typing then deleting inside a block");
	editor_data_cleanup(p_ed);

	// A pending insertion is flushed before the repaint that follows a movement key, so the
	// highlighted range includes the inserted bytes without any block command in between
	p_ed = editor_data_load("abc");
	reset_keys();
	reset_screen_log();
	push_esc('h');
	push_key(KEY_RIGHT);
	push_key(KEY_RIGHT);
	push_esc('t');
	push_key(KEY_LEFT);
	push_keys("X");
	push_key(KEY_RIGHT);
	push_key(Ctrl('W'));
	ret = editor_display(p_ed);
	check_int(ret, Ctrl('W'), "#35 editor_display() exits after an insertion followed by a movement");
	check_str(save_joined(p_ed, "#35 movement after insertion"), "aXbc",
			  "#35 the movement after an insertion keeps the text");
	check_true(strstr(printed_all, "\033[7maXb\033[27m") != NULL,
			   "#35 the repaint after the movement highlights the grown block");
	check_model(p_ed, "#35 after an insertion followed by a movement");
	editor_data_cleanup(p_ed);

	// Overwrite mode with an active block still adjusts the selection immediately
	p_ed = editor_data_load("abcd");
	reset_keys();
	reset_screen_log();
	push_key(KEY_RIGHT);
	push_esc('h');
	push_key(KEY_RIGHT);
	push_key(KEY_RIGHT);
	push_esc('t');
	push_key(KEY_LEFT);
	push_key(KEY_INS);
	push_key('X');
	push_esc('c');
	push_key(KEY_END);
	push_esc('v');
	push_key(Ctrl('W'));
	ret = editor_display(p_ed);
	check_int(ret, Ctrl('W'), "#35 editor_display() exits after overwriting inside a block");
	check_str(save_joined(p_ed, "#35 overwrite block"), "abXdbX",
			  "#35 overwriting inside a block keeps the selection over the replaced bytes");
	check_model(p_ed, "#35 after overwriting inside a block");
	editor_data_cleanup(p_ed);

	// A refused insertion does not add its delta to a marked block
	p_ed = load_cap_document(0, "ab");
	check_true(p_ed != NULL, "#35 the full document for a refused insertion loads");
	reset_keys();
	reset_screen_log();
	push_esc('h');
	push_key(KEY_RIGHT);
	push_key(KEY_RIGHT);
	push_esc('t');
	push_key(KEY_LEFT);
	push_key(CR);
	push_esc('d');
	push_key(Ctrl('W'));
	ret = editor_display(p_ed);
	check_int(ret, Ctrl('W'), "#35 editor_display() exits after a refused insertion inside a block");
	check_int(dl_total(p_ed), MAX_EDITOR_DATA_LINES,
			  "#35 the refused insertion does not grow the marked block");
	check_str(dl_text(p_ed, 0), "\n",
			  "#35 the block deletion after a refused insertion removes only the marked text");
	check_model(p_ed, "#35 after a refused insertion inside a block");
	editor_data_cleanup(p_ed);

	// A paste that would take the document past the display line cap is refused whole
	for (i = 0; i < MAX_EDITOR_DATA_LINES - 1; i++)
	{
		cap_text[i] = '\n';
	}
	fill_chars(cap_text + MAX_EDITOR_DATA_LINES - 1, (size_t)SCREEN_COLS, 'x');
	p_ed = editor_data_load(cap_text);
	check_true(p_ed != NULL, "#35 the cap fixture loads");
	last_len = dl_len(p_ed, MAX_EDITOR_DATA_LINES - 1);
	reset_keys();
	reset_screen_log();
	push_key(KEY_END);
	push_esc('h');
	push_key(KEY_LEFT);
	push_esc('t');
	push_esc('c');
	push_key(KEY_END);
	push_esc('v');
	push_key(Ctrl('W'));
	ret = editor_display(p_ed);
	check_int(ret, Ctrl('W'), "#35 editor_display() exits after a refused paste");
	check_int(dl_total(p_ed), MAX_EDITOR_DATA_LINES, "#35 the refused paste adds no line");
	check_int(dl_len(p_ed, MAX_EDITOR_DATA_LINES - 1), last_len,
			  "#35 the refused paste leaves the last line alone");
	check_true(strstr(status_row_text(), "空间不足") != NULL,
			   "#35 the refusal is reported on the status bar");
	editor_data_cleanup(p_ed);

	// The same cap, but the last line has room: a few characters pasted at its end add no display
	// line, so they are allowed even though the clipboard is a line of its own
	memcpy(cap_text, "abc\n", 4);
	for (i = 4; i < 4 + MAX_EDITOR_DATA_LINES - 2; i++)
	{
		cap_text[i] = '\n';
	}
	fill_chars(cap_text + 4 + MAX_EDITOR_DATA_LINES - 2, 10, 'x');
	p_ed = editor_data_load(cap_text);
	check_true(p_ed != NULL, "#35 the short-tail cap fixture loads");
	check_int(dl_total(p_ed), MAX_EDITOR_DATA_LINES, "#35 the short-tail cap fixture is full");
	reset_keys();
	reset_screen_log();
	push_esc('h');
	push_key(KEY_RIGHT);
	push_key(KEY_RIGHT);
	push_key(KEY_RIGHT);
	push_esc('t');
	push_esc('c');
	push_key(KEY_END);
	push_esc('v');
	push_key(Ctrl('W'));
	ret = editor_display(p_ed);
	check_int(ret, Ctrl('W'), "#35 editor_display() exits after a paste that fits");
	check_int(dl_total(p_ed), MAX_EDITOR_DATA_LINES, "#35 a paste that fits adds no line");
	check_str(dl_text(p_ed, MAX_EDITOR_DATA_LINES - 1), "xxxxxxxxxxabc",
			  "#35 the characters are typed onto the last line");
	check_true(strstr(status_row_text(), "空间不足") == NULL,
			   "#35 a paste that fits is not reported as over the cap");
	editor_data_cleanup(p_ed);

	printf("Completed testing #35: %d of %d checks passed\n", check_count - failed_count, check_count);
}


// The draft an abnormal end leaves behind: it is written to var/edit_temp/<user>, offered before
// a new article, loaded by L, discarded by D and kept by any other key.
static void test_recovery(void)
{
	static const char path[] = "var/edit_temp/tst_recov";
	static const char path_tmp[] = "var/edit_temp/tst_recov.tmp";
	static const char path_bak[] = "var/edit_temp/tst_recov.bak";
	static char text[256];
	EDITOR_DATA *p_ed;
	int ret;
	int n;

	printf("Testing #36 ...\n");

	snprintf(BBS_username, sizeof(BBS_username), "%s", "tst_recov");
	mkdir("var", 0755);
	mkdir("var/edit_temp", 0755); // The server creates it at start-up
	unlink(path);
	unlink(path_tmp);
	unlink(path_bak);

	// Opening a text and losing the connection without an edit writes no draft: there is
	// nothing to recover that the caller did not already have
	p_ed = editor_data_load("untouched\n");
	reset_keys();
	reset_screen_log();
	ret = editor_display(p_ed);
	check_int(ret, KEY_NULL, "#36 an abnormal end without an edit returns when the input ends");
	editor_data_cleanup(p_ed);
	check_int(access(path, F_OK), -1, "#36 an abnormal end without an edit writes no draft");

	// An abnormal end (the input simply stops) promotes the buffer into the draft file
	p_ed = editor_data_load("hello\nworld\n");
	check_true(p_ed != NULL, "#36 the recovery fixture loads");
	reset_keys();
	reset_screen_log();
	push_keys("X");
	ret = editor_display(p_ed);
	check_int(ret, KEY_NULL, "#36 editor_display() returns when the input ends");
	editor_data_cleanup(p_ed);
	n = 0;
	{
		FILE *fp = fopen(path, "rb");

		if (fp != NULL)
		{
			n = (int)fread(text, 1, sizeof(text) - 1, fp);
			fclose(fp);
			text[n] = '\0';
		}
	}
	check_str(text, "Xhello\nworld\n", "#36 the draft holds the text an abnormal end left");
	check_int(access(path_tmp, F_OK), -1, "#36 no temporary copy is left behind");

	// The offer belongs to the editor: every choice is made by entering an empty document. N
	// keeps the draft, and CR takes the default N
	p_ed = editor_data_load("");
	reset_keys();
	reset_screen_log();
	push_keys("n");
	push_key(Ctrl('W'));
	ret = editor_display(p_ed);
	check_int(ret, Ctrl('W'), "#36 editor_display() exits after N");
	check_str(save_joined(p_ed, "#36 N"), "", "#36 N leaves the editor empty");
	check_int(access(path, F_OK), 0, "#36 N keeps the draft");
	editor_data_cleanup(p_ed);

	p_ed = editor_data_load("");
	reset_keys();
	reset_screen_log();
	push_key(CR);
	push_key(Ctrl('W'));
	ret = editor_display(p_ed);
	check_int(ret, Ctrl('W'), "#36 editor_display() exits after the default N");
	check_str(save_joined(p_ed, "#36 default"), "", "#36 CR leaves the editor empty");
	check_int(access(path, F_OK), 0, "#36 CR keeps the draft");
	editor_data_cleanup(p_ed);

	// An invalid key is ignored and the question comes back: the L behind it still loads, and
	// taking the draft removes it
	p_ed = editor_data_load("");
	reset_keys();
	reset_screen_log();
	push_keys("xl");
	push_key(Ctrl('W'));
	ret = editor_display(p_ed);
	check_int(ret, Ctrl('W'), "#36 editor_display() exits after an invalid key and L");
	check_str(save_joined(p_ed, "#36 invalid then L"), "Xhello\nworld\n",
			  "#36 an invalid key is ignored and L still loads the draft");
	check_int(access(path, F_OK), -1, "#36 L removes the draft it took");
	editor_data_cleanup(p_ed);

	// D discards a draft without loading it
	p_ed = editor_data_load("second\n");
	reset_keys();
	reset_screen_log();
	push_keys("Y");
	ret = editor_display(p_ed);
	check_int(ret, KEY_NULL, "#36 a second abnormal end returns when the input ends");
	editor_data_cleanup(p_ed);
	check_int(access(path, F_OK), 0, "#36 the second draft is written");

	p_ed = editor_data_load("");
	reset_keys();
	reset_screen_log();
	push_keys("d");
	push_key(Ctrl('W'));
	ret = editor_display(p_ed);
	check_int(ret, Ctrl('W'), "#36 editor_display() exits after D");
	check_str(save_joined(p_ed, "#36 D"), "", "#36 D leaves the editor empty");
	check_int(access(path, F_OK), -1, "#36 D removes the draft");
	editor_data_cleanup(p_ed);

	// An empty editor offers the draft on its own: L replaces the empty buffer, typing goes on
	p_ed = editor_data_load("rec\n");
	reset_keys();
	reset_screen_log();
	push_keys("X");
	ret = editor_display(p_ed);
	check_int(ret, KEY_NULL, "#36 a third abnormal end returns when the input ends");
	editor_data_cleanup(p_ed);
	check_int(access(path, F_OK), 0, "#36 the third draft is written");

	p_ed = editor_data_load("");
	reset_keys();
	reset_screen_log();
	push_keys("l");
	push_keys("Z");
	push_key(Ctrl('W'));
	ret = editor_display(p_ed);
	check_int(ret, Ctrl('W'), "#36 editor_display() exits after loading the draft");
	check_str(save_joined(p_ed, "#36 offer in editor"), "ZXrec\n",
			  "#36 an empty editor loads the draft and keeps typing on it");
	check_int(access(path, F_OK), -1, "#36 the loaded draft is gone");
	editor_data_cleanup(p_ed);

	// A normal exit writes nothing and leaves no temporary copy
	p_ed = editor_data_load("abc\n");
	reset_keys();
	reset_screen_log();
	push_key('Y');
	push_key(Ctrl('W'));
	ret = editor_display(p_ed);
	check_int(ret, Ctrl('W'), "#36 editor_display() exits normally");
	editor_data_cleanup(p_ed);
	check_int(access(path, F_OK), -1, "#36 a normal exit writes no draft");
	check_int(access(path_tmp, F_OK), -1, "#36 a normal exit leaves no temporary copy");

	// A draft path that cannot be created is reported without disturbing the session
	snprintf(BBS_username, sizeof(BBS_username), "%s", "bad/sub");
	p_ed = editor_data_load("path fails\n");
	reset_keys();
	reset_screen_log();
	push_keys("X");
	ret = editor_display(p_ed);
	check_int(ret, KEY_NULL, "#36 an uncreatable draft path still returns when input ends");
	editor_data_cleanup(p_ed);
	check_int(access("var/edit_temp/bad/sub", F_OK), -1, "#36 no draft is created under a missing path");

	p_ed = editor_data_load("");
	reset_keys();
	reset_screen_log();
	push_key(Ctrl('W'));
	ret = editor_display(p_ed);
	check_int(ret, Ctrl('W'), "#36 an empty editor with an uncreatable draft path skips the offer");
	editor_data_cleanup(p_ed);
	BBS_username[0] = '\0';

	// A write failure on the temporary draft removes it and leaves no draft behind
	if (access("/dev/full", W_OK) == 0)
	{
		static const char fail_path[] = "var/edit_temp/tst_full";
		static const char fail_tmp[] = "var/edit_temp/tst_full.tmp";

		unlink(fail_path);
		unlink(fail_tmp);
		if (symlink("/dev/full", fail_tmp) == 0)
		{
			snprintf(BBS_username, sizeof(BBS_username), "%s", "tst_full");
			p_ed = editor_data_load("disk full\n");
			reset_keys();
			reset_screen_log();
			push_keys("X");
			ret = editor_display(p_ed);
			check_int(ret, KEY_NULL, "#36 a failed draft write still returns when input ends");
			editor_data_cleanup(p_ed);
			check_int(access(fail_tmp, F_OK), -1, "#36 a failed draft write removes the temporary copy");
			check_int(access(fail_path, F_OK), -1, "#36 a failed draft write leaves no draft");
			BBS_username[0] = '\0';
		}
		unlink(fail_tmp);
	}

	unlink(path);
	unlink(path_tmp);
	unlink(path_bak);
	rmdir("var/edit_temp");
	rmdir("var");
	BBS_username[0] = '\0';

	printf("Completed testing #36: %d of %d checks passed\n", check_count - failed_count, check_count);
}

// Key replay for cursor-control aliases, four-byte UTF-8 input, Backspace at a wrapped display
// line start, deletes that scroll the window, block marks shifted by a delete, and page bounds
static void test_key_replay_gaps(void)
{
	EDITOR_DATA *p_ed;
	char text[1024];
	char expected[1024];
	char *p;
	char emoji_expected[] = "a\xf0\x9f\x98\x80";
	int ret;
	int i;

	printf("Testing #37 ...\n");

	// Ctrl-S and KEY_CTRL_LEFT return to the start of the current line
	p_ed = editor_data_load("abc\ndef");
	reset_keys();
	push_key(KEY_DOWN);
	push_key(KEY_RIGHT);
	push_key(KEY_RIGHT);
	push_key(Ctrl('S'));
	push_keys("X");
	push_key(Ctrl('W'));
	ret = editor_display(p_ed);
	check_int(ret, Ctrl('W'), "#37 editor exits after Ctrl-S");
	check_str(save_joined(p_ed, "#37 Ctrl-S"), "abc\nXdef", "#37 Ctrl-S moves to column 1");
	check_model(p_ed, "#37 after Ctrl-S");
	editor_data_cleanup(p_ed);

	p_ed = editor_data_load("abcd");
	reset_keys();
	for (i = 0; i < 3; i++)
	{
		push_key(KEY_RIGHT);
	}
	push_key(KEY_CTRL_LEFT);
	push_keys("Z");
	push_key(Ctrl('W'));
	ret = editor_display(p_ed);
	check_int(ret, Ctrl('W'), "#37 editor exits after KEY_CTRL_LEFT");
	check_str(save_joined(p_ed, "#37 KEY_CTRL_LEFT"), "Zabcd", "#37 KEY_CTRL_LEFT moves to column 1");
	check_model(p_ed, "#37 after KEY_CTRL_LEFT");
	editor_data_cleanup(p_ed);

	// KEY_CTRL_RIGHT and Ctrl-E on the first and on the last line
	p_ed = editor_data_load("abc\ndef");
	reset_keys();
	push_key(KEY_CTRL_RIGHT);
	push_keys("!");
	push_key(Ctrl('W'));
	ret = editor_display(p_ed);
	check_int(ret, Ctrl('W'), "#37 editor exits after KEY_CTRL_RIGHT");
	check_str(save_joined(p_ed, "#37 KEY_CTRL_RIGHT"), "abc!\ndef", "#37 KEY_CTRL_RIGHT goes to the line end");
	check_model(p_ed, "#37 after KEY_CTRL_RIGHT");
	editor_data_cleanup(p_ed);

	p_ed = editor_data_load("abc\ndef");
	reset_keys();
	push_key(KEY_DOWN);
	push_key(Ctrl('E'));
	push_keys("?");
	push_key(Ctrl('W'));
	ret = editor_display(p_ed);
	check_int(ret, Ctrl('W'), "#37 editor exits after Ctrl-E on the last line");
	check_str(save_joined(p_ed, "#37 Ctrl-E last line"), "abc\ndef?", "#37 Ctrl-E reaches the end of the last line");
	check_model(p_ed, "#37 after Ctrl-E on the last line");
	editor_data_cleanup(p_ed);

	// Ctrl-B / KEY_CTRL_DOWN and KEY_CTRL_UP on a short and on a long document
	p_ed = editor_data_load("abc");
	reset_keys();
	push_key(Ctrl('B'));
	push_key(KEY_CTRL_UP);
	push_key(Ctrl('W'));
	ret = editor_display(p_ed);
	check_int(ret, Ctrl('W'), "#37 editor exits after Ctrl-B/Ctrl-Up on a short document");
	check_int(moveto_row, 1, "#37 short document stays on row 1");
	check_str(save_joined(p_ed, "#37 short Ctrl-B"), "abc", "#37 short document unchanged");
	check_model(p_ed, "#37 after short Ctrl-B/Up");
	editor_data_cleanup(p_ed);

	p = text;
	for (i = 0; i < 30; i++)
	{
		p += snprintf(p, sizeof(text) - (size_t)(p - text), "line%02d\n", i);
	}
	p_ed = editor_data_load(text);
	reset_keys();
	push_key(KEY_CTRL_DOWN);
	push_key(Ctrl('W'));
	ret = editor_display(p_ed);
	check_int(ret, Ctrl('W'), "#37 editor exits after KEY_CTRL_DOWN");
	check_int(moveto_row, screen_rows - 1, "#37 KEY_CTRL_DOWN moves to the bottom screen row");
	check_model(p_ed, "#37 after KEY_CTRL_DOWN");
	editor_data_cleanup(p_ed);

	p_ed = editor_data_load(text);
	reset_keys();
	push_key(KEY_CTRL_DOWN);
	push_key(Ctrl('T'));
	push_key(Ctrl('W'));
	ret = editor_display(p_ed);
	check_int(ret, Ctrl('W'), "#37 editor exits after Ctrl-Down/Ctrl-T");
	check_int(moveto_row, 1, "#37 Ctrl-T returns to the top screen row");
	check_model(p_ed, "#37 after Ctrl-Down/Ctrl-T");
	editor_data_cleanup(p_ed);

	// Four-byte UTF-8 character and its incomplete timeout
	use_fixed_width(1);
	p_ed = editor_data_load("a");
	reset_keys();
	push_key(Ctrl('E'));
	push_key(0xf0);
	push_key(0x9f);
	push_key(0x98);
	push_key(0x80);
	push_key(0);
	push_key(Ctrl('W'));
	ret = editor_display(p_ed);
	check_int(ret, Ctrl('W'), "#37 editor exits after a four-byte character");
	check_str(save_joined(p_ed, "#37 four-byte UTF-8"), emoji_expected, "#37 four-byte UTF-8 character is stored whole");
	check_model(p_ed, "#37 after a four-byte character");
	editor_data_cleanup(p_ed);

	p_ed = editor_data_load("a");
	reset_keys();
	push_key(Ctrl('E'));
	push_key(0xf0);
	push_key(0x9f);
	push_key(KEY_TIMEOUT);
	ret = editor_display(p_ed);
	check_int(ret, KEY_TIMEOUT, "#37 incomplete four-byte character times out");
	check_str(save_joined(p_ed, "#37 incomplete four-byte"), "a", "#37 incomplete four-byte character is dropped");
	check_model(p_ed, "#37 after incomplete four-byte character");
	editor_data_cleanup(p_ed);

	// Backspace at the start of the second display line of a wrapped data line
	memset(text, 'A', 80);
	memset(text + 80, 'B', 80);
	text[160] = '\0';
	p_ed = editor_data_load(text);
	check_int(dl_total(p_ed), 2, "#37 160 chars wrap to two display lines");
	reset_keys();
	push_key(KEY_DOWN);
	push_key(BACKSPACE);
	push_key(Ctrl('W'));
	ret = editor_display(p_ed);
	check_int(ret, Ctrl('W'), "#37 editor exits after Backspace on a wrapped row");
	memset(expected, 'A', 79);
	memset(expected + 79, 'B', 80);
	expected[159] = '\0';
	check_str(save_joined(p_ed, "#37 wrapped Backspace"), expected,
			  "#37 Backspace at the start of a wrapped row removes the previous character");
	check_model(p_ed, "#37 after wrapped Backspace");
	editor_data_cleanup(p_ed);
	restore_fixed_width();

	// Deleting the last line of a scrolling document compensates the window position
	p = text;
	for (i = 0; i < 29; i++)
	{
		p += snprintf(p, sizeof(text) - (size_t)(p - text), "line%02d\n", i);
	}
	snprintf(p, sizeof(text) - (size_t)(p - text), "line29");
	snprintf(expected, sizeof(expected), "%.*s", (int)(p - text), text);
	p_ed = editor_data_load(text);
	reset_keys();
	push_key(KEY_END);
	push_key(Ctrl('Y'));
	push_key(Ctrl('W'));
	ret = editor_display(p_ed);
	check_int(ret, Ctrl('W'), "#37 editor exits after deleting the last line");
	check_str(save_joined(p_ed, "#37 delete last line"), expected, "#37 deleting the last line removes it");
	check_model(p_ed, "#37 after deleting the last line");
	editor_data_cleanup(p_ed);

	// A block mark is shifted by deleting a character inside it
	p_ed = editor_data_load("abcdef");
	reset_keys();
	push_esc('h');
	for (i = 0; i < 3; i++)
	{
		push_key(KEY_RIGHT);
	}
	push_esc('t');
	push_key(BACKSPACE);
	push_esc('k');
	push_key(Ctrl('W'));
	ret = editor_display(p_ed);
	check_int(ret, Ctrl('W'), "#37 editor exits after deleting inside a block");
	check_str(save_joined(p_ed, "#37 block delete"), "abdef", "#37 deleting inside a marked block removes the character");
	check_model(p_ed, "#37 after deleting inside a block");
	editor_data_cleanup(p_ed);

	// PgUp/PgDn at the document bounds
	p_ed = editor_data_load("one\ntwo\nthree\nfour\nfive");
	reset_keys();
	push_key(KEY_DOWN);
	push_key(KEY_DOWN);
	push_key(KEY_PGUP);
	push_key(KEY_PGDN);
	push_key(Ctrl('W'));
	ret = editor_display(p_ed);
	check_int(ret, Ctrl('W'), "#37 editor exits after page keys on a short document");
	check_str(save_joined(p_ed, "#37 short page keys"), "one\ntwo\nthree\nfour\nfive",
			  "#37 short document page keys keep the text");
	check_model(p_ed, "#37 after short page keys");
	editor_data_cleanup(p_ed);

	p = text;
	for (i = 0; i < 30; i++)
	{
		p += snprintf(p, sizeof(text) - (size_t)(p - text), "line%02d\n", i);
	}
	p_ed = editor_data_load(text);
	reset_keys();
	push_key(KEY_PGDN);
	push_key(KEY_PGDN);
	push_key(KEY_PGUP);
	push_key(KEY_PGUP);
	push_key(Ctrl('W'));
	ret = editor_display(p_ed);
	check_int(ret, Ctrl('W'), "#37 editor exits after page keys on a long document");
	check_str(save_joined(p_ed, "#37 long page keys"), text, "#37 long document page keys keep the text");
	check_model(p_ed, "#37 after long page keys");
	editor_data_cleanup(p_ed);

	// Home/End on a short document
	p_ed = editor_data_load("abc\ndef");
	reset_keys();
	push_key(KEY_HOME);
	push_key(KEY_HOME);
	push_key(KEY_END);
	push_keys("!");
	push_key(Ctrl('W'));
	ret = editor_display(p_ed);
	check_int(ret, Ctrl('W'), "#37 editor exits after Home/End on a short document");
	check_str(save_joined(p_ed, "#37 short Home/End"), "abc\ndef!", "#37 End appends on the last line");
	check_model(p_ed, "#37 after short Home/End");
	editor_data_cleanup(p_ed);

	// Arrow/step motion across UTF-8 characters and a line break, and deleting a wide character
	use_fixed_width(1);
	p_ed = editor_data_load("a");
	reset_keys();
	push_key(Ctrl('E'));
	push_key(0xf0);
	push_key(0x9f);
	push_key(0x98);
	push_key(0x80);
	push_key(KEY_LEFT);
	push_key(KEY_LEFT);
	push_keys("X");
	push_key(Ctrl('W'));
	ret = editor_display(p_ed);
	check_int(ret, Ctrl('W'), "#37 editor exits after stepping over a four-byte character");
	{
		char expected_left[] = "Xa\xf0\x9f\x98\x80";

		check_str(save_joined(p_ed, "#37 step left over UTF-8"), expected_left,
				  "#37 KEY_LEFT steps back over the four-byte character and the ASCII before it");
	}
	check_model(p_ed, "#37 after stepping over UTF-8");
	editor_data_cleanup(p_ed);

	p_ed = editor_data_load("\xe4\xb8\xad" "a");
	reset_keys();
	push_key(Ctrl('E'));
	push_key(KEY_LEFT);
	push_key(BACKSPACE);
	push_key(Ctrl('W'));
	ret = editor_display(p_ed);
	check_int(ret, Ctrl('W'), "#37 editor exits after Backspace on a wide character");
	check_str(save_joined(p_ed, "#37 wide Backspace"), "a", "#37 Backspace removes the whole wide character");
	check_model(p_ed, "#37 after wide Backspace");
	editor_data_cleanup(p_ed);

	p_ed = editor_data_load("a");
	reset_keys();
	push_key(Ctrl('E'));
	push_key(0xf0);
	push_key(0x9f);
	push_key(KEY_NULL);
	ret = editor_display(p_ed);
	check_int(ret, KEY_NULL, "#37 incomplete four-byte character ends on EOF");
	check_str(save_joined(p_ed, "#37 incomplete four-byte EOF"), "a", "#37 EOF drops the partial character");
	check_model(p_ed, "#37 after incomplete four-byte EOF");
	editor_data_cleanup(p_ed);
	restore_fixed_width();

	p_ed = editor_data_load("abc\ndef");
	reset_keys();
	push_key(Ctrl('E'));
	push_key(KEY_RIGHT);
	push_keys("X");
	push_key(Ctrl('W'));
	ret = editor_display(p_ed);
	check_int(ret, Ctrl('W'), "#37 editor exits after stepping across a line break");
	check_str(save_joined(p_ed, "#37 right across line"), "abc\nXdef", "#37 KEY_RIGHT from the end of a line enters the next line");
	check_model(p_ed, "#37 after stepping across a line break");
	editor_data_cleanup(p_ed);

	printf("Completed testing #37\n");
}

int main(void)
{
	if (log_begin("~test_editor.log", "~test_editor_error.log") < 0)
	{
		printf("Open log error\n");
		return -1;
	}

	log_common_redir(STDOUT_FILENO);
	log_error_redir(STDERR_FILENO);

	if (setlocale(LC_ALL, "en_US.UTF-8") == NULL)
	{
		printf("WARNING: setlocale(LC_ALL, en_US.UTF-8) failed, wide character tests may differ\n");
	}

	// The preview renders through the real LML, whose tag dictionary lives in a trie pool: an
	// empty file is the backing store, as in test_article_cache
	{
		FILE *fp = fopen(TRIE_SHM_FILE, "w");

		if (fp == NULL)
		{
			printf("fopen(%s) error\n", TRIE_SHM_FILE);

			return -1;
		}
		fclose(fp);
	}

	if (trie_dict_init(TRIE_SHM_FILE, TRIE_NODE_PER_POOL) < 0)
	{
		printf("trie_dict_init() failed\n");

		return -1;
	}

	if (lml_init() < 0)
	{
		printf("lml_init() error\n");

		return -1;
	}

	test_pool_lifecycle();
	test_load_save();
	test_wrapping();
	test_insert_in_place();
	test_insert_line_break();
	test_insert_over_length();
	test_data_line_capacity();
	test_delete();
	test_display_line_limit();
	test_last_line_reserve();
	test_display_typing();
	test_display_navigation();
	test_data_line_blocks();
	test_last_line_reserve_wide();
	test_resize_reflow();
	test_display_esc();
	test_display_wide_esc();
	test_load_zero_width();
	test_width_snapshot();
	test_render_flush();
	test_line_limit_refusal();
	test_status_row_cleared();
	test_status_row_growth();
	test_status_row_scroll();
	test_scroll_region_savings();
	test_region_bottom_no_scroll();
	test_status_paint_merged();
	test_single_key_no_page_clear();
	test_line_limit_logging();
	test_clamp_logging();
	test_cap_above_last_line();
	test_overwrite_enter_at_cap();
	test_cap_burst_names_the_caret_row();
	test_ansi_preview();
	test_block_edit();
	test_recovery();
	test_key_replay_gaps();

	// Every document of the suite is closed above, so this releases the pools themselves and
	// LeakSanitizer only has the log files left to complain about
	editor_memory_pool_cleanup();
	lml_cleanup();
	trie_dict_cleanup();
	unlink(TRIE_SHM_FILE);

	if (failed_count > 0)
	{
		printf("Failed: %d of %d checks\n", failed_count, check_count);

		return -1;
	}

	printf("Done\n");

	log_end();
	unlink("~test_editor.log");
	unlink("~test_editor_error.log");
	return 0;
}
