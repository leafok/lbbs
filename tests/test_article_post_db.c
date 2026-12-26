/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * test_article_post_db
 *   - DB-tier tester for article_post(), article_modify() and article_reply()
 *
 * Copyright (C) 2004-2005, 2025-2026  Ling YE <leaflet@leafok.com>
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "article_post.h"
#include "article_store.h"
#include "bbs.h"
#include "common.h"
#include "database.h"
#include "editor.h"
#include "io.h"
#include "log.h"
#include "lml.h"
#include "screen.h"
#include "section_list.h"
#include "str_process.h"
#include "user_priv.h"
#include <mysql.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static MYSQL *test_db = NULL;
static int db_open_calls = 0;
static int fail_db_open_call = 0;

static MYSQL *test_db_open(void)
{
	db_open_calls++;
	if (test_db == NULL || (fail_db_open_call > 0 && db_open_calls == fail_db_open_call))
	{
		return NULL;
	}
	return test_db;
}

#define db_open() test_db_open()
#define mysql_close(conn) ((void)(conn))
#include <article_post.c>
#include <backend_leafok_article.c>
#undef db_open
#undef mysql_close
#include <backend_leafok_section.c>
#include <backend_phpbb_section.c>

// Section topology helpers are not exercised by the article post tests.
ARTICLE *article_block_find_by_aid(int32_t aid)
{
	(void)aid;
	return NULL;
}

int section_list_move_topic(SECTION_LIST *p_section_src, SECTION_LIST *p_section_dest, int32_t aid)
{
	(void)p_section_src;
	(void)p_section_dest;
	(void)aid;
	return -1;
}

int screen_rows = 24;
int screen_cols = 80;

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

static int clearscr_count = 0;
static int press_count = 0;
static int iflush_count = 0;
static char print_buf[8192];

void clearscr(void)
{
	clearscr_count++;
}

void moveto(int row, int col)
{
	(void)row;
	(void)col;
}

int prints(const char *format, ...)
{
	va_list ap;
	size_t used = strlen(print_buf);
	int n;

	va_start(ap, format);
	n = vsnprintf(print_buf + used, sizeof(print_buf) - used, format, ap);
	va_end(ap);

	return n;
}

int iflush(void)
{
	iflush_count++;
	return 0;
}

int press_any_key(void)
{
	press_count++;
	return 0;
}

static int get_data_calls = 0;
static char get_data_queue[4][256];
static int get_data_queue_len = 0;
static int get_data_queue_pos = 0;

int get_data(int row, int col, char *prompt, char *buffer, int buffer_length, int max_display_len)
{
	size_t len;

	(void)row;
	(void)col;
	(void)prompt;
	(void)max_display_len;

	get_data_calls++;
	if (get_data_queue_pos < get_data_queue_len)
	{
		const char *s = get_data_queue[get_data_queue_pos++];

		len = strlen(s);
		if (len + 1 > (size_t)buffer_length)
		{
			len = (size_t)buffer_length - 1;
		}
		memcpy(buffer, s, len);
		buffer[len] = '\0';
		return (int)len;
	}

	// No scripted input: accept the pre-filled buffer as-is
	return (int)strlen(buffer);
}

int get_data_ex(int row, int col, char *prompt, char *buffer, int buffer_length,
				int max_display_len, int *p_resized)
{
	if (p_resized != NULL)
	{
		*p_resized = 0;
	}
	return get_data(row, col, prompt, buffer, buffer_length, max_display_len);
}

static int key_script[16];
static int key_script_len = 0;
static int key_script_pos = 0;
static int key_script_timeout = -1;

int igetch_t(int sec)
{
	key_script_timeout = sec;
	if (key_script_pos < key_script_len)
	{
		return key_script[key_script_pos++];
	}
	return KEY_TIMEOUT;
}

static EDITOR_DATA dummy_editor;
static char loaded_text[16384];
static char save_text[16384];
static int editor_load_fail = 0;
static int editor_save_fail = 0;
static int save_echo_loaded = 0;
static int cleanup_count = 0;
static int display_count = 0;

EDITOR_DATA *editor_data_load(const char *p_data)
{
	if (editor_load_fail)
	{
		return NULL;
	}
	snprintf(loaded_text, sizeof(loaded_text), "%s", p_data != NULL ? p_data : "");
	memset(&dummy_editor, 0, sizeof(dummy_editor));
	return &dummy_editor;
}

long editor_data_save(const EDITOR_DATA *p_editor_data, char *p_data, size_t buf_len)
{
	const char *src;
	size_t len;

	(void)p_editor_data;
	if (editor_save_fail)
	{
		return -1;
	}
	src = save_echo_loaded ? loaded_text : save_text;
	len = strlen(src);
	if (len + 1 > buf_len)
	{
		len = buf_len - 1;
	}
	memcpy(p_data, src, len);
	p_data[len] = '\0';
	return (long)len;
}

void editor_data_cleanup(EDITOR_DATA *p_editor_data)
{
	(void)p_editor_data;
	cleanup_count++;
}

int editor_display(EDITOR_DATA *p_editor_data)
{
	(void)p_editor_data;
	display_count++;
	return 0;
}

int check_badwords(char *str, char c_replace)
{
	(void)c_replace;
	if (str == NULL)
	{
		return 0;
	}
	if (strstr(str, "BADWORD_FAIL") != NULL)
	{
		return -1;
	}
	if (strstr(str, "BADWORD") != NULL)
	{
		return 1;
	}
	return 0;
}

static int lml_render_fail = 0;
static int lml_render_quote_mode = -1;

int lml_render(const char *str_in, char *str_out, int buf_len, int width, int quote_mode)
{
	int len;

	(void)width;
	if (lml_render_fail)
	{
		return -1;
	}
	lml_render_quote_mode = quote_mode;
	if (str_in == NULL)
	{
		str_out[0] = '\0';
		return 0;
	}
	len = (int)strlen(str_in);
	if (len >= buf_len)
	{
		len = buf_len - 1;
	}
	memcpy(str_out, str_in, (size_t)len);
	str_out[len] = '\0';
	return len;
}

static int run_sql(MYSQL *db, const char *sql)
{
	if (mysql_query(db, sql) != 0)
	{
		printf("SQL error: %s\n  [%s]\n", mysql_error(db), sql);
		return -1;
	}
	return 0;
}

static long query_long(MYSQL *db, const char *sql)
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

static char *query_str(MYSQL *db, const char *sql)
{
	static char value[32768];
	MYSQL_RES *rs;
	MYSQL_ROW row;

	value[0] = '\0';
	if (mysql_query(db, sql) != 0 || (rs = mysql_store_result(db)) == NULL)
	{
		printf("SQL error: %s\n  [%s]\n", mysql_error(db), sql);
		return value;
	}
	if ((row = mysql_fetch_row(rs)) != NULL && row[0] != NULL)
	{
		strncpy(value, row[0], sizeof(value) - 1);
		value[sizeof(value) - 1] = '\0';
	}
	mysql_free_result(rs);
	return value;
}

static int count_substr(const char *hay, const char *needle)
{
	int count = 0;
	size_t nlen = strlen(needle);

	while ((hay = strstr(hay, needle)) != NULL)
	{
		count++;
		hay += nlen;
	}
	return count;
}

static void set_keys(const int *keys, int count)
{
	memcpy(key_script, keys, (size_t)count * sizeof(int));
	key_script_len = count;
	key_script_pos = 0;
}

