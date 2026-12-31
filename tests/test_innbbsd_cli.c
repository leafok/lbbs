/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * test_innbbsd_cli
 *   - tester for innbbsd CLI options, preflight errors, log split, path
 *     resolution and daemon shutdown; uses TEMPORARY-free fixture tables only
 *     in an empty test database and drops them afterwards
 *
 * Copyright (C) 2003-2008, 2026-2027  Ling YE <leaflet@leafok.com>
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "common.h"
#include "database.h"
#include "log.h"
#include <arpa/inet.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

static int check_count = 0;
static int failed_count = 0;

#define CHECK(cond, what)                                     \
	do                                                        \
	{                                                         \
		check_count++;                                        \
		if (!(cond))                                          \
		{                                                     \
			failed_count++;                                   \
			printf("FAIL: %s (line %d)\n", (what), __LINE__); \
		}                                                     \
	} while (0)

static int make_dirs(const char *path)
{
	char buf[FILE_PATH_LEN];
	size_t len;

	if (strlen(path) >= sizeof(buf))
	{
		return -1;
	}
	strcpy(buf, path);
	len = strlen(buf);
	for (size_t i = 1; i < len; i++)
	{
		if (buf[i] == '/')
		{
			buf[i] = '\0';
			if (mkdir(buf, 0700) != 0 && errno != EEXIST)
			{
				return -1;
			}
			buf[i] = '/';
		}
	}
	if (mkdir(buf, 0700) != 0 && errno != EEXIST)
	{
		return -1;
	}
	return 0;
}

static void remove_tree(const char *path)
{
	struct stat st;

	if (lstat(path, &st) != 0)
	{
		return;
	}
	if (S_ISDIR(st.st_mode))
	{
		DIR *dir = opendir(path);
		struct dirent *de;

		if (dir != NULL)
		{
			while ((de = readdir(dir)) != NULL)
			{
				char child[FILE_PATH_LEN];

				if (strcmp(de->d_name, ".") == 0 || strcmp(de->d_name, "..") == 0)
				{
					continue;
				}
				snprintf(child, sizeof(child), "%s/%s", path, de->d_name);
				remove_tree(child);
			}
			closedir(dir);
		}
		rmdir(path);
	}
	else
	{
		unlink(path);
	}
}

static const char *find_repo_path(char *out, size_t cap, const char *rel)
{
	static const char *prefixes[] = {"../", "./", ""};
	char candidate[FILE_PATH_LEN];

	for (size_t i = 0; i < sizeof(prefixes) / sizeof(prefixes[0]); i++)
	{
		if (snprintf(candidate, sizeof(candidate), "%s%s", prefixes[i], rel) < (int)sizeof(candidate) &&
			access(candidate, R_OK) == 0)
		{
			if (realpath(candidate, out) != NULL)
			{
				(void)cap;
				return out;
			}
		}
	}
	return NULL;
}

static int write_config(const char *default_conf, const char *path, const char *db_host,
						const char *db_user, const char *db_pass, const char *db_name,
						unsigned int innd_port)
{
	FILE *in = fopen(default_conf, "r");
	FILE *out;
	char line[1024];
	int wrote_address = 0;

	if (in == NULL)
	{
		return -1;
	}
	out = fopen(path, "w");
	if (out == NULL)
	{
		fclose(in);
		return -1;
	}
	while (fgets(line, sizeof(line), in) != NULL)
	{
		if (strncmp(line, "db_host ", 8) == 0)
		{
			fprintf(out, "db_host %s\n", db_host);
		}
		else if (strncmp(line, "db_username ", 12) == 0)
		{
			fprintf(out, "db_username %s\n", db_user);
		}
		else if (strncmp(line, "db_password ", 12) == 0)
		{
			fprintf(out, "db_password %s\n", db_pass);
		}
		else if (strncmp(line, "db_database ", 12) == 0)
		{
			fprintf(out, "db_database %s\n", db_name);
		}
		else if (strncmp(line, "innd_port ", 10) == 0)
		{
			fprintf(out, "innd_port %u\n", innd_port);
		}
		else if (strncmp(line, "bbs_address ", 12) == 0)
		{
			fprintf(out, "bbs_address 127.0.0.1\n");
			wrote_address = 1;
		}
		else
		{
			fputs(line, out);
		}
	}
	if (!wrote_address)
	{
		fputs("bbs_address 127.0.0.1\n", out);
	}
	fclose(in);
	fclose(out);
	return 0;
}

