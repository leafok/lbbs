/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * test_backend_phpbb
 *   - integration test for the phpBB connector client (POC)
 *
 * Skipped unless LBBS_PHPBB_ROOT and LBBS_PHPBB_WORKER are set.
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "backend_phpbb_client.h"
#include "common.h"
#include "log.h"
#include "user_priv.h"
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

BBS_user_priv BBS_priv;
char hostaddr_client[IP_ADDR_LEN];
char BBS_phpbb_worker[BBS_backend_path_max_len];
char BBS_phpbb_root[BBS_backend_path_max_len];
char BBS_phpbb_daemon[BBS_backend_path_max_len];
int BBS_phpbb_batch_limit;
int BBS_phpbb_worker_count;

int log_printf(enum log_level_t log_level, const char *app_file, int app_line, const char *format, ...)
{
	(void)log_level;
	(void)app_file;
	(void)app_line;
	(void)format;
	return 0;
}

static int expected_board_count = 2;
static int board_count = 0;

static int board_cb(void *ctx, const BBS_BACKEND_BOARD *board)
{
	int *failed = ctx;

	board_count++;
	if (board->board_id <= 0 || board->name[0] == '\0')
	{
		*failed = 1;
	}
	if (board->can_read == 0)
	{
		/* the default phpBB board grants f_read to guests */
		fprintf(stderr, "board %d not readable by guest\n", (int)board->board_id);
		*failed = 1;
	}
	return 0;
}

static int article_count = 0;
static int64_t last_article_id = 0;
static char last_revision[BBS_BACKEND_REVISION_MAX_LEN];
static char last_sub_ip[BBS_BACKEND_IP_MAX_LEN];
static int last_visible = -1;

static int article_cb(void *ctx, const BBS_BACKEND_ARTICLE *article)
{
	int *failed = ctx;

	(void)ctx;
	article_count++;
	if (article->article_id <= 0)
	{
		*failed = 1;
	}
	if (article->record_type[0] != '\0' && strcmp(article->record_type, "article") == 0)
	{
		last_article_id = article->article_id;
		last_visible = article->visible;
		snprintf(last_revision, sizeof(last_revision), "%s", article->revision);
		snprintf(last_sub_ip, sizeof(last_sub_ip), "%s", article->sub_ip);
		if (article->revision[0] == '\0')
		{
			*failed = 1;
		}
	}
	return 0;
}

