/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * section_list_loader
 *   - load and query operations of section articles
 *
 * Copyright (C) 2004-2005, 2025-2026  Ling YE <leaflet@leafok.com>
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "article_cache.h"
#include "article_view_log.h"
#include "backend.h"
#include "bbs.h"
#include "log.h"
#include "mail_unread.h"
#include "menu.h"
#include "section_list_loader.h"
#include "user_list.h"
#include "user_priv.h"
#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/param.h>
#include <unistd.h>

int section_list_loader_pid;

static void loader_proc_sig_usr1_handler(int i)
{
	// Restart log
	if (log_restart() < 0)
	{
		log_error("Restart logging failed");
	}
}

static void section_list_ex_menu_set_cleanup(void)
{
	int i;

	for (i = 0; i < p_section_list_pool->section_count; i++)
	{
		if (p_section_list_pool->sections[i].ex_menu_tm > 0)
		{
			unload_menu(&(p_section_list_pool->sections[i].ex_menu_set));
		}
	}
}

int section_list_loader_launch(void)
{
	struct sigaction act = {0};
	int pid;
	int ret;
	time_t tm_section_list_reload = 0;

	if (SYS_loader_process_count > 0 || section_list_loader_pid != 0)
	{
		log_error("section_list_loader already running, pid = %d", section_list_loader_pid);
		return -2;
	}

	pid = fork();

	if (pid > 0) // Parent process
	{
		SYS_loader_process_count = 1;
		section_list_loader_pid = pid;
		log_common("Section list loader process (pid = %d) start", pid);
		return 0;
	}
	else if (pid < 0) // Error
	{
		log_error("fork() error (%d)", errno);
		return -1;
	}

	// Child process
	SYS_child_process_count = 0;

	// Detach menu in shared memory
	detach_menu_shm(&bbs_menu);
	detach_menu_shm(&top10_menu);

	// Set signal handler
	act.sa_handler = SIG_IGN;
	if (sigaction(SIGHUP, &act, NULL) == -1)
	{
		log_error("set signal action of SIGHUP error: %d", errno);
	}
	act.sa_handler = SIG_DFL;
	if (sigaction(SIGCHLD, &act, NULL) == -1)
	{
		log_error("set signal action of SIGCHLD error: %d", errno);
	}
	act.sa_handler = loader_proc_sig_usr1_handler;
	if (sigaction(SIGUSR1, &act, NULL) == -1)
	{
		log_error("set signal action of SIGUSR1 error: %d", errno);
	}

	// Do section data loader periodically
	if (bbs_backend_loader_init() < 0)
	{
		log_error("bbs_backend_loader_init() error in loader");
	}

	while (!SYS_server_exit)
	{
		tm_section_list_reload = time(NULL);

		if (SYS_conf_reload)
		{
			SYS_conf_reload = 0;

			if (bbs_backend_loader_load_sections(0) < 0)
			{
				log_error("bbs_backend_loader_load_sections(0) error");
			}
			else
			{
				log_common("Reloaded sections");
			}
		}

		ret = bbs_backend_loader_poll();
		if (ret < 0)
		{
			log_error("bbs_backend_loader_poll() error (%d)", ret);
		}
		else if (ret & BBS_BACKEND_LOADER_POLL_RELOAD_SECTIONS)
		{
			SYS_conf_reload = 1; // Force reload section_list
		}

		if (SYS_server_exit)
		{
			break;
		}

		// Wait for BBS_section_list_load_interval seconds. This is the loop's floor, not a tail a failed
		// pass may skip: a section the section_class join drops never reloads, so retrying without it spins
		// on the same failure forever.
		while (!SYS_server_exit && time(NULL) - tm_section_list_reload < BBS_section_list_load_interval)
		{
			sleep(1);
		}
	}

	// Child process exit

	bbs_backend_loader_cleanup();

	article_cache_cleanup();

	// gen_ex_menu cleanup
	section_list_ex_menu_set_cleanup();

	// Detach data pools shm
	detach_mail_unread_pool_shm();
	detach_section_list_shm();
	detach_article_block_shm();
	detach_trie_dict_shm();
	detach_user_list_pool_shm();

	log_common("Section list loader process exit normally");
	log_end();

	section_list_loader_pid = 0;

	lbbs_gcov_flush();
	_exit(0);

	return 0;
}

