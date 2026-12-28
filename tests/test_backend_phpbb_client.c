/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * test_backend_phpbb_client
 *   - tester for phpBB worker protocol client with a fake persistent worker
 *
 * Copyright (C) 2004-2005, 2025-2026  Ling YE <leaflet@leafok.com>
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "backend_phpbb_client.h"
#include "bbs.h"
#include "common.h"
#include "log.h"
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

char BBS_phpbb_worker[BBS_backend_path_max_len];
char BBS_phpbb_root[BBS_backend_path_max_len];
char BBS_phpbb_daemon[BBS_backend_path_max_len];
int BBS_phpbb_worker_count = BBS_phpbb_worker_count_default;

static const char FAKE_WORKER_SCRIPT_HEAD[] =
	"#!/bin/sh\n"
	"LOG=\"$FAKE_WORKER_LOG\"\n"
	"CTL=\"$FAKE_WORKER_CTL\"\n"
	"printf 'ROOT=%s\\n' \"$LBBS_PHPBB_ROOT\" >> \"$LOG\"\n"
	"while IFS= read -r line; do\n"
	"  printf 'REQ=%s\\n' \"$line\" >> \"$LOG\"\n"
	"  mode=normal\n"
	"  if [ -n \"$CTL\" ] && [ -f \"$CTL\" ]; then\n"
	"    IFS= read -r mode < \"$CTL\"\n"
	"  fi\n"
	"  case \"$mode\" in\n"
	"    fail)\n"
	"      printf '%s\\n' '{\"type\":\"end\",\"ok\":false,\"error\":\"auth_failed\",\"error_message\":\"bad login\"}'\n"
	"      continue\n"
	"      ;;\n"
	"    exit)\n"
	"      exit 7\n"
	"      ;;\n"
	"  esac\n"
	"  case \"$line\" in\n"
	"    *'\"action\":\"ping\"'*)\n"
	"      printf '%s\\n' '{\"type\":\"end\",\"ok\":true,\"worker_version\":\"1.2.3\",\"phpbb_version\":\"3.3.14\",\"table_prefix\":\"phpbb_\",\"lbbs_change_log\":true}'\n"
	"      ;;\n"
	"    *'\"action\":\"board_url\"'*)\n"
	"      printf '%s\\n' '{\"type\":\"end\",\"ok\":true,\"board_url\":\"http://bbs.example.test/phpbb/\"}'\n"
	"      ;;\n"
	"    *'\"action\":\"auth\"'*)\n"
	"      printf '%s\\n' '{\"type\":\"end\",\"ok\":true,\"uid\":42,\"username\":\"alice\",\"email\":\"alice@example.com\",\"timezone\":\"Asia/Shanghai\",\"user_type\":3,\"group_id\":5,\"user_posts\":9,\"is_admin\":1}'\n"
	"      ;;\n"
	"    *'\"action\":\"boards\"'*)\n"
	"      printf '%s\\n' '{\"type\":\"board\",\"board_id\":2,\"parent_id\":1,\"forum_type\":1,\"status\":1,\"article_count\":5,\"can_read\":1,\"can_post\":1,\"can_reply\":0,\"can_moderate\":1,\"moderator_count\":2,\"moderator_1\":\"alice\",\"moderator_2\":\"bob \\u4e2d\",\"name\":\"Forum \\\"A\\\" \\u4e2d\",\"title\":\"\\u7ad9\\u957f\\u5de5\\u4f5c\\u5ba4\"}'\n"
	"      printf '%s\\n' '{\"type\":\"end\",\"ok\":true}'\n"
	"      ;;\n"
	"    *'\"action\":\"snapshot\"'*)\n"
	"      printf '%s\\n' '{\"type\":\"article\",\"article_id\":10,\"thread_id\":10,\"board_id\":2,\"parent_post_id\":10,\"change_id\":0,\"sub_dt\":1700000000,\"poster_id\":7,\"visible\":1,\"lock\":0,\"ontop\":0,\"transship\":0,\"post_visibility\":1,\"topic_visibility\":1,\"attachment_count\":2,\"attach_1_id\":501,\"attach_1_filename\":\"report final.txt\",\"attach_1_size\":1234,\"attach_2_id\":502,\"attach_2_filename\":\"\\u56fe\\u7247.jpg\",\"attach_2_size\":99,\"action\":\"\",\"entity\":\"post\",\"revision\":\"r1\",\"title\":\"Hello\",\"author\":\"bob\",\"sub_ip\":\"1.2.3.4\",\"bbcode_uid\":\"u1\",\"content\":\"line1\\nline2 \\\"q\\\" \\u4e2d\"}'\n"
	"      printf '%s\\n' '{\"type\":\"end\",\"ok\":true,\"next_cursor\":\"101\",\"has_more\":1,\"count\":1}'\n"
	"      ;;\n"
	"    *'\"action\":\"changes\"'*)\n"
	"      printf '%s\\n' '{\"type\":\"change\",\"object_id\":11,\"article_id\":99,\"thread_id\":10,\"board_id\":2,\"parent_id\":10,\"change_id\":77,\"sub_dt\":0,\"poster_id\":0,\"visible\":0,\"lock\":0,\"ontop\":0,\"action\":\"delete\",\"entity\":\"post\",\"title\":\"\",\"author\":\"\",\"sub_ip\":\"\",\"revision\":\"r2\"}'\n"
	"      printf '%s\\n' '{\"type\":\"board\",\"board_id\":99,\"attachment_count\":100}'\n"
	"      printf '%s\\n' '{\"type\":\"end\",\"ok\":true,\"next_cursor\":\"205\",\"has_more\":0,\"count\":2}'\n"
	"      ;;\n"
	"    *'\"action\":\"cursor\"'*)\n"
	"      printf '%s\\n' '{\"type\":\"end\",\"ok\":true,\"cursor\":\"777\"}'\n"
	"      ;;\n"
	"    *'\"action\":\"user_list\"'*)\n"
	"      printf '%s\\n' '{\"type\":\"user\",\"uid\":42,\"username\":\"alice\",\"signup_dt\":1700000001,\"last_login_dt\":1700000002,\"birthday\":1700000003,\"exp\":7}'\n"
	"      printf '%s\\n' '{\"type\":\"user\",\"uid\":43,\"username\":\"bob \\u4e2d\",\"signup_dt\":1700000101,\"last_login_dt\":1700000102,\"birthday\":0,\"exp\":0}'\n"
	"      printf '%s\\n' '{\"type\":\"end\",\"ok\":true,\"count\":2,\"user_count\":2}'\n"
	"      ;;\n"
	"    *'\"action\":\"online_list\"'*)\n"
	"      printf '%s\\n' '{\"type\":\"online_user\",\"uid\":42,\"username\":\"alice\",\"session_id\":\"sess-a\",\"ip\":\"203.0.113.7\",\"current_action\":\"VIEW_ARTICLE\",\"login_tm\":1700000100,\"last_tm\":1700000200}'\n"
	"      printf '%s\\n' '{\"type\":\"online_user\",\"uid\":43,\"username\":\"bob \\u4e2d\",\"session_id\":\"sess-b\",\"ip\":\"198.51.100.9\",\"current_action\":\"MENU\",\"login_tm\":1700000300,\"last_tm\":1700000400}'\n"
	"      printf '%s\\n' '{\"type\":\"end\",\"ok\":true,\"user_count\":2,\"guest_count\":5}'\n"
	"      ;;\n"
	"    *'\"action\":\"online\"'*)\n"
	"      printf '%s\\n' '{\"type\":\"end\",\"ok\":true,\"session_id\":\"sess123\"}'\n"
	"      ;;\n"
	"    *'\"action\":\"offline\"'*)\n"
	"      printf '%s\\n' '{\"type\":\"end\",\"ok\":true}'\n"
	"      ;;\n";

