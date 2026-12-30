/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * editor
 *   - user interactive full-screen text editor
 *
 * Copyright (C) 2004-2005, 2025-2026  Ling YE <leaflet@leafok.com>
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "backend.h"
#include "bbs.h"
#include "common.h"
#include "editor.h"
#include "io.h"
#include "lml.h"
#include "link_page.h"
#include "log.h"
#include "login.h"
#include "memory_pool.h"
#include "str_process.h"
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <wchar.h>
#include <sys/param.h>

enum _editor_constant_t
{
	EDITOR_MEM_POOL_LINE_PER_CHUNK = 1000,
	EDITOR_MEM_POOL_CHUNK_LIMIT = (MAX_EDITOR_DATA_LINES / EDITOR_MEM_POOL_LINE_PER_CHUNK + 1),

	// Room for the ANSI sequence of an ESC colour command, the longest being ESC[3?m / ESC[4?m
	EDITOR_ESC_SEQ_LEN = 8,

	// One copied block, and the keyboard queue a paste is fed through
	EDITOR_CLIP_MAX_LEN = 64 * 1024,
};

// ESC commands of the Firebird BBS editor that this editor handles. F / B ask for the colour
// of the text to follow, R restores the default colour, P previews the text with its colours,
// H / T / K / C / V mark, clear, copy and paste a block, and E is the refusal of a bad answer
enum _editor_esc_t
{
	EDITOR_ESC_NONE = 0,
	EDITOR_ESC_FG = 'F',
	EDITOR_ESC_BG = 'B',
	EDITOR_ESC_PREVIEW = 'P',
	EDITOR_ESC_BLOCK_BEGIN = 'H',
	EDITOR_ESC_BLOCK_END = 'T',
	EDITOR_ESC_BLOCK_CLEAR = 'K',
	EDITOR_ESC_BLOCK_COPY = 'C',
	EDITOR_ESC_BLOCK_PASTE = 'V',
	EDITOR_ESC_BLOCK_DELETE = 'D',
	EDITOR_ESC_ERR = 'E',
};

// What the editor loop is to do with a key after the ESC handling has seen it
enum _editor_esc_action_t
{
	EDITOR_ESC_CONTINUE = 0, // The key is no ESC input: handle it as a normal key
	EDITOR_ESC_BREAK,		 // A question or its refusal changed: redraw the status bar
	EDITOR_ESC_SWALLOW,		 // The key belongs to no ESC command: throw it away
	EDITOR_ESC_RUN_PREVIEW,	 // Show the preview now, then repaint the editor behind it
	EDITOR_ESC_RUN_BLOCK,	 // Run a block command, then repaint the text area
};

static const char EDITOR_ESC_DISPLAY_STR[] = "\033[32m*\033[m";

// The block highlight: reverse video for the marked bytes, and the attribute off again after them.
// 27m only clears reverse, so the text's own colours stay as they were
static const char EDITOR_REVERSE_VIDEO_ON[] = "\033[7m";
static const char EDITOR_REVERSE_VIDEO_OFF[] = "\033[27m";

static MEMORY_POOL *p_mp_data_line;
static MEMORY_POOL *p_mp_editor_data;

int editor_memory_pool_init(void)
{
	if (p_mp_data_line != NULL || p_mp_editor_data != NULL)
	{
		log_error("Editor mem pool already initialized");
		return -1;
	}

	p_mp_data_line = memory_pool_init(MAX_EDITOR_DATA_LINE_LENGTH, EDITOR_MEM_POOL_LINE_PER_CHUNK, EDITOR_MEM_POOL_CHUNK_LIMIT);
	if (p_mp_data_line == NULL)
	{
		log_error("Memory pool init error");
		return -2;
	}

	p_mp_editor_data = memory_pool_init(sizeof(EDITOR_DATA), 1, 1);
	if (p_mp_editor_data == NULL)
	{
		log_error("Memory pool init error");
		return -3;
	}

	return 0;
}

void editor_memory_pool_cleanup(void)
{
	if (p_mp_data_line != NULL)
	{
		memory_pool_cleanup(p_mp_data_line);
		p_mp_data_line = NULL;
	}

	if (p_mp_editor_data != NULL)
	{
		memory_pool_cleanup(p_mp_editor_data);
		p_mp_editor_data = NULL;
	}
}

static void editor_data_free_lines(EDITOR_DATA *p_editor_data);

static EDITOR_DATA *editor_data_load_into(EDITOR_DATA *p_editor_data, const char *p_data, int cols)
{
	char *p_data_line = NULL;
	long line_offsets[MAX_EDITOR_DATA_LINES + 1];
	long current_data_line_length = 0;
	long last_lf_dl;
	long i;
	int j;

	p_editor_data->cols = cols;
	p_editor_data->utf8_fixed_width = UTF8_fixed_width;
	p_editor_data->display_line_total = split_data_lines_mode(p_data, cols, line_offsets, MAX_EDITOR_DATA_LINES + 1,
															  0, p_editor_data->display_line_widths,
															  p_editor_data->utf8_fixed_width);

	// The last display line whose source content ends in a line feed marks the end of the
	// last closed logical line. Any display line past it belongs to an unclosed tail, whose
	// block boundary must not gain a line feed it did not come with.
	last_lf_dl = -1;

	for (i = 0; i < p_editor_data->display_line_total; i++)
	{
		if (line_offsets[i + 1] > line_offsets[i] && p_data[line_offsets[i + 1] - 1] == '\n')
		{
			last_lf_dl = i;
		}
	}

	for (i = 0; i < p_editor_data->display_line_total; i++)
	{
		p_editor_data->display_line_lengths[i] = line_offsets[i + 1] - line_offsets[i];

		// Two bytes of the block stay free, so that splitting this data line at its end has
		// room for the line feed and the terminator it writes behind the text
		if (i == 0 ||
			current_data_line_length + p_editor_data->display_line_lengths[i] + 2 > MAX_EDITOR_DATA_LINE_LENGTH ||
			(p_editor_data->display_line_lengths[i - 1] > 0 && p_editor_data->p_display_lines[i - 1][p_editor_data->display_line_lengths[i - 1] - 1] == '\n'))
		{
			if (i > 0 &&
				current_data_line_length + p_editor_data->display_line_lengths[i] + 2 > MAX_EDITOR_DATA_LINE_LENGTH &&
				p_editor_data->display_line_lengths[i - 1] > 0 &&
				p_editor_data->p_display_lines[i - 1][p_editor_data->display_line_lengths[i - 1] - 1] != '\n' &&
				i <= last_lf_dl)
			{
				// Add line ending to prior display line (data line)
				p_editor_data->p_display_lines[i - 1][p_editor_data->display_line_lengths[i - 1]] = '\n';
				p_editor_data->display_line_lengths[i - 1]++;
				p_editor_data->display_line_widths[i - 1]++;
				p_editor_data->p_display_lines[i - 1][p_editor_data->display_line_lengths[i - 1]] = '\0';
			}

			// Allocate new data line
			p_data_line = memory_pool_alloc(p_mp_data_line);
			if (p_data_line == NULL)
			{
				log_error("memory_pool_alloc() error: i = %ld", i);
				// Cleanup the data lines that this loop has filled in, and only those
				p_editor_data->display_line_total = i;
				editor_data_free_lines(p_editor_data);
				return NULL;
			}

			p_editor_data->p_display_lines[i] = p_data_line;
			current_data_line_length = 0;
		}
		else
		{
			p_editor_data->p_display_lines[i] = p_editor_data->p_display_lines[i - 1] + p_editor_data->display_line_lengths[i - 1];
		}

		memcpy(p_editor_data->p_display_lines[i], p_data + line_offsets[i], (size_t)p_editor_data->display_line_lengths[i]);
		current_data_line_length += p_editor_data->display_line_lengths[i];

		// Convert \t to single space
		for (j = 0; j < p_editor_data->display_line_lengths[i]; j++)
		{
			if (p_editor_data->p_display_lines[i][j] == '\t')
			{
				p_editor_data->p_display_lines[i][j] = ' ';
			}
		}

		// Trim \n from last line
		if (i + 1 == p_editor_data->display_line_total &&
			p_editor_data->display_line_lengths[i] > 0 &&
			p_editor_data->p_display_lines[i][p_editor_data->display_line_lengths[i] - 1] == '\n')
		{
			p_editor_data->display_line_lengths[i]--;
			p_editor_data->display_line_widths[i]--;
			current_data_line_length--;
		}
		p_data_line[current_data_line_length] = '\0';
	}

	memset(p_editor_data->p_display_lines + p_editor_data->display_line_total, 0,
		   (size_t)(MAX_EDITOR_DATA_LINES - p_editor_data->display_line_total) * sizeof(p_editor_data->p_display_lines[0]));

	return p_editor_data;
}

EDITOR_DATA *editor_data_load(const char *p_data)
{
	EDITOR_DATA *p_editor_data;

	if (p_data == NULL)
	{
		log_error("NULL pointer error");
		return NULL;
	}

	if (p_mp_data_line == NULL || p_mp_editor_data == NULL)
	{
		if (editor_memory_pool_init() < 0)
		{
			log_error("editor_memory_pool_init() error");
			return NULL;
		}
	}

	p_editor_data = memory_pool_alloc(p_mp_editor_data);
	if (p_editor_data == NULL)
	{
		log_error("memory_pool_alloc() error");
		return NULL;
	}

	if (editor_data_load_into(p_editor_data, p_data, screen_cols) == NULL)
	{
		memory_pool_free(p_mp_editor_data, p_editor_data);
		return NULL;
	}

	return p_editor_data;
}

int editor_data_reload(EDITOR_DATA *p_editor_data, int cols)
{
	char *p_data;
	size_t data_len;
	long len;
	long i;
	int old_cols;

	if (p_editor_data == NULL)
	{
		log_error("NULL pointer error");
		return -1;
	}

	old_cols = p_editor_data->cols;

	if (cols < SCREEN_COLS_MIN || cols > SCREEN_COLS_MAX || cols == old_cols)
	{
		return 0;
	}

	data_len = 0;
	for (i = 0; i < p_editor_data->display_line_total; i++)
	{
		data_len += (size_t)p_editor_data->display_line_lengths[i];
	}

	p_data = malloc(data_len + 1);
	if (p_data == NULL)
	{
		log_error("malloc(len=%zu) error: OOM", data_len + 1);
		return -1;
	}

	len = editor_data_save(p_editor_data, p_data, data_len + 1);
	if (len < 0)
	{
		log_error("editor_data_save() error: %ld", len);
		free(p_data);
		return -1;
	}

	editor_data_free_lines(p_editor_data);

	if (editor_data_load_into(p_editor_data, p_data, cols) == NULL)
	{
		log_error("Reload at %d columns failed, restoring %d columns", cols, old_cols);

		if (editor_data_load_into(p_editor_data, p_data, old_cols) == NULL)
		{
			log_error("Reload at %d columns failed as well", old_cols);
			free(p_data);
			return -2;
		}

		free(p_data);
		return -1;
	}

	free(p_data);

	return 0;
}

long editor_data_save(const EDITOR_DATA *p_editor_data, char *p_data, size_t buf_len)
{
	long current_pos = 0;
	long i;

	if (p_editor_data == NULL || p_data == NULL)
	{
		log_error("NULL pointer error");
		return -1;
	}

	for (i = 0; i < p_editor_data->display_line_total; i++)
	{
		if (current_pos + p_editor_data->display_line_lengths[i] + 1 > buf_len)
		{
			log_error("Data buffer not longer enough %ld > %zu", current_pos + p_editor_data->display_line_lengths[i] + 1, buf_len);
			p_data[current_pos] = '\0';
			return -2;
		}

		memcpy(p_data + current_pos, p_editor_data->p_display_lines[i], (size_t)p_editor_data->display_line_lengths[i]);
		current_pos += p_editor_data->display_line_lengths[i];
	}

	p_data[current_pos] = '\0';

	return current_pos;
}

static void editor_data_free_lines(EDITOR_DATA *p_editor_data)
{
	char *p_data_line = NULL;
	long i;

	for (i = 0; i < p_editor_data->display_line_total; i++)
	{
		if (p_data_line == NULL)
		{
			p_data_line = p_editor_data->p_display_lines[i];
		}

		// A data line ends either with the line feed of its last display line, or where the
		// display lines stop pointing into it: a logical line longer than one block is stored
		// in several of them and every one has to come back to the pool
		if (i + 1 < p_editor_data->display_line_total &&
			p_editor_data->p_display_lines[i + 1] != p_editor_data->p_display_lines[i] + p_editor_data->display_line_lengths[i])
		{
			memory_pool_free(p_mp_data_line, p_data_line);
			p_data_line = NULL;

			continue;
		}

		if (p_editor_data->display_line_lengths[i] > 0 &&
			p_editor_data->p_display_lines[i][p_editor_data->display_line_lengths[i] - 1] == '\n')
		{
			memory_pool_free(p_mp_data_line, p_data_line);
			p_data_line = NULL;
		}
	}

	if (p_data_line != NULL)
	{
		memory_pool_free(p_mp_data_line, p_data_line);
	}
}

void editor_data_cleanup(EDITOR_DATA *p_editor_data)
{
	if (p_editor_data == NULL)
	{
		return;
	}

	editor_data_free_lines(p_editor_data);

	memory_pool_free(p_mp_editor_data, p_editor_data);
}

// A data line is one block of MAX_EDITOR_DATA_LINE_LENGTH bytes, and a logical line longer
// than that is stored in several of them, so it ends where the text reaches a line feed and
// where the display line behind it does not continue in the same block.
static int is_data_line_end(const EDITOR_DATA *p_editor_data, long i)
{
	char *p_display_line = p_editor_data->p_display_lines[i];
	long len = p_editor_data->display_line_lengths[i];

	if (p_display_line == NULL || len < 0)
	{
		return 1;
	}

	if (len > 0 && p_display_line[len - 1] == '\n')
	{
		return 1;
	}

	return i + 1 >= p_editor_data->display_line_total ||
		   p_editor_data->p_display_lines[i + 1] != p_display_line + len;
}

