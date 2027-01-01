/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * backend_phpbb_login
 *   - phpBB backend login flow for LBBS
 *
 * Copyright (C) 2004-2005, 2025-2027  Ling YE <leaflet@leafok.com>
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "article_favor.h"
#include "article_view_log.h"
#include "backend_phpbb_client.h"
#include "backend_phpbb_login.h"
#include "bbs.h"
#include "common.h"
#include "io.h"
#include "log.h"
#include "login.h"
#include "screen.h"
#include "user_friend.h"
#include "user_priv.h"
#include "user_register.h"
#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int phpbb_ssh_authenticated = 0;
static char phpbb_online_session_id[33];
static int32_t phpbb_online_forum_id = 0;
static int64_t phpbb_online_start_tm = 0;

static void login_phpbb_online_reset(void)
{
	phpbb_online_session_id[0] = '\0';
	phpbb_online_forum_id = 0;
	phpbb_online_start_tm = (int64_t)time(NULL);
}

static int login_copy_utf8(char *dst, size_t dst_size, const char *src)
{
	const unsigned char *p = (const unsigned char *)(src != NULL ? src : "");
	size_t n = 0;

	if (dst_size == 0)
	{
		return -1;
	}
	while (*p != 0 && n + 1 < dst_size)
	{
		size_t clen = 1;
		unsigned char c = *p;
		size_t i;

		if ((c & 0xe0) == 0xc0)
		{
			clen = 2;
		}
		else if ((c & 0xf0) == 0xe0)
		{
			clen = 3;
		}
		else if ((c & 0xf8) == 0xf0)
		{
			clen = 4;
		}
		if (n + clen >= dst_size)
		{
			break;
		}
		for (i = 1; i < clen; i++)
		{
			if ((p[i] & 0xc0) != 0x80)
			{
				clen = 1;
				break;
			}
		}
		memcpy(dst + n, p, clen);
		n += clen;
		p += clen;
	}
	dst[n] = '\0';
	return 0;
}

typedef struct _phpbb_priv_ctx_t
{
	BBS_user_priv *p_priv;
	int count;
} PHPBB_PRIV_CTX;

static int login_phpbb_board_cb(void *ctx, const BBS_BACKEND_BOARD *board)
{
	PHPBB_PRIV_CTX *pc = ctx;
	int priv = 0;

	if (board->can_read)
	{
		priv |= (S_LIST | S_GETEXP);
	}
	if (board->can_post || board->can_reply)
	{
		priv |= S_POST;
	}
	if (board->can_moderate)
	{
		priv |= (S_MAN_S | S_POST);
		pc->p_priv->level |= P_MAN_S;
	}
	(void)setpriv(pc->p_priv, board->board_id, priv, 0);
	pc->count++;
	return 0;
}

static int load_priv_phpbb(BBS_BACKEND_PHPBB *backend, int uid, BBS_user_priv *p_priv)
{
	PHPBB_PRIV_CTX pc;
	char err[512];

	memset(p_priv, 0, sizeof(*p_priv));
	p_priv->uid = uid;
	p_priv->level = (uid == 0 ? P_GUEST : P_USER);
	p_priv->g_priv = S_DEFAULT;
	p_priv->s_count = 0;

	memset(&pc, 0, sizeof(pc));
	pc.p_priv = p_priv;
	if (bbs_backend_phpbb_boards(backend, uid, hostaddr_client, login_phpbb_board_cb, &pc, NULL, err, sizeof(err)) != 0)
	{
		log_error("phpBB boards(uid=%d) error: %s", uid, err);
		return -1;
	}
	return 0;
}

static int login_phpbb_guest(BBS_BACKEND_PHPBB *backend)
{
	strncpy(BBS_username, "guest", sizeof(BBS_username) - 1);
	BBS_username[sizeof(BBS_username) - 1] = '\0';
	strncpy(BBS_nickname, "Guest", sizeof(BBS_nickname) - 1);
	BBS_nickname[sizeof(BBS_nickname) - 1] = '\0';
	BBS_user_exp = 0;
	BBS_user_tz[0] = '\0';
	BBS_visit_count = 0;
	BBS_prev_login_tm = 0;
	BBS_prev_login_ip[0] = '\0';

	return load_priv_phpbb(backend, 0, &BBS_priv);
}

