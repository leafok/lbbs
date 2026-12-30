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
	// phpBB backs topic favorites, user friends, the registered user list, the public
	// online list and user search over that list; other leafok_bbs-native features are
	// unavailable.
	if (BBS_backend == BBS_backend_phpbb)
	{
		return (feature == BBS_BACKEND_FEATURE_FAVOR ||
				feature == BBS_BACKEND_FEATURE_FRIEND ||
				feature == BBS_BACKEND_FEATURE_USER_LIST ||
				feature == BBS_BACKEND_FEATURE_USER_SEARCH ||
				feature == BBS_BACKEND_FEATURE_USER_ONLINE)
				   ? 1
				   : 0;
	}
	return 1;
}
