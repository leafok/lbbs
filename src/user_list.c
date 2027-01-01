/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * user_list
 *   - data model and basic operations of (online) user list
 *
 * Copyright (C) 2004-2005, 2025-2027  Ling YE <leaflet@leafok.com>
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "common.h"
#include "lbbs_sem.h"
#include "log.h"
#include "shm_name.h"
#include "trie_dict.h"
#include "user_list.h"
#include "user_stat.h"
#include <errno.h>
#include <stdint.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include <unistd.h>
#include <sys/mman.h>
#include <sys/param.h>
#include <sys/stat.h>

#ifdef HAVE_SYSTEM_V
#include <sys/sem.h>

#ifdef _SEM_SEMUN_UNDEFINED
union semun
{
	int val;			   /* Value for SETVAL */
	struct semid_ds *buf;  /* Buffer for IPC_STAT, IPC_SET */
	unsigned short *array; /* Array for GETALL, SETALL */
	struct seminfo *__buf; /* Buffer for IPC_INFO
							(Linux-specific) */
};
#endif // #ifdef _SEM_SEMUN_UNDEFINED

#else
#include <semaphore.h>
#endif

enum _user_list_constant_t
{
	USER_LIST_TRY_LOCK_WAIT_TIME = 1, // second
	USER_LIST_TRY_LOCK_TIMES = 10,
	USER_LIST_DEAD_LOCK_TIMEOUT = 15, // second

	USER_LIST_SEM_PROJ_ID = 2, // Fixed, so that ftok reproduces the key of a set left behind by a killed run
};

struct user_list_pool_t
{
	size_t shm_size;
#ifdef HAVE_SYSTEM_V
	int semid;
#endif
	USER_LIST user_list[2];
	int user_list_index_current;
	int user_list_index_new;
	USER_ONLINE_LIST user_online_list[2];
	int user_online_list_index_current;
	int user_online_list_index_new;
	USER_STAT_MAP user_stat_map;
	int user_login_count;
};
typedef struct user_list_pool_t USER_LIST_POOL;

static char user_list_shm_name[FILE_NAME_LEN];
static USER_LIST_POOL *p_user_list_pool = NULL;

#ifndef HAVE_SYSTEM_V
// The pool lock is a block of its own, placed past the first page boundary of the pool mapping so that
// the pool data can be frozen for a session while these words stay writable.
struct user_lock_t
{
	sem_t sem;
	uint16_t read_lock_count;
	uint16_t write_lock_count;
};
typedef struct user_lock_t USER_LOCK;

static USER_LOCK *p_user_lock = NULL;
#endif
static TRIE_NODE *p_trie_action_dict = NULL;

typedef struct user_action_map_t
{
	char name[BBS_current_action_max_len + 1];
	char title[BBS_current_action_max_len + 1];
} USER_ACTION_MAP;

const USER_ACTION_MAP user_action_map[] =
	{
		{"ARTICLE_FAVOR", "浏览收藏"},
		{"BBS_NET", "站点穿梭"},
		{"CHICKEN", "电子小鸡"},
		{"EDIT_ARTICLE", "修改文章"},
		{"LOGIN", "进入大厅"},
		{"MAIL_LIST", "查收信件"},
		{"MENU", "菜单选择"},
		{"POST_ARTICLE", "撰写文章"},
		{"REPLY_ARTICLE", "回复文章"},
		{"SEND_MAIL", "寄语信鸽"},
		{"TOP10_MENU", "十大热门"},
		{"USER_FRIEND", "我的好友"},
		{"USER_LIST", "查花名册"},
		{"USER_ONLINE", "环顾四周"},
		{"VIEW_ARTICLE", "阅读文章"},
		{"VIEW_FILE", "查看文档"},
		{"VIEW_MAIL", "查看信件"},
		{"WWW", "Web浏览"}};

const int user_action_map_size = sizeof(user_action_map) / sizeof(USER_ACTION_MAP);

static int user_list_try_rd_lock(int wait_sec);
static int user_list_try_rw_lock(int wait_sec);
static int user_list_rd_unlock(void);
static int user_list_rw_unlock(void);
static int user_list_rd_lock(void);
static int user_list_rw_lock(void);
#ifndef HAVE_SYSTEM_V
static int user_list_reset_lock(void);
#endif

static int user_info_index_uid_comp(const void *ptr1, const void *ptr2)
{
	const USER_INFO_INDEX_UID *p1 = ptr1;
	const USER_INFO_INDEX_UID *p2 = ptr2;

	if (p1->uid < p2->uid)
	{
		return -1;
	}
	else if (p1->uid > p2->uid)
	{
		return 1;
	}
	else if (p1->id < p2->id)
	{
		return -1;
	}
	else if (p1->id > p2->id)
	{
		return 1;
	}
	return 0;
}

int user_list_pool_init(const char *filename)
{
	int fd;
	size_t size;
	void *p_shm;
#ifdef HAVE_SYSTEM_V
	int proj_id;
	key_t key;
	int semid;
	int stale_semid;
	struct semid_ds sem_stat;
	union semun arg;
#endif
	int i;

	if (p_user_list_pool != NULL || p_trie_action_dict != NULL)
	{
		log_error("p_user_list_pool already initialized");
		return -1;
	}

	p_trie_action_dict = trie_dict_create();
	if (p_trie_action_dict == NULL)
	{
		log_error("trie_dict_create() error");
		return -1;
	}

	for (i = 0; i < user_action_map_size; i++)
	{
		if (trie_dict_set(p_trie_action_dict, user_action_map[i].name, (int64_t)(uintptr_t)(user_action_map[i].title)) < 0)
		{
			log_error("trie_dict_set(p_trie_action_dict, %s) error", user_action_map[i].name);
		}
	}

	// Allocate shared memory
	size = sizeof(USER_LIST_POOL);
#ifndef HAVE_SYSTEM_V
	size = lbbs_sem_lock_offset(size) + sizeof(USER_LOCK);
#endif

	shm_name_set(user_list_shm_name, sizeof(user_list_shm_name), "USER_LIST_SHM", filename);

	if (shm_unlink(user_list_shm_name) == -1 && errno != ENOENT)
	{
		log_error("shm_unlink(%s) error (%d)", user_list_shm_name, errno);
		return -2;
	}

	if ((fd = shm_open(user_list_shm_name, O_CREAT | O_EXCL | O_RDWR, 0600)) == -1)
	{
		log_error("shm_open(%s) error (%d)", user_list_shm_name, errno);
		return -2;
	}
	if (ftruncate(fd, (off_t)size) == -1)
	{
		log_error("ftruncate(size=%zu) error (%d)", size, errno);
		close(fd);
		return -2;
	}

	p_shm = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0L);
	if (p_shm == MAP_FAILED)
	{
		log_error("mmap() error (%d)", errno);
		close(fd);
		return -2;
	}

	if (close(fd) < 0)
	{
		log_error("close(fd) error (%d)", errno);
		return -1;
	}

	p_user_list_pool = p_shm;
	p_user_list_pool->shm_size = size;