static int login_phpbb_user(BBS_BACKEND_PHPBB *backend, const BBS_BACKEND_USER *user)
{
	int ret;

	login_copy_utf8(BBS_username, sizeof(BBS_username), user->username);
	login_copy_utf8(BBS_nickname, sizeof(BBS_nickname), user->username);
	login_copy_utf8(BBS_user_tz, sizeof(BBS_user_tz), user->timezone);
	BBS_user_exp = 0;
	BBS_visit_count = 0;
	BBS_prev_login_tm = 0;
	BBS_prev_login_ip[0] = '\0';

	ret = load_priv_phpbb(backend, user->uid, &BBS_priv);
	if (ret == 0 && user->is_admin)
	{
		BBS_priv.level |= P_ADMIN_M;
		BBS_priv.g_priv |= S_ALL;
	}
	return ret;
}

int backend_phpbb_login(void)
{
	char username[64];
	char password[128];
	char err[512];
	char msg[LINE_BUFFER_LEN];
	BBS_BACKEND_PHPBB *backend;
	BBS_BACKEND_USER user;
	int ret = -1;
	int i;

	if (SSH_v2 && BBS_register_pending)
	{
		BBS_register_pending = 0;
		clearscr();
		prints("当前站点使用 phpBB 帐号，请先在 Web 端注册或登录。\r\n");
		press_any_key();
		return -1;
	}

	if (SSH_v2 && phpbb_ssh_authenticated)
	{
		phpbb_ssh_authenticated = 0;
		snprintf(msg, sizeof(msg), "\033[1m%s 欢迎使用ssh方式访问 \033[1;33m按任意键继续...\033[m", BBS_username);
		press_any_key_ex(msg, 60);
		return 0;
	}

	backend = bbs_backend_phpbb_get_shared();
	if (backend == NULL)
	{
		log_error("bbs_backend_phpbb_get_shared() error");
		return -1;
	}

	for (i = 0; !SYS_server_exit && i < BBS_login_retry_times; i++)
	{
		clrtoeol();
		prints("\033[1;33m请输入帐号\033[m(试用请输入`\033[1;36mguest\033[m'): ");
		iflush();
		if (str_input(username, sizeof(username), DOECHO) < 0)
		{
			continue;
		}

		if (strcasecmp(username, "guest") == 0)
		{
			if (login_phpbb_guest(backend) == 0)
			{
				BBS_last_access_tm = BBS_login_tm = time(NULL);
				login_phpbb_online_reset();
				ret = 0;
			}
			break;
		}

		if (strcasecmp(username, "new") == 0)
		{
			clearscr();
			prints("当前站点使用 phpBB 帐号，请先在 Web 端注册或登录。\r\n");
			press_any_key();
			ret = -1;
			break;
		}

		if (username[0] == '\0')
		{
			continue;
		}

		clrtoeol();
		prints("\033[1;33m请输入密码\033[m: ");
		iflush();
		if (str_input(password, sizeof(password), NOECHO) < 0)
		{
			continue;
		}
		prints("\r\n");

		if (bbs_backend_phpbb_auth(backend, username, password, hostaddr_client, &user, err, sizeof(err)) != 0)
		{
			log_common("phpBB authentication failed for user [%s] from %s: %s", username, hostaddr_client, err);
			prints("\033[1;31m错误的用户名或密码...\033[m\r\n");
			continue;
		}

		if (login_phpbb_user(backend, &user) != 0)
		{
			prints("\033[1;31m读取权限失败，请稍后再试\033[m\r\n");
			continue;
		}
		BBS_last_access_tm = BBS_login_tm = time(NULL);
		login_phpbb_online_reset();
		log_common("User [%s] (uid=%d) authenticated via phpBB from %s:%d",
				   user.username, user.uid, hostaddr_client, port_client);
		ret = 0;
		break;
	}

	memset(password, 0, sizeof(password));
	return ret;
}

