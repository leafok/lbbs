/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * test_hash_dict
 *   - tester for hash dict
 *
 * Copyright (C) 2004-2005, 2025-2026  Ling YE <leaflet@leafok.com>
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "hash_dict.h"
#include "log.h"
#include <errno.h>
#include <inttypes.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

// Checking every node in the pool is O(chunk_count), which is far too costly per
// free; verify a few stored items at each phase boundary instead. The first occupied
// bucket is small, so walking its chain stays cheap while still covering more than a
// single node
static int check_item_node(HASH_DICT *p_dict)
{
	HASH_ITEM *p_item;
	int checked = 0;

	for (unsigned int i = 0; i < p_dict->bucket_count; i++)
	{
		for (unsigned int j = 0; j < HASH_DICT_BUCKET_SIZE; j++)
		{
			for (p_item = p_dict->buckets[i][j]; p_item != NULL; p_item = p_item->p_next)
			{
				if (memory_pool_check_node(p_dict->p_item_pool, p_item) != 0)
				{
					printf("memory_pool_check_node(item) error\n");
					return -1;
				}

				if (++checked >= 4)
				{
					return 0;
				}
			}
		}
	}

	return 0;
}

// The pids the shutdown escalation walks are not all in one bucket, so the walk has to carry
// across the bucket border too. A limit above the first prime buys a dict of two buckets
enum
{
	ITER_ONE_BUCKET_LIMIT = 1000,
	ITER_TWO_BUCKET_LIMIT = 60000,
	ITER_ITEM_COUNT = 3000,
	ITER_CHAIN_LENGTH = 6,
	ITER_SLOT_KEY = 100,
};

static int iter_walk_count(HASH_DICT *p_dict)
{
	HASH_DICT_ITER iter;
	HASH_ITEM *p_item;
	int walked = 0;

	for (p_item = hash_dict_iter_first(p_dict, &iter); p_item != NULL; p_item = hash_dict_iter_next(&iter))
	{
		walked++;
	}

	return walked;
}

// A walk over every item of the dict, checking each item against the dict itself as it goes
static int iter_walk_check(HASH_DICT *p_dict, unsigned char *p_seen, unsigned int seen_count)
{
	HASH_DICT_ITER iter;
	HASH_ITEM *p_item;
	int64_t value;
	unsigned int in_bucket = 0;
	unsigned int in_other_bucket = 0;
	unsigned int walked = 0;

	for (p_item = hash_dict_iter_first(p_dict, &iter); p_item != NULL; p_item = hash_dict_iter_next(&iter))
	{
		if (hash_dict_get(p_dict, p_item->key, &value) != 1 || value != (int64_t)p_item->value)
		{
			printf("walked item(%" PRIu64 ") is not what hash_dict_get() says\n", p_item->key);
			return -1;
		}

		if (value < 0 || (unsigned int)value >= seen_count)
		{
			printf("walked item(%" PRIu64 ") value=%" PRId64 " out of range\n", p_item->key, value);
			return -1;
		}

		if (++p_seen[(unsigned int)value] > 1)
		{
			printf("walked item value=%" PRId64 " more than once\n", value);
			return -1;
		}

		if (p_item->key % ((uint64_t)HASH_DICT_BUCKET_SIZE * p_dict->bucket_count) < (uint64_t)HASH_DICT_BUCKET_SIZE)
		{
			in_bucket++;
		}
		else
		{
			in_other_bucket++;
		}

		walked++;
	}

	if (walked != (int)hash_dict_item_count(p_dict))
	{
		printf("walk yields %d items, hash_dict_item_count()=%u\n", walked, hash_dict_item_count(p_dict));
		return -1;
	}
	if (in_bucket == 0 || in_other_bucket == 0)
	{
		printf("walk stayed in one bucket (%u, %u)\n", in_bucket, in_other_bucket);
		return -1;
	}

	return (int)walked;
}