#ifndef HAVE_SYSTEM_V
	p_user_lock = (USER_LOCK *)((char *)p_shm + lbbs_sem_lock_offset(sizeof(USER_LIST_POOL)));
#endif

	// Allocate semaphore as user list pool lock
#ifndef HAVE_SYSTEM_V
	if (lbbs_sem_init(&(p_user_lock->sem), 1, 1) == -1)
	{
		log_error("sem_init() error (%d)", errno);
		return -3;
	}

	p_user_lock->read_lock_count = 0;
	p_user_lock->write_lock_count = 0;
#else
	proj_id = USER_LIST_SEM_PROJ_ID;
	key = ftok(filename, proj_id);
	if (key == -1)
	{
		log_error("ftok(%s, %d) error (%d)", filename, proj_id, errno);
		return -2;
	}

	size = 2; // r_sem and w_sem
	semid = semget(key, (int)size, IPC_CREAT | IPC_EXCL | 0600);
	if (semid == -1 && errno == EEXIST)
	{
		// The previous run did not reach user_list_pool_cleanup(), so its set is still there under this
		// key. bbsd_instance_lock() is what says nobody is using it any more, so it can be reclaimed.
		// The owner decides whether it is ours to destroy: the key is not reserved for lbbs. The shape
		// has to match too, and unlike section_list it never varies with the configuration.
		stale_semid = semget(key, 0, 0);
		if (stale_semid == -1)
		{
			log_error("semget(key = 0x%08X) error (%d)", (unsigned int)key, errno);
			return -2;
		}

		arg.buf = &sem_stat;
		if (semctl(stale_semid, 0, IPC_STAT, arg) == -1)
		{
			log_error("semctl(semid = %d, IPC_STAT) error (%d)", stale_semid, errno);
			return -3;
		}

		if (sem_stat.sem_perm.cuid != geteuid() || sem_stat.sem_nsems != size)
		{
			log_error("semaphore set (key = 0x%08X, semid = %d, cuid = %u, nsems = %u) does not belong to user_list",
					  (unsigned int)key, stale_semid, (unsigned int)sem_stat.sem_perm.cuid,
					  (unsigned int)sem_stat.sem_nsems);
			return -3;
		}

		if (semctl(stale_semid, 0, IPC_RMID) == -1)
		{
			log_error("semctl(semid = %d, IPC_RMID) error (%d)", stale_semid, errno);
			return -3;
		}

		log_common("Reclaimed user_list semaphore set (key = 0x%08X, semid = %d) of a previous run",
				   (unsigned int)key, stale_semid);

		semid = semget(key, (int)size, IPC_CREAT | IPC_EXCL | 0600);
	}
	if (semid == -1)
	{
		log_error("semget(user_list_pool_sem, size = %zu) error (%d)", size, errno);
		return -3;
	}

	// Initialize sem value to 0
	arg.val = 0;
	for (i = 0; i < size; i++)
	{
		if (semctl(semid, i, SETVAL, arg) == -1)
		{
			log_error("semctl(user_list_pool_sem, SETVAL) error (%d)", errno);
			return -3;
		}
	}

	p_user_list_pool->semid = semid;
#endif

	// Set user counts to 0
	p_user_list_pool->user_list[0].user_count = 0;
	p_user_list_pool->user_list[1].user_count = 0;

	p_user_list_pool->user_list_index_current = 0;
	p_user_list_pool->user_list_index_new = 1;

	p_user_list_pool->user_online_list_index_current = 0;
	p_user_list_pool->user_online_list_index_new = 1;

	user_stat_map_init(&(p_user_list_pool->user_stat_map));

	return 0;
}

void user_list_pool_cleanup(void)
{
	if (p_user_list_pool == NULL)
	{
		return;
	}

#ifdef HAVE_SYSTEM_V
	if (semctl(p_user_list_pool->semid, 0, IPC_RMID) == -1)
	{
		log_error("semctl(semid = %d, IPC_RMID) error (%d)", p_user_list_pool->semid, errno);
	}
#else
	if (lbbs_sem_destroy(&(p_user_lock->sem)) == -1)
	{
		log_error("sem_destroy() error (%d)", errno);
	}
#endif

#ifndef HAVE_SYSTEM_V
	p_user_lock = NULL;
#endif

	detach_user_list_pool_shm();

	if (shm_unlink(user_list_shm_name) == -1 && errno != ENOENT)
	{
		log_error("shm_unlink(%s) error (%d)", user_list_shm_name, errno);
	}

	user_list_shm_name[0] = '\0';

	if (p_trie_action_dict != NULL)
	{
		trie_dict_destroy(p_trie_action_dict);

		p_trie_action_dict = NULL;
	}
}

int set_user_list_pool_shm_readonly(void)
{
	// the lock block stays writable: a session still takes and releases this semaphore
#ifndef HAVE_SYSTEM_V
	if (p_user_list_pool != NULL && mprotect(p_user_list_pool, lbbs_sem_lock_offset(sizeof(USER_LIST_POOL)), PROT_READ) < 0)
#else
	if (p_user_list_pool != NULL && mprotect(p_user_list_pool, p_user_list_pool->shm_size, PROT_READ) < 0)
#endif
	{
		log_error("mprotect() error (%d)", errno);
		return -1;
	}

	return 0;
}

int detach_user_list_pool_shm(void)
{
#ifndef HAVE_SYSTEM_V
	p_user_lock = NULL;
#endif

	if (p_user_list_pool != NULL && munmap(p_user_list_pool, p_user_list_pool->shm_size) < 0)
	{
		log_error("munmap() error (%d)", errno);
		return -1;
	}

	p_user_list_pool = NULL;

	return 0;
}

static int user_info_username_comp(const void *ptr1, const void *ptr2)
{
	const USER_INFO *p1 = ptr1;
	const USER_INFO *p2 = ptr2;
	int comp;

	comp = strcasecmp(p1->username, p2->username);
	if (comp != 0)
	{
		return comp;
	}
	else if (p1->uid < p2->uid)
	{
		return -1;
	}
	else if (p1->uid > p2->uid)
	{
		return 1;
	}
	return 0;
}

static void user_online_copy_str(char *dst, size_t dst_size, const char *src)
{
	size_t len;

	if (dst_size == 0)
	{
		return;
	}
	if (src == NULL)
	{
		dst[0] = '\0';
		return;
	}
	len = strnlen(src, dst_size - 1);
	memcpy(dst, src, len);
	dst[len] = '\0';
}

