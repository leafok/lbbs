#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
#
# Real INN -> innbbsd -> BBS and BBS -> innbbsd -> INN regression.
# Requires a running INN, nntpsend/innxmit configured for site "innbbsd",
# a local MySQL/MariaDB database described by conf/bbsd.conf, and a news
# group row in innd_conf/innd_access for TEST_GROUP/TEST_SERVER. It starts
# its own foreground innbbsd in a temporary sandbox and restores the DB
# configuration it temporarily toggles for the active-pull case.

set -euo pipefail

ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
BBS_CONF=${BBS_CONF:-"$ROOT/conf/bbsd.conf"}
INNBBSD_BIN=${INNBBSD_BIN:-"$ROOT/utils/innbbsd/innbbsd"}
TEST_GROUP=${TEST_GROUP:-cn.bbs.admin.test}
TEST_SERVER=${TEST_SERVER:-news.local}
TEST_SID=${TEST_SID:-44}
NNTPSEND=${NNTPSEND:-/usr/lib/news/bin/nntpsend}
INN_HOST=${INN_HOST:-127.0.0.1}
INN_PORT=${INN_PORT:-119}
INND_INTERVAL=${INND_INTERVAL:-5}
WAIT_SECONDS=${WAIT_SECONDS:-45}

[ -r "$BBS_CONF" ] || { echo "missing $BBS_CONF" >&2; exit 1; }
[ -x "$INNBBSD_BIN" ] || { echo "missing $INNBBSD_BIN (run make first)" >&2; exit 1; }
[ -x "$NNTPSEND" ] || { echo "missing $NNTPSEND" >&2; exit 1; }
command -v mysql >/dev/null 2>&1 || { echo "mysql client is required" >&2; exit 1; }
command -v python3 >/dev/null 2>&1 || { echo "python3 is required" >&2; exit 1; }

conf_get() {
	awk -v k="$1" '$1 == k { print $2; exit }' "$BBS_CONF"
}

DB_HOST=$(conf_get db_host)
DB_USER=$(conf_get db_username)
DB_PASS=$(conf_get db_password)
DB_NAME=$(conf_get db_database)
BBS_SERVER=$(conf_get bbs_server)
INND_PORT=$(conf_get innd_port)
TMP=$(mktemp -d "${TMPDIR:-/tmp}/innbbsd-inn-regression-XXXXXX")
TAG="innreg-$(date +%s)-$$"
DAEMON_PID=
CONF_TOUCHED=0
CONF_ID=
ACCESS_ID=
ORIG_PASSIVE=
ORIG_LAST_IN=
ORIG_USE_POST=
CREATED_AIDS=()
IN_MSGID=
IN_AID=
IN2_MSGID=
IN2_AID=
OUT_AID=
OUT_CID=
OUT_MSGID=
ACT_MSGID=
ACT_AID=
PASS_COUNT=0

pass() { PASS_COUNT=$((PASS_COUNT + 1)); echo "[PASS] $*"; }
fail() { echo "[FAIL] $*" >&2; exit 1; }

mysql_q() {
	MYSQL_PWD="$DB_PASS" mysql --default-character-set=utf8mb4 \
		-h "$DB_HOST" -u "$DB_USER" "$DB_NAME" -N -B -e "$1"
}

mysql_exec() {
	mysql_q "$1" >/dev/null
}

cleanup() {
	local rc=$?
	set +e
	if [ -n "$DAEMON_PID" ] && kill -0 "$DAEMON_PID" 2>/dev/null; then
		kill -TERM "$DAEMON_PID" 2>/dev/null
		for _ in $(seq 1 30); do
			kill -0 "$DAEMON_PID" 2>/dev/null || break
			sleep 0.1
		done
		kill -KILL "$DAEMON_PID" 2>/dev/null
		wait "$DAEMON_PID" 2>/dev/null
	fi

	if [ "$CONF_TOUCHED" = 1 ]; then
		mysql_exec "UPDATE innd_conf SET passive_mode=$ORIG_PASSIVE, last_in_art_id=$ORIG_LAST_IN WHERE ID=$CONF_ID"
		mysql_exec "UPDATE innd_access SET use_post=$ORIG_USE_POST WHERE ID=$ACCESS_ID"
	fi

	if [ "${#CREATED_AIDS[@]}" -gt 0 ]; then
		local ids
		ids=$(IFS=,; echo "${CREATED_AIDS[*]}")
		mysql_exec "DELETE FROM bbs_article_op WHERE AID IN ($ids)" 2>/dev/null
		mysql_exec "DELETE FROM innd_log WHERE AID IN ($ids)" 2>/dev/null
		mysql_exec "DELETE FROM bbs_content WHERE AID IN ($ids)" 2>/dev/null
		mysql_exec "DELETE FROM bbs WHERE AID IN ($ids)" 2>/dev/null
	fi

	rm -rf "$TMP"
	return "$rc"
}
trap cleanup EXIT

