/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * mail
 *   - user interactive feature to read / send / delete private messages
 *
 * Copyright (C) 2004-2026  Leaflet <leaflet@leafok.com>
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "mail.h"
#include "bbs.h"
#include "bwf.h"
#include "common.h"
#include "database.h"
#include "editor.h"
#include "io.h"
#include "lml.h"
#include "log.h"
#include "link_page.h"
#include "login.h"
#include "screen.h"
#include "section_list.h"
#include "section_list_display.h"
#include "str_process.h"
#include "user_info_display.h"
#include "user_list_display.h"
#include "user_priv.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>

enum mail_box_t
{
	MAIL_BOX_INBOX = 0,
	MAIL_BOX_SENT,
	MAIL_BOX_REPLY,
};

enum mail_ui_constant_t
{
	MAIL_TITLE_INPUT_MAX_LEN = 72,
	MAIL_QUOTE_DEFAULT_LINES = 20,
};

enum mail_list_cmd_t
{
	MAIL_CMD_EXIT = 0,
	MAIL_CMD_READ,
	MAIL_CMD_REPLY,
	MAIL_CMD_DELETE,
	MAIL_CMD_REFRESH,
	MAIL_CMD_CHANGE_PAGE,
	MAIL_CMD_REDRAW,
	MAIL_CMD_HELP,
	MAIL_CMD_COMPOSE,
	MAIL_CMD_SCAN_UNREAD,
	MAIL_CMD_CHANGE_NAME,
	MAIL_CMD_SCAN_USER_BACKWARD,
	MAIL_CMD_SCAN_USER_FORWARD,
	MAIL_CMD_QUERY_USER,
};

struct mail_item_t
{
	int32_t mid;
	int32_t other_uid;
	int32_t article_aid;
	char article_sname[BBS_section_name_max_len + 1];
	char other_username[BBS_username_max_len + 1];
	char other_nickname[BBS_nickname_max_len + 1];
	char subject[MAIL_SUBJECT_BUF_LEN];
	char preview[MAIL_PREVIEW_BUF_LEN];
	time_t send_dt;
	char send_ip[IP_ADDR_LEN];
	int is_new;
};
typedef struct mail_item_t MAIL_ITEM;

struct mail_list_t
{
	MAIL_ITEM *items;
	int count;
	int cap;
};
typedef struct mail_list_t MAIL_LIST;

struct mail_message_t
{
	int32_t mid;
	int32_t from_uid;
	int32_t to_uid;
	char subject[MAIL_SUBJECT_BUF_LEN];
	char *content;
	time_t send_dt;
	char send_ip[IP_ADDR_LEN];
	int is_new;
	char from_username[BBS_username_max_len + 1];
	char from_nickname[BBS_nickname_max_len + 1];
	char to_username[BBS_username_max_len + 1];
	char to_nickname[BBS_nickname_max_len + 1];
};
typedef struct mail_message_t MAIL_MESSAGE;

static const char *MAIL_FOOTER_COLORS[] = {
	"\033[31m",
	"\033[32m",
	"\033[33m",
	"\033[34m",
	"\033[35m",
	"\033[36m",
	"\033[37m",
};

static void mail_copy_str(char *dst, size_t dst_size, const char *src)
{
	if (dst == NULL || dst_size == 0)
	{
		return;
	}

	if (src == NULL)
	{
		dst[0] = '\0';
		return;
	}

	{
		size_t len = strnlen(src, dst_size - 1);
		memcpy(dst, src, len);
		dst[len] = '\0';
	}
}

static void mail_user_label(char *dst, size_t dst_size, const char *username, const char *nickname)
{
	const char *name = (username != NULL && username[0] != '\0' ? username : "已升天用户");

	if (nickname != NULL && nickname[0] != '\0')
	{
		snprintf(dst, dst_size, "%s (%s)", name, nickname);
	}
	else
	{
		snprintf(dst, dst_size, "%s", name);
	}
}

static void mail_prepare_preview(char *dst, size_t dst_size, const char *preview, int width)
{
	char rendered[MAIL_PREVIEW_BUF_LEN * 4];
	int render_len;
	int i;

	if (dst == NULL || dst_size == 0)
	{
		return;
	}

	dst[0] = '\0';
	if (preview == NULL)
	{
		return;
	}

	render_len = lml_render(preview, rendered, sizeof(rendered), width, 0);
	if (render_len < 0)
	{
		log_error("lml_render(preview) error");
		rendered[0] = '\0';
	}
	else
	{
		rendered[render_len] = '\0';
	}
	snprintf(dst, dst_size, "%s", rendered);
	str_filter(dst, 1);
	for (i = 0; dst[i] != '\0'; i++)
	{
		if (dst[i] == '\n' || dst[i] == '\t')
		{
			dst[i] = ' ';
		}
	}
}

static void mail_format_title(char *dst, size_t dst_size, const char *subject, const char *preview, int max_width)
{
	char raw[MAIL_PREVIEW_BUF_LEN];
	char text[MAIL_PREVIEW_BUF_LEN + sizeof("● ")];
	int ellipsis_width;
	int avail_width;
	int eol;
	int display_len;
	int len;
	size_t text_len;
	size_t copy;

	if (dst == NULL || dst_size == 0)
	{
		return;
	}

	raw[0] = '\0';

	if (subject != NULL && subject[0] != '\0')
	{
		snprintf(raw, sizeof(raw), "%s", subject);
		str_filter(raw, 1);
	}
	else if (preview != NULL)
	{
		mail_prepare_preview(raw, sizeof(raw), preview, max_width);
	}

	snprintf(text, sizeof(text), "● %s", raw);

	ellipsis_width = str_length_mode("……", 0, UTF8_fixed_width);
	avail_width = max_width - ellipsis_width;
	if (avail_width < 0)
	{
		avail_width = 0;
	}

	text_len = strnlen(text, sizeof(text) - 1);
	len = split_line_mode(text, avail_width, &eol, &display_len, 0, UTF8_fixed_width);
	if (len < 0)
	{
		len = 0;
	}
	if ((size_t)len > text_len)
	{
		len = (int)text_len;
	}

	copy = (size_t)len;
	if (copy >= sizeof(text))
	{
		copy = sizeof(text) - 1;
	}
	if (copy >= dst_size)
	{
		copy = dst_size - 1;
	}
	memcpy(dst, text, copy);

	if (text[len] != '\0' && copy + sizeof("……") - 1 < dst_size)
	{
		memcpy(dst + copy, "……", sizeof("……") - 1);
		copy += sizeof("……") - 1;
	}
	dst[copy] = '\0';
}

static int mail_list_add(MAIL_LIST *list, const MAIL_ITEM *p_item)
{
	MAIL_ITEM *p_items;
	int new_cap;

	if (list->count >= list->cap)
	{
		new_cap = (list->cap == 0 ? 64 : list->cap * 2);
		p_items = realloc(list->items, (size_t)new_cap * sizeof(MAIL_ITEM));
		if (p_items == NULL)
		{
			log_error("realloc(mail_list) error: OOM");
			return -1;
		}
		list->items = p_items;
		list->cap = new_cap;
	}

	list->items[list->count] = *p_item;
	list->count++;

	return 0;
}

static void mail_list_free(MAIL_LIST *list)
{
	free(list->items);
	list->items = NULL;
	list->count = 0;
	list->cap = 0;
}

static void mail_list_remove(MAIL_LIST *list, int index)
{
	if (index < 0 || index >= list->count)
	{
		return;
	}

	if (index + 1 < list->count)
	{
		memmove(&list->items[index], &list->items[index + 1],
				(size_t)(list->count - index - 1) * sizeof(MAIL_ITEM));
	}
	list->count--;
}

