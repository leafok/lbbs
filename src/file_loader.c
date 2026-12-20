/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * file_loader
 *   - shared memory based file loader
 *
 * Copyright (C) 2004-2005, 2025-2026  Ling YE <leaflet@leafok.com>
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "file_loader.h"
#include "log.h"
#include "shm_name.h"
#include "str_process.h"
#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/mman.h>
#include <sys/stat.h>

struct shm_header_t
{
	size_t shm_size;
	size_t data_len;
	long line_total;
};

// The offset table is a long[] appended after the NUL-terminated data, and has to
// start on a long boundary, which data_len + 1 does not generally provide.
static size_t shm_offsets_offset(size_t data_len)
{
	return (sizeof(struct shm_header_t) + data_len + 1 + (sizeof(long) - 1)) / sizeof(long) * sizeof(long);
}

// The base file must fit any reader, so it is split with the widest measure. A variant is only ever
// read by variable-width clients and carries the second column of each ambiguous glyph as an ASCII
// pad, which the widest measure would count as a third column and wrap every art row; a variant is
// therefore split with the variable measure its readers use.
static int load_file_one(const char *filename, int utf8_fixed_width)
{
	char shm_name[FILE_NAME_LEN];
	int fd;
	struct stat sb;
	void *p_data;
	size_t data_len;
	size_t size;
	void *p_shm;
	long line_total;
	long line_offsets[MAX_SPLIT_FILE_LINES];
	long *p_line_offsets;

	if ((fd = open(filename, O_RDONLY)) < 0)
	{
		log_error("open(%s) error (%d)", filename, errno);
		return -1;
	}

	if (fstat(fd, &sb) < 0)
	{
		log_error("fstat(fd) error (%d)", errno);
		close(fd);
		return -1;
	}

	data_len = (size_t)sb.st_size;
	p_data = mmap(NULL, data_len, PROT_READ, MAP_SHARED, fd, 0L);
	if (p_data == MAP_FAILED)
	{
		log_error("mmap() error (%d)", errno);
		close(fd);
		return -2;
	}

	if (close(fd) < 0)
	{
		log_error("close(fd) error (%d)", errno);
		return -1;
	}

	line_total = split_data_lines_mode(p_data, SCREEN_COLS, line_offsets, MAX_SPLIT_FILE_LINES, 1, NULL,
									   utf8_fixed_width);

	// Allocate shared memory
	size = shm_offsets_offset(data_len) + sizeof(long) * (size_t)(line_total + 1);

	shm_name_set(shm_name, sizeof(shm_name), "FILE_SHM", filename);

	if (shm_unlink(shm_name) == -1 && errno != ENOENT)
	{
		log_error("shm_unlink(%s) error (%d)", shm_name, errno);
		return -2;
	}

	if ((fd = shm_open(shm_name, O_CREAT | O_EXCL | O_RDWR, 0600)) == -1)
	{
		log_error("shm_open(%s) error (%d)", shm_name, errno);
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
		return -1;
	}

	((struct shm_header_t *)p_shm)->shm_size = size;
	((struct shm_header_t *)p_shm)->data_len = data_len;
	((struct shm_header_t *)p_shm)->line_total = line_total;
	memcpy((char *)p_shm + sizeof(struct shm_header_t), p_data, data_len);

	if (munmap(p_data, data_len) < 0)
	{
		log_error("munmap() error (%d)", errno);
		munmap(p_shm, size);
		return -2;
	}

	p_line_offsets = (long *)((char *)p_shm + shm_offsets_offset(data_len));
	memcpy(p_line_offsets, line_offsets, sizeof(long) * (size_t)(line_total + 1));

	if (munmap(p_shm, size) < 0)
	{
		log_error("munmap() error (%d)", errno);
		return -2;
	}

	return 0;
}

static int unload_file_one(const char *filename)
{
	char shm_name[FILE_NAME_LEN];

	shm_name_set(shm_name, sizeof(shm_name), "FILE_SHM", filename);

	if (shm_unlink(shm_name) == -1 && errno != ENOENT)
	{
		log_error("shm_unlink(%s) error (%d)", shm_name, errno);
		return -2;
	}

	return 0;
}

