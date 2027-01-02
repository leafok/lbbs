/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * backend_leafok_login
 *   - leafok_bbs MySQL login, session and online-status backend for LBBS
 *
 * Copyright (C) 2004-2005, 2025-2027  Ling YE <leaflet@leafok.com>
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "backend_leafok_login.h"
#include "article_favor.h"
#include "article_view_log.h"
#include "bbs.h"
#include "common.h"
#include "database.h"
#include "io.h"
#include "ip_mask.h"
#include "log.h"
#include "login.h"
#include "mail_unread.h"
#include "screen.h"
#include "section_favor.h"
#include "user_friend.h"
#include "user_priv.h"
#include "user_register.h"
#include <ctype.h>
#include <errno.h>
#include <regex.h>
#include <stdlib.h>
#include <string.h>
#include <sys/param.h>
#include <unistd.h>

static MYSQL *leafok_session_db = NULL;
static MYSQL *leafok_ssh_db = NULL;

static const int BBS_username_min_len = 3; // common len = 5, special len = 3
static const int BBS_password_min_len = 5; // legacy len = 5, current len = 6

static const int BBS_allowed_login_failures_within_interval = 10;
static const int BBS_login_failures_count_interval = 10; // minutes
static const int BBS_allowed_login_failures_per_account = 3;

static int temp_passwd_pending = 0;
static char temp_passwd_username[BBS_username_max_len + 1];
static char temp_passwd_old[BBS_password_max_len + 1];

int user_password_change_required(void)
{
	return temp_passwd_pending;
}

static int user_new_password_valid(const char *password, const char *username)
{
	size_t len = strlen(password);
	size_t i;
	int upper = 0;
	int lower = 0;
	int digit = 0;

	if (len < 6 || len > BBS_password_max_len)
	{
		return 0;
	}
	for (i = 0; i < len; i++)
	{
		if (!isalnum((unsigned char)password[i]))
		{
			return 0;
		}
		if (isupper((unsigned char)password[i]))
		{
			upper = 1;
		}
		else if (islower((unsigned char)password[i]))
		{
			lower = 1;
		}
		else if (isdigit((unsigned char)password[i]))
		{
			digit = 1;
		}
	}
	if (!upper || !lower || !digit)
	{
		return 0;
	}
	if (username != NULL && username[0] != '\0' && strcasestr(password, username) != NULL)
	{
		return 0;
	}
	return 1;
}

