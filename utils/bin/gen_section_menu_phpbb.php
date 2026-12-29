<?php
/**
 * Generate var/menu_merged.conf from phpBB forums (LBBS POC connector).
 * Also writes the empty TOP10 placeholder files (bbs_top.txt and
 * bbs_top_menu.conf) required by bbsd in phpBB mode.
 *
 * Usage: LBBS_PHPBB_ROOT=/path/to/phpBB3 php gen_section_menu_phpbb.php [data-dir]
 */

if (!isset($_SERVER['argc']))
{
	echo "Invalid usage\n";
	exit(-1);
}

if ($_SERVER['argc'] > 2 || ($_SERVER['argc'] == 2 && $_SERVER['argv'][1] === ''))
{
	echo "Usage: php gen_section_menu_phpbb.php [data-dir]\n";
	exit(-1);
}

$lbbs_root = realpath(__DIR__ . '/../..');
$worker = getenv('LBBS_PHPBB_WORKER');
if (!$worker || !is_file($worker))
{
	$worker = realpath($lbbs_root . '/../lbbs-connector-phpbb/bin/lbbs-worker.php');
}
$phpbb_root = getenv('LBBS_PHPBB_ROOT');

// The optional [data-dir] is the output directory of the generated files, default the tree's var/;
// a relative name resolves against the repository root like the built-in path does
if ($_SERVER['argc'] == 2)
{
	$data_dir = str_starts_with($_SERVER['argv'][1], '/') ? $_SERVER['argv'][1] : $lbbs_root . '/' . $_SERVER['argv'][1];
}
else
{
	$data_dir = $lbbs_root . '/var';
}
$output_path = $data_dir . '/menu_merged.conf';

if (!$worker || !is_file($worker))
{
	fwrite(STDERR, "LBBS worker not found (set LBBS_PHPBB_WORKER)\n");
	exit(-2);
}
if (!$phpbb_root || !is_file(rtrim($phpbb_root, '/') . '/config.php'))
{
	fwrite(STDERR, "phpBB root not found (set LBBS_PHPBB_ROOT)\n");
	exit(-2);
}
if (!function_exists('mb_strlen'))
{
	fwrite(STDERR, "mbstring extension is required\n");
	exit(-2);
}
if (!is_dir($data_dir) && !mkdir($data_dir, 0750, true))
{
	echo "mkdir($data_dir) error\n";
	exit(-7);
}

function worker_request($worker, $phpbb_root, $request)
{
	$env = $_ENV;
	$env['LBBS_PHPBB_ROOT'] = $phpbb_root;
	$spec = array(
		0 => array('pipe', 'r'),
		1 => array('pipe', 'w'),
		2 => array('pipe', 'w'),
	);
	$proc = proc_open(array(PHP_BINARY, $worker), $spec, $pipes, null, $env);
	if (!is_resource($proc))
	{
		return false;
	}
	fwrite($pipes[0], json_encode($request) . "\n");
	fclose($pipes[0]);
	$stdout = stream_get_contents($pipes[1]);
	$stderr = stream_get_contents($pipes[2]);
	fclose($pipes[1]);
	fclose($pipes[2]);
	$status = proc_close($proc);
	if ($status !== 0)
	{
		fwrite(STDERR, "worker failed (status $status): $stderr\n");
		return false;
	}
	$records = array();
	$end = null;
	foreach (explode("\n", $stdout) as $line)
	{
		$line = trim($line);
		if ($line === '')
		{
			continue;
		}
		$rec = json_decode($line, true);
		if (!is_array($rec))
		{
			continue;
		}
		if (($rec['type'] ?? '') === 'end')
		{
			$end = $rec;
			if (!($rec['ok'] ?? false))
			{
				fwrite(STDERR, "worker error: " . ($rec['error'] ?? '') . "\n");
				return false;
			}
		}
		else
		{
			$records[] = $rec;
		}
	}
	return $end === null ? false : $records;
}

$records = worker_request($worker, $phpbb_root, array(
	'action' => 'boards',
	'uid' => 0,
	'client_ip' => '127.0.0.1',
));
if ($records === false)
{
	exit(-3);
}

