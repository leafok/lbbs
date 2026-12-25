/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * io
 *   - basic terminal-based user input / output features
 *
 * Copyright (C) 2004-2005, 2025-2026  Ling YE <leaflet@leafok.com>
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "common.h"
#include "io.h"
#include "log.h"
#include "ws.h"
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <sys/select.h>
#include <libssh/callbacks.h>
#include <libssh/libssh.h>
#include <libssh/server.h>

#ifdef HAVE_SYS_EPOLL_H
#include <sys/epoll.h>
#else
#include <poll.h>
#endif

enum _io_constant_t
{
	OUTPUT_BUF_SIZE = 8192,

	// A full output buffer is flow control, so the producer waits instead of dropping: the
	// wall-clock budget of that wait, and the size of one read-wait slice
	OUTPUT_WAIT_TIMEOUT = 3, // seconds
	OUTPUT_WAIT_POLL_MS = 100,

	TELNET_IAC = 255,
	TELNET_DONT = 254,
	TELNET_DO = 253,
	TELNET_WONT = 252,
	TELNET_WILL = 251,
	TELNET_SB = 250,
	TELNET_SE = 240,
	TELNET_OPT_NAWS = 31,
	TELNET_OPT_TERMINAL_TYPE = 24,
	TELNET_SB_IS = 0,

	TELNET_SB_DATA_MAX = 32,
};

enum _telnet_state_t
{
	TELNET_STATE_DATA = 0,
	TELNET_STATE_IAC,
	TELNET_STATE_OPTION,
	TELNET_STATE_SB_OPTION,
	TELNET_STATE_SB_DATA,
	TELNET_STATE_SB_IAC,
};

const char BBS_default_charset[CHARSET_MAX_LEN + 1] = "UTF-8";
char stdio_charset[CHARSET_MAX_LEN + 1] = "UTF-8";

int screen_rows = SCREEN_ROWS;
int screen_cols = SCREEN_COLS;

// The byte that followed ESC in an ESC x pair that starts no known terminal
// sequence, delivered to the caller as KEY_ESC. KEY_ESC means ESC ESC
// (an escaped ESC) and 0 means a plain ESC, as in Firebird BBS.
int KEY_ESC_arg = 0;

static volatile sig_atomic_t screen_resize_pending = 0;
static volatile sig_atomic_t screen_resize_force = 0;
static int screen_size_too_small = 0;
static int screen_client_rows = SCREEN_ROWS;
static int screen_client_cols = SCREEN_COLS;
static int screen_pending_rows = SCREEN_ROWS;
static int screen_pending_cols = SCREEN_COLS;
static int screen_pending_too_small = 0;

void io_screen_get_client_size(int *rows, int *cols)
{
	*rows = screen_client_rows;
	*cols = screen_client_cols;
}

// A window change may be dispatched by libssh in the middle of a read, while the
// reader still holds page positions computed for the old grid. Only record it
// here; io_screen_take_resize() applies it right before the reader sees KEY_RESIZE,
// so the screen grid never changes behind a reader's back
int io_screen_set_size(int rows, int cols)
{
	int new_rows;
	int new_cols;
	int too_small;
	int changed;

	if (rows <= 0 || cols <= 0) // A size the client has not reported yet
	{
		return 0;
	}

	screen_client_rows = rows;
	screen_client_cols = cols;

	too_small = (rows < SCREEN_ROWS_MIN || cols < SCREEN_COLS_MIN);

	new_rows = (rows < SCREEN_ROWS_MIN ? SCREEN_ROWS_MIN : (rows > SCREEN_ROWS_MAX ? SCREEN_ROWS_MAX : rows));
	new_cols = (cols < SCREEN_COLS_MIN ? SCREEN_COLS_MIN : (cols > SCREEN_COLS_MAX ? SCREEN_COLS_MAX : cols));

	changed = 0;
	if (new_rows != screen_rows || new_cols != screen_cols || too_small != screen_size_too_small)
	{
		screen_pending_rows = new_rows;
		screen_pending_cols = new_cols;
		screen_pending_too_small = too_small;
		screen_resize_pending = 1;
		changed = 1;
	}
	else
	{
		// The client returned to the size currently in effect
		screen_resize_pending = 0;
	}

	return changed;
}

int io_screen_take_resize(void)
{
	int changed;

	if (!screen_resize_pending && !screen_resize_force)
	{
		return 0;
	}

	screen_resize_pending = 0;
	changed = (int)screen_resize_force;
	screen_resize_force = 0;

	if (screen_pending_rows != screen_rows || screen_pending_cols != screen_cols ||
		screen_pending_too_small != screen_size_too_small)
	{
		screen_rows = screen_pending_rows;
		screen_cols = screen_pending_cols;
		screen_size_too_small = screen_pending_too_small;
		changed = 1;
	}

	return changed;
}

int io_screen_too_small(void)
{
	return screen_size_too_small;
}

static int telnet_state = TELNET_STATE_DATA;
static int telnet_option_cmd = 0;
static int telnet_sb_option = 0;
static int telnet_sb_len = 0;
// One extra byte keeps the payload NUL-terminated: the TERMINAL-TYPE name is handed to
// io_client_term_set() as a C string, and a client may omit its own trailing NUL or fill the buffer
static unsigned char telnet_sb_data[TELNET_SB_DATA_MAX + 1];

int io_telnet_input_filter(unsigned char *buf, int len)
{
	int out_len = 0;
	unsigned char ch;

	for (int i = 0; i < len; i++)
	{
		ch = buf[i]; // Filtering in place is safe: the write index never passes the read index

		switch (telnet_state)
		{
		case TELNET_STATE_DATA:
			if (ch == TELNET_IAC)
			{
				telnet_state = TELNET_STATE_IAC;
			}
			else
			{
				buf[out_len++] = ch;
			}
			break;
		case TELNET_STATE_IAC:
			switch (ch)
			{
			case TELNET_IAC: // Escaped 0xff is a literal data byte
				buf[out_len++] = ch;
				telnet_state = TELNET_STATE_DATA;
				break;
			case TELNET_WILL:
			case TELNET_WONT:
			case TELNET_DO:
			case TELNET_DONT:
				telnet_option_cmd = ch;
				telnet_state = TELNET_STATE_OPTION;
				break;
			case TELNET_SB:
				telnet_sb_len = 0;
				telnet_sb_data[0] = '\0';
				telnet_state = TELNET_STATE_SB_OPTION;
				break;
			default: // Any other two-byte command
				telnet_state = TELNET_STATE_DATA;
				break;
			}
			break;
		case TELNET_STATE_OPTION:
			if (ch == TELNET_OPT_NAWS && (telnet_option_cmd == TELNET_WILL || telnet_option_cmd == TELNET_WONT))
			{
				log_debug("Telnet client %s NAWS", telnet_option_cmd == TELNET_WILL ? "accepted" : "refused");
			}
			telnet_state = TELNET_STATE_DATA;
			break;
		case TELNET_STATE_SB_OPTION:
			telnet_sb_option = ch;
			telnet_sb_len = 0;
			telnet_sb_data[0] = '\0';
			telnet_state = TELNET_STATE_SB_DATA;
			break;
		case TELNET_STATE_SB_DATA:
			if (ch == TELNET_IAC)
			{
				telnet_state = TELNET_STATE_SB_IAC;
			}
			else if (telnet_sb_len < TELNET_SB_DATA_MAX)
			{
				telnet_sb_data[telnet_sb_len++] = ch;
				telnet_sb_data[telnet_sb_len] = '\0';
			}
			break;
		case TELNET_STATE_SB_IAC:
			if (ch == TELNET_SE)
			{
				if (telnet_sb_option == TELNET_OPT_NAWS && telnet_sb_len >= 4)
				{
					// Width first, both 16-bit big-endian (RFC 1073)
					io_screen_set_size((telnet_sb_data[2] << 8) | telnet_sb_data[3],
									   (telnet_sb_data[0] << 8) | telnet_sb_data[1]);
				}
				else if (telnet_sb_option == TELNET_OPT_TERMINAL_TYPE && telnet_sb_len >= 2 &&
						 telnet_sb_data[0] == TELNET_SB_IS)
				{
					io_client_term_set((const char *)telnet_sb_data + 1);
				}
				telnet_state = TELNET_STATE_DATA;
			}
			else if (ch == TELNET_IAC) // Escaped 0xff inside the subnegotiation
			{
				if (telnet_sb_len < TELNET_SB_DATA_MAX)
				{
					telnet_sb_data[telnet_sb_len++] = ch;
					telnet_sb_data[telnet_sb_len] = '\0';
				}
				telnet_state = TELNET_STATE_SB_DATA;
			}
			else // Malformed payload, skip until IAC SE
			{
				telnet_state = TELNET_STATE_SB_DATA;
			}
			break;
		default:
			telnet_state = TELNET_STATE_DATA;
			break;
		}
	}

	return out_len;
}

