/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * test_lru_cache
 *   - tester for the bounded write-ordered cache window
 *
 * Copyright (C) 2004-2005, 2025-2026  Ling YE <leaflet@leafok.com>
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "lru_cache.h"
#include "log.h"
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

static int check_count = 0;
static int failed_count = 0;

static void check_int(long long actual, long long expected, const char *what)
{
	check_count++;
	if (actual != expected)
	{
		printf("FAIL: %s: %lld != %lld\n", what, actual, expected);
		failed_count++;
	}
}

static void check_true(int ok, const char *what)
{
	check_count++;
	if (!ok)
	{
		printf("FAIL: %s\n", what);
		failed_count++;
	}
}

// the queue ends are read through these so that a broken implementation reports a failed check
// instead of dereferencing a NULL head or tail
static long long head_key(LRU_CACHE *p_cache)
{
	return (p_cache->p_head == NULL) ? -1 : (long long) p_cache->p_head->key;
}

static long long tail_key(LRU_CACHE *p_cache)
{
	return (p_cache->p_tail == NULL) ? -1 : (long long) p_cache->p_tail->key;
}

static long long head_value(LRU_CACHE *p_cache)
{
	return (p_cache->p_head == NULL) ? -1 : p_cache->p_head->value;
}

enum
{
	CAP_SMALL = 4,
	CAP_ONE_CHUNK = 1000,
};

static int has_key(LRU_CACHE *p_cache, uint64_t key)
{
	int64_t value = -1;

	return (lru_cache_get(p_cache, key, &value) == 1);
}

// create() refuses a zero or oversized capacity and hands back an empty cache
static void test_create(void)
{
	LRU_CACHE *p_cache;
	int64_t value = -1;

	printf("Testing #1 ...\n");

	p_cache = lru_cache_create(0);
	check_true(p_cache == NULL, "capacity 0 is refused");

	p_cache = lru_cache_create(LRU_CACHE_MAX_CAPACITY + 1);
	check_true(p_cache == NULL, "capacity above the maximum is refused");

	p_cache = lru_cache_create(CAP_SMALL);
	check_true(p_cache != NULL, "a normal capacity is accepted");
	check_int(lru_cache_count(p_cache), 0, "a new cache is empty");
	check_true(p_cache->p_head == NULL, "an empty cache has no queue head");
	check_true(p_cache->p_tail == NULL, "an empty cache has no queue tail");

	// the accessors must stay harmless on an empty cache
	check_int(lru_cache_get(p_cache, 1, &value), 0, "get on an empty cache misses");
	check_int(lru_cache_del(p_cache, 1), 0, "del on an empty cache reports no key");

	check_int(lru_cache_get(NULL, 1, &value), -1, "get on a NULL cache fails");
	check_int(lru_cache_get(p_cache, 1, NULL), -1, "get with a NULL value pointer fails");
	check_int(lru_cache_set(NULL, 1, 1), -1, "set on a NULL cache fails");
	check_int(lru_cache_del(NULL, 1), -1, "del on a NULL cache fails");
	check_int(lru_cache_count(NULL), 0, "count of a NULL cache is 0");

	lru_cache_destroy(p_cache);
	// destroy of NULL must stay safe, as hash_dict_destroy does
	lru_cache_destroy(NULL);

	printf("Completed testing #1\n");
}

// set reports insert versus update, and a stored zero must stay distinguishable from a miss
static void test_set_get(void)
{
	LRU_CACHE *p_cache;
	int64_t value = 0;

	printf("Testing #2 ...\n");

	p_cache = lru_cache_create(CAP_SMALL);
	check_true(p_cache != NULL, "cache created");
	if (p_cache == NULL)
	{
		return;
	}

	check_int(lru_cache_set(p_cache, 101, 1), 0, "the first set of a key is an insert");
	check_int(lru_cache_set(p_cache, 101, 0), 1, "the second set of a key is an update");
	check_int(lru_cache_count(p_cache), 1, "an update does not grow the cache");
	check_int(lru_cache_get(p_cache, 101, &value), 1, "the key is found");
	check_int(value, 0, "the updated value is returned");
	check_int(lru_cache_get(p_cache, 999, &value), 0, "an unknown key misses");

	// a single node must back a key, however often it is rewritten
	check_true(p_cache->p_head == p_cache->p_tail, "one key occupies one queue node");
	check_int(head_value(p_cache), 0, "the node holds the latest value");

	check_int(lru_cache_set(p_cache, 102, 0), 0, "a second key is inserted");
	check_int(lru_cache_get(p_cache, 102, &value), 1, "the second key is found");
	check_int(value, 0, "a zero value is distinguishable from a miss");
	check_int(lru_cache_count(p_cache), 2, "two entries are cached");
	check_true(p_cache->p_head != p_cache->p_tail, "two keys are two queue nodes");

	lru_cache_destroy(p_cache);
	printf("Completed testing #2\n");
}

