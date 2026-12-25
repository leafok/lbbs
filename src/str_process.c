/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * str_process
 *   - common string processing features with UTF-8 support
 *
 * Copyright (C) 2004-2005, 2025-2026  Ling YE <leaflet@leafok.com>
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "common.h"
#include "log.h"
#include "str_process.h"
#include <ctype.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

int UTF8_fixed_width = 1;
int UTF8_gbk_output = 0;

int str_tz_colon(const char *tz, char *out, size_t out_len)
{
	size_t len;
	int offset;

	if (out == NULL || out_len == 0)
	{
		return -1;
	}

	len = (tz == NULL ? 0 : strlen(tz));
	offset = (len == 5 && (tz[0] == '+' || tz[0] == '-') &&
			  isdigit((unsigned char)tz[1]) && isdigit((unsigned char)tz[2]) &&
			  isdigit((unsigned char)tz[3]) && isdigit((unsigned char)tz[4]));

	if (offset)
	{
		char tmp[7];

		if (out_len < sizeof(tmp))
		{
			return -1;
		}

		tmp[0] = tz[0];
		tmp[1] = tz[1];
		tmp[2] = tz[2];
		tmp[3] = ':';
		tmp[4] = tz[3];
		tmp[5] = tz[4];
		tmp[6] = '\0';
		memcpy(out, tmp, sizeof(tmp));

		return 0;
	}

	if (len + 1 > out_len)
	{
		return -1;
	}
	if (len > 0 && out != tz)
	{
		memcpy(out, tz, len);
	}
	out[len] = '\0';

	return 0;
}

int str_rewrite_reply_title(const char *title, char *out, size_t out_len)
{
	static const char reply_prefix[] = "Re: ";
	static const char collapsed_prefix[] = "Re: ... ";
	const size_t reply_prefix_len = sizeof(reply_prefix) - 1;
	const size_t collapsed_prefix_len = sizeof(collapsed_prefix) - 1;
	size_t j = 0;
	size_t copy_len;

	if (title == NULL || out == NULL || out_len == 0)
	{
		return -1;
	}

	while (strncmp(title + j, reply_prefix, reply_prefix_len) == 0)
	{
		j += reply_prefix_len;
	}

	if (j >= 2 * reply_prefix_len)
	{
		copy_len = strlen(title + j);
		if (collapsed_prefix_len + copy_len + 1 > out_len)
		{
			return -1;
		}
		memmove(out, collapsed_prefix, collapsed_prefix_len);
		memmove(out + collapsed_prefix_len, title + j, copy_len + 1);
	}
	else
	{
		copy_len = strlen(title);
		if (copy_len + 1 > out_len)
		{
			return -1;
		}
		memmove(out, title, copy_len + 1);
	}

	return 0;
}

// Display width of one decoded character: a fixed-width terminal renders every
// multi-byte character as 2 columns; otherwise ask wcwidth() so East Asian wide
// characters count 2 and combining characters count 0.
int str_char_width(int utf8_fixed_width, wchar_t wc)
{
	if (!utf8_fixed_width && UTF8_gbk_output && wc == 0x30fb)
	{
		return 1;
	}

	return (utf8_fixed_width ? 2 : wcwidth(wc));
}

int str_char_width_undecoded(int utf8_fixed_width)
{
	// Nothing was decodable, so there is no width to ask about: a fixed-width terminal still shows the
	// bytes two per character, a variable-width one falls back to one
	return (utf8_fixed_width ? 2 : 1);
}

