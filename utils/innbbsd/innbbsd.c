/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * innbbsd
 *   - active round: register op-log events, send the pending outbound queue
 *     to the upstream server, keep the watermark and retry budget
 *
 * Copyright (C) 2003-2008, 2026-2027  Ling YE <leaflet@leafok.com>
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "bbs.h"
#include "common.h"
#include "database.h"
#include "innbbsd.h"
#include "lml.h"
#include "log.h"
#include "str_process.h"
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

typedef struct
{
	int32_t id;
	char msg_id[INNBBSD_MSG_ID_BUF_LEN];
	char server[INNBBSD_SERVER_BUF_LEN];
	char newsgroup[INNBBSD_NEWSGROUP_BUF_LEN];
	int32_t aid;
	int32_t sid;
	int32_t cid;
	int32_t tid;
	int attempts;
	int is_cancel;
} PENDING;

static MYSQL *active_db = NULL;
static int active_db_injected = 0;
static innbbsd_connect_fn connect_hook = NULL;
static void *connect_ctx = NULL;
static int watermark_checked = 0;

static MYSQL *ensure_db(void)
{
	if (active_db != NULL && mysql_ping(active_db) == 0)
	{
		return active_db;
	}
	if (active_db != NULL)
	{
		db_stmt_forget(active_db);
		mysql_close(active_db);
		active_db = NULL;
	}

	active_db = db_open();
	if (active_db == NULL)
	{
		log_error("outbound: db_open() error");
		return NULL;
	}
	active_db_injected = 0;

	return active_db;
}

void innbbsd_set_db(MYSQL *db)
{
	active_db = db;
	active_db_injected = (db != NULL);
}

void innbbsd_shutdown(void)
{
	if (active_db != NULL && !active_db_injected)
	{
		db_stmt_forget(active_db);
		mysql_close(active_db);
	}
	active_db = NULL;
	active_db_injected = 0;
}

void innbbsd_set_connect(innbbsd_connect_fn fn, void *ctx)
{
	connect_hook = fn;
	connect_ctx = ctx;
}

static int default_connect(const char *host, unsigned int port, void *ctx)
{
	struct sockaddr_in sin;
	struct pollfd pfd;
	struct timeval tv;
	int fd;
	int flags;
	int err = 0;
	socklen_t err_len = sizeof(err);

	(void)ctx;

	fd = socket(AF_INET, SOCK_STREAM, 0);
	if (fd < 0)
	{
		log_error("outbound: socket() error: %d", errno);
		return -1;
	}

	tv.tv_sec = INND_timeout;
	tv.tv_usec = 0;
	setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
	setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));

	memset(&sin, 0, sizeof(sin));
	sin.sin_family = AF_INET;
	sin.sin_port = htons((uint16_t)port);
	if (inet_pton(AF_INET, host, &sin.sin_addr) != 1)
	{
		log_error("outbound: bad news_server [%s]", host);
		close(fd);
		return -1;
	}

	flags = fcntl(fd, F_GETFL, 0);
	if (flags == -1 || fcntl(fd, F_SETFL, flags | O_NONBLOCK) == -1)
	{
		close(fd);
		return -1;
	}

	if (connect(fd, (struct sockaddr *)&sin, sizeof(sin)) != 0 && errno != EINPROGRESS)
	{
		close(fd);
		return -1;
	}

	pfd.fd = fd;
	pfd.events = POLLOUT;
	pfd.revents = 0;
	if (poll(&pfd, 1, (int)(INND_timeout * 1000)) <= 0)
	{
		log_error("outbound: connect(%s:%u) timeout", host, port);
		close(fd);
		return -1;
	}
	if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &err_len) != 0 || err != 0)
	{
		log_error("outbound: connect(%s:%u) error: %d", host, port, err);
		close(fd);
		return -1;
	}

	if (fcntl(fd, F_SETFL, flags) == -1)
	{
		close(fd);
		return -1;
	}

	return fd;
}

static int active_connect(const char *host, unsigned int port)
{
	if (connect_hook != NULL)
	{
		return connect_hook(host, port, connect_ctx);
	}

	return default_connect(host, port, NULL);
}

static int send_all(int fd, const char *data, size_t len)
{
	size_t off = 0;

	while (off < len)
	{
		ssize_t n = send(fd, data + off, len - off, MSG_NOSIGNAL);

		if (n > 0)
		{
			off += (size_t)n;
			continue;
		}
		if (n < 0 && errno == EINTR)
		{
			continue;
		}
		return -1;
	}

	return 0;
}

static int read_line(int fd, char *buf, size_t cap)
{
	size_t n = 0;

	while (n + 1 < cap)
	{
		char c;
		ssize_t r = recv(fd, &c, 1, 0);

		if (r == 0)
		{
			return -1;
		}
		if (r < 0)
		{
			if (errno == EINTR)
			{
				continue;
			}
			return -1;
		}
		buf[n++] = c;
		if (c == '\n')
		{
			break;
		}
	}

	buf[n] = '\0';
	return 0;
}

static int read_code(int fd)
{
	char line[INNBBSD_HEAD_LINE_MAX + 2];

	if (read_line(fd, line, sizeof(line)) != 0)
	{
		return -1;
	}
	return nntp_parse_code(line, strlen(line));
}

static int expect_code(int fd, int expected)
{
	return (read_code(fd) == expected ? 0 : -1);
}

static void sanitize_header(char *s)
{
	for (; *s != '\0'; s++)
	{
		if (*s == '\r' || *s == '\n')
		{
			*s = ' ';
		}
	}
}

static int query_yes(MYSQL *db, const char *sql)
{
	MYSQL_RES *rs;
	int found;

	if (mysql_query(db, sql) != 0)
	{
		return -1;
	}
	rs = mysql_store_result(db);
	if (rs == NULL)
	{
		return -1;
	}
	found = (mysql_num_rows(rs) > 0);
	mysql_free_result(rs);

	return found;
}

static void exec_sql(MYSQL *db, const char *sql)
{
	if (mysql_query(db, sql) != 0)
	{
		log_error("outbound: SQL error: %s [%s]", mysql_error(db), sql);
	}
}

static long state_get_watermark(MYSQL *db)
{
	static const char select_sql[] = "SELECT last_op_mid FROM innd_state WHERE ID = 1";
	static const char insert_sql[] = "INSERT IGNORE INTO innd_state (ID, last_op_mid) VALUES (1, 0)";
	MYSQL_STMT *stmt;
	MYSQL_BIND result[1];
	long long last_val = 0;
	db_stmt_null_t is_null = false;
	long last = 0;

	if (query_yes(db, "SELECT 1 FROM innd_state WHERE ID = 1") != 1)
	{
		exec_sql(db, insert_sql);
	}

	stmt = db_stmt_get(db, select_sql);
	if (stmt == NULL || db_stmt_execute(stmt, "outbound: state watermark query error") != 0)
	{
		return 0;
	}
	db_stmt_bind_result_llong(&result[0], &last_val, &is_null);
	if (mysql_stmt_bind_result(stmt, result) == 0 && mysql_stmt_store_result(stmt) == 0)
	{
		if (mysql_stmt_fetch(stmt) == 0 && !is_null)
		{
			last = (long)last_val;
		}
		mysql_stmt_free_result(stmt);
	}

	return last;
}