// the queue is ordered by write: a re-write moves to the tail, a read moves nothing, the head leaves
static void test_eviction_order(void)
{
	LRU_CACHE *p_cache;
	int64_t value = -1;
	int i;

	printf("Testing #3 ...\n");

	p_cache = lru_cache_create(CAP_SMALL);
	check_true(p_cache != NULL, "cache created");
	if (p_cache == NULL)
	{
		return;
	}

	for (i = 0; i < CAP_SMALL; i++)
	{
		check_int(lru_cache_set(p_cache, (uint64_t)(200 + i), i), 0, "filling the cache inserts");
	}
	check_int(lru_cache_count(p_cache), CAP_SMALL, "the cache is full");
	check_int(head_key(p_cache), 200, "the first written key is the queue head");
	check_int(tail_key(p_cache), 203, "the last written key is the queue tail");

	// reading every key must change nothing about the order
	for (i = 0; i < CAP_SMALL; i++)
	{
		check_int(lru_cache_get(p_cache, (uint64_t)(200 + i), &value), 1, "a cached key is found");
		check_int(value, i, "the stored value is returned");
	}
	check_int(head_key(p_cache), 200, "reads left the queue head alone");
	check_int(tail_key(p_cache), 203, "reads left the queue tail alone");

	// a write to an existing key moves its node to the tail
	check_int(lru_cache_set(p_cache, 200, 42), 1, "re-writing an existing key is an update");
	check_int(tail_key(p_cache), 200, "the re-written key moved to the tail");
	check_int(head_key(p_cache), 201, "the next oldest became the head");
	check_int(lru_cache_get(p_cache, 200, &value), 1, "the re-written key is still cached");
	check_int(value, 42, "the re-written value is current");
	check_int(lru_cache_count(p_cache), CAP_SMALL, "an update keeps the count");

	// the window is bounded, so the next insert must reclaim the head node
	check_int(lru_cache_set(p_cache, 210, 9), 0, "an insert over the capacity succeeds");
	check_int(lru_cache_count(p_cache), CAP_SMALL, "the capacity bound holds after an eviction");
	check_true(!has_key(p_cache, 201), "the head entry was reclaimed");
	check_true(has_key(p_cache, 200), "the re-written entry survived its move to the tail");
	check_true(has_key(p_cache, 202), "the entry behind the head survived");
	check_true(has_key(p_cache, 203), "the entry before the tail survived");
	check_true(has_key(p_cache, 210), "the new entry is cached");
	check_int(head_key(p_cache), 202, "the queue head advanced past the reclaimed node");
	check_int(tail_key(p_cache), 210, "the queue tail is the new entry");

	// the queue must be a well-formed doubly linked list, and its walk must visit exactly the
	// cached keys in write order
	{
		LRU_CACHE_NODE *p_node;
		LRU_CACHE_NODE *p_prev = NULL;
		int walked = 0;
		int linked = 1;

		for (p_node = p_cache->p_head; p_node != NULL; p_node = p_node->p_next)
		{
			if (p_node->p_prev != p_prev)
			{
				linked = 0;
				break;
			}
			p_prev = p_node;
			walked++;
		}
		check_true(linked, "every node points back at its predecessor");
		check_true(p_prev == p_cache->p_tail, "the walk ends on the queue tail");
		check_int(walked, (long long) lru_cache_count(p_cache), "the queue length matches the count");
	}

	lru_cache_destroy(p_cache);
	printf("Completed testing #3\n");
}

