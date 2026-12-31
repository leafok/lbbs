/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * innbbsd_passive
 *   - NNTP passive listener (7777): per-connection state machine, access
 *     gating and IHAVE ingestion, driven by a level-triggered event loop
 *
 * Copyright (C) 2003-2008, 2026-2027  Ling YE <leaflet@leafok.com>
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "article_store.h"
#include "bbs.h"
#include "common.h"
#include "database.h"
#include "init.h"
#include "innbbsd.h"
#include "log.h"
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#ifdef HAVE_SYS_EPOLL_H
#include <sys/epoll.h>
#else
#include <poll.h>
#endif

enum peer_state_t
{
	P_FREE = 0,
	P_CMD,
	P_BODY,
	P_CLOSING,
};

typedef struct
{
	int fd;
	enum peer_state_t state;
	int close_after_flush;
	char ip[INNBBSD_IP_BUF_LEN];
	char server[INNBBSD_SERVER_BUF_LEN];
	int access_ihave;
	int body_takethis;
	int body_denied;
	char msg_id[INNBBSD_MSG_ID_BUF_LEN];
	time_t last_active;
	char *in;
	size_t in_len;
	size_t in_cap;
	char *out;
	size_t out_len;
	size_t out_off;
	size_t out_cap;
} PEER;

static PEER peers[INNBBSD_MAX_PEER_CONNECTIONS];
static MYSQL *passive_db = NULL;
static int passive_db_injected = 0;
static int listener_fd = -1;

static PEER *find_peer(int fd)
{
	for (int i = 0; i < INNBBSD_MAX_PEER_CONNECTIONS; i++)
	{
		if (peers[i].state != P_FREE && peers[i].fd == fd)
		{
			return &peers[i];
		}
	}

	return NULL;
}

static PEER *alloc_peer(void)
{
	for (int i = 0; i < INNBBSD_MAX_PEER_CONNECTIONS; i++)
	{
		if (peers[i].state == P_FREE)
		{
			return &peers[i];
		}
	}

	return NULL;
}

static void reset_peer(PEER *p)
{
	if (p->fd >= 0)
	{
		close(p->fd);
	}
	free(p->in);
	free(p->out);
	memset(p, 0, sizeof(*p));
	p->fd = -1;
}

void innbbsd_passive_set_db(MYSQL *db)
{
	passive_db = db;
	passive_db_injected = (db != NULL);
}

static MYSQL *ensure_db(void)
{
	if (passive_db != NULL && mysql_ping(passive_db) == 0)
	{
		return passive_db;
	}
	if (passive_db != NULL)
	{
		db_stmt_forget(passive_db);
		mysql_close(passive_db);
		passive_db = NULL;
	}

	passive_db = db_open();
	if (passive_db == NULL)
	{
		log_error("passive: db_open() error");
		return NULL;
	}
	passive_db_injected = 0;

	return passive_db;
}

static int queue_out(PEER *p, const char *data, size_t len)
{
	size_t need;

	if (len == 0)
	{
		return 0;
	}
	if (p->out_len + len > INNBBSD_OUT_LEN_MAX)
	{
		log_error("passive: response buffer overflow");
		return -1;
	}

	need = p->out_len + len;
	if (need > p->out_cap)
	{
		size_t cap = (p->out_cap == 0 ? 1024 : p->out_cap);
		char *buf;

		while (cap < need)
		{
			cap *= 2;
		}
		buf = realloc(p->out, cap);
		if (buf == NULL)
		{
			log_error("passive: realloc() error: OOM");
			return -1;
		}
		p->out = buf;
		p->out_cap = cap;
	}

	memcpy(p->out + p->out_len, data, len);
	p->out_len += len;

	return 0;
}

static int queue_str(PEER *p, const char *s)
{
	return queue_out(p, s, strlen(s));
}

static int set_msg_id(PEER *p, const char *arg)
{
	size_t n;

	if (arg == NULL || arg[0] != '<')
	{
		return -1;
	}
	n = strlen(arg);
	if (n < 3 || arg[n - 1] != '>' || n >= sizeof(p->msg_id))
	{
		return -1;
	}
	memcpy(p->msg_id, arg, n + 1);

	return 0;
}