static const char FAKE_WORKER_SCRIPT_TAIL[] =
	"    *'\"action\":\"view_log\"'*)\n"
	"      printf '%s\\n' '{\"type\":\"view\",\"aid\":10}'\n"
	"      printf '%s\\n' '{\"type\":\"view\",\"aid\":20}'\n"
	"      printf '%s\\n' '{\"type\":\"view\",\"aid\":30}'\n"
	"      printf '%s\\n' '{\"type\":\"end\",\"ok\":true,\"count\":3}'\n"
	"      ;;\n"
	"    *'\"action\":\"view_log_save\"'*)\n"
	"      printf '%s\\n' '{\"type\":\"end\",\"ok\":true}'\n"
	"      ;;\n"
	"    *'\"action\":\"favorite_load\"'*)\n"
	"      printf '%s\\n' '{\"type\":\"favorite\",\"aid\":10}'\n"
	"      printf '%s\\n' '{\"type\":\"favorite\",\"aid\":20}'\n"
	"      printf '%s\\n' '{\"type\":\"favorite\",\"aid\":30}'\n"
	"      printf '%s\\n' '{\"type\":\"end\",\"ok\":true,\"count\":3}'\n"
	"      ;;\n"
	"    *'\"action\":\"favorite_save\"'*)\n"
	"      printf '%s\\n' '{\"type\":\"end\",\"ok\":true}'\n"
	"      ;;\n"
	"    *'\"action\":\"friend_load\"'*)\n"
	"      printf '%s\\n' '{\"type\":\"friend\",\"uid\":50}'\n"
	"      printf '%s\\n' '{\"type\":\"friend\",\"uid\":60}'\n"
	"      printf '%s\\n' '{\"type\":\"friend\",\"uid\":70}'\n"
	"      printf '%s\\n' '{\"type\":\"end\",\"ok\":true,\"count\":3}'\n"
	"      ;;\n"
	"    *'\"action\":\"friend_save\"'*)\n"
	"      printf '%s\\n' '{\"type\":\"end\",\"ok\":true}'\n"
	"      ;;\n"
	"    *'\"action\":\"reply\"'*|*'\"action\":\"post\"'*|*'\"action\":\"edit\"'*|*'\"action\":\"delete\"'*)\n"
	"      printf '%s\\n' '{\"type\":\"end\",\"ok\":true,\"post_id\":321,\"topic_id\":55,\"forum_id\":2,\"revision\":\"rev9\",\"redirect\":\"/viewtopic.php?t=55\"}'\n"
	"      ;;\n"
	"    *'\"action\":\"fetch\"'*)\n"
	"      printf '%s\\n' '{\"type\":\"end\",\"ok\":true,\"post_id\":321,\"topic_id\":55,\"forum_id\":2,\"poster_id\":7,\"subject\":\"Subj\",\"revision\":\"revA\",\"reply_note\":1,\"message\":\"body\\n\\u4e2d\\\"\"}'\n"
	"      ;;\n"
	"    *)\n"
	"      printf '%s\\n' '{\"type\":\"end\",\"ok\":false,\"error\":\"unknown_action\",\"error_message\":\"unexpected\"}'\n"
	"      ;;\n"
	"  esac\n"
	"done\n";

static int check_count = 0;
static int failed_count = 0;
static char script_path[64];
static char log_path[64];
static char ctl_path[64];
static char log_buf[16384];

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
		printf("FAILED: %s = [%s], expected [%s]\n", what, actual, expected);
	}
}

static void check_contains(const char *hay, const char *needle, const char *what)
{
	check_count++;
	if (strstr(hay, needle) == NULL)
	{
		failed_count++;
		printf("FAILED: %s: log does not contain [%s]\n", what, needle);
	}
}

static void check_not_contains(const char *hay, const char *needle, const char *what)
{
	check_count++;
	if (strstr(hay, needle) != NULL)
	{
		failed_count++;
		printf("FAILED: %s: log unexpectedly contains [%s]\n", what, needle);
	}
}

static void read_log(void)
{
	FILE *fp;
	size_t n;

	fp = fopen(log_path, "r");
	if (fp == NULL)
	{
		log_buf[0] = '\0';
		return;
	}
	n = fread(log_buf, 1, sizeof(log_buf) - 1, fp);
	log_buf[n] = '\0';
	fclose(fp);
}

static void clear_log(void)
{
	FILE *fp = fopen(log_path, "w");
	if (fp != NULL)
	{
		fclose(fp);
	}
}

static void write_ctl(const char *mode)
{
	FILE *fp = fopen(ctl_path, "w");
	if (fp == NULL)
	{
		printf("cannot write control file\n");
		return;
	}
	fprintf(fp, "%s\n", mode);
	fclose(fp);
}

int log_printf(enum log_level_t log_level, const char *app_file, int app_line, const char *format, ...)
{
	(void)log_level;
	(void)app_file;
	(void)app_line;
	(void)format;
	return 0;
}

static int collect_board_cb(void *ctx, const BBS_BACKEND_BOARD *board)
{
	BBS_BACKEND_BOARD *out = ctx;
	*out = *board;
	return 0;
}

static int abort_board_cb(void *ctx, const BBS_BACKEND_BOARD *board)
{
	(void)ctx;
	(void)board;
	return 1;
}

typedef struct online_collect_t
{
	BBS_BACKEND_ONLINE_USER users[4];
	int count;
} ONLINE_COLLECT;

static int collect_online_cb(void *ctx, const BBS_BACKEND_ONLINE_USER *user)
{
	ONLINE_COLLECT *out = ctx;
	int idx = out->count;

	if (idx < 4)
	{
		out->users[idx] = *user;
	}
	out->count++;
	return 0;
}

