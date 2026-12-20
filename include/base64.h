/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * base64
 *   - standard base64 with the usual padding, shared by the WebSocket
 *     handshake and RFC 2047 decoding (C has no library implementation)
 *
 * Copyright (C) 2004-2005, 2025-2026  Ling YE <leaflet@leafok.com>
 */

#ifndef BASE64_H
#define BASE64_H

#include <stddef.h>
#include <sys/types.h>

// Encodes len bytes into out (NUL-terminated). Returns the character count,
// or (size_t)-1 when cap cannot hold the result plus its terminator.
size_t base64_encode(const unsigned char *in, size_t len, char *out, size_t cap);

// Decodes base64 text. Whitespace is ignored and decoding stops at the first
// '='. Returns the byte count, or -1 on an invalid character or short output.
ssize_t base64_decode(const char *in, size_t len, unsigned char *out, size_t cap);

#endif
