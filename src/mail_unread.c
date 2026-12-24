/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * mail_unread
 *   - loader-built shared map of maximum unread mail IDs by user and type
 *
 * Copyright (C) 2004-2005, 2025-2026  Ling YE <leaflet@leafok.com>
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "mail_unread.h"
#include "common.h"
#include "database.h"
#include "log.h"
#include "shm_name.h"
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/mman.h>
#include <sys/stat.h>

struct mail_unread_slot_t
{
	int32_t uid;
	int32_t mid_private;
	int32_t mid_reply;
	int32_t mid_sysop;
};
typedef struct mail_unread_slot_t MAIL_UNREAD_SLOT;

struct mail_unread_index_t
{
	int32_t uid;
	int32_t slot;
};
typedef struct mail_unread_index_t MAIL_UNREAD_INDEX;

struct mail_unread_pool_t
{
	size_t shm_size;
	uint32_t generation;
	uint32_t index_seq;
	int32_t slot_count;
	int32_t index_count;
	MAIL_UNREAD_SLOT slots[MAIL_UNREAD_MAX_USERS];
	MAIL_UNREAD_INDEX index[MAIL_UNREAD_MAX_USERS];
};
typedef struct mail_unread_pool_t MAIL_UNREAD_POOL;

static char mail_unread_shm_name[FILE_NAME_LEN];
static MAIL_UNREAD_POOL *p_mail_unread_pool = NULL;

static int mail_unread_type_index(const char *type)
{
	if (type == NULL)
	{
		return -1;
	}
	if (strcmp(type, "private") == 0)
	{
		return 0;
	}
	if (strcmp(type, "reply") == 0)
	{
		return 1;
	}
	if (strcmp(type, "sysop") == 0)
	{
		return 2;
	}
	return -1;
}

static void mail_unread_slot_set_mid(MAIL_UNREAD_SLOT *p_slot, const char *type, int32_t mid)
{
	int32_t *p_mid;
	int32_t cur;
	int kind;

	if (p_slot == NULL || mid <= 0)
	{
		return;
	}

	kind = mail_unread_type_index(type);
	if (kind == 0)
	{
		p_mid = &(p_slot->mid_private);
	}
	else if (kind == 1)
	{
		p_mid = &(p_slot->mid_reply);
	}
	else if (kind == 2)
	{
		p_mid = &(p_slot->mid_sysop);
	}
	else
	{
		return;
	}

	cur = __atomic_load_n(p_mid, __ATOMIC_RELAXED);
	if (mid > cur)
	{
		__atomic_store_n(p_mid, mid, __ATOMIC_RELEASE);
	}
}

static uint32_t mail_unread_write_begin(void)
{
	uint32_t seq = __atomic_load_n(&(p_mail_unread_pool->index_seq), __ATOMIC_RELAXED);

	__atomic_store_n(&(p_mail_unread_pool->index_seq), seq + 1, __ATOMIC_SEQ_CST);
	return seq + 1;
}

static void mail_unread_write_end(uint32_t seq)
{
	__atomic_store_n(&(p_mail_unread_pool->index_seq), seq + 1, __ATOMIC_SEQ_CST);
}

static int mail_unread_index_find_update(int32_t uid, int32_t *p_pos, int32_t *p_slot)
{
	int32_t left = 0;
	int32_t right;
	int32_t mid;
	int32_t count;
	int32_t mid_uid;

	count = __atomic_load_n(&(p_mail_unread_pool->index_count), __ATOMIC_RELAXED);
	right = count - 1;

	while (left <= right)
	{
		mid = left + (right - left) / 2;
		mid_uid = p_mail_unread_pool->index[mid].uid;
		if (uid == mid_uid)
		{
			*p_pos = mid;
			*p_slot = p_mail_unread_pool->index[mid].slot;
			return 1;
		}
		if (uid < mid_uid)
		{
			right = mid - 1;
		}
		else
		{
			left = mid + 1;
		}
	}

	*p_pos = left;
	return 0;
}

