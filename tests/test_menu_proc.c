/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * test_menu_proc
 *   - tester for the menu command handlers with stubbed display and data layers
 *
 * Copyright (C) 2004-2005, 2025-2027  Ling YE <leaflet@leafok.com>
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "article_cache.h"
#include "article_favor.h"
#include "article_view_log.h"
#include "bbs.h"
#include "bbs_cmd.h"
#include "common.h"
#include "io.h"
#include "log.h"
#include "login.h"
#include "menu.h"
#include "menu_proc.h"
#include "screen.h"
#include "section_favor.h"
#include "section_list.h"
#include "section_list_display.h"
#include "user_info_update.h"
#include "user_list_display.h"
#include "user_priv.h"
#include <stdarg.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

extern int chicken_main(void);

static pid_t kill_last_pid = 0;
static int kill_last_sig = 0;
static int kill_count = 0;
static int kill_ret = 0;

static int test_kill(pid_t pid, int sig)
{
	kill_last_pid = pid;
	kill_last_sig = sig;
	kill_count++;
	return kill_ret;
}

#define kill test_kill
#include <menu_proc.c>
#undef kill

int section_favor_check(int32_t sid, const SECTION_FAVOR *p_favor)
{
	int in_base = 0;
	int in_inc = 0;
	int i;

	if (p_favor == NULL)
	{
		return -1;
	}
	for (i = 0; i < p_favor->sid_base_cnt; i++)
	{
		if (p_favor->sid_base[i] == sid)
		{
			in_base = 1;
		}
	}
	for (i = 0; i < p_favor->sid_inc_cnt; i++)
	{
		if (p_favor->sid_inc[i] == sid)
		{
			in_inc = 1;
		}
	}

	return (in_base != in_inc);
}

static void set_section_favor(int32_t sid, int state)
{
	memset(&BBS_section_favor, 0, sizeof(BBS_section_favor));
	if (state)
	{
		BBS_section_favor.sid_base[0] = sid;
		BBS_section_favor.sid_base_cnt = 1;
	}
}

ARTICLE_FAVOR BBS_article_favor;
ARTICLE_VIEW_LOG BBS_article_view_log;
SECTION_FAVOR BBS_section_favor;
USER_FRIEND BBS_user_friend;
MENU_SET top10_menu;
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
static char print_buf[2048];
static int press_count = 0;
static int iflush_count = 0;

static char file_name[128];
static int file_eof_exit = -1;
static int display_file_count = 0;

static int display_count = 0;
static int nested_probe = 0;
static int nested_ret = -999;
static int display_menu_ret = 0;

static int menu_control_count = 0;
static int last_menu_key = 0;
static int menu_control_ret = EXITMENU;

static int key_script[16];
static int key_script_len = 0;
static int key_script_pos = 0;
static int igetch_count = 0;

static int show_top_count = 0;
static char show_top_center[64];
static int show_bottom_count = 0;
static int wait_min_count = 0;
static int wait_min_ret = 0;

static int section_display_count = 0;
static char section_display_name[64];
static int32_t section_display_aid = -1;
static int section_display_ret = 0;
static int section_group_display_count = 0;
static int section_all_display_count = 0;
static int section_favor_display_count = 0;
static int section_ex_group_display_count = 0;

static SECTION_LIST stub_section;
static SECTION_LIST *section_find_result = NULL;
static int ex_dir_count = 0;
static int ex_dir_ret = 0;

static ARTICLE stub_article;
static ARTICLE *article_find_result = NULL;
static int online_update_count = 0;
static char online_update_action[64];
static int online_update_ret = 1;

static int cache_width_select_count = 0;
static int cache_load_count = 0;
static int cache_load_ret = 0;
static int cache_unload_count = 0;

static int display_data_count = 0;
static int display_data_ret[4] = {0, 0, 0, 0};
static int display_data_ret_count = 0;
static int display_data_eof_exit = -1;
static char display_data_help[64];
static long display_data_line_start = -1;
static long display_data_set_line_start = -1;

static int view_log_count = 0;
static int32_t view_log_aid = 0;