static int mail_list_load(MAIL_LIST *list, int box)
{
	MYSQL *db = NULL;
	MYSQL_RES *rs = NULL;
	MYSQL_ROW row;
	char sql[SQL_BUFFER_LEN];
	const char *other_col;
	const char *owner_col;
	const char *deleted_col;
	MAIL_ITEM item;
	int ret = 0;

	if (list == NULL)
	{
		log_error("NULL pointer error");
		return -1;
	}

	if (box == MAIL_BOX_SENT)
	{
		other_col = "toUID";
		owner_col = "fromUID";
		deleted_col = "s_deleted";
	}
	else
	{
		other_col = "fromUID";
		owner_col = "toUID";
		deleted_col = "deleted";
	}

	if (box == MAIL_BOX_REPLY)
	{
		snprintf(sql, sizeof(sql),
				 "SELECT m.MID, IFNULL(b.UID, 0), IFNULL(b.title, ''), LEFT(m.content, %d), UNIX_TIMESTAMP(m.send_dt), m.send_ip, m.new, "
				 "IFNULL(u.username, ''), IFNULL(p.nickname, ''), IFNULL(b.AID, 0), IFNULL(sc.sname, '') "
				 "FROM bbs_msg m "
				 "LEFT JOIN bbs b ON b.AID = CASE WHEN LOCATE('[article ', m.content) > 0 "
				 "THEN CAST(SUBSTRING_INDEX(SUBSTRING_INDEX(m.content, '[article ', -1), ']', 1) AS UNSIGNED) ELSE 0 END "
				 "LEFT JOIN section_config sc ON sc.SID = b.SID "
				 "LEFT JOIN user_list u ON b.UID = u.UID "
				 "LEFT JOIN user_pubinfo p ON b.UID = p.UID "
				 "WHERE m.type = 'reply' AND m.toUID = %d AND m.deleted = 0 "
				 "ORDER BY m.MID DESC",
				 MAIL_PREVIEW_CHARS, BBS_priv.uid);
	}
	else
	{
		snprintf(sql, sizeof(sql),
				 "SELECT m.MID, m.%s, m.subject, LEFT(m.content, %d), UNIX_TIMESTAMP(m.send_dt), m.send_ip, m.new, "
				 "IFNULL(u.username, ''), IFNULL(p.nickname, '') "
				 "FROM bbs_msg m "
				 "LEFT JOIN user_list u ON m.%s = u.UID "
				 "LEFT JOIN user_pubinfo p ON m.%s = p.UID "
				 "WHERE m.type IN ('private', 'sysop') AND m.%s = %d AND m.%s = 0 "
				 "ORDER BY m.MID DESC",
				 other_col, MAIL_PREVIEW_CHARS, other_col, other_col,
				 owner_col, BBS_priv.uid, deleted_col);
	}

	db = db_open();
	if (db == NULL)
	{
		log_error("db_open() error");
		return -1;
	}

	if (mysql_query(db, sql) != 0)
	{
		log_error("Query mail list error: %s", mysql_error(db));
		mysql_close(db);
		return -1;
	}

	rs = mysql_store_result(db);
	if (rs == NULL)
	{
		log_error("Get mail list failed: %s", mysql_error(db));
		mysql_close(db);
		return -1;
	}

	while ((row = mysql_fetch_row(rs)) != NULL)
	{
		memset(&item, 0, sizeof(item));
		item.mid = (row[0] != NULL ? atoi(row[0]) : 0);
		item.other_uid = (row[1] != NULL ? atoi(row[1]) : 0);
		mail_copy_str(item.subject, sizeof(item.subject), row[2]);
		mail_copy_str(item.preview, sizeof(item.preview), row[3]);
		item.send_dt = db_row_time(row[4]);
		mail_copy_str(item.send_ip, sizeof(item.send_ip), row[5]);
		item.is_new = (row[6] != NULL && atoi(row[6]) != 0 ? 1 : 0);
		mail_copy_str(item.other_username, sizeof(item.other_username), row[7]);
		mail_copy_str(item.other_nickname, sizeof(item.other_nickname), row[8]);
		if (box == MAIL_BOX_REPLY)
		{
			item.article_aid = (row[9] != NULL ? atoi(row[9]) : 0);
			mail_copy_str(item.article_sname, sizeof(item.article_sname), row[10]);
		}

		if (mail_list_add(list, &item) < 0)
		{
			ret = -1;
			break;
		}
	}

	mysql_free_result(rs);
	mysql_close(db);

	return ret;
}

static int mail_list_reload(MAIL_LIST *list, int box)
{
	MAIL_LIST fresh;

	memset(&fresh, 0, sizeof(fresh));
	if (mail_list_load(&fresh, box) < 0)
	{
		mail_list_free(&fresh);
		return -1;
	}

	mail_list_free(list);
	*list = fresh;

	return 0;
}

static int mail_page_count(int item_count, int page_size)
{
	if (page_size <= 0 || item_count <= 0)
	{
		return 0;
	}

	return (item_count + page_size - 1) / page_size;
}

static int mail_page_rows(int item_count, int page_id, int page_size)
{
	int start;
	int rows;

	if (page_size <= 0 || page_id < 0)
	{
		return 0;
	}

	start = page_id * page_size;
	if (start >= item_count)
	{
		return 0;
	}

	rows = item_count - start;
	return (rows > page_size ? page_size : rows);
}

static void mail_clamp_position(const MAIL_LIST *list, int *p_page_id, int *p_selected_index, int page_size)
{
	int page_count;
	int rows;

	if (page_size <= 0)
	{
		page_size = 1;
	}

	page_count = mail_page_count(list->count, page_size);
	if (page_count <= 0)
	{
		*p_page_id = 0;
		*p_selected_index = 0;
		return;
	}

	if (*p_page_id < 0)
	{
		*p_page_id = 0;
	}
	else if (*p_page_id >= page_count)
	{
		*p_page_id = page_count - 1;
	}

	rows = mail_page_rows(list->count, *p_page_id, page_size);
	if (rows <= 0)
	{
		*p_selected_index = 0;
	}
	else if (*p_selected_index < 0)
	{
		*p_selected_index = 0;
	}
	else if (*p_selected_index >= rows)
	{
		*p_selected_index = rows - 1;
	}
}

static const char *mail_box_title(int box)
{
	switch (box)
	{
	case MAIL_BOX_INBOX:
		return "[收件箱]";
	case MAIL_BOX_SENT:
		return "[发件箱]";
	case MAIL_BOX_REPLY:
		return "[回复我的文章]";
	default:
		return "[信件]";
	}
}

static void mail_redraw_top(int box)
{
	show_top(mail_box_title(box), BBS_name, "");
}

static void mail_draw_screen(int box, int display_nickname)
{
	clearscr();
	mail_redraw_top(box);
	moveto(2, 0);
	prints("返回[\033[1;32mESC\033[0;37m] 阅读[\033[1;32mEnter\033[0;37m] "
		   "回复[\033[1;32mR\033[0;37m] 删除[\033[1;32mD\033[0;37m] 刷新[\033[1;32mF5\033[0;37m] "
		   "写信[\033[1;32mCtrl-P\033[0;37m] %s[\033[1;32mn\033[0;37m] 帮助[\033[1;32mH\033[0;37m]",
		   (display_nickname ? "用户名" : "昵称"));
	moveto(3, 0);
	if (box == MAIL_BOX_SENT)
	{
		if (display_nickname)
		{
			prints("\033[44;37m  \033[1;37m 编  号   收信者昵称           日  期  信件标题                               \033[m");
		}
		else
		{
			prints("\033[44;37m  \033[1;37m 编  号   收 信 者     日  期  信件标题                                       \033[m");
		}
	}
	else if (box == MAIL_BOX_REPLY)
	{
		if (display_nickname)
		{
			prints("\033[44;37m  \033[1;37m 编  号   发布者昵称           日  期  信件标题                               \033[m");
		}
		else
		{
			prints("\033[44;37m  \033[1;37m 编  号   发 布 者     日  期  信件标题                                       \033[m");
		}
	}
	else
	{
		if (display_nickname)
		{
			prints("\033[44;37m  \033[1;37m 编  号   发信者昵称           日  期  信件标题                               \033[m");
		}
		else
		{
			prints("\033[44;37m  \033[1;37m 编  号   发 信 者     日  期  信件标题                                       \033[m");
		}
	}
}

