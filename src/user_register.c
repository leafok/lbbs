/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * user_register
 *   - terminal user registration
 *
 * Copyright (C) 2004-2005, 2025-2026  Ling YE <leaflet@leafok.com>
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "bbs.h"
#include "common.h"
#include "database.h"
#include "deny_reg.h"
#include "io.h"
#include "log.h"
#include "screen.h"
#include "str_process.h"
#include "user_register.h"
#include <ctype.h>
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <mysql.h>

enum user_register_constant_t
{
	USER_REG_PASSWORD_LEN = 10,
	USER_REG_MAX_USER_PER_EMAIL = 3,
	USER_REG_COL = 5,
	USER_REG_ROW_USERNAME = 6,
	USER_REG_FIELD_STEP = 2,
};

enum user_register_field_t
{
	USER_REG_FIELD_USERNAME = 0,
	USER_REG_FIELD_NICKNAME,
	USER_REG_FIELD_REALNAME,
	USER_REG_FIELD_GENDER,
	USER_REG_FIELD_GENDER_PUB,
	USER_REG_FIELD_EMAIL,
	USER_REG_FIELD_BIRTHDAY,
	USER_REG_FIELD_QQ,
	USER_REG_FIELD_COUNT
};

struct user_reg_form_t
{
	char username[BBS_username_max_len + 1];
	char nickname[BBS_nickname_max_len + 1];
	char realname[64];
	char gender;
	char gender_pub_text[2];
	int gender_pub;
	char email[31];
	char birthday[11];
	int year;
	int month;
	int day;
	char qq[12];
};
typedef struct user_reg_form_t USER_REG_FORM;

struct user_reg_errors_t
{
	unsigned int mask;
	char field[USER_REG_FIELD_COUNT][LINE_BUFFER_LEN];
	char general[LINE_BUFFER_LEN];
};
typedef struct user_reg_errors_t USER_REG_ERRORS;

int BBS_register_pending = 0;

static void reg_trim(char *s)
{
	char *p = s;
	size_t len;

	while (*p != '\0' && isspace((unsigned char)*p))
	{
		p++;
	}
	if (p != s)
	{
		memmove(s, p, strlen(p) + 1);
	}

	len = strlen(s);
	while (len > 0 && isspace((unsigned char)s[len - 1]))
	{
		s[--len] = '\0';
	}
}

static void reg_escape(MYSQL *db, char *dst, size_t dst_size, const char *src)
{
	size_t len;

	len = db_escape_string(db, dst, dst_size, src, strlen(src));
	dst[len] = '\0';
}

