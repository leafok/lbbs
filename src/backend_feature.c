/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * backend_feature
 *   - dispatch availability of backend-specific user features
 *
 * Copyright (C) 2004-2005, 2025-2026  Ling YE <leaflet@leafok.com>
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "backend.h"
#include "bbs.h"

int bbs_backend_feature_available(int feature)
{
	(void)feature;

	// These are leafok_bbs-native features; the phpBB backend does not provide them yet.
	if (BBS_backend == BBS_backend_phpbb)
	{
		return 0;
	}
	return 1;
}
