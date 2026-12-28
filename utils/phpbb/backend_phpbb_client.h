/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * backend_phpbb_client
 *   - phpBB connector client for LBBS (POC)
 *
 * Copyright (C) 2004-2005, 2025-2026  Ling YE <leaflet@leafok.com>
 */

#ifndef _BACKEND_PHPBB_CLIENT_H_
#define _BACKEND_PHPBB_CLIENT_H_

#include "backend.h"
#include <stddef.h>
#include <stdint.h>

enum backend_phpbb_constant_t
{
	BBS_BACKEND_TITLE_MAX_LEN = 256,
	BBS_BACKEND_AUTHOR_MAX_LEN = 128,
	BBS_BACKEND_IP_MAX_LEN = 64,
	BBS_BACKEND_SESSION_ID_MAX_LEN = 64,
	BBS_BACKEND_ACTION_MAX_LEN = 32,
	BBS_BACKEND_REVISION_MAX_LEN = 160,
	BBS_BACKEND_USERNAME_MAX_LEN = 64,
	BBS_BACKEND_EMAIL_MAX_LEN = 128,
	BBS_BACKEND_TZ_MAX_LEN = 64,
	BBS_BACKEND_NAME_MAX_LEN = 128,
	BBS_BACKEND_UID_MAX_LEN = 32,
	BBS_BACKEND_FETCH_END_MAX = 1024 * 1024,
	BBS_BACKEND_WORKER_TIMEOUT_SEC = 30,
	BBS_BACKEND_ATTACHMENT_MAX = 64,
	BBS_BACKEND_ATTACHMENT_NAME_MAX_LEN = 256,
	BBS_BACKEND_MODERATOR_MAX = 3,
};

typedef struct bbs_backend_user_t
{
	int32_t uid;
	char username[BBS_BACKEND_USERNAME_MAX_LEN];
	char email[BBS_BACKEND_EMAIL_MAX_LEN];
	char timezone[BBS_BACKEND_TZ_MAX_LEN];
	int32_t user_type;
	int32_t group_id;
	int32_t user_posts;
	int is_admin;
} BBS_BACKEND_USER;

typedef struct bbs_backend_board_t
{
	int32_t board_id;
	int32_t parent_id;
	int32_t type;
	int32_t status;
	int32_t article_count;
	int can_read;
	int can_post;
	int can_reply;
	int can_moderate;
	char name[BBS_BACKEND_NAME_MAX_LEN];
	char title[BBS_BACKEND_TITLE_MAX_LEN];
	int32_t moderator_count;
	char moderators[BBS_BACKEND_MODERATOR_MAX][BBS_BACKEND_USERNAME_MAX_LEN];
} BBS_BACKEND_BOARD;

typedef struct bbs_backend_online_user_t
{
	int32_t uid;
	char username[BBS_BACKEND_USERNAME_MAX_LEN];
	char session_id[BBS_BACKEND_SESSION_ID_MAX_LEN];
	char ip[BBS_BACKEND_IP_MAX_LEN];
	char current_action[BBS_BACKEND_ACTION_MAX_LEN];
	int64_t login_tm;
	int64_t last_tm;
} BBS_BACKEND_ONLINE_USER;

typedef struct bbs_backend_user_list_item_t
{
	int32_t uid;
	char username[BBS_BACKEND_USERNAME_MAX_LEN];
	int64_t signup_dt;
	int64_t last_login_dt;
	int64_t birthday;
	int32_t exp;
} BBS_BACKEND_USER_LIST_ITEM;

typedef struct bbs_backend_attachment_t
{
	int64_t attach_id;
	int64_t size;
	char filename[BBS_BACKEND_ATTACHMENT_NAME_MAX_LEN];
} BBS_BACKEND_ATTACHMENT;