// The walk is the way to reach items a dict was never queried by key again, so it has to yield
// every one of them, once, wherever it sits
static int test_hash_dict_iter(void)
{
	HASH_DICT_ITER iter;
	HASH_DICT_ITER blank_iter;
	HASH_DICT *p_dict;
	HASH_ITEM *p_item;
	unsigned char seen[ITER_ITEM_COUNT];
	uint64_t chain_key[ITER_CHAIN_LENGTH];
	uint64_t key;
	int walked;
	int ret = 0;
	unsigned int i;

	blank_iter.p_dict = NULL;
	blank_iter.bucket_index = 0;
	blank_iter.item_index = 0;
	blank_iter.p_item = NULL;

	if (hash_dict_iter_first(NULL, &iter) != NULL)
	{
		printf("hash_dict_iter_first(NULL) returned an item\n");
		ret = -1;
	}
	if (hash_dict_iter_next(&blank_iter) != NULL)
	{
		printf("hash_dict_iter_next() on an iterator that never walked returned an item\n");
		ret = -1;
	}

	p_dict = hash_dict_create(ITER_ONE_BUCKET_LIMIT);
	if (p_dict == NULL)
	{
		printf("hash_dict_create() error\n");
		return -2;
	}

	if (hash_dict_iter_first(p_dict, &iter) != NULL)
	{
		printf("hash_dict_iter_first() on an empty dict returned an item\n");
		ret = -1;
	}
	if (iter_walk_count(p_dict) != 0)
	{
		printf("a walk over an empty dict yielded items\n");
		ret = -1;
	}

	// Items of a dict are prepended to their slot, so keys of the same item index all share one
	// chain and a walk has to follow it to the end
	for (i = 0; i < ITER_CHAIN_LENGTH; i++)
	{
		chain_key[i] = (uint64_t)ITER_SLOT_KEY + (uint64_t)i * (uint64_t)HASH_DICT_BUCKET_SIZE;
		if (hash_dict_set(p_dict, chain_key[i], (int64_t)i) != 0)
		{
			printf("hash_dict_set(%" PRIu64 ") error\n", chain_key[i]);
			ret = -1;
		}
	}

	p_item = hash_dict_iter_first(p_dict, &iter);
	if (p_item == NULL || p_item->key != chain_key[ITER_CHAIN_LENGTH - 1])
	{
		printf("hash_dict_iter_first() on a chain of %d items error\n", ITER_CHAIN_LENGTH);
		ret = -1;
	}
	walked = iter_walk_count(p_dict);
	if (walked != ITER_CHAIN_LENGTH)
	{
		printf("a walk over a chain of %d items yielded %d\n", ITER_CHAIN_LENGTH, walked);
		ret = -1;
	}

	// The head of the chain is where the walk stands, so the item deleted is one it has not
	// reached yet: the walk skips it and carries on with what is left
	if (hash_dict_del(p_dict, chain_key[2]) != 1)
	{
		printf("hash_dict_del(%" PRIu64 ") error\n", chain_key[2]);
		ret = -1;
	}
	walked = iter_walk_count(p_dict);
	if (walked != ITER_CHAIN_LENGTH - 1)
	{
		printf("a walk after an item was removed yielded %d\n", walked);
		ret = -1;
	}

	// Starting over after the dict changed walks the dict as it is now
	if (hash_dict_set(p_dict, (uint64_t)(ITER_SLOT_KEY + 1), (int64_t)ITER_CHAIN_LENGTH) != 0)
	{
		printf("hash_dict_set() error\n");
		ret = -1;
	}
	walked = iter_walk_count(p_dict);
	if (walked != ITER_CHAIN_LENGTH)
	{
		printf("a fresh walk after an item was added yielded %d\n", walked);
		ret = -1;
	}

	hash_dict_destroy(p_dict);

	p_dict = hash_dict_create(ITER_TWO_BUCKET_LIMIT);
	if (p_dict == NULL)
	{
		printf("hash_dict_create() error\n");
		return -3;
	}
	if (p_dict->bucket_count < 2)
	{
		printf("hash_dict_create(%d) gave %u buckets\n", ITER_TWO_BUCKET_LIMIT, p_dict->bucket_count);
		hash_dict_destroy(p_dict);
		return -3;
	}

	for (i = 0; i < ITER_ITEM_COUNT; i++)
	{
		key = (uint64_t)(i * 37 + 13);
		if (hash_dict_set(p_dict, key, (int64_t)i) != 0)
		{
			printf("hash_dict_set(%" PRIu64 ") error\n", key);
			ret = -1;
			break;
		}
	}

	memset(seen, 0, sizeof(seen));
	if (iter_walk_check(p_dict, seen, (unsigned int)ITER_ITEM_COUNT) != ITER_ITEM_COUNT)
	{
		ret = -1;
	}
	for (i = 0; i < ITER_ITEM_COUNT; i++)
	{
		if (seen[i] != 1)
		{
			printf("item of key(%u) never walked\n", i * 37 + 13);
			ret = -1;
			break;
		}
	}

	// Half of the dict gone under a walk that has not started yet is still the whole of what the
	// walk then finds
	for (i = 0; i < ITER_ITEM_COUNT / 2; i++)
	{
		key = i * 37 + 13;
		if (hash_dict_del(p_dict, key) != 1)
		{
			printf("hash_dict_del(%" PRIu64 ") error\n", key);
			ret = -1;
			break;
		}
	}
	memset(seen, 0, sizeof(seen));
	if (iter_walk_check(p_dict, seen, (unsigned int)ITER_ITEM_COUNT) != ITER_ITEM_COUNT / 2)
	{
		ret = -1;
	}

	hash_dict_destroy(p_dict);

	return ret;
}

