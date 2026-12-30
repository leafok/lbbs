/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * backend_phpbb_section
 *   - phpBB topic topology operations on LBBS section lists
 *
 * Copyright (C) 2004-2005, 2025-2026  Ling YE <leaflet@leafok.com>
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "backend_phpbb_section.h"
#include "log.h"
#include "section_list.h"

static int backend_phpbb_find_promotable_root(SECTION_LIST *p_section, int32_t new_root_aid,
											  ARTICLE **pp_new_root, ARTICLE **pp_old_root)
{
	ARTICLE *p_new_root;
	ARTICLE *p_old_root;
	ARTICLE *p_article;
	int found = 0;

	if (p_section == NULL)
	{
		log_error("NULL pointer error");
		return -1;
	}
	p_new_root = article_block_find_by_aid(new_root_aid);
	if (p_new_root == NULL)
	{
		log_error("backend_phpbb_find_promotable_root(aid = %d) error: article not found", new_root_aid);
		return -2;
	}
	if (p_section->sid != p_new_root->sid)
	{
		log_error("backend_phpbb_find_promotable_root() error: section sid %d != article sid %d",
				  p_section->sid, p_new_root->sid);
		return -2;
	}
	if (p_new_root->tid == 0)
	{
		return 1; // Already root of its topic
	}
	p_old_root = article_block_find_by_aid(p_new_root->tid);
	if (p_old_root == NULL || p_old_root->tid != 0)
	{
		log_error("backend_phpbb_find_promotable_root(aid = %d) error: old root %d not found or not root",
				  new_root_aid, (int)p_new_root->tid);
		return -2;
	}
	p_article = p_old_root;
	do
	{
		if (p_article == p_new_root)
		{
			found = 1;
			break;
		}
		p_article = p_article->p_topic_next;
	} while (p_article != p_old_root);
	if (!found)
	{
		log_error("backend_phpbb_find_promotable_root(aid = %d) error: article not in topic of root %d",
				  new_root_aid, (int)p_old_root->aid);
		return -2;
	}
	if (pp_new_root != NULL)
	{
		*pp_new_root = p_new_root;
	}
	if (pp_old_root != NULL)
	{
		*pp_old_root = p_old_root;
	}
	return 0;
}

static void backend_phpbb_promote_root_in_place(SECTION_LIST *p_section, ARTICLE *p_new_root, ARTICLE *p_old_root)
{
	ARTICLE *p_article;

	if (p_old_root->visible != p_new_root->visible)
	{
		if (p_new_root->visible)
		{
			p_section->visible_topic_count++;
		}
		else
		{
			p_section->visible_topic_count--;
		}
	}

	p_article = p_new_root;
	do
	{
		p_article->tid = (p_article == p_new_root ? 0 : p_new_root->aid);
		p_article = p_article->p_topic_next;
	} while (p_article != p_new_root);
}

static void backend_phpbb_detach_topic_node_as_root(SECTION_LIST *p_section, ARTICLE *p_article)
{
	ARTICLE *p_prior;
	ARTICLE *p_next;

	p_prior = p_article->p_topic_prior;
	p_next = p_article->p_topic_next;
	p_prior->p_topic_next = p_next;
	p_next->p_topic_prior = p_prior;

	p_article->p_topic_prior = p_article;
	p_article->p_topic_next = p_article;
	p_article->tid = 0;

	p_section->topic_count++;
	if (p_article->visible)
	{
		p_section->visible_topic_count++;
	}
}

int backend_phpbb_reroot_topic(SECTION_LIST *p_section, int32_t new_root_aid)
{
	ARTICLE *p_new_root = NULL;
	ARTICLE *p_old_root = NULL;
	int ret;

	ret = backend_phpbb_find_promotable_root(p_section, new_root_aid, &p_new_root, &p_old_root);
	if (ret != 0)
	{
		return ret < 0 ? ret : 0;
	}

	backend_phpbb_promote_root_in_place(p_section, p_new_root, p_old_root);
	backend_phpbb_detach_topic_node_as_root(p_section, p_old_root);
	return 0;
}

