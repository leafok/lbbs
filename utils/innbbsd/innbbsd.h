/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * innbbsd
 *   - NNTP wire primitives shared by the passive listener and the active
 *     round; everything here works on plain buffers (no socket, no database)
 *
 * Copyright (C) 2003-2008, 2026-2027  Ling YE <leaflet@leafok.com>
 */

#ifndef INNBBSD_H
#define INNBBSD_H

#include <mysql.h>
#include <netinet/in.h>
#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>
#include <time.h>

// nntp_find_line() results
enum innbbsd_line_t
{
	NNTP_LINE_TOO_LONG = -1,
	NNTP_LINE_INCOMPLETE = 0,
	NNTP_LINE_OK = 1,
};

enum innbbsd_const_t
{
	INNBBSD_MAX_PEER_CONNECTIONS = 4,
	INNBBSD_CMD_LINE_MAX = 512,
	INNBBSD_HEAD_LINE_MAX = 2048,
	INNBBSD_OUT_LEN_MAX = 256 * 1024,

	INNBBSD_SCAN_BATCH = 50,
	INNBBSD_OUT_BATCH = 20,
	INNBBSD_PULL_BATCH = 50,
	INNBBSD_ROUND_BUDGET_SEC = 20,
	INNBBSD_RETRY_MAX = 5,
};

enum innbbsd_field_len_t
{
	INNBBSD_SERVER_MAX_LEN = 50,
	INNBBSD_NEWSGROUP_MAX_LEN = 255,
	INNBBSD_MSG_ID_MAX_LEN = 255,
	INNBBSD_IP_MAX_LEN = 45,

	INNBBSD_SERVER_BUF_LEN = INNBBSD_SERVER_MAX_LEN + 1,
	INNBBSD_NEWSGROUP_BUF_LEN = INNBBSD_NEWSGROUP_MAX_LEN + 1,
	INNBBSD_MSG_ID_BUF_LEN = 512,
	INNBBSD_IP_BUF_LEN = 64,
	INNBBSD_HOST_BUF_LEN = 256,
	INNBBSD_ADDRESS_BUF_LEN = 64,
	INNBBSD_FROM_USER_BUF_LEN = 64,
	INNBBSD_FROM_NICK_BUF_LEN = 128,
	INNBBSD_FIELD_BUF_LEN = 1024,
	INNBBSD_ORG_BUF_LEN = 512,
	INNBBSD_CONTROL_BUF_LEN = 512,
	INNBBSD_CTYPE_BUF_LEN = 512,
	INNBBSD_CHARSET_BUF_LEN = 64,
	INNBBSD_DATE_BUF_LEN = 128,
	INNBBSD_TITLE_BUF_LEN = 512,
	INNBBSD_REFS_BUF_LEN = 512,
	INNBBSD_DECODED_BUF_LEN = 4096,
	INNBBSD_HEADER_BUF_LEN = 4096,
	INNBBSD_ESCAPE_BUF_LEN = 2048,
	INNBBSD_GROUP_LIST_BUF_LEN = 2048,
	INNBBSD_SQL_BUF_LEN = 2048,
	INNBBSD_SQL_LONG_BUF_LEN = 4096,
	INNBBSD_SQL_SHORT_BUF_LEN = 256,
	INNBBSD_SQL_SERVER_BUF_LEN = INNBBSD_SERVER_MAX_LEN * 2 + 1,
	INNBBSD_REPLY_BUF_LEN = 768,
	INNBBSD_LIST_LINE_BUF_LEN = 400,
	INNBBSD_READ_BUF_LEN = 8192,
	INNBBSD_CMD_BUF_LEN = 600,
	INNBBSD_PEER_BATCH = 32,
	INNBBSD_GROUP_BATCH = 16,
};

typedef struct
{
	const char *name;
	size_t name_len;
	const char *value; // may contain folded lines ("\r\n "); call nntp_unfold()
	size_t value_len;
} NNTP_HEADER;

// Finds the first CRLF in buf[0..len) without scanning past max_line.
// On NNTP_LINE_OK, *line_len is the index of '\r' (the length without CRLF).
int nntp_find_line(const char *buf, size_t len, size_t max_line, size_t *line_len);

// Parses a three-digit status code. Returns the code, or -1 if the line does
// not begin with exactly three digits.
int nntp_parse_code(const char *line, size_t len);

// Copies text to out applying the RFC 3977 data-block rules for sending:
// bare LF becomes CRLF, and a '.' at the start of a line is doubled.
// The terminating ".\r\n" is the caller's job. Returns the output length, or
// (size_t)-1 when cap is too small.
size_t nntp_stuff_body(const char *text, size_t len, char *out, size_t cap);

