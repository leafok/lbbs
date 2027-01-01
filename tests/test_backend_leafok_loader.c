/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * test_backend_leafok_loader
 *   - tester for leafok loader passes and wrappers
 *
 * Copyright (C) 2004-2005, 2025-2027  Ling YE <leaflet@leafok.com>
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "backend.h"
#include "backend_leafok_loader.h"
#include "article_cache.h"
#include "bbs.h"
#include "common.h"
#include "database.h"
#include "ip_mask.h"
#include "log.h"
#include "mail_unread.h"
#include "menu.h"
#include "section_list.h"
#include "section_list_loader.h"
#include "text_meta.h"
#include "user_list.h"
#include "user_priv.h"
#include <mysql.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "fake_mysql.h"

#define mysql_query fake_mysql_query
#define mysql_store_result fake_mysql_store_result
#define mysql_use_result fake_mysql_use_result
#define mysql_fetch_row fake_mysql_fetch_row
#define mysql_free_result fake_mysql_free_result
#define mysql_close fake_mysql_close
#define mysql_error fake_mysql_error
#define mysql_insert_id fake_mysql_insert_id

#include <backend_leafok_loader.c>

char VAR_ARTICLE_CACHE_DIR[] = "~cache";
char VAR_GEN_EX_MENU_DIR[] = "~genex";
const int BBS_user_list_load_interval = 60;
const int BBS_user_online_list_load_interval = 5;
volatile int SYS_server_exit = 0;

static int check_count = 0;
static int failed_count = 0;
static int log_count = 0;
static int db_open_calls = 0;
static int db_open_null = 0;

static int ip_mask_calls = 0;
static int ip_mask_last_level = -1;
static char ip_mask_last_mask = '\0';

static SECTION_LIST test_sections[4];
static int test_section_present[4];
static int section_find_calls = 0;
static int section_create_calls = 0;
static int section_create_fail = 0;
static char section_create_last_sname[64];
static char section_create_last_stitle[64];
static char section_create_last_master[128];
static int section_update_calls = 0;
static int section_update_rc = 0;
static char section_update_last_sname[64];
static char section_update_last_stitle[64];
static char section_update_last_master[128];
static int lock_sids[32];
static int lock_calls = 0;
static int lock_fail_sid = -999;
static int lock_fail_rc = -7;
static int unlock_sids[32];
static int unlock_calls = 0;
static int unlock_fail_sid = -999;
static int unlock_fail_rc = -8;
static int global_lock_depth = 0;
static int order_rebuild_calls = 0;
static int order_rebuild_rc = 0;
static int order_rebuild_global_locked = 0;
static SECTION_CLASS test_classes[BBS_max_class];
static int test_class_count = 0;
static int sync_classes_calls = 0;
static int sync_classes_last_count = -1;
static int sync_classes_last_need_reorder = -1;
static int append_calls = 0;
static int append_rc = 0;
static int append_store_in_block = 0;
static int append_last_sid = 0;
static ARTICLE append_last_article;
static int set_visible_calls = 0;
static int set_visible_rc = 0;
static int set_visible_hist_aid[16];
static int set_visible_hist_value[16];
static int calc_page_calls = 0;
static int calc_page_rc = 0;
static int calc_page_hist_aid[16];
static int move_calls = 0;
static int move_rc = 0;
static int move_last_src_sid = 0;
static int move_last_dest_sid = 0;
static int move_last_aid = 0;
static int ontop_calls = 0;
static int ontop_rc = 0;
static int ontop_last_sid = 0;
static int ontop_last_aid = 0;
static int ontop_last_value = 0;
static int last_op_mid = 0;
static int set_op_mid_calls = 0;
static int set_op_mid_last = 0;

static ARTICLE block_articles[32];
static int block_present[32];
static int32_t block_last_aid_value = 0;
static int block_count_override = -1;

static int load_menu_calls = 0;
static int load_menu_rc = 0;
static int unload_menu_calls = 0;
static char load_menu_last_path[256];

static int cache_calls = 0;
static int cache_fail_aid = 0;
static int exit_on_cache_call = 0;
static int32_t cache_last_aid = 0;
static int32_t cache_last_cid = 0;
static int32_t cache_last_sid = 0;
static char cache_last_content[256];
static char cache_last_ip[64];
static int cache_hist_aid[32];
static int cache_hist_tid[32];
static int cache_hist_visible[32];

static int meta_update_calls = 0;
static int meta_update_fail_aid = 0;
static int32_t meta_update_last_aid = 0;
static int meta_update_last_count = 0;
static char meta_update_last_first[TEXT_META_FILENAME_MAX_LEN + 1];
static int meta_update_hist_aid[16];
static int meta_update_hist_count[16];
static char meta_update_hist_first[16][64];
static int meta_load_calls = 0;
static int meta_load_rc = -2;
static int meta_load_count = 0;
static char meta_load_first[TEXT_META_FILENAME_MAX_LEN + 1];
static int meta_load_last_aid = 0;
static int meta_load_last_cid = 0;

static int text_meta_init_calls = 0;
static int text_meta_add_calls = 0;
static int text_meta_add_fail_at = -1;

static int mail_all_calls = 0;
static int mail_inc_calls = 0;
static int mail_all_rc = 0;
static int mail_inc_rc = 0;
static int32_t mail_all_watermark = 77;
static int32_t mail_inc_watermark = 88;

static int user_reload_all_calls = 0;
static int user_reload_online_calls = 0;
static int user_reload_all_rc = 0;
static int user_reload_online_rc = 0;
static int user_reload_seq[8];
static int user_reload_seq_len = 0;
static int user_stat_calls = 0;
static int user_stat_rc = 0;

static void reset_state(void);

static void copy_text(char *dst, size_t dst_size, const char *src)
{
	size_t n = 0;

	if (dst == NULL || dst_size == 0)
	{
		return;
	}
	if (src != NULL)
	{
		while (n + 1 < dst_size && src[n] != '\0')
		{
			n++;
		}
		memcpy(dst, src, n);
	}
	dst[n] = '\0';
}

static void reset_state(void)
{
	fake_mysql_reset();

	log_count = 0;
	db_open_calls = 0;
	db_open_null = 0;
	ip_mask_calls = 0;
	ip_mask_last_level = -1;
	ip_mask_last_mask = '\0';

	memset(test_sections, 0, sizeof(test_sections));
	memset(test_section_present, 0, sizeof(test_section_present));
	section_find_calls = 0;
	section_create_calls = 0;
	section_create_fail = 0;
	section_create_last_sname[0] = '\0';
	section_create_last_stitle[0] = '\0';
	section_create_last_master[0] = '\0';
	section_update_calls = 0;
	section_update_rc = 0;
	section_update_last_sname[0] = '\0';
	section_update_last_stitle[0] = '\0';
	section_update_last_master[0] = '\0';
	memset(lock_sids, 0, sizeof(lock_sids));
	lock_calls = 0;
	lock_fail_sid = -999;
	lock_fail_rc = -7;
	memset(unlock_sids, 0, sizeof(unlock_sids));
	unlock_calls = 0;
	unlock_fail_sid = -999;
	unlock_fail_rc = -8;
	global_lock_depth = 0;
	order_rebuild_calls = 0;
	order_rebuild_rc = 0;
	order_rebuild_global_locked = 0;
	memset(test_classes, 0, sizeof(test_classes));
	test_class_count = 0;
	sync_classes_calls = 0;
	sync_classes_last_count = -1;
	sync_classes_last_need_reorder = -1;
	append_calls = 0;
	append_rc = 0;
	append_store_in_block = 0;
	append_last_sid = 0;
	memset(&append_last_article, 0, sizeof(append_last_article));
	set_visible_calls = 0;
	set_visible_rc = 0;
	memset(set_visible_hist_aid, 0, sizeof(set_visible_hist_aid));
	memset(set_visible_hist_value, 0, sizeof(set_visible_hist_value));
	calc_page_calls = 0;
	calc_page_rc = 0;
	memset(calc_page_hist_aid, 0, sizeof(calc_page_hist_aid));
	move_calls = 0;
	move_rc = 0;
	move_last_src_sid = 0;
	move_last_dest_sid = 0;
	move_last_aid = 0;
	ontop_calls = 0;
	ontop_rc = 0;
	ontop_last_sid = 0;
	ontop_last_aid = 0;
	ontop_last_value = 0;
	last_op_mid = 0;
	set_op_mid_calls = 0;
	set_op_mid_last = 0;

	memset(block_articles, 0, sizeof(block_articles));
	memset(block_present, 0, sizeof(block_present));
	block_last_aid_value = 0;
	block_count_override = -1;

	load_menu_calls = 0;
	load_menu_rc = 0;
	unload_menu_calls = 0;
	load_menu_last_path[0] = '\0';

	cache_calls = 0;
	cache_fail_aid = 0;
	exit_on_cache_call = 0;
	cache_last_aid = 0;
	cache_last_cid = 0;
	cache_last_sid = 0;
	cache_last_content[0] = '\0';
	cache_last_ip[0] = '\0';
	memset(cache_hist_aid, 0, sizeof(cache_hist_aid));
	memset(cache_hist_tid, 0, sizeof(cache_hist_tid));
	memset(cache_hist_visible, 0, sizeof(cache_hist_visible));

	meta_update_calls = 0;
	meta_update_fail_aid = 0;
	meta_update_last_aid = 0;
	meta_update_last_count = 0;
	meta_update_last_first[0] = '\0';
	memset(meta_update_hist_aid, 0, sizeof(meta_update_hist_aid));
	memset(meta_update_hist_count, 0, sizeof(meta_update_hist_count));
	memset(meta_update_hist_first, 0, sizeof(meta_update_hist_first));
	meta_load_calls = 0;
	meta_load_rc = -2;
	meta_load_count = 0;
	copy_text(meta_load_first, sizeof(meta_load_first), "loaded.txt");
	meta_load_last_aid = 0;
	meta_load_last_cid = 0;

	text_meta_init_calls = 0;
	text_meta_add_calls = 0;
	text_meta_add_fail_at = -1;

	mail_all_calls = 0;
	mail_inc_calls = 0;
	mail_all_rc = 0;
	mail_inc_rc = 0;
	mail_all_watermark = 77;
	mail_inc_watermark = 88;

	user_reload_all_calls = 0;
	user_reload_online_calls = 0;
	user_reload_all_rc = 0;
	user_reload_online_rc = 0;
	memset(user_reload_seq, 0, sizeof(user_reload_seq));
	user_reload_seq_len = 0;
	user_stat_calls = 0;
	user_stat_rc = 0;

	SYS_server_exit = 0;

	op_log_blocked_mid = 0;
	op_log_blocked_ticks = 0;
	mail_unread_loaded = 0;
	mail_unread_watermark = 0;
	tm_user_list_reload = time(NULL);
	tm_user_online_list_reload = tm_user_list_reload;
}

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

static void check_query_has(int index, const char *needle, const char *what)
{
	check_int(fake_mysql_query_contains(index, needle), 1, what);
}

static int section_row_ex_count = 0;

static void push_section_row_full(FAKE_MYSQL_RESULT *res, int sid, const char *sname,
								  const char *title, int cid, int read_level, int write_level,
								  int enable, const char *ex_tm, int section_sort, int class_sort)
{
	char sid_s[16], cid_s[16], read_s[16], write_s[16], en_s[16];
	char sort_s[16], class_sort_s[16], class_name[32], class_title[32], ex_count_s[16];

	snprintf(sid_s, sizeof(sid_s), "%d", sid);
	snprintf(cid_s, sizeof(cid_s), "%d", cid);
	snprintf(read_s, sizeof(read_s), "%d", read_level);
	snprintf(write_s, sizeof(write_s), "%d", write_level);
	snprintf(en_s, sizeof(en_s), "%d", enable);
	snprintf(sort_s, sizeof(sort_s), "%d", section_sort);
	snprintf(class_sort_s, sizeof(class_sort_s), "%d", class_sort);
	snprintf(class_name, sizeof(class_name), "class%d", cid);
	snprintf(class_title, sizeof(class_title), "Class %d", cid);
	snprintf(ex_count_s, sizeof(ex_count_s), "%d", section_row_ex_count);
	fake_mysql_result_row(res, sid_s, sname, title, cid_s, read_s, write_s, en_s, ex_tm,
						  sort_s, class_name, class_title, class_sort_s, ex_count_s);
}

static void push_section_row(FAKE_MYSQL_RESULT *res, int sid, const char *sname,
							 const char *title, int cid, int read_level, int write_level,
							 int enable, const char *ex_tm)
{
	push_section_row_full(res, sid, sname, title, cid, read_level, write_level, enable, ex_tm, sid, cid);
}

static void push_section_single(int sid, const char *sname, const char *title, int cid,
								int read_level, int write_level, int enable, const char *ex_tm)
{
	FAKE_MYSQL_RESULT *res = fake_mysql_push_result(13);

	push_section_row(res, sid, sname, title, cid, read_level, write_level, enable, ex_tm);
}

static void push_section_single_full(int sid, const char *sname, const char *title, int cid,
									 int read_level, int write_level, int enable, const char *ex_tm,
									 int section_sort, int class_sort)
{
	FAKE_MYSQL_RESULT *res = fake_mysql_push_result(13);

	push_section_row_full(res, sid, sname, title, cid, read_level, write_level, enable, ex_tm,
						  section_sort, class_sort);
}

static void push_master_row(FAKE_MYSQL_RESULT *res, int sid, const char *username)
{
	char sid_s[16];

	snprintf(sid_s, sizeof(sid_s), "%d", sid);
	fake_mysql_result_row(res, sid_s, username);
}

static void push_master_single(int sid, const char *username)
{
	FAKE_MYSQL_RESULT *res = fake_mysql_push_result(2);

	push_master_row(res, sid, username);
}

static void push_article_row(FAKE_MYSQL_RESULT *res, int aid, int tid, int sid, int cid, int visible,
							 int excerption, int ontop, int lock, int transship, int attach,
							 const char *title, const char *sub_ip, const char *content)
{
	char aid_s[16], tid_s[16], sid_s[16], cid_s[16], visible_s[16];
	char ex_s[16], ontop_s[16], lock_s[16], trans_s[16], attach_s[16];

	snprintf(aid_s, sizeof(aid_s), "%d", aid);
	snprintf(tid_s, sizeof(tid_s), "%d", tid);
	snprintf(sid_s, sizeof(sid_s), "%d", sid);
	snprintf(cid_s, sizeof(cid_s), "%d", cid);
	snprintf(visible_s, sizeof(visible_s), "%d", visible);
	snprintf(ex_s, sizeof(ex_s), "%d", excerption);
	snprintf(ontop_s, sizeof(ontop_s), "%d", ontop);
	snprintf(lock_s, sizeof(lock_s), "%d", lock);
	snprintf(trans_s, sizeof(trans_s), "%d", transship);
	snprintf(attach_s, sizeof(attach_s), "%d", attach);
	fake_mysql_result_row(res, aid_s, tid_s, sid_s, cid_s, "5", visible_s, ex_s, ontop_s,
						  lock_s, trans_s, attach_s, "user", "Nick", title,
						  "1700000000", sub_ip, content);
}