int user_list_prepare(USER_LIST *p_list)
{
	int i;
	int in_cnt;
	int out_cnt;
	int ret = 0;
	size_t *intro_offsets = NULL;
	char *intro_temp = NULL;
	size_t intro_total_len = 0;
	size_t intro_len;
	const char *intro;

	if (p_list == NULL)
	{
		log_error("NULL pointer error");
		return -1;
	}
	if (p_list->user_count < 0 || p_list->user_count > BBS_max_user_count)
	{
		log_error("Invalid user count %d", p_list->user_count);
		return -1;
	}

	in_cnt = p_list->user_count;
	out_cnt = 0;
	for (i = 0; i < in_cnt; i++)
	{
		if (p_list->users[i].uid <= 0)
		{
			continue;
		}
		if (out_cnt != i)
		{
			p_list->users[out_cnt] = p_list->users[i];
		}
		p_list->users[out_cnt].username[sizeof(p_list->users[out_cnt].username) - 1] = '\0';
		p_list->users[out_cnt].nickname[sizeof(p_list->users[out_cnt].nickname) - 1] = '\0';
		out_cnt++;
	}

	if (out_cnt > 0)
	{
		qsort(p_list->users, (size_t)out_cnt, sizeof(USER_INFO), user_info_username_comp);

		intro_offsets = malloc((size_t)out_cnt * sizeof(*intro_offsets));
		if (intro_offsets == NULL)
		{
			log_error("OOM for user introduction offsets");
			ret = -1;
			goto cleanup;
		}

		for (i = 0; i < out_cnt; i++)
		{
			p_list->users[i].id = i;
			intro = (p_list->users[i].intro != NULL ? p_list->users[i].intro : "");
			intro_len = strnlen(intro, BBS_user_intro_max_len);
			if (intro_total_len + intro_len + 1 <= sizeof(p_list->user_intro_buf) - 1)
			{
				intro_offsets[i] = intro_total_len;
				intro_total_len += intro_len + 1;
			}
			else
			{
				intro_offsets[i] = SIZE_MAX;
			}
		}

		if (intro_total_len > 0)
		{
			// Copy via a temporary buffer: source intros may already point into user_intro_buf
			intro_temp = malloc(intro_total_len);
			if (intro_temp == NULL)
			{
				log_error("OOM for user introduction data: len=%zu", intro_total_len);
				ret = -1;
				goto cleanup;
			}
			for (i = 0; i < out_cnt; i++)
			{
				if (intro_offsets[i] == SIZE_MAX)
				{
					continue;
				}
				intro = (p_list->users[i].intro != NULL ? p_list->users[i].intro : "");
				intro_len = strnlen(intro, BBS_user_intro_max_len);
				memcpy(intro_temp + intro_offsets[i], intro, intro_len);
				intro_temp[intro_offsets[i] + intro_len] = '\0';
			}
			memcpy(p_list->user_intro_buf, intro_temp, intro_total_len);
		}
	}

	p_list->user_intro_buf[sizeof(p_list->user_intro_buf) - 1] = '\0';
	for (i = 0; i < out_cnt; i++)
	{
		if (intro_offsets == NULL || intro_offsets[i] == SIZE_MAX)
		{
			p_list->users[i].intro = p_list->user_intro_buf + sizeof(p_list->user_intro_buf) - 1;
		}
		else
		{
			p_list->users[i].intro = p_list->user_intro_buf + intro_offsets[i];
		}
		p_list->index_uid[i].uid = p_list->users[i].uid;
		p_list->index_uid[i].id = i;
	}
	if (out_cnt > 0)
	{
		qsort(p_list->index_uid, (size_t)out_cnt, sizeof(USER_INFO_INDEX_UID), user_info_index_uid_comp);
	}
	p_list->user_count = out_cnt;

cleanup:
	free(intro_temp);
	free(intro_offsets);

	return ret;
}

int user_online_list_prepare(USER_ONLINE_LIST *p_online_list)
{
	int i;
	int out_cnt;

	if (p_online_list == NULL)
	{
		log_error("NULL pointer error");
		return -1;
	}
	if (p_online_list->user_count < 0 || p_online_list->user_count > BBS_max_user_online_count)
	{
		log_error("Invalid online user count %d", p_online_list->user_count);
		return -1;
	}
	if (p_online_list->guest_count < 0)
	{
		log_error("Invalid online guest count %d", p_online_list->guest_count);
		return -1;
	}
	if (p_trie_action_dict == NULL)
	{
		log_error("p_trie_action_dict not initialized");
		return -1;
	}

	out_cnt = 0;
	for (i = 0; i < p_online_list->user_count; i++)
	{
		USER_ONLINE_INFO s = p_online_list->users[i];
		USER_ONLINE_INFO d;

		if (s.user_info.uid <= 0)
		{
			continue;
		}
		memset(&d, 0, sizeof(d));
		d.id = out_cnt;
		user_online_copy_str(d.session_id, sizeof(d.session_id), s.session_id);
		d.user_info = s.user_info;
		d.user_info.id = out_cnt;
		user_online_copy_str(d.user_info.username, sizeof(d.user_info.username), s.user_info.username);
		user_online_copy_str(d.user_info.nickname, sizeof(d.user_info.nickname), s.user_info.nickname);
		d.user_info.intro = "";
		user_online_copy_str(d.ip, sizeof(d.ip), s.ip);
		user_online_copy_str(d.current_action, sizeof(d.current_action), s.current_action);
		d.current_action_title = NULL;
		if (d.current_action[0] == '\0')
		{
			d.current_action_title = "";
		}
		else
		{
			int action_ret = trie_dict_get(p_trie_action_dict, d.current_action,
										   (int64_t *)(&(d.current_action_title)));

			if (action_ret < 0)
			{
				log_error("trie_dict_get(p_trie_action_dict, %s) error on session_id=%s",
						  d.current_action, d.session_id);
				continue;
			}
			// action_ret == 0: section names are stored as the current action when a user
			// enters a board; keep the row and show the raw action instead of dropping the user.
			if (action_ret == 0)
			{
				d.current_action_title = NULL;
			}
		}
		d.login_tm = s.login_tm;
		d.last_tm = s.last_tm;
		p_online_list->users[out_cnt] = d;
		out_cnt++;
	}

	for (i = 0; i < out_cnt; i++)
	{
		p_online_list->index_uid[i].uid = p_online_list->users[i].user_info.uid;
		p_online_list->index_uid[i].id = i;
	}
	if (out_cnt > 0)
	{
		qsort(p_online_list->index_uid, (size_t)out_cnt, sizeof(USER_INFO_INDEX_UID), user_info_index_uid_comp);
	}
	p_online_list->user_count = out_cnt;

	return 0;
}

USER_LIST *user_list_pool_get_new_list(void)
{
	if (p_user_list_pool == NULL)
	{
		log_error("p_user_list_pool not initialized");
		return NULL;
	}
	return &(p_user_list_pool->user_list[p_user_list_pool->user_list_index_new]);
}

USER_ONLINE_LIST *user_list_pool_get_new_online_list(void)
{
	if (p_user_list_pool == NULL)
	{
		log_error("p_user_list_pool not initialized");
		return NULL;
	}
	return &(p_user_list_pool->user_online_list[p_user_list_pool->user_online_list_index_new]);
}

