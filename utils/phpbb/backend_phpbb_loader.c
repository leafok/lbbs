/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * backend_phpbb_loader
 *   - project phpBB snapshot/change events into LBBS shared-memory article lists
 *
 * Copyright (C) 2004-2005, 2025-2027  Ling YE <leaflet@leafok.com>
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "backend_phpbb_loader.h"
#include "backend_phpbb_section.h"
#include "backend_phpbb_text.h"
#include "backend_phpbb_user_list.h"
#include "article_cache.h"
#include "bbs.h"
#include "common.h"
#include "ip_mask.h"
#include "log.h"
#include "section_list.h"
#include "user_list.h"
#include "user_priv.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static char phpbb_changes_cursor[64] = "0";
static BBS_BACKEND_PHPBB *phpbb_loader_backend = NULL;
static time_t tm_user_list_reload = 0;
static time_t tm_user_online_list_reload = 0;

typedef struct _pending_reparent_t
{
	int32_t sid;
	int32_t aid;
	int32_t dest_tid;
	int8_t visible;
	struct _pending_reparent_t *next;
} PENDING_REPARENT;

typedef struct _apply_ctx_t
{
	int global_locked;
	int appended;
	int updated;
	int removed;
	PENDING_REPARENT *pending_head;
} APPLY_CTX;

static void copy_utf8_limit(char *dst, size_t dst_size, const char *src)
{
	const unsigned char *p = (const unsigned char *)(src != NULL ? src : "");
	size_t n = 0;

	if (dst_size == 0)
	{
		return;
	}

	// Keep the destination terminated while copying so concurrent readers of a shared field never overrun
	dst[dst_size - 1] = '\0';

	while (*p != 0 && n + 1 < dst_size)
	{
		size_t clen = 1;
		unsigned char c = *p;

		if ((c & 0xe0) == 0xc0)
		{
			clen = 2;
		}
		else if ((c & 0xf0) == 0xe0)
		{
			clen = 3;
		}
		else if ((c & 0xf8) == 0xf0)
		{
			clen = 4;
		}
		if (n + clen >= dst_size)
		{
			break;
		}
		{
			size_t i;
			for (i = 1; i < clen; i++)
			{
				if ((p[i] & 0xc0) != 0x80)
				{
					clen = 1;
					break;
				}
			}
		}
		memcpy(dst + n, p, clen);
		n += clen;
		p += clen;
	}
	dst[n] = '\0';
}

static int32_t phpbb_make_cid(int64_t article_id, const char *revision)
{
	uint64_t h = 1469598103934665603ULL;
	char key[224];
	const unsigned char *p;
	int n;

	n = snprintf(key, sizeof(key), "%lld:%s", (long long)article_id, revision != NULL ? revision : "");
	if (n < 0)
	{
		key[0] = '\0';
	}
	for (p = (const unsigned char *)key; *p != 0; p++)
	{
		h ^= (uint64_t)*p;
		h *= 1099511628211ULL;
	}
	return (int32_t)((h & 0x7fffffffULL) | 1ULL);
}

static void phpbb_build_master_list(const BBS_BACKEND_BOARD *board, char *master_list, size_t master_list_size)
{
	int i;
	int moderator_count = board->moderator_count;
	size_t used = 0;

	if (master_list_size == 0)
	{
		return;
	}
	master_list[0] = '\0';
	if (moderator_count > BBS_BACKEND_MODERATOR_MAX)
	{
		moderator_count = BBS_BACKEND_MODERATOR_MAX;
	}
	for (i = 0; i < moderator_count; i++)
	{
		char name[BBS_username_max_len + 1];
		size_t name_len;

		copy_utf8_limit(name, sizeof(name), board->moderators[i]);
		name_len = strlen(name);
		if (name_len == 0 || used + name_len + 2 > master_list_size)
		{
			continue;
		}
		memcpy(master_list + used, name, name_len);
		used += name_len;
		master_list[used++] = ' ';
		master_list[used] = '\0';
	}
}

typedef struct _phpbb_section_ctx_t
{
	int *count;
	SECTION_CLASS classes[BBS_max_class];
	int class_count;
	int32_t next_class_order;
	int32_t next_section_order;
	int need_reorder;
} PHPBB_SECTION_CTX;

static SECTION_CLASS *phpbb_find_class(PHPBB_SECTION_CTX *ctx, int32_t class_id)
{
	int i;

	for (i = 0; i < ctx->class_count; i++)
	{
		if (ctx->classes[i].cid == class_id)
		{
			return &ctx->classes[i];
		}
	}
	return NULL;
}