#ifdef HAVE_SYS_EPOLL_H
// epoll for STDIO
static int stdin_epollfd = -1;
static int stdout_epollfd = -1;
#endif

static int stdin_flags = 0;
static int stdout_flags = 0;

// static input / output buffer
static char stdin_buf[LINE_BUFFER_LEN];
static char stdout_buf[OUTPUT_BUF_SIZE];
static int stdin_buf_len = 0;
static int stdout_buf_len = 0;
static int stdin_buf_offset = 0;
static int stdout_buf_offset = 0;

char io_client_term[TERMINAL_NAME_MAX] = "";

// The announced terminal type is the only capability signal available: SecureCRT sends no
// TERMINAL-TYPE subnegotiation over telnet (verified on the wire), and legacy BBS terminals are
// documented as "basic ANSI" only, so whatever does arrive has to be kept and reported once.
void io_client_term_set(const char *p_name)
{
	size_t n;

	if (p_name == NULL || p_name[0] == '\0')
	{
		return;
	}

	n = strlen(p_name);
	if (n >= sizeof(io_client_term))
	{
		n = sizeof(io_client_term) - 1;
	}

	if (strncmp(io_client_term, p_name, n) == 0 && io_client_term[n] == '\0')
	{
		return;
	}

	memcpy(io_client_term, p_name, n);
	io_client_term[n] = '\0';

	log_common("Client terminal type: %s", io_client_term);
}

static char stdin_conv[LINE_BUFFER_LEN * 2];
static char stdout_conv[OUTPUT_BUF_SIZE * 2];
static int stdin_conv_len = 0;
static int stdout_conv_len = 0;
static int stdin_conv_offset = 0;
static int stdout_conv_offset = 0;

// A CR that ended the last converted buffer: the LF of the same CRLF pair may open the next one
static int stdin_cr_pending = 0;

// How much display text could not be buffered even after waiting, counted between two reports
// Set when a flush meets a peer that is gone rather than merely slow, so the producer stops
// waiting instead of spinning to its deadline against a closed connection
static int stdout_peer_gone = 0;
static unsigned int stdout_dropped_bytes = 0;
static unsigned int stdout_dropped_calls = 0;

static iconv_t stdin_cd = (iconv_t)(-1);
static iconv_t stdout_cd = (iconv_t)(-1);
static int stdout_legacy_gbk = 0;

int io_init(void)
{
#ifdef HAVE_SYS_EPOLL_H
	struct epoll_event ev;

	if (stdin_epollfd == -1)
	{
		stdin_epollfd = epoll_create1(0);
		if (stdin_epollfd == -1)
		{
			log_error("epoll_create1() error (%d)", errno);
			return -1;
		}

		ev.events = EPOLLIN;
		ev.data.fd = STDIN_FILENO;
		if (epoll_ctl(stdin_epollfd, EPOLL_CTL_ADD, STDIN_FILENO, &ev) == -1)
		{
			log_error("epoll_ctl(STDIN_FILENO) error (%d)", errno);
			if (close(stdin_epollfd) < 0)
			{
				log_error("close(stdin_epollfd) error (%d)", errno);
			}
			stdin_epollfd = -1;
			return -1;
		}

		if ((stdin_flags = fcntl(STDIN_FILENO, F_GETFL, 0)) == -1)
		{
			log_error("fcntl(F_GETFL) error (%d)", errno);
			if (close(stdin_epollfd) < 0)
			{
				log_error("close(stdin_epollfd) error (%d)", errno);
			}
			stdin_epollfd = -1;
			return -1;
		}
		if ((fcntl(STDIN_FILENO, F_SETFL, stdin_flags | O_NONBLOCK)) == -1)
		{
			log_error("fcntl(F_SETFL) error (%d)", errno);
			if (close(stdin_epollfd) < 0)
			{
				log_error("close(stdin_epollfd) error (%d)", errno);
			}
			stdin_epollfd = -1;
			return -1;
		}
	}

	if (stdout_epollfd == -1)
	{
		stdout_epollfd = epoll_create1(0);
		if (stdout_epollfd == -1)
		{
			log_error("epoll_create1() error (%d)", errno);
			return -1;
		}

		ev.events = EPOLLOUT;
		ev.data.fd = STDOUT_FILENO;
		if (epoll_ctl(stdout_epollfd, EPOLL_CTL_ADD, STDOUT_FILENO, &ev) == -1)
		{
			log_error("epoll_ctl(STDOUT_FILENO) error (%d)", errno);
			if (close(stdout_epollfd) < 0)
			{
				log_error("close(stdout_epollfd) error (%d)", errno);
			}
			stdout_epollfd = -1;
			return -1;
		}

		if ((stdout_flags = fcntl(STDOUT_FILENO, F_GETFL, 0)) == -1)
		{
			log_error("fcntl(F_GETFL) error (%d)", errno);
			if (close(stdout_epollfd) < 0)
			{
				log_error("close(stdout_epollfd) error (%d)", errno);
			}
			stdout_epollfd = -1;
			return -1;
		}
		if ((fcntl(STDOUT_FILENO, F_SETFL, stdout_flags | O_NONBLOCK)) == -1)
		{
			log_error("fcntl(F_SETFL) error (%d)", errno);
			if (close(stdout_epollfd) < 0)
			{
				log_error("close(stdout_epollfd) error (%d)", errno);
			}
			stdout_epollfd = -1;
			return -1;
		}
	}
#else
	if (stdin_flags == 0)
	{
		if ((stdin_flags = fcntl(STDIN_FILENO, F_GETFL, 0)) == -1)
		{
			log_error("fcntl(F_GETFL) error (%d)", errno);
			return -1;
		}
		if ((fcntl(STDIN_FILENO, F_SETFL, stdin_flags | O_NONBLOCK)) == -1)
		{
			log_error("fcntl(F_SETFL) error (%d)", errno);
			return -1;
		}
	}

	if (stdout_flags == 0)
	{
		if ((stdout_flags = fcntl(STDOUT_FILENO, F_GETFL, 0)) == -1)
		{
			log_error("fcntl(F_GETFL) error (%d)", errno);
			return -1;
		}
		if ((fcntl(STDOUT_FILENO, F_SETFL, stdout_flags | O_NONBLOCK)) == -1)
		{
			log_error("fcntl(F_SETFL) error (%d)", errno);
			return -1;
		}
	}
#endif

	return 0;
}

void io_cleanup(void)
{
#ifdef HAVE_SYS_EPOLL_H
	if (stdin_epollfd != -1)
	{
		fcntl(STDIN_FILENO, F_SETFL, stdin_flags);
		stdin_flags = 0;

		if (close(stdin_epollfd) < 0)
		{
			log_error("close(stdin_epollfd) error (%d)", errno);
		}
		stdin_epollfd = -1;
	}

	if (stdout_epollfd != -1)
	{
		fcntl(STDOUT_FILENO, F_SETFL, stdout_flags);
		stdout_flags = 0;

		if (close(stdout_epollfd) < 0)
		{
			log_error("close(stdout_epollfd) error (%d)", errno);
		}
		stdout_epollfd = -1;
	}
#else
	if (stdin_flags != 0)
	{
		fcntl(STDIN_FILENO, F_SETFL, stdin_flags);
		stdin_flags = 0;
	}

	if (stdout_flags != 0)
	{
		fcntl(STDOUT_FILENO, F_SETFL, stdout_flags);
		stdout_flags = 0;
	}
#endif
}