// Streaming replies carry the offered Message-ID back on the status line.
static void queue_msgid_reply(PEER *p, const char *code, const char *reason)
{
	char buf[INNBBSD_REPLY_BUF_LEN];
	int n;

	if (reason != NULL && reason[0] != '\0')
	{
		n = snprintf(buf, sizeof(buf), "%s %s %s\r\n", code, p->msg_id, reason);
	}
	else
	{
		n = snprintf(buf, sizeof(buf), "%s %s\r\n", code, p->msg_id);
	}
	if (n > 0 && (size_t)n < sizeof(buf))
	{
		queue_out(p, buf, (size_t)n);
	}
	else
	{
		n = snprintf(buf, sizeof(buf), "%s\r\n", code);
		if (n > 0 && (size_t)n < sizeof(buf))
		{
			queue_out(p, buf, (size_t)n);
		}
	}
}

static void consume_input(PEER *p, size_t n)
{
	if (n >= p->in_len)
	{
		p->in_len = 0;
		return;
	}
	memmove(p->in, p->in + n, p->in_len - n);
	p->in_len -= n;
}

static void close_peer(PEER *p)
{
	reset_peer(p);
}

void innbbsd_passive_write(int fd)
{
	PEER *p = find_peer(fd);

	if (p == NULL)
	{
		return;
	}

	while (p->out_off < p->out_len)
	{
		ssize_t n = send(fd, p->out + p->out_off, p->out_len - p->out_off, MSG_NOSIGNAL);
		if (n > 0)
		{
			p->out_off += (size_t)n;
			continue;
		}
		if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK))
		{
			return;
		}
		if (n < 0 && errno == EINTR)
		{
			continue;
		}

		close_peer(p);
		return;
	}

	p->out_off = 0;
	p->out_len = 0;

	if (p->close_after_flush)
	{
		close_peer(p);
	}
}

int innbbsd_passive_wants_write(int fd)
{
	PEER *p = find_peer(fd);

	return (p != NULL && p->out_len > p->out_off);
}

int innbbsd_passive_alive(int fd)
{
	return find_peer(fd) != NULL;
}

static int handle_article(PEER *p, const char *block, size_t blen)
{
	MYSQL *db;
	int r;

	if (p->body_takethis && p->body_denied)
	{
		queue_msgid_reply(p, "439", "Transfer permission denied");
		return -1;
	}

	db = ensure_db();
	if (db == NULL)
	{
		if (p->body_takethis)
		{
			queue_msgid_reply(p, "439", "Storage failure");
		}
		else
		{
			queue_str(p, "436 Storage failure\r\n");
		}
		return -1;
	}

	r = innbbsd_ingest(db, p->ip, p->server, block, blen, p->msg_id);

	switch (r)
	{
	case INNBBSD_INGEST_OK:
		if (p->body_takethis)
		{
			queue_msgid_reply(p, "239", "Article transferred ok");
		}
		else
		{
			queue_str(p, "235 Article transferred ok\r\n");
		}
		return 0;
	case INNBBSD_INGEST_NOGROUP:
		if (p->body_takethis)
		{
			queue_msgid_reply(p, "439", "Not in a allowed newsgroup");
		}
		else
		{
			queue_str(p, "435 Not in a allowed newsgroup\r\n");
		}
		break;
	case INNBBSD_INGEST_SELF:
		if (p->body_takethis)
		{
			queue_msgid_reply(p, "439", "I already have it");
		}
		else
		{
			queue_str(p, "437 I already have it\r\n");
		}
		break;
	case INNBBSD_INGEST_EMPTY:
		if (p->body_takethis)
		{
			queue_msgid_reply(p, "439", "Empty article");
		}
		else
		{
			queue_str(p, "437 Empty article\r\n");
		}
		break;
	case INNBBSD_INGEST_CHARSET:
		if (p->body_takethis)
		{
			queue_msgid_reply(p, "439", "Unsupported charset");
		}
		else
		{
			queue_str(p, "436 Unsupported charset\r\n");
		}
		break;
	case INNBBSD_INGEST_NOCANCEL:
		if (p->body_takethis)
		{
			queue_msgid_reply(p, "439", "Message-ID not found");
		}
		else
		{
			queue_str(p, "437 Message-ID not found\r\n");
		}
		break;
	case INNBBSD_INGEST_TOOLONG:
		if (p->body_takethis)
		{
			queue_msgid_reply(p, "439", "Message-ID too long");
		}
		else
		{
			queue_str(p, "437 Message-ID too long\r\n");
		}
		break;
	default:
		if (p->body_takethis)
		{
			queue_msgid_reply(p, "439", "Storage failure");
		}
		else
		{
			queue_str(p, "436 Storage failure\r\n");
		}
		break;
	}

	return -1;
}

