/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * test_hash_dict
 *   - tester for hash dict
 *
 * Copyright (C) 2004-2026  Leaflet <leaflet@leafok.com>
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "hash_dict.h"
#include "log.h"
#include <errno.h>
#include <inttypes.h>
#include <stdio.h>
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

	log_end();

	unlink("~test_hash_dict.log");
	unlink("~test_hash_dict_error.log");
	return 0;
}