int main(void)
{
	const char *root = getenv("LBBS_PHPBB_ROOT");
	const char *worker = getenv("LBBS_PHPBB_WORKER");
	const char *test_user = getenv("LBBS_PHPBB_TEST_USER");
	const char *test_pass = getenv("LBBS_PHPBB_TEST_PASS");
	BBS_BACKEND_PHPBB *backend;
	BBS_BACKEND_PING ping;
	BBS_BACKEND_USER user;
	BBS_BACKEND_REPLY reply;
	BBS_BACKEND_POST post;
	char err[512];
	char board_url[BBS_BACKEND_URL_MAX_LEN];
	char cursor[64];
	char next_cursor[64];
	int has_more = 0;
	int count = 0;
	int failed = 0;

	if (root == NULL || root[0] == '\0' || worker == NULL || worker[0] == '\0')
	{
		printf("SKIP: set LBBS_PHPBB_ROOT and LBBS_PHPBB_WORKER\n");
		return 0;
	}

	backend = bbs_backend_phpbb_create(worker, root, getenv("LBBS_PHPBB_DAEMON"));
	if (backend == NULL)
	{
		fprintf(stderr, "create backend failed\n");
		return 1;
	}

	if (bbs_backend_phpbb_ping(backend, &ping, err, sizeof(err)) != 0)
	{
		fprintf(stderr, "ping failed: %s\n", err);
		bbs_backend_phpbb_destroy(backend);
		return 1;
	}
	printf("ping: phpBB %s, worker %s, prefix %s, change_log=%d\n",
		   ping.phpbb_version, ping.worker_version, ping.table_prefix, ping.change_log_exists);
	if (ping.phpbb_version[0] == '\0' || ping.table_prefix[0] == '\0')
	{
		failed = 1;
	}

	if (bbs_backend_phpbb_board_url(backend, board_url, sizeof(board_url), err, sizeof(err)) != 0)
	{
		fprintf(stderr, "board_url failed: %s\n", err);
		failed = 1;
	}
	else
	{
		printf("board_url: %s\n", board_url);
		if (strncmp(board_url, "http://", 7) != 0 && strncmp(board_url, "https://", 8) != 0)
		{
			fprintf(stderr, "board_url has unexpected scheme: %s\n", board_url);
			failed = 1;
		}
	}

	board_count = 0;
	if (bbs_backend_phpbb_boards(backend, 1, "127.0.0.1", board_cb, &failed, &count, err, sizeof(err)) != 0)
	{
		fprintf(stderr, "boards failed: %s\n", err);
		failed = 1;
	}
	else if (count < expected_board_count || count != board_count)
	{
		fprintf(stderr, "boards count mismatch: %d (expected >= %d)\n", count, expected_board_count);
		failed = 1;
	}
	else
	{
		printf("boards: %d\n", count);
	}

	if (test_user != NULL && test_pass != NULL)
	{
		if (bbs_backend_phpbb_auth(backend, test_user, test_pass, "203.0.113.7", &user, err, sizeof(err)) != 0)
		{
			fprintf(stderr, "auth failed: %s\n", err);
			failed = 1;
		}
		else
		{
			printf("auth: uid=%d username=%s ip=203.0.113.7\n", (int)user.uid, user.username);
			if (user.uid <= 0 || strcmp(user.username, test_user) != 0)
			{
				failed = 1;
			}
		}
		if (bbs_backend_phpbb_auth(backend, test_user, "wrong-password", "203.0.113.7", &user, err, sizeof(err)) == 0)
		{
			fprintf(stderr, "auth with wrong password unexpectedly succeeded\n");
			failed = 1;
		}
	}

	article_count = 0;
	last_article_id = 0;
	last_revision[0] = '\0';
	last_sub_ip[0] = '\0';
	cursor[0] = '\0';
	if (bbs_backend_phpbb_snapshot(backend, "0", 2, article_cb, &failed, cursor, sizeof(cursor),
								   &has_more, &count, err, sizeof(err)) != 0)
	{
		fprintf(stderr, "snapshot failed: %s\n", err);
		failed = 1;
	}
	else
	{
		printf("snapshot: count=%d next=%s has_more=%d last_aid=%lld rev=%s\n",
			   count, cursor, has_more, (long long)last_article_id, last_revision);
		if (count < 1 || cursor[0] == '\0')
		{
			failed = 1;
		}
	}

	if (getenv("LBBS_PHPBB_TEST_WRITE") != NULL)
	{
		const char *uid_s = getenv("LBBS_PHPBB_TEST_UID");
		const char *topic_s = getenv("LBBS_PHPBB_TEST_TOPIC");
		int32_t uid = (uid_s != NULL) ? (int32_t)atoi(uid_s) : 0;
		int64_t topic_id = (topic_s != NULL) ? (int64_t)atoll(topic_s) : 0;
		int64_t after_change = 0;
		char msg[256];

		if (uid > 0 && topic_id > 0)
		{
			/* read the current change cursor before writing */
			if (bbs_backend_phpbb_changes(backend, "0", 1000, article_cb, &failed, next_cursor, sizeof(next_cursor),
										  &has_more, &count, err, sizeof(err)) == 0)
			{
				after_change = atoll(next_cursor);
			}

			snprintf(msg, sizeof(msg), "LBBS backend_phpbb POC reply from C client");
			memset(&reply, 0, sizeof(reply));
			if (bbs_backend_phpbb_reply(backend, uid, topic_id, "", msg, 1, 1, "198.51.100.9", &reply, err, sizeof(err)) != 0)
			{
				fprintf(stderr, "reply failed: %s\n", err);
				failed = 1;
			}
			else
			{
				int64_t reply_id = reply.post_id;

				printf("reply: post_id=%lld topic_id=%lld rev=%s\n",
					   (long long)reply_id, (long long)reply.topic_id, reply.revision);
				if (reply_id <= 0)
				{
					failed = 1;
				}

				snprintf(cursor, sizeof(cursor), "%lld", (long long)after_change);
				article_count = 0;
				last_article_id = 0;
				last_sub_ip[0] = '\0';
				if (bbs_backend_phpbb_changes(backend, cursor, 100, article_cb, &failed, next_cursor, sizeof(next_cursor),
											  &has_more, &count, err, sizeof(err)) != 0)
				{
					fprintf(stderr, "changes failed: %s\n", err);
					failed = 1;
				}
				else
				{
					printf("changes: count=%d next=%s last_aid=%lld sub_ip=%s\n",
						   count, next_cursor, (long long)last_article_id, last_sub_ip);
					if (count < 1 || last_article_id != reply_id || strcmp(last_sub_ip, "198.51.100.9") != 0)
					{
						fprintf(stderr, "change feed did not contain the new reply with client IP\n");
						failed = 1;
					}
				}

				/* fetch the new reply and verify its content */
				memset(&post, 0, sizeof(post));
				if (reply_id > 0 && bbs_backend_phpbb_fetch(backend, reply_id, &post, err, sizeof(err)) != 0)
				{
					fprintf(stderr, "fetch failed: %s\n", err);
					failed = 1;
				}
				else if (reply_id > 0)
				{
					printf("fetch: post_id=%lld topic_id=%lld subject=%s reply_note=%d\n",
						   (long long)post.post_id, (long long)post.topic_id, post.subject, post.reply_note);
					if (post.content == NULL || strstr(post.content, "POC reply from C client") == NULL)
					{
						fprintf(stderr, "fetched content missing reply marker\n");
						failed = 1;
					}
					if (post.reply_note != 1)
					{
						fprintf(stderr, "fetched reply_note=%d, expected 1\n", post.reply_note);
						failed = 1;
					}
					free(post.content);
				}

				if (reply_id > 0)
				{
					memset(&reply, 0, sizeof(reply));
					if (bbs_backend_phpbb_edit(backend, uid, reply_id, "",
											   "LBBS backend_phpbb POC reply (edited)", 0, "198.51.100.10",
											   &reply, err, sizeof(err)) != 0)
					{
						fprintf(stderr, "edit failed: %s\n", err);
						failed = 1;
					}
					else
					{
						printf("edit: post_id=%lld rev=%s\n", (long long)reply.post_id, reply.revision);
						memset(&post, 0, sizeof(post));
						if (bbs_backend_phpbb_fetch(backend, reply_id, &post, err, sizeof(err)) != 0)
						{
							fprintf(stderr, "fetch after edit failed: %s\n", err);
							failed = 1;
						}
						else
						{
							if (post.content == NULL || strstr(post.content, "(edited)") == NULL)
							{
								fprintf(stderr, "fetched content missing edit marker\n");
								failed = 1;
							}
							if (post.reply_note != 0)
							{
								fprintf(stderr, "fetched reply_note=%d after edit, expected 0\n", post.reply_note);
								failed = 1;
							}
							free(post.content);
						}

						snprintf(cursor, sizeof(cursor), "%s", next_cursor);
						article_count = 0;
						last_article_id = 0;
						last_visible = -1;
						if (bbs_backend_phpbb_changes(backend, cursor, 100, article_cb, &failed,
													  next_cursor, sizeof(next_cursor), &has_more, &count,
													  err, sizeof(err)) != 0)
						{
							fprintf(stderr, "changes after edit failed: %s\n", err);
							failed = 1;
						}
						else
						{
							printf("changes after edit: count=%d last_aid=%lld visible=%d\n",
								   count, (long long)last_article_id, last_visible);
							if (last_article_id != reply_id || last_visible != 1)
							{
								fprintf(stderr, "change feed did not contain the edited reply\n");
								failed = 1;
							}
						}
					}

					snprintf(cursor, sizeof(cursor), "%s", next_cursor);
					memset(&reply, 0, sizeof(reply));
					if (bbs_backend_phpbb_delete(backend, uid, reply_id, "",
												 "198.51.100.11", &reply, err, sizeof(err)) != 0)
					{
						fprintf(stderr, "delete failed: %s\n", err);
						failed = 1;
					}
					else
					{
						printf("delete: post_id=%lld\n", (long long)reply.post_id);
						article_count = 0;
						last_article_id = 0;
						last_visible = -1;
						if (bbs_backend_phpbb_changes(backend, cursor, 100, article_cb, &failed,
													  next_cursor, sizeof(next_cursor), &has_more, &count,
													  err, sizeof(err)) != 0)
						{
							fprintf(stderr, "changes after delete failed: %s\n", err);
							failed = 1;
						}
						else
						{
							printf("changes after delete: count=%d last_aid=%lld visible=%d\n",
								   count, (long long)last_article_id, last_visible);
							if (last_article_id != reply_id || last_visible != 0)
							{
								fprintf(stderr, "change feed did not mark the deleted reply invisible\n");
								failed = 1;
							}
						}
					}
				}
			}
		}
	}

	bbs_backend_phpbb_destroy(backend);

	if (failed)
	{
		fprintf(stderr, "test_backend_phpbb FAILED\n");
		return 1;
	}
	printf("test_backend_phpbb OK\n");
	return 0;
}