int str_length_mode(const char *str, int skip_ctrl_seq, int utf8_fixed_width)
{
	int str_len;
	char input_str[5];
	wchar_t wcs[2];
	int wc_len;
	int i;
	char c;
	int ret = 0;

	for (i = 0; str[i] != '\0'; i++)
	{
		c = str[i];

		if (c == '\r' || c == '\7') // skip
		{
			continue;
		}

		if (skip_ctrl_seq && c == '\033' && str[i + 1] == '[') // Skip control sequence
		{
			for (i = i + 2; isdigit((unsigned char)str[i]) || str[i] == ';' || str[i] == '?'; i++)
				;

			if (str[i] == 'm') // valid
			{
				// skip
			}
			else if (isalpha((unsigned char)str[i]))
			{
				// unsupported ANSI CSI command
			}
			else
			{
				i--;
			}

			continue;
		}

		// Process UTF-8 Chinese characters
		if (c & 0x80) // head of multi-byte character
		{
			str_len = 0;
			c = (char)(c & 0xf0);
			while (c & 0x80)
			{
				if (str[i + str_len] == '\0')
				{
					log_error("Truncated multi-byte sequence, i=%d, str_len=%d", i, str_len);
					break;
				}
				input_str[str_len] = str[i + str_len];
				str_len++;
				c = (char)((c & 0x7f) << 1);
			}
			input_str[str_len] = '\0';

			if (mbstowcs(wcs, input_str, 1) == (size_t)-1)
			{
				log_debug("mbstowcs(%s) error", input_str);
				wc_len = str_char_width_undecoded(utf8_fixed_width);
			}
			else
			{
				wc_len = str_char_width(utf8_fixed_width, wcs[0]);
			}

			i += (str_len - 1);
			ret += wc_len;
		}
		else
		{
			ret++;
		}
	}

	return ret;
}

/**
 * Split one display line from buffer, bounded by max_display_len columns.
 *
 * CR and BEL are dropped free of charge, optional ANSI CSI sequences are skipped
 * at zero display width, and each character is measured with str_char_width().
 * '\n' counts as 1 column wide (terminal editor convention) and ends the line
 * with *p_eol = 1.
 *
 * @param buffer           NUL-terminated input string
 * @param max_display_len  maximum display width in columns
 * @param p_eol            output: 1 when the returned slice ends with '\n'
 * @param p_display_len    output: display width of the returned slice
 * @param skip_ctrl_seq    non-zero to skip ANSI CSI sequences
 * @param utf8_fixed_width non-zero to count each multi-byte character as 2 columns
 * @return byte length of the returned slice
 */
int split_line_mode(const char *buffer, int max_display_len, int *p_eol, int *p_display_len, int skip_ctrl_seq, int utf8_fixed_width)
{
	int i;
	*p_eol = 0;
	*p_display_len = 0;
	char c;
	int str_len;
	char input_str[5];
	wchar_t wcs[2];
	int wc_len;
	// CR, BEL and zero-width characters cost no display column, so on their own they
	// would let a line grow without bound and overflow the fixed block a caller stores
	// it in (the editor data line, for one). Four bytes per column is the widest a
	// UTF-8 character can be, so this many bytes still fit a buffer sized for the width.
	int max_line_bytes = (max_display_len > (INT_MAX - 4) / 4 ? INT_MAX : max_display_len * 4 + 4);

	for (i = 0; buffer[i] != '\0'; i++)
	{
		c = buffer[i];

		if (c == '\r' || c == '\7') // skip
		{
			if (i >= max_line_bytes)
			{
				break;
			}
			continue;
		}

		if (skip_ctrl_seq && c == '\033' && buffer[i + 1] == '[') // Skip control sequence
		{
			int k = i + 2;

			// Parameters are digits, ';' and '?'; a final byte closes the sequence. Only
			// such a sequence may be skipped, so that text behind an ESC [ is not eaten
			while (buffer[k] != '\0' &&
				   (isdigit((unsigned char)buffer[k]) || buffer[k] == ';' || buffer[k] == '?'))
			{
				k++;
			}

			if (buffer[k] == 'm' || isalpha((unsigned char)buffer[k])) // Complete sequence
			{
				i = k; // The whole sequence costs no display width
			}
			else if (buffer[k] == '\0')
			{
				// The string ends inside the sequence. An unterminated sequence is not part
				// of the line: its bytes are not counted, so a caller that emits the
				// returned slice never sends a sequence it cannot complete
				break;
			}
			else
			{
				// Not a sequence after all: drop the scanned prefix only, so the byte
				// that ended the scan is measured normally and the NUL is not stepped
				// over (which would read past the end of the string)
				i = k - 1;
			}

			continue;
		}

		if (c & 0x80) // head of multi-byte character
		{
			// Count the continuation bytes from the leading byte to get the sequence length
			str_len = 0;
			c = (char)(c & 0xf0);
			while (c & 0x80)
			{
				if (buffer[i + str_len] == '\0')
				{
					log_error("Truncated multi-byte sequence, i=%d, str_len=%d", i, str_len);
					break;
				}
				input_str[str_len] = buffer[i + str_len];
				str_len++;
				c = (char)((c & 0x7f) << 1);
			}
			input_str[str_len] = '\0';

			// Decode to a wide character to obtain its display width
			if (mbstowcs(wcs, input_str, 1) == (size_t)-1)
			{
				log_debug("mbstowcs(%s) error", input_str);
				wc_len = str_char_width_undecoded(utf8_fixed_width);
			}
			else
			{
				wc_len = str_char_width(utf8_fixed_width, wcs[0]);
			}

			// Stop before exceeding max_display_len
			if (*p_display_len + wc_len > max_display_len)
			{
				break;
			}

			if (wc_len <= 0 && i + str_len > max_line_bytes) // A character of no width cannot bound the line by itself
			{
				break;
			}

			i += (str_len - 1);
			(*p_display_len) += wc_len;
		}
		else
		{
			if (*p_display_len + 1 > max_display_len)
			{
				break;
			}
			(*p_display_len)++;

			// \n is regarded as 1 character wide in terminal editor, which is different from Web version
			if (c == '\n')
			{
				i++;
				*p_eol = 1;
				break;
			}
		}
	}

	return i;
}