static int run_cli(const char *bin, const char *cwd, const char *const argv[],
				   char *out, size_t out_cap, int *exit_code)
{
	int pipefd[2];
	pid_t pid;
	size_t used = 0;
	ssize_t n;

	if (pipe(pipefd) != 0)
	{
		return -1;
	}
	pid = fork();
	if (pid < 0)
	{
		close(pipefd[0]);
		close(pipefd[1]);
		return -1;
	}
	if (pid == 0)
	{
		if (chdir(cwd) != 0)
		{
			_exit(126);
		}
		dup2(pipefd[1], STDOUT_FILENO);
		dup2(pipefd[1], STDERR_FILENO);
		close(pipefd[0]);
		close(pipefd[1]);
		{
			char *exec_argv[16];
			int i;

			for (i = 0; i < 15 && argv[i] != NULL; i++)
			{
				exec_argv[i] = (char *)argv[i];
			}
			exec_argv[i] = NULL;
			exec_argv[0] = (char *)bin;
			execv(bin, exec_argv);
		}
		_exit(127);
	}
	close(pipefd[1]);
	while (used + 1 < out_cap && (n = read(pipefd[0], out + used, out_cap - 1 - used)) > 0)
	{
		used += (size_t)n;
	}
	if (out_cap > 0)
	{
		out[used] = '\0';
	}
	close(pipefd[0]);
	{
		int status = 0;

		if (waitpid(pid, &status, 0) < 0)
		{
			return -1;
		}
		if (WIFEXITED(status))
		{
			*exit_code = WEXITSTATUS(status);
		}
		else if (WIFSIGNALED(status))
		{
			*exit_code = 128 + WTERMSIG(status);
		}
		else
		{
			*exit_code = -1;
		}
	}
	return 0;
}

static int file_contains(const char *path, const char *needle)
{
	FILE *fp = fopen(path, "r");
	char buf[8192];
	size_t n;

	if (fp == NULL)
	{
		return 0;
	}
	n = fread(buf, 1, sizeof(buf) - 1, fp);
	fclose(fp);
	buf[n] = '\0';
	return strstr(buf, needle) != NULL;
}

static int file_is_empty(const char *path)
{
	struct stat st;

	return stat(path, &st) == 0 && st.st_size == 0;
}

static int make_sandbox(char *root, size_t root_cap, const char *layout, const char *bin,
						const char *default_conf, const char *db_host, const char *db_user,
						const char *db_pass, const char *db_name, unsigned int port,
						char *bin_out, size_t bin_cap, char *log_out, size_t log_cap,
						char *err_out, size_t err_cap)
{
	char path[FILE_PATH_LEN];

	if (snprintf(root, root_cap, "/tmp/innbbsd-cli-test-%ld-XXXXXX", (long)getpid()) >= (int)root_cap ||
		mkdtemp(root) == NULL)
	{
		return -1;
	}
	if (strcmp(layout, "source") == 0)
	{
		if (snprintf(bin_out, bin_cap, "%s/utils/innbbsd/innbbsd", root) >= (int)bin_cap)
		{
			return -1;
		}
		snprintf(path, sizeof(path), "%s/utils/innbbsd", root);
		if (make_dirs(path) != 0)
		{
			return -1;
		}
	}
	else
	{
		if (snprintf(bin_out, bin_cap, "%s/bin/innbbsd", root) >= (int)bin_cap)
		{
			return -1;
		}
		snprintf(path, sizeof(path), "%s/bin", root);
		if (make_dirs(path) != 0)
		{
			return -1;
		}
	}
	if (symlink(bin, bin_out) != 0)
	{
		return -1;
	}
	snprintf(path, sizeof(path), "%s/conf", root);
	snprintf(log_out, log_cap, "%s/log/innbbsd.log", root);
	snprintf(err_out, err_cap, "%s/log/innbbsd_error.log", root);
	if (make_dirs(path) != 0)
	{
		return -1;
	}
	snprintf(path, sizeof(path), "%s/log", root);
	if (make_dirs(path) != 0)
	{
		return -1;
	}
	snprintf(path, sizeof(path), "%s/var", root);
	if (make_dirs(path) != 0)
	{
		return -1;
	}
	if (db_host != NULL)
	{
		snprintf(path, sizeof(path), "%s/conf/bbsd.conf", root);
		if (write_config(default_conf, path, db_host, db_user, db_pass, db_name, port) != 0)
		{
			return -1;
		}
	}
	return 0;
}

static int pick_free_port(void)
{
	int fd = socket(AF_INET, SOCK_STREAM, 0);
	struct sockaddr_in sin;
	socklen_t len = sizeof(sin);
	int port = -1;

	if (fd < 0)
	{
		return -1;
	}
	memset(&sin, 0, sizeof(sin));
	sin.sin_family = AF_INET;
	sin.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
	sin.sin_port = 0;
	if (bind(fd, (struct sockaddr *)&sin, sizeof(sin)) == 0 &&
		getsockname(fd, (struct sockaddr *)&sin, &len) == 0)
	{
		port = ntohs(sin.sin_port);
	}
	close(fd);
	return port;
}

