# LBBS - LeafOK BBS 的经典终端服务器

英文版本的README.md位于[README.md](README.md)

## 简介

本软件旨在为一个纯Web访问的BBS [leafok_bbs](https://github.com/leafok/leafok_bbs) 提供终端界面，可经 Telnet 或 SSH2 接入。

当前版本为 v1.10.0，版本历史见 [ChangeLog.zh_CN.md](ChangeLog.zh_CN.md)。

演示站点: fenglin.info (Telnet 2323 / SSH2 2322)

![欢迎界面](misc/images/ssh_welcome.jpg "欢迎访问LBBS")
![主菜单](misc/images/telnet_menu.jpg "主选单")
![版块视图](misc/images/telnet_section.jpg "文章列表")
![文章阅读器](misc/images/telnet_article_reader.jpg "文章阅读")

## 主要功能

终端服务器与 Web 版本读取同一套数据库，并把要展示的文章预先缓存、建立索引：

1. 使用 Web 端注册的账号登录，在线状态由守护进程维护。
2. 看板分类与版块文章列表，支持主题分组、置顶与置底文章、精华推荐；文章阅读器可在文章与主题之间快速跳转，并渲染文章内容携带的 LML 标记。
3. 全屏文本编辑器，支持发帖、修改与回复，可整行删除，并提供 ANSI 颜色辅助。
4. 个人收藏、「十大热门话题」选单，以及按用户名、作者或标题搜索用户与文章。
5. 用户可选 UTF-8 或 GBK，穿梭到其他站点时进行字符集转换。
6. 画面适应终端尺寸：Telnet 与 SSH 模式下均跟随客户端窗口，文章按能够容纳的最大预生成宽度显示，列表与编辑器在尺寸变化后重新加载，变化还会转发给远端站点。
7. 站点穿梭（BBSNET）：以 Telnet 或 SSH 连接其他站点，并按站点设置接入规则。
8. 敏感词过滤、可配置的选单，并可在终端内编辑与预览站内文本（欢迎语、操作说明、用户协议）。
9. 内置小游戏。
10. 支持 systemd 服务、logrotate 配置片段与 Docker 部署。
11. 面向浏览器的 WebSocket 终端（`bbs_ws_port`，未配置时不开放），经站点的 `/wss` 路径接入；页面随 leafok_bbs 的 `term/` 目录提供。

## phpBB 后端（POC）

LBBS 也可以直接基于现有 phpBB 3.3.x 论坛提供服务，无需迁移数据：phpBB 数据库仍是唯一数据源，独立的 `lbbs-connector-phpbb` 扩展与常驻 CLI worker 通过 `backend phpbb` 配置向 LBBS 提供数据。安装与配置见 [INSTALL.zh_CN.md](INSTALL.zh_CN.md) 第 8.1 节。

### 行为与限制

- 用户通过 Telnet 或 SSH 使用 phpBB 帐号登录，可使用 `guest`。终端注册（`new`）与资料修改已禁用，并提示用户前往 phpBB Web 端操作。
- 支持版块/文章浏览，以及初始快照及基于变更日志的增量更新（包括首帖重新定根、拆分/合并与主题移动），并通过 phpBB API 按 phpBB 用户权限及终端客户端 IP 进行发帖、回复、修改和删除。
- 文章附件元数据（数量、文件名、大小、phpBB 附件 id）会在快照与变更日志更新时同步到 LBBS 文章元数据和缓存。附件下载链接由当前后台生成：LBBS 后台使用其 `/bbs/dl_file.php?aid=<file_aid>` 地址，phpBB 后台使用 worker 返回的论坛地址加上 `/download/file.php?id=<attach_id>`。
- 在线状态写入 phpBB 的会话表与用户最后活动时间。
- 已读状态通过 phpBB 的 `topics_track` 与 `forums_track` 表持久化：会话加载时把 `post_time <= topics_track.mark_time` 的文章视为已读；增量保存浏览记录时，按所浏览 AID 对应的主题和版块单调更新 `mark_time`（同版块的变化先合并再写入）。
- 主题收藏通过 phpBB 的 `bookmarks` 表持久化：会话加载时把已收藏主题映射为当前根文章 AID（`topic_first_post_id`），收藏增量变更按当前用户添加或删除书签记录。版块收藏在 phpBB 模式下仍然不可用。主题重新定根时不会主动改写已有书签；加载时会解析为当前根文章，旧的根文章 AID 留给用户自行处理。
- 其它在 phpBB 模式下不可用的 LBBS 原生功能会提示“该功能在当前后台模式下不可用”：站内信件、用户列表、用户搜索、好友、资料修改、精华区和十大热门话题。生成的菜单会标记对应的顶层入口。
- phpBB 的帖子文本/BBCode 会转换后显示在 LBBS 中；写入内容按输入原样提交给 phpBB，LBBS 不做 LML 到 BBCode 的转换。
- 默认情况下每个 loader 或会话进程按需启动自己的常驻 worker，并在父进程退出时结束。配置 `phpbb_daemon` 后可使用可选的 `phpbbd` 守护进程，由它管理一组常驻 PHP worker（`phpbb_worker_count`，默认 `4`）并通过 Unix socket 按 FIFO 顺序分发请求；由于 phpBB 不是线程安全的，PHP worker 仍为独立进程。
- 扩展会向 `phpbb_lbbs_change_log` 追加记录。扩展还注册了 phpBB 定时任务 `cron.task.lbbs.prune_change_log`，最多每小时运行一次，删除 `change_time` 早于 `lbbs_change_log_retention` 秒（默认 `86400`）的记录。流量较少的站点应定期运行 `php bin/phpbbcli.php cron:run`（或 `cron.php`）以触发清理；保留时间必须大于运行中的 bbsd 未能成功轮询变更的最长持续时间。
- 在 phpBB 中批量导入或大量修改数据后，执行 `ANALYZE TABLE <prefix>posts, <prefix>topics, <prefix>users, <prefix>forums;`，以保证 MySQL 对 loader 初始快照查询有最新统计信息。

## 系统需求

1. GNU C 编译器 (版本 13.3 或更高)
2. autoconf (版本 2.69 或更高) 与 automake (版本 1.16 或更高)
3. PHP (版本 8.4 或更高)
4. MySQL数据库 (版本 8.4 或更高)
5. libssh 与 PCRE2 的开发文件，以及 MySQL 或 MariaDB 客户端库
6. systemd 开发文件 (可选，用于服务就绪通知)

## 安装说明

Web 版本与终端版本共用同一套数据库结构，请先完成 Web 端的配置。编译与安装：

```bash
autoreconf --install --force
./configure --prefix=/usr/local/lbbs
make
sudo make install
```

同一份源码也可以直接用容器构建并启动：`docker compose up --build -d`。配置文件、SSH 主机密钥、systemd 与 logrotate 的安装，以及遗留共享内存的清理，都在 [INSTALL.zh_CN.md](INSTALL.zh_CN.md) 中说明。

## 文档

- 安装指南：[INSTALL.md](INSTALL.md)、[INSTALL.zh_CN.md](INSTALL.zh_CN.md)
- 教程视频，涵盖安装过程与技术设计：[Tutorial.md](Tutorial.md)、[Tutorial.zh_CN.md](Tutorial.zh_CN.md)
- 版本历史：[ChangeLog.md](ChangeLog.md)、[ChangeLog.zh_CN.md](ChangeLog.zh_CN.md)

## 版权信息

版权所有 (C) 2004-2005, 2025-2026  Ling YE <leaflet@leafok.com>

## 授权许可

本程序是自由软件; 你可以根据自由软件基金会发布的[GNU通用公共许可证](LICENSE)的条款重新发布和/或修改本程序，无论是许可证的第3版还是（根据你的选择）任何后续版本。