// LBBS menus only gate on user level (P_GUEST=0, P_USER=1): guest-unreadable
// forums stay visible to registered users and are checked per section at open time.
define('MENU_LEVEL_GUEST', 0);
define('MENU_LEVEL_USER', 1);
define('MENU_SECTION_NAME_MAX_BYTES', 20);

function menu_plain_text($s)
{
	$s = strip_tags($s);
	$s = html_entity_decode($s, ENT_QUOTES | ENT_HTML5, 'UTF-8');
	return trim(preg_replace('/\s+/u', ' ', $s));
}

function menu_section_name($rec)
{
	$name = mb_strcut((string) ($rec['name'] ?? ''), 0, MENU_SECTION_NAME_MAX_BYTES, 'UTF-8');
	return $name !== '' ? $name : ('f' . (int) $rec['board_id']);
}

define('MENU_MODERATOR_MAX', 3);
define('MENU_MODERATOR_NAME_MAX_BYTES', 12);

function menu_masters($rec)
{
	$names = array();
	for ($i = 1; $i <= MENU_MODERATOR_MAX; $i++)
	{
		$name = mb_strcut((string) ($rec['moderator_' . $i] ?? ''), 0, MENU_MODERATOR_NAME_MAX_BYTES, 'UTF-8');
		if ($name !== '')
		{
			$names[] = $name;
		}
	}
	return implode(' ', $names);
}

$categories = array();
$forums = array();
foreach ($records as $rec)
{
	if (($rec['type'] ?? '') !== 'board')
	{
		continue;
	}
	if ((int) $rec['forum_type'] === 0)
	{
		$category_name = (string) $rec['name'];
		$category_title = menu_plain_text((string) ($rec['description'] ?? ''));
		$categories[(int) $rec['board_id']] = array(
			'name' => $category_name,
			'title' => $category_title !== '' ? $category_title : $category_name,
		);
	}
	else if ((int) $rec['forum_type'] === 1)
	{
		$forums[] = array(
			'id' => (int) $rec['board_id'],
			'parent_id' => (int) $rec['parent_id'],
			'name' => (string) $rec['name'],
			'description' => menu_plain_text((string) ($rec['description'] ?? '')),
			'sname' => menu_section_name($rec),
			'masters' => menu_masters($rec),
			'article_count' => (int) ($rec['article_count'] ?? 0),
			'level' => ((int) ($rec['can_read'] ?? 0)) ? MENU_LEVEL_GUEST : MENU_LEVEL_USER,
		);
	}
}

if (empty($forums))
{
	fwrite(STDERR, "No phpBB forum (forum_type=1) found\n");
	exit(-4);
}

$by_parent = array();
$category_levels = array();
$top_menu_level = MENU_LEVEL_USER;
foreach ($forums as $forum)
{
	$pid = $forum['parent_id'];
	if (!isset($categories[$pid]))
	{
		$fallback = ($pid === 0) ? '默认' : ('分类' . $pid);
		$categories[$pid] = array(
			'name' => $fallback,
			'title' => $fallback,
		);
	}
	$by_parent[$pid][] = $forum;
	if (!isset($category_levels[$pid]) || $forum['level'] < $category_levels[$pid])
	{
		$category_levels[$pid] = $forum['level'];
	}
	if ($forum['level'] === MENU_LEVEL_GUEST)
	{
		$top_menu_level = MENU_LEVEL_GUEST;
	}
}
// Keep the worker's left_id order, which matches phpBB's Web category order.

$menu_input_path = $lbbs_root . '/conf/menu.conf';
$buffer = file_get_contents($menu_input_path);
if ($buffer === false)
{
	fwrite(STDERR, "Unable to load menu config file $menu_input_path\n");
	exit(-5);
}