static void mail_draw_items(const MAIL_LIST *list, int box, int page_id, int page_size, int selected_index,
							int display_nickname)
{
	const MAIL_ITEM *p_item;
	char str_time[32];
	char title_f[LINE_BUFFER_LEN];
	char display_subject[MAIL_SUBJECT_BUF_LEN];
	char name[64];
	struct tm tm_send;
	int start;
	int rows;
	int title_width;
	int name_width;
	int seq;
	int i;
	time_t tm_now;

	(void)box;
	(void)selected_index;

	clrline(4, screen_rows - 1);

	if (page_size <= 0)
	{
		return;
	}

	time(&tm_now);
	start = page_id * page_size;
	rows = mail_page_rows(list->count, page_id, page_size);
	name_width = (display_nickname ? BBS_nickname_max_len / 2 : BBS_username_max_len);
	title_width = 59 - name_width;

	for (i = 0; i < rows; i++)
	{
		p_item = &list->items[start + i];
		seq = start + i + 1;

		str_time[0] = '\0';
		if (p_item->send_dt > 0)
		{
			localtime_r(&p_item->send_dt, &tm_send);
			if (tm_now - p_item->send_dt < 3600 * 24 * 365)
			{
				strftime(str_time, sizeof(str_time), "%b %e ", &tm_send);
			}
			else
			{
				strftime(str_time, sizeof(str_time), "%m/%Y", &tm_send);
			}
		}

		mail_copy_str(name, sizeof(name),
					  (display_nickname ? p_item->other_nickname : p_item->other_username));
		if (name[0] == '\0')
		{
			mail_copy_str(name, sizeof(name), "已升天用户");
		}

		if (box != MAIL_BOX_REPLY ||
			str_rewrite_reply_title(p_item->subject, display_subject, sizeof(display_subject)) < 0)
		{
			mail_copy_str(display_subject, sizeof(display_subject), p_item->subject);
		}
		mail_format_title(title_f, sizeof(title_f), display_subject, p_item->preview, title_width);

		moveto(4 + i, 1);
		prints("  %s%7d\033[m%c%c %s%*s %s %s%s\033[m",
			   "",
			   seq,
			   ' ',
			   (p_item->is_new ? 'N' : ' '),
			   name,
			   (name_width - str_length(name, 1) > 0 ? name_width - str_length(name, 1) : 0),
			   "",
			   str_time,
			   "",
			   title_f);
	}
}

static int mail_list_select(int total_page, int item_count, int *p_page_id, int *p_selected_index)
{
	int old_page_id = *p_page_id;
	int old_selected_index = *p_selected_index;
	int ch;

	if (item_count > 0 && *p_selected_index >= 0)
	{
		moveto(4 + *p_selected_index, 1);
		outc('>');
		iflush();
	}

	while (!SYS_server_exit)
	{
		ch = igetch(100);

		if (ch != KEY_NULL && ch != KEY_TIMEOUT)
		{
			BBS_last_access_tm = time(NULL);

			if (user_online_update(NULL) < 0)
			{
				log_error("user_online_update(NULL) error");
			}
		}

		switch (ch)
		{
		case KEY_NULL:
			log_debug("KEY_NULL");
		case KEY_ESC:
		case KEY_LEFT:
			return MAIL_CMD_EXIT;
		case KEY_TIMEOUT:
			if (time(NULL) - BBS_last_access_tm >= BBS_max_user_idle_time)
			{
				log_debug("User input timeout");
				return MAIL_CMD_EXIT;
			}
			continue;
		case CR:
		case KEY_RIGHT:
			if (item_count > 0)
			{
				return MAIL_CMD_READ;
			}
			break;
		case 'r':
		case 'R':
			if (item_count > 0)
			{
				return MAIL_CMD_REPLY;
			}
			break;
		case 'd':
		case 'D':
			if (item_count > 0)
			{
				return MAIL_CMD_DELETE;
			}
			break;
		case KEY_F5:
			return MAIL_CMD_REFRESH;
		case Ctrl('P'):
			return MAIL_CMD_COMPOSE;
		case 'h':
		case 'H':
			return MAIL_CMD_HELP;
		case Ctrl('A'):
			if (item_count > 0)
			{
				return MAIL_CMD_QUERY_USER;
			}
			break;
		case 'A':
			if (item_count > 0)
			{
				return MAIL_CMD_SCAN_USER_BACKWARD;
			}
			break;
		case 'a':
			if (item_count > 0)
			{
				return MAIL_CMD_SCAN_USER_FORWARD;
			}
			break;
		case KEY_HOME:
			*p_page_id = 0;
			*p_selected_index = 0;
			break;
		case 'P':
		case KEY_PGUP:
			if (*p_page_id > 0)
			{
				(*p_page_id)--;
				*p_selected_index = screen_list_rows() - 1;
			}
			else
			{
				*p_selected_index = 0;
			}
			break;
		case Ctrl('N'):
			if (item_count > 0)
			{
				return MAIL_CMD_SCAN_UNREAD;
			}
			break;
		case 'n':
			return MAIL_CMD_CHANGE_NAME;
		case KEY_PGDN:
			if (*p_page_id + 1 < total_page)
			{
				(*p_page_id)++;
				*p_selected_index = 0;
			}
			else if (item_count > 0)
			{
				*p_selected_index = item_count - 1;
			}
			break;
		case '$':
		case KEY_END:
			if (total_page > 0)
			{
				*p_page_id = total_page - 1;
			}
			*p_selected_index = screen_list_rows() - 1;
			break;
		case 'k':
		case KEY_UP:
			if (*p_selected_index <= 0)
			{
				if (*p_page_id > 0)
				{
					(*p_page_id)--;
					*p_selected_index = screen_list_rows() - 1;
				}
				else if (ch == KEY_UP || ch == 'k')
				{
					if (total_page > 0)
					{
						*p_page_id = total_page - 1;
					}
					if (item_count > 0)
					{
						*p_selected_index = screen_list_rows() - 1;
					}
				}
			}
			else
			{
				(*p_selected_index)--;
			}
			break;
		case 'j':
		case KEY_DOWN:
			if (*p_selected_index + 1 >= item_count)
			{
				if (*p_page_id + 1 < total_page)
				{
					(*p_page_id)++;
					*p_selected_index = 0;
				}
				else if (ch == KEY_DOWN || ch == 'j')
				{
					*p_page_id = 0;
					*p_selected_index = 0;
				}
			}
			else
			{
				(*p_selected_index)++;
			}
			break;
		case KEY_RESIZE:
			return MAIL_CMD_REDRAW;
		default:
			break;
		}

		if (old_page_id != *p_page_id)
		{
			return MAIL_CMD_CHANGE_PAGE;
		}

		// A wrap or an end-of-list jump can ask for a screen-sized index while this page is
		// shorter; keep the cursor on an existing item on the same page.
		if (item_count > 0)
		{
			if (*p_selected_index < 0)
			{
				*p_selected_index = 0;
			}
			else if (*p_selected_index >= item_count)
			{
				*p_selected_index = item_count - 1;
			}
		}
		else
		{
			*p_selected_index = 0;
		}

		if (item_count > 0 && old_selected_index != *p_selected_index)
		{
			if (old_selected_index >= 0)
			{
				moveto(4 + old_selected_index, 1);
				outc(' ');
			}
			if (*p_selected_index >= 0)
			{
				moveto(4 + *p_selected_index, 1);
				outc('>');
			}
			iflush();

			old_selected_index = *p_selected_index;
		}
	}

	return MAIL_CMD_EXIT;
}