static void state_set_watermark(MYSQL *db, long mid)
{
	static const char sql[] = "UPDATE innd_state SET last_op_mid = ? WHERE ID = 1";
	MYSQL_STMT *stmt = db_stmt_get(db, sql);
	MYSQL_BIND params[1];
	long long mid_val = (long long)mid;

	if (stmt != NULL)
	{
		db_stmt_bind_llong(&params[0], &mid_val);
		if (mysql_stmt_bind_param(stmt, params) != 0)
		{
			log_error("outbound: state watermark bind error: %s", mysql_stmt_error(stmt));
			return;
		}
		(void)db_stmt_execute(stmt, "outbound: state watermark update error");
	}
}

static void check_watermark_hole(MYSQL *db, long *last)
{
	MYSQL_RES *rs;
	MYSQL_ROW row;
	long first = 0;

	if (watermark_checked)
	{
		return;
	}
	watermark_checked = 1;

	if (mysql_query(db, "SELECT MIN(MID) FROM bbs_article_op") != 0 ||
		(rs = mysql_store_result(db)) == NULL)
	{
		return;
	}
	if ((row = mysql_fetch_row(rs)) != NULL && row[0] != NULL)
	{
		first = atol(row[0]);
	}
	mysql_free_result(rs);

	if (first > 0 && *last > 0 && *last + 1 < first)
	{
		log_error("outbound: op-log prefix cleaned (%ld < %ld); jumping the watermark",
				  *last, first);
		*last = first - 1;
		state_set_watermark(db, *last);
	}
}

typedef struct
{
	char server[INNBBSD_SERVER_BUF_LEN];
	char ip[INNBBSD_HOST_BUF_LEN];
	unsigned int port;
	int use_post;
	int use_ihave;
} PEER_CONF;

// Loads the outbound peers from innd_access. With no peer rows at all, the
// scalar news_server/news_port/innd_out_mode act as one synthetic peer whose
// server name is empty, keeping single-upstream configurations working.
static int load_peers(MYSQL *db, PEER_CONF *out, int max)
{
	MYSQL_RES *rs;
	MYSQL_ROW row;
	int n = 0;

	if (mysql_query(db,
					"SELECT server, ip, port, use_post, use_ihave FROM innd_access "
					"WHERE enable = 1 AND (use_post = 1 OR use_ihave = 1) ORDER BY ID") == 0 &&
		(rs = mysql_store_result(db)) != NULL)
	{
		while ((row = mysql_fetch_row(rs)) != NULL && n < max)
		{
			memset(&out[n], 0, sizeof(out[n]));
			if (row[0] != NULL)
			{
				snprintf(out[n].server, sizeof(out[n].server), "%s", row[0]);
			}
			if (row[1] != NULL)
			{
				snprintf(out[n].ip, sizeof(out[n].ip), "%s", row[1]);
			}
			out[n].port = (row[2] != NULL ? (unsigned int)atoi(row[2]) : 0);
			out[n].use_post = (row[3] != NULL && atoi(row[3]) != 0);
			out[n].use_ihave = (row[4] != NULL && atoi(row[4]) != 0);
			n++;
		}
		mysql_free_result(rs);
	}

	if (n == 0 && NEWS_server[0] != '\0')
	{
		memset(&out[0], 0, sizeof(out[0]));
		snprintf(out[0].ip, sizeof(out[0].ip), "%s", NEWS_server);
		out[0].port = (unsigned int)NEWS_port;
		out[0].use_post = 1;
		out[0].use_ihave = (INND_out_mode == INND_out_mode_ihave);
		n = 1;
	}

	for (int i = 0; i < n; i++)
	{
		if (out[i].port == 0)
		{
			out[i].port = (unsigned int)NEWS_port;
		}
	}

	return n;
}

static int find_peer(MYSQL *db, const char *server, PEER_CONF *out)
{
	static const char sql[] =
		"SELECT server, ip, port, use_post, use_ihave FROM innd_access "
		"WHERE server = ? AND enable = 1 AND (use_post = 1 OR use_ihave = 1) LIMIT 1";
	MYSQL_STMT *stmt = db_stmt_get(db, sql);
	MYSQL_BIND params[1];
	MYSQL_BIND result[5];
	char server_val[INNBBSD_SERVER_BUF_LEN] = "";
	char ip_val[INNBBSD_HOST_BUF_LEN] = "";
	unsigned long lengths[5] = {0};
	db_stmt_null_t is_null[5] = {false};
	int port_val = 0;
	int use_post_val = 0;
	int use_ihave_val = 0;

	if (stmt != NULL)
	{
		db_stmt_bind_text(&params[0], server, (unsigned long)strlen(server));
		if (mysql_stmt_bind_param(stmt, params) == 0 &&
			db_stmt_execute(stmt, "outbound: peer query error") == 0)
		{
			db_stmt_bind_result_text(&result[0], server_val, sizeof(server_val),
									 &lengths[0], &is_null[0]);
			db_stmt_bind_result_text(&result[1], ip_val, sizeof(ip_val),
									 &lengths[1], &is_null[1]);
			db_stmt_bind_result_int(&result[2], &port_val, &is_null[2]);
			db_stmt_bind_result_int(&result[3], &use_post_val, &is_null[3]);
			db_stmt_bind_result_int(&result[4], &use_ihave_val, &is_null[4]);
			if (mysql_stmt_bind_result(stmt, result) == 0 && mysql_stmt_store_result(stmt) == 0)
			{
				if (mysql_stmt_fetch(stmt) == 0)
				{
					memset(out, 0, sizeof(*out));
					if (!is_null[0])
					{
						server_val[sizeof(server_val) - 1] = '\0';
						snprintf(out->server, sizeof(out->server), "%s", server_val);
					}
					if (!is_null[1])
					{
						ip_val[sizeof(ip_val) - 1] = '\0';
						snprintf(out->ip, sizeof(out->ip), "%s", ip_val);
					}
					out->port = (!is_null[2] && port_val > 0 ? (unsigned int)port_val : 0);
					out->use_post = (!is_null[3] && use_post_val != 0);
					out->use_ihave = (!is_null[4] && use_ihave_val != 0);
					if (out->port == 0)
					{
						out->port = (unsigned int)NEWS_port;
					}
					mysql_stmt_free_result(stmt);
					return 1;
				}
				mysql_stmt_free_result(stmt);
			}
		}
	}

	if (server[0] == '\0' && NEWS_server[0] != '\0')
	{
		memset(out, 0, sizeof(*out));
		snprintf(out->ip, sizeof(out->ip), "%s", NEWS_server);
		out->port = (unsigned int)NEWS_port;
		out->use_post = 1;
		out->use_ihave = (INND_out_mode == INND_out_mode_ihave);
		return 1;
	}

	return 0;
}