int user_change_temp_password(void)
{
	MYSQL *db = NULL;
	MYSQL_RES *rs = NULL;
	MYSQL_ROW row;
	char sql[SQL_SHORT_BUFFER_LEN];
	char username[BBS_username_max_len + 1];
	char old_password[BBS_password_max_len + 1];
	char new_password[BBS_password_max_len + 1];
	char confirm_password[BBS_password_max_len + 1];
	char username_f[BBS_username_max_len * 2 + 1];
	char old_password_f[BBS_password_max_len * 2 + 1];
	char new_password_f[BBS_password_max_len * 2 + 1];
	int ret = -1;
	int uid = 0;
	int in_tx = 0;

	if (!temp_passwd_pending)
	{
		log_error("No pending temporary password change");
		return -1;
	}

	strncpy(username, temp_passwd_username, sizeof(username) - 1);
	username[sizeof(username) - 1] = '\0';
	strncpy(old_password, temp_passwd_old, sizeof(old_password) - 1);
	old_password[sizeof(old_password) - 1] = '\0';
	temp_passwd_pending = 0;
	memset(temp_passwd_username, 0, sizeof(temp_passwd_username));
	memset(temp_passwd_old, 0, sizeof(temp_passwd_old));

	clearscr();
	moveto(2, 1);
	prints("您正在使用临时密码，请设置新密码。");
	moveto(3, 1);
	prints("新密码需为6-12位字母数字，包含大小写字母和数字，且不能包含用户名。");
	iflush();

	while (!SYS_server_exit)
	{
		moveto(5, 1);
		clrtoeol();
		prints("请输入新密码: ");
		iflush();
		if (str_input(new_password, sizeof(new_password), NOECHO) < 0)
		{
			goto cleanup;
		}
		if (!user_new_password_valid(new_password, username))
		{
			moveto(6, 1);
			clrtoeol();
			prints("\033[1;31m新密码不符合格式或复杂性要求\033[m");
			iflush();
			continue;
		}
		moveto(6, 1);
		clrtoeol();
		moveto(7, 1);
		clrtoeol();
		moveto(8, 1);
		clrtoeol();
		moveto(7, 1);
		prints("再次输入新密码: ");
		iflush();
		if (str_input(confirm_password, sizeof(confirm_password), NOECHO) < 0)
		{
			goto cleanup;
		}
		if (strcmp(new_password, confirm_password) == 0)
		{
			break;
		}
		moveto(8, 1);
		clrtoeol();
		prints("\033[1;31m两次输入的密码不一致\033[m");
		iflush();
	}
	if (SYS_server_exit)
	{
		goto cleanup;
	}

	if ((db = db_open()) == NULL)
	{
		log_error("db_open() error");
		goto cleanup;
	}

	{
		size_t escaped_len;

		escaped_len = db_escape_string(db, username_f, sizeof(username_f), username, strlen(username));
		username_f[escaped_len] = '\0';
		escaped_len = db_escape_string(db, old_password_f, sizeof(old_password_f), old_password, strlen(old_password));
		old_password_f[escaped_len] = '\0';
		escaped_len = db_escape_string(db, new_password_f, sizeof(new_password_f), new_password, strlen(new_password));
		new_password_f[escaped_len] = '\0';
	}

	if (mysql_query(db, "SET autocommit=0") != 0 || mysql_query(db, "BEGIN") != 0)
	{
		log_error("Begin password change transaction error: %s", mysql_error(db));
		goto cleanup;
	}
	in_tx = 1;

	snprintf(sql, sizeof(sql),
			 "SELECT UID FROM user_list WHERE username = '%s' "
			 "AND temp_password = SHA2('%s', 256) AND enable FOR UPDATE",
			 username_f, old_password_f);
	if (mysql_query(db, sql) != 0 || (rs = mysql_store_result(db)) == NULL)
	{
		log_error("Query temporary password error: %s", mysql_error(db));
		goto cleanup;
	}
	if ((row = mysql_fetch_row(rs)) == NULL)
	{
		mysql_free_result(rs);
		rs = NULL;
		if (mysql_query(db, "ROLLBACK") != 0)
		{
			log_error("Rollback password change error: %s", mysql_error(db));
		}
		in_tx = 0;
		clearscr();
		moveto(2, 1);
		prints("临时密码已失效，请重新登陆。");
		press_any_key();
		ret = -1;
		goto cleanup;
	}
	uid = atoi(row[0]);
	mysql_free_result(rs);
	rs = NULL;

	snprintf(sql, sizeof(sql),
			 "UPDATE user_pubinfo SET life = GREATEST(150, life) WHERE UID = %d",
			 uid);
	if (mysql_query(db, sql) != 0)
	{
		log_error("Update user life error: %s", mysql_error(db));
		goto cleanup;
	}

	snprintf(sql, sizeof(sql),
			 "UPDATE user_list SET password = SHA2('%s', 256), temp_password = '', verified = 1 "
			 "WHERE UID = %d",
			 new_password_f, uid);
	if (mysql_query(db, sql) != 0)
	{
		log_error("Update password error: %s", mysql_error(db));
		goto cleanup;
	}

	snprintf(sql, sizeof(sql),
			 "INSERT INTO user_login_log(UID, login_dt, login_ip) VALUES (%d, NOW(), '%s')",
			 uid, hostaddr_client);
	if (mysql_query(db, sql) != 0)
	{
		log_error("Insert user_login_log error: %s", mysql_error(db));
		goto cleanup;
	}

	if (mysql_query(db, "COMMIT") != 0)
	{
		log_error("Commit password change transaction error: %s", mysql_error(db));
		goto cleanup;
	}
	in_tx = 0;

	clearscr();
	moveto(2, 1);
	prints("密码修改成功，请重新登陆。");
	press_any_key();
	ret = 0;

cleanup:
	if (rs != NULL)
	{
		mysql_free_result(rs);
	}
	if (in_tx)
	{
		(void)mysql_query(db, "ROLLBACK");
	}
	if (db != NULL)
	{
		(void)mysql_query(db, "SET autocommit=1");
		mysql_close(db);
	}
	memset(old_password, 0, sizeof(old_password));
	memset(new_password, 0, sizeof(new_password));
	memset(confirm_password, 0, sizeof(confirm_password));
	temp_passwd_pending = 0;
	memset(temp_passwd_username, 0, sizeof(temp_passwd_username));
	memset(temp_passwd_old, 0, sizeof(temp_passwd_old));
	return ret;
}

int bbs_login_db(MYSQL *db)
{
	char username[BBS_username_max_len + 1];
	char password[BBS_password_max_len + 1];
	int i;
	int ret;

	if (db == NULL)
	{
		return -1;
	}

	for (i = 0; !SYS_server_exit && i < BBS_login_retry_times; i++)
	{
		clrtoeol();
		prints("\033[1;33m请输入帐号\033[m(试用请输入`\033[1;36mguest\033[m', "
			   "注册请输入`\033[1;31mnew\033[m'): ");
		iflush();

		if (str_input(username, sizeof(username), DOECHO) < 0)
		{
			continue;
		}

		if (strcmp(username, "guest") == 0)
		{
			(void)load_guest_info_db(db);
			log_common("User [%s] authenticated successfully", username);
			return 0;
		}

		if (strcmp(username, "new") == 0)
		{
			user_register();
			return -1;
		}

		if (username[0] != '\0')
		{
			clrtoeol();
			prints("\033[1;37m请输入密码\033[m: ");
			iflush();

			if (str_input(password, sizeof(password), NOECHO) < 0)
			{
				continue;
			}

			ret = check_user_db(db, username, password);
			if (ret == 3) // Temporary password must be changed before login
			{
				user_change_temp_password();
				return -1;
			}
			if (ret == 2) // Enforce update user agreement
			{
				BBS_update_eula = 1;
				ret = 0;
			}

			if (ret == 0)
			{
				log_common("User [%s] authenticated successfully", username);
				return 0;
			}

			log_common("User [%s] authentication failed (%d/%d)", username,
					   i + 1, BBS_login_retry_times);
			iflush();
		}
	}

	display_file(DATA_LOGIN_ERROR, 1);
	return -1;
}

