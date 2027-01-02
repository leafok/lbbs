/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * test_mail_unread_db
 *   - DB-tier tester for the loader-built unread mail shared map
 *
 * Copyright (C) 2004-2005, 2025-2027  Ling YE <leaflet@leafok.com>
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "log.h"
#include "mail_unread.h"
#include <mysql.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static const char MAIL_UNREAD_SHM_FILE[] = "~test_mail_unread_db_shm.dat";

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

static int run_sql(MYSQL *db, const char *sql)
{
	if (mysql_query(db, sql) != 0)
	{
		printf("SQL error: %s\n  [%s]\n", mysql_error(db), sql);
		return -1;
	}
	return 0;
}

static int create_table(MYSQL *db)
{
	return run_sql(db, "DROP TEMPORARY TABLE IF EXISTS bbs_msg") == 0 &&
		   run_sql(db,
				   "CREATE TEMPORARY TABLE bbs_msg ("
				   " MID int NOT NULL AUTO_INCREMENT PRIMARY KEY, "
				   " type enum('private','reply','sysop','mention','like') NOT NULL, "
				   " fromUID mediumint NOT NULL DEFAULT 0, toUID mediumint NOT NULL DEFAULT 0, "
				   " subject varchar(80) NOT NULL DEFAULT '', content longtext, "
				   " send_dt datetime NOT NULL DEFAULT CURRENT_TIMESTAMP, send_ip varchar(20) NOT NULL DEFAULT '', "
				   " new tinyint UNSIGNED NOT NULL DEFAULT 1, deleted tinyint UNSIGNED NOT NULL DEFAULT 0, "
				   " s_deleted tinyint UNSIGNED NOT NULL DEFAULT 0"
				   ") ENGINE=InnoDB DEFAULT CHARSET=utf8mb4") == 0;
}

static int check_mids(int32_t uid, int32_t mid_private, int32_t mid_reply, int32_t mid_sysop, int expect_found,
					  const char *what)
{
	MAIL_UNREAD_MIDS mids;
	int32_t slot;
	int ret;

	memset(&mids, 0, sizeof(mids));
	ret = mail_unread_find_slot(uid, &slot);
	if (ret == 1)
	{
		ret = mail_unread_read_slot(slot, &mids);
	}
	check_count++;
	if (ret != expect_found ||
		(expect_found && (mids.mid_private != mid_private || mids.mid_reply != mid_reply ||
						  mids.mid_sysop != mid_sysop)))
	{
		failed_count++;
		printf("FAIL: %s (uid=%d ret=%d mids=%d/%d/%d)\n", what, uid, ret,
			   mids.mid_private, mids.mid_reply, mids.mid_sysop);
		return -1;
	}

	return 0;
}

