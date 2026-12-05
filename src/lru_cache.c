/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * lru_cache
 *   - bounded (key -> value) map ordered by the time of the last write
 *   - the queue is a doubly linked list of nodes drawn from a memory pool, and hash_dict points
 *     at those nodes, so an update moves a node without touching the index of any other key
 *
 * Copyright (C) 2004-2026  Leaflet <leaflet@leafok.com>
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "lru_cache.h"

#include "log.h"

#include <inttypes.h>
#include <stdlib.h>

enum
{
	// mirrors MP_NODE_COUNT_PER_CHUNK in hash_dict.c, which keeps that constant to itself
	NODE_COUNT_PER_CHUNK = 1000,
};

static void lru_cache_unlink(LRU_CACHE *p_cache, LRU_CACHE_NODE *p_node)
{
	if (p_node->p_prev != NULL)
	{
		p_node->p_prev->p_next = p_node->p_next;
	}
	else
	{
		p_cache->p_head = p_node->p_next;
	}

	if (p_node->p_next != NULL)
	{
		p_node->p_next->p_prev = p_node->p_prev;
	}
	else
	{
		p_cache->p_tail = p_node->p_prev;
	}

	p_node->p_prev = NULL;
	p_node->p_next = NULL;
}

static void lru_cache_link_tail(LRU_CACHE *p_cache, LRU_CACHE_NODE *p_node)
{
	p_node->p_prev = p_cache->p_tail;
	p_node->p_next = NULL;

	if (p_cache->p_tail != NULL)
	{
		p_cache->p_tail->p_next = p_node;
	}
	else
	{
		p_cache->p_head = p_node;
	}

	p_cache->p_tail = p_node;
}

// Take a node out of both the queue and the index, and return it to the pool
static int lru_cache_drop_node(LRU_CACHE *p_cache, LRU_CACHE_NODE *p_node)
{
	if (hash_dict_del(p_cache->p_dict, p_node->key) != 1)
	{
		log_error("hash_dict_del(%" PRIu64 ") error", p_node->key);
		return -1;
	}

	lru_cache_unlink(p_cache, p_node);
	memory_pool_free(p_cache->p_node_pool, p_node);

	if (p_cache->count > 0)
	{
		p_cache->count--;
	}

	return 0;
}

LRU_CACHE *lru_cache_create(unsigned int capacity)
{
	LRU_CACHE *p_cache;

	if (capacity == 0 || capacity > LRU_CACHE_MAX_CAPACITY)
	{
		log_error("Invalid capacity(%u), valid range [1, %d]", capacity, LRU_CACHE_MAX_CAPACITY);
		return NULL;
	}

	p_cache = (LRU_CACHE *)malloc(sizeof(LRU_CACHE));
	if (p_cache == NULL)
	{
		log_error("malloc(LRU_CACHE) error");
		return NULL;
	}

	// the index holds one item per key, so both bounds are the capacity itself
	p_cache->p_dict = hash_dict_create((int)capacity);
	if (p_cache->p_dict == NULL)
	{
		log_error("hash_dict_create(%u) error", capacity);
		free(p_cache);
		return NULL;
	}

	p_cache->p_node_pool = memory_pool_init(sizeof(LRU_CACHE_NODE), NODE_COUNT_PER_CHUNK,
											((int)capacity + NODE_COUNT_PER_CHUNK - 1) / NODE_COUNT_PER_CHUNK);
	if (p_cache->p_node_pool == NULL)
	{
		log_error("memory_pool_init(LRU_CACHE_NODE, %u) error", capacity);
		hash_dict_destroy(p_cache->p_dict);
		free(p_cache);
		return NULL;
	}

	p_cache->p_head = NULL;
	p_cache->p_tail = NULL;
	p_cache->capacity = capacity;
	p_cache->count = 0;

	return p_cache;
}

void lru_cache_destroy(LRU_CACHE *p_cache)
{
	LRU_CACHE_NODE *p_node;
	LRU_CACHE_NODE *p_next;

	if (p_cache == NULL)
	{
		return;
	}

	// the pool complains about in-use nodes on cleanup, and a session ends with a populated cache,
	// so every node is handed back before the pools are released
	for (p_node = p_cache->p_head; p_node != NULL; p_node = p_next)
	{
		p_next = p_node->p_next;
		memory_pool_free(p_cache->p_node_pool, p_node);
	}

	p_cache->p_head = NULL;
	p_cache->p_tail = NULL;
	p_cache->count = 0;

	if (p_cache->p_dict != NULL)
	{
		hash_dict_destroy(p_cache->p_dict);
		p_cache->p_dict = NULL;
	}

	if (p_cache->p_node_pool != NULL)
	{
		memory_pool_cleanup(p_cache->p_node_pool);
		p_cache->p_node_pool = NULL;
	}

	free(p_cache);
}