static void push_article(int aid, int tid, int sid, int cid, int visible,
						 int excerption, int ontop, int lock, int transship, int attach,
						 const char *title, const char *sub_ip, const char *content)
{
	FAKE_MYSQL_RESULT *res = fake_mysql_push_result(17);

	push_article_row(res, aid, tid, sid, cid, visible, excerption, ontop, lock, transship,
					 attach, title, sub_ip, content);
}

static void push_op_row(int mid, int aid, char type)
{
	FAKE_MYSQL_RESULT *res = fake_mysql_push_result(3);
	char mid_s[16], aid_s[16], type_s[2];

	snprintf(mid_s, sizeof(mid_s), "%d", mid);
	snprintf(aid_s, sizeof(aid_s), "%d", aid);
	type_s[0] = type;
	type_s[1] = '\0';
	fake_mysql_result_row(res, mid_s, aid_s, type_s);
}

static void push_m_row(const char *cid, const char *sub_ip, const char *content)
{
	FAKE_MYSQL_RESULT *res = fake_mysql_push_result(3);

	fake_mysql_result_row(res, cid, sub_ip, content);
}

static void push_t_row(const char *sid)
{
	FAKE_MYSQL_RESULT *res = fake_mysql_push_result(1);

	fake_mysql_result_row(res, sid);
}

static SECTION_LIST *section_add(int sid, int enable, time_t ex_menu_tm)
{
	SECTION_LIST *p = &test_sections[0];

	memset(p, 0, sizeof(*p));
	p->sid = sid;
	p->enable = (int8_t)enable;
	p->ex_menu_tm = ex_menu_tm;
	snprintf(p->sname, sizeof(p->sname), "S%d", sid);
	snprintf(p->stitle, sizeof(p->stitle), "Title %d", sid);
	test_section_present[0] = 1;
	return p;
}

static SECTION_LIST *section_add_slot(int slot, int sid, int enable, time_t ex_menu_tm)
{
	SECTION_LIST *p = &test_sections[slot];

	memset(p, 0, sizeof(*p));
	p->sid = sid;
	p->enable = (int8_t)enable;
	p->ex_menu_tm = ex_menu_tm;
	snprintf(p->sname, sizeof(p->sname), "S%d", sid);
	snprintf(p->stitle, sizeof(p->stitle), "Title %d", sid);
	test_section_present[slot] = 1;
	return p;
}

static ARTICLE *block_add_article(int aid)
{
	int i;

	for (i = 0; i < 32; i++)
	{
		if (block_present[i] && block_articles[i].aid == aid)
		{
			return &block_articles[i];
		}
	}
	for (i = 0; i < 32; i++)
	{
		if (!block_present[i])
		{
			memset(&block_articles[i], 0, sizeof(block_articles[i]));
			block_articles[i].aid = aid;
			block_articles[i].visible = 1;
			block_present[i] = 1;
			return &block_articles[i];
		}
	}
	return NULL;
}

static ARTICLE *add_article_flags(int aid, int sid, int visible, int excerption, int ontop,
								  int lock, int transship, int attach, int cid)
{
	ARTICLE *p = block_add_article(aid);

	if (p != NULL)
	{
		p->sid = sid;
		p->visible = (int8_t)visible;
		p->excerption = (int8_t)excerption;
		p->ontop = (int8_t)ontop;
		p->lock = (int8_t)lock;
		p->transship = (int8_t)transship;
		p->attachment_count = attach;
		p->cid = cid;
	}
	return p;
}

static void block_store_copy(const ARTICLE *src)
{
	ARTICLE *p = block_add_article(src->aid);

	if (p != NULL)
	{
		*p = *src;
	}
}

int log_printf(enum log_level_t log_level, const char *app_file, int app_line, const char *format, ...)
{
	(void)log_level;
	(void)app_file;
	(void)app_line;
	(void)format;
	log_count++;
	return 0;
}

MYSQL *db_open(void)
{
	db_open_calls++;
	return db_open_null ? NULL : &fake_mysql.db;
}

const char *ip_mask(char *s, int level, char mask)
{
	char *dot;

	ip_mask_calls++;
	ip_mask_last_level = level;
	ip_mask_last_mask = mask;
	dot = strrchr(s, '.');
	if (dot != NULL)
	{
		char *p = dot + 1;

		while (*p != '\0')
		{
			*p++ = mask;
		}
	}
	return s;
}

void text_meta_init(TEXT_META *meta)
{
	text_meta_init_calls++;
	memset(meta, 0, sizeof(*meta));
}

int text_meta_add_attachment(TEXT_META *meta, int32_t file_aid, long size, const char *filename)
{
	TEXT_META_ATTACHMENT *att;
	int idx = text_meta_add_calls++;

	if (text_meta_add_fail_at >= 0 && idx == text_meta_add_fail_at)
	{
		return -1;
	}
	if (meta == NULL || filename == NULL || meta->attachment_count >= TEXT_META_MAX_ATTACHMENTS)
	{
		return -1;
	}
	att = &meta->attachments[meta->attachment_count++];
	att->file_aid = file_aid;
	att->size = size;
	copy_text(att->filename, sizeof(att->filename), filename);
	return 0;
}

ARTICLE *article_block_find_by_aid(int32_t aid)
{
	int i;

	for (i = 0; i < 32; i++)
	{
		if (block_present[i] && block_articles[i].aid == aid)
		{
			return &block_articles[i];
		}
	}
	return NULL;
}

int32_t article_block_last_aid(void)
{
	return block_last_aid_value;
}

int article_block_article_count(void)
{
	int i;
	int count = 0;

	if (block_count_override >= 0)
	{
		return block_count_override;
	}
	for (i = 0; i < 32; i++)
	{
		if (block_present[i])
		{
			count++;
		}
	}
	return count;
}

SECTION_LIST *section_list_find_by_sid(int32_t sid)
{
	int i;

	section_find_calls++;
	for (i = 0; i < 4; i++)
	{
		if (test_section_present[i] && test_sections[i].sid == sid)
		{
			return &test_sections[i];
		}
	}
	return NULL;
}

SECTION_LIST *section_list_create(int32_t sid, const char *sname, const char *stitle, const char *master_list)
{
	int i;

	section_create_calls++;
	copy_text(section_create_last_sname, sizeof(section_create_last_sname), sname);
	copy_text(section_create_last_stitle, sizeof(section_create_last_stitle), stitle);
	copy_text(section_create_last_master, sizeof(section_create_last_master), master_list);
	if (section_create_fail)
	{
		return NULL;
	}
	for (i = 0; i < 4; i++)
	{
		if (!test_section_present[i])
		{
			memset(&test_sections[i], 0, sizeof(test_sections[i]));
			test_sections[i].sid = sid;
			copy_text(test_sections[i].sname, sizeof(test_sections[i].sname), sname);
			copy_text(test_sections[i].stitle, sizeof(test_sections[i].stitle), stitle);
			copy_text(test_sections[i].master_list, sizeof(test_sections[i].master_list), master_list);
			test_section_present[i] = 1;
			return &test_sections[i];
		}
	}
	return NULL;
}

int section_list_update(SECTION_LIST *p_section, const char *sname, const char *stitle, const char *master_list)
{
	section_update_calls++;
	copy_text(section_update_last_sname, sizeof(section_update_last_sname), sname);
	copy_text(section_update_last_stitle, sizeof(section_update_last_stitle), stitle);
	copy_text(section_update_last_master, sizeof(section_update_last_master), master_list);
	if (section_update_rc != 0)
	{
		return section_update_rc;
	}
	copy_text(p_section->sname, sizeof(p_section->sname), sname);
	copy_text(p_section->stitle, sizeof(p_section->stitle), stitle);
	copy_text(p_section->master_list, sizeof(p_section->master_list), master_list);
	return 0;
}

int section_list_rw_lock(SECTION_LIST *p_section)
{
	int sid = (p_section != NULL ? p_section->sid : 0);

	if (lock_calls < 32)
	{
		lock_sids[lock_calls++] = sid;
	}
	if (lock_fail_sid == sid)
	{
		return lock_fail_rc;
	}
	if (sid == 0)
	{
		global_lock_depth++;
	}
	return 0;
}

int section_list_rw_unlock(SECTION_LIST *p_section)
{
	int sid = (p_section != NULL ? p_section->sid : 0);

	if (unlock_calls < 32)
	{
		unlock_sids[unlock_calls++] = sid;
	}
	if (unlock_fail_sid == sid)
	{
		return unlock_fail_rc;
	}
	if (sid == 0 && global_lock_depth > 0)
	{
		global_lock_depth--;
	}
	return 0;
}

int section_list_rebuild_order(void)
{
	order_rebuild_calls++;
	order_rebuild_global_locked = (global_lock_depth > 0 ? 1 : 0);
	return order_rebuild_rc;
}

static SECTION_CLASS *test_find_class(int32_t cid)
{
	int i;

	for (i = 0; i < test_class_count; i++)
	{
		if (test_classes[i].cid == cid)
		{
			return &test_classes[i];
		}
	}
	return NULL;
}

int section_list_sync_classes(const SECTION_CLASS classes[], int class_count, int need_reorder)
{
	int classes_changed = 0;
	int lock_calls_before = lock_calls;
	int ret = 0;
	int lock_ret;
	int i;

	(void)lock_calls_before;
	sync_classes_calls++;
	sync_classes_last_count = class_count;
	sync_classes_last_need_reorder = need_reorder;

	if (class_count < 0 || (class_count > 0 && classes == NULL))
	{
		return -1;
	}
	if (class_count > BBS_max_class)
	{
		class_count = BBS_max_class;
	}

	if (class_count > 0 && !need_reorder)
	{
		for (i = 0; i < class_count; i++)
		{
			SECTION_CLASS *p_existing = test_find_class(classes[i].cid);

			if (p_existing == NULL ||
				p_existing->sort_order != classes[i].sort_order ||
				strcmp(p_existing->name, classes[i].name) != 0 ||
				strcmp(p_existing->title, classes[i].title) != 0)
			{
				classes_changed = 1;
				break;
			}
		}
	}
	else if (class_count > 0)
	{
		classes_changed = 1;
	}

	if (!classes_changed && !need_reorder)
	{
		return 0;
	}

	lock_ret = section_list_rw_lock(NULL);
	if (lock_ret < 0)
	{
		return lock_ret;
	}

	if (classes_changed)
	{
		for (i = 0; i < class_count; i++)
		{
			SECTION_CLASS *p_existing = test_find_class(classes[i].cid);

			if (p_existing == NULL)
			{
				if (test_class_count >= BBS_max_class)
				{
					ret = -1;
					break;
				}
				p_existing = &test_classes[test_class_count++];
				memset(p_existing, 0, sizeof(*p_existing));
				p_existing->cid = classes[i].cid;
				p_existing->sort_order = classes[i].sort_order;
			}
			else if (p_existing->sort_order != classes[i].sort_order)
			{
				p_existing->sort_order = classes[i].sort_order;
				need_reorder = 1;
			}
			copy_text(p_existing->name, sizeof(p_existing->name), classes[i].name);
			copy_text(p_existing->title, sizeof(p_existing->title), classes[i].title);
		}
	}

	if (need_reorder)
	{
		int rebuild_ret = section_list_rebuild_order();

		if (rebuild_ret < 0 && ret >= 0)
		{
			ret = rebuild_ret;
		}
	}

	if (section_list_rw_unlock(NULL) < 0 && ret >= 0)
	{
		ret = -8;
	}
	return ret;
}

int section_list_append_article(SECTION_LIST *p_section, const ARTICLE *p_article_src)
{
	append_calls++;
	append_last_sid = p_section->sid;
	append_last_article = *p_article_src;
	if (append_rc != 0)
	{
		return append_rc;
	}
	if (append_store_in_block)
	{
		block_store_copy(p_article_src);
	}
	return 0;
}

int section_list_set_article_visible(SECTION_LIST *p_section, int32_t aid, int8_t visible)
{
	ARTICLE *p_article;

	if (set_visible_calls < 16)
	{
		set_visible_hist_aid[set_visible_calls] = aid;
		set_visible_hist_value[set_visible_calls] = visible;
	}
	set_visible_calls++;
	if (set_visible_rc != 0)
	{
		return set_visible_rc;
	}
	p_article = article_block_find_by_aid(aid);
	if (p_article != NULL)
	{
		p_article->visible = visible;
	}
	(void)p_section;
	return 0;
}

int section_list_calculate_page(SECTION_LIST *p_section, int32_t start_aid)
{
	if (calc_page_calls < 16)
	{
		calc_page_hist_aid[calc_page_calls] = start_aid;
	}
	calc_page_calls++;
	(void)p_section;
	return calc_page_rc;
}

int section_list_move_topic(SECTION_LIST *p_section_src, SECTION_LIST *p_section_dest, int32_t aid)
{
	move_calls++;
	move_last_src_sid = (p_section_src != NULL ? p_section_src->sid : 0);
	move_last_dest_sid = (p_section_dest != NULL ? p_section_dest->sid : 0);
	move_last_aid = aid;
	if (move_rc != 0)
	{
		return move_rc;
	}
	{
		ARTICLE *p_article = article_block_find_by_aid(aid);

		if (p_article != NULL && p_section_dest != NULL)
		{
			p_article->sid = p_section_dest->sid;
		}
	}
	return 0;
}

int section_list_update_article_ontop(SECTION_LIST *p_section, ARTICLE *p_article)
{
	ontop_calls++;
	ontop_last_sid = (p_section != NULL ? p_section->sid : 0);
	ontop_last_aid = (p_article != NULL ? p_article->aid : 0);
	ontop_last_value = (p_article != NULL ? p_article->ontop : -1);
	return ontop_rc;
}

int section_list_last_article_op_log_mid(void)
{
	return last_op_mid;
}

void section_list_set_last_article_op_log_mid(int mid)
{
	set_op_mid_calls++;
	set_op_mid_last = mid;
	last_op_mid = mid;
}

int load_menu(MENU_SET *p_menu_set, const char *conf_file)
{
	(void)p_menu_set;
	load_menu_calls++;
	copy_text(load_menu_last_path, sizeof(load_menu_last_path), conf_file);
	return load_menu_rc;
}

int unload_menu(MENU_SET *p_menu_set)
{
	(void)p_menu_set;
	unload_menu_calls++;
	return 0;
}

int article_cache_generate_all(const char *cache_dir, const ARTICLE *p_article, const SECTION_LIST *p_section,
							   const char *content, const char *sub_ip)
{
	int idx = cache_calls;

	(void)cache_dir;
	cache_calls++;
	cache_last_aid = p_article->aid;
	cache_last_cid = p_article->cid;
	cache_last_sid = (p_section != NULL ? p_section->sid : 0);
	copy_text(cache_last_content, sizeof(cache_last_content), content != NULL ? content : "");
	copy_text(cache_last_ip, sizeof(cache_last_ip), sub_ip != NULL ? sub_ip : "");
	if (idx < 32)
	{
		cache_hist_aid[idx] = p_article->aid;
		cache_hist_tid[idx] = p_article->tid;
		cache_hist_visible[idx] = p_article->visible;
	}
	if (exit_on_cache_call > 0 && cache_calls == exit_on_cache_call)
	{
		SYS_server_exit = 1;
	}
	if (cache_fail_aid == p_article->aid)
	{
		return -1;
	}
	return 0;
}

void article_cache_cleanup(void)
{
}