long split_data_lines_mode(const char *p_buf, int max_display_len, long *p_line_offsets, long line_offsets_count,
						   int skip_ctrl_seq, int *p_line_widths, int utf8_fixed_width)
{
	int line_cnt = 0;
	int len;
	int end_of_line = 0;
	int display_len = 0;

	p_line_offsets[line_cnt] = 0L;

	do
	{
		// Exceed max_line_cnt
		if (line_cnt + 1 >= line_offsets_count)
		{
			log_debug("Line count %d reaches limit %ld", line_cnt + 1, line_offsets_count);
			return line_cnt;
		}

		len = split_line_mode(p_buf, max_display_len, &end_of_line, &display_len, skip_ctrl_seq, utf8_fixed_width);

		if (p_line_widths)
		{
			p_line_widths[line_cnt] = display_len;
		}

		p_line_offsets[line_cnt + 1] = p_line_offsets[line_cnt] + len;
		line_cnt++;
		p_buf += len;
	} while (len > 0 && (p_buf[0] != '\0' || end_of_line));

	return line_cnt;
}

int str_filter(char *buffer, int skip_ctrl_seq)
{
	int i;
	int j;

	for (i = 0, j = 0; buffer[i] != '\0'; i++)
	{
		if (buffer[i] == '\r' || buffer[i] == '\7') // skip
		{
			continue;
		}

		if (skip_ctrl_seq && buffer[i] == '\033' && buffer[i + 1] == '[') // Skip control sequence
		{
			int k = i + 2;

			// Parameters are digits, ';' and '?'; a final byte closes the sequence. Only
			// such a sequence may be dropped, so that text behind an ESC [ is not eaten
			while (buffer[k] != '\0' &&
				   (isdigit((unsigned char)buffer[k]) || buffer[k] == ';' || buffer[k] == '?'))
			{
				k++;
			}

			if (buffer[k] == 'm' || isalpha((unsigned char)buffer[k])) // Complete sequence
			{
				i = k; // Drop the whole sequence
			}
			else
			{
				// Not a sequence after all: drop the scanned prefix only, so the byte
				// that ended the scan stays in the text and the NUL is not stepped
				// over (which would copy past the end of the string)
				i = k - 1;
			}

			continue;
		}

		buffer[j] = buffer[i];
		j++;
	}

	buffer[j] = '\0';

	return j;
}