static void register_events(MYSQL *db, long *last)
{
	static const char log_insert_sql[] =
		"INSERT INTO innd_log (msg_id, SID, server, AID, dir, code, attempts, dt) "
		"VALUES (?, ?, ?, ?, 'O', 0, 0, NOW()) "
		"ON DUPLICATE KEY UPDATE AID = VALUES(AID)";
	static const char max_self_sql[] =
		"SELECT MAX(MID) FROM bbs_article_op WHERE MID > ? "
		"AND type IN ('A','D','X') AND UID = ?";
	static const char scan_sql[] =
		"SELECT MID, AID, type FROM bbs_article_op WHERE MID > ? "
		"AND type IN ('A','D','X') AND UID <> ? ORDER BY MID LIMIT ?";
	static const char bbs_sql[] =
		"SELECT SID, UID, visible, CID FROM bbs WHERE AID = ?";
	static const char conf_sql[] =
		"SELECT server FROM innd_conf WHERE SID = ? AND `out` = 1";
	static const char sid_sql[] =
		"SELECT SID FROM bbs WHERE AID = ?";
	static const char sent_sql[] =
		"SELECT DISTINCT server FROM innd_log WHERE AID = ? AND dir = 'O' "
		"AND msg_id NOT LIKE '<cancel.%'";
	MYSQL_STMT *stmt;
	MYSQL_BIND params[3];
	long self_floor = 0;
	int batch_count = 0;

	// Record the newest self-op before the filtered scan so watermarks can still advance
	// over a quiet tail that contains only inbound bridge operations.
	stmt = db_stmt_get(db, max_self_sql);
	if (stmt != NULL)
	{
		long long last_val = (long long)*last;
		long long max_val = 0;
		int uid_val = INND_uid;
		db_stmt_null_t is_null = false;

		db_stmt_bind_llong(&params[0], &last_val);
		db_stmt_bind_int(&params[1], &uid_val);
		if (mysql_stmt_bind_param(stmt, params) == 0 &&
			db_stmt_execute(stmt, "outbound: self-op max error") == 0)
		{
			MYSQL_BIND result[1];

			db_stmt_bind_result_llong(&result[0], &max_val, &is_null);
			if (mysql_stmt_bind_result(stmt, result) == 0 && mysql_stmt_store_result(stmt) == 0)
			{
				if (mysql_stmt_fetch(stmt) == 0 && !is_null)
				{
					self_floor = (long)max_val;
				}
				mysql_stmt_free_result(stmt);
			}
		}
	}

	stmt = db_stmt_get(db, scan_sql);
	if (stmt != NULL)
	{
		long long last_val = (long long)*last;
		int uid_val = INND_uid;
		int limit_val = INNBBSD_SCAN_BATCH;
		MYSQL_BIND result[3];
		long long mid_val = 0;
		long long aid_val = 0;
		char type_val[2] = "";
		unsigned long lengths[3] = {0, 0, 0};
		db_stmt_null_t is_null[3] = {false, false, false};

		db_stmt_bind_llong(&params[0], &last_val);
		db_stmt_bind_int(&params[1], &uid_val);
		db_stmt_bind_int(&params[2], &limit_val);
		if (mysql_stmt_bind_param(stmt, params) == 0 &&
			db_stmt_execute(stmt, "outbound: op-log scan error") == 0)
		{
			db_stmt_bind_result_llong(&result[0], &mid_val, &is_null[0]);
			db_stmt_bind_result_llong(&result[1], &aid_val, &is_null[1]);
			db_stmt_bind_result_text(&result[2], type_val, sizeof(type_val), &lengths[2], &is_null[2]);
			if (mysql_stmt_bind_result(stmt, result) == 0 && mysql_stmt_store_result(stmt) == 0)
			{
				while (mysql_stmt_fetch(stmt) == 0)
				{
					batch_count++;
					long mid = (!is_null[0] ? (long)mid_val : 0);
					long aid = (!is_null[1] ? (long)aid_val : 0);
					char type = (!is_null[2] && type_val[0] != '\0' ? type_val[0] : '?');

					if (mid == 0 || aid == 0)
					{
						if (mid > *last)
						{
							*last = mid;
						}
						continue;
					}

					if (type == 'A')
					{
						MYSQL_STMT *bbs_stmt = db_stmt_get(db, bbs_sql);

						if (bbs_stmt != NULL)
						{
							MYSQL_BIND bbs_params[1];
							MYSQL_BIND bbs_result[4];
							int param_aid = (int)aid;
							int sid_val = 0;
							int uid_val = 0;
							int visible_val = 0;
							int cid_val = 0;
							db_stmt_null_t bbs_null[4] = {false, false, false, false};

							db_stmt_bind_int(&bbs_params[0], &param_aid);
							if (mysql_stmt_bind_param(bbs_stmt, bbs_params) == 0 &&
								db_stmt_execute(bbs_stmt, "outbound: bbs lookup error") == 0)
							{
								db_stmt_bind_result_int(&bbs_result[0], &sid_val, &bbs_null[0]);
								db_stmt_bind_result_int(&bbs_result[1], &uid_val, &bbs_null[1]);
								db_stmt_bind_result_int(&bbs_result[2], &visible_val, &bbs_null[2]);
								db_stmt_bind_result_int(&bbs_result[3], &cid_val, &bbs_null[3]);
								if (mysql_stmt_bind_result(bbs_stmt, bbs_result) == 0 &&
									mysql_stmt_store_result(bbs_stmt) == 0)
								{
									if (mysql_stmt_fetch(bbs_stmt) == 0 &&
										!bbs_null[0] && !bbs_null[3] &&
										(bbs_null[2] || visible_val != 0) &&
										(bbs_null[1] || uid_val != INND_uid))
									{
										char msg_id[INNBBSD_MSG_ID_BUF_LEN];
										MYSQL_STMT *conf_stmt = db_stmt_get(db, conf_sql);

										snprintf(msg_id, sizeof(msg_id), "<%ld.%d@%s>",
												 aid, cid_val, BBS_server);
										if (conf_stmt != NULL)
										{
											MYSQL_BIND conf_params[1];
											MYSQL_BIND conf_result[1];
											int conf_sid = sid_val;
											char server_buf[INNBBSD_SERVER_BUF_LEN] = "";
											unsigned long server_len = 0;
											db_stmt_null_t server_null = false;

											db_stmt_bind_int(&conf_params[0], &conf_sid);
											if (mysql_stmt_bind_param(conf_stmt, conf_params) == 0 &&
												db_stmt_execute(conf_stmt, "outbound: conf lookup error") == 0)
											{
												db_stmt_bind_result_text(&conf_result[0], server_buf,
																		 sizeof(server_buf), &server_len,
																		 &server_null);
												if (mysql_stmt_bind_result(conf_stmt, conf_result) == 0 &&
													mysql_stmt_store_result(conf_stmt) == 0)
												{
													while (mysql_stmt_fetch(conf_stmt) == 0)
													{
														if (!server_null)
														{
															MYSQL_STMT *ins_stmt = db_stmt_get(db, log_insert_sql);
															MYSQL_BIND ins_params[4];
															int sid_param = sid_val;
															int aid_param = (int)aid;

															if (ins_stmt == NULL)
															{
																continue;
															}
															db_stmt_bind_text(&ins_params[0], msg_id,
																			  (unsigned long)strlen(msg_id));
															db_stmt_bind_int(&ins_params[1], &sid_param);
															db_stmt_bind_text(&ins_params[2], server_buf,
																			  server_len);
															db_stmt_bind_int(&ins_params[3], &aid_param);
															if (mysql_stmt_bind_param(ins_stmt, ins_params) != 0)
															{
																log_error("outbound: log insert bind error: %s",
																		  mysql_stmt_error(ins_stmt));
																continue;
															}
															(void)db_stmt_execute(ins_stmt,
																				  "outbound: log insert error");
														}
													}
													mysql_stmt_free_result(conf_stmt);
												}
											}
										}
									}
									mysql_stmt_free_result(bbs_stmt);
								}
							}
						}
					}
					else if (type == 'D' || type == 'X')
					{
						MYSQL_STMT *sid_stmt = db_stmt_get(db, sid_sql);
						long sid = 0;

						if (sid_stmt != NULL)
						{
							MYSQL_BIND sid_params[1];
							MYSQL_BIND sid_result[1];
							int param_aid = (int)aid;
							int sid_val = 0;
							db_stmt_null_t sid_null = false;

							db_stmt_bind_int(&sid_params[0], &param_aid);
							if (mysql_stmt_bind_param(sid_stmt, sid_params) == 0 &&
								db_stmt_execute(sid_stmt, "outbound: cancel sid lookup error") == 0)
							{
								db_stmt_bind_result_int(&sid_result[0], &sid_val, &sid_null);
								if (mysql_stmt_bind_result(sid_stmt, sid_result) == 0 &&
									mysql_stmt_store_result(sid_stmt) == 0)
								{
									if (mysql_stmt_fetch(sid_stmt) == 0 && !sid_null)
									{
										sid = (long)sid_val;
									}
									mysql_stmt_free_result(sid_stmt);
								}
							}
						}

						// Only cancel what this bridge actually sent, once per upstream
						MYSQL_STMT *sent_stmt = db_stmt_get(db, sent_sql);
						if (sent_stmt != NULL)
						{
							MYSQL_BIND sent_params[1];
							MYSQL_BIND sent_result[1];
							int param_aid = (int)aid;
							char server_buf[INNBBSD_SERVER_BUF_LEN] = "";
							unsigned long server_len = 0;
							db_stmt_null_t server_null = false;

							db_stmt_bind_int(&sent_params[0], &param_aid);
							if (mysql_stmt_bind_param(sent_stmt, sent_params) == 0 &&
								db_stmt_execute(sent_stmt, "outbound: cancel servers lookup error") == 0)
							{
								db_stmt_bind_result_text(&sent_result[0], server_buf,
														 sizeof(server_buf), &server_len,
														 &server_null);
								if (mysql_stmt_bind_result(sent_stmt, sent_result) == 0 &&
									mysql_stmt_store_result(sent_stmt) == 0)
								{
									while (mysql_stmt_fetch(sent_stmt) == 0)
									{
										char msg_id[INNBBSD_MSG_ID_BUF_LEN];
										int sid_val = (int)sid;
										int aid_val2 = (int)aid;
										MYSQL_STMT *ins_stmt;
										MYSQL_BIND ins_params[4];

										ins_stmt = db_stmt_get(db, log_insert_sql);
										if (ins_stmt == NULL)
										{
											continue;
										}
										snprintf(msg_id, sizeof(msg_id), "<cancel.%ld@%s>",
												 aid, BBS_server);
										db_stmt_bind_text(&ins_params[0], msg_id,
														  (unsigned long)strlen(msg_id));
										db_stmt_bind_int(&ins_params[1], &sid_val);
										db_stmt_bind_text(&ins_params[2], server_buf,
														  server_null ? 0 : server_len);
										db_stmt_bind_int(&ins_params[3], &aid_val2);
										if (mysql_stmt_bind_param(ins_stmt, ins_params) != 0)
										{
											log_error("outbound: cancel log insert bind error: %s",
													  mysql_stmt_error(ins_stmt));
											continue;
										}
										(void)db_stmt_execute(ins_stmt,
															  "outbound: cancel log insert error");
									}
									mysql_stmt_free_result(sent_stmt);
								}
							}
						}
					}

					if (mid > *last)
					{
						*last = mid;
						state_set_watermark(db, *last);
					}
				}
				mysql_stmt_free_result(stmt);
			}
		}
	}

	if (batch_count < INNBBSD_SCAN_BATCH && self_floor > *last)
	{
		*last = self_floor;
		state_set_watermark(db, *last);
	}

	exec_sql(db, "UPDATE innd_state SET last_run_dt = NOW() WHERE ID = 1");
}

