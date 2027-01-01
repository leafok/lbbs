/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * test_section_list_loader_db
 *   - DB-tier tester for the section_list_loader database passes
 *
 * Copyright (C) 2004-2005, 2025-2027  Ling YE <leaflet@leafok.com>
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "article_cache.h"
#include "article_view_log.h"
#include "bbs.h"
#include "bbs_cmd.h"
#include "common.h"
#include "database.h"
#include "ip_mask.h"
#include "log.h"
#include "menu.h"
#include "section_list.h"
#include "section_list_loader.h"
#include "trie_dict.h"
#include "user_list.h"
#include "user_priv.h"
#include <mysql.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static MYSQL *test_db = NULL;

#define db_open() test_db
#define mysql_close(conn) ((void)(conn))
#include <section_list.c>
#include <backend_leafok_loader.c>
#undef db_open
#undef mysql_close

static const char ARTICLE_SHM_FILE[] = "~test_sll_db_article.dat";
static const char SECTION_SHM_FILE[] = "~test_sll_db_section.dat";
static const char TRIE_SHM_FILE[] = "~test_sll_db_trie.dat";
static const char USER_SHM_FILE[] = "~test_sll_db_user.dat";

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

// External stubs
int user_list_reload(void)
{
	return 0;
}

int user_online_list_reload(void)
{
	return 0;
}

ARTICLE_VIEW_LOG BBS_article_view_log;
MENU_SET bbs_menu;
MENU_SET top10_menu;
const char CTRL_SEQ_CLR_LINE[] = "\033[K";

int article_view_log_is_viewed(int32_t aid, const ARTICLE_VIEW_LOG *p_view_log)
{
	(void)aid;
	(void)p_view_log;
	return 0;
}

void moveto(int row, int col)
{
	(void)row;
	(void)col;
}

void clrtoeol(void)
{
}

int outc(char c)
{
	(void)c;
	return 0;
}

int prints(const char *format, ...)
{
	(void)format;
	return 0;
}

void press_any_key(void)
{
}

void clrline(int line_begin, int line_end)
{
	(void)line_begin;
	(void)line_end;
}

int detach_menu_shm(MENU_SET *p_menu)
{
	(void)p_menu;
	return 0;
}

static int load_menu_ret = 0;
static int load_menu_calls = 0;
static int unload_menu_calls = 0;
static char load_menu_path[FILE_PATH_LEN + 1];

int load_menu(MENU_SET *p_menu, const char *menu_file)
{
	(void)p_menu;
	load_menu_calls++;
	snprintf(load_menu_path, sizeof(load_menu_path), "%s", menu_file != NULL ? menu_file : "");
	return load_menu_ret;
}

int unload_menu(MENU_SET *p_menu)
{
	(void)p_menu;
	unload_menu_calls++;
	return 0;
}

bbs_cmd_handler get_cmd_handler(const char *cmd)
{
	(void)cmd;
	return NULL;
}

static int cache_calls = 0;
static int cache_fail_aid = 0;
static int32_t cache_last_aid = 0;
static int32_t cache_last_cid = 0;
static char cache_last_content[256];
static char cache_last_ip[64];

int article_cache_generate_all(const char *cache_dir, const ARTICLE *p_article, const SECTION_LIST *p_section,
							   const char *content, const char *sub_ip)
{
	(void)cache_dir;
	(void)p_section;
	cache_calls++;
	cache_last_aid = p_article->aid;
	cache_last_cid = p_article->cid;
	snprintf(cache_last_content, sizeof(cache_last_content), "%s", content != NULL ? content : "");
	snprintf(cache_last_ip, sizeof(cache_last_ip), "%s", sub_ip != NULL ? sub_ip : "");
	if (p_article->aid == cache_fail_aid)
	{
		return -1;
	}
	return 0;
}

void article_cache_cleanup(void)
{
}

static int meta_update_calls = 0;
static int meta_update_fail_aid = 0;
static int32_t meta_update_last_aid = 0;
static int meta_update_last_count = 0;
static char meta_update_first_filename[TEXT_META_FILENAME_MAX_LEN + 1];

void text_meta_init(TEXT_META *meta)
{
	memset(meta, 0, sizeof(*meta));
}