int article_cache_load_meta(const char *cache_dir, const ARTICLE *p_article, TEXT_META *meta)
{
	int i;

	(void)cache_dir;
	meta_load_calls++;
	if (p_article != NULL)
	{
		meta_load_last_aid = p_article->aid;
		meta_load_last_cid = p_article->cid;
	}
	if (meta_load_rc != 0)
	{
		return meta_load_rc;
	}
	text_meta_init(meta);
	for (i = 0; i < meta_load_count && i < TEXT_META_MAX_ATTACHMENTS; i++)
	{
		meta->attachments[i].file_aid = 900 + i;
		meta->attachments[i].size = 10 + i;
		if (i == 0)
		{
			copy_text(meta->attachments[i].filename, sizeof(meta->attachments[i].filename), meta_load_first);
		}
		else
		{
			copy_text(meta->attachments[i].filename, sizeof(meta->attachments[i].filename), "loaded-more.txt");
		}
		meta->attachment_count++;
	}
	return 0;
}

int article_cache_update_meta_attachments(const char *cache_dir, const ARTICLE *p_article,
										  const TEXT_META_ATTACHMENT *attachments, int attachment_count)
{
	int idx = meta_update_calls;

	(void)cache_dir;
	meta_update_calls++;
	meta_update_last_aid = (p_article != NULL ? p_article->aid : 0);
	meta_update_last_count = attachment_count;
	if (attachment_count > 0 && attachments != NULL)
	{
		copy_text(meta_update_last_first, sizeof(meta_update_last_first), attachments[0].filename);
	}
	else
	{
		meta_update_last_first[0] = '\0';
	}
	if (idx < 16)
	{
		meta_update_hist_aid[idx] = meta_update_last_aid;
		meta_update_hist_count[idx] = attachment_count;
		copy_text(meta_update_hist_first[idx], sizeof(meta_update_hist_first[idx]),
				  attachment_count > 0 && attachments != NULL ? attachments[0].filename : "");
	}
	if (p_article != NULL && p_article->aid == meta_update_fail_aid)
	{
		return -1;
	}
	return 0;
}

int mail_unread_load_all(MYSQL *db, int32_t *p_watermark)
{
	(void)db;
	mail_all_calls++;
	if (mail_all_rc == 0 && p_watermark != NULL)
	{
		*p_watermark = mail_all_watermark;
	}
	return mail_all_rc;
}

int mail_unread_load_incremental(MYSQL *db, int32_t *p_watermark)
{
	(void)db;
	mail_inc_calls++;
	if (mail_inc_rc == 0 && p_watermark != NULL)
	{
		*p_watermark = mail_inc_watermark;
	}
	return mail_inc_rc;
}

int user_list_reload(void)
{
	user_reload_all_calls++;
	if (user_reload_seq_len < 8)
	{
		user_reload_seq[user_reload_seq_len++] = 0;
	}
	return user_reload_all_rc;
}

int user_online_list_reload(void)
{
	user_reload_online_calls++;
	if (user_reload_seq_len < 8)
	{
		user_reload_seq[user_reload_seq_len++] = 1;
	}
	return user_reload_online_rc;
}

int user_stat_update(void)
{
	user_stat_calls++;
	return user_stat_rc;
}

static void test_seed_class(int32_t cid, const char *name, const char *title, int32_t sort_order)
{
	SECTION_CLASS *p_class = &test_classes[test_class_count++];

	memset(p_class, 0, sizeof(*p_class));
	p_class->cid = cid;
	p_class->sort_order = sort_order;
	copy_text(p_class->name, sizeof(p_class->name), name);
	copy_text(p_class->title, sizeof(p_class->title), title);
}

static void test_load_section_config(void)
{
	SECTION_LIST *p;
	SECTION_LIST *p2;
	FAKE_MYSQL_RESULT *res;
	FAKE_MYSQL_RESULT *res2;

	printf("Testing #1: load_section_config_from_db ...\n");
	reset_state();
	db_open_null = 1;
	check_int(load_section_config_from_db(0), -1, "missing db returns -1");
	check_int(fake_mysql.close_count, 0, "missing db closes nothing");

	reset_state();
	fake_mysql_push_fail();
	check_int(load_section_config_from_db(0), -2, "section query failure returns -2");
	check_int(fake_mysql.close_count, 1, "section query failure closes db");

	reset_state();
	fake_mysql_push_null();
	check_int(load_section_config_from_db(0), -2, "section result NULL returns -2");
	check_int(fake_mysql.close_count, 1, "section result NULL closes db");

	reset_state();
	fake_mysql_push_empty();
	fake_mysql_push_fail();
	check_int(load_section_config_from_db(0), -3, "master query failure returns -3");
	check_query_has(0, "FROM section_config INNER JOIN section_class", "section query SQL");
	check_query_has(0, "section_config.sort_order, section_class.cname, section_class.title, section_class.sort_order",
					"section query class metadata columns");
	check_query_has(1, "ROW_NUMBER() OVER (PARTITION BY section_master.SID", "master query SQL");
	check_int(fake_mysql.close_count, 1, "master query failure closes db");

	reset_state();
	fake_mysql_push_empty();
	fake_mysql_push_null();
	check_int(load_section_config_from_db(0), -3, "master result NULL returns -3");
	check_int(fake_mysql.close_count, 1, "master result NULL closes db");

	reset_state();
	fake_mysql_push_empty();
	fake_mysql_push_empty();
	check_int(load_section_config_from_db(0), 0, "empty config succeeds");
	check_int(section_create_calls, 0, "empty config creates nothing");
	check_int(fake_mysql.close_count, 1, "empty config closes db");
	check_int(lock_calls, 0, "empty config takes no global lock");
	check_int(order_rebuild_calls, 0, "empty config skips order rebuild");

	reset_state();
	lock_fail_sid = 0;
	lock_fail_rc = -7;
	push_section_single(1, "s1", "Title", 1, 0, 0, 1, NULL);
	fake_mysql_push_empty();
	check_int(load_section_config_from_db(0), -7, "reorder global lock failure propagates");
	check_int(section_create_calls, 1, "section update still applied before reorder lock");
	check_int(lock_calls, 2, "section lock and failed global lock attempted");
	check_int(lock_sids[0], 1, "section lock precedes reorder global lock");
	check_int(lock_sids[1], 0, "reorder global lock attempted after section update");
	check_int(unlock_calls, 1, "failed global lock is not unlocked");
	check_int(order_rebuild_calls, 0, "failed global lock skips order rebuild");

	reset_state();
	push_section_single(1, "s1", "Title", 1, 0, 0, 1, NULL);
	fake_mysql_push_empty();
	order_rebuild_rc = -9;
	check_int(load_section_config_from_db(0), -9, "order rebuild failure propagates");
	check_int(order_rebuild_calls, 1, "order rebuild attempted");
	check_int(order_rebuild_global_locked, 1, "order rebuild failure runs under global lock");
	check_int(lock_sids[0], 1, "section lock precedes rebuild lock");
	check_int(lock_sids[1], 0, "rebuild global lock follows section unlock");
	check_int(unlock_calls, 2, "order rebuild failure releases section and global locks");

	reset_state();
	res = fake_mysql_push_result(12);
	push_section_row(res, 1, "s1", "Title One", 2, 1, 2, 1, "1000");
	push_section_row(res, 2, "s2", "Title Two", 3, 0, 0, 0, "2000");
	push_section_row(res, 3, "s3", "Title Three", 1, 0, 0, 0, NULL);
	res2 = fake_mysql_push_result(2);
	push_master_row(res2, 0, "ignored");
	push_master_row(res2, 1, "alice");
	push_master_row(res2, 1, "bob");
	push_master_row(res2, 1, "carol");
	push_master_row(res2, 2, "dave");
	check_int(load_section_config_from_db(0), 0, "section config create succeeds");
	check_int(section_create_calls, 3, "three sections created");
	check_int(lock_calls, 4, "three sections then reorder global lock");
	check_int(unlock_calls, 4, "three sections then global lock unlocked");
	check_int(lock_sids[0], 1, "section locks precede the reorder global lock");
	check_int(lock_sids[3], 0, "reorder global lock comes after section updates");
	check_int(unlock_sids[3], 0, "reorder global lock releases last");
	check_int(order_rebuild_calls, 1, "display order rebuilt on load");
	check_int(order_rebuild_global_locked, 1, "display order rebuilt under global lock");
	p = section_list_find_by_sid(1);
	check_int(p != NULL ? 1 : 0, 1, "section 1 exists");
	if (p != NULL)
	{
		check_str(p->sname, "s1", "section 1 sname");
		check_str(p->stitle, "Title One", "section 1 stitle");
		check_str(p->master_list, "alice bob carol ", "section 1 masters merged");
		check_int(p->class_id, 2, "section 1 class id");
		check_int(p->section_sort_order, 1, "section 1 sort order");
		{
			SECTION_CLASS *p_class = test_find_class(2);
			check_int(p_class != NULL ? 1 : 0, 1, "class 2 exists");
			if (p_class != NULL)
			{
				check_int(p_class->sort_order, 2, "class 2 sort order");
				check_str(p_class->name, "class2", "class 2 name");
				check_str(p_class->title, "Class 2", "class 2 title");
			}
		}
		check_int(p->read_user_level, 1, "section 1 read level");
		check_int(p->write_user_level, 2, "section 1 write level");
		check_int(p->enable, 1, "section 1 enabled");
	}
	p2 = section_list_find_by_sid(2);
	check_int(p2 != NULL ? 1 : 0, 1, "section 2 exists");
	if (p2 != NULL)
	{
		check_str(p2->master_list, "dave ", "section 2 master list");
		{
			SECTION_CLASS *p_class = test_find_class(3);
			check_int(p_class != NULL ? 1 : 0, 1, "class 3 exists");
			if (p_class != NULL)
			{
				check_int(p_class->sort_order, 3, "class 3 sort order");
				check_str(p_class->name, "class3", "class 3 name");
			}
		}
		check_int(p2->enable, 0, "section 2 disabled");
	}
	p = section_list_find_by_sid(3);
	check_int(p != NULL ? 1 : 0, 1, "section 3 exists");
	if (p != NULL)
	{
		check_int(p->enable, 0, "section 3 disabled");
	}

	reset_state();
	section_add(1, 1, 0);
	push_section_single(1, "s1new", "New Title", 4, 5, 6, 1, NULL);
	push_master_single(1, "newmaster");
	check_int(load_section_config_from_db(0), 0, "existing section update succeeds");
	check_int(section_create_calls, 0, "existing section not recreated");
	check_int(section_update_calls, 1, "existing section updated");
	check_str(section_update_last_sname, "s1new", "update sname");
	check_str(section_update_last_stitle, "New Title", "update stitle");
	check_str(section_update_last_master, "newmaster ", "update master list");
	p = section_list_find_by_sid(1);
	check_int(p != NULL ? 1 : 0, 1, "updated section found");
	if (p != NULL)
	{
		check_str(p->sname, "s1new", "section sname updated");
		check_str(p->stitle, "New Title", "section stitle updated");
		check_str(p->master_list, "newmaster ", "section master list updated");
		check_int(p->class_id, 4, "section class updated");
		check_int(p->section_sort_order, 1, "section sort order updated");
		{
			SECTION_CLASS *p_class = test_find_class(4);
			check_int(p_class != NULL ? 1 : 0, 1, "class 4 exists");
			if (p_class != NULL)
			{
				check_int(p_class->sort_order, 4, "class 4 sort order updated");
				check_str(p_class->name, "class4", "class 4 name updated");
				check_str(p_class->title, "Class 4", "class 4 title updated");
			}
		}
		check_int(p->read_user_level, 5, "section read level updated");
		check_int(p->write_user_level, 6, "section write level updated");
	}
	check_int(lock_calls, 2, "section lock then reorder global lock");
	check_int(unlock_calls, 2, "section unlock then reorder global unlock");
	check_int(lock_sids[0], 1, "section lock precedes reorder global lock");
	check_int(lock_sids[1], 0, "reorder global lock follows section update");
	check_int(order_rebuild_calls, 1, "display order rebuilt after sort key change");

	reset_state();
	section_add(1, 1, 0);
	test_sections[0].class_id = 4;
	test_sections[0].section_sort_order = 1;
	test_seed_class(4, "class4", "Class 4", 4);
	push_section_single(1, "s1renamed", "Renamed Title", 4, 0, 0, 1, NULL);
	fake_mysql_push_empty();
	check_int(load_section_config_from_db(0), 0, "non-sort metadata update succeeds");
	check_int(section_update_calls, 1, "non-sort metadata update still updates the section");
	check_int(lock_calls, 1, "non-sort metadata update locks only the section");
	check_int(unlock_calls, 1, "non-sort metadata update unlocks only the section");
	check_int(order_rebuild_calls, 0, "unchanged sort keys skip order rebuild");
	check_int(global_lock_depth, 0, "unchanged sort keys take no global lock");
	p = section_list_find_by_sid(1);
	if (p != NULL)
	{
		check_str(p->sname, "s1renamed", "non-sort metadata update applies sname");
		check_int(p->class_id, 4, "non-sort metadata update keeps class id");
	}

	reset_state();
	section_add(1, 1, 0);
	test_sections[0].class_id = 4;
	test_sections[0].section_sort_order = 1;
	test_seed_class(4, "class4", "Class 4", 4);
	push_section_single_full(1, "s1order", "Order Title", 4, 0, 0, 1, NULL, 2, 4);
	fake_mysql_push_empty();
	check_int(load_section_config_from_db(0), 0, "section sort order change succeeds");
	check_int(lock_calls, 2, "section sort change locks section then reorder global lock");
	check_int(unlock_calls, 2, "section sort change unlocks section and global lock");
	check_int(order_rebuild_calls, 1, "section sort order change rebuilds display order");
	check_int(order_rebuild_global_locked, 1, "section sort change rebuilds under global lock");
	p = section_list_find_by_sid(1);
	if (p != NULL)
	{
		check_int(p->section_sort_order, 2, "section sort order change is applied");
	}

	reset_state();
	section_add(1, 1, 0);
	test_sections[0].class_id = 4;
	test_sections[0].section_sort_order = 1;
	test_seed_class(4, "class4", "Class 4", 4);
	push_section_single_full(1, "s1classorder", "Class Order Title", 4, 0, 0, 1, NULL, 1, 5);
	fake_mysql_push_empty();
	check_int(load_section_config_from_db(0), 0, "class sort order change succeeds");
	check_int(lock_calls, 2, "class sort change locks section then reorder global lock");
	check_int(unlock_calls, 2, "class sort change unlocks section and global lock");
	check_int(order_rebuild_calls, 1, "class sort order change rebuilds display order");
	check_int(order_rebuild_global_locked, 1, "class sort change rebuilds under global lock");
	if (test_find_class(4) != NULL)
	{
		check_int(test_find_class(4)->sort_order, 5, "class sort order change is applied");
	}

	reset_state();
	section_add(1, 1, 0);
	section_update_rc = -9;
	push_section_single(1, "s1new", "New Title", 4, 5, 6, 1, NULL);
	fake_mysql_push_empty();
	check_int(load_section_config_from_db(0), -4, "section update failure returns -4");
	check_int(section_update_calls, 1, "update attempted");
	check_int(lock_calls, 2, "update failure locks section then sync global lock for the new class");
	check_int(unlock_calls, 2, "update failure unlocks section and sync global lock");
	check_int(order_rebuild_calls, 0, "update failure changes no sort key so order rebuild is skipped");
	check_int(fake_mysql.close_count, 1, "update failure closes db");

	reset_state();
	section_create_fail = 1;
	push_section_single(1, "s1", "Title", 1, 0, 0, 1, NULL);
	fake_mysql_push_empty();
	check_int(load_section_config_from_db(0), -4, "section create failure returns -4");
	check_int(section_create_calls, 1, "create attempted");
	check_int(lock_calls, 1, "create failure still syncs the collected class under the global lock");
	check_int(unlock_calls, 1, "create failure releases the sync global lock");
	check_int(order_rebuild_calls, 0, "create failure creates no order change");
	check_int(log_count > 0 ? 1 : 0, 1, "create failure logged");
	check_int(fake_mysql.close_count, 1, "create failure closes db");

	reset_state();
	lock_fail_sid = 1;
	push_section_single(1, "s1", "Title", 1, 0, 0, 1, NULL);
	fake_mysql_push_empty();
	check_int(load_section_config_from_db(0), -7, "create lock failure propagates");
	check_int(lock_calls, 2, "failed section lock then reorder global lock");
	check_int(unlock_calls, 1, "failed section lock leaves only global unlock");
	check_int(order_rebuild_calls, 1, "new section still rebuilds display order");
	check_int(fake_mysql.close_count, 1, "create lock failure closes db");

	reset_state();
	section_add(1, 1, 0);
	lock_fail_sid = 1;
	push_section_single(1, "s1", "Title", 1, 0, 0, 1, NULL);
	fake_mysql_push_empty();
	check_int(load_section_config_from_db(0), -7, "update lock failure propagates");
	check_int(section_update_calls, 0, "update skipped on lock failure");
	check_int(lock_calls, 2, "failed update lock still syncs the collected class under the global lock");
	check_int(unlock_calls, 1, "failed update lock leaves only the global unlock");
	check_int(order_rebuild_calls, 0, "failed update lock leaves sort keys unchanged");
	check_int(fake_mysql.close_count, 1, "update lock failure closes db");

	reset_state();
	section_add(1, 1, 0);
	unlock_fail_sid = 1;
	push_section_single(1, "s1", "Title", 1, 0, 0, 1, NULL);
	fake_mysql_push_empty();
	check_int(load_section_config_from_db(0), -8, "unlock failure propagates");
	check_int(lock_calls, 2, "unlock failure locks section then reorder global");
	check_int(unlock_calls, 2, "unlock failure tries section unlock then global unlock");
	check_int(order_rebuild_calls, 1, "unlock failure after a sort key change still rebuilds order");
	check_int(fake_mysql.close_count, 1, "unlock failure closes db");

	reset_state();
	section_add(1, 1, 1000);
	section_row_ex_count = 7;
	push_section_single(1, "s1", "Title", 1, 0, 0, 1, "3000");
	section_row_ex_count = 0;
	fake_mysql_push_empty();
	check_int(load_section_config_from_db(1), 0, "gen_ex reload succeeds");
	check_int(unload_menu_calls, 1, "gen_ex unloads old menu");
	check_int(load_menu_calls, 1, "gen_ex loads new menu");
	check_str(load_menu_last_path, "~genex/1", "gen_ex menu path");
	p = section_list_find_by_sid(1);
	check_int(p != NULL ? 1 : 0, 1, "gen_ex section found");
	if (p != NULL)
	{
		check_int(p->ex_menu_set.allow_exit, 1, "gen_ex allows exit");
		check_int(load_menu_calls, 1, "gen_ex load called once");
		check_int(p->ex_menu_tm, 3000, "gen_ex timestamp updated");
		check_int(p->ex_article_count, 7, "ex article count loaded");
	}

	reset_state();
	section_add(1, 1, 1000);
	load_menu_rc = -1;
	push_section_single(1, "s1", "Title", 1, 0, 0, 1, "4000");
	fake_mysql_push_empty();
	check_int(load_section_config_from_db(1), 0, "gen_ex load failure is not fatal");
	check_int(unload_menu_calls, 2, "gen_ex failure unloads twice");
	check_int(load_menu_calls, 1, "gen_ex failure still attempts load");
	p = section_list_find_by_sid(1);
	if (p != NULL)
	{
		check_int(p->ex_menu_set.allow_exit, 0, "gen_ex failure keeps allow_exit clear");
		check_int(p->ex_menu_tm, 1000, "gen_ex failure keeps old timestamp");
	}

	reset_state();
	section_add(1, 1, 1000);
	push_section_single(1, "s1", "Title", 1, 0, 0, 1, "1000");
	fake_mysql_push_empty();
	check_int(load_section_config_from_db(1), 0, "gen_ex equal timestamp succeeds");
	check_int(load_menu_calls, 0, "gen_ex equal timestamp skips load");
	check_int(unload_menu_calls, 0, "gen_ex equal timestamp skips unload");

	reset_state();
	section_add(1, 0, 1000);
	push_section_single(1, "s1", "Title", 1, 0, 0, 0, "5000");
	fake_mysql_push_empty();
	check_int(load_section_config_from_db(1), 0, "gen_ex disabled section succeeds");
	check_int(load_menu_calls, 0, "gen_ex disabled section skips load");
	check_int(unload_menu_calls, 0, "gen_ex disabled section skips unload");
	p = section_list_find_by_sid(1);
	if (p != NULL)
	{
		check_int(p->enable, 0, "disabled section stays disabled");
	}

	reset_state();
	db_open_null = 1;
	check_int(backend_leafok_loader_load_sections(0), -1, "load_sections wrapper propagates failure");
	check_int(db_open_calls, 1, "load_sections wrapper calls db_open");

	reset_state();
	push_section_single(2, "s2", "Title 2", 1, 0, 0, 1, "100");
	fake_mysql_push_empty();
	check_int(backend_leafok_loader_load_sections(1), 0, "load_sections wrapper forwards update_gen_ex");
	check_int(load_menu_calls, 1, "load_sections wrapper loads gen_ex menu");
	check_str(load_menu_last_path, "~genex/2", "load_sections wrapper gen_ex path");
}