static int connect_port(unsigned short port)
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
	sin.sin_port = htons(port);
	if (connect(fd, (struct sockaddr *)&sin, sizeof(sin)) != 0)
	{
		close(fd);
		return -1;
	}
	return fd;
}

static int read_nntp_line(int fd, char *buf, size_t cap)
{
	size_t used = 0;

	if (cap == 0)
	{
		return -1;
	}
	while (used + 1 < cap)
	{
		char c;
		ssize_t n = recv(fd, &c, 1, 0);

		if (n == 0)
		{
			break;
		}
		if (n < 0)
		{
			if (errno == EINTR)
			{
				continue;
			}
			buf[used] = '\0';
			return -1;
		}
		buf[used++] = c;
		if (c == '\n')
		{
			break;
		}
	}
	buf[used] = '\0';
	return (used > 0 ? 0 : -1);
}

static int kill_other_db_connections(MYSQL *db)
{
	MYSQL_RES *rs;
	MYSQL_ROW row;
	int killed = 0;

	if (mysql_query(db, "SELECT ID FROM information_schema.PROCESSLIST "
						"WHERE ID <> CONNECTION_ID() AND DB = DATABASE()") != 0 ||
		(rs = mysql_store_result(db)) == NULL)
	{
		return -1;
	}
	while ((row = mysql_fetch_row(rs)) != NULL && row[0] != NULL)
	{
		char sql[64];

		snprintf(sql, sizeof(sql), "KILL %ld", atol(row[0]));
		if (mysql_query(db, sql) == 0)
		{
			killed++;
		}
	}
	mysql_free_result(rs);
	return killed;
}

static int db_exec(MYSQL *db, const char *sql)
{
	if (mysql_query(db, sql) != 0)
	{
		printf("SQL error: %s\n  [%s]\n", mysql_error(db), sql);
		return -1;
	}
	return 0;
}

static long db_query_long(MYSQL *db, const char *sql)
{
	MYSQL_RES *rs;
	MYSQL_ROW row;
	long v = -1;

	if (mysql_query(db, sql) != 0 || (rs = mysql_store_result(db)) == NULL)
	{
		printf("SQL error: %s\n  [%s]\n", mysql_error(db), sql);
		return -1;
	}
	if ((row = mysql_fetch_row(rs)) != NULL && row[0] != NULL)
	{
		v = atol(row[0]);
	}
	mysql_free_result(rs);
	return v;
}