int user_list_pool_publish_list(void)
{
	int tmp;

	if (p_user_list_pool == NULL)
	{
		log_error("p_user_list_pool not initialized");
		return -1;
	}
	if (user_list_rw_lock() < 0)
	{
		log_error("user_list_rw_lock() error");
		return -3;
	}

	tmp = p_user_list_pool->user_list_index_current;
	p_user_list_pool->user_list_index_current = p_user_list_pool->user_list_index_new;
	p_user_list_pool->user_list_index_new = tmp;

	if (user_list_rw_unlock() < 0)
	{
		log_error("user_list_rw_unlock() error");
		return -3;
	}
	return 0;
}

int user_list_pool_publish_online_list(const int *p_login_count)
{
	int tmp;

	if (p_user_list_pool == NULL)
	{
		log_error("p_user_list_pool not initialized");
		return -1;
	}
	if (user_list_rw_lock() < 0)
	{
		log_error("user_list_rw_lock() error");
		return -3;
	}

	tmp = p_user_list_pool->user_online_list_index_current;
	p_user_list_pool->user_online_list_index_current = p_user_list_pool->user_online_list_index_new;
	p_user_list_pool->user_online_list_index_new = tmp;
	if (p_login_count != NULL)
	{
		p_user_list_pool->user_login_count = *p_login_count;
	}

	if (user_list_rw_unlock() < 0)
	{
		log_error("user_list_rw_unlock() error");
		return -3;
	}
	return 0;
}

int user_list_pool_replace_online(const USER_ONLINE_LIST *src)
{
	USER_ONLINE_LIST *dst;
	int i;

	if (p_user_list_pool == NULL)
	{
		log_error("p_user_list_pool not initialized");
		return -1;
	}
	if (src == NULL)
	{
		log_error("NULL pointer error");
		return -1;
	}
	if (src->user_count < 0 || src->user_count > BBS_max_user_online_count)
	{
		log_error("Invalid online user count %d", src->user_count);
		return -1;
	}
	if (src->guest_count < 0)
	{
		log_error("Invalid online guest count %d", src->guest_count);
		return -1;
	}

	dst = user_list_pool_get_new_online_list();
	if (dst == NULL)
	{
		return -1;
	}

	for (i = 0; i < src->user_count; i++)
	{
		USER_ONLINE_INFO row = src->users[i];
		dst->users[i] = row;
	}
	dst->user_count = src->user_count;
	dst->guest_count = src->guest_count;

	if (user_online_list_prepare(dst) != 0)
	{
		log_error("user_online_list_prepare() error");
		return -1;
	}
	return user_list_pool_publish_online_list(NULL);
}

int user_list_try_rd_lock(int wait_sec)
{
#ifdef HAVE_SYSTEM_V
	struct sembuf sops[2];
#endif
	struct timespec timeout;
	int ret = 0;

	if (p_user_list_pool == NULL)
	{
		log_error("p_user_list_pool not initialized");
		return -1;
	}

	timeout.tv_sec = wait_sec;
	timeout.tv_nsec = 0;

#ifdef HAVE_SYSTEM_V
	sops[0].sem_num = 1; // w_sem
	sops[0].sem_op = 0;	 // wait until unlocked
	sops[0].sem_flg = 0;

	sops[1].sem_num = 0;		// r_sem
	sops[1].sem_op = 1;			// lock
	sops[1].sem_flg = SEM_UNDO; // undo on terminate

	ret = lbbs_semtimedop(p_user_list_pool->semid, sops, 2, &timeout);
	if (ret == -1 && errno != EAGAIN && errno != EINTR)
	{
		log_error("semop(lock read) error %d", errno);
	}
#else
	if (lbbs_sem_timedwait(&(p_user_lock->sem), &timeout) == -1)
	{
		if (errno != ETIMEDOUT && errno != EAGAIN && errno != EINTR)
		{
			log_error("sem_timedwait() error %d", errno);
		}
		return -1;
	}

	if (p_user_lock->write_lock_count == 0)
	{
		p_user_lock->read_lock_count++;
	}
	else
	{
		errno = EAGAIN;
		ret = -1;
	}

	if (sem_post(&(p_user_lock->sem)) == -1)
	{
		log_error("sem_post() error %d", errno);
		return -1;
	}
#endif

	return ret;
}

int user_list_try_rw_lock(int wait_sec)
{
#ifdef HAVE_SYSTEM_V
	struct sembuf sops[3];
#endif
	struct timespec timeout;
	int ret = 0;

	if (p_user_list_pool == NULL)
	{
		log_error("p_user_list_pool not initialized");
		return -1;
	}

	timeout.tv_sec = wait_sec;
	timeout.tv_nsec = 0;

#ifdef HAVE_SYSTEM_V
	sops[0].sem_num = 1; // w_sem
	sops[0].sem_op = 0;	 // wait until unlocked
	sops[0].sem_flg = 0;

	sops[1].sem_num = 1;		// w_sem
	sops[1].sem_op = 1;			// lock
	sops[1].sem_flg = SEM_UNDO; // undo on terminate

	sops[2].sem_num = 0; // r_sem
	sops[2].sem_op = 0;	 // wait until unlocked
	sops[2].sem_flg = 0;

	ret = lbbs_semtimedop(p_user_list_pool->semid, sops, 3, &timeout);
	if (ret == -1 && errno != EAGAIN && errno != EINTR)
	{
		log_error("semop(lock write) error %d", errno);
	}
#else
	if (lbbs_sem_timedwait(&(p_user_lock->sem), &timeout) == -1)
	{
		if (errno != ETIMEDOUT && errno != EAGAIN && errno != EINTR)
		{
			log_error("sem_timedwait() error %d", errno);
		}
		return -1;
	}

	if (p_user_lock->read_lock_count == 0 && p_user_lock->write_lock_count == 0)
	{
		p_user_lock->write_lock_count++;
	}
	else
	{
		errno = EAGAIN;
		ret = -1;
	}

	if (sem_post(&(p_user_lock->sem)) == -1)
	{
		log_error("sem_post() error %d", errno);
		return -1;
	}
#endif

	return ret;
}

int user_list_rd_unlock(void)
{
#ifdef HAVE_SYSTEM_V
	struct sembuf sops[2];
#endif
	int ret = 0;

	if (p_user_list_pool == NULL)
	{
		log_error("p_user_list_pool not initialized");
		return -1;
	}

#ifdef HAVE_SYSTEM_V
	sops[0].sem_num = 0;					 // r_sem
	sops[0].sem_op = -1;					 // unlock
	sops[0].sem_flg = IPC_NOWAIT | SEM_UNDO; // no wait

	ret = semop(p_user_list_pool->semid, sops, 1);
	if (ret == -1 && errno != EAGAIN && errno != EINTR)
	{
		log_error("semop(unlock read) error %d", errno);
	}
#else
	if (sem_wait(&(p_user_lock->sem)) == -1)
	{
		if (errno != ETIMEDOUT && errno != EAGAIN && errno != EINTR)
		{
			log_error("sem_wait() error %d", errno);
		}
		return -1;
	}

	if (p_user_lock->read_lock_count > 0)
	{
		p_user_lock->read_lock_count--;
	}
	else
	{
		log_error("read_lock_count already 0");
	}

	if (sem_post(&(p_user_lock->sem)) == -1)
	{
		log_error("sem_post() error %d", errno);
		return -1;
	}
#endif

	return ret;
}

