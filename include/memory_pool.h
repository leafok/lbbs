/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * memory_pool
 *   - memory pool
 *
 * Copyright (C) 2004-2005, 2025-2026  Ling YE <leaflet@leafok.com>
 */

#ifndef _MEMORY_POOL_H_
#define _MEMORY_POOL_H_

#include <stddef.h>

enum memory_pool_flag_t
{
	MEMORY_POOL_FLAG_DONTFORK = 1,
};

struct memory_pool_t
{
	size_t node_size;
	size_t node_count_per_chunk;
	int chunk_count;
	int chunk_count_limit;
	unsigned int flags;
	void **p_chunks;
	void *p_free;
	int node_count_allocated;
	int node_count_free;
	int node_count_total;
};
typedef struct memory_pool_t MEMORY_POOL;

extern void *memory_pool_alloc_map(size_t size, unsigned int flags);
extern void memory_pool_free_map(void *ptr, size_t size, unsigned int flags);

extern MEMORY_POOL *memory_pool_init(size_t node_size, size_t node_count_per_chunk, int chunk_count_limit);
extern MEMORY_POOL *memory_pool_init_ex(size_t node_size, size_t node_count_per_chunk, int chunk_count_limit,
										unsigned int flags);
extern void memory_pool_cleanup(MEMORY_POOL *p_pool);

extern void *memory_pool_alloc(MEMORY_POOL *p_pool);
extern void memory_pool_free(MEMORY_POOL *p_pool, void *p_node);

// For debug only: verify that p_node is a valid node of p_pool.
// It walks every chunk, so it is meant for tests and for the opt-in _DEBUG_POOL_CHECK
// build flag rather than for the regular paths
extern int memory_pool_check_node(MEMORY_POOL *p_pool, void *p_node);

#endif //_MEMORY_POOL_H_