static int mail_message_load(int box, int32_t mid, MAIL_MESSAGE *msg)
{
	MYSQL *db = NULL;
	MYSQL_RES *rs = NULL;
	MYSQL_ROW row;
	char sql[SQL_BUFFER_LEN];
	int ret = 0;

	memset(msg, 0, sizeof(*msg));

	if (box == MAIL_BOX_SENT)
	{
		snprintf(sql, sizeof(sql),
				 "SELECT m.MID, m.fromUID, m.toUID, m.subject, m.content, UNIX_TIMESTAMP(m.send_dt), m.send_ip, m.new, "
				 "IFNULL(fu.username, ''), IFNULL(fp.nickname, ''), IFNULL(tu.username, ''), IFNULL(tp.nickname, '') "
				 "FROM bbs_msg m "
				 "LEFT JOIN user_list fu ON m.fromUID = fu.UID "
				 "LEFT JOIN user_pubinfo fp ON m.fromUID = fp.UID "
				 "LEFT JOIN user_list tu ON m.toUID = tu.UID "
				 "LEFT JOIN user_pubinfo tp ON m.toUID = tp.UID "
				 "WHERE m.MID = %d AND m.type IN ('private', 'sysop') AND m.fromUID = %d AND m.s_deleted = 0 LIMIT 1",
				 mid, BBS_priv.uid);
	}
	else
	{
		snprintf(sql, sizeof(sql),
				 "SELECT m.MID, m.fromUID, m.toUID, m.subject, m.content, UNIX_TIMESTAMP(m.send_dt), m.send_ip, m.new, "
				 "IFNULL(fu.username, ''), IFNULL(fp.nickname, ''), IFNULL(tu.username, ''), IFNULL(tp.nickname, '') "
				 "FROM bbs_msg m "
				 "LEFT JOIN user_list fu ON m.fromUID = fu.UID "
				 "LEFT JOIN user_pubinfo fp ON m.fromUID = fp.UID "
				 "LEFT JOIN user_list tu ON m.toUID = tu.UID "
				 "LEFT JOIN user_pubinfo tp ON m.toUID = tp.UID "
				 "WHERE m.MID = %d AND m.type IN ('private', 'sysop') AND m.toUID = %d AND m.deleted = 0 LIMIT 1",
				 mid, BBS_priv.uid);
	}

	db = db_open();
	if (db == NULL)
	{
		log_error("db_open() error");
		return -1;
	}

	if (mysql_query(db, sql) != 0)
	{
		log_error("Query mail error: %s", mysql_error(db));
		mysql_close(db);
		return -1;
	}

	rs = mysql_store_result(db);
	if (rs == NULL)
	{
		log_error("Get mail failed: %s", mysql_error(db));
		mysql_close(db);
		return -1;
	}

	row = mysql_fetch_row(rs);
	if (row == NULL)
	{
		mysql_free_result(rs);
		mysql_close(db);
		return 0;
	}

	msg->mid = (row[0] != NULL ? atoi(row[0]) : 0);
	msg->from_uid = (row[1] != NULL ? atoi(row[1]) : 0);
	msg->to_uid = (row[2] != NULL ? atoi(row[2]) : 0);
	mail_copy_str(msg->subject, sizeof(msg->subject), row[3]);
	if (row[4] == NULL)
	{
		msg->content = malloc(1);
		if (msg->content != NULL)
		{
			msg->content[0] = '\0';
		}
	}
	else
	{
		size_t len = strlen(row[4]);
		msg->content = malloc(len + 1);
		if (msg->content != NULL)
		{
			memcpy(msg->content, row[4], len + 1);
		}
	}
	if (msg->content == NULL)
	{
		log_error("malloc(mail content) error: OOM");
		mysql_free_result(rs);
		mysql_close(db);
		return -1;
	}
	msg->send_dt = db_row_time(row[5]);
	mail_copy_str(msg->send_ip, sizeof(msg->send_ip), row[6]);
	msg->is_new = (row[7] != NULL && atoi(row[7]) != 0 ? 1 : 0);
	mail_copy_str(msg->from_username, sizeof(msg->from_username), row[8]);
	mail_copy_str(msg->from_nickname, sizeof(msg->from_nickname), row[9]);
	mail_copy_str(msg->to_username, sizeof(msg->to_username), row[10]);
	mail_copy_str(msg->to_nickname, sizeof(msg->to_nickname), row[11]);

	mysql_free_result(rs);
	mysql_close(db);

	return ret + 1;
}

static void mail_message_free(MAIL_MESSAGE *msg)
{
	free(msg->content);
	msg->content = NULL;
}

static int mail_mark_read(int32_t mid)
{
	MYSQL *db;
	char sql[LINE_BUFFER_LEN];

	snprintf(sql, sizeof(sql),
			 "UPDATE bbs_msg SET new = 0 WHERE MID = %d AND toUID = %d AND type IN ('private', 'reply', 'sysop') AND deleted = 0 AND new = 1",
			 mid, BBS_priv.uid);

	db = db_open();
	if (db == NULL)
	{
		log_error("db_open() error");
		return -1;
	}

	if (mysql_query(db, sql) != 0)
	{
		log_error("Mark mail read error: %s", mysql_error(db));
		mysql_close(db);
		return -1;
	}

	mysql_close(db);
	return 0;
}

static int mail_mark_deleted(int box, int32_t mid)
{
	MYSQL *db;
	char sql[LINE_BUFFER_LEN];
	my_ulonglong affected;

	if (box == MAIL_BOX_SENT)
	{
		snprintf(sql, sizeof(sql),
				 "UPDATE bbs_msg SET s_deleted = 1 WHERE MID = %d AND fromUID = %d AND type IN ('private', 'reply', 'sysop') AND s_deleted = 0",
				 mid, BBS_priv.uid);
	}
	else
	{
		snprintf(sql, sizeof(sql),
				 "UPDATE bbs_msg SET deleted = 1 WHERE MID = %d AND toUID = %d AND type IN ('private', 'reply', 'sysop') AND deleted = 0",
				 mid, BBS_priv.uid);
	}

	db = db_open();
	if (db == NULL)
	{
		log_error("db_open() error");
		return -1;
	}

	if (mysql_query(db, sql) != 0)
	{
		log_error("Delete mail error: %s", mysql_error(db));
		mysql_close(db);
		return -1;
	}

	affected = mysql_affected_rows(db);
	mysql_close(db);

	if (affected == (my_ulonglong)-1)
	{
		log_error("Delete mail affected rows error");
		return -1;
	}

	return (affected > 0 ? 1 : 0);
}

static int mail_read_key_handler(int *p_key, DISPLAY_CTX *p_ctx)
{
	switch (*p_key)
	{
	case 0:
		snprintf(p_ctx->msg, sizeof(p_ctx->msg),
				 "| 返回[\033[32m←\033[33m,\033[32mESC\033[33m] | "
				 "回复[\033[32mR\033[33m] | "
				 "移动[\033[32m↑\033[33m/\033[32m↓\033[33m/\033[32mPgUp\033[33m/\033[32mPgDn\033[33m] | "
				 "帮助[\033[32mh\033[33m] |");
		break;
	case KEY_UP:
	case KEY_PGUP:
	case KEY_HOME:
		if (p_ctx->reach_begin)
		{
			*p_key = KEY_UP;
			return 1;
		}
		break;
	case KEY_DOWN:
	case KEY_PGDN:
	case KEY_END:
		if (p_ctx->reach_end)
		{
			*p_key = KEY_DOWN;
			return 1;
		}
		break;
	case 'r':
	case 'R':
		return 1;
	case Ctrl('A'):
		return 1;
	default:
		break;
	}

	return 0;
}

