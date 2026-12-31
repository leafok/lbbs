/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * test_common
 *   - tester for common signal handlers and application constants
 *
 * Copyright (C) 2004-2005, 2025-2027  Ling YE <leaflet@leafok.com>
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "common.h"
#include "file_loader.h"
#include "log.h"
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/wait.h>

// Taken in a directory the test owns, so the daemon's own anchor files stay out of it
static const char INSTANCE_LOCK_FILE[] = "~test_common.lock";

// paths_init() logs its failures, but this tester links no log module
int log_printf(enum log_level_t log_level, const char *app_file, int app_line, const char *format, ...)
{
	(void)log_level;
	(void)app_file;
	(void)app_line;
	(void)format;

	return 0;
}

static int check_count = 0;
static int failed_count = 0;

static void check_int(long actual, long expected, const char *what)
{
	check_count++;

	if (actual != expected)
	{
		failed_count++;
		printf("FAILED: %s = %ld, expected %ld\n", what, actual, expected);
	}
}

static void check_true(int ok, const char *what)
{
	check_count++;

	if (!ok)
	{
		failed_count++;
		printf("FAILED: %s\n", what);
	}
}

static void section_report(int n)
{
	printf("Completed testing #%d: %d of %d checks passed\n", n, check_count - failed_count, check_count);
}

static void test_signal_handlers(void)
{
	printf("Testing #1 ...\n");

	check_int(SYS_conf_reload, 0, "SYS_conf_reload is 0 before the HUP handler runs");
	check_int(SYS_server_exit, 0, "SYS_server_exit is 0 before the TERM handler runs");
	check_int(SYS_child_exit, 0, "SYS_child_exit is 0 before the CHLD handler runs");
	check_int(SYS_child_process_count, 0, "SYS_child_process_count is 0 before any handler runs");

	// The handlers ignore the signum argument and only flip the corresponding volatile flag
	sig_hup_handler(1);
	check_int(SYS_conf_reload, 1, "sig_hup_handler() raises SYS_conf_reload");
	check_int(SYS_server_exit, 0, "sig_hup_handler() leaves SYS_server_exit alone");
	check_int(SYS_child_exit, 0, "sig_hup_handler() leaves SYS_child_exit alone");

	sig_term_handler(15);
	check_int(SYS_server_exit, 1, "sig_term_handler() raises SYS_server_exit");
	check_int(SYS_conf_reload, 1, "sig_term_handler() leaves SYS_conf_reload raised");
	check_int(SYS_child_exit, 0, "sig_term_handler() leaves SYS_child_exit alone");

	sig_chld_handler(17);
	check_int(SYS_child_exit, 1, "sig_chld_handler() raises SYS_child_exit");
	check_int(SYS_conf_reload, 1, "sig_chld_handler() leaves SYS_conf_reload raised");
	check_int(SYS_server_exit, 1, "sig_chld_handler() leaves SYS_server_exit raised");

	// Re-invocation is idempotent: the flags are set to 1, not incremented
	sig_hup_handler(1);
	sig_term_handler(15);
	sig_chld_handler(17);
	check_int(SYS_conf_reload, 1, "sig_hup_handler() stays at 1 on a second HUP");
	check_int(SYS_server_exit, 1, "sig_term_handler() stays at 1 on a second TERM");
	check_int(SYS_child_exit, 1, "sig_chld_handler() stays at 1 on a second CHLD");

	section_report(1);
}

static void test_constants(void)
{
	printf("Testing #2 ...\n");

	// Values that other modules and wire formats depend on; a silent change breaks them
	check_int(SCREEN_ROWS, 24, "SCREEN_ROWS is 24");
	check_int(SCREEN_COLS, 80, "SCREEN_COLS is 80");
	check_int(LINE_BUFFER_LEN, 1024, "LINE_BUFFER_LEN is 1024");
	check_int(FILE_PATH_LEN, 4096, "FILE_PATH_LEN is 4096");
	check_int(FILE_NAME_LEN, 256, "FILE_NAME_LEN is 256");
	check_int(TAB_SIZE, 4, "TAB_SIZE is 4");
	check_int(MAX_CLIENT_LIMIT, 10000, "MAX_CLIENT_LIMIT is 10000");
	check_int(MAX_CLIENT_PER_IP_LIMIT, 10000, "MAX_CLIENT_PER_IP_LIMIT is 10000");
	check_int(MAX_CLIENT_PER_IP_LIMIT <= MAX_CLIENT_LIMIT, 1, "the per-IP cap fits inside the global cap");
	check_int(IP_ADDR_LEN, 50, "IP_ADDR_LEN is 50");
	check_int(MAX_EVENTS, 10, "MAX_EVENTS is 10");

	section_report(2);
}