static void test_append_articles(void)
{
	ARTICLE *p;
	FAKE_MYSQL_RESULT *res;
	int count;

	printf("Testing #2: append_articles_from_db ...\n");
	reset_state();
	db_open_null = 1;
	count = 99;
	check_int(append_articles_from_db(1, 0, 100, &count), -1, "append db_open failure returns -1");
	check_int(count, 0, "append db_open failure resets count");
	check_int(fake_mysql.close_count, 0, "append db_open failure closes nothing");

	reset_state();
	fake_mysql_push_fail();
	count = 99;
	check_int(append_articles_from_db(3, 0, 50, &count), -2, "append query failure returns -2");
	check_int(count, 0, "append query failure resets count");
	check_query_has(0, "WHERE bbs.AID >= 3 ORDER BY bbs.AID LIMIT 50", "append query SQL");
	check_int(fake_mysql.close_count, 1, "append query failure closes db");

	reset_state();
	fake_mysql_push_null();
	count = 99;
	check_int(append_articles_from_db(1, 0, 100, &count), -2, "append use_result NULL returns -2");
	check_int(count, 0, "append use_result NULL resets count");

	reset_state();
	section_add(1, 1, 0);
	append_store_in_block = 1;
	push_article(10, 0, 1, 100, 1, 1, 1, 1, 1, 0, "Title", "1.2.3.4", "hello");
	check_int(append_articles_from_db(3, 0, 100, &count), 0, "append single article succeeds");
	check_int(count, 1, "single article count");
	check_int(append_calls, 1, "single article appended");
	check_int(append_last_sid, 1, "append uses section sid");
	check_int(append_last_article.aid, 10, "append aid");
	check_int(append_last_article.tid, 0, "append tid");
	check_int(append_last_article.sid, 1, "append sid");
	check_int(append_last_article.cid, 100, "append cid");
	check_int(append_last_article.uid, 5, "append uid");
	check_int(append_last_article.visible, 1, "append visible");
	check_int(append_last_article.excerption, 1, "append excerption");
	check_int(append_last_article.ontop, 1, "append ontop");
	check_int(append_last_article.lock, 1, "append lock");
	check_int(append_last_article.transship, 1, "append transship");
	check_int(append_last_article.attachment_count, 0, "append attachment count");
	check_str(append_last_article.username, "user", "append username");
	check_str(append_last_article.nickname, "Nick", "append nickname");
	check_str(append_last_article.title, "Title", "append title");
	check_int(append_last_article.sub_dt, 1700000000, "append sub_dt");
	check_int(cache_calls, 1, "cache generated for article");
	check_int(cache_last_aid, 10, "cache aid");
	check_int(cache_last_cid, 100, "cache cid");
	check_int(cache_last_sid, 1, "cache sid");
	check_str(cache_last_content, "hello", "cache content");
	check_str(cache_last_ip, "1.2.3.*", "cache masked ip");
	check_int(ip_mask_calls, 1, "append masks ip");
	check_int(ip_mask_last_level, 1, "append ip mask level");
	check_int(ip_mask_last_mask, '*', "append ip mask char");
	check_int(lock_calls, 1, "append locks section");
	check_int(lock_sids[0], 1, "append lock sid");
	check_int(unlock_calls, 1, "append unlocks section");
	check_int(unlock_sids[0], 1, "append unlock sid");
	check_int(fake_mysql.query_count, 1, "append performs one query without attachments");
	check_int(fake_mysql.close_count, 1, "append closes db");
	check_int(meta_update_calls, 0, "append without attachments writes no meta");
	p = article_block_find_by_aid(10);
	check_int(p != NULL ? 1 : 0, 1, "appended article in block");

	reset_state();
	section_add(1, 1, 0);
	append_store_in_block = 1;
	res = fake_mysql_push_result(17);
	push_article_row(res, 10, 0, 1, 100, 1, 0, 0, 0, 0, 0, "T10", "1.1.1.1", "c10");
	push_article_row(res, 11, 10, 1, 101, 1, 0, 0, 0, 0, 0, "T11", "1.1.1.1", "c11");
	check_int(append_articles_from_db(5, 0, 2, &count), APPEND_ARTICLES_RETRY, "append limit returns retry");
	check_int(count, 2, "append limit returns two rows");
	check_int(append_calls, 2, "append limit appends both rows");
	check_int(cache_calls, 2, "append limit caches both rows");
	check_query_has(0, "WHERE bbs.AID >= 5 ORDER BY bbs.AID LIMIT 2", "append limit SQL");
	check_int(lock_calls, 1, "append limit locks once");
	check_int(unlock_calls, 1, "append limit unlocks once");

	reset_state();
	section_add_slot(0, 1, 1, 0);
	section_add_slot(1, 2, 1, 0);
	append_store_in_block = 1;
	res = fake_mysql_push_result(17);
	push_article_row(res, 10, 0, 1, 100, 1, 0, 0, 0, 0, 0, "T10", "1.1.1.1", "c10");
	push_article_row(res, 11, 0, 2, 101, 1, 0, 0, 0, 0, 0, "T11", "1.1.1.1", "c11");
	check_int(append_articles_from_db(1, 1, 100, &count), 0, "global lock append succeeds");
	check_int(count, 2, "global lock appends two rows");
	check_int(append_calls, 2, "global lock append calls");
	check_int(lock_calls, 1, "global lock locks once");
	check_int(lock_sids[0], 0, "global lock uses sid 0");
	check_int(unlock_calls, 1, "global lock unlocks once");
	check_int(unlock_sids[0], 0, "global unlock uses sid 0");

	reset_state();
	section_add(1, 1, 0);
	lock_fail_sid = 0;
	lock_fail_rc = -4;
	push_article(10, 0, 1, 100, 1, 0, 0, 0, 0, 0, "T10", "1.1.1.1", "c10");
	check_int(append_articles_from_db(1, 1, 100, &count), -4, "global lock failure propagates");
	check_int(count, 0, "global lock failure appends nothing");
	check_int(lock_calls, 1, "global lock attempted");
	check_int(unlock_calls, 0, "failed global lock not unlocked");
	check_int(append_calls, 0, "global lock failure skips append");
	check_int(fake_mysql.close_count, 1, "global lock failure closes db");

	reset_state();
	section_add_slot(0, 1, 1, 0);
	section_add_slot(1, 2, 1, 0);
	append_store_in_block = 1;
	res = fake_mysql_push_result(17);
	push_article_row(res, 10, 0, 1, 100, 1, 0, 0, 0, 0, 0, "T10", "1.1.1.1", "c10");
	push_article_row(res, 11, 0, 2, 101, 1, 0, 0, 0, 0, 0, "T11", "1.1.1.1", "c11");
	check_int(append_articles_from_db(1, 0, 100, &count), 0, "section switch append succeeds");
	check_int(count, 2, "section switch appends two rows");
	check_int(lock_calls, 2, "section switch locks twice");
	check_int(lock_sids[0], 1, "section switch first lock sid");
	check_int(lock_sids[1], 2, "section switch second lock sid");
	check_int(unlock_calls, 2, "section switch unlocks twice");
	check_int(unlock_sids[0], 1, "section switch first unlock sid");
	check_int(unlock_sids[1], 2, "section switch second unlock sid");

	reset_state();
	section_add(1, 1, 0);
	push_article(10, 0, 99, 100, 1, 0, 0, 0, 0, 0, "T10", "1.1.1.1", "c10");
	check_int(append_articles_from_db(1, 0, 100, &count), ERR_UNKNOWN_SECTION, "unknown section returns error");
	check_int(count, 0, "unknown section appends nothing");
	check_int(append_calls, 0, "unknown section skips append");
	check_int(cache_calls, 0, "unknown section skips cache");
	check_int(lock_calls, 0, "unknown section locks nothing");
	check_int(unlock_calls, 0, "unknown section unlocks nothing");
	check_int(fake_mysql.close_count, 1, "unknown section closes db");

	reset_state();
	section_add(1, 1, 0);
	append_store_in_block = 1;
	res = fake_mysql_push_result(17);
	push_article_row(res, 10, 0, 1, 100, 1, 0, 0, 0, 0, 0, "root", "1.2.3.4", "c10");
	push_article_row(res, 11, 10, 1, 101, 1, 0, 0, 0, 0, 0, "reply", "1.2.3.4", "c11");
	push_article_row(res, 12, 999, 1, 102, 1, 0, 0, 0, 0, 0, "orphan", "1.2.3.4", "c12");
	push_article_row(res, 20, 0, 1, 103, 0, 0, 0, 0, 0, 0, "hidden root", "1.2.3.4", "c20");
	push_article_row(res, 21, 20, 1, 104, 1, 0, 0, 0, 0, 0, "reply hidden root", "1.2.3.4", "c21");
	push_article_row(res, 13, 10, 1, 105, 0, 0, 0, 0, 0, 0, "hidden reply", "1.2.3.4", "c13");
	check_int(append_articles_from_db(1, 0, 100, &count), 0, "topic visibility append succeeds");
	check_int(count, 6, "topic visibility appends six rows");
	check_int(append_calls, 6, "topic visibility append calls");
	check_int(cache_calls, 6, "topic visibility cache calls");
	p = article_block_find_by_aid(10);
	check_int(p != NULL && p->visible == 1 && p->tid == 0 ? 1 : 0, 1, "root remains visible");
	p = article_block_find_by_aid(11);
	check_int(p != NULL && p->tid == 10 && p->visible == 1 ? 1 : 0, 1, "reply keeps visible topic");
	p = article_block_find_by_aid(12);
	check_int(p != NULL && p->tid == 0 && p->visible == 0 ? 1 : 0, 1, "reply to missing topic detached");
	p = article_block_find_by_aid(20);
	check_int(p != NULL && p->visible == 0 ? 1 : 0, 1, "hidden root stays hidden");
	p = article_block_find_by_aid(21);
	check_int(p != NULL && p->tid == 0 && p->visible == 0 ? 1 : 0, 1, "reply to hidden topic detached");
	p = article_block_find_by_aid(13);
	check_int(p != NULL && p->tid == 10 && p->visible == 0 ? 1 : 0, 1, "hidden reply keeps tid");
	check_int(cache_hist_aid[2], 12, "cache sees orphan aid");
	check_int(cache_hist_tid[2], 0, "cache sees orphan tid reset");
	check_int(cache_hist_visible[2], 0, "cache sees orphan visibility reset");
	check_int(cache_hist_aid[4], 21, "cache sees hidden-root reply aid");
	check_int(cache_hist_tid[4], 0, "cache sees hidden-root reply tid reset");
	check_int(cache_hist_aid[5], 13, "cache sees hidden reply aid");
	check_int(cache_hist_tid[5], 10, "cache sees hidden reply tid");

	reset_state();
	section_add(1, 1, 0);
	append_store_in_block = 1;
	res = fake_mysql_push_result(17);
	push_article_row(res, 10, 0, 1, 100, 1, 0, 0, 0, 0, 2, "T10", "1.2.3.4", "c10");
	push_article_row(res, 11, 0, 1, 101, 1, 0, 0, 0, 0, 1, "T11", "1.2.3.4", "c11");
	push_article_row(res, 12, 0, 1, 102, 1, 0, 0, 0, 0, 0, "T12", "1.2.3.4", "c12");
	{
		FAKE_MYSQL_RESULT *res2 = fake_mysql_push_result(4);

		fake_mysql_result_row(res2, "10", "101", "12", "a.txt");
		fake_mysql_result_row(res2, "10", "102", "34", "b.txt");
		fake_mysql_result_row(res2, "11", "103", "56", "c.txt");
	}
	check_int(append_articles_from_db(1, 0, 100, &count), 0, "append with attachments succeeds");
	check_int(count, 3, "append with attachments count");
	check_int(fake_mysql.query_count, 2, "append with attachments queries upload file");
	check_query_has(1, "ref_AID IN (10,11)", "attachment sync query uses attached aids");
	check_int(meta_update_calls, 2, "attachment sync updates two articles");
	check_int(meta_update_hist_aid[0], 10, "attachment meta first aid");
	check_int(meta_update_hist_count[0], 2, "attachment meta first count");
	check_str(meta_update_hist_first[0], "a.txt", "attachment meta first filename");
	check_int(meta_update_hist_aid[1], 11, "attachment meta second aid");
	check_int(meta_update_hist_count[1], 1, "attachment meta second count");
	check_str(meta_update_hist_first[1], "c.txt", "attachment meta second filename");

	reset_state();
	section_add(1, 1, 0);
	push_article(10, 0, 1, 100, 1, 0, 0, 0, 0, 1, "T10", "1.2.3.4", "c10");
	fake_mysql_push_result(4);
	fake_mysql_result_row(&fake_mysql.results[fake_mysql.response_count - 1], "10", "101", "12", "a.txt");
	check_int(append_articles_from_db(1, 0, 100, &count), 0, "attachment missing article continues");
	check_int(count, 1, "attachment missing article appends one");
	check_int(meta_update_calls, 0, "attachment missing article skips meta");
	check_int(log_count > 0 ? 1 : 0, 1, "attachment missing article logged");

	reset_state();
	section_add(1, 1, 0);
	append_store_in_block = 1;
	push_article(10, 0, 1, 100, 1, 0, 0, 0, 0, 1, "T10", "1.2.3.4", "c10");
	fake_mysql_push_fail();
	check_int(append_articles_from_db(1, 0, 100, &count), -5, "attachment query failure returns -5");
	check_int(count, 1, "attachment query failure keeps appended count");
	check_int(meta_update_calls, 0, "attachment query failure skips meta");
	check_int(fake_mysql.close_count, 1, "attachment query failure closes db");

	reset_state();
	section_add(1, 1, 0);
	append_store_in_block = 1;
	meta_update_fail_aid = 10;
	push_article(10, 0, 1, 100, 1, 0, 0, 0, 0, 1, "T10", "1.2.3.4", "c10");
	fake_mysql_push_result(4);
	fake_mysql_result_row(&fake_mysql.results[fake_mysql.response_count - 1], "10", "101", "12", "a.txt");
	check_int(append_articles_from_db(1, 0, 100, &count), -5, "attachment meta update failure returns -5");
	check_int(count, 1, "attachment meta failure keeps count");
	check_int(meta_update_calls, 1, "attachment meta failure update attempted");

	reset_state();
	section_add(1, 1, 0);
	append_store_in_block = 1;
	append_rc = -1;
	push_article(10, 0, 1, 100, 1, 0, 0, 0, 0, 0, "T10", "1.2.3.4", "c10");
	check_int(append_articles_from_db(1, 0, 100, &count), -3, "section append failure returns -3");
	check_int(count, 0, "section append failure count");
	check_int(append_calls, 1, "section append attempted");
	check_int(cache_calls, 0, "section append failure skips cache");
	check_int(lock_calls, 1, "section append failure locks");
	check_int(unlock_calls, 1, "section append failure unlocks");

	reset_state();
	section_add(1, 1, 0);
	append_store_in_block = 1;
	cache_fail_aid = 10;
	res = fake_mysql_push_result(17);
	push_article_row(res, 10, 0, 1, 100, 1, 0, 0, 0, 0, 0, "T10", "1.2.3.4", "c10");
	push_article_row(res, 11, 0, 1, 101, 1, 0, 0, 0, 0, 0, "T11", "1.2.3.4", "c11");
	check_int(append_articles_from_db(1, 0, 100, &count), -4, "cache failure returns -4");
	check_int(count, 1, "cache failure keeps first article");
	check_int(append_calls, 1, "cache failure stops after first append");
	check_int(cache_calls, 1, "cache failure attempts cache once");
	check_int(article_block_find_by_aid(10) != NULL ? 1 : 0, 1, "cache failure first article present");
	check_int(article_block_find_by_aid(11) != NULL ? 1 : 0, 0, "cache failure second article absent");
	check_int(unlock_calls, 1, "cache failure unlocks");

	reset_state();
	section_add(1, 1, 0);
	push_article(30, 0, 1, 100, 1, 0, 0, 0, 0, LOAD_ARTICLE_COUNT_LIMIT, "T30", "1.2.3.4", "c30");
	check_int(append_articles_from_db(1, 0, 100, &count), APPEND_ARTICLES_RETRY, "attachment overflow returns retry");
	check_int(count, 0, "attachment overflow appends nothing");
	check_int(append_calls, 0, "attachment overflow skips append");
	check_int(lock_calls, 0, "attachment overflow locks nothing");
	check_int(fake_mysql.query_count, 1, "attachment overflow skips upload query");

	reset_state();
	section_add(1, 1, 0);
	push_article(10, 0, 1, 100, 1, 0, 0, 0, 0, 0, "T10", "1.2.3.4", "c10");
	push_article(11, 0, 1, 101, 1, 0, 0, 0, 0, 0, "T11", "1.2.3.4", "c11");
	SYS_server_exit = 1;
	check_int(append_articles_from_db(1, 0, 100, &count), 0, "shutdown before loop succeeds");
	check_int(count, 0, "shutdown before loop appends nothing");
	check_int(append_calls, 0, "shutdown before loop skips append");
	check_int(lock_calls, 0, "shutdown before loop locks nothing");
	check_int(fake_mysql.close_count, 1, "shutdown before loop closes db");

	reset_state();
	section_add(1, 1, 0);
	append_store_in_block = 1;
	exit_on_cache_call = 1;
	res = fake_mysql_push_result(17);
	push_article_row(res, 10, 0, 1, 100, 1, 0, 0, 0, 0, 0, "T10", "1.2.3.4", "c10");
	push_article_row(res, 11, 0, 1, 101, 1, 0, 0, 0, 0, 0, "T11", "1.2.3.4", "c11");
	check_int(append_articles_from_db(1, 0, 100, &count), 0, "shutdown during cache succeeds");
	check_int(count, 1, "shutdown during cache keeps processed article");
	check_int(append_calls, 1, "shutdown during cache stops append");
	check_int(cache_calls, 1, "shutdown during cache stops cache");
	check_int(unlock_calls, 1, "shutdown during cache unlocks section");
	check_int(article_block_find_by_aid(11) != NULL ? 1 : 0, 0, "shutdown during cache skips second article");
}

