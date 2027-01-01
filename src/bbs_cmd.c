/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * bbs_cmd
 *   - manager of menu command handler
 *
 * Copyright (C) 2004-2005, 2025-2027  Ling YE <leaflet@leafok.com>
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "bbs_cmd.h"
#include "data_file_mgr.h"
#include "menu_proc.h"
#include "trie_dict.h"
#include <string.h>

static const BBS_CMD bbs_cmd_list[] = {
	{"LIST_SECTION", list_section},
	{"LIST_SECTION_GROUP", list_section_group},
	{"LIST_SECTION_ALL", list_section_all},
	{"LIST_SECTION_FAVOR", list_section_favor},
	{"LIST_EX_SECTION_GROUP", list_ex_section_group},
	{"UNAVAILABLE", feature_unavailable},
	{"RunMBEM", exec_mbem},
	{"EXITBBS", exit_bbs},
	{"EULA", eula},
	{"LICENSE", license},
	{"COPYRIGHT", copyright},
	{"VERSION", version},
	{"RELOADCONF", reload_bbs_conf},
	{"DATAMGR", data_file_mgr},
	{"SHUTDOWN", shutdown_bbs},
	{"M_FAVOR_SECTION", favor_section_filter},
	{"VIEW_EX_ARTICLE", view_ex_article},
	{"LIST_EX_SECTION", list_ex_section},
	{"TOP10", show_top10_menu},
	{"LOCATE_ARTICLE", locate_article},
	{"FAVOR_TOPIC", favor_topic},
	{"LIST_USER", list_user},
	{"LIST_ONLINE_USER", list_online_user},
	{"LIST_FRIEND", list_friend},
	{"SEARCH_USER", search_user},
	{"EDIT_INTRO", edit_intro},
	{"EDIT_SIGN", edit_sign},
	{"MAIL_INBOX", mail_inbox},
	{"MAIL_SENT", mail_sent},
	{"MAIL_REPLY_ARTICLES", mail_reply_articles},
	{"MAIL_COMPOSE", mail_compose},
};

static const int bbs_cmd_count = sizeof(bbs_cmd_list) / sizeof(BBS_CMD);

static TRIE_NODE *p_bbs_cmd_dict;

int load_cmd(void)
{
	if (p_bbs_cmd_dict != NULL)
	{
		return -1;
	}

	p_bbs_cmd_dict = trie_dict_create();

	if (p_bbs_cmd_dict == NULL)
	{
		return -2;
	}

	for (int i = 0; i < bbs_cmd_count; i++)
	{
		if (trie_dict_set(p_bbs_cmd_dict, bbs_cmd_list[i].cmd, (int64_t)i) != 1)
		{
			return -3;
		}
	}

	return 0;
}

void unload_cmd(void)
{
	trie_dict_destroy(p_bbs_cmd_dict);
	p_bbs_cmd_dict = NULL;
}

bbs_cmd_handler get_cmd_handler(const char *cmd)
{
	int64_t i;

	if (p_bbs_cmd_dict == NULL)
	{
		return NULL;
	}

	if (trie_dict_get(p_bbs_cmd_dict, cmd, &i) != 1)
	{
		return NULL;
	}

	return (bbs_cmd_list[i].handler);
}
