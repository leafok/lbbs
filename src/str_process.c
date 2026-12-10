/***************************************************************************
						  str_process.c  -  description
							 -------------------
	Copyright            : (C) 2004-2025 by Leaflet
	Email                : leaflet@leafok.com
 ***************************************************************************/

/***************************************************************************
 *                                                                         *
 *   This program is free software; you can redistribute it and/or modify  *
 *   it under the terms of the GNU General Public License as published by  *
 *   the Free Software Foundation; either version 3 of the License, or     *
 *   (at your option) any later version.                                   *
 *                                                                         *
 ***************************************************************************/

#include "common.h"
#include "log.h"
#include "str_process.h"
#include <ctype.h>
#include <limits.h>
#include <stdio.h>
#include <string.h>

int str_length(const char *str, int skip_ctrl_seq)
{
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
			c = (c & 0x70) << 1;
			while (c & 0x80)
			{
				i++;
				if (str[i] == '\0')
				{
					log_error("Truncated multi-byte sequence, i=%d\n", i);
					i--;
					break;
				}
				c = (c & 0x7f) << 1;
			}

			ret += 2;
		}
		else
		{
			ret++;
		}
	}

	return ret;
}

int split_line(const char *buffer, int max_display_len, int *p_eol, int *p_display_len, int skip_ctrl_seq)
{
	int i;
	*p_eol = 0;
	*p_display_len = 0;
	char c;
	// CR and BEL cost no display column, so on their own they would let a line
	// grow without bound and overflow the fixed block a caller stores it in
	// (the editor data line, for one). Four bytes per column is the widest a
	// multi-byte character can be, so this many bytes still fit a buffer sized for the width.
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
			if (*p_display_len + 2 > max_display_len)
			{
				break;
			}

			c = (c & 0x70) << 1;
			while (c & 0x80)
			{
				i++;
				if (buffer[i] == '\0')
				{
					log_error("Truncated multi-byte sequence, i=%d\n", i);
					i--;
					break;
				}
				c = (c & 0x7f) << 1;
			}

			(*p_display_len) += 2;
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

long split_data_lines(const char *p_buf, int max_display_len, long *p_line_offsets, long line_offsets_count,
					  int skip_ctrl_seq, int *p_line_widths)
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
			// log_error("Line count %d reaches limit %d\n", line_cnt + 1, line_offsets_count);
			return line_cnt;
		}

		len = split_line(p_buf, max_display_len, &end_of_line, &display_len, skip_ctrl_seq);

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