static void handle_line(PEER *p, char *line, size_t len)
{
	char *cmd = line;
	char *arg = NULL;

	(void)len;

	for (char *q = line; *q != '\0'; q++)
	{
		if (*q == ' ')
		{
			*q = '\0';
			arg = q + 1;
			while (*arg == ' ')
			{
				arg++;
			}
			break;
		}
	}

	if (strcasecmp(cmd, "MODE") == 0)
	{
		if (arg == NULL)
		{
			queue_str(p, "501 reader\r\n");
			return;
		}
		if (strcasecmp(arg, "READER") == 0)
		{
			queue_str(p, "200 innbbsd ready <posting ok>.\r\n");
		}
		else if (strcasecmp(arg, "STREAM") == 0)
		{
			queue_str(p, "203 StreamOK.\r\n");
		}
		else
		{
			queue_str(p, "501 reader\r\n");
		}
		return;
	}

	if (strcasecmp(cmd, "LIST") == 0)
	{
		static const char list_sql[] = "SELECT newsgroup, `in` FROM innd_conf ORDER BY newsgroup";
		MYSQL *db = ensure_db();
		MYSQL_STMT *stmt;
		MYSQL_BIND result[2];
		char group[INNBBSD_NEWSGROUP_BUF_LEN];
		char line[INNBBSD_LIST_LINE_BUF_LEN];
		unsigned long group_len = 0;
		db_stmt_null_t is_null[2] = {false, false};
		int in_flag = 0;

		if (db == NULL)
		{
			queue_str(p, "500 What?\r\n");
			return;
		}
		queue_str(p, "215 Newsgroups(newsgroup last first p)\r\n");
		stmt = db_stmt_get(db, list_sql);
		if (stmt != NULL && db_stmt_execute(stmt, "passive: LIST query error") == 0)
		{
			db_stmt_bind_result_text(&result[0], group, sizeof(group), &group_len, &is_null[0]);
			db_stmt_bind_result_int(&result[1], &in_flag, &is_null[1]);
			if (mysql_stmt_bind_result(stmt, result) == 0 && mysql_stmt_store_result(stmt) == 0)
			{
				while (mysql_stmt_fetch(stmt) == 0)
				{
					if (!is_null[0])
					{
						group[sizeof(group) - 1] = '\0';
						snprintf(line, sizeof(line), "%s 0 1 %c\r\n",
								 group, (!is_null[1] && in_flag != 0) ? 'y' : 'n');
						queue_str(p, line);
					}
				}
			}
			mysql_stmt_free_result(stmt);
		}
		queue_str(p, ".\r\n");
		return;
	}

	if (strcasecmp(cmd, "CHECK") == 0)
	{
		MYSQL *db;
		int has;

		if (set_msg_id(p, arg) != 0)
		{
			queue_str(p, "501 Message-ID\r\n");
			return;
		}
		if (!p->access_ihave)
		{
			queue_str(p, "480 Transfer permission denied\r\n");
			return;
		}
		db = ensure_db();
		if (db == NULL)
		{
			queue_msgid_reply(p, "431", "Try again later");
			return;
		}
		has = innbbsd_log_has_msg_id(db, p->server, p->msg_id);
		if (has < 0)
		{
			queue_msgid_reply(p, "431", "Try again later");
		}
		else if (has)
		{
			queue_msgid_reply(p, "438", NULL);
		}
		else
		{
			queue_msgid_reply(p, "238", NULL);
		}
		return;
	}

	if (strcasecmp(cmd, "IHAVE") == 0)
	{
		if (set_msg_id(p, arg) != 0)
		{
			queue_str(p, "501 Message-ID\r\n");
			return;
		}
		if (!p->access_ihave)
		{
			queue_str(p, "480 Transfer permission denied\r\n");
			return;
		}
		queue_str(p, "335 OK, send article to be transferred.\r\n");
		p->body_takethis = 0;
		p->body_denied = 0;
		p->state = P_BODY;
		p->in_len = 0;
		return;
	}

	if (strcasecmp(cmd, "TAKETHIS") == 0)
	{
		if (set_msg_id(p, arg) != 0)
		{
			queue_str(p, "501 Message-ID\r\n");
			return;
		}
		p->body_takethis = 1;
		p->body_denied = (!p->access_ihave);
		p->state = P_BODY;
		// Streaming clients follow the command with the article without
		// waiting for a reply; keep any bytes already buffered after the line.
		return;
	}

	if (strcasecmp(cmd, "QUIT") == 0)
	{
		queue_str(p, "205 .\r\n");
		p->close_after_flush = 1;
		p->state = P_CLOSING;
		return;
	}

	queue_str(p, "500 What?\r\n");
}

