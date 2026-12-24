/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * log
 *   - logger
 *
 * Copyright (C) 2004-2005, 2025-2026  Ling YE <leaflet@leafok.com>
 */

#ifndef _LOG_H_
#define _LOG_H_

#include <stdio.h>

enum log_level_t
{
	LOG_LEVEL_COMMON,
	LOG_LEVEL_ERROR,
	LOG_LEVEL_DEBUG,
};

// Enable compile-time format string checking for log_* calls (GCC / Clang)
#if defined(__GNUC__)
#define LOG_PRINTF_FORMAT_ATTR __attribute__((format(printf, 4, 5)))
#else
#define LOG_PRINTF_FORMAT_ATTR
#endif

extern int log_begin(const char *common_log_file, const char *error_log_file);
extern void log_end(void);

extern int log_printf(enum log_level_t log_level, const char *app_file, int app_line, const char *format, ...)
		LOG_PRINTF_FORMAT_ATTR;

#define log_common(...) log_printf(LOG_LEVEL_COMMON, __FILE__, __LINE__, __VA_ARGS__)
#define log_error(...) log_printf(LOG_LEVEL_ERROR, __FILE__, __LINE__, __VA_ARGS__)

#ifdef _DEBUG
#define log_debug(...) log_printf(LOG_LEVEL_DEBUG, __FILE__, __LINE__, __VA_ARGS__)
#else
#define log_debug(...) ((void)0)
#endif

extern int log_common_redir(int fd);
extern int log_error_redir(int fd);

extern int log_restart(void);

#endif //_LOG_H_
