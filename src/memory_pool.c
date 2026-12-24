/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * memory_pool
 *   - memory pool
 *
 * Copyright (C) 2004-2005, 2025-2026  Ling YE <leaflet@leafok.com>
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "log.h"
#include "memory_pool.h"
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/mman.h>

void *memory_pool_alloc_map(size_t size, unsigned int flags)
{
	void *p;

	if (size == 0)
	{
		size = 1;
	}

#if defined(MADV_DONTFORK)
	if (flags & MEMORY_POOL_FLAG_DONTFORK)
	{
		long page_size = sysconf(_SC_PAGESIZE);
		size_t map_size;

		if (page_size <= 0)
		{
			page_size = 4096;
		}
		map_size = (size + (size_t)page_size - 1) / (size_t)page_size * (size_t)page_size;
		p = mmap(NULL, map_size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
		if (p == MAP_FAILED)
		{
			return NULL;
		}
		if (madvise(p, map_size, MADV_DONTFORK) != 0)
		{
			log_error("madvise(MADV_DONTFORK) error (%d)", errno);
		}
		return p;
	}
#else
	(void)flags;
#endif

	p = calloc(1, size);
	return p;
}

void memory_pool_free_map(void *ptr, size_t size, unsigned int flags)
{
	if (ptr == NULL)
	{
		return;
	}

	if (size == 0)
	{
		size = 1;
	}

#if defined(MADV_DONTFORK)
	if (flags & MEMORY_POOL_FLAG_DONTFORK)
	{
		long page_size = sysconf(_SC_PAGESIZE);
		size_t map_size;

		if (page_size <= 0)
		{
			page_size = 4096;
		}
		map_size = (size + (size_t)page_size - 1) / (size_t)page_size * (size_t)page_size;
		if (munmap(ptr, map_size) != 0)
		{
			log_error("munmap() error (%d)", errno);
		}
		return;
	}
#else
	(void)flags;
#endif

	free(ptr);
}

MEMORY_POOL *memory_pool_init_ex(size_t node_size, size_t node_count_per_chunk, int chunk_count_limit,
								 unsigned int flags)
{
	MEMORY_POOL *p_pool;

	if (node_size < sizeof(void *))
	{
		log_error("Error: node_size < sizeof(void *)");
		return NULL;
	}

	p_pool = memory_pool_alloc_map(sizeof(MEMORY_POOL), flags);
	if (p_pool == NULL)
	{
		log_error("malloc(MEMORY_POOL) error: OOM");
		return NULL;
	}

	p_pool->node_size = node_size;
	p_pool->node_count_per_chunk = node_count_per_chunk;
	p_pool->chunk_count_limit = chunk_count_limit;
	p_pool->flags = flags;
	p_pool->chunk_count = 0;
	p_pool->p_free = NULL;

	p_pool->p_chunks = memory_pool_alloc_map(sizeof(void *) * (size_t)chunk_count_limit, flags);
	if (p_pool->p_chunks == NULL)
	{
		log_error("malloc(sizeof(void *) * %d) error: OOM", chunk_count_limit);
		memory_pool_free_map(p_pool, sizeof(MEMORY_POOL), flags);
		return NULL;
	}

	p_pool->node_count_allocated = 0;
	p_pool->node_count_free = 0;
	p_pool->node_count_total = 0;

	return p_pool;
}

MEMORY_POOL *memory_pool_init(size_t node_size, size_t node_count_per_chunk, int chunk_count_limit)
{
	return memory_pool_init_ex(node_size, node_count_per_chunk, chunk_count_limit, 0);
}

void memory_pool_cleanup(MEMORY_POOL *p_pool)
{
	if (p_pool == NULL)
	{
		return;
	}

	if (p_pool->node_count_allocated > 0)
	{
		log_error("Still have %d in-use nodes", p_pool->node_count_allocated);
	}

	while (p_pool->chunk_count > 0)
	{
		(p_pool->chunk_count)--;
		memory_pool_free_map(p_pool->p_chunks[p_pool->chunk_count],
							 p_pool->node_size * p_pool->node_count_per_chunk, p_pool->flags);
	}

	memory_pool_free_map(p_pool->p_chunks, sizeof(void *) * (size_t)p_pool->chunk_count_limit, p_pool->flags);
	memory_pool_free_map(p_pool, sizeof(MEMORY_POOL), p_pool->flags);
}

static void *memory_pool_add_chunk(MEMORY_POOL *p_pool)
{
	void *p_chunk;
	void *p_node;
	size_t i;
	size_t chunk_size;

	if (p_pool->chunk_count >= p_pool->chunk_count_limit)
	{
		log_error("Chunk count limit %d reached", p_pool->chunk_count);
		return NULL;
	}

	chunk_size = p_pool->node_size * p_pool->node_count_per_chunk;
	p_chunk = memory_pool_alloc_map(chunk_size, p_pool->flags);
	if (p_chunk == NULL)
	{
		log_error("malloc(%zu) error: OOM", chunk_size);
		return NULL;
	}

	p_node = p_pool->p_free;
	memcpy((char *)p_chunk + (p_pool->node_count_per_chunk - 1) * p_pool->node_size, &p_node, sizeof(p_node));
	for (i = 0; i < p_pool->node_count_per_chunk - 1; i++)
	{
		p_node = (char *)p_chunk + (i + 1) * p_pool->node_size;
		memcpy((char *)p_chunk + i * p_pool->node_size, &p_node, sizeof(p_node));
	}

	p_pool->p_chunks[p_pool->chunk_count] = p_chunk;
	(p_pool->chunk_count)++;
	p_pool->node_count_total += (int)p_pool->node_count_per_chunk;
	p_pool->node_count_free += (int)p_pool->node_count_per_chunk;

	p_pool->p_free = p_chunk;

	return p_chunk;
}

void *memory_pool_alloc(MEMORY_POOL *p_pool)
{
	void *p_node;

	if (p_pool == NULL)
	{
		log_error("NULL pointer error");
		return NULL;
	}

	if (p_pool->p_free == NULL && memory_pool_add_chunk(p_pool) == NULL)
	{
		log_error("Add chunk error");
		return NULL;
	}

	p_node = p_pool->p_free;
	memcpy(&(p_pool->p_free), p_node, sizeof(p_pool->p_free));

	(p_pool->node_count_free)--;
	(p_pool->node_count_allocated)++;

	return p_node;
}

void memory_pool_free(MEMORY_POOL *p_pool, void *p_node)
{
	if (p_pool == NULL)
	{
		log_error("NULL pointer error");
		return;
	}

	// Validating pool membership is O(chunk_count), which is far too costly to run on
	// every free; enable it explicitly when chasing a bad pointer / double free
#ifdef _DEBUG_POOL_CHECK
	memory_pool_check_node(p_pool, p_node);
#endif

	memcpy(p_node, &(p_pool->p_free), sizeof(p_pool->p_free));
	p_pool->p_free = p_node;

	(p_pool->node_count_free)++;
	(p_pool->node_count_allocated)--;
}

int memory_pool_check_node(MEMORY_POOL *p_pool, void *p_node)
{
	size_t chunk_size;
	int i;

	if (p_pool == NULL || p_node == NULL)
	{
		log_error("NULL pointer error");
		return -1;
	}

	chunk_size = p_pool->node_size * p_pool->node_count_per_chunk;

	for (i = 0; i < p_pool->chunk_count; i++)
	{
		if (p_node >= p_pool->p_chunks[i] && (char *)p_node < (char *)(p_pool->p_chunks[i]) + chunk_size)
		{
			if ((size_t)((char *)p_node - (char *)(p_pool->p_chunks[i])) % p_pool->node_size == 0)
			{
				return 0; // OK
			}
			else
			{
				log_error("Address of node (%p) is not aligned with border of chunk %d [%p, %p)",
						  p_node, i, p_pool->p_chunks[i], (void *)((char *)(p_pool->p_chunks[i]) + chunk_size));
				return -3;
			}
		}
	}

	log_error("Address of node is not in range of chunks");
	return -2;
}
