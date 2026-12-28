ACLOCAL_AMFLAGS = -I m4

# Redirect pkg-config-detected absolute paths back into $(prefix) during distcheck's install phase.
DISTCHECK_CONFIGURE_FLAGS = --with-systemdsystemunitdir='$${sysconfdir}/systemd/system' --with-logrotatedir='$${sysconfdir}/logrotate.d'

# The docker inputs are listed one by one like the configuration templates below: an archive has to be able to
# run the Docker installation section, and a directory entry would be copied with cp -fpR together with any local
# file placed in it.
EXTRA_DIST = README.md README.zh_CN.md INSTALL.md INSTALL.zh_CN.md ChangeLog.md ChangeLog.zh_CN.md Tutorial.md Tutorial.zh_CN.md PHPBB.md PHPBB.zh_CN.md LICENSE \
	docker-compose.yml .dockerignore Dockerfile/dockerfile.bbsd Dockerfile/php.ini
SUBDIRS = utils src tests

# The configuration templates and the site data files are named one by one, so the conf/ and data/
# directories can no longer sweep locally generated configuration, SSH host keys, or the MySQL CA
# certificate into a release archive, and uninstall removes exactly what install placed.
lbbsconfdir = $(prefix)/conf
dist_lbbsconf_DATA = conf/bbsd.conf.default conf/bbsnet.conf.default conf/badwords.conf.default conf/deny_reg.conf.default conf/menu.conf

# data/ is installed by the loop below instead of a dist_ data list because the copies must keep their
# source timestamps: BBS_eula_tm is read from data/eula.txt's mtime (src/main.c:287, src/net_server.c:977)
# and src/login.c:474 makes every user who last signed in before it re-read the EULA. `-p` alone would also
# refresh the ctime on every `make install`, and `install -C` -- which does skip identical content -- is
# GNU-specific and cannot combine with `-p`, so compare with cmp first: copy with `-p` only when the content
# differs, which also leaves a locally tuned mtime on an installed file alone. eula.txt is site data:
# create it from eula.txt.sample with -p only when missing so local edits and their mtime survive.
lbsdatafiles = data/active_board.txt data/active_board.txt.eaw data/copyright.txt data/editor_help.txt data/editor_help.txt.eaw data/goodbye.txt data/license.txt data/login_error.txt data/mail_help.txt data/mail_help.txt.eaw data/article_help.txt data/article_help.txt.eaw data/reader_help.txt data/reader_help.txt.eaw data/user_help.txt data/user_help.txt.eaw data/version.txt data/welcome.txt data/welcome.txt.eaw
EXTRA_DIST += $(lbsdatafiles) data/eula.txt.sample

lbsdatadir = $(prefix)/data

# The directory modes are set by this find, not by install -d -m: a Cygwin noacl mount rejects the
# chmod that install -d -m issues, and the modes themselves are moot there.
install-data-local:
	install -d $(DESTDIR)$(prefix)/conf $(DESTDIR)$(prefix)/data
	install -d $(DESTDIR)$(prefix)/log $(DESTDIR)$(prefix)/var $(DESTDIR)$(prefix)/var/articles $(DESTDIR)$(prefix)/var/chicken $(DESTDIR)$(prefix)/var/gen_ex
	find $(DESTDIR)$(prefix)/ -type d -exec chmod 750 {} \;
	install -d -m 755 $(DESTDIR)$(LOGROTATE_DIR)
	install -m 644 -p conf/lbbs.logrotate $(DESTDIR)$(LOGROTATE_DIR)/lbbs
	@for f in $(lbsdatafiles); do \
		p=$$f; test -f "$$p" || p="$(srcdir)/$$f"; \
		d="$(DESTDIR)$(lbsdatadir)/`basename $$f`"; \
		cmp -s "$$p" "$$d" || install -m 644 -p "$$p" "$$d" || exit 1; \
	done
	@if test ! -f "$(DESTDIR)$(lbsdatadir)/eula.txt"; then \
		p=data/eula.txt.sample; test -f "$$p" || p="$(srcdir)/$$p"; \
		install -m 644 -p "$$p" "$(DESTDIR)$(lbsdatadir)/eula.txt" || exit 1; \
	fi
	@if test -n "$(SYSTEMD_UNIT_DIR)"; then \
		install -d -m 755 $(DESTDIR)$(SYSTEMD_UNIT_DIR) && \
		install -m 644 -p conf/lbbs.service $(DESTDIR)$(SYSTEMD_UNIT_DIR)/lbbs.service && \
		install -m 644 -p conf/lbbs-innbbsd.service $(DESTDIR)$(SYSTEMD_UNIT_DIR)/lbbs-innbbsd.service && \
		install -m 644 -p conf/lbbs-phpbbd.service $(DESTDIR)$(SYSTEMD_UNIT_DIR)/lbbs-phpbbd.service; \
	fi

uninstall-local:
	rm -f $(DESTDIR)$(LOGROTATE_DIR)/lbbs
	@for f in $(lbsdatafiles); do \
		rm -f "$(DESTDIR)$(lbsdatadir)/`basename $$f`"; \
	done
	rm -f "$(DESTDIR)$(lbsdatadir)/eula.txt"
	@if test -n "$(SYSTEMD_UNIT_DIR)"; then \
		rm -f $(DESTDIR)$(SYSTEMD_UNIT_DIR)/lbbs.service $(DESTDIR)$(SYSTEMD_UNIT_DIR)/lbbs-innbbsd.service $(DESTDIR)$(SYSTEMD_UNIT_DIR)/lbbs-phpbbd.service; \
	fi