static int user_mail_watermark_load(MYSQL *db)
{
	MYSQL_RES *rs = NULL;
	MYSQL_ROW row;
	char sql[SQL_SHORT_BUFFER_LEN];
	int32_t mid;
	int ret = 0;

	BBS_mail_seen_private_mid = 0;
	BBS_mail_seen_reply_mid = 0;
	BBS_mail_seen_sysop_mid = 0;
	BBS_mail_slot_index = -1;
	BBS_mail_slot_generation = 0;
	BBS_mail_notify_flags = BBS_mail_notify_none;
	BBS_mail_check_tm = 0;

	snprintf(sql, sizeof(sql),
			 "SELECT t.type, t.MID, t.new, t.deleted FROM ("
			 "SELECT type, MID, new, deleted, ROW_NUMBER() OVER (PARTITION BY type ORDER BY MID DESC) AS rn "
			 "FROM bbs_msg WHERE toUID = %d AND type IN ('private', 'reply', 'sysop')"
			 ") t WHERE t.rn = 1",
			 BBS_priv.uid);
	if (mysql_query(db, sql) != 0)
	{
		log_error("Query login mail watermark error: %s", mysql_error(db));
		return -1;
	}
	if ((rs = mysql_store_result(db)) == NULL)
	{
		log_error("Get login mail watermark failed: %s", mysql_error(db));
		return -1;
	}

	while ((row = mysql_fetch_row(rs)) != NULL)
	{
		if (row[0] == NULL || row[1] == NULL)
		{
			continue;
		}

		// Only a max MID that is already read or deleted becomes the process watermark.
		if ((row[2] != NULL && atoi(row[2]) == 0) || (row[3] != NULL && atoi(row[3]) != 0))
		{
			mid = (int32_t)atoi(row[1]);
			if (strcmp(row[0], "private") == 0)
			{
				BBS_mail_seen_private_mid = (mid > BBS_mail_seen_private_mid ? mid : BBS_mail_seen_private_mid);
			}
			else if (strcmp(row[0], "reply") == 0)
			{
				BBS_mail_seen_reply_mid = (mid > BBS_mail_seen_reply_mid ? mid : BBS_mail_seen_reply_mid);
			}
			else if (strcmp(row[0], "sysop") == 0)
			{
				BBS_mail_seen_sysop_mid = (mid > BBS_mail_seen_sysop_mid ? mid : BBS_mail_seen_sysop_mid);
			}
		}
	}

	mysql_free_result(rs);
	return ret;
}