static int abort_online_cb(void *ctx, const BBS_BACKEND_ONLINE_USER *user)
{
	(void)ctx;
	(void)user;
	return 1;
}

typedef struct user_collect_t
{
	BBS_BACKEND_USER_LIST_ITEM users[4];
	int count;
} USER_COLLECT;

static int collect_user_cb(void *ctx, const BBS_BACKEND_USER_LIST_ITEM *user)
{
	USER_COLLECT *out = ctx;
	int idx = out->count;

	if (idx < 4)
	{
		out->users[idx] = *user;
	}
	out->count++;
	return 0;
}

static int abort_user_cb(void *ctx, const BBS_BACKEND_USER_LIST_ITEM *user)
{
	(void)ctx;
	(void)user;
	return 1;
}

typedef struct article_collect_t
{
	BBS_BACKEND_ARTICLE articles[4];
	char content[4][256];
	int count;
} ARTICLE_COLLECT;

static int collect_article_cb(void *ctx, const BBS_BACKEND_ARTICLE *article)
{
	ARTICLE_COLLECT *out = ctx;
	int idx = out->count;

	if (idx < 4)
	{
		out->articles[idx] = *article;
		if (article->content != NULL)
		{
			snprintf(out->content[idx], sizeof(out->content[idx]), "%s", article->content);
			out->articles[idx].content = out->content[idx];
		}
		else
		{
			out->content[idx][0] = '\0';
			out->articles[idx].content = NULL;
		}
	}
	out->count++;
	return 0;
}