static SECTION_CLASS *phpbb_add_class(PHPBB_SECTION_CTX *ctx, int32_t class_id,
									  const char *name, const char *title)
{
	SECTION_CLASS *p_class;

	if (ctx->class_count >= BBS_max_class)
	{
		log_error("phpBB section class count reached limit %d", BBS_max_class);
		return NULL;
	}
	p_class = &ctx->classes[ctx->class_count++];
	memset(p_class, 0, sizeof(*p_class));
	p_class->cid = class_id;
	p_class->sort_order = ctx->next_class_order++;
	copy_utf8_limit(p_class->name, sizeof(p_class->name), name);
	copy_utf8_limit(p_class->title, sizeof(p_class->title), title);
	return p_class;
}

static int phpbb_section_cb(void *ctx, const BBS_BACKEND_BOARD *board)
{
	PHPBB_SECTION_CTX *p_ctx = ctx;
	SECTION_CLASS *p_class;
	SECTION_LIST *p_section;
	char sname[BBS_section_name_max_len + 1];
	char stitle[BBS_section_title_max_len + 1];
	char master_list[(BBS_username_max_len + 1) * 3 + 1];
	char fallback[BBS_section_class_name_max_len + 1];
	int ret;
	int existed;

	if (board->type == 0) // FORUM_CAT
	{
		p_class = phpbb_find_class(p_ctx, board->board_id);
		if (p_class == NULL)
		{
			p_class = phpbb_add_class(p_ctx, board->board_id, board->name,
									  board->title[0] != '\0' ? board->title : board->name);
			return (p_class != NULL ? 0 : -1);
		}
		copy_utf8_limit(p_class->name, sizeof(p_class->name), board->name);
		copy_utf8_limit(p_class->title, sizeof(p_class->title),
						board->title[0] != '\0' ? board->title : board->name);
		return 0;
	}
	if (board->type != 1) // FORUM_POST; skip link (2)
	{
		return 0;
	}

	p_class = phpbb_find_class(p_ctx, board->parent_id);
	if (p_class == NULL)
	{
		if (board->parent_id == 0)
		{
			snprintf(fallback, sizeof(fallback), "默认");
		}
		else
		{
			snprintf(fallback, sizeof(fallback), "分类%d", (int)board->parent_id);
		}
		p_class = phpbb_add_class(p_ctx, board->parent_id, fallback, fallback);
		if (p_class == NULL)
		{
			return -1;
		}
	}

	copy_utf8_limit(sname, sizeof(sname), board->name);
	if (sname[0] == '\0')
	{
		snprintf(sname, sizeof(sname), "f%d", (int)board->board_id);
	}
	copy_utf8_limit(stitle, sizeof(stitle), board->title[0] != '\0' ? board->title : board->name);
	phpbb_build_master_list(board, master_list, sizeof(master_list));

	p_section = section_list_find_by_sid(board->board_id);
	existed = (p_section != NULL);
	if (p_section == NULL)
	{
		p_section = section_list_create(board->board_id, sname, stitle, master_list);
		if (p_section == NULL)
		{
			log_error("section_list_create(sid=%d) error", (int)board->board_id);
			return -1;
		}
		p_ctx->need_reorder = 1;
	}

	if (section_list_rw_lock(p_section) < 0)
	{
		return -1;
	}
	if (existed)
	{
		ret = section_list_update(p_section, sname, stitle, master_list);
		if (ret < 0)
		{
			log_error("section_list_update(sid=%d) error", (int)board->board_id);
			(void)section_list_rw_unlock(p_section);
			return -1;
		}
	}
	if (p_section->class_id != board->parent_id ||
		p_section->section_sort_order != p_ctx->next_section_order)
	{
		p_ctx->need_reorder = 1;
	}
	p_section->class_id = board->parent_id;
	p_section->read_user_level = board->can_read ? 0 : P_USER;
	p_section->write_user_level = (board->can_post || board->can_reply) ? 0 : P_USER;
	p_section->enable = 1;
	p_section->ex_article_count = 0;
	p_section->section_sort_order = p_ctx->next_section_order++;
	if (section_list_rw_unlock(p_section) < 0)
	{
		return -1;
	}

	(*p_ctx->count)++;
	return 0;
}