int check_user_db(MYSQL *db, const char *username, const char *password)
{
	MYSQL_RES *rs = NULL;
	MYSQL_ROW row;
	char sql[SQL_SHORT_BUFFER_LEN];
	int ret = 0;
	int BBS_uid = 0;
	char client_addr[IP_ADDR_LEN];
	int i;
	int ok = 1;
	int in_tx = 0;
	int autocommit_off = 0;
	char user_tz_env[BBS_user_tz_max_len + 2];
	char username_f[BBS_username_max_len * 2 + 1];
	char password_f[BBS_password_max_len * 2 + 1];

	if (db == NULL)
	{
		return -1;
	}

	BBS_visit_count = 0;
	BBS_prev_login_tm = 0;
	BBS_prev_login_ip[0] = '\0';

	// Verify format
	for (i = 0; ok && username[i] != '\0'; i++)
	{
		if (!(isalpha((unsigned char)username[i]) || (i > 0 && (isdigit((unsigned char)username[i]) || username[i] == '_'))))
		{
			ok = 0;
		}
	}
	if (ok && (i < BBS_username_min_len || i > BBS_username_max_len))
	{
		ok = 0;
	}
	for (i = 0; ok && password[i] != '\0'; i++)
	{
		if (!isalnum((unsigned char)password[i]))
		{
			ok = 0;
		}
	}
	if (ok && (i < BBS_password_min_len || i > BBS_password_max_len))
	{
		ok = 0;
	}

	if (!ok)
	{
		prints("\033[1;31m用户名或密码格式错误...\033[m\r\n");
		ret = 1;
		goto cleanup;
	}

	// Secure SQL parameters
	{
		size_t escaped_len;

		escaped_len = db_escape_string(db, username_f, sizeof(username_f), username,
									   strnlen(username, BBS_username_max_len + 1));
		username_f[escaped_len] = '\0';
		escaped_len = db_escape_string(db, password_f, sizeof(password_f), password,
									   strnlen(password, BBS_password_max_len + 1));
		password_f[escaped_len] = '\0';
	}

	// Begin transaction
	if (mysql_query(db, "SET autocommit=0") != 0)
	{
		log_error("SET autocommit=0 error: %s", mysql_error(db));
		ret = -1;
		goto cleanup;
	}
	autocommit_off = 1;

	if (mysql_query(db, "BEGIN") != 0)
	{
		log_error("Begin transaction error: %s", mysql_error(db));
		ret = -1;
		goto cleanup;
	}
	in_tx = 1;

	// Failed login attempts from the same source (subnet /24) during certain time period
	strncpy(client_addr, hostaddr_client, sizeof(client_addr) - 1);
	client_addr[sizeof(client_addr) - 1] = '\0';

	snprintf(sql, sizeof(sql),
			 "SELECT COUNT(*) AS err_count FROM user_err_login_log "
			 "WHERE login_dt >= SUBDATE(NOW(), INTERVAL %d MINUTE) "
			 "AND login_ip LIKE '%s'",
			 BBS_login_failures_count_interval,
			 ip_mask(client_addr, 1, '%'));
	if (mysql_query(db, sql) != 0)
	{
		log_error("Query user_list error: %s", mysql_error(db));
		ret = -1;
		goto cleanup;
	}
	if ((rs = mysql_store_result(db)) == NULL)
	{
		log_error("Get user_list data failed");
		ret = -1;
		goto cleanup;
	}
	if ((row = mysql_fetch_row(rs)))
	{
		if (atoi(row[0]) >= BBS_allowed_login_failures_within_interval)
		{
			prints("\033[1;31m来源存在多次失败登陆尝试，请稍后再试，或使用Web方式访问\033[m\r\n");
			ret = 1;
			goto cleanup;
		}
	}
	mysql_free_result(rs);
	rs = NULL;

	// Failed login attempts against the current username since last successful login
	snprintf(sql, sizeof(sql),
			 "SELECT COUNT(*) AS err_count FROM user_err_login_log "
			 "LEFT JOIN user_list ON user_err_login_log.username = user_list.username "
			 "LEFT JOIN user_pubinfo ON user_list.UID = user_pubinfo.UID "
			 "WHERE user_err_login_log.username = '%s' "
			 "AND (user_err_login_log.login_dt >= user_pubinfo.last_login_dt "
			 "OR user_pubinfo.last_login_dt IS NULL)",
			 username_f);
	if (mysql_query(db, sql) != 0)
	{
		log_error("Query user_list error: %s", mysql_error(db));
		ret = -1;
		goto cleanup;
	}
	if ((rs = mysql_store_result(db)) == NULL)
	{
		log_error("Get user_list data failed");
		ret = -1;
		goto cleanup;
	}
	if ((row = mysql_fetch_row(rs)))
	{
		if (atoi(row[0]) >= BBS_allowed_login_failures_per_account)
		{
			prints("\033[1;31m账户存在多次失败登陆尝试，请使用Web方式登录解锁\033[m\r\n");
			ret = 1;
			goto cleanup;
		}
	}
	mysql_free_result(rs);
	rs = NULL;

	snprintf(sql, sizeof(sql),
			 "SELECT UID, username, p_login, "
			 "(password = SHA2('%s', 256)) AS normal_pass, "
			 "(temp_password = SHA2('%s', 256)) AS temp_pass "
			 "FROM user_list WHERE username = '%s' AND "
			 "(password = SHA2('%s', 256) OR temp_password = SHA2('%s', 256)) AND enable "
			 "FOR UPDATE",
			 password_f, password_f, username_f, password_f, password_f);
	if (mysql_query(db, sql) != 0)
	{
		log_error("Query user_list error: %s", mysql_error(db));
		ret = -1;
		goto cleanup;
	}
	if ((rs = mysql_store_result(db)) == NULL)
	{
		log_error("Get user_list data failed");
		ret = -1;
		goto cleanup;
	}
	if ((row = mysql_fetch_row(rs)))
	{
		BBS_uid = atoi(row[0]);
		strncpy(BBS_username, row[1], sizeof(BBS_username) - 1);
		BBS_username[sizeof(BBS_username) - 1] = '\0';
		int p_login = atoi(row[2]);

		if (row[4] != NULL && atoi(row[4]) != 0) // Login with temporary password
		{
			strncpy(temp_passwd_username, row[1], sizeof(temp_passwd_username) - 1);
			temp_passwd_username[sizeof(temp_passwd_username) - 1] = '\0';
			strncpy(temp_passwd_old, password, sizeof(temp_passwd_old) - 1);
			temp_passwd_old[sizeof(temp_passwd_old) - 1] = '\0';
			temp_passwd_pending = 1;

			mysql_free_result(rs);
			rs = NULL;

			if (mysql_query(db, "COMMIT") != 0)
			{
				log_error("Commit transaction error: %s", mysql_error(db));
				ret = -1;
				goto cleanup;
			}
			in_tx = 0;
			ret = 3;
			goto cleanup;
		}

		mysql_free_result(rs);
		rs = NULL;

		// Read the previous login record for the post-login banner before inserting this one
		snprintf(sql, sizeof(sql),
				 "SELECT login_ip FROM user_login_log WHERE UID = %d "
				 "ORDER BY login_dt DESC, ID DESC LIMIT 1",
				 BBS_uid);
		if (mysql_query(db, sql) != 0)
		{
			log_error("Query previous login log error: %s", mysql_error(db));
			ret = -1;
			goto cleanup;
		}
		if ((rs = mysql_store_result(db)) == NULL)
		{
			log_error("Get previous login log failed");
			ret = -1;
			goto cleanup;
		}
		if ((row = mysql_fetch_row(rs)) != NULL && row[0] != NULL)
		{
			strncpy(BBS_prev_login_ip, row[0], sizeof(BBS_prev_login_ip) - 1);
			BBS_prev_login_ip[sizeof(BBS_prev_login_ip) - 1] = '\0';
		}
		mysql_free_result(rs);
		rs = NULL;

		// Add user login log
		snprintf(sql, sizeof(sql),
				 "INSERT INTO user_login_log(UID, login_dt, login_ip) "
				 "VALUES(%d, NOW(), '%s')",
				 BBS_uid, hostaddr_client);
		if (mysql_query(db, sql) != 0)
		{
			log_error("Insert into user_login_log error: %s", mysql_error(db));
			ret = -1;
			goto cleanup;
		}

		// Commit transaction
		if (mysql_query(db, "COMMIT") != 0)
		{
			log_error("Commit transaction error: %s", mysql_error(db));
			ret = -1;
			goto cleanup;
		}
		in_tx = 0;

		if (p_login == 0)
		{
			prints("\033[1;31m您目前无权登陆...\033[m\r\n");
			ret = 1;
			goto cleanup;
		}
	}
	else
	{
		mysql_free_result(rs);
		rs = NULL;

		snprintf(sql, sizeof(sql),
				 "INSERT INTO user_err_login_log(username, password, login_dt, login_ip) "
				 "VALUES('%s', '%s', NOW(), '%s')",
				 username_f, password_f, hostaddr_client);
		if (mysql_query(db, sql) != 0)
		{
			log_error("Insert into user_err_login_log error: %s", mysql_error(db));
			ret = -1;
			goto cleanup;
		}

		// Commit transaction
		if (mysql_query(db, "COMMIT") != 0)
		{
			log_error("Commit transaction error: %s", mysql_error(db));
			ret = -1;
			goto cleanup;
		}
		in_tx = 0;

		prints("\033[1;31m错误的用户名或密码...\033[m\r\n");
		ret = 1;
		goto cleanup;
	}

	// Set AUTOCOMMIT = 1
	if (mysql_query(db, "SET autocommit=1") != 0)
	{
		log_error("SET autocommit=1 error: %s", mysql_error(db));
		ret = -1;
		goto cleanup;
	}
	autocommit_off = 0;

	ret = load_user_info(db, BBS_uid);

	switch (ret)
	{
	case 0: // Login successfully
		if (!SSH_v2 && checklevel2(&BBS_priv, P_MAN_S))
		{
			prints("\033[1;31m非普通账户必须使用SSH方式登录\033[m\r\n");
			ret = 1;
			goto cleanup;
		}
		break;
	case -1: // Load data error
		prints("\033[1;31m读取用户数据错误...\033[m\r\n");
		ret = -1;
		goto cleanup;
	case -2: // Enforce update user agreement
		if (!SSH_v2 && checklevel2(&BBS_priv, P_MAN_S))
		{
			prints("\033[1;31m非普通账户必须使用SSH方式登录\033[m\r\n");
			ret = 1;
			goto cleanup;
		}
		ret = 2;
		goto cleanup;
	case -3: // Dead
		prints("\033[1;31m很遗憾，您已经永远离开了我们的世界！\033[m\r\n");
		ret = 1;
		goto cleanup;
	default:
		ret = -2;
		goto cleanup;
	}

	if (user_mail_watermark_load(db) < 0)
	{
		log_error("user_mail_watermark_load(uid=%d) error", BBS_priv.uid);
	}

	snprintf(sql, sizeof(sql),
			 "UPDATE user_pubinfo SET visit_count = visit_count + 1, "
			 "last_login_dt = NOW() WHERE UID = %d",
			 BBS_uid);
	if (mysql_query(db, sql) != 0)
	{
		log_error("Update user_pubinfo error: %s", mysql_error(db));
		ret = -1;
		goto cleanup;
	}

	if (user_online_add(db) != 0)
	{
		ret = -1;
		goto cleanup;
	}

	BBS_last_access_tm = BBS_login_tm = time(NULL);

	// Set user tz to process env
	if (BBS_user_tz[0] != '\0')
	{
		user_tz_env[0] = ':';
		strncpy(user_tz_env + 1, BBS_user_tz, sizeof(user_tz_env) - 2);
		user_tz_env[sizeof(user_tz_env) - 1] = '\0';

		if (setenv("TZ", user_tz_env, 1) == -1)
		{
			log_error("setenv(TZ = %s) error %d", user_tz_env, errno);
			ret = -3;
			goto cleanup;
		}

		tzset();
	}

cleanup:
	mysql_free_result(rs);
	if (autocommit_off)
	{
		if (in_tx)
		{
			(void)mysql_query(db, "ROLLBACK");
		}
		(void)mysql_query(db, "SET autocommit=1");
	}

	return ret;
}