static int is_line_feed_end(const EDITOR_DATA *p_editor_data, long i)
{
	char *p_display_line = p_editor_data->p_display_lines[i];
	long len = p_editor_data->display_line_lengths[i];

	return len > 0 && p_display_line != NULL && p_display_line[len - 1] == '\n';
}

// The data line (one pool block) a display line belongs to, measured block-relatively.
//
// len and offset count inside that block, which is the only block a caller may write to, and
// last_dl is its last display line. A data line that ends on a line feed keeps one free byte behind
// its text while one that does not keeps two, because a split writes a break behind the cursor; the
// caller uses lf_ending to pick which of those reserves applies. With back_scan off, the walk starts
// at `display_line` itself, which is how a caller measures the data line *after* the cursor's one.
static void editor_data_line_of(const EDITOR_DATA *p_editor_data, long display_line, long offset, int back_scan, char **p_block, long *p_len, long *p_offset, long *p_last_dl, int *p_lf_ending)
{
	long head_len = 0;
	long i;

	*p_block = p_editor_data->p_display_lines[display_line];
	*p_last_dl = p_editor_data->display_line_total - 1;
	*p_lf_ending = 0;

	if (back_scan)
	{
		for (i = display_line - 1; i >= 0; i--)
		{
			if (is_data_line_end(p_editor_data, i)) // reach end of prior data line
			{
				break;
			}

			head_len += p_editor_data->display_line_lengths[i];
			*p_block = p_editor_data->p_display_lines[i];
		}
	}

	*p_offset = head_len + offset;

	// the data line is what the back scan found before this display line plus the lines up to its end
	for (i = display_line; i < p_editor_data->display_line_total; i++)
	{
		head_len += p_editor_data->display_line_lengths[i];

		if (is_data_line_end(p_editor_data, i)) // reach end of current data line
		{
			*p_last_dl = i;
			*p_lf_ending = is_line_feed_end(p_editor_data, i);
			break;
		}
	}

	*p_len = head_len;
}

// Bytes in the UTF-8 character whose lead byte is head (1 when it is not a lead byte). Two sites need
// this count and used to spell the same loop differently, which reads like a bug even when it is not.
static int editor_utf8_seq_len(char head)
{
	int str_len = 0;
	char c = (char)(head & 0xf0);

	while (c & 0x80)
	{
		str_len++;
		c = (char)((c & 0x7f) << 1);
	}

	return str_len;
}

// The break a split writes behind the cursor is the line feed that the data line already ends on when
// nothing of it follows the cursor there, so the old data line keeps its text as it is: there is no byte
// left for a break once that line feed reaches the last byte of the block either.
static void editor_split_break(EDITOR_DATA *p_editor_data, long display_line, long offset, long break_at, long len_data_line, long offset_data_line, const char *p_str, char *p_new_line)
{
	if (len_data_line == offset_data_line && offset >= p_editor_data->display_line_lengths[display_line] &&
		is_line_feed_end(p_editor_data, display_line))
	{
		if (p_str[0] == CR)
		{
			p_new_line[0] = '\n';
			p_new_line[1] = '\0';
		}

		return;
	}

	// Add line ending to current display line (data line)
	p_editor_data->p_display_lines[display_line][break_at] = '\n';
	p_editor_data->p_display_lines[display_line][break_at + 1] = '\0';
	p_editor_data->display_line_lengths[display_line] = break_at + 1;
}

// Store one re-split display line into the model and report whether it closed the data line with a line
// feed, which is where the caller stops.
static int editor_apply_split_line(EDITOR_DATA *p_editor_data, long display_line, char *p_data_line, const long *line_offsets, const int *line_widths, long i)
{
	p_editor_data->display_line_lengths[display_line] = line_offsets[i + 1] - line_offsets[i];
	p_editor_data->display_line_widths[display_line] = line_widths[i];
	p_editor_data->p_display_lines[display_line] =
		(i == 0
			 ? p_data_line
			 : (p_editor_data->p_display_lines[display_line - 1] + p_editor_data->display_line_lengths[display_line - 1]));

	return (p_editor_data->display_line_lengths[display_line] > 0 &&
			p_editor_data->p_display_lines[display_line][p_editor_data->display_line_lengths[display_line] - 1] == '\n');
}

int editor_data_insert(EDITOR_DATA *p_editor_data, long *p_display_line, long *p_offset,
					   const char *str, int str_len, long *p_last_updated_line)
{
	long display_line = *p_display_line;
	long offset = *p_offset;
	char *p_data_line = NULL;
	long len_data_line;
	long offset_data_line;
	long last_display_line; // of data line
	long line_offsets[MAX_EDITOR_DATA_LINE_LENGTH + 1];
	int line_widths[MAX_EDITOR_DATA_LINE_LENGTH + 1];
	long split_line_total;
	long i;
	int len;
	int eol;
	int display_len;
	int lf_ending = 0;
	// One line a second rather than one per keystroke: every key after a cap breach meets the same wall.
	// This clock belongs to the truncation branch below, which returns 0 and so leaves no other trace of the
	// tail it drops. The refusal above and the over-length clamp at the end each keep their own, because one
	// clock for two events lets whichever spoke first swallow the other.
	static time_t trunc_report_tm = 0;

	if (p_editor_data == NULL || p_last_updated_line == NULL)
	{
		log_error("NULL pointer error");
		return -1;
	}

	editor_data_line_of(p_editor_data, display_line, offset, 1, &p_data_line, &len_data_line,
						&offset_data_line, &last_display_line, &lf_ending);

	// Split current data line if over-length
	if (len_data_line + str_len + (lf_ending && offset_data_line < len_data_line ? 1 : 2) > MAX_EDITOR_DATA_LINE_LENGTH || str[0] == CR)
	{
		if (p_editor_data->display_line_total >= MAX_EDITOR_DATA_LINES)
		{
			// One of the two walls; the other breaks out of the display-line insertion below.
			static time_t reach_report_tm = 0;
			time_t now_tm = time(NULL);

			if (now_tm != reach_report_tm)
			{
				reach_report_tm = now_tm;
				log_error("Split line error, display_line_total(%ld) reach limit(%d)",
						  p_editor_data->display_line_total, MAX_EDITOR_DATA_LINES);
			}

			return -2;
		}

		// Allocate new data line
		p_data_line = memory_pool_alloc(p_mp_data_line);
		if (p_data_line == NULL)
		{
			log_error("memory_pool_alloc() error");
			return -2;
		}

		if (offset_data_line + str_len + (lf_ending ? 1 : 2) >= MAX_EDITOR_DATA_LINE_LENGTH || str[0] == CR)
		{
			if (str[0] == CR)
			{
				str_len = 0;
			}

			// Copy str to new data line
			memcpy(p_data_line, str, (size_t)str_len);

			// Copy rest part of current data line to new data line
			memcpy(p_data_line + str_len,
				   p_editor_data->p_display_lines[display_line] + offset,
				   (size_t)(len_data_line - offset_data_line));

			p_data_line[str_len + len_data_line - offset_data_line] = '\0';

			editor_split_break(p_editor_data, display_line, offset, offset, len_data_line, offset_data_line, str, p_data_line);

			*p_display_line = display_line + 1;
			*p_offset = str_len;
		}
		else
		{
			// Copy rest part of current data line to new data line
			memcpy(p_data_line,
				   p_editor_data->p_display_lines[display_line] + offset,
				   (size_t)(len_data_line - offset_data_line));

			p_data_line[len_data_line - offset_data_line] = '\0';

			// Append str to current display line
			memcpy(p_editor_data->p_display_lines[display_line] + offset, str, (size_t)str_len);

			editor_split_break(p_editor_data, display_line, offset, offset + str_len, len_data_line, offset_data_line, str, p_data_line);

			*p_display_line = display_line;
			*p_offset = offset + str_len;
		}

		// Update display width of current display line
		len = split_line_mode(p_editor_data->p_display_lines[display_line],
							  screen_cols, &eol, &display_len, 0,
							  p_editor_data->utf8_fixed_width);
		p_editor_data->display_line_widths[display_line] = display_len;

		split_line_total = last_display_line - display_line + 3;

		// Set start display_line for spliting new data line
		display_line++;

		*p_last_updated_line = p_editor_data->display_line_total;
	}
	else // insert str into current data line at offset_data_line
	{
		memmove(p_data_line + offset_data_line + str_len, p_data_line + offset_data_line, (size_t)(len_data_line - offset_data_line));
		memcpy(p_data_line + offset_data_line, str, (size_t)str_len);
		p_data_line[len_data_line + str_len] = '\0';

		// Set p_data_line to head of current display line
		p_data_line = p_editor_data->p_display_lines[display_line];
		split_line_total = last_display_line - display_line + 3;

		*p_display_line = display_line;
		*p_offset = offset + str_len;
	}

	// Split current data line since beginning of current display line
	split_line_total = split_data_lines_mode(p_data_line, screen_cols, line_offsets, split_line_total, 0, line_widths,
											 p_editor_data->utf8_fixed_width);

	for (i = 0; i < split_line_total; i++)
	{
		if (display_line + i > last_display_line)
		{
			// Insert blank display line after last_display_line
			if (p_editor_data->display_line_total >= MAX_EDITOR_DATA_LINES)
			{
				// The tail of the re-split line is dropped here and the caller sees a success, so this
				// report is the only trace: a document that is short by a few display lines is otherwise
				// invisible in a release build.
				time_t now_tm = time(NULL);

				if (now_tm != trunc_report_tm)
				{
					trunc_report_tm = now_tm;
					log_error("Insert truncated at limit, display_line_total(%ld) of %d drops %ld of %ld"
							  " split lines at display_line(%ld)",
							  p_editor_data->display_line_total, MAX_EDITOR_DATA_LINES,
							  split_line_total - i, split_line_total, display_line);
				}

				// Terminate prior display line with \n, to avoid error on cleanup
				if (display_line + i - 1 >= 0 && p_editor_data->display_line_lengths[display_line + i - 1] > 0)
				{
					len = split_line_mode(p_editor_data->p_display_lines[display_line + i - 1], screen_cols - 1, &eol, &display_len, 0,
										  p_editor_data->utf8_fixed_width);
					p_editor_data->p_display_lines[display_line + i - 1][len] = '\n';
					p_editor_data->p_display_lines[display_line + i - 1][len + 1] = '\0';
					p_editor_data->display_line_lengths[display_line + i - 1] = len + 1;
					p_editor_data->display_line_widths[display_line + i - 1] = display_len;
				}
				if (*p_offset >= p_editor_data->display_line_lengths[*p_display_line])
				{
					*p_offset = p_editor_data->display_line_lengths[*p_display_line] - 1;
				}
				break;
			}

			// for (j = p_editor_data->display_line_total; j > last_display_line + 1; j--)
			// {
			// 	p_editor_data->p_display_lines[j] = p_editor_data->p_display_lines[j - 1];
			// 	p_editor_data->display_line_lengths[j] = p_editor_data->display_line_lengths[j - 1];
			// 	p_editor_data->display_line_widths[j] = p_editor_data->display_line_widths[j - 1];
			// }
			if (p_editor_data->display_line_total >= last_display_line + 1)
			{
				memmove(p_editor_data->p_display_lines + last_display_line + 2,
						p_editor_data->p_display_lines + last_display_line + 1,
						(size_t)(p_editor_data->display_line_total - last_display_line - 1) *
							sizeof(p_editor_data->p_display_lines[last_display_line + 1]));
				memmove(p_editor_data->display_line_lengths + last_display_line + 2,
						p_editor_data->display_line_lengths + last_display_line + 1,
						(size_t)(p_editor_data->display_line_total - last_display_line - 1) *
							sizeof(p_editor_data->display_line_lengths[last_display_line + 1]));
				memmove(p_editor_data->display_line_widths + last_display_line + 2,
						p_editor_data->display_line_widths + last_display_line + 1,
						(size_t)(p_editor_data->display_line_total - last_display_line - 1) *
							sizeof(p_editor_data->display_line_widths[last_display_line + 1]));
			}
			else
			{
				log_error("Unexpected error: display_line_total(%ld) < last_display_line(%ld) + 1",
						  p_editor_data->display_line_total, last_display_line);
			}

			last_display_line++;
			*p_last_updated_line = p_editor_data->display_line_total;
			(p_editor_data->display_line_total)++;
		}

		if (editor_apply_split_line(p_editor_data, display_line + i, p_data_line, line_offsets, line_widths, i))
		{
			break;
		}
	}

	*p_last_updated_line = MAX(display_line + MIN(i, split_line_total - 1), *p_last_updated_line);

	if (*p_offset >= p_editor_data->display_line_lengths[*p_display_line])
	{
		if (*p_display_line + 1 < p_editor_data->display_line_total)
		{
			*p_offset -= p_editor_data->display_line_lengths[*p_display_line];
			(*p_display_line)++;
		}
	}

	// Prevent the last display line from being over-length
	if (p_editor_data->display_line_total == MAX_EDITOR_DATA_LINES)
	{
		long len_saved = p_editor_data->display_line_lengths[p_editor_data->display_line_total - 1];

		len = split_line_mode(p_editor_data->p_display_lines[p_editor_data->display_line_total - 1], screen_cols - 1, &eol, &display_len, 0,
							  p_editor_data->utf8_fixed_width);
		p_editor_data->p_display_lines[p_editor_data->display_line_total - 1][len] = '\0';
		p_editor_data->display_line_lengths[p_editor_data->display_line_total - 1] = len;
		p_editor_data->display_line_widths[p_editor_data->display_line_total - 1] = display_len;
		if (*p_display_line + 1 >= p_editor_data->display_line_total)
		{
			*p_offset = MIN(*p_offset, len);
			*p_display_line = p_editor_data->display_line_total - 1;
		}

		// A byte clamped off here is a third event of the cap with a report of its own. Only the loss is
		// named, so a session that sits at the limit without losing a character stays silent.
		if ((long)len < len_saved)
		{
			static time_t clamp_report_tm = 0;
			time_t now_tm = time(NULL);

			if (now_tm != clamp_report_tm)
			{
				clamp_report_tm = now_tm;
				log_error("Last line clamped at limit, display_line_total(%ld) of %d cut"
						  " display_line(%ld) to %d columns, %ld bytes dropped (bound %d columns)",
						  p_editor_data->display_line_total, MAX_EDITOR_DATA_LINES,
						  p_editor_data->display_line_total - 1, display_len,
						  len_saved - (long)len, screen_cols - 1);
			}
		}
	}

	return 0;
}