int phpbb_loader_load_sections(BBS_BACKEND_PHPBB *backend)
{
	char err[512];
	int count = 0;
	int ret;
	int ret_sync;
	PHPBB_SECTION_CTX ctx;

	memset(&ctx, 0, sizeof(ctx));
	ctx.count = &count;

	if (bbs_backend_phpbb_boards(backend, 0, "127.0.0.1", phpbb_section_cb, &ctx, NULL, err, sizeof(err)) != 0)
	{
		log_error("phpbb_loader_load_sections() error: %s", err);
		ret = -1;
	}
	else
	{
		ret = 0;
	}

	// Section updates stay per-section; only class table changes, new sections or changed
	// section order make section_list_sync_classes take the global write lock.
	ret_sync = section_list_sync_classes(ctx.classes, ctx.class_count, ctx.need_reorder);
	if (ret_sync < 0)
	{
		log_error("section_list_sync_classes() error (%d)", ret_sync);
		if (ret >= 0)
		{
			ret = ret_sync;
		}
	}

	if (ret == 0)
	{
		log_common("Loaded %d phpBB forum section(s)", count);
	}
	return ret;
}

static void prepare_article(const BBS_BACKEND_ARTICLE *rec, SECTION_LIST *p_section, ARTICLE *article,
							char *content_lml, size_t content_lml_size, char *sub_ip, size_t sub_ip_size)
{
	int32_t aid = (int32_t)rec->article_id;
	int32_t tid = 0;
	int visible = rec->visible ? 1 : 0;

	if (rec->article_id != rec->parent_post_id)
	{
		tid = (int32_t)rec->parent_post_id;
		if (visible)
		{
			const ARTICLE *p_root = article_block_find_by_aid(tid);
			if (p_root == NULL || p_root->visible == 0)
			{
				tid = 0;
				visible = 0;
			}
		}
	}

	memset(article, 0, sizeof(*article));
	article->aid = aid;
	article->tid = tid;
	article->sid = (int32_t)rec->board_id;
	article->cid = phpbb_make_cid(rec->article_id, rec->revision);
	article->uid = rec->poster_id;
	article->attachment_count = rec->attachment_count;
	if (article->attachment_count < 0)
	{
		article->attachment_count = 0;
	}
	else if (article->attachment_count > TEXT_META_MAX_ATTACHMENTS)
	{
		article->attachment_count = TEXT_META_MAX_ATTACHMENTS;
	}
	article->visible = (int8_t)visible;
	article->excerption = 0;
	article->ontop = (tid == 0) ? (int8_t)rec->ontop : 0;
	article->lock = (int8_t)rec->lock;
	article->transship = 0;
	copy_utf8_limit(article->username, sizeof(article->username), rec->author);
	copy_utf8_limit(article->nickname, sizeof(article->nickname), rec->author);
	copy_utf8_limit(article->title, sizeof(article->title), rec->title);
	article->sub_dt = (time_t)rec->sub_dt;

	copy_utf8_limit(sub_ip, sub_ip_size, rec->sub_ip);
	if (sub_ip[0] == '\0')
	{
		snprintf(sub_ip, sub_ip_size, "0.0.0.0");
	}
	else if (strchr(sub_ip, '.') != NULL)
	{
		(void)ip_mask(sub_ip, 1, '*');
	}

	(void)bbs_backend_phpbb_text_to_lml(rec->content != NULL ? rec->content : "", content_lml, content_lml_size);
	(void)p_section;
}

static int phpbb_sync_attachment_meta(const ARTICLE *p_article, const BBS_BACKEND_ARTICLE *rec)
{
	TEXT_META_ATTACHMENT attachments[TEXT_META_MAX_ATTACHMENTS];
	int count = rec->attachment_count;
	int i;

	if (count < 0)
	{
		count = 0;
	}
	else if (count > TEXT_META_MAX_ATTACHMENTS)
	{
		count = TEXT_META_MAX_ATTACHMENTS;
	}

	memset(attachments, 0, sizeof(attachments));
	for (i = 0; i < count; i++)
	{
		attachments[i].file_aid = (int32_t)rec->attachments[i].attach_id;
		attachments[i].size = (long)rec->attachments[i].size;
		copy_utf8_limit(attachments[i].filename, sizeof(attachments[i].filename),
						rec->attachments[i].filename);
	}

	return article_cache_update_meta_attachments(VAR_ARTICLE_CACHE_DIR, p_article, attachments, count);
}