static int mail_render_message(const MAIL_MESSAGE *msg, int cols, char **p_buf, long **p_offsets, long *p_line_total)
{
	char header[4096];
	char footer[4096];
	char str_dt[64];
	char from_label[512];
	char to_label[512];
	char *rendered = NULL;
	char *buf = NULL;
	long *offsets = NULL;
	long render_len;
	size_t header_len;
	size_t body_len;
	size_t footer_len;
	size_t total_len;
	long line_total;
	struct tm tm_send;

	mail_user_label(from_label, sizeof(from_label), msg->from_username, msg->from_nickname);
	mail_user_label(to_label, sizeof(to_label), msg->to_username, msg->to_nickname);

	str_dt[0] = '\0';
	if (msg->send_dt > 0)
	{
		char date_str[32] = "";
		char tz_str[16] = "";
		char tz_fmt[16] = "";

		localtime_r(&msg->send_dt, &tm_send);
		strftime(date_str, sizeof(date_str), "%Y-%m-%d %H:%M:%S", &tm_send);
		if (strftime(tz_str, sizeof(tz_str), "%z", &tm_send) == 0)
		{
			tz_str[0] = '\0';
		}
		str_tz_colon(tz_str, tz_fmt, sizeof(tz_fmt));
		snprintf(str_dt, sizeof(str_dt), "%s (UTC %s)", date_str, tz_fmt);
	}

	snprintf(header, sizeof(header),
			 "发件人: %s\n"
			 "收件人: %s\n"
			 "标  题: %s\n"
			 "发送于: %s\n"
			 "来  源: %s\n\n",
			 from_label, to_label, (msg->subject[0] != '\0' ? msg->subject : "[无]"), str_dt, msg->send_ip);

	snprintf(footer, sizeof(footer),
			 "\n--\n%s※ 来源: %s https://%s [FROM: %s]\033[m\n\n",
			 MAIL_FOOTER_COLORS[(msg->mid >= 0 ? msg->mid % 7 : 0)], BBS_name, BBS_server, msg->send_ip);

	rendered = malloc(ARTICLE_CONTENT_MAX_LEN);
	if (rendered == NULL)
	{
		log_error("malloc(mail render) error: OOM");
		return -1;
	}

	render_len = lml_render((msg->content != NULL ? msg->content : ""), rendered, ARTICLE_CONTENT_MAX_LEN, cols, 0);
	if (render_len < 0)
	{
		log_error("lml_render(mid=%d) error", msg->mid);
		free(rendered);
		return -2;
	}
	body_len = (size_t)render_len;

	header_len = strnlen(header, sizeof(header));
	footer_len = strnlen(footer, sizeof(footer));
	total_len = header_len + body_len + footer_len + 1;
	buf = malloc(total_len);
	offsets = malloc((MAX_SPLIT_FILE_LINES + 1) * sizeof(long));
	if (buf == NULL || offsets == NULL)
	{
		log_error("malloc(mail display buffer) error: OOM");
		free(buf);
		free(offsets);
		free(rendered);
		return -1;
	}

	memcpy(buf, header, header_len);
	memcpy(buf + header_len, rendered, body_len);
	memcpy(buf + header_len + body_len, footer, footer_len);
	buf[header_len + body_len + footer_len] = '\0';
	free(rendered);

	line_total = split_data_lines_mode(buf, cols, offsets, MAX_SPLIT_FILE_LINES + 1, 1, NULL, UTF8_fixed_width);
	if (line_total <= 0)
	{
		free(buf);
		free(offsets);
		return -1;
	}

	*p_buf = buf;
	*p_offsets = offsets;
	*p_line_total = line_total;

	return 0;
}

static int mail_read_item(int box, MAIL_LIST *list, int *p_idx)
{
	MAIL_MESSAGE msg;
	char *buf = NULL;
	long *offsets = NULL;
	long line_total = 0;
	long line_top = 0;
	long line_top_total = 1;
	long line_start;
	int load_ret;
	int display_ret;
	int result = 0;
	int idx;
	int moved;

	if (list == NULL || p_idx == NULL || *p_idx < 0 || *p_idx >= list->count)
	{
		return -1;
	}

	idx = *p_idx;

	for (;;)
	{
		moved = 0;
		load_ret = mail_message_load(box, list->items[idx].mid, &msg);
		if (load_ret <= 0)
		{
			if (load_ret == 0)
			{
				clearscr();
				moveto(1, 1);
				prints("信件不存在或已被删除");
				press_any_key();
			}
			mail_message_free(&msg);
			return -1;
		}

		if (box != MAIL_BOX_SENT && msg.to_uid == BBS_priv.uid && msg.is_new)
		{
			if (mail_mark_read(msg.mid) < 0)
			{
				log_error("mail_mark_read(mid=%d) error", msg.mid);
			}
			else
			{
				msg.is_new = 0;
				list->items[idx].is_new = 0;
			}
		}

		if (user_online_update("VIEW_MAIL") < 0)
		{
			log_error("user_online_update(VIEW_MAIL) error");
		}

		line_top = 0;
		line_top_total = 1;
		result = 0;

		do
		{
			if (mail_render_message(&msg, screen_cols, &buf, &offsets, &line_total) < 0)
			{
				log_error("mail_render_message(mid=%d) error", msg.mid);
				free(buf);
				free(offsets);
				mail_message_free(&msg);
				return -1;
			}

			line_start = 0;
			if (line_top > 0)
			{
				line_start = line_top * line_total / line_top_total;
				line_start = (line_start >= line_total ? (line_total > 0 ? line_total - 1 : 0) : line_start);
			}

			display_ret = display_data_ex(buf, line_total, offsets, 0, mail_read_key_handler, DATA_MAIL_HELP, &line_start);

			if (display_ret == KEY_RESIZE)
			{
				line_top = line_start;
				line_top_total = (line_total > 0 ? line_total : 1);
			}

			free(buf);
			free(offsets);
			buf = NULL;
			offsets = NULL;

			if (display_ret == Ctrl('A'))
			{
				TEXT_META meta;

				text_meta_init(&meta);
				text_meta_extract_articles(&meta, (msg.content != NULL ? msg.content : ""));
				link_page_show(&meta);
				line_top = 0;
				line_top_total = 1;
				display_ret = KEY_RESIZE;
			}
			else if (display_ret == KEY_UP)
			{
				if (idx > 0)
				{
					idx--;
					*p_idx = idx;
					moved = 1;
					break;
				}
				display_ret = KEY_ESC;
			}
			else if (display_ret == KEY_DOWN)
			{
				if (idx + 1 < list->count)
				{
					idx++;
					*p_idx = idx;
					moved = 1;
					break;
				}
				display_ret = KEY_ESC;
			}
		} while (display_ret == KEY_RESIZE && !SYS_server_exit);

		mail_message_free(&msg);

		if (moved && !SYS_server_exit)
		{
			continue;
		}

		if (display_ret == 'r' || display_ret == 'R')
		{
			result = 1;
		}

		return result;
	}
}

static int mail_lookup_recipient_by_uid(int32_t uid, int32_t *p_uid,
										char *p_username, size_t username_size,
										char *p_nickname, size_t nickname_size)
{
	MYSQL *db;
	MYSQL_RES *rs;
	MYSQL_ROW row;
	char sql[LINE_BUFFER_LEN];
	int ret;

	db = db_open();
	if (db == NULL)
	{
		log_error("db_open() error");
		return -1;
	}

	snprintf(sql, sizeof(sql),
			 "SELECT ul.UID, ul.username, IFNULL(up.nickname, '') "
			 "FROM user_list ul LEFT JOIN user_pubinfo up ON up.UID = ul.UID "
			 "WHERE ul.UID = %d LIMIT 1",
			 uid);

	if (mysql_query(db, sql) != 0)
	{
		log_error("Query recipient error: %s", mysql_error(db));
		mysql_close(db);
		return -1;
	}

	rs = mysql_store_result(db);
	if (rs == NULL)
	{
		log_error("Get recipient failed: %s", mysql_error(db));
		mysql_close(db);
		return -1;
	}

	row = mysql_fetch_row(rs);
	if (row == NULL)
	{
		ret = 0;
	}
	else
	{
		*p_uid = (row[0] != NULL ? atoi(row[0]) : 0);
		mail_copy_str(p_username, username_size, row[1]);
		mail_copy_str(p_nickname, nickname_size, row[2]);
		ret = 1;
	}

	mysql_free_result(rs);
	mysql_close(db);

	return ret;
}

