bin_PROGRAMS = innbbsd

INNBBSD_SRC = ${top_srcdir}/src

innbbsd_SOURCES = innbbsd.h innbbsd_main.c innbbsd.c innbbsd_nntp.c innbbsd_passive.c innbbsd_store.c \
				  ${INNBBSD_SRC}/base64.c ${INNBBSD_SRC}/article_store.c ${INNBBSD_SRC}/bbs.c ${INNBBSD_SRC}/common.c \
				  ${INNBBSD_SRC}/database.c ${INNBBSD_SRC}/init.c ${INNBBSD_SRC}/log.c ${INNBBSD_SRC}/str_process.c \
				  ${INNBBSD_SRC}/trie_dict.c ${INNBBSD_SRC}/lml.c ${INNBBSD_SRC}/user_priv.c

AM_CFLAGS = -I${srcdir} -I${srcdir}/../../include -I${srcdir}/../game \
			-std=c17 -Wall -Werror -Wformat -Wpedantic -Wformat-security -Wconversion \
			-Wdeprecated -finline-functions
LIBS = ${LIBSSH_LIBS} ${MYSQLCLIENT_LIBS} ${SYSTEMD_LIBS} ${LIBPCRE2_LIBS} ${ICONV_LIBS} ${UTIL_LIBS} -ldl

.PHONY: abi-objects
abi-objects:
	@$(MAKE) $(innbbsd_OBJECTS)