static int reg_valid_date(int year, int month, int day)
{
	static const int mdays[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
	int max_day;

	if (year < 1 || month < 1 || month > 12 || day < 1)
	{
		return 0;
	}
	max_day = mdays[month - 1];
	if (month == 2 && ((year % 4 == 0 && year % 100 != 0) || year % 400 == 0))
	{
		max_day = 29;
	}
	return (day <= max_day);
}

static int reg_generate_password(char *password, size_t len)
{
	static const char charset[] = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz";
	FILE *fp;
	unsigned char byte;
	size_t i;

	if (password == NULL || len == 0)
	{
		log_error("NULL pointer error");
		return -1;
	}

	if ((fp = fopen("/dev/urandom", "rb")) == NULL)
	{
		log_error("fopen(/dev/urandom) error: %d", errno);
		return -2;
	}

	for (i = 0; i < len;)
	{
		if (fread(&byte, 1, 1, fp) != 1)
		{
			log_error("fread(/dev/urandom) error: %d", errno);
			fclose(fp);
			return -2;
		}
		// 62 * 4 = 248: reject the upper 8 values to avoid modulo bias
		if (byte >= 248)
		{
			continue;
		}
		password[i++] = charset[byte % 62];
	}
	password[len] = '\0';

	fclose(fp);
	return 0;
}

static void reg_clear_errors(USER_REG_ERRORS *p_err)
{
	p_err->mask = 0;
	p_err->general[0] = '\0';
}

static void reg_set_error(USER_REG_ERRORS *p_err, const char *msg)
{
	snprintf(p_err->general, sizeof(p_err->general), "%s", msg);
}

static void reg_set_field_error(USER_REG_ERRORS *p_err, int field, const char *msg)
{
	p_err->mask |= (1u << field);
	snprintf(p_err->field[field], sizeof(p_err->field[0]), "%s", msg);
}

static int reg_field_row(int field)
{
	return USER_REG_ROW_USERNAME + field * USER_REG_FIELD_STEP;
}

static void reg_show_field_errors(const USER_REG_ERRORS *p_err)
{
	int field;

	for (field = 0; field < USER_REG_FIELD_COUNT; field++)
	{
		moveto(reg_field_row(field) + 1, USER_REG_COL);
		clrtoeol();
		if ((p_err->mask & (1u << field)) != 0)
		{
			prints("\033[1;31m%s\033[m", p_err->field[field]);
		}
	}
	iflush();
}

static void reg_prompt_error(int row, const char *err)
{
	moveto(row + 1, USER_REG_COL);
	clrtoeol();
	if (err != NULL)
	{
		prints("\033[1;31m%s\033[m", err);
	}
	iflush();
}

static int reg_prompt_text(int row, char *prompt, char *buf, size_t size, int max_len)
{
	int len;

	len = get_data(row, USER_REG_COL, prompt, buf, (int)size, max_len);
	if (len < 0)
	{
		return -1;
	}
	reg_trim(buf);
	return 0;
}

static int reg_prompt_username(char *username, size_t size)
{
	int row = reg_field_row(USER_REG_FIELD_USERNAME);

	while (!SYS_server_exit)
	{
		if (reg_prompt_text(row, "用户名: ", username, size, BBS_username_max_len) < 0)
		{
			return -1;
		}
		if (check_deny_reg_regex(DENY_REG_REGEX_USERNAME, username) != 1)
		{
			reg_prompt_error(row, "不符合格式要求");
			continue;
		}
		if (check_deny_reg(username) != 0)
		{
			reg_prompt_error(row, "用户名不可用");
			continue;
		}
		reg_prompt_error(row, NULL);
		return 0;
	}
	return -1;
}

static int reg_prompt_nickname(char *buf, size_t size)
{
	int row = reg_field_row(USER_REG_FIELD_NICKNAME);
	const char *p;

	while (!SYS_server_exit)
	{
		if (reg_prompt_text(row, "昵称: ", buf, size, BBS_nickname_max_len / 2) < 0)
		{
			return -1;
		}
		if (buf[0] == '\0' || str_length_mode(buf, 0, STR_WIDTH_MODE_WIDEST) > 20)
		{
			reg_prompt_error(row, "不符合格式要求");
			continue;
		}
		for (p = buf; *p != '\0'; p++)
		{
			if (isspace((unsigned char)*p))
			{
				break;
			}
		}
		if (*p != '\0')
		{
			reg_prompt_error(row, "不符合格式要求");
			continue;
		}
		if (check_deny_reg(buf) != 0)
		{
			reg_prompt_error(row, "昵称不可用");
			continue;
		}
		reg_prompt_error(row, NULL);
		return 0;
	}
	return -1;
}

static int reg_prompt_realname(char *buf, size_t size)
{
	int row = reg_field_row(USER_REG_FIELD_REALNAME);

	while (!SYS_server_exit)
	{
		if (reg_prompt_text(row, "姓名: ", buf, size, 10) < 0)
		{
			return -1;
		}
		if (buf[0] == '\0' || strpbrk(buf, "\t\r\n") != NULL ||
			str_length_mode(buf, 0, STR_WIDTH_MODE_WIDEST) > 10)
		{
			reg_prompt_error(row, "不符合格式要求");
			continue;
		}
		reg_prompt_error(row, NULL);
		return 0;
	}
	return -1;
}

static int reg_prompt_email(char *buf, size_t size)
{
	int row = reg_field_row(USER_REG_FIELD_EMAIL);

	while (!SYS_server_exit)
	{
		if (reg_prompt_text(row, "邮件地址: ", buf, size, 30) < 0)
		{
			return -1;
		}
		if (strlen(buf) > 30 || check_deny_reg_regex(DENY_REG_REGEX_EMAIL, buf) != 1)
		{
			reg_prompt_error(row, "不符合格式要求");
			continue;
		}
		reg_prompt_error(row, NULL);
		return 0;
	}
	return -1;
}

static int reg_prompt_qq(char *buf, size_t size)
{
	int row = reg_field_row(USER_REG_FIELD_QQ);

	while (!SYS_server_exit)
	{
		if (reg_prompt_text(row, "QQ号码(可留空): ", buf, size, 11) < 0)
		{
			return -1;
		}
		if (buf[0] != '\0' && check_deny_reg_regex(DENY_REG_REGEX_QQ, buf) != 1)
		{
			reg_prompt_error(row, "不符合格式要求");
			continue;
		}
		reg_prompt_error(row, NULL);
		return 0;
	}
	return -1;
}

static int reg_prompt_gender(char *gender)
{
	int row = reg_field_row(USER_REG_FIELD_GENDER);
	char buf[2] = "";
	unsigned char ch;

	if (*gender != '\0')
	{
		buf[0] = *gender;
	}
	while (!SYS_server_exit)
	{
		if (reg_prompt_text(row, "性别(M-男/F-女): ", buf, sizeof(buf), 1) < 0)
		{
			return -1;
		}
		ch = (unsigned char)toupper((unsigned char)buf[0]);
		if (buf[0] != '\0' && buf[1] == '\0' && (ch == 'M' || ch == 'F'))
		{
			*gender = (char)ch;
			reg_prompt_error(row, NULL);
			return 0;
		}
		reg_prompt_error(row, "未指定性别");
	}
	return -1;
}

static int reg_prompt_gender_pub(USER_REG_FORM *p_form)
{
	int row = reg_field_row(USER_REG_FIELD_GENDER_PUB);
	unsigned char ch;

	while (!SYS_server_exit)
	{
		if (reg_prompt_text(row, "公开性别?(Y/n) ", p_form->gender_pub_text,
							sizeof(p_form->gender_pub_text), 1) < 0)
		{
			return -1;
		}
		ch = (unsigned char)toupper((unsigned char)p_form->gender_pub_text[0]);
		if (p_form->gender_pub_text[0] != '\0' && p_form->gender_pub_text[1] == '\0' &&
			(ch == 'Y' || ch == 'N'))
		{
			p_form->gender_pub = (ch == 'Y' ? 1 : 0);
			reg_prompt_error(row, NULL);
			return 0;
		}
		reg_prompt_error(row, "不符合格式要求");
	}
	return -1;
}

static int reg_prompt_birthday(USER_REG_FORM *p_form)
{
	int row = reg_field_row(USER_REG_FIELD_BIRTHDAY);
	int year;
	int month;
	int day;
	char extra;
	time_t now;
	struct tm tm_now;
	long long birthday_key;
	long long cutoff_key;

	while (!SYS_server_exit)
	{
		if (reg_prompt_text(row, "出生日期(YYYY-MM-DD): ", p_form->birthday,
							sizeof(p_form->birthday), 10) < 0)
		{
			return -1;
		}
		if (sscanf(p_form->birthday, "%d-%d-%d%c", &year, &month, &day, &extra) != 3 ||
			!reg_valid_date(year, month, day))
		{
			reg_prompt_error(row, "非法日期");
			continue;
		}
		now = time(NULL);
		localtime_r(&now, &tm_now);
		birthday_key = (long long)year * 10000 + month * 100 + day;
		cutoff_key = (long long)(tm_now.tm_year + 1900 - 16) * 10000 +
					 (tm_now.tm_mon + 1) * 100 + tm_now.tm_mday;
		if (birthday_key > cutoff_key)
		{
			reg_prompt_error(row, "需年满16周岁才能使用本站服务");
			continue;
		}
		p_form->year = year;
		p_form->month = month;
		p_form->day = day;
		reg_prompt_error(row, NULL);
		return 0;
	}
	return -1;
}

static int user_register_collect(USER_REG_FORM *p_form, unsigned int mask)
{
	if ((mask & (1u << USER_REG_FIELD_USERNAME)) != 0 && reg_prompt_username(p_form->username, sizeof(p_form->username)) < 0)
	{
		return -1;
	}
	if ((mask & (1u << USER_REG_FIELD_NICKNAME)) != 0 && reg_prompt_nickname(p_form->nickname, sizeof(p_form->nickname)) < 0)
	{
		return -1;
	}
	if ((mask & (1u << USER_REG_FIELD_REALNAME)) != 0 && reg_prompt_realname(p_form->realname, sizeof(p_form->realname)) < 0)
	{
		return -1;
	}
	if ((mask & (1u << USER_REG_FIELD_GENDER)) != 0 && reg_prompt_gender(&p_form->gender) < 0)
	{
		return -1;
	}
	if ((mask & (1u << USER_REG_FIELD_GENDER_PUB)) != 0 && reg_prompt_gender_pub(p_form) < 0)
	{
		return -1;
	}
	if ((mask & (1u << USER_REG_FIELD_EMAIL)) != 0 && reg_prompt_email(p_form->email, sizeof(p_form->email)) < 0)
	{
		return -1;
	}
	if ((mask & (1u << USER_REG_FIELD_BIRTHDAY)) != 0 && reg_prompt_birthday(p_form) < 0)
	{
		return -1;
	}
	if ((mask & (1u << USER_REG_FIELD_QQ)) != 0 && reg_prompt_qq(p_form->qq, sizeof(p_form->qq)) < 0)
	{
		return -1;
	}

	return 0;
}

static int user_register_accept_eula(void)
{
	int ch;

	clearscr();
	moveto(2, 1);
	prints("填写注册单前，请仔细阅读并接受本站的《用户许可协议》。");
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
			return 0;
		case 'R':
			clearscr();
			display_file(DATA_EULA, 1);
			continue;
		case 'A':
			return 1;
		default:
			continue;
		}
	}

	return -1;
}

