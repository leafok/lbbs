/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * compose
 *   - shared reply quoting and editor prompt helpers
 *
 * Copyright (C) 2004-2005, 2025-2026  Ling YE <leaflet@leafok.com>
 */

#ifndef _COMPOSE_H_
#define _COMPOSE_H_

#include "editor.h"
#include <stddef.h>

enum compose_constant_t
{
	COMPOSE_QUOTE_DEFAULT_LINES = 20,
};

enum compose_editor_result_t
{
	COMPOSE_EDITOR_SEND = 0,
	COMPOSE_EDITOR_CANCEL,
	COMPOSE_EDITOR_TITLE,
	COMPOSE_EDITOR_ABORT,
};

// Render a message body as quote source with LML quote mode and ANSI stripped
extern int compose_quote_render(const char *content, char *out, size_t out_len);

// Build a quoted reply with ": " line prefixes and the configured line limit
extern long compose_quote_build(char *out, size_t out_len, const char *quote_source,
								const char *author_label, int full_quote);

// Run the editor and the send/cancel/title/re-edit prompt
extern int compose_editor_loop(EDITOR_DATA *p_editor_data, const char *send_prompt);

#endif //_COMPOSE_H_