static int mail_unread_update_map(int32_t uid, const char *type, int32_t mid)
{
	MAIL_UNREAD_SLOT *p_slot;
	uint32_t seq;
	int32_t pos;
	int32_t slot;
	int32_t slot_count;
	int32_t index_count;
	int kind;

	kind = mail_unread_type_index(type);
	if (uid <= 0 || kind < 0 || mid <= 0)
	{
		return 0;
	}

	if (mail_unread_index_find_update(uid, &pos, &slot) == 1)
	{
		p_slot = &(p_mail_unread_pool->slots[slot]);
		mail_unread_slot_set_mid(p_slot, type, mid);
		return 0;
	}

	slot_count = __atomic_load_n(&(p_mail_unread_pool->slot_count), __ATOMIC_RELAXED);
	if (slot_count >= MAIL_UNREAD_MAX_USERS)
	{
		log_error("mail_unread map is full, cannot store uid=%d", uid);
		return -1;
	}

	slot = slot_count;
	p_slot = &(p_mail_unread_pool->slots[slot]);
	p_slot->uid = uid;
	p_slot->mid_private = 0;
	p_slot->mid_reply = 0;
	p_slot->mid_sysop = 0;
	mail_unread_slot_set_mid(p_slot, type, mid);
	__atomic_store_n(&(p_mail_unread_pool->slot_count), slot + 1, __ATOMIC_RELEASE);

	seq = mail_unread_write_begin();
	index_count = __atomic_load_n(&(p_mail_unread_pool->index_count), __ATOMIC_RELAXED);
	if (pos < index_count)
	{
		memmove(&(p_mail_unread_pool->index[pos + 1]), &(p_mail_unread_pool->index[pos]),
				(size_t)(index_count - pos) * sizeof(MAIL_UNREAD_INDEX));
	}
	p_mail_unread_pool->index[pos].uid = uid;
	p_mail_unread_pool->index[pos].slot = slot;
	__atomic_store_n(&(p_mail_unread_pool->index_count), index_count + 1, __ATOMIC_RELEASE);
	mail_unread_write_end(seq);

	return 0;
}

static int mail_unread_query_max_mid(MYSQL *db, int32_t *p_max_mid)
{
	MYSQL_RES *rs = NULL;
	MYSQL_ROW row;
	char sql[SQL_BUFFER_LEN];

	snprintf(sql, sizeof(sql), "SELECT MAX(MID) FROM bbs_msg");
	if (mysql_query(db, sql) != 0)
	{
		log_error("Query max mail MID error: %s", mysql_error(db));
		return -1;
	}
	if ((rs = mysql_store_result(db)) == NULL)
	{
		log_error("Get max mail MID result failed: %s", mysql_error(db));
		return -1;
	}
	if ((row = mysql_fetch_row(rs)) != NULL && row[0] != NULL)
	{
		*p_max_mid = (int32_t)atoi(row[0]);
	}
	else
	{
		*p_max_mid = 0;
	}
	mysql_free_result(rs);

	return 0;
}