// Page layout: pages of page_size consecutive visible articles, followed by the
// ontop article copies. BBS_article_limit_per_page is just the historical size
// of the loader-built page groups used to index into the article list.
int query_section_articles(SECTION_LIST *p_section, int page_id, int page_size, const ARTICLE *p_articles[],
						   int *p_article_count, int *p_page_count, int *p_ontop_start_offset)
{
	ARTICLE *p_article;
	int ret = 0;
	int32_t start_index;
	int32_t visible_count;
	int32_t total_count;
	int normal_count;
	int page_item_count;
	int skip;
	int steps;
	int i;

	if (p_section == NULL || p_articles == NULL || p_article_count == NULL || p_page_count == NULL ||
		p_ontop_start_offset == NULL || page_size <= 0)
	{
		log_error("Invalid parameter error");
		return -1;
	}

	// acquire lock of section
	if ((ret = section_list_rd_lock(p_section)) < 0)
	{
		log_error("section_list_rd_lock(sid = %d) error", p_section->sid);
		return -2;
	}

	visible_count = p_section->visible_article_count;
	total_count = visible_count + p_section->ontop_article_count;

	*p_page_count = (int)((total_count + page_size - 1) / page_size);
	*p_article_count = 0;
	*p_ontop_start_offset = page_size;

	start_index = (int32_t)page_id * page_size;

	if (total_count == 0)
	{
		// empty section
	}
	else if (page_id < 0 || page_id >= *p_page_count)
	{
		log_debug("Invalid page_id=%d, not in range [0, %d)", page_id, *p_page_count);
		ret = -3;
	}
	else
	{
		page_item_count = (int)MIN((int32_t)page_size, total_count - start_index);
		normal_count = (int)MIN((int32_t)page_item_count, MAX((int32_t)0, visible_count - start_index));

		if (normal_count > 0)
		{
			p_article = p_section->p_page_first_article[start_index / BBS_article_limit_per_page];
			for (skip = (int)(start_index % BBS_article_limit_per_page), steps = p_section->article_count;
				 skip > 0 && steps > 0; steps--)
			{
				if (p_article->visible)
				{
					skip--;
				}
				p_article = p_article->p_next;
			}

			while (*p_article_count < normal_count && steps > 0)
			{
				if (p_article->visible)
				{
					p_articles[*p_article_count] = p_article;
					(*p_article_count)++;
				}
				p_article = p_article->p_next;
				steps--;
			}

			if (*p_article_count != normal_count)
			{
				log_error("Inconsistent visible article count %d detected in section %d page %d",
						  *p_article_count, p_section->sid, page_id);
			}
		}

		*p_ontop_start_offset = *p_article_count;

		// Append ontop articles
		i = (int)MAX((int32_t)0, start_index - visible_count);
		while (*p_article_count < page_item_count && i < p_section->ontop_article_count)
		{
			p_articles[*p_article_count] = p_section->p_ontop_articles[i++];
			(*p_article_count)++;
		}
	}

	// release lock of section
	if (section_list_rd_unlock(p_section) < 0)
	{
		log_error("section_list_rd_unlock(sid = %d) error", p_section->sid);
		ret = -2;
	}

	return ret;
}

int locate_article_in_section(SECTION_LIST *p_section, const ARTICLE *p_article_cur, int direction, int step,
							  int *p_page_id, int *p_visible_offset, int *p_article_count)
{
	const ARTICLE *p_article = NULL;
	ARTICLE *p_tmp;
	int32_t aid = 0;
	int page_id = 0;
	int offset = 0;
	int ret = 0;
	int i;

	if (p_section == NULL || p_article_cur == NULL || p_page_id == NULL || p_visible_offset == NULL || p_article_count == NULL)
	{
		log_error("NULL pointer error");
		return -1;
	}

	// acquire lock of section
	if ((ret = section_list_rd_lock(p_section)) < 0)
	{
		log_error("section_list_rd_lock(sid = %d) error", p_section->sid);
		return -2;
	}

	if (direction == 0)
	{
		aid = p_article_cur->aid;
	}
	else if ((direction == 1 || direction == -1) && step > 0)
	{
		if (bbs_backend_locate_article_aid(p_section, p_article_cur, direction, step, &aid) < 0)
		{
			log_error("locate_article_in_section(aid = %d) error: backend locate failed",
					  p_article_cur->aid);
			aid = 0;
		}
	}

	p_article = NULL;

	if (aid > 0)
	{
		p_article = section_list_find_article_with_offset(p_section, aid, &page_id, &offset, &p_tmp);
		if (p_article != NULL)
		{
			*p_article_count = (page_id >= p_section->page_count - 1 ? p_section->last_page_visible_article_count : BBS_article_limit_per_page);

			p_article = p_section->p_page_first_article[page_id];
			for (i = 0; i < *p_article_count && p_article != NULL;)
			{
				if (p_article->visible)
				{
					if (p_article->aid == aid)
					{
						*p_page_id = page_id;
						*p_visible_offset = i;
						break;
					}
					i++;
					if (i >= *p_article_count)
					{
						log_error("Visible article (aid=%d) not found in page %d", aid, page_id);
						p_article = NULL;
						break;
					}
				}

				p_article = p_article->p_next;
				if (p_article == p_section->p_page_first_article[page_id])
				{
					log_error("Dead loop detected at page=%d, article_count=%d", page_id, *p_article_count);
					break;
				}
			}

			// Include ontop articles
			*p_article_count = section_list_page_article_count_with_ontop(p_section, page_id);
		}
	}

	// release lock of section
	if (section_list_rd_unlock(p_section) < 0)
	{
		log_error("section_list_rd_unlock(sid = %d) error", p_section->sid);
		ret = -2;
	}

	return (ret < 0 ? ret : (p_article == NULL ? 0 : 1));
}

