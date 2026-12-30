/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * backend_user_list
 *   - load and publish (online) user lists through the configured backend
 *
 * Copyright (C) 2004-2005, 2025-2026  Ling YE <leaflet@leafok.com>
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "backend.h"
#include "backend_leafok_user_list.h"
#include "backend_phpbb_user_list.h"
#include "log.h"
#include "user_list.h"
#include <string.h>

int bbs_backend_user_list_load(USER_LIST *p_list)
{
	if (BBS_backend == BBS_backend_phpbb)
	{
		return backend_phpbb_user_list_load(p_list);
	}
	return backend_leafok_user_list_load(p_list);
}

int bbs_backend_user_online_list_load(USER_ONLINE_LIST *p_online_list, int *p_login_count)
{
	if (BBS_backend == BBS_backend_phpbb)
	{
		return backend_phpbb_user_online_list_load(p_online_list, p_login_count);
	}
	return backend_leafok_user_online_list_load(p_online_list, p_login_count);
}

int user_list_load(USER_LIST *p_list)
{
	int ret;

	if (p_list == NULL)
	{
		log_error("NULL pointer error");
		return -1;
	}

	memset(p_list, 0, sizeof(*p_list));
	ret = bbs_backend_user_list_load(p_list);
	if (ret != 0)
	{
		log_error("bbs_backend_user_list_load() error (%d)", ret);
		return (ret < 0 ? ret : -1);
	}
	if (user_list_prepare(p_list) != 0)
	{
		log_error("user_list_prepare() error");
		return -2;
	}

	return 0;
}

int user_list_reload(void)
{
	USER_LIST *p_list;
	int ret;

	p_list = user_list_pool_get_new_list();
	if (p_list == NULL)
	{
		return -1;
	}

	ret = user_list_load(p_list);
	if (ret != 0)
	{
		return ret;
	}
	return user_list_pool_publish_list();
}

int user_online_list_load(USER_ONLINE_LIST *p_online_list, int *p_login_count)
{
	int ret;

	if (p_online_list == NULL)
	{
		log_error("NULL pointer error");
		return -1;
	}

	memset(p_online_list, 0, sizeof(*p_online_list));
	if (p_login_count != NULL)
	{
		*p_login_count = 0;
	}
	ret = bbs_backend_user_online_list_load(p_online_list, p_login_count);
	if (ret != 0)
	{
		log_error("bbs_backend_user_online_list_load() error (%d)", ret);
		return (ret < 0 ? ret : -1);
	}
	if (user_online_list_prepare(p_online_list) != 0)
	{
		log_error("user_online_list_prepare() error");
		return -2;
	}

	return 0;
}

int user_online_list_reload(void)
{
	USER_ONLINE_LIST *p_online_list;
	int login_count = 0;
	int ret;

	p_online_list = user_list_pool_get_new_online_list();
	if (p_online_list == NULL)
	{
		return -1;
	}

	ret = user_online_list_load(p_online_list, &login_count);
	if (ret != 0)
	{
		return ret;
	}
	return user_list_pool_publish_online_list(&login_count);
}

int user_list_pool_reload(int online_user)
{
	if (online_user)
	{
		return user_online_list_reload();
	}
	return user_list_reload();
}
