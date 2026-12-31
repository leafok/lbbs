#                                               -*- Autoconf -*-
# Process this file with autoconf to produce a configure script.

AC_PREREQ([2.69])
AC_INIT([lbbs],[1.15.2])
AC_CONFIG_SRCDIR([src/])
AC_CONFIG_HEADERS([config.h])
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
              [],
              [enable_debug="no"])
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
AC_ARG_WITH([innbbsd-version],
            [AS_HELP_STRING([--with-innbbsd-version=VER], [Set the standalone innbbsd version string [default=2.0.0]])],
            [innbbsd_version="$withval"],
            [innbbsd_version="2.0.0"])
AS_IF([test "x$innbbsd_version" = "x" || test "x$innbbsd_version" = "xyes" || test "x$innbbsd_version" = "xno"],
      [AC_MSG_ERROR([--with-innbbsd-version requires an explicit version string])])
AC_DEFINE_UNQUOTED([INNBBSD_VERSION], ["$innbbsd_version"], [Version string of standalone innbbsd])

AS_CASE([$with_sysv], [yes|no], [], [AC_MSG_ERROR([--with-sysv must be yes or no])])
AS_CASE([$enable_debug], [yes|no], [], [AC_MSG_ERROR([--enable-debug must be yes or no])])
AS_CASE([$with_mariadb], [yes|no], [], [AC_MSG_ERROR([--with-mariadb must be yes or no])])
AS_CASE([$enable_systemd], [yes|no], [], [AC_MSG_ERROR([--enable-systemd must be yes or no])])
AS_CASE([$with_epoll], [yes|no], [], [AC_MSG_ERROR([--with-epoll must be yes or no])])
AS_IF([test "x$enable_debug" = xyes],
      [AC_DEFINE([_DEBUG], [1], [Define if debug log is enabled])])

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

PKG_CHECK_MODULES([ICONV], [iconv], [],
                 [AC_CHECK_HEADERS([iconv.h], [], [AC_MSG_ERROR([iconv is required.])])
                  dnl iconv() is part of libc on glibc, macOS keeps it in libiconv
                  AC_LINK_IFELSE([AC_LANG_PROGRAM([[#include <iconv.h>]],
                                                   [[iconv_open("UTF-8", "ISO-8859-1");]])],
                                 [],
                                 [AC_CHECK_LIB([iconv], [iconv_open], [ICONV_LIBS="-liconv"],
                                               [AC_MSG_ERROR([iconv_open() is required.])])])])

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
                         [have_systemd=yes],
                         [have_systemd=no
                          AC_MSG_NOTICE([libsystemd not found.])])],
      [have_systemd=no])

AC_ARG_WITH([systemdsystemunitdir],
            [AS_HELP_STRING([--with-systemdsystemunitdir=DIR],
                            [directory for the systemd unit file])],
            [AS_IF([test -z "$withval" || test "x$withval" = xyes || test "x$withval" = xno],
                    [AC_MSG_ERROR([--with-systemdsystemunitdir requires a directory])])
             SYSTEMD_UNIT_DIR=$withval],
            [AS_IF([test "x$have_systemd" = xyes],
                   [SYSTEMD_UNIT_DIR=""
                    AS_IF([test -n "$PKG_CONFIG"],
                          [SYSTEMD_UNIT_DIR=$($PKG_CONFIG --variable=systemdsystemunitdir libsystemd 2>/dev/null)])
                    AS_IF([test -z "$SYSTEMD_UNIT_DIR" && test -n "$PKG_CONFIG"],
                          [SYSTEMD_UNIT_DIR=$($PKG_CONFIG --variable=systemdsystemunitdir systemd 2>/dev/null)])
                    AS_IF([test -z "$SYSTEMD_UNIT_DIR"],
                          [AC_MSG_NOTICE([systemd.pc not found (install systemd-dev/systemd-devel); falling back to ${sysconfdir}/systemd/system])
                           SYSTEMD_UNIT_DIR='${sysconfdir}/systemd/system'])],
                   [SYSTEMD_UNIT_DIR=""])])
AC_SUBST([SYSTEMD_UNIT_DIR])

AC_ARG_WITH([logrotatedir],
            [AS_HELP_STRING([--with-logrotatedir=DIR],
                            [directory for the logrotate drop-in])],
            [AS_IF([test -z "$withval" || test "x$withval" = xyes || test "x$withval" = xno],
                    [AC_MSG_ERROR([--with-logrotatedir requires a directory])])
             LOGROTATE_DIR=$withval],
            [LOGROTATE_DIR=/etc/logrotate.d])
AC_SUBST([LOGROTATE_DIR])

AS_IF([test "x$with_epoll" = xyes],
      [AC_CHECK_HEADERS([sys/epoll.h], [], [AC_MSG_ERROR([sys/epoll.h not found.])])],
      [AC_CHECK_HEADERS([poll.h], [], [AC_MSG_ERROR([poll.h not found.])])])

AS_IF([test "x$enable_shared" = xyes],
      [AC_DEFINE([_ENABLE_SHARED], [1], [Define if shared library is enabled])])
AM_CONDITIONAL([STATIC_LINK], [test "x$enable_shared" != xyes])

# The pkg-config include paths are needed by configure's own probes as well as by the compiles
CPPFLAGS="$CPPFLAGS $LIBSSH_CFLAGS $MYSQLCLIENT_CFLAGS $SYSTEMD_CFLAGS $LIBPCRE2_CFLAGS $ICONV_CFLAGS"

AS_IF([test "x$have_systemd" = xyes],
      [AC_CHECK_HEADERS([systemd/sd-daemon.h], [], [AC_MSG_ERROR([systemd/sd-daemon.h not found.])])])

# Checks for libraries.
# openpty() lives in libutil on older glibc, BSDs and macOS, and in libc elsewhere
lbbs_save_LIBS="$LIBS"
LIBS=""
AC_SEARCH_LIBS([openpty], [util], [], [AC_MSG_ERROR([openpty() is required.])])
UTIL_LIBS="$LIBS"
LIBS="$lbbs_save_LIBS"
AC_SUBST([UTIL_LIBS])

AC_CHECK_HEADERS([arpa/inet.h fcntl.h iconv.h libssh/libssh.h mysql.h netdb.h netinet/in.h pcre2.h semaphore.h signal.h stdint.h stdlib.h string.h sys/ioctl.h sys/mman.h sys/param.h sys/socket.h sys/types.h sys/sem.h sys/stat.h sys/wait.h time.h unistd.h utmp.h wchar.h],
                  [],
                  [AC_MSG_ERROR([Missing required header file])],
                  [#define PCRE2_CODE_UNIT_WIDTH 8])

# openpty() is declared in <util.h> on macOS and in <pty.h> elsewhere
AC_CHECK_HEADER([pty.h], [],
                [AC_CHECK_HEADER([util.h], [],
                                 [AC_MSG_ERROR([Neither pty.h nor util.h is available for openpty().])])])

AC_CONFIG_FILES([Makefile
                 src/Makefile
                 tests/Makefile
                 utils/Makefile
                 utils/game/Makefile
                 utils/innbbsd/Makefile
                 utils/phpbb/Makefile
                 conf/lbbs.service
                 conf/lbbs-innbbsd.service
                 conf/lbbs-phpbbd.service
                 conf/lbbs.logrotate])

AC_OUTPUT