int main(int argc, char *argv[])
{
	const char *host = getenv("LBBS_TEST_DB_HOST");
	const char *user = getenv("LBBS_TEST_DB_USER");
	const char *password = getenv("LBBS_TEST_DB_PASSWORD");
	const char *database = getenv("LBBS_TEST_DB_DATABASE");
	MYSQL *db;
	MAIL_UNREAD_MIDS mids;
	int32_t watermark = 0;
	int32_t slot;
	int32_t slot1;
	int32_t slot_100 = -1;
	int32_t slot_300 = -1;
	uint32_t generation = 0;

	(void)argc;
	(void)argv;

	if (host == NULL || user == NULL || password == NULL || database == NULL)
	{
		printf("SKIP: set LBBS_TEST_DB_HOST/USER/PASSWORD/DATABASE to run the DB tier\n");
		return 0;
	}

	if (log_begin("~test_mail_unread_db.log", "~test_mail_unread_db_error.log") < 0)
	{
		printf("log_begin() failed\n");
		return -1;
	}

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

	printf("Testing #1: pool setup and argument validation ...\n");
	CHECK(mail_unread_pool_init(NULL) < 0, "NULL pool filename is refused");
	CHECK(mail_unread_pool_init(MAIL_UNREAD_SHM_FILE) == 0, "pool initializes");
	CHECK(mail_unread_pool_init(MAIL_UNREAD_SHM_FILE) < 0, "double pool initialization is refused");
	CHECK(mail_unread_read_slot(0, NULL) < 0, "NULL mids pointer is refused");
	CHECK(mail_unread_find_slot(0, &slot) == 0, "uid 0 has no entry");
	CHECK(mail_unread_find_slot(1, &slot) == 0, "empty map has no entry");
	CHECK(mail_unread_find_slot(1, NULL) < 0, "NULL slot pointer is refused");
	CHECK(mail_unread_find_slot(1, &slot) == 0, "empty index has no slot");
	CHECK(mail_unread_read_slot(0, &mids) == 0, "empty slot table rejects slot 0");
	CHECK(mail_unread_get_generation(NULL) < 0, "NULL generation pointer is refused");
	CHECK(mail_unread_get_generation(&generation) == 0 && generation == 0, "initial generation is 0");
	CHECK(mail_unread_load_all(NULL, &watermark) < 0, "load_all rejects NULL db");
	CHECK(mail_unread_load_all(db, NULL) < 0, "load_all rejects NULL watermark");
	CHECK(mail_unread_load_incremental(NULL, &watermark) < 0, "incremental rejects NULL db");
	CHECK(mail_unread_load_incremental(db, NULL) < 0, "incremental rejects NULL watermark");

	printf("Testing #2: full unread snapshot ...\n");
	CHECK(create_table(db), "create temporary bbs_msg");
	CHECK(run_sql(db, "INSERT INTO bbs_msg(MID, type, fromUID, toUID, new, deleted) VALUES "
					  "(1, 'private', 2, 1, 1, 0), (2, 'private', 2, 1, 1, 0), "
					  "(3, 'sysop', 1, 1, 1, 0), (4, 'reply', 1, 1, 1, 0), "
					  "(5, 'reply', 1, 1, 0, 0), (6, 'private', 2, 1, 1, 1), "
					  "(7, 'private', 2, 2, 1, 0), (8, 'mention', 1, 1, 1, 0), "
					  "(9, 'like', 1, 2, 1, 0), (10, 'private', 1, 0, 1, 0)") == 0,
		  "seed unread mail rows");
	CHECK(mail_unread_load_all(db, &watermark) == 0, "full snapshot loads");
	CHECK(watermark == 10, "full snapshot seeds the watermark to the highest MID");
	CHECK(mail_unread_get_generation(&generation) == 0 && generation == 1, "full snapshot bumps generation");
	CHECK(mail_unread_find_slot(1, &slot1) == 1, "full snapshot builds the sorted uid index");
	CHECK(mail_unread_read_slot(slot1, &mids) == 1 && mids.mid_private == 2 && mids.mid_reply == 4 && mids.mid_sysop == 3,
		  "slot read returns uid 1 max unread MIDs");
	check_mids(1, 2, 4, 3, 1, "uid 1 gets max unread MIDs per type");
	check_mids(2, 7, 0, 0, 1, "uid 2 ignores read/like rows");
	check_mids(3, 0, 0, 0, 0, "unseen uid is absent");

	printf("Testing #3: incremental watermark updates ...\n");
	CHECK(run_sql(db, "INSERT INTO bbs_msg(MID, type, fromUID, toUID, new, deleted) VALUES "
					  "(11, 'private', 2, 1, 1, 0), (12, 'reply', 1, 1, 0, 0), "
					  "(13, 'sysop', 1, 2, 1, 1), (14, 'reply', 1, 2, 1, 0), "
					  "(15, 'mention', 1, 1, 1, 0), (16, 'private', 2, 3, 1, 0)") == 0,
		  "seed incremental rows");
	CHECK(mail_unread_load_incremental(db, &watermark) == 0, "incremental load succeeds");
	CHECK(watermark == 16, "incremental load advances the watermark");
	check_mids(1, 11, 4, 3, 1, "uid 1 private max advances; read reply does not");
	check_mids(2, 7, 14, 0, 1, "uid 2 reply advances; deleted sysop is ignored");
	check_mids(3, 16, 0, 0, 1, "new uid is inserted");
	CHECK(mail_unread_load_incremental(db, &watermark) == 0 && watermark == 16,
		  "incremental load with no new rows keeps the watermark");
	CHECK(run_sql(db, "INSERT INTO bbs_msg(MID, type, fromUID, toUID, new, deleted) VALUES "
					  "(17, 'sysop', 1, 1, 1, 0), (18, 'private', 2, 1, 0, 0)") == 0,
		  "seed sysop and read-only rows");
	CHECK(mail_unread_load_incremental(db, &watermark) == 0 && watermark == 18,
		  "watermark advances over read rows");
	check_mids(1, 11, 4, 17, 1, "sysop max advances while read private stays below max");

	printf("Testing #4: snapshot reset and reload ...\n");
	CHECK(mail_unread_get_generation(&generation) == 0 && generation == 1, "generation before reload");
	CHECK(run_sql(db, "UPDATE bbs_msg SET new = 0 WHERE toUID = 1 AND type = 'private'") == 0 &&
			  run_sql(db, "UPDATE bbs_msg SET deleted = 1 WHERE toUID = 2") == 0 &&
			  run_sql(db, "INSERT INTO bbs_msg(MID, type, fromUID, toUID, new, deleted) "
						  "VALUES (19, 'reply', 1, 1, 1, 0)") == 0,
		  "mark rows read/deleted and add one reply");
	CHECK(mail_unread_load_all(db, &watermark) == 0 && watermark == 19, "full snapshot reloads");
	CHECK(mail_unread_get_generation(&generation) == 0 && generation == 2, "reload bumps generation");
	check_mids(1, 0, 19, 17, 1, "reloaded uid 1 reflects only current unread rows");
	check_mids(2, 0, 0, 0, 0, "reloaded map drops users with no unread rows");
	check_mids(3, 16, 0, 0, 1, "reloaded map keeps other unread users");

	printf("Testing #5: sorted uid insertion keeps cached slots ...\n");
	CHECK(run_sql(db, "DROP TEMPORARY TABLE bbs_msg") == 0 && create_table(db), "recreate empty bbs_msg");
	CHECK(run_sql(db, "INSERT INTO bbs_msg(MID, type, fromUID, toUID, new, deleted) VALUES "
					  "(1, 'private', 2, 100, 1, 0), (2, 'reply', 1, 300, 1, 0)") == 0,
		  "seed two users");
	watermark = 0;
	CHECK(mail_unread_load_all(db, &watermark) == 0 && watermark == 2, "load two users");
	CHECK(mail_unread_find_slot(100, &slot_100) == 1, "uid 100 gets an index entry");
	CHECK(mail_unread_find_slot(300, &slot_300) == 1, "uid 300 gets an index entry");
	CHECK(mail_unread_find_slot(200, &slot) == 0, "uid 200 is absent before insertion");
	CHECK(run_sql(db, "INSERT INTO bbs_msg(MID, type, fromUID, toUID, new, deleted) VALUES "
					  "(3, 'private', 2, 200, 1, 0), (4, 'reply', 1, 50, 1, 0)") == 0,
		  "seed new uids around the existing range");
	CHECK(mail_unread_load_incremental(db, &watermark) == 0 && watermark == 4,
		  "incremental load inserts new uids into the sorted index");
	CHECK(mail_unread_find_slot(50, &slot) == 1 && slot != slot_100 && slot != slot_300,
		  "uid 50 gets a new slot");
	CHECK(mail_unread_find_slot(200, &slot) == 1 && slot != slot_100 && slot != slot_300,
		  "uid 200 gets a new slot");
	CHECK(mail_unread_read_slot(slot_100, &mids) == 1 && mids.mid_private == 1 && mids.mid_reply == 0 && mids.mid_sysop == 0,
		  "cached slot for uid 100 stays valid after index insertion");
	CHECK(mail_unread_read_slot(slot_300, &mids) == 1 && mids.mid_private == 0 && mids.mid_reply == 2 && mids.mid_sysop == 0,
		  "cached slot for uid 300 stays valid after index insertion");

	printf("Testing #6: read-only view, query failure and cleanup ...\n");
	CHECK(set_mail_unread_pool_shm_readonly() == 0, "pool can be made read-only");
	check_mids(100, 1, 0, 0, 1, "lookup still works after read-only mprotect");
	CHECK(mail_unread_find_slot(200, &slot) == 1 && mail_unread_read_slot(slot, &mids) == 1 && mids.mid_private == 3,
		  "slot lookup and read still work after read-only mprotect");
	CHECK(run_sql(db, "DROP TEMPORARY TABLE bbs_msg") == 0, "drop bbs_msg");
	CHECK(mail_unread_load_incremental(db, &watermark) < 0, "incremental query failure is reported");
	mail_unread_pool_cleanup();
	CHECK(mail_unread_find_slot(3, &slot) < 0, "lookup fails after pool cleanup");
	CHECK(detach_mail_unread_pool_shm() == 0, "detach is safe without an attached pool");

	mysql_close(db);
	printf("mail_unread_db: %d of %d checks passed\n", check_count - failed_count, check_count);

	log_end();
	unlink("~test_mail_unread_db.log");
	unlink("~test_mail_unread_db_error.log");

	return (failed_count == 0 ? 0 : 1);
}