static void test_strings(void)
{
	printf("Testing #3 ...\n");

	check_true(strlen(APP_INFO) > 0, "APP_INFO is not empty");
	check_true(strstr(APP_INFO, PACKAGE_STRING) != NULL, "APP_INFO starts with PACKAGE_STRING");
	check_true(strstr(APP_INFO, "build (") != NULL, "APP_INFO records the build architecture");

	check_true(strstr(COPYRIGHT_INFO, "Copyright (C) 2004-2005, 2025-2027") != NULL, "COPYRIGHT_INFO names the copyright range");
	check_true(strstr(COPYRIGHT_INFO, "ABSOLUTELY NO WARRANTY") != NULL, "COPYRIGHT_INFO includes the warranty notice");
	check_true(strstr(COPYRIGHT_INFO, "GNU General Public License") != NULL, "COPYRIGHT_INFO cites the GNU GPL");

	section_report(3);
}

static void test_startup_data_files(void)
{
	printf("Testing #4 ...\n");

	// The array drives file_loader's startup preload; count and order are visible in the UI
	check_int(data_files_load_startup_count, 14, "data_files_load_startup has 14 entries");
	check_true(data_files_load_startup[0] == DATA_WELCOME, "the first startup file is DATA_WELCOME");
	check_true(data_files_load_startup[1] == DATA_GOODBYE, "the second startup file is DATA_GOODBYE");
	check_true(data_files_load_startup[2] == DATA_EULA, "the third startup file is DATA_EULA");
	check_true(data_files_load_startup[data_files_load_startup_count - 1] == VAR_BBS_TOP,
			"the last startup file is VAR_BBS_TOP");

	section_report(4);
}