int last_article_in_section(SECTION_LIST *p_section, const ARTICLE **pp_article)
{
	int ret = 0;

	const ARTICLE *p_article;

	if (p_section == NULL || pp_article == NULL)
	{
		log_error("NULL pointer error");
		return -1;
	}

	*pp_article = NULL;

	// acquire lock of section
	if ((ret = section_list_rd_lock(p_section)) < 0)
	{
		log_error("section_list_rd_lock(sid = %d) error", p_section->sid);
		return -2;
	}

	for (p_article = p_section->p_article_tail;
		 p_article && p_article != p_section->p_article_head && !p_article->visible;
		 p_article = p_article->p_prior)
		;

	if (p_article && p_article->visible)
	{
		*pp_article = p_article;
		ret = 1;
	}

	// release lock of section
	if (section_list_rd_unlock(p_section) < 0)
	{
		log_error("section_list_rd_unlock(sid = %d) error", p_section->sid);
		ret = -2;
	}

	return ret;
}

int scan_unread_article_in_section(SECTION_LIST *p_section, const ARTICLE *p_article_cur, const ARTICLE **pp_article_unread)
{
	ARTICLE *p_article;
	int ret = 0;

	if (p_section == NULL || p_article_cur == NULL || pp_article_unread == NULL)
	{
		log_error("NULL pointer error");
		return -1;
	}

	if (p_article_cur->sid != p_section->sid)
	{
		log_error("Inconsistent SID");
		return -1;
	}

	// acquire lock of section
	if ((ret = section_list_rd_lock(p_section)) < 0)
	{
		log_error("section_list_rd_lock(sid = %d) error", p_section->sid);
		return -2;
	}

	*pp_article_unread = NULL;

	for (p_article = p_article_cur->p_next; p_article != NULL && p_article != p_article_cur; p_article = p_article->p_next)
	{
		if (p_article->visible && p_article->uid != BBS_priv.uid && !article_view_log_is_viewed(p_article->aid, &BBS_article_view_log))
		{
			*pp_article_unread = p_article;
			break;
		}
	}

	// release lock of section
	if (section_list_rd_unlock(p_section) < 0)
	{
		log_error("section_list_rd_unlock(sid = %d) error", p_section->sid);
		return -2;
	}

	return (p_article != NULL && p_article != p_article_cur ? 1 : 0);
}

int scan_article_in_section_by_uid(SECTION_LIST *p_section, const ARTICLE *p_article_cur,
								   int direction, int32_t uid, const ARTICLE **pp_article)
{
	ARTICLE *p_article;
	int ret = 0;

	if (p_section == NULL || p_article_cur == NULL || pp_article == NULL)
	{
		log_error("NULL pointer error");
		return -1;
	}

	if (p_article_cur->sid != p_section->sid)
	{
		log_error("Inconsistent SID");
		return -1;
	}

	// acquire lock of section
	if ((ret = section_list_rd_lock(p_section)) < 0)
	{
		log_error("section_list_rd_lock(sid = %d) error", p_section->sid);
		return -2;
	}

	*pp_article = NULL;

	if (direction >= 0)
	{
		for (p_article = p_article_cur->p_next; p_article != NULL && p_article != p_article_cur; p_article = p_article->p_next)
		{
			if (p_article->visible && p_article->uid == uid)
			{
				*pp_article = p_article;
				break;
			}
		}
	}
	else // direction < 0
	{
		for (p_article = p_article_cur->p_prior; p_article != NULL && p_article != p_article_cur; p_article = p_article->p_prior)
		{
			if (p_article->visible && p_article->uid == uid)
			{
				*pp_article = p_article;
				break;
			}
		}
	}

	// release lock of section
	if (section_list_rd_unlock(p_section) < 0)
	{
		log_error("section_list_rd_unlock(sid = %d) error", p_section->sid);
		return -2;
	}

	return (p_article != NULL && p_article != p_article_cur ? 1 : 0);
}

