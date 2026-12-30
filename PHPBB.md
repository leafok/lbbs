# LBBS phpBB Backend (POC)

The Chinese version of this phpBB backend guide is available at [PHPBB.zh_CN.md](PHPBB.zh_CN.md).

LBBS can also serve an existing phpBB 3.3.x board without migrating its data. The phpBB database remains the single source of truth; a separate `lbbs-connector-phpbb` extension and persistent CLI worker expose it to LBBS through the `backend phpbb` setting. The common build and install steps are in [INSTALL.md](INSTALL.md); the phpBB-specific setup follows below.

## Installation and configuration

The phpBB extension and persistent CLI worker live in the separate `lbbs-connector-phpbb` repository (GPL-2.0-only); LBBS itself remains GPL-3.0-or-later and communicates with the worker over its JSON line protocol.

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

Copy the default configuration files as described in Step 6 of [INSTALL.md](INSTALL.md), then set the phpBB keys. Use absolute paths without spaces:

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

When `phpbb_daemon` is non-empty, `bbsd` and the loader connect to that Unix socket instead of starting a worker per process. Run `bin/phpbbd` as the `bbs` user; it owns `phpbb_worker_count` persistent `lbbs-worker.php` processes (`1`-`64`, default `4`), serves one request per connection in FIFO order, and creates the socket with mode `0660`. The socket directory must exist and be writable by `bbs`: the daemon only creates its own data directory (`--data-dir`, default `var`) and does so before binding, so a relocated instance should pair `--data-dir DIR` with `phpbb_daemon DIR/phpbbd.sock`; a socket path outside the data directory is never created for you. An empty `phpbb_daemon` keeps the default direct per-process worker mode.

### Generate the menu configuration

The phpBB menu generator is installed with the other utilities as `$LBBS_HOME_DIR/utils/bin/gen_section_menu_phpbb.php`. Run it as the `bbs` user:

```bash
sudo -u bbs env \
  LBBS_PHPBB_ROOT=/path/to/phpBB3 \
  LBBS_PHPBB_WORKER=/path/to/lbbs-connector-phpbb/bin/lbbs-worker.php \
  php $LBBS_HOME_DIR/utils/bin/gen_section_menu_phpbb.php
```

The generator requires `mbstring`. If `LBBS_PHPBB_WORKER` is omitted, it looks for `../lbbs-connector-phpbb/bin/lbbs-worker.php` next to the LBBS directory. It rebuilds the top menu and forum lists from phpBB categories and forums (`sname` is the phpBB forum name, truncated to 20 bytes, falling back to `f<forum_id>` when blank), keeps the backend-independent static menus, and marks phpBB-unavailable top-level entries with `@UNAVAILABLE`. Re-run it after adding, renaming or removing phpBB forums or changing their permissions.

TOP10 is unavailable in phpBB mode, but `bbsd` still loads `var/bbs_top_menu.conf` and `var/bbs_top.txt` at startup. The generator writes format-valid empty placeholder files for both in the directory of the generated menu (by default `$LBBS_HOME_DIR/var/`).

### phpBB worker daemon (phpbbd)

When `backend phpbb` is used with a non-empty `phpbb_daemon`, `make install` also installs `lbbs-phpbbd.service` and `bin/phpbbd`. Its preflight refuses to start unless `phpbb_daemon`, `phpbb_worker`, `phpbb_root` and `phpbb_root/config.php` are readable, and the worker pool size is in range. Start it alongside `bbsd`:

```bash
sudo systemctl enable --now lbbs-phpbbd.service
journalctl -u lbbs-phpbbd -f
```

The daemon writes `phpbbd.log` and `phpbbd_error.log` into its log directory (`--log-dir`, default `log`), which are covered by the existing logrotate drop-in. `SIGHUP` reopens its log files; configuration changes need a restart. If `phpbb_daemon` is left empty, `bbsd` keeps using direct per-process workers and `phpbbd` is not needed.

After these phpBB-specific steps, continue with Steps 9 and 10 of [INSTALL.md](INSTALL.md) to create SSH keys and start `bbsd`.

## Behaviour and limitations

