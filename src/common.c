/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * common
 *   - common definitions
 *
 * Copyright (C) 2004-2005, 2025-2026  Ling YE <leaflet@leafok.com>
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "common.h"

#include "file_loader.h"
#include "log.h"
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

// Version
#ifdef __x86_64__
const char APP_INFO[] = PACKAGE_STRING " build (x86_64) on " __DATE__ " " __TIME__;
#else
#ifdef __aarch64__
const char APP_INFO[] = PACKAGE_STRING " build (aarch64) on " __DATE__ " " __TIME__;
#else
const char APP_INFO[] = PACKAGE_STRING " build (i386) on " __DATE__ " " __TIME__;
#endif
#endif

const char COPYRIGHT_INFO[] = "Copyright (C) 2004-2005, 2025-2026  Ling YE <leaflet@leafok.com>\n"
							  "This program comes with ABSOLUTELY NO WARRANTY.\n"
							  "This is free software, and you are welcome to redistribute it \n"
							  "under certain conditions; see the GNU General Public License \n"
							  "version 3 for details.\n";

struct path_reloc_t
{
	char *const path;
	const char *const name;
};

// Read-only site configuration, rebased onto BBS_config_dir
static const struct path_reloc_t config_file_paths[] = {
	{CONF_BBSD, "bbsd.conf"},
	{CONF_BBSNET, "bbsnet.conf"},
	{CONF_BWF, "badwords.conf"},
	{CONF_DENY_REG, "deny_reg.conf"},
	{SSH_HOST_RSA_KEY_FILE, "ssh_host_rsa_key"},
	{SSH_HOST_ED25519_KEY_FILE, "ssh_host_ed25519_key"},
	{SSH_HOST_ECDSA_KEY_FILE, "ssh_host_ecdsa_key"},
};

// Log files, rebased onto BBS_log_dir with the file names kept
static const struct path_reloc_t log_file_paths[] = {
	{LOG_FILE_INFO, "bbsd.log"},
	{LOG_FILE_ERROR, "error.log"},
	{LOG_FILE_INNBBSD_INFO, "innbbsd.log"},
	{LOG_FILE_INNBBSD_ERROR, "innbbsd_error.log"},
	{LOG_FILE_PHPBBD_INFO, "phpbbd.log"},
	{LOG_FILE_PHPBBD_ERROR, "phpbbd_error.log"},
};

// Generated and runtime state, rebased onto BBS_data_dir
static const struct path_reloc_t data_dir_paths[] = {
	{CONF_MENU, "menu_merged.conf"},
	{CONF_TOP10_MENU, "bbs_top_menu.conf"},
	{SSH_KNOWN_HOSTS_FILE, "known_hosts"},
	{VAR_BBS_TOP, "bbs_top.txt"},
	{VAR_ARTICLE_BLOCK_SHM, "article_block_shm.~"},
	{VAR_SECTION_LIST_SHM, "section_list_shm.~"},
	{VAR_TRIE_DICT_SHM, "trie_dict_shm.~"},
	{VAR_USER_LIST_SHM, "user_list_shm.~"},
	{VAR_MAIL_UNREAD_SHM, "mail_unread_shm.~"},
	{VAR_TRIE_DICT_SHM_INNBBSD, "trie_dict_shm_innbbsd.~"},
	{VAR_BBSD_LOCK, "bbsd.lock"},
	{VAR_ARTICLE_CACHE_DIR, "articles"},
	{VAR_EDIT_TEMP_DIR, "edit_temp"},
	{VAR_GEN_EX_MENU_DIR, "gen_ex"},
	{VAR_SECTION_AID_LOC_DIR, "section_aid_loc"},
};