static void test_attachment_helpers(void)
{
	TEXT_META meta;
	int32_t aids[4];
	int32_t one_aid;

	printf("Testing #3: attachment helpers ...\n");
	reset_state();
	memset(&meta, 0xa5, sizeof(meta));
	fake_mysql_push_fail();
	check_int(load_article_attachments_from_db(&fake_mysql.db, 55, &meta), -1, "attachment load query failure");
	check_query_has(0, "FROM upload_file WHERE ref_AID = 55 AND `check` = 1 AND deny = 0 AND deleted = 0 ORDER BY AID LIMIT 64", "attachment load query SQL");
	check_int(text_meta_init_calls, 1, "attachment load initializes meta");

	reset_state();
	fake_mysql_push_null();
	check_int(load_article_attachments_from_db(&fake_mysql.db, 55, &meta), -1, "attachment load NULL result");

	reset_state();
	fake_mysql_push_empty();
	check_int(load_article_attachments_from_db(&fake_mysql.db, 55, &meta), 0, "attachment load empty result succeeds");
	check_int(meta.attachment_count, 0, "attachment load empty meta");
	check_int(fake_mysql.free_count, 1, "attachment load frees result");

	reset_state();
	{
		FAKE_MYSQL_RESULT *res = fake_mysql_push_result(3);

		fake_mysql_result_row(res, "101", "12", "a.txt");
		fake_mysql_result_row(res, "102", (const char *)NULL, "b.bin");
		fake_mysql_result_row(res, (const char *)NULL, "5", "skip.txt");
		fake_mysql_result_row(res, "103", "5", (const char *)NULL);
		fake_mysql_result_row(res, "104", "7", "c.txt");
	}
	check_int(load_article_attachments_from_db(&fake_mysql.db, 55, &meta), 0, "attachment load rows succeeds");
	check_int(meta.attachment_count, 3, "attachment load skips NULL key rows");
	check_int(meta.attachments[0].file_aid, 101, "attachment first aid");
	check_int(meta.attachments[0].size, 12, "attachment first size");
	check_str(meta.attachments[0].filename, "a.txt", "attachment first filename");
	check_int(meta.attachments[1].file_aid, 102, "attachment second aid");
	check_int(meta.attachments[1].size, 0, "attachment NULL size becomes zero");
	check_str(meta.attachments[1].filename, "b.bin", "attachment second filename");
	check_int(meta.attachments[2].file_aid, 104, "attachment third aid");
	check_int(meta.attachments[2].size, 7, "attachment third size");
	check_str(meta.attachments[2].filename, "c.txt", "attachment third filename");

	reset_state();
	text_meta_add_fail_at = 1;
	{
		FAKE_MYSQL_RESULT *res = fake_mysql_push_result(3);

		fake_mysql_result_row(res, "101", "12", "a.txt");
		fake_mysql_result_row(res, "102", "34", "b.txt");
	}
	check_int(load_article_attachments_from_db(&fake_mysql.db, 55, &meta), -1, "attachment add failure returns -1");
	check_int(fake_mysql.free_count, 1, "attachment add failure frees result");
	check_int(log_count > 0 ? 1 : 0, 1, "attachment add failure logged");

	reset_state();
	check_int(sync_article_meta_attachments_batch(NULL, aids, 1), -1, "sync NULL db rejected");
	check_int(sync_article_meta_attachments_batch(&fake_mysql.db, aids, -1), -1, "sync negative count rejected");
	check_int(sync_article_meta_attachments_batch(&fake_mysql.db, NULL, 1), -1, "sync NULL aids rejected");
	check_int(sync_article_meta_attachments_batch(&fake_mysql.db, NULL, 0), 0, "sync zero count succeeds");

	reset_state();
	aids[0] = 10;
	fake_mysql_push_fail();
	check_int(sync_article_meta_attachments_batch(&fake_mysql.db, aids, 1), -1, "sync query failure returns -1");
	check_query_has(0, "ref_AID IN (10)", "sync query SQL");

	reset_state();
	aids[0] = 10;
	fake_mysql_push_null();
	check_int(sync_article_meta_attachments_batch(&fake_mysql.db, aids, 1), -1, "sync NULL result returns -1");

	reset_state();
	block_add_article(10);
	block_add_article(20);
	block_add_article(30);
	aids[0] = 10;
	aids[1] = 20;
	aids[2] = 30;
	aids[3] = 40;
	{
		FAKE_MYSQL_RESULT *res = fake_mysql_push_result(4);

		fake_mysql_result_row(res, "10", "101", "12", "a.txt");
		fake_mysql_result_row(res, "10", "102", "34", "b.txt");
		fake_mysql_result_row(res, "10", "103", "5", (const char *)NULL);
		fake_mysql_result_row(res, "15", "150", "5", "skip.txt");
		fake_mysql_result_row(res, "20", "201", "5", "c.txt");
		fake_mysql_result_row(res, "40", "401", "9", "d.txt");
	}
	check_int(sync_article_meta_attachments_batch(&fake_mysql.db, aids, 4), 0, "sync batch succeeds");
	check_query_has(0, "ref_AID IN (10,20,30,40)", "sync batch query lists all aids");
	check_int(meta_update_calls, 3, "sync skips missing article and updates present ones");
	check_int(meta_update_hist_aid[0], 10, "sync first aid");
	check_int(meta_update_hist_count[0], 2, "sync first count");
	check_str(meta_update_hist_first[0], "a.txt", "sync first filename");
	check_int(meta_update_hist_aid[1], 20, "sync second aid");
	check_int(meta_update_hist_count[1], 1, "sync second count");
	check_str(meta_update_hist_first[1], "c.txt", "sync second filename");
	check_int(meta_update_hist_aid[2], 30, "sync third aid");
	check_int(meta_update_hist_count[2], 0, "sync third empty count");
	check_str(meta_update_hist_first[2], "", "sync third empty filename");
	check_int(fake_mysql.free_count, 1, "sync frees result");
	check_int(log_count > 0 ? 1 : 0, 1, "sync logs missing article");

	reset_state();
	block_add_article(10);
	one_aid = 10;
	meta_update_fail_aid = 10;
	fake_mysql_push_result(4);
	fake_mysql_result_row(&fake_mysql.results[fake_mysql.response_count - 1], "10", "101", "12", "a.txt");
	check_int(sync_article_meta_attachments_batch(&fake_mysql.db, &one_aid, 1), -1, "sync meta update failure returns -1");
	check_int(meta_update_calls, 1, "sync meta update failure attempted");
	check_int(fake_mysql.free_count, 1, "sync meta update failure frees result");
}