static void queue_get_data(const char *text)
{
	snprintf(get_data_queue[get_data_queue_len], sizeof(get_data_queue[0]), "%s", text);
	get_data_queue_len++;
}

static void set_save(const char *text)
{
	snprintf(save_text, sizeof(save_text), "%s", text != NULL ? text : "");
}

static void reset_state(void)
{
	clearscr_count = 0;
	press_count = 0;
	iflush_count = 0;
	print_buf[0] = '\0';
	get_data_calls = 0;
	get_data_queue_len = 0;
	get_data_queue_pos = 0;
	key_script_len = 0;
	key_script_pos = 0;
	key_script_timeout = -1;
	loaded_text[0] = '\0';
	save_text[0] = '\0';
	editor_load_fail = 0;
	editor_save_fail = 0;
	save_echo_loaded = 0;
	cleanup_count = 0;
	display_count = 0;
	lml_render_fail = 0;
	lml_render_quote_mode = -1;
	db_open_calls = 0;
	fail_db_open_call = 0;
	SYS_server_exit = 0;
	memset(&BBS_priv, 0, sizeof(BBS_priv));
	BBS_priv.uid = 7;
	BBS_priv.level = P_USER;
	setpriv(&BBS_priv, 0, S_ALL, 0);
	BBS_sys_id = 1;
	strncpy(BBS_username, "poster", sizeof(BBS_username) - 1);
	BBS_username[sizeof(BBS_username) - 1] = '\0';
	strncpy(BBS_nickname, "Poster Nick", sizeof(BBS_nickname) - 1);
	BBS_nickname[sizeof(BBS_nickname) - 1] = '\0';
	BBS_user_exp = 1000;
	strncpy(hostaddr_client, "10.0.0.5", sizeof(hostaddr_client) - 1);
	hostaddr_client[sizeof(hostaddr_client) - 1] = '\0';
}

static int create_tables(MYSQL *db)
{
	static const char *ddl[] = {
		"DROP TEMPORARY TABLE IF EXISTS bbs, bbs_content, bbs_article_op, bbs_msg, user_pubinfo",
		"CREATE TEMPORARY TABLE bbs_content ("
		"  CID int NOT NULL AUTO_INCREMENT, AID int NOT NULL DEFAULT 0, content longtext,"
		"  PRIMARY KEY (CID)) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4",
		"CREATE TEMPORARY TABLE bbs ("
		"  AID int NOT NULL AUTO_INCREMENT, SID smallint NOT NULL DEFAULT 0,"
		"  TID mediumint NOT NULL DEFAULT 0, UID mediumint NOT NULL DEFAULT 0,"
		"  username varchar(20) DEFAULT NULL, nickname varchar(20) DEFAULT NULL,"
		"  title varchar(80) DEFAULT NULL, CID int NOT NULL DEFAULT 0,"
		"  attachment_count smallint NOT NULL DEFAULT 0,"
		"  transship tinyint unsigned NOT NULL DEFAULT 0, sub_dt datetime DEFAULT NULL,"
		"  sub_ip varchar(45) DEFAULT NULL, reply_note tinyint unsigned NOT NULL DEFAULT 1,"
		"  exp mediumint NOT NULL DEFAULT 0, last_reply_dt datetime DEFAULT NULL,"
		"  last_reply_UID mediumint NOT NULL DEFAULT 0,"
		"  last_reply_username varchar(20) DEFAULT NULL, last_reply_nickname varchar(20) DEFAULT NULL,"
		"  icon smallint DEFAULT NULL, length int NOT NULL DEFAULT 0,"
		"  visible tinyint(1) unsigned NOT NULL DEFAULT 1, reply_count smallint NOT NULL DEFAULT 0,"
		"  `lock` tinyint unsigned NOT NULL DEFAULT 0, excerption tinyint unsigned NOT NULL DEFAULT 0,"
		"  m_del tinyint unsigned NOT NULL DEFAULT 0,"
		"  PRIMARY KEY (AID), UNIQUE KEY CID (CID)) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4",
		"CREATE TEMPORARY TABLE bbs_article_op ("
		"  MID int NOT NULL AUTO_INCREMENT, AID int NOT NULL DEFAULT 0,"
		"  UID mediumint NOT NULL DEFAULT 0, type char(1) NOT NULL DEFAULT '',"
		"  op_dt datetime DEFAULT NULL, op_ip varchar(45) DEFAULT NULL,"
		"  PRIMARY KEY (MID)) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4",
		"CREATE TEMPORARY TABLE bbs_msg ("
		"  MID int NOT NULL AUTO_INCREMENT,"
		"  type enum('private','reply','sysop','mention','like') NOT NULL,"
		"  subject varchar(80) NOT NULL DEFAULT '',"
		"  fromUID mediumint NOT NULL DEFAULT 0,"
		"  toUID mediumint NOT NULL DEFAULT 0, content longtext,"
		"  send_dt datetime DEFAULT NULL, send_ip varchar(45) DEFAULT NULL,"
		"  PRIMARY KEY (MID)) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4",
		"CREATE TEMPORARY TABLE user_pubinfo ("
		"  UID mediumint NOT NULL, exp mediumint NOT NULL DEFAULT 0,"
		"  sign_1 mediumtext, sign_2 mediumtext, sign_3 mediumtext,"
		"  PRIMARY KEY (UID)) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4",
		NULL};

	for (int i = 0; ddl[i] != NULL; i++)
	{
		if (run_sql(db, ddl[i]) != 0)
		{
			return -1;
		}
	}
	return 0;
}

static void build_long_content(char *buf, size_t buf_len)
{
	size_t used = 0;
	int i;

	buf[0] = '\0';
	for (i = 1; i <= 25 && used + 32 < buf_len; i++)
	{
		used += (size_t)snprintf(buf + used, buf_len - used, "Line-%02d\n", i);
	}
}