int mail_unread_pool_init(const char *filename)
{
	int fd;
	void *p_shm;
	size_t size;

	if (filename == NULL)
	{
		log_error("NULL pointer error");
		return -1;
	}
	if (p_mail_unread_pool != NULL)
	{
		log_error("mail_unread_pool already initialized");
		return -1;
	}

	size = sizeof(MAIL_UNREAD_POOL);
	shm_name_set(mail_unread_shm_name, sizeof(mail_unread_shm_name), "MAIL_UNREAD_SHM", filename);

	if (shm_unlink(mail_unread_shm_name) == -1 && errno != ENOENT)
	{
		log_error("shm_unlink(%s) error (%d)", mail_unread_shm_name, errno);
		return -2;
	}
	if ((fd = shm_open(mail_unread_shm_name, O_CREAT | O_EXCL | O_RDWR, 0600)) == -1)
	{
		log_error("shm_open(%s) error (%d)", mail_unread_shm_name, errno);
		return -2;
	}
	if (ftruncate(fd, (off_t)size) == -1)
	{
		log_error("ftruncate(size=%zu) error (%d)", size, errno);
		close(fd);
		return -2;
	}
	p_shm = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0L);
	if (p_shm == MAP_FAILED)
	{
		log_error("mmap() error (%d)", errno);
		close(fd);
		return -2;
	}
	if (close(fd) < 0)
	{
		log_error("close(fd) error (%d)", errno);
		munmap(p_shm, size);
		return -1;
	}

	p_mail_unread_pool = p_shm;
	p_mail_unread_pool->shm_size = size;
	p_mail_unread_pool->generation = 0;
	p_mail_unread_pool->index_seq = 0;
	p_mail_unread_pool->slot_count = 0;
	p_mail_unread_pool->index_count = 0;

	return 0;
}

int detach_mail_unread_pool_shm(void)
{
	size_t size;

	if (p_mail_unread_pool != NULL)
	{
		size = p_mail_unread_pool->shm_size;
		if (munmap(p_mail_unread_pool, size) < 0)
		{
			log_error("munmap() error (%d)", errno);
			return -1;
		}
		p_mail_unread_pool = NULL;
	}

	return 0;
}

int set_mail_unread_pool_shm_readonly(void)
{
	if (p_mail_unread_pool != NULL &&
		mprotect(p_mail_unread_pool, p_mail_unread_pool->shm_size, PROT_READ) < 0)
	{
		log_error("mprotect() error (%d)", errno);
		return -1;
	}

	return 0;
}

void mail_unread_pool_cleanup(void)
{
	if (p_mail_unread_pool != NULL)
	{
		(void)detach_mail_unread_pool_shm();
	}

	if (mail_unread_shm_name[0] != '\0' && shm_unlink(mail_unread_shm_name) == -1 && errno != ENOENT)
	{
		log_error("shm_unlink(%s) error (%d)", mail_unread_shm_name, errno);
	}

	mail_unread_shm_name[0] = '\0';
}