int editor_data_delete(EDITOR_DATA *p_editor_data, long *p_display_line, long *p_offset,
					   long *p_last_updated_line, int del_line, int exclude_lf)
{
	long display_line = *p_display_line;
	long offset = *p_offset;
	char *p_data_line = NULL;
	long len_data_line;
	long offset_data_line;
	long last_display_line; // of data line
	long line_offsets[MAX_EDITOR_DATA_LINE_LENGTH + 1];
	int line_widths[MAX_EDITOR_DATA_LINE_LENGTH + 1];
	long split_line_total;
	long i, j;
	int str_len = 0;
	int next_lf_ending = 0;
	char *p_next_block = NULL;
	long offset_next_unused = 0;
	int lf_ending_unused = 0;

	if (p_editor_data == NULL || p_last_updated_line == NULL)
	{
		log_error("NULL pointer error");
		return -1;
	}

	// The character to delete sits in the block the cursor is in, so a cursor at the end of a
	// display line that is the last of its block while its logical line goes on in the next one
	// is at the start of that block, where the character is
	if (offset >= p_editor_data->display_line_lengths[display_line] &&
		!is_line_feed_end(p_editor_data, display_line) &&
		is_data_line_end(p_editor_data, display_line) &&
		display_line + 1 < p_editor_data->display_line_total)
	{
		display_line++;
		offset = 0;
	}

	editor_data_line_of(p_editor_data, display_line, offset, 1, &p_data_line, &len_data_line,
						&offset_data_line, &last_display_line, &lf_ending_unused);

	if (offset_data_line >= len_data_line) // end-of-line
	{
		return 0;
	}

	// Check str to be deleted
	if (del_line)
	{
		str_len = (int)(p_editor_data->display_line_lengths[display_line] - offset);
		// Exclude the ending \n if requested and it exists
		if (exclude_lf && str_len > 0 && is_line_feed_end(p_editor_data, display_line))
		{
			str_len--;
		}
	}
	else if (p_data_line[offset_data_line] > 0 && p_data_line[offset_data_line] < 127)
	{
		str_len = 1;
	}
	else if (p_data_line[offset_data_line] & 0x80) // head of multi-byte character
	{
		str_len = editor_utf8_seq_len(p_data_line[offset_data_line]);
	}
	else
	{
		log_error("Some strange character at display_line %ld, offset %ld: %d %d",
				  display_line, offset, p_data_line[offset_data_line], p_data_line[offset_data_line + 1]);
		str_len = 1;
	}

	// Current display line is (almost) empty
	if (offset_data_line + str_len > len_data_line ||
		(offset_data_line + str_len == len_data_line &&
		 p_data_line[del_line ? len_data_line - 1 : offset_data_line] == '\n'))
	{
		if (display_line + 1 >= p_editor_data->display_line_total) // No additional display line (data line)
		{
			return 0;
		}

		last_display_line = p_editor_data->display_line_total - 1; // Next data line
		editor_data_line_of(p_editor_data, display_line + 1, 0, 0, &p_next_block, &len_data_line,
							&offset_next_unused, &last_display_line, &next_lf_ending);

		// The merged data line keeps one byte free that a split of it at the end
		// needs for its terminator, the line feed may already exist in the next data line and will be copied to the merged line
		if (offset_data_line + len_data_line + (next_lf_ending ? 1 : 2) > MAX_EDITOR_DATA_LINE_LENGTH) // No enough buffer to merge current data line with next data line
		{
			return 0;
		}

		// Append next data line to current one
		memcpy(p_data_line + offset_data_line, p_editor_data->p_display_lines[display_line + 1], (size_t)len_data_line);
		p_data_line[offset_data_line + len_data_line] = '\0';

		// Recycle next data line
		memory_pool_free(p_mp_data_line, p_editor_data->p_display_lines[display_line + 1]);
	}
	else
	{
		memmove(p_data_line + offset_data_line, p_data_line + offset_data_line + str_len, (size_t)(len_data_line - offset_data_line - str_len));
		p_data_line[len_data_line - str_len] = '\0';
		len_data_line -= str_len;
	}

	// Set p_data_line to head of current display line
	p_data_line = p_editor_data->p_display_lines[display_line];
	split_line_total = last_display_line - display_line + 2;

	// Split current data line since beginning of current display line
	split_line_total = split_data_lines_mode(p_data_line, screen_cols, line_offsets, split_line_total, 0, line_widths,
											 p_editor_data->utf8_fixed_width);

	for (i = 0; i < split_line_total; i++)
	{
		if (editor_apply_split_line(p_editor_data, display_line + i, p_data_line, line_offsets, line_widths, i))
		{
			break;
		}
	}

	*p_last_updated_line = display_line + MIN(i, split_line_total - 1);

	if (*p_last_updated_line < last_display_line)
	{
		// Remove redundant display line after last_display_line
		// for (j = last_display_line + 1; j < p_editor_data->display_line_total; j++)
		// {
		// 	p_editor_data->p_display_lines[j - (last_display_line - *p_last_updated_line)] = p_editor_data->p_display_lines[j];
		// 	p_editor_data->display_line_lengths[j - (last_display_line - *p_last_updated_line)] = p_editor_data->display_line_lengths[j];
		// 	p_editor_data->display_line_widths[j - (last_display_line - *p_last_updated_line)] = p_editor_data->display_line_widths[j];
		// }
		memmove(p_editor_data->p_display_lines + *p_last_updated_line + 1,
				p_editor_data->p_display_lines + last_display_line + 1,
				(size_t)(p_editor_data->display_line_total - last_display_line - 1) *
					sizeof(p_editor_data->p_display_lines[last_display_line + 1]));
		memmove(p_editor_data->display_line_lengths + *p_last_updated_line + 1,
				p_editor_data->display_line_lengths + last_display_line + 1,
				(size_t)(p_editor_data->display_line_total - last_display_line - 1) *
					sizeof(p_editor_data->display_line_lengths[last_display_line + 1]));
		memmove(p_editor_data->display_line_widths + *p_last_updated_line + 1,
				p_editor_data->display_line_widths + last_display_line + 1,
				(size_t)(p_editor_data->display_line_total - last_display_line - 1) *
					sizeof(p_editor_data->display_line_widths[last_display_line + 1]));

		j = p_editor_data->display_line_total;
		(p_editor_data->display_line_total) -= (last_display_line - *p_last_updated_line);
		*p_last_updated_line = MAX(j - 1, *p_last_updated_line);
	}

	// Return real offset
	*p_offset = offset;

	// Return real position, which is the data line the cursor was moved to when that was a
	// different one
	*p_display_line = display_line;
	return str_len;
}

// Clears the pending ESC question so the status bar goes back to its standard hints
static void editor_msg_reset(char *p_msg)
{
	p_msg[0] = '\0';
}

// The colour question of an ESC command, and the refusal of a bad answer, take the message
// part of the status bar until the question is over
static void editor_msg_ask(char *p_msg, int kind)
{
	switch (kind)
	{
	case EDITOR_ESC_FG:
		snprintf(p_msg, MSG_EXT_MAX_LEN,
				 "| \033[32m前景颜色?\033[33m 0黑 1红 2绿 3黄 4深蓝 5粉红 6浅蓝 7白");
		break;
	case EDITOR_ESC_BG:
		snprintf(p_msg, MSG_EXT_MAX_LEN,
				 "| \033[32m背景颜色?\033[33m 0黑 1红 2绿 3黄 4深蓝 5粉红 6浅蓝 7白");
		break;
	default: // EDITOR_ESC_ERR
		snprintf(p_msg, MSG_EXT_MAX_LEN, "| \033[31m选项错误\033[33m");
		break;
	}
}

// 1-based display column of the byte at byte_pos inside one display line. split_line gives
// the byte offset of a prefix, so the largest prefix not past byte_pos is found by bisection.
static int editor_col_at_byte(const char *p_line, long byte_pos, int width, int utf8_fixed_width)
{
	int lo = 0;
	int hi = width;
	int mid;
	int eol;
	int display_len;
	long offset;

	if (byte_pos <= 0)
	{
		return 1;
	}

	while (lo < hi)
	{
		mid = (lo + hi + 1) / 2;
		offset = split_line_mode(p_line, mid, &eol, &display_len, 0, utf8_fixed_width);
		if (offset <= byte_pos)
		{
			lo = mid;
		}
		else
		{
			hi = mid - 1;
		}
	}

	offset = split_line_mode(p_line, lo, &eol, &display_len, 0, utf8_fixed_width);

	return (offset >= byte_pos ? lo + 1 : width + 1);
}

// Bytes inserted by an ESC command (an ANSI colour sequence) are fed through the
// normal insert path one at a time, so the cursor and line bookkeeping stays the
// same as typing the bytes of the sequence by hand
// The help text is shown at most once per editor invocation and display_file() can
// come back into the editor, so the flag outlives a single editor_display() call
static int show_help = 1;
static unsigned char editor_ins_buf[EDITOR_CLIP_MAX_LEN];
static int editor_ins_len = 0;
static int editor_ins_pos = 0;

// The block copied by the last ESC C, pasted back by ESC V
static char editor_clip[EDITOR_CLIP_MAX_LEN];
static long editor_clip_len = 0;

static void editor_ins_put(const char *p_seq, int len)
{
	if (len > (int)sizeof(editor_ins_buf))
	{
		len = (int)sizeof(editor_ins_buf);
	}

	memcpy(editor_ins_buf, p_seq, (size_t)len);
	editor_ins_len = len;
	editor_ins_pos = 0;
}

static int editor_igetch(int timeout)
{
	int ch;

	if (editor_ins_pos < editor_ins_len)
	{
		ch = editor_ins_buf[editor_ins_pos++];
		if (ch == KEY_ESC) // Mark the ESC to be inserted literally
		{
			KEY_ESC_arg = KEY_ESC;
		}
		return ch;
	}

	return igetch(timeout);
}

static int editor_igetch_t(int sec)
{
	if (editor_ins_pos < editor_ins_len)
	{
		return editor_igetch(0);
	}

	return igetch_t(sec);
}

// The status line holds labels, digits, the mode word, the message and one row of padding: that total
// has to fit the buffer above, which is why its size is derived from these same constants.
_Static_assert(4 * SCREEN_COLS_MAX >= 91 + 32 + 12 + SCREEN_COLS_MAX + 8,
			   "the status buffer must hold the labels, the message and a row of padding spaces");

// The status row as the client last saw it. A width of zero means the row is not known: before the
// first draw, after a resize, and after anything that cleared down to the status row.
static char editor_status_text[MSG_EXT_MAX_LEN + 4 * SCREEN_COLS_MAX];
static int editor_status_width = 0;

static void editor_status_row_dirty(void)
{
	editor_status_width = 0;
}

static void editor_draw_status(EDITOR_DATA *p_editor_data, const char *p_msg, long line_cursor,
							   int key_insert, long row_pos, long col_pos)
{
	// The line is built here rather than borrowed from the caller, and sized by what can land in it:
	// the status message, plus one row of padding spaces, plus the bytes an escape sequence costs
	// while contributing no column at all to split_line() (a column holds up to four bytes, so four
	// rows cover text and padding together).
	char buffer[MSG_EXT_MAX_LEN + 4 * SCREEN_COLS_MAX];
	char hint[MSG_EXT_MAX_LEN];
	char left[MSG_EXT_MAX_LEN + 64];
	char right[MSG_EXT_MAX_LEN];
	char diff[sizeof(buffer) + SCREEN_COLS_MAX + 8];
	size_t buf_size = sizeof(buffer);
	int offset;
	int eol;
	int display_len;
	int left_cols;
	int right_cols;
	int fill;
	size_t old_len;
	size_t new_len;
	size_t first_diff = 0;
	int col = 1;
	char prefix[16];
	str_sgr_t sgr;
	int pad;
	int i;
	char c;

	if (p_msg[0] == '\0')
	{
		snprintf(hint, sizeof(hint),
				 "| 退出[\033[32mCtrl-X\033[33m] | [\033[32m%s\033[33m]",
				 (p_editor_data->utf8_fixed_width ? "定宽" : "变宽"));
		p_msg = hint;
	}

	snprintf(left, sizeof(left), "\033[1;44;33m[\033[32m%s\033[33m] %s",
			 key_insert ? "插入" : "替换", p_msg);

	split_line_mode(left, 2 * MSG_EXT_MAX_LEN, &eol, &left_cols, 1, p_editor_data->utf8_fixed_width);

	snprintf(right, sizeof(right),
			 " \033[33m[\033[32m%ld\033[33m,\033[32m%ld\033[33m]"
			 " 第\033[32m%ld\033[33m/\033[32m%ld\033[33m行",
			 row_pos, col_pos, line_cursor, p_editor_data->display_line_total);

	split_line_mode(right, 2 * MSG_EXT_MAX_LEN, &eol, &right_cols, 1, p_editor_data->utf8_fixed_width);

	fill = MAX(0, screen_cols - left_cols - right_cols);

	snprintf(buffer, buf_size, "%s%*s%s", left, fill, "", right);

	offset = split_line_mode(buffer, screen_cols, &eol, &display_len, 1, p_editor_data->utf8_fixed_width);
	buffer[offset] = '\0';

	if (editor_status_width > 0)
	{
		old_len = strlen(editor_status_text);
		new_len = (size_t)offset;

		while (first_diff < old_len && first_diff < new_len && editor_status_text[first_diff] == buffer[first_diff])
		{
			first_diff++;
		}

		// Two different UTF-8 characters can share a leading byte, leaving the first
		// difference inside the character. Back up to its lead byte so a partial redraw
		// never starts a row with a continuation byte.
		while (first_diff > 0 && ((unsigned char)buffer[first_diff] & 0xc0) == 0x80)
		{
			first_diff--;
		}

		if (first_diff == old_len && first_diff == new_len)
		{
			// nothing on the row changed, but the caller still expects the caret put back
			moveto((int)row_pos, (int)col_pos);
			iflush();

			return;
		}

		pad = MAX(0, editor_status_width - display_len);

		c = buffer[first_diff];
		buffer[first_diff] = '\0';
		offset = split_line_mode(buffer, screen_cols, &eol, &col, 1, p_editor_data->utf8_fixed_width);
		buffer[first_diff] = c;

		first_diff = (size_t)offset;
		col++;

		if (!str_sgr_scan(buffer, first_diff, p_editor_data->utf8_fixed_width, &sgr) ||
			str_sgr_prefix(&sgr, prefix, sizeof(prefix)) < 0)
		{
			// The colour run around the divergence could not be reconstructed, so no prefix can be
			// put in front of a partial write: the whole row goes out instead. Saying so keeps a
			// silent return to full-row output visible.
			log_error("editor_draw_status() falls back to a whole row: the SGR run at byte %zu could not"
					  " be reconstructed",
					  first_diff);
			goto full_paint;
		}

		i = snprintf(diff, sizeof(diff), "%s%*s%*s\033[m",
					 prefix, (int)(new_len - first_diff), buffer + first_diff, pad, "");
		if (i < 0 || (size_t)i >= sizeof(diff))
		{
			// The tail plus its padding did not fit the scratch buffer; a whole row still fits the
			// real one, so fall back rather than truncate what the client would see.
			log_error("editor_draw_status() falls back to a whole row: the tail needs %d of %zu bytes"
					  " (first diff at byte %zu)",
					  i, sizeof(diff), first_diff);
			goto full_paint;
		}

		goto paint_and_update;
	}

full_paint:
	snprintf(diff, sizeof(diff), "%s%*s\033[m", buffer, screen_cols - display_len, "");
	col = 1;

paint_and_update:
	snprintf(editor_status_text, sizeof(editor_status_text), "%s", buffer);
	editor_status_width = display_len;

	moveto(screen_rows, col);
	prints("%s", diff);
	moveto((int)row_pos, (int)col_pos);
	iflush();
}

