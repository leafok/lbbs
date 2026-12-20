/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * test_database
 *   - tester for the network waits of a database connection
 *
 * Copyright (C) 2004-2005, 2025-2026  Ling YE <leaflet@leafok.com>
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "common.h"
#include "database.h"
#include "log.h"
#include <mysql.h>
#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#ifdef __CYGWIN__
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <sys/cygwin.h>
#endif

// WAIT_CHILD_PROCESS_EXIT_TIMEOUT of src/net_server.c: how long the parent waits after the
// group-wide SIGTERM before it escalates to SIGKILL. A child blocked in a database call never
// returns to an exit checkpoint, and a handler installed without SA_RESTART does not shorten that
// wait, so every database wait has to end before this window closes.
#define CHILD_EXIT_WINDOW_SECOND 15

// How long a child gets before the test calls it stuck, shorter than the window above so a run
// that does find a stuck child still finishes.
#define STALL_OBSERVE_MS 3000

// How long a killed child gets to be reaped before its Windows handle is asked to end it (Cygwin
// only, see reap_killed_child), and how long that fallback gets to take effect.
#define REAP_POLL_MS 10
#define REAP_POLL_COUNT 100

// The short wait the timed cases are measured against.
#define PROBE_TIMEOUT_SECOND 1

// Lower bound of a wait that really waited, allowing for how the client arms its own timer.
#define PROBE_TIMEOUT_MIN_MS ((PROBE_TIMEOUT_SECOND * 1000) - 150)

// A wait at the edge of what the parent tolerates, used to show a call reads these globals at all.
#define LONG_TIMEOUT_SECOND CHILD_EXIT_WINDOW_SECOND

// 192.0.2.1 is TEST-NET-1 (RFC 5737): not routable on the public internet, so a connect to it
// sits in the kernel instead of being answered.
#define UNROUTED_DB_HOST "192.0.2.1"

static int check_count = 0;
static int failed_count = 0;

static void check_int(long actual, long expected, const char *what)
{
	check_count++;

	if (actual != expected)
	{
		failed_count++;
		printf("FAILED: %s = %ld, expected %ld\n", what, actual, expected);
	}
}

static void check_str(const char *actual, const char *expected, const char *what)
{
	check_count++;

	if (strcmp(actual, expected) != 0)
	{
		failed_count++;
		printf("FAILED: %s = [%.40s], expected [%.40s]\n", what, actual, expected);
	}
}

static double now_ms(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);

	return (double)ts.tv_sec * 1000.0 + (double)ts.tv_nsec / 1000000.0;
}

enum child_job_t
{
	CHILD_DB_OPEN,         // db_open() against DB_host, the entry point every statement uses
	CHILD_CONNECT_TIMED,   // mysql_real_connect() on a handle given the waits by db_set_timeouts()
	CHILD_CONNECT_UNTIMED, // the same connect left with the client's own waits, which are none
};

struct child_report
{
	double elapsed_ms;
	int returned;
	int connected;
	unsigned int err_no;
	char err_msg[128];
};

// Port of the listener that never answers, read by the child after fork.
static in_port_t stalled_port;

static enum child_job_t child_job;

// A database server that has stopped replying looks, from the child side, like a socket the kernel
// completed but that never sends a byte. Listening without accepting is exactly that: the client's
// connect() succeeds and it is left waiting for the initial handshake packet.
static int start_stalled_listener(void)
{
	struct sockaddr_in addr;
	socklen_t len = sizeof(addr);
	int fd;

	fd = socket(AF_INET, SOCK_STREAM, 0);
	if (fd < 0)
	{
		return -1;
	}

	memset(&addr, 0, sizeof(addr));
	addr.sin_family = AF_INET;
	addr.sin_port = 0;
	addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);

	if (bind(fd, (struct sockaddr *)&addr, sizeof(addr)) < 0)
	{
		close(fd);
		return -1;
	}

	if (listen(fd, 16) < 0)
	{
		close(fd);
		return -1;
	}

	if (getsockname(fd, (struct sockaddr *)&addr, &len) < 0)
	{
		close(fd);
		return -1;
	}

	stalled_port = ntohs(addr.sin_port);

	// Kept open for the whole run on purpose: closing it would answer with a FIN and turn the
	// stall into an ordinary refused connection.
	return fd;
}

