/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * file_loader
 *   - shared memory based file loader
 *
 * Copyright (C) 2004-2005, 2025-2026  Ling YE <leaflet@leafok.com>
 */

#ifndef _FILE_LOADER_H_
#define _FILE_LOADER_H_

#include "common.h"
#include <stddef.h>

// A rendering-mode variant of a data file: a variable-width client is shown data/welcome.txt.eaw
// instead of data/welcome.txt when the variant was installed. Only such clients read it, so it is
// pre-split with the variable-width measure rather than the widest one.
#define FILE_VARIANT_SUFFIX ".eaw"

extern int file_variant_name(const char *filename, char *p_variant, size_t variant_size);
extern int file_shm_exists(const char *filename);

extern int load_file(const char *filename);
extern int unload_file(const char *filename);

extern void *get_file_shm_readonly(const char *filename, size_t *p_data_len, long *p_line_total, const void **pp_data, const long **pp_line_offsets);
extern int detach_file_shm(void *p_shm);

#endif //_FILE_LOADER_H_