// Screens the site editor maintains: read from <data_dir>/data/<name>, seeded from the install tree
static const struct path_reloc_t data_screen_paths[] = {
	{DATA_WELCOME, "data/welcome.txt"},
	{DATA_GOODBYE, "data/goodbye.txt"},
	{DATA_EULA, "data/eula.txt"},
	{DATA_LICENSE, "data/license.txt"},
	{DATA_COPYRIGHT, "data/copyright.txt"},
	{DATA_VERSION, "data/version.txt"},
	{DATA_LOGIN_ERROR, "data/login_error.txt"},
	{DATA_ACTIVE_BOARD, "data/active_board.txt"},
	{DATA_ARTICLE_HELP, "data/article_help.txt"},
	{DATA_READER_HELP, "data/reader_help.txt"},
	{DATA_USER_HELP, "data/user_help.txt"},
	{DATA_MAIL_HELP, "data/mail_help.txt"},
	{DATA_EDITOR_HELP, "data/editor_help.txt"},
};

// The install-layout strings live only in the relocation tables above, which paths_init() writes
// here before any of them is read; a tester that links this file without calling paths_init() has
// to pin the names it drives
char CONF_BBSD[FILE_PATH_LEN];
char CONF_MENU[FILE_PATH_LEN];
char CONF_BBSNET[FILE_PATH_LEN];
char CONF_BWF[FILE_PATH_LEN];
char CONF_DENY_REG[FILE_PATH_LEN];
char CONF_TOP10_MENU[FILE_PATH_LEN];
char SSH_HOST_RSA_KEY_FILE[FILE_PATH_LEN];
char SSH_HOST_ED25519_KEY_FILE[FILE_PATH_LEN];
char SSH_HOST_ECDSA_KEY_FILE[FILE_PATH_LEN];
char SSH_KNOWN_HOSTS_FILE[FILE_PATH_LEN];

char LOG_FILE_INFO[FILE_PATH_LEN];
char LOG_FILE_ERROR[FILE_PATH_LEN];
char LOG_FILE_INNBBSD_INFO[FILE_PATH_LEN];
char LOG_FILE_INNBBSD_ERROR[FILE_PATH_LEN];
char LOG_FILE_PHPBBD_INFO[FILE_PATH_LEN];
char LOG_FILE_PHPBBD_ERROR[FILE_PATH_LEN];

char DATA_WELCOME[FILE_PATH_LEN];
char DATA_GOODBYE[FILE_PATH_LEN];
char DATA_EULA[FILE_PATH_LEN];
char DATA_LICENSE[FILE_PATH_LEN];
char DATA_COPYRIGHT[FILE_PATH_LEN];
char DATA_VERSION[FILE_PATH_LEN];
char DATA_LOGIN_ERROR[FILE_PATH_LEN];
char DATA_ACTIVE_BOARD[FILE_PATH_LEN];
char DATA_ARTICLE_HELP[FILE_PATH_LEN];
char DATA_READER_HELP[FILE_PATH_LEN];
char DATA_USER_HELP[FILE_PATH_LEN];
char DATA_MAIL_HELP[FILE_PATH_LEN];
char DATA_EDITOR_HELP[FILE_PATH_LEN];

char VAR_BBS_TOP[FILE_PATH_LEN];

char VAR_ARTICLE_BLOCK_SHM[FILE_PATH_LEN];
char VAR_SECTION_LIST_SHM[FILE_PATH_LEN];
char VAR_TRIE_DICT_SHM[FILE_PATH_LEN];
char VAR_USER_LIST_SHM[FILE_PATH_LEN];
char VAR_MAIL_UNREAD_SHM[FILE_PATH_LEN];

// Its own shm: trie_dict_init() unlinks and recreates the object, so sharing
// VAR_TRIE_DICT_SHM would wipe bbsd's tag/word dictionaries
char VAR_TRIE_DICT_SHM_INNBBSD[FILE_PATH_LEN];

// Created next to the pool anchors, inside the data directory, so a second data directory on the same
// host gets its own lock. Never unlinked: a lock file that gets replaced lets two holders lock two
// different inodes, which is exactly what the pool reclaim must not race with.
char VAR_BBSD_LOCK[FILE_PATH_LEN];

char VAR_ARTICLE_CACHE_DIR[FILE_PATH_LEN];
char VAR_EDIT_TEMP_DIR[FILE_PATH_LEN];
char VAR_GEN_EX_MENU_DIR[FILE_PATH_LEN];
char VAR_SECTION_AID_LOC_DIR[FILE_PATH_LEN];

