EXTRA_DIST = test_innbbsd_inn.sh
unit_TESTS = test_trie_dict test_file_loader test_section_list test_lml test_article_favor test_article_view_log test_article_favor_db test_section_favor test_section_favor_db \
			 test_article_view_log_db test_article_store test_innbbsd_nntp test_innbbsd_passive test_innbbsd_out test_innbbsd_cli \
			 test_memory_pool test_bbs test_bwf test_deny_reg test_hash_dict test_ip_mask test_user_priv test_user_priv_db test_str_process \
			 test_user_stat test_menu test_editor test_article_cache test_common test_bbs_cmd test_init test_io test_log \
			 test_section_list_loader test_user_list test_bbs_net test_section_list_display test_database test_lru_cache \
			 test_article_op test_data_file_mgr test_ws test_e2e_bbsd test_e2e_phpbb test_base64 test_article_op_db \
			 test_article_del_db test_user_info_update_db test_user_info_display test_article_favor_display \
			 test_menu_proc test_bbsd_cli test_article_post_db test_login_db test_screen test_user_list_display \
			 test_user_friend test_user_friend_db test_user_friend_display test_user_register_db test_section_list_loader_db test_user_list_db test_chicken \
			 test_text_meta test_mail_unread_db test_backend_phpbb_text \
			 test_backend_dispatch test_backend_phpbb_article test_backend_phpbb_login \
			 test_backend_phpbb_client test_backend_phpbb_loader test_phpbbd test_backend_phpbb_user_list \
			 test_backend_leafok_section test_backend_leafok_article \
			 test_backend_leafok_login test_backend_leafok_loader \
			 test_backend_user_list test_backend_leafok_user_list

TESTS = $(unit_TESTS)
EXTRA_DIST = e2e_schema.sql fake_mysql.h e2e_phpbb_helper.php
check_PROGRAMS = $(unit_TESTS) test_backend_phpbb

SRC = ${top_srcdir}/src
INNBBSD = ${top_srcdir}/utils/innbbsd

test_trie_dict_SOURCES = ${SRC}/log.c test_trie_dict.c ${SRC}/trie_dict.c
test_file_loader_SOURCES = ${SRC}/file_loader.c ${SRC}/log.c ${SRC}/str_process.c test_file_loader.c
test_section_list_SOURCES = ${SRC}/bbs.c ${SRC}/common.c ${SRC}/database.c ${SRC}/log.c ${SRC}/section_list.c test_section_list.c \
							${SRC}/trie_dict.c ${SRC}/user_list.c ${SRC}/user_priv.c ${SRC}/user_stat.c
test_lml_SOURCES = ${SRC}/lml.c ${SRC}/log.c ${SRC}/str_process.c test_lml.c ${SRC}/trie_dict.c
test_text_meta_SOURCES = ${SRC}/lml.c ${SRC}/log.c ${SRC}/str_process.c ${SRC}/text_meta.c test_text_meta.c ${SRC}/trie_dict.c
test_ws_SOURCES = ${SRC}/base64.c ${SRC}/ws.c ${SRC}/log.c test_ws.c
# test_e2e_bbsd runs the built daemon against the LBBS_TEST_DB_* database; it prints SKIP without
# those variables. The source/build paths are passed because the test copies data files and execs
# src/bbsd from a private /tmp install directory.
test_e2e_bbsd_CPPFLAGS = -DTOP_SRCDIR=\"$(abs_top_srcdir)\" -DTOP_BUILDDIR=\"$(abs_top_builddir)\"
test_e2e_bbsd_SOURCES = test_e2e_bbsd.c
# test_e2e_phpbb runs the built daemon against a real phpBB 3.3 install and worker; it prints SKIP
# unless LBBS_PHPBB_ROOT, LBBS_PHPBB_WORKER, LBBS_PHPBB_TEST_USER and LBBS_PHPBB_TEST_PASS are set.
test_e2e_phpbb_CPPFLAGS = -DTOP_SRCDIR=\"$(abs_top_srcdir)\" -DTOP_BUILDDIR=\"$(abs_top_builddir)\"
test_e2e_phpbb_SOURCES = test_e2e_phpbb.c
test_article_favor_SOURCES = ${SRC}/article_favor.c ${SRC}/bbs.c ${SRC}/common.c ${SRC}/database.c ${SRC}/log.c ${SRC}/section_list.c \
							 test_article_favor.c ${SRC}/trie_dict.c ${SRC}/user_list.c ${SRC}/user_priv.c ${SRC}/user_stat.c ${SRC}/xor_id_list.c