static int fetch_pending(MYSQL *db, PENDING *out, int max)
{
	static const char sql[] =
		"SELECT l.ID, l.msg_id, l.server, l.SID, l.AID, l.attempts, b.CID, b.TID, "
		"(SELECT newsgroup FROM innd_conf WHERE SID = l.SID AND server = l.server "
		" AND `out` = 1 LIMIT 1) AS ng "
		"FROM innd_log l LEFT JOIN bbs b ON b.AID = l.AID "
		"WHERE l.dir = 'O' AND l.code <> 240 AND l.attempts < ? "
		"HAVING ng IS NOT NULL AND ng <> '' "
		"ORDER BY l.ID LIMIT ?";
	MYSQL_STMT *stmt = db_stmt_get(db, sql);
	MYSQL_BIND params[2];
	MYSQL_BIND result[9];
	int retry_max = INNBBSD_RETRY_MAX;
	int limit_val = max;
	int id_val = 0;
	int sid_val = 0;
	int aid_val = 0;
	int attempts_val = 0;
	int cid_val = 0;
	int tid_val = 0;
	char msg_id[INNBBSD_MSG_ID_BUF_LEN] = "";
	char server[INNBBSD_SERVER_BUF_LEN] = "";
	char newsgroup[INNBBSD_NEWSGROUP_BUF_LEN] = "";
	unsigned long lengths[9] = {0};
	db_stmt_null_t is_null[9] = {false};
	int fetch_rc;
	int n = 0;

	if (stmt == NULL)
	{
		return 0;
	}
	db_stmt_bind_int(&params[0], &retry_max);
	db_stmt_bind_int(&params[1], &limit_val);
	if (mysql_stmt_bind_param(stmt, params) != 0 ||
		db_stmt_execute(stmt, "outbound: pending query error") != 0)
	{
		return 0;
	}
	db_stmt_bind_result_int(&result[0], &id_val, &is_null[0]);
	db_stmt_bind_result_text(&result[1], msg_id, sizeof(msg_id), &lengths[1], &is_null[1]);
	db_stmt_bind_result_text(&result[2], server, sizeof(server), &lengths[2], &is_null[2]);
	db_stmt_bind_result_int(&result[3], &sid_val, &is_null[3]);
	db_stmt_bind_result_int(&result[4], &aid_val, &is_null[4]);
	db_stmt_bind_result_int(&result[5], &attempts_val, &is_null[5]);
	db_stmt_bind_result_int(&result[6], &cid_val, &is_null[6]);
	db_stmt_bind_result_int(&result[7], &tid_val, &is_null[7]);
	db_stmt_bind_result_text(&result[8], newsgroup, sizeof(newsgroup), &lengths[8], &is_null[8]);
	if (mysql_stmt_bind_result(stmt, result) != 0 || mysql_stmt_store_result(stmt) != 0)
	{
		log_error("outbound: pending result error: %s", mysql_stmt_error(stmt));
		return 0;
	}

	while ((fetch_rc = mysql_stmt_fetch(stmt)) == 0 && n < max)
	{
		memset(&out[n], 0, sizeof(out[n]));
		out[n].id = (int32_t)id_val;
		if (!is_null[1])
		{
			msg_id[sizeof(msg_id) - 1] = '\0';
			snprintf(out[n].msg_id, sizeof(out[n].msg_id), "%s", msg_id);
		}
		if (!is_null[2])
		{
			server[sizeof(server) - 1] = '\0';
			snprintf(out[n].server, sizeof(out[n].server), "%s", server);
		}
		out[n].sid = (!is_null[3] ? sid_val : 0);
		out[n].aid = (!is_null[4] ? (int32_t)aid_val : 0);
		out[n].attempts = (!is_null[5] ? attempts_val : 0);
		out[n].cid = (!is_null[6] ? cid_val : 0);
		out[n].tid = (!is_null[7] ? tid_val : 0);
		if (!is_null[8])
		{
			newsgroup[sizeof(newsgroup) - 1] = '\0';
			snprintf(out[n].newsgroup, sizeof(out[n].newsgroup), "%s", newsgroup);
		}
		out[n].is_cancel = (strncmp(out[n].msg_id, "<cancel.", 8) == 0);
		if (out[n].id != 0 && out[n].newsgroup[0] != '\0')
		{
			n++;
		}
	}
	if (fetch_rc != 0 && fetch_rc != MYSQL_NO_DATA)
	{
		log_error("outbound: pending fetch error: %s", mysql_stmt_error(stmt));
	}
	mysql_stmt_free_result(stmt);

	return n;
}