static void process_input(PEER *p)
{
	for (;;)
	{
		if (p->state == P_CMD)
		{
			size_t line_len;
			int r;

			r = nntp_find_line(p->in, p->in_len, (size_t)INNBBSD_CMD_LINE_MAX, &line_len);
			if (r == NNTP_LINE_TOO_LONG)
			{
				queue_str(p, "500 Line too long\r\n");
				p->close_after_flush = 1;
				p->state = P_CLOSING;
				return;
			}
			if (r != NNTP_LINE_OK)
			{
				return;
			}

			char line[INNBBSD_CMD_LINE_MAX + 1];
			memcpy(line, p->in, line_len);
			line[line_len] = '\0';
			consume_input(p, line_len + 2);
			handle_line(p, line, line_len);
			if (p->state == P_CLOSING)
			{
				return;
			}
			continue;
		}

		if (p->state == P_BODY)
		{
			size_t block_len = 0;
			size_t used = 0;
			int r = nntp_find_block_end(p->in, p->in_len, 0, &block_len, &used);

			if (r == 1)
			{
				if (block_len > (size_t)INND_max_article)
				{
					if (p->body_takethis)
					{
						queue_msgid_reply(p, "439", "Article too large");
					}
					else
					{
						queue_str(p, "436 Article too large\r\n");
					}
					p->close_after_flush = 1;
					p->state = P_CLOSING;
					return;
				}
				handle_article(p, p->in, block_len);
				consume_input(p, used);
				p->state = P_CMD;
				p->body_takethis = 0;
				p->body_denied = 0;
				if (p->state == P_CLOSING)
				{
					return;
				}
				continue;
			}
			if (p->in_len > (size_t)INND_max_article)
			{
				if (p->body_takethis)
				{
					queue_msgid_reply(p, "439", "Article too large");
				}
				else
				{
					queue_str(p, "436 Article too large\r\n");
				}
				p->close_after_flush = 1;
				p->state = P_CLOSING;
				return;
			}
			return;
		}

		return;
	}
}

void innbbsd_passive_read(int fd)
{
	PEER *p = find_peer(fd);
	char buf[INNBBSD_READ_BUF_LEN];

	if (p == NULL)
	{
		return;
	}

	for (;;)
	{
		ssize_t n = recv(fd, buf, sizeof(buf), 0);

		if (n == 0)
		{
			close_peer(p);
			return;
		}
		if (n < 0)
		{
			if (errno == EAGAIN || errno == EWOULDBLOCK)
			{
				break;
			}
			if (errno == EINTR)
			{
				continue;
			}
			close_peer(p);
			return;
		}

		p->last_active = time(NULL);

		size_t need = p->in_len + (size_t)n;
		if (need > p->in_cap)
		{
			size_t cap = (p->in_cap == 0 ? 8192 : p->in_cap);
			char *nbuf;

			while (cap < need)
			{
				cap *= 2;
			}
			nbuf = realloc(p->in, cap);
			if (nbuf == NULL)
			{
				log_error("passive: realloc() error: OOM");
				close_peer(p);
				return;
			}
			p->in = nbuf;
			p->in_cap = cap;
		}
		memcpy(p->in + p->in_len, buf, (size_t)n);
		p->in_len += (size_t)n;

		process_input(p);
		if (p->state == P_CLOSING)
		{
			innbbsd_passive_write(fd);
			return;
		}
	}
}