// Drop the menus regenerated below or unavailable in phpBB mode; keep the
// static screens and the backend-independent menus (service/sysinfo/admin/game).
$skip_menus = array('TOPMENU', 'M_FAVOR', 'M_MAIL', 'M_TALK', 'M_INFO');
$lines = preg_split('/(?<=\n)/', $buffer);
$base = '';
$skip = false;
foreach ($lines as $line)
{
	if (!$skip && preg_match('/^%menu\s+(\S+)/', $line, $m) && in_array($m[1], $skip_menus, true))
	{
		$skip = true;
		continue;
	}
	if ($skip)
	{
		if (trim($line) === '%')
		{
			$skip = false;
		}
		continue;
	}
	$base .= $line;
}

function menu_escape($s)
{
	return addslashes($s);
}

function menu_pad($s, $width)
{
	$s = mb_strimwidth($s, 0, $width, '', 'UTF-8');
	return $s . str_repeat(' ', max(0, $width - mb_strwidth($s, 'UTF-8')));
}

function menu_class_title($class_title)
{
	return '[' . $class_title . ']' . str_repeat(' ', max(0, 10 - mb_strwidth($class_title, 'UTF-8')));
}

function menu_title($count, $class_title, $name, $description, $masters)
{
	$cnt = $count == 0 ? 1 : $count;
	return str_repeat(' ', 5 - (int) log10($cnt)) . $count . ' ＋  '
		. menu_pad($name, 20)
		. menu_class_title($class_title)
		. menu_pad($description, 22)
		. ($masters !== '' ? $masters : '诚征版主中');
}

$out = '';
$out .= <<<MENU
#---------------------------------------------------------------------
%menu TOPMENU
title       0, 0, "★ 主选单 ★"
screen      10, 0, S_MAIN
!M_EGROUP   11, 5, 1, {$top_menu_level},   "EGroup",    "(\033[1;36mE\033[m) 【 分类讨论区 】"
@UNAVAILABLE 0, 0, 0, 0,   "0Announce", "(\033[1;31m0\033[m) 【 精华公布栏 】"
!M_FAVOR    0, 0, 0, 0,    "FAVOR",     "(\033[1;32mF\033[m) 【 我的收藏夹 】"
!M_BOARD    0, 0, 1, {$top_menu_level},    "Board",     "(\033[1;36mB\033[m) 【 所有讨论区 】"
@UNAVAILABLE 0, 0, 0, 1,   "Mail",      "(\033[1;37mM\033[m) 【 处理信件区 】"
!M_TALK     0, 0, 0, 1,    "Talk",      "(\033[1;37mT\033[m) 【 谈天说地区 】"
!M_SERVICE  0, 0, 0, 1,    "Service",   "(\033[1;33mS\033[m) 【 特别服务区 】"
@UNAVAILABLE 0, 0, 0, 1,   "Info",      "(\033[1;36mI\033[m) 【 工  具  箱 】"
!M_SYSINFO  0, 0, 0, 0,    "Config",    "(\033[1;33mC\033[m) 【 系统资讯区 】"
@EXITBBS    0, 0, 0, 0,    "GoodBye",   "(\033[1;31mG\033[m) 【 离开 BBS站 】"
!M_ADMIN    0, 0, 128, 64,  "Admin",     "(\033[1;36mA\033[m) 【 管理维护区 】"
%

MENU;

$out .= <<<MENU
#---------------------------------------------------------------------
%menu M_FAVOR
title       0, 0, "我的收藏夹"
screen      10, 0, S_FAVOR
@UNAVAILABLE 11, 5, 0, 0, "HotTopic",   "(\033[1;33mH\033[m) 【 十大热门话题 】"
@FAVOR_TOPIC 0, 0, 0, 1,  "Topic",   "(\033[1;36mT\033[m) 【 我收藏的主题 】"
!..          0, 0, 0, 0,  "Back",   "(\033[1;31mB\033[m) 【  返回上一级  】"
%

MENU;

$out .= <<<MENU
#---------------------------------------------------------------------
%menu M_TALK
title       0, 0, "谈天说地区"
screen      10, 0, S_TALK
@LIST_ONLINE_USER  11, 5, 0, 1,  "OnlineUser", "(\033[1;36mO\033[m) 【 线上使用者 】"
@LIST_USER         0, 0, 0, 1,   "UserList",   "(\033[1;32mU\033[m) 【 已注册用户 】"
@LIST_FRIEND       0, 0, 0, 1,   "FriendList", "(\033[1;33mF\033[m) 【  我的好友  】"
@SEARCH_USER       0, 0, 0, 1,   "SearchUser", "(\033[1;37mS\033[m) 【  查询用户  】"
!..                0, 0, 0, 0,   "Back",       "(\033[1;31mB\033[m) 【 返回上一级 】"
%