int user_list_rw_unlock(void)
{
#ifdef HAVE_SYSTEM_V
	struct sembuf sops[1];
#endif
	int ret = 0;

	if (p_user_list_pool == NULL)
	{
		log_error("p_user_list_pool not initialized");
		return -1;
	}

#ifdef HAVE_SYSTEM_V
	sops[0].sem_num = 1;					 // w_sem
	sops[0].sem_op = -1;					 // unlock
	sops[0].sem_flg = IPC_NOWAIT | SEM_UNDO; // no wait

	ret = semop(p_user_list_pool->semid, sops, 1);
	if (ret == -1 && errno != EAGAIN && errno != EINTR)
	{
		log_error("semop(unlock write) error %d", errno);
	}
#else
	if (sem_wait(&(p_user_lock->sem)) == -1)
	{
		if (errno != ETIMEDOUT && errno != EAGAIN && errno != EINTR)
		{
			log_error("sem_wait() error %d", errno);
		}
		return -1;
	}

	if (p_user_lock->write_lock_count > 0)
	{
		p_user_lock->write_lock_count--;
	}
	else
	{
		log_error("write_lock_count already 0");
	}

	if (sem_post(&(p_user_lock->sem)) == -1)
	{
		log_error("sem_post() error %d", errno);
		return -1;
	}
#endif

	return ret;
}

int user_list_rd_lock(void)
{
	int timer = 0;
	int ret = -1;
	time_t tm_first_failure = 0;

	if (p_user_list_pool == NULL)
	{
		log_error("p_user_list_pool not initialized");
		return -1;
	}

	while (!SYS_server_exit)
	{
		ret = user_list_try_rd_lock(USER_LIST_TRY_LOCK_WAIT_TIME);
		if (ret == 0) // success
		{
			break;
		}
		else if (errno == EAGAIN || errno == EINTR) // retry
		{
			timer++;
			if (timer % USER_LIST_TRY_LOCK_TIMES == 0)
			{
				log_error("user_list_try_rd_lock() tried %d times", timer);

				if (time(NULL) - tm_first_failure >= USER_LIST_DEAD_LOCK_TIMEOUT)
				{
					log_error("Unable to acquire rw_lock for %ld seconds", time(NULL) - tm_first_failure);
#ifndef HAVE_SYSTEM_V
					user_list_reset_lock();
					log_error("Reset POSIX semaphore to resolve dead lock");
#endif
					break;
				}
			}
			usleep(100 * 1000); // 0.1 second
		}
		else // failed
		{
			log_error("user_list_try_rd_lock() failed");
			break;
		}
	}

	return ret;
}

int user_list_rw_lock(void)
{
	int timer = 0;
	int ret = -1;
	time_t tm_first_failure = 0;

	if (p_user_list_pool == NULL)
	{
		log_error("p_user_list_pool not initialized");
		return -1;
	}

	while (!SYS_server_exit)
	{
		ret = user_list_try_rw_lock(USER_LIST_TRY_LOCK_WAIT_TIME);
		if (ret == 0) // success
		{
			break;
		}
		else if (errno == EAGAIN || errno == EINTR) // retry
		{
			timer++;
			if (timer % USER_LIST_TRY_LOCK_TIMES == 0)
			{
				log_error("user_list_try_rw_lock() tried %d times", timer);

				if (time(NULL) - tm_first_failure >= USER_LIST_DEAD_LOCK_TIMEOUT)
				{
					log_error("Unable to acquire rw_lock for %ld seconds", time(NULL) - tm_first_failure);
#ifndef HAVE_SYSTEM_V
					user_list_reset_lock();
					log_error("Reset POSIX semaphore to resolve dead lock");
#endif
					break;
				}
			}
			usleep(100 * 1000); // 0.1 second
		}
		else // failed
		{
			log_error("user_list_try_rw_lock() failed");
			break;
		}
	}

	return ret;
}

#ifndef HAVE_SYSTEM_V
int user_list_reset_lock(void)
{
	if (p_user_list_pool == NULL)
	{
		log_error("p_user_list_pool not initialized");
		return -1;
	}

	if (lbbs_sem_destroy(&(p_user_lock->sem)) == -1)
	{
		log_error("sem_destroy() error (%d)", errno);
	}

	p_user_lock->read_lock_count = 0;
	p_user_lock->write_lock_count = 0;

	if (lbbs_sem_init(&(p_user_lock->sem), 1, 1) == -1)
	{
		log_error("sem_init() error (%d)", errno);
	}

	return 0;
}
#endif

int query_user_list(int page_id, int page_size, USER_INFO *p_users, int *p_user_count, int *p_page_count)
{
	int ret = 0;
	int user_count;

	if (p_users == NULL || p_user_count == NULL || p_page_count == NULL || page_size <= 0)
	{
		log_error("Invalid parameter error");
		return -1;
	}

	*p_user_count = 0;
	*p_page_count = 0;

	// acquire lock of user list
	if (user_list_rd_lock() < 0)
	{
		log_error("user_list_rd_lock() error");
		return -2;
	}

	user_count = p_user_list_pool->user_list[p_user_list_pool->user_list_index_current].user_count;

	if (user_count == 0)
	{
		// empty list
		ret = 0;
		goto cleanup;
	}

	*p_page_count = (user_count + page_size - 1) / page_size;

	if (page_id < 0 || page_id >= *p_page_count)
	{
		log_error("Invalid page_id = %d, not in range [0, %d)", page_id, *p_page_count);
		ret = -3;
		goto cleanup;
	}

	*p_user_count = MIN(page_size, user_count - page_id * page_size);

	memcpy(p_users,
		   p_user_list_pool->user_list[p_user_list_pool->user_list_index_current].users + page_id * page_size,
		   sizeof(USER_INFO) * (size_t)(*p_user_count));

cleanup:
	// release lock of user list
	if (user_list_rd_unlock() < 0)
	{
		log_error("user_list_rd_unlock() error");
		ret = -1;
	}

	return ret;
}