// ESC <key> shortcuts as defined by the Firebird BBS editor: F / B select a foreground or
// background colour for the following text, R restores the default colour
static int editor_esc_command(int key)
{
	switch (key)
	{
	case 'F':
	case 'f':
		return EDITOR_ESC_FG;
	case 'B':
	case 'b':
		return EDITOR_ESC_BG;
	case 'R':
	case 'r':
		editor_ins_put("\033[0m", 4);
		return EDITOR_ESC_NONE;
	case 'P':
	case 'p':
		return EDITOR_ESC_PREVIEW;
	case 'H':
	case 'h':
		return EDITOR_ESC_BLOCK_BEGIN;
	case 'T':
	case 't':
		return EDITOR_ESC_BLOCK_END;
	case 'K':
	case 'k':
		return EDITOR_ESC_BLOCK_CLEAR;
	case 'C':
	case 'c':
		return EDITOR_ESC_BLOCK_COPY;
	case 'V':
	case 'v':
		return EDITOR_ESC_BLOCK_PASTE;
	case 'D':
	case 'd':
		return EDITOR_ESC_BLOCK_DELETE;
	default:
		// The remaining Firebird BBS editor ESC keys (signature, search, ...) have no
		// counterpart in this editor
		return EDITOR_ESC_NONE;
	}
}

// Queue the ANSI sequence of the chosen colour; anything outside 0-7 is refused
static int editor_esc_answer(int key, int esc_cmd)
{
	char seq[EDITOR_ESC_SEQ_LEN];

	if (key < '0' || key > '7')
	{
		return 0;
	}

	snprintf(seq, sizeof(seq), "\033[%c%cm", (esc_cmd == EDITOR_ESC_FG ? '3' : '4'), key);
	editor_ins_put(seq, (int)strlen(seq));

	return 1;
}

// Take the escaped key of a plain ESC as an ESC command. A colour command asks its question on
// the status bar and waits for its digit; any other key is a command of no effect here (ESC R
// has queued its sequence already), so the escaped key itself is thrown away
static int editor_esc_start(char *p_msg, int key, int *p_esc_cmd)
{
	*p_esc_cmd = editor_esc_command(key);

	if (*p_esc_cmd == EDITOR_ESC_NONE)
	{
		return EDITOR_ESC_SWALLOW;
	}

	if (*p_esc_cmd == EDITOR_ESC_PREVIEW) // No question: the command runs on this key
	{
		return EDITOR_ESC_RUN_PREVIEW;
	}

	switch (*p_esc_cmd) // Block commands run on this key too, and redraw the text area
	{
	case EDITOR_ESC_BLOCK_BEGIN:
	case EDITOR_ESC_BLOCK_END:
	case EDITOR_ESC_BLOCK_CLEAR:
	case EDITOR_ESC_BLOCK_COPY:
	case EDITOR_ESC_BLOCK_PASTE:
	case EDITOR_ESC_BLOCK_DELETE:
		return EDITOR_ESC_RUN_BLOCK;
	}

	editor_msg_ask(p_msg, *p_esc_cmd);

	return EDITOR_ESC_BREAK;
}

// One key of the editor's own ESC sequences. A colour question holds its 0-7 answer, a refusal
// holds the key that dismisses it, and a plain ESC holds the escaped key, which either comes in
// a later read or is in KEY_ESC_arg already when the input layer read the two bytes together
static int editor_esc_key_handler(char *p_msg, int ch, int *p_in_esc, int *p_esc_cmd,
								  int *p_esc_err)
{
	int key;

	if (*p_esc_err) // The refused answer is dismissed by the next key, which is thrown away
	{
		if (ch == KEY_NULL || ch == KEY_TIMEOUT || ch == KEY_RESIZE)
		{
			return EDITOR_ESC_CONTINUE; // A resize repaints the refusal, a timeout leaves
		}

		*p_esc_err = 0;
		editor_msg_reset(p_msg);

		return EDITOR_ESC_BREAK;
	}

	if (*p_in_esc) // A plain ESC was received: this key is the escaped key
	{
		*p_in_esc = 0;

		if (ch == KEY_ESC) // ESC ESC, when the input layer split the two bytes of it
		{
			if (KEY_ESC_arg == 0 || KEY_ESC_arg == KEY_ESC)
			{
				KEY_ESC_arg = KEY_ESC; // Insert the ESC byte literally
				return EDITOR_ESC_CONTINUE;
			}
			key = KEY_ESC_arg;
		}
		else if (ch == KEY_NULL || ch == KEY_TIMEOUT || ch == KEY_RESIZE)
		{
			return EDITOR_ESC_CONTINUE; // The escaped key never came
		}
		else
		{
			key = ch;
		}

		return editor_esc_start(p_msg, key, p_esc_cmd);
	}

	if (ch == KEY_ESC)
	{
		if (*p_esc_cmd) // ESC cancels the pending colour question
		{
			*p_esc_cmd = EDITOR_ESC_NONE;
			editor_msg_reset(p_msg);
			// A lone ESC still has its escaped key to come; one that carries an escaped key
			// in the same round has had that key swallowed by the cancel
			*p_in_esc = (KEY_ESC_arg == 0);
			return EDITOR_ESC_BREAK;
		}

		if (KEY_ESC_arg == 0) // ESC pressed alone: read the escaped key next round
		{
			*p_in_esc = 1;
			return EDITOR_ESC_CONTINUE;
		}

		if (KEY_ESC_arg == KEY_ESC) // ESC ESC: insert the ESC byte literally
		{
			return EDITOR_ESC_CONTINUE;
		}

		return editor_esc_start(p_msg, KEY_ESC_arg, p_esc_cmd); // Escaped key in one round
	}

	if (*p_esc_cmd) // Answer of the colour question
	{
		if (ch == KEY_RESIZE) // Keep the question pending, the resize repaints it
		{
			return EDITOR_ESC_CONTINUE;
		}

		if (ch == KEY_NULL || ch == KEY_TIMEOUT) // No repaint: the editor leaves on the timeout
		{
			*p_esc_cmd = EDITOR_ESC_NONE;
			return EDITOR_ESC_CONTINUE;
		}

		*p_esc_err = (editor_esc_answer(ch, *p_esc_cmd) == 0);
		*p_esc_cmd = EDITOR_ESC_NONE;

		if (*p_esc_err) // The refusal stays until the next key dismisses it
		{
			editor_msg_ask(p_msg, EDITOR_ESC_ERR);
		}
		else
		{
			editor_msg_reset(p_msg);
		}

		return EDITOR_ESC_BREAK;
	}

	return EDITOR_ESC_CONTINUE;
}

// Where the text is being painted, and where the caret sits on the screen.
//
// paint_line and paint_row are one pair rather than two states: display line paint_line goes on
// screen row paint_row. Painting advances them together, so once a page is full paint_line is the
// first line that did not fit and paint_row is one past the last text row. The window's first
// visible line is therefore not stored here -- editor_top_line() derives it from the pair, and
// editor_cursor_line() derives the line under the caret the same way.
struct editor_view_t
{
	long paint_line;   // display line to paint at paint_row
	int paint_row;	   // screen row to paint paint_line on
	int paint_end_row; // last screen row available to text
	long row_pos;
	long col_pos;
};
typedef struct editor_view_t EDITOR_VIEW;

// The first document line of the window. Negative once the cursor has been scrolled above the start of
// the document, which is how the navigation cases recognise the beginning.
static long editor_top_line(const EDITOR_VIEW *p_view)
{
	return p_view->paint_line - p_view->paint_row;
}

// The display line the cursor is on, as an index into p_display_lines
static long editor_cursor_line(const EDITOR_VIEW *p_view)
{
	return editor_top_line(p_view) + p_view->row_pos;
}

// The text area always begins on this screen row; the rows around it carry the status hints
#define EDITOR_TEXT_ROW_FIRST 1

// The last text row: the bottom row of the scroll region, and the row a bulk repaint clears down to
#define EDITOR_REGION_BOTTOM (screen_rows - 1)

// Keep the status row out of the scrolling text area. With the region ending at the last text row,
// a line feed there scrolls the text and leaves screen_rows untouched, which is what lets the status
// cache survive a scroll instead of repainting the whole row for every line that comes in.
static void editor_scroll_region_apply(void)
{
	if (BBS_editor_scroll_region == 0)
	{
		return;
	}

	prints("\033[1;%dr", EDITOR_REGION_BOTTOM);
}

// Point the paint position back at the top text row, after paint_line moved elsewhere
static void editor_anchor_top(EDITOR_VIEW *p_view)
{
	p_view->paint_row = EDITOR_TEXT_ROW_FIRST;
	// Legacy Fterm only works with the last text row kept at screen_rows - 1
	p_view->paint_end_row = screen_rows - 1;
}

// Slide the window so that the cursor keeps the screen row it was already on, stopping the bottom of
// the window at the last line that was redrawn
static void editor_anchor_cursor_row(EDITOR_VIEW *p_view, long last_updated_line)
{
	p_view->paint_end_row = MIN(screen_rows - 1, p_view->paint_row + (int)(last_updated_line - p_view->paint_line));
	p_view->paint_line -= (p_view->paint_row - p_view->row_pos);
	p_view->paint_row = (int)p_view->row_pos;
}

// The largest window top that still fills the screen with display lines
static long editor_last_top_line(const EDITOR_DATA *p_editor_data, int screen_row_total)
{
	return p_editor_data->display_line_total - screen_row_total;
}

// The screen width of the character whose lead byte is at offset_in. Both cursor moves need these same
// three steps -- bound the byte count, decode one character, ask its width -- and differ only in how
// they found the lead byte: LEFT walks back over continuation bytes, RIGHT starts on the lead.
static int editor_char_width(const EDITOR_DATA *p_editor_data, const char *p_line, long offset_in, int str_len)
{
	wchar_t wcs[2];

	if (str_len > 4)
	{
		log_error("Invalid UTF-8 data detected: str_len > 4");
	}

	if (mbstowcs(wcs, p_line + offset_in, 1) == (size_t)-1)
	{
		log_error("mbstowcs() error");
	}

	return str_char_width(p_editor_data->utf8_fixed_width, wcs[0]);
}

// A display line of single-column bytes can never fill the render buffer: io.c clamps the client size to
// SCREEN_COLS_MAX and split_line caps a line at max_display_len * 4 + 4 bytes, while only an escape
// marker costs more than one byte per column. Keeping that relationship in one place is what lets the
// append helper below be the only flush check.
_Static_assert(SCREEN_COLS_MAX * 4 + 4 < MAX_EDITOR_DATA_LINE_LENGTH,
			   "a display line of single-column bytes must fit the editor render buffer");

// Append n bytes to the piece being built, emitting the piece first when it would no longer fit. One
// byte stays free for the terminator the emitter adds.
static int editor_render_put(char *p_buffer, int capacity, int len, const char *p_src, int n)
{
	if (len + n > capacity - 1)
	{
		p_buffer[len] = '\0';
		prints("%s", p_buffer);
		len = 0;
	}

	memcpy(p_buffer + len, p_src, (size_t)n);

	return len + n;
}

// Keep the cursor column inside the line it just landed on. Every vertical and page move ends with this,
// because the new line can be shorter than the one the cursor came from.
static void editor_clamp_column(EDITOR_VIEW *p_view, const EDITOR_DATA *p_editor_data)
{
	p_view->col_pos = MIN(p_view->col_pos, MAX(1, p_editor_data->display_line_widths[editor_cursor_line(p_view)]));
}

// The window is at the very start of the document: its first line is already above the text
static int editor_at_doc_begin(const EDITOR_VIEW *p_view)
{
	return editor_top_line(p_view) < 0;
}