// Startup directories behind --config-dir / --data-dir / --log-dir; the defaults reproduce the install layout
char BBS_config_dir[FILE_PATH_LEN] = "conf";
char BBS_data_dir[FILE_PATH_LEN] = "var";
char BBS_log_dir[FILE_PATH_LEN] = "log";

// File loader
const char *data_files_load_startup[] = {
	DATA_WELCOME,
	DATA_GOODBYE,
	DATA_EULA,
	DATA_LICENSE,
	DATA_COPYRIGHT,
	DATA_VERSION,
	DATA_LOGIN_ERROR,
	DATA_ACTIVE_BOARD,
	DATA_ARTICLE_HELP,
	DATA_READER_HELP,
	DATA_USER_HELP,
	DATA_MAIL_HELP,
	DATA_EDITOR_HELP,
	VAR_BBS_TOP};

const int data_files_load_startup_count = sizeof(data_files_load_startup) / sizeof(const char *);

// Global declaration for sockets
char hostaddr_client[IP_ADDR_LEN];
int port_client;

// SSHv2
int SSH_v2 = 0;
ssh_session SSH_session;
ssh_channel SSH_channel;
ssh_event SSH_event;

// WebSocket
int WS_v2 = 0;

// Global declaration for system
volatile int SYS_server_exit = 0;
volatile int SYS_loader_process_count = 0;
volatile int SYS_child_process_count = 0;
volatile int SYS_child_exit = 0;
volatile int SYS_conf_reload = 0;
volatile int SYS_shutdown_incomplete = 0; // Set when the exit escalation gave up waiting for a process

// Common function
void sig_hup_handler(int i)
{
	SYS_conf_reload = 1;
}

void sig_term_handler(int i)
{
	SYS_server_exit = 1;
}

void sig_chld_handler(int i)
{
	SYS_child_exit = 1;
}

// The pool names, the SysV keys and the pool anchor files are all derived from the data directory,
// so a second bbsd started from the same one would unlink and reclaim what the running one still uses.
// A forked child inherits this descriptor, so the lock stays held as long as any process of the
// instance lives and the kernel drops it once the last one is gone, including after a SIGKILL.
static int bbsd_lock_fd = -1;

int bbsd_instance_lock(const char *path)
{
	int saved_errno;

	if (path == NULL)
	{
		errno = EINVAL;
		return -1;
	}

	if (bbsd_lock_fd >= 0)
	{
		return 0; // this process holds it already, the descriptor cannot be opened twice
	}

	bbsd_lock_fd = open(path, O_RDWR | O_CREAT | O_CLOEXEC, 0600);
	if (bbsd_lock_fd < 0)
	{
		return -1;
	}

	for (;;)
	{
		if (flock(bbsd_lock_fd, LOCK_EX | LOCK_NB) == 0)
		{
			return 0;
		}

		// The lock is non blocking, so anything but a pending signal is the answer
		if (errno != EINTR)
		{
			saved_errno = errno;
			close(bbsd_lock_fd);
			bbsd_lock_fd = -1;
			errno = saved_errno;
			return -1;
		}
	}
}

void bbsd_instance_unlock(void)
{
	if (bbsd_lock_fd < 0)
	{
		return;
	}

	flock(bbsd_lock_fd, LOCK_UN);
	close(bbsd_lock_fd);
	bbsd_lock_fd = -1;
}

static int data_dir_ensure(const char *path)
{
	if (mkdir(path, 0750) == 0 || errno == EEXIST)
	{
		return 0;
	}

	log_error("mkdir(%s) error (%d)", path, errno);

	return -1;
}