# test_article_favor_db.c takes article_favor.c in as source so the module's db_open()/mysql_close()
# calls use the test's TEMPORARY-table connection; the unused UI query helpers are stubbed.
test_article_favor_db_CPPFLAGS = -I${top_srcdir}/src
test_article_favor_db_SOURCES = ${SRC}/database.c ${SRC}/log.c test_article_favor_db.c
test_article_view_log_SOURCES = ${SRC}/article_view_log.c ${SRC}/database.c ${SRC}/log.c test_article_view_log.c
test_article_view_log_db_CPPFLAGS = -I${top_srcdir}/src
test_article_view_log_db_SOURCES = ${SRC}/database.c ${SRC}/log.c test_article_view_log_db.c
test_article_store_SOURCES = ${SRC}/article_store.c ${SRC}/database.c ${SRC}/log.c ${SRC}/str_process.c test_article_store.c
test_innbbsd_nntp_SOURCES = ${SRC}/base64.c ${INNBBSD}/innbbsd_nntp.c test_innbbsd_nntp.c
test_innbbsd_passive_SOURCES = ${SRC}/base64.c ${INNBBSD}/innbbsd_passive.c ${INNBBSD}/innbbsd_store.c ${INNBBSD}/innbbsd_nntp.c ${SRC}/article_store.c ${SRC}/database.c ${SRC}/log.c ${SRC}/str_process.c test_innbbsd_passive.c
test_innbbsd_out_SOURCES = ${SRC}/base64.c ${INNBBSD}/innbbsd.c ${INNBBSD}/innbbsd_store.c ${SRC}/article_store.c ${INNBBSD}/innbbsd_nntp.c ${SRC}/database.c ${SRC}/log.c ${SRC}/str_process.c ${SRC}/trie_dict.c ${SRC}/lml.c test_innbbsd_out.c
test_innbbsd_cli_CPPFLAGS = -I${top_srcdir}/src -DTEST_SRCDIR=\"$(srcdir)\"
test_innbbsd_cli_SOURCES = ${SRC}/database.c ${SRC}/log.c test_innbbsd_cli.c
test_memory_pool_SOURCES = ${SRC}/log.c ${SRC}/memory_pool.c test_memory_pool.c
test_bbs_SOURCES = ${SRC}/bbs.c ${SRC}/log.c test_bbs.c ${SRC}/user_priv.c
test_bwf_SOURCES = ${SRC}/bwf.c ${SRC}/log.c test_bwf.c
test_deny_reg_SOURCES = ${SRC}/deny_reg.c ${SRC}/log.c test_deny_reg.c
test_hash_dict_SOURCES = ${SRC}/hash_dict.c ${SRC}/log.c ${SRC}/memory_pool.c test_hash_dict.c
test_ip_mask_SOURCES = ${SRC}/ip_mask.c test_ip_mask.c
test_user_priv_SOURCES = ${SRC}/log.c test_user_priv.c ${SRC}/user_priv.c
test_user_priv_db_SOURCES = ${SRC}/database.c ${SRC}/log.c ${SRC}/user_priv.c test_user_priv_db.c
test_str_process_SOURCES = ${SRC}/log.c ${SRC}/str_process.c test_str_process.c
test_user_stat_SOURCES = ${SRC}/bbs.c ${SRC}/common.c ${SRC}/database.c ${SRC}/log.c ${SRC}/section_list.c test_user_stat.c \
						 ${SRC}/trie_dict.c ${SRC}/user_list.c ${SRC}/user_priv.c ${SRC}/user_stat.c
test_menu_SOURCES = ${SRC}/log.c ${SRC}/menu.c test_menu.c ${SRC}/trie_dict.c ${SRC}/user_priv.c
test_editor_SOURCES = ${SRC}/backend_text.c ${SRC}/editor.c ${SRC}/lml.c ${SRC}/log.c ${SRC}/memory_pool.c ${SRC}/str_process.c ${top_srcdir}/utils/phpbb/backend_phpbb_text.c test_editor.c \
					  ${SRC}/text_meta.c ${SRC}/trie_dict.c
