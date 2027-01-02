/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * test_user_friend
 *   - tester for the user friend data model and in-memory XOR operations
 *
 * Copyright (C) 2004-2005, 2025-2027  Ling YE <leaflet@leafok.com>
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "user_friend.h"
#include "xor_id_list.h"
#include <stdio.h>
#include <string.h>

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

static int merge_friend_inc(USER_FRIEND *p_friend)
{
	XOR_ID_LIST view;

	xor_id_list_init(&view, p_friend->uid,
					 p_friend->fuid_base, &p_friend->fuid_base_cnt, MAX_FRIEND_UID_BASE_CNT,
					 p_friend->fuid_inc, &p_friend->fuid_inc_cnt, MAX_FRIEND_UID_INC_CNT,
					 NULL);
	return xor_id_list_merge_inc(&view);
}

static USER_INFO stub_users[8];
static int stub_user_count = 0;
static int stub_error_uid = 0;

int query_user_info_by_uid(int32_t uid, USER_INFO *p_user, char *p_intro_buf, size_t intro_buf_len)
{
	int i;

	if (uid == stub_error_uid)
	{
		return -1;
	}
	for (i = 0; i < stub_user_count; i++)
	{
		if (stub_users[i].uid == uid)
		{
			if (p_user != NULL)
			{
				*p_user = stub_users[i];
			}
			if (p_intro_buf != NULL && intro_buf_len > 0)
			{
				p_intro_buf[0] = '\0';
				if (p_user != NULL)
				{
					p_user->intro = p_intro_buf;
				}
			}
			return 1;
		}
	}
	return 0;
}

