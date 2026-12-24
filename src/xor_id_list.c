/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * xor_id_list
 *   - session-local ordered id set with XOR incremental changes
 *
 * Copyright (C) 2004-2005, 2025-2026  Ling YE <leaflet@leafok.com>
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "xor_id_list.h"
#include "common.h"
#include "database.h"
#include "log.h"
#include <stdlib.h>
#include <string.h>
#include <sys/param.h>

static int xor_id_list_valid(const XOR_ID_LIST *p_list)
{
	if (p_list == NULL || p_list->p_base == NULL || p_list->p_base_cnt == NULL ||
		p_list->p_inc == NULL || p_list->p_inc_cnt == NULL ||
		p_list->base_cap <= 0 || p_list->inc_cap <= 0)
	{
		log_error("NULL pointer error");
		return 0;
	}

	if (*p_list->p_base_cnt < 0 || *p_list->p_base_cnt > p_list->base_cap ||
		*p_list->p_inc_cnt < 0 || *p_list->p_inc_cnt > p_list->inc_cap)
	{
		log_error("Invalid id list count");
		return 0;
	}

	return 1;
}

static int xor_id_list_contains(int32_t id, const int32_t *p_ids, int count)
{
	int left = 0;
	int right = count - 1;
	int mid;

	while (left <= right)
	{
		mid = left + (right - left) / 2;
		if (id < p_ids[mid])
		{
			right = mid - 1;
		}
		else if (id > p_ids[mid])
		{
			left = mid + 1;
		}
		else
		{
			return 1;
		}
	}

	return 0;
}

void xor_id_list_init(XOR_ID_LIST *p_list, int owner_uid,
					  int32_t *p_base, int *p_base_cnt, int base_cap,
					  int32_t *p_inc, int *p_inc_cnt, int inc_cap,
					  const XOR_ID_LIST_DB_SPEC *p_db_spec)
{
	if (p_list == NULL)
	{
		return;
	}

	p_list->owner_uid = owner_uid;
	p_list->p_base = p_base;
	p_list->p_base_cnt = p_base_cnt;
	p_list->base_cap = base_cap;
	p_list->p_inc = p_inc;
	p_list->p_inc_cnt = p_inc_cnt;
	p_list->inc_cap = inc_cap;
	p_list->p_db_spec = p_db_spec;
}

int xor_id_list_load_db(MYSQL *db, XOR_ID_LIST *p_list, int keep_inc)
{
	MYSQL_RES *rs;
	MYSQL_ROW row;
	char sql[SQL_SHORT_BUFFER_LEN];
	int32_t id;

	if (p_list == NULL ||
		p_list->p_base == NULL || p_list->p_base_cnt == NULL || p_list->base_cap <= 0 ||
		p_list->p_inc == NULL || p_list->p_inc_cnt == NULL || p_list->inc_cap <= 0 ||
		p_list->p_db_spec == NULL || p_list->p_db_spec->table_name == NULL ||
		p_list->p_db_spec->owner_col == NULL || p_list->p_db_spec->id_col == NULL)
	{
		log_error("Invalid id list or DB spec");
		return -1;
	}

	*p_list->p_base_cnt = 0;
	if (!keep_inc)
	{
		*p_list->p_inc_cnt = 0;
	}

	if (p_list->owner_uid == 0)
	{
		return 0;
	}

	if (db == NULL)
	{
		log_error("xor_id_list_load() error: Unable to open DB");
		return -2;
	}

	snprintf(sql, sizeof(sql),
			 "SELECT %s FROM %s WHERE %s = %d ORDER BY %s",
			 p_list->p_db_spec->id_col,
			 p_list->p_db_spec->table_name,
			 p_list->p_db_spec->owner_col,
			 p_list->owner_uid,
			 p_list->p_db_spec->id_col);
	if (mysql_query(db, sql) != 0)
	{
		log_error("Query %s error: %s", p_list->p_db_spec->table_name, mysql_error(db));
		return -3;
	}
	if ((rs = mysql_use_result(db)) == NULL)
	{
		log_error("Get %s data failed", p_list->p_db_spec->table_name);
		return -3;
	}

	while ((row = mysql_fetch_row(rs)))
	{
		id = (row[0] != NULL ? atoi(row[0]) : 0);
		if (id <= 0)
		{
			continue;
		}
		if (*p_list->p_base_cnt > 0 &&
			p_list->p_base[*p_list->p_base_cnt - 1] == id)
		{
			continue;
		}
		if (*p_list->p_base_cnt >= p_list->base_cap)
		{
			log_error("Too many %s records for uid=%d", p_list->p_db_spec->table_name, p_list->owner_uid);
			break;
		}
		p_list->p_base[*p_list->p_base_cnt] = id;
		(*p_list->p_base_cnt)++;
	}
	mysql_free_result(rs);

	log_common("Loaded %d %s records for uid=%d",
			   *p_list->p_base_cnt, p_list->p_db_spec->table_name, p_list->owner_uid);

	return 0;
}


