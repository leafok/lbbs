bin_PROGRAMS = phpbbd

PHPBBD_SRC = ${top_srcdir}/src

phpbbd_SOURCES = phpbbd.c ${PHPBBD_SRC}/bbs.c ${PHPBBD_SRC}/common.c ${PHPBBD_SRC}/database.c \
				 ${PHPBBD_SRC}/init.c ${PHPBBD_SRC}/log.c ${PHPBBD_SRC}/user_priv.c

AM_CFLAGS = -I${srcdir} -I${srcdir}/../../include -std=c17 -Wall -Werror -Wformat -Wpedantic \
			-Wformat-security -Wconversion -Wdeprecated -finline-functions
LIBS = ${LIBSSH_LIBS} ${MYSQLCLIENT_LIBS} ${SYSTEMD_LIBS} ${LIBPCRE2_LIBS} ${ICONV_LIBS} ${UTIL_LIBS} -ldl