static int phpbb_attachments_differ(const ARTICLE *p_existing, const ARTICLE *p_new,
									const BBS_BACKEND_ARTICLE *rec)
{
	TEXT_META meta;
	char filename[TEXT_META_FILENAME_MAX_LEN + 1];
	int count = p_new->attachment_count;
	int i;

	if (p_existing->attachment_count != count)
	{
		return 1;
	}
	if (count <= 0)
	{
		return 0;
	}
	if (p_existing->cid != p_new->cid)
	{
		return 1;
	}
	if (article_cache_load_meta(VAR_ARTICLE_CACHE_DIR, p_existing, &meta) != 0)
	{
		return 1;
	}
	if (meta.attachment_count != count)
	{
		return 1;
	}
	for (i = 0; i < count; i++)
	{
		copy_utf8_limit(filename, sizeof(filename), rec->attachments[i].filename);
		if (meta.attachments[i].file_aid != (int32_t)rec->attachments[i].attach_id ||
			meta.attachments[i].size != (long)rec->attachments[i].size ||
			strcmp(meta.attachments[i].filename, filename) != 0)
		{
			return 1;
		}
	}
	return 0;
}

static int phpbb_apply_article(APPLY_CTX *ctx, const BBS_BACKEND_ARTICLE *rec)
{
	SECTION_LIST *p_section;
	SECTION_LIST *p_section_src = NULL;
	ARTICLE new_article;
	ARTICLE *p_existing;
	char sub_ip[BBS_BACKEND_IP_MAX_LEN];
	char *content_lml;
	size_t content_len;
	int locked_here = 0;
	int locked_src = 0;
	int skip_update = 0;
	int section_moved = 0;
	int is_move = 0;
	int ret = 0;
	int visible;

	if (rec->article_id <= 0 || rec->board_id <= 0)
	{
		return 0;
	}

	// Individual post-move records are superseded by the topic event emitted
	// after phpBB finishes syncing the source and destination topics.
	if (strcmp(rec->entity, "post") == 0 && strcmp(rec->action, "move") == 0)
	{
		return 0;
	}

	p_section = section_list_find_by_sid((int32_t)rec->board_id);
	if (p_section == NULL)
	{
		log_error("phpbb_loader: unknown board_id=%d for article_id=%lld",
				  (int)rec->board_id, (long long)rec->article_id);
		return 0;
	}

	content_len = (rec->content != NULL) ? strlen(rec->content) : 0;
	content_lml = malloc(content_len * 2 + 64);
	if (content_lml == NULL)
	{
		log_error("phpbb_loader: OOM for article content");
		return -1;
	}

	p_existing = article_block_find_by_aid((int32_t)rec->article_id);
	if (!ctx->global_locked && p_existing != NULL &&
		p_existing->sid != (int32_t)rec->board_id)
	{
		p_section_src = section_list_find_by_sid(p_existing->sid);
		if (p_section_src != NULL)
		{
			if (section_list_rw_lock(p_section_src) < 0)
			{
				free(content_lml);
				return -1;
			}
			locked_src = 1;
		}
	}

	if (!ctx->global_locked)
	{
		if (section_list_rw_lock(p_section) < 0)
		{
			if (locked_src)
			{
				(void)section_list_rw_unlock(p_section_src);
			}
			free(content_lml);
			return -1;
		}
		locked_here = 1;
	}

	prepare_article(rec, p_section, &new_article, content_lml, content_len * 2 + 64, sub_ip, sizeof(sub_ip));
	is_move = (strcmp(rec->action, "move") == 0 || strcmp(rec->action, "reroot") == 0);

	if (!skip_update && p_existing != NULL && p_existing->sid != p_section->sid)
	{
		if (p_section_src == NULL)
		{
			p_section_src = section_list_find_by_sid(p_existing->sid);
		}
		if (p_section_src == NULL)
		{
			log_error("phpbb_loader: move article aid=%d unknown source section sid=%d",
					  (int)p_existing->aid, (int)p_existing->sid);
			skip_update = 1;
			ret = -1;
		}
		else
		{
			if (p_existing->ontop)
			{
				p_existing->ontop = 0;
				(void)section_list_update_article_ontop(p_section_src, p_existing);
			}
			if (p_existing->tid == 0 && new_article.tid == 0)
			{
				if (section_list_move_topic(p_section_src, p_section, p_existing->aid) < 0)
				{
					log_error("phpbb_loader: move topic aid=%d from sid=%d to sid=%d failed",
							  (int)p_existing->aid, (int)p_section_src->sid, (int)p_section->sid);
					skip_update = 1;
					ret = -1;
				}
				else
				{
					section_moved = 1;
				}
			}
			else if (backend_phpbb_move_article(p_section_src, p_section, p_existing->aid, new_article.tid) < 0)
			{
				log_error("phpbb_loader: move article aid=%d from sid=%d to sid=%d root=%d failed",
						  (int)p_existing->aid, (int)p_section_src->sid, (int)p_section->sid,
						  (int)new_article.tid);
				skip_update = 1;
				ret = -1;
			}
			else
			{
				section_moved = 1;
				log_common("phpBB article move: aid=%d sid=%d -> %d root=%d",
						   (int)p_existing->aid, (int)p_section_src->sid, (int)p_section->sid,
						   (int)new_article.tid);
			}
		}
	}

	if (!skip_update && p_existing != NULL && p_existing->tid != new_article.tid)
	{
		if (p_existing->tid == 0 && new_article.tid != 0 && p_existing->p_topic_next != p_existing)
		{
			// Restoring an old first post re-emits the other root topic with its
			// posts re-parented to the restored root: merge the whole source topic
			// chain into the destination root chain.
			ARTICLE *p_dest_root = article_block_find_by_aid(new_article.tid);

			if (p_dest_root == NULL || p_dest_root->tid != 0 ||
				p_dest_root->sid != p_section->sid ||
				backend_phpbb_merge_topics(p_section, new_article.tid, p_existing->aid) < 0)
			{
				log_error("phpbb_loader: merge topic aid=%d into root=%d failed",
						  (int)p_existing->aid, (int)new_article.tid);
				skip_update = 1;
				ret = -1;
			}
			else
			{
				section_moved = 1;
				log_common("phpBB topic merge: aid=%d into root=%d",
						   (int)p_existing->aid, (int)new_article.tid);
			}
		}
		else if (strcmp(rec->action, "reroot") == 0 ||
				 (strcmp(rec->entity, "post") == 0 &&
				  new_article.tid == 0 && p_existing->tid != 0))
		{
			int32_t new_root_aid = (new_article.tid == 0) ? p_existing->aid : new_article.tid;
			int old_root_kept = (p_existing->tid == 0 && new_article.tid != 0);

			if (backend_phpbb_reroot_topic(p_section, new_root_aid) < 0)
			{
				log_error("phpbb_loader: reroot topic new_root=%d (article=%d) failed",
						  (int)new_root_aid, (int)p_existing->aid);
				skip_update = 1;
				ret = -1;
			}
			else if (p_existing->tid != new_article.tid && !old_root_kept)
			{
				log_error("phpbb_loader: reroot topic new_root=%d left article=%d tid=%d (want %d)",
						  (int)new_root_aid, (int)p_existing->aid, (int)p_existing->tid, (int)new_article.tid);
				skip_update = 1;
				ret = -1;
			}
			else
			{
				log_common("phpBB topic reroot: new_root=%d (article=%d)", (int)new_root_aid, (int)p_existing->aid);
			}
		}
		else if (strcmp(rec->action, "promote") == 0)
		{
			int32_t new_root_aid = (new_article.tid == 0) ? p_existing->aid : new_article.tid;

			if (backend_phpbb_promote_topic_root(p_section, new_root_aid) < 0 ||
				p_existing->tid != new_article.tid)
			{
				log_error("phpbb_loader: promote topic root=%d (article=%d) failed",
						  (int)new_root_aid, (int)p_existing->aid);
				skip_update = 1;
				ret = -1;
			}
			else
			{
				section_moved = 1;
				log_common("phpBB topic promote: root=%d (article=%d)", (int)new_root_aid, (int)p_existing->aid);
			}
		}
		else if (backend_phpbb_move_article(p_section, p_section, p_existing->aid, new_article.tid) < 0)
		{
			log_error("phpbb_loader: reparent article aid=%d tid=%d -> %d failed",
					  (int)p_existing->aid, (int)p_existing->tid, (int)new_article.tid);
			skip_update = 1;
			ret = -1;
		}
		else
		{
			section_moved = 1;
			log_common("phpBB article reparent: aid=%d root=%d", (int)p_existing->aid, (int)new_article.tid);
		}
	}

	if (skip_update)
	{
		// Keep the cursor moving; a reply moved independently needs topic re-rooting.
	}
	else if (p_existing == NULL)
	{
		if (section_list_append_article(p_section, &new_article) < 0)
		{
			log_error("phpbb_loader: append aid=%d failed", (int)new_article.aid);
			ret = -1;
		}
		else
		{
			if (article_cache_generate_all(VAR_ARTICLE_CACHE_DIR, &new_article, p_section, content_lml, sub_ip) < 0)
			{
				log_error("phpbb_loader: cache generate aid=%d cid=%d failed", (int)new_article.aid, (int)new_article.cid);
				ret = -1;
			}
			if (new_article.attachment_count > 0 &&
				phpbb_sync_attachment_meta(&new_article, rec) < 0)
			{
				log_error("phpbb_loader: update attachments aid=%d failed", (int)new_article.aid);
				ret = -1;
			}
			if (ctx->global_locked && rec->visible &&
				rec->article_id < rec->parent_post_id && new_article.tid == 0)
			{
				PENDING_REPARENT *p = malloc(sizeof(*p));
				if (p == NULL)
				{
					log_error("phpbb_loader: OOM for pending reparent aid=%d", (int)new_article.aid);
					ret = -1;
				}
				else
				{
					p->sid = (int32_t)rec->board_id;
					p->aid = new_article.aid;
					p->dest_tid = (int32_t)rec->parent_post_id;
					p->visible = (int8_t)(rec->visible ? 1 : 0);
					p->next = ctx->pending_head;
					ctx->pending_head = p;
				}
			}
			ctx->appended++;
		}
	}
	else
	{
		int ontop_changed;
		int ontop_value_changed;
		int content_changed;
		int attachments_changed;
		visible = new_article.visible;
		ontop_value_changed = (p_existing->ontop != new_article.ontop);
		ontop_changed = ((p_existing->ontop != 0) != (new_article.ontop != 0));
		content_changed = (is_move || section_moved ||
						   p_existing->cid != new_article.cid ||
						   p_existing->title[0] == '\0' ||
						   strcmp(p_existing->title, new_article.title) != 0 ||
						   p_existing->visible != new_article.visible ||
						   p_existing->lock != new_article.lock ||
						   ontop_value_changed);
		attachments_changed = phpbb_attachments_differ(p_existing, &new_article, rec);
		if (content_changed || attachments_changed)
		{
			if (content_changed)
			{
				p_existing->cid = new_article.cid;
				copy_utf8_limit(p_existing->username, sizeof(p_existing->username), new_article.username);
				copy_utf8_limit(p_existing->nickname, sizeof(p_existing->nickname), new_article.nickname);
				copy_utf8_limit(p_existing->title, sizeof(p_existing->title), new_article.title);
				p_existing->sub_dt = new_article.sub_dt;
				p_existing->uid = new_article.uid;
				p_existing->lock = new_article.lock;
				p_existing->ontop = new_article.ontop;
				if (ontop_changed && section_list_update_article_ontop(p_section, p_existing) < 0)
				{
					log_error("phpbb_loader: update ontop aid=%d failed", (int)p_existing->aid);
					ret = -1;
				}

				if (article_cache_generate_all(VAR_ARTICLE_CACHE_DIR, p_existing, p_section, content_lml, sub_ip) < 0)
				{
					log_error("phpbb_loader: cache regenerate aid=%d cid=%d failed", (int)p_existing->aid, (int)p_existing->cid);
					ret = -1;
				}
				if (p_existing->visible != visible)
				{
					if (section_list_set_article_visible(p_section, p_existing->aid, (int8_t)visible) < 0)
					{
						log_error("phpbb_loader: set visible aid=%d failed", (int)p_existing->aid);
						ret = -1;
					}
					(void)section_list_calculate_page(p_section, p_existing->aid);
				}
			}
			p_existing->attachment_count = new_article.attachment_count;
			if (attachments_changed && phpbb_sync_attachment_meta(p_existing, rec) < 0)
			{
				log_error("phpbb_loader: update attachments aid=%d failed", (int)p_existing->aid);
				ret = -1;
			}
			ctx->updated++;
		}
	}

	free(content_lml);
	if (locked_here && section_list_rw_unlock(p_section) < 0)
	{
		ret = -1;
	}
	if (locked_src && section_list_rw_unlock(p_section_src) < 0)
	{
		ret = -1;
	}
	return ret;
}