int load_user_info(MYSQL *db, int BBS_uid)
{
	MYSQL_RES *rs = NULL;
	MYSQL_ROW row;
	char sql[SQL_SHORT_BUFFER_LEN];
	int life;
	time_t last_login_dt;
	int ret = 0;

	snprintf(sql, sizeof(sql),
			 "SELECT life, UNIX_TIMESTAMP(last_login_dt), user_timezone, exp, nickname, visit_count "
			 "FROM user_pubinfo WHERE UID = %d",
			 BBS_uid);
	if (mysql_query(db, sql) != 0)
	{
		log_error("Query user_pubinfo error: %s", mysql_error(db));
		ret = -1;
		goto cleanup;
	}
	if ((rs = mysql_store_result(db)) == NULL)
	{
		log_error("Get user_pubinfo data failed");
		ret = -1;
		goto cleanup;
	}
	if ((row = mysql_fetch_row(rs)))
	{
		life = (row[0] == NULL ? 0 : atoi(row[0]));
		last_login_dt = db_row_time(row[1]); // Never signed in
		BBS_prev_login_tm = last_login_dt;
		BBS_visit_count = (row[5] == NULL ? 0 : atoi(row[5])) + 1;

		strncpy(BBS_user_tz, (row[2] == NULL ? "" : row[2]), sizeof(BBS_user_tz) - 1);
		BBS_user_tz[sizeof(BBS_user_tz) - 1] = '\0';

		BBS_user_exp = (row[3] == NULL ? 0 : atoi(row[3]));

		strncpy(BBS_nickname, (row[4] == NULL ? "" : row[4]), sizeof(BBS_nickname));
		BBS_nickname[sizeof(BBS_nickname) - 1] = '\0';
	}
	else
	{
		ret = -1; // Data not found
		goto cleanup;
	}
	mysql_free_result(rs);
	rs = NULL;

	if (last_login_dt != 0 &&										// An account that never signed in cannot have expired
		life != 333 && life != 365 && life != 666 && life != 999 && // Not immortal
		time(NULL) - last_login_dt > 60 * 60 * 24 * life)
	{
		ret = -3; // Dead
		goto cleanup;
	}

	if (load_priv(db, &BBS_priv, BBS_uid) != 0)
	{
		ret = -1; // Data not found
		goto cleanup;
	}

	if (last_login_dt < BBS_eula_tm)
	{
		ret = -2; // require update agreement first
		goto cleanup;
	}

cleanup:
	mysql_free_result(rs);

	return ret;
}