static int favor_display_count = 0;
static int favor_display_ret = 0;
static int user_list_display_count = 0;
static int user_list_display_online = -1;
static int friend_display_count = 0;
static int friend_display_ret = 0;
static int user_search_count = 0;
static int user_search_ret = 0;
static int intro_edit_count = 0;
static int sign_edit_count = 0;
static int intro_edit_uid = -1;
static int sign_edit_uid = -1;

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

int press_any_key(void)
{
	press_count++;
	return 0;
}

int iflush(void)
{
	iflush_count++;
	return 0;
}

int igetch(int timeout)
{
	(void)timeout;
	igetch_count++;
	if (key_script_pos < key_script_len)
	{
		return key_script[key_script_pos++];
	}
	return KEY_LEFT;
}

int show_top(const char *str_left, const char *str_center, const char *str_right)
{
	(void)str_left;
	(void)str_right;
	show_top_count++;
	snprintf(show_top_center, sizeof(show_top_center), "%s", str_center != NULL ? str_center : "");
	return 0;
}

int show_bottom(const char *msg)
{
	(void)msg;
	show_bottom_count++;
	return 0;
}

int display_file(const char *filename, int eof_exit)
{
	display_file_count++;
	snprintf(file_name, sizeof(file_name), "%s", filename != NULL ? filename : "");
	file_eof_exit = eof_exit;
	return 0;
}

int display_menu(MENU_SET *p_menu_set)
{
	display_count++;
	if (nested_probe)
	{
		nested_ret = show_top10_menu(NULL);
	}
	return display_menu_ret;
}

int menu_control(MENU_SET *p_menu_set, int key)
{
	(void)p_menu_set;
	menu_control_count++;
	last_menu_key = key;
	return menu_control_ret;
}

int screen_wait_min_size(void)
{
	wait_min_count++;
	return wait_min_ret;
}

static char get_data_text[8] = "";

int get_data(int row, int col, char *prompt, char *buffer, int buffer_length, int max_display_len)
{
	(void)row;
	(void)col;
	(void)prompt;
	(void)max_display_len;
	if (buffer_length > 0)
	{
		size_t l = strnlen(get_data_text, sizeof(get_data_text) - 1);

		if (l > (size_t)buffer_length - 1)
		{
			l = (size_t)buffer_length - 1;
		}
		memcpy(buffer, get_data_text, l);
		buffer[l] = '\0';
	}
	return 0;
}

int display_data_ex(const void *p_data, long display_line_total, const long *p_line_offsets, int eof_exit,
					display_data_key_handler key_handler, const char *help_filename, long *p_line_start)
{
	int ret = 0;

	(void)p_data;
	(void)display_line_total;
	(void)p_line_offsets;
	(void)key_handler;

	display_data_count++;
	display_data_eof_exit = eof_exit;
	snprintf(display_data_help, sizeof(display_data_help), "%s", help_filename != NULL ? help_filename : "");
	if (p_line_start != NULL)
	{
		display_data_line_start = *p_line_start;
		if (display_data_set_line_start >= 0)
		{
			*p_line_start = display_data_set_line_start;
		}
	}
	if (display_data_ret_count > 0)
	{
		ret = display_data_ret[display_data_ret_count - 1 < display_data_count - 1
								   ? display_data_ret_count - 1
								   : display_data_count - 1];
	}
	return ret;
}

int section_list_display(const char *sname, int32_t aid)
{
	section_display_count++;
	snprintf(section_display_name, sizeof(section_display_name), "%s", sname != NULL ? sname : "");
	section_display_aid = aid;
	return section_display_ret;
}

int section_list_group_display(void)
{
	section_group_display_count++;
	return 0;
}

int section_list_all_display(void)
{
	section_all_display_count++;
	return 0;
}

int section_list_favor_display(void)
{
	section_favor_display_count++;
	return 0;
}

int section_list_ex_group_display(void)
{
	section_ex_group_display_count++;
	return 0;
}

SECTION_LIST *section_list_find_by_name(const char *sname)
{
	(void)sname;
	return section_find_result;
}