int mail_unread_load_all(MYSQL *db, int32_t *p_watermark)
{
	MYSQL_RES *rs = NULL;
	MYSQL_ROW row;
	char sql[SQL_BUFFER_LEN];
	MAIL_UNREAD_SLOT *p_slot;
	MAIL_UNREAD_INDEX *p_index;
	uint32_t seq;
	uint32_t generation;
	int32_t max_mid = 0;
	int32_t build_slot_count = 0;
	int32_t build_index_count = 0;
	int32_t cur_uid = 0;
	int32_t cur_slot = -1;
	int32_t uid;
	int32_t mid;
	int ret = 0;

	if (db == NULL || p_watermark == NULL || p_mail_unread_pool == NULL)
	{
		log_error("NULL pointer or uninitialized pool error");
		return -1;
	}

	if (mail_unread_query_max_mid(db, &max_mid) < 0)
	{
		return -2;
	}

	seq = mail_unread_write_begin();
	generation = __atomic_load_n(&(p_mail_unread_pool->generation), __ATOMIC_RELAXED);
	__atomic_store_n(&(p_mail_unread_pool->generation), generation + 1, __ATOMIC_RELEASE);
	__atomic_store_n(&(p_mail_unread_pool->slot_count), 0, __ATOMIC_RELEASE);
	__atomic_store_n(&(p_mail_unread_pool->index_count), 0, __ATOMIC_RELEASE);
	mail_unread_write_end(seq);

	snprintf(sql, sizeof(sql),
			 "SELECT toUID, type, MAX(MID) FROM bbs_msg "
			 "WHERE new = 1 AND deleted = 0 AND type IN ('private', 'reply', 'sysop') "
			 "GROUP BY toUID, type ORDER BY toUID, type");
	if (mysql_query(db, sql) != 0)
	{
		log_error("Query unread mails error: %s", mysql_error(db));
		return -2;
	}
	if ((rs = mysql_store_result(db)) == NULL)
	{
		log_error("Get unread mails result failed: %s", mysql_error(db));
		return -2;
	}

	while ((row = mysql_fetch_row(rs)) != NULL)
	{
		uid = (row[0] != NULL ? (int32_t)atoi(row[0]) : 0);
		mid = (row[2] != NULL ? (int32_t)atoi(row[2]) : 0);
		if (uid <= 0 || mail_unread_type_index(row[1]) < 0 || mid <= 0)
		{
			continue;
		}

		if (uid != cur_uid)
		{
			if (build_slot_count >= MAIL_UNREAD_MAX_USERS)
			{
				log_error("mail_unread map is full, cannot store uid=%d", uid);
				ret = -3;
				break;
			}

			cur_uid = uid;
			cur_slot = build_slot_count;
			p_slot = &(p_mail_unread_pool->slots[cur_slot]);
			p_slot->uid = uid;
			p_slot->mid_private = 0;
			p_slot->mid_reply = 0;
			p_slot->mid_sysop = 0;
			p_index = &(p_mail_unread_pool->index[build_index_count]);
			p_index->uid = uid;
			p_index->slot = cur_slot;
			build_slot_count++;
			build_index_count++;
		}
		mail_unread_slot_set_mid(&(p_mail_unread_pool->slots[cur_slot]), row[1], mid);
	}
	mysql_free_result(rs);

	if (ret == 0)
	{
		seq = mail_unread_write_begin();
		__atomic_store_n(&(p_mail_unread_pool->slot_count), build_slot_count, __ATOMIC_RELEASE);
		__atomic_store_n(&(p_mail_unread_pool->index_count), build_index_count, __ATOMIC_RELEASE);
		mail_unread_write_end(seq);
		*p_watermark = max_mid;
	}

	return ret;
}

int mail_unread_load_incremental(MYSQL *db, int32_t *p_watermark)
{
	MYSQL_RES *rs = NULL;
	MYSQL_ROW row;
	char sql[SQL_BUFFER_LEN];
	int32_t watermark;
	int32_t max_mid;
	int32_t uid;
	int32_t mid;
	int32_t unread_mid;
	int ret = 0;

	if (db == NULL || p_watermark == NULL || p_mail_unread_pool == NULL)
	{
		log_error("NULL pointer or uninitialized pool error");
		return -1;
	}

	watermark = *p_watermark;
	snprintf(sql, sizeof(sql),
			 "SELECT toUID, type, MAX(MID), MAX(CASE WHEN new = 1 AND deleted = 0 THEN MID ELSE 0 END) "
			 "FROM bbs_msg WHERE MID > %d GROUP BY toUID, type ORDER BY toUID, type",
			 watermark);
	if (mysql_query(db, sql) != 0)
	{
		log_error("Query incremental unread mails error: %s", mysql_error(db));
		return -2;
	}
	if ((rs = mysql_store_result(db)) == NULL)
	{
		log_error("Get incremental unread mails result failed: %s", mysql_error(db));
		return -2;
	}

	max_mid = watermark;
	while ((row = mysql_fetch_row(rs)) != NULL)
	{
		if (row[2] != NULL)
		{
			mid = (int32_t)atoi(row[2]);
			if (mid > max_mid)
			{
				max_mid = mid;
			}
		}

		uid = (row[0] != NULL ? (int32_t)atoi(row[0]) : 0);
		unread_mid = (row[3] != NULL ? (int32_t)atoi(row[3]) : 0);
		if (unread_mid > 0 && mail_unread_update_map(uid, row[1], unread_mid) < 0)
		{
			ret = -3;
			break;
		}
	}
	mysql_free_result(rs);

	if (ret == 0)
	{
		*p_watermark = max_mid;
	}

	return ret;
}