static void child_run(int fd_report)
{
	struct child_report rep;
	MYSQL *db;
	double begin;

	memset(&rep, 0, sizeof(rep));
	begin = now_ms();

	switch (child_job)
	{
		case CHILD_DB_OPEN:
			db = db_open();
			rep.returned = 1;
			rep.connected = (db != NULL);
			break;

		case CHILD_CONNECT_TIMED:
		case CHILD_CONNECT_UNTIMED:
			db = mysql_init(NULL);
			if (db == NULL)
			{
				rep.returned = 1;
				rep.err_no = (unsigned int)errno;
				break;
			}
			if (child_job == CHILD_CONNECT_TIMED)
			{
				db_set_timeouts(db);
			}
			if (mysql_real_connect(db, "127.0.0.1", "test", "test", "test",
								   stalled_port, NULL, 0) == NULL)
			{
				rep.err_no = (unsigned int)mysql_errno(db);
				snprintf(rep.err_msg, sizeof(rep.err_msg), "%s", mysql_error(db));
			}
			else
			{
				rep.connected = 1;
			}
			rep.returned = 1;
			mysql_close(db);
			break;
	}

	rep.elapsed_ms = now_ms() - begin;

	if (write(fd_report, &rep, sizeof(rep)) != (ssize_t)sizeof(rep))
	{
		_exit(1);
	}

	_exit(0);
}

// Cygwin delivers no signal to a child blocked inside a Winsock call of a non-Cygwin DLL, which is
// where libmariadb waits for the handshake: SIGKILL leaves that child alive and an unbounded
// waitpid() hangs the whole run. Reaping is therefore bounded, and on Cygwin the Windows handle of
// the child is the fallback.
static void reap_killed_child(pid_t pid)
{
	int i;

	for (i = 0; i < REAP_POLL_COUNT; i++)
	{
		if (waitpid(pid, NULL, WNOHANG) != 0)
		{
			return;
		}
		usleep(REAP_POLL_MS * 1000);
	}

#ifdef __CYGWIN__
	{
		long winpid = (long)cygwin_internal(CW_CYGWIN_PID_TO_WINPID, pid);
		HANDLE h;

		if (winpid > 0)
		{
			h = OpenProcess(PROCESS_TERMINATE, 0, (DWORD)winpid);
			if (h != NULL)
			{
				TerminateProcess(h, 1);
				CloseHandle(h);
			}
		}
	}

	for (i = 0; i < REAP_POLL_COUNT; i++)
	{
		if (waitpid(pid, NULL, WNOHANG) != 0)
		{
			return;
		}
		usleep(REAP_POLL_MS * 1000);
	}
#endif
}

// Run job in a child and give it STALL_OBSERVE_MS to finish. A child still waiting when the
// deadline passes is killed and reported through *p_blocked, which is what an untimed client does
// to a stalled server and the reason the waits exist.
static int run_bounded(enum child_job_t job, struct child_report *p_rep, int *p_blocked)
{
	struct pollfd pfd;
	pid_t pid;
	ssize_t got;
	int sv[2];

	*p_blocked = 0;
	memset(p_rep, 0, sizeof(*p_rep));

	if (socketpair(AF_UNIX, SOCK_STREAM, 0, sv) < 0)
	{
		return -1;
	}

	fflush(stdout);

	pid = fork();
	if (pid < 0)
	{
		close(sv[0]);
		close(sv[1]);
		return -1;
	}

	if (pid == 0)
	{
		close(sv[0]);
		child_job = job;
		child_run(sv[1]);
		_exit(1);
	}

	close(sv[1]);

	pfd.fd = sv[0];
	pfd.events = POLLIN;
	pfd.revents = 0;

	if (poll(&pfd, 1, STALL_OBSERVE_MS) <= 0)
	{
		*p_blocked = 1;
		kill(pid, SIGKILL);
		reap_killed_child(pid);
		close(sv[0]);

		return 0;
	}

	got = read(sv[0], p_rep, sizeof(*p_rep));
	close(sv[0]);
	waitpid(pid, NULL, 0);

	if (got != (ssize_t)sizeof(*p_rep))
	{
		return -1;
	}

	return 0;
}

static void test_default_waits(void)
{
	printf("Testing #1: the default waits end inside the window before the parent kills\n");

	check_int(DB_connect_timeout > 0, 1, "the default connect wait is not absent");
	check_int(DB_connect_timeout < CHILD_EXIT_WINDOW_SECOND, 1, "the default connect wait beats the kill");
	check_int(DB_read_timeout > 0, 1, "the default read wait is not absent");
	check_int(DB_read_timeout < CHILD_EXIT_WINDOW_SECOND, 1, "the default read wait beats the kill");
	check_int(DB_write_timeout > 0, 1, "the default write wait is not absent");
	check_int(DB_write_timeout < CHILD_EXIT_WINDOW_SECOND, 1, "the default write wait beats the kill");
	check_int(DB_connect_timeout_second <= DB_io_timeout_second, 1,
			"connecting is not given longer than a single read");
	check_int(DB_io_timeout_second < CHILD_EXIT_WINDOW_SECOND, 1,
			"the io constant itself stays inside the window");
}