int innbbsd_passive_add(int fd, const char *ip)
{
	static const char access_sql[] =
		"SELECT server, ihave FROM innd_access WHERE ip = ? AND enable = 1 LIMIT 1";
	PEER *p = alloc_peer();
	MYSQL *db;
	MYSQL_STMT *stmt;
	MYSQL_BIND params[1];
	MYSQL_BIND result[2];
	char server_val[INNBBSD_SERVER_BUF_LEN] = "";
	unsigned long server_len = 0;
	db_stmt_null_t is_null[2] = {false, false};
	int ihave_val = 0;
	int fetch_rc;
	int flags;

	if (p == NULL)
	{
		log_error("passive: no free peer slot");
		return -2;
	}

	flags = fcntl(fd, F_GETFL, 0);
	if (flags == -1 || fcntl(fd, F_SETFL, flags | O_NONBLOCK) == -1)
	{
		log_error("passive: fcntl(O_NONBLOCK) error: %d", errno);
		return -1;
	}

	memset(p, 0, sizeof(*p));
	p->fd = fd;
	p->state = P_CMD;
	p->last_active = time(NULL);
	strncpy(p->ip, ip, sizeof(p->ip) - 1);

	db = ensure_db();
	if (db == NULL)
	{
		queue_str(p, "502 Service unavailable.\r\n");
		p->close_after_flush = 1;
		p->state = P_CLOSING;
		return 0;
	}

	stmt = db_stmt_get(db, access_sql);
	if (stmt == NULL)
	{
		queue_str(p, "502 Load access failed.\r\n");
		p->close_after_flush = 1;
		p->state = P_CLOSING;
		return 0;
	}
	db_stmt_bind_text(&params[0], ip, (unsigned long)strlen(ip));
	if (mysql_stmt_bind_param(stmt, params) != 0 ||
		db_stmt_execute(stmt, "passive: load access error") != 0)
	{
		queue_str(p, "502 Load access failed.\r\n");
		p->close_after_flush = 1;
		p->state = P_CLOSING;
		return 0;
	}
	db_stmt_bind_result_text(&result[0], server_val, sizeof(server_val), &server_len, &is_null[0]);
	db_stmt_bind_result_int(&result[1], &ihave_val, &is_null[1]);
	if (mysql_stmt_bind_result(stmt, result) != 0 || mysql_stmt_store_result(stmt) != 0)
	{
		log_error("passive: access result error: %s", mysql_stmt_error(stmt));
		mysql_stmt_free_result(stmt);
		queue_str(p, "502 Load access failed.\r\n");
		p->close_after_flush = 1;
		p->state = P_CLOSING;
		return 0;
	}
	fetch_rc = mysql_stmt_fetch(stmt);
	if (fetch_rc == MYSQL_NO_DATA)
	{
		mysql_stmt_free_result(stmt);
		queue_str(p, "502 You are not in my access file.\r\n");
		p->close_after_flush = 1;
		p->state = P_CLOSING;
		return 0;
	}
	if (fetch_rc != 0)
	{
		log_error("passive: access fetch error: %s", mysql_stmt_error(stmt));
		mysql_stmt_free_result(stmt);
		queue_str(p, "502 Load access failed.\r\n");
		p->close_after_flush = 1;
		p->state = P_CLOSING;
		return 0;
	}
	if (!is_null[0])
	{
		server_val[sizeof(server_val) - 1] = '\0';
		snprintf(p->server, sizeof(p->server), "%s", server_val);
	}
	p->access_ihave = (!is_null[1] && ihave_val != 0);
	mysql_stmt_free_result(stmt);

	queue_str(p, "200 innbbsd ready.\r\n");

	return 0;
}