MENU;

$out .= $base . "\n";
$out .= "#---------------------------------------------------------------------\n";
$out .= "%menu M_EGROUP\n";
$out .= "title       0, 0, \"[栏目列表]\"\n";
$out .= "screen      2, 0, S_EGROUP\n";
$row = 4;
foreach ($by_parent as $cid => $list)
{
	$cname = 'C' . $cid;
	$category = $categories[$cid] ?? array('name' => ('分类' . $cid), 'title' => ('分类' . $cid));
	$title_f = str_repeat(' ', 5 - (int) log10(max(1, count($list)))) . count($list) . ' ＋  '
		. menu_pad($category['name'], 32) . '[' . $category['title'] . ']';
	$out .= "!M__{$cname}   {$row}, 4, 1, {$category_levels[$cid]},   \"" . menu_escape($cname) . "\",    \"" . menu_escape($title_f) . "\"\n";
	$row = 0;
}
$out .= "%\n\n";

foreach ($by_parent as $cid => $list)
{
	$cname = 'C' . $cid;
	$ctitle = $categories[$cid]['title'] ?? ('分类' . $cid);
	$out .= "#---------------------------------------------------------------------\n";
	$out .= "%menu M__{$cname}\n";
	$out .= "title       0, 0, \"[" . menu_escape($ctitle) . "]\"\n";
	$out .= "screen      2, 0, S_BOARD\n";
	$row = 4;
	foreach ($list as $forum)
	{
		$title_f = menu_title($forum['article_count'], $ctitle, $forum['name'], $forum['description'], $forum['masters']);
		$out .= "@LIST_SECTION   {$row}, 4, 1, {$forum['level']},   \"" . menu_escape($forum['sname']) . "\",    \"" . menu_escape($title_f) . "\"\n";
		$row = 0;
	}
	$out .= "%\n\n";
}

$out .= "#---------------------------------------------------------------------\n";
$out .= "%menu M_BOARD\n";
$out .= "title       0, 0, \"[版块列表]\"\n";
$out .= "screen      2, 0, S_BOARD\n";
$out .= "page        4, 1, 20\n";
$row = 4;
foreach ($by_parent as $cid => $list)
{
	$ctitle = $categories[$cid]['title'] ?? ('分类' . $cid);
	foreach ($list as $forum)
	{
		$title_f = menu_title($forum['article_count'], $ctitle, $forum['name'], $forum['description'], $forum['masters']);
		$out .= "@LIST_SECTION   {$row}, 4, 1, {$forum['level']},   \"" . menu_escape($forum['sname']) . "\",    \"" . menu_escape($title_f) . "\"\n";
		$row = 0;
	}
}
$out .= "%\n";

$top_banner = "                     \033[1;34m-----\033[37m=====\033[41;37m 本站十大热门话题 \033[40m=====\033[34m-----\033[m";
$top_text = $top_banner . "\n\n";
$top_menu = "#---------------------------------------------------------------------\n"
	. "%menu M_TOP10\n"
	. "title       0, 0, \"十大热门话题\"\n"
	. "screen      2, 0, S_TOP10\n"
	. "%\n"
	. "#---------------------------------------------------------------------\n"
	. "%S_TOP10\n"
	. $top_banner . "\n"
	. "%\n";

$outputs = array(
	$data_dir . '/bbs_top.txt' => $top_text,
	$data_dir . '/bbs_top_menu.conf' => $top_menu,
	$output_path => $out,
);
foreach ($outputs as $path => $content)
{
	if (file_put_contents($path, $content) === false)
	{
		fwrite(STDERR, "Unable to write $path\n");
		exit(-6);
	}
}
echo "Generated $output_path (" . count($forums) . " forum(s))\n";