// Wait until need bytes of stdout_buf are free. iflush() alone cannot do it: with an SSH channel
// whose remote window is closed libssh queues nothing to the socket, so the socket stays writable
// and iflush()'s EPOLLOUT rounds never sleep at all. What reopens a window is an incoming packet,
// and every retry of the flush pumps the session far enough to take one in, so the loop retries;
// it selects for readability on the client socket (both STDIN and STDOUT are dup2'd to it) only
// so a packet already on its way wakes the retry instead of costing a whole slice. 0 means room.
static int io_stdout_wait_room(int need)
{
	fd_set rfds;
	fd_set wfds;
	struct timeval tv;
	time_t deadline;
	int ret;

	if (need <= 0 || OUTPUT_BUF_SIZE - stdout_buf_len >= need)
	{
		return 0;
	}

	if (need > OUTPUT_BUF_SIZE)
	{
		// Larger than the whole buffer, so no amount of waiting can make it fit
		return -1;
	}

	deadline = time(NULL) + OUTPUT_WAIT_TIMEOUT;

	while (!SYS_server_exit && !stdout_peer_gone && OUTPUT_BUF_SIZE - stdout_buf_len < need)
	{
		iflush();

		if (OUTPUT_BUF_SIZE - stdout_buf_len >= need)
		{
			return 0;
		}

		if (time(NULL) >= deadline)
		{
			log_error("stdout_buf still holds %d of %d bytes after %d seconds (ssh=%d)",
					  stdout_buf_len, OUTPUT_BUF_SIZE, OUTPUT_WAIT_TIMEOUT, SSH_v2);

			return -1;
		}

		FD_ZERO(&rfds);
		FD_ZERO(&wfds);
		FD_SET(STDOUT_FILENO, &rfds);
		FD_SET(STDOUT_FILENO, &wfds);
		tv.tv_sec = 0;
		tv.tv_usec = OUTPUT_WAIT_POLL_MS * 1000;

		// Which event says a retry can succeed differs per transport: an SSH channel reopens when
		// an incoming packet is processed, a plain socket when it becomes writable again
		ret = select(STDOUT_FILENO + 1, (SSH_v2 ? &rfds : NULL), (SSH_v2 ? NULL : &wfds), NULL, &tv);
		if (ret < 0 && errno != EINTR)
		{
			log_error("select(STDOUT_FILENO) error (%d)", errno);

			return -1;
		}
	}

	return 0;
}

// Telnet sub-negotiation is protocol, not data. It must not reach an SSH channel, where those bytes
// arrive as ordinary text and a UTF-8 client renders the invalid 0xff as a bad glyph, and it must
// not go through the charset conversion either: 0xff is not valid UTF-8, so an //IGNORE conversion
// would silently drop the negotiation. Anything already buffered goes out first so the negotiation
// cannot overtake the screen text it belongs to.
int io_telnet_negotiate(const unsigned char *p_buf, size_t len)
{
	ssize_t written;

	if (p_buf == NULL || len == 0)
	{
		return -1;
	}

	if (SSH_v2 || WS_v2)
	{
		return 0;
	}

#ifdef HAVE_SYS_EPOLL_H
	if (stdout_epollfd != -1 && (stdout_buf_len > stdout_buf_offset || stdout_conv_len > stdout_conv_offset))
#else
	if (stdout_flags != 0 && (stdout_buf_len > stdout_buf_offset || stdout_conv_len > stdout_conv_offset))
#endif
	{
		// Only when the buffered path is live: otherwise the raw write below is already in order
		iflush();
	}

	written = write(STDOUT_FILENO, p_buf, len);
	if (written != (ssize_t)len)
	{
		log_error("write(telnet option, %zu of %zu bytes) error (%d)", (size_t)(written > 0 ? (size_t)written : 0), len, errno);
		return -1;
	}

	return 0;
}

int prints(const char *format, ...)
{
	char buf[OUTPUT_BUF_SIZE];
	va_list args;
	int ret;

	if (stdout_peer_gone)
	{
		// Nobody can receive this any more, so do not render a screen into a buffer that only
		// the drop counters will notice. 0, because callers treat a negative as "try again"
		errno = EPIPE;

		return 0;
	}

	va_start(args, format);
	ret = vsnprintf(buf, sizeof(buf), format, args);
	va_end(args);

	if (ret >= 0)
	{
		int written = (ret >= sizeof(buf) ? (int)sizeof(buf) - 1 : ret);

		if (stdout_buf_len + written > OUTPUT_BUF_SIZE)
		{
			io_stdout_wait_room(written);
		}

		if (stdout_buf_len + written <= OUTPUT_BUF_SIZE)
		{
			memcpy(stdout_buf + stdout_buf_len, buf, (size_t)written);
			stdout_buf_len += written;
			ret = written;
		}
		else
		{
			errno = EAGAIN;
			int need = stdout_buf_len + written - OUTPUT_BUF_SIZE;
			stdout_dropped_bytes += (unsigned int)written;
			stdout_dropped_calls++;
			static time_t overflow_report_tm = 0;
			time_t now_tm = time(NULL);

			if (now_tm != overflow_report_tm)
			{
				overflow_report_tm = now_tm;
				log_error("Output buffer is full, additional %d bytes are required"
						  " (buf_len=%d, written=%d, buf_offset=%d, conv_pending=%d/%d, ssh=%d)",
						  need, stdout_buf_len, written, stdout_buf_offset,
						  stdout_conv_len - stdout_conv_offset, stdout_conv_len, SSH_v2);
			}
			ret = -need;
		}
	}

	return ret;
}

int outc(char c)
{
	int ret = 0;

	if (stdout_peer_gone)
	{
		errno = EPIPE;

		return 0;
	}

	if (stdout_buf_len + 1 > OUTPUT_BUF_SIZE)
	{
		io_stdout_wait_room(1);
	}

	if (stdout_buf_len + 1 <= OUTPUT_BUF_SIZE)
	{
		stdout_buf[stdout_buf_len] = c;
		stdout_buf_len++;
	}
	else
	{
		errno = EAGAIN;
		stdout_dropped_bytes++;
		stdout_dropped_calls++;
		ret = -1;
	}

	return ret;
}