int file_variant_name(const char *filename, char *p_variant, size_t variant_size)
{
	int n;

	if (filename == NULL || p_variant == NULL || variant_size == 0)
	{
		log_error("NULL pointer error");
		return -1;
	}

	n = snprintf(p_variant, variant_size, "%s%s", filename, FILE_VARIANT_SUFFIX);
	if (n < 0 || (size_t)n >= variant_size)
	{
		log_error("File name too long: %s", filename);
		return -1;
	}

	return 0;
}

// Quiet on absence: this is a probe run on every display of a file without a variant
int file_shm_exists(const char *filename)
{
	char shm_name[FILE_NAME_LEN];
	int fd;

	if (filename == NULL)
	{
		log_error("NULL pointer error");
		return 0;
	}

	shm_name_set(shm_name, sizeof(shm_name), "FILE_SHM", filename);

	if ((fd = shm_open(shm_name, O_RDONLY, 0600)) == -1)
	{
		return 0;
	}

	(void)close(fd);

	return 1;
}

int load_file(const char *filename)
{
	char variant[FILE_NAME_LEN];

	if (filename == NULL)
	{
		log_error("NULL pointer error");
		return -1;
	}

	if (load_file_one(filename, STR_WIDTH_MODE_WIDEST) < 0)
	{
		return -1;
	}

	// Both renderings are cached because the cache is shared while the width mode is per session;
	// a variant that is absent or unreadable just leaves the session on the base file
	if (file_variant_name(filename, variant, sizeof(variant)) == 0 && access(variant, F_OK) == 0)
	{
		(void)load_file_one(variant, 0);
	}

	return 0;
}

int unload_file(const char *filename)
{
	char variant[FILE_NAME_LEN];
	int ret;

	if (filename == NULL)
	{
		log_error("NULL pointer error");
		return -1;
	}

	ret = unload_file_one(filename);

	if (file_variant_name(filename, variant, sizeof(variant)) == 0 && unload_file_one(variant) < 0)
	{
		ret = -2;
	}

	return ret;
}

void *get_file_shm_readonly(const char *filename, size_t *p_data_len, long *p_line_total, const void **pp_data, const long **pp_line_offsets)
{
	char shm_name[FILE_NAME_LEN];
	int fd;
	void *p_shm = NULL;
	struct stat sb;
	size_t size;

	if (filename == NULL || p_data_len == NULL || p_line_total == NULL || pp_data == NULL || pp_line_offsets == NULL)
	{
		log_error("NULL pointer error");
		return NULL;
	}

	shm_name_set(shm_name, sizeof(shm_name), "FILE_SHM", filename);

	if ((fd = shm_open(shm_name, O_RDONLY, 0600)) == -1)
	{
		log_error("shm_open(%s) error (%d)", shm_name, errno);
		return NULL;
	}

	if (fstat(fd, &sb) < 0)
	{
		log_error("fstat(fd) error (%d)", errno);
		close(fd);
		return NULL;
	}

	size = (size_t)sb.st_size;

	p_shm = mmap(NULL, size, PROT_READ, MAP_SHARED, fd, 0L);
	if (p_shm == MAP_FAILED)
	{
		log_error("mmap() error (%d)", errno);
		close(fd);
		return NULL;
	}

	if (close(fd) < 0)
	{
		log_error("close(fd) error (%d)", errno);
		return NULL;
	}

	// The header records the length that was allocated, while fstat() on macOS reports
	// the object rounded up to whole pages, so only a shorter object is a real mismatch.
	if (size < ((struct shm_header_t *)p_shm)->shm_size)
	{
		log_error("Shared memory size mismatch (%lld < %lld)", (long long)size, (long long)((struct shm_header_t *)p_shm)->shm_size);
		munmap(p_shm, size);
		return NULL;
	}

	*p_data_len = ((struct shm_header_t *)p_shm)->data_len;
	*p_line_total = ((struct shm_header_t *)p_shm)->line_total;
	*pp_data = (char *)p_shm + sizeof(struct shm_header_t);
	*pp_line_offsets = (const long *)((const char *)p_shm + shm_offsets_offset(*p_data_len));

	return p_shm;
}

int detach_file_shm(void *p_shm)
{
	size_t size;

	if (p_shm == NULL)
	{
		return -1;
	}

	size = ((struct shm_header_t *)p_shm)->shm_size;

	if (munmap(p_shm, size) < 0)
	{
		log_error("munmap() error (%d)", errno);
		return -2;
	}

	return 0;
}