int scan_article_in_section_by_username(SECTION_LIST *p_section, const ARTICLE *p_article_cur,
										int direction, const char *username, const ARTICLE **pp_article)
{
	ARTICLE *p_article;
	int ret = 0;

	if (p_section == NULL || p_article_cur == NULL || username == NULL || pp_article == NULL)
	{
		log_error("NULL pointer error");
		return -1;
	}

	if (p_article_cur->sid != p_section->sid)
	{
		log_error("Inconsistent SID");
		return -1;
	}

	// acquire lock of section
	if ((ret = section_list_rd_lock(p_section)) < 0)
	{
		log_error("section_list_rd_lock(sid = %d) error", p_section->sid);
		return -2;
	}

	*pp_article = NULL;

	if (direction >= 0)
	{
		for (p_article = p_article_cur->p_next; p_article != NULL && p_article != p_article_cur; p_article = p_article->p_next)
		{
			if (p_article->visible && strcasecmp(p_article->username, username) == 0)
			{
				*pp_article = p_article;
				break;
			}
		}
	}
	else // direction < 0
	{
		for (p_article = p_article_cur->p_prior; p_article != NULL && p_article != p_article_cur; p_article = p_article->p_prior)
		{
			if (p_article->visible && strcasecmp(p_article->username, username) == 0)
			{
				*pp_article = p_article;
				break;
			}
		}
	}

	// release lock of section
	if (section_list_rd_unlock(p_section) < 0)
	{
		log_error("section_list_rd_unlock(sid = %d) error", p_section->sid);
		return -2;
	}

	return (p_article != NULL && p_article != p_article_cur ? 1 : 0);
}

int scan_article_in_section_by_title(SECTION_LIST *p_section, const ARTICLE *p_article_cur,
									 int direction, const char *title, const ARTICLE **pp_article)
{
	ARTICLE *p_article;
	int ret = 0;

	if (p_section == NULL || p_article_cur == NULL || title == NULL || pp_article == NULL)
	{
		log_error("NULL pointer error");
		return -1;
	}

	if (p_article_cur->sid != p_section->sid)
	{
		log_error("Inconsistent SID");
		return -1;
	}

	// acquire lock of section
	if ((ret = section_list_rd_lock(p_section)) < 0)
	{
		log_error("section_list_rd_lock(sid = %d) error", p_section->sid);
		return -2;
	}

	*pp_article = NULL;

	if (direction >= 0)
	{
		for (p_article = p_article_cur->p_next; p_article != NULL && p_article != p_article_cur; p_article = p_article->p_next)
		{
			if (p_article->visible && strcasestr(p_article->title, title) != NULL)
			{
				*pp_article = p_article;
				break;
			}
		}
	}
	else // direction < 0
	{
		for (p_article = p_article_cur->p_prior; p_article != NULL && p_article != p_article_cur; p_article = p_article->p_prior)
		{
			if (p_article->visible && strcasestr(p_article->title, title) != NULL)
			{
				*pp_article = p_article;
				break;
			}
		}
	}

	// release lock of section
	if (section_list_rd_unlock(p_section) < 0)
	{
		log_error("section_list_rd_unlock(sid = %d) error", p_section->sid);
		return -2;
	}

	return (p_article != NULL && p_article != p_article_cur ? 1 : 0);
}

int get_section_ex_menu_set(SECTION_LIST *p_section, MENU_SET *p_ex_menu_set)
{
	int ret = 0;

	if (p_section == NULL || p_ex_menu_set == NULL)
	{
		log_error("NULL pointer error");
		return -1;
	}

	// acquire lock of section
	if ((ret = section_list_rd_lock(p_section)) < 0)
	{
		log_error("section_list_rd_lock(sid = %d) error", p_section->sid);
		return -2;
	}

	memcpy(p_ex_menu_set, &(p_section->ex_menu_set), sizeof(p_section->ex_menu_set));

	// release lock of section
	if (section_list_rd_unlock(p_section) < 0)
	{
		log_error("section_list_rd_unlock(sid = %d) error", p_section->sid);
		ret = -2;
	}

	return ret;
}