static int user_register_rollback(MYSQL *db)
{
	if (db != NULL)
	{
		if (mysql_query(db, "ROLLBACK") != 0)
		{
			log_error("Rollback registration error: %s", mysql_error(db));
		}
	}
	return -1;
}

static int user_register_submit(const USER_REG_FORM *p_form, USER_REG_ERRORS *p_err)
{
	MYSQL *db = NULL;
	MYSQL_RES *rs = NULL;
	MYSQL_ROW row;
	char sql[SQL_BUFFER_LEN];
	char username_f[BBS_username_max_len * 2 + 1];
	char nickname_f[BBS_nickname_max_len * 2 + 1];
	char realname_f[128 + 1];
	char email_f[128 + 1];
	char qq_f[32 * 2 + 1];
	char password_f[USER_REG_PASSWORD_LEN * 2 + 1];
	char ip_f[IP_ADDR_LEN * 2 + 1];
	char from_email[31] = "root@localhost";
	char fromname_f[BBS_name_max_len * 2 + 1];
	char fromemail_f[64];
	char toemail_f[64];
	char toname_f[BBS_username_max_len * 2 + 1];
	char subject[BBS_name_max_len + 32];
	char subject_f[sizeof(subject) * 2 + 1];
	char body[2048];
	char body_f[sizeof(body) * 2 + 1];
	char date_str[64];
	char temp_password[USER_REG_PASSWORD_LEN + 1];
	time_t now;
	struct tm tm_now;
	int uid;
	int count;
	int conflict = 0;
	int ret = -2;
	int in_tx = 0;

	reg_clear_errors(p_err);

	if (reg_generate_password(temp_password, USER_REG_PASSWORD_LEN) < 0)
	{
		reg_set_error(p_err, "内部错误，请稍后再试");
		return -2;
	}

	if ((db = db_open()) == NULL)
	{
		log_error("db_open() error");
		reg_set_error(p_err, "内部错误，请稍后再试");
		return -2;
	}

	if (mysql_query(db, "SET autocommit=0") != 0 || mysql_query(db, "BEGIN") != 0)
	{
		log_error("Begin registration transaction error: %s", mysql_error(db));
		goto cleanup;
	}
	in_tx = 1;

	reg_escape(db, username_f, sizeof(username_f), p_form->username);
	reg_escape(db, nickname_f, sizeof(nickname_f), p_form->nickname);
	reg_escape(db, realname_f, sizeof(realname_f), p_form->realname);
	reg_escape(db, email_f, sizeof(email_f), p_form->email);
	reg_escape(db, qq_f, sizeof(qq_f), p_form->qq);
	reg_escape(db, ip_f, sizeof(ip_f), hostaddr_client);

	snprintf(sql, sizeof(sql),
			 "SELECT UID FROM user_list WHERE username = '%s' FOR UPDATE",
			 username_f);
	if (mysql_query(db, sql) != 0 || (rs = mysql_store_result(db)) == NULL)
	{
		log_error("Query username error: %s", mysql_error(db));
		goto cleanup;
	}
	count = (mysql_fetch_row(rs) != NULL ? 1 : 0);
	mysql_free_result(rs);
	rs = NULL;
	if (count > 0)
	{
		reg_set_field_error(p_err, USER_REG_FIELD_USERNAME, "用户名已存在");
		conflict = 1;
	}

	snprintf(sql, sizeof(sql),
			 "SELECT UID FROM user_nickname WHERE nickname = '%s' FOR UPDATE",
			 nickname_f);
	if (mysql_query(db, sql) != 0 || (rs = mysql_store_result(db)) == NULL)
	{
		log_error("Query nickname error: %s", mysql_error(db));
		goto cleanup;
	}
	count = (mysql_fetch_row(rs) != NULL ? 1 : 0);
	mysql_free_result(rs);
	rs = NULL;
	if (count > 0)
	{
		reg_set_field_error(p_err, USER_REG_FIELD_NICKNAME, "昵称已存在");
		conflict = 1;
	}

	snprintf(sql, sizeof(sql),
			 "SELECT UID FROM user_pubinfo WHERE email = '%s' FOR UPDATE",
			 email_f);
	if (mysql_query(db, sql) != 0 || (rs = mysql_store_result(db)) == NULL)
	{
		log_error("Query email error: %s", mysql_error(db));
		goto cleanup;
	}
	count = 0;
	while (mysql_fetch_row(rs) != NULL)
	{
		count++;
	}
	mysql_free_result(rs);
	rs = NULL;
	if (count >= USER_REG_MAX_USER_PER_EMAIL)
	{
		reg_set_field_error(p_err, USER_REG_FIELD_EMAIL, "该邮箱的使用次数已超过限制");
		conflict = 1;
	}

	if (conflict)
	{
		user_register_rollback(db);
		in_tx = 0;
		ret = -1;
		goto cleanup;
	}

	reg_escape(db, password_f, sizeof(password_f), temp_password);

	snprintf(sql, sizeof(sql),
			 "INSERT INTO user_list(username, temp_password) VALUES ('%s', SHA2('%s', 256))",
			 username_f, password_f);
	if (mysql_query(db, sql) != 0)
	{
		log_error("Insert user_list error: %s", mysql_error(db));
		goto cleanup;
	}
	uid = (int)mysql_insert_id(db);
	if (uid <= 0)
	{
		log_error("Invalid new user UID %d", uid);
		goto cleanup;
	}

	snprintf(sql, sizeof(sql),
			 "INSERT INTO user_reginfo(UID, name, birthday, signup_dt, signup_ip) "
			 "VALUES (%d, '%s', '%04d-%02d-%02d', NOW(), '%s')",
			 uid, realname_f, p_form->year, p_form->month, p_form->day, ip_f);
	if (mysql_query(db, sql) != 0)
	{
		log_error("Insert user_reginfo error: %s", mysql_error(db));
		goto cleanup;
	}

	snprintf(sql, sizeof(sql),
			 "INSERT INTO user_pubinfo(UID, nickname, email, gender, gender_pub, qq, last_login_dt) "
			 "VALUES (%d, '%s', '%s', '%c', %d, '%s', NOW())",
			 uid, nickname_f, email_f, p_form->gender, p_form->gender_pub, qq_f);
	if (mysql_query(db, sql) != 0)
	{
		log_error("Insert user_pubinfo error: %s", mysql_error(db));
		goto cleanup;
	}

	snprintf(sql, sizeof(sql),
			 "INSERT INTO user_nickname(UID, nickname, begin_dt, begin_reason) "
			 "VALUES (%d, '%s', NOW(), 'R')",
			 uid, nickname_f);
	if (mysql_query(db, sql) != 0)
	{
		log_error("Insert user_nickname error: %s", mysql_error(db));
		goto cleanup;
	}

	snprintf(sql, sizeof(sql),
			 "SELECT IFNULL(email, '') FROM user_pubinfo WHERE UID = %d",
			 BBS_sys_id);
	if (mysql_query(db, sql) == 0 && (rs = mysql_store_result(db)) != NULL)
	{
		if ((row = mysql_fetch_row(rs)) != NULL && row[0] != NULL && row[0][0] != '\0')
		{
			snprintf(from_email, sizeof(from_email), "%s", row[0]);
		}
		mysql_free_result(rs);
		rs = NULL;
	}
	else
	{
		log_error("Query sysop email error: %s", mysql_error(db));
	}

	now = time(NULL);
	localtime_r(&now, &tm_now);
	strftime(date_str, sizeof(date_str), "%Y年%m月%d日", &tm_now);
	snprintf(subject, sizeof(subject), "%s注册确认", BBS_name);
	snprintf(body, sizeof(body),
			 "%s:\n    您好！\n"
			 "    您的临时密码是：  %s  （区分大小写）\n"
			 "    请访问以下链接并在登录时修改密码：\n"
			 "https://%s/bbs/\n\n"
			 "    感谢您的大力支持！\n\n"
			 "%s\n%s\n"
			 "\n（本邮件来自一个无人值守的信箱，请不要回复本邮件。）\n",
			 p_form->username, temp_password, BBS_server, BBS_name, date_str);

	reg_escape(db, fromname_f, sizeof(fromname_f), BBS_name);
	reg_escape(db, fromemail_f, sizeof(fromemail_f), from_email);
	reg_escape(db, toemail_f, sizeof(toemail_f), p_form->email);
	reg_escape(db, toname_f, sizeof(toname_f), p_form->username);
	reg_escape(db, subject_f, sizeof(subject_f), subject);
	reg_escape(db, body_f, sizeof(body_f), body);

	snprintf(sql, sizeof(sql),
			 "INSERT INTO email(fromemail, fromname, toemail, toname, subject, body, set_dt) "
			 "VALUES ('%s', '%s', '%s', '%s', '%s', '%s', NOW())",
			 fromemail_f, fromname_f, toemail_f, toname_f, subject_f, body_f);
	if (mysql_query(db, sql) != 0)
	{
		log_error("Insert registration email error: %s", mysql_error(db));
		goto cleanup;
	}

	if (mysql_query(db, "COMMIT") != 0)
	{
		log_error("Commit registration transaction error: %s", mysql_error(db));
		goto cleanup;
	}
	in_tx = 0;

	log_common("Registered user [%s] (uid=%d)", p_form->username, uid);
	ret = 0;

cleanup:
	if (rs != NULL)
	{
		mysql_free_result(rs);
	}
	if (in_tx)
	{
		user_register_rollback(db);
	}
	if (db != NULL)
	{
		(void)mysql_query(db, "SET autocommit=1");
		mysql_close(db);
	}
	if (ret == -2)
	{
		reg_set_error(p_err, "内部错误，请稍后再试");
	}
	return ret;
}

