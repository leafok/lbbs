/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * test_e2e_bbsd
 *   - end-to-end tester for the running daemon
 *
 * Copyright (C) 2004-2005, 2025-2027  Ling YE <leaflet@leafok.com>
 */

/*
 * This runs a real bbsd from a private install directory against a real database, a telnet
 * client over a socket and a fake remote site for the station hopper. The database tier is
 * gated the same way as the *_db testers: without LBBS_TEST_DB_* the test prints SKIP and exits
 * 0. Because it creates real (not TEMPORARY) tables in LBBS_TEST_DB_DATABASE, it refuses any
 * database whose name does not contain "test", and it refuses a database where any of those
 * tables already exist (the DDL starts with DROP TABLE IF EXISTS).
 *
 * Flow: login -> main menu -> section list -> article reader -> user list -> online user list ->
 * bbs_net menu -> relay to the fake site (telnet, NAWS/echo negotiation, PING/PONG, QUIT) -> back
 * and logout. The side effects of the session are checked in the database afterwards.
 *
 * Paths: TOP_SRCDIR and TOP_BUILDDIR are passed by tests/Makefile.am; the test falls back to the
 * srcdir environment variable and the parent directory of the current directory.
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <libssh/libssh.h>
#include <limits.h>
#include <mysql.h>
#include <poll.h>
#include <signal.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#ifdef __APPLE__
#include <sys/sysctl.h>
#endif
#include <time.h>
#include <unistd.h>
#include <utime.h>

#ifndef TOP_SRCDIR
#define TOP_SRCDIR ".."
#endif
#ifndef TOP_BUILDDIR
#define TOP_BUILDDIR ".."
#endif

enum
{
	PATH_LEN_MAX = 1024,
	STEP_PAUSE_MS = 200,
	CONNECT_TIMEOUT_MS = 15000,
	E2E_EULA_LINE_COUNT = 40,
};

#define E2E_EULA_START "E2E EULA START"
#define E2E_EULA_END "E2E EULA END"

static int check_count = 0;
static int failed_count = 0;

static void check_true(int ok, const char *what)
{
	check_count++;

	if (!ok)
	{
		failed_count++;
		printf("FAIL: %s\n", what);
		fflush(stdout);
	}
}

static long long monotonic_ms(void)
{
	struct timespec ts;

	if (clock_gettime(CLOCK_MONOTONIC, &ts) == -1)
	{
		return 0;
	}

	return (long long)ts.tv_sec * 1000 + (long long)ts.tv_nsec / 1000000;
}

static void sleep_ms(int ms)
{
	struct timespec ts;
	struct timespec rem;

	ts.tv_sec = ms / 1000;
	ts.tv_nsec = (long)(ms % 1000) * 1000000L;

	while (nanosleep(&ts, &rem) == -1 && errno == EINTR)
	{
		ts = rem;
	}
}

static int write_all(int fd, const void *data, size_t len)
{
	const char *p = (const char *)data;
	size_t off = 0;

	while (off < len)
	{
		ssize_t n = write(fd, p + off, len - off);

		if (n < 0)
		{
			if (errno == EINTR)
			{
				continue;
			}
			return -1;
		}
		off += (size_t)n;
	}

	return 0;
}

static int read_file_head(const char *path, char *buf, size_t buf_len)
{
	FILE *fp;
	size_t n;

	if (buf_len == 0)
	{
		return -1;
	}
	if ((fp = fopen(path, "r")) == NULL)
	{
		buf[0] = '\0';
		return -1;
	}
	n = fread(buf, 1, buf_len - 1, fp);
	buf[n] = '\0';
	fclose(fp);

	return 0;
}

static int write_text(const char *path, const char *text)
{
	FILE *fp;
	size_t len = strlen(text);
	size_t n;

	if ((fp = fopen(path, "w")) == NULL)
	{
		printf("cannot write %s: %d\n", path, errno);
		return -1;
	}
	n = fwrite(text, 1, len, fp);
	if (n != len || fclose(fp) != 0)
	{
		printf("short write on %s\n", path);
		return -1;
	}

	return 0;
}

static int copy_file(const char *src, const char *dst)
{
	char buf[8192];
	int in_fd;
	int out_fd;
	ssize_t n;
	int ret = 0;

	if ((in_fd = open(src, O_RDONLY)) == -1)
	{
		printf("cannot open %s: %d\n", src, errno);
		return -1;
	}
	if ((out_fd = open(dst, O_WRONLY | O_CREAT | O_TRUNC, 0644)) == -1)
	{
		printf("cannot create %s: %d\n", dst, errno);
		close(in_fd);
		return -1;
	}

	while ((n = read(in_fd, buf, sizeof(buf))) > 0)
	{
		if (write_all(out_fd, buf, (size_t)n) != 0)
		{
			ret = -1;
			break;
		}
	}
	if (n < 0)
	{
		ret = -1;
	}

	close(in_fd);
	if (close(out_fd) != 0)
	{
		ret = -1;
	}

	return ret;
}

static void path_join(char *dst, size_t dst_len, const char *dir, const char *name)
{
	size_t dl = strlen(dir);
	size_t nl = strlen(name);

	if (dl >= dst_len)
	{
		dl = dst_len - 1;
	}
	memcpy(dst, dir, dl);
	if (dl + 1 < dst_len)
	{
		dst[dl++] = '/';
	}
	if (dl + nl >= dst_len)
	{
		nl = dst_len - 1 - dl;
	}
	memcpy(dst + dl, name, nl);
	dst[dl + nl] = '\0';
}

static int run_sql(MYSQL *db, const char *sql)
{
	if (mysql_query(db, sql) != 0)
	{
		printf("SQL error: %s\n  [%.240s]\n", mysql_error(db), sql);
		return -1;
	}

	return 0;
}

static int load_schema(MYSQL *db, const char *path)
{
	FILE *fp;
	char line[1024];
	char stmt[8192];
	size_t len = 0;
	int ret = 0;

	if ((fp = fopen(path, "r")) == NULL)
	{
		printf("cannot open schema %s: %d\n", path, errno);
		return -1;
	}

	while (fgets(line, sizeof(line), fp) != NULL)
	{
		size_t line_len = strlen(line);
		size_t end;

		if (line[0] == '-' && line[1] == '-')
		{
			continue;
		}
		if (len + line_len + 1 >= sizeof(stmt))
		{
			printf("schema statement too long\n");
			ret = -1;
			break;
		}
		memcpy(stmt + len, line, line_len + 1);
		len += line_len;

		end = len;
		while (end > 0 && (stmt[end - 1] == '\n' || stmt[end - 1] == '\r' ||
						   stmt[end - 1] == ' ' || stmt[end - 1] == '\t'))
		{
			end--;
		}
		if (end > 0 && stmt[end - 1] == ';')
		{
			stmt[end] = '\0';
			if (run_sql(db, stmt) != 0)
			{
				ret = -1;
				break;
			}
			len = 0;
		}
	}

	fclose(fp);

	return ret;
}

static const char *e2e_tables[] = {
	"admin_config", "article_favorite", "ban_user_list", "bbs", "bbs_article_op", "bbs_content",
	"bbs_msg", "email", "ex_file", "friend_list", "section_class", "section_config", "section_favorite", "section_master",
	"upload_file", "user_err_login_log", "user_list", "user_login_log", "user_nickname", "user_online",
	"user_pubinfo", "user_reginfo", "view_article_log", "visit_log"};

static void drop_tables(MYSQL *db)
{
	char sql[128];
	size_t i;

	for (i = 0; i < sizeof(e2e_tables) / sizeof(e2e_tables[0]); i++)
	{
		snprintf(sql, sizeof(sql), "DROP TABLE IF EXISTS `%s`", e2e_tables[i]);
		(void)mysql_query(db, sql);
	}
}

// The DDL starts with DROP TABLE IF EXISTS, so running against a database that already holds
// these tables would erase them. CI hands every DB job an empty test_lbbs; anything else may be
// someone's data and is refused before a single statement runs. Returns 1 when refused.
static int check_existing_tables(MYSQL *db, const char *database)
{
	char sql[1024];
	char names[512];
	size_t sql_len;
	size_t i;
	MYSQL_RES *rs;
	MYSQL_ROW row;

	sql_len = (size_t)snprintf(sql, sizeof(sql),
							   "SELECT GROUP_CONCAT(table_name ORDER BY table_name) FROM information_schema.tables "
							   "WHERE table_schema = DATABASE() AND table_name IN (");
	for (i = 0; i < sizeof(e2e_tables) / sizeof(e2e_tables[0]); i++)
	{
		int n = snprintf(sql + sql_len, sizeof(sql) - sql_len, "%s'%s'",
						 (i == 0 ? "" : ","), e2e_tables[i]);
		if (n < 0 || sql_len + (size_t)n >= sizeof(sql))
		{
			printf("FAIL: table list overflow\n");
			return -1;
		}
		sql_len += (size_t)n;
	}
	snprintf(sql + sql_len, sizeof(sql) - sql_len, ")");

	if (mysql_query(db, sql) != 0 || (rs = mysql_store_result(db)) == NULL)
	{
		printf("FAIL: cannot check existing tables: %s\n", mysql_error(db));
		return -1;
	}
	names[0] = '\0';
	if ((row = mysql_fetch_row(rs)) != NULL && row[0] != NULL)
	{
		snprintf(names, sizeof(names), "%s", row[0]);
	}
	mysql_free_result(rs);

	if (names[0] != '\0')
	{
		printf("SKIP: tables already exist in database [%s]: %s; refusing to drop them\n",
			   database, names);
		return 1;
	}

	return 0;
}

static int seed_rows(MYSQL *db)
{
	static const char *inserts[] = {
		"INSERT INTO section_class (CID, cname, title, enable, sort_order) "
		"VALUES (1, 'e2e', 'E2E Class', 1, 10)",
		"INSERT INTO section_config (SID, sname, CID, title, comment, enable, exp_get, sort_order, "
		"read_user_level, write_user_level) VALUES (1, 'S1', 1, 'E2E Board', 'e2e board', 1, 0, 10, 0, 0)",
		"INSERT INTO user_list (UID, username, password, temp_password, enable, verified, p_login, p_post, p_msg) "
		"VALUES (1, 'e2euser', SHA2('e2epass', 256), '', 1, 1, 1, 1, 1)",
		"INSERT INTO user_pubinfo (UID, nickname, email, gender, life, exp, visit_count, last_login_dt, user_timezone) "
		"VALUES (1, 'E2EUser', 'e2e@example.com', 'M', 333, 100, 0, NOW(), '')",
		"INSERT INTO user_reginfo (UID, name, birthday, signup_dt, signup_ip) "
		"VALUES (1, 'E2E', NOW(), NOW(), '127.0.0.1')",
		"INSERT INTO user_list (UID, username, password, temp_password, enable, verified, p_login, p_post, p_msg) "
		"VALUES (2, 'e2eold', SHA2('e2epass', 256), '', 1, 1, 1, 1, 1)",
		"INSERT INTO user_pubinfo (UID, nickname, email, gender, life, exp, visit_count, last_login_dt, user_timezone) "
		"VALUES (2, 'OldUser', 'old@example.com', 'M', 333, 50, 0, '2020-01-01 00:00:00', '')",
		"INSERT INTO user_reginfo (UID, name, birthday, signup_dt, signup_ip) "
		"VALUES (2, 'E2O', NOW(), NOW(), '127.0.0.1')",
		"INSERT INTO user_list (UID, username, password, temp_password, enable, verified, p_login, p_post, p_msg) "
		"VALUES (3, 'e2emod', SHA2('e2epass', 256), '', 1, 1, 1, 1, 1)",
		"INSERT INTO user_pubinfo (UID, nickname, email, gender, life, exp, visit_count, last_login_dt, user_timezone) "
		"VALUES (3, 'ModUser', 'mod@example.com', 'M', 333, 100, 0, NOW(), '')",
		"INSERT INTO user_reginfo (UID, name, birthday, signup_dt, signup_ip) "
		"VALUES (3, 'E2M', NOW(), NOW(), '127.0.0.1')",
		"INSERT INTO user_list (UID, username, password, temp_password, enable, verified, p_login, p_post, p_msg) "
		"VALUES (4, 'e2elock', SHA2('e2epass', 256), '', 1, 1, 1, 1, 1)",
		"INSERT INTO user_pubinfo (UID, nickname, email, gender, life, exp, visit_count, last_login_dt, user_timezone) "
		"VALUES (4, 'LockUser', 'lock@example.com', 'M', 333, 10, 0, NOW(), '')",
		"INSERT INTO user_list (UID, username, password, temp_password, enable, verified, p_login, p_post, p_msg) "
		"VALUES (5, 'e2edeny', SHA2('e2epass', 256), '', 1, 1, 0, 1, 1)",
		"INSERT INTO user_pubinfo (UID, nickname, email, gender, life, exp, visit_count, last_login_dt, user_timezone) "
		"VALUES (5, 'DenyUser', 'deny@example.com', 'M', 333, 10, 0, NOW(), '')",
		"INSERT INTO user_list (UID, username, password, temp_password, enable, verified, p_login, p_post, p_msg) "
		"VALUES (6, 'e2edead', SHA2('e2epass', 256), '', 1, 1, 1, 1, 1)",
		"INSERT INTO user_pubinfo (UID, nickname, email, gender, life, exp, visit_count, last_login_dt, user_timezone) "
		"VALUES (6, 'DeadUser', 'dead@example.com', 'M', 1, 10, 0, DATE_SUB(NOW(), INTERVAL 10 DAY), '')",
		"INSERT INTO section_master (MID, SID, UID, begin_dt, end_dt, enable, major) "
		"VALUES (1, 1, 3, DATE_SUB(NOW(), INTERVAL 1 DAY), DATE_ADD(NOW(), INTERVAL 1 DAY), 1, 1)",
		"INSERT INTO bbs (AID, SID, TID, UID, username, nickname, title, CID, sub_dt, sub_ip, reply_note, "
		"visible, exp, last_reply_dt, last_reply_UID, last_reply_username, last_reply_nickname, transship, "
		"`lock`, reply_count, icon, length, excerption, ontop, `static`, gen_ex, m_del, old_SID) "
		"VALUES (1, 1, 0, 1, 'e2euser', 'E2EUser', 'Hello E2E', 1, NOW(), '127.0.0.1', 1, 1, 0, NOW(), "
		"1, 'e2euser', 'E2EUser', 0, 0, 0, 0, 20, 0, 0, 0, 0, 0, 0)",
		"INSERT INTO bbs_content (CID, AID, content) "
		"VALUES (1, 1, 'Hello E2E [b]bold[/b]\\nsecond line')",
		"INSERT INTO bbs (AID, SID, TID, UID, username, nickname, title, CID, sub_dt, sub_ip, reply_note, "
		"visible, exp, last_reply_dt, last_reply_UID, last_reply_username, last_reply_nickname, transship, "
		"`lock`, reply_count, icon, length, excerption, ontop, `static`, gen_ex, m_del, old_SID) "
		"VALUES (2, 1, 0, 1, 'e2euser', 'E2EUser', 'Long E2E', 2, NOW(), '127.0.0.1', 1, 1, 0, NOW(), "
		"1, 'e2euser', 'E2EUser', 0, 0, 0, 0, 1200, 0, 0, 0, 0, 0, 0)",
		NULL};

	for (int i = 0; inserts[i] != NULL; i++)
	{
		if (run_sql(db, inserts[i]) != 0)
		{
			return -1;
		}
	}

	{
		char sql[8192];
		size_t off;
		int line;

		off = (size_t)snprintf(sql, sizeof(sql),
							   "INSERT INTO bbs_content (CID, AID, content) VALUES (2, 2, '");
		for (line = 1; line <= 60 && off + 32 < sizeof(sql); line++)
		{
			off += (size_t)snprintf(sql + off, sizeof(sql) - off, "Line-%02d pagercontent\\n", line);
		}
		snprintf(sql + off, sizeof(sql) - off, "')");
		if (run_sql(db, sql) != 0)
		{
			return -1;
		}
	}

	return 0;
}

static long long query_long(MYSQL *db, const char *sql)
{
	MYSQL_RES *rs;
	MYSQL_ROW row;
	long long value = -1;

	if (mysql_query(db, sql) != 0 || (rs = mysql_store_result(db)) == NULL)
	{
		printf("SQL query error: %s\n  [%s]\n", mysql_error(db), sql);
		return -1;
	}
	if ((row = mysql_fetch_row(rs)) != NULL && row[0] != NULL)
	{
		value = strtoll(row[0], NULL, 10);
	}
	mysql_free_result(rs);

	return value;
}

static int query_string(MYSQL *db, const char *sql, char *out, size_t out_size)
{
	MYSQL_RES *rs;
	MYSQL_ROW row;

	if (mysql_query(db, sql) != 0 || (rs = mysql_store_result(db)) == NULL)
	{
		printf("SQL query error: %s\n  [%s]\n", mysql_error(db), sql);
		return -1;
	}
	if ((row = mysql_fetch_row(rs)) == NULL || row[0] == NULL)
	{
		mysql_free_result(rs);
		return -1;
	}
	snprintf(out, out_size, "%s", row[0]);
	mysql_free_result(rs);
	return 0;
}

static int extract_temp_password(const char *body, char *password, size_t password_size)
{
	static const char prefix[] = "您的临时密码是：  ";
	const char *p = strstr(body, prefix);
	size_t i;

	if (p == NULL || password_size < 11)
	{
		return -1;
	}
	p += strlen(prefix);
	if (strlen(p) < 10)
	{
		return -1;
	}
	for (i = 0; i < 10; i++)
	{
		if (!((p[i] >= '0' && p[i] <= '9') || (p[i] >= 'A' && p[i] <= 'Z') ||
			  (p[i] >= 'a' && p[i] <= 'z')))
		{
			return -1;
		}
		password[i] = p[i];
	}
	password[10] = '\0';
	return 0;
}

static int pick_free_port(void)
{
	int fd = socket(AF_INET, SOCK_STREAM, 0);
	struct sockaddr_in sin;
	socklen_t sin_len = sizeof(sin);
	int port = -1;

	if (fd < 0)
	{
		return -1;
	}

	memset(&sin, 0, sizeof(sin));
	sin.sin_family = AF_INET;
	sin.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
	sin.sin_port = 0;

	if (bind(fd, (const struct sockaddr *)&sin, sizeof(sin)) == 0 &&
		getsockname(fd, (struct sockaddr *)&sin, &sin_len) == 0)
	{
		port = (int)ntohs(sin.sin_port);
	}
	close(fd);

	return port;
}

static int open_loopback_listener(int *p_port)
{
	int fd = socket(AF_INET, SOCK_STREAM, 0);
	struct sockaddr_in sin;
	socklen_t sin_len = sizeof(sin);
	int one = 1;

	if (fd < 0)
	{
		return -1;
	}
	(void)setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));

	memset(&sin, 0, sizeof(sin));
	sin.sin_family = AF_INET;
	sin.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
	sin.sin_port = 0;

	if (bind(fd, (const struct sockaddr *)&sin, sizeof(sin)) != 0 ||
		listen(fd, 4) != 0 ||
		getsockname(fd, (struct sockaddr *)&sin, &sin_len) != 0)
	{
		close(fd);
		return -1;
	}

	*p_port = (int)ntohs(sin.sin_port);

	return fd;
}

static int bind_loopback_port(int port)
{
	int fd = socket(AF_INET, SOCK_STREAM, 0);
	struct sockaddr_in sin;
	int one = 1;

	if (fd < 0)
	{
		return -1;
	}
	(void)setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
	memset(&sin, 0, sizeof(sin));
	sin.sin_family = AF_INET;
	sin.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
	sin.sin_port = htons((uint16_t)port);
	if (bind(fd, (const struct sockaddr *)&sin, sizeof(sin)) != 0 || listen(fd, 1) != 0)
	{
		close(fd);
		return -1;
	}

	return fd;
}

static int connect_tcp(int port)
{
	int fd = socket(AF_INET, SOCK_STREAM, 0);
	struct sockaddr_in sin;

	if (fd < 0)
	{
		return -1;
	}

	memset(&sin, 0, sizeof(sin));
	sin.sin_family = AF_INET;
	sin.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
	sin.sin_port = htons((uint16_t)port);

	if (connect(fd, (const struct sockaddr *)&sin, sizeof(sin)) != 0)
	{
		close(fd);
		return -1;
	}

	return fd;
}

static int wait_marker(int fd, const char *marker, int timeout_ms, char *tail, size_t tail_size)
{
	size_t acc_cap = 65536;
	char *acc;
	size_t len = 0;
	long long deadline = monotonic_ms() + timeout_ms;
	int found = 0;

	if ((acc = malloc(acc_cap)) == NULL)
	{
		return 0;
	}
	acc[0] = '\0';

	while (monotonic_ms() < deadline)
	{
		struct pollfd pfd;
		ssize_t n;
		long long left = deadline - monotonic_ms();

		if (left <= 0)
		{
			break;
		}

		pfd.fd = fd;
		pfd.events = POLLIN;
		pfd.revents = 0;

		if (poll(&pfd, 1, (int)(left > 1000 ? 1000 : left)) <= 0)
		{
			continue;
		}

		n = recv(fd, acc + len, acc_cap - 1 - len, 0);
		if (n <= 0)
		{
			break;
		}
		len += (size_t)n;
		acc[len] = '\0';

		if (strstr(acc, marker) != NULL)
		{
			found = 1;
			break;
		}
		if (len > acc_cap - 2049)
		{
			// Keep the tail so a marker split across reads still matches
			memmove(acc, acc + len - 2048, 2048);
			len = 2048;
			acc[len] = '\0';
		}
	}

	if (tail != NULL && tail_size > 0)
	{
		size_t keep = len < tail_size - 1 ? len : tail_size - 1;
		size_t i;

		memcpy(tail, acc + len - keep, keep);
		tail[keep] = '\0';
		for (i = 0; i < keep; i++)
		{
			if (tail[i] == '\n' || tail[i] == '\r')
			{
				tail[i] = ' ';
			}
		}
	}

	free(acc);

	return found;
}

static int step(int fd, const char *data, size_t data_len, const char *marker, int timeout_ms,
				const char *what)
{
	char tail[400];
	int ok;

	if (data != NULL)
	{
		sleep_ms(STEP_PAUSE_MS);
		if (write_all(fd, data, data_len) != 0)
		{
			check_true(0, what);
			return 0;
		}
	}

	ok = wait_marker(fd, marker, timeout_ms, tail, sizeof(tail));
	check_true(ok, what);
	if (!ok)
	{
		printf("  missing [%s] on [%s]; tail=[%s]\n", marker, what, tail);
		fflush(stdout);
	}

	return ok;
}

static void send_pause(int fd, const char *data, size_t data_len)
{
	sleep_ms(STEP_PAUSE_MS);
	(void)write_all(fd, data, data_len);
}

struct ssh_client
{
	ssh_session session;
	ssh_channel channel;
};

struct ws_client
{
	int fd;
	unsigned char raw[16384];
	size_t raw_len;
	int closed;
};

static int ssh_write_all(ssh_channel ch, const void *data, size_t len)
{
	const char *p = (const char *)data;
	size_t off = 0;

	while (off < len)
	{
		int n = ssh_channel_write(ch, p + off, (uint32_t)(len - off));

		if (n <= 0)
		{
			if (n == SSH_AGAIN)
			{
				sleep_ms(10);
				continue;
			}
			return -1;
		}
		off += (size_t)n;
	}

	return 0;
}

static int ssh_wait_marker(struct ssh_client *c, const char *marker, int timeout_ms, char *tail, size_t tail_size)
{
	size_t acc_cap = 65536;
	char *acc;
	size_t len = 0;
	long long deadline = monotonic_ms() + timeout_ms;
	int found = 0;
	int fd = ssh_get_fd(c->session);

	if ((acc = malloc(acc_cap)) == NULL)
	{
		return 0;
	}
	acc[0] = '\0';

	while (monotonic_ms() < deadline && !found)
	{
		struct pollfd pfd;
		long long left = deadline - monotonic_ms();
		int n;
		int pr;

		// libssh may have buffered channel data during another blocking call (e.g. a pty
		// resize request), when the socket itself no longer polls readable. Drain it first.
		while ((n = ssh_channel_read_nonblocking(c->channel, acc + len,
												  (uint32_t)(acc_cap - 1 - len), 0)) > 0)
		{
			len += (size_t)n;
			acc[len] = '\0';
			if (strstr(acc, marker) != NULL)
			{
				found = 1;
				break;
			}
			if (len > acc_cap - 2049)
			{
				memmove(acc, acc + len - 2048, 2048);
				len = 2048;
				acc[len] = '\0';
			}
		}
		if (found)
		{
			break;
		}
		if (n == SSH_ERROR || ssh_channel_is_eof(c->channel))
		{
			break;
		}

		pfd.fd = fd;
		pfd.events = POLLIN;
		pfd.revents = 0;
		pr = poll(&pfd, 1, (int)(left > 50 ? 50 : left));
		if (pr < 0 && errno != EINTR)
		{
			break;
		}
	}

	if (tail != NULL && tail_size > 0)
	{
		size_t keep = len < tail_size - 1 ? len : tail_size - 1;
		size_t i;

		memcpy(tail, acc + len - keep, keep);
		tail[keep] = '\0';
		for (i = 0; i < keep; i++)
		{
			if (tail[i] == '\n' || tail[i] == '\r')
			{
				tail[i] = ' ';
			}
		}
	}
	free(acc);
	return found;
}

static int ssh_step(struct ssh_client *c, const char *data, size_t data_len, const char *marker,
					int timeout_ms, const char *what)
{
	char tail[400];
	int ok;

	if (data != NULL)
	{
		sleep_ms(STEP_PAUSE_MS);
		if (ssh_write_all(c->channel, data, data_len) != 0)
		{
			check_true(0, what);
			return 0;
		}
	}
	ok = ssh_wait_marker(c, marker, timeout_ms, tail, sizeof(tail));
	check_true(ok, what);
	if (!ok)
	{
		printf("  missing [%s] on [%s]; tail=[%s]\n", marker, what, tail);
		fflush(stdout);
	}
	return ok;
}

static void ssh_send_pause(struct ssh_client *c, const char *data, size_t data_len)
{
	sleep_ms(STEP_PAUSE_MS);
	(void)ssh_write_all(c->channel, data, data_len);
}

static int ssh_wait_eof(struct ssh_client *c, int timeout_ms)
{
	long long deadline = monotonic_ms() + timeout_ms;
	char buf[512];

	while (monotonic_ms() < deadline)
	{
		if (ssh_channel_is_eof(c->channel) || ssh_channel_is_closed(c->channel))
		{
			return 1;
		}
		(void)ssh_channel_read_nonblocking(c->channel, buf, sizeof(buf), 0);
		sleep_ms(20);
	}
	return 0;
}

static int ssh_open(int port, const char *user, const char *pass, struct ssh_client *c)
{
	unsigned int p = (unsigned int)port;
	ssh_session s;
	ssh_channel ch;

	memset(c, 0, sizeof(*c));
	if ((s = ssh_new()) == NULL)
	{
		return -1;
	}
	if (ssh_options_set(s, SSH_OPTIONS_HOST, "127.0.0.1") < 0 ||
		ssh_options_set(s, SSH_OPTIONS_PORT, &p) < 0 ||
		ssh_options_set(s, SSH_OPTIONS_USER, user) < 0 ||
		ssh_connect(s) != SSH_OK)
	{
		ssh_free(s);
		return -1;
	}
	if (ssh_userauth_password(s, user, pass) != SSH_AUTH_SUCCESS)
	{
		ssh_disconnect(s);
		ssh_free(s);
		return -1;
	}
	if ((ch = ssh_channel_new(s)) == NULL || ssh_channel_open_session(ch) != SSH_OK ||
		ssh_channel_request_pty_size(ch, "xterm", 80, 24) != SSH_OK ||
		ssh_channel_request_shell(ch) != SSH_OK)
	{
		if (ch != NULL)
		{
			ssh_channel_free(ch);
		}
		ssh_disconnect(s);
		ssh_free(s);
		return -1;
	}
	c->session = s;
	c->channel = ch;
	return 0;
}

static void ssh_close(struct ssh_client *c)
{
	if (c->channel != NULL)
	{
		ssh_channel_send_eof(c->channel);
		ssh_channel_close(c->channel);
		ssh_channel_free(c->channel);
	}
	if (c->session != NULL)
	{
		ssh_disconnect(c->session);
		ssh_free(c->session);
	}
	memset(c, 0, sizeof(*c));
}

static int ws_frame_send(int fd, int opcode, const void *data, size_t len)
{
	unsigned char hdr[14];
	unsigned char mask[4] = {0x37, 0xfa, 0x21, 0x3d};
	unsigned char *payload = malloc(len);
	size_t hdr_len = 2;
	size_t i;

	if (len > 0 && payload == NULL)
	{
		return -1;
	}
	hdr[0] = (unsigned char)(0x80 | (opcode & 0x0f));
	if (len < 126)
	{
		hdr[1] = (unsigned char)(0x80 | len);
	}
	else if (len < 65536)
	{
		hdr[1] = 0x80 | 126;
		hdr[2] = (unsigned char)(len >> 8);
		hdr[3] = (unsigned char)(len & 0xff);
		hdr_len = 4;
	}
	else
	{
		hdr[1] = 0x80 | 127;
		for (i = 0; i < 8; i++)
		{
			hdr[2 + i] = (unsigned char)((uint64_t)len >> (56 - i * 8));
		}
		hdr_len = 10;
	}
	memcpy(hdr + hdr_len, mask, 4);
	hdr_len += 4;
	for (i = 0; i < len; i++)
	{
		payload[i] = (unsigned char)(((const unsigned char *)data)[i] ^ mask[i & 3]);
	}
	if (write_all(fd, hdr, hdr_len) != 0 || (len > 0 && write_all(fd, payload, len) != 0))
	{
		free(payload);
		return -1;
	}
	free(payload);
	return 0;
}

static int ws_wait_marker(struct ws_client *c, const char *marker, int timeout_ms, char *tail, size_t tail_size)
{
	size_t acc_cap = 65536;
	char *acc;
	size_t len = 0;
	long long deadline = monotonic_ms() + timeout_ms;
	int found = 0;

	if ((acc = malloc(acc_cap)) == NULL)
	{
		return 0;
	}
	acc[0] = '\0';

	while (monotonic_ms() < deadline && !found && !c->closed)
	{
		int parsed = 1;

		while (parsed && !found && !c->closed)
		{
			unsigned char b0;
			unsigned char b1;
			int opcode;
			int masked;
			uint64_t plen;
			size_t hdr = 2;
			size_t total;
			size_t pay_off;
			size_t i;

			parsed = 0;
			if (c->raw_len < 2)
			{
				break;
			}
			b0 = c->raw[0];
			b1 = c->raw[1];
			opcode = b0 & 0x0f;
			masked = (b1 & 0x80) != 0;
			plen = b1 & 0x7f;
			if (plen == 126)
			{
				if (c->raw_len < 4)
				{
					break;
				}
				plen = ((uint64_t)c->raw[2] << 8) | c->raw[3];
				hdr = 4;
			}
			else if (plen == 127)
			{
				if (c->raw_len < 10)
				{
					break;
				}
				plen = 0;
				for (i = 2; i < 10; i++)
				{
					plen = (plen << 8) | c->raw[i];
				}
				hdr = 10;
			}
			pay_off = hdr + (masked ? 4 : 0);
			total = pay_off + (size_t)plen;
			if (c->raw_len < total)
			{
				break;
			}
			if (opcode == 0x8)
			{
				c->closed = 1;
			}
			else if (opcode < 0x8)
			{
				size_t k;

				for (k = 0; k < (size_t)plen; k++)
				{
					unsigned char ch = c->raw[pay_off + k];
					if (masked)
					{
						ch ^= c->raw[hdr + (k & 3)];
					}
					if (len + 2 > acc_cap)
					{
						memmove(acc, acc + len - 2048, 2048);
						len = 2048;
					}
					acc[len++] = (char)ch;
				}
				acc[len] = '\0';
				if (strstr(acc, marker) != NULL)
				{
					found = 1;
				}
			}
			memmove(c->raw, c->raw + total, c->raw_len - total);
			c->raw_len -= total;
			parsed = 1;
		}
		if (found || c->closed)
		{
			break;
		}
		{
			struct pollfd pfd;
			long long left = deadline - monotonic_ms();
			int pr;

			pfd.fd = c->fd;
			pfd.events = POLLIN;
			pfd.revents = 0;
			pr = poll(&pfd, 1, (int)(left > 50 ? 50 : left));
			if (pr > 0)
			{
				ssize_t n = recv(c->fd, c->raw + c->raw_len, sizeof(c->raw) - c->raw_len, 0);
				if (n <= 0)
				{
					break;
				}
				c->raw_len += (size_t)n;
			}
			else if (pr < 0 && errno != EINTR)
			{
				break;
			}
		}
	}

	if (tail != NULL && tail_size > 0)
	{
		size_t keep = len < tail_size - 1 ? len : tail_size - 1;
		size_t i;

		memcpy(tail, acc + len - keep, keep);
		tail[keep] = '\0';
		for (i = 0; i < keep; i++)
		{
			if (tail[i] == '\n' || tail[i] == '\r')
			{
				tail[i] = ' ';
			}
		}
	}
	free(acc);
	return found;
}

static int ws_step(struct ws_client *c, const char *data, size_t data_len, int opcode, const char *marker,
				   int timeout_ms, const char *what)
{
	char tail[400];
	int ok;

	if (data != NULL)
	{
		sleep_ms(STEP_PAUSE_MS);
		if (ws_frame_send(c->fd, opcode, data, data_len) != 0)
		{
			check_true(0, what);
			return 0;
		}
	}
	ok = ws_wait_marker(c, marker, timeout_ms, tail, sizeof(tail));
	check_true(ok, what);
	if (!ok)
	{
		printf("  missing [%s] on [%s]; tail=[%s]\n", marker, what, tail);
		fflush(stdout);
	}
	return ok;
}

static void ws_send_pause(struct ws_client *c, const char *data, size_t data_len)
{
	sleep_ms(STEP_PAUSE_MS);
	(void)ws_frame_send(c->fd, 0x2, data, data_len);
}

static int ws_connect(int port, struct ws_client *c)
{
	char req[512];
	char resp[2048];
	char *hdr_end;
	size_t len = 0;
	int req_len;
	long long deadline;

	memset(c, 0, sizeof(*c));
	c->fd = connect_tcp(port);
	if (c->fd < 0)
	{
		return -1;
	}
	req_len = snprintf(req, sizeof(req),
					   "GET / HTTP/1.1\r\n"
					   "Host: 127.0.0.1\r\n"
					   "Upgrade: websocket\r\n"
					   "Connection: Upgrade\r\n"
					   "Sec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\n"
					   "Sec-WebSocket-Version: 13\r\n\r\n");
	if (write_all(c->fd, req, (size_t)req_len) != 0)
	{
		close(c->fd);
		return -1;
	}
	deadline = monotonic_ms() + 5000;
	hdr_end = NULL;
	while (monotonic_ms() < deadline && hdr_end == NULL)
	{
		struct pollfd pfd;
		ssize_t n;

		pfd.fd = c->fd;
		pfd.events = POLLIN;
		pfd.revents = 0;
		if (poll(&pfd, 1, 100) > 0)
		{
			n = recv(c->fd, resp + len, sizeof(resp) - 1 - len, 0);
			if (n <= 0)
			{
				break;
			}
			len += (size_t)n;
			resp[len] = '\0';
			hdr_end = strstr(resp, "\r\n\r\n");
		}
	}
	if (hdr_end == NULL || strncmp(resp, "HTTP/1.1 101", 12) != 0 ||
		strstr(resp, "Sec-WebSocket-Accept: s3pPLMBiTxaQ9kYGzzhZRbK+xOo=") == NULL)
	{
		close(c->fd);
		return -1;
	}
	{
		size_t header_len = (size_t)(hdr_end - resp) + 4;

		c->raw_len = len - header_len;
		if (c->raw_len >= sizeof(c->raw))
		{
			c->raw_len = sizeof(c->raw) - 1;
		}
		if (c->raw_len > 0)
		{
			memcpy(c->raw, resp + header_len, c->raw_len);
		}
	}
	return 0;
}

static int wait_eof(int fd, int timeout_ms)
{
	long long deadline = monotonic_ms() + timeout_ms;

	while (monotonic_ms() < deadline)
	{
		struct pollfd pfd;
		char buf[1024];

		pfd.fd = fd;
		pfd.events = POLLIN;
		pfd.revents = 0;

		if (poll(&pfd, 1, 200) <= 0)
		{
			continue;
		}
		if (recv(fd, buf, sizeof(buf), 0) == 0)
		{
			return 1;
		}
	}

	return 0;
}

static void fake_site_child(int listen_fd)
{
	int c;
	char buf[4096];
	size_t len;

	for (;;)
	{
		c = accept(listen_fd, NULL, NULL);
		if (c < 0)
		{
			_exit(1);
		}
		len = 0;
		buf[0] = '\0';

		(void)write_all(c, "REMOTE_BANNER\r\n", 15);

		for (;;)
		{
			ssize_t n = read(c, buf + len, sizeof(buf) - 1 - len);

			if (n <= 0)
			{
				break;
			}
			len += (size_t)n;
			buf[len] = '\0';

			if (strstr(buf, "PING") != NULL)
			{
				(void)write_all(c, "PONG\r\n", 6);
				len = 0;
				buf[0] = '\0';
			}
			else if (strstr(buf, "QUIT") != NULL)
			{
				(void)write_all(c, "BYE\r\n", 5);
				sleep_ms(50);
				break;
			}
		}

		close(c);
	}
}

static pid_t spawn_bbsd(const char *bbsd_path, const char *out_path)
{
	pid_t pid = fork();

	if (pid != 0)
	{
		if (pid > 0)
		{
			(void)setpgid(pid, pid);
		}
		return pid;
	}

	(void)setpgid(0, 0);

	{
		int fd = open(out_path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
		int dn = open("/dev/null", O_RDONLY);

		if (fd >= 0)
		{
			(void)dup2(fd, STDOUT_FILENO);
			(void)dup2(fd, STDERR_FILENO);
			if (fd > 2)
			{
				close(fd);
			}
		}
		if (dn >= 0)
		{
			(void)dup2(dn, STDIN_FILENO);
			if (dn > 2)
			{
				close(dn);
			}
		}
	}

	execl(bbsd_path, bbsd_path, "-f", (char *)NULL);
	_exit(127);
}

static int wait_port_open(int port, int timeout_ms, pid_t bbsd_pid, int *p_exited)
{
	long long deadline = monotonic_ms() + timeout_ms;
	*p_exited = 0;

	while (monotonic_ms() < deadline)
	{
		int fd = connect_tcp(port);
		int status;

		if (fd >= 0)
		{
			close(fd);
			return 1;
		}
		if (waitpid(bbsd_pid, &status, WNOHANG) == bbsd_pid)
		{
			*p_exited = 1;
			return 0;
		}
		sleep_ms(50);
	}

	return 0;
}

static void stop_process(pid_t pid, int group)
{
	int status;
	long long deadline;
	int alive = 0;

	if (pid <= 0)
	{
		return;
	}

	if (waitpid(pid, &status, WNOHANG) == pid)
	{
		return;
	}

	if (group)
	{
		(void)kill(-pid, SIGTERM);
	}
	else
	{
		(void)kill(pid, SIGTERM);
	}

	deadline = monotonic_ms() + 10000;
	while (monotonic_ms() < deadline)
	{
		if (waitpid(pid, &status, WNOHANG) == pid)
		{
			return;
		}
		alive = 1;
		sleep_ms(50);
	}

	if (alive)
	{
		if (group)
		{
			(void)kill(-pid, SIGKILL);
		}
		else
		{
			(void)kill(pid, SIGKILL);
		}
		(void)waitpid(pid, &status, 0);
	}
}

static int open_telnet_login(int port, int *p_fd)
{
	int fd = connect_tcp(port);

	if (fd < 0)
	{
		check_true(0, "auth session connects");
		return -1;
	}
	if (!wait_marker(fd, "[U]: ", 8000, NULL, 0))
	{
		close(fd);
		check_true(0, "auth charset prompt");
		return -1;
	}
	if (!step(fd, "U\r", 2, "[V]: ", 5000, "auth UTF-8 selection") ||
		!step(fd, "F\r", 2, "guest", 5000, "auth fixed width selection"))
	{
		close(fd);
		return -1;
	}
	*p_fd = fd;
	return 0;
}

static int ssh_password_auth(int port, const char *user, const char *pass)
{
	unsigned int p = (unsigned int)port;
	ssh_session s;
	int connected = 0;
	int ret = -1;

	if ((s = ssh_new()) == NULL)
	{
		return -1;
	}
	if (ssh_options_set(s, SSH_OPTIONS_HOST, "127.0.0.1") >= 0 &&
		ssh_options_set(s, SSH_OPTIONS_PORT, &p) >= 0 &&
		ssh_options_set(s, SSH_OPTIONS_USER, user) >= 0 &&
		ssh_connect(s) == SSH_OK)
	{
		connected = 1;
		ret = (ssh_userauth_password(s, user, pass) == SSH_AUTH_SUCCESS) ? 0 : -1;
	}
	if (connected)
	{
		ssh_disconnect(s);
	}
	ssh_free(s);
	return ret;
}

static int ssh_password_retries(int port, const char *user, int attempts)
{
	unsigned int p = (unsigned int)port;
	ssh_session s;
	int denied = 0;

	if ((s = ssh_new()) == NULL)
	{
		return -1;
	}
	if (ssh_options_set(s, SSH_OPTIONS_HOST, "127.0.0.1") >= 0 &&
		ssh_options_set(s, SSH_OPTIONS_PORT, &p) >= 0 &&
		ssh_options_set(s, SSH_OPTIONS_USER, user) >= 0 &&
		ssh_connect(s) == SSH_OK)
	{
		for (int i = 0; i < attempts; i++)
		{
			int rc = ssh_userauth_password(s, user, "badpass");

			if (rc == SSH_AUTH_SUCCESS)
			{
				break;
			}
			denied++;
			if (rc == SSH_AUTH_ERROR)
			{
				break;
			}
			sleep_ms(50);
		}
		sleep_ms(300);
		ssh_disconnect(s);
	}
	ssh_free(s);

	return denied;
}

static pid_t find_first_child(pid_t parent)
{
#ifdef __linux__
	char path[64];
	char buf[256];
	FILE *fp;
	long child = 0;

	snprintf(path, sizeof(path), "/proc/%d/task/%d/children", (int)parent, (int)parent);
	fp = fopen(path, "r");
	if (fp == NULL)
	{
		return -1;
	}
	if (fgets(buf, sizeof(buf), fp) != NULL)
	{
		(void)sscanf(buf, "%ld", &child);
	}
	fclose(fp);
	return (pid_t)child;
#elif defined(__APPLE__)
	int mib[4] = {CTL_KERN, KERN_PROC, KERN_PROC_ALL, 0};
	struct kinfo_proc *procs;
	size_t size = 0;
	pid_t child = -1;

	if (sysctl(mib, 4, NULL, &size, NULL, 0) != 0 || size == 0)
	{
		return -1;
	}
	if ((procs = malloc(size)) == NULL)
	{
		return -1;
	}
	if (sysctl(mib, 4, procs, &size, NULL, 0) != 0)
	{
		free(procs);
		return -1;
	}
	for (size_t i = 0; i < size / sizeof(struct kinfo_proc); i++)
	{
		if (procs[i].kp_eproc.e_ppid == parent)
		{
			child = procs[i].kp_proc.p_pid;
			break;
		}
	}
	free(procs);
	return child;
#else
	(void)parent;
	return -1;
#endif
}

static int find_source_file(const char *name, char *out, size_t out_len)
{
	char path[PATH_LEN_MAX];
	const char *srcdir = getenv("srcdir");

	snprintf(path, sizeof(path), "%s/data/%s", TOP_SRCDIR, name);
	if (access(path, R_OK) == 0)
	{
		snprintf(out, out_len, "%s", path);
		return 0;
	}
	if (srcdir != NULL)
	{
		snprintf(path, sizeof(path), "%s/../data/%s", srcdir, name);
		if (access(path, R_OK) == 0)
		{
			snprintf(out, out_len, "%s", path);
			return 0;
		}
	}
	snprintf(path, sizeof(path), "../data/%s", name);
	if (access(path, R_OK) == 0)
	{
		snprintf(out, out_len, "%s", path);
		return 0;
	}

	return -1;
}

static int find_source_path(const char *rel, char *out, size_t out_len)
{
	char path[PATH_LEN_MAX];
	const char *srcdir = getenv("srcdir");

	snprintf(path, sizeof(path), "%s/%s", TOP_SRCDIR, rel);
	if (access(path, R_OK) == 0)
	{
		snprintf(out, out_len, "%s", path);
		return 0;
	}
	if (srcdir != NULL)
	{
		snprintf(path, sizeof(path), "%s/%s", srcdir, rel);
		if (access(path, R_OK) == 0)
		{
			snprintf(out, out_len, "%s", path);
			return 0;
		}
	}
	snprintf(path, sizeof(path), "%s", rel);
	if (access(path, R_OK) == 0)
	{
		snprintf(out, out_len, "%s", path);
		return 0;
	}

	return -1;
}

int main(int argc, char *argv[])
{
	const char *db_host = getenv("LBBS_TEST_DB_HOST");
	const char *db_user = getenv("LBBS_TEST_DB_USER");
	const char *db_password = getenv("LBBS_TEST_DB_PASSWORD");
	const char *db_database = getenv("LBBS_TEST_DB_DATABASE");
	MYSQL *db = NULL;
	char sandbox[] = "/tmp/lbbs-e2e-XXXXXX";
	char path_conf[PATH_LEN_MAX];
	char path_data[PATH_LEN_MAX];
	char path_var[PATH_LEN_MAX];
	char path_log[PATH_LEN_MAX];
	char path_bin[PATH_LEN_MAX];
	char path_lib[PATH_LEN_MAX];
	char path_tmp[PATH_LEN_MAX];
	char path_bbsd[PATH_LEN_MAX];
	char path_libbbs_src[PATH_LEN_MAX];
	char path_schema[PATH_LEN_MAX];
	char text[16384];
	int bbsd_port;
	int ssh_port;
	int ws_port;
	int fake_port;
	int fake_listen = -1;
	pid_t fake_pid = -1;
	pid_t bbsd_pid = -1;
	int have_bbsd = 0;
	int have_libbbs = 0;
	int exit_ok = 1;
	int client_fd = -1;
	int i;

	(void)argc;
	(void)argv;

	if (db_host == NULL || db_user == NULL || db_password == NULL || db_database == NULL)
	{
		printf("SKIP: set LBBS_TEST_DB_HOST/USER/PASSWORD/DATABASE to run the e2e tier\n");
		return 0;
	}

	// This test creates real tables; never point it at a production database
	if (strstr(db_database, "test") == NULL)
	{
		printf("SKIP: refusing to create tables in database [%s] without \"test\" in its name\n", db_database);
		return 0;
	}

	if ((db = mysql_init(NULL)) == NULL)
	{
		printf("FAIL: mysql_init()\n");
		return -1;
	}
	if (mysql_real_connect(db, db_host, db_user, db_password, db_database, 0, NULL, 0) == NULL)
	{
		printf("FAIL: mysql_real_connect(): %s\n", mysql_error(db));
		mysql_close(db);
		return -1;
	}
	(void)mysql_set_character_set(db, "utf8mb4");

	{
		int existing = check_existing_tables(db, db_database);

		if (existing != 0)
		{
			mysql_close(db);
			return existing > 0 ? 0 : -1;
		}
	}

	if (find_source_path("tests/e2e_schema.sql", path_schema, sizeof(path_schema)) != 0)
	{
		printf("FAIL: cannot find tests/e2e_schema.sql\n");
		mysql_close(db);
		return -1;
	}
	if (load_schema(db, path_schema) != 0)
	{
		printf("FAIL: cannot create the schema\n");
		drop_tables(db);
		mysql_close(db);
		return -1;
	}
	if (seed_rows(db) != 0)
	{
		printf("FAIL: cannot seed the database\n");
		drop_tables(db);
		mysql_close(db);
		return -1;
	}

	if (mkdtemp(sandbox) == NULL)
	{
		printf("FAIL: mkdtemp(): %d\n", errno);
		drop_tables(db);
		mysql_close(db);
		return -1;
	}

	path_join(path_conf, sizeof(path_conf), sandbox, "conf");
	path_join(path_data, sizeof(path_data), sandbox, "data");
	path_join(path_var, sizeof(path_var), sandbox, "var");
	path_join(path_log, sizeof(path_log), sandbox, "log");
	path_join(path_bin, sizeof(path_bin), sandbox, "bin");
	path_join(path_lib, sizeof(path_lib), sandbox, "lib");

	if (mkdir(path_conf, 0755) != 0 || mkdir(path_data, 0755) != 0 || mkdir(path_var, 0755) != 0 ||
		mkdir(path_log, 0755) != 0 || mkdir(path_bin, 0755) != 0 || mkdir(path_lib, 0755) != 0)
	{
		printf("FAIL: cannot create the sandbox directories: %d\n", errno);
		goto cleanup;
	}

	// Configuration
	path_join(path_tmp, sizeof(path_tmp), path_conf, "badwords.conf");
	if (write_text(path_tmp, "e2etestbad\n") != 0)
	{
		goto cleanup;
	}

	path_join(path_tmp, sizeof(path_tmp), path_conf, "deny_reg.conf");
	if (write_text(path_tmp, "^admin\n") != 0)
	{
		goto cleanup;
	}

	path_join(path_tmp, sizeof(path_tmp), path_var, "menu_merged.conf");
	if (write_text(path_tmp,
				   "%S_MAIN\n"
				   "e2e main\n"
				   "%\n"
				   "%menu TOPMENU\n"
				   "title       0, 0, \"E2E\"\n"
				   "screen      2, 0, S_MAIN\n"
				   "!M_EGROUP   4, 2, 1, 0,   \"EGroup\",    \"(E) Sections\"\n"
				   "!M_SERVICE  5, 2, 1, 0,   \"Service\",   \"(S) Service\"\n"
				   "!M_INFO     6, 2, 1, 0,   \"Info\",      \"(I) Info\"\n"
				   "@EXITBBS    7, 2, 1, 0,   \"GoodBye\",   \"(G) Quit\"\n"
				   "%\n"
				   "%S_EGROUP\n"
				   "e2e sections\n"
				   "%\n"
				   "%menu M_EGROUP\n"
				   "title       0, 0, \"Sections\"\n"
				   "screen      2, 0, S_EGROUP\n"
				   "@LIST_SECTION 4, 2, 1, 0,   \"S1\",    \"(1) E2E-Section\"\n"
				   "!..         6, 2, 0, 0,   \"Back\",   \"(B) Back\"\n"
				   "%\n"
				   "%S_SERVICE\n"
				   "e2e service\n"
				   "%\n"
				   "%menu M_SERVICE\n"
				   "title       0, 0, \"Service\"\n"
				   "screen      2, 0, S_SERVICE\n"
				   "@RunMBEM    4, 2, 0, 1, \"N@mod:lib/libbbs.so#bbs_net\", \"(N) Net\"\n"
				   "!..         5, 2, 0, 0,   \"Back\",   \"(B) Back\"\n"
				   "%\n"
				   "%S_INFO\n"
				   "e2e info\n"
				   "%\n"
				   "%menu M_INFO\n"
				   "title       0, 0, \"Info\"\n"
				   "screen      2, 0, S_INFO\n"
				   "@LIST_USER 4, 2, 1, 0,   \"U\",    \"(U) Users\"\n"
				   "@LIST_ONLINE_USER 5, 2, 1, 0,   \"O\",    \"(O) Online\"\n"
				   "@VERSION    6, 2, 1, 0,   \"V\",    \"(V) Version\"\n"
				   "@FAVOR_TOPIC 7, 2, 1, 0,   \"F\",    \"(F) Favorites\"\n"
				   "@EDIT_INTRO 8, 2, 1, 0,   \"N\",    \"(N) Intro\"\n"
				   "@EDIT_SIGN  9, 2, 1, 0,   \"G\",    \"(G) Sign\"\n"
				   "@LOCATE_ARTICLE 10, 2, 1, 0, \"S1|1\", \"(S) Locate\"\n"
				   "@DATAMGR 11, 2, 1, 0, \"D\", \"(D) Data\"\n"
				   "@RELOADCONF 12, 2, 1, 0, \"R\", \"(R) Reload\"\n"
				   "@TOP10     13, 2, 1, 0, \"T\", \"(T) Top10\"\n"
				   "!..         14, 2, 0, 0,   \"Back\",   \"(B) Back\"\n"
				   "%\n") != 0)
	{
		goto cleanup;
	}

	path_join(path_tmp, sizeof(path_tmp), path_var, "bbs_top_menu.conf");
	if (write_text(path_tmp,
				   "%S_TOP10\n"
				   "Top10\n"
				   "%\n"
				   "%menu M_TOP10\n"
				   "title       0, 0, \"Top10\"\n"
				   "screen      2, 0, S_TOP10\n"
				   "@LOCATE_ARTICLE 4, 2, 0, 0, \"S1|1\", \"(1) Locate E2E\"\n"
				   "%\n") != 0)
	{
		goto cleanup;
	}

	path_join(path_tmp, sizeof(path_tmp), path_var, "bbs_top.txt");
	if (write_text(path_tmp, "e2e\n") != 0)
	{
		goto cleanup;
	}

	// gen_ex menu for S1, activated later by the SIGHUP reload
	path_join(path_tmp, sizeof(path_tmp), path_var, "gen_ex");
	if (mkdir(path_tmp, 0755) != 0)
	{
		goto cleanup;
	}
	{
		char gen_path[PATH_LEN_MAX];

		path_join(gen_path, sizeof(gen_path), path_tmp, "1");
		if (write_text(gen_path,
					   "#---------------------------------------------------------------------\n"
					   "%S_EX_DIR\n"
					   "%\n"
					   "#---------------------------------------------------------------------\n"
					   "%menu M_EX\n"
					   "title       0, 0, \"精华区 > E2E-Section\"\n"
					   "screen      0, 0, S_EX_DIR\n"
					   "page        0, 0, 0\n"
					   "@VIEW_EX_ARTICLE   0, 0, 0, 0, \"1\", \"\"\n"
					   "%\n") != 0)
		{
			goto cleanup;
		}
	}

	// Data files the daemon loads at startup
	{
		static const char *data_files[] = {
			"welcome.txt", "goodbye.txt", "eula.txt", "license.txt",
			"copyright.txt", "version.txt", "login_error.txt", "active_board.txt",
			"article_help.txt", "reader_help.txt", "user_help.txt", "mail_help.txt", "editor_help.txt"};
		char src[PATH_LEN_MAX];

		for (i = 0; i < (int)(sizeof(data_files) / sizeof(data_files[0])); i++)
		{
			if (find_source_file(data_files[i], src, sizeof(src)) != 0)
			{
				printf("FAIL: cannot find data/%s\n", data_files[i]);
				goto cleanup;
			}
			path_join(path_tmp, sizeof(path_tmp), path_data, data_files[i]);
			if (copy_file(src, path_tmp) != 0)
			{
				goto cleanup;
			}
		}

		// Write a deterministic multi-page EULA so the paging assertions do not depend on the
		// wording or length of the shipped sample. Seed rows get last_login_dt = NOW() before
		// the copy; backdate it so a slow setup cannot make its mtime later than the seeded
		// login and force every user through the EULA prompt. e2eold's 2020 login still
		// predates it.
		{
			struct utimbuf eula_tm;
			char eula_text[2048];
			size_t off = 0;
			int n;
			int line_no;

			n = snprintf(eula_text + off, sizeof(eula_text) - off, "%s\n", E2E_EULA_START);
			if (n < 0 || (size_t)n >= sizeof(eula_text) - off)
			{
				goto cleanup;
			}
			off += (size_t)n;
			for (line_no = 1; line_no <= E2E_EULA_LINE_COUNT; line_no++)
			{
				n = snprintf(eula_text + off, sizeof(eula_text) - off,
							 "E2E EULA line %d\n", line_no);
				if (n < 0 || (size_t)n >= sizeof(eula_text) - off)
				{
					goto cleanup;
				}
				off += (size_t)n;
			}
			n = snprintf(eula_text + off, sizeof(eula_text) - off, "%s\n", E2E_EULA_END);
			if (n < 0 || (size_t)n >= sizeof(eula_text) - off)
			{
				goto cleanup;
			}
			path_join(path_tmp, sizeof(path_tmp), path_data, "eula.txt");
			if (write_text(path_tmp, eula_text) != 0)
			{
				goto cleanup;
			}
			eula_tm.actime = eula_tm.modtime = time(NULL) - 86400;
			if (utime(path_tmp, &eula_tm) != 0)
			{
				printf("FAIL: cannot backdate data/eula.txt: %d\n", errno);
				goto cleanup;
			}
		}
	}

	// SSH host key: net_server refuses to start without a valid key even when the SSH port is 0
	{
		ssh_key key = NULL;

		path_join(path_tmp, sizeof(path_tmp), path_conf, "ssh_host_ed25519_key");
		// libssh 0.12 deprecated ssh_pki_generate() in favor of ssh_pki_generate_key()
#if LIBSSH_VERSION_INT >= SSH_VERSION_INT(0, 12, 0)
		if (ssh_pki_generate_key(SSH_KEYTYPE_ED25519, NULL, &key) != SSH_OK ||
			ssh_pki_export_privkey_file(key, NULL, NULL, NULL, path_tmp) != SSH_OK)
#else
		if (ssh_pki_generate(SSH_KEYTYPE_ED25519, 0, &key) != SSH_OK ||
			ssh_pki_export_privkey_file(key, NULL, NULL, NULL, path_tmp) != SSH_OK)
#endif
		{
			printf("FAIL: cannot generate an SSH host key\n");
			if (key != NULL)
			{
				ssh_key_free(key);
			}
			goto cleanup;
		}
		ssh_key_free(key);
	}

	// bbsd binary and the loadable bbs_net module
	path_join(path_bbsd, sizeof(path_bbsd), path_bin, "bbsd");
	{
		char resolved[PATH_MAX];

		snprintf(path_tmp, sizeof(path_tmp), "%s/src/bbsd", TOP_BUILDDIR);
		if (access(path_tmp, X_OK) == 0 && realpath(path_tmp, resolved) != NULL)
		{
			have_bbsd = 1;
		}
		else if (access("../src/bbsd", X_OK) == 0 && realpath("../src/bbsd", resolved) != NULL)
		{
			have_bbsd = 1;
		}
		if (!have_bbsd)
		{
			printf("FAIL: cannot find the bbsd binary in the build tree\n");
			goto cleanup;
		}
		if (symlink(resolved, path_bbsd) != 0)
		{
			printf("FAIL: symlink(%s): %d\n", path_bbsd, errno);
			goto cleanup;
		}
	}

	snprintf(path_libbbs_src, sizeof(path_libbbs_src), "%s/src/.libs/libbbs.so", TOP_BUILDDIR);
	{
		char resolved[PATH_MAX];

		if (access(path_libbbs_src, R_OK) == 0 && realpath(path_libbbs_src, resolved) != NULL)
		{
			path_join(path_tmp, sizeof(path_tmp), path_lib, "libbbs.so");
			if (copy_file(resolved, path_tmp) == 0)
			{
				have_libbbs = 1;
			}
		}
	}
	if (!have_libbbs)
	{
		printf("NOTE: libbbs.so not found in the build tree; the bbs_net part is skipped\n");
	}

	// Pick ports as close to startup as possible, and keep the fake-site listener on its own port
	{
		int tries;
		int ports_ok = 0;

		for (tries = 0; tries < 16 && !ports_ok; tries++)
		{
			bbsd_port = pick_free_port();
			ssh_port = pick_free_port();
			ws_port = pick_free_port();
			if (bbsd_port <= 0 || ssh_port <= 0 || ws_port <= 0 || ssh_port == bbsd_port || ws_port == bbsd_port ||
				ws_port == ssh_port)
			{
				continue;
			}
			fake_listen = open_loopback_listener(&fake_port);
			if (fake_listen < 0)
			{
				break;
			}
			if (fake_port != bbsd_port && fake_port != ssh_port && fake_port != ws_port)
			{
				ports_ok = 1;
			}
			else
			{
				close(fake_listen);
				fake_listen = -1;
			}
		}
		if (!ports_ok)
		{
			printf("FAIL: cannot pick distinct ports\n");
			goto cleanup;
		}
	}

	snprintf(text, sizeof(text),
			 "bbs_id LBBS-e2e\n"
			 "bbs_name E2EBBS\n"
			 "bbs_server 127.0.0.1\n"
			 "bbs_address 127.0.0.1\n"
			 "bbs_port %d\n"
			 "bbs_ssh_port %d\n"
			 "bbs_ws_port %d\n"
			 "bbs_editor_scroll_region 1\n"
			 "bbs_max_client 10\n"
			 "bbs_max_client_per_ip 10\n"
			 "bbs_start_dt 2003-12-31\n"
			 "bbs_sys_id 1\n"
			 "db_host %s\n"
			 "db_username %s\n"
			 "db_password %s\n"
			 "db_database %s\n"
			 "db_timezone +00:00\n",
			 bbsd_port, ssh_port, ws_port, db_host, db_user, db_password, db_database);
	path_join(path_tmp, sizeof(path_tmp), path_conf, "bbsd.conf");
	if (write_text(path_tmp, text) != 0)
	{
		goto cleanup;
	}

	snprintf(text, sizeof(text), "E2E      TestSite    127.0.0.1       %d  N   UTF-8\n", fake_port);
	path_join(path_tmp, sizeof(path_tmp), path_conf, "bbsnet.conf");
	if (write_text(path_tmp, text) != 0)
	{
		goto cleanup;
	}

	// Fake remote site
	fake_pid = fork();
	if (fake_pid == 0)
	{
		fake_site_child(fake_listen);
	}
	if (fake_pid < 0)
	{
		printf("FAIL: fork(fake site): %d\n", errno);
		goto cleanup;
	}
	close(fake_listen);
	fake_listen = -1;

	// Start the daemon
	path_join(path_tmp, sizeof(path_tmp), path_log, "out.log");
	bbsd_pid = spawn_bbsd(path_bbsd, path_tmp);
	if (bbsd_pid < 0)
	{
		printf("FAIL: fork(bbsd): %d\n", errno);
		goto cleanup;
	}
	{
		int exited = 0;
		int ready = wait_port_open(bbsd_port, CONNECT_TIMEOUT_MS, bbsd_pid, &exited);

		check_true(ready, "bbsd starts listening");
		if (!ready)
		{
			char out[2048];
			char err[2048];

			path_join(path_tmp, sizeof(path_tmp), path_log, "out.log");
			(void)read_file_head(path_tmp, out, sizeof(out));
			path_join(path_tmp, sizeof(path_tmp), path_log, "error.log");
			(void)read_file_head(path_tmp, err, sizeof(err));
			printf("  bbsd exited=%d, out=[%.600s], error=[%.600s]\n", exited, out, err);
			goto cleanup;
		}
	}
	sleep_ms(300);

	// Telnet client session
	client_fd = connect_tcp(bbsd_port);
	check_true(client_fd >= 0, "telnet client connects");
	if (client_fd < 0)
	{
		goto cleanup;
	}

	// Startup: charset, width mode, login
	check_true(wait_marker(client_fd, "[U]: ", 8000, NULL, 0), "charset selection prompt");
	step(client_fd, "U\r", 2, "[V]: ", 5000, "UTF-8 selection");
	step(client_fd, "F\r", 2, "guest", 5000, "fixed width selection");
	step(client_fd, "e2euser\r", 8,
		 "\xe8\xaf\xb7\xe8\xbe\x93\xe5\x85\xa5\xe5\xaf\x86\xe7\xa0\x81", 5000, "username prompt");
	step(client_fd, "e2epass\r", 8,
		 "\xe6\x8c\x89\xe4\xbb\xbb\xe6\x84\x8f\xe9\x94\xae", 8000, "login and welcome notice");
	step(client_fd, " ", 1, "(G) Quit", 5000, "main menu");

	// Section list: main -> group -> board
	send_pause(client_fd, "E", 1);
	step(client_fd, "\r", 1, "E2E-Section", 5000, "section group menu");
	step(client_fd, "\r", 1, "\xe2\x97\x8f Hello E2E", 5000, "section article list");

	// Edit the first article (own post): the editor opens with the stored content; Ctrl-X ends
	// editing, S saves and appends the modification notice
	step(client_fd, "E", 1, "Ctrl-X", 5000, "modify editor opens");
	step(client_fd, "\x18", 1, "(S)", 5000, "modify save prompt");
	step(client_fd, "S", 1,
		 "\xe6\x8c\x89\xe4\xbb\xbb\xe6\x84\x8f\xe9\x94\xae", 5000, "modify confirmation");
	step(client_fd, " ", 1, "\xe2\x97\x8f Hello E2E", 5000, "modified article returns to the list");

	// Navigate the article list (single article: keys must not lose the screen)
	send_pause(client_fd, "\x1b[B", 3);
	send_pause(client_fd, "\x1b[A", 3);
	send_pause(client_fd, "\x1b[6~", 4);
	send_pause(client_fd, "\x1b[5~", 4);
	step(client_fd, "\r", 1, "bold", 5000, "article reader renders LML");

	// Reply to the article: the default "Re: ..." title is accepted with Enter, then the
	// editor opens with the quoted body; Ctrl-X ends editing and S sends
	step(client_fd, "r", 1, "\xe5\x9b\x9e\xe5\xa4\x8d\xe6\x96\x87\xe7\xab\xa0\xe4\xba\x8e", 5000,
		 "reply options screen");
	step(client_fd, "\r", 1, "\xe5\x9b\x9e\xe5\xa4\x8d\xe6\x96\x87\xe7\xab\xa0\xe4\xba\x8e", 5000,
		 "default reply title accepted");
	step(client_fd, "\r", 1, "Ctrl-X", 5000, "reply editor opens");
	step(client_fd, "\x18", 1, "(S)", 5000, "reply send prompt");
	step(client_fd, "S\r", 2,
		 "\xe6\x8c\x89\xe4\xbb\xbb\xe6\x84\x8f\xe9\x94\xae", 8000, "reply sent confirmation");
	step(client_fd, " ", 1, "bold", 5000, "reply returns to the reader");

	// Back to the article list (moving off the only topic would leave the reader, so only Left)
	step(client_fd, "\x1b[D", 3, "\xe2\x97\x8f Hello E2E", 5000, "left returns to the article list");

	// Post a new article: title, post options, editor body, send, then the list shows it
	step(client_fd, "\x10", 1, "\xe6\xa0\x87\xe9\xa2\x98", 5000, "Ctrl-P opens the title prompt");
	step(client_fd, "Post Title\r", 11, "Enter", 5000, "post options screen");
	step(client_fd, "\r", 1, "Ctrl-X", 5000, "editor opens with the exit hint");
	step(client_fd, "Posted body line", 16, "Posted body line", 5000, "editor echoes the typed body");
	step(client_fd, "\x18", 1, "(S)", 5000, "Ctrl-X asks whether to send");
	step(client_fd, "S\r", 2,
		 "\xe6\x8c\x89\xe4\xbb\xbb\xe6\x84\x8f\xe9\x94\xae", 8000, "send confirmation");
	step(client_fd, " ", 1, "\xe2\x97\x8f Hello E2E", 8000, "board list redraws after send");

	// The loader publishes the new article on its next pass (~1 s); re-entering the board reads
	// the shared pool again instead of the snapshot this session opened
	step(client_fd, "\x1b[D", 3, "E2E-Section", 5000, "left returns to the section group");
	sleep_ms(2000);
	step(client_fd, "\r", 1, "Post Title", 5000, "board list shows the posted article");

	// Long article: Home selects the first row, Down the second (Long E2E)
	send_pause(client_fd, "\x1b[H", 3);
	send_pause(client_fd, "\x1b[B", 3);
	step(client_fd, "\r", 1, "Line-01 pagercontent", 5000, "long article first page");
	send_pause(client_fd, "\x1b[6~", 4);
	send_pause(client_fd, "\x1b[5~", 4);
	send_pause(client_fd, "\x1b[B", 3);
	send_pause(client_fd, "\x1b[A", 3);
	step(client_fd, "\x1b[F", 3, "Line-60 pagercontent", 5000, "End shows the article tail");
	step(client_fd, "\x1b[H", 3, "Line-01 pagercontent", 5000, "Home returns to the article head");
	step(client_fd, "\x1b[D", 3, "\xe2\x97\x8f Hello E2E", 5000, "left returns to the article list");

	// Excerption directory is closed in this section
	step(client_fd, "x", 1,
		 "\xe7\xb2\xbe\xe5\x8d\x8e\xe5\x8c\xba\xe6\x9c\xaa\xe5\xbc\x80\xe6\x94\xbe", 5000,
		 "excerption directory closed notice");
	step(client_fd, " ", 1, "\xe2\x97\x8f Hello E2E", 5000, "closed excerption returns to the list");

	// Favorite the first article (Home selects row 0), then delete the reply (row 2)
	send_pause(client_fd, "\x1b[H", 3);
	send_pause(client_fd, "F", 1);
	send_pause(client_fd, "\x1b[B", 3);
	send_pause(client_fd, "\x1b[B", 3);
	step(client_fd, "d", 1,
		 "\xe7\x9c\x9f\xe7\x9a\x84\xe8\xa6\x81\xe5\x88\xa0\xe9\x99\xa4", 5000, "delete confirmation");
	step(client_fd, "Y", 1,
		 "\xe6\x8c\x89\xe4\xbb\xbb\xe6\x84\x8f\xe9\x94\xae", 5000, "delete confirmation notice");
	step(client_fd, " ", 1, "\xe2\x97\x8f Hello E2E", 5000, "deleted reply returns to the list");

	step(client_fd, "\x1b[D", 3, "E2E-Section", 5000, "left returns to the section group");
	step(client_fd, "\x1b[D", 3, "(G) Quit", 5000, "left returns to the main menu");

	// User list and online list
	send_pause(client_fd, "I", 1);
	step(client_fd, "\r", 1, "(U) Users", 5000, "info menu");
	step(client_fd, "\r", 1, "E2EUser", 5000, "user list shows the seeded user");
	send_pause(client_fd, "\x1b[B", 3);
	send_pause(client_fd, "\x1b[A", 3);
	send_pause(client_fd, "\x1b[6~", 4);
	send_pause(client_fd, "\x1b[5~", 4);
	step(client_fd, "s", 1, "\xe6\x9f\xa5\xe6\x89\xbe\xe8\xb0\x81", 5000, "user search prompt");
	step(client_fd, "e2eu\r", 5, "\xe4\xb8\x8a\xe7\xab\x99", 5000, "search shows the user detail");
	step(client_fd, " ", 1, "E2EUser", 5000, "user detail returns to the user list");
	step(client_fd, "\x1b[D", 3, "(U) Users", 5000, "left returns to the info menu");
	send_pause(client_fd, "O", 1);
	step(client_fd, "\r", 1, "e2euser", 5000, "online user list shows the session");
	send_pause(client_fd, "\x1b[B", 3);
	send_pause(client_fd, "\x1b[A", 3);
	step(client_fd, "\x1b[D", 3, "(U) Users", 5000, "left returns to the info menu");
	send_pause(client_fd, "F", 1);
	step(client_fd, "\r", 1, "Hello E2E", 5000, "favorite list shows the favorited topic");
	step(client_fd, "\x1b[D", 3, "(U) Users", 5000, "left returns from the favorite list");
	send_pause(client_fd, "N", 1);
	step(client_fd, "\r", 1, "Ctrl-X", 5000, "intro editor opens");
	step(client_fd, "E2E intro line", 14, "E2E intro line", 5000, "intro text is typed in the editor");
	step(client_fd, "\x18", 1, "(S)", 5000, "intro save prompt");
	step(client_fd, "S\r", 2,
		 "\xe6\x8c\x89\xe4\xbb\xbb\xe6\x84\x8f\xe9\x94\xae", 5000, "intro save confirmation");
	step(client_fd, " ", 1, "(U) Users", 5000, "intro returns to the info menu");
	send_pause(client_fd, "G", 1);
	step(client_fd, "\r", 1,
		 "\xe8\xaf\xb7\xe8\xbe\x93\xe5\x85\xa5\xe9\x9c\x80\xe8\xa6\x81\xe7\xbc\x96\xe8\xbe\x91\xe7\x9a\x84"
		 "\xe7\xad\xbe\xe5\x90\x8d\xe6\xa1\xa3\xe7\xbc\x96\xe5\x8f\xb7", 5000, "sign slot prompt");
	step(client_fd, "1\r", 2, "Ctrl-X", 5000, "sign editor opens");
	step(client_fd, "E2E sign line", 13, "E2E sign line", 5000, "sign text is typed in the editor");
	step(client_fd, "\x18", 1, "(S)", 5000, "sign save prompt");
	step(client_fd, "S\r", 2,
		 "\xe6\x8c\x89\xe4\xbb\xbb\xe6\x84\x8f\xe9\x94\xae", 5000, "sign save confirmation");
	step(client_fd, " ", 1, "(U) Users", 5000, "sign returns to the info menu");
	send_pause(client_fd, "S", 1);
	step(client_fd, "\r", 1, "\xe2\x97\x8f Hello E2E", 5000, "locate action opens the section article list");
	step(client_fd, "\x1b[D", 3, "(U) Users", 5000, "left returns from locate to the info menu");
	send_pause(client_fd, "D", 1);
	step(client_fd, "\r", 1,
		 "\xe8\xaf\xb7\xe8\xbe\x93\xe5\x85\xa5\xe9\x9c\x80\xe8\xa6\x81\xe7\xbc\x96\xe8\xbe\x91\xe7\x9a\x84"
		 "\xe6\x96\x87\xe4\xbb\xb6\xe7\xbc\x96\xe5\x8f\xb7", 5000, "data manager asks for a file number");
	step(client_fd, "0\r", 2, "(U) Users", 5000, "invalid data file number returns to the info menu");
	check_true(run_sql(db, "UPDATE section_config SET ex_menu_tm = NOW() WHERE SID = 1") == 0,
			   "set section gen_ex timestamp");
	send_pause(client_fd, "R", 1);
	step(client_fd, "\r", 1, "已发送指令", 5000, "reloadconf reports the signal");
	step(client_fd, " ", 1, "(U) Users", 5000, "reloadconf returns to the info menu");
	sleep_ms(400);
	send_pause(client_fd, "T", 1);
	step(client_fd, "\r", 1, "(1) Locate E2E", 5000, "top10 menu opens with its item");
	step(client_fd, "\x1b[D", 3, "(U) Users", 5000, "left closes the top10 menu");
	send_pause(client_fd, "V", 1);
	step(client_fd, "\r", 1, "\xe6\x9b\xb4\xe6\x96\xb0\xe6\x97\xa5\xe5\xbf\x97", 5000, "version pager opens");
	step(client_fd, "\x1b[F", 3,
		 "\xe6\x8c\x89\xe4\xbb\xbb\xe6\x84\x8f\xe9\x94\xae", 5000, "version reaches its end");
	step(client_fd, " ", 1, "(U) Users", 5000, "version returns to the info menu");
	step(client_fd, "\x1b[D", 3, "(G) Quit", 5000, "left returns to the main menu");

	// Open the gen_ex directory loaded by the SIGHUP reload and read its excerption article
	send_pause(client_fd, "E", 1);
	step(client_fd, "\r", 1, "E2E-Section", 5000, "section group re-entered for ex directory");
	step(client_fd, "\r", 1, "\xe2\x97\x8f Hello E2E", 5000, "article list re-entered for ex directory");
	step(client_fd, "x", 1, "Hello E2E", 5000, "open gen_ex directory");
	step(client_fd, "\r", 1, "bold", 5000, "view excerption article from the directory");
	step(client_fd, "\x1b[D", 3, "Hello E2E", 5000, "left returns from reader to the ex menu");
	step(client_fd, "\x1b[D", 3, "\xe2\x97\x8f Hello E2E", 5000, "left closes the ex menu");
	step(client_fd, "\x1b[D", 3, "E2E-Section", 5000, "left returns to the section group");
	step(client_fd, "\x1b[D", 3, "(G) Quit", 5000, "left returns to the main menu before the hopper");

	// Station hopper: menu navigation and relay to the fake remote site
	if (have_libbbs)
	{
		send_pause(client_fd, "S", 1);
		step(client_fd, "\r", 1, "(N) Net", 5000, "service menu");
		step(client_fd, "\r", 1, "TestSite", 5000, "bbs_net station menu");

		send_pause(client_fd, "\x1b[C", 3);
		send_pause(client_fd, "\x1b[D", 3);
		send_pause(client_fd, "\x1b[B", 3);
		send_pause(client_fd, "\x1b[A", 3);

		step(client_fd, "\r", 1, "REMOTE_BANNER", 10000, "relay connects and shows the remote banner");
		step(client_fd, "PING\r", 5, "PONG", 5000, "client input reaches the remote site");
		step(client_fd, "QUIT\r", 5, "BYE", 5000, "remote reply reaches the client");
		step(client_fd, NULL, 0, "TestSite", 8000, "relay returns to the station menu");
		step(client_fd, "\x03", 1, "(N) Net", 5000, "Ctrl+C leaves the station menu");
		step(client_fd, "\x1b[D", 3, "(G) Quit", 5000, "left returns to the main menu");
	}

	// Logout
	send_pause(client_fd, "G", 1);
	step(client_fd, "\r", 1,
		 "\xe6\x8c\x89\xe4\xbb\xbb\xe6\x84\x8f\xe9\x94\xae", 5000, "goodbye notice");
	send_pause(client_fd, " ", 1);
	check_true(wait_eof(client_fd, 5000), "session closes after logout");
	close(client_fd);
	client_fd = -1;
	sleep_ms(200);

	// Kill the loader child and verify the daemon relaunches it
	{
		pid_t old_loader;
		pid_t new_loader = -1;
		long long deadline;

		sleep_ms(500);
		old_loader = find_first_child(bbsd_pid);
		check_true(old_loader > 0, "loader child process is present");
		if (old_loader > 0)
		{
			check_true(kill(old_loader, SIGKILL) == 0, "loader child is killed");
			deadline = monotonic_ms() + 8000;
			while (monotonic_ms() < deadline)
			{
				sleep_ms(100);
				new_loader = find_first_child(bbsd_pid);
				if (new_loader > 0 && new_loader != old_loader)
				{
					break;
				}
				new_loader = -1;
			}
			check_true(new_loader > 0 && new_loader != old_loader, "loader is relaunched after being killed");
		}
		sleep_ms(500);
	}

	// Authentication failures over telnet
	{
		// Wrong password once, then the correct password in the same session
		if (open_telnet_login(bbsd_port, &client_fd) == 0)
		{
			step(client_fd, "e2euser\r", 8, "请输入密码", 5000, "retry username prompt");
			step(client_fd, "wrongpass\r", 10, "错误的用户名或密码", 5000, "wrong password is reported");
			step(client_fd, "e2euser\r", 8, "请输入密码", 5000, "retry password prompt");
			step(client_fd, "e2epass\r", 8,
				 "\xe6\x8c\x89\xe4\xbb\xbb\xe6\x84\x8f\xe9\x94\xae", 8000,
				 "correct password after retry logs in");
			step(client_fd, " ", 1, "(G) Quit", 5000, "retry login reaches the main menu");
			send_pause(client_fd, "G", 1);
			step(client_fd, "\r", 1,
				 "\xe6\x8c\x89\xe4\xbb\xbb\xe6\x84\x8f\xe9\x94\xae", 5000, "retry logout notice");
			send_pause(client_fd, " ", 1);
			check_true(wait_eof(client_fd, 5000), "retry session closes after logout");
			close(client_fd);
			client_fd = -1;
			sleep_ms(200);
		}

		// Three wrong passwords lock the account
		if (open_telnet_login(bbsd_port, &client_fd) == 0)
		{
			for (int attempt = 0; attempt < 3; attempt++)
			{
				step(client_fd, "e2elock\r", 8, "请输入密码", 5000, "lock test username");
				if (attempt < 2)
				{
					step(client_fd, "wrongp\r", 7, "错误的用户名或密码", 5000, "wrong password is reported");
				}
				else
				{
					step(client_fd, "wrongp\r", 7, "曾经有三次输入密码", 5000,
						 "third failure shows the login error notice");
				}
			}
			send_pause(client_fd, " ", 1);
			check_true(wait_eof(client_fd, 5000), "failed login session closes");
			close(client_fd);
			client_fd = -1;
			sleep_ms(200);
		}
		if (open_telnet_login(bbsd_port, &client_fd) == 0)
		{
			step(client_fd, "e2elock\r", 8, "请输入密码", 5000, "locked account username");
			step(client_fd, "e2epass\r", 8, "账户存在多次失败登陆尝试", 5000, "locked account is refused");
			close(client_fd);
			client_fd = -1;
			sleep_ms(200);
		}

		// Too many recent failures from the same subnet block every account
		{
			char sql[2048];
			size_t off = 0;

			off += (size_t)snprintf(sql + off, sizeof(sql) - off,
									"INSERT INTO user_err_login_log (username, password, login_dt, login_ip) VALUES ");
			for (int k = 0; k < 10 && off + 96 < sizeof(sql); k++)
			{
				off += (size_t)snprintf(sql + off, sizeof(sql) - off,
										"%s('e2esrc%d', 'wrongpass', NOW(), '127.0.0.1')",
										k == 0 ? "" : ",", k);
			}
			check_true(run_sql(db, sql) == 0, "synthetic failed login rows are seeded");
			if (open_telnet_login(bbsd_port, &client_fd) == 0)
			{
				step(client_fd, "e2euser\r", 8, "请输入密码", 5000, "source limit username");
				step(client_fd, "e2epass\r", 8, "来源存在多次失败登陆尝试", 5000,
					 "source failure limit blocks login");
				close(client_fd);
				client_fd = -1;
				sleep_ms(200);
			}
			check_true(run_sql(db, "DELETE FROM user_err_login_log WHERE username LIKE 'e2esrc%'") == 0,
					   "synthetic failed login rows are removed");
		}

		// Disabled login, expired account, moderator over telnet and the registration notice
		if (open_telnet_login(bbsd_port, &client_fd) == 0)
		{
			step(client_fd, "e2edeny\r", 8, "请输入密码", 5000, "disabled user username");
			step(client_fd, "e2epass\r", 8, "无权登陆", 5000, "p_login=0 user is refused");
			close(client_fd);
			client_fd = -1;
			sleep_ms(200);
		}
		if (open_telnet_login(bbsd_port, &client_fd) == 0)
		{
			step(client_fd, "e2edead\r", 8, "请输入密码", 5000, "expired account username");
			step(client_fd, "e2epass\r", 8, "永远离开了我们的世界", 5000, "expired life account is refused");
			close(client_fd);
			client_fd = -1;
			sleep_ms(200);
		}
		if (open_telnet_login(bbsd_port, &client_fd) == 0)
		{
			step(client_fd, "e2emod\r", 7, "请输入密码", 5000, "moderator telnet username");
			step(client_fd, "e2epass\r", 8, "必须使用SSH方式登录", 5000, "moderator is refused on telnet");
			close(client_fd);
			client_fd = -1;
			sleep_ms(200);
		}
		if (open_telnet_login(bbsd_port, &client_fd) == 0)
		{
			step(client_fd, "new\r", 4, "填写注册单前", 5000, "new user opens the registration EULA");
			step(client_fd, " ", 1, E2E_EULA_START, 5000, "registration EULA text opens");
			step(client_fd, "\x1b[F", 3, "按任意键继续", 5000, "registration EULA text reaches its end");
			step(client_fd, " ", 1, "是否接受", 5000, "registration EULA accept prompt");
			step(client_fd, "A", 1, "新用户注册", 5000, "EULA acceptance opens the registration form");
			close(client_fd);
			client_fd = -1;
			sleep_ms(200);
		}

		// Telnet registration success -> email temporary password -> login -> change password
		if (open_telnet_login(bbsd_port, &client_fd) == 0)
		{
			char email_body[4096];
			char temp_password[16] = "";
			char send_buf[32];
			char sql[512];

			step(client_fd, "new\r", 4, "填写注册单前", 5000, "telnet registration EULA intro");
			step(client_fd, " ", 1, E2E_EULA_START, 5000, "telnet registration EULA text opens");
			step(client_fd, "\x1b[F", 3, "按任意键继续", 5000, "telnet registration EULA text ends");
			step(client_fd, " ", 1, "是否接受", 5000, "telnet registration EULA accept prompt");
			step(client_fd, "A", 1, "新用户注册", 5000, "telnet registration form opens");
			step(client_fd, "e2ereg1\r", 8, "昵称: ", 5000, "telnet registration username");
			step(client_fd, "RegOne\r", 7, "姓名: ", 5000, "telnet registration nickname");
			step(client_fd, "RegOne\r", 7, "性别(M-男/F-女): ", 5000, "telnet registration realname");
			step(client_fd, "M\r", 2, "公开性别?(Y/n) ", 5000, "telnet registration gender");
			step(client_fd, "Y\r", 2, "邮件地址: ", 5000, "telnet registration public gender");
			step(client_fd, "e2ereg1@example.com\r", 20, "出生日期(YYYY-MM-DD): ", 5000,
				 "telnet registration email");
			step(client_fd, "2000-01-01\r", 11, "QQ号码(可留空): ", 5000, "telnet registration birthday");
			step(client_fd, "123456\r", 7, "注册成功", 5000, "telnet registration succeeds");
			sleep_ms(250);
			send_pause(client_fd, " ", 1);
			check_true(wait_eof(client_fd, 5000), "telnet registration session closes after success prompt");
			close(client_fd);
			client_fd = -1;
			sleep_ms(200);

			check_true(query_string(db, "SELECT body FROM email WHERE toemail = 'e2ereg1@example.com' "
										 "ORDER BY ID DESC LIMIT 1", email_body, sizeof(email_body)) == 0,
					   "telnet registration queues an email");
			check_true(extract_temp_password(email_body, temp_password, sizeof(temp_password)) == 0,
					   "telnet registration email contains a 10-character temporary password");
			snprintf(sql, sizeof(sql),
					 "SELECT COUNT(*) FROM user_list WHERE username = 'e2ereg1' "
					 "AND temp_password = SHA2('%s', 256) AND password = '' AND verified = 0",
					 temp_password);
			check_true(query_long(db, sql) == 1,
					   "telnet registration stores the emailed temporary password hashed");

			check_true(open_telnet_login(bbsd_port, &client_fd) == 0, "telnet temp password login connects");
			step(client_fd, "e2ereg1\r", 8, "请输入密码", 5000, "telnet temp password username prompt");
			snprintf(send_buf, sizeof(send_buf), "%s\r", temp_password);
			step(client_fd, send_buf, strlen(send_buf), "请输入新密码", 5000,
				 "telnet temporary password login opens password change");
			step(client_fd, "weak\r", 5, "新密码不符合格式或复杂性要求", 5000,
				 "telnet rejects a weak new password");
			step(client_fd, "Abcd1234\r", 9, "再次输入新密码", 5000,
				 "telnet new password is accepted for confirmation");
			step(client_fd, "Wrong1234\r", 10, "两次输入的密码不一致", 5000,
				 "telnet mismatched confirmation is rejected");
			step(client_fd, "Abcd1234\r", 9, "再次输入新密码", 5000,
				 "telnet mismatch restarts the new password field");
			step(client_fd, "Abcd1234\r", 9, "密码修改成功", 5000, "telnet password change succeeds");
			sleep_ms(250);
			send_pause(client_fd, " ", 1);
			check_true(wait_eof(client_fd, 5000), "telnet temp password session closes after password change");
			close(client_fd);
			client_fd = -1;
			sleep_ms(200);

			check_true(query_long(db, "SELECT COUNT(*) FROM user_list WHERE username = 'e2ereg1' "
									  "AND password = SHA2('Abcd1234', 256) AND temp_password = '' "
									  "AND verified = 1") == 1,
					   "telnet password change updates the permanent password");
			check_true(query_long(db, "SELECT COUNT(*) FROM user_pubinfo p JOIN user_list u ON u.UID = p.UID "
									  "WHERE u.username = 'e2ereg1' AND p.life >= 150") == 1,
					   "telnet password change raises life to at least 150");
			check_true(query_long(db, "SELECT COUNT(*) FROM user_login_log l JOIN user_list u ON u.UID = l.UID "
									  "WHERE u.username = 'e2ereg1'") == 1,
					   "telnet password change records a login log");
		}
	}

	// A user whose previous login predates the EULA is asked to accept it and sent back to log in
	client_fd = connect_tcp(bbsd_port);
	check_true(client_fd >= 0, "EULA session connects");
	if (client_fd >= 0)
	{
		check_true(wait_marker(client_fd, "[U]: ", 8000, NULL, 0), "EULA charset prompt");
		step(client_fd, "U\r", 2, "[V]: ", 5000, "EULA UTF-8 selection");
		step(client_fd, "F\r", 2, "guest", 5000, "EULA fixed width selection");
		step(client_fd, "e2eold\r", 8,
			 "\xe8\xaf\xb7\xe8\xbe\x93\xe5\x85\xa5\xe5\xaf\x86\xe7\xa0\x81", 5000, "EULA username");
		step(client_fd, "e2epass\r", 8,
			 "\xe6\x8c\x89\xe4\xbb\xbb\xe6\x84\x8f\xe9\x94\xae", 8000, "EULA update notice");
		step(client_fd, " ", 1, E2E_EULA_START, 5000, "EULA agreement text opens");
		step(client_fd, "\x1b[F", 3,
			 "\xe6\x8c\x89\xe4\xbb\xbb\xe6\x84\x8f\xe9\x94\xae", 5000, "EULA text reaches its end");
		step(client_fd, " ", 1, "\xe6\x98\xaf\xe5\x90\xa6\xe6\x8e\xa5\xe5\x8f\x97", 5000, "EULA accept prompt");
		step(client_fd, "A", 1,
			 "\xe6\x8c\x89\xe4\xbb\xbb\xe6\x84\x8f\xe9\x94\xae", 5000, "EULA accepted notice");
		send_pause(client_fd, " ", 1);
		check_true(wait_eof(client_fd, 5000), "EULA session closes after acceptance");
		close(client_fd);
		client_fd = -1;
		sleep_ms(200);
	}

	// Guest login skips the password and gets the shared guest privileges
	client_fd = connect_tcp(bbsd_port);
	check_true(client_fd >= 0, "guest session connects");
	if (client_fd >= 0)
	{
		check_true(wait_marker(client_fd, "[U]: ", 8000, NULL, 0), "guest charset prompt");
		step(client_fd, "U\r", 2, "[V]: ", 5000, "guest UTF-8 selection");
		step(client_fd, "F\r", 2, "guest", 5000, "guest fixed width selection");
		step(client_fd, "guest\r", 6,
			 "\xe6\x8c\x89\xe4\xbb\xbb\xe6\x84\x8f\xe9\x94\xae", 8000, "guest login notice");
		step(client_fd, " ", 1, "(G) Quit", 5000, "guest main menu");
		send_pause(client_fd, "G", 1);
		step(client_fd, "\r", 1,
			 "\xe6\x8c\x89\xe4\xbb\xbb\xe6\x84\x8f\xe9\x94\xae", 5000, "guest goodbye notice");
		send_pause(client_fd, " ", 1);
		check_true(wait_eof(client_fd, 5000), "guest session closes after logout");
		close(client_fd);
		client_fd = -1;
		sleep_ms(200);
	}

	// SSH session as a section moderator: charset and width prompts still run, then the
	// SSH welcome; resize the pty and toggle excerption on the first article twice
	{
		struct ssh_client sc;

		check_true(ssh_password_auth(ssh_port, "e2emod", "badpass") != 0, "SSH rejects a wrong password");
		check_true(ssh_open(ssh_port, "e2emod", "e2epass", &sc) == 0, "SSH client connects and authenticates");
		if (sc.session != NULL)
		{
			check_true(ssh_wait_marker(&sc, "[U]: ", 8000, NULL, 0), "SSH charset prompt");
			ssh_step(&sc, "U\r", 2, "[V]: ", 5000, "SSH UTF-8 selection");
			ssh_step(&sc, "F\r", 2,
					 "ssh\xe6\x96\xb9\xe5\xbc\x8f\xe8\xae\xbf\xe9\x97\xae", 8000,
					 "SSH welcome notice");
			ssh_step(&sc, " ", 1,
					 "\xe6\x8c\x89\xe4\xbb\xbb\xe6\x84\x8f\xe9\x94\xae", 5000, "SSH top notice");
			ssh_step(&sc, " ", 1, "(G) Quit", 5000, "SSH main menu");

			ssh_send_pause(&sc, "E", 1);
			ssh_step(&sc, "\r", 1, "E2E-Section", 5000, "SSH section group menu");
			ssh_step(&sc, "\r", 1, "\xe2\x97\x8f Hello E2E", 5000, "SSH section article list");

			// Toggle excerption on the first article: on then off
			ssh_send_pause(&sc, "m", 1);
			sleep_ms(300);
			ssh_send_pause(&sc, "m", 1);
			sleep_ms(300);

			{
				ssh_channel extra = ssh_channel_new(sc.session);

				check_true(extra != NULL && ssh_channel_open_session(extra) != SSH_OK,
						   "SSH refuses a second channel on the same session");
				if (extra != NULL)
				{
					ssh_channel_free(extra);
				}
			}

			// Notify the requested pty size change; the menu is redrawn at the new size
			check_true(ssh_channel_request_pty_size(sc.channel, "xterm", 100, 30) == SSH_OK,
					   "SSH window-change request is accepted");
			ssh_step(&sc, NULL, 0, "\x1b[30;0H", 5000, "SSH resize redraws the list at 30 rows");

			ssh_send_pause(&sc, "\x1b[D", 3);
			ssh_step(&sc, NULL, 0, "E2E-Section", 5000, "SSH left returns to the section group");
			ssh_send_pause(&sc, "\x1b[D", 3);
			ssh_step(&sc, NULL, 0, "(G) Quit", 5000, "SSH left returns to the main menu");

			ssh_send_pause(&sc, "G", 1);
			ssh_step(&sc, "\r", 1,
					 "\xe6\x8c\x89\xe4\xbb\xbb\xe6\x84\x8f\xe9\x94\xae", 5000, "SSH goodbye notice");
			ssh_send_pause(&sc, " ", 1);
			check_true(ssh_wait_eof(&sc, 5000), "SSH session closes after logout");
			ssh_close(&sc);
			sleep_ms(200);
		}
	}

	// SSH guest login bypasses password authentication and gets the guest menu
	{
		struct ssh_client sc;

		check_true(ssh_open(ssh_port, "guest", "ignored", &sc) == 0, "SSH guest authenticates without a password");
		if (sc.session != NULL)
		{
			check_true(ssh_wait_marker(&sc, "[U]: ", 8000, NULL, 0), "SSH guest charset prompt");
			ssh_step(&sc, "U\r", 2, "[V]: ", 5000, "SSH guest UTF-8 selection");
			ssh_step(&sc, "F\r", 2, "ssh\xe6\x96\xb9\xe5\xbc\x8f\xe8\xae\xbf\xe9\x97\xae", 8000,
					 "SSH guest welcome notice");
			ssh_step(&sc, " ", 1,
					 "\xe6\x8c\x89\xe4\xbb\xbb\xe6\x84\x8f\xe9\x94\xae", 5000, "SSH guest top notice");
			ssh_step(&sc, " ", 1, "(G) Quit", 5000, "SSH guest main menu");
			ssh_send_pause(&sc, "G", 1);
			ssh_step(&sc, "\r", 1,
					 "\xe6\x8c\x89\xe4\xbb\xbb\xe6\x84\x8f\xe9\x94\xae", 5000, "SSH guest goodbye notice");
			ssh_send_pause(&sc, " ", 1);
			check_true(ssh_wait_eof(&sc, 5000), "SSH guest session closes after logout");
			ssh_close(&sc);
			sleep_ms(200);
		}
	}

	// SSH user "new" with any password enters the registration flow
	{
		struct ssh_client sc;

		check_true(ssh_open(ssh_port, "new", "anything", &sc) == 0, "SSH new user authenticates with any password");
		if (sc.session != NULL)
		{
			check_true(ssh_wait_marker(&sc, "[U]: ", 8000, NULL, 0), "SSH new user charset prompt");
			ssh_step(&sc, "U\r", 2, "[V]: ", 5000, "SSH new user UTF-8 selection");
			ssh_step(&sc, "F\r", 2, "填写注册单前", 5000, "SSH new user opens the registration EULA");
			ssh_step(&sc, " ", 1, E2E_EULA_START, 5000, "SSH registration EULA text opens");
			ssh_step(&sc, "\x1b[F", 3, "按任意键继续", 5000, "SSH registration EULA text reaches its end");
			ssh_step(&sc, " ", 1, "是否接受", 5000, "SSH registration EULA accept prompt");
			ssh_step(&sc, "A", 1, "新用户注册", 5000, "SSH EULA acceptance opens the registration form");
			ssh_close(&sc);
			sleep_ms(200);
		}
	}

	// SSH registration success -> email temporary password -> new SSH login -> change password
	{
		struct ssh_client sc;
		char email_body[4096];
		char temp_password[16] = "";
		char sql[512];

		check_true(ssh_open(ssh_port, "new", "anything", &sc) == 0,
				   "SSH registration user authenticates as new");
		if (sc.session != NULL)
		{
			check_true(ssh_wait_marker(&sc, "[U]: ", 8000, NULL, 0), "SSH registration charset prompt");
			ssh_step(&sc, "U\r", 2, "[V]: ", 5000, "SSH registration UTF-8 selection");
			ssh_step(&sc, "F\r", 2, "填写注册单前", 5000, "SSH registration EULA intro");
			ssh_step(&sc, " ", 1, E2E_EULA_START, 5000, "SSH registration EULA text opens");
			ssh_step(&sc, "\x1b[F", 3, "按任意键继续", 5000, "SSH registration EULA text ends");
			ssh_step(&sc, " ", 1, "是否接受", 5000, "SSH registration EULA accept prompt");
			ssh_step(&sc, "A", 1, "新用户注册", 5000, "SSH registration form opens");
			ssh_step(&sc, "e2ereg2\r", 8, "昵称: ", 5000, "SSH registration username");
			ssh_step(&sc, "RegTwo\r", 7, "姓名: ", 5000, "SSH registration nickname");
			ssh_step(&sc, "RegTwo\r", 7, "性别(M-男/F-女): ", 5000, "SSH registration realname");
			ssh_step(&sc, "M\r", 2, "公开性别?(Y/n) ", 5000, "SSH registration gender");
			ssh_step(&sc, "Y\r", 2, "邮件地址: ", 5000, "SSH registration public gender");
			ssh_step(&sc, "e2ereg2@example.com\r", 20, "出生日期(YYYY-MM-DD): ", 5000,
					 "SSH registration email");
			ssh_step(&sc, "2000-01-01\r", 11, "QQ号码(可留空): ", 5000, "SSH registration birthday");
			ssh_step(&sc, "123456\r", 7, "注册成功", 5000, "SSH registration succeeds");
			sleep_ms(250);
			ssh_send_pause(&sc, " ", 1);
			check_true(ssh_wait_eof(&sc, 5000),
					   "SSH registration session closes after success prompt");
			ssh_close(&sc);
			sleep_ms(300);
		}

		check_true(query_string(db, "SELECT body FROM email WHERE toemail = 'e2ereg2@example.com' "
									 "ORDER BY ID DESC LIMIT 1", email_body, sizeof(email_body)) == 0,
				   "SSH registration queues an email");
		check_true(extract_temp_password(email_body, temp_password, sizeof(temp_password)) == 0,
				   "SSH registration email contains a 10-character temporary password");
		snprintf(sql, sizeof(sql),
				 "SELECT COUNT(*) FROM user_list WHERE username = 'e2ereg2' "
				 "AND temp_password = SHA2('%s', 256) AND password = '' AND verified = 0",
				 temp_password);
		check_true(query_long(db, sql) == 1,
				   "SSH registration stores the emailed temporary password hashed");

		check_true(ssh_open(ssh_port, "e2ereg2", temp_password, &sc) == 0,
				   "SSH login with the emailed temporary password authenticates");
		if (sc.session != NULL)
		{
			check_true(ssh_wait_marker(&sc, "[U]: ", 8000, NULL, 0), "SSH temp login charset prompt");
			ssh_step(&sc, "U\r", 2, "[V]: ", 5000, "SSH temp login UTF-8 selection");
			ssh_step(&sc, "F\r", 2, "请输入新密码", 5000,
					 "SSH temporary password login opens password change");
			ssh_step(&sc, "Xyzw9876\r", 9, "再次输入新密码", 5000,
					 "SSH new password is accepted for confirmation");
			ssh_step(&sc, "Xyzw9876\r", 9, "密码修改成功", 5000, "SSH password change succeeds");
			sleep_ms(250);
			ssh_send_pause(&sc, " ", 1);
			check_true(ssh_wait_eof(&sc, 5000), "SSH password change session closes afterwards");
			ssh_close(&sc);
		}

		check_true(query_long(db, "SELECT COUNT(*) FROM user_list WHERE username = 'e2ereg2' "
								  "AND password = SHA2('Xyzw9876', 256) AND temp_password = '' "
								  "AND verified = 1") == 1,
				   "SSH password change updates the permanent password");
		check_true(query_long(db, "SELECT COUNT(*) FROM user_pubinfo p JOIN user_list u ON u.UID = p.UID "
								  "WHERE u.username = 'e2ereg2' AND p.life >= 150") == 1,
				   "SSH password change raises life to at least 150");
		check_true(query_long(db, "SELECT COUNT(*) FROM user_login_log l JOIN user_list u ON u.UID = l.UID "
								  "WHERE u.username = 'e2ereg2'") == 1,
				   "SSH password change records a login log");
	}

	// WebSocket handshake rejects malformed requests
	{
		static const struct
		{
			const char *req;
			const char *marker;
			const char *what;
		} cases[] = {
			{"POST / HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n", "405 Method Not Allowed",
			 "WS rejects a non-GET handshake"},
			{"GET / HTTP/1.1\r\nHost: 127.0.0.1\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n\r\n",
			 "400 Bad Request", "WS rejects a handshake without a key"},
			{"GET / HTTP/1.1\r\nHost: 127.0.0.1\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
			 "Sec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\nSec-WebSocket-Version: 12\r\n\r\n",
			 "426 Upgrade Required", "WS rejects an unsupported version"},
		};

		for (i = 0; i < (int)(sizeof(cases) / sizeof(cases[0])); i++)
		{
			int hfd = connect_tcp(ws_port);

			check_true(hfd >= 0, "WS bad handshake connects");
			if (hfd >= 0)
			{
				if (write_all(hfd, cases[i].req, strlen(cases[i].req)) == 0)
				{
					check_true(wait_marker(hfd, cases[i].marker, 5000, NULL, 0), cases[i].what);
				}
				else
				{
					check_true(0, cases[i].what);
				}
				close(hfd);
			}
		}
	}

	// WebSocket session: handshake, password login over masked frames, section list, resize
	// control message and logout
	{
		struct ws_client wc;

		check_true(ws_connect(ws_port, &wc) == 0, "WebSocket handshake succeeds");
		if (wc.fd >= 0)
		{
			check_true(ws_wait_marker(&wc, "guest", 8000, NULL, 0), "WS login prompt");
			ws_step(&wc, "e2euser\r", 8, 0x2,
					"\xe8\xaf\xb7\xe8\xbe\x93\xe5\x85\xa5\xe5\xaf\x86\xe7\xa0\x81", 5000,
					"WS username prompt");
			ws_step(&wc, "e2epass\r", 8, 0x2,
					"\xe6\x8c\x89\xe4\xbb\xbb\xe6\x84\x8f\xe9\x94\xae", 8000, "WS login notice");
			ws_step(&wc, " ", 1, 0x2, "(G) Quit", 5000, "WS main menu");

			ws_step(&wc, "resize:100x30", 13, 0x1, "(G) Quit", 5000, "WS resize control redraws the menu");

			ws_send_pause(&wc, "E", 1);
			ws_step(&wc, "\r", 1, 0x2, "E2E-Section", 5000, "WS section group menu");
			ws_step(&wc, "\r", 1, 0x2, "\xe2\x97\x8f Hello E2E", 5000, "WS section article list");
			ws_send_pause(&wc, "\x1b[D", 3);
			ws_step(&wc, NULL, 0, 0x2, "E2E-Section", 5000, "WS left returns to the section group");
			ws_send_pause(&wc, "\x1b[D", 3);
			ws_step(&wc, NULL, 0, 0x2, "(G) Quit", 5000, "WS left returns to the main menu");

			if (have_libbbs)
			{
				ws_send_pause(&wc, "S", 1);
				ws_step(&wc, "\r", 1, 0x2, "(N) Net", 5000, "WS service menu");
				ws_step(&wc, "\r", 1, 0x2, "TestSite", 5000, "WS bbs_net station menu");
				ws_step(&wc, "\r", 1, 0x2, "REMOTE_BANNER", 10000, "WS relay shows the remote banner");
				ws_step(&wc, "PING\r", 5, 0x2, "PONG", 5000, "WS relay forwards client input");
				ws_step(&wc, "QUIT\r", 5, 0x2, "BYE", 5000, "WS relay returns the remote reply");
				ws_step(&wc, NULL, 0, 0x2, "TestSite", 8000, "WS relay returns to the station menu");
				ws_step(&wc, "\x03", 1, 0x2, "(N) Net", 5000, "WS Ctrl+C leaves the station menu");
				ws_send_pause(&wc, "\x1b[D", 3);
				ws_step(&wc, NULL, 0, 0x2, "(G) Quit", 5000, "WS left returns to the main menu");
			}

			ws_send_pause(&wc, "G", 1);
			ws_step(&wc, "\r", 1, 0x2,
					"\xe6\x8c\x89\xe4\xbb\xbb\xe6\x84\x8f\xe9\x94\xae", 5000, "WS goodbye notice");
			sleep_ms(STEP_PAUSE_MS);
			(void)ws_frame_send(wc.fd, 0x2, " ", 1);
			check_true(wait_eof(wc.fd, 5000), "WS session closes after logout");
			close(wc.fd);
			sleep_ms(200);
		}
	}

	// A telnet session choosing GBK and variable width, after an invalid charset key re-prompts
	{
		int fd = connect_tcp(bbsd_port);

		check_true(fd >= 0, "GBK charset test telnet connects");
		if (fd >= 0)
		{
			check_true(wait_marker(fd, "[U]: ", 15000, NULL, 0), "GBK session sees the charset prompt");
			send_pause(fd, "Z", 1);
			check_true(wait_marker(fd, "[U]: ", 10000, NULL, 0), "invalid charset key re-prompts");
			step(fd, "G\r", 2, "(V)", 10000, "GBK selects and asks width mode");
			step(fd, "V\r", 2, "E2EBBS", 10000, "variable width selection reaches the welcome banner");
			close(fd);
			sleep_ms(200);
		}
	}

	// Database side effects of the sessions
	check_true(query_long(db, "SELECT visit_count FROM user_pubinfo WHERE UID = 1") >= 1,
			   "login bumped user_pubinfo.visit_count");
	check_true(query_long(db, "SELECT COUNT(*) FROM view_article_log WHERE UID = 1 AND AID = 1") >= 1,
			   "reading the article wrote view_article_log");
	check_true(query_long(db, "SELECT COUNT(*) FROM user_online WHERE UID = 1") == 0,
			   "logout removed the user_online row");
	check_true(query_long(db, "SELECT COUNT(*) FROM user_pubinfo WHERE UID = 2 AND visit_count >= 1 "
							  "AND last_login_dt >= DATE_SUB(NOW(), INTERVAL 1 DAY)") == 1,
			   "EULA acceptance recorded the new login time");
	check_true(query_long(db, "SELECT COUNT(*) FROM user_online") == 0,
			   "no session left an online row behind");
	check_true(query_long(db, "SELECT COUNT(*) FROM bbs b JOIN bbs_content c ON b.CID = c.CID "
							  "WHERE b.title = 'Post Title' AND c.content LIKE '%Posted body line%'") == 1,
			   "the posted article is stored with its body");
	check_true(query_long(db, "SELECT COUNT(*) FROM bbs b JOIN bbs_content c ON b.CID = c.CID "
							  "WHERE b.AID = 1 AND c.content LIKE '%修改本文%'") == 1,
			   "the modified article carries its modification notice");
	check_true(query_long(db, "SELECT COUNT(*) FROM bbs b JOIN bbs_content c ON b.CID = c.CID "
							  "WHERE b.title = 'Re: Hello E2E' AND b.TID = 1 AND b.visible = 0 "
							  "AND b.m_del = 0 AND c.content LIKE '%\xe7\x9a\x84\xe5\xa4\xa7\xe4\xbd\x9c\xe4\xb8\xad\xe6\x8f\x90\xe5\x88\xb0%'") == 1,
			   "the reply was quoted, stored and deleted by its author");
	check_true(query_long(db, "SELECT COUNT(*) FROM article_favorite WHERE UID = 1 AND AID = 1") == 1,
			   "the favorited topic is saved for the user");
	check_true(query_long(db, "SELECT excerption FROM bbs WHERE AID = 1") == 0,
			   "excerption toggled on then off leaves the flag clear");
	check_true(query_long(db, "SELECT COUNT(*) FROM bbs_article_op WHERE AID = 1 AND UID = 3 AND type = 'E'") == 1 &&
				   query_long(db, "SELECT COUNT(*) FROM bbs_article_op WHERE AID = 1 AND UID = 3 AND type = 'O'") == 1,
			   "excerption toggles logged E and O operations by the moderator");
	check_true(query_long(db, "SELECT COUNT(*) FROM user_pubinfo WHERE UID = 1 AND introduction LIKE '%E2E intro line%' "
							  "AND sign_1 LIKE '%E2E sign line%'") == 1,
			   "intro and signature menu edits are stored");
	check_true(query_long(db, "SELECT COUNT(*) FROM user_err_login_log WHERE username = 'e2euser'") >= 1,
			   "failed password attempt is recorded");
	check_true(query_long(db, "SELECT COUNT(*) FROM user_err_login_log WHERE username = 'e2elock'") == 3,
			   "three failed attempts are recorded for the locked account");
	check_true(query_long(db, "SELECT COUNT(*) FROM user_err_login_log WHERE username = 'e2emod'") >= 1,
			   "failed SSH password attempt is recorded");
	check_true(query_long(db, "SELECT COUNT(*) FROM user_err_login_log WHERE username LIKE 'e2esrc%'") == 0,
			   "synthetic source-limit rows were removed");

	// SSH password authentication stops after the configured retry count
	check_true(ssh_password_retries(ssh_port, "e2esshretry", 3) >= 3,
			   "SSH password attempts reach the retry limit");
	{
		char err_buf[65536];

		// The audit line is written by the forked child after libssh reports the last failure;
		// give an instrumented/slow build time to flush it before the log assertions below.
		for (int i = 0; i < 100; i++)
		{
			path_join(path_tmp, sizeof(path_tmp), path_log, "error.log");
			if (read_file_head(path_tmp, err_buf, sizeof(err_buf)) == 0 &&
				strstr(err_buf, "SSH auth error, tried 3 times") != NULL)
			{
				break;
			}
			sleep_ms(100);
		}
	}

	// Daemon log shows the authenticated session and the relay
	{
		char log_buf[65536];

		path_join(path_tmp, sizeof(path_tmp), path_log, "bbsd.log");
		if (read_file_head(path_tmp, log_buf, sizeof(log_buf)) == 0)
		{
			check_true(strstr(log_buf, "User [e2euser] authenticated successfully") != NULL,
					   "bbsd log records the authentication");
			check_true(strstr(log_buf, "was killed, status=9") != NULL,
					   "bbsd log records the killed loader");
			if (have_libbbs)
			{
				check_true(strstr(log_buf, "BBSNET connect to 127.0.0.1") != NULL,
						   "bbsd log records the BBSNET connection");
			}
			{
				char err_buf[4096];

				path_join(path_tmp, sizeof(path_tmp), path_log, "error.log");
				if (read_file_head(path_tmp, err_buf, sizeof(err_buf)) == 0)
				{
					check_true(strstr(err_buf, "section_list_loader process exited unexpectedly. Try restarting...") != NULL,
							   "error log records the loader restart");
					check_true(strstr(err_buf, "SSH auth error, tried 3 times") != NULL,
							   "error log records SSH auth retry exhaustion");
				}
				else
				{
					check_true(0, "error.log is readable");
				}
			}
		}
		else
		{
			check_true(0, "bbsd.log is readable");
		}
	}

	// A second bbsd from the same install directory is refused while the first one holds the lock
	{
		char second_out[PATH_LEN_MAX];
		char second_buf[4096];
		char err_buf[65536];
		pid_t second_pid;
		int status = 0;
		int reaped = 0;
		long long deadline;

		path_join(second_out, sizeof(second_out), path_log, "second.out");
		second_pid = spawn_bbsd(path_bbsd, second_out);
		check_true(second_pid > 0, "second bbsd forks");
		if (second_pid > 0)
		{
			deadline = monotonic_ms() + 30000;
			while (monotonic_ms() < deadline)
			{
				if (waitpid(second_pid, &status, WNOHANG) == second_pid)
				{
					reaped = 1;
					break;
				}
				sleep_ms(50);
			}
			if (!reaped)
			{
				stop_process(second_pid, 1);
			}
			check_true(reaped, "second bbsd exits without hanging");
			check_true(reaped && WIFEXITED(status) && WEXITSTATUS(status) != 0,
					   "second bbsd refuses to start");
			path_join(path_tmp, sizeof(path_tmp), path_log, "error.log");
			(void)read_file_head(path_tmp, err_buf, sizeof(err_buf));
			check_true(strstr(err_buf, "another bbsd is running from this install directory") != NULL,
					   "lock contention is named in the error log");
			(void)read_file_head(second_out, second_buf, sizeof(second_buf));
			check_true(strstr(second_buf, "lbbs ") != NULL, "second bbsd reports its identity before refusing");
		}
	}

	// Stop the running daemon, then a start without the EULA file must refuse through the cleanup tail
	stop_process(bbsd_pid, 1);
	bbsd_pid = -1;
	{
		char eula_path[PATH_LEN_MAX];
		char eula_bak[PATH_LEN_MAX];
		char eula_var[PATH_LEN_MAX];
		char eula_var_bak[PATH_LEN_MAX];
		char refused_out[PATH_LEN_MAX];
		char refused_buf[4096];
		char err_buf[65536];
		pid_t refused_pid;
		int status = 0;
		int reaped = 0;
		long long deadline;

		// The daemon stats the seeded copy at var/data/eula.txt, so moving only the shipped
		// data/eula.txt aside would leave the started daemon's EULA in place
		path_join(eula_path, sizeof(eula_path), path_data, "eula.txt");
		path_join(eula_bak, sizeof(eula_bak), path_data, "eula.txt.bak");
		path_join(eula_var, sizeof(eula_var), path_var, "data/eula.txt");
		path_join(eula_var_bak, sizeof(eula_var_bak), path_var, "data/eula.txt.bak");
		check_true(rename(eula_path, eula_bak) == 0, "EULA file is moved aside");
		check_true(rename(eula_var, eula_var_bak) == 0, "seeded EULA copy is moved aside");
		path_join(refused_out, sizeof(refused_out), path_log, "refused.out");
		refused_pid = spawn_bbsd(path_bbsd, refused_out);
		check_true(refused_pid > 0, "refusing bbsd forks");
		if (refused_pid > 0)
		{
			deadline = monotonic_ms() + 30000;
			while (monotonic_ms() < deadline)
			{
				if (waitpid(refused_pid, &status, WNOHANG) == refused_pid)
				{
					reaped = 1;
					break;
				}
				sleep_ms(50);
			}
			if (!reaped)
			{
				stop_process(refused_pid, 1);
			}
			check_true(reaped, "refusing bbsd exits without hanging");
			check_true(reaped && WIFEXITED(status) && WEXITSTATUS(status) == 1,
					   "startup refusal exits with status 1");
			(void)read_file_head(refused_out, refused_buf, sizeof(refused_buf));
			check_true(strstr(refused_buf, "bbsd: startup failed, see") != NULL,
					   "startup refusal names the error log");
			path_join(path_tmp, sizeof(path_tmp), path_log, "error.log");
			(void)read_file_head(path_tmp, err_buf, sizeof(err_buf));
			check_true(strstr(err_buf, "stat(var/data/eula.txt) error") != NULL,
					   "missing EULA is recorded in the error log");
		}
		check_true(rename(eula_var_bak, eula_var) == 0, "seeded EULA copy is restored");
		check_true(rename(eula_bak, eula_path) == 0, "EULA file is restored");
	}

	// A start without any SSH host key reaches net_server and fails after the loader was launched
	{
		char key_path[PATH_LEN_MAX];
		char key_bak[PATH_LEN_MAX];
		char failed_out[PATH_LEN_MAX];
		char failed_buf[4096];
		char err_buf[65536];
		pid_t failed_pid;
		int status = 0;
		int reaped = 0;
		long long deadline;

		path_join(key_path, sizeof(key_path), path_conf, "ssh_host_ed25519_key");
		path_join(key_bak, sizeof(key_bak), path_conf, "ssh_host_ed25519_key.bak");
		check_true(rename(key_path, key_bak) == 0, "SSH host key is moved aside");
		path_join(failed_out, sizeof(failed_out), path_log, "keyless.out");
		failed_pid = spawn_bbsd(path_bbsd, failed_out);
		check_true(failed_pid > 0, "keyless bbsd forks");
		if (failed_pid > 0)
		{
			deadline = monotonic_ms() + 30000;
			while (monotonic_ms() < deadline)
			{
				if (waitpid(failed_pid, &status, WNOHANG) == failed_pid)
				{
					reaped = 1;
					break;
				}
				sleep_ms(50);
			}
			if (!reaped)
			{
				stop_process(failed_pid, 1);
			}
			check_true(reaped, "keyless bbsd exits without hanging");
			check_true(reaped && WIFEXITED(status) && WEXITSTATUS(status) == 1,
					   "server failure exits with status 1");
			(void)read_file_head(failed_out, failed_buf, sizeof(failed_buf));
			check_true(strstr(failed_buf, "bbsd: server failed, see") != NULL,
					   "server failure names the error log");
			path_join(path_tmp, sizeof(path_tmp), path_log, "error.log");
			(void)read_file_head(path_tmp, err_buf, sizeof(err_buf));
			check_true(strstr(err_buf, "no valid SSH host key") != NULL,
					   "missing host key is recorded in the error log");
		}
		check_true(rename(key_bak, key_path) == 0, "SSH host key is restored");
	}

	// A listener port already bound by another process makes startup fail through net_server
	{
		char busy_out[PATH_LEN_MAX];
		char busy_buf[4096];
		char err_buf[65536];
		pid_t busy_pid;
		int status = 0;
		int reaped = 0;
		int blocker;
		long long deadline;

		blocker = bind_loopback_port(bbsd_port);
		check_true(blocker >= 0, "blocker binds the telnet port");
		if (blocker >= 0)
		{
			path_join(busy_out, sizeof(busy_out), path_log, "busy.out");
			busy_pid = spawn_bbsd(path_bbsd, busy_out);
			check_true(busy_pid > 0, "port-conflict bbsd forks");
			if (busy_pid > 0)
			{
				deadline = monotonic_ms() + 30000;
				while (monotonic_ms() < deadline)
				{
					if (waitpid(busy_pid, &status, WNOHANG) == busy_pid)
					{
						reaped = 1;
						break;
					}
					sleep_ms(50);
				}
				if (!reaped)
				{
					stop_process(busy_pid, 1);
				}
				check_true(reaped, "port-conflict bbsd exits without hanging");
				check_true(reaped && WIFEXITED(status) && WEXITSTATUS(status) == 1,
						   "port conflict exits with status 1");
				(void)read_file_head(busy_out, busy_buf, sizeof(busy_buf));
				check_true(strstr(busy_buf, "bbsd: server failed, see") != NULL,
						   "port conflict names the error log");
				path_join(path_tmp, sizeof(path_tmp), path_log, "error.log");
				(void)read_file_head(path_tmp, err_buf, sizeof(err_buf));
				check_true(strstr(err_buf, "Bind address 127.0.0.1:") != NULL,
						   "busy listener port is recorded in the error log");
			}
			close(blocker);
		}
	}

	goto cleanup;

cleanup:
	if (client_fd >= 0)
	{
		close(client_fd);
	}
	if (bbsd_pid > 0)
	{
		stop_process(bbsd_pid, 1);
	}
	if (fake_pid > 0)
	{
		stop_process(fake_pid, 0);
	}
	if (fake_listen >= 0)
	{
		close(fake_listen);
	}
	if (db != NULL)
	{
		drop_tables(db);
		mysql_close(db);
	}
	if (sandbox[0] != '\0' && strcmp(sandbox, "/tmp/lbbs-e2e-XXXXXX") != 0)
	{
		pid_t rm_pid = fork();

		if (rm_pid == 0)
		{
			execl("/bin/rm", "rm", "-rf", "--", sandbox, (char *)NULL);
			_exit(127);
		}
		if (rm_pid > 0)
		{
			(void)waitpid(rm_pid, NULL, 0);
		}
	}

	exit_ok = (failed_count == 0);
	if (exit_ok)
	{
		printf("e2e_bbsd: %d of %d checks passed\n", check_count - failed_count, check_count);
	}
	else
	{
		printf("e2e_bbsd: FAILED %d of %d checks\n", failed_count, check_count);
	}

	return exit_ok ? 0 : -1;
}