int lru_cache_set(LRU_CACHE *p_cache, uint64_t key, int64_t value)
{
	LRU_CACHE_NODE *p_node;
	int64_t pointer = 0;
	int ret;

	if (p_cache == NULL)
	{
		log_error("NULL pointer error");
		return -1;
	}

	ret = hash_dict_get(p_cache->p_dict, key, &pointer);
	if (ret < 0)
	{
		log_error("hash_dict_get(%" PRIu64 ") error", key);
		return -1;
	}

	if (ret == 1)
	{
		p_node = (LRU_CACHE_NODE *)(uintptr_t)pointer;

		p_node->value = value;

		// a write is what defines the order, so the node moves to the tail regardless of where it was
		if (p_cache->p_tail != p_node)
		{
			lru_cache_unlink(p_cache, p_node);
			lru_cache_link_tail(p_cache, p_node);
		}

		return 1; // existing key updated and moved to the tail
	}

	if (p_cache->count >= p_cache->capacity)
	{
		if (p_cache->p_head == NULL)
		{
			log_error("count(%u) reached capacity(%u) with an empty queue", p_cache->count, p_cache->capacity);
			return -1;
		}

		// the head is the entry written longest ago
		if (lru_cache_drop_node(p_cache, p_cache->p_head) < 0)
		{
			log_error("lru_cache_drop_node(%" PRIu64 ") error", p_cache->p_head->key);
			return -1;
		}
	}

	p_node = (LRU_CACHE_NODE *)memory_pool_alloc(p_cache->p_node_pool);
	if (p_node == NULL)
	{
		log_error("memory_pool_alloc(LRU_CACHE_NODE) error");
		return -1;
	}

	p_node->key = key;
	p_node->value = value;
	p_node->p_prev = NULL;
	p_node->p_next = NULL;

	ret = hash_dict_set(p_cache->p_dict, key, (int64_t)(uintptr_t)p_node);
	if (ret != 0)
	{
		// ret == 1 would mean the index already knew this key, which the lookup above ruled out
		log_error("hash_dict_set(%" PRIu64 ") unexpected result (%d)", key, ret);
		memory_pool_free(p_cache->p_node_pool, p_node);
		return -1;
	}

	lru_cache_link_tail(p_cache, p_node);
	p_cache->count++;

	return 0; // new key added at the tail
}

int lru_cache_get(LRU_CACHE *p_cache, uint64_t key, int64_t *p_value)
{
	LRU_CACHE_NODE *p_node;
	int64_t pointer = 0;
	int ret;

	if (p_cache == NULL || p_value == NULL)
	{
		log_error("NULL pointer error");
		return -1;
	}

	ret = hash_dict_get(p_cache->p_dict, key, &pointer);
	if (ret < 0)
	{
		log_error("hash_dict_get(%" PRIu64 ") error", key);
		return -1;
	}

	if (ret == 0)
	{
		return 0; // key not cached
	}

	p_node = (LRU_CACHE_NODE *)(uintptr_t)pointer;
	*p_value = p_node->value;

	return 1; // key found, and the queue order is untouched
}

int lru_cache_del(LRU_CACHE *p_cache, uint64_t key)
{
	LRU_CACHE_NODE *p_node;
	int64_t pointer = 0;
	int ret;

	if (p_cache == NULL)
	{
		log_error("NULL pointer error");
		return -1;
	}

	ret = hash_dict_get(p_cache->p_dict, key, &pointer);
	if (ret < 0)
	{
		log_error("hash_dict_get(%" PRIu64 ") error", key);
		return -1;
	}

	if (ret == 0)
	{
		return 0; // key not cached
	}

	p_node = (LRU_CACHE_NODE *)(uintptr_t)pointer;

	if (lru_cache_drop_node(p_cache, p_node) < 0)
	{
		return -1;
	}

	return 1; // key deleted
}

unsigned int lru_cache_count(const LRU_CACHE *p_cache)
{
	if (p_cache == NULL)
	{
		return 0;
	}

	return p_cache->count;
}
