#                                               -*- Autoconf -*-
# Process this file with autoconf to produce a configure script.

AC_PREREQ([2.69])
AC_INIT([lbbs],[1.10.6])
AC_CONFIG_SRCDIR([src/])
AC_CONFIG_HEADERS([config.h])
AC_CONFIG_MACRO_DIRS([m4])
AM_INIT_AUTOMAKE([foreign])
AM_SILENT_RULES(yes)

AC_USE_SYSTEM_EXTENSIONS
# Checks for programs.
LT_INIT
AC_PROG_CC
AC_SYS_LARGEFILE
AC_PROG_INSTALL
AC_PROG_LN_S
AC_PROG_MAKE_SET

AC_ARG_WITH([sysv],
            [AS_HELP_STRING([--with-sysv], [Use System V specific APIs [default=yes]])],
            [],
            [with_sysv="yes"])
AC_ARG_ENABLE([debug],
              [AS_HELP_STRING([--enable-debug], [Enable debug log [default=no]])],
              [AS_IF([test "x$enable_debug" = xyes],
                     [AC_DEFINE([_DEBUG], [1], [Define if debug log is enabled])])])
AC_ARG_WITH([iconv],
            [AS_HELP_STRING([--with-iconv], [Use iconv library package config [default=yes]])],
            [],
            [with_iconv="yes"])
AC_ARG_WITH([mariadb],
            [AS_HELP_STRING([--with-mariadb], [Use MariaDB library instead of MySQL client library [default=yes]])],
            [],
            [with_mariadb="yes"])
AC_ARG_ENABLE([systemd],
              [AS_HELP_STRING([--enable-systemd], [Enable systemd daemon [default=yes]])],
              [],
              [enable_systemd="yes"])
AC_ARG_WITH([epoll],
            [AS_HELP_STRING([--with-epoll], [Use epoll instead of poll [default: epoll when sys/epoll.h exists]])],
            [],
            [AC_CHECK_HEADERS([sys/epoll.h], [with_epoll="yes"], [with_epoll="no"])])

AC_SUBST([PKG_CONFIG_PATH])
PKG_PROG_PKG_CONFIG
PKG_CHECK_MODULES([LIBSSH], [libssh], [], [AC_MSG_ERROR([libssh is required.])])
PKG_CHECK_MODULES([LIBPCRE2], [libpcre2-8], [], [AC_MSG_ERROR([libpcre2-8 is required.])])

