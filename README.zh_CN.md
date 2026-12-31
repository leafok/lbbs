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

LBBS 也可以直接基于现有 phpBB 3.3.x 论坛提供服务，无需迁移数据。安装与配置、行为、限制与端到端测试见 [PHPBB.zh_CN.md](PHPBB.zh_CN.md)。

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
- phpBB 后端（POC）：[PHPBB.md](PHPBB.md)、[PHPBB.zh_CN.md](PHPBB.zh_CN.md)
- 教程视频，涵盖安装过程与技术设计：[Tutorial.md](Tutorial.md)、[Tutorial.zh_CN.md](Tutorial.zh_CN.md)
- 版本历史：[ChangeLog.md](ChangeLog.md)、[ChangeLog.zh_CN.md](ChangeLog.zh_CN.md)

## 版权信息

版权所有 (C) 2004-2005, 2025-2027  Ling YE <leaflet@leafok.com>

## 授权许可

本程序是自由软件; 你可以根据自由软件基金会发布的[GNU通用公共许可证](LICENSE)的条款重新发布和/或修改本程序，无论是许可证的第3版还是（根据你的选择）任何后续版本。