int section_list_ex_dir_display(SECTION_LIST *p_section)
{
	(void)p_section;
	ex_dir_count++;
	return ex_dir_ret;
}

ARTICLE *article_block_find_by_aid(int32_t aid)
{
	(void)aid;
	return article_find_result;
}

int user_online_update(const char *action)
{
	online_update_count++;
	if (action != NULL)
	{
		snprintf(online_update_action, sizeof(online_update_action), "%s", action);
	}
	return online_update_ret;
}

int article_cache_width_select(int cols)
{
	cache_width_select_count++;
	return cols;
}

int article_cache_load_width(ARTICLE_CACHE *p_cache, const char *cache_dir, const ARTICLE *p_article, int cols)
{
	(void)cache_dir;
	(void)p_article;
	(void)cols;
	cache_load_count++;
	if (cache_load_ret < 0)
	{
		return cache_load_ret;
	}
	if (p_cache != NULL)
	{
		memset(p_cache, 0, sizeof(*p_cache));
		p_cache->p_data = "cached";
		p_cache->line_total = 4;
		p_cache->line_offsets[0] = 0;
		p_cache->line_offsets[1] = 2;
		p_cache->line_offsets[2] = 4;
		p_cache->line_offsets[3] = 6;
		p_cache->line_offsets[4] = 8;
	}
	return 0;
}

int article_cache_load_meta(const char *cache_dir, const ARTICLE *p_article, TEXT_META *meta)
{
	(void)cache_dir;
	(void)p_article;
	memset(meta, 0, sizeof(*meta));
	return 0;
}

void text_meta_init(TEXT_META *meta)
{
	memset(meta, 0, sizeof(*meta));
}

int link_page_show(const TEXT_META *meta)
{
	(void)meta;
	return 0;
}

int article_cache_unload(ARTICLE_CACHE *p_cache)
{
	(void)p_cache;
	cache_unload_count++;
	return 0;
}

int article_view_log_set_viewed(int32_t aid, ARTICLE_VIEW_LOG *p_view_log)
{
	(void)p_view_log;
	view_log_count++;
	view_log_aid = aid;
	return 0;
}

int article_favor_display(ARTICLE_FAVOR *p_favor)
{
	(void)p_favor;
	favor_display_count++;
	return favor_display_ret;
}

int user_list_display(int online_user)
{
	user_list_display_count++;
	user_list_display_online = online_user;
	return 0;
}

int user_friend_display(USER_FRIEND *p_friend)
{
	(void)p_friend;
	friend_display_count++;
	return friend_display_ret;
}

int user_list_search(void)
{
	user_search_count++;
	return user_search_ret;
}

int user_intro_edit(int uid)
{
	intro_edit_count++;
	intro_edit_uid = uid;
	return 0;
}

int user_sign_edit(int uid)
{
	sign_edit_count++;
	sign_edit_uid = uid;
	return 0;
}

int bbs_net(void)
{
	return 0;
}

int chicken_main(void)
{
	return 0;
}

int mail_inbox_view(void)
{
	return 0;
}

int mail_sent_view(void)
{
	return 0;
}

int mail_reply_articles_view(void)
{
	return 0;
}

int mail_compose_view(void)
{
	return 0;
}