int mail_unread_find_slot(int32_t uid, int32_t *p_slot)
{
	uint32_t seq1;
	uint32_t seq2;
	int32_t left;
	int32_t right;
	int32_t mid;
	int32_t count;
	int32_t mid_uid;
	int32_t found = -1;
	int tries;

	if (p_slot == NULL)
	{
		return -1;
	}
	if (uid <= 0)
	{
		return 0;
	}
	if (p_mail_unread_pool == NULL)
	{
		log_error("mail_unread_pool not initialized");
		return -1;
	}

	for (tries = 0; tries < 100000; tries++)
	{
		seq1 = __atomic_load_n(&(p_mail_unread_pool->index_seq), __ATOMIC_SEQ_CST);
		if ((seq1 & 1) != 0)
		{
			continue;
		}

		count = __atomic_load_n(&(p_mail_unread_pool->index_count), __ATOMIC_RELAXED);
		left = 0;
		right = count - 1;
		found = -1;
		while (left <= right)
		{
			mid = left + (right - left) / 2;
			mid_uid = __atomic_load_n(&(p_mail_unread_pool->index[mid].uid), __ATOMIC_RELAXED);
			if (uid == mid_uid)
			{
				found = mid;
				break;
			}
			if (uid < mid_uid)
			{
				right = mid - 1;
			}
			else
			{
				left = mid + 1;
			}
		}

		seq2 = __atomic_load_n(&(p_mail_unread_pool->index_seq), __ATOMIC_SEQ_CST);
		if (seq1 == seq2)
		{
			if (found >= 0)
			{
				*p_slot = __atomic_load_n(&(p_mail_unread_pool->index[found].slot), __ATOMIC_RELAXED);
				return 1;
			}
			return 0;
		}
	}

	log_error("mail_unread_find_slot(uid=%d) timed out waiting for a stable index", uid);
	return -1;
}

int mail_unread_read_slot(int32_t slot, MAIL_UNREAD_MIDS *p_mids)
{
	int32_t slot_count;

	if (p_mids == NULL)
	{
		return -1;
	}

	memset(p_mids, 0, sizeof(*p_mids));
	if (p_mail_unread_pool == NULL)
	{
		log_error("mail_unread_pool not initialized");
		return -1;
	}

	slot_count = __atomic_load_n(&(p_mail_unread_pool->slot_count), __ATOMIC_ACQUIRE);
	if (slot < 0 || slot >= slot_count)
	{
		return 0;
	}

	p_mids->mid_private = __atomic_load_n(&(p_mail_unread_pool->slots[slot].mid_private), __ATOMIC_ACQUIRE);
	p_mids->mid_reply = __atomic_load_n(&(p_mail_unread_pool->slots[slot].mid_reply), __ATOMIC_ACQUIRE);
	p_mids->mid_sysop = __atomic_load_n(&(p_mail_unread_pool->slots[slot].mid_sysop), __ATOMIC_ACQUIRE);

	return 1;
}

int mail_unread_get_generation(uint32_t *p_generation)
{
	if (p_generation == NULL)
	{
		return -1;
	}
	if (p_mail_unread_pool == NULL)
	{
		log_error("mail_unread_pool not initialized");
		return -1;
	}

	*p_generation = __atomic_load_n(&(p_mail_unread_pool->generation), __ATOMIC_ACQUIRE);
	return 0;
}

int mail_unread_get(int32_t uid, MAIL_UNREAD_MIDS *p_mids)
{
	int32_t slot;
	int ret;

	if (p_mids == NULL)
	{
		return -1;
	}

	memset(p_mids, 0, sizeof(*p_mids));
	if (uid <= 0)
	{
		return 0;
	}

	ret = mail_unread_find_slot(uid, &slot);
	if (ret <= 0)
	{
		return ret;
	}

	ret = mail_unread_read_slot(slot, p_mids);
	return (ret == 0 ? 0 : ret);
}
