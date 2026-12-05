/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * lru_cache
 *   - bounded (key -> value) map with the entries ordered by their last write: the head of the
 *     queue is the entry written longest ago and is the one reclaimed when the cache is full
 *   - indexed by hash_dict, whose items point straight at the queue nodes
 *   - reads never reorder, so the window means "the keys this process wrote most recently"
 *   - process-local by design: entries are never shared across processes, so a value that a
 *     process wrote itself stays visible to it even while the shared-memory copy is rebuilt
 *
 * Copyright (C) 2004-2026  Leaflet <leaflet@leafok.com>
 */

#ifndef _LRU_CACHE_H_
#define _LRU_CACHE_H_

#include "hash_dict.h"
#include "memory_pool.h"
#include <stdint.h>

enum lru_cache_constant_t
{
	LRU_CACHE_DEFAULT_CAPACITY = 100,
	LRU_CACHE_MAX_CAPACITY = 10000,
};

struct lru_cache_node_t
{
	struct lru_cache_node_t *p_prev;
	struct lru_cache_node_t *p_next;
	uint64_t key;
	int64_t value;
};
typedef struct lru_cache_node_t LRU_CACHE_NODE;

struct lru_cache_t
{
	HASH_DICT *p_dict;			   // key -> LRU_CACHE_NODE pointer
	MEMORY_POOL *p_node_pool;	   // one node per cached key, recycled from the queue head
	LRU_CACHE_NODE *p_head;		   // written longest ago, reclaimed first
	LRU_CACHE_NODE *p_tail;		   // written most recently
	unsigned int capacity;
	unsigned int count;
};
typedef struct lru_cache_t LRU_CACHE;

// Return NULL on invalid capacity or allocation failure
extern LRU_CACHE *lru_cache_create(unsigned int capacity);
extern void lru_cache_destroy(LRU_CACHE *p_cache);

// Insert a new entry at the queue tail, or update an existing key and move its node to the tail.
// The head node is reclaimed once the cache is full. Return 1 on update, 0 on insert, -1 on error
extern int lru_cache_set(LRU_CACHE *p_cache, uint64_t key, int64_t value);

// Return 1 on hit, 0 on miss, -1 on error. A hit does not touch the queue
extern int lru_cache_get(LRU_CACHE *p_cache, uint64_t key, int64_t *p_value);

// Return 1 if key deleted, 0 if key not exist, -1 on error
extern int lru_cache_del(LRU_CACHE *p_cache, uint64_t key);

// Number of cached entries; 0 for a NULL cache. This is a header definition rather than an exported
// function because it reads one field: `static inline` keeps a call that is not inlined resolvable,
// as a local copy in the including translation unit, so the link never depends on the optimization level
inline unsigned int lru_cache_count(const LRU_CACHE *p_cache)
{
	if (p_cache == NULL)
	{
		return 0;
	}

	return p_cache->count;
}

#endif //_LRU_CACHE_H_