static int create_fixture(MYSQL *db)
{
	static const char *ddl[] = {
		"CREATE TABLE innd_conf ("
		" ID int unsigned NOT NULL AUTO_INCREMENT,"
		" newsgroup varchar(255) NOT NULL DEFAULT '',"
		" server varchar(50) NOT NULL DEFAULT '',"
		" SID smallint NOT NULL DEFAULT 0,"
		" `in` tinyint unsigned NOT NULL DEFAULT 0,"
		" `out` tinyint unsigned NOT NULL DEFAULT 0,"
		" passive_mode tinyint unsigned NOT NULL DEFAULT 1,"
		" cancel tinyint unsigned NOT NULL DEFAULT 0,"
		" last_in_art_id int unsigned NOT NULL DEFAULT 0,"
		" last_in_msg_id varchar(255) NOT NULL DEFAULT '',"
		" last_in_dt datetime DEFAULT NULL,"
		" PRIMARY KEY (ID)) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4",
		"CREATE TABLE innd_log ("
		" ID int unsigned NOT NULL AUTO_INCREMENT,"
		" msg_id varchar(255) NOT NULL DEFAULT '',"
		" SID smallint NOT NULL DEFAULT 0,"
		" server varchar(50) NOT NULL DEFAULT '',"
		" AID int NOT NULL DEFAULT 0,"
		" dir enum('I','O') NOT NULL DEFAULT 'I',"
		" code smallint NOT NULL DEFAULT 0,"
		" attempts tinyint unsigned NOT NULL DEFAULT 0,"
		" dt datetime DEFAULT NULL,"
		" PRIMARY KEY (ID), UNIQUE KEY server_msg (server, msg_id)) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4",
		"CREATE TABLE innd_state ("
		" ID tinyint unsigned NOT NULL DEFAULT 1,"
		" last_op_mid int unsigned NOT NULL DEFAULT 0,"
		" last_run_dt datetime DEFAULT NULL,"
		" last_error varchar(120) NOT NULL DEFAULT '',"
		" PRIMARY KEY (ID)) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4",
		"CREATE TABLE innd_access ("
		" ID smallint unsigned NOT NULL AUTO_INCREMENT,"
		" ip varchar(45) NOT NULL DEFAULT '',"
		" server varchar(50) NOT NULL DEFAULT '',"
		" port smallint unsigned NOT NULL DEFAULT 0,"
		" use_post tinyint unsigned NOT NULL DEFAULT 0,"
		" use_ihave tinyint unsigned NOT NULL DEFAULT 0,"
		" control tinyint unsigned NOT NULL DEFAULT 0,"
		" ihave tinyint unsigned NOT NULL DEFAULT 0,"
		" enable tinyint unsigned NOT NULL DEFAULT 1,"
		" comment varchar(120) NOT NULL DEFAULT '',"
		" PRIMARY KEY (ID)) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4",
		"CREATE TABLE bbs ("
		" AID int NOT NULL AUTO_INCREMENT,"
		" SID smallint NOT NULL DEFAULT 0,"
		" TID mediumint NOT NULL DEFAULT 0,"
		" UID mediumint NOT NULL DEFAULT 0,"
		" username varchar(20) DEFAULT NULL,"
		" nickname varchar(20) DEFAULT NULL,"
		" title varchar(80) DEFAULT NULL,"
		" CID int NOT NULL DEFAULT 0,"
		" attachment_count smallint NOT NULL DEFAULT 0,"
		" transship tinyint unsigned NOT NULL DEFAULT 0,"
		" sub_dt datetime DEFAULT NULL,"
		" sub_ip varchar(45) DEFAULT NULL,"
		" reply_note tinyint unsigned NOT NULL DEFAULT 1,"
		" exp mediumint NOT NULL DEFAULT 0,"
		" last_reply_dt datetime DEFAULT NULL,"
		" last_reply_UID mediumint NOT NULL DEFAULT 0,"
		" last_reply_username varchar(20) DEFAULT NULL,"
		" last_reply_nickname varchar(20) DEFAULT NULL,"
		" icon smallint DEFAULT NULL,"
		" length mediumint NOT NULL DEFAULT 0,"
		" visible tinyint(1) unsigned NOT NULL DEFAULT 1,"
		" m_del tinyint unsigned NOT NULL DEFAULT 0,"
		" reply_count smallint NOT NULL DEFAULT 0,"
		" PRIMARY KEY (AID), UNIQUE KEY CID (CID)) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4",
		"CREATE TABLE bbs_content ("
		" CID int NOT NULL AUTO_INCREMENT,"
		" AID int NOT NULL DEFAULT 0,"
		" content longtext,"
		" PRIMARY KEY (CID)) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4",
		"CREATE TABLE bbs_article_op ("
		" MID int NOT NULL AUTO_INCREMENT,"
		" AID int NOT NULL DEFAULT 0,"
		" UID mediumint NOT NULL DEFAULT 0,"
		" type char(1) NOT NULL DEFAULT '',"
		" op_dt datetime DEFAULT NULL,"
		" op_ip varchar(45) DEFAULT NULL,"
		" PRIMARY KEY (MID)) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4",
		"CREATE TABLE user_list ("
		" UID mediumint NOT NULL,"
		" username varchar(20) DEFAULT NULL,"
		" enable tinyint unsigned NOT NULL DEFAULT 1,"
		" verified tinyint unsigned NOT NULL DEFAULT 1,"
		" PRIMARY KEY (UID)) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4",
		NULL};

	for (int i = 0; ddl[i] != NULL; i++)
	{
		if (db_exec(db, ddl[i]) != 0)
		{
			return -1;
		}
	}
	if (db_exec(db, "INSERT INTO innd_conf (ID, newsgroup, server, SID, `in`, `out`, passive_mode) "
					"VALUES (1, 'cli.test', 'cli-peer', 1, 1, 0, 1)") != 0 ||
		db_exec(db, "INSERT INTO innd_access (ip, server, control, ihave, enable) "
					"VALUES ('127.0.0.1', 'cli-peer', 0, 1, 1)") != 0 ||
		db_exec(db, "INSERT INTO innd_state (ID, last_op_mid) VALUES (1, 0)") != 0 ||
		db_exec(db, "INSERT INTO user_list (UID, username, enable, verified) VALUES (2333, 'nntp', 1, 1)") != 0)
	{
		return -1;
	}
	return 0;
}

static void drop_fixture(MYSQL *db)
{
	static const char *tables[] = {"bbs_article_op", "bbs_content", "bbs", "user_list",
								   "innd_access", "innd_state", "innd_log", "innd_conf", NULL};

	for (int i = 0; tables[i] != NULL; i++)
	{
		char sql[128];

		snprintf(sql, sizeof(sql), "DROP TABLE IF EXISTS %s", tables[i]);
		(void)db_exec(db, sql);
	}
}

static void sleep_ms(long ms)
{
	struct timespec ts;

	ts.tv_sec = ms / 1000;
	ts.tv_nsec = (ms % 1000) * 1000000L;
	nanosleep(&ts, NULL);
}

