/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * hash_dict
 *   - hash-map based dict feature
 *
 * Copyright (C) 2004-2005, 2025-2026  Ling YE <leaflet@leafok.com>
 */

#ifndef _HASH_DICT_H_
#define _HASH_DICT_H_

#include "memory_pool.h"
#include <stdint.h>

enum hash_dict_constant_t
{
	HASH_DICT_BUCKET_SIZE = 65536,
	HASH_DICT_BUCKET_MAX_COUNT = 1024,
};

struct hash_item_t
{
	uint64_t key;
	int64_t value;
	struct hash_item_t *p_next;
};
typedef struct hash_item_t HASH_ITEM;

struct hash_dict_t
{
	HASH_ITEM **buckets[HASH_DICT_BUCKET_MAX_COUNT];
	unsigned int bucket_count;
	unsigned int prime_index;
	MEMORY_POOL *p_item_pool;
	unsigned int item_count;
	unsigned int flags;
};
typedef struct hash_dict_t HASH_DICT;

// A walk over every item of a dict, in no order of its own. The slots of a dict are placed when
// it is created and never moved, so a walk only goes bad on the item that is removed under it
struct hash_dict_iter_t
{
	HASH_DICT *p_dict;
	unsigned int bucket_index;
	unsigned int item_index;
	HASH_ITEM *p_item;
};
typedef struct hash_dict_iter_t HASH_DICT_ITER;

extern HASH_DICT *hash_dict_create(int item_count_limit);
extern HASH_DICT *hash_dict_create_ex(int item_count_limit, unsigned int flags);
extern void hash_dict_destroy(HASH_DICT *p_dict);

// Return 1 if existing key updated, 0 if new key added, -1 on error
extern int hash_dict_set(HASH_DICT *p_dict, uint64_t key, int64_t value);

// Return 1 if existing key updated, 0 if key not exist, -1 on error
extern int hash_dict_inc(HASH_DICT *p_dict, uint64_t key, int64_t value_inc);

// Return 1 if key found, 0 if key not exist, -1 on error
extern int hash_dict_get(HASH_DICT *p_dict, uint64_t key, int64_t *p_value);

// Return 1 if key deleted, 0 if key not exist, -1 on error
extern int hash_dict_del(HASH_DICT *p_dict, uint64_t key);

// The walk yields the item it stands on, which belongs to the dict and not to the caller
extern HASH_ITEM *hash_dict_iter_first(HASH_DICT *p_dict, HASH_DICT_ITER *p_iter);
extern HASH_ITEM *hash_dict_iter_next(HASH_DICT_ITER *p_iter);

static inline unsigned int hash_dict_item_count(HASH_DICT *p_dict)
{
	if (p_dict == NULL)
	{
		return 0;
	}
	return p_dict->item_count;
}

#endif //_HASH_DICT_H_