int text_meta_add_attachment(TEXT_META *meta, int32_t file_aid, long size, const char *filename)
{
	TEXT_META_ATTACHMENT *att;

	if (meta == NULL || filename == NULL || meta->attachment_count >= TEXT_META_MAX_ATTACHMENTS)
	{
		return -1;
	}
	att = &meta->attachments[meta->attachment_count++];
	att->file_aid = file_aid;
	att->size = size;
	snprintf(att->filename, sizeof(att->filename), "%s", filename);
	return 0;
}

int article_cache_load_meta(const char *cache_dir, const ARTICLE *p_article, TEXT_META *meta)
{
	(void)cache_dir;
	(void)p_article;
	text_meta_init(meta);
	return -2;
}

int article_cache_update_meta_attachments(const char *cache_dir, const ARTICLE *p_article,
										  const TEXT_META_ATTACHMENT *attachments, int attachment_count)
{
	(void)cache_dir;
	meta_update_calls++;
	meta_update_last_aid = (p_article != NULL ? p_article->aid : 0);
	meta_update_last_count = attachment_count;
	if (attachment_count > 0 && attachments != NULL)
	{
		snprintf(meta_update_first_filename, sizeof(meta_update_first_filename), "%s", attachments[0].filename);
	}
	else
	{
		meta_update_first_filename[0] = '\0';
	}
	if (p_article != NULL && p_article->aid == meta_update_fail_aid)
	{
		return -1;
	}
	return 0;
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

static int create_tables(MYSQL *db)
{
	static const char *ddl[] = {
		"DROP TEMPORARY TABLE IF EXISTS section_class, section_config, section_master, user_list, bbs, bbs_content, bbs_article_op, upload_file",
		"CREATE TEMPORARY TABLE section_class (CID smallint NOT NULL PRIMARY KEY, "
		" cname varchar(20) DEFAULT NULL, title varchar(40) DEFAULT NULL, "
		" enable tinyint NOT NULL DEFAULT 1, sort_order smallint NOT NULL DEFAULT 10) ENGINE=InnoDB",
		"CREATE TEMPORARY TABLE section_config (SID smallint NOT NULL PRIMARY KEY, sname varchar(20) NOT NULL, "
		" title varchar(40) NOT NULL, CID smallint NOT NULL, enable tinyint NOT NULL DEFAULT 1, "
		" read_user_level int NOT NULL DEFAULT 0, write_user_level int NOT NULL DEFAULT 0, "
		" sort_order smallint NOT NULL DEFAULT 10, ex_menu_tm datetime DEFAULT NULL"
		") ENGINE=InnoDB",
		"CREATE TEMPORARY TABLE section_master (SID smallint NOT NULL, UID mediumint NOT NULL, "
		" enable tinyint NOT NULL DEFAULT 1, begin_dt datetime NOT NULL, end_dt datetime NOT NULL, "
		" major tinyint NOT NULL DEFAULT 0) ENGINE=InnoDB",
		"CREATE TEMPORARY TABLE user_list (UID mediumint NOT NULL PRIMARY KEY, username varchar(20) NOT NULL) ENGINE=InnoDB",
		"CREATE TEMPORARY TABLE bbs (AID int NOT NULL PRIMARY KEY, TID mediumint NOT NULL DEFAULT 0, "
		" SID smallint NOT NULL DEFAULT 0, CID int NOT NULL DEFAULT 0, UID mediumint NOT NULL DEFAULT 0, "
		" visible tinyint NOT NULL DEFAULT 1, excerption tinyint NOT NULL DEFAULT 0, gen_ex tinyint NOT NULL DEFAULT 0, "
		" ontop tinyint NOT NULL DEFAULT 0, "
		" `lock` tinyint NOT NULL DEFAULT 0, transship tinyint NOT NULL DEFAULT 0, "
		" attachment_count smallint NOT NULL DEFAULT 0, username varchar(20) DEFAULT '', "
		" nickname varchar(20) DEFAULT '', title varchar(80) DEFAULT '', sub_dt datetime DEFAULT NULL, sub_ip varchar(45) DEFAULT ''"
		") ENGINE=InnoDB",
		"CREATE TEMPORARY TABLE bbs_content (CID int NOT NULL PRIMARY KEY, content longtext) ENGINE=InnoDB",
		"CREATE TEMPORARY TABLE bbs_article_op (MID int NOT NULL AUTO_INCREMENT PRIMARY KEY, AID int NOT NULL DEFAULT 0, "
		" type char(1) NOT NULL DEFAULT '') ENGINE=InnoDB",
		"CREATE TEMPORARY TABLE upload_file (AID int NOT NULL PRIMARY KEY, ref_AID int NOT NULL DEFAULT 0, "
		" size bigint NOT NULL DEFAULT 0, filename varchar(255) NOT NULL DEFAULT '', "
		" `check` tinyint NOT NULL DEFAULT 0, deny tinyint NOT NULL DEFAULT 0, deleted tinyint NOT NULL DEFAULT 0"
		") ENGINE=InnoDB",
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

static void reset_db(MYSQL *db)
{
	CHECK(create_tables(db) == 0, "create temporary tables");
	CHECK(run_sql(db, "INSERT INTO section_class (CID, cname, title, sort_order, enable) VALUES "
					  "(1, 'c1', 'Class One', 10, 1), (2, 'c2', 'Class Two', 20, 0)") == 0, "seed classes");
	CHECK(run_sql(db, "INSERT INTO section_config (SID, sname, title, CID, enable, read_user_level, write_user_level, sort_order) VALUES "
					  "(1, 'S1', 'Title One', 1, 1, 0, 0, 30), (2, 'S2', 'Title Two', 2, 1, 0, 0, 20), "
					  "(3, 'S3', 'Title Three', 1, 0, 0, 0, 10)") == 0,
		  "seed sections");
	CHECK(run_sql(db, "INSERT INTO user_list (UID, username) VALUES (1, 'alice'), (2, 'bob'), (3, 'carol'), (4, 'dave')") == 0,
		  "seed users");
	CHECK(run_sql(db, "INSERT INTO section_master (SID, UID, enable, begin_dt, end_dt, major) VALUES "
					  "(1, 1, 1, DATE_SUB(NOW(), INTERVAL 10 DAY), DATE_ADD(NOW(), INTERVAL 1 DAY), 1),"
					  "(1, 3, 1, DATE_SUB(NOW(), INTERVAL 2 DAY), DATE_ADD(NOW(), INTERVAL 1 DAY), 0),"
					  "(1, 2, 1, DATE_SUB(NOW(), INTERVAL 1 DAY), DATE_ADD(NOW(), INTERVAL 1 DAY), 0),"
					  "(1, 4, 1, DATE_SUB(NOW(), INTERVAL 12 HOUR), DATE_ADD(NOW(), INTERVAL 1 DAY), 0),"
					  "(2, 1, 1, DATE_SUB(NOW(), INTERVAL 1 DAY), DATE_ADD(NOW(), INTERVAL 1 DAY), 0),"
					  "(99, 2, 1, DATE_SUB(NOW(), INTERVAL 1 DAY), DATE_ADD(NOW(), INTERVAL 1 DAY), 0)") == 0,
		  "seed masters");
}

static void setup_pools(void)
{
	FILE *fp;

	if ((fp = fopen(ARTICLE_SHM_FILE, "w")) != NULL)
	{
		fclose(fp);
	}
	if ((fp = fopen(SECTION_SHM_FILE, "w")) != NULL)
	{
		fclose(fp);
	}
	if ((fp = fopen(TRIE_SHM_FILE, "w")) != NULL)
	{
		fclose(fp);
	}
	if ((fp = fopen(USER_SHM_FILE, "w")) != NULL)
	{
		fclose(fp);
	}

	trie_dict_init(TRIE_SHM_FILE, TRIE_NODE_PER_POOL);
	article_block_init(ARTICLE_SHM_FILE, 100);
	section_list_init(SECTION_SHM_FILE);
	user_list_pool_init(USER_SHM_FILE);
}

static void cleanup_pools(void)
{
	user_list_pool_cleanup();
	section_list_cleanup();
	article_block_cleanup();
	trie_dict_cleanup();
	unlink(USER_SHM_FILE);
	unlink(TRIE_SHM_FILE);
	unlink(ARTICLE_SHM_FILE);
	unlink(SECTION_SHM_FILE);
}

static void append_bbs(int aid, int tid, int sid, int cid, int uid, int visible, int ontop, const char *content)
{
	char sql[1024];

	snprintf(sql, sizeof(sql),
			 "INSERT INTO bbs_content (CID, content) VALUES (%d, '%s')", cid, content);
	CHECK(run_sql(test_db, sql) == 0, "seed bbs_content");
	snprintf(sql, sizeof(sql),
			 "INSERT INTO bbs (AID, TID, SID, CID, UID, visible, ontop, username, nickname, title, sub_dt, sub_ip) VALUES "
			 "(%d, %d, %d, %d, %d, %d, %d, 'u%d', 'nick%d', 'Title %d', NOW(), '1.2.3.4')",
			 aid, tid, sid, cid, uid, visible, ontop, uid, uid, aid);
	CHECK(run_sql(test_db, sql) == 0, "seed bbs");
}

int main(int argc, char *argv[])
{
	const char *host = getenv("LBBS_TEST_DB_HOST");
	const char *user = getenv("LBBS_TEST_DB_USER");
	const char *password = getenv("LBBS_TEST_DB_PASSWORD");
	const char *database = getenv("LBBS_TEST_DB_DATABASE");
	MYSQL *db;
	SECTION_LIST *p_section;
	SECTION_LIST *p_section2;
	SECTION_CLASS *p_class;
	ARTICLE *p_article;
	int append_count;

	(void)argc;
	(void)argv;

	if (host == NULL || user == NULL || password == NULL || database == NULL)
	{
		printf("SKIP: set LBBS_TEST_DB_HOST/USER/PASSWORD/DATABASE to run the DB tier\n");
		return 0;
	}

	if (log_begin("~test_section_list_loader_db.log", "~test_section_list_loader_db_error.log") < 0)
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

	printf("Testing #1: load_section_config_from_db ...\n");
	setup_pools();
	reset_db(db);

	test_db = NULL;
	CHECK(load_section_config_from_db(0) == -1, "missing connection returns -1");
	test_db = db;

	CHECK(run_sql(db, "INSERT INTO bbs (AID, TID, SID, CID, UID, visible, gen_ex, title) VALUES "
					  "(1, 0, 1, 1, 1, 1, 1, 'Ex1'), (2, 0, 1, 1, 1, 1, 1, 'Ex2'), "
					  "(3, 0, 1, 1, 1, 0, 1, 'HiddenEx'), (4, 0, 1, 1, 1, 1, 0, 'NotEx'), "
					  "(5, 0, 2, 2, 1, 1, 1, 'OtherS')") == 0,
		  "seed ex articles");
	CHECK(load_section_config_from_db(0) == 0, "section config loads");
	p_section = section_list_find_by_sid(1);
	CHECK(p_section != NULL, "new section S1 is created");
	if (p_section != NULL)
	{
		CHECK(strcmp(p_section->sname, "S1") == 0 && strcmp(p_section->stitle, "Title One") == 0,
			  "section names are loaded");
		CHECK(strcmp(p_section->master_list, "alice carol bob ") == 0, "top three masters are merged in order");
		CHECK(p_section->class_id == 1 && p_section->enable == 1 && p_section->read_user_level == 0 &&
				  p_section->write_user_level == 0,
			  "section flags are loaded");
		CHECK(p_section->section_sort_order == 30, "section sort order is loaded");
		CHECK(p_section->ex_article_count == 2, "visible gen_ex article count is loaded");
	}
	p_class = section_class_find_by_id(1);
	CHECK(p_class != NULL && strcmp(p_class->name, "c1") == 0 &&
			  strcmp(p_class->title, "Class One") == 0 && p_class->sort_order == 10,
		  "class metadata is loaded");
	p_section2 = section_list_find_by_sid(2);
	CHECK(p_section2 != NULL && p_section2->enable == 0 && p_section2->ex_article_count == 1,
		  "disabled class disables the section while loading its ex count");
	p_section = section_list_find_by_sid(3);
	CHECK(p_section != NULL && p_section->enable == 0, "disabled section stays disabled");
	CHECK(section_list_find_by_sid(99) == NULL, "master for unknown section is ignored");

	// Update an existing section
	CHECK(run_sql(db, "UPDATE section_config SET title = 'Changed Title' WHERE SID = 1") == 0 &&
			  run_sql(db, "UPDATE section_master SET enable = 0 WHERE SID = 1 AND UID = 2") == 0,
		  "modify section config");
	CHECK(load_section_config_from_db(0) == 0, "section config reload succeeds");
	p_section = section_list_find_by_sid(1);
	CHECK(p_section != NULL && strcmp(p_section->stitle, "Changed Title") == 0 && strcmp(p_section->master_list, "alice carol dave ") == 0,
		  "existing section is updated");

	// Gen_ex menu reload paths
	CHECK(run_sql(db, "UPDATE section_config SET ex_menu_tm = NOW() WHERE SID = 1") == 0, "set ex menu timestamp");
	load_menu_ret = 0;
	load_menu_calls = 0;
	unload_menu_calls = 0;
	CHECK(load_section_config_from_db(1) == 0, "gen_ex load pass succeeds");
	CHECK(load_menu_calls == 1 && strstr(load_menu_path, "/1") != NULL && unload_menu_calls >= 1,
		  "gen_ex menu is loaded for the updated section");
	p_section = section_list_find_by_sid(1);
	CHECK(p_section != NULL && p_section->ex_menu_set.allow_exit == 1 && p_section->ex_menu_tm != 0,
		  "loaded gen_ex menu is marked and timestamped");

	CHECK(run_sql(db, "UPDATE section_config SET ex_menu_tm = DATE_ADD(NOW(), INTERVAL 1 HOUR) WHERE SID = 1") == 0,
		  "newer ex menu timestamp");
	load_menu_ret = -1;
	load_menu_calls = 0;
	unload_menu_calls = 0;
	CHECK(load_section_config_from_db(1) == 0, "gen_ex load failure is not fatal");
	CHECK(load_menu_calls == 1 && unload_menu_calls >= 1, "failed gen_ex load unloads the menu");

	// Query failures
	CHECK(run_sql(db, "DROP TEMPORARY TABLE section_config") == 0, "drop section_config");
	CHECK(load_section_config_from_db(0) == -2, "section query failure returns -2");
	reset_db(db);
	CHECK(run_sql(db, "DROP TEMPORARY TABLE section_master") == 0, "drop section_master");
	CHECK(load_section_config_from_db(0) == -3, "master query failure returns -3");

	printf("Testing #2: append_articles_from_db ...\n");
	cleanup_pools();
	setup_pools();
	reset_db(db);
	CHECK(load_section_config_from_db(0) == 0, "sections load for append");

	append_bbs(10, 0, 1, 10, 1, 1, 0, "root10");
	append_bbs(11, 10, 1, 11, 2, 1, 0, "reply11");
	append_bbs(12, 999, 1, 12, 2, 1, 0, "orphan reply");
	append_bbs(13, 10, 1, 13, 2, 0, 0, "hidden reply");
	append_bbs(14, 0, 2, 14, 1, 1, 0, "root14");
	append_bbs(15, 14, 2, 15, 2, 1, 0, "reply15");
	append_bbs(16, 0, 2, 16, 1, 0, 0, "hidden root16");
	append_bbs(17, 16, 2, 17, 2, 1, 0, "reply to hidden root");
	CHECK(run_sql(db, "UPDATE bbs SET attachment_count = 2 WHERE AID = 10") == 0 &&
			  run_sql(db, "INSERT INTO upload_file (AID, ref_AID, size, filename, `check`, deny, deleted) VALUES "
						  "(101, 10, 12, 'approved.txt', 1, 0, 0), (102, 10, 34, 'pending.txt', 0, 0, 0), "
						  "(103, 10, 56, 'denied.txt', 1, 1, 0), (104, 10, 78, 'deleted.txt', 1, 0, 1), "
						  "(105, 10, 90, 'a b.bin', 1, 0, 0)") == 0,
		  "seed attachment count and upload rows on root10");

	meta_update_calls = 0;
	meta_update_last_aid = 0;
	meta_update_last_count = 0;
	meta_update_first_filename[0] = '\0';
	cache_calls = 0;
	CHECK(append_articles_from_db(10, 0, 100, &append_count) == 0 && append_count == 8,
		  "eight articles are appended");
	CHECK(cache_calls == 8, "each appended article generates cache");
	p_article = article_block_find_by_aid(10);
	CHECK(p_article != NULL && p_article->sid == 1 && p_article->tid == 0 && p_article->visible == 1 &&
			  p_article->attachment_count == 2,
		  "root article fields are loaded");
	CHECK(meta_update_calls == 1 && meta_update_last_aid == 10 && meta_update_last_count == 2 &&
			  strcmp(meta_update_first_filename, "approved.txt") == 0,
		  "loader writes only approved attachments into meta");
	p_article = article_block_find_by_aid(11);
	CHECK(p_article != NULL && p_article->tid == 10 && p_article->visible == 1, "visible reply keeps its topic");
	p_article = article_block_find_by_aid(12);
	CHECK(p_article != NULL && p_article->tid == 0 && p_article->visible == 0,
		  "reply to missing topic is detached and hidden");
	p_article = article_block_find_by_aid(13);
	CHECK(p_article != NULL && p_article->tid == 10 && p_article->visible == 0, "hidden reply keeps its TID");
	p_article = article_block_find_by_aid(15);
	CHECK(p_article != NULL && p_article->tid == 14 && p_article->visible == 1, "reply in S2 keeps its topic");
	p_article = article_block_find_by_aid(17);
	CHECK(p_article != NULL && p_article->tid == 0 && p_article->visible == 0,
		  "reply to hidden topic is detached and hidden");
	CHECK(strcmp(cache_last_ip, "1.2.3.*") == 0, "cache receives the masked submitting IP");

	// limit and start_aid
	cleanup_pools();
	setup_pools();
	CHECK(load_section_config_from_db(0) == 0, "sections reload");
	CHECK(append_articles_from_db(11, 0, 2, &append_count) == APPEND_ARTICLES_RETRY && append_count == 2,
		  "start_aid and limit bound the batch");
	CHECK(article_block_find_by_aid(10) == NULL && article_block_find_by_aid(11) != NULL &&
			  article_block_find_by_aid(12) != NULL,
		  "only the selected range is appended");

	// global lock path
	cleanup_pools();
	setup_pools();
	CHECK(load_section_config_from_db(0) == 0, "sections reload for global lock");
	CHECK(append_articles_from_db(10, 1, 100, &append_count) == 0 && append_count == 8,
		  "global lock append succeeds");

	// shutdown and cache failure paths
	cleanup_pools();
	setup_pools();
	CHECK(load_section_config_from_db(0) == 0, "sections reload for shutdown");
	SYS_server_exit = 1;
	CHECK(append_articles_from_db(10, 0, 100, &append_count) == 0 && append_count == 0 &&
			  article_block_find_by_aid(10) == NULL,
		  "shutdown stops before appending");
	SYS_server_exit = 0;

	cleanup_pools();
	setup_pools();
	CHECK(load_section_config_from_db(0) == 0, "sections reload for cache failure");
	cache_fail_aid = 11;
	CHECK(append_articles_from_db(10, 0, 100, &append_count) == -4,
		  "cache generation failure returns -4");
	CHECK(article_block_find_by_aid(10) != NULL && article_block_find_by_aid(11) != NULL &&
			  article_block_find_by_aid(12) == NULL,
		  "failure stops right after the failing article");
	cache_fail_aid = 0;

	CHECK(run_sql(db, "DROP TEMPORARY TABLE bbs_content") == 0, "drop bbs_content");
	CHECK(append_articles_from_db(10, 0, 100, &append_count) == -2,
		  "article query failure returns -2");
	reset_db(db);
	CHECK(load_section_config_from_db(0) == 0, "sections reload for unknown section");
	CHECK(run_sql(db, "INSERT INTO bbs (AID, TID, SID, CID, UID) VALUES (99, 0, 99, 99, 1)") == 0 &&
			  run_sql(db, "INSERT INTO bbs_content (CID, content) VALUES (99, 'unknown')") == 0,
		  "seed unknown-section article");
	CHECK(append_articles_from_db(99, 0, 10, &append_count) == ERR_UNKNOWN_SECTION,
		  "unknown section returns ERR_UNKNOWN_SECTION");
	test_db = NULL;
	CHECK(append_articles_from_db(99, 0, 10, &append_count) == -1,
		  "append without connection returns -1");
	test_db = db;

	printf("Testing #3: set_last_article_op_log_from_db ...\n");
	section_list_set_last_article_op_log_mid(5);
	CHECK(set_last_article_op_log_from_db() == 5, "empty op log keeps the watermark");
	CHECK(run_sql(db, "INSERT INTO bbs_article_op (MID, AID, type) VALUES (7, 10, 'D'), (12, 10, 'S')") == 0,
		  "seed op rows");
	CHECK(set_last_article_op_log_from_db() == 12, "watermark follows the max MID");
	CHECK(section_list_last_article_op_log_mid() == 12, "watermark is stored in the pool");
	test_db = NULL;
	CHECK(set_last_article_op_log_from_db() == -1, "missing connection returns -1");
	test_db = db;
	CHECK(run_sql(db, "DROP TEMPORARY TABLE bbs_article_op") == 0, "drop op table");
	CHECK(set_last_article_op_log_from_db() == -2, "op query failure returns -2");

	printf("Testing #4: apply_article_op_log_from_db ...\n");
	cleanup_pools();
	setup_pools();
	reset_db(db);
	CHECK(load_section_config_from_db(0) == 0, "sections load for op log");
	append_bbs(20, 0, 1, 20, 1, 1, 0, "root20");
	append_bbs(21, 0, 2, 21, 1, 1, 0, "root21");
	append_bbs(22, 20, 1, 22, 2, 1, 0, "reply22");
	append_bbs(23, 0, 1, 23, 1, 1, 0, "root23");
	append_bbs(24, 0, 1, 24, 1, 1, 0, "move24");
	CHECK(append_articles_from_db(20, 0, 100, &append_count) == 0 && append_count == 5,
		  "articles load for op log");
	section_list_set_last_article_op_log_mid(0);
	CHECK(run_sql(db, "INSERT INTO bbs_article_op (MID, AID, type) VALUES "
					  "(1, 20, 'A'), (2, 20, 'D'), (3, 22, 'X'), (4, 20, 'S'), "
					  "(5, 23, 'L'), (6, 23, 'U'), (7, 23, 'E'), (8, 23, 'O'), "
					  "(9, 23, 'Z'), (10, 23, 'F'), (11, 23, 'V'), (12, 21, 'M'), "
					  "(13, 24, 'T'), (14, 23, '?')") == 0,
		  "seed operation rows");
	CHECK(run_sql(db, "UPDATE bbs SET CID = 211 WHERE AID = 21") == 0 &&
			  run_sql(db, "INSERT INTO bbs_content (CID, content) VALUES (211, 'modified 21')") == 0,
		  "seed modify content");
	CHECK(run_sql(db, "UPDATE bbs SET SID = 2 WHERE AID = 24") == 0, "point move target at S2");

	cache_calls = 0;
	CHECK(apply_article_op_log_from_db(100) == 13, "thirteen non-A operations are applied");
	CHECK(section_list_last_article_op_log_mid() == 14, "watermark advances to the last op");
	p_article = article_block_find_by_aid(20);
	CHECK(p_article != NULL && p_article->visible == 1, "later S restores visibility");
	p_article = article_block_find_by_aid(22);
	CHECK(p_article != NULL && p_article->visible == 0, "X hides the article");
	p_article = article_block_find_by_aid(23);
	CHECK(p_article != NULL && p_article->lock == 0 && p_article->excerption == 0 &&
			  p_article->transship == 1 && p_article->ontop == 0,
		  "lock, excerption, transship and ontop flags follow the log");
	p_article = article_block_find_by_aid(21);
	CHECK(p_article != NULL && p_article->cid == 211 && p_article->excerption == 0,
		  "M updates the content id and clears excerption");
	CHECK(cache_calls >= 1 && strcmp(cache_last_content, "modified 21") == 0,
		  "M regenerates the cache with the new content");
	p_article = article_block_find_by_aid(24);
	CHECK(p_article != NULL && p_article->sid == 2, "T moves the article to the destination section");

	// limit and shutdown
	section_list_set_last_article_op_log_mid(0);
	CHECK(apply_article_op_log_from_db(2) == 2 && section_list_last_article_op_log_mid() == 3,
		  "op_count_limit bounds the pass");
	section_list_set_last_article_op_log_mid(0);
	SYS_server_exit = 1;
	CHECK(apply_article_op_log_from_db(100) == 0 && section_list_last_article_op_log_mid() == 0,
		  "shutdown applies no operations");
	SYS_server_exit = 0;

	// Missing article in pool
	section_list_set_last_article_op_log_mid(0);
	CHECK(run_sql(db, "INSERT INTO bbs_article_op (MID, AID, type) VALUES (20, 999, 'D')") == 0, "seed missing article op");
	CHECK(apply_article_op_log_from_db(100) == -2 && section_list_last_article_op_log_mid() == 14,
		  "missing article stops the pass without advancing the watermark");

	// Missing bbs row for M and T, unknown destination section
	CHECK(run_sql(db, "DELETE FROM bbs_article_op WHERE MID = 20") == 0, "remove missing article op");
	section_list_set_last_article_op_log_mid(14);
	CHECK(run_sql(db, "DELETE FROM bbs WHERE AID = 21") == 0 &&
			  run_sql(db, "INSERT INTO bbs_article_op (MID, AID, type) VALUES (21, 21, 'M')") == 0,
		  "seed M without bbs row");
	CHECK(apply_article_op_log_from_db(100) == -4 && section_list_last_article_op_log_mid() == 14,
		  "M without a bbs row returns -4");

	CHECK(run_sql(db, "DELETE FROM bbs_article_op WHERE MID = 21") == 0, "remove M op");
	section_list_set_last_article_op_log_mid(14);
	CHECK(run_sql(db, "UPDATE bbs SET SID = 99 WHERE AID = 24") == 0 &&
			  run_sql(db, "INSERT INTO bbs_article_op (MID, AID, type) VALUES (22, 24, 'T')") == 0,
		  "seed T for unknown destination section");
	CHECK(apply_article_op_log_from_db(100) == ERR_UNKNOWN_SECTION, "T to unknown section returns ERR_UNKNOWN_SECTION");

	CHECK(run_sql(db, "DELETE FROM bbs_article_op WHERE MID = 22") == 0, "remove T op");
	section_list_set_last_article_op_log_mid(14);
	CHECK(run_sql(db, "INSERT INTO bbs_article_op (MID, AID, type) VALUES (22, 21, 'T')") == 0,
		  "seed T without bbs row");
	CHECK(apply_article_op_log_from_db(100) == -4, "T without a bbs row returns -4");

	CHECK(run_sql(db, "DELETE FROM bbs_article_op WHERE MID = 22") == 0, "remove T op for C test");
	section_list_set_last_article_op_log_mid(14);
	CHECK(run_sql(db, "UPDATE bbs SET attachment_count = 2 WHERE AID = 23") == 0 &&
			  run_sql(db, "INSERT INTO upload_file (AID, ref_AID, size, filename, `check`, deny, deleted) VALUES "
						  "(201, 23, 5, 'c.txt', 1, 0, 0), (202, 23, 6, 'p.txt', 0, 0, 0)") == 0 &&
			  run_sql(db, "INSERT INTO bbs_article_op (MID, AID, type) VALUES (22, 23, 'C')") == 0,
		  "seed C operation");
	CHECK(apply_article_op_log_from_db(100) == 1 && section_list_last_article_op_log_mid() == 22,
		  "C operation advances the watermark");
	p_article = article_block_find_by_aid(23);
	CHECK(p_article != NULL && p_article->attachment_count == 1, "C sets attachment count from approved upload rows");
	CHECK(meta_update_last_aid == 23 && meta_update_last_count == 1 &&
			  strcmp(meta_update_first_filename, "c.txt") == 0,
		  "C writes only approved attachments into meta");

	CHECK(run_sql(db, "DELETE FROM bbs_article_op WHERE MID = 22") == 0 &&
			  run_sql(db, "UPDATE bbs SET attachment_count = 0 WHERE AID = 23") == 0 &&
			  run_sql(db, "UPDATE upload_file SET deleted = 1 WHERE ref_AID = 23") == 0 &&
			  run_sql(db, "INSERT INTO bbs_article_op (MID, AID, type) VALUES (22, 23, 'C')") == 0,
		  "seed C operation clearing attachments");
	section_list_set_last_article_op_log_mid(14);
	CHECK(apply_article_op_log_from_db(100) == 1 && section_list_last_article_op_log_mid() == 22,
		  "C clear operation advances the watermark");
	p_article = article_block_find_by_aid(23);
	CHECK(p_article != NULL && p_article->attachment_count == 0 && meta_update_last_count == 0 &&
			  meta_update_first_filename[0] == '\0',
		  "C clears attachments from meta");

	CHECK(run_sql(db, "DELETE FROM bbs_article_op WHERE MID = 22") == 0, "remove C op");
	section_list_set_last_article_op_log_mid(14);
	CHECK(run_sql(db, "INSERT INTO bbs_article_op (MID, AID, type) VALUES (22, 21, 'T')") == 0,
		  "seed T without bbs row again");
	CHECK(apply_article_op_log_from_db(100) == -4, "T without a bbs row still returns -4");

	section_list_set_last_article_op_log_mid(14);
	test_db = NULL;
	CHECK(apply_article_op_log_from_db(100) == -1, "op apply without connection returns -1");
	test_db = db;

	CHECK(run_sql(db, "DROP TEMPORARY TABLE bbs_article_op") == 0, "drop op table for apply");
	CHECK(apply_article_op_log_from_db(100) == -2, "op query failure returns -2");

	cleanup_pools();
	CHECK(apply_article_op_log_from_db(100) == -1, "detached pool returns -1");

	cleanup_pools();
	mysql_close(db);

	printf("section_list_loader_db: %d of %d checks passed\n", check_count - failed_count, check_count);

	log_end();
	unlink("~test_section_list_loader_db.log");
	unlink("~test_section_list_loader_db_error.log");

	return (failed_count == 0 ? 0 : 1);
}
