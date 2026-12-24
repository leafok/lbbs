/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * deny_reg
 *   - reserved word regular expression filter
 *
 * Copyright (C) 2004-2005, 2025-2026  Ling YE <leaflet@leafok.com>
 */

#ifndef _DENY_REG_H_
#define _DENY_REG_H_

enum deny_reg_regex_t
{
	DENY_REG_REGEX_USERNAME = 0,
	DENY_REG_REGEX_EMAIL,
	DENY_REG_REGEX_QQ,
	DENY_REG_REGEX_COUNT
};

extern int deny_reg_load(const char *filename);
extern int deny_reg_compile(void);
extern void deny_reg_cleanup(void);

extern int check_deny_reg(const char *str);
extern int check_deny_reg_regex(int regex_id, const char *str);

#endif //_DENY_REG_H_
