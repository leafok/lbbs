/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * fake_mysql
 *   - scripted MySQL client stub for non-DB backend unit tests
 *
 * Copyright (C) 2004-2005, 2025-2026  Ling YE <leaflet@leafok.com>
 */

#ifndef _FAKE_MYSQL_H_
#define _FAKE_MYSQL_H_

#include <stdarg.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <mysql.h>

enum fake_mysql_constant_t
{
	FAKE_MYSQL_MAX_RESPONSES = 64,
	FAKE_MYSQL_MAX_ROWS = 16,
	FAKE_MYSQL_MAX_COLS = 20,
	FAKE_MYSQL_CELL_LEN = 128,
	FAKE_MYSQL_SQL_LOG_MAX = 64,
	FAKE_MYSQL_SQL_LEN = 4096,
};

typedef struct fake_mysql_result_t
{
	int row_count;
	int col_count;
	int row_pos;
	int is_null[FAKE_MYSQL_MAX_ROWS][FAKE_MYSQL_MAX_COLS];
	char cells[FAKE_MYSQL_MAX_ROWS][FAKE_MYSQL_MAX_COLS][FAKE_MYSQL_CELL_LEN];
	char *row[FAKE_MYSQL_MAX_COLS + 1];
} FAKE_MYSQL_RESULT;

typedef struct fake_mysql_state_t
{
	MYSQL db;
	FAKE_MYSQL_RESULT results[FAKE_MYSQL_MAX_RESPONSES];
	int kind[FAKE_MYSQL_MAX_RESPONSES];
	unsigned long insert_id[FAKE_MYSQL_MAX_RESPONSES];
	int response_count;
	int response_pos;
	FAKE_MYSQL_RESULT *pending;
	int pending_kind;
	unsigned long last_insert_id;
	char error[256];
	char queries[FAKE_MYSQL_SQL_LOG_MAX][FAKE_MYSQL_SQL_LEN];
	int query_count;
	int close_count;
	int free_count;
	int fetch_null_count;
} FAKE_MYSQL_STATE;

static FAKE_MYSQL_STATE fake_mysql;

enum
{
	FAKE_MYSQL_RESULT_OK = 0,
	FAKE_MYSQL_RESULT_FAIL = 1,
	FAKE_MYSQL_RESULT_NULL = 2,
};

static inline void fake_mysql_reset(void)
{
	memset(&fake_mysql, 0, sizeof(fake_mysql));
	snprintf(fake_mysql.error, sizeof(fake_mysql.error), "fake mysql error");
}

static inline FAKE_MYSQL_RESULT *fake_mysql_push_result(int cols)
{
	FAKE_MYSQL_RESULT *res;

	if (fake_mysql.response_count >= FAKE_MYSQL_MAX_RESPONSES || cols < 0 || cols > FAKE_MYSQL_MAX_COLS)
	{
		return NULL;
	}
	res = &fake_mysql.results[fake_mysql.response_count];
	memset(res, 0, sizeof(*res));
	res->col_count = cols;
	fake_mysql.kind[fake_mysql.response_count] = FAKE_MYSQL_RESULT_OK;
	fake_mysql.insert_id[fake_mysql.response_count] = 0;
	fake_mysql.response_count++;
	return res;
}

static inline void fake_mysql_result_row(FAKE_MYSQL_RESULT *res, ...)
{
	va_list ap;
	int c;

	if (res == NULL || res->row_count >= FAKE_MYSQL_MAX_ROWS)
	{
		return;
	}
	va_start(ap, res);
	for (c = 0; c < res->col_count; c++)
	{
		const char *value = va_arg(ap, const char *);

		if (value == NULL)
		{
			res->is_null[res->row_count][c] = 1;
			res->cells[res->row_count][c][0] = '\0';
		}
		else
		{
			res->is_null[res->row_count][c] = 0;
			snprintf(res->cells[res->row_count][c], FAKE_MYSQL_CELL_LEN, "%s", value);
		}
	}
	va_end(ap);
	res->row_count++;
}

static inline FAKE_MYSQL_RESULT *fake_mysql_push_row(const char *c0, const char *c1)
{
	FAKE_MYSQL_RESULT *res = fake_mysql_push_result(2);

	fake_mysql_result_row(res, c0, c1);
	return res;
}

static inline void fake_mysql_push_empty(void)
{
	(void)fake_mysql_push_result(0);
}

static inline void fake_mysql_push_ok(unsigned long insert_id)
{
	int idx;

	if (fake_mysql.response_count >= FAKE_MYSQL_MAX_RESPONSES)
	{
		return;
	}
	idx = fake_mysql.response_count;
	(void)fake_mysql_push_result(0);
	fake_mysql.insert_id[idx] = insert_id;
}