// The cursor sits on the last display line, the only one that may lack a trailing line feed
static int editor_at_last_line(const EDITOR_VIEW *p_view, const EDITOR_DATA *p_editor_data)
{
	return editor_cursor_line(p_view) == p_editor_data->display_line_total - 1;
}

// One character left inside the cursor's line. Returns 0 when the line ran out and the caller has to go
// up a row, with the column already at the far edge of that row the way the terminal keys do.
static int editor_step_left(const EDITOR_DATA *p_editor_data, EDITOR_VIEW *p_view)
{
	int eol;
	int display_len;
	long offset_in;
	int str_len;

	offset_in = split_line_mode(p_editor_data->p_display_lines[editor_cursor_line(p_view)],
								(int)p_view->col_pos - 1, &eol, &display_len, 0,
								p_editor_data->utf8_fixed_width);
	p_view->col_pos = display_len;
	if (offset_in > 0)
	{
		const char *p_line = p_editor_data->p_display_lines[editor_cursor_line(p_view)];

		str_len = 1;
		offset_in--;
		if (p_line[offset_in] < 0 || p_line[offset_in] > 127) // UTF8
		{
			while (offset_in > 0 && (p_line[offset_in] & 0xc0) != 0xc0)
			{
				str_len++;
				offset_in--;
			}

			if (editor_char_width(p_editor_data, p_line, offset_in, str_len) == 2)
			{
				p_view->col_pos--;
			}
		}
	}

	if (p_view->col_pos >= 1)
	{
		return 1;
	}

	// the line ran out: the terminal puts the cursor at the far edge of the previous line
	p_view->col_pos = screen_cols;

	return 0;
}

// One character right inside the cursor's line. Returns 0 when the line ran out and the caller has to go
// down a row, with the column already at the start of that row.
static int editor_step_right(const EDITOR_DATA *p_editor_data, EDITOR_VIEW *p_view)
{
	int eol;
	int display_len;
	long offset_in;
	int str_len;

	offset_in = split_line_mode(p_editor_data->p_display_lines[editor_cursor_line(p_view)],
								(int)p_view->col_pos - 1, &eol, &display_len, 0,
								p_editor_data->utf8_fixed_width);
	p_view->col_pos = display_len + 2;
	if (offset_in < p_editor_data->display_line_lengths[editor_cursor_line(p_view)])
	{
		const char *p_line = p_editor_data->p_display_lines[editor_cursor_line(p_view)];

		str_len = 0;
		if ((p_line[offset_in] & 0x80) == 0x80) // head of multi-byte character
		{
			str_len = editor_utf8_seq_len(p_line[offset_in]);

			if (editor_char_width(p_editor_data, p_line, offset_in, str_len) == 2)
			{
				p_view->col_pos++;
			}
		}
		else
		{
			str_len = 1;
		}
		offset_in += str_len;
	}

	if (p_view->col_pos <= p_editor_data->display_line_widths[editor_cursor_line(p_view)])
	{
		return 1;
	}

	// the line ran out: the terminal puts the cursor at the start of the next line
	p_view->col_pos = 1;

	return 0;
}

// One display row up, scrolling the window when the cursor is already on the first text row.
static void editor_move_row_up(const EDITOR_DATA *p_editor_data, EDITOR_VIEW *p_view)
{
	if (p_view->row_pos > EDITOR_TEXT_ROW_FIRST)
	{
		p_view->row_pos--;
		editor_clamp_column(p_view, p_editor_data);
		return;
	}
	if (editor_at_doc_begin(p_view)) // Reach begin
	{
		p_view->col_pos = 1;
		return;
	}
	p_view->paint_line -= p_view->paint_row;
	editor_anchor_top(p_view);
	editor_clamp_column(p_view, p_editor_data);
	return;
}

// One display row down, scrolling the window when the cursor is on the last usable row. The scroll is
// written out the way legacy Cterm needs it.
static void editor_move_row_down(const EDITOR_DATA *p_editor_data, EDITOR_VIEW *p_view, int screen_row_total)
{
	if (p_view->row_pos < MIN(screen_row_total, p_editor_data->display_line_total))
	{
		p_view->row_pos++;
		editor_clamp_column(p_view, p_editor_data);
		return;
	}
	if (editor_cursor_line(p_view) == p_editor_data->display_line_total - 1) // cursor at the last display line
	{
		// last display line does NOT have \n in the end
		p_view->col_pos = p_editor_data->display_line_widths[editor_cursor_line(p_view)] + 1;
		return;
	}
	// The scroll amount is the number of rows still to be drawn: with a full page on screen that is
	// none, and the window moves by the single line the redraw paints next. Measured 0 in every run of
	// this branch, but the loop is also entered with a partly drawn page, so the term is kept.
	p_view->paint_line += (screen_row_total - (p_view->paint_row - EDITOR_TEXT_ROW_FIRST));
	p_view->paint_row = screen_row_total;
	p_view->paint_end_row = screen_rows - 1;
	editor_clamp_column(p_view, p_editor_data);
	if (BBS_editor_scroll_region != 0)
	{
		moveto(EDITOR_REGION_BOTTOM, 1);
		prints("\n");
		return;
	}

	moveto(screen_rows, 0);
	clrtoeol();
	// prints("\033[S"); // Scroll up 1 line
	prints("\n"); // Legacy Cterm only works with this line
	editor_status_row_dirty();
	return;
}

// Put line_abs under the cursor row and re-anchor the view: no blank rows are left below the text, a
// text shorter than the grid stays at the top, and a cursor row that no longer fits pulls the window
// down with it. Only the grid-changing paths call this, which is what keeps the geometry rule in one
// place instead of being restated wherever the screen size moved.
static void editor_view_place_line(EDITOR_VIEW *p_view, const EDITOR_DATA *p_editor_data, int screen_row_total, long line_abs)
{
	p_view->paint_line = MAX(0, line_abs - (p_view->row_pos - EDITOR_TEXT_ROW_FIRST));
	p_view->paint_line = MIN(p_view->paint_line, MAX(0, editor_last_top_line(p_editor_data, screen_row_total)));
	editor_anchor_top(p_view);
	p_view->row_pos = line_abs - p_view->paint_line + EDITOR_TEXT_ROW_FIRST;

	if (p_view->row_pos > screen_row_total) // The row the cursor had is below the new grid
	{
		p_view->paint_line += p_view->row_pos - screen_row_total;
		p_view->row_pos = screen_row_total;
	}
}

// Reflow at the new terminal size and find the cursor's character back in the re-split text. Geometry
// changes only through here: the caller keeps working with the grid this function settled on.
// Returns -1 when the size is not usable yet or the reflow lost the text, which ends the editor.
static int editor_handle_resize(EDITOR_DATA *p_editor_data, EDITOR_VIEW *p_view, int *p_screen_row_total)
{
	long byte_pos = 0;
	long prefix = 0;
	long line_abs;
	long i;
	int eol;
	int display_len;

	// A narrower client would wrap every drawn line, the bottom hint included
	if (screen_wait_min_size() < 0)
	{
		return -1;
	}

	// The navigation below reads the new grid from now on
	*p_screen_row_total = screen_rows - EDITOR_TEXT_ROW_FIRST;

	// Remember where the cursor is as a byte of text, so it can be found back
	// after the lines are re-split at the new width
	line_abs = editor_cursor_line(p_view);
	if (line_abs < 0)
	{
		line_abs = 0;
	}
	else if (line_abs >= p_editor_data->display_line_total)
	{
		line_abs = p_editor_data->display_line_total - 1;
	}

	for (i = 0; i < line_abs; i++)
	{
		byte_pos += p_editor_data->display_line_lengths[i];
	}

	byte_pos += split_line_mode(p_editor_data->p_display_lines[line_abs],
								(int)p_view->col_pos - 1, &eol, &display_len, 0,
								p_editor_data->utf8_fixed_width);

	if (editor_data_reload(p_editor_data, screen_cols) == -2)
	{
		log_error("editor_data_reload(cols=%d) lost the text", screen_cols);
		return -1;
	}

	i = 0;
	while (i + 1 < p_editor_data->display_line_total &&
		   byte_pos >= prefix + p_editor_data->display_line_lengths[i])
	{
		prefix += p_editor_data->display_line_lengths[i];
		i++;
	}
	p_view->col_pos = editor_col_at_byte(p_editor_data->p_display_lines[i],
										 byte_pos - prefix,
										 p_editor_data->display_line_widths[i],
										 p_editor_data->utf8_fixed_width);

	editor_view_place_line(p_view, p_editor_data, *p_screen_row_total, i);
	clearscr();
	editor_status_row_dirty();
	editor_scroll_region_apply();

	return 0;
}

// Draw the display line the window is pointing at, on the row it is pointing at. A literal '\033' in
// the text is replaced by a coloured '*': the expansion is up to 11 bytes per ESC, many times longer
// than the data line, so the buffer is flushed only when the next piece would no longer fit -- a line
// that fits is still handed to prints() as one string. A marked block's rows are drawn in reverse
// video; the text's own colours keep working because reverse is an attribute of its own.
static void editor_render_line(const EDITOR_DATA *p_editor_data, const EDITOR_VIEW *p_view,
							   long line_offset, long block_lo, long block_hi)
{
	char buffer[MAX_EDITOR_DATA_LINE_LENGTH];
	const char *p_str;
	long len;
	long i;
	long rev_lo = 0;
	long rev_hi = 0;
	int rev = 0;
	int rev_on = 0;
	int j;

	len = p_editor_data->display_line_lengths[p_view->paint_line];
	if (len < 0)
	{
		log_error("Incorrect line offsets: len=%ld line=%ld ", len, p_view->paint_line);
		len = 0;
	}

	// The block is a byte range: this row carries the part of it that falls inside the line
	if (block_lo >= 0 && block_hi > block_lo && line_offset < block_hi && line_offset + len > block_lo)
	{
		rev_lo = MIN(MAX(block_lo - line_offset, 0), len);
		rev_hi = MIN(MAX(block_hi - line_offset, 0), len);
		rev = (rev_lo < rev_hi);
	}

	moveto(p_view->paint_row, 0);
	clrtoeol();

	p_str = p_editor_data->p_display_lines[p_view->paint_line];
	for (i = 0, j = 0; i < len; i++)
	{
		if (rev && (i == rev_lo || i == rev_hi))
		{
			if (j > 0)
			{
				buffer[j] = '\0';
				prints("%s", buffer);
				j = 0;
			}

			if (i == rev_lo)
			{
				prints("%s", EDITOR_REVERSE_VIDEO_ON);
				rev_on = 1;
			}
			else
			{
				prints("%s", EDITOR_REVERSE_VIDEO_OFF);
				rev_on = 0;
			}
		}

		if (p_str[i] == '\033')
		{
			j = editor_render_put(buffer, (int)sizeof(buffer), j,
								  EDITOR_ESC_DISPLAY_STR, (int)sizeof(EDITOR_ESC_DISPLAY_STR) - 1);

			// The '*' expansion ends with a full reset, which clears the reverse video too
			if (rev_on)
			{
				j = editor_render_put(buffer, (int)sizeof(buffer), j,
									  EDITOR_REVERSE_VIDEO_ON, (int)sizeof(EDITOR_REVERSE_VIDEO_ON) - 1);
			}
		}
		else
		{
			j = editor_render_put(buffer, (int)sizeof(buffer), j, p_str + i, 1);
		}
	}

	if (j > 0)
	{
		// A stored line carries its own end-of-line, so every row paint ends with a line feed. On
		// the scroll region's bottom row that feed scrolls the whole text area up by one line, which
		// is how a repaint shifted every row. Each row is addressed with an absolute move anyway, so
		// the newline has nothing left to do here. Only with a region: without one the last text row
		// is not a region boundary and the byte stays, keeping the old output byte for byte.
		if (BBS_editor_scroll_region != 0 && p_view->paint_row >= EDITOR_REGION_BOTTOM)
		{
			while (j > 0 && (buffer[j - 1] == '\n' || buffer[j - 1] == '\r'))
			{
				j--;
			}
		}

		if (j > 0)
		{
			buffer[j] = '\0';
			prints("%s", buffer);
		}
	}

	if (rev_on)
	{
		prints("%s", EDITOR_REVERSE_VIDEO_OFF);
	}
}