// a deleted node goes back to the pool, and the next write recycles it instead of evicting a live one
static void test_delete_and_reuse(void)
{
	LRU_CACHE *p_cache;
	int64_t value = -1;
	int free_before = 0;
	int i;

	printf("Testing #4 ...\n");

	p_cache = lru_cache_create(CAP_SMALL);
	check_true(p_cache != NULL, "cache created");
	if (p_cache == NULL)
	{
		return;
	}

	check_int(lru_cache_set(p_cache, 300, 5), 0, "key inserted");
	check_int(lru_cache_del(p_cache, 300), 1, "key deleted");
	check_int(lru_cache_get(p_cache, 300, &value), 0, "the deleted key misses");
	check_int(lru_cache_count(p_cache), 0, "the cache is empty again");
	check_true(p_cache->p_head == NULL, "the queue head is cleared");
	check_true(p_cache->p_tail == NULL, "the queue tail is cleared");
	check_int(lru_cache_del(p_cache, 300), 0, "deleting a missing key reports no key");

	// the pool must hold exactly the live entries: a node that is not returned keeps growing this
	// counter even after the cache is empty again
	check_int(p_cache->p_node_pool->node_count_allocated, (int) lru_cache_count(p_cache), "the pool holds only the live nodes");
	free_before = p_cache->p_node_pool->node_count_allocated;

	check_int(lru_cache_set(p_cache, 300, 6), 0, "the key re-inserts as new");
	check_int(lru_cache_get(p_cache, 300, &value), 1, "the re-inserted key is found");
	check_int(value, 6, "the re-inserted value is current");
	check_int(p_cache->p_node_pool->node_count_allocated, free_before + 1, "the re-insert carved exactly one node");

	// with room left after a delete, the next write must evict nobody: drop an interior node so the
	// head stays, which is what a capacity-based reclaim would otherwise take
	for (i = 0; i < CAP_SMALL; i++)
	{
		check_int(lru_cache_set(p_cache, (uint64_t)(400 + i), i), 0, "cache filled again");
	}
	check_int(lru_cache_del(p_cache, 401), 1, "an interior key is deleted");
	check_int(lru_cache_count(p_cache), CAP_SMALL - 1, "one slot is free");
	check_int(lru_cache_set(p_cache, 410, 1), 0, "a write into the free slot succeeds");
	check_int(lru_cache_count(p_cache), CAP_SMALL, "the cache is full again");
	check_true(has_key(p_cache, 400), "the head entry was not dropped to make room");
	check_true(!has_key(p_cache, 401), "the deleted entry stays gone");
	check_true(has_key(p_cache, 402), "the entry after the hole survived");
	check_true(has_key(p_cache, 403), "the newest previous entry survived");
	check_int(p_cache->p_node_pool->node_count_allocated, (int) lru_cache_count(p_cache), "the queue never holds more nodes than entries");

	lru_cache_destroy(p_cache);
	printf("Completed testing #4\n");
}

