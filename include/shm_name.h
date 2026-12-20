/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * shm_name
 *   - POSIX shared memory names of the data pools
 *
 * Copyright (C) 2004-2005, 2025-2026  Ling YE <leaflet@leafok.com>
 */

#ifndef _SHM_NAME_H_
#define _SHM_NAME_H_

#include "common.h"

#include <stdio.h>
#include <string.h>
#include <unistd.h>

#define SHM_NAME_HASH_OFFSET_BASIS 14695981039346656037ULL // FNV-1a offset basis
#define SHM_NAME_HASH_PRIME 1099511628211ULL               // FNV-1a prime

// Hex digits of the directory part spelled out in the name, kept in sync with the format below
#define SHM_NAME_DIR_HASH_HEX_LEN 8

// Longest file name part kept in the name, so the prefix, the separators and the hash always fit
#define SHM_NAME_BASE_MAX_LEN 128

// FNV-1a is a fold over the bytes, so a path can be hashed in pieces instead of copied into a buffer first
static inline unsigned long long shm_name_hash_fold(unsigned long long hash, const char *text, size_t len)
{
	const char *p;
	const char *end = text + len;

	for (p = text; p != end; p++)
	{
		hash = (hash ^ (unsigned long long)(unsigned char)*p) * SHM_NAME_HASH_PRIME;
	}

	return hash;
}

static inline unsigned long long shm_name_hash(const char *text)
{
	return shm_name_hash_fold(SHM_NAME_HASH_OFFSET_BASIS, text, strlen(text));
}

// Data pools live in the machine wide POSIX shared memory namespace, so the name has to tell two
// installs on one host apart. The pool paths are relative to the install dir, which makes the
// working directory part of their identity, and the hash of that directory is appended to the name.
// macOS accepts POSIX shared memory names of at most 31 characters, so there the whole path is
// folded into a 48-bit hash instead and nothing of the path is spelled out.
static inline void shm_name_set(char *shm_name, size_t name_size, const char *prefix, const char *filename)
{
	char dir_path[FILE_PATH_LEN];
	const char *p_slash;
	const char *p_base;
	size_t dir_len;
	size_t sub_len;
	unsigned long long dir_hash;

	p_slash = strrchr(filename, '/');
	p_base = (p_slash == NULL) ? filename : p_slash + 1;
	sub_len = (p_slash == NULL) ? 0 : (size_t)(p_slash - filename);

	if (filename[0] == '/')
	{
		dir_len = sub_len; // an absolute name always has a slash
		if (dir_len >= sizeof(dir_path))
		{
			dir_len = sizeof(dir_path) - 1;
		}
		memcpy(dir_path, filename, dir_len);
		dir_path[dir_len] = '\0';

		dir_hash = shm_name_hash(dir_path);

#if defined(__APPLE__)
		snprintf(shm_name, name_size, "/LBBS_%012llX", shm_name_hash(filename) & 0xFFFFFFFFFFFFULL);
		return;
#endif // #if defined(__APPLE__)
	}
	else
	{
		dir_path[0] = '\0';
		if (getcwd(dir_path, sizeof(dir_path)) != NULL)
		{
			dir_hash = shm_name_hash(dir_path);
		}
		else
		{
			dir_hash = SHM_NAME_HASH_OFFSET_BASIS;
		}

		if (sub_len > 0)
		{
			dir_hash = shm_name_hash_fold(dir_hash, "/", 1);
			dir_hash = shm_name_hash_fold(dir_hash, filename, sub_len);
		}

#if defined(__APPLE__)
		snprintf(shm_name, name_size, "/LBBS_%012llX",
				 shm_name_hash_fold(shm_name_hash_fold(dir_hash, "/", 1), p_base, strlen(p_base)) &
					 0xFFFFFFFFFFFFULL);
		return;
#endif // #if defined(__APPLE__)
	}

	snprintf(shm_name, name_size, "/%s_%.*s_%08llX", prefix, SHM_NAME_BASE_MAX_LEN, p_base,
			 dir_hash & 0xFFFFFFFFULL);
}

#endif // #ifndef _SHM_NAME_H_
