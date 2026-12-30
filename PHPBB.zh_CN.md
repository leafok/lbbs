# LBBS phpBB 后端（POC）

英文版本的 phpBB 后端说明位于 [PHPBB.md](PHPBB.md)。

LBBS 也可以直接基于现有 phpBB 3.3.x 论坛提供服务，无需迁移数据：phpBB 数据库仍是唯一数据源，独立的 `lbbs-connector-phpbb` 扩展与常驻 CLI worker 通过 `backend phpbb` 配置向 LBBS 提供数据。通用编译与安装步骤见 [INSTALL.zh_CN.md](INSTALL.zh_CN.md)，以下为 phpBB 专用安装配置步骤。

## 安装与配置

phpBB 扩展和常驻 CLI worker 位于独立的 `lbbs-connector-phpbb` 仓库（GPL-2.0-only）；LBBS 本身仍为 GPL-3.0-or-later，通过 JSON 行协议与 worker 通信。

要求：

- 已安装并可正常运行的 phpBB 3.3.x；
- PHP CLI 具备 phpBB 所需扩展，菜单生成器还需要 `mbstring`；
- 运行 `bbsd` 的 Unix 用户必须能够读取 worker 与 phpBB 文件（包括 `config.php`）并连接 phpBB 数据库；
- `bbsd` 进程的 `PATH` 中可以找到 `php`。

### 安装 connector 扩展

将 `lbbs-connector-phpbb` 检出目录或发布包放到 `/path/to/lbbs-connector-phpbb`，然后在 phpBB 中启用扩展：

```bash
mkdir -p /path/to/phpBB3/ext/lbbs
ln -s /path/to/lbbs-connector-phpbb/ext/lbbs/connector /path/to/phpBB3/ext/lbbs/connector
cd /path/to/phpBB3
php bin/phpbbcli.php extension:enable lbbs/connector
php bin/phpbbcli.php cache:purge
```

如果无法使用符号链接，可将 `ext/lbbs/connector` 复制到 `/path/to/phpBB3/ext/lbbs/connector`。启用扩展会创建 `phpbb_lbbs_change_log` 表，并注册钩子记录供 LBBS 同步的帖子与主题变更。

### 配置 bbsd.conf

先按 [INSTALL.zh_CN.md](INSTALL.zh_CN.md) 第 6 节复制默认配置文件，然后设置 phpBB 相关配置项。使用不含空格的绝对路径：

```
backend phpbb
phpbb_worker /path/to/lbbs-connector-phpbb/bin/lbbs-worker.php
phpbb_root /path/to/phpBB3
# 可选：共享 worker 守护进程；留空则保持每进程直连 worker
phpbb_daemon /path/to/lbbs/var/phpbbd.sock
phpbb_worker_count 4
phpbb_batch_limit 1000
section_list_load_interval 1
```

`phpbb_root` 会以 `LBBS_PHPBB_ROOT` 环境变量传给 worker。`phpbb_batch_limit` 设置 loader 每次 worker 调用读取的快照或变更日志记录数（`1`-`1000`，默认 `1000`）。`section_list_load_interval` 设置 loader 轮询间隔（秒，`1`-`3600`，默认 `1`）。

`phpbb_daemon` 非空时，`bbsd` 与 loader 会连接该 Unix socket，而不是为每个进程单独启动 worker。以 `bbs` 用户运行 `bin/phpbbd`；它管理 `phpbb_worker_count` 个常驻 `lbbs-worker.php` 进程（`1`-`64`，默认 `4`），每个连接按 FIFO 顺序处理一个请求，并以 `0660` 权限创建 socket。socket 所在目录必须存在且对 `bbs` 可写：守护进程只会创建自己的数据目录（`--data-dir`，默认 `var`），且创建发生在 bind 之前，因此迁移到新目录的实例应成对配置 `--data-dir DIR` 与 `phpbb_daemon DIR/phpbbd.sock`；数据目录之外的 socket 路径不会被代为创建。`phpbb_daemon` 留空则保持默认的每进程直连 worker 模式。

### 生成菜单配置