static void test_set_last_op_watermark(void)
{
	printf("Testing #4: set_last_article_op_log_from_db ...\n");
	reset_state();
	db_open_null = 1;
	check_int(set_last_article_op_log_from_db(), -1, "set_last db_open failure returns -1");

	reset_state();
	fake_mysql_push_fail();
	check_int(set_last_article_op_log_from_db(), -2, "set_last query failure returns -2");
	check_int(fake_mysql.close_count, 1, "set_last query failure closes db");
	check_query_has(0, "SELECT MID FROM bbs_article_op ORDER BY MID DESC LIMIT 1", "set_last query SQL");

	reset_state();
	fake_mysql_push_null();
	check_int(set_last_article_op_log_from_db(), -2, "set_last NULL result returns -2");
	check_int(fake_mysql.close_count, 1, "set_last NULL result closes db");

	reset_state();
	last_op_mid = 5;
	fake_mysql_push_empty();
	check_int(set_last_article_op_log_from_db(), 5, "set_last empty keeps watermark");
	check_int(set_op_mid_calls, 0, "set_last empty does not set watermark");
	check_int(fake_mysql.close_count, 1, "set_last empty closes db");

	reset_state();
	fake_mysql_push_result(1);
	fake_mysql_result_row(&fake_mysql.results[fake_mysql.response_count - 1], "12");
	check_int(set_last_article_op_log_from_db(), 12, "set_last row returns max mid");
	check_int(set_op_mid_calls, 1, "set_last row sets watermark once");
	check_int(set_op_mid_last, 12, "set_last row sets max mid");
	check_int(last_op_mid, 12, "set_last row updates shared watermark");
	check_int(fake_mysql.close_count, 1, "set_last row closes db");
}