static int backend_phpbb_view_log_save_inc(const ARTICLE_VIEW_LOG *p_view_log)
{
	BBS_BACKEND_PHPBB *backend;
	char err[512];

	if (p_view_log == NULL || p_view_log->uid <= 0 || p_view_log->aid_inc_cnt == 0)
	{
		return 0;
	}
	backend = bbs_backend_phpbb_get_shared();
	if (backend == NULL)
	{
		log_error("bbs_backend_phpbb_get_shared() error");
		return -1;
	}
	if (bbs_backend_phpbb_view_log_save(backend, p_view_log->uid,
										p_view_log->aid_inc, p_view_log->aid_inc_cnt,
										err, sizeof(err)) != 0)
	{
		log_error("phpBB view_log_save(uid=%d) error: %s", p_view_log->uid, err);
		return -1;
	}
	return 0;
}

static int backend_phpbb_favorite_save_inc(const ARTICLE_FAVOR *p_favor)
{
	BBS_BACKEND_PHPBB *backend;
	int32_t adds[MAX_FAVOR_AID_INC_CNT];
	int32_t removes[MAX_FAVOR_AID_INC_CNT];
	int add_count = 0;
	int remove_count = 0;
	int i = 0;
	int j = 0;
	char err[512];

	if (p_favor == NULL || p_favor->uid <= 0 || p_favor->aid_inc_cnt == 0)
	{
		return 0;
	}
	backend = bbs_backend_phpbb_get_shared();
	if (backend == NULL)
	{
		log_error("bbs_backend_phpbb_get_shared() error");
		return -1;
	}
	while (j < p_favor->aid_inc_cnt)
	{
		if (i < p_favor->aid_base_cnt && p_favor->aid_base[i] == p_favor->aid_inc[j])
		{
			removes[remove_count++] = p_favor->aid_inc[j];
			i++;
			j++;
		}
		else if (i < p_favor->aid_base_cnt && p_favor->aid_base[i] < p_favor->aid_inc[j])
		{
			i++;
		}
		else
		{
			adds[add_count++] = p_favor->aid_inc[j];
			j++;
		}
	}
	if (bbs_backend_phpbb_favorite_save(backend, p_favor->uid,
										adds, add_count, removes, remove_count,
										err, sizeof(err)) != 0)
	{
		log_error("phpBB favorite_save(uid=%d) error: %s", p_favor->uid, err);
		return -1;
	}
	return 0;
}

static int backend_phpbb_friend_save_inc(const USER_FRIEND *p_friend)
{
	BBS_BACKEND_PHPBB *backend;
	int32_t adds[MAX_FRIEND_UID_INC_CNT];
	int32_t removes[MAX_FRIEND_UID_INC_CNT];
	int add_count = 0;
	int remove_count = 0;
	int i = 0;
	int j = 0;
	char err[512];

	if (p_friend == NULL || p_friend->uid <= 0 || p_friend->fuid_inc_cnt == 0)
	{
		return 0;
	}
	backend = bbs_backend_phpbb_get_shared();
	if (backend == NULL)
	{
		log_error("bbs_backend_phpbb_get_shared() error");
		return -1;
	}
	while (j < p_friend->fuid_inc_cnt)
	{
		if (i < p_friend->fuid_base_cnt && p_friend->fuid_base[i] == p_friend->fuid_inc[j])
		{
			removes[remove_count++] = p_friend->fuid_inc[j];
			i++;
			j++;
		}
		else if (i < p_friend->fuid_base_cnt && p_friend->fuid_base[i] < p_friend->fuid_inc[j])
		{
			i++;
		}
		else
		{
			adds[add_count++] = p_friend->fuid_inc[j];
			j++;
		}
	}
	if (bbs_backend_phpbb_friend_save(backend, p_friend->uid,
									  adds, add_count, removes, remove_count,
									  err, sizeof(err)) != 0)
	{
		log_error("phpBB friend_save(uid=%d) error: %s", p_friend->uid, err);
		return -1;
	}
	return 0;
}

