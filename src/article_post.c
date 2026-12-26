/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * article_post
 *   - user interactive feature to post / modify / reply article
 *
 * Copyright (C) 2004-2005, 2025-2026  Ling YE <leaflet@leafok.com>
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "article_cache.h"
#include "article_post.h"
#include "backend.h"
#include "bbs.h"
#include "bwf.h"
#include "compose.h"
#include "database.h"
#include "editor.h"
#include "io.h"
#include "log.h"
#include "lml.h"
#include "screen.h"
#include "user_priv.h"
#include <ctype.h>
#include <string.h>
#include <stdlib.h>
#include <time.h>

enum _article_post_constant_t
{
	TITLE_INPUT_MAX_LEN = 72,
	MODIFY_DT_MAX_LEN = 50,
};

int article_post(const SECTION_LIST *p_section, ARTICLE *p_article_new)
{
	EDITOR_DATA *p_editor_data = NULL;
	char title_input[BBS_article_title_max_len + 1];
	char *content = NULL;
	long len_content;
	int sign_id = 0;
	int reply_note = 1;
	int compose_ret;
	long len;
	int resized;
	int ch;
	char *p, *q;
	long ret = 0;

	if (p_section == NULL || p_article_new == NULL)
	{
		log_error("NULL pointer error");
		return -1;
	}

	if (!checkpriv(&BBS_priv, p_section->sid, S_POST))
	{
		clearscr();
		moveto(1, 1);
		prints("您没有权限在本版块发表文章\n");
		press_any_key();

		return 0;
	}

	p_article_new->title[0] = '\0';
	title_input[0] = '\0';
	p_article_new->transship = 0;

	p_editor_data = editor_data_load("");
	if (p_editor_data == NULL)
	{
		log_error("editor_data_load() error");
		ret = -1;
		goto cleanup;
	}

	// Set title and sign
	for (ch = 'T'; !SYS_server_exit;)
	{
		clearscr();
		moveto(screen_rows - 3, 1);
		prints("发表文章于 %s[%s] 讨论区，类型: %s，回复通知: %s",
			   p_section->stitle, p_section->sname,
			   (p_article_new->transship ? "转载" : "原创"),
			   (reply_note ? "开启" : "关闭"));
		moveto(screen_rows - 2, 1);
		prints("标题: %s", (p_article_new->title[0] == '\0' ? "[无]" : p_article_new->title));
		moveto(screen_rows - 1, 1);
		prints("使用第 [1;32m%d[m 个签名", sign_id);

		if (toupper(ch) != 'T')
		{
			prints("    按[1;32m0[m~[1;32m3[m选签名档(0表示不使用)");

			moveto(screen_rows, 1);
			prints("[1;32mT[m改标题, [1;32mC[m取消, [1;32mZ[m设为%s, [1;32mN[m%s, [1;32mEnter[m继续: ",
				   (p_article_new->transship ? "原创" : "转载"),
				   (reply_note ? "关闭回复通知" : "开启回复通知"));
			iflush();
			ch = 0;
		}

		while (!SYS_server_exit)
		{
			if (ch == KEY_RESIZE)
			{
				ch = 0;
				break;
			}
			switch (toupper(ch))
			{
			case KEY_NULL:
			case KEY_TIMEOUT:
				goto cleanup;
			case CR:
				break;
			case 'T':
				len = get_data_ex(screen_rows, 1, "标题: ", title_input, sizeof(title_input), TITLE_INPUT_MAX_LEN, &resized);
				if (len < 0)
				{
					goto cleanup;
				}
				if (resized)
				{
					ch = 'T';
					break;
				}
				for (p = title_input; *p == ' '; p++)
					;
				for (q = title_input + len; q > p && *(q - 1) == ' '; q--)
					;
				*q = '\0';
				len = q - p;
				if (*p != '\0')
				{
					if ((ret = check_badwords(p, '*')) < 0)
					{
						log_error("check_badwords(title) error");
					}
					else if (ret > 0)
					{
						memcpy(title_input, p, (size_t)len + 1);
						continue;
					}
					memcpy(p_article_new->title, p, (size_t)len + 1);
					memcpy(title_input, p_article_new->title, (size_t)len + 1);
				}
				ch = 0;
				break;
			case 'C':
				clearscr();
				moveto(1, 1);
				prints("取消...");
				press_any_key();
				goto cleanup;
			case 'Z':
				p_article_new->transship = (p_article_new->transship ? 0 : 1);
				break;
			case 'N':
				reply_note = (reply_note ? 0 : 1);
				break;
			case '0':
			case '1':
			case '2':
			case '3':
				sign_id = ch - '0';
				break;
			default: // Invalid selection
				ch = igetch_t(BBS_max_user_idle_time);
				continue;
			}

			break;
		}

		if (ch != CR || p_article_new->title[0] == '\0')
		{
			continue;
		}

		compose_ret = compose_editor_loop(p_editor_data, "(S)发送, (C)取消, (T)更改标题 or (E)再编辑? [S]: ");
		if (compose_ret == COMPOSE_EDITOR_TITLE)
		{
			ch = 'T';
			continue;
		}
		if (compose_ret != COMPOSE_EDITOR_SEND)
		{
			goto cleanup;
		}
		break;
	}

	if (SYS_server_exit) // Do not save data on shutdown
	{
		goto cleanup;
	}

	content = malloc(ARTICLE_CONTENT_MAX_LEN);
	if (content == NULL)
	{
		log_error("malloc(content) error: OOM");
		ret = -1;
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

	{
		BBS_ARTICLE_SUBMIT_REQ submit_req;

		memset(&submit_req, 0, sizeof(submit_req));
		submit_req.p_section = p_section;
		submit_req.p_reply_to = NULL;
		submit_req.p_article_new = p_article_new;
		submit_req.title = p_article_new->title;
		submit_req.content = content;
		submit_req.sign_id = sign_id;
		submit_req.transship = p_article_new->transship;
		submit_req.reply_note = reply_note;
		ret = bbs_backend_submit_article(&submit_req);
		if (ret < 0)
		{
			clearscr();
			moveto(1, 1);
			if (submit_req.error[0] != '\0')
			{
				prints("\033[1;31m发送失败: %s\033[m", submit_req.error);
			}
			else
			{
				prints("\033[1;31m发送失败\033[m");
			}
			press_any_key();
			ret = -1;
			goto cleanup;
		}
	}

	clearscr();
	moveto(1, 1);
	prints("发送完成，新文章通常会在%d秒后可见", BBS_section_list_load_interval);
	press_any_key();
	ret = 1; // Success

cleanup:
	// Cleanup buffers
	editor_data_cleanup(p_editor_data);

	free(content);

	return (int)ret;
}

int article_modify(const SECTION_LIST *p_section, const ARTICLE *p_article, ARTICLE *p_article_new)
{
	EDITOR_DATA *p_editor_data = NULL;
	char *content = NULL;
	int reply_note = 1;
	int locked = 0;
	int ch;
	long ret = 0;
	char err[512];
	int update_ret;

	if (p_section == NULL || p_article == NULL)
	{
		log_error("NULL pointer error");
		return -1;
	}

	if (p_article->excerption) // Modify is not allowed
	{
		clearscr();
		moveto(1, 1);
		prints("该文章无法被编辑，请联系版主。");
		press_any_key();

		return 0;
	}

	content = malloc(ARTICLE_CONTENT_MAX_LEN);
	if (content == NULL)
	{
		log_error("malloc(content) error: OOM");
		return -1;
	}

	if (bbs_backend_article_content(p_article, content, ARTICLE_CONTENT_MAX_LEN,
									&reply_note, &locked, 0) < 0)
	{
		log_error("Load article content (aid=%d) error", p_article->aid);
		ret = -1;
		goto cleanup;
	}

	(void) str_filter(content, 0);
	p_editor_data = editor_data_load(content);
	if (p_editor_data == NULL)
	{
		log_error("editor_data_load(aid=%d) error", p_article->aid);
		ret = -1;
		goto cleanup;
	}
	free(content);
	content = NULL;

	for (ch = 'E'; !SYS_server_exit && toupper(ch) == 'E';)
	{
		editor_display(p_editor_data);

		while (!SYS_server_exit)
		{
			clearscr();
			moveto(1, 1);
			prints("(S)保存, (C)取消, (N)%s回复通知 or (E)再编辑? [S]: ",
				   (reply_note ? "关闭" : "开启"));
			iflush();

			ch = igetch_t(BBS_max_user_idle_time);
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
			case 'N':
				reply_note = (reply_note ? 0 : 1);
				continue;
			case 'E':
				break;
			default: // Invalid selection
				continue;
			}

			break;
		}
	}

	if (SYS_server_exit) // Do not save data on shutdown
	{
		goto cleanup;
	}

	content = malloc(ARTICLE_CONTENT_MAX_LEN);
	if (content == NULL)
	{
		log_error("malloc(content) error: OOM");
		ret = -1;
		goto cleanup;
	}

	if (editor_data_save(p_editor_data, content, (size_t) ARTICLE_CONTENT_MAX_LEN - LINE_BUFFER_LEN) < 0)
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

	err[0] = '\0';
	update_ret = bbs_backend_update_article(p_article, p_article_new, content, reply_note,
											err, sizeof(err));
	if (update_ret == BBS_BACKEND_RESULT_REFUSED)
	{
		clearscr();
		moveto(1, 1);
		prints("该主题已锁定，无法编辑");
		press_any_key();
		ret = 0;
		goto cleanup;
	}
	if (update_ret < 0)
	{
		clearscr();
		moveto(1, 1);
		if (err[0] != '\0')
		{
			prints("\033[1;31m修改失败: %s\033[m", err);
		}
		else
		{
			prints("\033[1;31m修改失败\033[m");
		}
		press_any_key();
		ret = -1;
		goto cleanup;
	}

	clearscr();
	moveto(1, 1);
	prints("修改完成，新内容通常会在%d秒后可见", BBS_section_list_load_interval);
	press_any_key();
	ret = 1; // Success

cleanup:
	editor_data_cleanup(p_editor_data);
	free(content);

	return (int) ret;
}

