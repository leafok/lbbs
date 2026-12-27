# Installation

The Chinese version of this installation guide is available at [INSTALL.zh_CN.md](INSTALL.zh_CN.md).

To install LBBS on Linux (e.g., Debian 13), please perform the following steps:

## 0. Prerequisites

Follow the instructions in [leafok_bbs](https://github.com/leafok/leafok_bbs) README.md to initialize the database structure shared by both the web and telnet versions.

It is highly recommended to complete the web version configuration steps first and ensure those features work properly. Terminal registration also depends on the leafok_bbs mail queue worker described in Section 6.1.

If you are connecting an existing phpBB board instead of leafok_bbs, skip the leafok_bbs database initialization and mail-queue setup and follow Section 8.1 after the common build and install steps.

## 1. Common Requirements

- gcc >= 13.3
- autoconf >= 2.69
- automake >= 1.16
- php >= 8.4
- mysql >= 8.4

### Distribution-Specific Packages

**Debian / Ubuntu:**
```bash
sudo apt-get install -y gcc make autoconf automake libtool pkg-config libpcre2-dev libssh-dev libsystemd-dev libmysqlclient-dev systemd-dev
```

**MSYS2 (MSYS environment with the UCRT64 MariaDB client library):**
```bash
pacman -S --needed base-devel gcc autotools msys2-runtime-devel libssh libssh-devel pcre2-devel libiconv libiconv-devel mingw-w64-ucrt-x86_64-libmariadbclient
```

## 2. Extract Source Files

Extract the source files from a tarball or export from GitHub.

Run the following command to set up the autoconf/automake environment:
```bash
autoreconf --install --force
```

## 3. Compile Source Files

```bash
export LBBS_HOME_DIR=/usr/local/lbbs
```

**For Linux:**
```bash
./configure --prefix=$LBBS_HOME_DIR
```

**For MSYS2 (MSYS environment with the UCRT64 MariaDB client library):**
Run in the MSYS2 MSYS shell; the UCRT64 shell's MinGW gcc has no `poll.h`.
```bash
export PATH="$PATH:/ucrt64/bin"
./configure --prefix=$LBBS_HOME_DIR --disable-shared PKG_CONFIG_PATH=/usr/lib/pkgconfig/:/ucrt64/lib/pkgconfig/ ICONV_CFLAGS="-I/usr/include" ICONV_LIBS="-liconv" LDFLAGS="-L/usr/lib"
```

```bash
make
```

## 4. Create User and Group

```bash
sudo useradd bbs
```

## 5. Install Binary and Data Files

```bash
sudo make install
chown -R bbs:bbs $LBBS_HOME_DIR
```

## 6. Modify Configuration Files

Default configuration files are saved as `*.default`. Copy and rename them first:

```bash
cd $LBBS_HOME_DIR
cp conf/bbsd.conf.default conf/bbsd.conf
cp conf/bbsnet.conf.default conf/bbsnet.conf
cp conf/badwords.conf.default conf/badwords.conf
cp conf/deny_reg.conf.default conf/deny_reg.conf
cp utils/conf/db_conn.conf.php.default utils/conf/db_conn.conf.php
```

Then edit each file to match your environment:

### bbsd.conf
Key settings to adjust:
- `backend`: backend implementation, `leafok` (default; `mysql` is accepted as an alias) or `phpbb`
- `db_host`, `db_username`, `db_password`, `db_database`: MySQL connection details for the `leafok` backend; `backend phpbb` reads its database settings from phpBB's `config.php`
- `phpbb_worker`, `phpbb_root`: phpBB backend paths (see Section 8.1)
- `phpbb_daemon`, `phpbb_worker_count`: optional shared phpBB worker daemon socket and pool size, `1`-`64` (default `4`); an empty `phpbb_daemon` keeps direct per-process workers
- `phpbb_batch_limit`: records per phpBB snapshot/change request, `1`-`1000` (default `1000`)
- `section_list_load_interval`: loader poll interval in seconds, `1`-`3600` (default `1`)
- `bbs_server`, `bbs_port`, `bbs_ssh_port`: Network settings
- `bbs_ws_port`: WebSocket listener for the browser terminal; `0` keeps it closed
- `bbs_name`: Your BBS name
- `bbs_max_client`: Maximum concurrent connections (adjust based on server capacity)

### db_conn.conf.php
Used by the leafok_bbs utility scripts in Section 8; `bbsd` does not read this file. Set:
- `$DB_hostname`, `$DB_username`, `$DB_password`, `$DB_database`

This file is not required for `backend phpbb`.

### bbsnet.conf & badwords.conf
Review and customize as needed for your BBS policies.

`bbsnet.conf` holds one line per station: `ORG SITE HOST PORT SSH CHARSET`. The `SSH`
column selects how the station is reached:

- `N`: Telnet
- `Y`: SSH tunnel, usable from a Telnet or an SSH login
- `S`: SSH tunnel, usable only when the local login itself is SSH (uppercase only)

## 6.1 leafok_bbs Mail Queue Sender (Required for Terminal Registration)

Run leafok_bbs `manage/send_mail_queue.php` periodically as the web server user, for example:

```cron
* * * * * www-data /usr/bin/php /path/to/leafok_bbs/manage/send_mail_queue.php >/dev/null 2>&1
```

This is only needed with the default `leafok` backend. With `backend phpbb`, accounts are registered on the phpBB Web site and terminal registration is disabled.

## 7. Copy MySQL CA Certificate

Copy the MySQL server's CA certificate file to `$LBBS_HOME_DIR/conf/ca_cert.pem`.

This is only needed when LBBS connects to the leafok_bbs MySQL database directly. With `backend phpbb`, database connections are made by PHP from phpBB's `config.php`.

## 7.1 (Optional) Browser Terminal over WebSocket

Set `bbs_ws_port` (for example `2345`) and restart bbsd. The client speaks binary frames and
one text control message (`resize:<cols>x<rows>`); the page is leafok_bbs's `/term/` directory.
Terminate TLS and forward `/wss` to the listener, and keep the listener itself off the public
interface:

```nginx
location /wss {
    proxy_pass http://127.0.0.1:2345;
    proxy_http_version 1.1;
    proxy_set_header Upgrade $http_upgrade;
    proxy_set_header Connection "upgrade";
    proxy_set_header X-Real-IP $remote_addr;
    proxy_read_timeout 3600s;
    proxy_buffering off;
}
```

Apache 2.4.47 or later:

```apache
LoadModule proxy_wstunnel_module modules/mod_proxy_wstunnel.so
LoadModule headers_module modules/mod_headers.so
ProxyPass "/wss" "ws://127.0.0.1:2345/" upgrade=websocket
RequestHeader set X-Real-IP "%{REMOTE_ADDR}s"
ProxyTimeout 3600
```

The two `LoadModule` lines are for platforms that load modules by hand (RHEL/CentOS,
source builds). Debian/Ubuntu enable the same modules with
`a2enmod proxy proxy_wstunnel headers`, and then the configuration file holds only
`ProxyPass`, `RequestHeader` and `ProxyTimeout`.

When the connection comes from loopback the session takes the visitor address from
`X-Real-IP` (or the last `X-Forwarded-For` entry), so logs, `visit_log`, article IPs and
login-failure accounting name the visitor; the proxy has to set that header, as shown. The
per-IP connection cap is still counted before the handshake, at the proxy address, so apply
per-IP limits at the proxy (nginx `limit_conn`) and keep the port off the public interface.
If Apache sits behind a CDN, configure `mod_remoteip` first so `REMOTE_ADDR` is the visitor.
Sessions need a terminal of at least 80x24, and site shuttle (BBSNET) is not available in
this mode.

## 8. Generate Menu Configuration Files

With the default `leafok` backend, run the following scripts to generate menu configuration files with section data:

```bash
sudo -u bbs php $LBBS_HOME_DIR/utils/bin/gen_section_menu.php
sudo -u bbs php $LBBS_HOME_DIR/utils/bin/gen_ex_list.php
sudo -u bbs php $LBBS_HOME_DIR/utils/bin/gen_top.php
```

With `backend phpbb`, skip these three scripts and generate the menu with `gen_section_menu_phpbb.php` as described in Section 8.1.

## 8.1 (Optional) Use an Existing phpBB Board as the Backend

The POC phpBB backend lets LBBS serve an existing phpBB 3.3.x board without migrating its data. The phpBB database remains the single source of truth. The phpBB extension and persistent CLI worker live in the separate `lbbs-connector-phpbb` repository (GPL-2.0-only); LBBS itself remains GPL-3.0-or-later and communicates with the worker over its JSON line protocol.

Requirements:

- a working phpBB 3.3.x installation;
- PHP CLI with the same extensions as phpBB, plus `mbstring` for the menu generator;
- the Unix user running `bbsd` must be able to read the worker and phpBB files (including `config.php`) and connect to the phpBB database;
- `php` must be in the `PATH` of the `bbsd` process.

### Install the connector extension

Place the `lbbs-connector-phpbb` checkout or release at `/path/to/lbbs-connector-phpbb`, then enable its extension in phpBB:

```bash
mkdir -p /path/to/phpBB3/ext/lbbs
ln -s /path/to/lbbs-connector-phpbb/ext/lbbs/connector /path/to/phpBB3/ext/lbbs/connector
cd /path/to/phpBB3
php bin/phpbbcli.php extension:enable lbbs/connector
php bin/phpbbcli.php cache:purge
```

If symbolic links are not practical, copy `ext/lbbs/connector` to `/path/to/phpBB3/ext/lbbs/connector` instead. Enabling the extension creates the `phpbb_lbbs_change_log` table and registers hooks that record post and topic mutations for LBBS.

### Configure bbsd.conf

Use absolute paths without spaces:

```
backend phpbb
phpbb_worker /path/to/lbbs-connector-phpbb/bin/lbbs-worker.php
phpbb_root /path/to/phpBB3
# Optional shared worker daemon; leave empty to keep direct per-process workers
phpbb_daemon /path/to/lbbs/var/phpbbd.sock
phpbb_worker_count 4
phpbb_batch_limit 1000
section_list_load_interval 1
```

`phpbb_root` is passed to the worker as `LBBS_PHPBB_ROOT`. `phpbb_batch_limit` sets how many snapshot or change-log records the loader requests per worker call (`1`-`1000`, default `1000`). `section_list_load_interval` sets the loader polling interval in seconds (`1`-`3600`, default `1`).

When `phpbb_daemon` is non-empty, `bbsd` and the loader connect to that Unix socket instead of starting a worker per process. Run `bin/phpbbd` as the `bbs` user; it owns `phpbb_worker_count` persistent `lbbs-worker.php` processes (`1`-`64`, default `4`), serves one request per connection in FIFO order, and creates the socket with mode `0660`. The socket directory must exist and be writable by `bbs`. An empty `phpbb_daemon` keeps the default direct per-process worker mode.

### Generate the menu configuration

The phpBB menu generator is installed with the other utilities as `$LBBS_HOME_DIR/utils/bin/gen_section_menu_phpbb.php`. Run it as the `bbs` user:

```bash
sudo -u bbs env \
  LBBS_PHPBB_ROOT=/path/to/phpBB3 \
  LBBS_PHPBB_WORKER=/path/to/lbbs-connector-phpbb/bin/lbbs-worker.php \
  php $LBBS_HOME_DIR/utils/bin/gen_section_menu_phpbb.php
```

The generator requires `mbstring`. If `LBBS_PHPBB_WORKER` is omitted, it looks for `../lbbs-connector-phpbb/bin/lbbs-worker.php` next to the LBBS directory. It rebuilds the top menu and forum lists from phpBB categories and forums (`sname` is `f<forum_id>`), keeps the backend-independent static menus, and marks phpBB-unavailable top-level entries with `@UNAVAILABLE`. Re-run it after adding, renaming or removing phpBB forums or changing their permissions.

See [README.md](README.md#phpbb-backend-poc) for the behaviour and limitations of phpBB mode.

Then continue with Steps 9 and 10 to create SSH keys and start `bbsd`.

## 9. Create SSH2 Certificates

Generate SSH host keys for the SSH server component. The `-N ""` flag sets an empty passphrase for the keys (required for automated service startup).

```bash
ssh-keygen -t rsa -C "Your Server Name" -N "" -f $LBBS_HOME_DIR/conf/ssh_host_rsa_key
ssh-keygen -t ed25519 -C "Your Server Name" -N "" -f $LBBS_HOME_DIR/conf/ssh_host_ed25519_key
ssh-keygen -t ecdsa -C "Your Server Name" -N "" -f $LBBS_HOME_DIR/conf/ssh_host_ecdsa_key
```

## 10. Startup

```bash
sudo -u bbs $LBBS_HOME_DIR/bin/bbsd -f --display-log --display-error-log
```

Log will be output to console for troubleshooting.

## 11. (Optional) Set Up systemd

`make install` drops the substituted `lbbs.service` into the systemd unit directory detected at configure time. pkg-config reads `systemd.pc`; when that package is missing, configure falls back to `${sysconfdir}/systemd/system` and prints a notice. Override the destination with `--with-systemdsystemunitdir=DIR`, or skip the install entirely with `--disable-systemd`.

Review the installed unit before enabling it, then reload the daemon and start the service:
```bash
sudo systemctl daemon-reload
sudo systemctl enable --now lbbs.service
```

### NNTP bridge (innbbsd)

The same `make install` also installs `lbbs-innbbsd.service` and `bin/innbbsd`. The bridge stays disabled until `conf/bbsd.conf` sets `innd_port` (for a passive listener, default 7777) or `news_server` (for an upstream feed); both empty means the preflight refuses to start. Apply `leafok_bbs/TODO/sql/2026-12-13_innd_tables.sql` (the forward section only) first, then:

```bash
sudo systemctl enable --now lbbs-innbbsd.service
/usr/local/lbbs/bin/innbbsd --check    # configuration + database preflight, exit status tells the story
journalctl -u lbbs-innbbsd -f
```

`SIGHUP` reloads `conf/bbsd.conf`; `innd_access` and `innd_conf` are read per use, so a permission or group change takes effect without a restart. Changing `innd_port` or `bbs_address` needs a restart. The unit is `Type=simple` because the daemon does not call `sd_notify()`.

### phpBB worker daemon (phpbbd)

When `backend phpbb` is used with a non-empty `phpbb_daemon`, `make install` also installs `lbbs-phpbbd.service` and `bin/phpbbd`. Its preflight refuses to start unless `phpbb_daemon`, `phpbb_worker`, `phpbb_root` and `phpbb_root/config.php` are readable, and the worker pool size is in range. Start it alongside `bbsd`:

```bash
sudo systemctl enable --now lbbs-phpbbd.service
journalctl -u lbbs-phpbbd -f
```

The daemon writes `log/phpbbd.log` and `log/phpbbd_error.log`, which are covered by the existing logrotate drop-in. `SIGHUP` reopens its log files; configuration changes need a restart. If `phpbb_daemon` is left empty, `bbsd` keeps using direct per-process workers and `phpbbd` is not needed.

## 12. (Optional) Set Up logrotate

`make install` drops the substituted `lbbs.logrotate` as `/etc/logrotate.d/lbbs`. Override with `--with-logrotatedir=DIR` if your logrotate uses a different path.

Review the drop-in, then restart logrotate:
```bash
sudo systemctl restart logrotate.service
```

## 13. Docker Installation (Alternative Method)

For containerized deployment, LBBS provides Docker support.

### Building from Source
To build the Docker image from source code:
```bash
docker compose up --build -d
```

### Using Pre-built Images
To use pre-built images from Docker Hub:
```bash
docker compose pull
docker compose up -d
```

### Configuration for Docker
When using Docker, you still need to configure LBBS appropriately:

1. **Configuration Files**: Create and customize the configuration files as described in Step 6.
2. **Database Connection**: Ensure `db_conn.conf.php` points to your MySQL server (which should be accessible from the container).
3. **Port Mapping**: By default, Docker Compose maps:
   - SSH port: 2322 → 2322 (container)
   - Telnet port: 2323 → 2323 (container)
   
   Adjust these in `docker-compose.yml` if needed.
4. **Persistent Data**: The `data/` and `conf/` directories are mounted as volumes for persistence.

### Docker Compose Management
- Start: `docker compose up -d`
- Stop: `docker compose down`
- View logs: `docker compose logs -f`
- Restart: `docker compose restart`

For more details, refer to the `docker-compose.yml` file and Docker documentation.