static int lookup_original_msgid(MYSQL *db, int32_t aid, char *out, size_t cap)
{
	static const char sql[] =
		"SELECT msg_id FROM innd_log WHERE AID = ? AND dir = 'O' "
		"AND msg_id NOT LIKE '<cancel.%' LIMIT 1";
	MYSQL_STMT *stmt = db_stmt_get(db, sql);
	MYSQL_BIND params[1];
	MYSQL_BIND result[1];
	char msg_id[INNBBSD_MSG_ID_BUF_LEN] = "";
	unsigned long length = 0;
	db_stmt_null_t is_null = false;
	int aid_val = (int)aid;
	int found = 0;

	if (stmt == NULL)
	{
		return 0;
	}
	db_stmt_bind_int(&params[0], &aid_val);
	if (mysql_stmt_bind_param(stmt, params) != 0 ||
		db_stmt_execute(stmt, "outbound: original msg_id query error") != 0)
	{
		return 0;
	}
	db_stmt_bind_result_text(&result[0], msg_id, sizeof(msg_id), &length, &is_null);
	if (mysql_stmt_bind_result(stmt, result) == 0 && mysql_stmt_store_result(stmt) == 0)
	{
		if (mysql_stmt_fetch(stmt) == 0 && !is_null)
		{
			msg_id[sizeof(msg_id) - 1] = '\0';
			snprintf(out, cap, "%s", msg_id);
			found = 1;
		}
		mysql_stmt_free_result(stmt);
	}

	return found;
}

static void mask_last_two_octets(const char *ip, char *out, size_t cap)
{
	const char *p1 = strchr(ip, '.');
	const char *p2 = (p1 != NULL ? strchr(p1 + 1, '.') : NULL);

	if (p2 == NULL)
	{
		// Same as the old bridge for anything that is not dotted-quad IPv4.
		snprintf(out, cap, "%s", ip);
		return;
	}
	snprintf(out, cap, "%.*s.*", (int)(p2 - ip), ip);
}

