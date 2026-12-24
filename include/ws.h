/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * WebSocket transport (RFC 6455), server side only
 *
 * The BBS still writes and reads one byte stream; this module turns it into binary
 * frames and turns client frames back into keystrokes. Text frames that carry a
 * "resize:<cols>x<rows>" control message are consumed here and reported through
 * ws_take_resize().
 */
#ifndef _WS_H_
#define _WS_H_

#include <stddef.h>
#include <sys/types.h>

// Perform the HTTP upgrade on a connected, blocking socket.
// Returns 0 on success; on failure it writes a minimal HTTP error when it can and returns -1.
// When the peer is the loopback proxy, client_ip receives the visitor address it forwarded
// (X-Real-IP, else the last X-Forwarded-For entry); otherwise it is left empty.
extern int ws_handshake(int fd, char *client_ip, size_t client_ip_len);

// Write one binary frame. Returns the number of payload bytes accepted, which can be
// short when the socket is not writable yet (the caller retries with the rest), or -1.
extern ssize_t ws_write(int fd, const void *buf, size_t len);

// Read client messages. Returns the number of keystroke bytes copied into buf, 0 when no
// complete message is available yet, or -1 when the peer is gone (errno set).
extern ssize_t ws_read(int fd, void *buf, size_t len);

// 1 while a partially delivered message still has bytes waiting
extern int ws_read_pending(void);

// Consume a terminal size requested by the client. Returns 1 and fills rows/cols once.
extern int ws_take_resize(int *rows, int *cols);

// Forget all framing state (a test reusing the process, or a transport restart)
extern void ws_reset(void);

#endif