int load_guest_info_db(MYSQL *db)
{
	int ret = 0;

	if (db == NULL)
	{
		return -1;
	}

	strncpy(BBS_username, "guest", sizeof(BBS_username) - 1);
	BBS_username[sizeof(BBS_username) - 1] = '\0';

	BBS_user_exp = 0;

	strncpy(BBS_nickname, "Guest", sizeof(BBS_nickname));
	BBS_nickname[sizeof(BBS_nickname) - 1] = '\0';

	BBS_visit_count = 0;
	BBS_prev_login_tm = 0;
	BBS_prev_login_ip[0] = '\0';

	if (load_priv(db, &BBS_priv, 0) != 0)
	{
		ret = -1;
		goto cleanup;
	}

	if (user_online_add(db) != 0)
	{
		ret = -1;
		goto cleanup;
	}

	BBS_last_access_tm = BBS_login_tm = time(NULL);

cleanup:
	return ret;
}

int user_online_add(MYSQL *db)
{
	char sql[SQL_SHORT_BUFFER_LEN];

	snprintf(sql, sizeof(sql),
			 "INSERT INTO visit_log(dt, IP) VALUES(NOW(), '%s')",
			 hostaddr_client);
	if (mysql_query(db, sql) != 0)
	{
		log_error("Add visit log error: %s", mysql_error(db));
		return -1;
	}

	if (user_online_del(db) != 0)
	{
		return -2;
	}

	snprintf(sql, sizeof(sql),
			 "INSERT INTO user_online(SID, UID, ip, current_action, login_tm, last_tm) "
			 "VALUES('Telnet_Process_%d', %d, '%s', 'LOGIN', NOW(), NOW())",
			 getpid(), BBS_priv.uid, hostaddr_client);
	if (mysql_query(db, sql) != 0)
	{
		log_error("Add user_online error: %s", mysql_error(db));
		return -3;
	}

	return 0;
}

int user_online_del(MYSQL *db)
{
	char sql[SQL_SHORT_BUFFER_LEN];

	snprintf(sql, sizeof(sql),
			 "DELETE FROM user_online WHERE SID = 'Telnet_Process_%d'",
			 getpid());
	if (mysql_query(db, sql) != 0)
	{
		log_error("Delete user_online error: %s", mysql_error(db));
		return -1;
	}

	return 0;
}