size_t str_utf8_prefix(const char *str, size_t max_chars)
{
	const unsigned char *p = (const unsigned char *)str;
	size_t chars = 0;

	while (*p != '\0' && chars < max_chars)
	{
		size_t seq = 1;

		if ((*p & 0xE0) == 0xC0)
		{
			seq = 2;
		}
		else if ((*p & 0xF0) == 0xE0)
		{
			seq = 3;
		}
		else if ((*p & 0xF8) == 0xF0)
		{
			seq = 4;
		}
		if (seq > 1)
		{
			size_t k = 1;

			while (k < seq && p[k] != '\0' && (p[k] & 0xC0) == 0x80)
			{
				k++;
			}
			if (k != seq)
			{
				seq = 1;
			}
		}
		p += seq;
		chars++;
	}

	return (size_t)(p - (const unsigned char *)str);
}

int str_length(const char *str, int skip_ctrl_seq)
{
	return str_length_mode(str, skip_ctrl_seq, UTF8_fixed_width);
}

int split_line(const char *buffer, int max_display_len, int *p_eol, int *p_display_len, int skip_ctrl_seq)
{
	return split_line_mode(buffer, max_display_len, p_eol, p_display_len, skip_ctrl_seq, UTF8_fixed_width);
}

long split_data_lines(const char *p_buf, int max_display_len, long *p_line_offsets, long line_offsets_count,
					  int skip_ctrl_seq, int *p_line_widths)
{
	return split_data_lines_mode(p_buf, max_display_len, p_line_offsets, line_offsets_count, skip_ctrl_seq,
								 p_line_widths, UTF8_fixed_width);
}

// Measure a string that carries colour sequences, so a caller that has to write only part of it can
// start at an atom boundary and still leave the terminal with the attributes the skipped prefix had
// established. The status row of the editor is one such caller; nothing here knows about it.

// Walk p_text in display atoms -- one escape sequence, or one codepoint measured with the same width
// rule split_line_mode uses -- up to byte_pos, and folds the SGR sequences strictly before the atom
// that holds byte_pos. A later parameter overrides an earlier one, so they collapse into one state.
// The sequence that byte_pos falls inside of is not folded: it belongs to what the caller writes.
// Walking atoms, rather than scanning for the next ESC, is what keeps a colour sequence whole.
// Returns 0 when the text uses something outside the modelled subset (reset, bold and its off form,
// and the eight foreground and background colours) or holds a truncated character, so the caller can
// fall back to writing the whole string.
int str_sgr_scan(const char *p_text, size_t byte_pos, int utf8_fixed_width, str_sgr_t *p_sgr)
{
	size_t i = 0;
	size_t text_len = strlen(p_text);

	p_sgr->fg = STR_SGR_DEFAULT;
	p_sgr->bg = STR_SGR_DEFAULT;
	p_sgr->bold = STR_SGR_DEFAULT;

	while (i < byte_pos && i < text_len)
	{
		size_t atom = 1;
		int width = 1;

		if ((unsigned char)p_text[i] == 0x1b)
		{
			int params[STR_SGR_PARAMS_MAX];
			int count = 0;
			int value = 0;
			int have = 0;
			size_t j = i + 1;
			int k;

			if (p_text[j] != '[')
			{
				return 0;
			}

			j++;

			while (p_text[j] != '\0' && p_text[j] != 'm' && ((p_text[j] >= '0' && p_text[j] <= '9') || p_text[j] == ';'))
			{
				if (p_text[j] == ';')
				{
					if (count >= STR_SGR_PARAMS_MAX)
					{
						return 0;
					}

					// an empty field between semicolons means 0
					params[count++] = have ? value : 0;
					value = 0;
					have = 0;
					j++;
					continue;
				}

				value = value * 10 + (p_text[j] - '0');
				have = 1;
				j++;
			}

			if (p_text[j] != 'm')
			{
				return 0;
			}

			j++;

			if (have)
			{
				if (count >= STR_SGR_PARAMS_MAX)
				{
					return 0;
				}

				params[count++] = value;
			}

			if (count == 0)
			{
				params[count++] = 0; // "\033[m" is a reset
			}

			atom = j - i;

			if (i + atom > byte_pos)
			{
				break;
			}

			for (k = 0; k < count; k++)
			{
				int v = params[k];

				if (v == 0)
				{
					p_sgr->fg = STR_SGR_DEFAULT;
					p_sgr->bg = STR_SGR_DEFAULT;
					p_sgr->bold = STR_SGR_DEFAULT;
				}
				else if (v == 1)
				{
					p_sgr->bold = 1;
				}
				else if (v == 22)
				{
					p_sgr->bold = STR_SGR_DEFAULT;
				}
				else if (v >= 30 && v <= 37)
				{
					p_sgr->fg = v - 30;
				}
				else if (v == 39)
				{
					p_sgr->fg = STR_SGR_DEFAULT;
				}
				else if (v >= 40 && v <= 47)
				{
					p_sgr->bg = v - 40;
				}
				else if (v == 49)
				{
					p_sgr->bg = STR_SGR_DEFAULT;
				}
				else
				{
					return 0;
				}
			}

			i += atom;
			continue;
		}

		if ((p_text[i] & 0xf8) == 0xf0)
		{
			atom = 4;
		}
		else if ((p_text[i] & 0xf0) == 0xe0)
		{
			atom = 3;
		}
		else if ((p_text[i] & 0xe0) == 0xc0)
		{
			atom = 2;
		}

		if (i + atom > byte_pos || i + atom > text_len)
		{
			break;
		}

		if (atom > 1)
		{
			wchar_t wc = (wchar_t)(p_text[i] & (0xff >> (atom + 1)));
			size_t b;

			for (b = 1; b < atom; b++)
			{
				if (((unsigned char)p_text[i + b] & 0xc0) != 0x80)
				{
					return 0;
				}

				wc = (wc << 6) | (wchar_t)((unsigned char)p_text[i + b] & 0x3f);
			}

			width = str_char_width(utf8_fixed_width, wc);
			if (width < 1 || width > 2)
			{
				return 0;
			}
		}

		i += atom;
	}

	return 1;
}