// The lock is what keeps a second bbsd from the same install directory away from the pools of the
// running one, so the interesting cases are contention, the release, and holding it twice
static void test_instance_lock(void)
{
	printf("Testing #5 ...\n");

	char byte = 0;
	pid_t child;
	ssize_t rwret;
	int held_pipe[2];
	int go_pipe[2];
	int fd;

	check_int(bbsd_instance_lock(NULL), -1, "bbsd_instance_lock(NULL)");
	check_int(errno, EINVAL, "bbsd_instance_lock(NULL) reports EINVAL");

	// A directory that is not there fails on the open, not on the lock
	check_int(bbsd_instance_lock("no_such_dir_for_test/bbsd.lock"), -1, "bbsd_instance_lock() of a missing directory");
	check_int(errno, ENOENT, "the missing directory is reported as ENOENT");

	if (pipe(held_pipe) != 0 || pipe(go_pipe) != 0)
	{
		printf("pipe() error, skipping the contention checks\n");
		section_report(5);
		return;
	}

	unlink(INSTANCE_LOCK_FILE);

	child = fork();
	if (child < 0)
	{
		printf("fork() error, skipping the contention checks\n");
		close(held_pipe[0]);
		close(held_pipe[1]);
		close(go_pipe[0]);
		close(go_pipe[1]);
		section_report(5);
		return;
	}

	if (child == 0)
	{
		// The other instance: take the lock, say so, and hold it until told to leave
		close(held_pipe[0]);
		close(go_pipe[1]);

		fd = open(INSTANCE_LOCK_FILE, O_RDWR | O_CREAT, 0600);
		if (fd < 0 || flock(fd, LOCK_EX | LOCK_NB) != 0)
		{
			_exit(1);
		}

		rwret = write(held_pipe[1], "L", 1);
		(void)rwret;

		rwret = read(go_pipe[0], &byte, 1);
		(void)rwret;

		_exit(0);
	}

	close(held_pipe[1]);
	close(go_pipe[0]);

	rwret = read(held_pipe[0], &byte, 1);
	if (rwret != 1 || byte != 'L')
	{
		printf("the child never took the lock, skipping the contention checks\n");
		close(held_pipe[0]);
		close(go_pipe[1]);
		kill(child, SIGKILL);
		waitpid(child, NULL, 0);
		section_report(5);
		return;
	}

	check_int(bbsd_instance_lock(INSTANCE_LOCK_FILE), -1, "the directory is held by another process");
	check_int(errno, EWOULDBLOCK, "contention is reported as EWOULDBLOCK");

	// A refused attempt must not leave the lock half taken or the descriptor half open
	check_int(bbsd_instance_lock(INSTANCE_LOCK_FILE), -1, "a second attempt while contended");
	check_int(errno, EWOULDBLOCK, "the second attempt reports EWOULDBLOCK too");

	close(held_pipe[0]);

	rwret = write(go_pipe[1], "X", 1);
	(void)rwret;
	close(go_pipe[1]);

	check_int(waitpid(child, NULL, 0) == child, 1, "the child is reaped");

	// Its last descriptor is gone, so the kernel released the lock with it
	check_int(bbsd_instance_lock(INSTANCE_LOCK_FILE), 0, "the lock is free once the holder is gone");
	check_int(bbsd_instance_lock(INSTANCE_LOCK_FILE), 0, "holding it twice does not fail");

	bbsd_instance_unlock();

	fd = open(INSTANCE_LOCK_FILE, O_RDWR, 0600);
	if (fd < 0)
	{
		printf("open(%s) error, skipping the release check\n", INSTANCE_LOCK_FILE);
	}
	else
	{
		// A descriptor of its own is what proves the instance lock was really dropped
		check_int(flock(fd, LOCK_EX | LOCK_NB), 0, "unlock() really releases the lock");
		close(fd);
	}

	check_int(bbsd_instance_lock(INSTANCE_LOCK_FILE), 0, "lock() works again after unlock()");
	bbsd_instance_unlock();

	unlink(INSTANCE_LOCK_FILE);

	section_report(5);
}