int iflush(void)
{
#ifdef HAVE_SYS_EPOLL_H
	struct epoll_event events[MAX_EVENTS];
#else
	struct pollfd pfds[1];
#endif

	int nfds;
	int ret = 0;
	// What the abandoned write last said, reported only when iflush() gives up with data left
	int last_write_ret = 0;
	int last_write_errno = 0;
	int channel_open = 0;
	int channel_eof = 0;
	int channel_closed = 0;
	unsigned int channel_window = 0;
	static time_t report_tm = 0;
	static int last_pending = -1;
	static int stalled_reports = 0;
	time_t now_tm;

	// Retry wait / flush for at most 3 times. A peer that is gone cannot receive anything more,
	// so the rounds would only re-attempt a closed transport and report the same failure again
	for (int retry = 3; retry > 0 && !SYS_server_exit && !stdout_peer_gone; retry--)
	{
#ifdef HAVE_SYS_EPOLL_H
		nfds = epoll_wait(stdout_epollfd, events, MAX_EVENTS, 100); // 0.1 second
		ret = nfds;
#else
		pfds[0].fd = STDOUT_FILENO;
		pfds[0].events = POLLOUT;
		nfds = 1;
		ret = poll(pfds, (nfds_t)nfds, 100); // 0.1 second
#endif

		if (ret < 0)
		{
			if (errno != EINTR)
			{
#ifdef HAVE_SYS_EPOLL_H
				log_error("epoll_wait() error (%d)", errno);
#else
				log_error("poll() error (%d)", errno);
#endif
				break;
			}
			continue;
		}
		else if (ret == 0) // timeout
		{
			continue;
		}

		for (int i = 0; i < nfds; i++)
		{
#ifdef HAVE_SYS_EPOLL_H
			if (events[i].data.fd == STDOUT_FILENO && (events[i].events & (EPOLLHUP | EPOLLERR)))
#else
			if (pfds[i].fd == STDOUT_FILENO && (pfds[i].revents & (POLLHUP | POLLERR)))
#endif
			{
				// A hung-up descriptor never becomes writable again, so this is the same event as a
				// write that answers EPIPE: latch the peer as gone, or the producer keeps buffering
				// a screen nobody will ever read and reports the overflow once per second instead
#ifdef HAVE_SYS_EPOLL_H
				log_error("STDOUT error events (%d) with %d source and %d converted bytes pending",
						  events[i].events, stdout_buf_len - stdout_buf_offset,
						  stdout_conv_len - stdout_conv_offset);
#else
				log_error("STDOUT error events (%d) with %d source and %d converted bytes pending",
						  pfds[i].revents, stdout_buf_len - stdout_buf_offset,
						  stdout_conv_len - stdout_conv_offset);
#endif
				stdout_peer_gone = 1;
				retry = 0;
				break;
			}

#ifdef HAVE_SYS_EPOLL_H
			if (events[i].data.fd == STDOUT_FILENO && (events[i].events & EPOLLOUT))
#else
			if (pfds[i].fd == STDOUT_FILENO && (pfds[i].revents & POLLOUT))
#endif
			{
				char *p_conv_out;
				int conv_out_len;
				int conv_out_offset;

				if (stdout_cd == IO_ICONV_IDENTITY)
				{
					p_conv_out = stdout_buf;
					conv_out_len = stdout_buf_len;
					conv_out_offset = stdout_buf_offset;
				}
				else
				{
					if (stdout_buf_offset < stdout_buf_len)
					{
						ret = io_buf_conv(stdout_cd, stdout_buf, &stdout_buf_len, &stdout_buf_offset, stdout_conv, sizeof(stdout_conv), &stdout_conv_len, stdout_legacy_gbk);
						if (ret < 0)
						{
							log_error("io_buf_conv(stdout, %d, %d, %d) error (conv_size=%zu)", stdout_buf_len,
									  stdout_buf_offset, stdout_conv_len, sizeof(stdout_conv));
							stdout_buf_len = stdout_buf_offset; // Discard invalid sequence
						}
					}

					p_conv_out = stdout_conv;
					conv_out_len = stdout_conv_len;
					conv_out_offset = stdout_conv_offset;
				}

				while (conv_out_offset < conv_out_len && !SYS_server_exit) // write until complete or error
				{
					if (SSH_v2)
					{
						ret = ssh_channel_write(SSH_channel, p_conv_out + conv_out_offset, (uint32_t)(conv_out_len - conv_out_offset));
						if (ret == SSH_ERROR)
						{
							channel_open = ssh_channel_is_open(SSH_channel);
							channel_eof = ssh_channel_is_eof(SSH_channel);
							channel_closed = ssh_channel_is_closed(SSH_channel);
							channel_window = ssh_channel_window_size(SSH_channel);

							if (channel_eof != 0 || channel_closed != 0)
							{
								// libssh answers SSH_ERROR, not 0, once the client has closed the
								// channel, so this is a vanished peer rather than a stalled window.
								// Without the latch every later prints() fails and reports again.
								log_error("ssh_channel_write(pending=%d) dropped: channel closed by the client"
										  " (open=%d, eof=%d, closed=%d, window=%u)",
										  conv_out_len - conv_out_offset, channel_open, channel_eof,
										  channel_closed, channel_window);
								stdout_peer_gone = 1;
								retry = 0;
								break;
							}

							// Debug level is compiled out of a release build, and this is the one place
							// that says why an SSH write stopped with bytes still queued
							log_error("ssh_channel_write(pending=%d) error: %s (open=%d, eof=%d, closed=%d, window=%u)",
									  conv_out_len - conv_out_offset, ssh_get_error(SSH_session),
									  channel_open, channel_eof, channel_closed, channel_window);
							retry = 0;
							break;
						}
					}
					else if (WS_v2)
					{
						ret = (int)ws_write(STDOUT_FILENO, p_conv_out + conv_out_offset,
											(size_t)(conv_out_len - conv_out_offset));
					}
					else
					{
						ret = (int)write(STDOUT_FILENO, p_conv_out + conv_out_offset, (size_t)(conv_out_len - conv_out_offset));
					}
					last_write_ret = ret;
					last_write_errno = errno;
					if (SSH_v2)
					{
						channel_open = ssh_channel_is_open(SSH_channel);
						channel_eof = ssh_channel_is_eof(SSH_channel);
						channel_closed = ssh_channel_is_closed(SSH_channel);
						channel_window = ssh_channel_window_size(SSH_channel);
					}
					if (ret < 0)
					{
						if (SSH_v2)
						{
							// SSH answers with return codes and never sets errno, and SSH_ERROR already left
							// above, so a negative return here means "not writable yet" rather than an error
							break;
						}
						if (errno == EAGAIN || errno == EWOULDBLOCK)
						{
							break;
						}
						else if (errno == EINTR)
						{
							continue;
						}
						else
						{
							stdout_peer_gone = 1;
							log_error("write(STDOUT) error (%d)", errno);
							retry = 0;
							break;
						}
					}
					else if (ret == 0)
					{
						// Wrote nothing, which for a channel is flow control rather than a
						// disconnect: only EOF or a closed channel is the peer being gone, and the
						// flush summary reports that case instead of abandoning the wait here
						if (io_write_peer_gone(SSH_v2, channel_eof, channel_closed) != 0)
						{
							stdout_peer_gone = 1;
							retry = 0;
						}
						break;
					}
					else
					{
						conv_out_offset += ret;
						if (stdout_cd == IO_ICONV_IDENTITY)
						{
							stdout_buf_offset = conv_out_offset;
						}
						else
						{
							stdout_conv_offset = conv_out_offset;
						}
						if (conv_out_offset >= conv_out_len) // flush buffer completely
						{
							ret = 0;
							if (stdout_cd == IO_ICONV_IDENTITY)
							{
								stdout_buf_offset = 0;
								stdout_buf_len = 0;
							}
							else
							{
								stdout_conv_offset = 0;
								stdout_conv_len = 0;
							}
							retry = 0;
							break;
						}
						continue;
					}
				}
			}
		}
	}

	// Three 0.1 second rounds is the whole budget. A queue that shrinks between two reports is flow
	// control doing its job and says nothing, so only a queue that stops moving is worth a line; a
	// runtime-chosen log_debug is not an option, log_printf() sends every level to the error log
	if (stdout_buf_offset >= stdout_buf_len && stdout_conv_offset >= stdout_conv_len)
	{
		last_pending = -1;
		stalled_reports = 0;
	}
	else
	{
		now_tm = time(NULL);

		if (now_tm != report_tm)
		{
			int pending = (stdout_buf_len - stdout_buf_offset) + (stdout_conv_len - stdout_conv_offset);

			report_tm = now_tm;

			if (last_pending >= 0 && pending >= last_pending)
			{
				stalled_reports++;
			}
			else
			{
				stalled_reports = 0;
			}

			last_pending = pending;

			if (stalled_reports >= 2)
			{
				log_error("iflush() left %d of %d source and %d of %d converted bytes unwritten"
						  " (last_write=%d, errno=%d, ssh=%d, channel open=%d eof=%d closed=%d window=%u)"
						  " and dropped %u bytes in %u calls, queue not shrinking for %d reports",
						  stdout_buf_len - stdout_buf_offset, stdout_buf_len,
						  stdout_conv_len - stdout_conv_offset, stdout_conv_len,
						  last_write_ret, last_write_errno, SSH_v2, channel_open, channel_eof,
						  channel_closed, channel_window, stdout_dropped_bytes, stdout_dropped_calls,
						  stalled_reports);
				stdout_dropped_bytes = 0;
				stdout_dropped_calls = 0;
			}
		}
	}
	return ret;
}

enum io_key_seq_t
{
	KEY_SEQ_LEN_MAX = 8,   // The longest supported sequence (ESC [ 1 ; 5 A) is 6 bytes
	KEY_SEQ_WAIT_MS = 100, // Short, so a stray prefix cannot swallow the following keys
};

// A key sequence can arrive split over multiple reads (client, network, relay or
// SSH buffering), so a trailing incomplete sequence is kept briefly and continued
// when the remaining bytes arrive instead of being discarded.
// in_esc is not kept: a sequence is only saved once at least one byte followed the
// leading ESC, which always clears in_esc, so restoring it is never required
static struct
{
	unsigned char buf[KEY_SEQ_LEN_MAX]; // len < KEY_SEQ_LEN_MAX is guaranteed by key_seq_viable()
	int len;
	int in_ascii;
	int in_control;
	int pending;
	long long tm_ms;
} key_seq;