static char *build_message(MYSQL *db, const PENDING *p, size_t *out_len)
{
	static const char content_sql[] =
		"SELECT b.title, b.username, b.nickname, UNIX_TIMESTAMP(b.sub_dt), c.content, b.sub_ip "
		"FROM bbs b LEFT JOIN bbs_content c ON c.CID = b.CID WHERE b.AID = ?";
	MYSQL_STMT *stmt;
	MYSQL_BIND params[1];
	MYSQL_BIND result[6];
	char *content_buf = NULL;
	char *content = NULL;
	char *rendered = NULL;
	char *stuffed = NULL;
	char *msg = NULL;
	char head[INNBBSD_HEADER_BUF_LEN];
	char title[INNBBSD_TITLE_BUF_LEN] = "";
	char username[INNBBSD_FROM_USER_BUF_LEN] = "";
	char nickname[INNBBSD_FROM_USER_BUF_LEN] = "";
	char date[INNBBSD_DATE_BUF_LEN] = "";
	char refs[INNBBSD_REFS_BUF_LEN] = "";
	char sub_ip[INNBBSD_IP_BUF_LEN] = "";
	char masked_ip[INNBBSD_IP_BUF_LEN] = "";
	unsigned long lengths[6] = {0};
	db_stmt_null_t is_null[6] = {false};
	size_t rendered_len;
	size_t stuffed_len;
	size_t head_len;
	size_t body_len;
	long sub_epoch = 0;
	long long sub_epoch_val = 0;
	int aid_val = (int)p->aid;
	int fetch_rc;
	int hl;

	if (p->is_cancel)
	{
		char orig[INNBBSD_MSG_ID_BUF_LEN];
		time_t t = time(NULL);
		struct tm tmv;

		if (!lookup_original_msgid(db, p->aid, orig, sizeof(orig)))
		{
			return NULL; // original not sent yet: retry later
		}
		sanitize_header(orig);
		if (gmtime_r(&t, &tmv) != NULL)
		{
			strftime(date, sizeof(date), "%a, %d %b %Y %H:%M:%S +0000", &tmv);
		}

		hl = snprintf(head, sizeof(head),
					  "Path: %s!%s\r\n"
					  "From: %s@%s (%s)\r\n"
					  "Newsgroups: %s\r\n"
					  "Subject: cmsg cancel %s\r\n"
					  "Control: cancel %s\r\n"
					  "Date: %s\r\n"
					  "Message-ID: %s\r\n"
					  "Organization: %s\r\n"
					  "\r\n"
					  "cancel %s\r\n"
					  ".\r\n",
					  BBS_id, BBS_server, BBS_id, BBS_server, BBS_name,
					  p->newsgroup, orig, orig, date, p->msg_id, BBS_name, orig);
		(void)hl;
		msg = strdup(head);
		if (msg != NULL)
		{
			*out_len = strlen(msg);
		}
		return msg;
	}

	content_buf = malloc(ARTICLE_CONTENT_MAX_LEN);
	if (content_buf == NULL)
	{
		return NULL;
	}
	stmt = db_stmt_get(db, content_sql);
	if (stmt == NULL)
	{
		free(content_buf);
		return NULL;
	}
	db_stmt_bind_int(&params[0], &aid_val);
	if (mysql_stmt_bind_param(stmt, params) != 0 ||
		db_stmt_execute(stmt, "outbound: article content query error") != 0)
	{
		free(content_buf);
		return NULL;
	}
	db_stmt_bind_result_text(&result[0], title, sizeof(title), &lengths[0], &is_null[0]);
	db_stmt_bind_result_text(&result[1], username, sizeof(username), &lengths[1], &is_null[1]);
	db_stmt_bind_result_text(&result[2], nickname, sizeof(nickname), &lengths[2], &is_null[2]);
	db_stmt_bind_result_llong(&result[3], &sub_epoch_val, &is_null[3]);
	db_stmt_bind_result_text(&result[4], content_buf, (unsigned long)ARTICLE_CONTENT_MAX_LEN,
							 &lengths[4], &is_null[4]);
	db_stmt_bind_result_text(&result[5], sub_ip, sizeof(sub_ip), &lengths[5], &is_null[5]);
	if (mysql_stmt_bind_result(stmt, result) != 0 || mysql_stmt_store_result(stmt) != 0)
	{
		log_error("outbound: article content result error: %s", mysql_stmt_error(stmt));
		free(content_buf);
		return NULL;
	}
	fetch_rc = mysql_stmt_fetch(stmt);
	mysql_stmt_free_result(stmt);
	if (fetch_rc != 0)
	{
		free(content_buf);
		return NULL;
	}
	if (!is_null[0])
	{
		title[lengths[0] < sizeof(title) ? lengths[0] : sizeof(title) - 1] = '\0';
	}
	if (!is_null[1])
	{
		username[lengths[1] < sizeof(username) ? lengths[1] : sizeof(username) - 1] = '\0';
	}
	if (!is_null[2])
	{
		nickname[lengths[2] < sizeof(nickname) ? lengths[2] : sizeof(nickname) - 1] = '\0';
	}
	if (!is_null[3])
	{
		sub_epoch = (long)sub_epoch_val;
	}
	if (!is_null[4])
	{
		unsigned long clen = (lengths[4] < ARTICLE_CONTENT_MAX_LEN ? lengths[4] : ARTICLE_CONTENT_MAX_LEN - 1);

		content_buf[clen] = '\0';
		content = strdup(content_buf);
	}
	if (!is_null[5])
	{
		sub_ip[lengths[5] < sizeof(sub_ip) ? lengths[5] : sizeof(sub_ip) - 1] = '\0';
	}
	free(content_buf);

	sanitize_header(title);
	sanitize_header(username);
	sanitize_header(nickname);

	if (sub_epoch > 0)
	{
		time_t t = (time_t)sub_epoch;
		struct tm tmv;

		if (gmtime_r(&t, &tmv) != NULL)
		{
			strftime(date, sizeof(date), "%a, %d %b %Y %H:%M:%S +0000", &tmv);
		}
	}
	if (date[0] == '\0')
	{
		strcpy(date, "Thu, 01 Jan 1970 00:00:00 +0000");
	}

	if (p->tid != 0)
	{
		lookup_original_msgid(db, p->tid, refs, sizeof(refs));
	}

	rendered = malloc(ARTICLE_CONTENT_MAX_LEN);
	stuffed = malloc(ARTICLE_CONTENT_MAX_LEN * 2 + 1);
	if (rendered == NULL || stuffed == NULL)
	{
		free(content);
		free(rendered);
		free(stuffed);
		return NULL;
	}

	if (content == NULL)
	{
		rendered[0] = '\0';
		rendered_len = 0;
	}
	else
	{
		int rr = lml_render(content, rendered, ARTICLE_CONTENT_MAX_LEN, 0, 0);

		if (rr < 0)
		{
			free(content);
			free(rendered);
			free(stuffed);
			return NULL;
		}
		rendered_len = (size_t)rr;
		rendered[rendered_len] = '\0';
		str_filter(rendered, 1);
		rendered_len = strlen(rendered);
	}

	// Source signature, as the 1.6.0 bridge appended it (IP masked to two octets)
	{
		char *with_sig;
		int sl;

		mask_last_two_octets(sub_ip, masked_ip, sizeof(masked_ip));

		with_sig = malloc(rendered_len + 1024);
		if (with_sig == NULL)
		{
			free(content);
			free(rendered);
			free(stuffed);
			return NULL;
		}
		memcpy(with_sig, rendered, rendered_len);
		sl = snprintf(with_sig + rendered_len, 1024, "\r\n--\r\n※ 来源:．%s %s [FROM: %s]",
					  BBS_name, BBS_server, masked_ip);
		if (sl < 0 || sl >= 1024)
		{
			sl = 1023;
		}
		rendered_len += (size_t)sl;
		free(rendered);
		rendered = with_sig;
	}

	stuffed_len = nntp_stuff_body(rendered, rendered_len, stuffed, ARTICLE_CONTENT_MAX_LEN * 2 + 1);
	if (stuffed_len == (size_t)-1)
	{
		free(content);
		free(rendered);
		free(stuffed);
		return NULL;
	}

	if (refs[0] != '\0')
	{
		hl = snprintf(head, sizeof(head),
					  "Path: %s!%s\r\n"
					  "From: %s@%s (%s)\r\n"
					  "Newsgroups: %s\r\n"
					  "Subject: %s\r\n"
					  "Date: %s\r\n"
					  "Message-ID: %s\r\n"
					  "Organization: %s\r\n"
					  "References: %s\r\n"
					  "Mime-Version: 1.0\r\n"
					  "Content-Type: text/plain; charset=\"utf-8\"\r\n"
					  "Content-Transfer-Encoding: 8bit\r\n"
					  "X-Filename: %d/%d\r\n"
					  "\r\n",
					  BBS_id, BBS_server, username, BBS_server, nickname,
					  p->newsgroup, title, date, p->msg_id, BBS_name, refs,
					  p->sid, p->aid);
	}
	else
	{
		hl = snprintf(head, sizeof(head),
					  "Path: %s!%s\r\n"
					  "From: %s@%s (%s)\r\n"
					  "Newsgroups: %s\r\n"
					  "Subject: %s\r\n"
					  "Date: %s\r\n"
					  "Message-ID: %s\r\n"
					  "Organization: %s\r\n"
					  "Mime-Version: 1.0\r\n"
					  "Content-Type: text/plain; charset=\"utf-8\"\r\n"
					  "Content-Transfer-Encoding: 8bit\r\n"
					  "X-Filename: %d/%d\r\n"
					  "\r\n",
					  BBS_id, BBS_server, username, BBS_server, nickname,
					  p->newsgroup, title, date, p->msg_id, BBS_name,
					  p->sid, p->aid);
	}
	(void)hl;
	head_len = strlen(head);

	body_len = head_len + stuffed_len + 6;
	msg = malloc(body_len);
	if (msg == NULL)
	{
		free(content);
		free(rendered);
		free(stuffed);
		return NULL;
	}
	memcpy(msg, head, head_len);
	memcpy(msg + head_len, stuffed, stuffed_len);
	body_len = head_len + stuffed_len;
	if (stuffed_len >= 2 && stuffed[stuffed_len - 2] == '\r' && stuffed[stuffed_len - 1] == '\n')
	{
		memcpy(msg + body_len, ".\r\n", 4);
		body_len += 4;
	}
	else
	{
		memcpy(msg + body_len, "\r\n.\r\n", 6);
		body_len += 6;
	}

	free(content);
	free(rendered);
	free(stuffed);
	*out_len = body_len;

	return msg;
}