static int mail_compose_to(int32_t to_uid, const MAIL_ITEM *p_reply, int box)
{
	MYSQL *db = NULL;
	EDITOR_DATA *p_editor_data = NULL;
	MAIL_MESSAGE reply_msg;
	long quote_line_offsets[MAX_EDITOR_DATA_LINES + 1];
	char quote_label[512];
	char to_username[BBS_username_max_len + 1];
	char to_nickname[BBS_nickname_max_len + 1];
	char recipient_label[512];
	char subject[MAIL_SUBJECT_BUF_LEN];
	char title_input[MAIL_SUBJECT_BUF_LEN + MAIL_PREVIEW_BUF_LEN + sizeof("Re: ")];
	char reply_title[MAIL_PREVIEW_BUF_LEN];
	int title_eol;
	int title_display_len;
	char *content = NULL;
	char *quote_buf = NULL;
	char *sql = NULL;
	char *esc_subject = NULL;
	char *esc_content = NULL;
	char esc_ip[IP_ADDR_LEN * 2 + 1];
	long len_content;
	long len;
	long quote_content_lines;
	long i;
	int32_t resolved_uid = 0;
	int ch;
	char *p;
	char *q;
	int lookup_ret;
	int bw_ret;
	int reply_load_ret;
	int full_quote = 0;
	int quote_available = 0;
	int ret = 0;

	memset(&reply_msg, 0, sizeof(reply_msg));

	if (BBS_priv.uid == 0)
	{
		clearscr();
		moveto(1, 1);
		prints("没有登录");
		press_any_key();
		return 0;
	}

	if (!checkpriv(&BBS_priv, 0, S_MSG))
	{
		clearscr();
		moveto(1, 1);
		prints("没有权限");
		press_any_key();
		return 0;
	}

	if (to_uid > 0 && to_uid == BBS_sys_id)
	{
		clearscr();
		moveto(1, 1);
		prints("没有权限");
		press_any_key();
		return 0;
	}

	if (user_online_update("SEND_MAIL") < 0)
	{
		log_error("user_online_update(SEND_MAIL) error");
	}

	to_username[0] = '\0';
	to_nickname[0] = '\0';

	if (to_uid <= 0)
	{
		int32_t selected_uid = 0;
		int search_ret;

		search_ret = user_list_search_select(&selected_uid, to_username, sizeof(to_username));
		if (search_ret < 0)
		{
			log_error("user_list_search_select() error");
			return -1;
		}
		if (search_ret == 0)
		{
			return 0;
		}
		to_uid = selected_uid;
	}

	lookup_ret = mail_lookup_recipient_by_uid(to_uid, &resolved_uid, to_username, sizeof(to_username),
											  to_nickname, sizeof(to_nickname));
	if (lookup_ret <= 0)
	{
		if (lookup_ret < 0)
		{
			log_error("mail_lookup_recipient_by_uid(uid=%d) error", to_uid);
		}
		clearscr();
		moveto(1, 1);
		prints("收件人不存在");
		press_any_key();
		return 0;
	}

	if (resolved_uid == BBS_sys_id)
	{
		clearscr();
		moveto(1, 1);
		prints("没有权限");
		press_any_key();
		return 0;
	}

	subject[0] = '\0';
	title_input[0] = '\0';
	if (p_reply != NULL)
	{
		const char *base_title;

		reply_title[0] = '\0';
		if (p_reply->subject[0] != '\0')
		{
			base_title = p_reply->subject;
		}
		else
		{
			mail_prepare_preview(reply_title, sizeof(reply_title), p_reply->preview, MAIL_TITLE_INPUT_MAX_LEN);
			for (p = reply_title; *p == ' '; p++)
				;
			for (q = reply_title + strlen(reply_title); q > p && *(q - 1) == ' '; q--)
				;
			*q = '\0';
			base_title = p;
		}

		snprintf(title_input, sizeof(title_input), "Re: %s", base_title);
		len = split_line(title_input, MAIL_TITLE_INPUT_MAX_LEN, &title_eol, &title_display_len, 0);
		title_input[len] = '\0';
	}
	mail_user_label(recipient_label, sizeof(recipient_label), to_username, to_nickname);

	if (p_reply != NULL)
	{
		reply_load_ret = mail_message_load(box, p_reply->mid, &reply_msg);
		if (reply_load_ret > 0)
		{
			quote_buf = malloc(ARTICLE_CONTENT_MAX_LEN);
			if (quote_buf == NULL)
			{
				log_error("malloc(quote_buf) error: OOM");
				ret = -1;
				goto cleanup;
			}
			len = lml_render((reply_msg.content != NULL ? reply_msg.content : ""), quote_buf,
							 ARTICLE_CONTENT_MAX_LEN, MAX_EDITOR_DATA_LINE_LENGTH - 3, 1);
			if (len < 0)
			{
				log_error("lml_render(mid=%d) error", reply_msg.mid);
				ret = -1;
				goto cleanup;
			}
			quote_buf[len] = '\0';
			str_filter(quote_buf, 0);
			quote_available = 1;
		}
		else if (reply_load_ret < 0)
		{
			log_error("mail_message_load(box=%d, mid=%d) error", box, p_reply->mid);
		}
	}

	content = malloc(ARTICLE_CONTENT_MAX_LEN);
	if (content == NULL)
	{
		log_error("malloc(content) error: OOM");
		ret = -1;
		goto cleanup;
	}

	for (ch = 'T'; !SYS_server_exit;)
	{
		clearscr();
		if (quote_available)
		{
			moveto(screen_rows - 3, 1);
			prints("写信给 %s", recipient_label);
			moveto(screen_rows - 2, 1);
			prints("引用模式: %s", (full_quote ? "完整" : "精简"));
		}
		else
		{
			moveto(screen_rows - 2, 1);
			prints("写信给 %s", recipient_label);
		}
		moveto(screen_rows - 1, 1);
		prints("标题: %s", (subject[0] == '\0' ? "[无]" : subject));

		if (toupper(ch) != 'T')
		{
			moveto(screen_rows, 1);
			if (quote_available && p_editor_data == NULL)
			{
				prints("\033[1;32mT\033[m改标题, \033[1;32mC\033[m取消, \033[1;32mQ\033[m%s, \033[1;32mEnter\033[m继续: ",
					   (full_quote ? "精简引用" : "完整引用"));
			}
			else
			{
				prints("\033[1;32mT\033[m改标题, \033[1;32mC\033[m取消, \033[1;32mEnter\033[m继续: ");
			}
			iflush();
			ch = 0;
		}

		while (!SYS_server_exit)
		{
			switch (toupper(ch))
			{
			case KEY_NULL:
			case KEY_TIMEOUT:
				goto cleanup;
			case CR:
				break;
			case 'T':
				len = get_data(screen_rows, 1, "标题: ", title_input, sizeof(title_input), MAIL_TITLE_INPUT_MAX_LEN);
				if (len < 0)
				{
					goto cleanup;
				}
				for (p = title_input; *p == ' '; p++)
					;
				for (q = title_input + len; q > p && *(q - 1) == ' '; q--)
					;
				*q = '\0';
				len = (long)(q - p);
				if (*p != '\0')
				{
					if ((bw_ret = check_badwords(p, '*')) < 0)
					{
						log_error("check_badwords(title) error");
					}
					else if (bw_ret > 0)
					{
						memmove(title_input, p, (size_t)len + 1);
						continue;
					}
					mail_copy_str(subject, sizeof(subject), p);
					mail_copy_str(title_input, sizeof(title_input), subject);
				}
				else
				{
					subject[0] = '\0';
				}
				ch = 0;
				break;
			case 'C':
				clearscr();
				moveto(1, 1);
				prints("取消...");
				press_any_key();
				goto cleanup;
			case 'Q':
				if (p_editor_data != NULL || !quote_available)
				{
					ch = igetch_t(BBS_max_user_idle_time);
					continue;
				}
				full_quote = (full_quote ? 0 : 1);
				break;
			default:
				ch = igetch_t(BBS_max_user_idle_time);
				continue;
			}

			break;
		}

		if (ch != CR)
		{
			continue;
		}

		if (p_editor_data == NULL)
		{
			if (quote_available)
			{
				mail_user_label(quote_label, sizeof(quote_label), reply_msg.from_username, reply_msg.from_nickname);
				len = snprintf(content, ARTICLE_CONTENT_MAX_LEN,
							   "\n\n【 在 %s 的大作中提到: 】\n", quote_label);
				if (len < 0 || (size_t)len >= ARTICLE_CONTENT_MAX_LEN)
				{
					log_error("Format quoted mail error");
					ret = -1;
					goto cleanup;
				}

				quote_content_lines = split_data_lines(quote_buf,
													   MAX_EDITOR_DATA_LINE_LENGTH - 2, quote_line_offsets,
													   (full_quote ? (int)MAX_EDITOR_DATA_LINES : (int)MAIL_QUOTE_DEFAULT_LINES) + 1,
													   0, NULL);
				for (i = 0; i < quote_content_lines; i++)
				{
					long line_len = quote_line_offsets[i + 1] - quote_line_offsets[i];

					if ((size_t)len + 2 + (size_t)line_len + 2 >= ARTICLE_CONTENT_MAX_LEN)
					{
						break;
					}
					memcpy(content + len, ": ", 2);
					len += 2;
					memcpy(content + len, quote_buf + quote_line_offsets[i], (size_t)line_len);
					len += line_len;
					if (line_len <= 0 || content[len - 1] != '\n')
					{
						content[len++] = '\n';
					}
				}
				if (len == 0 || content[len - 1] != '\n')
				{
					content[len++] = '\n';
				}
				content[len] = '\0';
			}
			else
			{
				content[0] = '\0';
			}

			p_editor_data = editor_data_load(content);
			if (p_editor_data == NULL)
			{
				log_error("editor_data_load() error");
				ret = -1;
				goto cleanup;
			}
		}

		for (ch = 'E'; !SYS_server_exit && toupper(ch) == 'E';)
		{
			editor_display(p_editor_data);

			clearscr();
			moveto(1, 1);
			prints("(S)发送, (C)取消, (T)更改标题 or (E)再编辑? [S]: ");
			iflush();

			for (ch = 0; !SYS_server_exit; ch = igetch_t(BBS_max_user_idle_time))
			{
				switch (toupper(ch))
				{
				case KEY_NULL:
				case KEY_TIMEOUT:
					goto cleanup;
				case CR:
				case 'S':
					break;
				case 'C':
					clearscr();
					moveto(1, 1);
					prints("取消...");
					press_any_key();
					goto cleanup;
				case 'T':
					break;
				case 'E':
					break;
				default:
					continue;
				}

				break;
			}
		}

		if (toupper(ch) != 'T')
		{
			break;
		}
	}

	if (SYS_server_exit)
	{
		goto cleanup;
	}

	len_content = editor_data_save(p_editor_data, content, ARTICLE_CONTENT_MAX_LEN);
	if (len_content < 0)
	{
		log_error("editor_data_save() error");
		ret = -1;
		goto cleanup;
	}

	if (check_badwords(content, '*') < 0)
	{
		log_error("check_badwords(content) error");
		ret = -1;
		goto cleanup;
	}

	db = db_open();
	if (db == NULL)
	{
		log_error("db_open() error");
		ret = -1;
		goto cleanup;
	}

	esc_subject = malloc((strlen(subject) * 2 + 1));
	esc_content = malloc((size_t)len_content * 2 + 1);
	sql = malloc((strlen(subject) * 2 + 1) + (size_t)len_content * 2 + 1 + sizeof(esc_ip) + 1024);
	if (esc_subject == NULL || esc_content == NULL || sql == NULL)
	{
		log_error("malloc(mail SQL buffer) error: OOM");
		ret = -1;
		goto cleanup;
	}

	esc_subject[db_escape_string(db, esc_subject, strlen(subject) * 2 + 1, subject, strlen(subject))] = '\0';
	esc_content[db_escape_string(db, esc_content, (size_t)len_content * 2 + 1, content, (size_t)len_content)] = '\0';
	esc_ip[db_escape_string(db, esc_ip, sizeof(esc_ip), hostaddr_client, strlen(hostaddr_client))] = '\0';

	snprintf(sql, (strlen(subject) * 2 + 1) + (size_t)len_content * 2 + 1 + sizeof(esc_ip) + 1024,
			 "INSERT INTO bbs_msg(type, fromUID, toUID, subject, content, send_dt, send_ip, new, deleted, s_deleted) "
			 "VALUES('private', %d, %d, '%s', '%s', NOW(), '%s', 1, 0, 0)",
			 BBS_priv.uid, resolved_uid, esc_subject, esc_content, esc_ip);

	if (mysql_query(db, sql) != 0)
	{
		log_error("Insert mail error: %s", mysql_error(db));
		ret = -1;
		goto cleanup;
	}

	mysql_close(db);
	db = NULL;

	clearscr();
	moveto(1, 1);
	prints("信件发送完成");
	press_any_key();
	ret = 1;

cleanup:
	mysql_close(db);
	editor_data_cleanup(p_editor_data);
	free(quote_buf);
	free(sql);
	free(esc_subject);
	free(esc_content);
	free(content);
	mail_message_free(&reply_msg);

	return ret;
}