# test_data_file_mgr.c takes data_file_mgr.c in as source for its file table, so the module is
# not compiled a second time here; the editor, its pools and the screen stubs carry the rest
test_data_file_mgr_CPPFLAGS = -I${top_srcdir}/src
test_data_file_mgr_SOURCES = ${SRC}/backend_text.c ${SRC}/common.c ${SRC}/editor.c ${SRC}/log.c ${SRC}/memory_pool.c ${SRC}/str_process.c ${top_srcdir}/utils/phpbb/backend_phpbb_text.c test_data_file_mgr.c
test_article_cache_SOURCES = ${SRC}/article_cache.c ${SRC}/lml.c ${SRC}/log.c ${SRC}/str_process.c test_article_cache.c ${SRC}/text_meta.c ${SRC}/trie_dict.c
test_common_SOURCES = ${SRC}/common.c test_common.c
test_bbs_cmd_SOURCES = ${SRC}/bbs_cmd.c ${SRC}/common.c ${SRC}/log.c test_bbs_cmd.c ${SRC}/trie_dict.c
test_init_SOURCES = ${SRC}/init.c ${SRC}/log.c test_init.c
test_io_SOURCES = ${SRC}/base64.c ${SRC}/common.c ${SRC}/io.c ${SRC}/log.c ${SRC}/ws.c test_io.c
test_log_SOURCES = ${SRC}/log.c test_log.c
# test_section_list_loader.c takes section_list.c in as source for the block-pool statics, which the
# published-empty-tail fixture has to drive by hand because no append leaves that state behind any
# more; the module is not compiled a second time here.
test_section_list_loader_CPPFLAGS = -I${top_srcdir}/src
test_section_list_loader_SOURCES = ${SRC}/article_cache.c ${SRC}/article_store.c ${top_srcdir}/utils/phpbb/backend_phpbb_client.c ${top_srcdir}/utils/phpbb/backend_phpbb_text.c ${SRC}/backend_article.c ${top_srcdir}/utils/phpbb/backend_phpbb_article.c ${top_srcdir}/utils/leafok/backend_leafok_article.c ${SRC}/backend_loader.c ${SRC}/bbs.c ${SRC}/common.c ${SRC}/database.c ${SRC}/ip_mask.c ${SRC}/log.c \
								   ${SRC}/lml.c ${SRC}/mail_unread.c ${top_srcdir}/utils/phpbb/backend_phpbb_loader.c ${top_srcdir}/utils/phpbb/backend_phpbb_section.c ${top_srcdir}/utils/leafok/backend_leafok_loader.c ${top_srcdir}/utils/leafok/backend_leafok_section.c ${SRC}/section_list_loader.c ${SRC}/str_process.c ${SRC}/text_meta.c \
								   test_section_list_loader.c ${SRC}/trie_dict.c ${SRC}/user_list.c ${SRC}/user_priv.c ${SRC}/user_stat.c
test_user_list_SOURCES = ${SRC}/bbs.c ${SRC}/common.c ${SRC}/database.c ${SRC}/log.c ${SRC}/section_list.c test_user_list.c \
						 ${SRC}/trie_dict.c ${SRC}/user_list.c ${SRC}/user_priv.c ${SRC}/user_stat.c
# test_bbs_net.c takes bbs_net.c in as source for its static helpers, so the module is not
# compiled a second time here. log.c, str_process.c and trie_dict.c are the real objects the
# station list loader in that module calls into; the rest of its reach is stubbed in the test.
test_bbs_net_CPPFLAGS = -I${top_srcdir}/src
test_bbs_net_SOURCES = ${SRC}/base64.c ${SRC}/log.c ${SRC}/str_process.c ${SRC}/trie_dict.c ${SRC}/ws.c test_bbs_net.c
# test_section_list_display.c takes section_list_display.c in as source for its static grid
# helpers; the constants the list is built from come from the real modules below and everything
# that would write to a terminal or read a live index is stubbed in the test.
test_section_list_display_CPPFLAGS = -I${top_srcdir}/src
test_section_list_display_SOURCES = ${SRC}/backend_feature.c ${SRC}/bbs.c ${SRC}/common.c ${SRC}/log.c ${SRC}/str_process.c \
									${SRC}/user_priv.c test_section_list_display.c
# test_database.c covers the network waits a connection is given before it is opened. It needs the
# real client library but no server: the two peers it reaches are a loopback listener this test owns
# and never answers, and an address from RFC 5737 that is not routable.
test_database_SOURCES = ${SRC}/database.c ${SRC}/log.c test_database.c
# test_lru_cache.c covers the bounded eviction order of the new module. The index and the slot
# allocator are the real hash_dict/memory_pool so the key -> slot round trip is exercised, and
# nothing here needs a database, shared memory or a terminal.
test_lru_cache_SOURCES = ${SRC}/hash_dict.c ${SRC}/log.c ${SRC}/memory_pool.c ${SRC}/lru_cache.c test_lru_cache.c
# test_article_op.c takes article_op.c in as source because the window and the write that fills it are
# static there; the loader watermark is scripted and everything past the view is stubbed, so no database,
# shared memory or terminal is needed. The module is not compiled a second time here.
test_article_op_CPPFLAGS = -I${top_srcdir}/src
test_article_op_SOURCES = ${SRC}/bbs.c ${SRC}/common.c ${SRC}/hash_dict.c ${SRC}/log.c ${SRC}/lru_cache.c \
						  ${SRC}/memory_pool.c ${SRC}/user_priv.c test_article_op.c