- Users sign in with their phpBB account over Telnet or SSH; `guest` is available. Terminal registration (`new`) and profile editing are disabled and direct users to the phpBB Web site. phpBB users with any ACP (`a_*`) permission, including founders, receive LBBS system administrator privileges and can enter the Admin menu; other users receive board-level permissions only.
- Section/article browsing, the initial snapshot and change-log based incremental updates (including first-post reroot, split/merge and topic moves), posting, replying, editing and deleting are supported through phpBB APIs with the phpBB user's permissions and the terminal client IP.
- Post attachment metadata (count, filename, size, phpBB attachment id) is synchronized into LBBS article metadata and caches on snapshot and change-log updates. Attachment download links are generated by the active backend: the LBBS backend uses its `/bbs/dl_file.php?aid=<file_aid>` URL, while the phpBB backend uses the board URL reported by the worker plus `/download/file.php?id=<attach_id>`.
- Online status is written to phpBB's sessions table and user last-active time.
- Registered and online user lists are loaded from phpBB at session start and refreshed by the loader; user search queries that loaded list.
- Read state is persisted through phpBB's `topics_track` and `forums_track` tables: on session load, posts with `post_time <= topics_track.mark_time` are treated as read; incremental view-log saves update the topic and forum `mark_time` for each viewed AID monotonically (forum changes are merged per `forum_id` before writing).
- Topic favorites are persisted through phpBB's `bookmarks` table: session load maps bookmarked topics to their current root AID (`topic_first_post_id`), and incremental favorite changes add or remove bookmark rows for the signed-in user. Section favorites remain unavailable in phpBB mode. A topic reroot does not actively rewrite existing bookmarks; loading resolves them to the current root, while any stale old-root AID is left for the user to clean up.
- Friends are persisted through phpBB's `zebra` table: session load returns the signed-in user's `friend = 1` rows for active (`USER_NORMAL`/`USER_FOUNDER`) users, excluding self and anonymous. Incremental friend changes delete matching `friend = 1` rows and add or convert rows with `friend = 1, foe = 0`; removing a friend does not delete a foe row.
- Other LBBS-native features unavailable in phpBB mode return "该功能在当前后台模式下不可用" (unavailable in the current backend mode): private mail, profile editing, excerption and Top 10. The generated menu marks the corresponding top-menu entries.
- phpBB post text/BBCode is converted for display in LBBS. Writes are sent to phpBB as entered; LBBS does not translate LML to BBCode.
- By default each loader or session process starts its own persistent worker on demand and stops it when the parent exits. Setting `phpbb_daemon` enables the optional `phpbbd` daemon, which manages a pool of persistent PHP workers (`phpbb_worker_count`, default `4`) and serves requests over a Unix socket in FIFO order; PHP workers stay separate processes because phpBB is not thread-safe.
- `phpbb_lbbs_change_log` rows are appended by the extension. The extension also registers a phpBB cron task, `cron.task.lbbs.prune_change_log`, that runs at most hourly and deletes rows whose `change_time` is older than `lbbs_change_log_retention` seconds (default `86400`). Low-traffic boards should run `php bin/phpbbcli.php cron:run` (or `cron.php`) periodically so pruning runs; the retention period must exceed the longest interval in which a running bbsd fails to poll changes.
- After a bulk import or large data change in phpBB, run `ANALYZE TABLE <prefix>posts, <prefix>topics, <prefix>users, <prefix>forums;` so MySQL has fresh statistics for the loader's initial snapshot query.

## End-to-end test

Terminal end-to-end coverage of the phpBB backend is provided by
`tests/test_e2e_phpbb` (built with `make -C tests test_e2e_phpbb` and also part
of `make check`). It is modeled on `tests/test_e2e_bbsd` and prints `SKIP`
unless `LBBS_PHPBB_ROOT`, `LBBS_PHPBB_WORKER`, `LBBS_PHPBB_TEST_USER` and
`LBBS_PHPBB_TEST_PASS` are set:

```bash
cd /path/to/lbbs
LBBS_PHPBB_ROOT=/path/to/phpBB3 \
LBBS_PHPBB_WORKER=/path/to/lbbs-connector-phpbb/bin/lbbs-worker.php \
LBBS_PHPBB_TEST_USER=admin \
LBBS_PHPBB_TEST_PASS=admin-password \
./tests/test_e2e_phpbb
```

It creates a temporary phpBB forum and topic through the worker, generates the
phpBB menu, starts a private `bbsd` sandbox and drives a real telnet session
(login retry, admin menu, online/registered user lists, board browse/search/read, favorite
add/list and logout); it verifies the phpBB session and bookmark rows and removes
the temporary rows afterwards. `LBBS_PHPBB_TEST_UID` (resolved from the username
when unset or `0`) and `LBBS_PHPBB_TEST_FORUM` (source forum copied for the
temporary forum, default `2`) are optional. The test requires PHP CLI with the
phpBB database extensions and `mbstring`.