static char *read_block(int fd, size_t *out_len)
{
	size_t cap = ARTICLE_CONTENT_MAX_LEN;
	size_t n = 0;
	char *buf = malloc(cap);

	if (buf == NULL)
	{
		return NULL;
	}

	for (;;)
	{
		char line[INNBBSD_HEAD_LINE_MAX + 2];
		const char *src;
		size_t l;

		if (read_line(fd, line, sizeof(line)) != 0)
		{
			free(buf);
			return NULL;
		}
		if (strcmp(line, ".\r\n") == 0)
		{
			break;
		}
		src = (line[0] == '.' ? line + 1 : line);
		l = strlen(src);
		if (n + l > cap)
		{
			free(buf);
			return NULL;
		}
		memcpy(buf + n, src, l);
		n += l;
	}

	*out_len = n;
	return buf;
}

static void pull_advance(MYSQL *db, long conf_id, long n)
{
	static const char sql[] =
		"UPDATE innd_conf SET last_in_art_id = ?, last_in_dt = NOW() WHERE ID = ?";
	MYSQL_STMT *stmt = db_stmt_get(db, sql);
	MYSQL_BIND params[2];
	long long art_val = (long long)n;
	long long id_val = (long long)conf_id;

	if (stmt == NULL)
	{
		return;
	}
	db_stmt_bind_llong(&params[0], &art_val);
	db_stmt_bind_llong(&params[1], &id_val);
	if (mysql_stmt_bind_param(stmt, params) != 0)
	{
		log_error("outbound: pull watermark bind error: %s", mysql_stmt_error(stmt));
		return;
	}
	(void)db_stmt_execute(stmt, "outbound: pull watermark update error");
}

// Walks one group's new range on an open reader session. With cancel_scan set,
// only Control: cancel articles are fetched (BODY) and ingested; everything
// else is skipped but still advances the watermark, as get_cancel() did.
static int pull_set(MYSQL *db, int fd, MYSQL_RES *rs, time_t round_start, int cancel_scan,
					const char *peer_ip, const char *peer_server)
{
	MYSQL_ROW row;

	while ((row = mysql_fetch_row(rs)) != NULL)
	{
		long conf_id = (row[0] != NULL ? atol(row[0]) : 0);
		long last = (row[3] != NULL ? atol(row[3]) : 0);
		char cmd[INNBBSD_CMD_BUF_LEN];
		char line[INNBBSD_HEAD_LINE_MAX + 2];
		long art_begin = 0;
		long art_end = 0;
		long start;
		long end;
		int cl;

		if (conf_id == 0 || row[1] == NULL)
		{
			continue;
		}
		if (time(NULL) - round_start >= INNBBSD_ROUND_BUDGET_SEC)
		{
			return 0;
		}

		cl = snprintf(cmd, sizeof(cmd), "GROUP %s\r\n", row[1]);
		if (cl < 0 || (size_t)cl >= sizeof(cmd) ||
			send_all(fd, cmd, (size_t)cl) != 0 ||
			read_line(fd, line, sizeof(line)) != 0 ||
			nntp_parse_code(line, strlen(line)) != 211)
		{
			log_error("outbound: GROUP %s failed", row[1]);
			continue;
		}
		if (sscanf(line, "211 %*s %ld %ld", &art_begin, &art_end) != 2 ||
			art_end < art_begin || art_end <= last)
		{
			continue;
		}

		start = (last + 1 > art_begin ? last + 1 : art_begin);
		end = start + INNBBSD_PULL_BATCH - 1;
		if (end > art_end)
		{
			end = art_end;
		}

		for (long n = start; n <= end; n++)
		{
			char *head = NULL;
			char *body = NULL;
			char *article = NULL;
			size_t head_len = 0;
			size_t body_len = 0;
			int code;

			if (time(NULL) - round_start >= INNBBSD_ROUND_BUDGET_SEC)
			{
				return 0;
			}

			cl = snprintf(cmd, sizeof(cmd), "HEAD %ld\r\n", n);
			if (send_all(fd, cmd, (size_t)cl) != 0 ||
				read_line(fd, line, sizeof(line)) != 0)
			{
				return -1;
			}
			code = nntp_parse_code(line, strlen(line));
			if (code == 423 || code == 430)
			{
				pull_advance(db, conf_id, n);
				continue;
			}
			if (code != 221 || (head = read_block(fd, &head_len)) == NULL)
			{
				return -1;
			}

			if (cancel_scan)
			{
				char control[INNBBSD_CONTROL_BUF_LEN] = "";

				nntp_header_get(head, head_len, "Control", control, sizeof(control));
				if (strncasecmp(control, "cancel", 6) != 0)
				{
					free(head);
					pull_advance(db, conf_id, n);
					continue;
				}
			}

			cl = snprintf(cmd, sizeof(cmd), "BODY %ld\r\n", n);
			if (send_all(fd, cmd, (size_t)cl) != 0 ||
				read_line(fd, line, sizeof(line)) != 0 ||
				nntp_parse_code(line, strlen(line)) != 222 ||
				(body = read_block(fd, &body_len)) == NULL)
			{
				free(head);
				return -1;
			}

			article = malloc(head_len + 2 + body_len + 1);
			if (article == NULL)
			{
				free(head);
				free(body);
				return -1;
			}
			memcpy(article, head, head_len);
			memcpy(article + head_len, "\r\n", 2);
			memcpy(article + head_len + 2, body, body_len);
			free(head);
			free(body);

			{
				int ing = innbbsd_ingest(db, peer_ip, peer_server, article,
										  head_len + 2 + body_len, NULL);

				free(article);
				if (ing == INNBBSD_INGEST_SELF || ing == INNBBSD_INGEST_NOGROUP)
				{
					// Our own article echoed back, or a crosspost with no local
					// group: skip it the way the 1.6.0 pull advanced anyway.
					pull_advance(db, conf_id, n);
					continue;
				}
				if (ing != INNBBSD_INGEST_OK)
				{
					log_error("outbound: ingest failed for %s #%ld (%d)", row[1], n, ing);
					return -1;
				}
			}

			pull_advance(db, conf_id, n);
		}
	}

	return 0;
}