# Python NNTP helper (post/group/stat/article) keeps protocol handling out of shell quoting.
cat >"$TMP/nntp_cli.py" <<'PY'
import socket, sys, time

host = sys.argv[2]
port = int(sys.argv[3])
cmd = sys.argv[1]

def connect():
    s = socket.create_connection((host, port), timeout=10)
    s.settimeout(10)
    f = s.makefile("rwb")
    def line():
        raw = f.readline()
        if not raw:
            raise RuntimeError("EOF")
        return raw.decode("latin1").rstrip("\r\n")
    greeting = line()
    if not greeting.startswith("200"):
        raise RuntimeError(f"bad greeting: {greeting}")
    return s, f, line

def mode_reader(f, line):
    f.write(b"MODE READER\r\n"); f.flush()
    r = line()
    if not r.startswith("200"):
        raise RuntimeError(f"MODE READER: {r}")

if cmd == "post":
    group, subject, mid, body_file = sys.argv[4:8]
    control = sys.argv[8] if len(sys.argv) > 8 else ""
    with open(body_file, "rb") as bf:
        body = bf.read()
    date = time.strftime("%a, %d %b %Y %H:%M:%S +0800", time.localtime())
    headers = (
        f"From: INN Regression <innreg@example.com>\r\n"
        f"Newsgroups: {group}\r\n"
        f"Subject: {subject}\r\n"
        f"Date: {date}\r\n"
        f"Message-ID: {mid}\r\n"
        f"Path: samsung.wk!innreg\r\n"
        f"Organization: INN Regression\r\n"
    )
    if control:
        headers += f"Control: {control}\r\n"
    s, f, line = connect()
    try:
        mode_reader(f, line)
        f.write(b"POST\r\n"); f.flush()
        r = line()
        if not r.startswith("340"):
            raise RuntimeError(f"POST: {r}")
        f.write(headers.encode("utf-8") + b"\r\n")
        for raw in body.splitlines(True):
            if raw.startswith(b"."):
                f.write(b".")
            f.write(raw)
        if not body.endswith(b"\n"):
            f.write(b"\r\n")
        f.write(b".\r\n"); f.flush()
        r = line()
        if not r.startswith("240"):
            raise RuntimeError(f"POST result: {r}")
        print(r)
    finally:
        f.close(); s.close()
elif cmd in ("group", "high"):
    group = sys.argv[4]
    s, f, line = connect()
    try:
        mode_reader(f, line)
        f.write(f"GROUP {group}\r\n".encode()); f.flush()
        r = line()
        if not r.startswith("211"):
            raise RuntimeError(f"GROUP: {r}")
        if cmd == "high":
            parts = r.split()
            print(parts[3])
        else:
            print(r)
    finally:
        f.close(); s.close()
elif cmd == "stat":
    group, mid = sys.argv[4:6]
    s, f, line = connect()
    try:
        mode_reader(f, line)
        f.write(f"GROUP {group}\r\n".encode()); f.flush()
        line()
        f.write(f"STAT {mid}\r\n".encode()); f.flush()
        print(line())
    finally:
        f.close(); s.close()
elif cmd == "article_contains":
    group, mid, needle = sys.argv[4:7]
    s, f, line = connect()
    try:
        mode_reader(f, line)
        f.write(f"GROUP {group}\r\n".encode()); f.flush()
        line()
        f.write(f"ARTICLE {mid}\r\n".encode()); f.flush()
        r = line()
        if not r.startswith("220"):
            raise RuntimeError(f"ARTICLE: {r}")
        data = bytearray()
        while True:
            raw = f.readline()
            if not raw:
                break
            if raw == b".\r\n":
                break
            if raw.startswith(b".."):
                raw = raw[1:]
            data += raw
        if needle.encode("utf-8") not in bytes(data):
            raise RuntimeError(f"article does not contain {needle!r}")
        print("OK")
    finally:
        f.close(); s.close()
else:
    raise SystemExit(f"unknown command {cmd}")
PY

nntp() {
	python3 "$TMP/nntp_cli.py" "$1" "$INN_HOST" "$INN_PORT" "${@:2}"
}