// Show the text the way the article reader will show it: LML rendered into ANSI, escape
// sequences not counted as columns, split by the same function and width the article cache
// uses. The pager opens on the line at the top of the editor's window, so the first page holds
// the text the user was looking at and the line under the caret keeps its screen row. A resize
// re-renders at the new width and keeps the top line's relative position, the way the article
// list does across its width buckets.
static void editor_preview(const EDITOR_DATA *p_editor_data, const EDITOR_VIEW *p_view)
{
	char *p_src = NULL;
	char *p_lml = NULL;
	char *p_render = NULL;
	long *p_offsets = NULL;
	long src_len = 0;
	size_t lml_buf_size;
	long first_line;
	long cut;
	long rendered_top = 0;
	long line_total = 0;
	long top_total = 0;
	long line_start = 0;
	long i;
	char saved;
	int first = 1;
	int ret;

	for (i = 0; i < p_editor_data->display_line_total; i++)
	{
		src_len += p_editor_data->display_line_lengths[i];
	}

	lml_buf_size = (size_t)src_len * 2 + 64;
	p_src = malloc((size_t)src_len + 1);
	p_lml = malloc(lml_buf_size);
	p_render = malloc(ARTICLE_CONTENT_MAX_LEN);
	p_offsets = malloc(sizeof(long) * MAX_SPLIT_FILE_LINES);

	if (p_src == NULL || p_lml == NULL || p_render == NULL || p_offsets == NULL)
	{
		log_error("editor_preview() out of memory");
		goto cleanup;
	}

	if (editor_data_save(p_editor_data, p_src, (size_t)src_len + 1) < 0)
	{
		log_error("editor_preview() serialize error");
		goto cleanup;
	}

	// The window's first line in the rendered text. A tag never spans a line end, so the
	// prefix that ends just after the previous line feed renders to a prefix of the full
	// rendering, and its length is the offset the pager has to start at.
	first_line = editor_top_line(p_view) + EDITOR_TEXT_ROW_FIRST;
	if (first_line < 0)
	{
		first_line = 0;
	}
	if (first_line >= p_editor_data->display_line_total)
	{
		first_line = p_editor_data->display_line_total - 1;
	}

	cut = 0;
	for (i = 0; i < first_line; i++)
	{
		cut += p_editor_data->display_line_lengths[i];
	}
	// Walk back to the start of the logical line: cut is already just past its line feed
	while (cut > 0 && p_src[cut - 1] != '\n')
	{
		cut--;
	}

	if (cut > 0)
	{
		saved = p_src[cut];
		p_src[cut] = '\0';
		if (bbs_backend_content_to_lml(p_src, p_lml, lml_buf_size) < 0)
		{
			p_src[cut] = saved;
			log_error("editor_preview() content_to_lml error");
			goto cleanup;
		}
		rendered_top = lml_render(p_lml, p_render, ARTICLE_CONTENT_MAX_LEN, screen_cols, 0);
		p_src[cut] = saved;
	}

	if (bbs_backend_content_to_lml(p_src, p_lml, lml_buf_size) < 0)
	{
		log_error("editor_preview() content_to_lml error");
		goto cleanup;
	}

	// A full first page ends with a line feed on the region's bottom margin, which would scroll
	// the region and push the first line off the screen: the pager is an ordinary window
	if (BBS_editor_scroll_region != 0)
	{
		prints("\033[r");
	}

	for (;;)
	{
		if (lml_render(p_lml, p_render, ARTICLE_CONTENT_MAX_LEN, screen_cols, 0) < 0)
		{
			log_error("editor_preview() lml_render error");
			break;
		}

		line_total = split_data_lines_mode(p_render, screen_cols + 1, p_offsets, MAX_SPLIT_FILE_LINES,
										   1, NULL, STR_WIDTH_MODE_WIDEST);
		if (line_total <= 0)
		{
			log_error("editor_preview() split error: %ld lines", line_total);
			break;
		}

		if (first)
		{
			// The first pager row showing the window's first logical line
			for (i = 0; i < line_total && p_offsets[i] < rendered_top; i++)
				;
			if (i >= line_total)
			{
				i = line_total - 1;
			}
			line_start = i;
			first = 0;
		}
		else
		{
			// The product can exceed a 32-bit long on a 65535-line document: the remap has to
			// survive the smallest long the project targets
			line_start = (top_total > 0) ? (long)((long long)line_start * line_total / top_total) : 0;
			line_start = MIN(MAX(line_start, 0), line_total - 1);
		}

		top_total = line_total;
		ret = display_data_ex(p_render, line_total, p_offsets, 0,
							  display_file_key_handler, DATA_READER_HELP, &line_start);

		if (ret == Ctrl('A'))
		{
			TEXT_META meta;

			text_meta_init(&meta);
			text_meta_extract_articles(&meta, p_lml);
			link_page_show(&meta);
			ret = KEY_RESIZE;
		}

		if (ret != KEY_RESIZE || SYS_server_exit)
		{
			break;
		}
	}

cleanup:
	// The editor keeps the region it entered with, whether or not the pager ran
	if (BBS_editor_scroll_region != 0)
	{
		editor_scroll_region_apply();
	}

	free(p_offsets);
	free(p_render);
	free(p_lml);
	free(p_src);
}

// Absolute byte offset of (line, offset inside that display line)
static long editor_abs_offset(const EDITOR_DATA *p_editor_data, long line, long offset_in_line)
{
	long offset = 0;
	long i;

	for (i = 0; i < line; i++)
	{
		offset += p_editor_data->display_line_lengths[i];
	}

	return offset + offset_in_line;
}

// A block is the byte range [begin, end) of the document. It follows the text when bytes are
// inserted at or before it, so the marks keep pointing at what was selected.
static void editor_block_adjust(long *p_begin, long *p_end, long at_offset, long delta)
{
	if (*p_begin < 0 || delta == 0)
	{
		return;
	}

	if (at_offset <= *p_begin)
	{
		*p_begin += delta;
		*p_end += delta;
	}
	else if (at_offset < *p_end)
	{
		*p_end += delta;
	}

	if (*p_begin < 0)
	{
		*p_begin = 0;
	}

	if (*p_end < *p_begin)
	{
		*p_begin = -1;
		*p_end = -1;
	}
}

// Apply a run of contiguous insertions once before the block range is read or painted.
// A pending offset is -1 when there is no run waiting to be applied.
static void editor_block_pending_flush(long *p_begin, long *p_end,
									   long *p_at, long *p_delta)
{
	if (*p_at >= 0)
	{
		editor_block_adjust(p_begin, p_end, *p_at, *p_delta);
		*p_at = -1;
		*p_delta = 0;
	}
}

// Display lines a stretch of text occupies once it is split the way the insert splits a data
// line. A line feed at the very end closes the data line it ends, so the empty line it would
// open in the next data line is not counted.
static long editor_text_display_lines(const char *p_text, long len, int cols, int mode)
{
	long lines = 0;
	const char *p = p_text;
	long left = len;
	long bytes;
	int eol;
	int width;

	do
	{
		bytes = split_line_mode(p, cols, &eol, &width, 0, mode);

		if (bytes <= 0)
		{
			lines++;
			break;
		}

		lines++;
		p += bytes;
		left -= bytes;
	} while (left > 0 || eol);

	if (len > 0 && p_text[len - 1] == '\n' && lines > 1)
	{
		lines--; // The line feed ends the data line; the next one starts with its own line
	}

	return lines;
}

// ESC block commands. The head is the caret with the SGR sequences in front of it, the tail is
// the character before the caret, so the range is [head, tail). Copy keeps the bytes in a
// clipboard; paste feeds them back through the keyboard queue, so the editor loop types them and
// they get the same splitting, scrolling and caret handling as a terminal paste. A paste that
// would cross the line cap is refused whole instead of meeting the silent walls.
static void editor_block_command(int cmd, EDITOR_DATA *p_editor_data, EDITOR_VIEW *p_view,
								 long *p_begin, long *p_end, char *p_msg)
{
	long line = editor_cursor_line(p_view);
	long offset_in;
	long abs_offset;
	long lo, hi;
	long len = 0;
	long i;
	long line_start;
	long line_len;
	long old_lines;
	long new_lines;
	long from;
	long to;
	long lines;
	int eol;
	int width;
	const char *p;
	long t;

	if (line < 0)
	{
		line = 0;
	}
	if (line >= p_editor_data->display_line_total)
	{
		line = p_editor_data->display_line_total - 1;
	}

	offset_in = split_line_mode(p_editor_data->p_display_lines[line], (int)p_view->col_pos - 1,
								&eol, &width, 0, p_editor_data->utf8_fixed_width);
	abs_offset = editor_abs_offset(p_editor_data, line, offset_in);

	// A command starts a new message; only a refusal or a completed delete writes one
	editor_msg_reset(p_msg);

	switch (cmd)
	{
	case EDITOR_ESC_BLOCK_BEGIN:
		// Both ends are the caret itself: no sequence in front of or behind it is absorbed
		*p_begin = abs_offset;
		if (*p_end < *p_begin)
		{
			*p_end = *p_begin;
		}
		break;

	case EDITOR_ESC_BLOCK_END:
		if (*p_begin < 0)
		{
			*p_begin = abs_offset;
		}
		*p_end = abs_offset;
		if (*p_end < *p_begin) // Marked upwards from the end of the block
		{
			t = *p_begin;
			*p_begin = *p_end;
			*p_end = t;
		}
		break;

	case EDITOR_ESC_BLOCK_CLEAR:
		*p_begin = -1;
		*p_end = -1;
		break;

	case EDITOR_ESC_BLOCK_DELETE:
	{
		long delete_line;
		long delete_offset;
		long delete_prefix;
		long remaining;
		long deleted;
		long last_updated_line;

		if (*p_begin < 0 || *p_end <= *p_begin)
		{
			log_debug("Delete refused: no block marked");
			break;
		}
		if (abs_offset < *p_begin || abs_offset > *p_end)
		{
			log_debug("Delete refused: cursor outside the block");
			snprintf(p_msg, MSG_EXT_MAX_LEN, "| \033[31m光标不在块内\033[33m");
			break;
		}

		delete_line = 0;
		delete_prefix = 0;
		while (delete_line + 1 < p_editor_data->display_line_total &&
			   *p_begin >= delete_prefix + p_editor_data->display_line_lengths[delete_line])
		{
			delete_prefix += p_editor_data->display_line_lengths[delete_line];
			delete_line++;
		}
		delete_offset = *p_begin - delete_prefix;
		remaining = *p_end - *p_begin;

		while (!SYS_server_exit && remaining > 0)
		{
			int delete_whole_line;

			delete_whole_line = (delete_offset == 0 &&
								 p_editor_data->display_line_lengths[delete_line] > 0 &&
								 remaining >= p_editor_data->display_line_lengths[delete_line]);
			last_updated_line = delete_line;
			deleted = editor_data_delete(p_editor_data, &delete_line, &delete_offset,
										 &last_updated_line, delete_whole_line, 0);
			if (deleted <= 0)
			{
				break;
			}
			remaining -= deleted;
		}

		*p_begin = -1;
		*p_end = -1;

		if (delete_line < 0)
		{
			delete_line = 0;
		}
		else if (delete_line >= p_editor_data->display_line_total)
		{
			delete_line = p_editor_data->display_line_total - 1;
		}
		p_view->col_pos = editor_col_at_byte(p_editor_data->p_display_lines[delete_line],
											 delete_offset,
											 p_editor_data->display_line_widths[delete_line],
											 p_editor_data->utf8_fixed_width);
		editor_view_place_line(p_view, p_editor_data, screen_rows - EDITOR_TEXT_ROW_FIRST, delete_line);
		if (remaining <= 0)
		{
			snprintf(p_msg, MSG_EXT_MAX_LEN, "| \033[32m块已删除\033[33m");
		}
		break;
	}

	case EDITOR_ESC_BLOCK_COPY:
		if (*p_begin < 0 || *p_end < *p_begin)
		{
			log_debug("Copy refused: no block marked");
			break;
		}

		if (*p_end - *p_begin > EDITOR_CLIP_MAX_LEN)
		{
			log_error("Copy refused: block of %ld bytes exceeds %d", *p_end - *p_begin, EDITOR_CLIP_MAX_LEN);
			snprintf(p_msg, MSG_EXT_MAX_LEN, "| \033[31m块过大\033[33m");
			break;
		}

		lo = *p_begin;
		hi = *p_end;
		line_start = 0;
		for (i = 0; i < p_editor_data->display_line_total && line_start < hi; i++)
		{
			long line_len = p_editor_data->display_line_lengths[i];

			if (line_start + line_len > lo)
			{
				from = MAX(lo - line_start, 0);
				to = MIN(hi - line_start, line_len);
				memcpy(editor_clip + len, p_editor_data->p_display_lines[i] + from, (size_t)(to - from));
				len += to - from;
			}

			line_start += line_len;
		}
		editor_clip_len = len;
		break;

	case EDITOR_ESC_BLOCK_PASTE:
		if (editor_clip_len <= 0)
		{
			log_debug("Paste refused: nothing copied");
			break;
		}

		// The cap counts display lines, so what matters is how many this paste adds at the
		// caret: the data line it lands on is cut into prefix + clipboard + suffix and the
		// result is split the way the insert will split it, not the clipboard on its own
		lo = line;
		while (lo > 0 &&
			   !(p_editor_data->display_line_lengths[lo - 1] > 0 &&
				 p_editor_data->p_display_lines[lo - 1][p_editor_data->display_line_lengths[lo - 1] - 1] == '\n'))
		{
			lo--;
		}

		hi = line;
		while (hi + 1 < p_editor_data->display_line_total &&
			   !(p_editor_data->display_line_lengths[hi] > 0 &&
				 p_editor_data->p_display_lines[hi][p_editor_data->display_line_lengths[hi] - 1] == '\n'))
		{
			hi++;
		}

		line_start = 0; // Offset of the caret inside the data line
		line_len = 0;
		for (i = lo; i <= hi; i++)
		{
			line_len += p_editor_data->display_line_lengths[i];
			if (i < line)
			{
				line_start += p_editor_data->display_line_lengths[i];
			}
		}
		line_start += offset_in;

		old_lines = editor_text_display_lines(p_editor_data->p_display_lines[lo], line_len,
											  p_editor_data->cols, p_editor_data->utf8_fixed_width);

		// split_line_mode() stops at the terminator, so the assembled line needs one
		p = malloc((size_t)(line_len + editor_clip_len) + 1);
		if (p == NULL)
		{
			log_error("Paste refused: out of memory for the %ld byte check", line_len + editor_clip_len);
			break;
		}
		memcpy((char *)p, p_editor_data->p_display_lines[lo], (size_t)line_start);
		memcpy((char *)p + line_start, editor_clip, (size_t)editor_clip_len);
		memcpy((char *)p + line_start + editor_clip_len, p_editor_data->p_display_lines[lo] + line_start,
			   (size_t)(line_len - line_start));
		((char *)p)[line_len + editor_clip_len] = '\0';

		new_lines = editor_text_display_lines(p, line_len + editor_clip_len,
											  p_editor_data->cols, p_editor_data->utf8_fixed_width);
		free((void *)p);
		p = NULL;

		// Each cut the insert makes at a data line boundary can add one display line of its own
		lines = MAX(new_lines - old_lines, 0) + (line_len + editor_clip_len) / MAX_EDITOR_DATA_LINE_LENGTH;

		if (p_editor_data->display_line_total + lines > MAX_EDITOR_DATA_LINES)
		{
			log_error("Paste refused: %ld lines over the cap (total %ld of %d)",
					  lines, p_editor_data->display_line_total, MAX_EDITOR_DATA_LINES);
			snprintf(p_msg, MSG_EXT_MAX_LEN, "| \033[31m空间不足，粘贴取消\033[33m");
			break;
		}

		// A line feed is typed as the CR the input layer uses for a line break
		for (i = 0; i < editor_clip_len; i++)
		{
			editor_ins_buf[i] = (unsigned char)(editor_clip[i] == '\n' ? CR : editor_clip[i]);
		}
		editor_ins_len = (int)editor_clip_len;
		editor_ins_pos = 0;
		break;
	}
}