// Write the single sequence that leaves the terminal in p_sgr, or an empty string when it asks for
// nothing the default state does not already give. Returns the byte count, excluding the terminator,
// or -1 when p_out is too small.
int str_sgr_prefix(const str_sgr_t *p_sgr, char *p_out, size_t out_size)
{
	size_t n = 0;
	int written;

	if (out_size < 2)
	{
		return -1;
	}

	p_out[0] = '\0';

	if (p_sgr->fg == STR_SGR_DEFAULT && p_sgr->bg == STR_SGR_DEFAULT && p_sgr->bold != 1)
	{
		return 0;
	}

	written = snprintf(p_out, out_size, "\033[");
	if (written < 0 || (size_t)written >= out_size)
	{
		return -1;
	}

	n = (size_t)written;

	if (p_sgr->bold == 1)
	{
		written = snprintf(p_out + n, out_size - n, "1;");
		if (written < 0 || (size_t)written >= out_size - n)
		{
			return -1;
		}

		n += (size_t)written;
	}

	if (p_sgr->bg != STR_SGR_DEFAULT)
	{
		written = snprintf(p_out + n, out_size - n, "4%d;", p_sgr->bg);
		if (written < 0 || (size_t)written >= out_size - n)
		{
			return -1;
		}

		n += (size_t)written;
	}

	if (p_sgr->fg != STR_SGR_DEFAULT)
	{
		written = snprintf(p_out + n, out_size - n, "3%d", p_sgr->fg);
		if (written < 0 || (size_t)written >= out_size - n)
		{
			return -1;
		}

		n += (size_t)written;
	}

	if (n > 0 && p_out[n - 1] == ';')
	{
		p_out[--n] = '\0';
	}

	written = snprintf(p_out + n, out_size - n, "m");
	if (written < 0 || (size_t)written >= out_size - n)
	{
		return -1;
	}

	return (int)(n + (size_t)written);
}