static void pull_peer(MYSQL *db, const PEER_CONF *peer, time_t round_start)
{
	char server_f[INNBBSD_SQL_SERVER_BUF_LEN];
	char sql[INNBBSD_SQL_BUF_LEN];
	MYSQL_RES *rs;
	int fd;

	fd = active_connect(peer->ip, peer->port);
	if (fd < 0)
	{
		return;
	}

	if (expect_code(fd, 200) != 0 || send_all(fd, "MODE READER\r\n", 13) != 0 ||
		expect_code(fd, 200) != 0)
	{
		close(fd);
		return;
	}

	db_escape_string(db, server_f, sizeof(server_f), peer->server, strlen(peer->server));

	// Full pull for actively fed groups
	snprintf(sql, sizeof(sql),
			 "SELECT ID, newsgroup, SID, last_in_art_id FROM innd_conf "
			 "WHERE `in` = 1 AND passive_mode = 0 AND server = '%s' ORDER BY ID", server_f);
	if (mysql_query(db, sql) == 0 && (rs = mysql_store_result(db)) != NULL)
	{
		pull_set(db, fd, rs, round_start, 0, peer->ip, peer->server);
		mysql_free_result(rs);
	}

	// Cancel sweep for passively fed groups that enrolled in it (get_cancel)
	snprintf(sql, sizeof(sql),
			 "SELECT ID, newsgroup, SID, last_in_art_id FROM innd_conf "
			 "WHERE `in` = 1 AND cancel = 1 AND passive_mode = 1 AND server = '%s' ORDER BY ID",
			 server_f);
	if (mysql_query(db, sql) == 0 && (rs = mysql_store_result(db)) != NULL)
	{
		pull_set(db, fd, rs, round_start, 1, peer->ip, peer->server);
		mysql_free_result(rs);
	}

	close(fd);
}

static void pull_groups(MYSQL *db, time_t round_start)
{
	PEER_CONF peers[INNBBSD_PEER_BATCH];
	int n;

	n = load_peers(db, peers, INNBBSD_PEER_BATCH);
	for (int i = 0; i < n; i++)
	{
		// get() in 1.6.0 only pulled through peers that accepted POST
		if (!peers[i].use_post)
		{
			continue;
		}
		if (time(NULL) - round_start >= INNBBSD_ROUND_BUDGET_SEC)
		{
			break;
		}
		pull_peer(db, &peers[i], round_start);
	}
}

static void record_result(MYSQL *db, const PENDING *p, int ok, int code)
{
	static const char ok_sql[] = "UPDATE innd_log SET code = 240 WHERE ID = ?";
	static const char fail_sql[] =
		"UPDATE innd_log SET attempts = attempts + 1, code = ? WHERE ID = ?";
	MYSQL_STMT *stmt;
	MYSQL_BIND params[2];
	int id_val = (int)p->id;
	int code_val = code;

	if (ok)
	{
		// 240 marks success for both transports; the remote code itself is not
		// kept (POST's 240 and IHAVE's 235 mean the same thing here).
		stmt = db_stmt_get(db, ok_sql);
		if (stmt == NULL)
		{
			return;
		}
		db_stmt_bind_int(&params[0], &id_val);
		if (mysql_stmt_bind_param(stmt, params) != 0)
		{
			log_error("outbound: result bind error: %s", mysql_stmt_error(stmt));
			return;
		}
		(void)db_stmt_execute(stmt, "outbound: result update error");
	}
	else
	{
		stmt = db_stmt_get(db, fail_sql);
		if (stmt == NULL)
		{
			return;
		}
		db_stmt_bind_int(&params[0], &code_val);
		db_stmt_bind_int(&params[1], &id_val);
		if (mysql_stmt_bind_param(stmt, params) != 0)
		{
			log_error("outbound: result bind error: %s", mysql_stmt_error(stmt));
			return;
		}
		(void)db_stmt_execute(stmt, "outbound: result update error");
	}
}

static int send_one(MYSQL *db, const PENDING *p)
{
	char *msg;
	size_t msg_len = 0;
	PEER_CONF peer;
	int fd;
	int rc = 0;
	int final_code;
	int ok;

	if (!find_peer(db, p->server, &peer))
	{
		// No configured upstream publishes this row; leave it for the admin
		return 0;
	}
	if (!peer.use_ihave && !peer.use_post)
	{
		return 0;
	}

	msg = build_message(db, p, &msg_len);
	if (msg == NULL)
	{
		// Not ready (a cancel whose original is still pending, or a vanished
		// article): retry on a later round without spending an attempt.
		return 0;
	}

	fd = active_connect(peer.ip, peer.port);
	if (fd < 0)
	{
		free(msg);
		record_result(db, p, 0, 0);
		return -1;
	}

	if (expect_code(fd, 200) != 0)
	{
		close(fd);
		free(msg);
		record_result(db, p, 0, 0);
		return -1;
	}

	if (peer.use_ihave)
	{
		char cmd[INNBBSD_CMD_BUF_LEN];
		int cl;

		if (send_all(fd, "MODE STREAM\r\n", 13) != 0 || expect_code(fd, 203) != 0)
		{
			close(fd);
			free(msg);
			record_result(db, p, 0, 0);
			return -1;
		}
		cl = snprintf(cmd, sizeof(cmd), "IHAVE %s\r\n", p->msg_id);
		if (cl < 0 || (size_t)cl >= sizeof(cmd) ||
			send_all(fd, cmd, (size_t)cl) != 0 || expect_code(fd, 335) != 0)
		{
			close(fd);
			free(msg);
			record_result(db, p, 0, 0);
			return -1;
		}
		final_code = 235;
	}
	else
	{
		if (send_all(fd, "MODE READER\r\n", 13) != 0 || expect_code(fd, 200) != 0)
		{
			close(fd);
			free(msg);
			record_result(db, p, 0, 0);
			return -1;
		}
		if (send_all(fd, "POST\r\n", 6) != 0 || expect_code(fd, 340) != 0)
		{
			close(fd);
			free(msg);
			record_result(db, p, 0, 0);
			return -1;
		}
		final_code = 240;
	}

	rc = send_all(fd, msg, msg_len);
	{
		int got = (rc == 0 ? read_code(fd) : -1);

		ok = (got == final_code);
		close(fd);
		free(msg);
		record_result(db, p, ok, (ok ? final_code : (got > 0 ? got : 0)));
	}

	return (ok ? 0 : -1);
}

void innbbsd_tick(void)
{
	static time_t last_run = 0;
	time_t now = time(NULL);
	MYSQL *db;
	long last;
	PENDING pending[INNBBSD_OUT_BATCH];
	int count;

	if (INND_port == 0 && NEWS_server[0] == '\0')
	{
		return;
	}

	if (now - last_run < INND_interval)
	{
		return;
	}
	last_run = now;

	db = ensure_db();
	if (db == NULL)
	{
		return;
	}

	last = state_get_watermark(db);
	check_watermark_hole(db, &last);
	register_events(db, &last);

	count = fetch_pending(db, pending, INNBBSD_OUT_BATCH);
	for (int i = 0; i < count; i++)
	{
		if (time(NULL) - now >= INNBBSD_ROUND_BUDGET_SEC)
		{
			log_common("outbound: round budget reached after %d article(s)", i);
			break;
		}
		send_one(db, &pending[i]);
	}

	pull_groups(db, now);
}
