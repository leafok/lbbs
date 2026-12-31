/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * test_section_list
 *   - tester for data models and basic operations of section and article
 *
 * Copyright (C) 2004-2005, 2025-2026  Ling YE <leaflet@leafok.com>
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "bbs.h"
#include "log.h"
#include "section_list.h"
#include "trie_dict.h"
#include "user_list.h"
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

static const char ARTICLE_BLOCK_SHM_FILE[] = "~article_block_shm.dat";
static const char SECTION_LIST_SHM_FILE[] = "~section_list_shm.dat";
static const char TRIE_DICT_SHM_FILE[] = "~trie_dict_shm.dat";
static const char USER_LIST_SHM_FILE[] = "~user_list_shm.dat";

const char *sname[] = {
	"Test",
	"ABCDEFG",
	"_1234_"};

const char *stitle[] = {
	" Test Section ",
	"字母组合ABC",
	"_数字_123"};

const char *master_name[] = {
	"sysadm",
	"SYSOP",
	""};

int section_conf_count = 3;
int section_count = BBS_max_section;

int main(int argc, char *argv[])
{
	SECTION_LIST *p_section[BBS_max_section];
	ARTICLE *p_article;
	ARTICLE *p_next;
	ARTICLE article;
	int block_count;
	int i, j;
	int sid;
	int last_aid;
	int current_tid;
	int section_first_aid;
	int group_count = 100;
	int article_count;
	int step;
	int32_t page;
	int32_t offset;
	int affected_count;
	FILE *fp;

	if (log_begin("~test_section_list.log", "~test_section_list_error.log") < 0)
	{
		printf("Open log error\n");
		return -1;
	}

	log_common_redir(STDOUT_FILENO);
	log_error_redir(STDERR_FILENO);

	block_count = (int)BBS_article_limit_per_section * BBS_max_section / BBS_article_count_per_block;

	if ((fp = fopen(ARTICLE_BLOCK_SHM_FILE, "w")) == NULL)
	{
		log_error("fopen(%s) error", ARTICLE_BLOCK_SHM_FILE);
		return -1;
	}
	fclose(fp);

	if ((fp = fopen(SECTION_LIST_SHM_FILE, "w")) == NULL)
	{
		log_error("fopen(%s) error", SECTION_LIST_SHM_FILE);
		return -1;
	}
	fclose(fp);

	if ((fp = fopen(TRIE_DICT_SHM_FILE, "w")) == NULL)
	{
		log_error("fopen(%s) error", TRIE_DICT_SHM_FILE);
		return -1;
	}
	fclose(fp);

	if ((fp = fopen(USER_LIST_SHM_FILE, "w")) == NULL)
	{
		log_error("fopen(%s) error", USER_LIST_SHM_FILE);
		return -1;
	}
	fclose(fp);

	if (trie_dict_init(TRIE_DICT_SHM_FILE, TRIE_NODE_PER_POOL) < 0)
	{
		printf("trie_dict_init failed\n");
		return -1;
	}

	if (article_block_init(ARTICLE_BLOCK_SHM_FILE, block_count) < 0)
	{
		log_error("article_block_init(%s, %d) error", ARTICLE_BLOCK_SHM_FILE, block_count);
		return -2;
	}

	if (section_list_init(SECTION_LIST_SHM_FILE) < 0)
	{
		log_error("section_list_pool_init(%s) error", SECTION_LIST_SHM_FILE);
		return -2;
	}

	// Load user_list and online_user_list
	if (user_list_pool_init(USER_LIST_SHM_FILE) < 0)
	{
		log_error("user_list_pool_init() error");
		return -2;
	}

	printf("Testing #1 ...\n");

	last_aid = 0;

	if (section_list_rw_lock(NULL) < 0)
	{
		printf("section_list_rw_lock(sid = %d) error\n", 0);
	}

	for (i = 0; i < section_count; i++)
	{
		sid = i * 3 + 1;
		p_section[i] = section_list_create(sid,
										   sname[i % section_conf_count],
										   stitle[i % section_conf_count],
										   master_name[i % section_conf_count]);
		if (p_section[i] == NULL)
		{
			printf("section_list_create(i = %d) error\n", i);
			return -3;
		}

		// Only the first three sections are enabled; the rest of the pool is filled with
		// disabled duplicates so the prefix query also proves its enable filter
		p_section[i]->enable = (i < section_conf_count ? 1 : 0);

		if (get_section_index(p_section[i]) != i)
		{
			printf("get_section_index(i = %d) error\n", i);
			return -3;
		}
	}

	for (i = 0; i < section_conf_count; i++)
	{
		if (section_list_find_by_name(sname[i]) == NULL)
		{
			printf("section_list_find_by_name(%s) error\n", sname[i]);
			return -3;
		}
	}

	for (i = 0; i < section_count; i++)
	{
		sid = i * 3 + 1;
		if (section_list_find_by_sid(sid) == NULL || section_list_find_by_sid(sid)->sid != sid)
		{
			printf("section_list_find_by_sid(%d) error\n", sid);
			return -3;
		}
	}

	if (section_list_rw_unlock(NULL) < 0)
	{
		printf("section_list_rw_unlock(sid = %d) error\n", 0);
	}

	printf("Testing #1b: section prefix query ...\n");
	{
		int32_t q_sids[4];
		char q_snames[4][BBS_section_name_max_len + 1];
		int qret;

		qret = query_section_info_by_name_prefix("a", 4, q_sids, q_snames);
		if (qret != 1 || q_sids[0] != 4 || strcmp(q_snames[0], "ABCDEFG") != 0)
		{
			printf("query prefix 'a' error: ret=%d\n", qret);
			return -3;
		}
		qret = query_section_info_by_name_prefix("te", 4, q_sids, q_snames);
		if (qret != 1 || q_sids[0] != 1 || strcmp(q_snames[0], "Test") != 0)
		{
			printf("query prefix 'te' error: ret=%d\n", qret);
			return -3;
		}
		qret = query_section_info_by_name_prefix("_1", 4, q_sids, q_snames);
		if (qret != 1 || q_sids[0] != 7 || strcmp(q_snames[0], "_1234_") != 0)
		{
			printf("query prefix '_1' error: ret=%d\n", qret);
			return -3;
		}
		qret = query_section_info_by_name_prefix("", 4, q_sids, q_snames);
		if (qret != 3 || q_sids[0] != 7 || q_sids[1] != 4 || q_sids[2] != 1 ||
			strcmp(q_snames[0], "_1234_") != 0 || strcmp(q_snames[1], "ABCDEFG") != 0 ||
			strcmp(q_snames[2], "Test") != 0)
		{
			printf("query all matches error: ret=%d\n", qret);
			return -3;
		}
		qret = query_section_info_by_name_prefix("", 2, q_sids, q_snames);
		if (qret != 2 || q_sids[0] != 7 || q_sids[1] != 4)
		{
			printf("query max count error: ret=%d\n", qret);
			return -3;
		}
		if (query_section_info_by_name_prefix("zzz", 4, q_sids, q_snames) != 0)
		{
			printf("query no-match error\n");
			return -3;
		}
		if (query_section_info_by_name_prefix(NULL, 4, q_sids, q_snames) != -1 ||
			query_section_info_by_name_prefix("t", 0, q_sids, q_snames) != -1)
		{
			printf("query invalid argument error\n");
			return -3;
		}
	}

	for (j = 0; j < BBS_article_limit_per_section; j++)
	{
		for (i = 0; i < section_count; i++)
		{
			last_aid++;

			// Set article data
			article.aid = last_aid;
			article.tid = 0;
			article.sid = i * 3 + 1;
			article.cid = article.aid;
			article.uid = 1;
			article.visible = 1;
			article.excerption = 0;
			article.ontop = 0;
			article.lock = 0;
			article.transship = 0;

			if (section_list_rw_lock(p_section[i]) < 0)
			{
				printf("section_list_rw_lock(sid = %d) error\n", p_section[i]->sid);
				break;
			}

			if (section_list_append_article(p_section[i], &article) < 0)
			{
				printf("append article (aid = %d) error at section %d index %d\n", article.aid, i, j);
				break;
			}

			if (section_list_rw_unlock(p_section[i]) < 0)
			{
				printf("section_list_rw_unlock(sid = %d) error %d\n", p_section[i]->sid, errno);
				break;
			}
		}
	}

	if (last_aid != article_block_last_aid())
	{
		printf("last_aid != %d\n", article_block_last_aid());
	}

	if (article_block_article_count() != section_count * BBS_article_limit_per_section)
	{
		printf("article_block_article_count() error %d != %d * %d\n",
			   article_block_article_count(), section_count, BBS_article_limit_per_section);
	}

	for (i = 1; i <= section_count * BBS_article_limit_per_section; i++)
	{
		p_article = article_block_find_by_aid(i);
		if (p_article == NULL || p_article->aid != i)
		{
			printf("article_block_find_by_aid(%d) error\n", i);
			break;
		}
	}

	printf("Testing #2 ...\n");

	if (section_list_rw_lock(NULL) < 0)
	{
		printf("section_list_rw_lock(sid = %d) error\n", 0);
	}

	if (article_block_reset() != 0)
	{
		log_error("article_block_reset() error");
		return -4;
	}

	for (i = 0; i < section_count; i++)
	{
		section_list_reset_articles(p_section[i]);
	}

	if (section_list_rw_unlock(NULL) < 0)
	{
		printf("section_list_rw_unlock(sid = %d) error\n", 0);
	}

	last_aid = 0;

	for (i = 0; i < section_count; i++)
	{
		section_first_aid = last_aid + 1;

		if (section_list_rw_lock(p_section[i]) < 0)
		{
			printf("section_list_rw_lock(sid = %d) error\n", p_section[i]->sid);
			break;
		}

		for (j = 0; j < BBS_article_limit_per_section; j++)
		{
			last_aid++;

			// Set article data
			article.aid = last_aid;
			// Group articles into group_count topics
			article.tid = ((article.aid < section_first_aid + group_count) ? 0 : (section_first_aid + j % group_count));
			article.sid = i * 3 + 1;
			article.cid = article.aid;
			article.uid = 1;
			article.visible = 1;
			article.excerption = 0;
			article.ontop = 0;
			article.lock = 0;
			article.transship = 0;

			if (section_list_append_article(p_section[i], &article) < 0)
			{
				printf("append article (aid = %d) error at section %d index %d\n", article.aid, i, j);
				break;
			}
		}

		if (section_list_rw_unlock(p_section[i]) < 0)
		{
			printf("section_list_rw_unlock(sid = %d) error\n", p_section[i]->sid);
			break;
		}
	}

	for (i = 0; i < section_count; i++)
	{
		if (p_section[i]->article_count == 0)
		{
			continue;
		}

		article_count = 0;
		last_aid = 0;

		if (section_list_rd_lock(p_section[i]) < 0)
		{
			printf("section_list_rd_lock(sid = %d) error\n", p_section[i]->sid);
			break;
		}

		p_article = p_section[i]->p_article_head;

		do
		{
			article_count++;

			if (p_article->aid <= last_aid)
			{
				printf("Non-ascending aid found %d <= %d at article\n", p_article->aid, last_aid);
			}
			last_aid = p_article->aid;

			p_article = p_article->p_next;
		} while (p_article != p_section[i]->p_article_head);

		if (article_count != p_section[i]->article_count)
		{
			printf("Count of articles in section %d is different from expected %d != %d\n",
				   i, article_count, p_section[i]->article_count);
			break;
		}

		if (section_list_rd_unlock(p_section[i]) < 0)
		{
			printf("section_list_rd_unlock(sid = %d) error\n", p_section[i]->sid);
			break;
		}
	}

	for (i = 0; i < section_count; i++)
	{
		if (p_section[i]->article_count == 0)
		{
			continue;
		}

		if (section_list_rd_lock(p_section[i]) < 0)
		{
			printf("section_list_rd_lock(sid = %d) error\n", p_section[i]->sid);
			break;
		}

		if (p_section[i]->topic_count != group_count)
		{
			printf("Inconsistent topic count in section %d, %d != %d\n", i, p_section[i]->topic_count, group_count);
		}

		for (j = 0; j < group_count; j++)
		{
			last_aid = p_section[i]->p_article_head->aid + j;

			p_article = article_block_find_by_aid(last_aid);
			if (p_article == NULL)
			{
				printf("NULL p_article at section %d index %d\n", i, j);
				break;
			}
			if (p_article->aid != last_aid)
			{
				printf("Inconsistent aid at section %d index %d, %d != %d\n", i, j, p_article->aid, last_aid);
				break;
			}

			article_count = 1;
			last_aid = 0;
			current_tid = p_article->aid;

			do
			{
				if (p_article->aid <= last_aid)
				{
					printf("Non-ascending aid found %d <= %d\n", p_article->aid, last_aid);
				}
				last_aid = p_article->aid;

				p_article = p_article->p_topic_next;

				if (p_article == NULL)
				{
					printf("NULL p_article found\n");
					break;
				}
				if (p_article->tid == 0) // loop
				{
					break;
				}
				if (p_article->tid != current_tid)
				{
					printf("Inconsistent tid %d != %d\n", p_article->tid, current_tid);
					break;
				}

				article_count++;
			} while (1);

			if (article_count != p_section[i]->article_count / group_count)
			{
				printf("Count of articles in topic %d is different from expected %d != %d\n",
					   j + 1, article_count, p_section[i]->article_count / group_count);
				// break;
			}
		}

		if (section_list_rd_unlock(p_section[i]) < 0)
		{
			printf("section_list_rd_unlock(sid = %d) error\n", p_section[i]->sid);
			break;
		}
	}

	printf("Testing #3 ...\n");

	for (i = 0; i < section_count; i++)
	{
		last_aid = 0;

		if (section_list_rd_lock(p_section[i]) < 0)
		{
			printf("section_list_rd_lock(sid = %d) error\n", p_section[i]->sid);
			break;
		}

		for (j = 0; j < p_section[i]->page_count; j++)
		{
			if (p_section[i]->p_page_first_article[j]->aid <= last_aid)
			{
				printf("Non-ascending aid found at section %d page %d, %d <= %d\n", i, j, p_section[i]->p_page_first_article[j]->aid, last_aid);
			}

			if (j > 0)
			{
				step = 0;

				for (p_article = p_section[i]->p_page_first_article[j];
					 p_article != p_section[i]->p_page_first_article[j - 1];
					 p_article = p_article->p_prior)
				{
					step++;
				}

				if (step != BBS_article_limit_per_page)
				{
					printf("Incorrect page size %d at section %d page %d\n", step, i, j - 1);
				}
			}
		}

		if (section_list_rd_unlock(p_section[i]) < 0)
		{
			printf("section_list_rd_unlock(sid = %d) error\n", p_section[i]->sid);
			break;
		}
	}

	printf("Testing #4 ...\n");

	for (i = 0; i < section_count; i++)
	{
		if (section_list_rw_lock(p_section[i]) < 0)
		{
			printf("section_list_rw_lock(sid = %d) error\n", p_section[i]->sid);
			break;
		}

		step = i % 10 + 1;
		for (j = group_count; j < BBS_article_limit_per_section; j += step)
		{
			last_aid = i * BBS_article_limit_per_section + j + 1;

			p_article = section_list_find_article_with_offset(p_section[i], last_aid, &page, &offset, &p_next);

			if (p_article == NULL)
			{
				printf("Error find article %d in section %d offset %d\n", last_aid, i, j);
				break;
			}

			if (p_article->aid != last_aid)
			{
				printf("Inconsistent article aid in section %d page %d offset %d %d != %d\n", i, page, offset, p_article->aid, last_aid);
				break;
			}

			if (section_list_set_article_visible(p_section[i], last_aid, 0) != 1)
			{
				printf("Error set article %d invisible in section %d offset %d\n", last_aid, i, j);
				break;
			}
		}

		last_aid = p_section[i]->p_article_head->aid;
		if (section_list_calculate_page(p_section[i], last_aid) < 0)
		{
			printf("section_list_calculate_page(aid = %d) error in section %d offset %d\n", last_aid, i, j);
			break;
		}

		if (p_section[i]->visible_article_count / BBS_article_limit_per_page +
				(p_section[i]->visible_article_count % BBS_article_limit_per_page ? 1 : 0) !=
			p_section[i]->page_count)
		{
			printf("#1 Inconsistent page count in section %d offset %d, %d != %d, "
				   "visible_article_count = %d, last_page_visible_count = %d\n",
				   i, j,
				   p_section[i]->visible_article_count / BBS_article_limit_per_page +
					   (p_section[i]->visible_article_count % BBS_article_limit_per_page ? 1 : 0),
				   p_section[i]->page_count, p_section[i]->visible_article_count,
				   p_section[i]->last_page_visible_article_count);
			break;
		}

		affected_count = (BBS_article_limit_per_section - group_count) / step + ((BBS_article_limit_per_section - group_count) % step ? 1 : 0);
		if (p_section[i]->article_count - p_section[i]->visible_article_count != affected_count)
		{
			printf("Inconsistent set invisible count in section %d, %d != %d\n", i,
				   p_section[i]->article_count - p_section[i]->visible_article_count,
				   affected_count);
			break;
		}

		article_count = p_section[i]->visible_article_count;

		for (j = 0; j < group_count; j += 1)
		{
			last_aid = i * BBS_article_limit_per_section + j + 1;

			p_article = section_list_find_article_with_offset(p_section[i], last_aid, &page, &offset, &p_next);

			if (p_article == NULL)
			{
				printf("Error find article %d in section %d offset %d\n", last_aid, i, j);
				break;
			}

			if (p_article->aid != last_aid)
			{
				printf("Inconsistent article aid in section %d page %d offset %d %d != %d\n", i, page, offset, p_article->aid, last_aid);
				break;
			}

			if (p_article->tid != 0)
			{
				printf("Non-topic article aid in section %d page %d offset %d %d != 0\n", i, page, offset, p_article->tid);
				break;
			}

			if ((affected_count = section_list_set_article_visible(p_section[i], last_aid, 0)) <= 0)
			{
				printf("Error set topic %d invisible in section %d offset %d\n", last_aid, i, j);
				break;
			}

			article_count -= affected_count;
		}

		if (article_count != 0)
		{
			printf("Inconsistent total set invisible topic count in section %d, %d > 0\n", i, article_count);
			break;
		}

		if (p_section[i]->visible_article_count > 0)
		{
			printf("Inconsistent invisible article count in section %d, %d > 0\n", i, p_section[i]->visible_article_count);
			break;
		}

		if (p_section[i]->visible_topic_count > 0)
		{
			printf("Inconsistent invisible topic count in section %d, %d > 0\n", i, p_section[i]->visible_topic_count);
			break;
		}

		last_aid = p_section[i]->p_article_head->aid;
		if (section_list_calculate_page(p_section[i], last_aid) < 0)
		{
			printf("section_list_calculate_page(aid = %d) error in section %d offset %d\n", last_aid, i, j);
			break;
		}

		if (p_section[i]->visible_article_count / BBS_article_limit_per_page +
				(p_section[i]->visible_article_count % BBS_article_limit_per_page ? 1 : 0) !=
			p_section[i]->page_count)
		{
			printf("#2 Inconsistent page count in section %d offset %d, %d != %d, "
				   "visible_article_count = %d, last_page_visible_count = %d\n",
				   i, j,
				   p_section[i]->visible_article_count / BBS_article_limit_per_page +
					   (p_section[i]->visible_article_count % BBS_article_limit_per_page ? 1 : 0),
				   p_section[i]->page_count, p_section[i]->visible_article_count,
				   p_section[i]->last_page_visible_article_count);
			break;
		}

		if (section_list_rw_unlock(p_section[i]) < 0)
		{
			printf("section_list_rw_unlock(sid = %d) error\n", p_section[i]->sid);
			break;
		}
	}

	for (i = 0; i < BBS_max_section; i++)
	{
		if (section_list_rw_lock(p_section[i]) < 0)
		{
			printf("section_list_rw_lock(sid = %d) error\n", p_section[i]->sid);
			break;
		}

		affected_count = 0;

		for (j = 0; j < BBS_article_limit_per_section; j += 1)
		{
			last_aid = i * BBS_article_limit_per_section + j + 1;

			if (section_list_set_article_visible(p_section[i], last_aid, 1) <= 0)
			{
				printf("Error set article %d visible in section %d offset %d\n", last_aid, i, j);
				break;
			}

			affected_count++;
		}

		if (affected_count != p_section[i]->article_count)
		{
			printf("Inconsistent total set visible article count in section %d, %d != %d\n", i, affected_count, p_section[i]->article_count);
			break;
		}

		if (p_section[i]->visible_article_count != p_section[i]->article_count)
		{
			printf("Inconsistent visible article count in section %d, %d != %d\n", i, p_section[i]->visible_article_count, p_section[i]->article_count);
			break;
		}

		if (p_section[i]->visible_topic_count != group_count)
		{
			printf("Inconsistent visible topic count in section %d, %d != %d\n", i, p_section[i]->visible_topic_count, group_count);
			break;
		}

		last_aid = p_section[i]->p_article_head->aid;
		if (section_list_calculate_page(p_section[i], last_aid) < 0)
		{
			printf("section_list_calculate_page(aid = %d) error in section %d offset %d\n", last_aid, i, j);
			break;
		}

		if (p_section[i]->visible_article_count / BBS_article_limit_per_page +
				(p_section[i]->visible_article_count % BBS_article_limit_per_page ? 1 : 0) !=
			p_section[i]->page_count)
		{
			printf("#3 Inconsistent page count in section %d offset %d, %d != %d, "
				   "visible_article_count = %d, last_page_visible_count = %d\n",
				   i, j,
				   p_section[i]->visible_article_count / BBS_article_limit_per_page +
					   (p_section[i]->visible_article_count % BBS_article_limit_per_page ? 1 : 0),
				   p_section[i]->page_count, p_section[i]->visible_article_count,
				   p_section[i]->last_page_visible_article_count);
			break;
		}

		if (section_list_rw_unlock(p_section[i]) < 0)
		{
			printf("section_list_rw_unlock(sid = %d) error\n", p_section[i]->sid);
			break;
		}
	}

	printf("Testing #5 ...\n");

	if (section_list_rw_lock(NULL) < 0)
	{
		printf("section_list_rw_lock(sid = %d) error\n", 0);
	}

	if (article_block_reset() != 0)
	{
		log_error("article_block_reset() error");
		return -4;
	}

	for (i = 0; i < section_count; i++)
	{
		section_list_reset_articles(p_section[i]);
	}

	if (section_list_rw_unlock(NULL) < 0)
	{
		printf("section_list_rw_unlock(sid = %d) error\n", 0);
	}

	last_aid = 0;

	for (i = 0; i < section_count / 2; i++)
	{
		if (section_list_rw_lock(p_section[i]) < 0)
		{
			printf("section_list_rw_lock(sid = %d) error\n", p_section[i]->sid);
			break;
		}

		section_first_aid = last_aid + 1;

		for (j = 0; j < BBS_article_limit_per_section; j++)
		{
			last_aid++;

			// Set article data
			article.aid = last_aid;
			// Group articles into group_count topics
			article.tid = ((article.aid < section_first_aid + group_count) ? 0 : (section_first_aid + j % group_count));
			article.sid = i * 3 + 1;
			article.cid = article.aid;
			article.uid = 1;
			article.visible = 1;
			article.excerption = 0;
			article.ontop = 0;
			article.lock = 0;
			article.transship = 0;

			if (section_list_append_article(p_section[i], &article) < 0)
			{
				printf("append article (aid = %d) error at section %d index %d\n", article.aid, i, j);
				break;
			}
		}

		if (section_list_rw_unlock(p_section[i]) < 0)
		{
			printf("section_list_rw_unlock(sid = %d) error\n", p_section[i]->sid);
			break;
		}
	}

	for (i = 0; i < section_count / 2; i++)
	{
		if (section_list_rw_lock(p_section[i]) < 0)
		{
			printf("section_list_rw_lock(sid = %d) error\n", p_section[i]->sid);
			break;
		}

		section_first_aid = p_section[i]->p_article_head->aid;

		for (j = 0; j < group_count; j += 2)
		{
			p_article = section_list_find_article_with_offset(p_section[i], section_first_aid + j, &page, &offset, &p_next);
			if (p_article == NULL)
			{
				printf("section_list_find_article_with_offset(aid = %d) not found in section %d\n",
					   section_first_aid + j, i);
				break;
			}

			if (section_list_set_article_visible(p_section[i], p_article->aid, 0) != BBS_article_limit_per_section / group_count)
			{
				printf("section_list_set_article_visible(aid = %d) error\n", p_article->aid);
			}
		}

		if (section_list_rw_unlock(p_section[i]) < 0)
		{
			printf("section_list_rw_unlock(sid = %d) error\n", p_section[i]->sid);
			break;
		}
	}

	for (i = 0; i < section_count / 2; i++)
	{
		if (section_list_rw_lock(p_section[i]) < 0)
		{
			printf("section_list_rw_lock(sid = %d) error\n", p_section[i]->sid);
			break;
		}

		if (section_list_rw_lock(p_section[section_count / 2 + i]) < 0)
		{
			printf("section_list_rw_lock(sid = %d) error\n", p_section[section_count / 2 + i]->sid);

			if (section_list_rw_unlock(p_section[i]) < 0)
			{
				printf("section_list_rw_unlock(sid = %d) error\n", p_section[i]->sid);
			}
			break;
		}

		section_first_aid = p_section[i]->p_article_head->aid;

		for (j = 0; j < group_count; j++)
		{
			affected_count = section_list_move_topic(p_section[i], p_section[section_count / 2 + i], section_first_aid + j);

			if (affected_count < 0)
			{
				printf("move topic (aid = %d) error from section %d to section %d\n", section_first_aid + j, i, section_count / 2 + i);
				break;
			}

			if (affected_count != BBS_article_limit_per_section / group_count)
			{
				printf("move topic (aid = %d) affected article count %d != %d\n",
					   section_first_aid + j, affected_count,
					   BBS_article_limit_per_section / group_count);
				// break;
			}
		}

		if (section_list_rw_unlock(p_section[i]) < 0)
		{
			printf("section_list_rw_unlock(sid = %d) error\n", p_section[i]->sid);
			break;
		}

		if (section_list_rw_unlock(p_section[section_count / 2 + i]) < 0)
		{
			printf("section_list_rw_unlock(sid = %d) error\n", p_section[section_count / 2 + i]->sid);

			if (section_list_rw_unlock(p_section[i]) < 0)
			{
				printf("section_list_rw_unlock(sid = %d) error\n", p_section[i]->sid);
			}
			break;
		}
	}

	for (i = 0; i < section_count; i++)
	{
		if (section_list_rd_lock(p_section[i]) < 0)
		{
			printf("section_list_rd_lock(sid = %d) error\n", p_section[i]->sid);
			break;
		}

		if (p_section[i]->topic_count != (i < section_count / 2 ? 0 : group_count))
		{
			printf("Topic count error in section %d, %d != %d\n", i,
				   p_section[i]->topic_count, (i < section_count / 2 ? 0 : group_count));
			break;
		}

		if (p_section[i]->visible_topic_count != (i < section_count / 2 ? 0 : group_count / 2))
		{
			printf("Visible topic count error in section %d, %d != %d\n", i,
				   p_section[i]->visible_topic_count, (i < section_count / 2 ? 0 : group_count / 2));
			break;
		}

		if (p_section[i]->article_count != (i < section_count / 2 ? 0 : BBS_article_limit_per_section))
		{
			printf("Article count error in section %d, %d != %d\n", i,
				   p_section[i]->article_count, (i < section_count / 2 ? 0 : BBS_article_limit_per_section));
			break;
		}

		if (p_section[i]->visible_article_count != (i < section_count / 2 ? 0 : BBS_article_limit_per_section / 2))
		{
			printf("Visible article count error in section %d, %d != %d\n", i,
				   p_section[i]->visible_article_count, (i < section_count / 2 ? 0 : BBS_article_limit_per_section / 2));
			break;
		}

		if (p_section[i]->page_count != (i < section_count / 2 ? 0 : BBS_article_limit_per_section / 2 / BBS_article_limit_per_page))
		{
			printf("Page count error in section %d, %d != %d\n", i,
				   p_section[i]->page_count, (i < section_count / 2 ? 0 : BBS_article_limit_per_section / 2 / BBS_article_limit_per_page));
			break;
		}

		if (section_list_rd_unlock(p_section[i]) < 0)
		{
			printf("section_list_rd_unlock(sid = %d) error\n", p_section[i]->sid);
			break;
		}
	}

	printf("Testing #6 ...\n");

	for (i = 0; i < section_count; i++)
	{
		if (section_list_rd_lock(p_section[i]) < 0)
		{
			printf("section_list_rd_lock(sid = %d) error\n", p_section[i]->sid);
			break;
		}
	}

	printf("Try rw_lock for 5 sec...\n");
	if (section_list_try_rw_lock(NULL, 5) == 0)
	{
		printf("section_list_try_rw_lock(NULL) granted, expectation is timeout\n");
	}

	for (i = 0; i < section_count; i++)
	{
		if (section_list_rd_unlock(p_section[i]) < 0)
		{
			printf("section_list_rd_unlock(sid = %d) error\n", p_section[i]->sid);
			break;
		}
	}

	if (section_list_try_rw_lock(NULL, 5) < 0)
	{
		printf("section_list_try_rw_lock(NULL) error\n");
	}

	if (section_list_rw_unlock(NULL) < 0)
	{
		printf("section_list_rw_unlock(NULL) error\n");
	}

	printf("Testing #7 ...\n");

	// A release nobody holds has to be reported: the loaders pair every lock with an
	// unlock of the same section, and a refused release is the only sign of a stray one
	if (section_list_rw_unlock(p_section[0]) == 0)
	{
		printf("section_list_rw_unlock(sid = %d) of a free section returned 0\n", p_section[0]->sid);
		return -7;
	}

	if (section_list_rd_unlock(p_section[0]) == 0)
	{
		printf("section_list_rd_unlock(sid = %d) of a free section returned 0\n", p_section[0]->sid);
		return -7;
	}

	// a refused release leaves the semaphore alone, so the section is still lockable
	if (section_list_rw_lock(p_section[0]) < 0)
	{
		printf("section_list_rw_lock(sid = %d) after a refused release error\n", p_section[0]->sid);
		return -7;
	}

	// holding it twice is refused rather than silently granted
	if (section_list_try_rw_lock(p_section[0], 1) == 0)
	{
		printf("section_list_try_rw_lock(sid = %d) nested, expectation is timeout\n", p_section[0]->sid);
		return -7;
	}

	if (section_list_rw_unlock(p_section[0]) < 0)
	{
		printf("section_list_rw_unlock(sid = %d) error\n", p_section[0]->sid);
		return -7;
	}

	// the read lock counts readers: two of them are granted, and only the third
	// release finds nothing left to release
	if (section_list_rd_lock(p_section[0]) < 0 || section_list_try_rd_lock(p_section[0], 1) < 0)
	{
		printf("read lock of section %d error\n", p_section[0]->sid);
		return -7;
	}

	if (section_list_rw_unlock(p_section[0]) == 0)
	{
		printf("section_list_rw_unlock(sid = %d) over a read lock returned 0\n", p_section[0]->sid);
		return -7;
	}

	if (section_list_rd_unlock(p_section[0]) < 0 || section_list_rd_unlock(p_section[0]) < 0)
	{
		printf("read release of section %d error\n", p_section[0]->sid);
		return -7;
	}

	if (section_list_rd_unlock(p_section[0]) == 0)
	{
		printf("section_list_rd_unlock(sid = %d) of a released section returned 0\n", p_section[0]->sid);
		return -7;
	}

	// NULL is not "no section", it addresses the global slot every section lock goes
	// through, so it pairs like any other lock and refuses the same way
	if (get_section_index(NULL) != BBS_max_section)
	{
		printf("get_section_index(NULL) = %d, expected %d\n", get_section_index(NULL), BBS_max_section);
		return -7;
	}

	if (section_list_rw_unlock(NULL) == 0)
	{
		printf("section_list_rw_unlock(NULL) of a free global slot returned 0\n");
		return -7;
	}

	if (section_list_rw_lock(NULL) < 0)
	{
		printf("section_list_rw_lock(NULL) error\n");
		return -7;
	}

	// the global slot is the one every section read lock waits behind, which is what
	// makes rw_lock(NULL) enough to walk the whole pool
	if (section_list_try_rd_lock(p_section[0], 1) == 0)
	{
		printf("section_list_try_rd_lock(sid = %d) under the global write lock, expectation is timeout\n",
			   p_section[0]->sid);
		return -7;
	}

	if (section_list_rw_unlock(NULL) < 0)
	{
		printf("section_list_rw_unlock(NULL) error\n");
		return -7;
	}

	printf("Completed testing #7\n");

	printf("Testing #8 ...\n");
	{
		char long_str[512];
		SECTION_LIST *p_edit = p_section[1];

		memset(long_str, 'x', sizeof(long_str) - 1);
		long_str[sizeof(long_str) - 1] = '\0';

		if (section_list_update(NULL, "a", "b", "c") != -1 ||
			section_list_update(p_edit, NULL, "b", "c") != -1 ||
			section_list_update(p_edit, "a", NULL, "c") != -1 ||
			section_list_update(p_edit, "a", "b", NULL) != -1)
		{
			printf("section_list_update() accepted a NULL argument\n");
			return -8;
		}

		if (section_list_rw_lock(p_edit) < 0)
		{
			printf("section_list_rw_lock() for update failed\n");
			return -8;
		}
		if (section_list_update(p_edit, "Renamed", "Renamed Title", "mod1,mod2") != 0)
		{
			printf("section_list_update() failed\n");
			return -8;
		}
		section_list_rw_unlock(p_edit);

		if (strcmp(p_edit->sname, "Renamed") != 0 || strcmp(p_edit->stitle, "Renamed Title") != 0 ||
			strcmp(p_edit->master_list, "mod1,mod2") != 0)
		{
			printf("section_list_update() did not update the fields\n");
			return -8;
		}
		if (section_list_find_by_name("Renamed") != p_edit)
		{
			printf("section_list_find_by_name() does not resolve the new name\n");
			return -8;
		}

		if (section_list_rw_lock(p_edit) < 0)
		{
			printf("section_list_rw_lock() for long update failed\n");
			return -8;
		}
		if (section_list_update(p_edit, long_str, long_str, long_str) != 0)
		{
			printf("section_list_update() with long strings failed\n");
			return -8;
		}
		section_list_rw_unlock(p_edit);

		if (strnlen(p_edit->sname, sizeof(p_edit->sname)) != sizeof(p_edit->sname) - 1 ||
			strnlen(p_edit->stitle, sizeof(p_edit->stitle)) != sizeof(p_edit->stitle) - 1 ||
			strnlen(p_edit->master_list, sizeof(p_edit->master_list)) != sizeof(p_edit->master_list) - 1 ||
			p_edit->sname[sizeof(p_edit->sname) - 1] != '\0' ||
			p_edit->stitle[sizeof(p_edit->stitle) - 1] != '\0' ||
			p_edit->master_list[sizeof(p_edit->master_list) - 1] != '\0')
		{
			printf("section_list_update() did not truncate the long fields\n");
			return -8;
		}
	}
	printf("Completed testing #8\n");

	printf("Testing #9 ...\n");
	{
		SECTION_LIST *p_sec = p_section[0];
		int32_t base_aid = article_block_last_aid() + 10;
		ARTICLE *p_root;
		ARTICLE tmp;

		if (section_list_rw_lock(p_sec) < 0)
		{
			printf("section_list_rw_lock() for #9 failed\n");
			return -9;
		}
		section_list_reset_articles(p_sec);
		section_list_rw_unlock(p_sec);

		if (section_list_rw_lock(p_sec) < 0)
		{
			printf("section_list_rw_lock() for #9 append failed\n");
			return -9;
		}
		memset(&article, 0, sizeof(article));
		article.aid = base_aid;
		article.tid = 0;
		article.sid = p_sec->sid;
		article.cid = base_aid;
		article.uid = 1;
		article.visible = 1;
		article.ontop = 1;
		if (section_list_append_article(p_sec, &article) < 0)
		{
			printf("append root for #9 failed\n");
			return -9;
		}
		for (i = 1; i <= 2; i++)
		{
			memset(&article, 0, sizeof(article));
			article.aid = base_aid + i;
			article.tid = base_aid;
			article.sid = p_sec->sid;
			article.cid = base_aid + i;
			article.uid = 2;
			article.visible = 1;
			if (section_list_append_article(p_sec, &article) < 0)
			{
				printf("append reply for #9 failed\n");
				return -9;
			}
		}
		memset(&article, 0, sizeof(article));
		article.aid = base_aid + 10;
		article.tid = 0;
		article.sid = p_sec->sid;
		article.cid = base_aid + 10;
		article.uid = 1;
		article.visible = 1;
		if (section_list_append_article(p_sec, &article) < 0)
		{
			printf("append second root for #9 failed\n");
			return -9;
		}
		section_list_rw_unlock(p_sec);

		if (article_count_of_topic(base_aid) != 3)
		{
			printf("article_count_of_topic() = %d, expected 3\n", article_count_of_topic(base_aid));
			return -9;
		}
		if (article_count_of_topic(base_aid + 10) != 1 || article_count_of_topic(9999999) != 0)
		{
			printf("article_count_of_topic() mismatched for root/missing\n");
			return -9;
		}
		if (section_list_find_by_name("NoSuchSection_xyz") != NULL || section_list_find_by_sid(-99999) != NULL)
		{
			printf("missing section lookup returned a section\n");
			return -9;
		}
		if (article_block_find_by_index(-1) != NULL || article_block_find_by_index(1000000000) != NULL)
		{
			printf("article_block_find_by_index() out of range returned non-NULL\n");
			return -9;
		}

		p_root = article_block_find_by_aid(base_aid);
		if (p_root == NULL)
		{
			printf("root article missing after append\n");
			return -9;
		}
		if (section_list_rw_lock(p_sec) < 0)
		{
			return -9;
		}
		if (section_list_update_article_ontop(NULL, p_root) != -1 ||
			section_list_update_article_ontop(p_sec, NULL) != -1)
		{
			printf("update_article_ontop() accepted NULL\n");
			return -9;
		}
		tmp = *p_root;
		tmp.sid = p_sec->sid + 1;
		if (section_list_update_article_ontop(p_sec, &tmp) != -2)
		{
			printf("update_article_ontop() accepted mismatched sid\n");
			return -9;
		}
		if (section_list_update_article_ontop(p_sec, p_root) != 0 || p_sec->ontop_article_count != 1)
		{
			printf("update_article_ontop() duplicate ontop state wrong\n");
			return -9;
		}
		p_root->ontop = 0;
		if (section_list_update_article_ontop(p_sec, p_root) != 0 || p_sec->ontop_article_count != 0)
		{
			printf("update_article_ontop() removal failed\n");
			return -9;
		}
		if (section_list_update_article_ontop(p_sec, p_root) != 0)
		{
			printf("update_article_ontop() removing a non-ontop article failed\n");
			return -9;
		}
		section_list_rw_unlock(p_sec);

		if (section_list_page_article_count_with_ontop(NULL, 0) != -1)
		{
			printf("page_article_count_with_ontop(NULL) did not return -1\n");
			return -9;
		}
		if (section_list_page_article_count_with_ontop(p_sec, 0) <= 0)
		{
			printf("page_article_count_with_ontop() returned %d\n",
				   section_list_page_article_count_with_ontop(p_sec, 0));
			return -9;
		}
	}
	printf("Completed testing #9\n");

	printf("Testing #10 ...\n");
	{
		SECTION_CLASS classes[3];
		SECTION_CLASS *p_class;

		memset(classes, 0, sizeof(classes));
		classes[0].cid = 9;
		classes[0].sort_order = -2;
		snprintf(classes[0].name, sizeof(classes[0].name), "c9");
		snprintf(classes[0].title, sizeof(classes[0].title), "C9");
		classes[1].cid = 1;
		classes[1].sort_order = -1;
		snprintf(classes[1].name, sizeof(classes[1].name), "c1");
		snprintf(classes[1].title, sizeof(classes[1].title), "C1");
		classes[2].cid = 2;
		classes[2].sort_order = -1;
		snprintf(classes[2].name, sizeof(classes[2].name), "c2");
		snprintf(classes[2].title, sizeof(classes[2].title), "C2");

		p_section[2]->class_id = 9;
		p_section[2]->section_sort_order = 5;
		p_section[1]->class_id = 1;
		p_section[1]->section_sort_order = 20;
		p_section[0]->class_id = 2;
		p_section[0]->section_sort_order = 10;

		if (section_list_sync_classes(classes, 3, 1) != 0 ||
			p_section_list_pool->class_count != 3 ||
			section_class_find_by_id(9) == NULL ||
			p_section_list_pool->order_index_count != section_count ||
			p_section_list_pool->order_indexes[0] != 2 ||
			p_section_list_pool->order_indexes[1] != 1 ||
			p_section_list_pool->order_indexes[2] != 0 ||
			p_section_list_pool->order_indexes[3] != 3 ||
			p_section_list_pool->order_indexes[section_count - 1] != section_count - 1)
		{
			printf("section_list_sync_classes() did not populate classes and sort order\n");
			return -10;
		}
		p_class = section_class_find_by_id(9);
		if (p_class == NULL || p_class->sort_order != -2 || strcmp(p_class->name, "c9") != 0 ||
			strcmp(p_class->title, "C9") != 0)
		{
			printf("section_class_find_by_id() returned the wrong class fields\n");
			return -10;
		}

		// No-op sync needs no rebuild; a class sort change triggers one; info-only change does not
		if (section_list_sync_classes(classes, 3, 0) != 0 ||
			p_section_list_pool->order_indexes[0] != 2)
		{
			printf("unchanged class sync changed the order\n");
			return -10;
		}
		classes[1].sort_order = -3;
		if (section_list_sync_classes(classes, 3, 0) != 0 ||
			p_section_list_pool->order_indexes[0] != 1)
		{
			printf("class sort order change did not rebuild the order\n");
			return -10;
		}
		snprintf(classes[2].name, sizeof(classes[2].name), "c2new");
		if (section_list_sync_classes(classes, 3, 0) != 0 ||
			p_section_list_pool->order_indexes[0] != 1 ||
			strcmp(section_class_find_by_id(2)->name, "c2new") != 0)
		{
			printf("class info update was not applied or reordered unexpectedly\n");
			return -10;
		}

		// Section sort order changes within a class reorder those sections
		p_section[3]->class_id = 9;
		p_section[3]->section_sort_order = 1;
		p_section[4]->class_id = 9;
		p_section[4]->section_sort_order = 3;
		if (section_list_rebuild_order() != 0 ||
			p_section_list_pool->order_indexes[0] != 1 ||
			p_section_list_pool->order_indexes[1] != 3 ||
			p_section_list_pool->order_indexes[2] != 4 ||
			p_section_list_pool->order_indexes[3] != 2 ||
			p_section_list_pool->order_indexes[4] != 0)
		{
			printf("section order rebuild did not follow section_sort_order within a class\n");
			return -10;
		}
	}
	printf("Completed testing #10\n");

	user_list_pool_cleanup();
	section_list_cleanup();
	article_block_cleanup();
	trie_dict_cleanup();

	if (unlink(USER_LIST_SHM_FILE) < 0)
	{
		log_error("unlink(%s) error", USER_LIST_SHM_FILE);
		return -1;
	}

	if (unlink(TRIE_DICT_SHM_FILE) < 0)
	{
		log_error("unlink(%s) error", TRIE_DICT_SHM_FILE);
		return -1;
	}

	if (unlink(ARTICLE_BLOCK_SHM_FILE) < 0)
	{
		log_error("unlink(%s) error", ARTICLE_BLOCK_SHM_FILE);
		return -1;
	}

	if (unlink(SECTION_LIST_SHM_FILE) < 0)
	{
		log_error("unlink(%s) error", SECTION_LIST_SHM_FILE);
		return -1;
	}

	log_end();

	unlink("~test_section_list.log");
	unlink("~test_section_list_error.log");
	return 0;
}