// The untimed connect is shown stuck first, so the timed case cannot be passing only because the
// connection was refused outright.
static void test_connect_against_a_silent_server(void)
{
	struct child_report rep;
	unsigned int connect_default = DB_connect_timeout;
	unsigned int read_default = DB_read_timeout;
	unsigned int write_default = DB_write_timeout;
	int blocked = 0;

	printf("Testing #2: a silent server leaves an untimed client stuck and releases a timed one\n");

	check_int(run_bounded(CHILD_CONNECT_UNTIMED, &rep, &blocked), 0, "the untimed attempt could run");
	check_int(blocked, 1, "the untimed attempt is still waiting when the deadline passes");

	DB_connect_timeout = PROBE_TIMEOUT_SECOND;
	DB_read_timeout = PROBE_TIMEOUT_SECOND;
	DB_write_timeout = PROBE_TIMEOUT_SECOND;
	check_int(run_bounded(CHILD_CONNECT_TIMED, &rep, &blocked), 0, "the timed attempt could run");
	check_int(blocked, 0, "the timed attempt came back on its own");
	check_int(rep.returned, 1, "the timed attempt reported its result");
	check_int(rep.connected, 0, "the timed attempt did not pretend to connect");
	check_int(rep.err_no != 0, 1, "the timed attempt carries a client error");
	check_int(rep.elapsed_ms >= PROBE_TIMEOUT_MIN_MS, 1, "the timed attempt waited for its timeout");
	check_int(rep.elapsed_ms < STALL_OBSERVE_MS, 1, "the timed attempt returned before the deadline");
	printf("        silent server, connect wait %d s: %.0f ms, error %u [%.60s]\n",
		   PROBE_TIMEOUT_SECOND, rep.elapsed_ms, rep.err_no, rep.err_msg);

	// The handshake read belongs to the connect wait, not to the read wait: widen the connect wait
	// back out and the same server that released in one second leaves the client stuck again,
	// measured on libmysqlclient 8.4.13. The read and write waits govern the traffic of a
	// connection that is already established, which needs a server that speaks the protocol.
	DB_connect_timeout = LONG_TIMEOUT_SECOND;
	DB_read_timeout = PROBE_TIMEOUT_SECOND;
	DB_write_timeout = PROBE_TIMEOUT_SECOND;
	check_int(run_bounded(CHILD_CONNECT_TIMED, &rep, &blocked), 0, "the wide-connect attempt could run");
	check_int(blocked, 1, "widening the connect wait puts the handshake back on the connect wait");

	DB_connect_timeout = connect_default;
	DB_read_timeout = read_default;
	DB_write_timeout = write_default;
}

// Every statement opens its connection through db_open(), so the waits have to be installed there
// rather than only in the helper the module exports.
static void test_db_open_installs_the_waits(void)
{
	struct child_report rep;
	char host[DB_host_max_len + 1];
	unsigned int connect_default = DB_connect_timeout;
	unsigned int read_default = DB_read_timeout;
	unsigned int write_default = DB_write_timeout;
	int blocked = 0;

	printf("Testing #3: db_open() bounds the wait of a connection it cannot establish\n");

	snprintf(host, sizeof(host), "%s", DB_host);
	snprintf(DB_host, sizeof(DB_host), "%s", UNROUTED_DB_HOST);

	DB_connect_timeout = PROBE_TIMEOUT_SECOND;
	DB_read_timeout = PROBE_TIMEOUT_SECOND;
	DB_write_timeout = PROBE_TIMEOUT_SECOND;
	check_int(run_bounded(CHILD_DB_OPEN, &rep, &blocked), 0, "the short-wait db_open() attempt could run");
	check_int(blocked, 0, "db_open() came back on its own while the peer stayed silent");
	check_int(rep.returned, 1, "db_open() reported a result");
	check_int(rep.connected, 0, "db_open() gave up on the unrouted peer");
	printf("        db_open() against %s, connect wait %d s: %.0f ms, blocked=%d\n",
		   UNROUTED_DB_HOST, PROBE_TIMEOUT_SECOND, rep.elapsed_ms, blocked);

	// The differential that shows db_open() reads these globals at all: widen them past the
	// observation deadline and the same call has to still be waiting.
	DB_connect_timeout = LONG_TIMEOUT_SECOND;
	DB_read_timeout = LONG_TIMEOUT_SECOND;
	DB_write_timeout = LONG_TIMEOUT_SECOND;
	check_int(run_bounded(CHILD_DB_OPEN, &rep, &blocked), 0, "the wide-wait db_open() attempt could run");
	if (blocked)
	{
		printf("        db_open() against %s, connect wait %d s: still waiting at %d ms\n",
			   UNROUTED_DB_HOST, LONG_TIMEOUT_SECOND, STALL_OBSERVE_MS);
	}
	else
	{
		// Nothing stalls in this environment, so this half of the comparison carries no
		// information here; the short-wait case above is measured either way.
		printf("SKIP: %s answered instead of stalling, the wide-wait case cannot be observed\n",
			   UNROUTED_DB_HOST);
	}

	DB_connect_timeout = connect_default;
	DB_read_timeout = read_default;
	DB_write_timeout = write_default;
	snprintf(DB_host, sizeof(DB_host), "%s", host);
}