static void reset_state(void)
{
	clearscr_count = 0;
	print_buf[0] = '\0';
	press_count = 0;
	iflush_count = 0;
	file_name[0] = '\0';
	file_eof_exit = -1;
	display_file_count = 0;
	display_count = 0;
	nested_probe = 0;
	nested_ret = -999;
	display_menu_ret = 0;
	menu_control_count = 0;
	last_menu_key = 0;
	menu_control_ret = EXITMENU;
	key_script_len = 0;
	key_script_pos = 0;
	igetch_count = 0;
	show_top_count = 0;
	show_top_center[0] = '\0';
	show_bottom_count = 0;
	wait_min_count = 0;
	wait_min_ret = 0;
	section_display_count = 0;
	section_group_display_count = 0;
	section_all_display_count = 0;
	section_favor_display_count = 0;
	section_ex_group_display_count = 0;
	section_display_name[0] = '\0';
	section_display_aid = -1;
	section_display_ret = 0;
	section_find_result = NULL;
	ex_dir_count = 0;
	ex_dir_ret = 0;
	article_find_result = NULL;
	online_update_count = 0;
	online_update_action[0] = '\0';
	online_update_ret = 1;
	cache_width_select_count = 0;
	cache_load_count = 0;
	cache_load_ret = 0;
	cache_unload_count = 0;
	display_data_count = 0;
	display_data_ret_count = 0;
	display_data_ret[0] = 0;
	display_data_ret[1] = 0;
	display_data_eof_exit = -1;
	display_data_help[0] = '\0';
	display_data_line_start = -1;
	display_data_set_line_start = -1;
	view_log_count = 0;
	view_log_aid = 0;
	favor_display_count = 0;
	favor_display_ret = 0;
	user_list_display_count = 0;
	user_list_display_online = -1;
	friend_display_count = 0;
	friend_display_ret = 0;
	user_search_count = 0;
	user_search_ret = 0;
	intro_edit_count = 0;
	sign_edit_count = 0;
	intro_edit_uid = -1;
	sign_edit_uid = -1;
	SYS_server_exit = 0;
	BBS_last_access_tm = time(NULL);
	kill_last_pid = 0;
	kill_last_sig = 0;
	kill_count = 0;
	kill_ret = 0;
	get_data_text[0] = '\0';
	memset(&BBS_priv, 0, sizeof(BBS_priv));
	BBS_priv.uid = 7;
	BBS_priv.level = P_USER;
	memset(&BBS_section_favor, 0, sizeof(BBS_section_favor));
}

// bbsd fills these in with paths_init(); this tester links common.c but never runs it, so it pins
// the install-layout screen names the handlers pass to the display stub
static void path_stubs_set(void)
{
	snprintf(DATA_EULA, FILE_PATH_LEN, "data/eula.txt");
	snprintf(DATA_LICENSE, FILE_PATH_LEN, "data/license.txt");
	snprintf(DATA_COPYRIGHT, FILE_PATH_LEN, "data/copyright.txt");
	snprintf(DATA_VERSION, FILE_PATH_LEN, "data/version.txt");
	snprintf(DATA_READER_HELP, FILE_PATH_LEN, "data/reader_help.txt");
}

