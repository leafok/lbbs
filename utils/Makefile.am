# Named file by file, as at the top level: a dist_ prefixed data list is installed and distributed, so
# utils/conf/db_conn.conf.php, which is created locally from its template, can never reach an archive.
lbbsutilsbindir = $(prefix)/$(subdir)/bin
dist_lbbsutilsbin_DATA = bin/gen_ex_list.php bin/gen_section_menu.php bin/gen_top.php phpbb/gen_section_menu_phpbb.php

lbbsutilslibdir = $(prefix)/$(subdir)/lib
dist_lbbsutilslib_DATA = lib/db_open.inc.php lib/section_list.inc.php lib/str_process.inc.php

lbbsutilsconfdir = $(prefix)/$(subdir)/conf
dist_lbbsutilsconf_DATA = conf/db_conn.conf.php.default

SUBDIRS = game innbbsd phpbb