// Return -1 if the clock is unavailable, which expires a pending sequence at once
static long long io_tm_ms(void)
{
	struct timespec ts;

	if (clock_gettime(CLOCK_MONOTONIC, &ts) == -1)
	{
		log_error("clock_gettime() error (%d)", errno);
		return -1;
	}

	return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static void key_seq_clear(void)
{
	// buf is only meaningful while len > 0, so it does not need to be wiped here
	key_seq.len = 0;
	key_seq.in_ascii = 0;
	key_seq.in_control = 0;
	key_seq.pending = 0;
	key_seq.tm_ms = 0;
}

// A discard that is still running when a read ends is carried to the next read, so an
// unknown control sequence split over reads (e.g. an X10 / SGR mouse report whose payload
// arrives after ESC [ M or ESC [ <) keeps its payload dropped instead of replaying it as
// keys. The same short deadline as a pending sequence bounds it, so a truncated report
// cannot swallow the keys that follow it
static struct
{
	int active;
	int discard_left;
	int in_discard;
	long long tm_ms;
} key_seq_discard;

static void key_seq_discard_clear(void)
{
	key_seq_discard.active = 0;
	key_seq_discard.discard_left = 0;
	key_seq_discard.in_discard = 0;
	key_seq_discard.tm_ms = 0;
}

// Whether the buffered bytes can still become a known key sequence
static int key_seq_viable(const unsigned char *p_seq, int len)
{
	if (len < 1)
	{
		return 0;
	}

	if (p_seq[0] == 'O')
	{
		return (len == 1); // Only ESC O <A-D> is a known form
	}
	else if (p_seq[0] != '[')
	{
		return 0;
	}

	for (int j = 1; j < len; j++)
	{
		if ((p_seq[j] < '0' || p_seq[j] > '9') && p_seq[j] != ';')
		{
			// A terminator that completed no known sequence
			return 0;
		}
	}

	return (len < KEY_SEQ_LEN_MAX);
}

// Final byte of a control sequence (0x40 - 0x7e), which also closes an unknown one
static int key_seq_is_final_byte(unsigned char c)
{
	return (c >= 0x40 && c <= 0x7e);
}

int igetch(int timeout)
{
	static int stdin_read_wait = 0;

#ifdef HAVE_SYS_EPOLL_H
	struct epoll_event events[MAX_EVENTS];
#else
	struct pollfd pfds[1];
#endif

	int nfds;
	int ret;
	int loop;

	unsigned char tmp[LINE_BUFFER_LEN];
	int out = KEY_NULL;
	int in_esc = 0;
	int in_ascii = 0;
	int in_control = 0;
	// in_discard/discard_left swallow the tail of a sequence that matches no known key;
	// a discard still in progress when the read ends is carried over via key_seq_discard
	int in_discard = 0;
	int discard_left = 0;
	int discard_started = 0; // A discard began in this read and needs its own deadline
	int in_eof = 0;			 // Set once the input stream reached EOF or failed to read
	int i = 0;
	int read_attempted = 0;
	char *input_buf;
	int *input_len;
	int *input_offset;

	if (stdin_cd == IO_ICONV_IDENTITY)
	{
		input_buf = stdin_buf;
		input_len = &stdin_buf_len;
		input_offset = &stdin_buf_offset;
	}
	else
	{
		input_buf = stdin_conv;
		input_len = &stdin_conv_len;
		input_offset = &stdin_conv_offset;
	}

	if (key_seq.pending)
	{
		long long now_ms = io_tm_ms();

		if (now_ms < 0 || now_ms - key_seq.tm_ms > KEY_SEQ_WAIT_MS)
		{
			// The continuation never arrived
			key_seq_clear();
		}
		else
		{
			memcpy(tmp, key_seq.buf, (size_t)key_seq.len);
			i = key_seq.len;
			in_ascii = key_seq.in_ascii;
			in_control = key_seq.in_control;
		}
	}

	// Resume dropping the tail of an unknown sequence split over reads
	if (key_seq_discard.active)
	{
		long long now_ms = io_tm_ms();

		if (now_ms < 0 || now_ms - key_seq_discard.tm_ms > KEY_SEQ_WAIT_MS)
		{
			key_seq_discard_clear();
		}
		else
		{
			discard_left = key_seq_discard.discard_left;
			in_discard = key_seq_discard.in_discard;
		}
	}

	if (io_screen_take_resize())
	{
		return KEY_RESIZE;
	}

	// Window-change requests are channel requests, so they are only seen while the
	// SSH event loop runs. Poll it without blocking before reading channel data.
	if (SSH_v2 && SSH_event != NULL && ssh_event_dopoll(SSH_event, 0) == SSH_ERROR)
	{
		log_debug("ssh_event_dopoll() error: %s", ssh_get_error(SSH_session));
	}
	if (io_screen_take_resize())
	{
		return KEY_RESIZE;
	}

	if (*input_offset >= *input_len)
	{
		*input_len = 0;
		*input_offset = 0;
		read_attempted = 1;

		for (loop = 1; loop && stdin_buf_len < sizeof(stdin_buf) && *input_offset >= *input_len && !SYS_server_exit;)
		{
			if (SSH_v2 && ssh_channel_is_closed(SSH_channel))
			{
				log_debug("SSH channel is closed");
				loop = 0;
				break;
			}

			if (WS_v2 && ws_read_pending() != 0)
			{
				stdin_read_wait = 1;
			}

			if (SSH_v2 && !stdin_read_wait && ssh_channel_poll(SSH_channel, 0) > 0)
			{
				// Pumping the session (e.g. ssh_channel_write in iflush) may already
				// pull channel data out of the socket buffer, which epoll on STDIN_FILENO
				// would no longer report; poll the channel buffer as well
				stdin_read_wait = 1;
			}

			if (!stdin_read_wait)
			{
#ifdef HAVE_SYS_EPOLL_H
				nfds = epoll_wait(stdin_epollfd, events, MAX_EVENTS, timeout);
				ret = nfds;
#else
				pfds[0].fd = STDIN_FILENO;
				pfds[0].events = POLLIN;
				nfds = 1;
				ret = poll(pfds, (nfds_t)nfds, timeout);
#endif

				if (ret < 0)
				{
					if (errno != EINTR)
					{
#ifdef HAVE_SYS_EPOLL_H
						log_error("epoll_wait() error (%d)", errno);
#else
						log_error("poll() error (%d)", errno);
#endif
						break;
					}
					continue;
				}
				else if (ret == 0) // timeout
				{
					out = KEY_TIMEOUT;
					break;
				}

				for (int i = 0; i < nfds; i++)
				{
#ifdef HAVE_SYS_EPOLL_H
					if (events[i].data.fd == STDIN_FILENO && (events[i].events & (EPOLLHUP | EPOLLERR)))
#else
					if (pfds[i].fd == STDIN_FILENO && (pfds[i].revents & (POLLHUP | POLLERR)))
#endif
					{
#ifdef HAVE_SYS_EPOLL_H
						log_debug("STDIN error events (%d)", events[i].events);
#else
						log_debug("STDIN error events (%d)", pfds[i].revents);
#endif
						in_eof = 1;
						loop = 0;
						break;
					}

#ifdef HAVE_SYS_EPOLL_H
					if (events[i].data.fd == STDIN_FILENO && (events[i].events & EPOLLIN))
#else
					if (pfds[i].fd == STDIN_FILENO && (pfds[i].revents & POLLIN))
#endif
					{
						stdin_read_wait = 1;
					}
				}
			}

			if (stdin_read_wait)
			{
				while (stdin_buf_len < sizeof(stdin_buf) && !SYS_server_exit) // read until complete or error
				{
					if (SSH_v2)
					{
						ret = ssh_channel_read_nonblocking(SSH_channel, stdin_buf + stdin_buf_len, sizeof(stdin_buf) - (uint32_t)stdin_buf_len, 0);
						if (ret == SSH_ERROR)
						{
							log_debug("ssh_channel_read_nonblocking() error: %s", ssh_get_error(SSH_session));
							loop = 0;
							break;
						}
						else if (ret == SSH_EOF)
						{
							stdin_read_wait = 0;
							in_eof = 1;
							loop = 0;
							break;
						}
						else if (ret == 0)
						{
							out = 0;
							stdin_read_wait = 0;
							loop = 0;
							break;
						}
					}
					else if (WS_v2)
					{
						int ws_rows = 0, ws_cols = 0;

						ret = (int)ws_read(STDIN_FILENO, stdin_buf + stdin_buf_len,
										   sizeof(stdin_buf) - (size_t)stdin_buf_len);
						if (ws_take_resize(&ws_rows, &ws_cols))
						{
							io_screen_set_size(ws_rows, ws_cols);
						}
						if (ret > 0)
						{
							stdin_buf_len += ret;
							continue;
						}
						if (ret == 0) // no complete message yet, or only a control message
						{
							out = 0;
							stdin_read_wait = 0;
							loop = 0;
							break;
						}
					}
					else
					{
						ret = (int)read(STDIN_FILENO, stdin_buf + stdin_buf_len, sizeof(stdin_buf) - (size_t)stdin_buf_len);
						if (ret > 0)
						{
							// Telnet commands stay out of the key stream; a NAWS report arrives as a resize
							stdin_buf_len += io_telnet_input_filter((unsigned char *)stdin_buf + stdin_buf_len, ret);
							continue;
						}
					}
					if (ret < 0)
					{
						if (errno == EAGAIN || errno == EWOULDBLOCK)
						{
							out = 0;
							stdin_read_wait = 0;
							loop = 0;
							break;
						}
						else if (errno == EINTR)
						{
							continue;
						}
						else
						{
							log_debug("read(STDIN) error (%d)", errno);
							in_eof = 1;
							loop = 0;
							break;
						}
					}
					else if (ret == 0) // broken pipe
					{
						stdin_read_wait = 0;
						in_eof = 1;
						loop = 0;
						break;
					}
					else
					{
						stdin_buf_len += ret;
						continue;
					}
				}
			}

			// For debug
#ifdef _DEBUG
			for (int j = stdin_buf_offset; j < stdin_buf_len; j++)
			{
				log_debug("input: <--[%u]", (unsigned char)(stdin_buf[j]));
			}
#endif
		}

		if (stdin_cd != IO_ICONV_IDENTITY && stdin_buf_offset < stdin_buf_len)
		{
			ret = io_buf_conv(stdin_cd, stdin_buf, &stdin_buf_len, &stdin_buf_offset, stdin_conv, sizeof(stdin_conv), &stdin_conv_len, 0);
			if (ret < 0)
			{
				log_error("io_buf_conv(stdin, %d, %d, %d) error", stdin_buf_len, stdin_buf_offset, stdin_conv_len);
				stdin_buf_len = stdin_buf_offset; // Discard invalid sequence
			}

			// For debug
#ifdef _DEBUG
			for (int j = stdin_conv_offset; j < stdin_conv_len; j++)
			{
				log_debug("input_conv: <--[%u]", (unsigned char)(stdin_conv[j]));
			}
#endif
		}
	}

	while (*input_offset < *input_len)
	{
		unsigned char c = (unsigned char)input_buf[(*input_offset)++];

		// Convert \r\n to \r. The pair can be cut between two converted buffers - the CR
		// ending one and the LF opening the next - so a CR at the end of the buffer is
		// remembered instead of being decided by a lookahead that cannot see the next one.
		if (c == CR)
		{
			if (*input_offset < *input_len)
			{
				if (input_buf[*input_offset] == LF)
				{
					(*input_offset)++;
				}
				stdin_cr_pending = 0;
			}
			else
			{
				stdin_cr_pending = 1;
			}
		}
		else if (stdin_cr_pending)
		{
			stdin_cr_pending = 0;
			if (c == LF) // The LF that completes the CR which ended the previous buffer
			{
				continue;
			}
		}

		// Convert single \n to \r
		if (c == LF)
		{
			c = CR;
		}

		if (discard_left > 0)
		{
			// X10 mouse report: ESC [ M followed by exactly three payload bytes,
			// which must not be interpreted as keys or as the start of a sequence
			discard_left--;
			continue;
		}

		if (in_discard)
		{
			if (c == KEY_ESC)
			{
				in_discard = 0; // A new sequence starts here, handle it below
			}
			else
			{
				if (key_seq_is_final_byte(c))
				{
					in_discard = 0; // Final byte of the unrecognized control sequence
				}
				continue;
			}
		}

		if (c == KEY_CONTROL)
		{
			if (in_control == 0)
			{
				in_control = 1;
				i = 0;
				continue;
			}
		}

		if (in_control)
		{
			tmp[i++] = c;
			if (i >= 2)
			{
				out = (int)tmp[0] * 256 + tmp[1];
				in_control = 0;
				break;
			}
			continue;
		}

		if (c == KEY_ESC)
		{
			if (in_esc == 0)
			{
				in_esc = 1;
				in_ascii = 1;
				i = 0;
				continue;
			}
			else
			{
				// ESC ESC: the escaped ESC itself
				KEY_ESC_arg = KEY_ESC;
				out = KEY_ESC;
				in_esc = 0;
				break;
			}
		}

		in_esc = 0;

		if (in_ascii)
		{
			if (i >= (int)sizeof(tmp) - 1) // Discard the sequence if it matches no known key
			{
				in_ascii = 0;
				*input_offset = *input_len;
				continue;
			}
			tmp[i++] = c;
			if (i == 2 && (tmp[0] == 79 || tmp[0] == 91))
			{
				in_ascii = 0;
				switch (tmp[1])
				{
				case 65:
					out = KEY_UP;
					break;
				case 66:
					out = KEY_DOWN;
					break;
				case 67:
					out = KEY_RIGHT;
					break;
				case 68:
					out = KEY_LEFT;
					break;
				case 70: // End, xterm (CSI F, or SS3 F in application cursor mode)
					out = KEY_END;
					break;
				case 72: // Home, xterm (CSI H, or SS3 H in application cursor mode)
					out = KEY_HOME;
					break;
				default:
					in_ascii = 1;
				}
				if (!in_ascii)
				{
					break;
				}
			}
			if (i == 2 && tmp[0] == 91) // Fterm
			{
				in_ascii = 0;
				switch (tmp[1])
				{
				case 86:
					out = KEY_SHIFT_F1;
					break;
				case 90:
					out = KEY_SHIFT_F2;
					break;
				case 97:
					out = KEY_SHIFT_F3;
					break;
				case 98:
					out = KEY_SHIFT_F4;
					break;
				case 99:
					out = KEY_SHIFT_F5;
					break;
				case 100:
					out = KEY_SHIFT_F6;
					break;
				case 101:
					out = KEY_SHIFT_F7;
					break;
				case 102:
					out = KEY_SHIFT_F8;
					break;
				case 103:
					out = KEY_SHIFT_F9;
					break;
				case 104:
					out = KEY_SHIFT_F10;
					break;
				case 107:
					out = KEY_CTRL_F1;
					break;
				case 108:
					out = KEY_CTRL_F2;
					break;
				case 109:
					out = KEY_CTRL_F3;
					break;
				case 112:
					out = KEY_CTRL_F6;
					break;
				case 113:
					out = KEY_CTRL_F7;
					break;
				case 114:
					out = KEY_CTRL_F8;
					break;
				case 115:
					out = KEY_CTRL_F9;
					break;
				case 116:
					out = KEY_CTRL_F10;
					break;
				default:
					in_ascii = 1;
				}
				if (!in_ascii)
				{
					break;
				}
			}
			if (i == 2 && tmp[0] == 79) // Xterm
			{
				in_ascii = 0;
				switch (tmp[1])
				{
				case 80:
					out = KEY_F1;
					break;
				case 81:
					out = KEY_F2;
					break;
				case 82:
					out = KEY_F3;
					break;
				case 83:
					out = KEY_F4;
					break;
				default:
					in_ascii = 1;
				}
				if (!in_ascii)
				{
					break;
				}
			}
			if (i == 3 && tmp[0] == 91 && tmp[2] == 126)
			{
				in_ascii = 0;
				switch (tmp[1])
				{
				case 49:
					out = KEY_HOME;
					break;
				case 50:
					out = KEY_INS;
					break;
				case 51:
					out = KEY_DEL;
					break;
				case 52:
					out = KEY_END;
					break;
				case 53:
					out = KEY_PGUP;
					break;
				case 54:
					out = KEY_PGDN;
					break;
				default:
					in_ascii = 1;
				}
				if (!in_ascii)
				{
					break;
				}
			}
			if (i == 4 && tmp[0] == 91 && tmp[1] == 49 && tmp[3] == 126) // Fterm
			{
				in_ascii = 0;
				switch (tmp[2])
				{
				case 49:
					out = KEY_F1;
					break;
				case 50:
					out = KEY_F2;
					break;
				case 51:
					out = KEY_F3;
					break;
				case 52:
					out = KEY_F4;
					break;
				case 53:
					out = KEY_F5;
					break;
				case 55:
					out = KEY_F6;
					break;
				case 56:
					out = KEY_F7;
					break;
				case 57:
					out = KEY_F8;
					break;
				default:
					in_ascii = 1;
				}
				if (!in_ascii)
				{
					break;
				}
			}
			if (i == 4 && tmp[0] == 91 && tmp[1] == 50 && tmp[3] == 126) // Fterm
			{
				in_ascii = 0;
				switch (tmp[2])
				{
				case 48:
					out = KEY_F9;
					break;
				case 49:
					out = KEY_F10;
					break;
				case 50:
					out = KEY_F11; // Fterm
					break;
				case 51:
					out = KEY_F11; // Xterm
					break;
				case 52:
					out = KEY_F12; // Xterm
					break;
				default:
					in_ascii = 1;
				}
				if (!in_ascii)
				{
					break;
				}
			}
			if (i == 5 && tmp[0] == 91 && tmp[1] == 49 && tmp[2] == 59 && tmp[3] == 53) // Xterm
			{
				in_ascii = 0;
				switch (tmp[4])
				{
				case 65:
					out = KEY_CTRL_UP;
					break;
				case 66:
					out = KEY_CTRL_DOWN;
					break;
				case 67:
					out = KEY_CTRL_RIGHT;
					break;
				case 68:
					out = KEY_CTRL_LEFT;
					break;
				case 70:
					out = KEY_CTRL_END;
					break;
				case 72:
					out = KEY_CTRL_HOME;
					break;
				case 80:
					out = KEY_CTRL_F1;
					break;
				case 81:
					out = KEY_CTRL_F2;
					break;
				case 82:
					out = KEY_CTRL_F3;
					break;
				default:
					in_ascii = 1;
				}
				if (!in_ascii)
				{
					break;
				}
			}
			if (i == 6 && tmp[0] == 91 && tmp[1] == 49 && tmp[3] == 59 && tmp[4] == 53 && tmp[5] == 126) // Xterm
			{
				in_ascii = 0;
				switch (tmp[2])
				{
				case 53:
					out = KEY_CTRL_F5;
					break;
				case 55:
					out = KEY_CTRL_F6;
					break;
				case 56:
					out = KEY_CTRL_F7;
					break;
				case 57:
					out = KEY_CTRL_F8;
					break;
				default:
					in_ascii = 1;
				}
				if (!in_ascii)
				{
					break;
				}
			}
			if (i == 6 && tmp[0] == 91 && tmp[1] == 50 && tmp[3] == 59 && tmp[4] == 53 && tmp[5] == 126) // Xterm
			{
				in_ascii = 0;
				switch (tmp[2])
				{
				case 48:
					out = KEY_CTRL_F9;
					break;
				case 49:
					out = KEY_CTRL_F10;
					break;
				case 51:
					out = KEY_CTRL_F11;
					break;
				case 52:
					out = KEY_CTRL_F12;
					break;
				default:
					in_ascii = 1;
				}
				if (!in_ascii)
				{
					break;
				}
			}
			if (i == 5 && tmp[0] == 91 && tmp[1] == 49 && tmp[2] == 59 && tmp[3] == 50) // Xterm
			{
				in_ascii = 0;
				switch (tmp[4])
				{
				case 80:
					out = KEY_SHIFT_F1;
					break;
				case 81:
					out = KEY_SHIFT_F2;
					break;
				case 82:
					out = KEY_SHIFT_F3;
					break;
				case 83:
					out = KEY_SHIFT_F4;
					break;
				default:
					in_ascii = 1;
				}
				if (!in_ascii)
				{
					break;
				}
			}
			if (i == 6 && tmp[0] == 91 && tmp[1] == 49 && tmp[3] == 59 && tmp[4] == 50 && tmp[5] == 126) // Xterm
			{
				in_ascii = 0;
				switch (tmp[2])
				{
				case 53:
					out = KEY_SHIFT_F5;
					break;
				case 55:
					out = KEY_SHIFT_F6;
					break;
				case 56:
					out = KEY_SHIFT_F7;
					break;
				case 57:
					out = KEY_SHIFT_F8;
					break;
				default:
					in_ascii = 1;
				}
				if (!in_ascii)
				{
					break;
				}
			}
			if (i == 6 && tmp[0] == 91 && tmp[1] == 50 && tmp[3] == 59 && tmp[4] == 50 && tmp[5] == 126) // Xterm
			{
				in_ascii = 0;
				switch (tmp[2])
				{
				case 48:
					out = KEY_SHIFT_F9;
					break;
				case 49:
					out = KEY_SHIFT_F10;
					break;
				case 51:
					out = KEY_SHIFT_F11;
					break;
				case 52:
					out = KEY_SHIFT_F12;
					break;
				default:
					in_ascii = 1;
				}
				if (!in_ascii)
				{
					break;
				}
			}

			if (in_ascii && i == 1 && !key_seq_viable(tmp, i))
			{
				// ESC x starts no known sequence: report the escaped key
				KEY_ESC_arg = c;
				in_ascii = 0;
				out = KEY_ESC;
				break;
			}
			if (c == 'm')
			{
				in_ascii = 0;
			}
			if (in_ascii && !key_seq_viable(tmp, i))
			{
				// These bytes match no known key and no future byte can extend them:
				// drop the rest of the sequence instead of replaying it as key strokes
				if (i == 2 && tmp[0] == '[' && tmp[1] == 'M')
				{
					discard_left = 3; // X10 mouse report: ESC [ M <button> <x> <y>
					discard_started = 1;
				}
				else if (!key_seq_is_final_byte(c))
				{
					// No final byte seen yet, so keep dropping the rest of the sequence
					in_discard = 1;
					discard_started = 1;
				}
				in_ascii = 0;
				i = 0;
			}
			continue;
		}

		out = c;
		break;
	}

	// For ESC key
	if (out == 0 && in_esc)
	{
		KEY_ESC_arg = 0;
		out = KEY_ESC;
	}

	// An incomplete sequence is only worth keeping while the input is still open and
	// nothing has been decoded yet; EOF must be reported as a disconnect
	if (out == 0 || (out == KEY_NULL && !in_eof))
	{
		if (in_control || (in_ascii && i > 0 && key_seq_viable(tmp, i)))
		{
			// Keep the incomplete sequence for its continuation bytes
			memcpy(key_seq.buf, tmp, (size_t)i);
			key_seq.len = i;
			key_seq.in_ascii = in_ascii;
			key_seq.in_control = in_control;
			if (!key_seq.pending)
			{
				key_seq.tm_ms = io_tm_ms(); // Keep the original deadline on a continuation
			}
			key_seq.pending = 1;
			out = KEY_TIMEOUT;
		}
		else
		{
			key_seq_clear();
			if (out == KEY_NULL && !read_attempted)
			{
				out = 0; // Leftover input that parsed to nothing is not a disconnect
			}
		}
	}
	else if (out != KEY_TIMEOUT)
	{
		key_seq_clear(); // A complete key consumed the pending bytes
	}

	// Carry a discard that is still in progress to the next read, so the rest of a split
	// unknown sequence keeps being dropped; a finished one (or one cut by EOF) is forgotten
	if (!in_eof && (discard_left > 0 || in_discard))
	{
		if (!key_seq_discard.active || discard_started)
		{
			key_seq_discard.active = 1;
			key_seq_discard.tm_ms = io_tm_ms(); // A discard that began here starts its own deadline
		}
		key_seq_discard.discard_left = discard_left;
		key_seq_discard.in_discard = in_discard;
	}
	else if (key_seq_discard.active)
	{
		key_seq_discard_clear();
	}

	// KEY_BACKSPACE -> BACKSPACE
	if (out == KEY_BACKSPACE)
	{
		out = BACKSPACE;
	}

	// A window change processed during the read applies now, so a reader that gets
	// no key still learns about it before drawing again
	if ((out == 0 || out == KEY_TIMEOUT) && io_screen_take_resize())
	{
		out = KEY_RESIZE;
	}

	// for debug
#ifdef _DEBUG
	if (out != KEY_TIMEOUT && out != KEY_NULL)
	{
		log_debug("output: -->[0x %x]", out);
	}
#endif

	return out;
}

int igetch_t(int sec)
{
	int ch;
	time_t t_begin = time(NULL);

	do
	{
		ch = igetch(100);
	} while (!SYS_server_exit && ch == KEY_TIMEOUT && (time(NULL) - t_begin < sec));

	return ch;
}

void igetch_reset(void)
{
	int ch;
	int resize_seen = 0;

	// Flush also discards a sequence left incomplete by earlier input
	key_seq_clear();
	key_seq_discard_clear();

	do
	{
		ch = igetch(100);
		if (ch == KEY_RESIZE)
		{
			resize_seen = 1;
		}
	} while (ch != KEY_NULL && ch != KEY_TIMEOUT);

	key_seq_clear();
	key_seq_discard_clear();
	// A half CRLF pair belongs to the input being discarded, not to the next screen
	stdin_cr_pending = 0;

	if (resize_seen)
	{
		// A resize arriving during the flush was already applied by igetch(); mark it
		// so the next io_screen_take_resize() reports it instead of comparing equal sizes
		screen_resize_pending = 1;
		screen_resize_force = 1;
	}
}

// Two GB2312/GBK mappings differ. glibc's GBK//TRANSLIT cannot encode U+30FB and
// turns it into '?'; map it to U+00B7 (C2 B7) so legacy terminals get A1A4. U+2015
// is encodable in GBK but at A844; map it to U+2014 so legacy terminals get A1AA.
// Rewrite the unread region in place; a sequence split at the end of the buffer is
// left for iconv's EINVAL tail and mapped when the rest arrives.
static void io_buf_conv_legacy_gbk_map(char *p_buf, int *p_buf_len, int buf_offset)
{
	char *in = p_buf + buf_offset;
	char *out = in;
	char *end = p_buf + *p_buf_len;

	while (in < end)
	{
		if ((unsigned char)*in == KEY_CONTROL)
		{
			*out++ = *in++;
			if (in < end)
			{
				*out++ = *in++;
			}
		}
		else if (end - in >= 3 && (unsigned char)in[0] == 0xe3 &&
				 (unsigned char)in[1] == 0x83 && (unsigned char)in[2] == 0xbb)
		{
			*out++ = (char)0xc2;
			*out++ = (char)0xb7;
			in += 3;
		}
		else if (end - in >= 3 && (unsigned char)in[0] == 0xe2 &&
				 (unsigned char)in[1] == 0x80 && (unsigned char)in[2] == 0x95)
		{
			*out++ = (char)0xe2;
			*out++ = (char)0x80;
			*out++ = (char)0x94;
			in += 3;
		}
		else
		{
			*out++ = *in++;
		}
	}

	*p_buf_len = (int)(out - p_buf);
}

int io_buf_conv(iconv_t cd, char *p_buf, int *p_buf_len, int *p_buf_offset, char *p_conv, size_t conv_size, int *p_conv_len, int legacy_gbk)
{
	char *in_buf;
	char *out_buf;
	size_t in_bytes;
	size_t out_bytes;
	int ret;
	int in_control = 0;
	size_t i = 0;
	int skip_current = 0;

	if (cd == (iconv_t)(-1) || p_buf == NULL || p_buf_len == NULL || p_buf_offset == NULL || p_conv == NULL || p_conv_len == NULL)
	{
		log_error("NULL pointer error");
		return -1;
	}

	// Both sizes below are subtracted as size_t, so an inconsistent pair of lengths would wrap into
	// a huge room and let the copy run past the end of the buffer. The current callers always pass
	// sizeof(their own buffer), so this is the invariant written down, not a live failure.
	if (*p_conv_len > (int)conv_size || *p_buf_len < *p_buf_offset)
	{
		log_error("io_buf_conv() buffer inconsistency, buf_len=%d buf_offset=%d conv_len=%d conv_size=%zu",
				  *p_buf_len, *p_buf_offset, *p_conv_len, conv_size);

		return -1;
	}

	if (legacy_gbk)
	{
		io_buf_conv_legacy_gbk_map(p_buf, p_buf_len, *p_buf_offset);
	}

	in_buf = p_buf + *p_buf_offset;
	in_bytes = (size_t)(*p_buf_len - *p_buf_offset);
	out_buf = p_conv + *p_conv_len;
	out_bytes = conv_size - (size_t)(*p_conv_len);

	while (in_bytes > 0)
	{
		if ((unsigned char)(*in_buf) == KEY_CONTROL)
		{
			if (in_control == 0)
			{
				// A control pair is the marker plus the byte behind it, and in_control and i are
				// locals of this call, so a resumed call has to meet the marker again: two free bytes
				// or none of the pair, otherwise half of it reaches the terminal without its payload
				if (out_bytes < 2)
				{
					break;
				}

				in_control = 1;
				i = 0;
			}
		}

		if (in_control || skip_current)
		{
			skip_current = 0;

			if (out_bytes <= 0)
			{
				// Nothing has been taken from the source for this byte yet, so stop and let the
				// caller flush p_conv and come back; returning an error here made the caller drop
				// the whole source buffer
				break;
			}

			*out_buf = *in_buf;
			in_buf++;
			out_buf++;
			in_bytes--;
			out_bytes--;

			(*p_buf_offset)++;
			(*p_conv_len)++;

			i++;
			if (i >= 2)
			{
				in_control = 0;
			}
			continue;
		}

		ret = (int)iconv(cd, &in_buf, &in_bytes, &out_buf, &out_bytes);
		if (ret == -1)
		{
			if (errno == EINVAL) // Incomplete
			{
				log_debug("iconv(inbytes=%zu, outbytes=%zu) error: EINVAL, in_buf[0]=%d",
						  in_bytes, out_bytes, (unsigned char)in_buf[0]);
				if (p_buf != in_buf)
				{
					*p_buf_len -= (int)(in_buf - p_buf);
					*p_buf_offset = 0;
					*p_conv_len = (int)(conv_size - out_bytes);
					memmove(p_buf, in_buf, (size_t)(*p_buf_len));
				}

				break;
			}
			else if (errno == E2BIG)
			{
				// The output buffer filled up while input is left, which is what a peer that
				// drains slower than the screen produces looks like. Record what was converted,
				// leave the rest of the source in place for the next call, and let the caller
				// flush p_conv and come back; dropping the tail would lose it from the terminal.
				*p_buf_offset = (int)(in_buf - p_buf);
				*p_conv_len = (int)(conv_size - out_bytes);

				break;
			}
			else if (errno == EILSEQ)
			{
				if (in_bytes > out_bytes || out_bytes <= 0)
				{
					// The verbatim byte this branch exists to copy does not fit any more, which is a
					// space condition and not a bad sequence: keep what was converted, leave the rest
					// of the source in place and let the caller flush p_conv and come back
					*p_buf_offset = (int)(in_buf - p_buf);
					*p_conv_len = (int)(conv_size - out_bytes);

					break;
				}

				// "//IGNORE" consumes the whole buffer and still reports EILSEQ for the bytes
				// it dropped: in_buf is already at the end, so record the conversion and stop.
				// Re-arming in_bytes alone left in_buf past the buffer and copied past its end
				if (in_bytes == 0)
				{
					*p_buf_offset = (int)(in_buf - p_buf);
					*p_conv_len = (int)(conv_size - out_bytes);
					break;
				}

				log_debug("iconv(in_bytes=%zu, out_bytes=%zu) error: EILSEQ, in_buf[0]=%d",
						  in_bytes, out_bytes, (unsigned char)in_buf[0]);
				skip_current = 1;
			}
			else // something strange
			{
				log_debug("iconv(in_bytes=%zu, out_bytes=%zu) error: %d, in_buf[0]=%d",
						  in_bytes, out_bytes, errno, (unsigned char)in_buf[0]);
				*p_buf_offset = (int)(in_buf - p_buf);
				*p_conv_len = (int)(conv_size - out_bytes);
				skip_current = 1;
			}
		}
		else
		{
			*p_buf_offset = (int)(in_buf - p_buf);
			*p_conv_len = (int)(conv_size - out_bytes);
		}
	}

	if (*p_buf_offset >= *p_buf_len)
	{
		*p_buf_len = 0;
		*p_buf_offset = 0;
	}

	return 0;
}

int io_conv_init(const char *charset)
{
	char tocode[CHARSET_MAX_LEN + 20];

	if (charset == NULL)
	{
		log_error("NULL pointer error");
		return -1;
	}

	io_conv_cleanup();

	strncpy(stdio_charset, charset, sizeof(stdio_charset) - 1);
	stdio_charset[sizeof(stdio_charset) - 1] = '\0';
	stdout_legacy_gbk = (strcasecmp(stdio_charset, "GBK") == 0);

	if (strcasecmp(stdio_charset, BBS_default_charset) == 0)
	{
		stdin_cd = IO_ICONV_IDENTITY;
		stdout_cd = IO_ICONV_IDENTITY;
		return 0;
	}

	snprintf(tocode, sizeof(tocode), "%s%s", BBS_default_charset,
			 (strcasecmp(stdio_charset, BBS_default_charset) == 0 ? "" : "//IGNORE"));
	stdin_cd = iconv_open(tocode, stdio_charset);
	if (stdin_cd == (iconv_t)(-1))
	{
		log_error("iconv_open(%s->%s) error: %d", stdio_charset, tocode, errno);
		return -2;
	}

	snprintf(tocode, sizeof(tocode), "%s%s", stdio_charset,
			 (strcasecmp(BBS_default_charset, stdio_charset) == 0 ? "" : "//TRANSLIT"));
	stdout_cd = iconv_open(tocode, BBS_default_charset);
	if (stdout_cd == (iconv_t)(-1))
	{
		log_error("iconv_open(%s->%s) error: %d", BBS_default_charset, tocode, errno);
		iconv_close(stdin_cd);
		stdin_cd = (iconv_t)(-1);
		return -2;
	}

	return 0;
}

int io_conv_cleanup(void)
{
	if (stdin_cd != (iconv_t)(-1) && stdin_cd != IO_ICONV_IDENTITY)
	{
		iconv_close(stdin_cd);
	}
	stdin_cd = (iconv_t)(-1);
	if (stdout_cd != (iconv_t)(-1) && stdout_cd != IO_ICONV_IDENTITY)
	{
		iconv_close(stdout_cd);
	}
	stdout_cd = (iconv_t)(-1);
	stdout_legacy_gbk = 0;

	return 0;
}