int xor_id_list_save_inc_db(MYSQL *db, const XOR_ID_LIST *p_list)
{
	char sql_add[SQL_BATCH_BUFFER_LEN];
	char sql_del[SQL_BATCH_BUFFER_LEN];
	char tuple_tmp[128];
	int i;
	int j;
	int cnt_pending_add = 0;
	int cnt_pending_del = 0;
	int cnt_total_add = 0;
	int cnt_total_del = 0;

	if (!xor_id_list_valid(p_list) || p_list->p_db_spec == NULL ||
		p_list->p_db_spec->table_name == NULL || p_list->p_db_spec->owner_col == NULL ||
		p_list->p_db_spec->id_col == NULL)
	{
		log_error("Invalid id list or DB spec");
		return -1;
	}

	if (p_list->owner_uid <= 0 || *p_list->p_inc_cnt == 0)
	{
		return 0;
	}

	if (db == NULL)
	{
		log_error("xor_id_list_save_inc() error: Unable to open DB");
		return -2;
	}

	snprintf(sql_add, sizeof(sql_add),
			 "INSERT IGNORE INTO %s(%s, %s) VALUES ",
			 p_list->p_db_spec->table_name, p_list->p_db_spec->owner_col, p_list->p_db_spec->id_col);
	snprintf(sql_del, sizeof(sql_del),
			 "DELETE FROM %s WHERE %s = %d AND %s IN (",
			 p_list->p_db_spec->table_name, p_list->p_db_spec->owner_col,
			 p_list->owner_uid, p_list->p_db_spec->id_col);

	for (i = 0, j = 0; j < *p_list->p_inc_cnt;)
	{
		if (i < *p_list->p_base_cnt && p_list->p_base[i] == p_list->p_inc[j]) // XOR - delete record
		{
			snprintf(tuple_tmp, sizeof(tuple_tmp), "%d, ", p_list->p_inc[j]);
			strncat(sql_del, tuple_tmp, sizeof(sql_del) - 1 - strnlen(sql_del, sizeof(sql_del)));

			cnt_pending_del++;
			i++;
			j++;
		}
		else if (i < *p_list->p_base_cnt && p_list->p_base[i] < p_list->p_inc[j]) // skip existing record
		{
			i++;
		}
		else // if (i >= *p_list->p_base_cnt || p_list->p_base[i] > p_list->p_inc[j])
		{
			snprintf(tuple_tmp, sizeof(tuple_tmp),
					 "(%d, %d), ",
					 p_list->owner_uid, p_list->p_inc[j]);
			strncat(sql_add, tuple_tmp, sizeof(sql_add) - 1 - strnlen(sql_add, sizeof(sql_add)));

			cnt_pending_add++;
			j++;
		}

		if ((cnt_pending_add >= 100 || (j + 1) >= *p_list->p_inc_cnt) && cnt_pending_add > 0)
		{
			sql_add[strnlen(sql_add, sizeof(sql_add)) - 2] = '\0'; // remove last ", "

			if (mysql_query(db, sql_add) != 0)
			{
				log_error("Add %s error: %s", p_list->p_db_spec->table_name, mysql_error(db));
				log_error("%s", sql_add);
				return -3;
			}

			cnt_total_add += (int)mysql_affected_rows(db);
			cnt_pending_add = 0;

			snprintf(sql_add, sizeof(sql_add),
					 "INSERT IGNORE INTO %s(%s, %s) VALUES ",
					 p_list->p_db_spec->table_name, p_list->p_db_spec->owner_col, p_list->p_db_spec->id_col);
		}

		if ((cnt_pending_del >= 100 || (j + 1) >= *p_list->p_inc_cnt) && cnt_pending_del > 0)
		{
			sql_del[strnlen(sql_del, sizeof(sql_del)) - 2] = ')'; // replace last ", " with ") "

			if (mysql_query(db, sql_del) != 0)
			{
				log_error("Delete %s error: %s", p_list->p_db_spec->table_name, mysql_error(db));
				log_error("%s", sql_del);
				return -3;
			}

			cnt_total_del += (int)mysql_affected_rows(db);
			cnt_pending_del = 0;

			snprintf(sql_del, sizeof(sql_del),
					 "DELETE FROM %s WHERE %s = %d AND %s IN (",
					 p_list->p_db_spec->table_name, p_list->p_db_spec->owner_col,
					 p_list->owner_uid, p_list->p_db_spec->id_col);
		}
	}

	log_common("Saved %d and deleted %d %s records for uid=%d",
			   cnt_total_add, cnt_total_del, p_list->p_db_spec->table_name, p_list->owner_uid);

	return 0;
}

static int xor_id_list_save_inc_local(const XOR_ID_LIST *p_list)
{
	MYSQL *db;
	int ret;

	if (!xor_id_list_valid(p_list) || p_list->p_db_spec == NULL ||
		p_list->p_db_spec->table_name == NULL || p_list->p_db_spec->owner_col == NULL ||
		p_list->p_db_spec->id_col == NULL)
	{
		log_error("Invalid id list or DB spec");
		return -1;
	}

	if (p_list->owner_uid <= 0 || *p_list->p_inc_cnt == 0)
	{
		return 0;
	}

	if ((db = db_open()) == NULL)
	{
		log_error("xor_id_list_save_inc() error: Unable to open DB");
		return -2;
	}

	ret = xor_id_list_save_inc_db(db, p_list);
	mysql_close(db);

	return ret;
}