int innbbsd_passive_open(const char *address, in_port_t port)
{
	struct sockaddr_in sin;
	int on = 1;
	int flags;

	if (port == 0)
	{
		return 1;
	}

	listener_fd = socket(AF_INET, SOCK_STREAM, 0);
	if (listener_fd < 0)
	{
		log_error("passive: socket() error: %d", errno);
		return -1;
	}
	setsockopt(listener_fd, SOL_SOCKET, SO_REUSEADDR, &on, sizeof(on));

	memset(&sin, 0, sizeof(sin));
	sin.sin_family = AF_INET;
	sin.sin_port = htons(port);
	if (inet_pton(AF_INET, address, &sin.sin_addr) != 1)
	{
		sin.sin_addr.s_addr = htonl(INADDR_ANY);
	}

	if (bind(listener_fd, (struct sockaddr *)&sin, sizeof(sin)) != 0)
	{
		log_error("passive: bind(%s:%u) error: %d", address, (unsigned int)port, errno);
		close(listener_fd);
		listener_fd = -1;
		return -1;
	}
	if (listen(listener_fd, 5) != 0)
	{
		log_error("passive: listen() error: %d", errno);
		close(listener_fd);
		listener_fd = -1;
		return -1;
	}

	flags = fcntl(listener_fd, F_GETFL, 0);
	if (flags == -1 || fcntl(listener_fd, F_SETFL, flags | O_NONBLOCK) == -1)
	{
		log_error("passive: fcntl(O_NONBLOCK) error: %d", errno);
		close(listener_fd);
		listener_fd = -1;
		return -1;
	}

	return 0;
}

void innbbsd_passive_tick(time_t now)
{
	for (int i = 0; i < INNBBSD_MAX_PEER_CONNECTIONS; i++)
	{
		PEER *p = &peers[i];

		if (p->state == P_FREE)
		{
			continue;
		}
		if (now - p->last_active > INND_peer_idle)
		{
			log_common("passive: closing idle peer %s", p->ip);
			close_peer(p);
		}
	}
}

void innbbsd_passive_shutdown(void)
{
	for (int i = 0; i < INNBBSD_MAX_PEER_CONNECTIONS; i++)
	{
		if (peers[i].state != P_FREE)
		{
			queue_str(&peers[i], "421 innbbsd shutting down\r\n");
			innbbsd_passive_write(peers[i].fd);
			if (peers[i].state != P_FREE)
			{
				close_peer(&peers[i]);
			}
		}
	}

	innbbsd_passive_close_all();

	if (passive_db != NULL && !passive_db_injected)
	{
		db_stmt_forget(passive_db);
		mysql_close(passive_db);
	}
	passive_db = NULL;
	passive_db_injected = 0;
}

void innbbsd_passive_close_all(void)
{
	for (int i = 0; i < INNBBSD_MAX_PEER_CONNECTIONS; i++)
	{
		if (peers[i].state != P_FREE)
		{
			reset_peer(&peers[i]);
		}
	}

	if (listener_fd >= 0)
	{
		close(listener_fd);
		listener_fd = -1;
	}
}

static void accept_new(void)
{
	for (;;)
	{
		struct sockaddr_in sin;
		socklen_t sin_len = sizeof(sin);
		char ip[INET_ADDRSTRLEN];
		int fd = accept(listener_fd, (struct sockaddr *)&sin, &sin_len);

		if (fd < 0)
		{
			if (errno == EAGAIN || errno == EWOULDBLOCK)
			{
				return;
			}
			if (errno == EINTR)
			{
				continue;
			}
			log_error("passive: accept() error: %d", errno);
			return;
		}

		if (inet_ntop(AF_INET, &sin.sin_addr, ip, sizeof(ip)) == NULL)
		{
			strcpy(ip, "0.0.0.0");
		}

		if (innbbsd_passive_add(fd, ip) != 0)
		{
			close(fd);
		}
	}
}

