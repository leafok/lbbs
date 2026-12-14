bin_PROGRAMS = bbsd innbbsd

lib_LTLIBRARIES = libbbs.la
libbbs_la_SOURCES = bbs_net.c

bbsd_SOURCES = ${srcdir}/../include/*.h article_cache.c base64.c article_del.c article_favor.c article_favor_display.c article_op.c \
			   article_post.c article_store.c article_view_log.c bbs.c bbs_cmd.c bbs_main.c bwf.c common.c data_file_mgr.c database.c \
			   editor.c file_loader.c hash_dict.c init.c io.c ip_mask.c lml.c log.c login.c lru_cache.c memory_pool.c menu.c main.c \
			   menu_proc.c net_server.c screen.c section_list.c section_list_display.c section_list_loader.c str_process.c \
			   trie_dict.c user_list.c user_info_display.c user_info_update.c user_list_display.c user_priv.c user_stat.c ws.c

innbbsd_SOURCES = ${srcdir}/../include/*.h innbbsd_main.c innbbsd.c base64.c innbbsd_nntp.c innbbsd_passive.c innbbsd_store.c article_store.c bbs.c common.c database.c init.c log.c str_process.c trie_dict.c lml.c user_priv.c

if STATIC_LINK
bbsd_LDADD = libbbs.la ../utils/game/libgame.la
endif

bbsd_LDFLAGS=-export-dynamic

AM_CFLAGS = -I${srcdir}/../include -I${srcdir}/../utils/game \
			-std=c17 -Wall -Werror -Wformat -Wpedantic -Wformat-security -Wconversion \
			-Wdeprecated -finline-functions
LIBS = ${LIBSSH_LIBS} ${MYSQLCLIENT_LIBS} ${SYSTEMD_LIBS} ${LIBPCRE2_LIBS} ${ICONV_LIBS} ${UTIL_LIBS} -ldl

libdir = ${prefix}/lib

# compile-only target for the foreign-ABI CI cell: it builds every object without linking, so the
# portability diagnostics (size_t, time_t, pointer width) still surface on a host that has no 32-bit
# development packages for libssh, libmysqlclient or libpcre2
.PHONY: abi-objects
abi-objects:
	@for f in $(bbsd_SOURCES) $(innbbsd_SOURCES) $(libbbs_la_SOURCES); do \
		case $$f in \
			*.c) $(MAKE) "$${f%.c}.o" || exit 1 ;; \
		esac; \
	done