int user_register(void)
{
	USER_REG_FORM form;
	USER_REG_ERRORS err;
	unsigned int pending_mask = (1u << USER_REG_FIELD_COUNT) - 1;
	time_t now = time(NULL);
	struct tm tm_now;
	int eula_ret;
	int ret;

	memset(&form, 0, sizeof(form));
	form.gender_pub = 1;
	form.gender_pub_text[0] = 'Y';
	form.gender_pub_text[1] = '\0';

	eula_ret = user_register_accept_eula();
	if (eula_ret <= 0)
	{
		if (eula_ret == 0)
		{
			clearscr();
			moveto(2, 1);
			prints("您已拒绝《用户许可协议》，注册取消！");
			press_any_key();
		}
		return -1;
	}

	clearscr();
	moveto(2, USER_REG_COL);
	prints("\033[1;37m新用户注册\033[m");
	moveto(4, USER_REG_COL);
	prints("请填写以下信息");
	iflush();

	localtime_r(&now, &tm_now);
	tm_now.tm_year -= 25;
	strftime(form.birthday, sizeof(form.birthday), "%Y-%m-%d", &tm_now);

	while (!SYS_server_exit)
	{
		if (user_register_collect(&form, pending_mask) != 0)
		{
			return -1;
		}

		reg_clear_errors(&err);
		ret = user_register_submit(&form, &err);
		if (ret == 0)
		{
			moveto(22, 1);
			prints("注册成功，请查收邮件获取初始密码。");
			press_any_key();
			return 0;
		}
		if (ret == -1)
		{
			char confirm_buf[2] = "Y";

			reg_show_field_errors(&err);
			moveto(22, 1);
			clrtoeol();
			if (get_data(22, 1, "是否继续注册(Y/n)? ", confirm_buf, sizeof(confirm_buf), 1) < 0)
			{
				log_error("get_data() error");
				return -1;
			}
			if (confirm_buf[0] == 'n' || confirm_buf[0] == 'N')
			{
				return -1;
			}
			pending_mask = err.mask;
			continue;
		}

		moveto(22, 1);
		prints("\033[1;31m%s\033[m", err.general[0] != '\0' ? err.general : "内部错误，请稍后再试");
		press_any_key();
		return -1;
	}

	return -1;
}
