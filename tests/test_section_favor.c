/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * test_section_favor
 *   - tester for the section favorite data model and in-memory XOR operations
 *
 * Copyright (C) 2004-2005, 2025-2027  Ling YE <leaflet@leafok.com>
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "section_favor.h"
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

static int merge_favor_inc(SECTION_FAVOR *p_favor)
{
	XOR_ID_LIST view;

	xor_id_list_init(&view, p_favor->uid,
					 p_favor->sid_base, &p_favor->sid_base_cnt, MAX_FAVOR_SID_BASE_CNT,
					 p_favor->sid_inc, &p_favor->sid_inc_cnt, MAX_FAVOR_SID_INC_CNT,
					 NULL);
	return xor_id_list_merge_inc(&view);
}

int main(int argc, char *argv[])
{
	SECTION_FAVOR favor;
	int32_t sid;
	int i;

	(void)argc;
	(void)argv;

	memset(&favor, 0, sizeof(favor));

	CHECK(section_favor_load_db(NULL, 0, NULL, 0) == -1, "NULL favorite list is rejected");
	CHECK(section_favor_load_db(NULL, 0, &favor, 0) == 0, "uid 0 bypasses the database");
	CHECK(favor.uid == 0 && favor.sid_base_cnt == 0 && favor.sid_inc_cnt == 0,
		  "uid 0 starts empty");
	CHECK(section_favor_check(1, NULL) == -1, "NULL favorite list check is rejected");
	CHECK(section_favor_slots_used(NULL) == -1, "NULL favorite count is rejected");
	CHECK(section_favor_slots_used(&favor) == 0, "empty favorite list count is zero");
	CHECK(section_favor_set(1, NULL, 1) == -1, "NULL favorite list set is rejected");
	CHECK(section_favor_unload(NULL) == -1, "NULL favorite list unload is rejected");

	// Toggle the same section through the incremental list
	for (i = MAX_FAVOR_SID_BASE_CNT * 2; i > 0; i--)
	{
		sid = i % MAX_FAVOR_SID_BASE_CNT + 1;
		CHECK(section_favor_check(sid, &favor) == 0, "new favorite is absent");
		CHECK(section_favor_set(sid, &favor, 1) == 1, "favorite add is queued");
		CHECK(section_favor_check(sid, &favor) == 1, "queued favorite is present");
		CHECK(section_favor_check(sid, &favor) == 1, "section_favor_check reports the queued favorite");
		CHECK(section_favor_set(sid, &favor, 1) == 0, "duplicate favorite add is a no-op");
		CHECK(section_favor_set(sid, &favor, 0) == 2, "pending favorite add is undone");
		CHECK(section_favor_check(sid, &favor) == 0, "undone favorite is absent");
	}
	CHECK(favor.sid_base_cnt == 0 && favor.sid_inc_cnt == 0,
		  "toggle pairs leave both lists empty");

	// Fill the inclusive list up to the base cap and refuse further adds
	for (i = 0; i < MAX_FAVOR_SID_BASE_CNT; i++)
	{
		sid = i + 1;
		CHECK(section_favor_set(sid, &favor, 1) == SECTION_FAVOR_SET_CHANGED, "queue favorite");
	}
	CHECK(favor.sid_base_cnt == 0 && favor.sid_inc_cnt == MAX_FAVOR_SID_BASE_CNT,
		  "favorites stay incremental up to the cap");
	CHECK(section_favor_slots_used(&favor) == MAX_FAVOR_SID_BASE_CNT, "effective count reaches the cap");
	CHECK(section_favor_set(MAX_FAVOR_SID_BASE_CNT + 1, &favor, 1) == SECTION_FAVOR_SET_LIMITED,
		  "add beyond the base cap is refused");
	CHECK(favor.sid_base_cnt == 0 && favor.sid_inc_cnt == MAX_FAVOR_SID_BASE_CNT,
		  "refused add leaves the list unchanged");
	CHECK(section_favor_check(MAX_FAVOR_SID_BASE_CNT + 1, &favor) == 0,
		  "refused favorite stays absent");
	CHECK(section_favor_check(1, &favor) == 1, "incremental favorite is present");

	CHECK(merge_favor_inc(&favor) == 0, "explicit merge succeeds");
	CHECK(favor.sid_base_cnt == MAX_FAVOR_SID_BASE_CNT && favor.sid_inc_cnt == 0,
		  "explicit merge folds the incremental list into the baseline");
	CHECK(section_favor_check(1, &favor) == 1 && section_favor_check(MAX_FAVOR_SID_BASE_CNT, &favor) == 1,
		  "merged favorites remain present");
	CHECK(section_favor_slots_used(&favor) == MAX_FAVOR_SID_BASE_CNT, "merged count stays at the cap");

	// A removal frees a slot for a new favorite, and restoring the removed one is then refused
	CHECK(section_favor_set(2, &favor, 0) == SECTION_FAVOR_SET_CHANGED, "merged favorite removal is queued");
	CHECK(section_favor_check(2, &favor) == 0, "removed favorite is absent");
	CHECK(section_favor_slots_used(&favor) == MAX_FAVOR_SID_BASE_CNT - 1, "removal lowers the count");
	CHECK(section_favor_set(MAX_FAVOR_SID_BASE_CNT + 1, &favor, 1) == SECTION_FAVOR_SET_CHANGED,
		  "new favorite fills the freed slot");
	CHECK(section_favor_set(2, &favor, 1) == SECTION_FAVOR_SET_LIMITED,
		  "restoring the removed favorite is refused while at the cap");
	CHECK(section_favor_set(2, &favor, 0) == SECTION_FAVOR_SET_NO_CHANGE,
		  "unsetting an absent favorite is a no-op");
	CHECK(section_favor_set(MAX_FAVOR_SID_BASE_CNT + 1, &favor, 0) == SECTION_FAVOR_SET_UNDONE,
		  "removing the pending add undoes it");
	CHECK(section_favor_slots_used(&favor) == MAX_FAVOR_SID_BASE_CNT - 1,
		  "undoing the pending add restores the free slot");

	CHECK(section_favor_unload(&favor) == 0, "unload succeeds");
	CHECK(favor.sid_base_cnt == 0 && favor.sid_inc_cnt == 0, "unload clears both lists");

	printf("section_favor: %d of %d checks passed\n", check_count - failed_count, check_count);

	return (failed_count == 0 ? 0 : 1);
}