int article_reply(const SECTION_LIST *p_section, const ARTICLE *p_article, ARTICLE *p_article_new)
{
	EDITOR_DATA *p_editor_data = NULL;
	char title_input[BBS_article_title_max_len + sizeof("Re: ")];
	char quote_label[512];
	char *content = NULL;
	char *content_f = NULL;
	char *content_lml = NULL;
	int sign_id = 0;
	int reply_note = 0;
	int full_quote = 0;
	int compose_ret;
	long len;
	int resized;
	int ch;
	char *p, *q;
	int eol;
	int display_len;
	long ret = 0;
	int topic_locked = 0;

	if (p_section == NULL || p_article == NULL)
	{
		log_error("NULL pointer error");
		return -1;
	}

	if (!checkpriv(&BBS_priv, p_section->sid, S_POST))
	{
		clearscr();
		moveto(1, 1);
		prints("您没有权限在本版块发表文章\n");
		press_any_key();

		return 0;
	}

	p_article_new->title[0] = '\0';
	{
		const char *title_base = p_article->title;

		while (strncmp(title_base, "Re: ", 4) == 0)
		{
			title_base += 4;
		}
		snprintf(title_input, sizeof(title_input), "Re: %s", title_base);
	}
	len = split_line(title_input, TITLE_INPUT_MAX_LEN, &eol, &display_len, 0);
	title_input[len] = '\0';

	content = malloc(ARTICLE_CONTENT_MAX_LEN);
	content_f = malloc(ARTICLE_CONTENT_MAX_LEN);
	content_lml = malloc(ARTICLE_CONTENT_MAX_LEN);
	if (content == NULL || content_f == NULL || content_lml == NULL)
	{
		log_error("malloc(content) error: OOM");
		ret = -1;
		goto cleanup;
	}

	if (bbs_backend_article_content(p_article, content, ARTICLE_CONTENT_MAX_LEN,
									NULL, &topic_locked, 1) < 0)
	{
		log_error("Load article content (aid=%d) error", p_article->aid);
		ret = -1;
		goto cleanup;
	}
	if (topic_locked)
	{
		clearscr();
		moveto(1, 1);
		prints("该主题谢绝回复");
		press_any_key();
		goto cleanup;
	}
	if (bbs_backend_content_to_lml(content, content_lml, ARTICLE_CONTENT_MAX_LEN) < 0)
	{
		log_error("Convert quote content for aid=%d error", p_article->aid);
		ret = -1;
		goto cleanup;
	}
	if (compose_quote_render(content_lml, content_f, ARTICLE_CONTENT_MAX_LEN) < 0)
	{
		log_error("Prepare quote for aid=%d error", p_article->aid);
		ret = -1;
		goto cleanup;
	}

	// Set title and sign
	for (ch = 'T'; !SYS_server_exit;)
	{
		clearscr();
		moveto(screen_rows - 3, 1);
		prints("回复文章于 %s[%s] 讨论区, 回复通知: %s, 引用模式: %s",
			   p_section->stitle, p_section->sname,
			   (reply_note ? "开启" : "关闭"),
			   (full_quote ? "完整" : "精简"));
		moveto(screen_rows - 2, 1);
		prints("标题: %s", (p_article_new->title[0] == '\0' ? "[无]" : p_article_new->title));
		moveto(screen_rows - 1, 1);
		prints("使用第 \033[1;32m%d\033[m 个签名", sign_id);

		if (toupper(ch) != 'T')
		{
			prints("    按\033[1;32m0\033[m~\033[1;32m3\033[m选签名档(0表示不使用)");

			moveto(screen_rows, 1);
			if (p_editor_data == NULL)
			{
				prints("\033[1;32mT\033[m改标题, \033[1;32mC\033[m取消, \033[1;32mN\033[m%s, \033[1;32mQ\033[m%s, \033[1;32mEnter\033[m继续: ",
					   (reply_note ? "关闭回复通知" : "开启回复通知"), (full_quote ? "精简引用" : "完整引用"));
			}
			else
			{
				prints("\033[1;32mT\033[m改标题, \033[1;32mC\033[m取消, \033[1;32mN\033[m%s, \033[1;32mEnter\033[m继续: ",
					   (reply_note ? "关闭回复通知" : "开启回复通知"));
			}
			iflush();
			ch = 0;
		}

		while (!SYS_server_exit)
		{
			if (ch == KEY_RESIZE)
			{
				ch = 0;
				break;
			}
			switch (toupper(ch))
			{
			case KEY_NULL:
			case KEY_TIMEOUT:
				goto cleanup;
			case CR:
				break;
			case 'T':
				len = get_data_ex(screen_rows, 1, "标题: ", title_input, sizeof(title_input), TITLE_INPUT_MAX_LEN, &resized);
				if (len < 0)
				{
					goto cleanup;
				}
				if (resized)
				{
					ch = 'T';
					break;
				}
				for (p = title_input; *p == ' '; p++)
					;
				for (q = title_input + len; q > p && *(q - 1) == ' '; q--)
					;
				*q = '\0';
				len = q - p;
				if (*p != '\0')
				{
					if ((ret = check_badwords(p, '*')) < 0)
					{
						log_error("check_badwords(title) error");
					}
					else if (ret > 0)
					{
						memcpy(title_input, p, (size_t) len + 1);
						continue;
					}
					memcpy(p_article_new->title, p, (size_t) len + 1);
					memcpy(title_input, p_article_new->title, (size_t) len + 1);
				}
				ch = 0;
				break;
			case 'C':
				clearscr();
				moveto(1, 1);
				prints("取消...");
				press_any_key();
				goto cleanup;
			case 'N':
				reply_note = (reply_note ? 0 : 1);
				break;
			case 'Q':
				if (p_editor_data != NULL)
				{
					ch = igetch_t(BBS_max_user_idle_time);
					continue;
				}
				full_quote = (full_quote ? 0 : 1);
				break;
			case '0':
			case '1':
			case '2':
			case '3':
				sign_id = ch - '0';
				break;
			default: // Invalid selection
				ch = igetch_t(BBS_max_user_idle_time);
				continue;
			}

			break;
		}

		if (ch != CR || p_article_new->title[0] == '\0')
		{
			continue;
		}

		if (p_editor_data == NULL)
		{
			snprintf(quote_label, sizeof(quote_label), "%s (%s)", p_article->username, p_article->nickname);
			len = compose_quote_build(content, ARTICLE_CONTENT_MAX_LEN, content_f, quote_label, full_quote);
			if (len < 0)
			{
				log_error("Format quoted reply error");
				ret = -1;
				goto cleanup;
			}

			p_editor_data = editor_data_load(content);
			if (p_editor_data == NULL)
			{
				log_error("editor_data_load(aid=%d) error", p_article->aid);
				ret = -1;
				goto cleanup;
			}
		}

		compose_ret = compose_editor_loop(p_editor_data, "(S)发送, (C)取消, (T)更改标题 or (E)再编辑? [S]: ");
		if (compose_ret == COMPOSE_EDITOR_TITLE)
		{
			ch = 'T';
			continue;
		}
		if (compose_ret != COMPOSE_EDITOR_SEND)
		{
			goto cleanup;
		}
		break;
	}

	if (SYS_server_exit) // Do not save data on shutdown
	{
		goto cleanup;
	}

	if (editor_data_save(p_editor_data, content, ARTICLE_CONTENT_MAX_LEN) < 0)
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

	{
		BBS_ARTICLE_SUBMIT_REQ submit_req;

		memset(&submit_req, 0, sizeof(submit_req));
		submit_req.p_section = p_section;
		submit_req.p_reply_to = p_article;
		submit_req.p_article_new = p_article_new;
		submit_req.title = p_article_new->title;
		submit_req.content = content;
		submit_req.sign_id = sign_id;
		submit_req.transship = 0;
		submit_req.reply_note = reply_note;
		ret = bbs_backend_submit_article(&submit_req);
		if (ret < 0)
		{
			clearscr();
			moveto(1, 1);
			if (submit_req.error[0] != '\0')
			{
				prints("\033[1;31m发送失败: %s\033[m", submit_req.error);
			}
			else
			{
				prints("\033[1;31m发送失败\033[m");
			}
			press_any_key();
			ret = -1;
			goto cleanup;
		}
	}

	clearscr();
	moveto(1, 1);
	prints("发送完成，新文章通常会在%d秒后可见", BBS_section_list_load_interval);
	press_any_key();
	ret = 1; // Success

cleanup:
	editor_data_cleanup(p_editor_data);

	free(content);
	free(content_f);
	free(content_lml);

	return (int) ret;
}