static void test_apply_op_log(void)
{
	ARTICLE *p;

	printf("Testing #5: apply_article_op_log_from_db ...\n");
	reset_state();
	last_op_mid = -1;
	check_int(apply_article_op_log_from_db(100), -1, "apply detached watermark returns -1");
	check_int(db_open_calls, 0, "apply detached watermark skips db_open");

	reset_state();
	db_open_null = 1;
	check_int(apply_article_op_log_from_db(100), -1, "apply db_open failure returns -1");

	reset_state();
	fake_mysql_push_fail();
	check_int(apply_article_op_log_from_db(100), -2, "apply query failure returns -2");
	check_int(fake_mysql.close_count, 1, "apply query failure closes db");

	reset_state();
	fake_mysql_push_null();
	check_int(apply_article_op_log_from_db(100), -2, "apply NULL result returns -2");
	check_int(fake_mysql.close_count, 1, "apply NULL result closes db");

	reset_state();
	last_op_mid = 3;
	fake_mysql_push_empty();
	check_int(apply_article_op_log_from_db(7), 0, "apply empty op log returns 0");
	check_query_has(0, "WHERE MID > 3 AND type NOT IN ('A') ORDER BY MID LIMIT 7", "apply query SQL");
	check_int(set_op_mid_calls, 0, "apply empty keeps watermark");
	check_int(fake_mysql.close_count, 1, "apply empty closes db");

	reset_state();
	block_add_article(10);
	push_op_row(1, 10, 'D');
	SYS_server_exit = 1;
	check_int(apply_article_op_log_from_db(100), 0, "apply shutdown applies no op");
	check_int(set_op_mid_calls, 0, "apply shutdown keeps watermark");
	check_int(lock_calls, 0, "apply shutdown locks nothing");
	check_int(fake_mysql.close_count, 1, "apply shutdown closes db");

	reset_state();
	push_op_row(100, 999, 'D');
	check_int(apply_article_op_log_from_db(100), -2, "apply missing article returns -2");
	check_int(op_log_blocked_mid, 100, "missing article records blocked mid");
	check_int(op_log_blocked_ticks, 1, "missing article increments blocked ticks");
	check_int(set_op_mid_calls, 0, "missing article keeps watermark");
	check_int(lock_calls, 0, "missing article locks nothing");
	check_int(log_count, 0, "missing article early tick quiet");

	reset_state();
	op_log_blocked_mid = 100;
	op_log_blocked_ticks = OP_LOG_BLOCKED_ALARM_TICKS - 1;
	push_op_row(100, 999, 'D');
	check_int(apply_article_op_log_from_db(100), -2, "blocked alarm returns -2");
	check_int(op_log_blocked_ticks, OP_LOG_BLOCKED_ALARM_TICKS, "blocked alarm reaches threshold");
	check_int(log_count > 0 ? 1 : 0, 1, "blocked alarm logs error");

	reset_state();
	op_log_blocked_mid = 99;
	op_log_blocked_ticks = 30;
	push_op_row(100, 999, 'D');
	check_int(apply_article_op_log_from_db(100), -2, "new blocked mid returns -2");
	check_int(op_log_blocked_mid, 100, "new blocked mid replaces old mid");
	check_int(op_log_blocked_ticks, 1, "new blocked mid resets ticks");

	reset_state();
	section_add(1, 1, 0);
	block_add_article(10)->sid = 1;
	op_log_blocked_mid = 50;
	op_log_blocked_ticks = 10;
	push_op_row(7, 10, 'L');
	check_int(apply_article_op_log_from_db(100), 1, "successful op resets blocked state");
	check_int(op_log_blocked_mid, 0, "successful op clears blocked mid");
	check_int(op_log_blocked_ticks, 0, "successful op clears blocked ticks");
	check_int(last_op_mid, 7, "successful op advances watermark");
	check_int(lock_calls, 1, "successful op locks section");
	check_int(unlock_calls, 1, "successful op unlocks section");

	reset_state();
	block_add_article(10)->sid = 99;
	push_op_row(5, 10, 'L');
	check_int(apply_article_op_log_from_db(100), ERR_UNKNOWN_SECTION, "apply unknown section returns error");
	check_int(set_op_mid_calls, 0, "apply unknown section keeps watermark");
	check_int(lock_calls, 0, "apply unknown section locks nothing");
	check_int(unlock_calls, 0, "apply unknown section unlocks nothing");
	check_int(fake_mysql.close_count, 1, "apply unknown section closes db");

	reset_state();
	section_add(1, 1, 0);
	block_add_article(10)->sid = 1;
	lock_fail_sid = 1;
	lock_fail_rc = -5;
	push_op_row(5, 10, 'L');
	check_int(apply_article_op_log_from_db(100), -5, "apply source lock failure propagates");
	check_int(set_op_mid_calls, 0, "apply lock failure keeps watermark");
	check_int(lock_calls, 1, "apply lock failure locks");
	check_int(unlock_calls, 0, "apply lock failure unlocks nothing");

	reset_state();
	section_add(1, 1, 0);
	block_add_article(10)->sid = 1;
	push_op_row(3, 10, 'A');
	check_int(apply_article_op_log_from_db(100), 1, "apply A op counts and advances");
	check_int(set_op_mid_last, 3, "apply A op advances watermark");
	check_int(log_count > 0 ? 1 : 0, 1, "apply A op logs error");
	check_int(cache_calls, 0, "apply A op skips cache");

	reset_state();
	section_add(1, 1, 0);
	{
		ARTICLE *a;

		a = block_add_article(101);
		a->sid = 1;
		a->visible = 1;
		a = block_add_article(102);
		a->sid = 1;
		a->visible = 1;
		a = block_add_article(103);
		a->sid = 1;
		a->visible = 0;
		add_article_flags(104, 1, 1, 0, 0, 0, 0, 0, 100);
		add_article_flags(105, 1, 1, 0, 0, 1, 0, 0, 100);
		add_article_flags(106, 1, 1, 0, 0, 0, 0, 0, 100);
		add_article_flags(107, 1, 1, 1, 0, 0, 0, 0, 100);
		add_article_flags(108, 1, 1, 0, 0, 0, 0, 0, 100);
		add_article_flags(109, 1, 1, 0, 1, 0, 0, 0, 100);
		add_article_flags(110, 1, 1, 0, 0, 0, 0, 0, 100);
		add_article_flags(111, 1, 1, 0, 0, 0, 0, 0, 100);
	}
	{
		FAKE_MYSQL_RESULT *res = fake_mysql_push_result(3);

		fake_mysql_result_row(res, "1", "101", "D");
		fake_mysql_result_row(res, "2", "102", "X");
		fake_mysql_result_row(res, "3", "103", "S");
		fake_mysql_result_row(res, "4", "104", "L");
		fake_mysql_result_row(res, "5", "105", "U");
		fake_mysql_result_row(res, "6", "106", "E");
		fake_mysql_result_row(res, "7", "107", "O");
		fake_mysql_result_row(res, "8", "108", "F");
		fake_mysql_result_row(res, "9", "109", "V");
		fake_mysql_result_row(res, "10", "110", "Z");
		fake_mysql_result_row(res, "11", "111", "?");
	}
	check_int(apply_article_op_log_from_db(100), 11, "apply all flag operations returns 11");
	check_int(last_op_mid, 11, "apply all flag operations watermark");
	check_int(set_op_mid_calls, 11, "apply all flag operations set watermark per row");
	check_int(lock_calls, 1, "apply flag operations lock once");
	check_int(unlock_calls, 1, "apply flag operations unlock once");
	check_int(fake_mysql.query_count, 1, "apply flag operations use one query");
	check_int(fake_mysql.close_count, 1, "apply flag operations close db");
	check_int(article_block_find_by_aid(101)->visible, 0, "D hides article");
	check_int(article_block_find_by_aid(102)->visible, 0, "X hides article");
	check_int(article_block_find_by_aid(103)->visible, 1, "S shows article");
	check_int(article_block_find_by_aid(104)->lock, 1, "L locks article");
	check_int(article_block_find_by_aid(105)->lock, 0, "U unlocks article");
	check_int(article_block_find_by_aid(106)->excerption, 1, "E sets excerption");
	check_int(article_block_find_by_aid(107)->excerption, 0, "O clears excerption");
	check_int(article_block_find_by_aid(108)->ontop, 1, "F sets ontop");
	check_int(article_block_find_by_aid(109)->ontop, 0, "V clears ontop");
	check_int(article_block_find_by_aid(110)->transship, 1, "Z sets transship");
	check_int(article_block_find_by_aid(111)->lock, 0, "unknown type leaves article unchanged");
	check_int(set_visible_calls, 3, "D X S update visibility");
	check_int(set_visible_hist_aid[0], 101, "D visibility aid");
	check_int(set_visible_hist_value[0], 0, "D visibility value");
	check_int(set_visible_hist_aid[1], 102, "X visibility aid");
	check_int(set_visible_hist_value[1], 0, "X visibility value");
	check_int(set_visible_hist_aid[2], 103, "S visibility aid");
	check_int(set_visible_hist_value[2], 1, "S visibility value");
	check_int(calc_page_calls, 3, "D X S calculate page");
	check_int(calc_page_hist_aid[0], 101, "D calc page aid");
	check_int(calc_page_hist_aid[1], 102, "X calc page aid");
	check_int(calc_page_hist_aid[2], 103, "S calc page aid");
	check_int(ontop_calls, 2, "F V update ontop");
	check_int(ontop_last_aid, 109, "last ontop update aid");
	check_int(ontop_last_value, 0, "last ontop update value");
	check_int(ontop_last_sid, 1, "last ontop update sid");

	reset_state();
	section_add(1, 1, 0);
	add_article_flags(120, 1, 1, 0, 0, 0, 0, 0, 100);
	set_visible_rc = -1;
	calc_page_rc = -1;
	push_op_row(20, 120, 'D');
	check_int(apply_article_op_log_from_db(100), 1, "D visibility error is not fatal");
	check_int(last_op_mid, 20, "D visibility error still advances watermark");
	check_int(set_visible_calls, 1, "D visibility error attempted");
	check_int(calc_page_calls, 1, "D visibility error still calculates page");
	check_int(log_count >= 2 ? 1 : 0, 1, "D visibility errors logged");

	reset_state();
	section_add(1, 1, 0);
	add_article_flags(121, 1, 1, 0, 0, 0, 0, 0, 100);
	ontop_rc = -1;
	push_op_row(21, 121, 'F');
	check_int(apply_article_op_log_from_db(100), 1, "F update error is not fatal");
	check_int(article_block_find_by_aid(121)->ontop, 1, "F sets ontop despite update error");
	check_int(ontop_calls, 1, "F update attempted");
	check_int(log_count > 0 ? 1 : 0, 1, "F update error logged");

	// M operations
	reset_state();
	section_add(1, 1, 0);
	add_article_flags(20, 1, 1, 1, 0, 0, 0, 0, 100);
	push_op_row(20, 20, 'M');
	push_m_row("200", "9.8.7.6", "new content");
	check_int(apply_article_op_log_from_db(100), 1, "M modifies article");
	p = article_block_find_by_aid(20);
	check_int(p != NULL ? p->cid : -1, 200, "M updates cid");
	check_int(p != NULL ? p->excerption : -1, 0, "M clears excerption");
	check_int(cache_calls, 1, "M regenerates cache");
	check_int(cache_last_aid, 20, "M cache aid");
	check_int(cache_last_cid, 200, "M cache cid");
	check_str(cache_last_content, "new content", "M cache content");
	check_str(cache_last_ip, "9.8.7.*", "M cache masked ip");
	check_query_has(1, "WHERE bbs.AID = 20", "M query SQL");
	check_int(fake_mysql.query_count, 2, "M uses two queries without attachments");
	check_int(last_op_mid, 20, "M advances watermark");
	check_int(meta_update_calls, 0, "M without attachments skips meta");
	check_int(lock_calls, 1, "M locks section");
	check_int(unlock_calls, 1, "M unlocks section");

	reset_state();
	section_add(1, 1, 0);
	add_article_flags(20, 1, 1, 1, 0, 0, 0, 0, 100);
	push_op_row(20, 20, 'M');
	fake_mysql_push_fail();
	check_int(apply_article_op_log_from_db(100), -3, "M query failure returns -3");
	p = article_block_find_by_aid(20);
	check_int(p != NULL ? p->cid : -1, 100, "M query failure keeps cid");
	check_int(p != NULL ? p->excerption : -1, 1, "M query failure keeps excerption");
	check_int(cache_calls, 0, "M query failure skips cache");
	check_int(set_op_mid_calls, 0, "M query failure keeps watermark");
	check_int(fake_mysql.close_count, 1, "M query failure closes db");

	reset_state();
	section_add(1, 1, 0);
	add_article_flags(20, 1, 1, 1, 0, 0, 0, 0, 100);
	push_op_row(20, 20, 'M');
	fake_mysql_push_null();
	check_int(apply_article_op_log_from_db(100), -3, "M NULL result returns -3");
	check_int(cache_calls, 0, "M NULL result skips cache");
	check_int(set_op_mid_calls, 0, "M NULL result keeps watermark");

	reset_state();
	section_add(1, 1, 0);
	add_article_flags(20, 1, 1, 1, 0, 0, 0, 0, 100);
	push_op_row(20, 20, 'M');
	fake_mysql_push_empty();
	check_int(apply_article_op_log_from_db(100), -4, "M empty row returns -4");
	p = article_block_find_by_aid(20);
	check_int(p != NULL ? p->cid : -1, 0, "M empty row clears cid");
	check_int(p != NULL ? p->excerption : -1, 0, "M empty row clears excerption");
	check_int(cache_calls, 0, "M empty row skips cache");
	check_int(set_op_mid_calls, 0, "M empty row keeps watermark");
	check_int(log_count > 0 ? 1 : 0, 1, "M empty row logs error");

	reset_state();
	section_add(1, 1, 0);
	add_article_flags(21, 1, 1, 0, 0, 0, 0, 2, 100);
	meta_load_rc = 0;
	meta_load_count = 2;
	copy_text(meta_load_first, sizeof(meta_load_first), "kept.txt");
	push_op_row(21, 21, 'M');
	push_m_row("300", "1.2.3.4", "content21");
	check_int(apply_article_op_log_from_db(100), 1, "M with matching cached meta succeeds");
	check_int(meta_load_calls, 1, "M loads old meta");
	check_int(meta_load_last_aid, 21, "M old meta aid");
	check_int(meta_load_last_cid, 100, "M old meta uses old cid");
	check_int(meta_update_calls, 1, "M updates meta once");
	check_int(meta_update_hist_aid[0], 21, "M meta update aid");
	check_int(meta_update_hist_count[0], 2, "M meta update count");
	check_str(meta_update_hist_first[0], "kept.txt", "M meta update keeps cached filename");
	check_int(fake_mysql.query_count, 2, "M matching meta skips upload query");
	check_int(last_op_mid, 21, "M with meta advances watermark");

	reset_state();
	section_add(1, 1, 0);
	add_article_flags(22, 1, 1, 0, 0, 0, 0, 2, 100);
	meta_load_rc = 0;
	meta_load_count = 1;
	push_op_row(22, 22, 'M');
	push_m_row("301", "5.6.7.8", "content22");
	fake_mysql_push_result(3);
	fake_mysql_result_row(&fake_mysql.results[fake_mysql.response_count - 1], "401", "12", "fallback1.txt");
	{
		FAKE_MYSQL_RESULT *res = &fake_mysql.results[fake_mysql.response_count - 1];

		fake_mysql_result_row(res, "402", "34", "fallback2.txt");
	}
	check_int(apply_article_op_log_from_db(100), 1, "M with mismatched meta falls back to db");
	check_int(meta_load_calls, 1, "M mismatch loads old meta");
	check_int(fake_mysql.query_count, 3, "M mismatch queries upload file");
	check_query_has(2, "ref_AID = 22", "M fallback upload query");
	check_int(meta_update_hist_count[0], 2, "M fallback meta count");
	check_str(meta_update_hist_first[0], "fallback1.txt", "M fallback meta filename");

	reset_state();
	section_add(1, 1, 0);
	add_article_flags(23, 1, 1, 0, 0, 0, 0, 1, 100);
	meta_load_rc = -2;
	push_op_row(23, 23, 'M');
	push_m_row("302", "1.1.1.1", "content23");
	fake_mysql_push_result(3);
	fake_mysql_result_row(&fake_mysql.results[fake_mysql.response_count - 1], "403", "10", "fb.txt");
	check_int(apply_article_op_log_from_db(100), 1, "M with missing meta loads attachments");
	check_int(fake_mysql.query_count, 3, "M missing meta queries upload file");
	check_int(meta_update_hist_count[0], 1, "M missing meta count");
	check_str(meta_update_hist_first[0], "fb.txt", "M missing meta filename");

	reset_state();
	section_add(1, 1, 0);
	add_article_flags(24, 1, 1, 0, 0, 0, 0, 1, 100);
	meta_load_rc = -2;
	push_op_row(24, 24, 'M');
	push_m_row("303", "1.1.1.1", "content24");
	fake_mysql_push_fail();
	check_int(apply_article_op_log_from_db(100), -5, "M attachment load failure returns -5");
	check_int(cache_calls, 1, "M cache generated before attachment failure");
	check_int(meta_update_calls, 0, "M attachment failure skips meta update");
	check_int(set_op_mid_calls, 0, "M attachment failure keeps watermark");
	p = article_block_find_by_aid(24);
	check_int(p != NULL ? p->excerption : -1, 0, "M attachment failure clears excerption");

	reset_state();
	section_add(1, 1, 0);
	add_article_flags(25, 1, 1, 0, 0, 0, 0, 1, 100);
	meta_load_rc = -2;
	meta_update_fail_aid = 25;
	push_op_row(25, 25, 'M');
	push_m_row("304", "1.1.1.1", "content25");
	fake_mysql_push_result(3);
	fake_mysql_result_row(&fake_mysql.results[fake_mysql.response_count - 1], "404", "5", "f.txt");
	check_int(apply_article_op_log_from_db(100), -5, "M meta update failure returns -5");
	check_int(meta_update_calls, 1, "M meta update failure attempted");
	check_int(set_op_mid_calls, 0, "M meta update failure keeps watermark");

	// T operations
	reset_state();
	section_add_slot(0, 1, 1, 0);
	section_add_slot(1, 2, 1, 0);
	add_article_flags(24, 1, 1, 0, 0, 0, 0, 0, 100);
	push_op_row(30, 24, 'T');
	push_t_row("2");
	check_int(apply_article_op_log_from_db(100), 1, "T moves article");
	check_int(move_calls, 1, "T calls move topic");
	check_int(move_last_src_sid, 1, "T move source sid");
	check_int(move_last_dest_sid, 2, "T move destination sid");
	check_int(move_last_aid, 24, "T move aid");
	check_int(article_block_find_by_aid(24)->sid, 2, "T changes article sid");
	check_int(lock_calls, 2, "T locks source and destination");
	check_int(lock_sids[0], 1, "T source lock sid");
	check_int(lock_sids[1], 2, "T destination lock sid");
	check_int(unlock_calls, 2, "T unlocks destination and source");
	check_int(unlock_sids[0], 2, "T destination unlock sid");
	check_int(unlock_sids[1], 1, "T source unlock sid");
	check_query_has(1, "SELECT SID FROM bbs WHERE AID = 24", "T destination query");
	check_int(last_op_mid, 30, "T advances watermark");

	reset_state();
	section_add(1, 1, 0);
	add_article_flags(24, 1, 1, 0, 0, 0, 0, 0, 100);
	push_op_row(31, 24, 'T');
	push_t_row("1");
	check_int(apply_article_op_log_from_db(100), 1, "T same section succeeds");
	check_int(move_calls, 0, "T same section skips move");
	check_int(lock_calls, 1, "T same section locks once");
	check_int(unlock_calls, 1, "T same section unlocks once");
	check_int(last_op_mid, 31, "T same section advances watermark");

	reset_state();
	section_add(1, 1, 0);
	add_article_flags(24, 1, 1, 0, 0, 0, 0, 0, 100);
	push_op_row(32, 24, 'T');
	fake_mysql_push_fail();
	check_int(apply_article_op_log_from_db(100), -3, "T query failure returns -3");
	check_int(move_calls, 0, "T query failure skips move");
	check_int(set_op_mid_calls, 0, "T query failure keeps watermark");
	check_int(unlock_calls, 1, "T query failure unlocks source");

	reset_state();
	section_add(1, 1, 0);
	add_article_flags(24, 1, 1, 0, 0, 0, 0, 0, 100);
	push_op_row(32, 24, 'T');
	fake_mysql_push_null();
	check_int(apply_article_op_log_from_db(100), -3, "T NULL result returns -3");
	check_int(move_calls, 0, "T NULL result skips move");

	reset_state();
	section_add(1, 1, 0);
	add_article_flags(24, 1, 1, 0, 0, 0, 0, 0, 100);
	push_op_row(32, 24, 'T');
	fake_mysql_push_empty();
	check_int(apply_article_op_log_from_db(100), -4, "T empty row returns -4");
	check_int(move_calls, 0, "T empty row skips move");
	check_int(set_op_mid_calls, 0, "T empty row keeps watermark");
	check_int(log_count > 0 ? 1 : 0, 1, "T empty row logs error");

	reset_state();
	section_add(1, 1, 0);
	add_article_flags(24, 1, 1, 0, 0, 0, 0, 0, 100);
	push_op_row(32, 24, 'T');
	push_t_row("99");
	check_int(apply_article_op_log_from_db(100), ERR_UNKNOWN_SECTION, "T unknown destination returns error");
	check_int(move_calls, 0, "T unknown destination skips move");
	check_int(lock_calls, 1, "T unknown destination locks source only");
	check_int(unlock_calls, 1, "T unknown destination unlocks source");
	check_int(last_op_mid, 0, "T unknown destination keeps watermark");

	reset_state();
	section_add_slot(0, 1, 1, 0);
	section_add_slot(1, 2, 1, 0);
	add_article_flags(24, 1, 1, 0, 0, 0, 0, 0, 100);
	lock_fail_sid = 2;
	lock_fail_rc = -7;
	push_op_row(32, 24, 'T');
	push_t_row("2");
	check_int(apply_article_op_log_from_db(100), -7, "T destination lock failure propagates");
	check_int(move_calls, 0, "T destination lock failure skips move");
	check_int(lock_calls, 2, "T destination lock failure locks twice");
	check_int(unlock_calls, 1, "T destination lock failure unlocks source only");
	check_int(unlock_sids[0], 1, "T destination lock failure unlock sid");
	check_int(set_op_mid_calls, 0, "T destination lock failure keeps watermark");

	reset_state();
	section_add_slot(0, 1, 1, 0);
	section_add_slot(1, 2, 1, 0);
	add_article_flags(24, 1, 1, 0, 0, 0, 0, 0, 100);
	move_rc = -5;
	push_op_row(32, 24, 'T');
	push_t_row("2");
	check_int(apply_article_op_log_from_db(100), -5, "T move failure propagates");
	check_int(move_calls, 1, "T move failure attempted");
	check_int(lock_calls, 2, "T move failure locks source and destination");
	check_int(unlock_calls, 2, "T move failure unlocks both");
	check_int(unlock_sids[0], 2, "T move failure unlocks destination");
	check_int(unlock_sids[1], 1, "T move failure unlocks source");
	check_int(set_op_mid_calls, 0, "T move failure keeps watermark");

	reset_state();
	section_add_slot(0, 1, 1, 0);
	section_add_slot(1, 2, 1, 0);
	add_article_flags(24, 1, 1, 0, 0, 0, 0, 0, 100);
	unlock_fail_sid = 2;
	unlock_fail_rc = -8;
	push_op_row(32, 24, 'T');
	push_t_row("2");
	check_int(apply_article_op_log_from_db(100), -1, "T destination unlock failure propagates");
	check_int(move_calls, 1, "T destination unlock failure moved article");
	check_int(unlock_calls, 2, "T destination unlock failure unlocks both");
	check_int(unlock_sids[0], 2, "T destination unlock failure unlocks destination first");
	check_int(unlock_sids[1], 1, "T destination unlock failure unlocks source next");
	check_int(set_op_mid_calls, 0, "T destination unlock failure keeps watermark");

	// C operations
	reset_state();
	section_add(1, 1, 0);
	add_article_flags(25, 1, 1, 0, 0, 0, 0, 0, 100);
	push_op_row(40, 25, 'C');
	fake_mysql_push_result(3);
	fake_mysql_result_row(&fake_mysql.results[fake_mysql.response_count - 1], "601", "12", "c1.txt");
	{
		FAKE_MYSQL_RESULT *res = &fake_mysql.results[fake_mysql.response_count - 1];

		fake_mysql_result_row(res, "602", "34", "c2.txt");
	}
	check_int(apply_article_op_log_from_db(100), 1, "C updates attachment count");
	check_int(article_block_find_by_aid(25)->attachment_count, 2, "C sets article attachment count");
	check_int(meta_update_hist_aid[0], 25, "C meta update aid");
	check_int(meta_update_hist_count[0], 2, "C meta update count");
	check_str(meta_update_hist_first[0], "c1.txt", "C meta update filename");
	check_int(cache_calls, 0, "C does not regenerate article cache");
	check_query_has(1, "ref_AID = 25", "C upload query");
	check_int(last_op_mid, 40, "C advances watermark");

	reset_state();
	section_add(1, 1, 0);
	add_article_flags(25, 1, 1, 0, 0, 0, 0, 0, 100);
	push_op_row(40, 25, 'C');
	fake_mysql_push_fail();
	check_int(apply_article_op_log_from_db(100), -5, "C query failure returns -5");
	check_int(article_block_find_by_aid(25)->attachment_count, 0, "C query failure keeps count");
	check_int(meta_update_calls, 0, "C query failure skips meta");
	check_int(set_op_mid_calls, 0, "C query failure keeps watermark");

	reset_state();
	section_add(1, 1, 0);
	add_article_flags(25, 1, 1, 0, 0, 0, 0, 0, 100);
	push_op_row(40, 25, 'C');
	fake_mysql_push_null();
	check_int(apply_article_op_log_from_db(100), -5, "C NULL result returns -5");
	check_int(meta_update_calls, 0, "C NULL result skips meta");

	reset_state();
	section_add(1, 1, 0);
	add_article_flags(25, 1, 1, 0, 0, 0, 0, 0, 100);
	meta_update_fail_aid = 25;
	push_op_row(40, 25, 'C');
	fake_mysql_push_result(3);
	fake_mysql_result_row(&fake_mysql.results[fake_mysql.response_count - 1], "601", "12", "c1.txt");
	check_int(apply_article_op_log_from_db(100), -5, "C meta update failure returns -5");
	check_int(article_block_find_by_aid(25)->attachment_count, 1, "C meta failure still updates article count");
	check_int(meta_update_calls, 1, "C meta failure attempted");
	check_int(set_op_mid_calls, 0, "C meta failure keeps watermark");

	reset_state();
	section_add(1, 1, 0);
	add_article_flags(25, 1, 1, 0, 0, 0, 0, 0, 100);
	text_meta_add_fail_at = 0;
	push_op_row(40, 25, 'C');
	fake_mysql_push_result(3);
	fake_mysql_result_row(&fake_mysql.results[fake_mysql.response_count - 1], "601", "12", "c1.txt");
	check_int(apply_article_op_log_from_db(100), -5, "C attachment add failure returns -5");
	check_int(article_block_find_by_aid(25)->attachment_count, 0, "C add failure keeps attachment count");
	check_int(meta_update_calls, 0, "C add failure skips meta");

	// Section switching
	reset_state();
	section_add_slot(0, 1, 1, 0);
	section_add_slot(1, 2, 1, 0);
	add_article_flags(1, 1, 1, 0, 0, 0, 0, 0, 100);
	add_article_flags(2, 2, 1, 0, 0, 0, 0, 0, 100);
	{
		FAKE_MYSQL_RESULT *res = fake_mysql_push_result(3);

		fake_mysql_result_row(res, "50", "1", "L");
		fake_mysql_result_row(res, "51", "2", "U");
	}
	check_int(apply_article_op_log_from_db(100), 2, "apply ops across sections");
	check_int(lock_calls, 2, "cross-section locks twice");
	check_int(lock_sids[0], 1, "cross-section first lock sid");
	check_int(lock_sids[1], 2, "cross-section second lock sid");
	check_int(unlock_calls, 2, "cross-section unlocks twice");
	check_int(unlock_sids[0], 1, "cross-section first unlock sid");
	check_int(unlock_sids[1], 2, "cross-section second unlock sid");
	check_int(last_op_mid, 51, "cross-section advances watermark");

	reset_state();
	section_add_slot(0, 1, 1, 0);
	section_add_slot(1, 2, 1, 0);
	add_article_flags(1, 1, 1, 0, 0, 0, 0, 0, 100);
	add_article_flags(2, 2, 1, 0, 0, 0, 0, 0, 100);
	unlock_fail_sid = 1;
	unlock_fail_rc = -9;
	{
		FAKE_MYSQL_RESULT *res = fake_mysql_push_result(3);

		fake_mysql_result_row(res, "50", "1", "L");
		fake_mysql_result_row(res, "51", "2", "U");
	}
	check_int(apply_article_op_log_from_db(100), -9, "cross-section unlock failure propagates");
	check_int(last_op_mid, 50, "cross-section unlock failure keeps prior watermark");
	check_int(lock_calls, 1, "cross-section unlock failure stops before second lock");
	check_int(unlock_calls, 2, "cross-section unlock failure tries source twice");
	check_int(unlock_sids[0], 1, "cross-section unlock failure first unlock");
	check_int(unlock_sids[1], 1, "cross-section unlock failure cleanup unlock");
}