int main(void)
{
	char tmpl_script[] = "/tmp/lbbs_fake_worker_XXXXXX";
	char tmpl_log[] = "/tmp/lbbs_fake_worker_log_XXXXXX";
	char tmpl_ctl[] = "/tmp/lbbs_fake_worker_ctl_XXXXXX";
	char err[512];
	char cursor[64];
	char out_session[64];
	BBS_BACKEND_PHPBB *backend;
	BBS_BACKEND_PHPBB *shared;
	BBS_BACKEND_PING ping;
	char board_url[256];
	BBS_BACKEND_USER user;
	BBS_BACKEND_BOARD board;
	BBS_BACKEND_REPLY reply;
	BBS_BACKEND_POST post;
	ARTICLE_COLLECT collected;
	int fd;
	int has_more;
	int count;
	int out_count;

	printf("Testing #1: client creation and ping ...\n");
	fd = mkstemp(tmpl_script);
	if (fd < 0)
	{
		printf("mkstemp script failed\n");
		return 1;
	}
	close(fd);
	strncpy(script_path, tmpl_script, sizeof(script_path) - 1);
	fd = mkstemp(tmpl_log);
	if (fd < 0)
	{
		printf("mkstemp log failed\n");
		return 1;
	}
	close(fd);
	strncpy(log_path, tmpl_log, sizeof(log_path) - 1);
	fd = mkstemp(tmpl_ctl);
	if (fd < 0)
	{
		printf("mkstemp ctl failed\n");
		return 1;
	}
	close(fd);
	strncpy(ctl_path, tmpl_ctl, sizeof(ctl_path) - 1);
	{
		FILE *fp = fopen(script_path, "w");
		if (fp == NULL)
		{
			printf("write script failed\n");
			return 1;
		}
		fputs(FAKE_WORKER_SCRIPT_HEAD, fp);
		fputs(FAKE_WORKER_SCRIPT_TAIL, fp);
		fclose(fp);
	}
	chmod(script_path, 0700);
	write_ctl("normal");
	setenv("LBBS_PHP_CLI", "/bin/sh", 1);
	setenv("FAKE_WORKER_LOG", log_path, 1);
	setenv("FAKE_WORKER_CTL", ctl_path, 1);

	check_int(bbs_backend_phpbb_create(NULL, NULL, NULL) == NULL, 1, "NULL worker path rejected");
	check_int(bbs_backend_phpbb_create("", NULL, NULL) == NULL, 1, "empty worker path rejected");
	backend = bbs_backend_phpbb_create(script_path, "/tmp/fake_root", NULL);
	check_int(backend != NULL, 1, "backend created");
	if (backend == NULL)
	{
		return 1;
	}

	clear_log();
	memset(&ping, 0, sizeof(ping));
	check_int(bbs_backend_phpbb_ping(backend, &ping, err, sizeof(err)), 0, "ping succeeds");
	check_str(ping.worker_version, "1.2.3", "worker version parsed");
	check_str(ping.phpbb_version, "3.3.14", "phpbb version parsed");
	check_str(ping.table_prefix, "phpbb_", "table prefix parsed");
	check_int(ping.change_log_exists, 1, "change log flag parsed");
	read_log();
	check_contains(log_buf, "ROOT=/tmp/fake_root", "worker root environment passed");
	check_contains(log_buf, "REQ={\"action\":\"ping\"}", "ping request serialized");

	check_int(bbs_backend_phpbb_ping(backend, NULL, err, sizeof(err)), -1, "NULL ping output rejected");
	check_str(err, "invalid_arg: ping is NULL", "NULL ping error reported");

	clear_log();
	check_int(bbs_backend_phpbb_ping(backend, &ping, err, sizeof(err)), 0, "second ping succeeds");
	read_log();
	check_not_contains(log_buf, "ROOT=", "persistent worker is not restarted for second ping");

	write_ctl("fail");
	clear_log();
	check_int(bbs_backend_phpbb_ping(backend, &ping, err, sizeof(err)), -1, "worker error end record fails call");
	check_str(err, "auth_failed: bad login", "worker error code and message reported");
	read_log();
	check_contains(log_buf, "REQ=", "failed request reached worker");
	write_ctl("normal");
	clear_log();
	check_int(bbs_backend_phpbb_ping(backend, &ping, err, sizeof(err)), 0, "worker continues after error record");
	read_log();
	check_not_contains(log_buf, "ROOT=", "error record does not restart persistent worker");

	write_ctl("fail");
	clear_log();
	strncpy(board_url, "keep", sizeof(board_url) - 1);
	check_int(bbs_backend_phpbb_board_url(backend, board_url, sizeof(board_url), err, sizeof(err)), -1,
			  "board_url worker error fails call");
	check_str(board_url, "", "board_url worker error clears output");
	check_str(err, "auth_failed: bad login", "board_url worker error reported");
	write_ctl("normal");

	clear_log();
	check_int(bbs_backend_phpbb_board_url(backend, board_url, sizeof(board_url), err, sizeof(err)), 0,
			  "board_url succeeds");
	check_str(board_url, "http://bbs.example.test/phpbb", "board_url trailing slash stripped");
	read_log();
	check_contains(log_buf, "REQ={\"action\":\"board_url\"}", "board_url request serialized");

	clear_log();
	check_int(bbs_backend_phpbb_board_url(backend, board_url, sizeof(board_url), err, sizeof(err)), 0,
			  "second board_url succeeds");
	read_log();
	check_not_contains(log_buf, "REQ=", "board_url cached after first fetch");
	check_int(bbs_backend_phpbb_board_url(backend, NULL, sizeof(board_url), err, sizeof(err)), -1,
			  "NULL board_url output rejected");
	check_int(bbs_backend_phpbb_board_url(backend, board_url, 0, err, sizeof(err)), -1,
			  "zero board_url buffer rejected");
	check_int(bbs_backend_phpbb_board_url(backend, board_url, 8, err, sizeof(err)), -1,
			  "short board_url buffer rejected");

	printf("Testing #2: auth and JSON escaping ...\n");
	clear_log();
	memset(&user, 0, sizeof(user));
	check_int(bbs_backend_phpbb_auth(backend, "u\"ser", "p\\w\n", "10.0.0.5", &user, err, sizeof(err)), 0,
			  "auth succeeds");
	check_int(user.uid, 42, "uid parsed");
	check_str(user.username, "alice", "username parsed");
	check_str(user.email, "alice@example.com", "email parsed");
	check_str(user.timezone, "Asia/Shanghai", "timezone parsed");
	check_int(user.user_type, 3, "user_type parsed");
	check_int(user.group_id, 5, "group_id parsed");
	check_int(user.user_posts, 9, "user_posts parsed");
	check_int(user.is_admin, 1, "is_admin parsed");
	read_log();
	check_contains(log_buf, "\"username\":\"u\\\"ser\"", "username quote escaped");
	check_contains(log_buf, "\"password\":\"p\\\\w\\n\"", "password backslash and newline escaped");
	check_contains(log_buf, "\"client_ip\":\"10.0.0.5\"", "auth client ip serialized");
	check_int(bbs_backend_phpbb_auth(NULL, "u", "p", "ip", &user, err, sizeof(err)), -1, "NULL backend rejected");
	check_int(bbs_backend_phpbb_auth(backend, NULL, "p", "ip", &user, err, sizeof(err)), -1, "NULL username rejected");
	check_int(bbs_backend_phpbb_auth(backend, "u", "p", "ip", NULL, err, sizeof(err)), -1, "NULL user output rejected");

	printf("Testing #3: boards and callback abort ...\n");
	clear_log();
	memset(&board, 0, sizeof(board));
	out_count = -1;
	check_int(bbs_backend_phpbb_boards(backend, 0, "10.0.0.5", collect_board_cb, &board, &out_count,
									   err, sizeof(err)),
			  0, "boards succeeds");
	check_int(out_count, 1, "board count returned");
	check_int(board.board_id, 2, "board id parsed");
	check_int(board.parent_id, 1, "board parent parsed");
	check_int(board.type, 1, "board forum type parsed");
	check_int(board.status, 1, "board status parsed");
	check_int(board.article_count, 5, "board article count parsed");
	check_int(board.can_read, 1, "board can_read parsed");
	check_int(board.can_post, 1, "board can_post parsed");
	check_int(board.can_reply, 0, "board can_reply parsed");
	check_int(board.can_moderate, 1, "board can_moderate parsed");
	check_str(board.name, "Forum \"A\" 中", "board name unescaped");
	check_str(board.title, "站长工作室", "board title unescaped");
	check_int(board.moderator_count, 2, "board moderator count parsed");
	check_str(board.moderators[0], "alice", "board moderator 1 parsed");
	check_str(board.moderators[1], "bob 中", "board moderator 2 unescaped");
	read_log();
	check_contains(log_buf, "\"action\":\"boards\",\"uid\":0,\"client_ip\":\"10.0.0.5\"", "boards request serialized");

	check_int(bbs_backend_phpbb_boards(backend, 0, "10.0.0.5", abort_board_cb, NULL, NULL,
									   err, sizeof(err)),
			  -1, "callback abort fails boards");
	check_str(err, "callback_aborted: record callback aborted", "callback abort error reported");
	clear_log();
	check_int(bbs_backend_phpbb_boards(backend, 0, "10.0.0.5", collect_board_cb, &board, &out_count,
									   err, sizeof(err)),
			  0, "boards recovers after callback abort");
	read_log();
	check_contains(log_buf, "ROOT=", "worker restarted after callback abort");

	printf("Testing #4: snapshot and changes ...\n");
	clear_log();
	memset(&collected, 0, sizeof(collected));
	strncpy(cursor, "unused", sizeof(cursor) - 1);
	has_more = -1;
	count = -1;
	check_int(bbs_backend_phpbb_snapshot(backend, "5", 2000, collect_article_cb, &collected,
										 cursor, sizeof(cursor), &has_more, &count, err, sizeof(err)),
			  0,
			  "snapshot succeeds");
	check_int(count, 1, "snapshot record count");
	check_int(has_more, 1, "snapshot has_more parsed");
	check_str(cursor, "101", "snapshot next_cursor parsed");
	check_int(collected.count, 1, "snapshot callback invoked once");
	check_str(collected.articles[0].record_type, "article", "snapshot record type");
	check_int(collected.articles[0].article_id, 10, "snapshot article id parsed");
	check_int(collected.articles[0].thread_id, 10, "snapshot thread id parsed");
	check_int(collected.articles[0].board_id, 2, "snapshot board id parsed");
	check_int(collected.articles[0].parent_post_id, 10, "snapshot parent id parsed");
	check_int(collected.articles[0].sub_dt, 1700000000L, "snapshot time parsed");
	check_int(collected.articles[0].poster_id, 7, "snapshot poster id parsed");
	check_str(collected.articles[0].revision, "r1", "snapshot revision parsed");
	check_str(collected.articles[0].title, "Hello", "snapshot title parsed");
	check_str(collected.articles[0].author, "bob", "snapshot author parsed");
	check_str(collected.articles[0].sub_ip, "1.2.3.4", "snapshot ip parsed");
	check_str(collected.articles[0].bbcode_uid, "u1", "snapshot uid parsed");
	check_str(collected.content[0], "line1\nline2 \"q\" 中", "snapshot content unescaped");
	check_int(collected.articles[0].attachment_count, 2, "snapshot attachment count parsed");
	check_int(collected.articles[0].attachments[0].attach_id, 501, "snapshot first attachment id");
	check_int(collected.articles[0].attachments[0].size, 1234, "snapshot first attachment size");
	check_str(collected.articles[0].attachments[0].filename, "report final.txt",
			  "snapshot first attachment filename");
	check_int(collected.articles[0].attachments[1].attach_id, 502, "snapshot second attachment id");
	check_int(collected.articles[0].attachments[1].size, 99, "snapshot second attachment size");
	check_str(collected.articles[0].attachments[1].filename, "图片.jpg",
			  "snapshot second attachment filename unescaped");
	read_log();
	check_contains(log_buf, "\"action\":\"snapshot\",\"cursor\":\"5\",\"limit\":1000", "snapshot limit clamped");

	clear_log();
	memset(&collected, 0, sizeof(collected));
	check_int(bbs_backend_phpbb_snapshot(backend, NULL, 0, NULL, NULL,
										 cursor, sizeof(cursor), &has_more, &count, err, sizeof(err)),
			  0,
			  "snapshot with defaults succeeds");
	check_int(count, 1, "snapshot count is still reported without callback");
	read_log();
	check_contains(log_buf, "\"cursor\":\"0\",\"limit\":1000", "snapshot defaults cursor and limit");

	clear_log();
	memset(&collected, 0, sizeof(collected));
	check_int(bbs_backend_phpbb_changes(backend, "101", 12, collect_article_cb, &collected,
										cursor, sizeof(cursor), &has_more, &count, err, sizeof(err)),
			  0,
			  "changes succeeds");
	check_int(collected.count, 2, "changes callback invoked for each parsed line");
	check_int(count, 2, "changes record count");
	check_int(has_more, 0, "changes has_more parsed");
	check_str(cursor, "205", "changes next_cursor parsed");
	check_str(collected.articles[0].record_type, "change", "change record type");
	check_int(collected.articles[0].article_id, 11, "change object_id overrides article_id");
	check_int(collected.articles[0].parent_post_id, 10, "change parent_id parsed");
	check_int(collected.articles[0].change_id, 77, "change id parsed");
	check_str(collected.articles[0].action, "delete", "change action parsed");
	check_str(collected.articles[0].entity, "post", "change entity parsed");
	check_int(collected.articles[0].visible, 0, "change visible parsed");
	check_int(collected.articles[0].content == NULL, 1, "missing content yields NULL");
	check_int(collected.articles[0].attachment_count, 0, "missing attachment count yields zero");
	check_str(collected.articles[1].record_type, "board", "non-article line passed through parser");
	check_int(collected.articles[1].attachment_count, BBS_BACKEND_ATTACHMENT_MAX,
			  "attachment count clamped to protocol max");
	read_log();
	check_contains(log_buf, "\"action\":\"changes\",\"cursor\":\"101\",\"limit\":12", "changes request serialized");

	printf("Testing #5: cursor and online status ...\n");
	clear_log();
	check_int(bbs_backend_phpbb_cursor(backend, cursor, sizeof(cursor), err, sizeof(err)), 0, "cursor succeeds");
	check_str(cursor, "777", "cursor value parsed");
	read_log();
	check_contains(log_buf, "\"action\":\"cursor\"", "cursor request serialized");
	check_int(bbs_backend_phpbb_cursor(backend, NULL, sizeof(cursor), err, sizeof(err)), -1, "NULL cursor rejected");
	check_str(err, "invalid_arg: cursor buffer is NULL", "NULL cursor error reported");

	clear_log();
	strncpy(out_session, "old", sizeof(out_session) - 1);
	check_int(bbs_backend_phpbb_online_update(backend, 42, "sess0", "f1 \"x\"", 3, 123456, "10.0.0.8",
											  out_session, sizeof(out_session), err, sizeof(err)),
			  0,
			  "online update succeeds");
	check_str(out_session, "sess123", "online session id parsed");
	read_log();
	check_contains(log_buf, "\"action\":\"online\",\"uid\":42,\"session_id\":\"sess0\",\"current_action\":\"f1 \\\"x\\\"\",\"forum_id\":3,\"start_time\":123456,\"client_ip\":\"10.0.0.8\"",
				   "online update request serialized");
	clear_log();
	snprintf(out_session, sizeof(out_session), "sess0");
	check_int(bbs_backend_phpbb_online_update(backend, 42, out_session, "MENU", 0, 123457, "10.0.0.8",
											  out_session, sizeof(out_session), err, sizeof(err)),
			  0,
			  "online update accepts aliased session buffer");
	check_str(out_session, "sess123", "aliased online session id parsed");
	read_log();
	check_contains(log_buf, "\"action\":\"online\",\"uid\":42,\"session_id\":\"sess0\",\"current_action\":\"MENU\"",
				   "aliased online update sends incoming session id");
	check_int(bbs_backend_phpbb_online_update(backend, 42, "", "", 0, 0, NULL,
											  out_session, sizeof(out_session), err, sizeof(err)),
			  -1,
			  "NULL online client ip rejected");

	clear_log();
	check_int(bbs_backend_phpbb_online_delete(backend, 42, "sess123", "10.0.0.8", err, sizeof(err)), 0,
			  "online delete succeeds");
	read_log();
	check_contains(log_buf, "\"action\":\"offline\",\"uid\":42,\"session_id\":\"sess123\",\"client_ip\":\"10.0.0.8\"",
				   "online delete request serialized");
	check_int(bbs_backend_phpbb_online_delete(backend, 42, "sess123", NULL, err, sizeof(err)), -1,
			  "NULL offline client ip rejected");

	{
		USER_COLLECT uc;
		int listed_count = -1;

		clear_log();
		memset(&uc, 0, sizeof(uc));
		check_int(bbs_backend_phpbb_user_list(backend, collect_user_cb, &uc,
											  &listed_count, err, sizeof(err)),
				  0, "user list succeeds");
		check_int(listed_count, 2, "user list count");
		check_int(uc.count, 2, "user list callback invoked per user");
		check_int(uc.users[0].uid, 42, "user list first uid");
		check_str(uc.users[0].username, "alice", "user list first username");
		check_int(uc.users[0].signup_dt, 1700000001L, "user list first signup time");
		check_int(uc.users[0].last_login_dt, 1700000002L, "user list first last login time");
		check_int(uc.users[0].birthday, 1700000003L, "user list first birthday");
		check_int(uc.users[0].exp, 7, "user list first exp");
		check_int(uc.users[1].uid, 43, "user list second uid");
		check_str(uc.users[1].username, "bob \u4e2d", "user list second username unescaped");
		check_int(uc.users[1].signup_dt, 1700000101L, "user list second signup time");
		check_int(uc.users[1].last_login_dt, 1700000102L, "user list second last login time");
		check_int(uc.users[1].birthday, 0, "user list second birthday");
		check_int(uc.users[1].exp, 0, "user list second exp");
		read_log();
		check_contains(log_buf, "REQ={\"action\":\"user_list\"}", "user list request serialized");

		listed_count = -1;
		check_int(bbs_backend_phpbb_user_list(backend, NULL, NULL,
											  &listed_count, err, sizeof(err)),
				  0, "user list without callback succeeds");
		check_int(listed_count, 2, "user list count reported without callback");

		check_int(bbs_backend_phpbb_user_list(backend, abort_user_cb, NULL,
											  &listed_count, err, sizeof(err)),
				  -1, "callback abort fails user list");
		check_str(err, "callback_aborted: record callback aborted", "user list callback abort error reported");

		clear_log();
		memset(&uc, 0, sizeof(uc));
		check_int(bbs_backend_phpbb_user_list(backend, collect_user_cb, &uc,
											  NULL, err, sizeof(err)),
				  0, "user list recovers after callback abort");
		check_int(uc.count, 2, "user list callback count after recovery");
		read_log();
		check_contains(log_buf, "ROOT=", "worker restarted after user list callback abort");
	}

	{
		ONLINE_COLLECT oc;
		int online_count = -1;
		int guest_count = -1;

		clear_log();
		memset(&oc, 0, sizeof(oc));
		check_int(bbs_backend_phpbb_online_list(backend, collect_online_cb, &oc,
												&online_count, &guest_count, err, sizeof(err)),
				  0, "online list succeeds");
		check_int(online_count, 2, "online list user count");
		check_int(guest_count, 5, "online list guest count");
		check_int(oc.count, 2, "online list callback invoked per user");
		check_int(oc.users[0].uid, 42, "online list first uid");
		check_str(oc.users[0].username, "alice", "online list first username");
		check_str(oc.users[0].session_id, "sess-a", "online list first session id");
		check_str(oc.users[0].ip, "203.0.113.7", "online list first ip");
		check_str(oc.users[0].current_action, "VIEW_ARTICLE", "online list first action");
		check_int(oc.users[0].login_tm, 1700000100L, "online list first login time");
		check_int(oc.users[0].last_tm, 1700000200L, "online list first last time");
		check_int(oc.users[1].uid, 43, "online list second uid");
		check_str(oc.users[1].username, "bob \u4e2d", "online list second username unescaped");
		check_str(oc.users[1].session_id, "sess-b", "online list second session id");
		check_str(oc.users[1].ip, "198.51.100.9", "online list second ip");
		check_str(oc.users[1].current_action, "MENU", "online list second action");
		check_int(oc.users[1].login_tm, 1700000300L, "online list second login time");
		check_int(oc.users[1].last_tm, 1700000400L, "online list second last time");
		read_log();
		check_contains(log_buf, "REQ={\"action\":\"online_list\"}", "online list request serialized");

		online_count = -1;
		guest_count = -1;
		check_int(bbs_backend_phpbb_online_list(backend, NULL, NULL,
												&online_count, &guest_count, err, sizeof(err)),
				  0, "online list without callback succeeds");
		check_int(online_count, 2, "online list count reported without callback");
		check_int(guest_count, 5, "online list guest count reported without callback");

		check_int(bbs_backend_phpbb_online_list(backend, abort_online_cb, NULL,
												&online_count, &guest_count, err, sizeof(err)),
				  -1, "callback abort fails online list");
		check_str(err, "callback_aborted: record callback aborted", "online list callback abort error reported");

		clear_log();
		memset(&oc, 0, sizeof(oc));
		check_int(bbs_backend_phpbb_online_list(backend, collect_online_cb, &oc,
												NULL, NULL, err, sizeof(err)),
				  0, "online list recovers after callback abort");
		check_int(oc.count, 2, "online list callback count after recovery");
		read_log();
		check_contains(log_buf, "ROOT=", "worker restarted after online list callback abort");
	}

	{
		int32_t *view_aids = NULL;
		int view_count = -1;
		int32_t save_aids[] = {10, 20, 30};

		clear_log();
		check_int(bbs_backend_phpbb_view_log_load(backend, 42, &view_aids, &view_count, err, sizeof(err)), 0,
				  "view log load succeeds");
		check_int(view_count, 3, "view log aid count");
		check_int(view_aids != NULL ? view_aids[0] : 0, 10, "view log first aid");
		check_int(view_aids != NULL ? view_aids[1] : 0, 20, "view log second aid");
		check_int(view_aids != NULL ? view_aids[2] : 0, 30, "view log third aid");
		read_log();
		check_contains(log_buf, "\"action\":\"view_log\",\"uid\":42", "view log request serialized");
		free(view_aids);

		clear_log();
		view_aids = (int32_t *)1;
		view_count = 7;
		check_int(bbs_backend_phpbb_view_log_load(backend, 0, &view_aids, &view_count, err, sizeof(err)), 0,
				  "guest view log load is a no-op");
		check_int(view_aids == NULL, 1, "guest view log clears aid output");
		check_int(view_count, 0, "guest view log clears count output");
		read_log();
		check_not_contains(log_buf, "REQ=", "guest view log does not call worker");
		check_int(bbs_backend_phpbb_view_log_load(backend, 42, NULL, &view_count, err, sizeof(err)), -1,
				  "NULL view log aid output rejected");
		check_int(bbs_backend_phpbb_view_log_load(backend, 42, &view_aids, NULL, err, sizeof(err)), -1,
				  "NULL view log count output rejected");

		clear_log();
		check_int(bbs_backend_phpbb_view_log_save(backend, 42, save_aids, 3, err, sizeof(err)), 0,
				  "view log save succeeds");
		read_log();
		check_contains(log_buf,
					   "\"action\":\"view_log_save\",\"uid\":42,\"aids\":[10,20,30]",
					   "view log save request serialized");
		clear_log();
		check_int(bbs_backend_phpbb_view_log_save(backend, 42, save_aids, 0, err, sizeof(err)), 0,
				  "empty view log save is a no-op");
		read_log();
		check_not_contains(log_buf, "REQ=", "empty view log save does not call worker");
		check_int(bbs_backend_phpbb_view_log_save(backend, 42, NULL, 1, err, sizeof(err)), -1,
				  "NULL view log save aids rejected");
		check_int(bbs_backend_phpbb_view_log_save(backend, 0, save_aids, 1, err, sizeof(err)), -1,
				  "guest view log save rejected");
	}

	{
		int32_t *favor_aids = NULL;
		int favor_count = -1;
		int32_t add_aids[] = {10, 30};
		int32_t remove_aids[] = {20};

		clear_log();
		check_int(bbs_backend_phpbb_favorite_load(backend, 42, &favor_aids, &favor_count, err, sizeof(err)), 0,
				  "favorite load succeeds");
		check_int(favor_count, 3, "favorite aid count");
		check_int(favor_aids != NULL ? favor_aids[0] : 0, 10, "favorite first aid");
		check_int(favor_aids != NULL ? favor_aids[1] : 0, 20, "favorite second aid");
		check_int(favor_aids != NULL ? favor_aids[2] : 0, 30, "favorite third aid");
		read_log();
		check_contains(log_buf, "\"action\":\"favorite_load\",\"uid\":42", "favorite load request serialized");
		free(favor_aids);

		clear_log();
		favor_aids = (int32_t *)1;
		favor_count = 7;
		check_int(bbs_backend_phpbb_favorite_load(backend, 0, &favor_aids, &favor_count, err, sizeof(err)), 0,
				  "guest favorite load is a no-op");
		check_int(favor_aids == NULL, 1, "guest favorite clears aid output");
		check_int(favor_count, 0, "guest favorite clears count output");
		read_log();
		check_not_contains(log_buf, "REQ=", "guest favorite does not call worker");
		check_int(bbs_backend_phpbb_favorite_load(backend, 42, NULL, &favor_count, err, sizeof(err)), -1,
				  "NULL favorite aid output rejected");
		check_int(bbs_backend_phpbb_favorite_load(backend, 42, &favor_aids, NULL, err, sizeof(err)), -1,
				  "NULL favorite count output rejected");

		clear_log();
		check_int(bbs_backend_phpbb_favorite_save(backend, 42, add_aids, 2, remove_aids, 1, err, sizeof(err)), 0,
				  "favorite save succeeds");
		read_log();
		check_contains(log_buf,
					   "\"action\":\"favorite_save\",\"uid\":42,\"adds\":[10,30],\"removes\":[20]",
					   "favorite save request serialized");
		clear_log();
		check_int(bbs_backend_phpbb_favorite_save(backend, 42, add_aids, 2, NULL, 0, err, sizeof(err)), 0,
				  "favorite add-only save succeeds");
		read_log();
		check_contains(log_buf,
					   "\"action\":\"favorite_save\",\"uid\":42,\"adds\":[10,30],\"removes\":[]",
					   "favorite add-only request serialized");
		clear_log();
		check_int(bbs_backend_phpbb_favorite_save(backend, 42, NULL, 0, NULL, 0, err, sizeof(err)), 0,
				  "empty favorite save is a no-op");
		read_log();
		check_not_contains(log_buf, "REQ=", "empty favorite save does not call worker");
		check_int(bbs_backend_phpbb_favorite_save(backend, 42, NULL, 1, NULL, 0, err, sizeof(err)), -1,
				  "NULL favorite add list rejected");
		check_int(bbs_backend_phpbb_favorite_save(backend, 42, NULL, 0, NULL, 1, err, sizeof(err)), -1,
				  "NULL favorite remove list rejected");
		check_int(bbs_backend_phpbb_favorite_save(backend, 42, add_aids, -1, remove_aids, 0, err, sizeof(err)), -1,
				  "negative favorite count rejected");
		check_int(bbs_backend_phpbb_favorite_save(backend, 0, add_aids, 1, NULL, 0, err, sizeof(err)), -1,
				  "guest favorite save rejected");
	}

	{
		int32_t *friend_uids = NULL;
		int friend_count = -1;
		int32_t add_uids[] = {50, 70};
		int32_t remove_uids[] = {60};

		clear_log();
		check_int(bbs_backend_phpbb_friend_load(backend, 42, &friend_uids, &friend_count, err, sizeof(err)), 0,
				  "friend load succeeds");
		check_int(friend_count, 3, "friend uid count");
		check_int(friend_uids != NULL ? friend_uids[0] : 0, 50, "friend first uid");
		check_int(friend_uids != NULL ? friend_uids[1] : 0, 60, "friend second uid");
		check_int(friend_uids != NULL ? friend_uids[2] : 0, 70, "friend third uid");
		read_log();
		check_contains(log_buf, "\"action\":\"friend_load\",\"uid\":42", "friend load request serialized");
		free(friend_uids);

		clear_log();
		friend_uids = (int32_t *)1;
		friend_count = 7;
		check_int(bbs_backend_phpbb_friend_load(backend, 0, &friend_uids, &friend_count, err, sizeof(err)), 0,
				  "guest friend load is a no-op");
		check_int(friend_uids == NULL, 1, "guest friend clears uid output");
		check_int(friend_count, 0, "guest friend clears count output");
		read_log();
		check_not_contains(log_buf, "REQ=", "guest friend does not call worker");
		check_int(bbs_backend_phpbb_friend_load(backend, 42, NULL, &friend_count, err, sizeof(err)), -1,
				  "NULL friend uid output rejected");
		check_int(bbs_backend_phpbb_friend_load(backend, 42, &friend_uids, NULL, err, sizeof(err)), -1,
				  "NULL friend count output rejected");

		clear_log();
		check_int(bbs_backend_phpbb_friend_save(backend, 42, add_uids, 2, remove_uids, 1, err, sizeof(err)), 0,
				  "friend save succeeds");
		read_log();
		check_contains(log_buf,
					   "\"action\":\"friend_save\",\"uid\":42,\"adds\":[50,70],\"removes\":[60]",
					   "friend save request serialized");
		clear_log();
		check_int(bbs_backend_phpbb_friend_save(backend, 42, add_uids, 2, NULL, 0, err, sizeof(err)), 0,
				  "friend add-only save succeeds");
		read_log();
		check_contains(log_buf,
					   "\"action\":\"friend_save\",\"uid\":42,\"adds\":[50,70],\"removes\":[]",
					   "friend add-only request serialized");
		clear_log();
		check_int(bbs_backend_phpbb_friend_save(backend, 42, NULL, 0, NULL, 0, err, sizeof(err)), 0,
				  "empty friend save is a no-op");
		read_log();
		check_not_contains(log_buf, "REQ=", "empty friend save does not call worker");
		check_int(bbs_backend_phpbb_friend_save(backend, 42, NULL, 1, NULL, 0, err, sizeof(err)), -1,
				  "NULL friend add list rejected");
		check_int(bbs_backend_phpbb_friend_save(backend, 42, NULL, 0, NULL, 1, err, sizeof(err)), -1,
				  "NULL friend remove list rejected");
		check_int(bbs_backend_phpbb_friend_save(backend, 42, add_uids, -1, remove_uids, 0, err, sizeof(err)), -1,
				  "negative friend count rejected");
		check_int(bbs_backend_phpbb_friend_save(backend, 0, add_uids, 1, NULL, 0, err, sizeof(err)), -1,
				  "guest friend save rejected");
	}

	printf("Testing #6: write operations and fetch ...\n");
	clear_log();
	memset(&reply, 0, sizeof(reply));
	check_int(bbs_backend_phpbb_reply(backend, 42, 55, "Subj", "Body", 2, 1, "10.0.0.5", &reply, err, sizeof(err)), 0,
			  "reply succeeds");
	check_int(reply.post_id, 321, "reply post id parsed");
	check_int(reply.topic_id, 55, "reply topic id parsed");
	check_int(reply.forum_id, 2, "reply forum id parsed");
	check_str(reply.revision, "rev9", "reply revision parsed");
	check_str(reply.redirect, "/viewtopic.php?t=55", "reply redirect parsed");
	read_log();
	check_contains(log_buf, "\"action\":\"reply\",\"uid\":42,\"topic_id\":55,\"subject\":\"Subj\",\"message\":\"Body\",\"sign_id\":2,\"reply_note\":1,\"client_ip\":\"10.0.0.5\"",
				   "reply request serialized");

	clear_log();
	check_int(bbs_backend_phpbb_reply_post(backend, 42, 77, "Subj", "Body", 0, 0, "10.0.0.5", &reply, err, sizeof(err)), 0,
			  "reply_post succeeds");
	read_log();
	check_contains(log_buf, "\"action\":\"reply\",\"uid\":42,\"post_id\":77", "reply_post targets post id");
	check_contains(log_buf, "\"sign_id\":0,\"reply_note\":0", "reply_post includes sign and reply flags");
	check_not_contains(log_buf, "\"topic_id\":", "reply_post omits topic id");

	clear_log();
	check_int(bbs_backend_phpbb_post(backend, 42, 2, "New", "Topic", 3, 1, "10.0.0.5", &reply, err, sizeof(err)), 0,
			  "post succeeds");
	read_log();
	check_contains(log_buf, "\"action\":\"post\",\"uid\":42,\"forum_id\":2", "post targets forum id");
	check_contains(log_buf, "\"sign_id\":3,\"reply_note\":1", "post includes sign and reply flags");

	clear_log();
	check_int(bbs_backend_phpbb_edit(backend, 42, 88, "Old", "Changed", 0, "10.0.0.5", &reply, err, sizeof(err)), 0,
			  "edit succeeds");
	read_log();
	check_contains(log_buf, "\"action\":\"edit\",\"uid\":42,\"post_id\":88", "edit targets post id");
	check_contains(log_buf, "\"reply_note\":0", "edit includes reply flag");
	check_not_contains(log_buf, "\"sign_id\":", "edit omits sign id");

	clear_log();
	check_int(bbs_backend_phpbb_delete(backend, 42, 99, "spam \"x\"", "10.0.0.5", &reply, err, sizeof(err)), 0,
			  "delete succeeds");
	read_log();
	check_contains(log_buf, "\"action\":\"delete\",\"uid\":42,\"post_id\":99,\"subject\":\"\",\"message\":\"\",\"reason\":\"spam \\\"x\\\"\"",
				   "delete request includes escaped reason");

	memset(&post, 0, sizeof(post));
	check_int(bbs_backend_phpbb_reply(backend, 42, 55, "Subj", NULL, 0, 0, "10.0.0.5", &reply, err, sizeof(err)), -1,
			  "NULL message rejected");
	check_str(err, "invalid_arg: NULL argument", "NULL message error reported");
	check_int(bbs_backend_phpbb_reply(backend, 42, 55, "Subj", "Body", 0, 0, NULL, &reply, err, sizeof(err)), -1,
			  "NULL client ip rejected");
	check_int(bbs_backend_phpbb_reply(backend, 42, 55, "Subj", "Body", 0, 0, "ip", NULL, err, sizeof(err)), -1,
			  "NULL reply output rejected");
	check_int(bbs_backend_phpbb_fetch(backend, 0, &post, err, sizeof(err)), -1, "zero fetch post id rejected");
	check_int(bbs_backend_phpbb_fetch(backend, 321, NULL, err, sizeof(err)), -1, "NULL fetch output rejected");

	clear_log();
	memset(&post, 0, sizeof(post));
	check_int(bbs_backend_phpbb_fetch(backend, 321, &post, err, sizeof(err)), 0, "fetch succeeds");
	check_int(post.post_id, 321, "fetch post id retained");
	check_int(post.topic_id, 55, "fetch topic id parsed");
	check_int(post.forum_id, 2, "fetch forum id parsed");
	check_int(post.poster_id, 7, "fetch poster id parsed");
	check_int(post.reply_note, 1, "fetch reply note parsed");
	check_str(post.subject, "Subj", "fetch subject parsed");
	check_str(post.revision, "revA", "fetch revision parsed");
	check_str(post.content != NULL ? post.content : "", "body\n中\"", "fetch message unescaped");
	free(post.content);
	read_log();
	check_contains(log_buf, "\"action\":\"fetch\",\"post_id\":321", "fetch request serialized");

	printf("Testing #7: worker exit, restart and shared backend ...\n");
	write_ctl("exit");
	check_int(bbs_backend_phpbb_ping(backend, &ping, err, sizeof(err)), -1, "worker exit fails call");
	check_int(strstr(err, "worker_exit") != NULL, 1, "worker exit error reported");
	write_ctl("normal");
	clear_log();
	check_int(bbs_backend_phpbb_ping(backend, &ping, err, sizeof(err)), 0, "ping restarts exited worker");
	read_log();
	check_contains(log_buf, "ROOT=/tmp/fake_root", "restarted worker receives root environment");

	bbs_backend_phpbb_destroy(backend);
	bbs_backend_phpbb_destroy(NULL);

	strncpy(BBS_phpbb_worker, script_path, sizeof(BBS_phpbb_worker) - 1);
	strncpy(BBS_phpbb_root, "/tmp/shared_root", sizeof(BBS_phpbb_root) - 1);
	write_ctl("normal");
	clear_log();
	shared = bbs_backend_phpbb_get_shared();
	check_int(shared != NULL, 1, "shared backend created");
	check_int(bbs_backend_phpbb_get_shared() == shared, 1, "shared backend reused");
	check_int(bbs_backend_phpbb_ping(shared, &ping, err, sizeof(err)), 0, "shared backend ping succeeds");
	read_log();
	check_contains(log_buf, "ROOT=/tmp/shared_root", "shared backend passes root");
	bbs_backend_phpbb_cleanup_shared();
	bbs_backend_phpbb_cleanup_shared();
	BBS_phpbb_worker[0] = '\0';
	check_int(bbs_backend_phpbb_get_shared() == NULL, 1, "shared backend rejects empty worker path");

	unlink(script_path);
	unlink(log_path);
	unlink(ctl_path);

	printf("backend_phpbb_client: %d of %d checks passed\n", check_count - failed_count, check_count);
	return failed_count == 0 ? 0 : 1;
}
