# LBBS Changelog - Classic Terminal Server for LeafOK BBS

The Chinese version of this changelog is available at [ChangeLog.zh_CN.md](ChangeLog.zh_CN.md).

## 2027-01-02 v1.16

### Major Features Added

1. Add prefix search by section name in board and category lists.
2. Improve user search by username.
3. Add favorite/unfavorite section support.

## 2026-12-26 v1.15

### Major Features Added

1. Add a pluggable backend layer for article, loader, login, session and feature operations, keeping the original leafok_bbs MySQL implementation as the `leafok` backend.
2. Add a POC phpBB backend (`backend phpbb`) driven by the separate `lbbs-connector-phpbb` phpBB extension and persistent CLI worker, with the phpBB database kept as the single source of truth.
3. Support phpBB terminal login and SSH authentication, online-status updates, forum sections, the initial article snapshot and change-log polling, plus posting, replying, editing and deletion through phpBB APIs.
4. Add the standalone `phpbbd` daemon to manage a pool of persistent phpBB CLI worker processes over a Unix socket (`phpbb_daemon`, `phpbb_worker_count`); direct per-process workers remain the default.

## 2026-12-22 v1.14

### Major Features Added

1. Private mail supports inbox/sent lists, reading, replying, composing and soft deletion.
2. Articles gain attachment/article link pages listing approved attachment URLs and resident article jumps.
3. Excerption directories use native list rendering.
4. Add a user friend list with add/delete support.
5. Add Telnet/SSH terminal registration.
6. The editor supports deleting a marked block with `ESC D`.

## 2026-12-14 v1.13

### Major Features Added

1. A standalone `innbbsd` daemon brings back the BBS<->Usenet NNTP bridge.

## 2026-12-12 v1.12

### Major Features Added

1. A WebSocket transport lets the web page use the terminal through a reverse proxy.

## 2026-12-10 v1.11

### Major Features Added

1. Editor add preview with ANSI color / LML render effects
2. Editor add block mark (reverse video), block copy and paste
3. Editor keeps the draft of a session that ends abnormally and offers it back in a new article

## 2026-12-01 v1.10

### Major Features Added

1. Editor add ANSI color assistant with ESC F/B/R hotkeys

## 2026-11-30 v1.9

### Major Features Added

1. The terminal screen follows the client window size in both telnet and SSH mode.
2. Article display uses the largest pre-defined width that fits the current screen width.
3. Editor and lists reload their data after a screen resize.
4. BBSNET forwards client screen size changes to the remote site.

## 2026-11-23 v1.8

Fix some bugs

## 2025-12-26 v1.7

### Major Features Added

1. Docker container deployment support
2. Enhanced article management capabilities

## 2025-11-21 v1.6

Added support for running on MSYS2 / MinGW64 environments.

## 2025-11-07 v1.5

### Major Features Added

1. Complete user list display
2. Online user list display
3. Detailed user information display for selected items
4. User search by username
5. Article search by author username
6. Article search by title
7. Bad words filtering system
8. Variable/fixed width display selection for wide characters

## 2025-10-15 v1.4

### Major Features Added

1. Personal favorite topics/bookmarks
2. "Top 10 Hot Topics" menu
3. User-selectable character encoding (UTF-8 or GBK)
4. Full/partial line deletion support in text editor

## 2025-07-01 v1.3

1. UTF-8 encoding support (replacing GBK)
2. Character set conversion support in BBSNET

## 2025-06-28 v1.2

### Major Features Added

1. Pinned article display at top/bottom of section lists
2. Excerpt/featured directories and articles display

## 2025-06-15 v1.1

Major release containing all fundamental features:

1. Post, modify, and reply to articles using text editor
2. Article deletion by users (self) or administrators
3. New/viewed article status indicators
4. SSH2 secure connection support

## 2025-05-31 v1.0

Initial release with core features:

1. User login with web-registered accounts
2. Board categories and lists with user favorites
3. Article lists per board with topic grouping
4. Article reader with quick article/topic navigation
5. Utilities including games and site shuttle