int main(int argc, char *argv[])
{
	const char *host = getenv("LBBS_TEST_DB_HOST");
	const char *user = getenv("LBBS_TEST_DB_USER");
	const char *password = getenv("LBBS_TEST_DB_PASSWORD");
	const char *database = getenv("LBBS_TEST_DB_DATABASE");
	char bin_path[FILE_PATH_LEN];
	char default_conf[FILE_PATH_LEN];
	char out[16384];
	char sandbox_a[256];
	char sandbox_b[256];
	char sandbox_c[256];
	char sandbox_s[256];
	char sandbox_i[256];
	char bin_a[FILE_PATH_LEN];
	char log_a[FILE_PATH_LEN];
	char err_a[FILE_PATH_LEN];
	char bin_b[FILE_PATH_LEN];
	char log_b[FILE_PATH_LEN];
	char err_b[FILE_PATH_LEN];
	char bin_c[FILE_PATH_LEN];
	char log_c[FILE_PATH_LEN];
	char err_c[FILE_PATH_LEN];
	char bin_s[FILE_PATH_LEN];
	char log_s[FILE_PATH_LEN];
	char err_s[FILE_PATH_LEN];
	char bin_i[FILE_PATH_LEN];
	char log_i[FILE_PATH_LEN];
	char err_i[FILE_PATH_LEN];
	MYSQL *db = NULL;
	int fixture_created = 0;
	int can_check_success = 0;
	int rc;
	const char *argv_check[] = {"innbbsd", "--check", NULL};
	const char *argv_check_log[] = {"innbbsd", "-f", "--check", "--display-log", NULL};
	const char *argv_check_err[] = {"innbbsd", "-f", "--check", "--display-error-log", NULL};
	int free_port = pick_free_port();
	unsigned int port = (unsigned int)(free_port > 0 ? free_port : 17779);

	(void)argc;
	(void)argv;

	sandbox_a[0] = sandbox_b[0] = sandbox_c[0] = sandbox_s[0] = sandbox_i[0] = '\0';

	if (find_repo_path(bin_path, sizeof(bin_path), "utils/innbbsd/innbbsd") == NULL)
	{
		printf("FAIL: cannot locate innbbsd binary\n");
		return 1;
	}
	if (find_repo_path(default_conf, sizeof(default_conf), "conf/bbsd.conf.default") == NULL)
	{
#ifdef TEST_SRCDIR
		char candidate[FILE_PATH_LEN];

		if (snprintf(candidate, sizeof(candidate), "%s/../conf/bbsd.conf.default", TEST_SRCDIR) <
				(int)sizeof(candidate) &&
			realpath(candidate, default_conf) != NULL)
		{
			// VPATH build: conf lives in the source tree, not the build tree
		}
		else
#endif
		{
			printf("FAIL: cannot locate conf/bbsd.conf.default\n");
			return 1;
		}
	}

	// CLI options
	{
		const char *argv_v[] = {"innbbsd", "-v", NULL};
		const char *argv_h[] = {"innbbsd", "-h", NULL};
		const char *argv_C[] = {"innbbsd", "-C", NULL};
		const char *argv_bad[] = {"innbbsd", "--definitely-invalid", NULL};

		CHECK(run_cli(bin_path, "/tmp", argv_v, out, sizeof(out), &rc) == 0 && rc == 0 &&
				  strstr(out, "innbbsd " INNBBSD_VERSION) != NULL,
			  "-v exits 0 and prints version");
		CHECK(run_cli(bin_path, "/tmp", argv_h, out, sizeof(out), &rc) == 0 && rc == 0 &&
				  strstr(out, "Usage: innbbsd") != NULL,
			  "-h exits 0 and prints usage");
		CHECK(run_cli(bin_path, "/tmp", argv_C, out, sizeof(out), &rc) == 0 && rc == 0 &&
				  strstr(out, "--with-mariadb") != NULL,
			  "-C exits 0 and prints compile config");
		CHECK(run_cli(bin_path, "/tmp", argv_bad, out, sizeof(out), &rc) == 0 && rc == 1 &&
				  strstr(out, "Invalid arguments") != NULL,
			  "invalid argument exits 1");
	}

	// Missing configuration fails before opening the database
	if (make_sandbox(sandbox_a, sizeof(sandbox_a), "source", bin_path, default_conf,
					 NULL, NULL, NULL, NULL, 0, bin_a, sizeof(bin_a), log_a, sizeof(log_a),
					 err_a, sizeof(err_a)) == 0)
	{
		CHECK(run_cli(bin_a, "/", argv_check, out, sizeof(out), &rc) == 0 && rc != 0,
			  "missing conf exits nonzero");
		CHECK(file_contains(err_a, "load_conf"), "missing conf error logged");
	}
	else
	{
		CHECK(0, "create missing-conf sandbox");
	}

	// No listener and no news_server fails preflight before DB access
	if (make_sandbox(sandbox_b, sizeof(sandbox_b), "source", bin_path, default_conf,
					 "127.0.0.1", "no_such_user_cli", "bad", "no_such_db_cli", 0,
					 bin_b, sizeof(bin_b), log_b, sizeof(log_b), err_b, sizeof(err_b)) == 0)
	{
		CHECK(run_cli(bin_b, "/tmp", argv_check, out, sizeof(out), &rc) == 0 && rc != 0,
			  "no port/server exits nonzero");
		CHECK(file_contains(err_b, "Both innd_port and news_server are unset"),
			  "no port/server error logged");
		CHECK(file_contains(log_b, "Starting innbbsd"), "common log written");
		CHECK(!file_contains(log_b, "Both innd_port and news_server are unset"),
			  "error not written to common log");

		unlink(log_b);
		unlink(err_b);
		CHECK(run_cli(bin_b, "/", argv_check_log, out, sizeof(out), &rc) == 0 && rc != 0 &&
				  strstr(out, "Starting innbbsd") != NULL,
			  "--display-log mirrors common log to stderr");
		CHECK(file_is_empty(log_b), "--display-log redirects common log file");
	}
	else
	{
		CHECK(0, "create no-port sandbox");
	}

	// Database failure is logged to the error log, not stdout or common log
	if (make_sandbox(sandbox_c, sizeof(sandbox_c), "source", bin_path, default_conf,
					 "127.0.0.1", "no_such_user_cli", "bad", "no_such_db_cli", 17779,
					 bin_c, sizeof(bin_c), log_c, sizeof(log_c), err_c, sizeof(err_c)) == 0)
	{
		CHECK(run_cli(bin_c, "/tmp", argv_check, out, sizeof(out), &rc) == 0 && rc != 0,
			  "bad database exits nonzero");
		CHECK(file_contains(err_c, "db_open() error"), "bad database error logged");
		CHECK(!file_contains(log_c, "db_open() error"), "bad database error not in common log");
		CHECK(strstr(out, "db_open() error") == NULL, "bad database error hidden from stderr");

		unlink(log_c);
		unlink(err_c);
		CHECK(run_cli(bin_c, "/tmp", argv_check_err, out, sizeof(out), &rc) == 0 && rc != 0 &&
				  strstr(out, "db_open() error") != NULL,
			  "--display-error-log mirrors error log to stderr");
		CHECK(file_is_empty(err_c), "--display-error-log redirects error log file");
	}
	else
	{
		CHECK(0, "create bad-db sandbox");
	}

	// Installed layout resolves conf/ one level above bin/
	if (make_sandbox(sandbox_i, sizeof(sandbox_i), "install", bin_path, default_conf,
					 "127.0.0.1", "no_such_user_cli", "bad", "no_such_db_cli", 0,
					 bin_i, sizeof(bin_i), log_i, sizeof(log_i), err_i, sizeof(err_i)) == 0)
	{
		CHECK(run_cli(bin_i, "/", argv_check, out, sizeof(out), &rc) == 0 && rc != 0,
			  "installed layout reads conf and exits nonzero on preflight");
		CHECK(file_contains(err_i, "Both innd_port and news_server are unset"),
			  "installed layout preflight error logged");
	}
	else
	{
		CHECK(0, "create install sandbox");
	}

	// Optional DB-backed success and daemon lifecycle checks
	if (host != NULL && user != NULL && password != NULL && database != NULL)
	{
		strncpy(DB_host, host, sizeof(DB_host) - 1);
		strncpy(DB_username, user, sizeof(DB_username) - 1);
		strncpy(DB_password, password, sizeof(DB_password) - 1);
		strncpy(DB_database, database, sizeof(DB_database) - 1);
		strncpy(DB_timezone, "+00:00", sizeof(DB_timezone) - 1);
		DB_ca_cert[0] = '\0';

		db = db_open();
		if (db == NULL)
		{
			printf("SKIP: db_open() failed\n");
		}
		else
		{
			long existing = db_query_long(db, "SELECT COUNT(*) FROM information_schema.tables "
											  "WHERE table_schema = DATABASE() AND table_name IN "
											  "('innd_conf','innd_log','innd_state','innd_access','bbs',"
											  "'bbs_content','bbs_article_op','user_list')");

			if (existing == 0)
			{
				if (create_fixture(db) == 0)
				{
					fixture_created = 1;
					can_check_success = 1;
				}
				else
				{
					CHECK(0, "create DB fixture tables");
				}
			}
			else if (existing > 0)
			{
				can_check_success = (db_query_long(db, "SELECT COUNT(*) FROM innd_conf") > 0);
			}
		}
	}
	else
	{
		printf("SKIP: set LBBS_TEST_DB_HOST/USER/PASSWORD/DATABASE to run the CLI DB lifecycle tier\n");
	}

	if (can_check_success)
	{
		CHECK(make_sandbox(sandbox_s, sizeof(sandbox_s), "source", bin_path, default_conf,
						   host, user, password, database, port,
						   bin_s, sizeof(bin_s), log_s, sizeof(log_s), err_s, sizeof(err_s)) == 0,
			  "create success sandbox");
		if (sandbox_s[0] != '\0')
		{
			CHECK(run_cli(bin_s, "/tmp", argv_check, out, sizeof(out), &rc) == 0 && rc == 0,
				  "--check succeeds from unrelated cwd");
			CHECK(file_contains(log_s, "Configuration and database check passed"),
				  "--check success recorded in common log");
			CHECK(!file_contains(err_s, "Configuration and database check passed"),
				  "success not recorded in error log");

			CHECK(run_cli(bin_s, "/", argv_check_log, out, sizeof(out), &rc) == 0 && rc == 0 &&
					  strstr(out, "Configuration and database check passed") != NULL,
				  "--display-log mirrors successful check output");

			remove_tree(sandbox_i);
			sandbox_i[0] = '\0';
			CHECK(make_sandbox(sandbox_i, sizeof(sandbox_i), "install", bin_path, default_conf,
							   host, user, password, database, port,
							   bin_i, sizeof(bin_i), log_i, sizeof(log_i), err_i, sizeof(err_i)) == 0,
				  "create success install sandbox");
			if (sandbox_i[0] != '\0')
			{
				CHECK(run_cli(bin_i, "/", argv_check, out, sizeof(out), &rc) == 0 && rc == 0,
					  "installed layout --check succeeds");
				CHECK(file_contains(log_i, "Configuration and database check passed"),
					  "installed layout writes common log");
			}

			if (fixture_created)
			{
				pid_t pid = fork();

				if (pid == 0)
				{
					int devnull = open("/dev/null", O_RDWR);

					if (devnull >= 0)
					{
						dup2(devnull, STDOUT_FILENO);
						dup2(devnull, STDERR_FILENO);
						close(devnull);
					}
					execl(bin_s, bin_s, "-f", (char *)NULL);
					_exit(127);
				}
				CHECK(pid > 0, "fork daemon");
				if (pid > 0)
				{
					int ready = 0;
					int child_exited = 0;
					int fd = -1;

					for (int i = 0; i < 100; i++)
					{
						if (file_contains(log_s, "innbbsd ready:"))
						{
							ready = 1;
							break;
						}
						if (waitpid(pid, &rc, WNOHANG) == pid)
						{
							child_exited = 1;
							break;
						}
						sleep_ms(50);
					}
					CHECK(ready, "daemon reaches ready state");
					if (ready)
					{
						char reply[1024];

						for (int i = 0; i < 30 && fd < 0; i++)
						{
							fd = connect_port((unsigned short)port);
							if (fd < 0)
							{
								sleep_ms(50);
							}
						}
						CHECK(fd >= 0, "daemon listens on innd_port");
						if (fd >= 0)
						{
							struct timeval tv = {3, 0};
							char mid_takethis[128];
							char mid_ihave[128];
							char article[2048];
							char cmd[256];

							setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
							CHECK(read_nntp_line(fd, reply, sizeof(reply)) == 0 &&
									  strstr(reply, "200 innbbsd ready.") != NULL,
								  "daemon sends NNTP greeting");

							// Kill the daemon's DB connections; the next command must reconnect
							if (db != NULL)
							{
								CHECK(kill_other_db_connections(db) >= 1,
									  "killed at least one daemon DB connection");
							}

							CHECK(send(fd, "MODE STREAM\r\n", 13, 0) == 13, "send MODE STREAM");
							CHECK(read_nntp_line(fd, reply, sizeof(reply)) == 0 &&
									  strstr(reply, "203 ") != NULL,
								  "MODE STREAM after DB kill -> 203");

							snprintf(mid_takethis, sizeof(mid_takethis), "<cli.reconnect.%ld@x>", (long)getpid());
							snprintf(cmd, sizeof(cmd), "CHECK %s\r\n", mid_takethis);
							CHECK(send(fd, cmd, strlen(cmd), 0) == (ssize_t)strlen(cmd), "send CHECK after DB kill");
							CHECK(read_nntp_line(fd, reply, sizeof(reply)) == 0 &&
									  strstr(reply, "238 ") != NULL,
								  "CHECK after DB kill reconnects -> 238");

							snprintf(article, sizeof(article),
									 "From: CLI <cli@example.com>\r\n"
									 "Newsgroups: cli.test\r\n"
									 "Subject: cli reconnect article\r\n"
									 "Message-ID: %s\r\n"
									 "Date: Mon, 01 Jan 2024 00:00:00 +0000\r\n"
									 "Path: cli.example!test\r\n"
									 "Organization: Other BBS\r\n"
									 "\r\n"
									 "reconnect body\r\n"
									 ".\r\n", mid_takethis);
							snprintf(cmd, sizeof(cmd), "TAKETHIS %s\r\n", mid_takethis);
							CHECK(send(fd, cmd, strlen(cmd), 0) == (ssize_t)strlen(cmd), "send TAKETHIS after DB kill");
							CHECK(send(fd, article, strlen(article), 0) == (ssize_t)strlen(article),
								  "send TAKETHIS article after DB kill");
							CHECK(read_nntp_line(fd, reply, sizeof(reply)) == 0 &&
									  strstr(reply, "239 ") != NULL,
								  "TAKETHIS after DB kill -> 239");

							snprintf(mid_ihave, sizeof(mid_ihave), "<cli.ihave.%ld@x>", (long)getpid());
							snprintf(cmd, sizeof(cmd), "IHAVE %s\r\n", mid_ihave);
							CHECK(send(fd, cmd, strlen(cmd), 0) == (ssize_t)strlen(cmd), "send IHAVE after DB kill");
							CHECK(read_nntp_line(fd, reply, sizeof(reply)) == 0 &&
									  strstr(reply, "335 ") != NULL,
								  "IHAVE after DB kill -> 335");
							snprintf(article, sizeof(article),
									 "From: CLI <cli@example.com>\r\n"
									 "Newsgroups: cli.test\r\n"
									 "Subject: cli reconnect article\r\n"
									 "Message-ID: %s\r\n"
									 "Date: Mon, 01 Jan 2024 00:00:00 +0000\r\n"
									 "Path: cli.example!test\r\n"
									 "Organization: Other BBS\r\n"
									 "\r\n"
									 "reconnect body 2\r\n"
									 ".\r\n", mid_ihave);
							CHECK(send(fd, article, strlen(article), 0) == (ssize_t)strlen(article),
								  "send IHAVE article after DB kill");
							CHECK(read_nntp_line(fd, reply, sizeof(reply)) == 0 &&
									  strstr(reply, "235 ") != NULL,
								  "IHAVE after DB kill -> 235");

							if (fixture_created)
							{
								CHECK(db_query_long(db, "SELECT COUNT(*) FROM bbs "
														"WHERE title = 'cli reconnect article'") == 2,
									  "articles stored after reconnect");
								CHECK(db_query_long(db, "SELECT COUNT(*) FROM innd_log "
														"WHERE dir = 'I' AND server = 'cli-peer'") == 2,
									  "innd_log written after reconnect");
							}

							CHECK(send(fd, "QUIT\r\n", 6, 0) == 6, "send QUIT");
							CHECK(read_nntp_line(fd, reply, sizeof(reply)) == 0 &&
									  strstr(reply, "205 ") != NULL,
								  "QUIT -> 205");
							close(fd);
						}
					}
					if (ready)
					{
						int status = 0;

						kill(pid, SIGTERM);
						if (waitpid(pid, &status, 0) == pid)
						{
							CHECK(WIFEXITED(status) && WEXITSTATUS(status) == 0,
								  "SIGTERM exits cleanly");
						}
						else
						{
							CHECK(0, "waitpid daemon after SIGTERM");
						}
					}
					else if (!child_exited)
					{
						int status = 0;

						kill(pid, SIGKILL);
						(void)waitpid(pid, &status, 0);
					}
					CHECK(file_contains(log_s, "Shutting down: closing peers and database"),
						  "shutdown start logged");
					CHECK(file_contains(log_s, "innbbsd stopped"), "shutdown completion logged");
					CHECK(!file_contains(err_s, "[ERROR]"), "daemon error log clean");
					{
						int probe = connect_port((unsigned short)port);

						CHECK(probe < 0, "listener closed after SIGTERM");
						if (probe >= 0)
						{
							close(probe);
						}
					}
				}
			}
		}
	}
	else if (fixture_created == 0 && db != NULL)
	{
		printf("note: existing database schema has no innd_conf row; success/lifecycle checks skipped\n");
	}

	if (db != NULL)
	{
		if (fixture_created)
		{
			drop_fixture(db);
		}
		mysql_close(db);
	}

	remove_tree(sandbox_a);
	remove_tree(sandbox_b);
	remove_tree(sandbox_c);
	remove_tree(sandbox_s);
	remove_tree(sandbox_i);

	printf("innbbsd_cli: %d of %d checks passed\n", check_count - failed_count, check_count);
	return (failed_count == 0 ? 0 : 1);
}