AS_IF([test "x$with_sysv" = xyes],
      [AC_EGREP_CPP([lbbs_cygwin],
                    [#ifdef __CYGWIN__
                     lbbs_cygwin
                     #endif],
                    [AC_MSG_NOTICE([The Cygwin/MSYS2 runtime stubs out System V IPC, using POSIX semaphores])
                     with_sysv="no"])])

AS_IF([test "x$with_sysv" = xyes],
      [AC_CHECK_FUNC([semop],
      [AC_DEFINE([HAVE_SYSTEM_V], [1], [Define if System V is available])
       AC_CHECK_FUNC([semtimedop],
       [AC_DEFINE([HAVE_SEMTIMEDOP], [1], [Define if semtimedop() is available])])],
      [with_sysv="no"])])

AS_IF([test "x$with_iconv" != xno],
      [PKG_CHECK_MODULES([ICONV], [iconv], [],
                         [AC_CHECK_HEADERS([iconv.h], [], [AC_MSG_ERROR([iconv is required.])])
                          dnl iconv() is part of libc on glibc, macOS keeps it in libiconv
                          AC_LINK_IFELSE([AC_LANG_PROGRAM([[#include <iconv.h>]],
                                                           [[iconv_open("UTF-8", "ISO-8859-1");]])],
                                         [], [ICONV_LIBS="-liconv"])])])

AS_IF([test "x$with_mariadb" = xyes],
      [PKG_CHECK_MODULES([MYSQLCLIENT], [libmariadb],
                         [AC_DEFINE([HAVE_MARIADB_CLIENT], [1], [Define if MariaDB client is used])],
                         [with_mariadb="no"])])
AS_IF([test "x$with_mariadb" = xno],
      [PKG_CHECK_MODULES([MYSQLCLIENT], [mysqlclient],
                         [],
                         [AC_MSG_ERROR([mysqlclient is required.])])])

AS_IF([test "x$enable_systemd" = xyes],
      [PKG_CHECK_MODULES([SYSTEMD], [libsystemd], 
                         [AC_CHECK_HEADERS([systemd/sd-daemon.h], [], [AC_MSG_ERROR([systemd/sd-daemon.h not found.])])], 
                         [AC_MSG_NOTICE([libsystemd not found.])])])

AC_ARG_WITH([systemdsystemunitdir],
            [AS_HELP_STRING([--with-systemdsystemunitdir=DIR],
                            [directory for the systemd unit file])],
            [SYSTEMD_UNIT_DIR=$withval],
            [AS_IF([test "x$enable_systemd" = xyes],
                   [SYSTEMD_UNIT_DIR=$($PKG_CONFIG --variable=systemdsystemunitdir libsystemd 2>/dev/null)
                    AS_IF([test -z "$SYSTEMD_UNIT_DIR"],
                          [SYSTEMD_UNIT_DIR=$($PKG_CONFIG --variable=systemdsystemunitdir systemd 2>/dev/null)])
                    AS_IF([test -z "$SYSTEMD_UNIT_DIR"],
                          [AC_MSG_NOTICE([systemd.pc not found (install systemd-dev/systemd-devel); falling back to ${sysconfdir}/systemd/system])
                           SYSTEMD_UNIT_DIR='${sysconfdir}/systemd/system'])],
                   [SYSTEMD_UNIT_DIR=""])])
AC_SUBST([SYSTEMD_UNIT_DIR])

AC_ARG_WITH([logrotatedir],
            [AS_HELP_STRING([--with-logrotatedir=DIR],
                            [directory for the logrotate drop-in])],
            [LOGROTATE_DIR=$withval],
            [LOGROTATE_DIR=/etc/logrotate.d])
AC_SUBST([LOGROTATE_DIR])

AS_IF([test "x$with_epoll" = xyes],
      [AC_CHECK_HEADERS([sys/epoll.h], [], [AC_MSG_ERROR([sys/epoll.h not found.])])],
      [AC_CHECK_HEADERS([poll.h], [], [AC_MSG_ERROR([poll.h not found.])])])

AS_IF([test "x$enable_shared" = xyes],
      [AC_DEFINE([_ENABLE_SHARED], [1], [Define if shared library is enabled])])
AM_CONDITIONAL([STATIC_LINK], [test "x$enable_shared" != xyes])

CFLAGS="$CFLAGS $LIBSSH_CFLAGS $MYSQLCLIENT_CFLAGS $SYSTEMD_CFLAGS $LIBPCRE2_CFLAGS $ICONV_CFLAGS"

# Checks for libraries.
AC_HEADER_STAT
AC_PROG_EGREP

AC_HEADER_RESOLV
AC_HEADER_SYS_WAIT
AC_CHECK_HEADERS([arpa/inet.h fcntl.h iconv.h libssh/libssh.h mysql.h netdb.h netinet/in.h pcre2.h \
                  semaphore.h signal.h stdint.h stdlib.h string.h sys/ioctl.h sys/mman.h sys/param.h sys/socket.h \
                  sys/types.h sys/sem.h sys/stat.h sys/wait.h time.h unistd.h utmp.h wchar.h],
                  [],
                  [AC_MSG_ERROR([Missing required header file])],
                  [#define PCRE2_CODE_UNIT_WIDTH 8])

# Checks for typedefs, structures, and compiler characteristics.
AC_C_CONST
AC_TYPE_SIZE_T

AC_STRUCT_TM

# Checks for library functions.
AC_FUNC_FORK
AC_FUNC_MALLOC
AC_FUNC_SELECT_ARGTYPES
AC_FUNC_MMAP
AC_FUNC_MKTIME

AC_DEFINE_UNQUOTED([RETSIGTYPE],
                   [$ac_cv_type_signal],
                   [Define as the return type of signal handlers (`int' or `void').])

AC_FUNC_STRFTIME
AC_FUNC_VPRINTF
AC_CHECK_FUNCS([dup2 getaddrinfo inet_ntop memset mkdir rmdir regcomp poll socket strstr])

AC_CONFIG_FILES([Makefile
                 src/Makefile
                 tests/Makefile
                 utils/Makefile
                 utils/game/Makefile
                 conf/lbbs.service
                 conf/lbbs.logrotate])

AC_OUTPUT
