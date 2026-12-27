# 安装说明

英文版本的安装说明位于 [INSTALL.md](INSTALL.md)。

要在 Linux（例如：Debian 13）上安装 LBBS，请按照以下步骤操作：

## 0. 准备工作

按照 [leafok_bbs](https://github.com/leafok/leafok_bbs) 中的 README.md 说明，初始化 Web 和 Telnet 版本共享的数据库结构。

强烈建议先完成 Web 版本的配置步骤，并确保这些功能正常工作。终端注册还依赖第 6.1 节所述的 leafok_bbs 邮件队列发送进程。

如果要连接现有 phpBB 论坛而不是 leafok_bbs，可跳过 leafok_bbs 数据库初始化与邮件队列步骤，在完成通用的编译与安装步骤后按第 8.1 节配置。

## 1. 通用要求

- gcc >= 13.3
- autoconf >= 2.69
- automake >= 1.16
- php >= 8.4
- mysql >= 8.4

### 发行版特定软件包

**Debian / Ubuntu：**
```bash
sudo apt-get install -y gcc make autoconf automake libtool pkg-config libpcre2-dev libssh-dev libsystemd-dev libmysqlclient-dev systemd-dev
```

**MSYS2（MSYS 环境 + UCRT64 MariaDB 客户端库）：**
```bash
pacman -S --needed base-devel gcc autotools msys2-runtime-devel libssh libssh-devel pcre2-devel libiconv libiconv-devel mingw-w64-ucrt-x86_64-libmariadbclient
```

## 2. 提取源代码文件

从 tarball 或 GitHub 导出源代码文件。

运行以下命令来设置 autoconf/automake 环境：
```bash
autoreconf --install --force
```

## 3. 编译源代码

```bash
export LBBS_HOME_DIR=/usr/local/lbbs
```

**对于 Linux：**
```bash
./configure --prefix=$LBBS_HOME_DIR
```

**对于 MSYS2（MSYS 环境 + UCRT64 MariaDB 客户端库）：**
请在 MSYS2 的 MSYS shell 中执行；UCRT64 shell 使用的 MinGW gcc 没有 `poll.h`。
```bash
export PATH="$PATH:/ucrt64/bin"
./configure --prefix=$LBBS_HOME_DIR --disable-shared PKG_CONFIG_PATH=/usr/lib/pkgconfig/:/ucrt64/lib/pkgconfig/ ICONV_CFLAGS="-I/usr/include" ICONV_LIBS="-liconv" LDFLAGS="-L/usr/lib"
```

```bash
make
```

## 4. 创建用户和组

```bash
sudo useradd bbs
```

## 5. 安装二进制和数据文件

```bash
sudo make install
chown -R bbs:bbs $LBBS_HOME_DIR
```

## 6. 修改配置文件

默认配置文件保存为 `*.default`。首先复制并重命名它们：

```bash
cd $LBBS_HOME_DIR
cp conf/bbsd.conf.default conf/bbsd.conf
cp conf/bbsnet.conf.default conf/bbsnet.conf
cp conf/badwords.conf.default conf/badwords.conf
cp conf/deny_reg.conf.default conf/deny_reg.conf
cp utils/conf/db_conn.conf.php.default utils/conf/db_conn.conf.php
```

然后编辑每个文件以匹配您的环境：

### bbsd.conf
需要调整的关键设置：
- `backend`: 后端实现，`leafok`（默认；也接受别名 `mysql`）或 `phpbb`
- `db_host`, `db_username`, `db_password`, `db_database`: `leafok` 后端的 MySQL 连接详情；`backend phpbb` 从 phpBB 的 `config.php` 读取数据库设置
- `phpbb_worker`, `phpbb_root`: phpBB 后端路径（见第 8.1 节）
- `phpbb_daemon`, `phpbb_worker_count`: 可选的共享 phpBB worker 守护进程 socket 与进程池大小，`1`-`64`（默认 `4`）；`phpbb_daemon` 留空时保持每进程直连 worker
- `phpbb_batch_limit`: 每次 phpBB 快照/变更请求读取的记录数，`1`-`1000`（默认 `1000`）
- `section_list_load_interval`: loader 轮询间隔（秒），`1`-`3600`（默认 `1`）
- `bbs_server`, `bbs_port`, `bbs_ssh_port`: 网络设置
- `bbs_ws_port`: 浏览器终端的 WebSocket 监听端口；`0` 表示不开放
- `bbs_name`: 您的 BBS 名称
- `bbs_max_client`: 最大并发连接数（根据服务器容量调整）

### db_conn.conf.php
供第 8 节的 leafok_bbs 工具脚本使用；`bbsd` 不读取此文件。设置：
- `$DB_hostname`, `$DB_username`, `$DB_password`, `$DB_database`

`backend phpbb` 不需要此文件。

### bbsnet.conf & badwords.conf
根据您的 BBS 策略进行审查和自定义。

`bbsnet.conf` 每行描述一个站点：`单位 站名 位置 端口 SSH 编码`。其中 `SSH` 列决定连接方式：

- `N`：以 Telnet 连接
- `Y`：以 SSH 连接，以 Telnet 或 SSH 方式登陆本站均可使用
- `S`：以 SSH 连接，且仅当以 SSH 方式登陆本站时可用（仅识别大写 S）

## 6.1 leafok_bbs 邮件队列发送进程（终端注册所需）

以 Web 服务用户定时运行 leafok_bbs 的 `manage/send_mail_queue.php`，例如添加 cron：

```cron
* * * * * www-data /usr/bin/php /path/to/leafok_bbs/manage/send_mail_queue.php >/dev/null 2>&1
```

此步骤仅在使用默认 `leafok` 后端时需要。使用 `backend phpbb` 时，帐号在 phpBB Web 端注册，终端注册已禁用。

## 7. 复制 MySQL CA 证书

将 MySQL 服务器的 CA 证书文件复制到 `$LBBS_HOME_DIR/conf/ca_cert.pem`。

仅当 LBBS 直接连接 leafok_bbs MySQL 数据库时需要。使用 `backend phpbb` 时，数据库连接由 PHP 按 phpBB 的 `config.php` 建立。

## 7.1 （可选）浏览器终端（WebSocket）

在配置中设置 `bbs_ws_port`（例如 `2345`）并重启 bbsd。客户端发送二进制帧和一条文本控制消息
（`resize:<列>x<行>`）；页面位于 leafok_bbs 的 `/term/` 目录。TLS 在 Web 服务器上终止，并把
`/wss` 转发到该监听端口，监听本身不要暴露到公网：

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

Apache 2.4.47 及以上：

```apache
LoadModule proxy_wstunnel_module modules/mod_proxy_wstunnel.so
LoadModule headers_module modules/mod_headers.so
ProxyPass "/wss" "ws://127.0.0.1:2345/" upgrade=websocket
RequestHeader set X-Real-IP "%{REMOTE_ADDR}s"
ProxyTimeout 3600
```

两行 `LoadModule` 适用于需要手工加载模块的平台（RHEL/CentOS、源码编译等）。
Debian/Ubuntu 用 `a2enmod proxy proxy_wstunnel headers` 启用同样的模块，
配置文件里只写 `ProxyPass`、`RequestHeader` 和 `ProxyTimeout` 三行即可。

连接来自回环地址时，会话从 `X-Real-IP`（或 `X-Forwarded-For` 的最后一段）取访客地址，
因此日志、`visit_log`、文章 IP 与登录失败统计记录的是访客；代理需按上面的方式设置该头。
每 IP 连接上限仍在握手之前按代理地址统计，所以每 IP 限流请在代理侧完成（如 nginx 的
`limit_conn`），并保证该端口不直接暴露；Apache 前面还有 CDN 时，先配置 `mod_remoteip`，
使 `REMOTE_ADDR` 就是访客地址。会话要求终端至少 80x24，此模式下暂不支持站际穿梭（BBSNET）。

## 8. 生成菜单配置文件

使用默认 `leafok` 后端时，运行以下脚本以生成包含版块数据的菜单配置文件：

```bash
sudo -u bbs php $LBBS_HOME_DIR/utils/bin/gen_section_menu.php
sudo -u bbs php $LBBS_HOME_DIR/utils/bin/gen_ex_list.php
sudo -u bbs php $LBBS_HOME_DIR/utils/bin/gen_top.php
```

使用 `backend phpbb` 时，跳过上述三个脚本，按第 8.1 节用 `gen_section_menu_phpbb.php` 生成菜单。

## 8.1 （可选）使用现有 phpBB 论坛作为后端

phpBB 后端 POC 可让 LBBS 直接基于现有 phpBB 3.3.x 论坛提供服务，无需迁移数据，phpBB 数据库仍是唯一数据源。phpBB 扩展和常驻 CLI worker 位于独立的 `lbbs-connector-phpbb` 仓库（GPL-2.0-only）；LBBS 本身仍为 GPL-3.0-or-later，通过 JSON 行协议与 worker 通信。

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

使用不含空格的绝对路径：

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

`phpbb_daemon` 非空时，`bbsd` 与 loader 会连接该 Unix socket，而不是为每个进程单独启动 worker。以 `bbs` 用户运行 `bin/phpbbd`；它管理 `phpbb_worker_count` 个常驻 `lbbs-worker.php` 进程（`1`-`64`，默认 `4`），每个连接按 FIFO 顺序处理一个请求，并以 `0660` 权限创建 socket。socket 所在目录必须存在且对 `bbs` 可写。`phpbb_daemon` 留空则保持默认的每进程直连 worker 模式。

### 生成菜单配置

phpBB 菜单生成器会随其它工具脚本一起安装为 `$LBBS_HOME_DIR/utils/bin/gen_section_menu_phpbb.php`。以 `bbs` 用户运行：

```bash
sudo -u bbs env \
  LBBS_PHPBB_ROOT=/path/to/phpBB3 \
  LBBS_PHPBB_WORKER=/path/to/lbbs-connector-phpbb/bin/lbbs-worker.php \
  php $LBBS_HOME_DIR/utils/bin/gen_section_menu_phpbb.php
```

生成器需要 `mbstring`。未设置 `LBBS_PHPBB_WORKER` 时，它会查找 LBBS 同级目录下的 `../lbbs-connector-phpbb/bin/lbbs-worker.php`。它会按 phpBB 分类和版块重建主选单与版块列表（`sname` 为 `f<forum_id>`），保留与后端无关的静态菜单，并将 phpBB 模式下不可用的顶层入口标记为 `@UNAVAILABLE`。新增、重命名、删除 phpBB 版块或调整权限后需重新运行。

phpBB 模式的行为与限制见 [README.zh_CN.md](README.zh_CN.md#phpbb-后端poc)。

之后继续第 9、10 节创建 SSH 密钥并启动 `bbsd`。

## 9. 创建 SSH2 证书

为 SSH 服务器组件生成 SSH 主机密钥。`-N ""` 标志为密钥设置空密码（自动化服务启动所需）。

```bash
ssh-keygen -t rsa -C "您的服务器名称" -N "" -f $LBBS_HOME_DIR/conf/ssh_host_rsa_key
ssh-keygen -t ed25519 -C "您的服务器名称" -N "" -f $LBBS_HOME_DIR/conf/ssh_host_ed25519_key
ssh-keygen -t ecdsa -C "您的服务器名称" -N "" -f $LBBS_HOME_DIR/conf/ssh_host_ecdsa_key
```

## 10. 启动

```bash
sudo -u bbs $LBBS_HOME_DIR/bin/bbsd -f --display-log --display-error-log
```

日志将输出到控制台，便于排查问题。

## 11. （可选）设置 systemd

`make install` 会将完成变量替换后的 `lbbs.service` 安装到 configure 阶段探测到的 systemd unit 目录。pkg-config 从 `systemd.pc` 读取该路径；未安装时 configure 会输出提示并回退到 `${sysconfdir}/systemd/system`。可通过 `--with-systemdsystemunitdir=DIR` 覆盖目标路径，或使用 `--disable-systemd` 跳过安装。

在启用服务前请检查 unit 文件内容，随后重新加载守护进程配置并启动服务：
```bash
sudo systemctl daemon-reload
sudo systemctl enable --now lbbs.service
```

### NNTP 转信桥（innbbsd）

同一次 `make install` 还会安装 `lbbs-innbbsd.service` 与 `bin/innbbsd`。转信桥默认关闭：只有在 `conf/bbsd.conf` 里配置了 `innd_port`（被动监听，默认 7777）或 `news_server`（上游转信）时才会启动，两者都为空会被前置检查拒绝。先按“主修”段执行 `leafok_bbs/TODO/sql/2026-12-13_innd_tables.sql`，然后：

```bash
sudo systemctl enable --now lbbs-innbbsd.service
/usr/local/lbbs/bin/innbbsd --check    # 配置 + 数据库前置检查，退出码即结果
journalctl -u lbbs-innbbsd -f
```

`SIGHUP` 重载 `conf/bbsd.conf`；`innd_access` 与 `innd_conf` 都是按需现查，改授权或改组无需重启。修改 `innd_port` 或 `bbs_address` 需要重启。unit 使用 `Type=simple`，因为进程不发送 `sd_notify()`。

### phpBB worker 守护进程（phpbbd）

当 `backend phpbb` 且 `phpbb_daemon` 非空时，`make install` 还会安装 `lbbs-phpbbd.service` 与 `bin/phpbbd`。其前置检查要求 `phpbb_daemon`、`phpbb_worker`、`phpbb_root` 与 `phpbb_root/config.php` 可读且进程池大小合法，否则拒绝启动。可与 `bbsd` 一并启动：

```bash
sudo systemctl enable --now lbbs-phpbbd.service
journalctl -u lbbs-phpbbd -f
```

守护进程写入 `log/phpbbd.log` 与 `log/phpbbd_error.log`，由现有的 logrotate 配置片段覆盖。`SIGHUP` 会重新打开日志文件；修改配置需要重启。若 `phpbb_daemon` 留空，`bbsd` 保持每进程直连 worker 模式，无需运行 `phpbbd`。

## 12. （可选）设置 logrotate

`make install` 会将完成变量替换后的 `lbbs.logrotate` 安装为 `/etc/logrotate.d/lbbs`。如果 logrotate 使用其它路径，可通过 `--with-logrotatedir=DIR` 覆盖。

检查 drop-in 文件后重启 logrotate：
```bash
sudo systemctl restart logrotate.service
```

## 13. Docker 安装（替代方法）

对于容器化部署，LBBS 提供 Docker 支持。

### 从源代码构建
要从源代码构建 Docker 镜像：
```bash
docker compose up --build -d
```

### 使用预构建镜像
要使用 Docker Hub 中的预构建镜像：
```bash
docker compose pull
docker compose up -d
```

### Docker 配置
使用 Docker 时，您仍然需要适当配置 LBBS：

1. **配置文件**：按照步骤 6 中的说明创建和自定义配置文件。
2. **数据库连接**：确保 `db_conn.conf.php` 指向您的 MySQL 服务器（容器应能访问该服务器）。
3. **端口映射**：默认情况下，Docker Compose 映射：
   - SSH 端口：2322 → 2322（容器）
   - Telnet 端口：2323 → 2323（容器）
   
   如果需要，请在 `docker-compose.yml` 中调整这些设置。
4. **持久化数据**：`data/` 和 `conf/` 目录作为卷挂载以实现持久化。

### Docker Compose 管理
- 启动：`docker compose up -d`
- 停止：`docker compose down`
- 查看日志：`docker compose logs -f`
- 重启：`docker compose restart`

有关更多详细信息，请参阅 `docker-compose.yml` 文件和 Docker 文档。
