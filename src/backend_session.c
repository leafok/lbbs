/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * backend_session
 *   - dispatch login, session and online-status operations to the configured backend
 *
 * Copyright (C) 2004-2005, 2025-2026  Ling YE <leaflet@leafok.com>
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "backend.h"
#include "backend_leafok_login.h"
#include "backend_phpbb_login.h"
#include "bbs.h"
#include "login.h"

int bbs_backend_login(void)
{
	if (BBS_backend == BBS_backend_phpbb)
	{
		return backend_phpbb_login();
	}
	return backend_leafok_login();
}

int bbs_backend_session_load(void)
{
	if (BBS_backend == BBS_backend_phpbb)
	{
		return backend_phpbb_session_load();
	}
	return backend_leafok_session_load();
}

int bbs_backend_session_save(void)
{
	if (BBS_backend == BBS_backend_phpbb)
	{
		return backend_phpbb_session_save();
	}
	return backend_leafok_session_save();
}

void bbs_backend_session_cleanup(void)
{
	if (BBS_backend == BBS_backend_phpbb)
	{
		backend_phpbb_session_cleanup();
		return;
	}
	backend_leafok_session_cleanup();
}

int bbs_backend_update_agreement(void)
{
	if (BBS_backend == BBS_backend_phpbb)
	{
		return backend_phpbb_update_agreement();
	}
	return backend_leafok_update_agreement();
}

int bbs_backend_ssh_auth(const char *username, const char *password)
{
	if (BBS_backend == BBS_backend_phpbb)
	{
		return backend_phpbb_ssh_auth(username, password);
	}
	return backend_leafok_ssh_auth(username, password);
}

void bbs_backend_ssh_cleanup(void)
{
	if (BBS_backend == BBS_backend_phpbb)
	{
		backend_phpbb_ssh_cleanup();
		return;
	}
	backend_leafok_ssh_cleanup();
}

int user_online_update(const char *action)
{
	if (BBS_backend == BBS_backend_phpbb)
	{
		return backend_phpbb_user_online_update(action);
	}
	return backend_leafok_user_online_update(action);
}
