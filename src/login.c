/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * login
 *   - user authentication and online status manager
 *
 * Copyright (C) 2004-2005, 2025-2026  Ling YE <leaflet@leafok.com>
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "bbs.h"
#include "log.h"
#include "login.h"
#include "mail_unread.h"
#include "user_priv.h"
#include <string.h>

const int BBS_login_retry_times = 3;

int user_mail_notify_sync(int ack_mail, int ack_reply)
{
	MAIL_UNREAD_MIDS mids;
	int flags = BBS_mail_notify_none;
	uint32_t generation = 0;
	int32_t slot_index;
	int loaded = 0;
	int tries;
	int ret;

	memset(&mids, 0, sizeof(mids));
	if (BBS_priv.uid > 0)
	{
		for (tries = 0; tries < 3 && !loaded; tries++)
		{
			memset(&mids, 0, sizeof(mids));
			if (mail_unread_get_generation(&generation) < 0)
			{
				log_error("mail_unread_get_generation() error");
				return -1;
			}
			if (BBS_mail_slot_index < 0 || BBS_mail_slot_generation != generation)
			{
				slot_index = -1;
				ret = mail_unread_find_slot(BBS_priv.uid, &slot_index);
				if (ret < 0)
				{
					log_error("mail_unread_find_slot(uid=%d) error", BBS_priv.uid);
					return -1;
				}
				if (ret == 1)
				{
					BBS_mail_slot_index = slot_index;
					BBS_mail_slot_generation = generation;
				}
				else
				{
					BBS_mail_slot_index = -1;
				}
			}

			if (BBS_mail_slot_index < 0)
			{
				loaded = 1;
				break;
			}

			ret = mail_unread_read_slot(BBS_mail_slot_index, &mids);
			if (ret < 0)
			{
				log_error("mail_unread_read_slot(slot=%d) error", BBS_mail_slot_index);
				return -1;
			}
			if (ret == 0)
			{
				BBS_mail_slot_index = -1;
				continue;
			}

			if (mail_unread_get_generation(&generation) < 0)
			{
				log_error("mail_unread_get_generation() error");
				return -1;
			}
			if (BBS_mail_slot_generation != generation)
			{
				BBS_mail_slot_index = -1;
				continue;
			}

			loaded = 1;
		}

		if (!loaded)
		{
			BBS_mail_slot_index = -1;
			memset(&mids, 0, sizeof(mids));
		}
	}

	if (ack_mail)
	{
		if (mids.mid_private > BBS_mail_seen_private_mid)
		{
			BBS_mail_seen_private_mid = mids.mid_private;
		}
		if (mids.mid_sysop > BBS_mail_seen_sysop_mid)
		{
			BBS_mail_seen_sysop_mid = mids.mid_sysop;
		}
	}
	if (ack_reply)
	{
		if (mids.mid_reply > BBS_mail_seen_reply_mid)
		{
			BBS_mail_seen_reply_mid = mids.mid_reply;
		}
	}

	if (mids.mid_private > BBS_mail_seen_private_mid || mids.mid_sysop > BBS_mail_seen_sysop_mid)
	{
		flags |= BBS_mail_notify_mail;
	}
	if (mids.mid_reply > BBS_mail_seen_reply_mid)
	{
		flags |= BBS_mail_notify_reply;
	}
	BBS_mail_notify_flags = flags;

	return 0;
}
