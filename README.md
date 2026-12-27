# LBBS - Classical terminal server of LeafOK BBS

Chinese version of README.md is located at [README.zh_CN.md](README.zh_CN.md)

## Introduction

This software aims to provide a terminal interface, over Telnet or SSH2, for a pure web-based BBS [leafok_bbs](https://github.com/leafok/leafok_bbs).

Current release: v1.10.0, see [ChangeLog.md](ChangeLog.md) for the history.

Demo site: fenglin.info (Telnet 2323 / SSH2 2322)

![Welcome screen](misc/images/ssh_welcome.jpg "Welcome to LBBS")
![Main menu](misc/images/telnet_menu.jpg "Main menu")
![Section view](misc/images/telnet_section.jpg "List of articles")
![Article reader](misc/images/telnet_article_reader.jpg "Article reader")

## Features

The terminal server reads the same database as the web site, and keeps the articles it serves cached and indexed locally:

1. Login with accounts registered on the web side, with online status maintained by the daemon.
2. Board categories and per-board article lists with topic grouping, pinned entries and featured excerpts, plus an article reader with quick navigation between articles and topics, rendering the LML markup stored with the web content.
3. A full-screen text editor for posting, modifying and replying, with line deletion and an ANSI color assistant.
4. Personal favorites, a "Top 10 Hot Topics" menu, and search over users and articles by username, author or title.
5. UTF-8 or GBK per user, with character set conversion when shuttling to another station.
6. Terminal size aware display: the screen follows the client window in both Telnet and SSH mode, article text uses the widest pre-generated width that fits, lists and the editor reload after a resize, and size changes are forwarded to the remote station.
7. Site shuttle (BBSNET) to other stations over Telnet or SSH, with per-station access rules.
8. Bad-words filtering, configurable menus, and editing and preview of the site's data files (welcome text, help, EULA) from inside the terminal.
9. Built-in games.
10. systemd service, logrotate drop-in and Docker deployment.
11. A WebSocket listener for a browser terminal (`bbs_ws_port`, closed until set), served through the site's `/wss` path; the page ships with leafok_bbs under `term/`.

## phpBB Backend (POC)

LBBS can also serve an existing phpBB 3.3.x board without migrating its data. The phpBB database remains the single source of truth; a separate `lbbs-connector-phpbb` extension and persistent CLI worker expose it to LBBS through the `backend phpbb` setting. See Section 8.1 of [INSTALL.md](INSTALL.md) for installation and configuration.

### Behaviour and limitations

- Users sign in with their phpBB account over Telnet or SSH; `guest` is available. Terminal registration (`new`) and profile editing are disabled and direct users to the phpBB Web site.
- Section/article browsing, the initial snapshot and change-log based incremental updates (including first-post reroot, split/merge and topic moves), posting, replying, editing and deleting are supported through phpBB APIs with the phpBB user's permissions and the terminal client IP.
- Online status is written to phpBB's sessions table and user last-active time.
- LBBS-native features unavailable in phpBB mode return "该功能在当前后台模式下不可用" (unavailable in the current backend mode): favorites, private mail, user list, user search, friends, profile editing, excerption and Top 10. The generated menu marks the corresponding top-menu entries.
- phpBB post text/BBCode is converted for display in LBBS. Writes are sent to phpBB as entered; LBBS does not translate LML to BBCode.
- By default each loader or session process starts its own persistent worker on demand and stops it when the parent exits. Setting `phpbb_daemon` enables the optional `phpbbd` daemon, which manages a pool of persistent PHP workers (`phpbb_worker_count`, default `4`) and serves requests over a Unix socket in FIFO order; PHP workers stay separate processes because phpBB is not thread-safe.
- `phpbb_lbbs_change_log` rows are appended by the extension and are not pruned automatically in this POC.
- After a bulk import or large data change in phpBB, run `ANALYZE TABLE <prefix>posts, <prefix>topics, <prefix>users, <prefix>forums;` so MySQL has fresh statistics for the loader's initial snapshot query.

## System Requirements

1. GNU C Compiler (version 13.3 or higher)
2. autoconf (version 2.69 or higher) and automake (version 1.16 or higher)
3. PHP (version 8.4 or higher)
4. MySQL database (version 8.4 or higher)
5. libssh and PCRE2 development files, and a MySQL or MariaDB client library
6. systemd development files (optional, for service readiness notification)

## Installation

The database structure is shared with the web version, so complete that setup first. Build and install with:

```bash
autoreconf --install --force
./configure --prefix=/usr/local/lbbs
make
sudo make install
```

A container can be built and started from the same tree with `docker compose up --build -d`. Configuration files, the SSH host keys, the systemd and logrotate units, and the cleanup of leftover shared memory are covered by the guide in [INSTALL.md](INSTALL.md).

## Documentation

- Installation guide: [INSTALL.md](INSTALL.md), [INSTALL.zh_CN.md](INSTALL.zh_CN.md)
- Tutorial videos, covering installation and the technical design: [Tutorial.md](Tutorial.md), [Tutorial.zh_CN.md](Tutorial.zh_CN.md)
- Release history: [ChangeLog.md](ChangeLog.md), [ChangeLog.zh_CN.md](ChangeLog.zh_CN.md)

## Copyright

Copyright (C) 2004-2005, 2025-2026  Ling YE <leaflet@leafok.com>

## License

This program is free software; you can redistribute it and/or modify
it under the terms of the [GNU General Public License](LICENSE) as published by
the Free Software Foundation; either version 3 of the License, or
(at your option) any later version.