typedef struct bbs_backend_article_t
{
	char record_type[16]; // "article" or "change"
	int64_t article_id;
	int64_t thread_id;
	int64_t board_id;
	int64_t parent_post_id;
	int64_t change_id;
	int64_t sub_dt;
	int32_t poster_id;
	int visible;
	int lock;
	int ontop;
	int transship;
	int post_visibility;
	int topic_visibility;
	int attachment_count;
	BBS_BACKEND_ATTACHMENT attachments[BBS_BACKEND_ATTACHMENT_MAX];
	char action[16];
	char entity[16];
	char revision[BBS_BACKEND_REVISION_MAX_LEN];
	char title[BBS_BACKEND_TITLE_MAX_LEN];
	char author[BBS_BACKEND_AUTHOR_MAX_LEN];
	char sub_ip[BBS_BACKEND_IP_MAX_LEN];
	char bbcode_uid[BBS_BACKEND_UID_MAX_LEN];
	const char *content; // valid only during the callback
} BBS_BACKEND_ARTICLE;

typedef struct bbs_backend_ping_t
{
	char worker_version[32];
	char phpbb_version[32];
	char table_prefix[32];
	int change_log_exists;
} BBS_BACKEND_PING;

typedef struct bbs_backend_reply_t
{
	int64_t post_id;
	int64_t topic_id;
	int64_t forum_id;
	char revision[BBS_BACKEND_REVISION_MAX_LEN];
	char redirect[512];
} BBS_BACKEND_REPLY;

typedef struct bbs_backend_post_t
{
	int64_t post_id;
	int64_t topic_id;
	int64_t forum_id;
	int32_t poster_id;
	int reply_note;
	char subject[BBS_BACKEND_TITLE_MAX_LEN];
	char revision[BBS_BACKEND_REVISION_MAX_LEN];
	char *content; // heap allocated, caller must free()
} BBS_BACKEND_POST;

typedef int (*bbs_backend_board_cb)(void *ctx, const BBS_BACKEND_BOARD *board);
typedef int (*bbs_backend_article_cb)(void *ctx, const BBS_BACKEND_ARTICLE *article);
typedef int (*bbs_backend_online_user_cb)(void *ctx, const BBS_BACKEND_ONLINE_USER *user);
typedef int (*bbs_backend_user_list_item_cb)(void *ctx, const BBS_BACKEND_USER_LIST_ITEM *user);

typedef struct bbs_backend_phpbb BBS_BACKEND_PHPBB;

extern BBS_BACKEND_PHPBB *bbs_backend_phpbb_create(const char *worker_path, const char *phpbb_root,
												   const char *daemon_socket);
extern BBS_BACKEND_PHPBB *bbs_backend_phpbb_get_shared(void);
extern void bbs_backend_phpbb_cleanup_shared(void);
extern void bbs_backend_phpbb_destroy(BBS_BACKEND_PHPBB *backend);

extern int bbs_backend_phpbb_ping(BBS_BACKEND_PHPBB *backend, BBS_BACKEND_PING *ping,
								  char *err, size_t err_len);
extern int bbs_backend_phpbb_board_url(BBS_BACKEND_PHPBB *backend, char *url, size_t url_len,
									   char *err, size_t err_len);
extern int bbs_backend_phpbb_auth(BBS_BACKEND_PHPBB *backend, const char *username, const char *password,
								  const char *client_ip, BBS_BACKEND_USER *user,
								  char *err, size_t err_len);
extern int bbs_backend_phpbb_boards(BBS_BACKEND_PHPBB *backend, int32_t uid, const char *client_ip,
									bbs_backend_board_cb cb, void *ctx, int *count,
									char *err, size_t err_len);
extern int bbs_backend_phpbb_snapshot(BBS_BACKEND_PHPBB *backend, const char *cursor, int limit,
									  bbs_backend_article_cb cb, void *ctx,
									  char *next_cursor, size_t next_cursor_len,
									  int *has_more, int *count, char *err, size_t err_len);
extern int bbs_backend_phpbb_changes(BBS_BACKEND_PHPBB *backend, const char *cursor, int limit,
									 bbs_backend_article_cb cb, void *ctx,
									 char *next_cursor, size_t next_cursor_len,
									 int *has_more, int *count, char *err, size_t err_len);