test_base64_SOURCES = ${SRC}/base64.c test_base64.c
test_article_op_db_CPPFLAGS = -I${top_srcdir}/src
test_article_op_db_SOURCES = ${SRC}/database.c ${SRC}/hash_dict.c ${SRC}/log.c ${SRC}/lru_cache.c ${SRC}/memory_pool.c \
							 ${SRC}/user_priv.c test_article_op_db.c
test_article_del_db_CPPFLAGS = -I${top_srcdir}/src
test_article_del_db_SOURCES = ${SRC}/article_store.c ${SRC}/backend_article.c ${SRC}/bbs.c ${top_srcdir}/utils/phpbb/backend_phpbb_client.c ${top_srcdir}/utils/phpbb/backend_phpbb_article.c ${top_srcdir}/utils/phpbb/backend_phpbb_text.c ${SRC}/common.c ${SRC}/database.c ${SRC}/log.c ${SRC}/str_process.c ${SRC}/user_priv.c test_article_del_db.c
test_user_info_update_db_CPPFLAGS = -I${top_srcdir}/src
test_user_info_update_db_SOURCES = ${SRC}/bbs.c ${SRC}/common.c ${SRC}/database.c ${SRC}/log.c ${SRC}/user_priv.c \
								   test_user_info_update_db.c
test_user_info_display_SOURCES = ${SRC}/common.c ${SRC}/log.c ${SRC}/user_info_display.c test_user_info_display.c
test_article_favor_display_CPPFLAGS = -I${top_srcdir}/src
test_article_favor_display_SOURCES = ${SRC}/common.c ${SRC}/log.c test_article_favor_display.c
test_menu_proc_CPPFLAGS = -I${top_srcdir}/src
test_menu_proc_SOURCES = ${SRC}/backend_feature.c ${SRC}/bbs.c ${SRC}/common.c ${SRC}/log.c ${SRC}/user_priv.c test_menu_proc.c
test_bbsd_cli_CPPFLAGS = -DTOP_BUILDDIR=\"$(abs_top_builddir)\"
test_bbsd_cli_SOURCES = test_bbsd_cli.c
# Manual phpBB connector integration test; skipped unless LBBS_PHPBB_ROOT and LBBS_PHPBB_WORKER are set.
test_backend_phpbb_SOURCES = ${top_srcdir}/utils/phpbb/backend_phpbb_client.c ${top_srcdir}/utils/phpbb/test_backend_phpbb.c
test_backend_phpbb_text_SOURCES = ${top_srcdir}/utils/phpbb/backend_phpbb_text.c test_backend_phpbb_text.c
test_backend_dispatch_SOURCES = ${SRC}/backend_article.c ${SRC}/backend_feature.c ${SRC}/backend_loader.c \
								${SRC}/backend_session.c ${SRC}/backend_text.c ${SRC}/backend_user_list.c test_backend_dispatch.c
test_backend_phpbb_article_SOURCES = ${top_srcdir}/utils/phpbb/backend_phpbb_article.c test_backend_phpbb_article.c
test_backend_phpbb_login_SOURCES = test_backend_phpbb_login.c
test_backend_phpbb_client_SOURCES = ${top_srcdir}/utils/phpbb/backend_phpbb_client.c test_backend_phpbb_client.c
test_phpbbd_CPPFLAGS = -DTOP_BUILDDIR=\"$(abs_top_builddir)\"
test_phpbbd_SOURCES = ${top_srcdir}/utils/phpbb/backend_phpbb_client.c test_phpbbd.c
test_backend_phpbb_loader_SOURCES = ${SRC}/ip_mask.c test_backend_phpbb_loader.c
test_backend_phpbb_user_list_SOURCES = ${top_srcdir}/utils/phpbb/backend_phpbb_user_list.c test_backend_phpbb_user_list.c
test_backend_leafok_section_SOURCES = test_backend_leafok_section.c
test_backend_leafok_article_SOURCES = test_backend_leafok_article.c
test_backend_leafok_login_SOURCES = test_backend_leafok_login.c
test_backend_leafok_loader_SOURCES = test_backend_leafok_loader.c
test_backend_user_list_SOURCES = ${SRC}/backend_user_list.c test_backend_user_list.c
test_backend_leafok_user_list_SOURCES = test_backend_leafok_user_list.c
test_article_post_db_CPPFLAGS = -I${top_srcdir}/src
test_article_post_db_SOURCES = ${SRC}/article_store.c ${SRC}/backend_article.c ${SRC}/backend_text.c ${top_srcdir}/utils/phpbb/backend_phpbb_client.c ${top_srcdir}/utils/phpbb/backend_phpbb_article.c ${top_srcdir}/utils/phpbb/backend_phpbb_text.c ${SRC}/bbs.c ${SRC}/common.c ${SRC}/compose.c ${SRC}/database.c ${SRC}/log.c \
							   ${SRC}/str_process.c ${SRC}/user_priv.c test_article_post_db.c