static int seed_base(MYSQL *db)
{
	char long_content[1024];
	char sql[4096];

	build_long_content(long_content, sizeof(long_content));

	if (run_sql(db, "INSERT INTO user_pubinfo (UID, exp, sign_1, sign_2, sign_3) VALUES "
					"(7, 100, 'SIG ONE', 'SIG TWO', NULL), (8, 20, NULL, NULL, NULL), (10, 50, NULL, NULL, NULL)") != 0)
	{
		return -1;
	}

	snprintf(sql, sizeof(sql),
			 "INSERT INTO bbs_content (CID, AID, content) VALUES "
			 "(1, 100, 'Hello root\\nsecond line\\n'),"
			 "(2, 101, 'reply body\\n'),"
			 "(3, 102, 'locked body\\n'),"
			 "(4, 103, '%s'),"
			 "(5, 106, 'root two\\n'),"
			 "(6, 107, 'reply two\\n'),"
			 "(7, 109, 'old body\\nline2'),"
			 "(8, 112, 'locked reply body\\n')",
			 long_content);
	if (run_sql(db, sql) != 0)
	{
		return -1;
	}

	if (run_sql(db, "INSERT INTO bbs (AID, SID, TID, UID, username, nickname, title, CID, transship, sub_dt, sub_ip, "
					"reply_note, exp, last_reply_dt, last_reply_UID, last_reply_username, last_reply_nickname, icon, "
					"length, visible, reply_count, `lock`, excerption) VALUES "
					"(100, 1, 0, 10, 'author', 'Author Nick', 'Hello root', 1, 0, NOW(), '10.0.0.10', 1, 50, NOW(), 0, '', '', 1, 0, 1, 0, 0, 0),"
					"(101, 1, 100, 10, 'author', 'Author Nick', 'Re: Hello root', 2, 0, NOW(), '10.0.0.10', 1, 50, NOW(), 0, '', '', 1, 0, 1, 0, 0, 0),"
					"(102, 1, 0, 10, 'author', 'Author Nick', 'Locked root', 3, 0, NOW(), '10.0.0.10', 1, 50, NOW(), 0, '', '', 1, 0, 1, 0, 1, 0),"
					"(103, 1, 0, 10, 'author', 'Author Nick', 'Long root', 4, 0, NOW(), '10.0.0.10', 1, 50, NOW(), 0, '', '', 1, 0, 1, 0, 0, 0),"
					"(104, 1, 0, 10, 'author', 'Author Nick', 'Orphan root', 99, 0, NOW(), '10.0.0.10', 1, 50, NOW(), 0, '', '', 1, 0, 1, 0, 0, 0),"
					"(106, 1, 0, 10, 'author', 'Author Nick', 'Root two', 5, 0, NOW(), '10.0.0.10', 1, 50, NOW(), 0, '', '', 1, 0, 1, 0, 0, 0),"
					"(107, 1, 106, 8, 'replier', 'Replier Nick', 'Re: Root two', 6, 0, NOW(), '10.0.0.11', 1, 20, NOW(), 0, '', '', 1, 0, 1, 0, 0, 0),"
					"(109, 1, 0, 10, 'author', 'Author Nick', 'Modify me', 7, 0, NOW(), '10.0.0.10', 0, 50, NOW(), 0, '', '', 1, 0, 1, 0, 0, 1),"
					"(112, 1, 102, 10, 'author', 'Author Nick', 'Re: Locked root', 8, 0, NOW(), '10.0.0.10', 1, 50, NOW(), 0, '', '', 1, 0, 1, 0, 0, 0)") != 0)
	{
		return -1;
	}

	return 0;
}

static void clean_connection(MYSQL *db)
{
	(void)mysql_query(db, "ROLLBACK");
	(void)mysql_query(db, "SET autocommit=1");
}

static void reset_tables(MYSQL *db)
{
	clean_connection(db);
	CHECK(create_tables(db) == 0, "create temporary tables");
	CHECK(seed_base(db) == 0, "seed temporary tables");
}

static void set_target(ARTICLE *a, int32_t aid, int32_t tid, const char *title, const char *username, const char *nickname)
{
	memset(a, 0, sizeof(*a));
	a->aid = aid;
	a->tid = tid;
	snprintf(a->title, sizeof(a->title), "%s", title);
	snprintf(a->username, sizeof(a->username), "%s", username);
	snprintf(a->nickname, sizeof(a->nickname), "%s", nickname);
}

