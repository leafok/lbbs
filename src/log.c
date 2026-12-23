/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * log
 *   - logger
 *
 * Copyright (C) 2004-2005, 2025-2026  Ling YE <leaflet@leafok.com>
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "common.h"
#include "log.h"
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/types.h>

enum _log_constant_t
{
	STR_LOG_TIME_MAX_LEN = 50,
};

static char path_common_log[FILE_PATH_LEN];
static char path_error_log[FILE_PATH_LEN];
static int fd_common_log = -1;
static int fd_error_log = -1;
static int redir_common_log = 0;
static int redir_error_log = 0;

static int log_open(const char *path)
{
	return open(path, O_WRONLY | O_CREAT | O_APPEND, 0666);
}

static int log_write_all(int fd, const char *buf, size_t len)
{
	ssize_t n;
	size_t offset = 0;

	while (offset < len)
	{
		n = write(fd, buf + offset, len - offset);
		if (n < 0)
		{
			if (errno == EINTR)
			{
				continue;
			}
			return -1;
		}
		if (n == 0)
		{
			return -1;
		}
		offset += (size_t)n;
	}

	return 0;
}

int log_begin(const char *common_log_file, const char *error_log_file)
{
	int fd_common;
	int fd_error;

	strncpy(path_common_log, common_log_file, sizeof(path_common_log) - 1);
	path_common_log[sizeof(path_common_log) - 1] = '\0';
	strncpy(path_error_log, error_log_file, sizeof(path_error_log) - 1);
	path_error_log[sizeof(path_error_log) - 1] = '\0';

	fd_common = log_open(path_common_log);
	if (fd_common < 0)
	{
		fprintf(stderr, "open(%s) error: %s\n", path_common_log, strerror(errno));
		return -1;
	}

	fd_error = log_open(path_error_log);
	if (fd_error < 0)
	{
		fprintf(stderr, "open(%s) error: %s\n", path_error_log, strerror(errno));
		close(fd_common);
		return -2;
	}

	if (fd_common_log >= 0)
	{
		close(fd_common_log);
	}
	if (fd_error_log >= 0)
	{
		close(fd_error_log);
	}
	fd_common_log = fd_common;
	fd_error_log = fd_error;

	redir_common_log = 0;
	redir_error_log = 0;

	return 0;
}

void log_end(void)
{
	if (fd_common_log >= 0)
	{
		close(fd_common_log);
		fd_common_log = -1;
	}
	if (fd_error_log >= 0)
	{
		close(fd_error_log);
		fd_error_log = -1;
	}
	redir_common_log = 0;
	redir_error_log = 0;
}

static int log_head(char *buf, size_t len, int log_level, const char *app_file, int app_line)
{
	time_t t;
	struct tm gm_tm;
	char s_time[STR_LOG_TIME_MAX_LEN + 1];
	int ret;

	time(&t);
	gmtime_r(&t, &gm_tm);
	strftime(s_time, sizeof(s_time), "%Y-%m-%d %H:%M:%S", &gm_tm);

	if (log_level == LOG_LEVEL_COMMON)
	{
		ret = snprintf(buf, len, "[%s] [%d] [INFO] ", s_time, getpid());
	}
	else if (log_level == LOG_LEVEL_ERROR)
	{
		ret = snprintf(buf, len, "[%s] [%d] [ERROR] [%s:%d] ", s_time, getpid(), app_file, app_line);
	}
	else // if (log_level == LOG_LEVEL_DEBUG)
	{
		ret = snprintf(buf, len, "[%s] [%d] [DEBUG] [%s:%d] ", s_time, getpid(), app_file, app_line);
	}

	return ret;
}

int log_printf(enum log_level_t log_level, const char *app_file, int app_line, const char *format, ...)
{
	va_list args;
	char buf[LINE_BUFFER_LEN];
	int fd_log;
	int offset;
	int ret;
	size_t write_len;

	fd_log = (log_level == LOG_LEVEL_COMMON ? fd_common_log : fd_error_log);
	if (fd_log < 0)
	{
		fd_log = STDERR_FILENO; // Logging outside log_begin() must not take the process down
	}

	offset = log_head(buf, sizeof(buf), (int)log_level, app_file, app_line);

	va_start(args, format);
	ret = vsnprintf(buf + offset, sizeof(buf) - (size_t)offset, format, args);
	va_end(args);

	if (ret < 0)
	{
		// Encoding error
		return -1;
	}
	else if (offset + ret + 1 >= sizeof(buf))
	{
		buf[sizeof(buf) - 2] = '\n'; // Add newline for truncated messages
		buf[sizeof(buf) - 1] = '\0'; // Ensure null termination
		write_len = sizeof(buf) - 1;
		ret = -2; // Indicate truncation
	}
	else
	{
		buf[offset + ret] = '\n';	  // Add newline
		buf[offset + ret + 1] = '\0'; // Ensure null termination
		write_len = (size_t)(offset + ret + 1);
		ret = offset + ret + 1; // Return number of characters written (including newline)
	}

	if (log_write_all(fd_log, buf, write_len) < 0)
	{
		return -3; // Write error
	}

	return ret;
}

int log_common_redir(int fd)
{
	redir_common_log = 1;
	if (fd_common_log < 0)
	{
		return -1;
	}
	return dup2(fd, fd_common_log);
}

int log_error_redir(int fd)
{
	redir_error_log = 1;
	if (fd_error_log < 0)
	{
		return -1;
	}
	return dup2(fd, fd_error_log);
}

int log_restart(void)
{
	int fd_common = -1;
	int fd_error = -1;

	if (!redir_common_log)
	{
		fd_common = log_open(path_common_log);
		if (fd_common < 0)
		{
			log_error("open(%s) error: %s", path_common_log, strerror(errno));
			return -1;
		}
	}

	if (!redir_error_log)
	{
		fd_error = log_open(path_error_log);
		if (fd_error < 0)
		{
			log_error("open(%s) error: %s", path_error_log, strerror(errno));
			if (fd_common >= 0)
			{
				close(fd_common);
			}
			return -2;
		}
	}

	// Apply new file descriptors
	if (fd_common >= 0)
	{
		if (fd_common_log >= 0)
		{
			close(fd_common_log);
		}
		fd_common_log = fd_common;
	}
	if (fd_error >= 0)
	{
		if (fd_error_log >= 0)
		{
			close(fd_error_log);
		}
		fd_error_log = fd_error;
	}

	return 0;
}
