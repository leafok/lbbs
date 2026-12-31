/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * test_backend_phpbb_loader
 *   - tester for phpBB snapshot/change loader projection logic
 *
 * Copyright (C) 2004-2005, 2025-2026  Ling YE <leaflet@leafok.com>
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "article_cache.h"
#include "backend_phpbb_loader.h"
#include "backend_phpbb_section.h"
#include "backend_phpbb_text.h"
#include "bbs.h"
#include "common.h"
#include "ip_mask.h"
#include "log.h"
#include "section_list.h"
#include "user_priv.h"
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include <backend_phpbb_loader.c>

struct bbs_backend_phpbb
{
	int marker;
};

static struct bbs_backend_phpbb test_backend;

char BBS_phpbb_worker[BBS_backend_path_max_len];
char BBS_phpbb_root[BBS_backend_path_max_len];
char BBS_phpbb_daemon[BBS_backend_path_max_len];
int BBS_phpbb_batch_limit = BBS_phpbb_batch_limit_default;
int BBS_phpbb_worker_count = BBS_phpbb_worker_count_default;
const int BBS_user_list_load_interval = 60;
const int BBS_user_online_list_load_interval = 5;
char VAR_ARTICLE_CACHE_DIR[] = "var/articles";

#define MAX_FAKE_SECTIONS 8
#define MAX_FAKE_ARTICLES 64
#define MAX_BATCH_RECORDS 10
#define MAX_BATCHES 4
#define MAX_CALL_LOG 16

static SECTION_LIST fake_sections[MAX_FAKE_SECTIONS];
static int fake_section_count;
static ARTICLE fake_articles[MAX_FAKE_ARTICLES];
static int fake_article_count;

static int check_count = 0;
static int failed_count = 0;

typedef struct batch_t
{
	BBS_BACKEND_ARTICLE recs[MAX_BATCH_RECORDS];
	int count;
	char next_cursor[16];
	int has_more;
} BATCH;

static BATCH snapshot_batches[MAX_BATCHES];
static int snapshot_batch_count;
static BATCH changes_batches[MAX_BATCHES];
static int changes_batch_count;

static int create_fail = 0;
static int create_calls = 0;
static int destroy_calls = 0;
static int boards_rc = 0;
static int boards_calls = 0;
static int32_t boards_last_uid = -1;
static char boards_last_ip[64];
static int cursor_fail = 0;
static int cursor_calls = 0;
static char cursor_value[64];

static int user_list_reload_calls = 0;
static int user_online_list_reload_calls = 0;
static int user_list_reload_rc = 0;
static int user_online_list_reload_rc = 0;
static int reload_seq[8];
static int reload_seq_len = 0;
static BBS_BACKEND_PHPBB *user_list_backend_override = NULL;
static int user_list_backend_set_calls = 0;
static int log_count = 0;

static BBS_BACKEND_BOARD board_script[8];
static int board_script_count = 0;

static int snapshot_calls = 0;
static int snapshot_fail_at = 0;
static char snapshot_cursor_log[MAX_CALL_LOG][64];
static int snapshot_limit_log[MAX_CALL_LOG];
static int changes_calls = 0;
static int changes_fail_at = 0;
static char changes_cursor_log[MAX_CALL_LOG][64];
static int changes_limit_log[MAX_CALL_LOG];

static int section_create_calls = 0;
static int section_update_calls = 0;
static int section_create_fail = 0;
static int section_update_fail = 0;
static int section_lock_calls = 0;
static int section_unlock_calls = 0;
static int section_lock_depth = 0;
static int section_update_unlocked_calls = 0;
static int global_lock_calls = 0;
static int global_unlock_calls = 0;
static int global_lock_fail = 0;
static int order_rebuild_calls = 0;
static int order_rebuild_rc = 0;
static int order_rebuild_global_locked = 0;
static SECTION_CLASS test_classes[BBS_max_class];
static int test_class_count = 0;
static int section_lock_fail = 0;
static int unlock_fail = 0;

static int append_calls = 0;
static int append_fail = 0;
static int move_topic_calls = 0;
static int move_topic_fail = 0;
static int32_t move_topic_src_log[MAX_CALL_LOG];
static int32_t move_topic_dest_log[MAX_CALL_LOG];
static int32_t move_topic_aid_log[MAX_CALL_LOG];
static int set_visible_calls = 0;
static int set_visible_fail = 0;
static int32_t set_visible_aid_log[MAX_CALL_LOG];
static int set_visible_value_log[MAX_CALL_LOG];
static int calculate_page_calls = 0;
static int32_t calculate_page_aid_log[MAX_CALL_LOG];
static int update_ontop_calls = 0;

static int move_article_calls = 0;
static int move_article_fail_at = 0;
static int32_t move_article_src_log[MAX_CALL_LOG];
static int32_t move_article_dest_log[MAX_CALL_LOG];
static int32_t move_article_aid_log[MAX_CALL_LOG];
static int32_t move_article_tid_log[MAX_CALL_LOG];
static int reroot_calls = 0;
static int reroot_fail = 0;
static int32_t reroot_aid_log[MAX_CALL_LOG];
static int promote_calls = 0;
static int promote_fail = 0;
static int32_t promote_aid_log[MAX_CALL_LOG];
static int merge_calls = 0;
static int merge_fail = 0;
static int32_t merge_dest_log[MAX_CALL_LOG];
static int32_t merge_src_log[MAX_CALL_LOG];

static int cache_calls = 0;
static int32_t cache_fail_aid = -1;
static struct
{
	int32_t aid;
	int32_t cid;
	int32_t sid;
	char content[128];
	char sub_ip[64];
} cache_log[MAX_CALL_LOG];
static int text_calls = 0;

#define MAX_FAKE_METAS 16

static TEXT_META fake_metas[MAX_FAKE_METAS];
static int32_t fake_meta_cids[MAX_FAKE_METAS];
static int fake_meta_count = 0;
static int meta_load_calls = 0;
static int meta_update_calls = 0;
static int meta_update_fail = 0;
static struct
{
	int32_t aid;
	int32_t cid;
	int count;
	int32_t file_aid[TEXT_META_MAX_ATTACHMENTS];
	long size[TEXT_META_MAX_ATTACHMENTS];
	char filename[TEXT_META_MAX_ATTACHMENTS][TEXT_META_FILENAME_MAX_LEN + 1];
} meta_update_log[MAX_CALL_LOG];