int main(int argc, char *argv[])
{
	USER_FRIEND friend;
	USER_INFO users[4];
	int32_t fuid;
	int fuid_count;
	int page_count;
	int i;

	(void)argc;
	(void)argv;

	memset(&friend, 0, sizeof(friend));

	CHECK(user_friend_load_db(NULL, 0, NULL, 0) == -1, "NULL friend list is rejected");
	CHECK(user_friend_load_db(NULL, 0, &friend, 0) == 0, "uid 0 bypasses the database");
	CHECK(friend.uid == 0 && friend.fuid_base_cnt == 0 && friend.fuid_inc_cnt == 0,
		  "uid 0 starts empty");
	CHECK(user_friend_check(-1, NULL) == -1, "NULL friend list check is rejected");
	CHECK(user_friend_slots_used(NULL) == -1, "NULL friend count is rejected");
	CHECK(user_friend_slots_used(&friend) == 0, "empty friend list count is zero");
	CHECK(user_friend_set(1, NULL, 1) == -1, "NULL friend list set is rejected");

	// Toggle the same friend through the incremental list
	for (i = MAX_FRIEND_UID_INC_CNT * 2; i > 0; i--)
	{
		fuid = i * 5 + 7;
		CHECK(user_friend_check(fuid, &friend) == 0, "new friend is absent");
		CHECK(user_friend_set(fuid, &friend, 1) == 1, "friend add is queued");
		CHECK(user_friend_check(fuid, &friend) == 1, "queued friend is present");
		CHECK(user_friend_set(fuid, &friend, 1) == 0, "duplicate friend add is a no-op");
		CHECK(user_friend_set(fuid, &friend, 0) == 2, "pending friend add is undone");
		CHECK(user_friend_check(fuid, &friend) == 0, "undone friend is absent");
	}
	CHECK(friend.fuid_base_cnt == 0 && friend.fuid_inc_cnt == 0,
		  "toggle pairs leave both lists empty");

	// Fill the incremental list up to the base cap and refuse further adds
	for (i = 0; i < MAX_FRIEND_UID_BASE_CNT; i++)
	{
		fuid = 1000 + i;
		CHECK(user_friend_set(fuid, &friend, 1) == USER_FRIEND_SET_CHANGED, "queue friend");
	}
	CHECK(friend.fuid_base_cnt == 0 && friend.fuid_inc_cnt == MAX_FRIEND_UID_INC_CNT,
		  "friends stay incremental up to the cap");
	CHECK(user_friend_slots_used(&friend) == MAX_FRIEND_UID_BASE_CNT, "effective count reaches the cap");
	CHECK(user_friend_set(1000 + MAX_FRIEND_UID_BASE_CNT, &friend, 1) == USER_FRIEND_SET_LIMITED,
		  "add beyond the base cap is refused");
	CHECK(friend.fuid_base_cnt == 0 && friend.fuid_inc_cnt == MAX_FRIEND_UID_INC_CNT,
		  "refused add leaves the list unchanged");
	CHECK(user_friend_check(1000, &friend) == 1, "incremental friend is present");

	CHECK(merge_friend_inc(&friend) == 0, "explicit merge succeeds");
	CHECK(friend.fuid_base_cnt == MAX_FRIEND_UID_BASE_CNT && friend.fuid_inc_cnt == 0,
		  "explicit merge folds the remainder up to the base cap");
	CHECK(user_friend_check(1000, &friend) == 1, "retained friend is present");
	CHECK(user_friend_check(1000 + MAX_FRIEND_UID_BASE_CNT, &friend) == 0,
		  "refused friend stays absent");
	CHECK(user_friend_slots_used(&friend) == MAX_FRIEND_UID_BASE_CNT, "merged count stays at the cap");

	// Remove a merged friend into the incremental list and undo the removal
	CHECK(user_friend_set(1001, &friend, 0) == USER_FRIEND_SET_CHANGED, "merged friend removal is queued");
	CHECK(user_friend_check(1001, &friend) == 0, "removed friend is absent");
	CHECK(user_friend_slots_used(&friend) == MAX_FRIEND_UID_BASE_CNT - 1, "removal lowers the count");
	CHECK(user_friend_set(1001, &friend, 1) == USER_FRIEND_SET_UNDONE, "removal undo drops the incremental entry");
	CHECK(user_friend_check(1001, &friend) == 1, "undone removal restores the friend");
	CHECK(user_friend_slots_used(&friend) == MAX_FRIEND_UID_BASE_CNT, "undone removal restores the count");

	// A removal frees a slot for a new friend, and restoring the removed one is then refused
	CHECK(user_friend_set(1001, &friend, 0) == USER_FRIEND_SET_CHANGED, "remove friend to free a slot");
	CHECK(user_friend_set(1000 + MAX_FRIEND_UID_BASE_CNT, &friend, 1) == USER_FRIEND_SET_CHANGED,
		  "new friend fills the freed slot");
	CHECK(user_friend_check(1001, &friend) == 0 &&
			  user_friend_check(1000 + MAX_FRIEND_UID_BASE_CNT, &friend) == 1,
		  "slot swap keeps the old friend removed and the new one present");
	CHECK(user_friend_slots_used(&friend) == MAX_FRIEND_UID_BASE_CNT, "slot swap keeps count at the cap");
	CHECK(user_friend_set(1001, &friend, 1) == USER_FRIEND_SET_LIMITED,
		  "restoring the removed friend is refused while at the cap");

	// Query pages through the combined view and drop missing users incrementally
	memset(stub_users, 0, sizeof(stub_users));
	stub_users[0].uid = 10;
	snprintf(stub_users[0].username, sizeof(stub_users[0].username), "alice");
	stub_users[1].uid = 12;
	snprintf(stub_users[1].username, sizeof(stub_users[1].username), "carol");
	stub_users[2].uid = 13;
	snprintf(stub_users[2].username, sizeof(stub_users[2].username), "dave");
	stub_user_count = 3;
	stub_error_uid = 0;

	memset(&friend, 0, sizeof(friend));
	CHECK(user_friend_set(10, &friend, 1) == 1 && user_friend_set(11, &friend, 1) == 1 &&
			  user_friend_set(12, &friend, 1) == 1 && user_friend_set(13, &friend, 1) == 1,
		  "queue four friends");

	CHECK(query_friend_users(NULL, 0, 2, users, &fuid_count, &page_count) == -1,
		  "NULL friend list query is rejected");
	CHECK(query_friend_users(&friend, 0, 0, users, &fuid_count, &page_count) == -1,
		  "zero page size is rejected");
	CHECK(query_friend_users(&friend, 0, 2, NULL, &fuid_count, &page_count) == -1,
		  "NULL user output is rejected");
	CHECK(query_friend_users(&friend, 0, 2, users, NULL, &page_count) == -1,
		  "NULL user count is rejected");
	CHECK(query_friend_users(&friend, 0, 2, users, &fuid_count, NULL) == -1,
		  "NULL page count is rejected");

	fuid_count = -1;
	page_count = -1;
	CHECK(query_friend_users(&friend, 0, 2, users, &fuid_count, &page_count) == 0,
		  "first page query succeeds");
	CHECK(page_count == 2 && fuid_count == 2 && users[0].uid == 10 && users[1].uid == 12,
		  "missing friend 11 is skipped and friend 12 refills the page");
	CHECK(user_friend_check(11, &friend) == 0 && friend.fuid_inc_cnt == 3,
		  "missing friend is queued for removal in the incremental list");

	CHECK(query_friend_users(&friend, 0, 2, users, &fuid_count, &page_count) == 0,
		  "second query uses the updated logical list");
	CHECK(page_count == 2 && fuid_count == 2 && users[0].uid == 10 && users[1].uid == 12,
		  "the page now returns 10 and 12");
	CHECK(query_friend_users(&friend, 1, 2, users, &fuid_count, &page_count) == 0,
		  "last page query succeeds");
	CHECK(fuid_count == 1 && users[0].uid == 13, "last page has friend 13");
	CHECK(query_friend_users(&friend, 2, 2, users, &fuid_count, &page_count) == -1,
		  "page past end is rejected");

	stub_error_uid = 13;
	CHECK(query_friend_users(&friend, 1, 2, users, &fuid_count, &page_count) == 0,
		  "lookup error is skipped");
	CHECK(fuid_count == 0, "errored lookup returns no user");
	CHECK(user_friend_check(13, &friend) == 1, "lookup error keeps the friend in the list");
	stub_error_uid = 0;

	CHECK(query_friend_users_by_prefix(NULL, "a", 0, 2, users, &fuid_count, &page_count) == -1 &&
			query_friend_users_by_prefix(&friend, "", 0, 2, users, &fuid_count, &page_count) == -1 &&
			query_friend_users_by_prefix(&friend, NULL, 0, 2, users, &fuid_count, &page_count) == -1,
		  "prefix query rejects invalid parameters");
	CHECK(query_friend_users_by_prefix(&friend, "A", 0, 2, users, &fuid_count, &page_count) == 0 &&
			fuid_count == 1 && page_count == 1 && users[0].uid == 10,
		  "friend prefix query is case-insensitive and paginated");
	CHECK(query_friend_users_by_prefix(&friend, "c", 0, 2, users, &fuid_count, &page_count) == 0 &&
			fuid_count == 1 && page_count == 1 && users[0].uid == 12,
		  "friend prefix query matches another username");
	CHECK(query_friend_users_by_prefix(&friend, "zz", 0, 2, users, &fuid_count, &page_count) == 0 &&
			fuid_count == 0 && page_count == 0,
		  "friend prefix query returns empty for no match");

	// A missing friend inside the page shrinks the page count and refills from the next entry
	memset(&friend, 0, sizeof(friend));
	CHECK(user_friend_set(10, &friend, 1) == 1 && user_friend_set(11, &friend, 1) == 1 &&
			  user_friend_set(12, &friend, 1) == 1 && user_friend_set(13, &friend, 1) == 1,
		  "queue four friends with one missing");
	CHECK(query_friend_users(&friend, 0, 3, users, &fuid_count, &page_count) == 0,
		  "shrinking friend page query returns 0");
	CHECK(page_count == 1 && fuid_count == 3 && users[0].uid == 10 &&
			  users[1].uid == 12 && users[2].uid == 13,
		  "missing friend refills the page and shrinks the page count");
	CHECK(user_friend_check(11, &friend) == 0 && friend.fuid_inc_cnt == 3,
		  "removed friend is dropped from the incremental view");

	// Prefix query edge cases: missing cleanup, lookup error, multiple pages, invalid page
	stub_users[3].uid = 14;
	snprintf(stub_users[3].username, sizeof(stub_users[3].username), "anna");
	stub_users[4].uid = 15;
	snprintf(stub_users[4].username, sizeof(stub_users[4].username), "alicia");
	stub_user_count = 5;
	stub_error_uid = 0;
	memset(&friend, 0, sizeof(friend));
	CHECK(user_friend_set(10, &friend, 1) == 1 && user_friend_set(11, &friend, 1) == 1 &&
			user_friend_set(12, &friend, 1) == 1 && user_friend_set(13, &friend, 1) == 1,
		  "queue friends for prefix edge cases");
	CHECK(query_friend_users_by_prefix(&friend, "a", 0, 10, users, &fuid_count, &page_count) == 0 &&
			fuid_count == 1 && page_count == 1 && users[0].uid == 10 &&
			user_friend_check(11, &friend) == 0,
		  "prefix query skips and removes missing friends");

	stub_error_uid = 10;
	CHECK(query_friend_users_by_prefix(&friend, "a", 0, 10, users, &fuid_count, &page_count) == 0 &&
			fuid_count == 0 && page_count == 0 && user_friend_check(10, &friend) == 1,
		  "prefix query skips lookup errors without removing friends");
	stub_error_uid = 0;

	memset(&friend, 0, sizeof(friend));
	CHECK(user_friend_set(10, &friend, 1) == 1 && user_friend_set(14, &friend, 1) == 1 &&
			user_friend_set(15, &friend, 1) == 1,
		  "queue matching friends for pagination");
	CHECK(query_friend_users_by_prefix(&friend, "a", 0, 2, users, &fuid_count, &page_count) == 0 &&
			fuid_count == 2 && page_count == 2,
		  "prefix query paginates matching friends");
	CHECK(query_friend_users_by_prefix(&friend, "a", 1, 2, users, &fuid_count, &page_count) == 0 &&
			fuid_count == 1 && page_count == 2,
		  "prefix query returns the last page of matching friends");
	CHECK(query_friend_users_by_prefix(&friend, "a", 2, 2, users, &fuid_count, &page_count) == -1,
		  "prefix query rejects a page past the end");

	// A user cannot add themselves as a friend
	{
		USER_FRIEND self_list;

		memset(&self_list, 0, sizeof(self_list));
		self_list.uid = 7;
		CHECK(user_friend_set(7, &self_list, 1) == 0, "adding self is refused");
		CHECK(user_friend_check(7, &self_list) == 0 && self_list.fuid_inc_cnt == 0,
			  "self is not stored as a friend");
	}

	CHECK(user_friend_unload(&friend) == 0, "unload succeeds");
	CHECK(friend.fuid_base_cnt == 0 && friend.fuid_inc_cnt == 0, "unload clears both lists");
	CHECK(user_friend_unload(NULL) == -1, "NULL unload is rejected");

	printf("user_friend: %d of %d checks passed\n", check_count - failed_count, check_count);

	return (failed_count == 0 ? 0 : 1);
}
