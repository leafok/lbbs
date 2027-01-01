/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * test_user_list
 *   - tester for user list query operations
 *
 * Copyright (C) 2004-2005, 2025-2027  Ling YE <leaflet@leafok.com>
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "bbs.h"
#include "log.h"
#include "trie_dict.h"
#include "user_list.h"
#include "user_stat.h"
#include <stdio.h>
#include <string.h>
#include <unistd.h>

static const char USER_LIST_SHM_FILE[] = "~user_list_shm.dat";
static const char TRIE_DICT_SHM_FILE[] = "~trie_dict_shm.dat";

int main(int argc, char *argv[])
{
	USER_INFO user_info;
	USER_INFO users[BBS_user_limit_per_page];
	USER_ONLINE_INFO online_users[BBS_user_limit_per_page];
	int user_count;
	int page_count;
	int ret;
	int32_t uid_list[10];
	char username_list[10][BBS_username_max_len + 1];
	FILE *fp;

	if (log_begin("~test_user_list.log", "~test_user_list_error.log") < 0)
	{
		printf("Open log error\n");
		return -1;
	}

	log_common_redir(STDOUT_FILENO);
	log_error_redir(STDERR_FILENO);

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

	if (user_list_pool_init(USER_LIST_SHM_FILE) < 0)
	{
		log_error("user_list_pool_init(%s) error", USER_LIST_SHM_FILE);
		return -2;
	}

	printf("Testing #1 ...\n");

	// Test NULL pointer handling
	ret = query_user_list(0, BBS_user_limit_per_page, NULL, &user_count, &page_count);
	if (ret != -1)
	{
		printf("query_user_list() with NULL p_users should return -1, got %d\n", ret);
		return -3;
	}

	ret = query_user_list(0, BBS_user_limit_per_page, users, NULL, &page_count);
	if (ret != -1)
	{
		printf("query_user_list() with NULL p_user_count should return -1, got %d\n", ret);
		return -3;
	}

	ret = query_user_list(0, BBS_user_limit_per_page, users, &user_count, NULL);
	if (ret != -1)
	{
		printf("query_user_list() with NULL p_page_count should return -1, got %d\n", ret);
		return -3;
	}

	ret = query_user_info(0, NULL);
	if (ret != -1)
	{
		printf("query_user_info() with NULL p_user should return -1, got %d\n", ret);
		return -3;
	}

	ret = query_user_info_by_uid(0, NULL, NULL, 0);
	if (ret != -1)
	{
		printf("query_user_info_by_uid() with NULL p_user should return -1, got %d\n", ret);
		return -3;
	}

	ret = query_user_online_list(0, BBS_user_limit_per_page, NULL, &user_count, &page_count);
	if (ret != -1)
	{
		printf("query_user_online_list() with NULL p_online_users should return -1, got %d\n", ret);
		return -3;
	}

	ret = query_user_online_info(0, NULL);
	if (ret != -1)
	{
		printf("query_user_online_info() with NULL p_user should return -1, got %d\n", ret);
		return -3;
	}

	printf("Testing #2 ...\n");

	// Test empty list queries
	ret = query_user_list(0, BBS_user_limit_per_page, users, &user_count, &page_count);
	if (ret != 0)
	{
		printf("query_user_list() on empty list should return 0, got %d\n", ret);
		return -4;
	}

	if (user_count != 0)
	{
		printf("Empty list should have user_count=0, got %d\n", user_count);
		return -4;
	}

	if (page_count != 0)
	{
		printf("Empty list should have page_count=0, got %d\n", page_count);
		return -4;
	}

	ret = query_user_info(0, &user_info);
	if (ret != 0)
	{
		printf("query_user_info() on empty list should return 0, got %d\n", ret);
		return -4;
	}

	ret = query_user_info_by_uid(1, &user_info, NULL, 0);
	if (ret != 0)
	{
		printf("query_user_info_by_uid() on empty list should return 0, got %d\n", ret);
		return -4;
	}

	ret = query_user_online_list(0, BBS_user_limit_per_page, online_users, &user_count, &page_count);
	if (ret != 0)
	{
		printf("query_user_online_list() on empty list should return 0, got %d\n", ret);
		return -4;
	}

	printf("Testing #3 ...\n");

	// Test invalid page_id on empty list - returns 0 because empty list check happens first
	ret = query_user_list(-1, BBS_user_limit_per_page, users, &user_count, &page_count);
	if (ret != 0)
	{
		printf("query_user_list() with negative page_id on empty list should return 0, got %d\n", ret);
		return -5;
	}

	ret = query_user_list(100, BBS_user_limit_per_page, users, &user_count, &page_count);
	if (ret != 0)
	{
		printf("query_user_list() with out-of-range page_id on empty list should return 0, got %d\n", ret);
		return -5;
	}

	printf("Testing #4 ...\n");

	// Test user_article_cnt operations - these require a populated user_list
	// which needs database access, so we skip this test in the unit test suite
	// The functions are tested in integration tests with actual database data
	printf("Skipping user_article_cnt tests (require database-populated user_list)\n");

	printf("Testing #5 ...\n");

	// Test get_user_list_count
	int total_users;
	ret = get_user_list_count(&total_users);
	if (ret < 0)
	{
		printf("get_user_list_count() failed with ret=%d\n", ret);
		return -7;
	}

	if (total_users != 0)
	{
		printf("Empty list should have total_users=0, got %d\n", total_users);
		return -7;
	}

	ret = get_user_list_count(NULL);
	if (ret != -1)
	{
		printf("get_user_list_count() with NULL should return -1, got %d\n", ret);
		return -7;
	}

	printf("Testing #6 ...\n");

	// Test get_user_online_list_count
	int online_users_count, guest_count;
	ret = get_user_online_list_count(&online_users_count, &guest_count);
	if (ret < 0)
	{
		printf("get_user_online_list_count() failed with ret=%d\n", ret);
		return -8;
	}

	if (online_users_count != 0 || guest_count != 0)
	{
		printf("Empty online list should have counts=0, got online=%d guest=%d\n", online_users_count, guest_count);
		return -8;
	}

	ret = get_user_online_list_count(NULL, &guest_count);
	if (ret != -1)
	{
		printf("get_user_online_list_count() with NULL p_user_cnt should return -1, got %d\n", ret);
		return -8;
	}

	ret = get_user_online_list_count(&online_users_count, NULL);
	if (ret != -1)
	{
		printf("get_user_online_list_count() with NULL p_guest_cnt should return -1, got %d\n", ret);
		return -8;
	}

	printf("Testing #7 ...\n");

	// Test get_user_login_count
	int login_count;
	ret = get_user_login_count(&login_count);
	if (ret < 0)
	{
		printf("get_user_login_count() failed with ret=%d\n", ret);
		return -9;
	}

	if (login_count != 0)
	{
		printf("Initial login_count should be 0, got %d\n", login_count);
		return -9;
	}

	ret = get_user_login_count(NULL);
	if (ret != -1)
	{
		printf("get_user_login_count() with NULL should return -1, got %d\n", ret);
		return -9;
	}

	printf("Testing #8 ...\n");

	// Test query_user_info_by_username
	ret = query_user_info_by_username("test", 10, uid_list, username_list);
	if (ret < 0)
	{
		printf("query_user_info_by_username() failed with ret=%d\n", ret);
		return -10;
	}

	if (ret != 0)
	{
		printf("Empty list should return 0 matches, got %d\n", ret);
		return -10;
	}

	ret = query_user_info_by_username(NULL, 10, uid_list, username_list);
	if (ret != -1)
	{
		printf("query_user_info_by_username() with NULL username should return -1, got %d\n", ret);
		return -10;
	}

	ret = query_user_info_by_username("test", 10, NULL, username_list);
	if (ret != -1)
	{
		printf("query_user_info_by_username() with NULL uid_list should return -1, got %d\n", ret);
		return -10;
	}

	ret = query_user_info_by_username("test", 10, uid_list, NULL);
	if (ret != -1)
	{
		printf("query_user_info_by_username() with NULL username_list should return -1, got %d\n", ret);
		return -10;
	}

	printf("Testing #9 ...\n");

	// Test get_user_id_list
	int32_t uid_array[100];
	int uid_count;
	ret = get_user_id_list(uid_array, &uid_count, 0);
	if (ret < 0)
	{
		printf("get_user_id_list() failed with ret=%d\n", ret);
		return -11;
	}

	if (uid_count != 0)
	{
		printf("Empty list should return uid_count=0, got %d\n", uid_count);
		return -11;
	}

	ret = get_user_id_list(NULL, &uid_count, 0);
	if (ret != -1)
	{
		printf("get_user_id_list() with NULL p_uid_list should return -1, got %d\n", ret);
		return -11;
	}

	ret = get_user_id_list(uid_array, NULL, 0);
	if (ret != -1)
	{
		printf("get_user_id_list() with NULL p_user_cnt should return -1, got %d\n", ret);
		return -11;
	}

	printf("Testing #10 ...\n");

	// Test query_user_online_info_by_uid
	USER_ONLINE_INFO online_info_array[10];
	int online_count;
	ret = query_user_online_info_by_uid(100, online_info_array, &online_count, 0);
	if (ret < 0)
	{
		printf("query_user_online_info_by_uid() failed with ret=%d\n", ret);
		return -12;
	}

	if (online_count != 0)
	{
		printf("Empty online list should return online_count=0, got %d\n", online_count);
		return -12;
	}

	ret = query_user_online_info_by_uid(100, NULL, &online_count, 0);
	if (ret != -1)
	{
		printf("query_user_online_info_by_uid() with NULL p_users should return -1, got %d\n", ret);
		return -12;
	}

	ret = query_user_online_info_by_uid(100, online_info_array, NULL, 0);
	if (ret != -1)
	{
		printf("query_user_online_info_by_uid() with NULL p_user_cnt should return -1, got %d\n", ret);
		return -12;
	}

	printf("Testing #11: list prepare and publish helpers ...\n");
	{
		USER_LIST *prep_list;
		USER_ONLINE_LIST *prep_online;
		USER_INFO queried;
		USER_ONLINE_INFO queried_online;
		char long_intro[BBS_user_intro_max_len + 128];
		int prep_count;
		int prep_login_count;

		if (user_list_prepare(NULL) != -1 || user_online_list_prepare(NULL) != -1)
		{
			printf("NULL lists should be rejected by prepare\n");
			return -13;
		}

		prep_list = user_list_pool_get_new_list();
		if (prep_list == NULL)
		{
			printf("user_list_pool_get_new_list() returned NULL\n");
			return -13;
		}
		prep_list->user_count = -1;
		if (user_list_prepare(prep_list) != -1)
		{
			printf("negative user count should be rejected by user_list_prepare\n");
			return -13;
		}
		prep_list->user_count = BBS_max_user_count + 1;
		if (user_list_prepare(prep_list) != -1)
		{
			printf("oversized user count should be rejected by user_list_prepare\n");
			return -13;
		}

		memset(prep_list, 0, sizeof(*prep_list));
		memset(long_intro, 'x', sizeof(long_intro) - 1);
		long_intro[sizeof(long_intro) - 1] = '\0';
		prep_list->user_count = 6;

		prep_list->users[0].uid = 0;
		strcpy(prep_list->users[0].username, "invalid");

		prep_list->users[1].uid = 50;
		memset(prep_list->users[1].username, 'z', sizeof(prep_list->users[1].username));
		memset(prep_list->users[1].nickname, 'y', sizeof(prep_list->users[1].nickname));
		prep_list->users[1].intro = NULL;

		prep_list->users[2].uid = 30;
		strcpy(prep_list->users[2].username, "beta");
		prep_list->users[2].intro = NULL;

		prep_list->users[3].uid = 10;
		strcpy(prep_list->users[3].username, "Alpha");
		prep_list->users[3].intro = "A10";

		prep_list->users[4].uid = 20;
		strcpy(prep_list->users[4].username, "alpha");
		prep_list->users[4].intro = "A20";

		prep_list->users[5].uid = 40;
		strcpy(prep_list->users[5].username, "gamma");
		prep_list->users[5].intro = long_intro;

		if (user_list_prepare(prep_list) != 0)
		{
			printf("user_list_prepare() failed\n");
			return -13;
		}
		if (prep_list->user_count != 5)
		{
			printf("prepared user count should be 5, got %d\n", prep_list->user_count);
			return -13;
		}
		if (strcmp(prep_list->users[0].username, "Alpha") != 0 || prep_list->users[0].uid != 10 ||
			strcmp(prep_list->users[1].username, "alpha") != 0 || prep_list->users[1].uid != 20 ||
			strcmp(prep_list->users[2].username, "beta") != 0 || prep_list->users[2].uid != 30 ||
			strcmp(prep_list->users[3].username, "gamma") != 0 || prep_list->users[3].uid != 40 ||
			prep_list->users[4].uid != 50)
		{
			printf("prepared users should be sorted by username case-insensitively\n");
			return -13;
		}
		if (prep_list->users[0].id != 0 || prep_list->users[1].id != 1 ||
			prep_list->users[2].id != 2 || prep_list->users[3].id != 3 ||
			prep_list->users[4].id != 4)
		{
			printf("prepared user ids should be sequential\n");
			return -13;
		}
		if (prep_list->index_uid[0].uid != 10 || prep_list->index_uid[0].id != 0 ||
			prep_list->index_uid[1].uid != 20 || prep_list->index_uid[1].id != 1 ||
			prep_list->index_uid[2].uid != 30 || prep_list->index_uid[2].id != 2 ||
			prep_list->index_uid[3].uid != 40 || prep_list->index_uid[3].id != 3 ||
			prep_list->index_uid[4].uid != 50 || prep_list->index_uid[4].id != 4)
		{
			printf("prepared uid index should map sorted uids to ids\n");
			return -13;
		}
		if (strcmp(prep_list->users[0].intro, "A10") != 0 ||
			strcmp(prep_list->users[1].intro, "A20") != 0 ||
			strcmp(prep_list->users[2].intro, "") != 0 ||
			strlen(prep_list->users[3].intro) != BBS_user_intro_max_len ||
			strcmp(prep_list->users[4].intro, "") != 0)
		{
			printf("prepared introductions should be relocated into intro buffer\n");
			return -13;
		}
		if (strlen(prep_list->users[4].username) != BBS_username_max_len ||
			strlen(prep_list->users[4].nickname) != BBS_nickname_max_len ||
			prep_list->users[4].username[BBS_username_max_len] != '\0' ||
			prep_list->users[4].nickname[BBS_nickname_max_len] != '\0')
		{
			printf("unterminated user fields should be NUL terminated by prepare\n");
			return -13;
		}

		if (user_list_prepare(prep_list) != 0 ||
			strcmp(prep_list->users[0].intro, "A10") != 0 ||
			strcmp(prep_list->users[1].intro, "A20") != 0 ||
			strlen(prep_list->users[3].intro) != BBS_user_intro_max_len)
		{
			printf("re-preparing an in-place prepared list should preserve introductions\n");
			return -13;
		}

		if (user_list_pool_publish_list() != 0)
		{
			printf("user_list_pool_publish_list() failed\n");
			return -13;
		}
		if (get_user_list_count(&total_users) != 0 || total_users != 5)
		{
			printf("published user list should contain 5 users, got %d\n", total_users);
			return -13;
		}
		if (query_user_list(0, BBS_user_limit_per_page, users, &user_count, &page_count) != 0 ||
			user_count != 5 || page_count != 1 ||
			strcmp(users[0].username, "Alpha") != 0 || strcmp(users[4].intro, "") != 0 ||
			strlen(users[3].intro) != BBS_user_intro_max_len)
		{
			printf("published user list should be queryable\n");
			return -13;
		}
		if (query_user_info_by_username("AL", 10, uid_list, username_list) != 2 ||
			uid_list[0] != 10 || uid_list[1] != 20)
		{
			printf("published user list should support prefix lookup\n");
			return -13;
		}
		if (query_user_list_by_prefix("al", 0, 1, users, &user_count, &page_count) != 0 ||
			user_count != 1 || page_count != 2 || strcmp(users[0].username, "Alpha") != 0 ||
			query_user_list_by_prefix("AL", 1, 1, users, &user_count, &page_count) != 0 ||
			user_count != 1 || page_count != 2 || strcmp(users[0].username, "alpha") != 0 ||
			query_user_list_by_prefix("be", 0, 1, users, &user_count, &page_count) != 0 ||
			user_count != 1 || page_count != 1 || strcmp(users[0].username, "beta") != 0 ||
			query_user_list_by_prefix("qq", 0, 1, users, &user_count, &page_count) != 0 ||
			user_count != 0 || page_count != 0)
		{
			printf("published user list should support paginated prefix queries\n");
			return -13;
		}
		if (query_user_list_by_prefix("", 0, 1, users, &user_count, &page_count) != -1 ||
			query_user_list_by_prefix(NULL, 0, 1, users, &user_count, &page_count) != -1)
		{
			printf("prefix query should reject empty or NULL prefix\n");
			return -13;
		}
		if (query_user_list_by_prefix("al", 0, 1, NULL, &user_count, &page_count) != -1 ||
			query_user_list_by_prefix("al", 0, 1, users, NULL, &page_count) != -1 ||
			query_user_list_by_prefix("al", 0, 1, users, &user_count, NULL) != -1 ||
			query_user_list_by_prefix("al", 0, 0, users, &user_count, &page_count) != -1 ||
			query_user_list_by_prefix("al", 2, 1, users, &user_count, &page_count) != -3)
		{
			printf("prefix query should validate parameters and page range\n");
			return -13;
		}

		prep_online = user_list_pool_get_new_online_list();
		if (prep_online == NULL)
		{
			printf("user_list_pool_get_new_online_list() returned NULL\n");
			return -13;
		}
		prep_online->user_count = -1;
		if (user_online_list_prepare(prep_online) != -1)
		{
			printf("negative online user count should be rejected\n");
			return -13;
		}
		prep_online->user_count = BBS_max_user_online_count + 1;
		if (user_online_list_prepare(prep_online) != -1)
		{
			printf("oversized online user count should be rejected\n");
			return -13;
		}
		if (user_list_pool_publish_online_list(NULL) != 0)
		{
			printf("online publish without login count failed\n");
			return -13;
		}

		prep_online = user_list_pool_get_new_online_list();
		if (prep_online == NULL)
		{
			printf("user_list_pool_get_new_online_list() returned NULL after publish\n");
			return -13;
		}
		memset(prep_online, 0, sizeof(*prep_online));
		prep_online->user_count = 4;
		prep_online->guest_count = -1;
		if (user_online_list_prepare(prep_online) != -1)
		{
			printf("negative online guest count should be rejected\n");
			return -13;
		}

		memset(prep_online, 0, sizeof(*prep_online));
		prep_online->user_count = 5;
		prep_online->guest_count = 6;

		prep_online->users[0].user_info.uid = 0;
		strcpy(prep_online->users[0].session_id, "s-guest");
		strcpy(prep_online->users[0].current_action, "LOGIN");

		prep_online->users[1].user_info.uid = 7;
		memset(prep_online->users[1].session_id, 'S', sizeof(prep_online->users[1].session_id));
		memset(prep_online->users[1].ip, 'I', sizeof(prep_online->users[1].ip));
		memset(prep_online->users[1].user_info.username, 'u', sizeof(prep_online->users[1].user_info.username));
		memset(prep_online->users[1].user_info.nickname, 'n', sizeof(prep_online->users[1].user_info.nickname));
		prep_online->users[1].user_info.intro = "junk";
		prep_online->users[1].login_tm = 11;
		prep_online->users[1].last_tm = 22;

		prep_online->users[2].user_info.uid = 3;
		strcpy(prep_online->users[2].session_id, "s3");
		strcpy(prep_online->users[2].current_action, "VIEW_ARTICLE");

		prep_online->users[3].user_info.uid = 5;
		strcpy(prep_online->users[3].session_id, "s5");
		strcpy(prep_online->users[3].current_action, "UNKNOWN_ACTION");

		prep_online->users[4].user_info.uid = 9;
		strcpy(prep_online->users[4].session_id, "s9");
		strcpy(prep_online->users[4].current_action, "LOGIN");

		if (user_online_list_prepare(prep_online) != 0)
		{
			printf("user_online_list_prepare() failed\n");
			return -13;
		}
		if (prep_online->user_count != 4 || prep_online->guest_count != 6)
		{
			printf("prepared online list should skip invalid rows and keep unknown actions\n");
			return -13;
		}
		if (prep_online->users[0].id != 0 || prep_online->users[0].user_info.id != 0 ||
			prep_online->users[0].user_info.uid != 7 ||
			strlen(prep_online->users[0].session_id) != BBS_session_id_length ||
			strlen(prep_online->users[0].ip) != IP_ADDR_LEN - 1 ||
			strlen(prep_online->users[0].user_info.username) != BBS_username_max_len ||
			strlen(prep_online->users[0].user_info.nickname) != BBS_nickname_max_len ||
			prep_online->users[0].user_info.intro == NULL ||
			prep_online->users[0].user_info.intro[0] != '\0' ||
			prep_online->users[0].current_action[0] != '\0' ||
			prep_online->users[0].current_action_title == NULL ||
			prep_online->users[0].current_action_title[0] != '\0' ||
			prep_online->users[0].login_tm != 11 || prep_online->users[0].last_tm != 22)
		{
			printf("prepared online row should truncate fields and default empty action title\n");
			return -13;
		}
		if (prep_online->users[1].id != 1 || prep_online->users[1].user_info.uid != 3 ||
			prep_online->users[1].current_action_title == NULL ||
			strcmp(prep_online->users[1].current_action_title, "阅读文章") != 0 ||
			prep_online->users[2].id != 2 || prep_online->users[2].user_info.uid != 5 ||
			strcmp(prep_online->users[2].current_action, "UNKNOWN_ACTION") != 0 ||
			prep_online->users[2].current_action_title != NULL ||
			prep_online->users[3].id != 3 || prep_online->users[3].user_info.uid != 9 ||
			strcmp(prep_online->users[3].current_action_title, "进入大厅") != 0)
		{
			printf("prepared online rows should resolve known action titles and keep unknown actions as-is\n");
			return -13;
		}
		if (prep_online->index_uid[0].uid != 3 || prep_online->index_uid[0].id != 1 ||
			prep_online->index_uid[1].uid != 5 || prep_online->index_uid[1].id != 2 ||
			prep_online->index_uid[2].uid != 7 || prep_online->index_uid[2].id != 0 ||
			prep_online->index_uid[3].uid != 9 || prep_online->index_uid[3].id != 3)
		{
			printf("prepared online uid index should be sorted\n");
			return -13;
		}

		prep_login_count = 321;
		if (user_list_pool_publish_online_list(&prep_login_count) != 0)
		{
			printf("user_list_pool_publish_online_list() failed\n");
			return -13;
		}
		if (get_user_online_list_count(&online_users_count, &guest_count) != 0 ||
			online_users_count != 4 || guest_count != 6 ||
			get_user_login_count(&login_count) != 0 || login_count != 321)
		{
			printf("published online list counts and login count should match (count=%d guest=%d login=%d)\n",
				   online_users_count, guest_count, login_count);
			return -13;
		}
		prep_count = 1;
		if (query_user_online_info_by_uid(9, &queried_online, &prep_count, 0) != 1 ||
			prep_count != 1 || strcmp(queried_online.session_id, "s9") != 0)
		{
			printf("published online uid index should resolve uid 9\n");
			return -13;
		}
		if (query_user_info_by_uid(50, &queried, NULL, 0) != 1 ||
			strlen(queried.username) != BBS_username_max_len)
		{
			printf("published full list should expose the terminated longest username\n");
			return -13;
		}
		if (query_user_online_list_by_prefix("U", 0, 20, online_users, &user_count, &page_count) != 0 ||
			user_count != 1 || page_count != 1 || online_users[0].user_info.uid != 7 ||
			query_user_online_list_by_prefix("x", 0, 20, online_users, &user_count, &page_count) != 0 ||
			user_count != 0 || page_count != 0 ||
			query_user_online_list_by_prefix("", 0, 20, online_users, &user_count, &page_count) != -1)
		{
			printf("published online list should support prefix queries\n");
			return -13;
		}
		if (query_user_online_list_by_prefix("U", 0, 20, NULL, &user_count, &page_count) != -1 ||
			query_user_online_list_by_prefix("U", 0, 20, online_users, NULL, &page_count) != -1 ||
			query_user_online_list_by_prefix("U", 0, 20, online_users, &user_count, NULL) != -1 ||
			query_user_online_list_by_prefix("U", 0, 0, online_users, &user_count, &page_count) != -1 ||
			query_user_online_list_by_prefix("U", 1, 20, online_users, &user_count, &page_count) != -3)
		{
			printf("online prefix query should validate parameters and page range\n");
			return -13;
		}

		prep_online = user_list_pool_get_new_online_list();
		memset(prep_online, 0, sizeof(*prep_online));
		if (user_online_list_prepare(prep_online) != 0 ||
			user_list_pool_publish_online_list(NULL) != 0 ||
			get_user_online_list_count(&online_users_count, &guest_count) != 0 ||
			online_users_count != 0 || guest_count != 0 ||
			get_user_login_count(&login_count) != 0 || login_count != 321)
		{
			printf("publishing without a login count should preserve the previous login count\n");
			return -13;
		}
	}

	printf("All tests passed!\n");

	user_list_pool_cleanup();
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

	log_end();
	unlink("~test_user_list.log");
	unlink("~test_user_list_error.log");
	return 0;
}