test_login_db_CPPFLAGS = -I${top_srcdir}/src
test_login_db_SOURCES = ${SRC}/backend_session.c ${SRC}/bbs.c ${top_srcdir}/utils/phpbb/backend_phpbb_client.c ${top_srcdir}/utils/phpbb/backend_phpbb_login.c ${SRC}/common.c ${SRC}/database.c ${SRC}/ip_mask.c ${SRC}/log.c \
						${SRC}/mail_unread.c ${SRC}/user_priv.c test_login_db.c
test_screen_CPPFLAGS = -I${top_srcdir}/src
test_screen_SOURCES = ${SRC}/screen.c ${SRC}/str_process.c ${SRC}/lml.c ${SRC}/text_meta.c test_screen.c ${SRC}/trie_dict.c
test_user_list_display_CPPFLAGS = -I${top_srcdir}/src
test_user_list_display_SOURCES = ${SRC}/str_process.c ${SRC}/user_list_view.c test_user_list_display.c
test_section_list_loader_db_CPPFLAGS = -I${top_srcdir}/src
test_section_list_loader_db_SOURCES = ${SRC}/bbs.c ${SRC}/common.c ${SRC}/database.c ${SRC}/ip_mask.c ${SRC}/log.c \
									  ${SRC}/mail_unread.c ${SRC}/trie_dict.c ${SRC}/user_list.c ${SRC}/user_priv.c ${SRC}/user_stat.c \
									  test_section_list_loader_db.c
test_user_list_db_CPPFLAGS = -I${top_srcdir}/src
test_user_list_db_SOURCES = ${SRC}/bbs.c ${SRC}/common.c ${SRC}/database.c ${SRC}/log.c ${SRC}/section_list.c \
							 ${SRC}/trie_dict.c ${SRC}/user_priv.c ${SRC}/user_stat.c test_user_list_db.c
# test_chicken.c takes chicken.c in as source so the game module's file-scope state and static
# helpers can be driven; every screen, money, login and filter dependency is stubbed in the test.
test_chicken_CPPFLAGS = -I${top_srcdir}/utils/game
test_chicken_SOURCES = test_chicken.c
test_mail_unread_db_SOURCES = ${SRC}/log.c ${SRC}/mail_unread.c test_mail_unread_db.c
test_section_favor_SOURCES = ${SRC}/database.c ${SRC}/log.c ${SRC}/section_favor.c ${SRC}/xor_id_list.c test_section_favor.c
test_section_favor_db_CPPFLAGS = -I${top_srcdir}/src
test_section_favor_db_SOURCES = ${SRC}/database.c ${SRC}/log.c test_section_favor_db.c
test_user_friend_SOURCES = ${SRC}/database.c ${SRC}/log.c ${SRC}/user_friend.c ${SRC}/xor_id_list.c test_user_friend.c
test_user_friend_db_CPPFLAGS = -I${top_srcdir}/src
test_user_friend_db_SOURCES = ${SRC}/database.c ${SRC}/log.c test_user_friend_db.c
test_user_friend_display_CPPFLAGS = -I${top_srcdir}/src
test_user_friend_display_SOURCES = ${SRC}/str_process.c ${SRC}/user_list_view.c test_user_friend_display.c
test_user_register_db_CPPFLAGS = -I${top_srcdir}/src
test_user_register_db_SOURCES = ${SRC}/database.c ${SRC}/deny_reg.c ${SRC}/log.c ${SRC}/str_process.c test_user_register_db.c

AM_CFLAGS = -I${top_srcdir}/include -I${top_srcdir}/utils/game -I${top_srcdir}/utils/leafok -I${top_srcdir}/utils/phpbb -I${INNBBSD} \
			-std=c17 -Wall -Werror -Wformat -Wpedantic -Wformat-security -Wconversion \
			-Wdeprecated -finline-functions
LIBS = ${LIBSSH_LIBS} ${MYSQLCLIENT_LIBS} ${SYSTEMD_LIBS} ${LIBPCRE2_LIBS} ${ICONV_LIBS} -ldl