int main(int argc, char *argv[])
{
	const char *host = getenv("LBBS_TEST_DB_HOST");
	const char *user = getenv("LBBS_TEST_DB_USER");
	const char *password = getenv("LBBS_TEST_DB_PASSWORD");
	const char *database = getenv("LBBS_TEST_DB_DATABASE");
	MYSQL *db;
	SECTION_LIST section;
	ARTICLE article;
	ARTICLE new_article;
	char buf[4096];
	char expected[2048];
	char content_copy[4096];
	long before_bbs;
	long before_content;
	long before_exp;
	long n;

	const int key_cr[] = {CR};
	const int key_c[] = {'C'};
	const int key_s[] = {'S'};
	const int key_cr_s[] = {CR, 'S'};
	const int key_es[] = {CR, 'E', 'S'};
	const int key_timeout[] = {KEY_TIMEOUT};
	const int key_null[] = {KEY_NULL};
	const int key_q_cr_s[] = {'Q', CR, 'S'};
	const int key_z_n_2_cr_s[] = {'Z', 'N', '2', CR, 'S'};
	const int key_1_cr_s[] = {'1', CR, 'S'};
	const int key_3_cr_s[] = {'3', CR, 'S'};
	const int key_n_1_cr_s[] = {'N', '1', CR, 'S'};
	const int key_cr_t_cr_s[] = {CR, 'T', CR, 'S'};
	const int key_cr_t_q_cr_s[] = {CR, 'T', 'Q', CR, 'S'};
	const int key_cr_c[] = {CR, 'C'};
	const int key_cr_timeout[] = {CR, KEY_TIMEOUT};
	const int key_cr_null[] = {CR, KEY_NULL};
	const int key_e_q_n_s[] = {'E', 'Q', 'N', 'S'};

	(void)argc;
	(void)argv;

	if (host == NULL || user == NULL || password == NULL || database == NULL)
	{
		printf("SKIP: set LBBS_TEST_DB_HOST/USER/PASSWORD/DATABASE to run the DB tier\n");
		return 0;
	}

	if (log_begin("~test_article_post_db.log", "~test_article_post_db_error.log") < 0)
	{
		printf("log_begin() failed\n");
		return -1;
	}

	strncpy(DB_host, host, sizeof(DB_host) - 1);
	strncpy(DB_username, user, sizeof(DB_username) - 1);
	strncpy(DB_password, password, sizeof(DB_password) - 1);
	strncpy(DB_database, database, sizeof(DB_database) - 1);
	strncpy(DB_timezone, "+00:00", sizeof(DB_timezone) - 1);
	DB_ca_cert[0] = '\0';

	if ((db = mysql_init(NULL)) == NULL)
	{
		printf("mysql_init() failed\n");
		log_end();
		return -1;
	}
	if (mysql_real_connect(db, host, user, password, database, 0, NULL, 0) == NULL)
	{
		printf("SKIP: cannot connect: %s\n", mysql_error(db));
		mysql_close(db);
		log_end();
		return 0;
	}
	(void)mysql_set_character_set(db, "utf8mb4");
	test_db = db;

	memset(&section, 0, sizeof(section));
	section.sid = 1;
	snprintf(section.sname, sizeof(section.sname), "S1");
	snprintf(section.stitle, sizeof(section.stitle), "Section One");

	printf("Testing #1: article_post guards and title prompts ...\n");
	reset_tables(db);
	memset(&new_article, 0, sizeof(new_article));

	reset_state();
	CHECK(article_post(NULL, &new_article) == -1, "post rejects NULL section");
	CHECK(article_post(&section, NULL) == -1, "post rejects NULL article output");
	CHECK(cleanup_count == 0 && get_data_calls == 0, "argument errors do not load the editor or prompt");

	reset_state();
	setpriv(&BBS_priv, 0, S_GETEXP, 0);
	CHECK(article_post(&section, &new_article) == 0, "post without S_POST is refused");
	CHECK(press_count == 1 && strstr(print_buf, "没有权限") != NULL, "permission refusal is shown");
	CHECK(get_data_calls == 0 && cleanup_count == 0, "permission refusal does not touch the editor");

	reset_state();
	editor_load_fail = 1;
	CHECK(article_post(&section, &new_article) == -1, "editor load failure is reported");
	CHECK(cleanup_count == 1 && get_data_calls == 0, "editor cleanup runs after load failure");

	reset_state();
	SYS_server_exit = 1;
	CHECK(article_post(&section, &new_article) == 0, "shutdown skips the post prompt");
	CHECK(get_data_calls == 0 && key_script_pos == 0 && cleanup_count == 1, "shutdown reads no key");

	reset_state();
	set_keys(key_c, 1);
	CHECK(article_post(&section, &new_article) == 0, "C cancels at the title prompt");
	CHECK(get_data_calls == 1 && press_count == 1 && strstr(print_buf, "取消") != NULL, "title cancel is reported");
	CHECK(cleanup_count == 1, "title cancel releases editor data");

	reset_state();
	set_keys(key_timeout, 1);
	CHECK(article_post(&section, &new_article) == 0, "timeout cancels at the title prompt");
	reset_state();
	set_keys(key_null, 1);
	CHECK(article_post(&section, &new_article) == 0, "closed input cancels at the title prompt");
	CHECK(query_long(db, "SELECT COUNT(*) FROM bbs WHERE AID > 112") == 0, "cancelled posts write nothing");

	reset_state();
	queue_get_data("BADWORD_FAIL title");
	set_keys(key_timeout, 1);
	CHECK(article_post(&section, &new_article) == -1, "title badword check failure propagates");
	CHECK(press_count == 0 && cleanup_count == 1, "title badword failure exits without saving");

	reset_state();
	queue_get_data("BADWORD title");
	queue_get_data("clean title");
	set_keys(key_cr_c, 2);
	CHECK(article_post(&section, &new_article) == 0, "badword title is re-prompted and cancelled in the editor");
	CHECK(strcmp(new_article.title, "clean title") == 0, "replacement title is kept");
	CHECK(get_data_calls == 2 && display_count == 1 && press_count == 1, "editor shown once after title accepted");

	reset_state();
	queue_get_data("Prompt Timeout");
	set_keys(key_cr_timeout, 2);
	CHECK(article_post(&section, &new_article) == 0, "timeout at the send prompt exits");
	CHECK(display_count == 1 && cleanup_count == 1 && press_count == 0, "send timeout cleans up without saving");

	printf("Testing #2: article_post success and stored fields ...\n");
	reset_state();
	set_save("Hello 'world' \\ backslash");
	queue_get_data("  Trimmed Title  ");
	set_keys(key_es, 3);
	memset(&new_article, 0, sizeof(new_article));
	CHECK(article_post(&section, &new_article) == 1, "post succeeds");
	CHECK(key_script_pos == 3 && get_data_calls == 1, "all prompt keys were consumed");
	CHECK(display_count == 2, "E at the send prompt re-opens the editor display");
	CHECK(press_count == 1 && strstr(print_buf, "发送完成") != NULL, "post success is shown");
	CHECK(strcmp(new_article.title, "Trimmed Title") == 0, "title whitespace is trimmed");
	CHECK(new_article.aid > 112 && new_article.cid > 0, "new article id and content id are returned");
	CHECK(cleanup_count == 1, "editor data is released");

	snprintf(buf, sizeof(buf),
			 "SELECT CONCAT_WS('|', SID, TID, UID, username, nickname, title, CID, transship, reply_note, icon, exp, "
			 "length, sub_ip, sub_ip IS NOT NULL, sub_dt IS NOT NULL) FROM bbs WHERE AID = %d",
			 new_article.aid);
	snprintf(expected, sizeof(expected), "1|0|7|poster|Poster Nick|Trimmed Title|%d|0|1|1|1000|%ld|10.0.0.5|1|1",
			 new_article.cid, (long)strlen("Hello 'world' \\ backslash"));
	CHECK(strcmp(query_str(db, buf), expected) == 0, "stored article fields match the post request");

	snprintf(buf, sizeof(buf), "SELECT content FROM bbs_content WHERE CID = %d", new_article.cid);
	CHECK(strcmp(query_str(db, buf), "Hello 'world' \\ backslash") == 0, "content is escaped and stored verbatim");
	snprintf(buf, sizeof(buf), "SELECT AID FROM bbs_content WHERE CID = %d", new_article.cid);
	CHECK(query_long(db, buf) == new_article.aid, "content is linked back to the new article");
	snprintf(buf, sizeof(buf), "SELECT COUNT(*) FROM bbs_article_op WHERE AID = %d AND UID = 7 AND type = 'A' "
							   "AND op_ip = '10.0.0.5'", new_article.aid);
	CHECK(query_long(db, buf) == 1, "post logs an A operation");
	CHECK(query_long(db, "SELECT exp FROM user_pubinfo WHERE UID = 7") == 115, "post adds 15 exp");

	printf("Testing #3: article_post toggles and signature ...\n");
	reset_tables(db);
	reset_state();
	set_save("Body with \\ sign");
	queue_get_data("Toggle Post");
	set_keys(key_z_n_2_cr_s, 5);
	memset(&new_article, 0, sizeof(new_article));
	CHECK(article_post(&section, &new_article) == 1, "post with toggles and signature succeeds");
	CHECK(key_script_pos == 5 && new_article.transship == 1, "Z toggled transship");
	snprintf(buf, sizeof(buf), "SELECT content FROM bbs_content WHERE CID = %d", new_article.cid);
	CHECK(strcmp(query_str(db, buf), "Body with \\ sign\n\n--\nSIG TWO\n") == 0, "signature is appended");
	snprintf(buf, sizeof(buf),
			 "SELECT CONCAT_WS('|', transship, reply_note, exp) FROM bbs WHERE AID = %d", new_article.aid);
	CHECK(strcmp(query_str(db, buf), "1|0|1000") == 0, "transship and reply_note toggles are stored");
	snprintf(buf, sizeof(buf), "SELECT length FROM bbs WHERE AID = %d", new_article.aid);
	CHECK(query_long(db, buf) == (long)strlen("Body with \\ sign\n\n--\nSIG TWO\n"), "length includes the signature");
	CHECK(query_long(db, "SELECT exp FROM user_pubinfo WHERE UID = 7") == 105, "transship post adds 5 exp");

	printf("Testing #4: article_post NULL and missing signature rows ...\n");
	reset_tables(db);
	reset_state();
	set_save("Null sign body");
	queue_get_data("Null Sign");
	set_keys(key_3_cr_s, 3);
	CHECK(article_post(&section, &new_article) == 1, "post with NULL sign column succeeds");
	snprintf(buf, sizeof(buf), "SELECT content FROM bbs_content WHERE CID = %d", new_article.cid);
	CHECK(strcmp(query_str(db, buf), "Null sign body") == 0, "NULL signature adds nothing");

	reset_state();
	BBS_priv.uid = 99;
	set_save("No sign user");
	queue_get_data("No Pubinfo");
	set_keys(key_1_cr_s, 3);
	CHECK(article_post(&section, &new_article) == 1, "post without a user_pubinfo row succeeds");
	snprintf(buf, sizeof(buf), "SELECT content FROM bbs_content WHERE CID = %d", new_article.cid);
	CHECK(strcmp(query_str(db, buf), "No sign user") == 0, "missing signature row adds nothing");
	snprintf(buf, sizeof(buf), "SELECT UID FROM bbs WHERE AID = %d", new_article.aid);
	CHECK(query_long(db, buf) == 99, "author uid is taken from the session");

	printf("Testing #5: article_post failures ...\n");
	reset_tables(db);
	before_bbs = query_long(db, "SELECT COUNT(*) FROM bbs");

	reset_state();
	editor_save_fail = 1;
	queue_get_data("Save Fail");
	set_keys(key_cr_s, 2);
	CHECK(article_post(&section, &new_article) == -1, "editor save failure is reported");
	CHECK(press_count == 0 && cleanup_count == 1, "save failure does not prompt or leak");
	CHECK(query_long(db, "SELECT COUNT(*) FROM bbs") == before_bbs, "save failure writes nothing");

	reset_state();
	set_save("BADWORD_FAIL body");
	queue_get_data("Badword Body");
	set_keys(key_cr_s, 2);
	CHECK(article_post(&section, &new_article) == -1, "content badword check failure is reported");
	CHECK(query_long(db, "SELECT COUNT(*) FROM bbs") == before_bbs, "badword failure writes nothing");

	reset_state();
	set_save("No DB");
	queue_get_data("No DB Title");
	set_keys(key_cr_s, 2);
	test_db = NULL;
	CHECK(article_post(&section, &new_article) == -1, "post without a connection fails");
	test_db = db;
	CHECK(db_open_calls == 1 && cleanup_count == 1, "missing connection is detected at save");

	reset_state();
	set_save("Sign fail body");
	queue_get_data("Sign Fail");
	set_keys(key_1_cr_s, 3);
	CHECK(run_sql(db, "DROP TEMPORARY TABLE user_pubinfo") == 0, "drop user_pubinfo to force sign query error");
	CHECK(article_post(&section, &new_article) == -1, "sign query failure is reported");
	CHECK(query_long(db, "SELECT COUNT(*) FROM bbs") == before_bbs, "sign failure writes nothing");

	reset_tables(db);
	before_bbs = query_long(db, "SELECT COUNT(*) FROM bbs");
	before_content = query_long(db, "SELECT COUNT(*) FROM bbs_content");
	before_exp = query_long(db, "SELECT exp FROM user_pubinfo WHERE UID = 7");
	CHECK(run_sql(db, "DROP TEMPORARY TABLE bbs_article_op") == 0, "drop op log to force store failure");
	reset_state();
	set_save("Rollback body");
	queue_get_data("Rollback Title");
	set_keys(key_cr_s, 2);
	CHECK(article_post(&section, &new_article) == -1, "store failure is reported");
	CHECK(query_long(db, "SELECT COUNT(*) FROM bbs") == before_bbs, "failed store rolls back the article");
	CHECK(query_long(db, "SELECT COUNT(*) FROM bbs_content") == before_content, "failed store rolls back the content");
	CHECK(query_long(db, "SELECT exp FROM user_pubinfo WHERE UID = 7") == before_exp, "failed store rolls back exp");

	printf("Testing #6: article_reply guards and title prompts ...\n");
	reset_tables(db);
	memset(&article, 0, sizeof(article));
	memset(&new_article, 0, sizeof(new_article));

	reset_state();
	CHECK(article_reply(NULL, &article, &new_article) == -1, "reply rejects NULL section");
	CHECK(article_reply(&section, NULL, &new_article) == -1, "reply rejects NULL article");

	reset_state();
	setpriv(&BBS_priv, 0, S_GETEXP, 0);
	set_target(&article, 100, 0, "Hello root", "author", "Author Nick");
	CHECK(article_reply(&section, &article, &new_article) == 0, "reply without S_POST is refused");
	CHECK(press_count == 1 && strstr(print_buf, "没有权限") != NULL, "reply permission refusal is shown");
	CHECK(get_data_calls == 0 && cleanup_count == 0, "permission refusal does not open the editor");

	reset_state();
	test_db = NULL;
	set_target(&article, 100, 0, "Hello root", "author", "Author Nick");
	CHECK(article_reply(&section, &article, &new_article) == -1, "reply without a connection fails");
	test_db = db;
	CHECK(db_open_calls == 1 && cleanup_count == 1, "missing reply connection is detected at the lock query");

	reset_state();
	set_target(&article, 102, 0, "Locked root", "author", "Author Nick");
	CHECK(article_reply(&section, &article, &new_article) == 0, "locked root refuses reply");
	CHECK(press_count == 1 && strstr(print_buf, "该主题谢绝回复") != NULL, "locked topic notice is shown");
	CHECK(get_data_calls == 0 && cleanup_count == 1, "locked topic opens no prompt");

	reset_state();
	set_target(&article, 112, 102, "Re: Locked root", "author", "Author Nick");
	CHECK(article_reply(&section, &article, &new_article) == 0, "reply to a reply checks the root lock");
	CHECK(strstr(print_buf, "该主题谢绝回复") != NULL, "locked root notice is shown for nested reply");

	reset_state();
	set_target(&article, 104, 0, "Orphan root", "author", "Author Nick");
	CHECK(article_reply(&section, &article, &new_article) == -1, "missing content row fails");
	CHECK(cleanup_count == 1 && get_data_calls == 0, "missing content stops before the title prompt");

	reset_state();
	set_target(&article, 9999, 0, "Missing", "author", "Author Nick");
	CHECK(article_reply(&section, &article, &new_article) == -1, "missing article fails");
	CHECK(cleanup_count == 1 && db_open_calls == 1, "missing article exits after the first query");

	reset_state();
	lml_render_fail = 1;
	set_target(&article, 100, 0, "Hello root", "author", "Author Nick");
	CHECK(article_reply(&section, &article, &new_article) == -1, "LML render failure is reported");
	CHECK(get_data_calls == 0 && cleanup_count == 1, "LML failure stops before the title prompt");

	reset_state();
	set_target(&article, 100, 0, "Hello root", "author", "Author Nick");
	set_keys(key_c, 1);
	CHECK(article_reply(&section, &article, &new_article) == 0, "C cancels at the reply title prompt");
	CHECK(get_data_calls == 1 && press_count == 1 && strstr(print_buf, "取消") != NULL, "reply cancel is shown");
	CHECK(cleanup_count == 1 && display_count == 0, "reply cancel does not open the editor");

	reset_state();
	set_target(&article, 100, 0, "Hello root", "author", "Author Nick");
	set_keys(key_timeout, 1);
	CHECK(article_reply(&section, &article, &new_article) == 0, "timeout cancels at the reply title prompt");
	CHECK(cleanup_count == 1, "title timeout cleans up");

	reset_state();
	set_target(&article, 100, 0, "Hello root", "author", "Author Nick");
	set_keys(key_null, 1);
	CHECK(article_reply(&section, &article, &new_article) == 0, "closed input cancels at the reply title prompt");

	reset_state();
	queue_get_data("BADWORD_FAIL reply");
	set_target(&article, 100, 0, "Hello root", "author", "Author Nick");
	set_keys(key_timeout, 1);
	CHECK(article_reply(&section, &article, &new_article) == -1, "reply title badword failure propagates");
	CHECK(press_count == 0 && cleanup_count == 1, "reply title badword failure saves nothing");

	printf("Testing #7: article_reply success and stored fields ...\n");
	reset_tables(db);
	reset_state();
	set_save("Reply body");
	set_target(&article, 100, 0, "Hello root", "author", "Author Nick");
	memset(&new_article, 0, sizeof(new_article));
	set_keys(key_cr_s, 2);
	CHECK(article_reply(&section, &article, &new_article) == 1, "reply succeeds");
	CHECK(get_data_calls == 1 && key_script_pos == 2, "reply default title and keys were consumed");
	CHECK(display_count == 1 && press_count == 1 && cleanup_count == 1, "reply editor shown once");
	CHECK(strstr(print_buf, "发送完成") != NULL, "reply success is shown");
	CHECK(lml_render_quote_mode == 1, "quote body is LML-rendered in quote mode");
	CHECK(strstr(loaded_text, "【 在 author (Author Nick) 的大作中提到: 】") != NULL,
		  "quote header names the original author");
	CHECK(strstr(loaded_text, ": Hello root\n") != NULL && strstr(loaded_text, ": second line\n") != NULL,
		  "quoted lines carry the quote prefix");
	CHECK(strcmp(new_article.title, "Re: Hello root") == 0, "default reply title is prefixed");

	snprintf(buf, sizeof(buf),
			 "SELECT CONCAT_WS('|', SID, TID, UID, username, nickname, title, transship, reply_note, icon, exp, "
			 "sub_ip) FROM bbs WHERE AID = %d", new_article.aid);
	CHECK(strcmp(query_str(db, buf), "1|100|7|poster|Poster Nick|Re: Hello root|0|0|1|1000|10.0.0.5") == 0,
		  "reply article fields match the store request");
	snprintf(buf, sizeof(buf), "SELECT content FROM bbs_content WHERE CID = %d", new_article.cid);
	CHECK(strcmp(query_str(db, buf), "Reply body") == 0, "reply content is stored");
	CHECK(strcmp(query_str(db, "SELECT CONCAT_WS('|', reply_count, last_reply_UID, last_reply_username, "
							  "last_reply_nickname, last_reply_dt IS NOT NULL) FROM bbs WHERE AID = 100"),
				 "1|7|poster|Poster Nick|1") == 0,
		  "topic is updated with the reply metadata");
	CHECK(query_long(db, "SELECT COUNT(*) FROM bbs_msg WHERE toUID = 10 AND fromUID = 1") == 1,
		  "topic author is notified");
	snprintf(buf, sizeof(buf), "SELECT content FROM bbs_msg WHERE toUID = 10");
	content_copy[0] = '\0';
	snprintf(content_copy, sizeof(content_copy), "%s", query_str(db, buf));
	CHECK(strstr(content_copy, "[article ") != NULL && strstr(content_copy, "《Re: Hello root》") != NULL,
		  "notification names the reply and title");
	CHECK(query_long(db, "SELECT exp FROM user_pubinfo WHERE UID = 7") == 103, "reply adds 3 exp");
	snprintf(buf, sizeof(buf), "SELECT COUNT(*) FROM bbs_article_op WHERE AID = %d AND UID = 7 AND type = 'A'",
			 new_article.aid);
	CHECK(query_long(db, buf) == 1, "reply logs an A operation");
	CHECK(query_long(db, "SELECT COUNT(*) FROM bbs_article_op WHERE AID = 100 AND type = 'A'") == 0,
		  "reply does not log on the parent article");

	printf("Testing #8: article_reply quote modes and nested replies ...\n");
	reset_tables(db);
	reset_state();
	set_save("Truncated reply");
	set_target(&article, 103, 0, "Long root", "author", "Author Nick");
	set_keys(key_cr_s, 2);
	CHECK(article_reply(&section, &article, &new_article) == 1, "reply to long root succeeds");
	CHECK(count_substr(loaded_text, ": Line-") == 20, "default quote stops after 20 lines");
	CHECK(strstr(loaded_text, ": Line-20\n") != NULL && strstr(loaded_text, ": Line-21") == NULL,
		  "default quote boundary is line 20");

	reset_tables(db);
	reset_state();
	set_save("Full reply");
	set_target(&article, 103, 0, "Long root", "author", "Author Nick");
	set_keys(key_q_cr_s, 3);
	CHECK(article_reply(&section, &article, &new_article) == 1, "full quote reply succeeds");
	CHECK(count_substr(loaded_text, ": Line-") == 25, "full quote includes every line");
	CHECK(strstr(loaded_text, ": Line-25") != NULL, "full quote reaches the last line");

	reset_tables(db);
	reset_state();
	set_save("Nested reply");
	set_target(&article, 107, 106, "Re: Root two", "replier", "Replier Nick");
	set_keys(key_cr_s, 2);
	CHECK(article_reply(&section, &article, &new_article) == 1, "reply to a reply succeeds");
	CHECK(strstr(loaded_text, "【 在 replier (Replier Nick) 的大作中提到: 】") != NULL,
		  "nested reply quotes the direct parent");
	snprintf(buf, sizeof(buf), "SELECT TID FROM bbs WHERE AID = %d", new_article.aid);
	CHECK(query_long(db, buf) == 106, "nested reply is attached to the root topic");
	CHECK(query_long(db, "SELECT reply_count FROM bbs WHERE AID = 106") == 1, "root reply count is incremented");
	CHECK(query_long(db, "SELECT COUNT(*) FROM bbs_msg WHERE toUID IN (10, 8)") == 2,
		  "both authors in the thread are notified");
	CHECK(query_long(db, "SELECT COUNT(*) FROM bbs_msg WHERE toUID = 7") == 0, "the replier is not notified");

	reset_tables(db);
	reset_state();
	set_save("Toggled reply");
	set_target(&article, 100, 0, "Hello root", "author", "Author Nick");
	set_keys(key_n_1_cr_s, 4);
	CHECK(article_reply(&section, &article, &new_article) == 1, "reply with N and signature succeeds");
	snprintf(buf, sizeof(buf), "SELECT content FROM bbs_content WHERE CID = %d", new_article.cid);
	CHECK(strcmp(query_str(db, buf), "Toggled reply\n\n--\nSIG ONE\n") == 0, "reply signature is appended");
	snprintf(buf, sizeof(buf), "SELECT reply_note FROM bbs WHERE AID = %d", new_article.aid);
	CHECK(query_long(db, buf) == 1, "N toggled reply_note on");
	CHECK(query_long(db, "SELECT COUNT(*) FROM bbs_msg WHERE toUID = 10") == 1, "notified after enabling reply_note");

	reset_tables(db);
	reset_state();
	set_save("Null sign reply");
	set_target(&article, 100, 0, "Hello root", "author", "Author Nick");
	set_keys(key_3_cr_s, 3);
	CHECK(article_reply(&section, &article, &new_article) == 1, "reply with NULL sign column succeeds");
	snprintf(buf, sizeof(buf), "SELECT content FROM bbs_content WHERE CID = %d", new_article.cid);
	CHECK(strcmp(query_str(db, buf), "Null sign reply") == 0, "NULL reply signature adds nothing");

	reset_state();
	BBS_priv.uid = 99;
	set_save("No pubinfo reply");
	set_target(&article, 100, 0, "Hello root", "author", "Author Nick");
	set_keys(key_1_cr_s, 3);
	CHECK(article_reply(&section, &article, &new_article) == 1, "reply without a user_pubinfo row succeeds");
	snprintf(buf, sizeof(buf), "SELECT content FROM bbs_content WHERE CID = %d", new_article.cid);
	CHECK(strcmp(query_str(db, buf), "No pubinfo reply") == 0, "missing reply signature row adds nothing");

	reset_tables(db);
	reset_state();
	queue_get_data("First Reply");
	queue_get_data("Second Reply");
	set_save("Title changed reply");
	set_target(&article, 100, 0, "Hello root", "author", "Author Nick");
	set_keys(key_cr_t_cr_s, 4);
	CHECK(article_reply(&section, &article, &new_article) == 1, "T at the send prompt reopens the title input");
	CHECK(get_data_calls == 2 && display_count == 2 && cleanup_count == 1,
		  "title prompt and editor shown twice, editor data is reused across title change");
	snprintf(buf, sizeof(buf), "SELECT title FROM bbs WHERE AID = %d", new_article.aid);
	CHECK(strcmp(query_str(db, buf), "Second Reply") == 0, "changed title is stored");

	reset_tables(db);
	reset_state();
	queue_get_data("First Reply");
	queue_get_data("Second Reply");
	set_save("Quote changed reply");
	set_target(&article, 103, 0, "Long root", "author", "Author Nick");
	set_keys(key_cr_t_q_cr_s, 5);
	CHECK(article_reply(&section, &article, &new_article) == 1, "Q after T is ignored and reply still sent");
	CHECK(get_data_calls == 2 && display_count == 2 && cleanup_count == 1,
		  "editor data is reused and Q cannot reload it after editing started");
	CHECK(count_substr(loaded_text, ": Line-") == 20 && strstr(loaded_text, ": Line-25") == NULL,
		  "quote mode stays at the 20-line default after T");
	snprintf(buf, sizeof(buf), "SELECT title FROM bbs WHERE AID = %d", new_article.aid);
	CHECK(strcmp(query_str(db, buf), "Second Reply") == 0, "revised reply title is stored after ignored Q");

	reset_state();
	queue_get_data("BADWORD reply");
	queue_get_data("clean reply");
	set_save("clean reply body");
	set_target(&article, 100, 0, "Hello root", "author", "Author Nick");
	set_keys(key_cr_s, 2);
	CHECK(article_reply(&section, &article, &new_article) == 1, "badword title is re-prompted");
	CHECK(get_data_calls == 2, "badword title prompts again");
	snprintf(buf, sizeof(buf), "SELECT title FROM bbs WHERE AID = %d", new_article.aid);
	CHECK(strcmp(query_str(db, buf), "clean reply") == 0, "replacement reply title is stored");

	printf("Testing #9: article_reply send prompt and failures ...\n");
	reset_tables(db);
	before_bbs = query_long(db, "SELECT COUNT(*) FROM bbs");

	reset_state();
	set_target(&article, 100, 0, "Hello root", "author", "Author Nick");
	set_keys(key_cr_c, 2);
	CHECK(article_reply(&section, &article, &new_article) == 0, "C cancels at the reply send prompt");
	CHECK(press_count == 1 && strstr(print_buf, "取消") != NULL, "send cancel is reported");
	CHECK(display_count == 1 && cleanup_count == 1, "send cancel closes the editor");

	reset_state();
	set_target(&article, 100, 0, "Hello root", "author", "Author Nick");
	set_keys(key_cr_timeout, 2);
	CHECK(article_reply(&section, &article, &new_article) == 0, "timeout at the reply send prompt exits");
	CHECK(cleanup_count == 1 && press_count == 0, "send timeout cleans up");

	reset_state();
	set_target(&article, 100, 0, "Hello root", "author", "Author Nick");
	set_keys(key_cr_null, 2);
	CHECK(article_reply(&section, &article, &new_article) == 0, "closed input at the reply send prompt exits");

	reset_state();
	editor_load_fail = 1;
	set_target(&article, 100, 0, "Hello root", "author", "Author Nick");
	set_keys(key_cr, 1);
	CHECK(article_reply(&section, &article, &new_article) == -1, "reply editor load failure is reported");
	CHECK(display_count == 0 && cleanup_count == 1 && press_count == 0, "reply load failure stops before display");

	reset_state();
	editor_save_fail = 1;
	set_save("x");
	set_target(&article, 100, 0, "Hello root", "author", "Author Nick");
	set_keys(key_cr_s, 2);
	CHECK(article_reply(&section, &article, &new_article) == -1, "reply editor save failure is reported");
	CHECK(cleanup_count == 1 && press_count == 0, "reply save failure does not report success");

	reset_state();
	set_save("BADWORD_FAIL reply");
	set_target(&article, 100, 0, "Hello root", "author", "Author Nick");
	set_keys(key_cr_s, 2);
	CHECK(article_reply(&section, &article, &new_article) == -1, "reply content badword failure is reported");

	reset_state();
	fail_db_open_call = 2;
	set_save("no db second");
	set_target(&article, 100, 0, "Hello root", "author", "Author Nick");
	set_keys(key_cr_s, 2);
	CHECK(article_reply(&section, &article, &new_article) == -1, "reply second connection failure is reported");
	CHECK(db_open_calls == 2 && cleanup_count == 1, "reply fails on the save connection");

	reset_state();
	SYS_server_exit = 1;
	set_target(&article, 100, 0, "Hello root", "author", "Author Nick");
	CHECK(article_reply(&section, &article, &new_article) == 0, "shutdown skips the reply prompts");
	CHECK(get_data_calls == 0 && key_script_pos == 0 && cleanup_count == 1, "reply shutdown reads no key");

	CHECK(query_long(db, "SELECT COUNT(*) FROM bbs") == before_bbs, "failed reply paths write nothing");

	reset_tables(db);
	reset_state();
	CHECK(run_sql(db, "DROP TEMPORARY TABLE bbs") == 0, "drop bbs to force lock query error");
	set_target(&article, 100, 0, "Hello root", "author", "Author Nick");
	CHECK(article_reply(&section, &article, &new_article) == -1, "reply lock query error is reported");
	CHECK(db_open_calls == 1 && cleanup_count == 1, "lock query failure exits");

	reset_tables(db);
	reset_state();
	CHECK(run_sql(db, "DROP TEMPORARY TABLE bbs_content") == 0, "drop bbs_content to force content query error");
	set_target(&article, 100, 0, "Hello root", "author", "Author Nick");
	CHECK(article_reply(&section, &article, &new_article) == -1, "reply content query error is reported");
	CHECK(cleanup_count == 1, "content query failure cleans up");

	reset_tables(db);
	reset_state();
	CHECK(run_sql(db, "DROP TEMPORARY TABLE bbs_msg") == 0, "drop bbs_msg to force store failure");
	set_save("Rollback reply");
	set_target(&article, 100, 0, "Hello root", "author", "Author Nick");
	set_keys(key_cr_s, 2);
	before_bbs = query_long(db, "SELECT COUNT(*) FROM bbs");
	before_content = query_long(db, "SELECT COUNT(*) FROM bbs_content");
	before_exp = query_long(db, "SELECT exp FROM user_pubinfo WHERE UID = 7");
	CHECK(article_reply(&section, &article, &new_article) == -1, "reply store failure is reported");
	CHECK(query_long(db, "SELECT COUNT(*) FROM bbs") == before_bbs, "failed reply rolls back the article");
	CHECK(query_long(db, "SELECT COUNT(*) FROM bbs_content") == before_content, "failed reply rolls back content");
	CHECK(query_long(db, "SELECT reply_count FROM bbs WHERE AID = 100") == 0, "failed reply rolls back the topic");
	CHECK(query_long(db, "SELECT exp FROM user_pubinfo WHERE UID = 7") == before_exp, "failed reply rolls back exp");

	printf("Testing #10: article_modify guards and prompt handling ...\n");
	reset_tables(db);
	memset(&article, 0, sizeof(article));
	memset(&new_article, 0, sizeof(new_article));

	reset_state();
	CHECK(article_modify(NULL, &article, &new_article) == -1, "modify rejects NULL section");
	CHECK(article_modify(&section, NULL, &new_article) == -1, "modify rejects NULL article");

	reset_state();
	memset(&article, 0, sizeof(article));
	article.aid = 109;
	article.excerption = 1;
	CHECK(article_modify(&section, &article, &new_article) == 0, "excerpted article refuses modification");
	CHECK(press_count == 1 && strstr(print_buf, "无法被编辑") != NULL, "modify refusal is shown");
	CHECK(db_open_calls == 0 && cleanup_count == 0, "refusal happens before any DB access");

	reset_state();
	test_db = NULL;
	memset(&article, 0, sizeof(article));
	article.aid = 109;
	CHECK(article_modify(&section, &article, &new_article) == -1, "modify without a connection fails");
	test_db = db;
	CHECK(db_open_calls == 1 && cleanup_count == 1, "modify detects the missing connection");

	reset_state();
	memset(&article, 0, sizeof(article));
	article.aid = 9999;
	CHECK(article_modify(&section, &article, &new_article) == -1, "modify of a missing article fails");
	CHECK(cleanup_count == 1 && display_count == 0, "missing article exits before the editor");

	reset_tables(db);
	reset_state();
	CHECK(run_sql(db, "DROP TEMPORARY TABLE bbs_content") == 0, "drop bbs_content to force modify query error");
	memset(&article, 0, sizeof(article));
	article.aid = 109;
	CHECK(article_modify(&section, &article, &new_article) == -1, "modify query error is reported");
	CHECK(cleanup_count == 1, "modify query error cleans up");

	reset_tables(db);
	reset_state();
	editor_load_fail = 1;
	memset(&article, 0, sizeof(article));
	article.aid = 109;
	CHECK(article_modify(&section, &article, &new_article) == -1, "modify editor load failure is reported");
	CHECK(cleanup_count == 1 && display_count == 0, "modify load failure stops before display");

	reset_state();
	memset(&article, 0, sizeof(article));
	article.aid = 109;
	set_keys(key_c, 1);
	CHECK(article_modify(&section, &article, &new_article) == 0, "C cancels modification");
	CHECK(strcmp(loaded_text, "old body\nline2") == 0, "stored content is loaded into the editor");
	CHECK(display_count == 1 && press_count == 1 && strstr(print_buf, "取消") != NULL, "modify cancel is reported");
	CHECK(cleanup_count == 1 && db_open_calls == 1, "modify cancel cleans up");

	reset_state();
	memset(&article, 0, sizeof(article));
	article.aid = 109;
	set_keys(key_timeout, 1);
	CHECK(article_modify(&section, &article, &new_article) == 0, "timeout cancels modification");

	reset_state();
	memset(&article, 0, sizeof(article));
	article.aid = 109;
	set_keys(key_null, 1);
	CHECK(article_modify(&section, &article, &new_article) == 0, "closed input cancels modification");

	reset_state();
	SYS_server_exit = 1;
	memset(&article, 0, sizeof(article));
	article.aid = 109;
	CHECK(article_modify(&section, &article, &new_article) == 0, "shutdown skips the modify editor");
	CHECK(display_count == 0 && key_script_pos == 0 && cleanup_count == 1, "modify shutdown reads no key");

	printf("Testing #11: article_modify success and failures ...\n");
	reset_tables(db);
	reset_state();
	set_save("new body\nline 2");
	memset(&article, 0, sizeof(article));
	article.aid = 109;
	memset(&new_article, 0, sizeof(new_article));
	set_keys(key_e_q_n_s, 4);
	CHECK(article_modify(&section, &article, &new_article) == 1, "modify succeeds");
	CHECK(key_script_pos == 4 && display_count == 2, "E re-opens the editor and the prompt consumes all keys");
	CHECK(press_count == 1 && strstr(print_buf, "修改完成") != NULL, "modify success is shown");
	CHECK(cleanup_count == 1 && db_open_calls == 2, "modify opens the save connection once");

	snprintf(buf, sizeof(buf), "SELECT CONCAT_WS('|', CID, reply_note, excerption) FROM bbs WHERE AID = 109");
	snprintf(expected, sizeof(expected), "%d|1|0", new_article.cid);
	CHECK(strcmp(query_str(db, buf), expected) == 0, "modify updates CID, reply_note and clears excerption");
	snprintf(buf, sizeof(buf), "SELECT content FROM bbs_content WHERE CID = %d", new_article.cid);
	content_copy[0] = '\0';
	snprintf(content_copy, sizeof(content_copy), "%s", query_str(db, buf));
	CHECK(strncmp(content_copy, "new body\nline 2\n--\n※ 作者已于 ", strlen("new body\nline 2\n--\n※ 作者已于 ")) == 0,
		  "modified content carries the edit footer");
	CHECK(strstr(content_copy, " 修改本文※\n") != NULL, "edit footer has the closing marker");
	snprintf(buf, sizeof(buf), "SELECT length FROM bbs WHERE AID = 109");
	n = query_long(db, buf);
	CHECK(n == (long)str_length(content_copy, 1), "stored display length matches the new content");
	CHECK(query_long(db, "SELECT COUNT(*) FROM bbs_article_op WHERE AID = 109 AND UID = 7 AND type = 'M' "
						  "AND op_ip = '10.0.0.5'") == 1, "modify logs an M operation");
	CHECK(query_long(db, "SELECT COUNT(*) FROM bbs_content WHERE CID = 7") == 1, "old content row is kept");
	clean_connection(db);

	reset_tables(db);
	reset_state();
	editor_save_fail = 1;
	set_save("x");
	memset(&article, 0, sizeof(article));
	article.aid = 109;
	set_keys(key_s, 1);
	CHECK(article_modify(&section, &article, &new_article) == -1, "modify editor save failure is reported");
	CHECK(cleanup_count == 1 && press_count == 0, "modify save failure does not report success");
	CHECK(query_long(db, "SELECT CID FROM bbs WHERE AID = 109") == 7, "save failure leaves the article untouched");

	reset_state();
	set_save("BADWORD_FAIL mod");
	memset(&article, 0, sizeof(article));
	article.aid = 109;
	set_keys(key_s, 1);
	CHECK(article_modify(&section, &article, &new_article) == -1, "modify content badword failure is reported");
	CHECK(query_long(db, "SELECT CID FROM bbs WHERE AID = 109") == 7, "badword failure leaves the article untouched");

	reset_state();
	fail_db_open_call = 2;
	set_save("no db mod");
	memset(&article, 0, sizeof(article));
	article.aid = 109;
	set_keys(key_s, 1);
	CHECK(article_modify(&section, &article, &new_article) == -1, "modify second connection failure is reported");
	CHECK(db_open_calls == 2 && cleanup_count == 1, "modify fails on the save connection");
	CHECK(query_long(db, "SELECT CID FROM bbs WHERE AID = 109") == 7, "save connection failure changes nothing");

	reset_tables(db);
	reset_state();
	CHECK(run_sql(db, "DROP TEMPORARY TABLE bbs_article_op") == 0, "drop op log to force modify store failure");
	set_save("tx body");
	memset(&article, 0, sizeof(article));
	article.aid = 109;
	set_keys(key_s, 1);
	before_content = query_long(db, "SELECT COUNT(*) FROM bbs_content");
	CHECK(article_modify(&section, &article, &new_article) == -1, "modify store failure is reported");
	clean_connection(db);
	CHECK(query_long(db, "SELECT CID FROM bbs WHERE AID = 109") == 7, "failed modify rolls back the article");
	CHECK(query_long(db, "SELECT COUNT(*) FROM bbs_content") == before_content, "failed modify rolls back content");
	CHECK(strcmp(query_str(db, "SELECT CONCAT_WS('|', reply_note, excerption) FROM bbs WHERE AID = 109"),
				 "0|1") == 0, "failed modify rolls back flags");

	mysql_close(db);

	printf("article_post_db: %d of %d checks passed\n", check_count - failed_count, check_count);

	log_end();
	unlink("~test_article_post_db.log");
	unlink("~test_article_post_db_error.log");

	return (failed_count == 0 ? 0 : 1);
}