int user_online_exp(MYSQL *db)
{
	char sql[SQL_SHORT_BUFFER_LEN];

	// +1 exp for every 5 minutes online since last logout
	// but at most 24 hours worth of exp can be gained in Telnet session
	snprintf(sql, sizeof(sql),
			 "UPDATE user_pubinfo SET exp = exp + FLOOR(LEAST(TIMESTAMPDIFF("
			 "SECOND, GREATEST(last_login_dt, IF(last_logout_dt IS NULL, last_login_dt, last_logout_dt)), NOW()"
			 ") / 60 / 5, 12 * 24)), last_logout_dt = NOW() "
			 "WHERE UID = %d",
			 BBS_priv.uid);
	if (mysql_query(db, sql) != 0)
	{
		log_error("Update user_pubinfo error: %s", mysql_error(db));
		return -1;
	}

	return 0;
}

int user_online_update_db(MYSQL *db, const char *action)
{
	char sql[SQL_SHORT_BUFFER_LEN];
	char action_f[BBS_current_action_max_len * 2 + 1];
	time_t now = time(NULL);
	int action_due;
	int mail_due;
	int ret = 0;

	action_due = !((action == NULL || strcmp(BBS_current_action, action) == 0) &&
				   now - BBS_current_action_tm < BBS_current_action_refresh_interval);
	mail_due = (now - BBS_mail_check_tm >= BBS_mail_check_interval);

	if (!action_due && !mail_due) // No change
	{
		return 0;
	}

	if (action_due)
	{
		if (action != NULL)
		{
			strncpy(BBS_current_action, action, sizeof(BBS_current_action) - 1);
			BBS_current_action[sizeof(BBS_current_action) - 1] = '\0';
		}

		BBS_current_action_tm = now;
	}

	if (mail_due)
	{
		BBS_mail_check_tm = now;
		if (user_mail_notify_sync(0, 0) < 0)
		{
			return -3;
		}
		ret = 1;
	}

	if (action_due)
	{
		if (db == NULL)
		{
			log_error("db_open() error");
			return -1;
		}

		// The action is a section name for most of the callers, text a user picks when the section
		// is created, so it cannot be placed between the string quotes as it stands
		db_escape_string(db, action_f, sizeof(action_f), BBS_current_action,
						 strnlen(BBS_current_action, sizeof(BBS_current_action)));

		snprintf(sql, sizeof(sql),
				 "UPDATE user_online SET current_action = '%s', last_tm = NOW() "
				 "WHERE SID = 'Telnet_Process_%d'",
				 action_f, getpid());
		if (mysql_query(db, sql) != 0)
		{
			log_error("Update user_online error: %s", mysql_error(db));
			return -2;
		}

		ret = 1;
	}

	return ret;
}

int backend_leafok_user_online_update(const char *action)
{
	MYSQL *db = NULL;
	int ret;
	time_t now = time(NULL);
	int action_due = !((action == NULL || strcmp(BBS_current_action, action) == 0) &&
					   now - BBS_current_action_tm < BBS_current_action_refresh_interval);

	if (action_due)
	{
		db = db_open();
		if (db == NULL)
		{
			log_error("db_open() error");
			return -1;
		}
	}

	ret = user_online_update_db(db, action);

	if (db != NULL)
	{
		mysql_close(db);
	}

	return ret;
}

int user_update_agreement(void)
{
	MYSQL *db = NULL;
	char sql[SQL_SHORT_BUFFER_LEN];
	int ch;
	int ret = 0;

	clearscr();
	moveto(2, 1);
	prints("尊敬的用户：");
	moveto(3, 1);
	prints("    本站的《用户许可协议》已更新，您必须在仔细阅读并接受后，才能继续使用本站提供的服务。");
	press_any_key();

	clearscr();
	display_file(DATA_EULA, 1);

	while (!SYS_server_exit)
	{
		clearscr();
		moveto(2, 1);

		ch = press_any_key_ex("您是否接受本站的《用户许可协议》? (A)接受, (D)拒绝, (R)再看看协议 [D]", 60);
		switch (toupper(ch))
		{
		case KEY_NULL:
			return -1;
		case KEY_TIMEOUT:
		case CR:
		case 'D':
			moveto(3, 1);
			prints("您已拒绝《用户许可协议》，再见！");
			press_any_key();
			return 0;
		case 'R':
			clearscr();
			display_file(DATA_EULA, 1);
			continue;
		case 'A':
			db = db_open();
			if (db == NULL)
			{
				ret = -1;
				goto cleanup;
			}

			snprintf(sql, sizeof(sql),
					 "UPDATE user_pubinfo SET visit_count = visit_count + 1, "
					 "last_login_dt = NOW() WHERE UID = %d",
					 BBS_priv.uid);
			if (mysql_query(db, sql) != 0)
			{
				log_error("Update user_pubinfo error: %s", mysql_error(db));
				ret = -1;
				goto cleanup;
			}

			mysql_close(db);
			db = NULL;

			moveto(3, 1);
			prints("您已接受《用户许可协议》，请重新登陆。");
			press_any_key();
			return 1;
		default:
			continue;
		}

		break;
	}

cleanup:
	mysql_close(db);

	return ret;
}