phpBB 菜单生成器会随其它工具脚本一起安装为 `$LBBS_HOME_DIR/utils/bin/gen_section_menu_phpbb.php`。以 `bbs` 用户运行：

```bash
sudo -u bbs env \
  LBBS_PHPBB_ROOT=/path/to/phpBB3 \
  LBBS_PHPBB_WORKER=/path/to/lbbs-connector-phpbb/bin/lbbs-worker.php \
  php $LBBS_HOME_DIR/utils/bin/gen_section_menu_phpbb.php
```

生成器需要 `mbstring`。未设置 `LBBS_PHPBB_WORKER` 时，它会查找 LBBS 同级目录下的 `../lbbs-connector-phpbb/bin/lbbs-worker.php`。它会按 phpBB 分类和版块重建主选单与版块列表（`sname` 为 phpBB 版块名，按 20 字节截断，空名回退为 `f<forum_id>`），保留与后端无关的静态菜单，并将 phpBB 模式下不可用的顶层入口标记为 `@UNAVAILABLE`。新增、重命名、删除 phpBB 版块或调整权限后需重新运行。

phpBB 模式下 TOP10 不可用，但 `bbsd` 启动时仍会加载 `var/bbs_top_menu.conf` 和 `var/bbs_top.txt`。生成器会在生成的菜单同目录（默认 `$LBBS_HOME_DIR/var/`）写入格式合法的空 TOP10 占位文件。

### phpBB worker 守护进程（phpbbd）

当 `backend phpbb` 且 `phpbb_daemon` 非空时，`make install` 还会安装 `lbbs-phpbbd.service` 与 `bin/phpbbd`。其前置检查要求 `phpbb_daemon`、`phpbb_worker`、`phpbb_root` 与 `phpbb_root/config.php` 可读且进程池大小合法，否则拒绝启动。可与 `bbsd` 一并启动：

```bash
sudo systemctl enable --now lbbs-phpbbd.service
journalctl -u lbbs-phpbbd -f
```

守护进程将 `phpbbd.log` 与 `phpbbd_error.log` 写入其日志目录（`--log-dir`，默认 `log`），由现有的 logrotate 配置片段覆盖。`SIGHUP` 会重新打开日志文件；修改配置需要重启。若 `phpbb_daemon` 留空，`bbsd` 保持每进程直连 worker 模式，无需运行 `phpbbd`。

完成上述 phpBB 专用步骤后，继续按 [INSTALL.zh_CN.md](INSTALL.zh_CN.md) 第 9、10 节创建 SSH 密钥并启动 `bbsd`。

## 行为与限制