// A source longer than the destination is cut short instead of running past it, which is what
// every caller relies on when it sizes its field as max_len * 2 + 1.
static void test_escape_clamp(void)
{
	char src[LINE_BUFFER_LEN];
	char dst[64];
	MYSQL *db = mysql_init(NULL);
	size_t keep;
	size_t out;

	printf("Testing #4: db_escape_string() stays inside the destination it was given\n");

	check_int(db != NULL, 1, "a handle that never connected is enough to escape with");
	if (db == NULL)
	{
		return;
	}

	memset(src, 'a', sizeof(src));
	memset(dst, 'x', sizeof(dst));

	keep = (sizeof(dst) - 1) / 2;
	out = db_escape_string(db, dst, sizeof(dst), src, sizeof(src));

	check_int(out == keep, 1, "a source past the room available is cut to half the destination");
	check_int(dst[out], '\0', "the escaped value is terminated");
	check_int(strlen(dst) == (size_t)out, 1, "no byte beyond the returned length belongs to the value");
	check_int(dst[sizeof(dst) - 1], 'x', "the last byte of the destination was never written");

	memset(dst, 'x', sizeof(dst));
	out = db_escape_string(db, dst, sizeof(dst), "'", 1);
	check_int((long)out, 2, "a quote takes two bytes of the room available");
	check_str(dst, "\\'", "the quote is escaped");

	mysql_close(db);
}

// When a real server is configured, the successful db_open() path is exercised too: connect,
// select the charset and set the session timezone.
static void test_db_open_live(void)
{
	const char *host = getenv("LBBS_TEST_DB_HOST");
	const char *user = getenv("LBBS_TEST_DB_USER");
	const char *password = getenv("LBBS_TEST_DB_PASSWORD");
	const char *database = getenv("LBBS_TEST_DB_DATABASE");
	MYSQL *db;
	MYSQL_RES *rs;
	MYSQL_ROW row;

	if (host == NULL || user == NULL || password == NULL || database == NULL)
	{
		printf("SKIP: set LBBS_TEST_DB_HOST/USER/PASSWORD/DATABASE to run the live connection tier\n");
		return;
	}

	snprintf(DB_host, sizeof(DB_host), "%s", host);
	snprintf(DB_username, sizeof(DB_username), "%s", user);
	snprintf(DB_password, sizeof(DB_password), "%s", password);
	snprintf(DB_database, sizeof(DB_database), "%s", database);
	snprintf(DB_timezone, sizeof(DB_timezone), "+00:00");
	snprintf(DB_ca_cert, sizeof(DB_ca_cert), "conf/ca_cert.pem");

	db = db_open();
	check_int(db != NULL, 1, "db_open() connects to the live server");
	if (db != NULL)
	{
		check_int(mysql_query(db, "SELECT 1") == 0, 1, "query on the opened connection succeeds");
		rs = mysql_store_result(db);
		check_int(rs != NULL, 1, "result set is available");
		if (rs != NULL)
		{
			row = mysql_fetch_row(rs);
			check_int(row != NULL && row[0] != NULL && atoi(row[0]) == 1, 1, "SELECT 1 returns one");
			mysql_free_result(rs);
		}
		mysql_close(db);
	}
}

int main(void)
{
	int listener_fd;

	if (log_begin("~test_database.log", "~test_database_error.log") < 0)
	{
		printf("Open log error\n");
		return -1;
	}

	log_common_redir(STDOUT_FILENO);
	log_error_redir(STDERR_FILENO);

	listener_fd = start_stalled_listener();
	if (listener_fd < 0)
	{
		printf("SKIP: cannot listen on loopback (%d), the silent server cases are skipped\n", errno);

		log_end();
		unlink("~test_database.log");
		unlink("~test_database_error.log");

		return 77;
	}

	test_default_waits();
	test_connect_against_a_silent_server();
	test_db_open_installs_the_waits();
	test_escape_clamp();
	test_db_open_live();

	close(listener_fd);

	if (failed_count > 0)
	{
		printf("Failed: %d of %d checks\n", failed_count, check_count);

		log_end();
		unlink("~test_database.log");
		unlink("~test_database_error.log");

		return -1;
	}

	printf("Done\n");

	log_end();
	unlink("~test_database.log");
	unlink("~test_database_error.log");

	return 0;
}