int query_user_online_list(int page_id, int page_size, USER_ONLINE_INFO *p_online_users, int *p_user_count, int *p_page_count)
{
	int ret = 0;
	int user_count;

	if (p_online_users == NULL || p_user_count == NULL || p_page_count == NULL || page_size <= 0)
	{
		log_error("Invalid parameter error");
		return -1;
	}

	*p_user_count = 0;
	*p_page_count = 0;

	// acquire lock of user list
	if (user_list_rd_lock() < 0)
	{
		log_error("user_list_rd_lock() error");
		return -2;
	}

	user_count = p_user_list_pool->user_online_list[p_user_list_pool->user_online_list_index_current].user_count;

	if (user_count == 0)
	{
		// empty list
		ret = 0;
		goto cleanup;
	}

	*p_page_count = (user_count + page_size - 1) / page_size;

	if (page_id < 0 || page_id >= *p_page_count)
	{
		log_error("Invalid page_id = %d, not in range [0, %d)", page_id, *p_page_count);
		ret = -3;
		goto cleanup;
	}

	*p_user_count = MIN(page_size, user_count - page_id * page_size);

	memcpy(p_online_users,
		   p_user_list_pool->user_online_list[p_user_list_pool->user_online_list_index_current].users + page_id * page_size,
		   sizeof(USER_ONLINE_INFO) * (size_t)(*p_user_count));

cleanup:
	// release lock of user list
	if (user_list_rd_unlock() < 0)
	{
		log_error("user_list_rd_unlock() error");
		ret = -1;
	}

	return ret;
}

int query_user_list_by_prefix(const char *prefix, int page_id, int page_size,
							  USER_INFO *p_users, int *p_user_count, int *p_page_count)
{
	int ret = 0;
	int user_count;
	int match_count = 0;
	int copy_count = 0;
	int left;
	int right;
	int mid;
	int first;
	int start;
	size_t prefix_len;
	int comp;
	int i;

	if (prefix == NULL || prefix[0] == '\0' || p_users == NULL || p_user_count == NULL ||
		p_page_count == NULL || page_size <= 0)
	{
		log_error("Invalid parameter error");
		return -1;
	}

	*p_user_count = 0;
	*p_page_count = 0;
	prefix_len = strlen(prefix);
	start = page_id * page_size;

	if (user_list_rd_lock() < 0)
	{
		log_error("user_list_rd_lock() error");
		return -2;
	}

	user_count = p_user_list_pool->user_list[p_user_list_pool->user_list_index_current].user_count;
	if (user_count == 0)
	{
		ret = 0;
		goto cleanup;
	}

	left = 0;
	right = user_count - 1;
	while (left < right)
	{
		mid = (left + right) / 2;
		comp = strncasecmp(prefix,
						   p_user_list_pool->user_list[p_user_list_pool->user_list_index_current].users[mid].username,
						   prefix_len);
		if (comp < 0)
		{
			right = mid - 1;
		}
		else if (comp > 0)
		{
			left = mid + 1;
		}
		else
		{
			left = mid;
			break;
		}
	}

	if (strncasecmp(prefix,
					p_user_list_pool->user_list[p_user_list_pool->user_list_index_current].users[left].username,
					prefix_len) != 0)
	{
		ret = 0;
		goto cleanup;
	}

	first = 0;
	right = left;
	while (first < right)
	{
		mid = (first + right) / 2;
		comp = strncasecmp(prefix,
						   p_user_list_pool->user_list[p_user_list_pool->user_list_index_current].users[mid].username,
						   prefix_len);
		if (comp > 0)
		{
			first = mid + 1;
		}
		else if (comp == 0)
		{
			right = mid;
		}
		else
		{
			log_error("Bug: left=%d right=%d mid=%d", first, right, mid);
			ret = -2;
			goto cleanup;
		}
	}

	for (i = first; i < user_count; i++)
	{
		if (strncasecmp(prefix,
						p_user_list_pool->user_list[p_user_list_pool->user_list_index_current].users[i].username,
						prefix_len) != 0)
		{
			break;
		}
		match_count++;
	}

	if (match_count == 0)
	{
		ret = 0;
		goto cleanup;
	}

	*p_page_count = (match_count + page_size - 1) / page_size;
	if (page_id < 0 || page_id >= *p_page_count)
	{
		log_error("Invalid page_id = %d, not in range [0, %d)", page_id, *p_page_count);
		ret = -3;
		goto cleanup;
	}

	copy_count = MIN(page_size, match_count - start);
	for (i = 0; i < copy_count; i++)
	{
		p_users[i] = p_user_list_pool->user_list[p_user_list_pool->user_list_index_current].users[first + start + i];
	}
	*p_user_count = copy_count;

cleanup:
	if (user_list_rd_unlock() < 0)
	{
		log_error("user_list_rd_unlock() error");
		ret = -1;
	}

	return ret;
}

int query_user_online_list_by_prefix(const char *prefix, int page_id, int page_size,
									 USER_ONLINE_INFO *p_online_users, int *p_user_count, int *p_page_count)
{
	int ret = 0;
	int match_count = 0;
	int copy_count = 0;
	int start;
	size_t prefix_len;
	int i;

	if (prefix == NULL || prefix[0] == '\0' || p_online_users == NULL || p_user_count == NULL ||
		p_page_count == NULL || page_size <= 0)
	{
		log_error("Invalid parameter error");
		return -1;
	}

	*p_user_count = 0;
	*p_page_count = 0;
	prefix_len = strlen(prefix);
	start = page_id * page_size;

	if (user_list_rd_lock() < 0)
	{
		log_error("user_list_rd_lock() error");
		return -2;
	}

	for (i = 0; i < p_user_list_pool->user_online_list[p_user_list_pool->user_online_list_index_current].user_count; i++)
	{
		const USER_ONLINE_INFO *p_user = &p_user_list_pool->user_online_list[p_user_list_pool->user_online_list_index_current].users[i];

		if (strncasecmp(p_user->user_info.username, prefix, prefix_len) == 0)
		{
			match_count++;
		}
	}

	if (match_count == 0)
	{
		ret = 0;
		goto cleanup;
	}

	*p_page_count = (match_count + page_size - 1) / page_size;
	if (page_id < 0 || page_id >= *p_page_count)
	{
		log_error("Invalid page_id = %d, not in range [0, %d)", page_id, *p_page_count);
		ret = -3;
		goto cleanup;
	}

	for (i = 0, match_count = 0; i < p_user_list_pool->user_online_list[p_user_list_pool->user_online_list_index_current].user_count; i++)
	{
		const USER_ONLINE_INFO *p_user = &p_user_list_pool->user_online_list[p_user_list_pool->user_online_list_index_current].users[i];

		if (strncasecmp(p_user->user_info.username, prefix, prefix_len) != 0)
		{
			continue;
		}
		if (match_count >= start && copy_count < page_size)
		{
			p_online_users[copy_count++] = *p_user;
		}
		match_count++;
		if (copy_count >= page_size)
		{
			break;
		}
	}
	*p_user_count = copy_count;

cleanup:
	if (user_list_rd_unlock() < 0)
	{
		log_error("user_list_rd_unlock() error");
		ret = -1;
	}

	return ret;
}

