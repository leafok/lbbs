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

#include <errno.h>
#include <fcntl.h>
#include <sys/file.h>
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

// Enviroment
const char CONF_BBSD[] = "conf/bbsd.conf";
const char CONF_MENU[] = "var/menu_merged.conf";
const char CONF_BBSNET[] = "conf/bbsnet.conf";
const char CONF_BWF[] = "conf/badwords.conf";
const char CONF_DENY_REG[] = "conf/deny_reg.conf";
const char CONF_TOP10_MENU[] = "var/bbs_top_menu.conf";
const char SSH_HOST_RSA_KEY_FILE[] = "conf/ssh_host_rsa_key";
const char SSH_HOST_ED25519_KEY_FILE[] = "conf/ssh_host_ed25519_key";
const char SSH_HOST_ECDSA_KEY_FILE[] = "conf/ssh_host_ecdsa_key";
const char SSH_KNOWN_HOSTS_FILE[] = "var/known_hosts";

const char LOG_FILE_INFO[] = "log/bbsd.log";
const char LOG_FILE_ERROR[] = "log/error.log";

const char DATA_WELCOME[] = "data/welcome.txt";
const char DATA_REGISTER[] = "data/register.txt";
const char DATA_GOODBYE[] = "data/goodbye.txt";
const char DATA_EULA[] = "data/eula.txt";
const char DATA_LICENSE[] = "data/license.txt";
const char DATA_COPYRIGHT[] = "data/copyright.txt";
const char DATA_VERSION[] = "data/version.txt";
const char DATA_LOGIN_ERROR[] = "data/login_error.txt";
const char DATA_ACTIVE_BOARD[] = "data/active_board.txt";
const char DATA_ARTICLE_HELP[] = "data/article_help.txt";
const char DATA_READER_HELP[] = "data/reader_help.txt";
const char DATA_USER_HELP[] = "data/user_help.txt";
const char DATA_MAIL_HELP[] = "data/mail_help.txt";
const char DATA_EDITOR_HELP[] = "data/editor_help.txt";

const char VAR_BBS_TOP[] = "var/bbs_top.txt";

const char VAR_ARTICLE_BLOCK_SHM[] = "var/article_block_shm.~";
const char VAR_SECTION_LIST_SHM[] = "var/section_list_shm.~";
const char VAR_TRIE_DICT_SHM[] = "var/trie_dict_shm.~";
const char VAR_USER_LIST_SHM[] = "var/user_list_shm.~";
const char VAR_MAIL_UNREAD_SHM[] = "var/mail_unread_shm.~";

// Created next to the pool anchors, inside the install directory, so a second install on the same
// host gets its own lock. Never unlinked: a lock file that gets replaced lets two holders lock two
// different inodes, which is exactly what the pool reclaim must not race with.
const char VAR_BBSD_LOCK[] = "var/bbsd.lock";

const char VAR_ARTICLE_CACHE_DIR[] = "var/articles";
const char VAR_EDIT_TEMP_DIR[] = "var/edit_temp";
const char VAR_GEN_EX_MENU_DIR[] = "var/gen_ex";
const char VAR_SECTION_AID_LOC_DIR[] = "var/section_aid_loc";

// File loader
const char *data_files_load_startup[] = {
	DATA_WELCOME,
	DATA_REGISTER,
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

// The pool names, the SysV keys and the pool anchor files are all derived from the install directory,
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