extern int bbs_backend_phpbb_cursor(BBS_BACKEND_PHPBB *backend, char *cursor, size_t cursor_len,
									char *err, size_t err_len);
extern int bbs_backend_phpbb_online_update(BBS_BACKEND_PHPBB *backend, int32_t uid,
										   const char *session_id, const char *current_action,
										   int32_t forum_id, int64_t start_time, const char *client_ip,
										   char *out_session_id, size_t out_session_id_len,
										   char *err, size_t err_len);
extern int bbs_backend_phpbb_online_delete(BBS_BACKEND_PHPBB *backend, int32_t uid,
										   const char *session_id, const char *client_ip,
										   char *err, size_t err_len);
extern int bbs_backend_phpbb_online_list(BBS_BACKEND_PHPBB *backend,
										 bbs_backend_online_user_cb cb, void *ctx,
										 int *user_count, int *guest_count,
										 char *err, size_t err_len);
extern int bbs_backend_phpbb_user_list(BBS_BACKEND_PHPBB *backend,
									   bbs_backend_user_list_item_cb cb, void *ctx,
									   int *user_count, char *err, size_t err_len);
extern int bbs_backend_phpbb_view_log_load(BBS_BACKEND_PHPBB *backend, int32_t uid,
										   int32_t **aids, int *count,
										   char *err, size_t err_len);
extern int bbs_backend_phpbb_view_log_save(BBS_BACKEND_PHPBB *backend, int32_t uid,
										   const int32_t *aids, int count,
										   char *err, size_t err_len);
extern int bbs_backend_phpbb_favorite_load(BBS_BACKEND_PHPBB *backend, int32_t uid,
										   int32_t **aids, int *count,
										   char *err, size_t err_len);
extern int bbs_backend_phpbb_favorite_save(BBS_BACKEND_PHPBB *backend, int32_t uid,
										   const int32_t *adds, int add_count,
										   const int32_t *removes, int remove_count,
										   char *err, size_t err_len);
extern int bbs_backend_phpbb_friend_load(BBS_BACKEND_PHPBB *backend, int32_t uid,
										 int32_t **uids, int *count,
										 char *err, size_t err_len);
extern int bbs_backend_phpbb_friend_save(BBS_BACKEND_PHPBB *backend, int32_t uid,
										 const int32_t *adds, int add_count,
										 const int32_t *removes, int remove_count,
										 char *err, size_t err_len);
extern int bbs_backend_phpbb_reply(BBS_BACKEND_PHPBB *backend, int32_t uid, int64_t topic_id,
								   const char *subject, const char *message,
								   int sign_id, int reply_note, const char *client_ip,
								   BBS_BACKEND_REPLY *reply, char *err, size_t err_len);
extern int bbs_backend_phpbb_reply_post(BBS_BACKEND_PHPBB *backend, int32_t uid, int64_t post_id,
										const char *subject, const char *message,
										int sign_id, int reply_note, const char *client_ip,
										BBS_BACKEND_REPLY *reply, char *err, size_t err_len);
extern int bbs_backend_phpbb_post(BBS_BACKEND_PHPBB *backend, int32_t uid, int32_t forum_id,
								  const char *subject, const char *message,
								  int sign_id, int reply_note, const char *client_ip,
								  BBS_BACKEND_REPLY *reply, char *err, size_t err_len);
extern int bbs_backend_phpbb_fetch(BBS_BACKEND_PHPBB *backend, int64_t post_id,
								   BBS_BACKEND_POST *post, char *err, size_t err_len);
extern int bbs_backend_phpbb_edit(BBS_BACKEND_PHPBB *backend, int32_t uid, int64_t post_id,
								  const char *subject, const char *message,
								  int reply_note, const char *client_ip,
								  BBS_BACKEND_REPLY *reply, char *err, size_t err_len);
extern int bbs_backend_phpbb_delete(BBS_BACKEND_PHPBB *backend, int32_t uid, int64_t post_id,
									const char *reason, const char *client_ip,
									BBS_BACKEND_REPLY *reply, char *err, size_t err_len);

#endif //_BACKEND_PHPBB_CLIENT_H_