static int phpbb_apply_change(APPLY_CTX *ctx, const BBS_BACKEND_ARTICLE *rec)
{
	SECTION_LIST *p_section;
	ARTICLE *p_article;
	int locked_here = 0;

	if (rec->article_id <= 0)
	{
		return 0;
	}

	// Fallback for change records without a current post row; topic events are
	// expanded into per-post article records by the worker.
	if (rec->entity[0] != '\0' && strcmp(rec->entity, "post") != 0)
	{
		return 0;
	}

	p_article = article_block_find_by_aid((int32_t)rec->article_id);
	if (p_article == NULL)
	{
		return 0;
	}
	p_section = section_list_find_by_sid(p_article->sid);
	if (p_section == NULL)
	{
		return 0;
	}
	if (!ctx->global_locked)
	{
		if (section_list_rw_lock(p_section) < 0)
		{
			return -1;
		}
		locked_here = 1;
	}

	if (strcmp(rec->action, "delete") == 0)
	{
		if (p_article->visible)
		{
			(void)section_list_set_article_visible(p_section, p_article->aid, 0);
			(void)section_list_calculate_page(p_section, p_article->aid);
			ctx->removed++;
		}
	}

	if (locked_here && section_list_rw_unlock(p_section) < 0)
	{
		return -1;
	}
	return 0;
}