// Names of the draft files of the logged-in user. A guest has no draft, which also keeps the
// testers (empty BBS_username) away from the disk.
static int editor_recovery_path(char *p_path, size_t path_len, const char *p_suffix)
{
	int n;

	if (BBS_username[0] == '\0')
	{
		return -1;
	}

	n = snprintf(p_path, path_len, "%s/%s%s", VAR_EDIT_TEMP_DIR, BBS_username, p_suffix);
	if (n < 0 || (size_t)n >= path_len)
	{
		log_error("editor recovery: path too long");
		return -1;
	}

	return 0;
}

// Write the buffer to the draft file through a temporary name, so the file the next session
// offers is never a half-written one
static long editor_recovery_write(const EDITOR_DATA *p_editor_data)
{
	char path[FILE_PATH_LEN];
	char path_tmp[FILE_PATH_LEN];
	char path_bak[FILE_PATH_LEN];
	char *p_text = NULL;
	long len = 0;
	long i;
	int fd = -1;
	ssize_t written;

	if (editor_recovery_path(path, sizeof(path), "") < 0 ||
		editor_recovery_path(path_tmp, sizeof(path_tmp), ".tmp") < 0 ||
		editor_recovery_path(path_bak, sizeof(path_bak), ".bak") < 0)
	{
		return -1;
	}

	for (i = 0; i < p_editor_data->display_line_total; i++)
	{
		len += p_editor_data->display_line_lengths[i];
	}

	p_text = malloc((size_t)len + 1);
	if (p_text == NULL)
	{
		log_error("editor recovery: out of memory (%ld bytes)", len);
		return -1;
	}

	if (editor_data_save(p_editor_data, p_text, (size_t)len + 1) < 0)
	{
		log_error("editor recovery: serialize error");
		free(p_text);
		return -1;
	}

	if ((fd = open(path_tmp, O_WRONLY | O_CREAT | O_TRUNC, 0600)) < 0)
	{
		log_error("open(%s) error (%d)", path_tmp, errno);
		free(p_text);
		return -1;
	}

	written = write(fd, p_text, (size_t)len);
	if (close(fd) < 0 || written != (ssize_t)len)
	{
		log_error("write(%s) error (%d)", path_tmp, errno);
		unlink(path_tmp);
		free(p_text);
		return -1;
	}
	free(p_text);

	unlink(path_bak); // One generation of history is enough
	if (rename(path, path_bak) < 0 && errno != ENOENT)
	{
		log_error("rename(%s) error (%d)", path, errno);
	}

	if (rename(path_tmp, path) < 0)
	{
		log_error("rename(%s) error (%d)", path_tmp, errno);
		return -1;
	}

	return len;
}

// Throw away the throttled copy; a draft already offered to the user is left alone
static void editor_recovery_discard_tmp(void)
{
	char path[FILE_PATH_LEN];

	if (editor_recovery_path(path, sizeof(path), ".tmp") == 0)
	{
		unlink(path);
	}
}

static void editor_recovery_clear(void)
{
	char path[FILE_PATH_LEN];

	if (editor_recovery_path(path, sizeof(path), "") == 0)
	{
		unlink(path);
	}

	editor_recovery_discard_tmp();

	if (editor_recovery_path(path, sizeof(path), ".bak") == 0)
	{
		unlink(path);
	}
}

// When an editor starts with an empty document, offer the draft an abnormal end left behind.
// Returns the length of the text loaded into p_buf, or 0 for none. The prompt follows the other
// menus of the session: a default in brackets, CR takes it, and a key outside the choices is ignored.
static long editor_recovery_offer(char *p_buf, size_t buf_len)
{
	char path[FILE_PATH_LEN];
	int fd;
	int ch;
	long len;
	ssize_t n;

	if (p_buf == NULL || buf_len < 2 || editor_recovery_path(path, sizeof(path), "") < 0)
	{
		return 0;
	}

	if ((fd = open(path, O_RDONLY)) < 0)
	{
		return 0; // No draft: no question
	}
	close(fd);

	clearscr();
	moveto(screen_rows, 1);
	clrtoeol();
	prints("(L)载入, (D)丢弃 or (N)下次再询问? [N]: ");
	iflush();

	for (ch = 0; !SYS_server_exit; ch = igetch_t(BBS_max_user_idle_time))
	{
		switch (toupper(ch))
		{
		case KEY_NULL:
		case KEY_TIMEOUT:
			return 0;
		case CR:
		case 'N':
			return 0; // Keep the draft for the next time
		case 'L':
			if ((fd = open(path, O_RDONLY)) < 0)
			{
				return 0;
			}

			n = read(fd, p_buf, buf_len - 1);
			close(fd);

			if (n < 0)
			{
				log_error("read(%s) error (%d)", path, errno);
				return 0;
			}

			len = (long)n;
			p_buf[len] = '\0';

			editor_recovery_clear(); // The draft has been taken

			return len;
		case 'D':
			editor_recovery_clear();
			return 0;
		default: // Invalid selection
			continue;
		}
	}

	return 0;
}

