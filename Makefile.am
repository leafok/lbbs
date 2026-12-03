ACLOCAL_AMFLAGS = -I m4

# Redirect pkg-config-detected absolute paths back into $(prefix) during distcheck's install phase.
DISTCHECK_CONFIGURE_FLAGS = --with-systemdsystemunitdir='$${sysconfdir}/systemd/system' --with-logrotatedir='$${sysconfdir}/logrotate.d'

# The docker inputs are listed one by one like the configuration templates below: an archive has to be able to
# run the Docker installation section, and a directory entry would be copied with cp -fpR together with any local
# file placed in it.
EXTRA_DIST = README.md README.zh_CN.md INSTALL.md INSTALL.zh_CN.md ChangeLog.md ChangeLog.zh_CN.md Tutorial.md Tutorial.zh_CN.md LICENSE \
	docker-compose.yml .dockerignore Dockerfile/dockerfile.bbsd Dockerfile/php.ini
SUBDIRS = utils src tests

# The configuration templates and the site data files are named one by one. A dist_ prefixed data list is both
# installed and distributed, so the conf/ and data/ directories can no longer sweep locally generated
# configuration, SSH host keys, or the MySQL CA certificate into a release archive, and uninstall removes
# exactly what install placed.
lbbsconfdir = $(prefix)/conf
dist_lbbsconf_DATA = conf/bbsd.conf.default conf/bbsnet.conf.default conf/badwords.conf.default conf/menu.conf

lbsdatadir = $(prefix)/data
dist_lbsdata_DATA = data/active_board.txt data/copyright.txt data/editor_help.txt data/eula.txt data/goodbye.txt data/license.txt data/login_error.txt data/read_help.txt data/register.txt data/version.txt data/welcome.txt

install-data-local:
	install -d -m 750 $(DESTDIR)$(prefix)/conf $(DESTDIR)$(prefix)/data
	install -d $(DESTDIR)$(prefix)/log $(DESTDIR)$(prefix)/var $(DESTDIR)$(prefix)/var/articles $(DESTDIR)$(prefix)/var/chicken $(DESTDIR)$(prefix)/var/gen_ex
	find $(DESTDIR)$(prefix)/ -type d -exec chmod 750 {} \;
	install -d -m 755 $(DESTDIR)$(LOGROTATE_DIR)
	install -m 644 -p conf/lbbs.logrotate $(DESTDIR)$(LOGROTATE_DIR)/lbbs
	@if test -n "$(SYSTEMD_UNIT_DIR)"; then \
		install -d -m 755 $(DESTDIR)$(SYSTEMD_UNIT_DIR) && \
		install -m 644 -p conf/lbbs.service $(DESTDIR)$(SYSTEMD_UNIT_DIR)/lbbs.service; \
	fi

uninstall-local:
	rm -f $(DESTDIR)$(LOGROTATE_DIR)/lbbs
	@if test -n "$(SYSTEMD_UNIT_DIR)"; then \
		rm -f $(DESTDIR)$(SYSTEMD_UNIT_DIR)/lbbs.service; \
	fi