static int phpbb_article_cb(void *ctx, const BBS_BACKEND_ARTICLE *rec)
{
	APPLY_CTX *apply = ctx;

	if (strcmp(rec->record_type, "change") == 0)
	{
		return phpbb_apply_change(apply, rec);
	}
	if (strcmp(rec->record_type, "article") == 0)
	{
		return phpbb_apply_article(apply, rec);
	}
	return 0;
}

static int phpbb_drain_pending_reparent(APPLY_CTX *ctx)
{
	PENDING_REPARENT *p;
	PENDING_REPARENT *p_next;
	SECTION_LIST *p_section;
	int ret = 0;

	for (p = ctx->pending_head; p != NULL; p = p_next)
	{
		p_next = p->next;
		p_section = section_list_find_by_sid(p->sid);
		if (p_section == NULL)
		{
			log_error("phpbb_loader: pending reparent aid=%d unknown sid=%d", (int)p->aid, (int)p->sid);
			ret = -1;
		}
		else
		{
			if (backend_phpbb_move_article(p_section, p_section, p->aid, p->dest_tid) < 0)
			{
				log_error("phpbb_loader: pending reparent aid=%d -> root=%d failed",
						  (int)p->aid, (int)p->dest_tid);
				ret = -1;
			}
			else if (p->visible && section_list_set_article_visible(p_section, p->aid, 1) < 0)
			{
				log_error("phpbb_loader: pending reparent set visible aid=%d failed", (int)p->aid);
				ret = -1;
			}
			else
			{
				log_common("phpBB pending reparent: aid=%d root=%d visible=%d",
						   (int)p->aid, (int)p->dest_tid, (int)p->visible);
				(void)section_list_calculate_page(p_section, p->aid);
			}
		}
		free(p);
	}
	ctx->pending_head = NULL;
	return ret;
}