// A screen is seeded only while the runtime copy is missing: <data-dir>/data belongs to the site from then on
static int data_file_seed(const char *from, const char *to)
{
	int fd_from = -1;
	int fd_to = -1;
	struct stat sb;
	char buf[8192];
	ssize_t n;
	ssize_t written;
	int saved_errno = 0;

	if (stat(from, &sb) < 0) // The install tree ships nothing to seed from
	{
		return 0;
	}

	fd_to = open(to, O_WRONLY | O_CREAT | O_EXCL, 0640);
	if (fd_to < 0)
	{
		return (errno == EEXIST ? 0 : -1);
	}

	fd_from = open(from, O_RDONLY);
	if (fd_from < 0)
	{
		saved_errno = errno;
		goto fail;
	}

	for (;;)
	{
		n = read(fd_from, buf, sizeof(buf));
		if (n < 0)
		{
			if (errno == EINTR)
			{
				continue;
			}
			saved_errno = errno;
			goto fail;
		}
		if (n == 0)
		{
			break;
		}

		written = write(fd_to, buf, (size_t)n);
		if (written != n)
		{
			saved_errno = (written < 0 ? errno : ENOSPC);
			goto fail;
		}
	}

	close(fd_from);
	close(fd_to);

	return 0;

fail:
	if (fd_from >= 0)
	{
		close(fd_from);
	}
	close(fd_to);
	// A partial seed would win over the shipped file on every later start
	unlink(to);
	errno = saved_errno;

	return -1;
}

int paths_init(void)
{
	char target[FILE_PATH_LEN + FILE_NAME_LEN];
	char variant[FILE_PATH_LEN + FILE_NAME_LEN];
	char data_subdir[FILE_PATH_LEN + sizeof("/data") - 1];
	int i;

	for (i = 0; i < (int)(sizeof(config_file_paths) / sizeof(struct path_reloc_t)); i++)
	{
		if (snprintf(config_file_paths[i].path, FILE_PATH_LEN, "%s/%s", BBS_config_dir, config_file_paths[i].name) >= FILE_PATH_LEN)
		{
			log_error("Configuration path too long: %s/%s", BBS_config_dir, config_file_paths[i].name);
			return -1;
		}
	}

	if (data_dir_ensure(BBS_log_dir) < 0)
	{
		return -1;
	}

	for (i = 0; i < (int)(sizeof(log_file_paths) / sizeof(struct path_reloc_t)); i++)
	{
		if (snprintf(log_file_paths[i].path, FILE_PATH_LEN, "%s/%s", BBS_log_dir, log_file_paths[i].name) >= FILE_PATH_LEN)
		{
			log_error("Log path too long: %s/%s", BBS_log_dir, log_file_paths[i].name);
			return -1;
		}
	}

	for (i = 0; i < (int)(sizeof(data_dir_paths) / sizeof(struct path_reloc_t)); i++)
	{
		if (snprintf(data_dir_paths[i].path, FILE_PATH_LEN, "%s/%s", BBS_data_dir, data_dir_paths[i].name) >= FILE_PATH_LEN)
		{
			log_error("Data path too long: %s/%s", BBS_data_dir, data_dir_paths[i].name);
			return -1;
		}
	}

	if (data_dir_ensure(BBS_data_dir) < 0)
	{
		return -1;
	}

	snprintf(data_subdir, sizeof(data_subdir), "%s/data", BBS_data_dir);
	if (data_dir_ensure(data_subdir) < 0)
	{
		return -1;
	}

	for (i = 0; i < (int)(sizeof(data_screen_paths) / sizeof(struct path_reloc_t)); i++)
	{
		if (snprintf(target, sizeof(target), "%s/%s", BBS_data_dir, data_screen_paths[i].name) >= FILE_PATH_LEN)
		{
			log_error("Data path too long: %s/%s", BBS_data_dir, data_screen_paths[i].name);
			return -1;
		}

		if (data_file_seed(data_screen_paths[i].name, target) < 0)
		{
			log_error("seed(%s -> %s) error (%d)", data_screen_paths[i].name, target, errno);
		}

		// The widest-measure variant splits differently, so it is a separate shipped file
		if (snprintf(variant, sizeof(variant), "%s%s", target, FILE_VARIANT_SUFFIX) < FILE_PATH_LEN)
		{
			char from[FILE_PATH_LEN];

			if (snprintf(from, sizeof(from), "%s%s", data_screen_paths[i].name, FILE_VARIANT_SUFFIX) < FILE_PATH_LEN &&
				data_file_seed(from, variant) < 0)
			{
				log_error("seed(%s -> %s) error (%d)", from, variant, errno);
			}
		}

		snprintf(data_screen_paths[i].path, FILE_PATH_LEN, "%.*s", FILE_PATH_LEN - 1, target);
	}

	return 0;
}