// Inverse of nntp_stuff_body for a received data block: ".." at the start of
// a line loses one '.', CRLF becomes LF (the editor/LML convention) and a bare
// CR is dropped. The terminator must already be removed by the caller.
// Returns the output length, or (size_t)-1 when cap is too small.
size_t nntp_unstuff_body(const char *text, size_t len, char *out, size_t cap);

// Locates the end of a multi-line data block whose body starts at `start`.
// The block ends with CRLF "." CRLF; an empty block is ".\r\n" at `start`.
// On success *block_len excludes the terminator and *consumed counts every
// byte used, terminator included.
// Returns 1 found, 0 incomplete, -1 malformed.
int nntp_find_block_end(const char *buf, size_t len, size_t start,
						size_t *block_len, size_t *consumed);

// Splits a received article at the blank line. On success *head_len is the
// header block length (each header line keeps its CRLF) and *body_off is the
// first byte after the blank line. Returns 1 found, 0 incomplete.
int nntp_split_head_body(const char *article, size_t len, size_t *head_len, size_t *body_off);

// Iterates logical headers. Folding is preserved in `value`; pass it through
// nntp_unfold() to get the usable value. *pos advances to the next header.
// Returns 1 for a header, 0 at the end of the header block, -1 when malformed.
int nntp_next_header(const char *head, size_t len, size_t *pos, NNTP_HEADER *out);

// Unfolds a header value: CRLF followed by WSP is removed, the WSP is kept.
// Returns the output length, or (size_t)-1 when cap is too small.
size_t nntp_unfold(const char *value, size_t len, char *out, size_t cap);

// Case-insensitive header lookup. Returns 1 found (value unfolded into out),
// 0 not present, -1 malformed or output too small.
int nntp_header_get(const char *head, size_t len, const char *name, char *out, size_t cap);

// Decodes RFC 2047 encoded-words (=?charset?B|Q?...?=) to UTF-8. Adjacent
// encoded words are joined without the separating whitespace. Unknown charsets
// or malformed words are copied literally. Returns the length, -1 on overflow.
ssize_t nntp_decode_header(const char *in, size_t in_len, char *out, size_t cap);

// Converts text from `charset` to UTF-8 with iconv. NULL/empty or utf-8/ascii
// copies the bytes. Returns the length, -1 on overflow, -2 on unknown charset
// or a conversion error (the caller must not fall back to a lossy copy).
ssize_t nntp_to_utf8(const char *in, size_t in_len, const char *charset, char *out, size_t cap);

// Extracts the charset parameter of a Content-Type value. Returns 1 found.
int nntp_content_charset(const char *ctype, char *out, size_t cap);

// Parses an RFC 2822 Date value into a UTC epoch. Returns 1 on success.
int nntp_parse_date(const char *date, int64_t *epoch);

// Passive listener (port 7777). The fd-based entry points exist so the state
// machine can be driven from socketpair tests without an epoll loop.
int innbbsd_passive_open(const char *address, in_port_t port);
void innbbsd_passive_close_all(void);
int innbbsd_passive_add(int fd, const char *ip);
void innbbsd_passive_read(int fd);
void innbbsd_passive_write(int fd);
int innbbsd_passive_wants_write(int fd);
int innbbsd_passive_alive(int fd);
void innbbsd_passive_tick(time_t now);
void innbbsd_passive_set_db(MYSQL *db);
int innbbsd_passive_run(void);

// Active round hook called by the passive event loop every tick (step 5).
void innbbsd_tick(void);

// Shared article ingestion for the passive path and the active pull. Returns
// one of the INNBBSD_INGEST_* codes; it never formats a protocol reply.
enum innbbsd_ingest_t
{
	INNBBSD_INGEST_OK = 0,
	INNBBSD_INGEST_STORAGE = -1,
	INNBBSD_INGEST_NOGROUP = -2,
	INNBBSD_INGEST_SELF = -3,
	INNBBSD_INGEST_EMPTY = -4,
	INNBBSD_INGEST_CHARSET = -5,
	INNBBSD_INGEST_NOCANCEL = -6,
	INNBBSD_INGEST_TOOLONG = -7,
};
int innbbsd_ingest(MYSQL *db, const char *peer_ip, const char *peer_server,
				   const char *article, size_t len, const char *fallback_msgid);
int innbbsd_log_has_msg_id(MYSQL *db, const char *server, const char *msg_id);

// Test/driver seams: a connected socket factory and a database handle. The
// daemon leaves both NULL and the module opens its own.
typedef int (*innbbsd_connect_fn)(const char *host, unsigned int port, void *ctx);
void innbbsd_set_connect(innbbsd_connect_fn fn, void *ctx);
void innbbsd_set_db(MYSQL *db);

// Ordered shutdown: the passive side says 421 to live peers, then closes them,
// its listener and its own database handle; the active side closes its handle.
void innbbsd_passive_shutdown(void);
void innbbsd_shutdown(void);

#endif
