/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * backend_loader
 *   - dispatch loader lifecycle operations to the configured backend
 *
 * Copyright (C) 2004-2005, 2025-2026  Ling YE <leaflet@leafok.com>
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "backend.h"
#include "backend_leafok_loader.h"
#include "backend_phpbb_loader.h"
#include "bbs.h"

int bbs_backend_loader_init(void)
{
	if (BBS_backend == BBS_backend_phpbb)
	{
		return backend_phpbb_loader_init();
	}
	return backend_leafok_loader_init();
}

void bbs_backend_loader_cleanup(void)
{
	if (BBS_backend == BBS_backend_phpbb)
	{
		backend_phpbb_loader_cleanup();
		return;
	}
	backend_leafok_loader_cleanup();
}

int bbs_backend_loader_load_sections(int update_gen_ex)
{
	if (BBS_backend == BBS_backend_phpbb)
	{
		return backend_phpbb_loader_load_sections(update_gen_ex);
	}
	return backend_leafok_loader_load_sections(update_gen_ex);
}

int bbs_backend_loader_initial_sync(void)
{
	if (BBS_backend == BBS_backend_phpbb)
	{
		return backend_phpbb_loader_initial_sync();
	}
	return backend_leafok_loader_initial_sync();
}

int bbs_backend_loader_poll(void)
{
	if (BBS_backend == BBS_backend_phpbb)
	{
		return backend_phpbb_loader_poll();
	}
	return backend_leafok_loader_poll();
}