// A child is registered under its pid and its address is accounted under a per-IP key, so the
// shutdown path lowers that count with set() on a key it just read and removes the key once the
// last child of that address is gone. Both halves have to hold: an update reported as a new key
// would read as a failed registration, and an update that took another node would keep the pool
// growing with the number of connections instead of the number of addresses
static int test_hash_dict_update(void)
{
	HASH_DICT *p_dict;
	int64_t value;
	uint64_t key;
	int ret = 0;

	p_dict = hash_dict_create(ITER_ONE_BUCKET_LIMIT);
	if (p_dict == NULL)
	{
		printf("hash_dict_create() error\n");
		return -1;
	}

	key = 7;
	if (hash_dict_set(p_dict, key, 3) != 0)
	{
		printf("hash_dict_set(%" PRIu64 ") of a new key error\n", key);
		ret = -1;
	}

	if (hash_dict_set(p_dict, key, 4) != 1 || hash_dict_set(p_dict, key, 1) != 1)
	{
		printf("hash_dict_set(%" PRIu64 ") of an existing key error\n", key);
		ret = -1;
	}

	if (hash_dict_get(p_dict, key, &value) != 1 || value != 1)
	{
		printf("hash_dict_get(%" PRIu64 ") after an update value=%" PRId64 " error\n", key, value);
		ret = -1;
	}

	// Three sets of one key are still one item of the dict and one node of the pool
	if (hash_dict_item_count(p_dict) != 1 || p_dict->p_item_pool->node_count_allocated != 1)
	{
		printf("updating a key left items=%u, nodes=%d\n", hash_dict_item_count(p_dict),
			   p_dict->p_item_pool->node_count_allocated);
		ret = -1;
	}

	if (hash_dict_del(p_dict, key) != 1)
	{
		printf("hash_dict_del(%" PRIu64 ") error\n", key);
		ret = -1;
	}

	// The count reaching zero is the point where the address stops being accounted for at all
	if (hash_dict_item_count(p_dict) != 0 || p_dict->p_item_pool->node_count_allocated != 0)
	{
		printf("deleting the last count left items=%u, nodes=%d\n", hash_dict_item_count(p_dict),
			   p_dict->p_item_pool->node_count_allocated);
		ret = -1;
	}

	// A miss writes nothing to the caller's variable, which is why the shutdown path seeds it
	value = -1;
	if (hash_dict_get(p_dict, key, &value) != 0 || value != -1)
	{
		printf("hash_dict_get(%" PRIu64 ") of a removed key value=%" PRId64 " error\n", key, value);
		ret = -1;
	}

	hash_dict_destroy(p_dict);

	return ret;
}

