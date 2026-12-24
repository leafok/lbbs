/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * xor_id_list
 *   - session-local ordered id set with XOR incremental changes
 *
 * Copyright (C) 2004-2005, 2025-2026  Ling YE <leaflet@leafok.com>
 */

#ifndef _XOR_ID_LIST_H_
#define _XOR_ID_LIST_H_

#include <mysql.h>
#include <stdint.h>

enum xor_id_list_constant_t
{
	XOR_ID_LIST_MAX_BASE_CNT = 10000,
	XOR_ID_LIST_MAX_INC_CNT = 1000,
};

struct xor_id_list_db_spec_t
{
	const char *table_name;
	const char *owner_col;
	const char *id_col;
};
typedef struct xor_id_list_db_spec_t XOR_ID_LIST_DB_SPEC;

struct xor_id_list_t
{
	int owner_uid;
	int32_t *p_base;
	int *p_base_cnt;
	int base_cap;
	int32_t *p_inc;
	int *p_inc_cnt;
	int inc_cap;
	const XOR_ID_LIST_DB_SPEC *p_db_spec;
};
typedef struct xor_id_list_t XOR_ID_LIST;

extern void xor_id_list_init(XOR_ID_LIST *p_list, int owner_uid,
							 int32_t *p_base, int *p_base_cnt, int base_cap,
							 int32_t *p_inc, int *p_inc_cnt, int inc_cap,
							 const XOR_ID_LIST_DB_SPEC *p_db_spec);
extern int xor_id_list_load_db(MYSQL *db, XOR_ID_LIST *p_list, int keep_inc);
extern int xor_id_list_save_inc_db(MYSQL *db, const XOR_ID_LIST *p_list);
extern int xor_id_list_merge_view(const XOR_ID_LIST *p_list,
								  int32_t *p_out, int out_cap, int *p_out_cnt);
extern int xor_id_list_merge_inc(XOR_ID_LIST *p_list);
extern int xor_id_list_check(int32_t id, const XOR_ID_LIST *p_list);
extern int xor_id_list_set(int32_t id, int state, XOR_ID_LIST *p_list);

#endif //_XOR_ID_LIST_H_