// The install-tree seed only fills a data directory that has no copy yet
static void test_paths_seed(void)
{
	printf("Testing #6 ...\n");

	static const char PATHS_DIR[] = "~test_common.paths";
	struct stat sb;
	ssize_t rwret;
	char buf[64];
	int fd;
	int ok;

	if (mkdir(PATHS_DIR, 0755) != 0 && errno != EEXIST)
	{
		printf("mkdir(%s) error (%d), skipping the seed checks\n", PATHS_DIR, errno);
		section_report(6);
		return;
	}
	if (chdir(PATHS_DIR) != 0)
	{
		printf("chdir(%s) error, skipping the seed checks\n", PATHS_DIR);
		section_report(6);
		return;
	}

	ok = mkdir("data", 0755) == 0 || errno == EEXIST;
	if ((fd = open("data/welcome.txt", O_WRONLY | O_CREAT | O_TRUNC, 0644)) >= 0)
	{
		rwret = write(fd, "welcome\n", 8);
		(void)rwret;
		close(fd);
	}
	else
	{
		ok = 0;
	}
	if ((fd = open("data/welcome.txt" FILE_VARIANT_SUFFIX, O_WRONLY | O_CREAT | O_TRUNC, 0644)) >= 0)
	{
		rwret = write(fd, "wide\n", 5);
		(void)rwret;
		close(fd);
	}
	else
	{
		ok = 0;
	}
	check_true(ok, "the fixture screens were written");

	if (!ok)
	{
		goto cleanup;
	}

	// src/common.c carries no initializers: paths_init() is what fills every relocatable path
	check_true(CONF_BBSD[0] == '\0' && LOG_FILE_INFO[0] == '\0' && DATA_WELCOME[0] == '\0' && VAR_ARTICLE_BLOCK_SHM[0] == '\0',
			"the path globals are empty before paths_init()");

	// The default directories reproduce the install layout, so every rebased string matches the shipped tree;
	// the names live only in the relocation tables, so a typo would break deployment without a compile error
	check_int(paths_init(), 0, "paths_init() with the default directories");
	check_true(stat("var/data", &sb) == 0 && S_ISDIR(sb.st_mode), "paths_init() creates <data_dir>/data");

	fd = open("var/data/welcome.txt", O_RDONLY);
	check_true(fd >= 0, "the shipped screen was seeded into the data directory");
	if (fd >= 0)
	{
		rwret = read(fd, buf, sizeof(buf));
		check_true(rwret == 8 && memcmp(buf, "welcome\n", 8) == 0, "the seed keeps the shipped content");
		close(fd);
	}

	check_true(access("var/data/welcome.txt" FILE_VARIANT_SUFFIX, F_OK) == 0, "the .eaw variant is seeded too");
	check_true(access("var/data/goodbye.txt", F_OK) == -1 && errno == ENOENT,
			"a screen the install tree does not ship is not faked");

	check_true(strcmp(DATA_WELCOME, "var/data/welcome.txt") == 0, "DATA_WELCOME points at the seeded copy");

	// config/ and var/ generated files, rebased with the names from the tables
	check_true(strcmp(CONF_BBSD, "conf/bbsd.conf") == 0, "CONF_BBSD points at the daemon configuration");
	check_true(strcmp(CONF_BBSNET, "conf/bbsnet.conf") == 0, "CONF_BBSNET points at the bbsnet configuration");
	check_true(strcmp(CONF_BWF, "conf/badwords.conf") == 0, "CONF_BWF points at the bad-word filter");
	check_true(strcmp(CONF_DENY_REG, "conf/deny_reg.conf") == 0, "CONF_DENY_REG points at the deny-reg configuration");
	check_true(strcmp(SSH_HOST_RSA_KEY_FILE, "conf/ssh_host_rsa_key") == 0, "SSH_HOST_RSA_KEY_FILE points at the RSA host key");
	check_true(strcmp(SSH_HOST_ED25519_KEY_FILE, "conf/ssh_host_ed25519_key") == 0, "SSH_HOST_ED25519_KEY_FILE points at the ed25519 host key");
	check_true(strcmp(SSH_HOST_ECDSA_KEY_FILE, "conf/ssh_host_ecdsa_key") == 0, "SSH_HOST_ECDSA_KEY_FILE points at the ECDSA host key");
	check_true(strcmp(CONF_MENU, "var/menu_merged.conf") == 0, "CONF_MENU points at the merged menu");
	check_true(strcmp(CONF_TOP10_MENU, "var/bbs_top_menu.conf") == 0, "CONF_TOP10_MENU points at the top-10 menu");
	check_true(strcmp(SSH_KNOWN_HOSTS_FILE, "var/known_hosts") == 0, "SSH_KNOWN_HOSTS_FILE points at the known hosts file");
	check_true(strcmp(VAR_BBS_TOP, "var/bbs_top.txt") == 0, "VAR_BBS_TOP points at the top list file");
	check_true(strcmp(VAR_ARTICLE_CACHE_DIR, "var/articles") == 0, "VAR_ARTICLE_CACHE_DIR points at the article cache");
	check_true(strcmp(VAR_EDIT_TEMP_DIR, "var/edit_temp") == 0, "VAR_EDIT_TEMP_DIR points at the editor temp dir");
	check_true(strcmp(VAR_GEN_EX_MENU_DIR, "var/gen_ex") == 0, "VAR_GEN_EX_MENU_DIR points at the generated menu dir");
	check_true(strcmp(VAR_SECTION_AID_LOC_DIR, "var/section_aid_loc") == 0, "VAR_SECTION_AID_LOC_DIR points at the aid locator dir");
	check_true(strcmp(VAR_BBSD_LOCK, "var/bbsd.lock") == 0, "VAR_BBSD_LOCK stays inside the data directory");

	// The ".~" suffix is the shared memory placeholder; changing it orphans the running shm segments
	check_true(strcmp(VAR_ARTICLE_BLOCK_SHM, "var/article_block_shm.~") == 0, "VAR_ARTICLE_BLOCK_SHM has the shm suffix");
	check_true(strcmp(VAR_SECTION_LIST_SHM, "var/section_list_shm.~") == 0, "VAR_SECTION_LIST_SHM has the shm suffix");
	check_true(strcmp(VAR_TRIE_DICT_SHM, "var/trie_dict_shm.~") == 0, "VAR_TRIE_DICT_SHM has the shm suffix");
	check_true(strcmp(VAR_USER_LIST_SHM, "var/user_list_shm.~") == 0, "VAR_USER_LIST_SHM has the shm suffix");
	check_true(strcmp(VAR_MAIL_UNREAD_SHM, "var/mail_unread_shm.~") == 0, "VAR_MAIL_UNREAD_SHM has the shm suffix");
	check_true(strcmp(VAR_TRIE_DICT_SHM_INNBBSD, "var/trie_dict_shm_innbbsd.~") == 0, "VAR_TRIE_DICT_SHM_INNBBSD has the shm suffix");

	check_true(strcmp(LOG_FILE_INFO, "log/bbsd.log") == 0, "LOG_FILE_INFO is built from the log directory");
	check_true(strcmp(LOG_FILE_ERROR, "log/error.log") == 0, "LOG_FILE_ERROR is built from the log directory");

	// --log-dir rebases the names but keeps them, and the directory is created for log_begin()
	snprintf(BBS_log_dir, FILE_PATH_LEN, "logs_seed");
	check_int(paths_init(), 0, "paths_init() with a custom log directory");
	check_true(stat("logs_seed", &sb) == 0 && S_ISDIR(sb.st_mode), "paths_init() creates <log-dir>");
	check_true(strcmp(LOG_FILE_INFO, "logs_seed/bbsd.log") == 0, "LOG_FILE_INFO is rebased with its name kept");
	check_true(strcmp(LOG_FILE_ERROR, "logs_seed/error.log") == 0, "LOG_FILE_ERROR is rebased with its name kept");

	snprintf(BBS_log_dir, FILE_PATH_LEN, "log");
	check_int(paths_init(), 0, "paths_init() back on the default log directory");
	check_true(strcmp(LOG_FILE_INFO, "log/bbsd.log") == 0, "LOG_FILE_INFO returns to its default");
	rmdir("logs_seed");

	// The runtime copy wins: an edit must survive the next start even if the shipped file looks newer
	if ((fd = open("var/data/welcome.txt", O_WRONLY | O_TRUNC)) >= 0)
	{
		rwret = write(fd, "edited\n", 7);
		(void)rwret;
		close(fd);
	}
	if ((fd = open("data/welcome.txt", O_WRONLY | O_TRUNC)) >= 0)
	{
		rwret = write(fd, "shipped again\n", 14);
		(void)rwret;
		close(fd);
	}

	check_int(paths_init(), 0, "paths_init() again on an existing data directory");

	fd = open("var/data/welcome.txt", O_RDONLY);
	if (fd >= 0)
	{
		rwret = read(fd, buf, sizeof(buf));
		check_true(rwret == 7 && memcmp(buf, "edited\n", 7) == 0, "a second pass does not overwrite the runtime copy");
		close(fd);
	}
	else
	{
		check_true(0, "the runtime copy is still readable");
	}

cleanup:
	unlink("var/data/welcome.txt");
	unlink("var/data/welcome.txt" FILE_VARIANT_SUFFIX);
	rmdir("var/data");
	rmdir("var");
	unlink("data/welcome.txt");
	unlink("data/welcome.txt" FILE_VARIANT_SUFFIX);
	rmdir("data");
	if (chdir("..") != 0)
	{
		printf("chdir(..) error (%d)\n", errno);
	}
	rmdir(PATHS_DIR);

	section_report(6);
}

int main(void)
{
	test_signal_handlers();
	test_constants();
	test_strings();
	test_startup_data_files();
	test_instance_lock();
	test_paths_seed();

	if (failed_count > 0)
	{
		printf("Failed: %d of %d checks\n", failed_count, check_count);

		return -1;
	}

	printf("Done\n");

	return 0;
}
