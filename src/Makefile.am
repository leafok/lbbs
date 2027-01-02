bin_PROGRAMS = bbsd

lib_LTLIBRARIES = libbbs.la
libbbs_la_SOURCES = bbs_net.c

bbsd_SOURCES = ${srcdir}/../include/*.h article_cache.c base64.c article_del.c article_favor.c article_favor_display.c article_op.c \
			   article_post.c article_store.c article_view_log.c bbs.c bbs_cmd.c bbs_main.c bwf.c common.c data_file_mgr.c database.c deny_reg.c \
			   compose.c editor.c file_loader.c hash_dict.c init.c io.c ip_mask.c lml.c log.c link_page.c login.c lru_cache.c mail.c mail_unread.c memory_pool.c menu.c main.c \
			   menu_proc.c net_server.c screen.c section_favor.c section_list.c section_list_display.c section_list_loader.c str_process.c \
			   text_meta.c trie_dict.c user_friend.c user_friend_display.c user_list.c user_info_display.c user_info_update.c user_list_display.c user_list_view.c user_priv.c user_stat.c ws.c \
			   user_register.c xor_id_list.c backend_article.c backend_feature.c backend_loader.c backend_session.c backend_text.c backend_user_list.c \
			   ../utils/leafok/backend_leafok_article.c ../utils/leafok/backend_leafok_article.h \
			   ../utils/leafok/backend_leafok_loader.c ../utils/leafok/backend_leafok_loader.h \
			   ../utils/leafok/backend_leafok_login.c ../utils/leafok/backend_leafok_login.h \
			   ../utils/leafok/backend_leafok_section.c ../utils/leafok/backend_leafok_section.h \
			   ../utils/leafok/backend_leafok_user_list.c ../utils/leafok/backend_leafok_user_list.h \
			   ../utils/phpbb/backend_phpbb_client.c ../utils/phpbb/backend_phpbb_client.h \
			   ../utils/phpbb/backend_phpbb_article.c ../utils/phpbb/backend_phpbb_article.h \
			   ../utils/phpbb/backend_phpbb_loader.c ../utils/phpbb/backend_phpbb_loader.h \
			   ../utils/phpbb/backend_phpbb_login.c ../utils/phpbb/backend_phpbb_login.h \
			   ../utils/phpbb/backend_phpbb_section.c ../utils/phpbb/backend_phpbb_section.h \
			   ../utils/phpbb/backend_phpbb_text.c ../utils/phpbb/backend_phpbb_text.h \
			   ../utils/phpbb/backend_phpbb_user_list.c ../utils/phpbb/backend_phpbb_user_list.h

if STATIC_LINK
bbsd_LDADD = libbbs.la ../utils/game/libgame.la
endif

bbsd_LDFLAGS=-export-dynamic

AM_CFLAGS = -I${srcdir}/../include -I${srcdir}/../utils/game -I${srcdir}/../utils/leafok -I${srcdir}/../utils/phpbb \
			-std=c17 -Wall -Werror -Wformat -Wpedantic -Wformat-security -Wconversion \
			-Wdeprecated -finline-functions
LIBS = ${LIBSSH_LIBS} ${MYSQLCLIENT_LIBS} ${SYSTEMD_LIBS} ${LIBPCRE2_LIBS} ${ICONV_LIBS} ${UTIL_LIBS} -ldl

libdir = ${prefix}/lib

# compile-only target for the foreign-ABI CI cell: it builds every object without linking, so the
# portability diagnostics (size_t, time_t, pointer width) still surface on a host that has no 32-bit
# development packages for libssh, libmysqlclient or libpcre2
.PHONY: abi-objects
abi-objects:
	@for f in $(bbsd_SOURCES) $(libbbs_la_SOURCES); do \
		case $$f in \
			*.c) o="$${f##*/}"; $(MAKE) "$${o%.c}.o" || exit 1 ;; \
		esac; \
	done