int backend_leafok_login(void)
{
	MYSQL *db;
	char msg[LINE_BUFFER_LEN];

	db = db_open();
	if (db == NULL)
	{
		log_error("db_open() error");
		return -1;
	}

	if (SSH_v2)
	{
		if (user_password_change_required())
		{
			user_change_temp_password();
			mysql_close(db);
			return -1;
		}
		if (BBS_register_pending)
		{
			BBS_register_pending = 0;
			user_register();
			mysql_close(db);
			return -1;
		}
		snprintf(msg, sizeof(msg), "\033[1m%s 欢迎使用ssh方式访问 \033[1;33m按任意键继续...\033[m", BBS_username);
		press_any_key_ex(msg, 60);
	}
	else if (bbs_login_db(db) < 0)
	{
		mysql_close(db);
		return -1;
	}

	if (leafok_session_db != NULL)
	{
		mysql_close(leafok_session_db);
	}
	leafok_session_db = db;
	return 0;
}

int backend_leafok_session_load(void)
{
	MYSQL *db = leafok_session_db;

	if (db == NULL)
	{
		log_error("leafok session database is not connected");
		return -1;
	}

	// Load article view log
	if (article_view_log_load_db(db, BBS_priv.uid, &BBS_article_view_log, 0) < 0)
	{
		log_error("article_view_log_load() error");
		return -1;
	}

	// Load article favorite
	if (article_favor_load_db(db, BBS_priv.uid, &BBS_article_favor, 0) < 0)
	{
		log_error("article_favor_load() error");
		return -1;
	}

	// Load section favorite
	if (section_favor_load_db(db, BBS_priv.uid, &BBS_section_favor, 0) < 0)
	{
		log_error("section_favor_load() error");
		return -1;
	}

	// Load user friends
	if (user_friend_load_db(db, BBS_priv.uid, &BBS_user_friend, 0) < 0)
	{
		log_error("user_friend_load() error");
		return -1;
	}

	if (user_online_update_db(db, "MENU") < 0)
	{
		log_error("user_online_update_db(MENU) error");
	}

	mysql_close(db);
	leafok_session_db = NULL;
	return 0;
}

int backend_leafok_session_save(void)
{
	MYSQL *db;

	db = db_open();
	if (db == NULL)
	{
		log_error("db_open() error");
		return -1;
	}

	if (user_online_exp(db) < 0)
	{
		log_error("user_online_exp() error");
	}

	// Save incremental article view log
	if (article_view_log_save_inc_db(db, &BBS_article_view_log) < 0)
	{
		log_error("article_view_log_save_inc() error");
	}

	// Save incremental article favorite
	if (article_favor_save_inc_db(db, &BBS_article_favor) < 0)
	{
		log_error("article_favor_save_inc() error");
	}

	// Save incremental section favorite
	if (section_favor_save_inc_db(db, &BBS_section_favor) < 0)
	{
		log_error("section_favor_save_inc() error");
	}

	// Save incremental user friends
	if (user_friend_save_inc_db(db, &BBS_user_friend) < 0)
	{
		log_error("user_friend_save_inc() error");
	}

	mysql_close(db);
	return 0;
}

void backend_leafok_session_cleanup(void)
{
	MYSQL *db = leafok_session_db;
	int own_db = 0;

	if (db == NULL)
	{
		db = db_open();
		own_db = 1;
	}
	if (db == NULL)
	{
		return;
	}

	if (user_online_del(db) < 0)
	{
		log_error("user_online_del() error");
	}

	mysql_close(db);
	if (!own_db)
	{
		leafok_session_db = NULL;
	}
}

int backend_leafok_update_agreement(void)
{
	return user_update_agreement();
}

int backend_leafok_ssh_auth(const char *username, const char *password)
{
	int ret;

	if (leafok_ssh_db == NULL)
	{
		leafok_ssh_db = db_open();
	}
	if (leafok_ssh_db == NULL)
	{
		return -1;
	}

	if (strcmp(username, "guest") == 0)
	{
		ret = load_guest_info_db(leafok_ssh_db);
	}
	else
	{
		ret = check_user_db(leafok_ssh_db, username, password);
		if (ret == 3) // Temporary password must be changed before login
		{
			ret = 0;
		}
		else if (ret == 2) // Enforce update user agreement
		{
			BBS_update_eula = 1;
			ret = 0;
		}
	}

	if (ret < 0)
	{
		mysql_close(leafok_ssh_db);
		leafok_ssh_db = NULL;
	}

	return ret;
}

void backend_leafok_ssh_cleanup(void)
{
	if (leafok_ssh_db != NULL)
	{
		mysql_close(leafok_ssh_db);
		leafok_ssh_db = NULL;
	}
}