int get_user_list_count(int *p_user_cnt)
{
	if (p_user_cnt == NULL)
	{
		log_error("NULL pointer error");
		return -1;
	}

	// acquire lock of user list
	if (user_list_rd_lock() < 0)
	{
		log_error("user_list_rd_lock() error");
		return -2;
	}

	*p_user_cnt = p_user_list_pool->user_list[p_user_list_pool->user_list_index_current].user_count;

	// release lock of user list
	if (user_list_rd_unlock() < 0)
	{
		log_error("user_list_rd_unlock() error");
		return -2;
	}

	return 0;
}

int get_user_online_list_count(int *p_user_cnt, int *p_guest_cnt)
{
	if (p_user_cnt == NULL || p_guest_cnt == NULL)
	{
		log_error("NULL pointer error");
		return -1;
	}

	// acquire lock of user list
	if (user_list_rd_lock() < 0)
	{
		log_error("user_list_rd_lock() error");
		return -2;
	}

	*p_user_cnt = p_user_list_pool->user_online_list[p_user_list_pool->user_online_list_index_current].user_count;
	*p_guest_cnt = p_user_list_pool->user_online_list[p_user_list_pool->user_online_list_index_current].guest_count;

	// release lock of user list
	if (user_list_rd_unlock() < 0)
	{
		log_error("user_list_rd_unlock() error");
		return -2;
	}

	return 0;
}

int get_user_login_count(int *p_login_cnt)
{
	if (p_login_cnt == NULL)
	{
		log_error("NULL pointer error");
		return -1;
	}

	*p_login_cnt = p_user_list_pool->user_login_count;

	return 0;
}

int query_user_info(int32_t id, USER_INFO *p_user)
{
	int ret = 0;

	if (p_user == NULL)
	{
		log_error("NULL pointer error");
		return -1;
	}

	// acquire lock of user list
	if (user_list_rd_lock() < 0)
	{
		log_error("user_list_rd_lock() error");
		return -2;
	}

	if (id >= 0 && id < p_user_list_pool->user_list[p_user_list_pool->user_list_index_current].user_count) // Found
	{
		*p_user = p_user_list_pool->user_list[p_user_list_pool->user_list_index_current].users[id];
		ret = 1;
	}

	// release lock of user list
	if (user_list_rd_unlock() < 0)
	{
		log_error("user_list_rd_unlock() error");
		ret = -1;
	}

	return ret;
}

int query_user_info_by_uid(int32_t uid, USER_INFO *p_user, char *p_intro_buf, size_t intro_buf_len)
{
	int left;
	int right;
	int mid;
	int32_t id;
	int ret = 0;

	if (p_user == NULL)
	{
		log_error("NULL pointer error");
		return -1;
	}

	// acquire lock of user list
	if (user_list_rd_lock() < 0)
	{
		log_error("user_list_rd_lock() error");
		return -2;
	}

	left = 0;
	right = p_user_list_pool->user_list[p_user_list_pool->user_list_index_current].user_count - 1;

	while (left < right)
	{
		mid = (left + right) / 2;
		if (uid < p_user_list_pool->user_list[p_user_list_pool->user_list_index_current].index_uid[mid].uid)
		{
			right = mid - 1;
		}
		else if (uid > p_user_list_pool->user_list[p_user_list_pool->user_list_index_current].index_uid[mid].uid)
		{
			left = mid + 1;
		}
		else // if (uid == p_user_list_pool->user_list[p_user_list_pool->user_list_index_current].index_uid[mid].uid)
		{
			left = mid;
			break;
		}
	}

	if (uid == p_user_list_pool->user_list[p_user_list_pool->user_list_index_current].index_uid[left].uid) // Found
	{
		id = p_user_list_pool->user_list[p_user_list_pool->user_list_index_current].index_uid[left].id;
		*p_user = p_user_list_pool->user_list[p_user_list_pool->user_list_index_current].users[id];
		ret = 1;

		if (p_intro_buf != NULL)
		{
			strncpy(p_intro_buf, p_user_list_pool->user_list[p_user_list_pool->user_list_index_current].users[id].intro, intro_buf_len - 1);
			p_intro_buf[intro_buf_len - 1] = '\0';
			p_user->intro = p_intro_buf;
		}
	}

	// release lock of user list
	if (user_list_rd_unlock() < 0)
	{
		log_error("user_list_rd_unlock() error");
		ret = -1;
	}

	return ret;
}

int query_user_info_by_username(const char *username_prefix, int max_user_cnt,
								int32_t uid_list[], char username_list[][BBS_username_max_len + 1])
{
	int left;
	int right;
	int mid;
	int left_save;
	int ret = 0;
	size_t prefix_len;
	int comp;
	int i;

	if (username_prefix == NULL || uid_list == NULL || username_list == NULL)
	{
		log_error("NULL pointer error");
		return -1;
	}

	prefix_len = strlen(username_prefix);

	// acquire lock of user list
	if (user_list_rd_lock() < 0)
	{
		log_error("user_list_rd_lock() error");
		return -2;
	}

	left = 0;
	right = p_user_list_pool->user_list[p_user_list_pool->user_list_index_current].user_count - 1;

	while (left < right)
	{
		mid = (left + right) / 2;
		comp = strncasecmp(username_prefix, p_user_list_pool->user_list[p_user_list_pool->user_list_index_current].users[mid].username, prefix_len);
		if (comp < 0)
		{
			right = mid - 1;
		}
		else if (comp > 0)
		{
			left = mid + 1;
		}
		else // if (comp == 0)
		{
			left = mid;
			break;
		}
	}

	if (strncasecmp(username_prefix, p_user_list_pool->user_list[p_user_list_pool->user_list_index_current].users[left].username, prefix_len) == 0) // Found
	{
		log_debug("Debug: match found, pos=%d", left);

		left_save = left;
		right = left;
		left = 0;

		while (left < right)
		{
			mid = (left + right) / 2;
			comp = strncasecmp(username_prefix, p_user_list_pool->user_list[p_user_list_pool->user_list_index_current].users[mid].username, prefix_len);
			if (comp > 0)
			{
				left = mid + 1;
			}
			else if (comp == 0)
			{
				right = mid;
			}
			else // if (comp < 0)
			{
				log_error("Bug: left=%d right=%d mid=%d", left, right, mid);
				ret = -2;
				goto cleanup;
			}
		}

		log_debug("Debug: first match found, pos=%d", right);

		left = left_save;
		left_save = right;
		right = p_user_list_pool->user_list[p_user_list_pool->user_list_index_current].user_count - 1;

		while (left < right)
		{
			mid = (left + right) / 2 + (left + right) % 2;
			comp = strncasecmp(username_prefix, p_user_list_pool->user_list[p_user_list_pool->user_list_index_current].users[mid].username, prefix_len);
			if (comp < 0)
			{
				right = mid - 1;
			}
			else if (comp == 0)
			{
				left = mid;
			}
			else // if (comp > 0)
			{
				log_error("Bug: left=%d right=%d mid=%d", left, right, mid);
				ret = -2;
				goto cleanup;
			}
		}

		log_debug("Debug: last match found, pos=%d", left);

		right = left;
		left = left_save;

		for (i = 0; i < max_user_cnt && left + i <= right; i++)
		{
			uid_list[i] = p_user_list_pool->user_list[p_user_list_pool->user_list_index_current].users[left + i].uid;
			strncpy(username_list[i], p_user_list_pool->user_list[p_user_list_pool->user_list_index_current].users[left + i].username, sizeof(username_list[i]) - 1);
			username_list[i][sizeof(username_list[i]) - 1] = '\0';
		}
		ret = i;
	}

cleanup:
	// release lock of user list
	if (user_list_rd_unlock() < 0)
	{
		log_error("user_list_rd_unlock() error");
		ret = -1;
	}

	return ret;
}