// Promote an existing reply to be the root of the same topic without
// splitting the topic circle: the new root gets tid 0 and every other member
// is rebound to its AID.
int backend_phpbb_promote_topic_root(SECTION_LIST *p_section, int32_t new_root_aid)
{
	ARTICLE *p_new_root = NULL;
	ARTICLE *p_old_root = NULL;
	int ret;

	ret = backend_phpbb_find_promotable_root(p_section, new_root_aid, &p_new_root, &p_old_root);
	if (ret != 0)
	{
		return ret < 0 ? ret : 0;
	}

	backend_phpbb_promote_root_in_place(p_section, p_new_root, p_old_root);
	return 0;
}

// Merge two topic circles in one section into one topic rooted at dest_root_aid.
// The source root and all of its members become replies of the destination root.
int backend_phpbb_merge_topics(SECTION_LIST *p_section, int32_t dest_root_aid, int32_t src_root_aid)
{
	ARTICLE *p_dest_root;
	ARTICLE *p_src_root;
	ARTICLE *p_dest_tail;
	ARTICLE *p_src_tail;
	ARTICLE *p_article;

	if (p_section == NULL)
	{
		log_error("NULL pointer error");
		return -1;
	}
	if (dest_root_aid == src_root_aid)
	{
		return 0;
	}

	p_dest_root = article_block_find_by_aid(dest_root_aid);
	p_src_root = article_block_find_by_aid(src_root_aid);
	if (p_dest_root == NULL || p_src_root == NULL)
	{
		log_error("backend_phpbb_merge_topics(%d, %d) error: article not found",
				  dest_root_aid, src_root_aid);
		return -2;
	}
	if (p_dest_root->sid != p_section->sid || p_src_root->sid != p_section->sid)
	{
		log_error("backend_phpbb_merge_topics(%d, %d) error: section sid mismatch",
				  dest_root_aid, src_root_aid);
		return -2;
	}
	if (p_dest_root->tid != 0 || p_src_root->tid != 0)
	{
		log_error("backend_phpbb_merge_topics(%d, %d) error: both articles must be topic roots",
				  dest_root_aid, src_root_aid);
		return -2;
	}

	// Splice the source circle before the destination root:
	//   dest circle -> src root -> ... -> src tail -> dest root
	p_dest_tail = p_dest_root->p_topic_prior;
	p_src_tail = p_src_root->p_topic_prior;

	p_dest_tail->p_topic_next = p_src_root;
	p_src_root->p_topic_prior = p_dest_tail;
	p_src_tail->p_topic_next = p_dest_root;
	p_dest_root->p_topic_prior = p_src_tail;

	// Rebind every source member to the destination root
	p_article = p_src_root;
	do
	{
		p_article->tid = dest_root_aid;
		p_article = p_article->p_topic_next;
	} while (p_article != p_src_root);

	p_dest_root->tid = 0;
	p_section->topic_count--;
	if (p_src_root->visible)
	{
		p_section->visible_topic_count--;
	}

	return 0;
}