run_nntpsend() {
	local log="$TMP/nntpsend.log"
	if id -nG 2>/dev/null | tr ' ' '\n' | grep -qx news; then
		"$NNTPSEND" -d >"$log" 2>&1 || true
	elif getent group news 2>/dev/null | grep -qE "(^|[:,])${USER:-$(id -un)}(,|$)"; then
		sg news -c "$NNTPSEND -d" >"$log" 2>&1 || true
	else
		fail "need news group membership to run $NNTPSEND (add ${USER:-$(id -un)} to news)"
	fi
}

wait_for() {
	local desc="$1"
	local timeout="$2"
	shift 2
	for _ in $(seq 1 "$timeout"); do
		if "$@" >/dev/null 2>&1; then
			pass "$desc"
			return 0
		fi
		sleep 1
	done
	if [ -f "$TMP/nntpsend.log" ]; then
		echo "--- nntpsend tail ---" >&2
		tail -n 20 "$TMP/nntpsend.log" >&2 || true
	fi
	echo "--- innbbsd error log ---" >&2
	tail -n 30 "$TMP/log/innbbsd_error.log" >&2 || true
	fail "$desc (timeout ${timeout}s)"
}

check_article_status_absent() {
	local r
	r=$(nntp stat "$TEST_GROUP" "$1" 2>/dev/null || true)
	[[ "$r" != 223* ]]
}

check_out_in_log_sent() {
	[ "$(mysql_q "SELECT COUNT(*) FROM innd_log WHERE msg_id='$1' AND dir='O' AND code=240")" = "1" ]
}

check_no_cancel_for_aid() {
	[ "$(mysql_q "SELECT COUNT(*) FROM innd_log WHERE AID=$1 AND dir='O' AND msg_id LIKE '<cancel.%'")" = "0" ]
}

check_inbound_row() {
	[ "$(mysql_q "SELECT COUNT(*) FROM bbs WHERE AID=$1 AND SID=$TEST_SID AND transship=1 AND visible=1 AND m_del=0")" = "1" ]
}

check_inbound_cancelled() {
	[ "$(mysql_q "SELECT COUNT(*) FROM bbs WHERE AID=$1 AND visible=0 AND m_del=0")" = "1" ] &&
	[ "$(mysql_q "SELECT COUNT(*) FROM bbs_article_op WHERE AID=$1 AND type='D'")" -ge 1 ]
}

check_active_in_log() {
	[ "$(mysql_q "SELECT COUNT(*) FROM innd_log WHERE msg_id='$1' AND dir='I'")" = "1" ]
}

check_innd_conf_has_group() {
	[ "$(mysql_q "SELECT COUNT(*) FROM innd_conf WHERE newsgroup='$TEST_GROUP' AND server='$TEST_SERVER'")" = "1" ]
}

check_nntp_ready() {
	nntp group "$TEST_GROUP" >/dev/null
}

check_port_free() {
	python3 - "$INND_PORT" <<'PY'
import socket, sys
s = socket.socket()
try:
    s.settimeout(1)
    s.connect(("127.0.0.1", int(sys.argv[1])))
except OSError:
    sys.exit(0)
finally:
    s.close()
sys.exit(1)
PY
}

echo "== innbbsd real INN regression: group=$TEST_GROUP sid=$TEST_SID server=$TEST_SERVER tag=$TAG =="
wait_for "INN service answers NNTP" 10 check_nntp_ready
check_innd_conf_has_group || fail "innd_conf has no unique row for $TEST_GROUP/$TEST_SERVER"
CONF_ID=$(mysql_q "SELECT ID FROM innd_conf WHERE newsgroup='$TEST_GROUP' AND server='$TEST_SERVER' LIMIT 1")
ACCESS_ID=$(mysql_q "SELECT ID FROM innd_access WHERE server='$TEST_SERVER' LIMIT 1")
[ -n "$ACCESS_ID" ] || fail "innd_access has no row for server $TEST_SERVER"
ORIG_PASSIVE=$(mysql_q "SELECT passive_mode FROM innd_conf WHERE ID=$CONF_ID")
ORIG_LAST_IN=$(mysql_q "SELECT last_in_art_id FROM innd_conf WHERE ID=$CONF_ID")
ORIG_USE_POST=$(mysql_q "SELECT use_post FROM innd_access WHERE ID=$ACCESS_ID")

check_port_free || fail "port $INND_PORT already has a listener; stop the running innbbsd first"

# Build a sandbox config so the daemon uses its own logs and a short tick interval.
mkdir -p "$TMP/utils/innbbsd" "$TMP/conf" "$TMP/log" "$TMP/var"
ln -s "$INNBBSD_BIN" "$TMP/utils/innbbsd/innbbsd"
awk -v interval="$INND_INTERVAL" '
	$1 == "innd_interval" { print "innd_interval " interval; next }
	{ print }