static int mail_scan_by_user(const MAIL_LIST *list, int cur_index, int direction,
							 int32_t uid, const char *username)
{
	int i;
	int j;

	if (list == NULL || list->count <= 1 || cur_index < 0 || cur_index >= list->count ||
		direction == 0 || username == NULL)
	{
		return -1;
	}

	for (i = 1; i < list->count; i++)
	{
		j = (cur_index + (direction > 0 ? i : -i)) % list->count;
		if (j < 0)
		{
			j += list->count;
		}

		if ((uid > 0 && list->items[j].other_uid == uid) ||
			(uid <= 0 && strcasecmp(list->items[j].other_username, username) == 0))
		{
			return j;
		}
	}

	return -1;
}

static int mail_open_reply_article(const MAIL_ITEM *p_item)
{
	const char *sname;
	ARTICLE *p_article;
	SECTION_LIST *p_section;

	if (p_item == NULL || p_item->article_aid <= 0)
	{
		return 0;
	}

	sname = p_item->article_sname;
	if (sname[0] == '\0')
	{
		p_article = article_block_find_by_aid(p_item->article_aid);
		if (p_article != NULL)
		{
			p_section = section_list_find_by_sid(p_article->sid);
			if (p_section != NULL)
			{
				sname = p_section->sname;
			}
		}
	}

	if (sname[0] == '\0')
	{
		return 0;
	}

	return (section_list_display(sname, p_item->article_aid) >= 0 ? 1 : -1);
}