int query_user_online_info(int32_t id, USER_ONLINE_INFO *p_user)
{
	int ret = 0;

	if (p_user == NULL)
	{
		log_error("NULL pointer error");
		return -1;
	}

	// acquire lock of user list
	if (user_list_rd_lock() < 0)
	{
		log_error("user_list_rd_lock() error");
		return -2;
	}

	if (id >= 0 && id < p_user_list_pool->user_online_list[p_user_list_pool->user_online_list_index_current].user_count) // Found
	{
		*p_user = p_user_list_pool->user_online_list[p_user_list_pool->user_online_list_index_current].users[id];
		ret = 1;
	}

	// release lock of user list
	if (user_list_rd_unlock() < 0)
	{
		log_error("user_list_rd_unlock() error");
		ret = -1;
	}

	return ret;
}

int query_user_online_info_by_uid(int32_t uid, USER_ONLINE_INFO *p_users, int *p_user_cnt, int start_id)
{
	int left;
	int right;
	int mid;
	int32_t id;
	int ret = 0;
	int i;
	int user_cnt;

	if (p_users == NULL || p_user_cnt == NULL)
	{
		log_error("NULL pointer error");
		return -1;
	}

	user_cnt = *p_user_cnt;
	*p_user_cnt = 0;

	// acquire lock of user list
	if (user_list_rd_lock() < 0)
	{
		log_error("user_list_rd_lock() error");
		return -2;
	}

	left = start_id;
	right = p_user_list_pool->user_online_list[p_user_list_pool->user_online_list_index_current].user_count - 1;

	while (left < right)
	{
		mid = (left + right) / 2;
		if (uid < p_user_list_pool->user_online_list[p_user_list_pool->user_online_list_index_current].index_uid[mid].uid)
		{
			right = mid - 1;
		}
		else if (uid > p_user_list_pool->user_online_list[p_user_list_pool->user_online_list_index_current].index_uid[mid].uid)
		{
			left = mid + 1;
		}
		else // if (uid == p_user_list_pool->user_online_list[p_user_list_pool->user_online_list_index_current].index_uid[mid].uid)
		{
			left = mid;
			break;
		}
	}

	if (uid == p_user_list_pool->user_online_list[p_user_list_pool->user_online_list_index_current].index_uid[left].uid)
	{
		right = left;
		left = start_id;

		while (left < right)
		{
			mid = (left + right) / 2;
			if (uid - 1 < p_user_list_pool->user_online_list[p_user_list_pool->user_online_list_index_current].index_uid[mid].uid)
			{
				right = mid;
			}
			else // if (uid - 1 >= p_user_list_pool->user_online_list[p_user_list_pool->user_online_list_index_current].index_uid[mid].uid)
			{
				left = mid + 1;
			}
		}

		for (i = 0;
			 left < p_user_list_pool->user_online_list[p_user_list_pool->user_online_list_index_current].user_count && i < user_cnt &&
			 uid == p_user_list_pool->user_online_list[p_user_list_pool->user_online_list_index_current].index_uid[left].uid;
			 left++, i++)
		{
			id = p_user_list_pool->user_online_list[p_user_list_pool->user_online_list_index_current].index_uid[left].id;
			p_users[i] = p_user_list_pool->user_online_list[p_user_list_pool->user_online_list_index_current].users[id];
		}

		if (i > 0)
		{
			*p_user_cnt = i;
			ret = 1;
		}
	}

	// release lock of user list
	if (user_list_rd_unlock() < 0)
	{
		log_error("user_list_rd_unlock() error");
		ret = -1;
	}

	return ret;
}

int get_user_id_list(int32_t *p_uid_list, int *p_user_cnt, int start_uid)
{
	int left;
	int right;
	int mid;
	int ret = 0;
	int i;

	if (p_uid_list == NULL || p_user_cnt == NULL)
	{
		log_error("NULL pointer error");
		return -1;
	}

	// acquire lock of user list
	if (user_list_rd_lock() < 0)
	{
		log_error("user_list_rd_lock() error");
		return -2;
	}

	left = 0;
	right = p_user_list_pool->user_list[p_user_list_pool->user_list_index_current].user_count - 1;

	while (left < right)
	{
		mid = (left + right) / 2;
		if (start_uid < p_user_list_pool->user_list[p_user_list_pool->user_list_index_current].index_uid[mid].uid)
		{
			right = mid - 1;
		}
		else if (start_uid > p_user_list_pool->user_list[p_user_list_pool->user_list_index_current].index_uid[mid].uid)
		{
			left = mid + 1;
		}
		else // if (start_uid == p_user_list_pool->user_list[p_user_list_pool->user_list_index_current].index_uid[mid].uid)
		{
			left = mid;
			break;
		}
	}

	for (i = 0; i < *p_user_cnt && left + i < p_user_list_pool->user_list[p_user_list_pool->user_list_index_current].user_count; i++)
	{
		p_uid_list[i] = p_user_list_pool->user_list[p_user_list_pool->user_list_index_current].index_uid[left + i].uid;
	}
	*p_user_cnt = i;

	// release lock of user list
	if (user_list_rd_unlock() < 0)
	{
		log_error("user_list_rd_unlock() error");
		ret = -1;
	}

	return ret;
}

int user_stat_update(void)
{
	return user_stat_map_update(&(p_user_list_pool->user_stat_map));
}

int user_article_cnt_inc(int32_t uid, int n)
{
	return user_stat_article_cnt_inc(&(p_user_list_pool->user_stat_map), uid, n);
}

int get_user_article_cnt(int32_t uid)
{
	const USER_STAT *p_stat;
	int ret;

	ret = user_stat_get(&(p_user_list_pool->user_stat_map), uid, &p_stat);
	if (ret < 0)
	{
		log_error("user_stat_get(uid=%d) error: %d", uid, ret);
		return -1;
	}
	else if (ret == 0) // user not found
	{
		return -1;
	}

	return p_stat->article_count;
}