- 用户通过 Telnet 或 SSH 使用 phpBB 帐号登录，可使用 `guest`。终端注册（`new`）与资料修改已禁用，并提示用户前往 phpBB Web 端操作。具有任意 phpBB ACP（`a_*`）权限的用户（包括创始人）会获得 LBBS 系统管理员权限并可进入管理维护区；其它用户仅获得版块级权限。
- 支持版块/文章浏览，以及初始快照及基于变更日志的增量更新（包括首帖重新定根、拆分/合并与主题移动），并通过 phpBB API 按 phpBB 用户权限及终端客户端 IP 进行发帖、回复、修改和删除。
- 文章附件元数据（数量、文件名、大小、phpBB 附件 id）会在快照与变更日志更新时同步到 LBBS 文章元数据和缓存。附件下载链接由当前后台生成：LBBS 后台使用其 `/bbs/dl_file.php?aid=<file_aid>` 地址，phpBB 后台使用 worker 返回的论坛地址加上 `/download/file.php?id=<attach_id>`。
- 在线状态写入 phpBB 的会话表与用户最后活动时间。
- 注册用户与在线用户列表在会话加载时从 phpBB 读取，并由 loader 刷新；用户搜索基于该列表完成。
- 已读状态通过 phpBB 的 `topics_track` 与 `forums_track` 表持久化：会话加载时把 `post_time <= topics_track.mark_time` 的文章视为已读；增量保存浏览记录时，按所浏览 AID 对应的主题和版块单调更新 `mark_time`（同版块的变化先合并再写入）。
- 主题收藏通过 phpBB 的 `bookmarks` 表持久化：会话加载时把已收藏主题映射为当前根文章 AID（`topic_first_post_id`），收藏增量变更按当前用户添加或删除书签记录。版块收藏在 phpBB 模式下仍然不可用。主题重新定根时不会主动改写已有书签；加载时会解析为当前根文章，旧的根文章 AID 留给用户自行处理。
- 好友通过 phpBB 的 `zebra` 表持久化：会话加载时返回当前用户 `friend = 1` 且状态有效（`USER_NORMAL`/`USER_FOUNDER`）的用户，排除自己与游客。好友增量变更删除匹配的 `friend = 1` 行，并以 `friend = 1, foe = 0` 添加或转换记录；移除好友不会删除 foe 行。
- 其它在 phpBB 模式下不可用的 LBBS 原生功能会提示“该功能在当前后台模式下不可用”：站内信件、资料修改、精华区和十大热门话题。生成的菜单会标记对应的顶层入口。
- phpBB 的帖子文本/BBCode 会转换后显示在 LBBS 中；写入内容按输入原样提交给 phpBB，LBBS 不做 LML 到 BBCode 的转换。
- 默认情况下每个 loader 或会话进程按需启动自己的常驻 worker，并在父进程退出时结束。配置 `phpbb_daemon` 后可使用可选的 `phpbbd` 守护进程，由它管理一组常驻 PHP worker（`phpbb_worker_count`，默认 `4`）并通过 Unix socket 按 FIFO 顺序分发请求；由于 phpBB 不是线程安全的，PHP worker 仍为独立进程。
- 扩展会向 `phpbb_lbbs_change_log` 追加记录。扩展还注册了 phpBB 定时任务 `cron.task.lbbs.prune_change_log`，最多每小时运行一次，删除 `change_time` 早于 `lbbs_change_log_retention` 秒（默认 `86400`）的记录。流量较少的站点应定期运行 `php bin/phpbbcli.php cron:run`（或 `cron.php`）以触发清理；保留时间必须大于运行中的 bbsd 未能成功轮询变更的最长持续时间。
- 在 phpBB 中批量导入或大量修改数据后，执行 `ANALYZE TABLE <prefix>posts, <prefix>topics, <prefix>users, <prefix>forums;`，以保证 MySQL 对 loader 初始快照查询有最新统计信息。

## 端到端测试

phpBB 后端的终端端到端测试由 `tests/test_e2e_phpbb` 提供（通过
`make -C tests test_e2e_phpbb` 构建，也会在 `make check` 中运行）。它参照
`tests/test_e2e_bbsd` 实现，未设置 `LBBS_PHPBB_ROOT`、`LBBS_PHPBB_WORKER`、
`LBBS_PHPBB_TEST_USER` 和 `LBBS_PHPBB_TEST_PASS` 时输出 `SKIP`：

```bash
cd /path/to/lbbs
LBBS_PHPBB_ROOT=/path/to/phpBB3 \
LBBS_PHPBB_WORKER=/path/to/lbbs-connector-phpbb/bin/lbbs-worker.php \
LBBS_PHPBB_TEST_USER=admin \
LBBS_PHPBB_TEST_PASS=admin-password \
./tests/test_e2e_phpbb
```

它会通过 worker 创建临时 phpBB 版块和主题，生成 phpBB 菜单，启动独立的 `bbsd`
沙箱，并通过真实 telnet 会话驱动终端流程（登录重试、管理维护区、线上/已注册用户列表、版块浏览/
标题搜索/阅读文章、添加/查看收藏和退出）；测试会校验 phpBB 会话及收藏行，并在结束后
清理临时数据。`LBBS_PHPBB_TEST_UID`（未设置或为 `0` 时按用户名解析）和
`LBBS_PHPBB_TEST_FORUM`（复制为临时版块的源版块，默认 `2`）为可选变量。测试需要具备
phpBB 数据库扩展和 `mbstring` 的 PHP CLI。