int phpbb_loader_initial_snapshot(BBS_BACKEND_PHPBB *backend, int batch_limit)
{
	APPLY_CTX ctx;
	char err[512];
	char baseline[64];
	char cursor[64] = "0";
	char next_cursor[64];
	int has_more = 0;
	int count = 0;
	int total = 0;
	int limit;
	int loops = 0;

	memset(&ctx, 0, sizeof(ctx));
	limit = (batch_limit > 0) ? ((batch_limit > 1000) ? 1000 : batch_limit) : BBS_phpbb_batch_limit;

	if (bbs_backend_phpbb_cursor(backend, baseline, sizeof(baseline), err, sizeof(err)) != 0)
	{
		log_error("phpbb_loader: read change cursor failed: %s", err);
		snprintf(baseline, sizeof(baseline), "0");
	}

	if (section_list_rw_lock(NULL) < 0)
	{
		log_error("phpbb_loader: global rw lock failed");
		return -1;
	}
	ctx.global_locked = 1;

	do
	{
		if (bbs_backend_phpbb_snapshot(backend, cursor, limit, phpbb_article_cb, &ctx,
									   next_cursor, sizeof(next_cursor), &has_more, &count, err, sizeof(err)) != 0)
		{
			log_error("phpbb_loader: snapshot(cursor=%s, limit=%d) error: %s", cursor, limit, err);
			(void)section_list_rw_unlock(NULL);
			return -1;
		}
		total += count;
		snprintf(cursor, sizeof(cursor), "%s", next_cursor);
		loops++;
	} while (has_more && count > 0 && loops < 100000);

	if (ctx.pending_head != NULL)
	{
		(void)phpbb_drain_pending_reparent(&ctx);
	}

	if (section_list_rw_unlock(NULL) < 0)
	{
		log_error("phpbb_loader: global rw unlock failed");
		return -1;
	}

	snprintf(phpbb_changes_cursor, sizeof(phpbb_changes_cursor), "%s", baseline);
	log_common("phpBB initial snapshot loaded %d article(s), appended=%d, changes cursor=%s",
			   total, ctx.appended, phpbb_changes_cursor);
	return 0;
}