static int check_int(long actual, long expected, const char *what)
{
	check_count++;
	if (actual != expected)
	{
		failed_count++;
		printf("FAILED: %s = %ld, expected %ld\n", what, actual, expected);
	}
	return actual == expected;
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

static void check_true(int ok, const char *what)
{
	check_count++;
	if (!ok)
	{
		failed_count++;
		printf("FAILED: %s\n", what);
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

static SECTION_LIST *fake_add_section(int32_t sid, const char *name)
{
	SECTION_LIST *p;

	if (fake_section_count >= MAX_FAKE_SECTIONS)
	{
		return NULL;
	}
	p = &fake_sections[fake_section_count++];
	memset(p, 0, sizeof(*p));
	p->sid = sid;
	p->enable = 1;
	snprintf(p->sname, sizeof(p->sname), "%s", name);
	return p;
}

static ARTICLE *fake_find_article(int32_t aid)
{
	int i;

	for (i = 0; i < fake_article_count; i++)
	{
		if (fake_articles[i].aid == aid)
		{
			return &fake_articles[i];
		}
	}
	return NULL;
}

static ARTICLE *fake_add_article(int32_t aid, int32_t tid, int32_t sid, int visible, int ontop,
								 const char *title)
{
	ARTICLE *p;

	if (fake_article_count >= MAX_FAKE_ARTICLES)
	{
		return NULL;
	}
	p = &fake_articles[fake_article_count++];
	memset(p, 0, sizeof(*p));
	p->aid = aid;
	p->tid = tid;
	p->sid = sid;
	p->cid = phpbb_make_cid(aid, "old");
	p->uid = 7;
	p->visible = (int8_t)visible;
	p->ontop = (int8_t)ontop;
	p->lock = 0;
	snprintf(p->title, sizeof(p->title), "%s", title);
	snprintf(p->username, sizeof(p->username), "olduser");
	snprintf(p->nickname, sizeof(p->nickname), "OldUser");
	p->sub_dt = 100;
	p->p_topic_prior = p;
	p->p_topic_next = p;
	return p;
}

static BBS_BACKEND_ARTICLE rec_article(int64_t aid, int64_t parent, int64_t board, int visible,
									   int lock, int ontop, const char *title, const char *author,
									   const char *ip, const char *rev, const char *content,
									   const char *action, const char *entity)
{
	BBS_BACKEND_ARTICLE r;

	memset(&r, 0, sizeof(r));
	snprintf(r.record_type, sizeof(r.record_type), "article");
	r.article_id = aid;
	r.thread_id = parent;
	r.board_id = board;
	r.parent_post_id = parent;
	r.sub_dt = 1000 + aid;
	r.poster_id = (int32_t)(aid % 1000 + 1);
	r.visible = visible;
	r.lock = lock;
	r.ontop = ontop;
	r.post_visibility = visible;
	r.topic_visibility = visible;
	snprintf(r.title, sizeof(r.title), "%s", title != NULL ? title : "");
	snprintf(r.author, sizeof(r.author), "%s", author != NULL ? author : "");
	snprintf(r.sub_ip, sizeof(r.sub_ip), "%s", ip != NULL ? ip : "");
	snprintf(r.revision, sizeof(r.revision), "%s", rev != NULL ? rev : "");
	r.content = content;
	snprintf(r.action, sizeof(r.action), "%s", action != NULL ? action : "");
	snprintf(r.entity, sizeof(r.entity), "%s", entity != NULL ? entity : "post");
	return r;
}

static BBS_BACKEND_ARTICLE rec_change(int64_t aid, const char *action, const char *entity)
{
	BBS_BACKEND_ARTICLE r;

	memset(&r, 0, sizeof(r));
	snprintf(r.record_type, sizeof(r.record_type), "change");
	r.article_id = aid;
	r.action[0] = '\0';
	snprintf(r.action, sizeof(r.action), "%s", action != NULL ? action : "");
	snprintf(r.entity, sizeof(r.entity), "%s", entity != NULL ? entity : "post");
	return r;
}

static void rec_add_attachment(BBS_BACKEND_ARTICLE *r, int64_t attach_id,
							   const char *filename, int64_t size)
{
	int idx;

	if (r->attachment_count >= BBS_BACKEND_ATTACHMENT_MAX)
	{
		return;
	}
	idx = r->attachment_count++;
	r->attachments[idx].attach_id = attach_id;
	r->attachments[idx].size = size;
	snprintf(r->attachments[idx].filename, sizeof(r->attachments[idx].filename),
			 "%s", filename != NULL ? filename : "");
}

static TEXT_META *fake_meta_find(int32_t cid, int create)
{
	int i;

	for (i = 0; i < fake_meta_count; i++)
	{
		if (fake_meta_cids[i] == cid)
		{
			return &fake_metas[i];
		}
	}
	if (!create || fake_meta_count >= MAX_FAKE_METAS)
	{
		return NULL;
	}
	i = fake_meta_count++;
	fake_meta_cids[i] = cid;
	memset(&fake_metas[i], 0, sizeof(fake_metas[i]));
	return &fake_metas[i];
}

static void fake_meta_add(TEXT_META *meta, int32_t file_aid, long size, const char *filename)
{
	TEXT_META_ATTACHMENT *att;

	if (meta == NULL || meta->attachment_count >= TEXT_META_MAX_ATTACHMENTS)
	{
		return;
	}
	att = &meta->attachments[meta->attachment_count++];
	att->file_aid = file_aid;
	att->size = size;
	snprintf(att->filename, sizeof(att->filename), "%s", filename != NULL ? filename : "");
}

static void batch_end(BATCH *b, const char *cursor, int has_more)
{
	snprintf(b->next_cursor, sizeof(b->next_cursor), "%s", cursor);
	b->has_more = has_more;
}

static void add_board(int32_t id, int32_t parent, int type, int can_read, int can_post,
					  int can_reply, int can_moderate, const char *name)
{
	BBS_BACKEND_BOARD *b = &board_script[board_script_count++];

	memset(b, 0, sizeof(*b));
	b->board_id = id;
	b->parent_id = parent;
	b->type = type;
	b->status = 1;
	b->article_count = 10;
	b->can_read = can_read;
	b->can_post = can_post;
	b->can_reply = can_reply;
	b->can_moderate = can_moderate;
	snprintf(b->name, sizeof(b->name), "%s", name);
}

static void set_last_board_title(const char *title)
{
	BBS_BACKEND_BOARD *b = &board_script[board_script_count - 1];
	snprintf(b->title, sizeof(b->title), "%s", title != NULL ? title : "");
}

static void set_last_board_moderators(const char *m1, const char *m2, const char *m3)
{
	BBS_BACKEND_BOARD *b = &board_script[board_script_count - 1];
	const char *names[3];
	int i;

	names[0] = m1;
	names[1] = m2;
	names[2] = m3;
	b->moderator_count = 0;
	for (i = 0; i < 3; i++)
	{
		if (names[i] == NULL)
		{
			continue;
		}
		snprintf(b->moderators[b->moderator_count], sizeof(b->moderators[0]), "%s", names[i]);
		b->moderator_count++;
	}
}

static void reset_fake(void)
{
	int i;

	memset(fake_sections, 0, sizeof(fake_sections));
	fake_section_count = 0;
	memset(fake_articles, 0, sizeof(fake_articles));
	fake_article_count = 0;
	memset(snapshot_batches, 0, sizeof(snapshot_batches));
	snapshot_batch_count = 0;
	memset(changes_batches, 0, sizeof(changes_batches));
	changes_batch_count = 0;
	create_fail = 0;
	create_calls = 0;
	destroy_calls = 0;
	boards_rc = 0;
	boards_calls = 0;
	boards_last_uid = -1;
	boards_last_ip[0] = '\0';
	cursor_fail = 0;
	cursor_calls = 0;
	strncpy(cursor_value, "0", sizeof(cursor_value) - 1);
	memset(board_script, 0, sizeof(board_script));
	board_script_count = 0;
	user_list_reload_calls = 0;
	user_online_list_reload_calls = 0;
	user_list_reload_rc = 0;
	user_online_list_reload_rc = 0;
	memset(reload_seq, 0, sizeof(reload_seq));
	reload_seq_len = 0;
	user_list_backend_override = NULL;
	user_list_backend_set_calls = 0;
	log_count = 0;
	snapshot_calls = 0;
	snapshot_fail_at = 0;
	memset(snapshot_cursor_log, 0, sizeof(snapshot_cursor_log));
	memset(snapshot_limit_log, 0, sizeof(snapshot_limit_log));
	changes_calls = 0;
	changes_fail_at = 0;
	memset(changes_cursor_log, 0, sizeof(changes_cursor_log));
	memset(changes_limit_log, 0, sizeof(changes_limit_log));
	section_create_calls = 0;
	section_update_calls = 0;
	section_create_fail = 0;
	section_update_fail = 0;
	section_lock_calls = 0;
	section_unlock_calls = 0;
	section_lock_depth = 0;
	section_update_unlocked_calls = 0;
	global_lock_calls = 0;
	global_unlock_calls = 0;
	global_lock_fail = 0;
	order_rebuild_calls = 0;
	order_rebuild_rc = 0;
	order_rebuild_global_locked = 0;
	memset(test_classes, 0, sizeof(test_classes));
	test_class_count = 0;
	section_lock_fail = 0;
	unlock_fail = 0;
	append_calls = 0;
	append_fail = 0;
	move_topic_calls = 0;
	move_topic_fail = 0;
	set_visible_calls = 0;
	set_visible_fail = 0;
	calculate_page_calls = 0;
	update_ontop_calls = 0;
	move_article_calls = 0;
	move_article_fail_at = 0;
	reroot_calls = 0;
	reroot_fail = 0;
	promote_calls = 0;
	promote_fail = 0;
	merge_calls = 0;
	merge_fail = 0;
	cache_calls = 0;
	cache_fail_aid = -1;
	memset(cache_log, 0, sizeof(cache_log));
	memset(fake_metas, 0, sizeof(fake_metas));
	memset(fake_meta_cids, 0, sizeof(fake_meta_cids));
	fake_meta_count = 0;
	meta_load_calls = 0;
	meta_update_calls = 0;
	meta_update_fail = 0;
	memset(meta_update_log, 0, sizeof(meta_update_log));
	text_calls = 0;
	BBS_phpbb_batch_limit = BBS_phpbb_batch_limit_default;
	strncpy(BBS_phpbb_worker, "fake-worker", sizeof(BBS_phpbb_worker) - 1);
	strncpy(BBS_phpbb_root, "fake-root", sizeof(BBS_phpbb_root) - 1);
	for (i = 0; i < MAX_CALL_LOG; i++)
	{
		snapshot_cursor_log[i][0] = '\0';
		changes_cursor_log[i][0] = '\0';
		snapshot_limit_log[i] = 0;
		changes_limit_log[i] = 0;
		move_topic_src_log[i] = 0;
		move_topic_dest_log[i] = 0;
		move_topic_aid_log[i] = 0;
		set_visible_aid_log[i] = 0;
		set_visible_value_log[i] = 0;
		calculate_page_aid_log[i] = 0;
		move_article_src_log[i] = 0;
		move_article_dest_log[i] = 0;
		move_article_aid_log[i] = 0;
		move_article_tid_log[i] = 0;
		reroot_aid_log[i] = 0;
		promote_aid_log[i] = 0;
		merge_dest_log[i] = 0;
		merge_src_log[i] = 0;
	}
	phpbb_loader_backend = NULL;
	tm_user_list_reload = 0;
	tm_user_online_list_reload = 0;
	snprintf(phpbb_changes_cursor, sizeof(phpbb_changes_cursor), "0");
}

// ---- client stubs ----

BBS_BACKEND_PHPBB *bbs_backend_phpbb_create(const char *worker_path, const char *phpbb_root,
											const char *daemon_socket)
{
	(void)worker_path;
	(void)phpbb_root;
	(void)daemon_socket;
	create_calls++;
	if (create_fail)
	{
		return NULL;
	}
	test_backend.marker = 1;
	return &test_backend;
}

void bbs_backend_phpbb_destroy(BBS_BACKEND_PHPBB *backend)
{
	if (backend == &test_backend)
	{
		destroy_calls++;
	}
}

int bbs_backend_phpbb_boards(BBS_BACKEND_PHPBB *backend, int32_t uid, const char *client_ip,
							 bbs_backend_board_cb cb, void *ctx, int *count,
							 char *err, size_t err_len)
{
	int i;

	(void)backend;
	boards_calls++;
	boards_last_uid = uid;
	snprintf(boards_last_ip, sizeof(boards_last_ip), "%s", client_ip != NULL ? client_ip : "");
	if (boards_rc != 0)
	{
		snprintf(err, err_len, "boards_failed");
		return boards_rc;
	}
	for (i = 0; i < board_script_count; i++)
	{
		if (cb != NULL && cb(ctx, &board_script[i]) != 0)
		{
			snprintf(err, err_len, "callback_aborted");
			return -1;
		}
	}
	if (count != NULL)
	{
		*count = board_script_count;
	}
	return 0;
}

static int invoke_batch(BATCH *b, bbs_backend_article_cb cb, void *ctx,
						const char *cursor, char *next_cursor, size_t next_cursor_len,
						int *has_more, int *count, char *err, size_t err_len)
{
	int i;

	if (next_cursor != NULL && next_cursor_len > 0)
	{
		snprintf(next_cursor, next_cursor_len, "%s", b != NULL ? b->next_cursor : cursor);
	}
	if (has_more != NULL)
	{
		*has_more = b != NULL ? b->has_more : 0;
	}
	if (b == NULL)
	{
		if (count != NULL)
		{
			*count = 0;
		}
		return 0;
	}
	for (i = 0; i < b->count; i++)
	{
		if (cb != NULL && cb(ctx, &b->recs[i]) != 0)
		{
			snprintf(err, err_len, "callback_aborted");
			return -1;
		}
	}
	if (count != NULL)
	{
		*count = b->count;
	}
	return 0;
}

int bbs_backend_phpbb_snapshot(BBS_BACKEND_PHPBB *backend, const char *cursor, int limit,
							   bbs_backend_article_cb cb, void *ctx,
							   char *next_cursor, size_t next_cursor_len,
							   int *has_more, int *count, char *err, size_t err_len)
{
	int idx;

	(void)backend;
	snapshot_calls++;
	idx = snapshot_calls - 1;
	if (idx < MAX_CALL_LOG)
	{
		snprintf(snapshot_cursor_log[idx], sizeof(snapshot_cursor_log[idx]), "%s", cursor != NULL ? cursor : "");
		snapshot_limit_log[idx] = limit;
	}
	if (snapshot_fail_at > 0 && snapshot_calls == snapshot_fail_at)
	{
		snprintf(err, err_len, "snapshot failed");
		return -1;
	}
	return invoke_batch(idx < snapshot_batch_count ? &snapshot_batches[idx] : NULL,
						cb, ctx, cursor != NULL ? cursor : "", next_cursor, next_cursor_len,
						has_more, count, err, err_len);
}

int bbs_backend_phpbb_changes(BBS_BACKEND_PHPBB *backend, const char *cursor, int limit,
							  bbs_backend_article_cb cb, void *ctx,
							  char *next_cursor, size_t next_cursor_len,
							  int *has_more, int *count, char *err, size_t err_len)
{
	int idx;

	(void)backend;
	changes_calls++;
	idx = changes_calls - 1;
	if (idx < MAX_CALL_LOG)
	{
		snprintf(changes_cursor_log[idx], sizeof(changes_cursor_log[idx]), "%s", cursor != NULL ? cursor : "");
		changes_limit_log[idx] = limit;
	}
	if (changes_fail_at > 0 && changes_calls == changes_fail_at)
	{
		snprintf(err, err_len, "changes failed");
		return -1;
	}
	return invoke_batch(idx < changes_batch_count ? &changes_batches[idx] : NULL,
						cb, ctx, cursor != NULL ? cursor : "", next_cursor, next_cursor_len,
						has_more, count, err, err_len);
}

int bbs_backend_phpbb_cursor(BBS_BACKEND_PHPBB *backend, char *cursor, size_t cursor_len,
							 char *err, size_t err_len)
{
	(void)backend;
	cursor_calls++;
	if (cursor_fail)
	{
		snprintf(err, err_len, "cursor failed");
		return -1;
	}
	if (cursor != NULL && cursor_len > 0)
	{
		snprintf(cursor, cursor_len, "%s", cursor_value);
	}
	return 0;
}

void backend_phpbb_user_list_set_backend(BBS_BACKEND_PHPBB *backend)
{
	user_list_backend_override = backend;
	user_list_backend_set_calls++;
}

int user_list_reload(void)
{
	user_list_reload_calls++;
	if (reload_seq_len < 8)
	{
		reload_seq[reload_seq_len++] = 0;
	}
	return user_list_reload_rc;
}

int user_online_list_reload(void)
{
	user_online_list_reload_calls++;
	if (reload_seq_len < 8)
	{
		reload_seq[reload_seq_len++] = 1;
	}
	return user_online_list_reload_rc;
}

// ---- section list stubs ----

SECTION_LIST *section_list_find_by_sid(int32_t sid)
{
	int i;

	for (i = 0; i < fake_section_count; i++)
	{
		if (fake_sections[i].sid == sid)
		{
			return &fake_sections[i];
		}
	}
	return NULL;
}

SECTION_LIST *section_list_create(int32_t sid, const char *sname, const char *stitle, const char *master_list)
{
	SECTION_LIST *p;

	section_create_calls++;
	if (section_create_fail || section_list_find_by_sid(sid) != NULL)
	{
		return NULL;
	}
	p = fake_add_section(sid, sname);
	if (p == NULL)
	{
		return NULL;
	}
	snprintf(p->stitle, sizeof(p->stitle), "%s", stitle != NULL ? stitle : "");
	snprintf(p->master_list, sizeof(p->master_list), "%s", master_list != NULL ? master_list : "");
	return p;
}

int section_list_update(SECTION_LIST *p_section, const char *sname, const char *stitle, const char *master_list)
{
	section_update_calls++;
	if (section_lock_depth <= 0)
	{
		section_update_unlocked_calls++;
	}
	if (section_update_fail || p_section == NULL)
	{
		return -1;
	}
	snprintf(p_section->sname, sizeof(p_section->sname), "%s", sname != NULL ? sname : "");
	snprintf(p_section->stitle, sizeof(p_section->stitle), "%s", stitle != NULL ? stitle : "");
	snprintf(p_section->master_list, sizeof(p_section->master_list), "%s", master_list != NULL ? master_list : "");
	return 0;
}

int section_list_rw_lock(SECTION_LIST *p_section)
{
	if (p_section == NULL)
	{
		global_lock_calls++;
		return global_lock_fail ? -1 : 0;
	}
	section_lock_calls++;
	if (section_lock_fail)
	{
		return -1;
	}
	section_lock_depth++;
	return 0;
}

int section_list_rw_unlock(SECTION_LIST *p_section)
{
	if (p_section == NULL)
	{
		global_unlock_calls++;
	}
	else
	{
		section_unlock_calls++;
		if (section_lock_depth > 0)
		{
			section_lock_depth--;
		}
	}
	return unlock_fail ? -1 : 0;
}

int section_list_rebuild_order(void)
{
	order_rebuild_calls++;
	order_rebuild_global_locked = (global_lock_calls > global_unlock_calls ? 1 : 0);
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
	int ret = 0;
	int lock_ret;
	int i;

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
			snprintf(p_existing->name, sizeof(p_existing->name), "%s", classes[i].name);
			snprintf(p_existing->title, sizeof(p_existing->title), "%s", classes[i].title);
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
		ret = -1;
	}
	return ret;
}

ARTICLE *article_block_find_by_aid(int32_t aid)
{
	return fake_find_article(aid);
}

int section_list_update_article_ontop(SECTION_LIST *p_section, ARTICLE *p_article)
{
	(void)p_section;
	(void)p_article;
	update_ontop_calls++;
	return 0;
}

int section_list_move_topic(SECTION_LIST *p_section_src, SECTION_LIST *p_section_dest, int32_t aid)
{
	int i;
	int idx = move_topic_calls;
	ARTICLE *p;

	move_topic_calls++;
	if (idx < MAX_CALL_LOG)
	{
		move_topic_src_log[idx] = p_section_src != NULL ? p_section_src->sid : -1;
		move_topic_dest_log[idx] = p_section_dest != NULL ? p_section_dest->sid : -1;
		move_topic_aid_log[idx] = aid;
	}
	if (move_topic_fail)
	{
		return -1;
	}
	p = fake_find_article(aid);
	if (p == NULL)
	{
		return -1;
	}
	for (i = 0; i < fake_article_count; i++)
	{
		if (fake_articles[i].aid == aid || fake_articles[i].tid == aid)
		{
			fake_articles[i].sid = p_section_dest->sid;
		}
	}
	return 0;
}

int section_list_append_article(SECTION_LIST *p_section, const ARTICLE *p_article_src)
{
	ARTICLE *p;

	append_calls++;
	if (append_fail || fake_article_count >= MAX_FAKE_ARTICLES || p_article_src == NULL)
	{
		return -1;
	}
	p = &fake_articles[fake_article_count++];
	*p = *p_article_src;
	if (p_section != NULL)
	{
		p_section->article_count++;
		if (p->visible)
		{
			p_section->visible_article_count++;
		}
	}
	return 0;
}

int section_list_set_article_visible(SECTION_LIST *p_section, int32_t aid, int8_t visible)
{
	int idx = set_visible_calls;
	ARTICLE *p;

	(void)p_section;
	set_visible_calls++;
	if (idx < MAX_CALL_LOG)
	{
		set_visible_aid_log[idx] = aid;
		set_visible_value_log[idx] = visible;
	}
	if (set_visible_fail)
	{
		return -1;
	}
	p = fake_find_article(aid);
	if (p != NULL)
	{
		p->visible = visible;
	}
	return 0;
}

int section_list_calculate_page(SECTION_LIST *p_section, int32_t aid)
{
	int idx = calculate_page_calls;

	(void)p_section;
	calculate_page_calls++;
	if (idx < MAX_CALL_LOG)
	{
		calculate_page_aid_log[idx] = aid;
	}
	return 0;
}

// ---- phpBB topology/text/cache stubs ----

int backend_phpbb_move_article(SECTION_LIST *p_section_src, SECTION_LIST *p_section_dest,
							   int32_t aid, int32_t dest_tid)
{
	int idx = move_article_calls;
	ARTICLE *p;

	move_article_calls++;
	if (idx < MAX_CALL_LOG)
	{
		move_article_src_log[idx] = p_section_src != NULL ? p_section_src->sid : -1;
		move_article_dest_log[idx] = p_section_dest != NULL ? p_section_dest->sid : -1;
		move_article_aid_log[idx] = aid;
		move_article_tid_log[idx] = dest_tid;
	}
	if (move_article_fail_at > 0 && move_article_calls == move_article_fail_at)
	{
		return -1;
	}
	p = fake_find_article(aid);
	if (p == NULL)
	{
		return -1;
	}
	p->tid = dest_tid;
	if (p_section_dest != NULL)
	{
		p->sid = p_section_dest->sid;
	}
	return 0;
}

int backend_phpbb_reroot_topic(SECTION_LIST *p_section, int32_t new_root_aid)
{
	int idx = reroot_calls;
	ARTICLE *p;

	(void)p_section;
	reroot_calls++;
	if (idx < MAX_CALL_LOG)
	{
		reroot_aid_log[idx] = new_root_aid;
	}
	if (reroot_fail)
	{
		return -1;
	}
	p = fake_find_article(new_root_aid);
	if (p != NULL)
	{
		p->tid = 0;
	}
	return 0;
}

int backend_phpbb_promote_topic_root(SECTION_LIST *p_section, int32_t new_root_aid)
{
	int idx = promote_calls;
	ARTICLE *p;

	(void)p_section;
	promote_calls++;
	if (idx < MAX_CALL_LOG)
	{
		promote_aid_log[idx] = new_root_aid;
	}
	if (promote_fail)
	{
		return -1;
	}
	p = fake_find_article(new_root_aid);
	if (p != NULL)
	{
		p->tid = 0;
	}
	return 0;
}

int backend_phpbb_merge_topics(SECTION_LIST *p_section, int32_t dest_root_aid, int32_t src_root_aid)
{
	int idx = merge_calls;

	(void)p_section;
	merge_calls++;
	if (idx < MAX_CALL_LOG)
	{
		merge_dest_log[idx] = dest_root_aid;
		merge_src_log[idx] = src_root_aid;
	}
	return merge_fail ? -1 : 0;
}

int bbs_backend_phpbb_text_to_lml(const char *src, char *dst, size_t dst_size)
{
	text_calls++;
	if (dst != NULL && dst_size > 0)
	{
		snprintf(dst, dst_size, "LML:%s", src != NULL ? src : "");
	}
	return 0;
}

int article_cache_generate_all(const char *cache_dir, const ARTICLE *p_article, const SECTION_LIST *p_section,
							   const char *content, const char *sub_ip)
{
	int idx = cache_calls;

	(void)cache_dir;
	cache_calls++;
	if (idx < MAX_CALL_LOG)
	{
		cache_log[idx].aid = p_article != NULL ? p_article->aid : -1;
		cache_log[idx].cid = p_article != NULL ? p_article->cid : -1;
		cache_log[idx].sid = p_section != NULL ? p_section->sid : -1;
		snprintf(cache_log[idx].content, sizeof(cache_log[idx].content), "%s", content != NULL ? content : "");
		snprintf(cache_log[idx].sub_ip, sizeof(cache_log[idx].sub_ip), "%s", sub_ip != NULL ? sub_ip : "");
	}
	if (p_article != NULL && p_article->aid == cache_fail_aid)
	{
		return -1;
	}
	return 0;
}

int article_cache_load_meta(const char *cache_dir, const ARTICLE *p_article, TEXT_META *meta)
{
	TEXT_META *fake;

	(void)cache_dir;
	meta_load_calls++;
	if (p_article == NULL || meta == NULL)
	{
		return -1;
	}
	fake = fake_meta_find(p_article->cid, 0);
	if (fake == NULL)
	{
		return -2;
	}
	*meta = *fake;
	return 0;
}

int article_cache_update_meta_attachments(const char *cache_dir, const ARTICLE *p_article,
										   const TEXT_META_ATTACHMENT *attachments, int attachment_count)
{
	TEXT_META *fake;
	int idx = meta_update_calls;
	int i;

	(void)cache_dir;
	meta_update_calls++;
	if (idx < MAX_CALL_LOG)
	{
		meta_update_log[idx].aid = p_article != NULL ? p_article->aid : -1;
		meta_update_log[idx].cid = p_article != NULL ? p_article->cid : -1;
		meta_update_log[idx].count = attachment_count;
		for (i = 0; i < attachment_count && i < TEXT_META_MAX_ATTACHMENTS; i++)
		{
			meta_update_log[idx].file_aid[i] = attachments[i].file_aid;
			meta_update_log[idx].size[i] = attachments[i].size;
			snprintf(meta_update_log[idx].filename[i], sizeof(meta_update_log[idx].filename[i]),
					 "%s", attachments[i].filename);
		}
	}
	if (meta_update_fail)
	{
		return -1;
	}
	if (p_article == NULL || attachment_count < 0 || attachment_count > TEXT_META_MAX_ATTACHMENTS ||
		(attachment_count > 0 && attachments == NULL))
	{
		return -1;
	}
	fake = fake_meta_find(p_article->cid, 1);
	if (fake == NULL)
	{
		return -1;
	}
	fake->attachment_count = 0;
	for (i = 0; i < attachment_count; i++)
	{
		fake_meta_add(fake, attachments[i].file_aid, attachments[i].size, attachments[i].filename);
	}
	return 0;
}

static void test_seed_class(int32_t cid, const char *name, const char *title, int32_t sort_order)
{
	SECTION_CLASS *p_class = &test_classes[test_class_count++];

	memset(p_class, 0, sizeof(*p_class));
	p_class->cid = cid;
	p_class->sort_order = sort_order;
	snprintf(p_class->name, sizeof(p_class->name), "%s", name);
	snprintf(p_class->title, sizeof(p_class->title), "%s", title);
}

static void test_load_sections(void)
{
	SECTION_LIST *p;
	static int log_dummy = 0;

	printf("Testing #1: load sections ...\n");
	reset_fake();
	fake_add_section(2, "f2");
	add_board(1, 0, 0, 1, 0, 0, 0, "Category");
	set_last_board_title("Category Title");
	add_board(2, 1, 1, 1, 0, 1, 0, "Forum Two");
	set_last_board_title("站长工作室");
	set_last_board_moderators("alice", "bob1234567890123", "张三李四王五");
	add_board(3, 1, 1, 0, 0, 0, 0, "论坛标题longlonglonglonglonglonglonglonglonglong");
	set_last_board_moderators("carol", NULL, NULL);
	add_board(4, 1, 2, 1, 0, 0, 0, "Link");
	add_board(5, 1, 1, 1, 0, 0, 0, "");
	set_last_board_title("Fallback Title");
	check_int(phpbb_loader_load_sections(&test_backend), 0, "load_sections succeeds");
	check_int(boards_calls, 1, "boards called once");
	check_int(boards_last_uid, 0, "boards queried as guest");
	check_str(boards_last_ip, "127.0.0.1", "boards queried with loopback ip");
	check_int(global_lock_calls, 1, "board snapshot applies under global lock");
	check_int(global_unlock_calls, 1, "global lock released after section load");
	check_int(order_rebuild_calls, 1, "display order rebuilt after section load");
	check_int(order_rebuild_global_locked, 1, "display order rebuilt under global lock");
	check_int(section_create_calls, 2, "two new sections created");
	check_int(section_update_calls, 1, "existing section updated");
	check_int(section_update_unlocked_calls, 0, "section update runs under section write lock");
	check_int(section_lock_depth, 0, "section write locks released after load");
	check_int(fake_section_count, 3, "only forum-type boards become sections");
	p = section_list_find_by_sid(2);
	check_true(p != NULL, "existing section found");
	if (p != NULL)
	{
		check_str(p->sname, "Forum Two", "existing section name refreshed");
		check_str(p->stitle, "站长工作室", "existing section title refreshed");
		check_str(p->master_list, "alice bob123456789 张三李四 ", "existing section master list loaded");
		check_int(p->class_id, 1, "existing section class is parent id");
		{
			SECTION_CLASS *p_class = test_find_class(1);
			check_int(p_class != NULL ? 1 : 0, 1, "category class exists");
			if (p_class != NULL)
			{
				check_str(p_class->name, "Category", "category class name loaded");
				check_str(p_class->title, "Category Title", "category class title loaded");
				check_int(p_class->sort_order, 0, "category class sort order");
			}
		}
		check_int(p->section_sort_order, 0, "existing section sort order");
		check_int(p->read_user_level, 0, "readable board level 0");
		check_int(p->write_user_level, 0, "post/reply board write level 0");
		check_int(p->enable, 1, "existing section enabled");
	}
	p = section_list_find_by_sid(3);
	check_true(p != NULL, "new section created");
	if (p != NULL)
	{
		check_str(p->sname, "论坛标题longlong", "section name truncated to 20 UTF-8 bytes");
		check_int(p->class_id, 1, "new section class is parent id");
		{
			SECTION_CLASS *p_class = test_find_class(1);
			check_int(p_class != NULL ? 1 : 0, 1, "category class exists for new section");
			if (p_class != NULL)
			{
				check_str(p_class->name, "Category", "new section inherits category name");
				check_str(p_class->title, "Category Title", "new section inherits category title");
			}
		}
		check_int(p->section_sort_order, 1, "new section keeps worker left_id order");
		check_int(p->read_user_level, P_USER, "unreadable board requires user level");
		check_int(p->write_user_level, P_USER, "read-only board requires user level to write");
		check_int(p->enable, 1, "new section enabled");
		check_str(p->stitle, "论坛标题longlonglonglonglonglonglong", "section title falls back to forum name and truncates to 40 bytes");
		check_str(p->master_list, "carol ", "new section master list loaded");
	}
	p = section_list_find_by_sid(5);
	check_true(p != NULL, "section with blank forum name created");
	if (p != NULL)
	{
		check_str(p->sname, "f5", "blank section name falls back to f<id>");
		check_str(p->stitle, "Fallback Title", "blank forum name uses board title");
		check_int(p->section_sort_order, 2, "blank named forum keeps record order");
	}

	reset_fake();
	add_board(2, 1, 1, 1, 0, 0, 0, "Forum");
	boards_rc = -1;
	check_int(phpbb_loader_load_sections(&test_backend), -1, "boards failure fails load_sections");
	check_int(global_lock_calls, 0, "boards failure takes no global lock");
	check_int(order_rebuild_calls, 0, "boards failure skips order rebuild");

	reset_fake();
	add_board(2, 1, 1, 1, 0, 0, 0, "Forum");
	section_create_fail = 1;
	check_int(phpbb_loader_load_sections(&test_backend), -1, "section create failure fails load_sections");
	check_int(global_lock_calls, 1, "section create failure still syncs the collected category");
	check_int(global_unlock_calls, 1, "section create failure releases the class sync global lock");
	check_int(order_rebuild_calls, 0, "section create failure makes no order change");

	reset_fake();
	fake_add_section(2, "f2");
	add_board(2, 1, 1, 1, 0, 0, 0, "Forum");
	section_update_fail = 1;
	check_int(phpbb_loader_load_sections(&test_backend), -1, "section update failure fails load_sections");
	check_int(section_update_unlocked_calls, 0, "failing section update is still under write lock");
	check_int(section_unlock_calls, 1, "section update failure releases section write lock");
	check_int(section_lock_depth, 0, "no section write lock leaked on update failure");
	check_int(global_lock_calls, 1, "section update failure syncs the collected category");
	check_int(global_unlock_calls, 1, "section update failure releases the class sync global lock");
	check_int(order_rebuild_calls, 0, "section update failure changes no sort key so order rebuild is skipped");

	reset_fake();
	add_board(2, 1, 1, 1, 0, 0, 0, "Forum");
	section_lock_fail = 1;
	check_int(phpbb_loader_load_sections(&test_backend), -1, "section lock failure fails load_sections");
	check_int(global_unlock_calls, 1, "section lock failure releases global lock");
	check_int(order_rebuild_calls, 1, "section lock failure still rebuilds display order");

	reset_fake();
	add_board(2, 1, 1, 1, 0, 0, 0, "Forum");
	global_lock_fail = 1;
	check_int(phpbb_loader_load_sections(&test_backend), -1, "global lock failure fails load_sections");
	check_int(global_lock_calls, 1, "global lock failure attempted once after section updates");
	check_int(global_unlock_calls, 0, "failed global lock is not unlocked");
	check_int(section_create_calls, 1, "section update applied before the reorder lock");
	check_int(order_rebuild_calls, 0, "global lock failure skips order rebuild");

	reset_fake();
	add_board(2, 1, 1, 1, 0, 0, 0, "Forum");
	order_rebuild_rc = -9;
	check_int(phpbb_loader_load_sections(&test_backend), -9, "order rebuild failure propagates");
	check_int(global_unlock_calls, 1, "order rebuild failure releases global lock");
	check_int(order_rebuild_global_locked, 1, "order rebuild failure runs under global lock");

	reset_fake();
	add_board(2, 0, 1, 1, 0, 0, 0, "Root Forum");
	check_int(phpbb_loader_load_sections(&test_backend), 0, "load_sections with fallback class succeeds");
	p = section_list_find_by_sid(2);
	check_true(p != NULL, "fallback-class section found");
	if (p != NULL)
	{
		SECTION_CLASS *p_class = test_find_class(0);
		check_int(p_class != NULL ? 1 : 0, 1, "default class exists");
		if (p_class != NULL)
		{
			check_str(p_class->name, "默认", "missing category falls back to default class name");
			check_str(p_class->title, "默认", "missing category falls back to default class title");
		}
	}
	reset_fake();
	test_seed_class(1, "Category", "Category", 0);
	p = fake_add_section(2, "f2");
	p->class_id = 1;
	p->section_sort_order = 0;
	add_board(1, 0, 0, 1, 0, 0, 0, "Category");
	add_board(2, 1, 1, 1, 0, 1, 0, "Forum Two");
	check_int(phpbb_loader_load_sections(&test_backend), 0, "unchanged sort order reload succeeds");
	check_int(section_update_calls, 1, "unchanged sort order reload updates the section");
	check_int(global_lock_calls, 0, "unchanged sort keys take no global lock");
	check_int(order_rebuild_calls, 0, "unchanged sort keys skip order rebuild");
	check_int(section_unlock_calls, 1, "unchanged sort keys release the section lock");

	reset_fake();
	test_seed_class(1, "Category", "Category", 0);
	p = fake_add_section(2, "f2");
	p->class_id = 1;
	p->section_sort_order = 0;
	p = fake_add_section(3, "f3");
	p->class_id = 1;
	p->section_sort_order = 1;
	add_board(1, 0, 0, 1, 0, 0, 0, "Category");
	add_board(3, 1, 1, 1, 0, 1, 0, "Forum Three");
	add_board(2, 1, 1, 1, 0, 1, 0, "Forum Two");
	check_int(phpbb_loader_load_sections(&test_backend), 0, "section reorder reload succeeds");
	check_int(section_create_calls, 0, "reordered existing sections are not recreated");
	check_int(section_update_calls, 2, "reordered existing sections are updated");
	check_int(global_lock_calls, 1, "section order change takes the reorder global lock");
	check_int(global_unlock_calls, 1, "section order change releases the reorder global lock");
	check_int(order_rebuild_calls, 1, "section order change rebuilds display order");
	check_int(order_rebuild_global_locked, 1, "section order rebuild runs under global lock");
	p = section_list_find_by_sid(3);
	check_true(p != NULL && p->section_sort_order == 0, "first forum in new order gets sort 0");
	p = section_list_find_by_sid(2);
	check_true(p != NULL && p->section_sort_order == 1, "second forum in new order gets sort 1");
	(void)log_dummy;
}

static void test_initial_snapshot(void)
{
	BATCH *b;
	ARTICLE *p;

	printf("Testing #2: initial snapshot projection ...\n");
	reset_fake();
	fake_add_section(2, "f2");
	snprintf(cursor_value, sizeof(cursor_value), "42");
	snapshot_batch_count = 2;
	b = &snapshot_batches[0];
	b->recs[b->count++] = rec_article(5, 10, 2, 1, 0, 1, "reply early", "alice", "1.2.3.4", "r1",
									  "<stored5>", "", "post");
	b->recs[b->count++] = rec_article(10, 10, 2, 1, 0, 0, "root", "rootuser", "", "r2",
									  "<stored10>", "", "post");
	batch_end(b, "43", 1);
	b = &snapshot_batches[1];
	b->recs[b->count++] = rec_article(12, 10, 2, 1, 0, 0, "reply after", "bob", "2001:db8::1", "r3",
									  "<stored12>", "", "post");
	b->recs[b->count++] = rec_article(13, 10, 2, 0, 1, 0, "hidden reply", "carol", "9.8.7.6", "r4",
									  "<stored13>", "", "post");
	b->recs[b->count++] = rec_article(0, 0, 2, 1, 0, 0, "bad id", "x", "1.1.1.1", "r", "c", "", "post");
	b->recs[b->count++] = rec_article(14, 14, 99, 1, 0, 0, "bad board", "x", "1.1.1.1", "r", "c", "", "post");
	b->recs[b->count++] = rec_article(15, 15, 2, 1, 0, 0, "move", "x", "1.1.1.1", "r", "c", "move", "post");
	batch_end(b, "50", 0);

	check_int(phpbb_loader_initial_snapshot(&test_backend, 5000), 0, "initial snapshot succeeds");
	check_int(cursor_calls, 1, "baseline cursor queried");
	check_int(snapshot_calls, 2, "snapshot fetched in two batches");
	check_int(snapshot_limit_log[0], 1000, "batch limit clamped to 1000");
	check_int(snapshot_limit_log[1], 1000, "batch limit clamped on next batch");
	check_str(snapshot_cursor_log[0], "0", "first snapshot starts from 0");
	check_str(snapshot_cursor_log[1], "43", "second snapshot continues from next cursor");
	check_int(global_lock_calls, 1, "global lock held during snapshot");
	check_int(global_unlock_calls, 1, "global lock released after snapshot");
	check_int(append_calls, 4, "valid snapshot records appended");
	check_int(fake_article_count, 4, "four projected articles stored");
	check_int(cache_calls, 4, "cache generated for each appended article");
	check_int(text_calls, 4, "content converted for each appended article");
	check_str(phpbb_changes_cursor, "42", "changes cursor saved from baseline, not snapshot end");

	p = fake_find_article(5);
	check_true(p != NULL, "early reply projected");
	if (p != NULL)
	{
		check_int(p->cid, phpbb_make_cid(5, "r1"), "cid derived from article and revision");
		check_int((p->cid & 1), 1, "cid is odd");
		check_true(p->cid > 0, "cid is positive");
		check_str(p->title, "reply early", "reply title copied");
		check_str(p->username, "alice", "author copied to username");
		check_str(p->nickname, "alice", "author copied to nickname");
		check_int(p->sid, 2, "reply section set");
		check_int(p->ontop, 1, "root-flagged reply marks ontop initially");
		check_int(p->sub_dt, 1005, "submit time copied");
	}
	p = fake_find_article(10);
	check_true(p != NULL, "root projected");
	if (p != NULL)
	{
		check_int(p->tid, 0, "root has tid 0");
		check_int(p->visible, 1, "root visible");
		check_int(p->ontop, 0, "root ontop from record");
	}
	p = fake_find_article(12);
	check_true(p != NULL, "later reply projected");
	if (p != NULL)
	{
		check_int(p->tid, 10, "later reply attaches to existing visible root");
		check_int(p->visible, 1, "later reply visible");
		check_int(p->ontop, 0, "reply never gets ontop");
	}
	p = fake_find_article(13);
	check_true(p != NULL, "hidden reply projected");
	if (p != NULL)
	{
		check_int(p->tid, 10, "hidden reply still references parent");
		check_int(p->visible, 0, "hidden reply stays invisible");
		check_int(p->lock, 1, "lock flag copied");
	}
	check_int(move_article_calls, 1, "early reply reparented after snapshot");
	if (move_article_calls == 1)
	{
		check_int(move_article_src_log[0], 2, "pending reparent source section");
		check_int(move_article_dest_log[0], 2, "pending reparent destination section");
		check_int(move_article_aid_log[0], 5, "pending reparent aid");
		check_int(move_article_tid_log[0], 10, "pending reparent target root");
	}
	check_int(set_visible_calls, 1, "pending reparent restores visibility");
	if (set_visible_calls == 1)
	{
		check_int(set_visible_aid_log[0], 5, "pending reparent visibility aid");
		check_int(set_visible_value_log[0], 1, "pending reparent sets visible");
	}
	check_int(calculate_page_calls, 1, "pending reparent recalculates page");
	if (calculate_page_calls == 1)
	{
		check_int(calculate_page_aid_log[0], 5, "pending reparent page aid");
	}
	p = fake_find_article(5);
	if (p != NULL)
	{
		check_int(p->tid, 10, "early reply ends up attached to root");
		check_int(p->visible, 1, "early reply ends up visible");
	}
	check_true(fake_find_article(14) == NULL && fake_find_article(15) == NULL, "invalid and move records ignored");
	check_str(cache_log[0].content, "LML:<stored5>", "content converted through LML helper");
	check_str(cache_log[0].sub_ip, "1.2.3.*", "IPv4 address masked");
	check_str(cache_log[1].sub_ip, "0.0.0.0", "empty IP defaults to 0.0.0.0");
	check_str(cache_log[1].content, "LML:<stored10>", "root content converted");
	check_str(cache_log[2].sub_ip, "2001:db8::1", "IPv6 address left unmasked");
	check_str(cache_log[2].content, "LML:<stored12>", "later reply content converted");

	reset_fake();
	fake_add_section(2, "f2");
	snapshot_batch_count = 1;
	b = &snapshot_batches[0];
	b->recs[b->count++] = rec_article(20, 20, 2, 1, 0, 0, "root", "u", "1.2.3.4", "r", "c", "", "post");
	batch_end(b, "1", 0);
	cursor_fail = 1;
	BBS_phpbb_batch_limit = 7;
	check_int(phpbb_loader_initial_snapshot(&test_backend, 0), 0, "baseline cursor failure falls back to 0");
	check_int(cursor_calls, 1, "cursor attempted");
	check_int(snapshot_limit_log[0], 7, "zero batch limit uses configured default");
	check_str(snapshot_cursor_log[0], "0", "snapshot starts from fallback cursor");
	check_str(phpbb_changes_cursor, "0", "fallback baseline saved");

	reset_fake();
	fake_add_section(2, "f2");
	snapshot_batch_count = 1;
	b = &snapshot_batches[0];
	b->recs[b->count++] = rec_article(20, 20, 2, 1, 0, 0, "root", "u", "1.2.3.4", "r", "c", "", "post");
	batch_end(b, "1", 0);
	snapshot_fail_at = 1;
	check_int(phpbb_loader_initial_snapshot(&test_backend, 10), -1, "snapshot failure aborts initial snapshot");
	check_int(global_lock_calls, 1, "global lock acquired before failing snapshot");
	check_int(global_unlock_calls, 1, "global lock released on snapshot failure");
	check_int(append_calls, 0, "failed snapshot appends nothing");

	reset_fake();
	global_lock_fail = 1;
	check_int(phpbb_loader_initial_snapshot(&test_backend, 10), -1, "global lock failure aborts snapshot");
	check_int(snapshot_calls, 0, "no snapshot requested when global lock fails");
	check_int(global_unlock_calls, 0, "failed global lock is not unlocked");

	reset_fake();
	fake_add_section(2, "f2");
	snapshot_batch_count = 1;
	b = &snapshot_batches[0];
	b->recs[b->count++] = rec_article(5, 10, 2, 1, 0, 0, "early", "u", "1.2.3.4", "r", "c", "", "post");
	b->recs[b->count++] = rec_article(10, 10, 2, 1, 0, 0, "root", "u", "1.2.3.4", "r", "c", "", "post");
	batch_end(b, "1", 0);
	move_article_fail_at = 1;
	check_int(phpbb_loader_initial_snapshot(&test_backend, 10), 0, "pending reparent failure does not fail snapshot");
	check_int(move_article_calls, 1, "pending reparent attempted");

	reset_fake();
	fake_add_section(2, "f2");
	snapshot_batch_count = 1;
	b = &snapshot_batches[0];
	b->recs[b->count++] = rec_article(20, 20, 2, 1, 0, 0, "root", "u", "1.2.3.4", "r", "c", "", "post");
	batch_end(b, "1", 0);
	cache_fail_aid = 20;
	check_int(phpbb_loader_initial_snapshot(&test_backend, 10), -1, "cache failure aborts snapshot callback");
	check_int(append_calls, 1, "article appended before cache failure");
	check_int(global_unlock_calls, 1, "global lock released after cache failure");
}

static void build_poll_batches(void)
{
	BATCH *b;

	changes_batch_count = 2;
	b = &changes_batches[0];
	b->recs[b->count++] = rec_article(100, 100, 2, 1, 1, 1, "New Title", "newauth", "9.8.7.6", "newrev",
									  "<new100>", "", "post");
	b->recs[b->count++] = rec_article(101, 100, 2, 0, 0, 0, "Old reply", "olduser", "1.2.3.4", "old",
									  "<same101>", "", "post");
	b->recs[b->count++] = rec_article(999, 999, 99, 1, 0, 0, "unknown", "u", "1.1.1.1", "r", "c", "", "post");
	b->recs[b->count++] = rec_change(100, "delete", "post");
	b->recs[b->count++] = rec_change(100, "delete", "topic");
	b->recs[b->count++] = rec_change(888, "delete", "post");
	b->recs[b->count++] = rec_article(100, 100, 2, 1, 0, 0, "ignored move", "u", "1.1.1.1", "r", "c", "move", "post");
	batch_end(b, "60", 1);

	b = &changes_batches[1];
	b->recs[b->count++] = rec_article(200, 200, 2, 1, 0, 0, "Move me", "mover", "4.3.2.1", "mv", "<moved200>",
									  "move", "topic");
	b->recs[b->count++] = rec_article(500, 500, 2, 1, 0, 0, "New poll root", "new", "5.6.7.8", "nr",
									  "<new500>", "", "post");
	batch_end(b, "70", 0);
}

static int poll_ontop_change(int old_ontop, int new_ontop)
{
	ARTICLE *p;
	BATCH *b;

	reset_fake();
	fake_add_section(2, "f2");
	p = fake_add_article(100, 0, 2, 1, old_ontop, "Same");
	if (p != NULL)
	{
		p->cid = phpbb_make_cid(100, "same");
	}
	snprintf(phpbb_changes_cursor, sizeof(phpbb_changes_cursor), "1");
	changes_batch_count = 1;
	b = &changes_batches[0];
	b->recs[b->count++] = rec_article(100, 100, 2, 1, 0, new_ontop, "Same", "olduser",
									   "1.2.3.4", "same", "<same>", "", "post");
	batch_end(b, "2", 0);

	return phpbb_loader_poll_changes(&test_backend, 10);
}

static void test_poll_changes(void)
{
	ARTICLE *p;
	int lock_before;

	printf("Testing #3: poll changes ...\n");
	reset_fake();
	fake_add_section(2, "f2");
	fake_add_section(3, "f3");
	fake_add_article(100, 0, 2, 1, 0, "Old Title");
	fake_add_article(101, 100, 2, 1, 0, "Old reply");
	fake_add_article(200, 0, 3, 1, 1, "Move me");
	fake_add_article(201, 200, 3, 1, 0, "Moved reply");
	snprintf(phpbb_changes_cursor, sizeof(phpbb_changes_cursor), "42");
	build_poll_batches();
	lock_before = section_lock_calls;

	check_int(phpbb_loader_poll_changes(&test_backend, 2000), 0, "poll changes succeeds");
	check_int(changes_calls, 2, "changes fetched in two batches");
	check_int(changes_limit_log[0], 1000, "changes limit clamped to 1000");
	check_int(changes_limit_log[1], 1000, "changes limit clamped on next batch");
	check_str(changes_cursor_log[0], "42", "changes start from saved cursor");
	check_str(changes_cursor_log[1], "60", "changes continue from next cursor");
	check_str(phpbb_changes_cursor, "70", "changes cursor advanced to final next cursor");
	check_int(append_calls, 1, "new record appended by poll");
	check_int(section_lock_calls > lock_before, 1, "section locks acquired during changes");
	check_int(global_lock_calls, 0, "poll changes does not hold global lock");

	p = fake_find_article(100);
	check_true(p != NULL, "updated root exists");
	if (p != NULL)
	{
		check_int(p->cid, phpbb_make_cid(100, "newrev"), "updated cid from new revision");
		check_str(p->title, "New Title", "updated title");
		check_str(p->username, "newauth", "updated author");
		check_int(p->lock, 1, "updated lock flag");
		check_int(p->ontop, 1, "updated ontop flag");
		check_int(p->visible, 0, "change delete hides updated root");
	}
	check_int(update_ontop_calls, 2, "ontop changes update section ontop list");
	check_true(fake_find_article(999) == NULL, "unknown board record ignored");
	check_true(fake_find_article(500) != NULL, "new poll root appended");

	p = fake_find_article(101);
	check_true(p != NULL, "hidden reply exists");
	if (p != NULL)
	{
		check_int(p->visible, 0, "visibility change applied to reply");
	}
	check_true(set_visible_calls >= 2, "reply hide and root delete update visibility");
	check_int(set_visible_aid_log[0], 101, "reply visibility change first");
	check_int(set_visible_value_log[0], 0, "reply hidden");
	check_int(set_visible_aid_log[1], 100, "root visibility change second");
	check_int(set_visible_value_log[1], 0, "root hidden");
	check_int(calculate_page_calls, 2, "page recalculated for visibility changes");
	if (calculate_page_calls >= 2)
	{
		check_int(calculate_page_aid_log[0], 101, "reply page recalculation");
		check_int(calculate_page_aid_log[1], 100, "root page recalculation");
	}

	p = fake_find_article(200);
	check_true(p != NULL, "moved root exists");
	if (p != NULL)
	{
		check_int(p->sid, 2, "moved root now in destination section");
		check_str(p->title, "Move me", "moved root title updated");
	}
	p = fake_find_article(201);
	if (p != NULL)
	{
		check_int(p->sid, 2, "topic replies follow moved root");
	}
	check_int(move_topic_calls, 1, "cross-section root move uses move_topic");
	if (move_topic_calls == 1)
	{
		check_int(move_topic_src_log[0], 3, "move_topic source section");
		check_int(move_topic_dest_log[0], 2, "move_topic destination section");
		check_int(move_topic_aid_log[0], 200, "move_topic aid");
	}
	check_int(update_ontop_calls, 2, "ontop cleared before moving ontop root");
	check_int(move_article_calls, 0, "root move does not use reply move");
	check_true(cache_calls >= 3, "cache regenerated for updated and moved articles");
	check_str(cache_log[0].content, "LML:<new100>", "cache content for updated root");
	check_str(cache_log[0].sub_ip, "9.8.7.*", "cache IP masked for updated root");
	check_str(cache_log[2].content, "LML:<moved200>", "cache content for moved root");

	reset_fake();
	fake_add_section(2, "f2");
	fake_add_article(100, 0, 2, 1, 0, "Old");
	snprintf(phpbb_changes_cursor, sizeof(phpbb_changes_cursor), "42");
	changes_batch_count = 1;
	changes_batches[0].recs[0] = rec_change(100, "delete", "post");
	changes_batches[0].count = 1;
	batch_end(&changes_batches[0], "43", 0);
	changes_fail_at = 1;
	check_int(phpbb_loader_poll_changes(&test_backend, 10), -1, "changes API failure returns -1");
	check_str(phpbb_changes_cursor, "42", "failed changes do not advance cursor");

	reset_fake();
	fake_add_section(2, "f2");
	fake_add_article(100, 0, 2, 1, 0, "Old");
	snprintf(phpbb_changes_cursor, sizeof(phpbb_changes_cursor), "42");
	changes_batch_count = 1;
	changes_batches[0].recs[0] = rec_change(100, "delete", "post");
	changes_batches[0].count = 1;
	batch_end(&changes_batches[0], "43", 0);
	section_lock_fail = 1;
	check_int(phpbb_loader_poll_changes(&test_backend, 10), -1, "section lock failure aborts changes");
	check_str(phpbb_changes_cursor, "42", "lock failure does not advance cursor");

	check_int(poll_ontop_change(1, 2), 0, "sticky to announcement change succeeds");
	check_int(update_ontop_calls, 0, "both ontop types keep section ontop membership");
	p = fake_find_article(100);
	if (p != NULL)
	{
		check_int(p->ontop, 2, "ontop raw value updated from 1 to 2");
	}
	check_int(cache_calls, 1, "raw ontop change refreshes article cache");

	check_int(poll_ontop_change(2, 1), 0, "announcement to sticky change succeeds");
	check_int(update_ontop_calls, 0, "ontop membership unchanged when type narrows");
	p = fake_find_article(100);
	if (p != NULL)
	{
		check_int(p->ontop, 1, "ontop raw value updated from 2 to 1");
	}

	check_int(poll_ontop_change(2, 0), 0, "unpin announcement succeeds");
	check_int(update_ontop_calls, 1, "unpin removes article from ontop list");
	p = fake_find_article(100);
	if (p != NULL)
	{
		check_int(p->ontop, 0, "ontop cleared");
	}

	check_int(poll_ontop_change(0, 2), 0, "pin as announcement succeeds");
	check_int(update_ontop_calls, 1, "pin adds article to ontop list");
	p = fake_find_article(100);
	if (p != NULL)
	{
		check_int(p->ontop, 2, "ontop value stored");
	}
}

static void test_reparent_branches(void)
{
	ARTICLE *p;
	BATCH *b;
	ARTICLE *other;

	printf("Testing #4: reroot, merge, promote and reparent ...\n");
	reset_fake();
	fake_add_section(2, "f2");
	fake_add_section(3, "f3");
	fake_add_article(10, 0, 2, 1, 0, "src root");
	fake_add_article(20, 0, 2, 1, 0, "dest root");
	other = fake_add_article(30, 10, 2, 1, 0, "reroot reply");
	fake_add_article(40, 30, 2, 1, 0, "promote reply");
	fake_add_article(50, 30, 2, 1, 0, "reparent reply");
	fake_add_article(60, 0, 2, 1, 0, "new root");
	fake_add_article(70, 60, 2, 1, 0, "cross-section reply");
	p = fake_find_article(10);
	if (p != NULL)
	{
		p->p_topic_next = other;
	}
	snprintf(phpbb_changes_cursor, sizeof(phpbb_changes_cursor), "10");
	changes_batch_count = 1;
	b = &changes_batches[0];
	b->recs[b->count++] = rec_article(10, 20, 2, 1, 0, 0, "src root", "u", "1.1.1.1", "r", "<10>", "merge", "topic");
	b->recs[b->count++] = rec_article(30, 30, 2, 1, 0, 0, "reroot reply", "u", "1.1.1.1", "r", "<30>", "reroot", "topic");
	b->recs[b->count++] = rec_article(40, 40, 2, 1, 0, 0, "promote reply", "u", "1.1.1.1", "r", "<40>", "promote", "topic");
	b->recs[b->count++] = rec_article(50, 60, 2, 1, 0, 0, "reparent reply", "u", "1.1.1.1", "r", "<50>", "", "topic");
	b->recs[b->count++] = rec_article(70, 60, 3, 1, 0, 0, "cross-section reply", "u", "1.1.1.1", "r", "<70>", "move", "topic");
	batch_end(b, "20", 0);

	check_int(phpbb_loader_poll_changes(&test_backend, 100), 0, "topology changes succeed");
	check_int(merge_calls, 1, "old root moved under new root merges topics");
	if (merge_calls == 1)
	{
		check_int(merge_dest_log[0], 20, "merge destination root");
		check_int(merge_src_log[0], 10, "merge source root");
	}
	check_int(reroot_calls, 1, "reroot action calls reroot backend");
	if (reroot_calls == 1)
	{
		check_int(reroot_aid_log[0], 30, "reroot target aid");
	}
	check_int(promote_calls, 1, "promote action calls promote backend");
	if (promote_calls == 1)
	{
		check_int(promote_aid_log[0], 40, "promote target aid");
	}
	check_int(move_article_calls, 2, "reparent and cross-section reply use move_article");
	if (move_article_calls == 2)
	{
		check_int(move_article_src_log[0], 2, "same-section reparent source");
		check_int(move_article_dest_log[0], 2, "same-section reparent destination");
		check_int(move_article_aid_log[0], 50, "same-section reparent aid");
		check_int(move_article_tid_log[0], 60, "same-section reparent target tid");
		check_int(move_article_src_log[1], 2, "cross-section reply source");
		check_int(move_article_dest_log[1], 3, "cross-section reply destination");
		check_int(move_article_aid_log[1], 70, "cross-section reply aid");
		check_int(move_article_tid_log[1], 60, "cross-section reply target tid");
	}
	p = fake_find_article(30);
	if (p != NULL)
	{
		check_int(p->tid, 0, "rerooted reply became root");
	}
	p = fake_find_article(40);
	if (p != NULL)
	{
		check_int(p->tid, 0, "promoted reply became root");
	}
	p = fake_find_article(50);
	if (p != NULL)
	{
		check_int(p->tid, 60, "reparented reply moved under root 60");
	}
	p = fake_find_article(70);
	if (p != NULL)
	{
		check_int(p->sid, 3, "cross-section reply moved to section 3");
		check_int(p->tid, 60, "cross-section reply keeps target tid");
	}
	check_int(move_topic_calls, 0, "reply move does not use move_topic");

	reset_fake();
	fake_add_section(2, "f2");
	fake_add_section(3, "f3");
	fake_add_article(10, 0, 2, 1, 0, "src root");
	fake_add_article(20, 0, 2, 1, 0, "dest root");
	p = fake_find_article(10);
	if (p != NULL)
	{
		p->p_topic_next = fake_find_article(20);
	}
	changes_batch_count = 1;
	changes_batches[0].recs[0] = rec_article(10, 20, 2, 1, 0, 0, "src root", "u", "1.1.1.1", "r", "<10>", "merge", "topic");
	changes_batches[0].count = 1;
	batch_end(&changes_batches[0], "11", 0);
	merge_fail = 1;
	check_int(phpbb_loader_poll_changes(&test_backend, 10), -1, "merge failure aborts changes");

	reset_fake();
	fake_add_section(2, "f2");
	fake_add_section(3, "f3");
	fake_add_article(80, 0, 2, 1, 1, "root to move");
	changes_batch_count = 1;
	changes_batches[0].recs[0] = rec_article(80, 80, 3, 1, 0, 0, "root to move", "u", "1.1.1.1", "r", "<80>", "", "topic");
	changes_batches[0].count = 1;
	batch_end(&changes_batches[0], "11", 0);
	move_topic_fail = 1;
	check_int(phpbb_loader_poll_changes(&test_backend, 10), -1, "move_topic failure aborts changes");
	check_int(update_ontop_calls, 1, "ontop cleared before failed move_topic");
}

static void test_attachments(void)
{
	ARTICLE *p;
	BBS_BACKEND_ARTICLE rec;
	TEXT_META *meta;
	BATCH *b;
	int32_t old_cid;
	int32_t new_cid;

	printf("Testing #4b: attachment metadata ...\n");

	// Snapshot append carries attachment count and creates meta.
	reset_fake();
	fake_add_section(2, "f2");
	snapshot_batch_count = 1;
	b = &snapshot_batches[0];
	b->recs[0] = rec_article(10, 10, 2, 1, 0, 0, "With files", "alice", "1.2.3.4",
							 "rev1", "body", "", "post");
	rec_add_attachment(&b->recs[0], 501, "report final.txt", 1234);
	rec_add_attachment(&b->recs[0], 502, "图片.jpg", 99);
	b->recs[1] = rec_article(11, 11, 2, 1, 0, 0, "Plain", "bob", "1.2.3.5",
							 "rev2", "body", "", "post");
	b->count = 2;
	batch_end(b, "20", 0);
	check_int(phpbb_loader_initial_snapshot(&test_backend, 10), 0, "snapshot with attachments succeeds");
	p = fake_find_article(10);
	check_true(p != NULL, "article with attachments appended");
	if (p != NULL)
	{
		check_int(p->attachment_count, 2, "appended article attachment count");
		check_int(p->cid, phpbb_make_cid(10, "rev1"), "appended article cid");
		meta = fake_meta_find(p->cid, 0);
		check_true(meta != NULL, "attachment meta created on append");
		if (meta != NULL)
		{
			check_int(meta->attachment_count, 2, "meta attachment count");
			check_int(meta->attachments[0].file_aid, 501, "first meta attachment id");
			check_int(meta->attachments[0].size, 1234, "first meta attachment size");
			check_str(meta->attachments[0].filename, "report final.txt", "first meta attachment name");
			check_int(meta->attachments[1].file_aid, 502, "second meta attachment id");
			check_int(meta->attachments[1].size, 99, "second meta attachment size");
			check_str(meta->attachments[1].filename, "图片.jpg", "second meta attachment name");
		}
	}
	check_int(meta_update_calls, 1, "meta updated only for article with attachments");
	if (meta_update_calls >= 1)
	{
		check_int(meta_update_log[0].aid, 10, "append meta update aid");
		check_int(meta_update_log[0].count, 2, "append meta update count");
	}
	p = fake_find_article(11);
	check_true(p != NULL && p->attachment_count == 0, "plain article has no attachments");
	check_int(cache_calls, 2, "cache generated for both appended articles");

	// Attachment-only addition keeps cid and skips cache regeneration.
	reset_fake();
	fake_add_section(2, "f2");
	p = fake_add_article(100, 0, 2, 1, 0, "Old Title");
	check_true(p != NULL, "attachment-only existing article added");
	snprintf(phpbb_changes_cursor, sizeof(phpbb_changes_cursor), "42");
	changes_batch_count = 1;
	b = &changes_batches[0];
	b->recs[0] = rec_article(100, 100, 2, 1, 0, 0, "Old Title", "olduser", "1.2.3.4",
							 "old", "new body", "", "post");
	rec_add_attachment(&b->recs[0], 900, "new.bin", 42);
	b->count = 1;
	batch_end(b, "43", 0);
	check_int(phpbb_loader_poll_changes(&test_backend, 10), 0, "attachment-only change succeeds");
	p = fake_find_article(100);
	if (p != NULL)
	{
		check_int(p->attachment_count, 1, "attachment-only article count updated");
		check_int(p->cid, phpbb_make_cid(100, "old"), "attachment-only change keeps cid");
	}
	check_int(cache_calls, 0, "attachment-only change does not regenerate cache");
	check_int(meta_update_calls, 1, "attachment-only change updates meta");
	if (meta_update_calls >= 1)
	{
		check_int(meta_update_log[0].aid, 100, "attachment-only meta update aid");
		check_int(meta_update_log[0].count, 1, "attachment-only meta update count");
		check_int(meta_update_log[0].file_aid[0], 900, "attachment-only meta attachment id");
		check_str(meta_update_log[0].filename[0], "new.bin", "attachment-only meta attachment name");
	}

	// Same attachment count with a replacement is detected through cached meta.
	reset_fake();
	fake_add_section(2, "f2");
	p = fake_add_article(110, 0, 2, 1, 0, "Same Count");
	check_true(p != NULL, "same-count article added");
	if (p != NULL)
	{
		p->attachment_count = 1;
		meta = fake_meta_find(p->cid, 1);
		fake_meta_add(meta, 900, 10, "old.bin");
	}
	snprintf(phpbb_changes_cursor, sizeof(phpbb_changes_cursor), "50");
	rec = rec_article(110, 110, 2, 1, 0, 0, "Same Count", "olduser", "1.2.3.4",
					  "old", "body", "", "post");
	rec_add_attachment(&rec, 901, "new.bin", 20);
	changes_calls = 0;
	changes_batch_count = 1;
	changes_batches[0].recs[0] = rec;
	changes_batches[0].count = 1;
	batch_end(&changes_batches[0], "51", 0);
	check_int(phpbb_loader_poll_changes(&test_backend, 10), 0, "same-count replacement succeeds");
	p = fake_find_article(110);
	if (p != NULL)
	{
		check_int(p->attachment_count, 1, "same-count replacement keeps count");
	}
	check_int(cache_calls, 0, "same-count replacement does not regenerate cache");
	check_int(meta_update_calls, 1, "same-count replacement updates meta");
	if (meta_update_calls >= 1)
	{
		check_int(meta_update_log[0].file_aid[0], 901, "replacement attachment id");
	}

	// Identical attachments with the same cid leave meta untouched.
	meta_load_calls = 0;
	meta_update_calls = 0;
	cache_calls = 0;
	changes_calls = 0;
	changes_batch_count = 1;
	changes_batches[0].recs[0] = rec;
	changes_batches[0].count = 1;
	batch_end(&changes_batches[0], "52", 0);
	check_int(phpbb_loader_poll_changes(&test_backend, 10), 0, "unchanged attachments succeed");
	check_int(cache_calls, 0, "unchanged attachments do not regenerate cache");
	check_int(meta_update_calls, 0, "unchanged attachments do not update meta");
	check_true(meta_load_calls >= 1, "unchanged attachments compared with cached meta");
	p = fake_find_article(110);
	if (p != NULL)
	{
		check_int(p->attachment_count, 1, "unchanged attachment count retained");
	}

	// Removing all attachments clears meta and the article count.
	rec = rec_article(110, 110, 2, 1, 0, 0, "Same Count", "olduser", "1.2.3.4",
					  "old", "body", "", "post");
	changes_calls = 0;
	changes_batch_count = 1;
	changes_batches[0].recs[0] = rec;
	changes_batches[0].count = 1;
	batch_end(&changes_batches[0], "53", 0);
	check_int(phpbb_loader_poll_changes(&test_backend, 10), 0, "attachment removal succeeds");
	p = fake_find_article(110);
	if (p != NULL)
	{
		check_int(p->attachment_count, 0, "attachment removal clears article count");
		check_int(p->cid, phpbb_make_cid(110, "old"), "attachment removal keeps cid");
		meta = fake_meta_find(p->cid, 0);
		check_true(meta != NULL && meta->attachment_count == 0, "attachment removal clears meta");
	}
	check_int(cache_calls, 0, "attachment removal does not regenerate cache");
	check_int(meta_update_calls, 1, "attachment removal updates meta");
	if (meta_update_calls >= 1)
	{
		check_int(meta_update_log[0].count, 0, "attachment removal meta update count");
	}

	// Content revision change with attachments regenerates cache and new meta.
	reset_fake();
	fake_add_section(2, "f2");
	p = fake_add_article(120, 0, 2, 1, 0, "Rev");
	check_true(p != NULL, "revision article added");
	old_cid = (p != NULL) ? p->cid : 0;
	if (p != NULL)
	{
		p->attachment_count = 1;
		meta = fake_meta_find(p->cid, 1);
		fake_meta_add(meta, 700, 500, "old.png");
	}
	snprintf(phpbb_changes_cursor, sizeof(phpbb_changes_cursor), "60");
	rec = rec_article(120, 120, 2, 1, 0, 0, "Rev", "olduser", "1.2.3.4",
					  "rev2", "body2", "", "post");
	rec_add_attachment(&rec, 700, "pic.png", 500);
	changes_batch_count = 1;
	changes_batches[0].recs[0] = rec;
	changes_batches[0].count = 1;
	batch_end(&changes_batches[0], "61", 0);
	check_int(phpbb_loader_poll_changes(&test_backend, 10), 0, "content change with attachments succeeds");
	p = fake_find_article(120);
	new_cid = phpbb_make_cid(120, "rev2");
	if (p != NULL)
	{
		check_int(p->cid, new_cid, "content change updates cid");
		check_int(p->attachment_count, 1, "content change keeps attachment count");
		check_true(p->cid != old_cid, "content change cid differs");
	}
	check_int(cache_calls, 1, "content change regenerates cache");
	check_int(meta_update_calls, 1, "content change writes attachments to new meta");
	if (meta_update_calls >= 1)
	{
		check_int(meta_update_log[0].cid, new_cid, "content change meta cid follows new cid");
		check_int(meta_update_log[0].file_aid[0], 700, "content change meta attachment id");
	}

	// Title-only change with unchanged attachments regenerates cache but not meta.
	reset_fake();
	fake_add_section(2, "f2");
	p = fake_add_article(130, 0, 2, 1, 0, "Old Title");
	check_true(p != NULL, "title-change article added");
	if (p != NULL)
	{
		p->attachment_count = 1;
		meta = fake_meta_find(p->cid, 1);
		fake_meta_add(meta, 800, 77, "keep.dat");
	}
	snprintf(phpbb_changes_cursor, sizeof(phpbb_changes_cursor), "70");
	rec = rec_article(130, 130, 2, 1, 0, 0, "New Title", "olduser", "1.2.3.4",
					  "old", "body", "", "post");
	rec_add_attachment(&rec, 800, "keep.dat", 77);
	changes_batch_count = 1;
	changes_batches[0].recs[0] = rec;
	changes_batches[0].count = 1;
	batch_end(&changes_batches[0], "71", 0);
	check_int(phpbb_loader_poll_changes(&test_backend, 10), 0, "title change with attachments succeeds");
	p = fake_find_article(130);
	if (p != NULL)
	{
		check_str(p->title, "New Title", "title change applied");
		check_int(p->attachment_count, 1, "title change keeps attachment count");
	}
	check_int(cache_calls, 1, "title change regenerates cache");
	check_int(meta_update_calls, 0, "title change with matching meta does not rewrite meta");

	// Meta update failure aborts the change batch and keeps the cursor.
	reset_fake();
	fake_add_section(2, "f2");
	fake_add_article(140, 0, 2, 1, 0, "Fail");
	snprintf(phpbb_changes_cursor, sizeof(phpbb_changes_cursor), "80");
	rec = rec_article(140, 140, 2, 1, 0, 0, "Fail", "olduser", "1.2.3.4",
					  "rev", "body", "", "post");
	rec_add_attachment(&rec, 950, "fail.bin", 1);
	changes_batch_count = 1;
	changes_batches[0].recs[0] = rec;
	changes_batches[0].count = 1;
	batch_end(&changes_batches[0], "81", 0);
	meta_update_fail = 1;
	check_int(phpbb_loader_poll_changes(&test_backend, 10), -1, "meta update failure aborts changes");
	check_str(phpbb_changes_cursor, "80", "meta update failure keeps cursor");

	// Snapshot append meta failure also aborts.
	reset_fake();
	fake_add_section(2, "f2");
	snapshot_batch_count = 1;
	b = &snapshot_batches[0];
	b->recs[0] = rec_article(20, 20, 2, 1, 0, 0, "Fail append", "u", "1.2.3.4",
							 "r", "c", "", "post");
	rec_add_attachment(&b->recs[0], 960, "fail2.bin", 2);
	b->count = 1;
	batch_end(b, "21", 0);
	meta_update_fail = 1;
	check_int(phpbb_loader_initial_snapshot(&test_backend, 10), -1, "snapshot meta update failure aborts");

	// Attachment count is clamped to the LBBS meta limit.
	reset_fake();
	fake_add_section(2, "f2");
	snapshot_batch_count = 1;
	b = &snapshot_batches[0];
	b->recs[0] = rec_article(30, 30, 2, 1, 0, 0, "Many", "u", "1.2.3.4",
							 "r", "c", "", "post");
	{
		int i;
		for (i = 0; i < 64; i++)
		{
			rec_add_attachment(&b->recs[0], 1000 + i, "f.bin", 1);
		}
		b->recs[0].attachment_count = 100;
	}
	b->count = 1;
	batch_end(b, "31", 0);
	meta_update_fail = 0;
	check_int(phpbb_loader_initial_snapshot(&test_backend, 10), 0, "clamped attachment snapshot succeeds");
	p = fake_find_article(30);
	if (p != NULL)
	{
		check_int(p->attachment_count, TEXT_META_MAX_ATTACHMENTS, "article attachment count clamped");
		meta = fake_meta_find(p->cid, 0);
		check_true(meta != NULL && meta->attachment_count == TEXT_META_MAX_ATTACHMENTS,
				   "meta attachment count clamped");
	}
	check_int(meta_update_calls, 1, "clamped append updates meta once");
	if (meta_update_calls >= 1)
	{
		check_int(meta_update_log[0].count, TEXT_META_MAX_ATTACHMENTS, "clamped meta update count");
	}
}

static void test_user_list_refresh(void)
{
	time_t t_old;
	int logs_before;

	printf("Testing #6: user list refresh ...\n");
	reset_fake();
	phpbb_loader_backend = &test_backend;
	cursor_value[0] = '\0';
	snprintf(cursor_value, sizeof(cursor_value), "9");
	check_int(backend_phpbb_loader_initial_sync(), 0, "initial_sync refreshes user lists");
	check_int(user_list_reload_calls, 1, "initial_sync fetches full user list");
	check_int(user_online_list_reload_calls, 1, "initial_sync fetches online user list");
	check_int(reload_seq_len, 2, "initial_sync performs two list reloads");
	check_int(reload_seq[0], 0, "initial_sync reloads full user list first");
	check_int(reload_seq[1], 1, "initial_sync reloads online user list second");
	check_true(tm_user_list_reload != 0, "initial_sync starts full user list timer");
	check_true(tm_user_online_list_reload != 0, "initial_sync starts online list timer");

	check_int(backend_phpbb_loader_poll(), BBS_BACKEND_LOADER_POLL_OK, "poll succeeds within interval");
	check_int(user_list_reload_calls, 1, "poll skips full user list within interval");
	check_int(user_online_list_reload_calls, 1, "poll skips online list within interval");

	t_old = time(NULL) - BBS_user_list_load_interval - 1;
	tm_user_list_reload = t_old;
	tm_user_online_list_reload = t_old;
	reload_seq_len = 0;
	check_int(backend_phpbb_loader_poll(), BBS_BACKEND_LOADER_POLL_OK, "poll succeeds after intervals");
	check_int(user_list_reload_calls, 2, "poll fetches full user list after interval");
	check_int(user_online_list_reload_calls, 2, "poll fetches online list after interval");
	check_int(reload_seq_len, 2, "poll performs two list reloads");
	check_int(reload_seq[0], 0, "poll reloads full user list first");
	check_int(reload_seq[1], 1, "poll reloads online user list second");
	check_true(tm_user_list_reload > t_old, "poll advances full user list timer");
	check_true(tm_user_online_list_reload > t_old, "poll advances online list timer");

	tm_user_list_reload = time(NULL) - BBS_user_list_load_interval - 1;
	tm_user_online_list_reload = time(NULL);
	reload_seq_len = 0;
	check_int(backend_phpbb_loader_poll(), BBS_BACKEND_LOADER_POLL_OK, "poll succeeds with only full timer due");
	check_int(user_list_reload_calls, 3, "poll fetches due full user list only");
	check_int(user_online_list_reload_calls, 2, "poll skips fresh online list");
	check_int(reload_seq_len, 1, "only full list timer fires");
	check_int(reload_seq[0], 0, "full user list timed refresh target");

	tm_user_list_reload = time(NULL);
	tm_user_online_list_reload = time(NULL) - BBS_user_online_list_load_interval - 1;
	reload_seq_len = 0;
	check_int(backend_phpbb_loader_poll(), BBS_BACKEND_LOADER_POLL_OK, "poll succeeds with only online timer due");
	check_int(user_list_reload_calls, 3, "poll skips fresh full user list");
	check_int(user_online_list_reload_calls, 3, "poll fetches due online list only");
	check_int(reload_seq_len, 1, "only online list timer fires");
	check_int(reload_seq[0], 1, "online user list timed refresh target");

	tm_user_list_reload = time(NULL) - BBS_user_list_load_interval - 1;
	tm_user_online_list_reload = time(NULL) - BBS_user_online_list_load_interval - 1;
	user_list_reload_rc = -1;
	user_online_list_reload_rc = -1;
	logs_before = log_count;
	check_int(backend_phpbb_loader_poll(), BBS_BACKEND_LOADER_POLL_OK, "list refresh failure does not fail poll");
	check_int(user_list_reload_calls, 4, "failed full user list refresh attempted");
	check_int(user_online_list_reload_calls, 4, "failed online list refresh attempted");
	check_true(log_count >= logs_before + 2, "list refresh failures are logged");
	user_list_reload_rc = 0;
	user_online_list_reload_rc = 0;

	reset_fake();
	phpbb_loader_backend = &test_backend;
	user_list_reload_rc = -1;
	user_online_list_reload_rc = -1;
	check_int(backend_phpbb_loader_initial_sync(), 0, "initial_sync tolerates list refresh failures");
	check_int(user_list_reload_calls, 1, "failed initial full user list refresh attempted");
	check_int(user_online_list_reload_calls, 1, "failed initial online list refresh attempted");
	check_true(tm_user_list_reload != 0 && tm_user_online_list_reload != 0,
			   "initial_sync starts timers even after list failure");
	check_true(log_count >= 2, "initial list refresh failures are logged");

	reset_fake();
	phpbb_loader_backend = &test_backend;
	check_int(backend_phpbb_loader_init(), 0, "loader init after fork is idempotent");
	check_int(tm_user_list_reload == 0, 1, "loader init resets child full list timer");
	check_int(tm_user_online_list_reload == 0, 1, "loader init resets child online timer");
	check_true(user_list_backend_override == &test_backend, "loader init republishes backend override");
	check_int(backend_phpbb_loader_poll(), BBS_BACKEND_LOADER_POLL_OK, "poll succeeds after child init");
	check_int(user_list_reload_calls, 1, "child poll fetches full user list immediately");
	check_int(user_online_list_reload_calls, 1, "child poll fetches online list immediately");

	user_list_reload_rc = -1;
	user_online_list_reload_rc = -1;
	changes_fail_at = changes_calls + 1;
	tm_user_list_reload = time(NULL) - BBS_user_list_load_interval - 1;
	tm_user_online_list_reload = time(NULL) - BBS_user_online_list_load_interval - 1;
	check_int(backend_phpbb_loader_poll(), BBS_BACKEND_LOADER_POLL_ERROR,
			  "poll still maps changes failure");
	check_int(user_list_reload_calls, 2, "changes failure still allows due full list refresh");
	check_int(user_online_list_reload_calls, 2, "changes failure still allows due online refresh");
}

static void test_wrappers(void)
{
	printf("Testing #5: loader entry point wrappers ...\n");
	reset_fake();
	create_fail = 1;
	check_int(backend_phpbb_loader_init(), -1, "loader init propagates create failure");
	check_int(create_calls, 1, "create attempted once");

	reset_fake();
	check_int(backend_phpbb_loader_init(), 0, "loader init succeeds");
	check_int(create_calls, 1, "create called once");
	check_true(phpbb_loader_backend == &test_backend, "loader backend retained");
	check_true(user_list_backend_override == &test_backend, "loader init sets user list backend override");
	check_int(backend_phpbb_loader_init(), 0, "second init is idempotent");
	check_int(create_calls, 1, "second init does not recreate backend");
	check_true(user_list_backend_override == &test_backend, "second init keeps user list backend override");

	reset_fake();
	add_board(2, 1, 1, 1, 1, 1, 0, "Forum");
	check_int(backend_phpbb_loader_load_sections(1), 0, "load_sections wrapper auto-initializes");
	check_int(create_calls, 1, "wrapper creates backend");
	check_int(boards_calls, 1, "wrapper loads boards");

	reset_fake();
	fake_add_section(2, "f2");
	cursor_value[0] = '\0';
	snprintf(cursor_value, sizeof(cursor_value), "9");
	BBS_phpbb_batch_limit = 7;
	snapshot_batch_count = 1;
	snapshot_batches[0].recs[0] = rec_article(20, 20, 2, 1, 0, 0, "root", "u", "1.2.3.4", "r", "c", "", "post");
	snapshot_batches[0].count = 1;
	batch_end(&snapshot_batches[0], "10", 0);
	check_int(backend_phpbb_loader_initial_sync(), 0, "initial_sync wrapper succeeds");
	check_int(snapshot_limit_log[0], 7, "initial_sync uses configured batch limit");
	check_str(phpbb_changes_cursor, "9", "initial_sync saves baseline cursor");

	reset_fake();
	fake_add_section(2, "f2");
	snprintf(phpbb_changes_cursor, sizeof(phpbb_changes_cursor), "9");
	changes_batch_count = 1;
	changes_batches[0].recs[0] = rec_change(100, "delete", "post");
	changes_batches[0].count = 1;
	batch_end(&changes_batches[0], "10", 0);
	changes_fail_at = 1;
	check_int(backend_phpbb_loader_poll(), BBS_BACKEND_LOADER_POLL_ERROR, "poll wrapper maps changes failure");
	check_int(phpbb_loader_backend != NULL, 1, "poll wrapper auto-initializes backend");

	reset_fake();
	fake_add_section(2, "f2");
	snprintf(phpbb_changes_cursor, sizeof(phpbb_changes_cursor), "9");
	changes_batch_count = 1;
	changes_batches[0].recs[0] = rec_change(100, "delete", "post");
	changes_batches[0].count = 1;
	batch_end(&changes_batches[0], "10", 0);
	check_int(backend_phpbb_loader_poll(), BBS_BACKEND_LOADER_POLL_OK, "poll wrapper maps success");
	check_str(phpbb_changes_cursor, "10", "poll wrapper advances cursor");

	reset_fake();
	create_fail = 1;
	check_int(backend_phpbb_loader_poll(), BBS_BACKEND_LOADER_POLL_ERROR, "poll wrapper maps init failure");

	reset_fake();
	create_fail = 1;
	check_int(backend_phpbb_loader_load_sections(0), -1, "load_sections wrapper maps init failure");
	check_int(backend_phpbb_loader_initial_sync(), -1, "initial_sync wrapper maps init failure");

	reset_fake();
	check_int(backend_phpbb_loader_init(), 0, "init before cleanup");
	tm_user_list_reload = time(NULL);
	tm_user_online_list_reload = time(NULL);
	backend_phpbb_loader_cleanup();
	check_int(destroy_calls, 1, "cleanup destroys backend");
	check_true(phpbb_loader_backend == NULL, "cleanup clears backend pointer");
	check_true(user_list_backend_override == NULL, "cleanup clears user list backend override");
	check_int(tm_user_list_reload == 0 ? 1 : 0, 1, "cleanup resets full list timer");
	check_int(tm_user_online_list_reload == 0 ? 1 : 0, 1, "cleanup resets online list timer");
	backend_phpbb_loader_cleanup();
	check_int(destroy_calls, 1, "second cleanup does not destroy again");
}

int main(void)
{
	printf("Testing #0: UTF-8 and CID helpers ...\n");
	reset_fake();
	{
		char buf[8];
		copy_utf8_limit(buf, 0, "abc");
		check_true(1, "zero-size copy returns without writing");
		copy_utf8_limit(buf, sizeof(buf), NULL);
		check_str(buf, "", "NULL source copies empty");
		copy_utf8_limit(buf, sizeof(buf), "abcdefg");
		check_str(buf, "abcdefg", "ASCII truncation fits");
		copy_utf8_limit(buf, 8, "abcdef中");
		check_str(buf, "abcdef", "UTF-8 character not split on truncation");
		copy_utf8_limit(buf, 8, "a中");
		check_str(buf, "a中", "UTF-8 character retained when it fits");
	}
	check_int(phpbb_make_cid(1, NULL) == phpbb_make_cid(1, ""), 1, "NULL revision matches empty revision");
	check_int(phpbb_make_cid(1, "a") != phpbb_make_cid(1, "b"), 1, "different revisions produce different cids");
	check_int((phpbb_make_cid(1, "a") & 1), 1, "cid is always odd");

	test_load_sections();
	test_initial_snapshot();
	test_poll_changes();
	test_attachments();
	test_reparent_branches();
	test_wrappers();
	test_user_list_refresh();

	printf("backend_phpbb_loader: %d of %d checks passed\n", check_count - failed_count, check_count);
	return failed_count == 0 ? 0 : 1;
}