int backend_phpbb_session_load(void)
{
	BBS_BACKEND_PHPBB *backend;
	int32_t *aids = NULL;
	int32_t *favor_aids = NULL;
	int32_t *friend_uids = NULL;
	int count = 0;
	int favor_count = 0;
	int friend_count = 0;
	int i;
	char err[512];

	article_view_log_unload(&BBS_article_view_log);
	BBS_article_view_log.uid = BBS_priv.uid;
	BBS_article_view_log.aid_base = NULL;
	BBS_article_view_log.aid_base_cnt = 0;
	BBS_article_view_log.aid_inc_cnt = 0;
	BBS_article_view_log.save_inc = backend_phpbb_view_log_save_inc;

	article_favor_unload(&BBS_article_favor);
	BBS_article_favor.uid = BBS_priv.uid;
	BBS_article_favor.aid_base_cnt = 0;
	BBS_article_favor.aid_inc_cnt = 0;
	BBS_article_favor.save_inc = backend_phpbb_favorite_save_inc;

	user_friend_unload(&BBS_user_friend);
	BBS_user_friend.uid = BBS_priv.uid;
	BBS_user_friend.fuid_base_cnt = 0;
	BBS_user_friend.fuid_inc_cnt = 0;

	if (BBS_priv.uid <= 0)
	{
		return 0;
	}
	backend = bbs_backend_phpbb_get_shared();
	if (backend == NULL)
	{
		log_error("bbs_backend_phpbb_get_shared() error");
		return -1;
	}
	if (bbs_backend_phpbb_view_log_load(backend, BBS_priv.uid, &aids, &count, err, sizeof(err)) != 0)
	{
		log_error("phpBB view_log(uid=%d) error: %s", BBS_priv.uid, err);
		return -1;
	}
	BBS_article_view_log.aid_base = aids;
	BBS_article_view_log.aid_base_cnt = count;

	if (bbs_backend_phpbb_favorite_load(backend, BBS_priv.uid, &favor_aids, &favor_count, err, sizeof(err)) != 0)
	{
		log_error("phpBB favorite_load(uid=%d) error: %s", BBS_priv.uid, err);
		return -1;
	}
	if (favor_count > MAX_FAVOR_AID_BASE_CNT)
	{
		log_error("Too many phpBB bookmarks for uid=%d: %d, truncated to %d",
				  BBS_priv.uid, favor_count, MAX_FAVOR_AID_BASE_CNT);
		favor_count = MAX_FAVOR_AID_BASE_CNT;
	}
	for (i = 0; i < favor_count; i++)
	{
		BBS_article_favor.aid_base[i] = favor_aids[i];
	}
	BBS_article_favor.aid_base_cnt = favor_count;
	free(favor_aids);

	if (bbs_backend_phpbb_friend_load(backend, BBS_priv.uid, &friend_uids, &friend_count, err, sizeof(err)) != 0)
	{
		log_error("phpBB friend_load(uid=%d) error: %s", BBS_priv.uid, err);
		return -1;
	}
	if (friend_count > MAX_FRIEND_UID_BASE_CNT)
	{
		log_error("Too many phpBB friends for uid=%d: %d, truncated to %d",
				  BBS_priv.uid, friend_count, MAX_FRIEND_UID_BASE_CNT);
		friend_count = MAX_FRIEND_UID_BASE_CNT;
	}
	for (i = 0; i < friend_count; i++)
	{
		BBS_user_friend.fuid_base[i] = friend_uids[i];
	}
	BBS_user_friend.fuid_base_cnt = friend_count;
	free(friend_uids);
	log_common("Loaded %d phpBB favorite records for uid=%d", favor_count, BBS_priv.uid);
	log_common("Loaded %d phpBB friend records for uid=%d", friend_count, BBS_priv.uid);
	return 0;
}

int backend_phpbb_session_save(void)
{
	int ret_view;
	int ret_favor;
	int ret_friend;

	ret_view = backend_phpbb_view_log_save_inc(&BBS_article_view_log);
	ret_favor = backend_phpbb_favorite_save_inc(&BBS_article_favor);
	ret_friend = backend_phpbb_friend_save_inc(&BBS_user_friend);
	return (ret_view == 0 && ret_favor == 0 && ret_friend == 0) ? 0 : -1;
}

void backend_phpbb_session_cleanup(void)
{
	BBS_BACKEND_PHPBB *backend;
	char err[512];

	if (phpbb_online_session_id[0] != '\0')
	{
		backend = bbs_backend_phpbb_get_shared();
		if (backend == NULL)
		{
			log_error("bbs_backend_phpbb_get_shared() error");
		}
		else if (bbs_backend_phpbb_online_delete(backend, BBS_priv.uid, phpbb_online_session_id,
												 hostaddr_client, err, sizeof(err)) != 0)
		{
			log_error("phpBB online delete error: %s", err);
		}
	}

	phpbb_online_session_id[0] = '\0';
	phpbb_online_forum_id = 0;
	phpbb_online_start_tm = 0;
	bbs_backend_phpbb_cleanup_shared();
}