static inline void fake_mysql_push_fail(void)
{
	int idx;

	if (fake_mysql.response_count >= FAKE_MYSQL_MAX_RESPONSES)
	{
		return;
	}
	idx = fake_mysql.response_count;
	memset(&fake_mysql.results[idx], 0, sizeof(fake_mysql.results[idx]));
	fake_mysql.kind[idx] = FAKE_MYSQL_RESULT_FAIL;
	fake_mysql.insert_id[idx] = 0;
	fake_mysql.response_count++;
}

static inline void fake_mysql_push_null(void)
{
	int idx;

	if (fake_mysql.response_count >= FAKE_MYSQL_MAX_RESPONSES)
	{
		return;
	}
	idx = fake_mysql.response_count;
	memset(&fake_mysql.results[idx], 0, sizeof(fake_mysql.results[idx]));
	fake_mysql.kind[idx] = FAKE_MYSQL_RESULT_NULL;
	fake_mysql.insert_id[idx] = 0;
	fake_mysql.response_count++;
}

static inline int fake_mysql_query(MYSQL *db, const char *sql)
{
	int idx;

	(void)db;
	if (fake_mysql.query_count < FAKE_MYSQL_SQL_LOG_MAX)
	{
		char *dst = fake_mysql.queries[fake_mysql.query_count];
		size_t n = 0;

		if (sql != NULL)
		{
			while (n + 1 < FAKE_MYSQL_SQL_LEN && sql[n] != '\0')
			{
				n++;
			}
			memcpy(dst, sql, n);
		}
		dst[n] = '\0';
	}
	fake_mysql.query_count++;

	if (fake_mysql.response_pos >= fake_mysql.response_count)
	{
		fake_mysql.pending = NULL;
		fake_mysql.pending_kind = FAKE_MYSQL_RESULT_NULL;
		fake_mysql.last_insert_id = 0;
		return 0;
	}

	idx = fake_mysql.response_pos++;
	fake_mysql.pending = &fake_mysql.results[idx];
	fake_mysql.pending_kind = fake_mysql.kind[idx];
	fake_mysql.last_insert_id = fake_mysql.insert_id[idx];
	if (fake_mysql.pending_kind == FAKE_MYSQL_RESULT_FAIL)
	{
		fake_mysql.pending = NULL;
		return 1;
	}
	return 0;
}

static inline MYSQL_RES *fake_mysql_store_result(MYSQL *db)
{
	(void)db;
	if (fake_mysql.pending == NULL || fake_mysql.pending_kind == FAKE_MYSQL_RESULT_NULL)
	{
		return NULL;
	}
	return (MYSQL_RES *)fake_mysql.pending;
}

static inline MYSQL_RES *fake_mysql_use_result(MYSQL *db)
{
	return fake_mysql_store_result(db);
}

static inline MYSQL_ROW fake_mysql_fetch_row(MYSQL_RES *res)
{
	FAKE_MYSQL_RESULT *fake_res = (FAKE_MYSQL_RESULT *)res;
	int c;

	if (fake_res == NULL || fake_res->row_pos >= fake_res->row_count)
	{
		fake_mysql.fetch_null_count++;
		return NULL;
	}
	for (c = 0; c < fake_res->col_count; c++)
	{
		fake_res->row[c] = fake_res->is_null[fake_res->row_pos][c]
								? NULL
								: fake_res->cells[fake_res->row_pos][c];
	}
	fake_res->row[fake_res->col_count] = NULL;
	fake_res->row_pos++;
	return fake_res->row;
}

static inline void fake_mysql_free_result(MYSQL_RES *res)
{
	if (res != NULL)
	{
		fake_mysql.free_count++;
	}
}

static inline void fake_mysql_close(MYSQL *db)
{
	if (db != NULL)
	{
		fake_mysql.close_count++;
	}
}

static inline const char *fake_mysql_error(MYSQL *db)
{
	(void)db;
	return fake_mysql.error;
}

static inline unsigned long fake_mysql_insert_id(MYSQL *db)
{
	(void)db;
	return fake_mysql.last_insert_id;
}

static inline const char *fake_mysql_last_query(void)
{
	if (fake_mysql.query_count <= 0 || fake_mysql.query_count > FAKE_MYSQL_SQL_LOG_MAX)
	{
		return "";
	}
	return fake_mysql.queries[fake_mysql.query_count - 1];
}

static inline int fake_mysql_query_contains(int index, const char *needle)
{
	if (index < 0 || index >= fake_mysql.query_count || index >= FAKE_MYSQL_SQL_LOG_MAX || needle == NULL)
	{
		return 0;
	}
	return strstr(fake_mysql.queries[index], needle) != NULL;
}

static inline int fake_mysql_queries_contain(const char *needle)
{
	int i;

	if (needle == NULL)
	{
		return 0;
	}
	for (i = 0; i < fake_mysql.query_count && i < FAKE_MYSQL_SQL_LOG_MAX; i++)
	{
		if (strstr(fake_mysql.queries[i], needle) != NULL)
		{
			return 1;
		}
	}
	return 0;
}

#endif //_FAKE_MYSQL_H_