int backend_phpbb_move_article(SECTION_LIST *p_section_src, SECTION_LIST *p_section_dest,
							   int32_t aid, int32_t dest_tid)
{
	ARTICLE *p_article;
	ARTICLE *p_dest_root = NULL;
	int was_root;
	int will_be_root;
	int same_section;
	int ret;

	if (p_section_src == NULL || p_section_dest == NULL)
	{
		log_error("NULL pointer error");
		return -1;
	}

	p_article = article_block_find_by_aid(aid);
	if (p_article == NULL)
	{
		log_error("backend_phpbb_move_article(aid = %d) error: article not found", aid);
		return -2;
	}
	if (p_article->sid != p_section_src->sid)
	{
		log_error("backend_phpbb_move_article() error: src section sid %d != article %d sid %d",
				  p_section_src->sid, (int)p_article->aid, (int)p_article->sid);
		return -2;
	}
	if (dest_tid == aid)
	{
		log_error("backend_phpbb_move_article(aid = %d) error: cannot attach article to itself", aid);
		return -2;
	}

	same_section = (p_section_src == p_section_dest);
	was_root = (p_article->tid == 0);
	will_be_root = (dest_tid == 0);

	if (!will_be_root)
	{
		p_dest_root = article_block_find_by_aid(dest_tid);
		if (p_dest_root == NULL || p_dest_root->tid != 0 || p_dest_root->sid != p_section_dest->sid)
		{
			log_error("backend_phpbb_move_article(aid = %d) error: destination root %d invalid",
					  aid, dest_tid);
			return -2;
		}
	}

	if (same_section && p_article->tid == dest_tid)
	{
		return 0; // Already in the requested topic
	}
	if (was_root && will_be_root && same_section)
	{
		return 0; // Already a standalone root in the same section
	}
	if (was_root && p_article->p_topic_next != p_article)
	{
		log_error("backend_phpbb_move_article(aid = %d) error: root still has replies in topic", aid);
		return -2;
	}
	if (!was_root && p_article->p_topic_next == p_article)
	{
		log_error("backend_phpbb_move_article(aid = %d) error: reply has no topic circle", aid);
		return -2;
	}

	// Detach from the old topic circle and make it a standalone root
	if (!was_root)
	{
		backend_phpbb_detach_topic_node_as_root(p_section_src, p_article);
	}

	// Move the standalone root to the destination section
	if (!same_section)
	{
		ret = section_list_move_topic(p_section_src, p_section_dest, aid);
		if (ret < 0)
		{
			log_error("backend_phpbb_move_article(aid = %d) error: move between sections failed", aid);
			return ret;
		}
	}

	// Link the standalone root into the destination topic circle as a reply
	if (!will_be_root)
	{
		ret = backend_phpbb_merge_topics(p_section_dest, dest_tid, aid);
		if (ret < 0)
		{
			log_error("backend_phpbb_move_article(aid = %d) error: attach to root %d failed", aid, dest_tid);
			return ret;
		}
	}

	return 0;
}

int backend_phpbb_locate_article_aid(const SECTION_LIST *p_section, const ARTICLE *p_article_cur,
									 int direction, int step, int32_t *p_aid)
{
	const ARTICLE *p_iter;
	int32_t step_aid;
	int32_t aid = 0;
	int visited;

	if (p_section == NULL || p_article_cur == NULL || p_aid == NULL)
	{
		log_error("NULL pointer error");
		return -1;
	}
	if (direction != 1 && direction != -1)
	{
		*p_aid = 0;
		return 0;
	}

	if (step >= BBS_article_limit_per_section)
	{
		const ARTICLE *p_root = p_article_cur;

		// tid == 0 identifies the topic root and therefore the topic boundary.
		visited = 0;
		while (p_root != NULL && p_root->tid != 0 && visited < p_section->article_count)
		{
			p_root = p_root->p_topic_next;
			visited++;
		}
		if (p_root == NULL || p_root->tid != 0)
		{
			log_error("backend_phpbb_locate_article_aid(aid = %d) error: topic root not found",
					  p_article_cur->aid);
		}
		else if (direction == -1)
		{
			aid = (p_root->visible ? p_root->aid : 0);
		}
		else
		{
			p_iter = p_root->p_topic_prior;
			visited = 0;
			while (p_iter != NULL && p_iter != p_root && !p_iter->visible && visited < p_section->article_count)
			{
				p_iter = p_iter->p_topic_prior;
				visited++;
			}
			aid = (p_iter != NULL && p_iter != p_root && p_iter->visible ? p_iter->aid : 0);
		}

		*p_aid = aid;
		return 0;
	}

	// The topic circle is not guaranteed to follow AID order, so each pass
	// picks the nearest visible member in the requested direction.
	step_aid = p_article_cur->aid;
	while (step > 0)
	{
		int32_t next_aid = 0;

		p_iter = p_article_cur->p_topic_next;
		visited = 0;
		while (p_iter != NULL && p_iter != p_article_cur && visited < p_section->article_count)
		{
			if (p_iter->visible &&
				(direction == 1
					 ? (p_iter->aid > step_aid && (next_aid == 0 || p_iter->aid < next_aid))
					 : (p_iter->aid < step_aid && (next_aid == 0 || p_iter->aid > next_aid))))
			{
				next_aid = p_iter->aid;
			}

			p_iter = p_iter->p_topic_next;
			visited++;
		}
		if (next_aid == 0)
		{
			break;
		}

		aid = next_aid;
		step_aid = next_aid;
		step--;
	}

	*p_aid = aid;
	return 0;
}