' "$BBS_CONF" >"$TMP/conf/bbsd.conf"

"$TMP/utils/innbbsd/innbbsd" -f >"$TMP/stdout.log" 2>&1 &
DAEMON_PID=$!
wait_for "innbbsd reaches ready state" 20 sh -c "grep -q 'innbbsd ready:' '$TMP/log/innbbsd.log'"

wait_for "innbbsd listens on $INND_PORT" 10 \
	python3 -c "import socket; s=socket.create_connection(('127.0.0.1',$INND_PORT),1); s.close()"

# 1. INN -> innbbsd via nntpsend, including ANSI/LML-preserving storage.
IN_MSGID="<$TAG.in1@lbbs-reg>"
cat >"$TMP/in_body.txt" <<EOF
INN regression inbound body $TAG
ANSI $(printf '\033')[1;31mred$(printf '\033')[0m text
EOF
nntp post "$TEST_GROUP" "INN regression inbound $TAG" "$IN_MSGID" "$TMP/in_body.txt" >/dev/null
sleep 1
run_nntpsend
check_inbound_msg() {
	IN_AID=$(mysql_q "SELECT l.AID FROM innd_log l INNER JOIN bbs b ON b.AID=l.AID WHERE l.msg_id='$IN_MSGID' AND l.dir='I' LIMIT 1")
	[ -n "$IN_AID" ]
}
wait_for "INN -> nntpsend -> innbbsd stored article" "$WAIT_SECONDS" check_inbound_msg
CREATED_AIDS+=("$IN_AID")
check_inbound_row "$IN_AID" || fail "inbound BBS row fields"
[ "$(mysql_q "SELECT LOCATE('[nolml]', c.content)>0 AND INSTR(c.content, CHAR(27))>0 FROM bbs_content c JOIN bbs b ON b.CID=c.CID WHERE b.AID=$IN_AID")" = "1" ] ||
	fail "inbound content did not preserve [nolml]/ANSI"
pass "inbound content keeps [nolml] header and ANSI escape"

# 2. BBS -> innbbsd -> INN via outbound IHAVE.
OUT_INFO=$(MYSQL_PWD="$DB_PASS" mysql --default-character-set=utf8mb4 -h "$DB_HOST" -u "$DB_USER" "$DB_NAME" -N -B -e "
INSERT INTO bbs_content (AID, content) VALUES (0, 'INN regression outbound body $TAG');
SET @cid=LAST_INSERT_ID();
INSERT INTO bbs (SID,TID,UID,username,nickname,title,CID,transship,sub_dt,sub_ip,visible,reply_note)
VALUES ($TEST_SID,0,1,'innreg','INN Reg','INN regression outbound $TAG',@cid,0,NOW(),'127.0.0.1',1,1);
SET @aid=LAST_INSERT_ID();
UPDATE bbs_content SET AID=@aid WHERE CID=@cid;
INSERT INTO bbs_article_op (AID,UID,type,op_dt,op_ip) VALUES (@aid,1,'A',NOW(),'127.0.0.1');
SELECT @aid,@cid;")
OUT_AID=${OUT_INFO%%	*}
OUT_CID=${OUT_INFO##*	}
[ -n "$OUT_AID" ] && [ -n "$OUT_CID" ] || fail "seed outbound article"
CREATED_AIDS+=("$OUT_AID")
OUT_MSGID="<$OUT_AID.$OUT_CID@$BBS_SERVER>"
check_out_in_log_sent "$OUT_MSGID" >/dev/null 2>&1 || true
wait_for "BBS -> innbbsd -> INN outbound article" "$WAIT_SECONDS" check_out_in_log_sent "$OUT_MSGID"
check_inn_outbound() {
	nntp stat "$TEST_GROUP" "$OUT_MSGID" | grep -q '^223'
}
wait_for "INN accepts outbound article (STAT 223)" "$WAIT_SECONDS" check_inn_outbound
nntp article_contains "$TEST_GROUP" "$OUT_MSGID" "INN regression outbound body $TAG" >/dev/null
pass "outbound article arrives in INN with body"

# 3. Upstream cancel over INN -> nntpsend must hide as user deletion (m_del=0, op D).
cancel_mid="<$TAG.cancelin@lbbs-reg>"
printf 'cancel %s\n' "$IN_MSGID" >"$TMP/cancel_body.txt"
nntp post "$TEST_GROUP" "cmsg cancel $IN_MSGID" "$cancel_mid" "$TMP/cancel_body.txt" "cancel $IN_MSGID" >/dev/null
sleep 1
run_nntpsend
wait_for "upstream cancel hides inbound article as user deletion" "$WAIT_SECONDS" check_inbound_cancelled "$IN_AID"

# 4. Second inbound article; local deletion must not send an upstream cancel.
IN2_MSGID="<$TAG.in2@lbbs-reg>"
printf 'INN regression second inbound %s\n' "$TAG" >"$TMP/in2_body.txt"
nntp post "$TEST_GROUP" "INN regression inbound2 $TAG" "$IN2_MSGID" "$TMP/in2_body.txt" >/dev/null
sleep 1
run_nntpsend
check_inbound_msg2() {
	IN2_AID=$(mysql_q "SELECT l.AID FROM innd_log l INNER JOIN bbs b ON b.AID=l.AID WHERE l.msg_id='$IN2_MSGID' AND l.dir='I' LIMIT 1")
	[ -n "$IN2_AID" ]
}
wait_for "second inbound article stored" "$WAIT_SECONDS" check_inbound_msg2
CREATED_AIDS+=("$IN2_AID")
mysql_exec "UPDATE bbs SET visible=0, m_del=0 WHERE AID=$IN2_AID"
mysql_exec "INSERT INTO bbs_article_op (AID,UID,type,op_dt,op_ip) VALUES ($IN2_AID,1,'D',NOW(),'127.0.0.1')"
sleep $((INND_INTERVAL + 1))
wait_for "local deletion of inbound article sends no upstream cancel" 5 check_no_cancel_for_aid "$IN2_AID"
check_in2_still_in_inn() {
	nntp stat "$TEST_GROUP" "$IN2_MSGID" | grep -q '^223'
}
wait_for "INN still has locally-deleted inbound article" 5 check_in2_still_in_inn

# 5. BBS deletion of an outbound article sends cancel to INN.
mysql_exec "UPDATE bbs SET visible=0, m_del=0 WHERE AID=$OUT_AID"
mysql_exec "INSERT INTO bbs_article_op (AID,UID,type,op_dt,op_ip) VALUES ($OUT_AID,1,'D',NOW(),'127.0.0.1')"
cancel_out_msgid="<cancel.$OUT_AID@$BBS_SERVER>"
wait_for "BBS deletion sends cancel log to INN" "$WAIT_SECONDS" check_out_in_log_sent "$cancel_out_msgid"
wait_for "INN removes cancelled outbound article" "$WAIT_SECONDS" check_article_status_absent "$OUT_MSGID"

# 6. Active pull: temporarily switch the test group to passive_mode=0 + use_post=1.
HIGH=$(nntp high "$TEST_GROUP")
ACT_MSGID="<$TAG.pull@lbbs-reg>"
printf 'INN regression active pull body %s\n' "$TAG" >"$TMP/pull_body.txt"
nntp post "$TEST_GROUP" "INN regression active pull $TAG" "$ACT_MSGID" "$TMP/pull_body.txt" >/dev/null
CONF_TOUCHED=1
mysql_exec "UPDATE innd_conf SET passive_mode=0, last_in_art_id=$HIGH WHERE ID=$CONF_ID"
mysql_exec "UPDATE innd_access SET use_post=1 WHERE ID=$ACCESS_ID"
check_active_pulled() {
	ACT_AID=$(mysql_q "SELECT l.AID FROM innd_log l INNER JOIN bbs b ON b.AID=l.AID WHERE l.msg_id='$ACT_MSGID' AND l.dir='I' LIMIT 1")
	[ -n "$ACT_AID" ]
}
wait_for "active pull stores INN article" "$WAIT_SECONDS" check_active_pulled
CREATED_AIDS+=("$ACT_AID")
[ "$(mysql_q "SELECT COUNT(*) FROM bbs WHERE AID=$ACT_AID AND SID=$TEST_SID AND transship=1")" = "1" ] ||
	fail "active pull BBS row fields"
[ "$(mysql_q "SELECT last_in_art_id FROM innd_conf WHERE ID=$CONF_ID")" -ge "$HIGH" ] ||
	fail "active pull did not advance watermark"
pass "active pull stored article and advanced watermark"

mysql_exec "UPDATE innd_conf SET passive_mode=$ORIG_PASSIVE, last_in_art_id=$ORIG_LAST_IN WHERE ID=$CONF_ID"
mysql_exec "UPDATE innd_access SET use_post=$ORIG_USE_POST WHERE ID=$ACCESS_ID"
CONF_TOUCHED=0
# Drain the outgoing copy of the active-pull article; innbbsd will reject the duplicate.
run_nntpsend

echo "ALL PASS ($PASS_COUNT checks) tag=$TAG"