static int mail_list_display(int box)
{
	static int display_nickname = 0;

	MAIL_LIST list;
	char page_info_str[LINE_BUFFER_LEN];
	int page_size;
	int page_id = 0;
	int selected_index = 0;
	int page_count;
	int rows;
	int idx;
	int ret;
	int pos;
	int read_ret;
	MAIL_ITEM item;
	char confirm_buf[2] = "N";

	if (BBS_priv.uid == 0)
	{
		clearscr();
		moveto(1, 1);
		prints("请先登录");
		press_any_key();
		return 0;
	}

	memset(&list, 0, sizeof(list));
	if (mail_list_load(&list, box) < 0)
	{
		log_error("mail_list_load(box=%d) error", box);
		mail_list_free(&list);
		clearscr();
		moveto(1, 1);
		prints("读取信件列表失败");
		press_any_key();
		return -1;
	}

	page_size = screen_list_rows();
	if (page_size <= 0)
	{
		page_size = 1;
	}
	mail_draw_screen(box, display_nickname);

	while (!SYS_server_exit)
	{
		if (screen_list_rows() != page_size)
		{
			pos = page_id * page_size + selected_index;
			page_size = screen_list_rows();
			if (page_size <= 0)
			{
				page_size = 1;
			}
			page_id = pos / page_size;
			selected_index = pos % page_size;
		}

		mail_clamp_position(&list, &page_id, &selected_index, page_size);
		page_count = mail_page_count(list.count, page_size);
		rows = mail_page_rows(list.count, page_id, page_size);
		if (rows <= 0)
		{
			selected_index = 0;
		}

		mail_draw_items(&list, box, page_id, page_size, selected_index, display_nickname);

		snprintf(page_info_str, sizeof(page_info_str),
				 "\033[33m[第\033[36m%d\033[33m/\033[36m%d\033[33m页] 共\033[36m%d\033[33m封",
				 page_id + 1, (page_count > 0 ? page_count : 1), list.count);
		show_bottom(page_info_str);
		iflush();

		if (user_online_update("MAIL_LIST") < 0)
		{
			log_error("user_online_update(MAIL_LIST) error");
		}

		ret = mail_list_select(page_count, rows, &page_id, &selected_index);
		switch (ret)
		{
		case MAIL_CMD_EXIT:
			mail_list_free(&list);
			return 0;
		case MAIL_CMD_CHANGE_PAGE:
			mail_clamp_position(&list, &page_id, &selected_index, page_size);
			break;
		case MAIL_CMD_READ:
			if (rows > 0)
			{
				idx = page_id * page_size + selected_index;
				item = list.items[idx];
				if (box == MAIL_BOX_REPLY)
				{
					int open_ret;

					if (item.is_new)
					{
						if (mail_mark_read(item.mid) < 0)
						{
							log_error("mail_mark_read(mid=%d) error", item.mid);
						}
						else
						{
							item.is_new = 0;
							if (idx < list.count)
							{
								list.items[idx].is_new = 0;
							}
						}
					}
					open_ret = mail_open_reply_article(&item);
					if (open_ret <= 0)
					{
						clearscr();
						moveto(1, 1);
						prints("对应文章不存在或已被删除");
						press_any_key();
					}
					mail_draw_screen(box, display_nickname);
				}
				else
				{
					read_ret = mail_read_item(box, &list, &idx);
					if (read_ret >= 0)
					{
						page_id = idx / page_size;
						selected_index = idx % page_size;
						mail_draw_screen(box, display_nickname);
						if (read_ret > 0)
						{
							if (mail_compose_to(list.items[idx].other_uid, &list.items[idx], box) < 0)
							{
								log_error("mail_compose_to(uid=%d) error", list.items[idx].other_uid);
							}
							mail_draw_screen(box, display_nickname);
						}
					}
					else
					{
						log_error("mail_read_item(mid=%d) error", item.mid);
						mail_draw_screen(box, display_nickname);
					}
				}
			}
			break;
		case MAIL_CMD_REPLY:
			if (rows > 0)
			{
				idx = page_id * page_size + selected_index;
				item = list.items[idx];
				if (mail_compose_to(item.other_uid, &item, box) < 0)
				{
					log_error("mail_compose_to(uid=%d) error", item.other_uid);
				}
				mail_draw_screen(box, display_nickname);
			}
			break;
		case MAIL_CMD_DELETE:
			if (rows > 0)
			{
				int confirm_ret;

				idx = page_id * page_size + selected_index;
				item = list.items[idx];
				confirm_buf[0] = 'N';
				confirm_buf[1] = '\0';
				moveto(1, 0);
				clrtoeol();
				confirm_ret = get_data(1, 1, "确定删除这封信件吗[y/N]? ", confirm_buf, sizeof(confirm_buf), 1);
				if (confirm_ret >= 0 && toupper((unsigned char)confirm_buf[0]) == 'Y')
				{
					if (mail_mark_deleted(box, item.mid) < 0)
					{
						log_error("mail_mark_deleted(mid=%d) error", item.mid);
					}
					else
					{
						mail_list_remove(&list, idx);
					}
				}
				mail_redraw_top(box);
			}
			break;
		case MAIL_CMD_REFRESH:
			if (mail_list_reload(&list, box) < 0)
			{
				log_error("mail_list_reload(box=%d) error", box);
			}
			mail_clamp_position(&list, &page_id, &selected_index, page_size);
			mail_draw_screen(box, display_nickname);
			break;
		case MAIL_CMD_REDRAW:
			if (screen_wait_min_size() < 0)
			{
				mail_list_free(&list);
				return 0;
			}
			mail_draw_screen(box, display_nickname);
			break;
		case MAIL_CMD_HELP:
			display_file(DATA_MAIL_HELP, 1);
			mail_draw_screen(box, display_nickname);
			break;
		case MAIL_CMD_COMPOSE:
			if (mail_compose_to(0, NULL, box) < 0)
			{
				log_error("mail_compose_to() error");
			}
			mail_draw_screen(box, display_nickname);
			break;
		case MAIL_CMD_CHANGE_NAME:
			display_nickname = !display_nickname;
			mail_draw_screen(box, display_nickname);
			break;
		case MAIL_CMD_SCAN_USER_BACKWARD:
		case MAIL_CMD_SCAN_USER_FORWARD:
			if (rows > 0)
			{
				char username[BBS_username_max_len + 1];
				char username_list[1][BBS_username_max_len + 1];
				int direction = (ret == MAIL_CMD_SCAN_USER_FORWARD ? 1 : -1);
				int cur_index = page_id * page_size + selected_index;
				int32_t uid = 0;
				int ok;
				int i;
				int target;

				mail_copy_str(username, sizeof(username), list.items[cur_index].other_username);
				moveto(screen_rows, 1);
				clrtoeol();
				get_data(screen_rows, 1,
						 (direction == 1 ? "↓搜寻用户: " : "↑搜寻用户: "),
						 username, sizeof(username), BBS_username_max_len);
				mail_draw_screen(box, display_nickname);

				if (username[0] == '\0')
				{
					break;
				}

				for (i = 0, ok = 1; ok && username[i] != '\0'; i++)
				{
					if (!(isalpha((unsigned char)username[i]) ||
						  (i > 0 && (isdigit((unsigned char)username[i]) || username[i] == '_'))))
					{
						ok = 0;
					}
				}
				if (ok && i > BBS_username_max_len)
				{
					ok = 0;
				}
				if (!ok)
				{
					break;
				}

				if (query_user_info_by_username(username, 1, &uid, username_list) < 0)
				{
					log_error("query_user_info_by_username(%s) error", username);
					break;
				}

				target = mail_scan_by_user(&list, cur_index, direction, uid, username);
				if (target >= 0)
				{
					if (screen_list_rows() != page_size)
					{
						page_size = screen_list_rows();
						if (page_size <= 0)
						{
							page_size = 1;
						}
					}
					page_id = target / page_size;
					selected_index = target % page_size;
				}
			}
			break;
		case MAIL_CMD_QUERY_USER:
			if (rows > 0)
			{
				USER_INFO user_info;
				char user_intro[BBS_user_intro_max_len + 1];

				idx = page_id * page_size + selected_index;
				item = list.items[idx];
				if ((ret = query_user_info_by_uid(item.other_uid, &user_info, user_intro, sizeof(user_intro))) < 0)
				{
					log_error("query_user_info_by_uid(uid=%d) error", item.other_uid);
				}
				else if (ret == 0)
				{
					clearscr();
					moveto(1, 1);
					prints("该用户已升天");
					press_any_key();
				}
				else if (user_info_display(&user_info) < 0)
				{
					log_error("user_info_display(uid=%d) error", item.other_uid);
				}
				mail_draw_screen(box, display_nickname);
			}
			break;
		case MAIL_CMD_SCAN_UNREAD:
			if (box == MAIL_BOX_INBOX && list.count > 0)
			{
				int cur = page_id * page_size + selected_index;
				int target = -1;
				int i;
				int j;

				for (i = 1; i < list.count; i++)
				{
					j = (cur + i) % list.count;
					if (list.items[j].is_new)
					{
						target = j;
						break;
					}
				}

				if (target >= 0)
				{
					page_id = target / page_size;
					selected_index = target % page_size;
				}
			}
			break;
		default:
			log_error("Unknown mail command %d", ret);
			break;
		}
	}

	mail_list_free(&list);
	return 0;
}

int mail_inbox_view(void)
{
	return mail_list_display(MAIL_BOX_INBOX);
}

int mail_sent_view(void)
{
	return mail_list_display(MAIL_BOX_SENT);
}

int mail_reply_articles_view(void)
{
	return mail_list_display(MAIL_BOX_REPLY);
}

int mail_compose_view(void)
{
	return mail_compose_to(0, NULL, MAIL_BOX_INBOX);
}

int mail_compose_to_user(int32_t uid)
{
	return mail_compose_to(uid, NULL, MAIL_BOX_INBOX);
}