// every node of a larger cache is reachable, and churn never exceeds the bound
static void test_capacity(void)
{
	LRU_CACHE *p_cache;
	int64_t value = -1;
	int i;

	printf("Testing #5 ...\n");

	p_cache = lru_cache_create(CAP_ONE_CHUNK);
	check_true(p_cache != NULL, "cache created");
	if (p_cache == NULL)
	{
		return;
	}

	for (i = 0; i < CAP_ONE_CHUNK; i++)
	{
		if (lru_cache_set(p_cache, (uint64_t)(1000 + i), i) != 0)
		{
			check_true(0, "filling up to the capacity failed");
			break;
		}
	}
	check_int(lru_cache_count(p_cache), CAP_ONE_CHUNK, "the cache is exactly full");

	for (i = 0; i < CAP_ONE_CHUNK; i++)
	{
		if (lru_cache_get(p_cache, (uint64_t)(1000 + i), &value) != 1 || value != i)
		{
			check_true(0, "a stored entry could not be read back");
			break;
		}
	}
	check_true(1, "every entry of a full cache reads back");

	// the walk over the queue must visit exactly the cached keys, in write order
	{
		LRU_CACHE_NODE *p_node;
		int walked = 0;

		for (p_node = p_cache->p_head; p_node != NULL; p_node = p_node->p_next)
		{
			walked++;
		}
		check_int(walked, (long long) lru_cache_count(p_cache), "the queue length matches the count");
		check_int(head_key(p_cache), 1000, "the queue starts with the oldest write");
		check_int(tail_key(p_cache), 1999, "the queue ends with the newest write");
	}

	check_int(lru_cache_set(p_cache, 5000, 1), 0, "an insert at capacity succeeds");
	check_int(lru_cache_count(p_cache), CAP_ONE_CHUNK, "the count stays at the capacity");
	check_true(has_key(p_cache, 5000), "the new entry is cached");
	check_true(!has_key(p_cache, 1000), "the oldest entry was reclaimed");

	lru_cache_destroy(p_cache);

	// churn through both the insert and delete paths without ever exceeding the bound
	p_cache = lru_cache_create(CAP_SMALL);
	check_true(p_cache != NULL, "cache recreated for churn");
	if (p_cache == NULL)
	{
		return;
	}
	for (i = 0; i < 10 * CAP_SMALL; i++)
	{
		if (lru_cache_set(p_cache, (uint64_t)(600 + (i % (CAP_SMALL + 2))), i) < 0)
		{
			check_true(0, "churn set failed");
			break;
		}
		if (i % 3 == 0 && lru_cache_del(p_cache, (uint64_t)(600 + (i % (CAP_SMALL + 2)))) < 0)
		{
			check_true(0, "churn del failed");
			break;
		}
		if (lru_cache_count(p_cache) > CAP_SMALL)
		{
			check_true(0, "the capacity bound broke during churn");
			break;
		}
	}
	check_true(lru_cache_count(p_cache) <= CAP_SMALL, "the capacity bound holds through churn");
	check_int(p_cache->p_node_pool->node_count_allocated, (int) lru_cache_count(p_cache), "churn recycled every released node");
	lru_cache_destroy(p_cache);

	printf("Completed testing #5\n");
}

// a capacity that is not a whole number of pool chunks must still be reachable in full, which is
// what pins the chunk-count rounding in lru_cache_create()
static void test_odd_capacity(void)
{
	LRU_CACHE *p_cache;
	int64_t value = -1;
	int i;
	const int capacity = 1024;

	printf("Testing #6 ...\n");

	p_cache = lru_cache_create((unsigned int)capacity);
	check_true(p_cache != NULL, "an odd capacity is accepted");
	if (p_cache == NULL)
	{
		return;
	}

	for (i = 0; i < capacity; i++)
	{
		if (lru_cache_set(p_cache, (uint64_t)(10000 + i), i) != 0)
		{
			printf("FAIL: filling to capacity stopped at %d\n", i);
			failed_count++;
			break;
		}
	}
	check_int(lru_cache_count(p_cache), capacity, "every entry up to the capacity is stored");
	check_int(p_cache->p_node_pool->node_count_allocated, capacity, "the pool holds exactly the live nodes");

	for (i = 0; i < capacity; i++)
	{
		if (lru_cache_get(p_cache, (uint64_t)(10000 + i), &value) != 1 || value != i)
		{
			check_true(0, "an entry beyond the first chunk could not be read back");
			break;
		}
	}
	check_true(1, "entries beyond the first chunk read back");

	// past the capacity the head must make room instead of asking the pool for a node
	check_int(lru_cache_set(p_cache, 20000, 7), 0, "an insert beyond the capacity succeeds");
	check_int(p_cache->p_node_pool->node_count_allocated, capacity, "the head node was recycled, not a new one carved");
	check_true(!has_key(p_cache, 10000), "the oldest write was reclaimed");
	check_true(has_key(p_cache, 20000), "the new entry is cached");

	lru_cache_destroy(p_cache);
	printf("Completed testing #6\n");
}

int main(int argc, char *argv[])
{
	(void)argc;
	(void)argv;

	if (log_begin("~test_lru_cache.log", "~test_lru_cache_error.log") < 0)
	{
		printf("log_begin() failed\n");
		return -1;
	}

	log_common_redir(STDOUT_FILENO);
	log_error_redir(STDERR_FILENO);

	test_create();
	test_set_get();
	test_eviction_order();
	test_delete_and_reuse();
	test_capacity();
	test_odd_capacity();

	printf("lru_cache: %d of %d checks passed\n", check_count - failed_count, check_count);

	log_end();

	unlink("~test_lru_cache.log");
	unlink("~test_lru_cache_error.log");

	return (failed_count == 0 ? 0 : 1);
}