static void test_load_unread_mail_helper(void)
{
	int32_t wm;

	printf("Testing #6: load_unread_mail_from_db ...\n");
	reset_state();
	db_open_null = 1;
	wm = 0;
	check_int(load_unread_mail_from_db(1, &wm), -1, "mail helper db_open failure returns -1");
	check_int(mail_all_calls, 0, "mail helper db_open failure skips load_all");

	reset_state();
	wm = 0;
	mail_all_rc = 0;
	mail_all_watermark = 77;
	check_int(load_unread_mail_from_db(1, &wm), 0, "mail helper load_all succeeds");
	check_int(mail_all_calls, 1, "mail helper load_all called");
	check_int(mail_inc_calls, 0, "mail helper load_all skips incremental");
	check_int(wm, 77, "mail helper load_all updates watermark");
	check_int(fake_mysql.close_count, 1, "mail helper load_all closes db");

	reset_state();
	wm = 0;
	mail_all_rc = -4;
	check_int(load_unread_mail_from_db(1, &wm), -4, "mail helper load_all failure returns error");
	check_int(wm, 0, "mail helper load_all failure leaves watermark");
	check_int(log_count > 0 ? 1 : 0, 1, "mail helper load_all failure logged");
	check_int(fake_mysql.close_count, 1, "mail helper load_all failure closes db");

	reset_state();
	wm = 0;
	mail_inc_rc = 0;
	mail_inc_watermark = 88;
	check_int(load_unread_mail_from_db(0, &wm), 0, "mail helper incremental succeeds");
	check_int(mail_inc_calls, 1, "mail helper incremental called");
	check_int(mail_all_calls, 0, "mail helper incremental skips load_all");
	check_int(wm, 88, "mail helper incremental updates watermark");
	check_int(fake_mysql.close_count, 1, "mail helper incremental closes db");

	reset_state();
	wm = 0;
	mail_inc_rc = -3;
	check_int(load_unread_mail_from_db(0, &wm), -3, "mail helper incremental failure returns error");
	check_int(wm, 0, "mail helper incremental failure leaves watermark");
	check_int(log_count > 0 ? 1 : 0, 1, "mail helper incremental failure logged");
	check_int(fake_mysql.close_count, 1, "mail helper incremental failure closes db");
}

static void test_wrappers(void)
{
	time_t t_old;

	printf("Testing #7: loader wrappers ...\n");
	reset_state();
	op_log_blocked_mid = 9;
	op_log_blocked_ticks = 7;
	mail_unread_loaded = 1;
	mail_unread_watermark = 5;
	tm_user_list_reload = 0;
	tm_user_online_list_reload = 0;
	check_int(backend_leafok_loader_init(), 0, "loader init returns 0");
	check_int(op_log_blocked_mid, 0, "loader init clears blocked mid");
	check_int(op_log_blocked_ticks, 0, "loader init clears blocked ticks");
	check_int(mail_unread_loaded, 0, "loader init clears mail loaded");
	check_int(mail_unread_watermark, 0, "loader init clears mail watermark");
	check_int(tm_user_list_reload > 0, 1, "loader init sets user list timer");
	check_int(tm_user_online_list_reload == tm_user_list_reload ? 1 : 0, 1, "loader init aligns online timer");
	backend_leafok_loader_cleanup();

	reset_state();
	user_reload_all_rc = -1;
	check_int(backend_leafok_loader_initial_sync(), -1, "initial sync all-user reload failure");
	check_int(user_reload_all_calls, 1, "initial sync all-user reload attempted");
	check_int(user_reload_online_calls, 0, "initial sync all-user failure skips online");
	check_int(db_open_calls, 0, "initial sync all-user failure skips db");

	reset_state();
	user_reload_online_rc = -1;
	check_int(backend_leafok_loader_initial_sync(), -1, "initial sync online-user reload failure");
	check_int(user_reload_all_calls, 1, "initial sync online failure calls all-user");
	check_int(user_reload_online_calls, 1, "initial sync online failure calls online-user");
	check_int(db_open_calls, 0, "initial sync online failure skips db");

	reset_state();
	block_last_aid_value = 7;
	block_count_override = 3;
	fake_mysql_push_fail();
	fake_mysql_push_empty();
	check_int(backend_leafok_loader_initial_sync(), 0, "initial sync succeeds when op watermark fails");
	check_int(user_reload_all_calls, 1, "initial sync success reloads all users");
	check_int(user_reload_online_calls, 1, "initial sync success reloads online users");
	check_int(user_stat_calls, 1, "initial sync updates user stat");
	check_int(fake_mysql.query_count, 2, "initial sync runs seed and append queries");
	check_query_has(1, "WHERE bbs.AID >= 1 ORDER BY bbs.AID LIMIT 1000", "initial sync append query");
	check_int(fake_mysql.close_count, 2, "initial sync closes both db connections");
	check_int(log_count > 0 ? 1 : 0, 1, "initial sync logs failures/status");

	reset_state();
	block_last_aid_value = 7;
	block_count_override = 3;
	fake_mysql_push_result(1);
	fake_mysql_result_row(&fake_mysql.results[fake_mysql.response_count - 1], "5");
	fake_mysql_push_empty();
	check_int(backend_leafok_loader_initial_sync(), 0, "initial sync seeds op watermark");
	check_int(last_op_mid, 5, "initial sync seed updates watermark");
	check_int(set_op_mid_calls, 1, "initial sync seed sets watermark once");
	check_int(user_stat_calls, 1, "initial sync seeded logs user stat");

	reset_state();
	block_last_aid_value = 7;
	fake_mysql_push_result(1);
	fake_mysql_result_row(&fake_mysql.results[fake_mysql.response_count - 1], "5");
	fake_mysql_push_fail();
	check_int(backend_leafok_loader_initial_sync(), -2, "initial sync append failure returns error");
	check_int(block_last_aid_value, 7, "initial sync append failure leaves last aid");
	check_int(user_stat_calls, 0, "initial sync append failure skips user stat");
	check_int(fake_mysql.close_count, 2, "initial sync append failure closes both db");

	reset_state();
	block_last_aid_value = 7;
	fake_mysql_push_empty();
	fake_mysql_push_empty();
	user_stat_rc = -3;
	check_int(backend_leafok_loader_initial_sync(), -3, "initial sync user stat failure propagates");
	check_int(user_stat_calls, 1, "initial sync user stat failure attempted");
	check_int(fake_mysql.close_count, 2, "initial sync user stat failure closes both db");

	// Poll: first pass loads all mail and scans append/op logs
	reset_state();
	block_last_aid_value = 10;
	block_count_override = 5;
	last_op_mid = 11;
	mail_all_rc = 0;
	mail_all_watermark = 77;
	fake_mysql_push_empty();
	fake_mysql_push_empty();
	check_int(backend_leafok_loader_poll(), BBS_BACKEND_LOADER_POLL_OK, "first poll returns OK");
	check_int(mail_all_calls, 1, "first poll loads all mail");
	check_int(mail_inc_calls, 0, "first poll skips incremental mail");
	check_int(mail_unread_loaded, 1, "first poll marks mail loaded");
	check_int(mail_unread_watermark, 77, "first poll stores mail watermark");
	check_int(fake_mysql.query_count, 2, "first poll runs append and op queries");
	check_query_has(0, "WHERE bbs.AID >= 11 ORDER BY bbs.AID LIMIT 1000", "first poll append query");
	check_query_has(1, "WHERE MID > 11 AND type NOT IN ('A') ORDER BY MID LIMIT 1000", "first poll op query");
	check_int(db_open_calls, 3, "first poll opens mail, append and op dbs");
	check_int(fake_mysql.close_count, 3, "first poll closes all dbs");
	check_int(user_reload_all_calls, 0, "first poll timers not due all-user");
	check_int(user_reload_online_calls, 0, "first poll timers not due online");

	reset_state();
	mail_unread_loaded = 1;
	mail_inc_rc = -1;
	fake_mysql_push_empty();
	fake_mysql_push_empty();
	check_int(backend_leafok_loader_poll(), BBS_BACKEND_LOADER_POLL_OK, "poll incremental mail failure succeeds");
	check_int(mail_inc_calls, 1, "poll incremental mail called");
	check_int(mail_all_calls, 0, "poll incremental mail skips load_all");
	check_int(log_count > 0 ? 1 : 0, 1, "incremental mail failure logged");

	reset_state();
	mail_unread_loaded = 1;
	section_add(1, 1, 0);
	block_count_override = 0;
	last_op_mid = 0;
	push_article(10, 0, 99, 100, 1, 0, 0, 0, 0, 0, "T10", "1.2.3.4", "c10");
	fake_mysql_push_empty();
	check_int(backend_leafok_loader_poll(), BBS_BACKEND_LOADER_POLL_RELOAD_SECTIONS, "poll append unknown section triggers reload");
	check_int(fake_mysql.query_count, 2, "poll append unknown section still checks op log");
	check_int(append_calls, 0, "poll unknown section skips append");
	check_int(lock_calls, 0, "poll unknown section locks nothing");
	check_int(log_count > 0 ? 1 : 0, 1, "poll append unknown section logged");

	reset_state();
	mail_unread_loaded = 1;
	block_count_override = 0;
	last_op_mid = 4;
	block_add_article(50)->sid = 99;
	fake_mysql_push_empty();
	fake_mysql_push_result(3);
	fake_mysql_result_row(&fake_mysql.results[fake_mysql.response_count - 1], "5", "50", "D");
	check_int(backend_leafok_loader_poll(), BBS_BACKEND_LOADER_POLL_RELOAD_SECTIONS, "poll op unknown section triggers reload");
	check_int(fake_mysql.query_count, 2, "poll op unknown section runs append and op queries");
	check_int(last_op_mid, 4, "poll op unknown section keeps watermark");
	check_int(lock_calls, 0, "poll op unknown section locks nothing");
	check_int(log_count > 0 ? 1 : 0, 1, "poll op unknown section logged");

	reset_state();
	mail_unread_loaded = 1;
	block_count_override = 0;
	fake_mysql_push_empty();
	SYS_server_exit = 1;
	check_int(backend_leafok_loader_poll(), BBS_BACKEND_LOADER_POLL_OK, "poll shutdown before op returns OK");
	check_int(fake_mysql.query_count, 1, "poll shutdown before op skips op query");
	check_int(mail_inc_calls, 1, "poll shutdown before op still polls mail");
	check_int(user_reload_all_calls, 0, "poll shutdown before op skips user reload");

	reset_state();
	mail_unread_loaded = 1;
	block_count_override = 0;
	push_article(10, 0, 99, 100, 1, 0, 0, 0, 0, 0, "T10", "1.2.3.4", "c10");
	SYS_server_exit = 1;
	check_int(backend_leafok_loader_poll(), BBS_BACKEND_LOADER_POLL_OK, "poll shutdown before article processing returns OK");
	check_int(fake_mysql.query_count, 1, "poll shutdown before article processing skips op query");
	check_int(append_calls, 0, "poll shutdown before article processing skips append");

	reset_state();
	mail_unread_loaded = 1;
	block_count_override = 0;
	last_op_mid = 0;
	t_old = time(NULL) - 100;
	tm_user_list_reload = t_old;
	tm_user_online_list_reload = t_old;
	fake_mysql_push_empty();
	fake_mysql_push_empty();
	check_int(backend_leafok_loader_poll(), BBS_BACKEND_LOADER_POLL_OK, "poll due timers succeeds");
	check_int(user_reload_all_calls, 1, "poll due timer reloads all users");
	check_int(user_reload_online_calls, 1, "poll due timer reloads online users");
	check_int(user_stat_calls, 1, "poll due timer updates user stat");
	check_int(user_reload_seq_len, 2, "poll due timers perform two reloads");
	check_int(user_reload_seq[0], 0, "poll due timer all-user first");
	check_int(user_reload_seq[1], 1, "poll due timer online-user second");
	check_int(tm_user_list_reload > t_old ? 1 : 0, 1, "poll due timer advances user list timer");
	check_int(tm_user_online_list_reload > t_old ? 1 : 0, 1, "poll due timer advances online timer");

	reset_state();
	mail_unread_loaded = 1;
	block_count_override = 0;
	last_op_mid = 0;
	tm_user_list_reload = time(NULL) - 100;
	tm_user_online_list_reload = time(NULL) - 100;
	user_reload_all_rc = -1;
	user_reload_online_rc = -1;
	user_stat_rc = -1;
	fake_mysql_push_empty();
	fake_mysql_push_empty();
	check_int(backend_leafok_loader_poll(), BBS_BACKEND_LOADER_POLL_OK, "poll due timer failures still succeed");
	check_int(user_reload_all_calls, 1, "poll timer failure calls all-user");
	check_int(user_reload_online_calls, 1, "poll timer failure calls online-user");
	check_int(user_stat_calls, 1, "poll timer failure calls user stat");
	check_int(log_count >= 3 ? 1 : 0, 1, "poll timer failures logged");

	reset_state();
	mail_unread_loaded = 1;
	block_count_override = 0;
	last_op_mid = 0;
	tm_user_list_reload = time(NULL);
	tm_user_online_list_reload = time(NULL);
	fake_mysql_push_empty();
	fake_mysql_push_empty();
	check_int(backend_leafok_loader_poll(), BBS_BACKEND_LOADER_POLL_OK, "poll timers not due succeeds");
	check_int(user_reload_all_calls, 0, "poll timers not due skips all-user");
	check_int(user_reload_online_calls, 0, "poll timers not due skips online-user");
	check_int(user_stat_calls, 0, "poll timers not due skips user stat");
}

int main(void)
{
	test_load_section_config();
	test_append_articles();
	test_attachment_helpers();
	test_set_last_op_watermark();
	test_apply_op_log();
	test_load_unread_mail_helper();
	test_wrappers();

	printf("backend_leafok_loader: %d of %d checks passed\n", check_count - failed_count, check_count);
	return failed_count == 0 ? 0 : 1;
}