int innbbsd_passive_run(void)
{
	time_t tm_tick = time(NULL);

#ifdef HAVE_SYS_EPOLL_H
	int epfd = epoll_create1(0);
	struct epoll_event ev;
	struct epoll_event events[INNBBSD_MAX_PEER_CONNECTIONS + 1];

	if (epfd < 0)
	{
		log_error("passive: epoll_create1() error: %d", errno);
		return -1;
	}

	if (listener_fd >= 0)
	{
		ev.events = EPOLLIN;
		ev.data.fd = listener_fd;
		epoll_ctl(epfd, EPOLL_CTL_ADD, listener_fd, &ev);
	}
#else
	struct pollfd pfds[INNBBSD_MAX_PEER_CONNECTIONS + 1];
#endif

	while (!SYS_server_exit)
	{
		int nfds;

#ifdef HAVE_SYS_EPOLL_H
		for (int i = 0; i < INNBBSD_MAX_PEER_CONNECTIONS; i++)
		{
			PEER *p = &peers[i];

			if (p->state == P_FREE)
			{
				continue;
			}
			ev.events = EPOLLIN;
			if (innbbsd_passive_wants_write(p->fd))
			{
				ev.events |= EPOLLOUT;
			}
			ev.data.fd = p->fd;
			if (epoll_ctl(epfd, EPOLL_CTL_MOD, p->fd, &ev) != 0 &&
				errno == ENOENT)
			{
				epoll_ctl(epfd, EPOLL_CTL_ADD, p->fd, &ev);
			}
		}

		nfds = epoll_wait(epfd, events, INNBBSD_MAX_PEER_CONNECTIONS + 1, 100);
		if (nfds < 0)
		{
			if (errno == EINTR)
			{
				nfds = 0;
			}
			else
			{
				log_error("passive: epoll_wait() error: %d", errno);
				break;
			}
		}

		for (int i = 0; i < nfds; i++)
		{
			int fd = events[i].data.fd;

			if (fd == listener_fd)
			{
				accept_new();
				continue;
			}
			if (events[i].events & (EPOLLERR | EPOLLHUP))
			{
				PEER *p = find_peer(fd);
				if (p != NULL)
				{
					close_peer(p);
				}
				continue;
			}
			if (events[i].events & EPOLLOUT)
			{
				innbbsd_passive_write(fd);
			}
			if (events[i].events & EPOLLIN)
			{
				innbbsd_passive_read(fd);
			}
		}
#else
		int n = 0;

		if (listener_fd >= 0)
		{
			pfds[n].fd = listener_fd;
			pfds[n].events = POLLIN;
			pfds[n].revents = 0;
			n++;
		}
		for (int i = 0; i < INNBBSD_MAX_PEER_CONNECTIONS; i++)
		{
			if (peers[i].state != P_FREE)
			{
				pfds[n].fd = peers[i].fd;
				pfds[n].events = POLLIN | (innbbsd_passive_wants_write(peers[i].fd) ? POLLOUT : 0);
				pfds[n].revents = 0;
				n++;
			}
		}

		nfds = poll(pfds, (nfds_t)n, 100);
		if (nfds < 0 && errno != EINTR)
		{
			log_error("passive: poll() error: %d", errno);
			break;
		}
		for (int i = 0; i < n && nfds > 0; i++)
		{
			if (pfds[i].revents == 0)
			{
				continue;
			}
			if (pfds[i].fd == listener_fd)
			{
				accept_new();
			}
			else if (pfds[i].revents & (POLLERR | POLLHUP))
			{
				PEER *p = find_peer(pfds[i].fd);
				if (p != NULL)
				{
					close_peer(p);
				}
			}
			else
			{
				if (pfds[i].revents & POLLOUT)
				{
					innbbsd_passive_write(pfds[i].fd);
				}
				if (pfds[i].revents & POLLIN)
				{
					innbbsd_passive_read(pfds[i].fd);
				}
			}
		}
#endif

		time_t now = time(NULL);
		if (now != tm_tick)
		{
			tm_tick = now;
			innbbsd_passive_tick(now);
			innbbsd_tick();
		}

		if (SYS_conf_reload)
		{
			in_port_t old_port = INND_port;
			char old_address[INNBBSD_ADDRESS_BUF_LEN];

			SYS_conf_reload = 0;
			strncpy(old_address, BBS_address, sizeof(old_address) - 1);
			old_address[sizeof(old_address) - 1] = '\0';
			log_common("Reloading configuration");
			if (load_conf(CONF_BBSD) < 0)
			{
				log_error("load_conf(%s) error", CONF_BBSD);
			}
			else
			{
				log_common("Configuration reloaded (innd_access and innd_conf are read per use)");
				if (INND_port != old_port || strcmp(BBS_address, old_address) != 0)
				{
					log_error("innd_port/bbs_address changed (%u/%s -> %u/%s): restart required",
							  (unsigned int)old_port, old_address,
							  (unsigned int)INND_port, BBS_address);
				}
			}
		}
	}

#ifdef HAVE_SYS_EPOLL_H
	close(epfd);
#endif
	// Say 421 to live peers before closing them; main's later shutdown call is
	// idempotent and only has the database handle left to release.
	innbbsd_passive_shutdown();

	return 0;
}