int phpbb_loader_poll_changes(BBS_BACKEND_PHPBB *backend, int batch_limit)
{
	APPLY_CTX ctx;
	char err[512];
	char cursor[64];
	char next_cursor[64];
	int has_more = 0;
	int count = 0;
	int limit;
	int loops = 0;

	memset(&ctx, 0, sizeof(ctx));
	limit = (batch_limit > 0) ? ((batch_limit > 1000) ? 1000 : batch_limit) : BBS_phpbb_batch_limit;
	snprintf(cursor, sizeof(cursor), "%s", phpbb_changes_cursor);

	do
	{
		if (bbs_backend_phpbb_changes(backend, cursor, limit, phpbb_article_cb, &ctx,
									  next_cursor, sizeof(next_cursor), &has_more, &count, err, sizeof(err)) != 0)
		{
			log_error("phpbb_loader: changes(cursor=%s, limit=%d) error: %s", cursor, limit, err);
			return -1;
		}
		if (count > 0)
		{
			log_common("phpBB changes: %d record(s), appended=%d, updated=%d, removed=%d, next=%s",
					   count, ctx.appended, ctx.updated, ctx.removed, next_cursor);
		}
		snprintf(cursor, sizeof(cursor), "%s", next_cursor);
		loops++;
	} while (has_more && count > 0 && loops < 1000);

	snprintf(phpbb_changes_cursor, sizeof(phpbb_changes_cursor), "%s", cursor);
	return 0;
}

int backend_phpbb_loader_init(void)
{
	tm_user_list_reload = 0;
	tm_user_online_list_reload = 0;
	if (phpbb_loader_backend != NULL)
	{
		backend_phpbb_user_list_set_backend(phpbb_loader_backend);
		return 0;
	}
	phpbb_loader_backend = bbs_backend_phpbb_create(BBS_phpbb_worker, BBS_phpbb_root, BBS_phpbb_daemon);
	if (phpbb_loader_backend == NULL)
	{
		log_error("bbs_backend_phpbb_create(%s) error", BBS_phpbb_worker);
		return -1;
	}
	backend_phpbb_user_list_set_backend(phpbb_loader_backend);
	return 0;
}

void backend_phpbb_loader_cleanup(void)
{
	tm_user_list_reload = 0;
	tm_user_online_list_reload = 0;
	backend_phpbb_user_list_set_backend(NULL);
	if (phpbb_loader_backend != NULL)
	{
		bbs_backend_phpbb_destroy(phpbb_loader_backend);
		phpbb_loader_backend = NULL;
	}
}

int backend_phpbb_loader_load_sections(int update_gen_ex)
{
	(void)update_gen_ex;
	if (phpbb_loader_backend == NULL && backend_phpbb_loader_init() < 0)
	{
		return -1;
	}
	return phpbb_loader_load_sections(phpbb_loader_backend);
}

int backend_phpbb_loader_initial_sync(void)
{
	int ret;

	if (phpbb_loader_backend == NULL && backend_phpbb_loader_init() < 0)
	{
		return -1;
	}
	ret = phpbb_loader_initial_snapshot(phpbb_loader_backend, BBS_phpbb_batch_limit);
	if (ret < 0)
	{
		return ret;
	}
	tm_user_list_reload = time(NULL);
	if (user_list_reload() < 0)
	{
		log_error("phpbb_loader: initial user list refresh failed");
	}
	tm_user_online_list_reload = time(NULL);
	if (user_online_list_reload() < 0)
	{
		log_error("phpbb_loader: initial online list refresh failed");
	}
	return 0;
}

int backend_phpbb_loader_poll(void)
{
	int ret;
	time_t now;

	if (phpbb_loader_backend == NULL && backend_phpbb_loader_init() < 0)
	{
		return BBS_BACKEND_LOADER_POLL_ERROR;
	}
	ret = phpbb_loader_poll_changes(phpbb_loader_backend, BBS_phpbb_batch_limit);
	now = time(NULL);
	if (tm_user_list_reload == 0 ||
		now - tm_user_list_reload >= BBS_user_list_load_interval)
	{
		if (user_list_reload() < 0)
		{
			log_error("phpbb_loader: user list refresh failed");
		}
		tm_user_list_reload = now;
	}
	if (tm_user_online_list_reload == 0 ||
		now - tm_user_online_list_reload >= BBS_user_online_list_load_interval)
	{
		if (user_online_list_reload() < 0)
		{
			log_error("phpbb_loader: online list refresh failed");
		}
		tm_user_online_list_reload = now;
	}
	return ret < 0 ? BBS_BACKEND_LOADER_POLL_ERROR : BBS_BACKEND_LOADER_POLL_OK;
}