int backend_phpbb_update_agreement(void)
{
	return 0;
}

int backend_phpbb_ssh_auth(const char *username, const char *password)
{
	BBS_BACKEND_PHPBB *backend;
	BBS_BACKEND_USER user;
	char err[512];
	int ret = 1;

	if (username == NULL || password == NULL)
	{
		return 1;
	}

	backend = bbs_backend_phpbb_get_shared();
	if (backend == NULL)
	{
		log_error("bbs_backend_phpbb_get_shared() error");
		return -1;
	}

	if (strcasecmp(username, "guest") == 0)
	{
		if (login_phpbb_guest(backend) == 0)
		{
			BBS_last_access_tm = BBS_login_tm = time(NULL);
			phpbb_ssh_authenticated = 1;
			login_phpbb_online_reset();
			log_common("User [guest] authenticated via phpBB from %s", hostaddr_client);
			ret = 0;
		}
		else
		{
			ret = -1;
		}
	}
	else if (bbs_backend_phpbb_auth(backend, username, password, hostaddr_client, &user, err, sizeof(err)) != 0)
	{
		log_common("phpBB authentication failed for user [%s] from %s: %s", username, hostaddr_client, err);
		ret = 1;
	}
	else if (login_phpbb_user(backend, &user) != 0)
	{
		ret = -1;
	}
	else
	{
		BBS_last_access_tm = BBS_login_tm = time(NULL);
		phpbb_ssh_authenticated = 1;
		login_phpbb_online_reset();
		log_common("User [%s] (uid=%d) authenticated via phpBB from %s", user.username, user.uid, hostaddr_client);
		ret = 0;
	}

	return ret;
}

void backend_phpbb_ssh_cleanup(void)
{
}

int backend_phpbb_user_online_update(const char *action)
{
	BBS_BACKEND_PHPBB *backend;
	char err[512];
	char session_id[33];
	char action_buf[BBS_current_action_max_len + 1];
	const char *effective_action;
	time_t now = time(NULL);
	int action_due;

	action_due = !((action == NULL || strcmp(BBS_current_action, action) == 0) &&
				   now - BBS_current_action_tm < BBS_current_action_refresh_interval);
	if (!action_due)
	{
		return 0;
	}

	if (action != NULL)
	{
		strncpy(BBS_current_action, action, sizeof(BBS_current_action) - 1);
		BBS_current_action[sizeof(BBS_current_action) - 1] = '\0';
		if (action[0] == 'f' && isdigit((unsigned char)action[1]))
		{
			char *endp = NULL;
			long sid = strtol(action + 1, &endp, 10);

			if (endp != NULL && *endp == '\0' && sid > 0 && sid <= INT32_MAX)
			{
				phpbb_online_forum_id = (int32_t)sid;
			}
		}
		else if (strcasecmp(action, "MENU") == 0)
		{
			phpbb_online_forum_id = 0;
		}
	}
	BBS_current_action_tm = now;

	if (phpbb_online_start_tm <= 0)
	{
		phpbb_online_start_tm = (int64_t)now;
	}
	effective_action = (action != NULL) ? action : BBS_current_action;
	strncpy(action_buf, effective_action != NULL ? effective_action : "", sizeof(action_buf) - 1);
	action_buf[sizeof(action_buf) - 1] = '\0';

	session_id[0] = '\0';
	if (phpbb_online_session_id[0] != '\0')
	{
		snprintf(session_id, sizeof(session_id), "%s", phpbb_online_session_id);
	}

	backend = bbs_backend_phpbb_get_shared();
	if (backend == NULL)
	{
		log_error("bbs_backend_phpbb_get_shared() error");
		return -1;
	}

	if (bbs_backend_phpbb_online_update(backend, BBS_priv.uid, session_id, action_buf,
										phpbb_online_forum_id, phpbb_online_start_tm,
										hostaddr_client, session_id, sizeof(session_id),
										err, sizeof(err)) != 0)
	{
		log_error("phpBB online update error: %s", err);
		return -1;
	}

	if (session_id[0] != '\0')
	{
		snprintf(phpbb_online_session_id, sizeof(phpbb_online_session_id), "%s", session_id);
	}
	return 1;
}
