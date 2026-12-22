/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * common
 *   - common definitions
 *
 * Copyright (C) 2004-2005, 2025-2026  Ling YE <leaflet@leafok.com>
 */

#ifndef _COMMON_H_
#define _COMMON_H_

#include <stddef.h>
#include <libssh/libssh.h>
#include <libssh/server.h>

#ifdef LBBS_GCOV_FLUSH
extern void __gcov_dump(void);
#define lbbs_gcov_flush() __gcov_dump()
#else
#define lbbs_gcov_flush() ((void)0)
#endif

enum common_constant_t
{
    LINE_BUFFER_LEN = 1024,
    FILE_PATH_LEN = 4096,
    FILE_NAME_LEN = 256,

    // Largest article content the editor and the article cache handle, in bytes
    ARTICLE_CONTENT_MAX_LEN = 1024 * 1024 * 4, // 4MB

    // Screen
    SCREEN_ROWS = 24,
    SCREEN_COLS = 80,

    TAB_SIZE = 4,

    // Network
    MAX_CLIENT_LIMIT = 10000,
    MAX_CLIENT_PER_IP_LIMIT = 10000,
    IP_ADDR_LEN = 50,
    MAX_EVENTS = 10,
};

// Version
extern const char APP_INFO[];
extern const char COPYRIGHT_INFO[];

// Enviroment
extern const char CONF_BBSD[];
extern const char CONF_MENU[];
extern const char CONF_BBSNET[];
extern const char CONF_BWF[];
extern const char CONF_DENY_REG[];
extern const char CONF_TOP10_MENU[];
extern const char SSH_HOST_RSA_KEY_FILE[];
extern const char SSH_HOST_ED25519_KEY_FILE[];
extern const char SSH_HOST_ECDSA_KEY_FILE[];
extern const char SSH_KNOWN_HOSTS_FILE[];

extern const char LOG_FILE_INFO[];
extern const char LOG_FILE_ERROR[];

extern const char DATA_WELCOME[];
extern const char DATA_REGISTER[];
extern const char DATA_GOODBYE[];
extern const char DATA_EULA[];
extern const char DATA_LICENSE[];
extern const char DATA_COPYRIGHT[];
extern const char DATA_VERSION[];
extern const char DATA_LOGIN_ERROR[];
extern const char DATA_ACTIVE_BOARD[];
extern const char DATA_ARTICLE_HELP[];
extern const char DATA_READER_HELP[];
extern const char DATA_USER_HELP[];
extern const char DATA_MAIL_HELP[];
extern const char DATA_EDITOR_HELP[];

extern const char VAR_BBS_TOP[];

extern const char VAR_ARTICLE_BLOCK_SHM[];
extern const char VAR_SECTION_LIST_SHM[];
extern const char VAR_TRIE_DICT_SHM[];
extern const char VAR_USER_LIST_SHM[];
extern const char VAR_MAIL_UNREAD_SHM[];

// The lock that keeps one install directory to a single bbsd, see bbsd_instance_lock()
extern const char VAR_BBSD_LOCK[];

extern const char VAR_ARTICLE_CACHE_DIR[];
extern const char VAR_EDIT_TEMP_DIR[];
extern const char VAR_GEN_EX_MENU_DIR[];
extern const char VAR_SECTION_AID_LOC_DIR[];

// File loader
extern const char *data_files_load_startup[];
extern const int data_files_load_startup_count;

// Network
extern char hostaddr_client[IP_ADDR_LEN];
extern int port_client;

// SSHv2
extern int SSH_v2;
extern ssh_session SSH_session;
extern ssh_channel SSH_channel;
extern ssh_event SSH_event;

// WebSocket
extern int WS_v2;

// Signal handler
extern void sig_hup_handler(int);
extern void sig_term_handler(int);
extern void sig_chld_handler(int);

// Instance lock
// Returns 0 once the directory is held for this process, -1 with EWOULDBLOCK when another bbsd
// started from it still holds it. The caller logs the failure; errno is left as the kernel set it.
extern int bbsd_instance_lock(const char *path);
extern void bbsd_instance_unlock(void);

// System
extern volatile int SYS_server_exit;
extern volatile int SYS_loader_process_count;
extern volatile int SYS_child_process_count;
extern volatile int SYS_child_exit;
extern volatile int SYS_conf_reload;
extern volatile int SYS_shutdown_incomplete;

#endif //_COMMON_H_