int main(int argc, char *argv[])
{
	MENU_ITEM item;

	(void)argc;
	(void)argv;

	path_stubs_set();

	if (log_begin("~test_menu_proc.log", "~test_menu_proc_error.log") < 0)
	{
		printf("log_begin() failed\n");
		return -1;
	}

	printf("Testing #1: simple handlers ...\n");
	reset_state();
	CHECK(exit_bbs(NULL) == EXITBBS, "exit_bbs returns EXITBBS");
	CHECK(list_section("S1") == REDRAW && section_display_count == 1 &&
			  strcmp(section_display_name, "S1") == 0 && section_display_aid == 0,
		  "list_section displays the named section");
	CHECK(list_section_group(NULL) == REDRAW && section_group_display_count == 1,
		  "list_section_group opens the native section group list");
	CHECK(list_section_all(NULL) == REDRAW && section_all_display_count == 1,
		  "list_section_all opens the native all-sections list");
	CHECK(list_section_favor(NULL) == REDRAW && section_favor_display_count == 1,
		  "list_section_favor opens the native favorite-sections list");
	CHECK(list_ex_section_group(NULL) == REDRAW && section_ex_group_display_count == 1,
		  "list_ex_section_group opens the native excerption announcement list");

	CHECK(eula(NULL) == REDRAW && strcmp(file_name, DATA_EULA) == 0 && file_eof_exit == 0,
		  "eula opens the agreement without exiting at EOF");
	CHECK(license(NULL) == REDRAW && strcmp(file_name, DATA_LICENSE) == 0 && file_eof_exit == 0,
		  "license opens the license without exiting at EOF");
	CHECK(copyright(NULL) == REDRAW && strcmp(file_name, DATA_COPYRIGHT) == 0 && file_eof_exit == 1,
		  "copyright opens the notice and waits at EOF");
	CHECK(version(NULL) == REDRAW && strcmp(file_name, DATA_VERSION) == 0 && file_eof_exit == 1,
		  "version opens the changelog and waits at EOF");
	CHECK(display_file_count == 4, "each info command displays one file");

	printf("Testing #2: section filter and redirections ...\n");
	reset_state();
	memset(&item, 0, sizeof(item));
	item.priv = 5;
	item.level = P_USER;
	set_section_favor(5, 1);
	CHECK(favor_section_filter(&item) == 1, "favorite section passes the filter");
	set_section_favor(5, 0);
	CHECK(favor_section_filter(&item) == 0, "non-favorite section is filtered out");
	set_section_favor(5, 1);
	BBS_priv.level = P_USER;
	item.level = P_ADMIN_M;
	CHECK(favor_section_filter(&item) == 0, "higher required level is filtered out");

	reset_state();
	CHECK(favor_topic(NULL) == REDRAW && favor_display_count == 1, "favor_topic opens the favorite list");
	favor_display_ret = -1;
	CHECK(favor_topic(NULL) == REDRAW, "favor_topic failure still returns REDRAW");
	CHECK(list_user(NULL) == REDRAW && user_list_display_count == 1 && user_list_display_online == 0,
		  "list_user opens the full user list");
	CHECK(list_online_user(NULL) == REDRAW && user_list_display_count == 2 && user_list_display_online == 1,
		  "list_online_user opens the online list");
	CHECK(list_friend(NULL) == REDRAW && friend_display_count == 1, "list_friend opens the friend list");
	friend_display_ret = -1;
	CHECK(list_friend(NULL) == REDRAW, "list_friend failure still returns REDRAW");
	CHECK(search_user(NULL) == REDRAW && user_search_count == 1, "search_user opens user search");
	user_search_ret = -1;
	CHECK(search_user(NULL) == REDRAW, "search_user failure still returns REDRAW");
	BBS_priv.uid = 9;
	CHECK(edit_intro(NULL) == REDRAW && intro_edit_count == 1 && intro_edit_uid == 9,
		  "edit_intro edits the signed-in user");
	CHECK(edit_sign(NULL) == REDRAW && sign_edit_count == 1 && sign_edit_uid == 9,
		  "edit_sign edits the signed-in user");
	BBS_priv.uid = 7;

	printf("Testing #3: locate and excerption directory ...\n");
	reset_state();
	CHECK(locate_article("S1|123") == REDRAW && section_display_count == 1 &&
			  strcmp(section_display_name, "S1") == 0 && section_display_aid == 123,
		  "locate_article parses section and aid");
	reset_state();
	CHECK(locate_article("missing-aid") == NOREDRAW && section_display_count == 0,
		  "locate_article refuses a malformed parameter");
	reset_state();
	CHECK(list_ex_section("S1") == -1 && ex_dir_count == 0, "missing section is reported");
	memset(&stub_section, 0, sizeof(stub_section));
	stub_section.sid = 1;
	section_find_result = &stub_section;
	CHECK(list_ex_section("S1") == REDRAW && ex_dir_count == 1, "existing section opens the ex directory");
	ex_dir_ret = -1;
	CHECK(list_ex_section("S1") == REDRAW && ex_dir_count == 2, "ex directory failure still returns REDRAW");

	printf("Testing #4: view_ex_article ...\n");
	reset_state();
	CHECK(view_ex_article("42") == NOREDRAW && cache_load_count == 0, "missing article returns NOREDRAW");
	memset(&stub_article, 0, sizeof(stub_article));
	stub_article.aid = 42;
	stub_article.cid = 420;
	article_find_result = &stub_article;
	cache_load_ret = -1;
	CHECK(view_ex_article("42") == NOREDRAW && cache_load_count == 1 && cache_unload_count == 0,
		  "cache load failure stops before display");
	CHECK(online_update_count == 1 && strcmp(online_update_action, "VIEW_ARTICLE") == 0,
		  "view updates the online action");

	reset_state();
	article_find_result = &stub_article;
	display_data_ret_count = 2;
	display_data_ret[0] = KEY_RESIZE;
	display_data_ret[1] = KEY_LEFT;
	display_data_set_line_start = 1;
	CHECK(view_ex_article("42") == REDRAW, "view returns REDRAW after resize retry");
	CHECK(cache_load_count == 2 && cache_unload_count == 2 && cache_width_select_count == 2,
		  "resize reloads and unloads the cache");
	CHECK(display_data_count == 2 && display_data_eof_exit == 0 &&
			  strcmp(display_data_help, DATA_READER_HELP) == 0,
		  "display runs in article mode with read help");
	CHECK(display_data_line_start == 1, "resized line top is carried into the second display");
	CHECK(view_log_count == 1 && view_log_aid == 42, "view marks the article as read");

	reset_state();
	article_find_result = &stub_article;
	display_data_ret_count = 1;
	display_data_ret[0] = KEY_LEFT;
	CHECK(view_ex_article("42") == REDRAW && cache_load_count == 1 && view_log_count == 1,
		  "single display pass marks the article as read");

	printf("Testing #5: top10 menu loop ...\n");
	reset_state();
	menu_control_ret = EXITMENU;
	{
		const int keys[] = {KEY_RESIZE, KEY_LEFT};
		memcpy(key_script, keys, sizeof(keys));
		key_script_len = 2;
		nested_probe = 1;
	}
	CHECK(show_top10_menu(NULL) == REDRAW, "show_top10_menu returns REDRAW on exit");
	CHECK(display_count == 2 && show_top_count == 2 && show_bottom_count == 2,
		  "resize redraws the top10 screen");
	CHECK(wait_min_count == 1 && igetch_count == 2, "resize waits for the minimum size and reads both keys");
	CHECK(menu_control_count == 1 && last_menu_key == KEY_LEFT, "default key goes to menu_control");
	CHECK(online_update_count == 2 && strcmp(online_update_action, "TOP10_MENU") == 0,
		  "online state refreshed per menu key");
	CHECK(nested_ret == NOREDRAW, "nested show_top10_menu is refused");

	reset_state();
	display_menu_ret = -1;
	CHECK(show_top10_menu(NULL) == REDRAW && display_count == 1 && igetch_count == 0,
		  "display_menu failure ends the loop without reading keys");

	printf("Testing #6: exec_mbem ...\n");
	reset_state();
	CHECK(exec_mbem("plain") == REDRAW && press_count == 0 && display_file_count == 0,
		  "plain parameter has no module directive");
#ifdef _ENABLE_SHARED
	reset_state();
	CHECK(exec_mbem("N@mod:/nonexistent/lbbs_test_mod.so#entry") == REDRAW && press_count == 1 &&
			  strstr(print_buf, "加载库文件") != NULL,
		  "unloadable module is reported");
#else
	reset_state();
	CHECK(exec_mbem("N@mod:x#bbs_net") == REDRAW, "built-in bbs_net entry runs");
	CHECK(exec_mbem("N@mod:x#chicken_main") == REDRAW, "built-in game entry runs");
	reset_state();
	CHECK(exec_mbem("N@mod:x#unknown") == REDRAW && press_count == 1 &&
			  strstr(print_buf, "未知入口") != NULL,
		  "unknown module entry is reported");
#endif

	printf("Testing #7: conf reload, shutdown and ex article keys ...\n");
	{
		int key;
		DISPLAY_CTX ctx;

		reset_state();
		key = 0;
		memset(&ctx, 0, sizeof(ctx));
		CHECK(display_ex_article_key_handler(&key, &ctx) == 0 && strstr(ctx.msg, "返回") != NULL,
			  "key 0 fills the ex article help bar");
		key = 'x';
		ctx.msg[0] = '\0';
		CHECK(display_ex_article_key_handler(&key, &ctx) == 0 && ctx.msg[0] == '\0',
			  "other keys leave the ex article bar untouched");

		reset_state();
		CHECK(reload_bbs_conf(NULL) == REDRAW, "reload_bbs_conf returns REDRAW");
		CHECK(kill_count == 1 && kill_last_pid == getppid() && kill_last_sig == SIGHUP,
			  "reload sends SIGHUP to the daemon parent");
		CHECK(press_count == 1 && strstr(print_buf, "已发送指令") != NULL, "reload reports the signal");

		reset_state();
		kill_ret = -1;
		CHECK(reload_bbs_conf(NULL) == REDRAW, "reload failure still returns REDRAW");
		CHECK(kill_count == 1 && press_count == 1 && strstr(print_buf, "发送指令失败") != NULL,
			  "reload failure is reported");

		reset_state();
		snprintf(get_data_text, sizeof(get_data_text), "Y");
		CHECK(shutdown_bbs(NULL) == REDRAW, "shutdown with Y returns REDRAW");
		CHECK(kill_count == 1 && kill_last_pid == getppid() && kill_last_sig == SIGTERM,
			  "shutdown sends SIGTERM to the daemon parent");

		reset_state();
		snprintf(get_data_text, sizeof(get_data_text), "N");
		CHECK(shutdown_bbs(NULL) == REDRAW && kill_count == 0, "shutdown with N sends no signal");

		reset_state();
		get_data_text[0] = '\0';
		CHECK(shutdown_bbs(NULL) == REDRAW && kill_count == 0, "shutdown default stays N");

		reset_state();
		snprintf(get_data_text, sizeof(get_data_text), "Y");
		kill_ret = -1;
		CHECK(shutdown_bbs(NULL) == REDRAW && kill_count == 1, "shutdown signal failure still returns REDRAW");
	}

	printf("Testing #8: phpBB feature availability ...\n");
	BBS_backend = BBS_backend_phpbb;
	reset_state();
	memset(&item, 0, sizeof(item));
	item.priv = 5;
	item.level = P_USER;
	set_section_favor(5, 0);
	CHECK(favor_section_filter(&item) == 0, "favorite filter hides sections when is_favor is clear");
	{
		static const struct
		{
			const char *name;
			int (*fn)(void *);
		} cases[] = {
			{"view_ex_article", view_ex_article},
			{"list_ex_section", list_ex_section},
			{"list_ex_section_group", list_ex_section_group},
			{"show_top10_menu", show_top10_menu},
			{"edit_intro", edit_intro},
			{"edit_sign", edit_sign},
			{"mail_inbox", mail_inbox},
			{"mail_sent", mail_sent},
			{"mail_reply_articles", mail_reply_articles},
			{"mail_compose", mail_compose},
		};
		size_t i;

		for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++)
		{
			reset_state();
			CHECK(cases[i].fn(NULL) == REDRAW && press_count == 1 && strstr(print_buf, "不可用") != NULL,
				  "phpBB mode reports the feature unavailable");
			if (!(press_count == 1 && strstr(print_buf, "不可用") != NULL))
			{
				printf("  case: %s\n", cases[i].name);
			}
		}
	}
	reset_state();
	CHECK(list_online_user(NULL) == REDRAW && user_list_display_count == 1 &&
			  user_list_display_online == 1 && press_count == 0,
		  "phpBB mode opens the online user list");
	reset_state();
	CHECK(list_user(NULL) == REDRAW && user_list_display_count == 1 &&
			  user_list_display_online == 0 && press_count == 0,
		  "phpBB mode opens the registered user list");
	reset_state();
	CHECK(search_user(NULL) == REDRAW && user_search_count == 1 && press_count == 0,
		  "phpBB mode opens user search");
	reset_state();
	CHECK(list_friend(NULL) == REDRAW && friend_display_count == 1 && press_count == 0,
		  "phpBB mode opens the friend list");
	reset_state();
	CHECK(favor_topic(NULL) == REDRAW && favor_display_count == 1,
		  "phpBB mode opens the favorite topic list");
	BBS_backend = BBS_backend_leafok;

	printf("menu_proc: %d of %d checks passed\n", check_count - failed_count, check_count);

	log_end();
	unlink("~test_menu_proc.log");
	unlink("~test_menu_proc_error.log");

	return (failed_count == 0 ? 0 : 1);
}