int xor_id_list_merge_view(const XOR_ID_LIST *p_list, int32_t *p_out, int out_cap, int *p_out_cnt)
{
	int i;
	int j;
	int k;

	if (!xor_id_list_valid(p_list) || p_out == NULL || p_out_cnt == NULL || out_cap <= 0)
	{
		log_error("Invalid parameter error");
		return -1;
	}

	i = 0;
	j = 0;
	k = 0;
	while (i < *p_list->p_base_cnt || j < *p_list->p_inc_cnt)
	{
		if (k >= out_cap)
		{
			log_error("Too many id list records for uid=%d", p_list->owner_uid);
			break;
		}

		if (j >= *p_list->p_inc_cnt ||
			(i < *p_list->p_base_cnt && p_list->p_base[i] < p_list->p_inc[j]))
		{
			p_out[k++] = p_list->p_base[i++];
		}
		else if (i >= *p_list->p_base_cnt || p_list->p_inc[j] < p_list->p_base[i])
		{
			p_out[k++] = p_list->p_inc[j++];
		}
		else
		{
			// XOR - discard the pending removal pair
			i++;
			j++;
		}
	}

	*p_out_cnt = k;
	return 0;
}

int xor_id_list_merge_inc(XOR_ID_LIST *p_list)
{
	int32_t id_new[XOR_ID_LIST_MAX_BASE_CNT];
	int count;
	int ret;

	if (!xor_id_list_valid(p_list))
	{
		log_error("Invalid id list");
		return -1;
	}

	if (*p_list->p_inc_cnt == 0)
	{
		return 0;
	}

	ret = xor_id_list_merge_view(p_list, id_new,
								 MIN(p_list->base_cap, XOR_ID_LIST_MAX_BASE_CNT), &count);
	if (ret < 0)
	{
		return ret;
	}

	if (count > 0)
	{
		memcpy(p_list->p_base, id_new, sizeof(int32_t) * (size_t)count);
	}

	*p_list->p_base_cnt = count;
	*p_list->p_inc_cnt = 0;

	return 0;
}

int xor_id_list_check(int32_t id, const XOR_ID_LIST *p_list)
{
	int in_base;
	int in_inc;

	if (!xor_id_list_valid(p_list))
	{
		log_error("Invalid id list");
		return -1;
	}

	in_base = xor_id_list_contains(id, p_list->p_base, *p_list->p_base_cnt);
	in_inc = xor_id_list_contains(id, p_list->p_inc, *p_list->p_inc_cnt);

	return (in_base ? (in_inc ? 0 : 1) : (in_inc ? 1 : 0));
}

int xor_id_list_set(int32_t id, int state, XOR_ID_LIST *p_list)
{
	int is_set;
	int in_inc;
	int pos;
	int i;

	if (!xor_id_list_valid(p_list))
	{
		log_error("Invalid id list");
		return -1;
	}

	is_set = xor_id_list_check(id, p_list);
	if (is_set < 0)
	{
		return is_set;
	}

	if ((is_set ^ (state ? 1 : 0)) == 0) // No change
	{
		return 0;
	}

	in_inc = xor_id_list_contains(id, p_list->p_inc, *p_list->p_inc_cnt);
	if (in_inc) // Undo the pending toggle in either direction
	{
		pos = 0;
		while (pos < *p_list->p_inc_cnt && p_list->p_inc[pos] != id)
		{
			pos++;
		}
		if (pos < *p_list->p_inc_cnt)
		{
			if (*p_list->p_inc_cnt > pos + 1)
			{
				memmove(p_list->p_inc + pos,
						p_list->p_inc + pos + 1,
						sizeof(int32_t) * (size_t)(*p_list->p_inc_cnt - pos - 1));
			}
			(*p_list->p_inc_cnt)--;
		}

		return 2; // Unset complete
	}

	// Merge if Inc is full
	if (*p_list->p_inc_cnt >= p_list->inc_cap)
	{
		if (p_list->p_db_spec == NULL || xor_id_list_save_inc_local(p_list) < 0)
		{
			log_error("xor_id_list_save_inc() error");
			return -2;
		}
		if (xor_id_list_merge_inc(p_list) < 0)
		{
			log_error("xor_id_list_merge_inc() error");
			return -2;
		}
	}

	pos = 0;
	for (i = 0; i < *p_list->p_inc_cnt; i++)
	{
		if (p_list->p_inc[i] < id)
		{
			pos = i + 1;
		}
		else
		{
			break;
		}
	}

	if (*p_list->p_inc_cnt > pos)
	{
		memmove(p_list->p_inc + pos + 1,
				p_list->p_inc + pos,
				sizeof(int32_t) * (size_t)(*p_list->p_inc_cnt - pos));
	}

	p_list->p_inc[pos] = id;
	(*p_list->p_inc_cnt)++;

	return 1; // Set complete
}