int editor_display(EDITOR_DATA *p_editor_data)
{
	char msg[MSG_EXT_MAX_LEN];
	int ch = 0;
	char input_str[5];
	int str_len = 0;
	wchar_t wcs[2];
	char c;
	int input_ok;
	const int screen_begin_row = EDITOR_TEXT_ROW_FIRST;
	int screen_row_total = screen_rows - screen_begin_row;
	int loop;
	int eol, display_len;
	long display_line_in, offset_in;
	long display_line_out, offset_out;
	int scroll_rows;
	long last_updated_line = 0;
	int key_insert = 1;
	int i;
	int del_line;
	int exclude_lf;
	int tab_width = 0;
	int in_esc = 0;
	int esc_cmd = EDITOR_ESC_NONE;
	int esc_err = 0;
	int esc_action;
	int insert_ret;
	int view_bulk = 0;
	long block_begin = -1;
	long block_end = -1;
	long block_at = 0;
	long block_pending_at = -1;
	long block_pending_delta = 0;
	long paint_block_offset = 0;
	long paint_block_line = -1;
	int overwritten;
	int edited = 0;

	EDITOR_VIEW view;

	// An empty buffer has not been typed in yet: offer the draft an abnormal end left behind
	if (p_editor_data->display_line_total == 1 && p_editor_data->display_line_lengths[0] == 0)
	{
		char *p_recovery = malloc(ARTICLE_CONTENT_MAX_LEN);

		if (p_recovery != NULL)
		{
			if (editor_recovery_offer(p_recovery, ARTICLE_CONTENT_MAX_LEN) > 0)
			{
				editor_data_free_lines(p_editor_data);

				if (editor_data_load_into(p_editor_data, p_recovery, p_editor_data->cols) == NULL)
				{
					log_error("Loading the draft failed, starting with an empty document");

					if (editor_data_load_into(p_editor_data, "", p_editor_data->cols) == NULL)
					{
						log_error("Reloading an empty document failed as well");

						// Unrecoverable empty editor data, fill it with NULL instead
						memset(p_editor_data->p_display_lines, 0, sizeof(p_editor_data->p_display_lines));
						p_editor_data->display_line_total = 0;

						free(p_recovery);
						return KEY_NULL;
					}
				}
			}
			free(p_recovery);
		}
	}

	view.paint_line = 0;
	editor_anchor_top(&view);
	view.row_pos = 1;
	view.col_pos = 1;

	editor_ins_len = 0;
	editor_ins_pos = 0;

	msg[0] = '\0';

	clrline(view.paint_row, screen_rows);
	editor_status_row_dirty();
	editor_scroll_region_apply();

	for (loop = 1; !SYS_server_exit && loop;)
	{
		if (view.paint_line >= p_editor_data->display_line_total || view.paint_row > view.paint_end_row)
		{
			if (view_bulk == 2)
			{
				// Deferred from the arming site, where paint_row is still the top anchor:
				// this pass stops at the first row it did not paint, and only below it can
				// older text survive. A pass that filled the region gives an empty range.
				view_bulk = 0;
				clrregion(view.paint_row, EDITOR_REGION_BOTTOM);
			}

			editor_draw_status(p_editor_data, msg, editor_cursor_line(&view) + 1, key_insert,
							   view.row_pos, view.col_pos);

			tab_width = 0;
			str_len = 0;
			ch = editor_igetch_t(BBS_max_user_idle_time);
			while (!SYS_server_exit)
			{
				if (ch != KEY_NULL && ch != KEY_TIMEOUT)
				{
					BBS_last_access_tm = time(NULL);
				}

				// Editor dedicated ESC sequence; a question or its refusal lives in the message
				// part of the status bar, so every change of it breaks out to redraw the bar
				esc_action = editor_esc_key_handler(msg, ch, &in_esc, &esc_cmd, &esc_err);
				if (esc_action == EDITOR_ESC_RUN_PREVIEW)
				{
					esc_cmd = EDITOR_ESC_NONE; // The command consumed its ESC sequence
					editor_preview(p_editor_data, &view);
					// The preview was a full-screen sub-window: repaint as after the help screen
					ch = KEY_F5;
				}
				if (esc_action == EDITOR_ESC_RUN_BLOCK)
				{
					editor_block_pending_flush(&block_begin, &block_end,
											   &block_pending_at, &block_pending_delta);
					editor_block_command(esc_cmd, p_editor_data, &view, &block_begin, &block_end, msg);
					esc_cmd = EDITOR_ESC_NONE;
					// The marks changed what the text area shows: repaint it from the same top line
					screen_row_total = screen_rows - screen_begin_row;
					view.paint_line -= (view.paint_row - screen_begin_row);
					editor_anchor_top(&view);
					clrline(screen_begin_row, screen_rows);
					editor_status_row_dirty();
					break;
				}
				if (esc_action == EDITOR_ESC_BREAK)
				{
					break; // Redraw the status bar with the question or its refusal
				}
				if (esc_action == EDITOR_ESC_SWALLOW) // A key of no ESC command is thrown away
				{
					ch = editor_igetch_t(BBS_max_user_idle_time);
					continue;
				}

				// A NUL byte from the terminal ends any pending ESC question, putting the
				// standard hints back on the status bar
				if (ch == 0)
				{
					editor_msg_reset(msg);
				}

				if (ch == '\t')
				{
					ch = ' ';
					tab_width = TAB_SIZE - ((int)(view.col_pos - 1) % TAB_SIZE) - 1;
				}

				if (ch < 256 && (ch & 0x80)) // head of multi-byte character
				{
					str_len = 0;
					c = (char)(ch & 0xf0);
					while (c & 0x80)
					{
						input_str[str_len] = (char)(ch - 256);
						str_len++;
						c = (char)((c & 0x7f) << 1);

						if ((c & 0x80) == 0) // Input completed
						{
							break;
						}

						// Expect additional bytes of input
						ch = editor_igetch(100);				 // 0.1 second
						if (ch == KEY_NULL || ch == KEY_TIMEOUT) // Ignore received bytes if no futher input
						{
							log_debug("Ignore %d bytes of incomplete UTF8 character", str_len);
							str_len = 0;
							break;
						}
					}
					input_str[str_len] = '\0';
				}

				if ((ch >= 32 && ch < 127) || str_len >= 2 ||			   // Printable character or multi-byte character
					ch == CR || (ch == KEY_ESC && KEY_ESC_arg == KEY_ESC)) // Special character
				{
					editor_msg_reset(msg); // A block command's notice is one key old

					// Refresh current action while user input
					if (user_online_update(NULL) < 0)
					{
						log_error("user_online_update(NULL) error");
					}

					if (str_len == 0) // ch >= 32 && ch < 127
					{
						input_str[0] = (char)ch;
						str_len = 1;
					}

					display_line_in = editor_cursor_line(&view);
					offset_in = split_line_mode(p_editor_data->p_display_lines[display_line_in],
												(int)view.col_pos - 1, &eol, &display_len, 0,
												p_editor_data->utf8_fixed_width);
					display_line_out = display_line_in;
					offset_out = offset_in;

					last_updated_line = display_line_in;
					overwritten = 0;

					if (block_begin >= 0 && key_insert && block_pending_at < 0)
					{
						block_at = editor_abs_offset(p_editor_data, display_line_in, offset_in);
					}

					if (!key_insert) // overwrite
					{
						if ((overwritten = editor_data_delete(p_editor_data, &display_line_out, &offset_out,
															  &last_updated_line, 0, 0)) < 0)
						{
							log_error("editor_data_delete() error");
							overwritten = 0;
						}
					}

					insert_ret = editor_data_insert(p_editor_data, &display_line_out, &offset_out,
													input_str, str_len, &last_updated_line);
					if (block_begin >= 0)
					{
						if (key_insert)
						{
							if (insert_ret >= 0)
							{
								if (block_pending_at < 0)
								{
									block_pending_at = block_at;
								}
								block_pending_delta += str_len - overwritten;
							}
						}
						else
						{
							block_at = editor_abs_offset(p_editor_data, display_line_in, offset_in);
							editor_block_adjust(&block_begin, &block_end, block_at, str_len - overwritten);
						}
					}
					if (insert_ret < 0)
					{
						// One line per second for the same reason as the limit branch above
						static time_t insert_error_tm = 0;
						time_t now_tm = time(NULL);

						if (now_tm != insert_error_tm)
						{
							insert_error_tm = now_tm;
							log_error("editor_data_insert(str_len=%d, ret=%d) error,"
									  " display_line_total=%ld of %d",
									  str_len, insert_ret, p_editor_data->display_line_total,
									  MAX_EDITOR_DATA_LINES);
						}
					}
					else
					{
						edited = 1;

						editor_anchor_cursor_row(&view, last_updated_line);

						scroll_rows = MAX(0, (int)(display_line_out - display_line_in) - (view.paint_end_row - view.paint_row));

						if (scroll_rows > 0)
						{
							if (BBS_editor_scroll_region != 0)
							{
								moveto(EDITOR_REGION_BOTTOM, 1);
								for (i = 0; i < scroll_rows; i++)
								{
									prints("\n");
								}
							}
							else
							{
								moveto(screen_rows, 0);
								clrtoeol();
								editor_status_row_dirty();
								for (i = 0; i < scroll_rows; i++)
								{
									// prints("\033[S"); // Scroll up 1 line
									prints("\n"); // Legacy Cterm only works with this line
								}
							}

							view.paint_row -= scroll_rows;
							if (view.paint_row < screen_begin_row)
							{
								view.paint_line += (screen_begin_row - view.paint_row);
								view.paint_row = screen_begin_row;
							}
							view.row_pos = view.paint_end_row;
						}
						else // if (scroll_lines == 0)
						{
							view.row_pos += (display_line_out - display_line_in);
						}

						if (offset_out != offset_in)
						{
							if (display_line_out != display_line_in)
							{
								view.col_pos = 1;
							}
							if (offset_out > 0)
							{
								if (mbstowcs(wcs, input_str, 1) == (size_t)-1)
								{
									log_error("mbstowcs() error");
								}
								view.col_pos += (str_len == 1 ? 1 : str_char_width(p_editor_data->utf8_fixed_width, wcs[0]));
							}
						}
					}

					if (display_line_out != display_line_in) // Output on line change
					{
						if (BBS_editor_scroll_region == 0)
						{
							break;
						}
						else
						{
							view_bulk = 1;
						}
					}

					if (ch == ' ' && tab_width > 0)
					{
						tab_width--;
					}
					else
					{
						ch = editor_igetch(0);
						if (ch == KEY_NULL || ch == KEY_TIMEOUT) // Output if no futher input
						{
							break;
						}
					}

					str_len = 0;
					continue;
				}
				else if (ch == KEY_DEL || ch == BACKSPACE || ch == Ctrl('K') || ch == Ctrl('Y')) // Del
				{
					editor_msg_reset(msg); // A block command's notice is one key old

					if (block_begin >= 0)
					{
						editor_block_pending_flush(&block_begin, &block_end,
												   &block_pending_at, &block_pending_delta);
					}

					// Refresh current action while user input
					if (user_online_update(NULL) < 0)
					{
						log_error("user_online_update(NULL) error");
					}

					del_line = 0;
					exclude_lf = 0;

					if (ch == BACKSPACE)
					{
						if (editor_cursor_line(&view) <= 0 && view.col_pos <= 1) // Forbidden
						{
							break; // force output prior operation result if any
						}

						offset_in = split_line_mode(p_editor_data->p_display_lines[editor_cursor_line(&view)],
													(int)view.col_pos - 1, &eol, &display_len, 0,
													p_editor_data->utf8_fixed_width);
						view.col_pos = display_len;
						if (view.col_pos < 1 && editor_cursor_line(&view) >= 0)
						{
							view.row_pos--;
							view.col_pos = MAX(1, p_editor_data->display_line_widths[editor_cursor_line(&view)]);
						}
					}
					else if (ch == Ctrl('K'))
					{
						del_line = 1;
						exclude_lf = 1;
					}
					else if (ch == Ctrl('Y'))
					{
						view.col_pos = 1;
						del_line = 1;
					}

					display_line_in = editor_cursor_line(&view);
					offset_in = split_line_mode(p_editor_data->p_display_lines[display_line_in],
												(int)view.col_pos - 1, &eol, &display_len, 0,
												p_editor_data->utf8_fixed_width);
					display_line_out = display_line_in;
					offset_out = offset_in;

					if ((str_len = editor_data_delete(p_editor_data, &display_line_out, &offset_out,
													  &last_updated_line, del_line, exclude_lf)) < 0)
					{
						log_error("editor_data_delete() error: %d", str_len);
					}
					else
					{
						if (str_len > 0)
						{
							edited = 1;
						}

						view.col_pos = display_len + 1; // Set col_pos to accurate pos

						editor_anchor_cursor_row(&view, last_updated_line);

						if (view.paint_row < screen_begin_row) // the cursor row is at or above the window top
						{
							view.row_pos = screen_begin_row;
							editor_anchor_top(&view);
						}

						// Exceed end
						if (view.paint_line + (screen_row_total - view.paint_row) >= p_editor_data->display_line_total &&
							p_editor_data->display_line_total > screen_row_total)
						{
							scroll_rows = (int)((view.paint_line - (view.paint_row - screen_begin_row)) -
												(p_editor_data->display_line_total - screen_row_total));

							view.paint_line = editor_last_top_line(p_editor_data, screen_row_total);
							view.row_pos += scroll_rows;
							editor_anchor_top(&view);
						}

						clrline(view.paint_row, view.paint_end_row);
					}

					if (block_begin >= 0)
					{
						block_at = editor_abs_offset(p_editor_data, display_line_in, offset_in);
						editor_block_adjust(&block_begin, &block_end, block_at, -str_len);
					}

					if (display_line_out != display_line_in) // Output on line change
					{
						if (BBS_editor_scroll_region == 0)
						{
							break;
						}
						else
						{
							view_bulk = 1;
						}
					}

					ch = editor_igetch(0);
					if (ch == KEY_NULL || ch == KEY_TIMEOUT) // Output if no futher input
					{
						break;
					}

					str_len = 0;
					continue;
				}

				input_ok = 1;
				switch (ch)
				{
				case KEY_NULL:
					log_debug("KEY_NULL");
					goto cleanup;
				case KEY_TIMEOUT:
					log_debug("User input timeout");
					goto cleanup;
				case Ctrl('W'):
				case Ctrl('X'):
					loop = 0;
					break;
				case Ctrl('S'): // Start of line
				case KEY_CTRL_LEFT:
					view.col_pos = 1;
					break;
				case Ctrl('E'): // End of line
				case KEY_CTRL_RIGHT:
					if (editor_at_last_line(&view, p_editor_data)) // cursor at the last display line
					{
						// last display line does NOT have \n in the end
						view.col_pos = p_editor_data->display_line_widths[editor_cursor_line(&view)] + 1;
						break;
					}
					view.col_pos = MAX(1, p_editor_data->display_line_widths[editor_cursor_line(&view)]);
					break;
				case Ctrl('T'): // Top of screen
				case KEY_CTRL_UP:
					view.row_pos = screen_begin_row;
					editor_clamp_column(&view, p_editor_data);
					break;
				case Ctrl('B'): // Bottom of screen
				case KEY_CTRL_DOWN:
					if (p_editor_data->display_line_total < screen_row_total)
					{
						view.row_pos = p_editor_data->display_line_total;
					}
					else
					{
						view.row_pos = screen_rows - 1;
					}
					if (view.paint_line + (screen_row_total - (view.paint_row - screen_begin_row)) >= p_editor_data->display_line_total) // Reach end
					{
						// last display line does NOT have \n in the end
						view.col_pos = MIN(view.col_pos, p_editor_data->display_line_widths[editor_cursor_line(&view)] + 1);
					}
					else
					{
						editor_clamp_column(&view, p_editor_data);
					}
					break;
				case KEY_INS:
					key_insert = !key_insert;
					break;
				case KEY_HOME:
					view.row_pos = 1;
					view.col_pos = 1;
					if (editor_at_doc_begin(&view)) // Reach begin
					{
						break;
					}
					view.paint_line = 0;
					editor_anchor_top(&view);
					clrline(view.paint_row, screen_rows);
					editor_status_row_dirty();
					break;
				case KEY_END:
					if (p_editor_data->display_line_total < screen_row_total)
					{
						view.row_pos = p_editor_data->display_line_total;
						view.col_pos = p_editor_data->display_line_widths[editor_cursor_line(&view)] + 1;
						break;
					}
					view.paint_line = editor_last_top_line(p_editor_data, screen_row_total);
					editor_anchor_top(&view);
					view.row_pos = screen_rows - 1;
					view.col_pos = p_editor_data->display_line_widths[editor_cursor_line(&view)] + 1;
					clrline(view.paint_row, screen_rows);
					editor_status_row_dirty();
					break;
				case KEY_LEFT:
					if (!editor_step_left(p_editor_data, &view))
					{
						editor_move_row_up(p_editor_data, &view);
					}
					break;
				case KEY_UP:
					editor_move_row_up(p_editor_data, &view);
					break;
				case KEY_RIGHT:
					if (!editor_step_right(p_editor_data, &view))
					{
						editor_move_row_down(p_editor_data, &view, screen_row_total);
					}
					break;
				case KEY_DOWN:
					editor_move_row_down(p_editor_data, &view, screen_row_total);
					break;
				case KEY_PGUP:
					if (editor_at_doc_begin(&view)) // Reach begin
					{
						break;
					}
					// The mirror of the page-down step, which on a short document lands below zero and
					// is clamped to the first line by the next statement.
					view.paint_line -= ((screen_row_total - 1) + (view.paint_row - screen_begin_row));
					if (view.paint_line < 0)
					{
						view.paint_line = 0;
					}
					editor_anchor_top(&view);
					editor_clamp_column(&view, p_editor_data);
					clrline(view.paint_row, screen_rows);
					editor_status_row_dirty();
					break;
				case KEY_PGDN:
					if (view.paint_line + screen_row_total - (view.paint_row - screen_begin_row) >= p_editor_data->display_line_total) // Reach end
					{
						break;
					}
					// A page down, less the rows the window has already moved past: measured -1 on a
					// fully drawn page, and the redraw then fills the window from the new top line.
					view.paint_line += (screen_row_total - 1) - (view.paint_row - screen_begin_row);
					if (view.paint_line + screen_row_total > p_editor_data->display_line_total) // No enough lines to display
					{
						view.paint_line = editor_last_top_line(p_editor_data, screen_row_total);
					}
					editor_anchor_top(&view);
					editor_clamp_column(&view, p_editor_data);
					clrline(view.paint_row, screen_rows);
					editor_status_row_dirty();
					break;
				case KEY_RESIZE:
					if (editor_handle_resize(p_editor_data, &view, &screen_row_total) < 0)
					{
						ch = KEY_NULL;
						goto cleanup;
					}
					break;
				case Ctrl('Q'):
				case KEY_F1:
					if (!show_help) // Not re-entrant
					{
						break;
					}
					// Display help information. The pager fills the screen, so the editor's
					// scrolling region has to be off while it runs or its last line feed would
					// scroll the first row away
					show_help = 0;
					if (BBS_editor_scroll_region != 0)
					{
						prints("\033[r");
					}
					display_file(DATA_EDITOR_HELP, 1);
					if (BBS_editor_scroll_region != 0)
					{
						editor_scroll_region_apply();
					}
					show_help = 1;
				case KEY_F5:
					// Refresh after display help information, which may have absorbed a resize
					screen_row_total = screen_rows - screen_begin_row;
					view.paint_line -= (view.paint_row - screen_begin_row);
					// The help text may have absorbed a resize, so re-anchor exactly as the resize
					// case does: no blank rows under the text and the cursor back on its line
					offset_in = view.paint_line + (view.row_pos - screen_begin_row);
					editor_view_place_line(&view, p_editor_data, screen_row_total, offset_in);
					clrline(view.paint_row, screen_rows);
					editor_status_row_dirty();
					break;
				case 0:
					// A NUL byte arriving from the terminal asks for the bottom row to be shown
					// again. Dropping the cache makes the next draw of that row a whole-row write;
					// the row itself is drawn by the redraw gate at the top of the loop.
					editor_status_row_dirty();
					break;
				default:
					input_ok = 0;
					break;
				}

				// Refresh current action while user input
				if (user_online_update(NULL) < 0)
				{
					log_error("user_online_update(NULL) error");
				}

				if (input_ok)
				{
					break;
				}

				ch = editor_igetch_t(BBS_max_user_idle_time);
			}

			editor_block_pending_flush(&block_begin, &block_end,
									   &block_pending_at, &block_pending_delta);

			if (view_bulk == 1)
			{
				// Refresh view after bulk operations
				screen_row_total = screen_rows - screen_begin_row;
				view.paint_line -= (view.paint_row - screen_begin_row);
				offset_in = view.paint_line + (view.row_pos - screen_begin_row);
				editor_view_place_line(&view, p_editor_data, screen_row_total, offset_in);

				view_bulk = 2;
			}

			// The window may have moved and the text may have changed: the next paint pass
			// works out the first row's byte offset again
			paint_block_line = -1;

			continue;
		}

		if (block_begin >= 0 && (paint_block_line < 0 || paint_block_line + 1 != view.paint_line))
		{
			paint_block_offset = editor_abs_offset(p_editor_data, view.paint_line, 0);
		}
		editor_render_line(p_editor_data, &view, paint_block_offset, block_begin, block_end);
		paint_block_offset += p_editor_data->display_line_lengths[view.paint_line];
		paint_block_line = view.paint_line;
		view.paint_line++;
		view.paint_row++;
	}

cleanup:
	// Give the whole screen back to the caller: the region was set for the text area only
	if (BBS_editor_scroll_region != 0)
	{
		prints("\033[r");
	}

	// A session that ends without the caller's confirmation leaves its draft behind, but only
	// when this session actually changed the document; a normal exit only clears an intermediate
	// file a killed earlier run may have left
	if (ch == KEY_NULL || ch == KEY_TIMEOUT || ch == 0)
	{
		if (edited && (p_editor_data->display_line_total > 1 || p_editor_data->display_line_lengths[0] > 0))
		{
			editor_recovery_write(p_editor_data);
		}
	}
	else
	{
		editor_recovery_discard_tmp();
	}

	// Exit keys can drop a bulk refresh before its tail clear, leaving rows below the last
	// paint stale; every caller clears the screen before drawing its own next prompt.
	return ch;
}