int main(int argc, char *argv[])
{
	HASH_DICT *p_dict;
	uint64_t key;
	int64_t value;
	unsigned int i;
	int ret;
	const int dict_item_count = 10000 * 10000;

	if (log_begin("~test_hash_dict.log", "~test_hash_dict_error.log") < 0)
	{
		printf("Open log error\n");
		return -1;
	}

	log_common_redir(STDOUT_FILENO);
	log_error_redir(STDERR_FILENO);

	p_dict = hash_dict_create(dict_item_count);
	if (p_dict == NULL)
	{
		printf("hash_dict_create() error\n");
		return -2;
	}

	for (i = 0; i < dict_item_count; i++)
	{
		key = i * 37 + 13;
		ret = hash_dict_get(p_dict, key, &value);
		if (ret != 0)
		{
			printf("hash_dict_get(%" PRIu64 ") ret=%d error\n", key, ret);
			break;
		}
	}

	for (i = 0; i < dict_item_count; i++)
	{
		key = i * 37 + 13;
		if (i % 2 == 1)
		{
			if (hash_dict_inc(p_dict, key, i * 3 + 7) != 0)
			{
				printf("hash_dict_inc(%" PRIu64 ") error\n", key);
				break;
			}
		}

		if (hash_dict_set(p_dict, key, i * 3 + 7) != 0)
		{
			printf("hash_dict_set(%" PRIu64 ") error\n", key);
			break;
		}
	}

	if (check_item_node(p_dict) != 0)
	{
		return -3;
	}

	ret = (int)hash_dict_item_count(p_dict);
	if (ret != dict_item_count)
	{
		printf("hash_dict_item_count()=%d error\n", ret);
	}

	for (i = 0; i < dict_item_count; i++)
	{
		key = i * 37 + 13;
		ret = hash_dict_get(p_dict, key, &value);
		if (ret != 1)
		{
			printf("hash_dict_get(%" PRIu64 ") ret=%d error\n", key, ret);
			break;
		}
		if (value != i * 3 + 7)
		{
			printf("hash_dict_get(%" PRIu64 ") value=%" PRId64 " error\n", key, value);
			break;
		}
	}

	for (i = 0; i < dict_item_count; i++)
	{
		key = i * 37 + 13;
		if (hash_dict_inc(p_dict, key, i * 5 + 17) != 1)
		{
			printf("hash_dict_inc(%" PRIu64 ") error\n", key);
			break;
		}
	}

	for (i = 0; i < dict_item_count; i++)
	{
		key = i * 37 + 13;
		ret = hash_dict_get(p_dict, key, &value);
		if (ret != 1)
		{
			printf("hash_dict_get(%" PRIu64 ") ret=%d error\n", key, ret);
			break;
		}
		if (value != i * 3 + 7 + i * 5 + 17)
		{
			printf("hash_dict_get(%" PRIu64 ") value=%" PRId64 " error\n", key, value);
			break;
		}
	}

	ret = (int)hash_dict_item_count(p_dict);
	if (ret != dict_item_count)
	{
		printf("hash_dict_item_count()=%d error\n", ret);
	}

	for (i = 0; i < dict_item_count; i++)
	{
		key = i * 37 + 13;
		if (hash_dict_del(p_dict, key) != 1)
		{
			printf("hash_dict_del(%" PRIu64 ") error\n", key);
			break;
		}

		if (i == (unsigned int)(dict_item_count / 2) && check_item_node(p_dict) != 0)
		{
			return -3;
		}
	}

	ret = (int)hash_dict_item_count(p_dict);
	if (ret != 0)
	{
		printf("hash_dict_item_count()=%d error\n", ret);
	}

	for (i = 0; i < dict_item_count; i++)
	{
		key = i * 37 + 13;
		ret = hash_dict_get(p_dict, key, &value);
		if (ret != 0)
		{
			printf("hash_dict_get(%" PRIu64 ") ret=%d error\n", key, ret);
			break;
		}
	}

	for (i = 0; i < dict_item_count; i++)
	{
		key = i * 37 + 13;
		if (hash_dict_del(p_dict, key) != 0)
		{
			printf("hash_dict_del(%" PRIu64 ") error\n", key);
			break;
		}
	}

	hash_dict_destroy(p_dict);

	if (test_hash_dict_iter() != 0)
	{
		return -4;
	}

	if (test_hash_dict_update() != 0)
	{
		return -5;
	}

	log_end();

	unlink("~test_hash_dict.log");
	unlink("~test_hash_dict_error.log");
	return 0;
}
