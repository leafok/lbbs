<?php
// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026-2027 Ling YE <leaflet@leafok.com>
/**
 * Fixture helper for tests/test_e2e_phpbb.
 *
 * Usage: php e2e_phpbb_helper.php <phpbb_root> <command> [args...]
 * Commands: prepare, session_info, bookmark_count, cleanup
 */

if ($argc < 3)
{
	fwrite(STDERR, "usage: e2e_phpbb_helper.php <phpbb_root> <command> [args...]\n");
	exit(2);
}

error_reporting(E_ALL);
ini_set('display_errors', 'stderr');

$phpbb_root = rtrim($argv[1], '/');
$command = $argv[2];
require $phpbb_root . '/config.php';

$prefix = $table_prefix;
$pdo = new PDO("mysql:host=$dbhost;dbname=$dbname;charset=utf8", $dbuser, $dbpasswd);
$pdo->setAttribute(PDO::ATTR_ERRMODE, PDO::ERRMODE_EXCEPTION);
$pdo->setAttribute(PDO::ATTR_DEFAULT_FETCH_MODE, PDO::FETCH_ASSOC);

function fail($message)
{
	fwrite(STDERR, $message . "\n");
	exit(2);
}

function load_state($path)
{
	$raw = @file_get_contents($path);
	if ($raw === false)
	{
		throw new RuntimeException("unable to read state file $path");
	}
	$state = json_decode($raw, true);
	if (!is_array($state))
	{
		throw new RuntimeException("invalid state file $path");
	}
	return $state;
}

function save_state($path, $state)
{
	$raw = json_encode($state, JSON_PRETTY_PRINT | JSON_UNESCAPED_UNICODE);
	if ($raw === false || file_put_contents($path, $raw, LOCK_EX) === false)
	{
		throw new RuntimeException("unable to write state file $path");
	}
	@chmod($path, 0600);
}

function purge_cache($phpbb_root)
{
	$proc = proc_open(
		array(PHP_BINARY, $phpbb_root . '/bin/phpbbcli.php', 'cache:purge'),
		array(
			1 => array('file', '/dev/null', 'w'),
			2 => array('file', '/dev/null', 'w'),
		),
		$pipes,
		$phpbb_root
	);
	if (!is_resource($proc))
	{
		return false;
	}
	return proc_close($proc) === 0;
}

function worker_request($worker, $phpbb_root, $request)
{
	$env = getenv();
	if (!is_array($env))
	{
		$env = array();
	}
	$env['LBBS_PHPBB_ROOT'] = $phpbb_root;
	$spec = array(
		0 => array('pipe', 'r'),
		1 => array('pipe', 'w'),
		2 => array('pipe', 'w'),
	);
	$proc = proc_open(array(PHP_BINARY, $worker), $spec, $pipes, $phpbb_root, $env);
	if (!is_resource($proc))
	{
		throw new RuntimeException('unable to start phpBB worker');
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
		throw new RuntimeException("worker failed (status $status): " . trim((string) $stderr));
	}
	$end = null;
	foreach (explode("\n", (string) $stdout) as $line)
	{
		$line = trim($line);
		if ($line === '')
		{
			continue;
		}
		$rec = json_decode($line, true);
		if (is_array($rec) && ($rec['type'] ?? '') === 'end')
		{
			$end = $rec;
		}
	}
	if ($end === null)
	{
		throw new RuntimeException('worker returned no end record');
	}
	if (!($end['ok'] ?? false))
	{
		throw new RuntimeException('worker error: ' . ($end['error'] ?? '') . ' ' . ($end['error_message'] ?? ''));
	}
	return $end;
}

function cleanup_state($pdo, $prefix, $state, $phpbb_root)
{
	$required = array(
		'uid', 'baseline_post_id', 'baseline_topic_id', 'baseline_forum_id', 'baseline_change_id',
		'baseline_sessions', 'login_attempts', 'user', 'config',
	);
	foreach ($required as $key)
	{
		if (!array_key_exists($key, $state))
		{
			throw new RuntimeException("state is missing $key");
		}
	}

	$uid = (int) $state['uid'];
	$baseline_post_id = (int) $state['baseline_post_id'];
	$baseline_topic_id = (int) $state['baseline_topic_id'];
	$baseline_forum_id = (int) $state['baseline_forum_id'];
	$baseline_change_id = (int) $state['baseline_change_id'];
	$baseline_sessions = is_array($state['baseline_sessions']) ? $state['baseline_sessions'] : array();

	$pdo->exec("SET SESSION sql_mode = ''");
	$pdo->beginTransaction();
	try
	{
		$pdo->exec("DELETE FROM {$prefix}bookmarks WHERE topic_id > $baseline_topic_id");
		$pdo->exec("DELETE FROM {$prefix}topics_watch WHERE topic_id > $baseline_topic_id");
		$pdo->exec("DELETE FROM {$prefix}topics_track WHERE topic_id > $baseline_topic_id");
		$pdo->exec("DELETE FROM {$prefix}forums_track WHERE forum_id > $baseline_forum_id");
		$pdo->exec("DELETE FROM {$prefix}posts WHERE post_id > $baseline_post_id");
		$pdo->exec("DELETE FROM {$prefix}topics WHERE topic_id > $baseline_topic_id");
		$pdo->exec("DELETE FROM {$prefix}acl_groups WHERE forum_id > $baseline_forum_id");
		$pdo->exec("DELETE FROM {$prefix}forums WHERE forum_id > $baseline_forum_id");
		$pdo->exec("DELETE FROM {$prefix}lbbs_change_log WHERE change_id > $baseline_change_id");

		$sql = "DELETE FROM {$prefix}sessions WHERE session_user_id = ? AND session_browser = 'LBBS'";
		$params = array($uid);
		if (count($baseline_sessions) > 0)
		{
			$sql .= ' AND session_id NOT IN (' . implode(', ', array_fill(0, count($baseline_sessions), '?')) . ')';
			foreach ($baseline_sessions as $session_id)
			{
				$params[] = (string) $session_id;
			}
		}
		$stmt = $pdo->prepare($sql);
		$stmt->execute($params);

		$pdo->exec("DELETE FROM {$prefix}login_attempts WHERE user_id = $uid");
		$login_attempts = is_array($state['login_attempts']) ? $state['login_attempts'] : array();
		if (count($login_attempts) > 0)
		{
			$stmt = $pdo->prepare(
				"INSERT INTO {$prefix}login_attempts
					(attempt_ip, attempt_browser, attempt_forwarded_for, attempt_time, user_id, username, username_clean)
					VALUES (?, ?, ?, ?, ?, ?, ?)"
			);
			foreach ($login_attempts as $row)
			{
				$stmt->execute(array(
					(string) $row['attempt_ip'],
					(string) $row['attempt_browser'],
					(string) $row['attempt_forwarded_for'],
					(int) $row['attempt_time'],
					(int) $row['user_id'],
					(string) $row['username'],
					(string) $row['username_clean'],
				));
			}
		}

		$stmt = $pdo->prepare("UPDATE {$prefix}config SET config_value = ? WHERE config_name = ?");
		foreach ($state['config'] as $name => $value)
		{
			$stmt->execute(array((string) $value, (string) $name));
		}

		$user = $state['user'];
		$sets = array();
		$params = array();
		foreach (array('user_posts', 'user_allow_viewonline', 'user_last_active',
			'user_lastpost_time', 'user_login_attempts') as $column)
		{
			if (array_key_exists($column, $user))
			{
				$sets[] = "$column = ?";
				$params[] = (int) $user[$column];
			}
		}
		if (count($sets) > 0)
		{
			$params[] = $uid;
			$stmt = $pdo->prepare("UPDATE {$prefix}users SET " . implode(', ', $sets) . ' WHERE user_id = ?');
			$stmt->execute($params);
		}

		$pdo->commit();
	}
	catch (Throwable $e)
	{
		if ($pdo->inTransaction())
		{
			$pdo->rollBack();
		}
		throw $e;
	}

	if (!purge_cache($phpbb_root))
	{
		throw new RuntimeException('phpBB cache purge failed after cleanup');
	}
}

try
{
	if ($command === 'prepare')
	{
		if ($argc < 9)
		{
			fail('prepare requires state_file worker uid source_forum_id subject message');
		}
		$state_file = $argv[3];
		$worker = $argv[4];
		$uid = (int) $argv[5];
		$source_forum_id = (int) $argv[6];
		$subject = (string) $argv[7];
		$message = (string) $argv[8];

		if ($uid <= 0)
		{
			$username = getenv('LBBS_PHPBB_TEST_USER');
			if ($username === false || trim($username) === '')
			{
				fail('uid is 0 and LBBS_PHPBB_TEST_USER is not set');
			}
			$stmt = $pdo->prepare("SELECT user_id FROM {$prefix}users WHERE username_clean = ?");
			$stmt->execute(array(strtolower(trim($username))));
			$uid = (int) $stmt->fetchColumn();
			if ($uid <= 0)
			{
				fail('test user not found: ' . $username);
			}
		}

		$stmt = $pdo->prepare(
			"SELECT user_posts, user_allow_viewonline, user_last_active, user_lastpost_time, user_login_attempts
			 FROM {$prefix}users WHERE user_id = ?"
		);
		$stmt->execute(array($uid));
		$user_row = $stmt->fetch();
		if (!is_array($user_row))
		{
			fail("user $uid not found");
		}

		$baseline = $pdo->query(
			"SELECT (SELECT COALESCE(MAX(post_id),0) FROM {$prefix}posts) AS post_id, "
			. "(SELECT COALESCE(MAX(topic_id),0) FROM {$prefix}topics) AS topic_id, "
			. "(SELECT COALESCE(MAX(forum_id),0) FROM {$prefix}forums) AS forum_id, "
			. "(SELECT COALESCE(MAX(change_id),0) FROM {$prefix}lbbs_change_log) AS change_id"
		)->fetch();
		$baseline_sessions = $pdo->prepare(
			"SELECT session_id FROM {$prefix}sessions WHERE session_user_id = ? AND session_browser = 'LBBS'"
		);
		$baseline_sessions->execute(array($uid));
		$sessions = $baseline_sessions->fetchAll(PDO::FETCH_COLUMN);
		$baseline_login = $pdo->prepare(
			"SELECT attempt_ip, attempt_browser, attempt_forwarded_for, attempt_time, user_id, username, username_clean
			 FROM {$prefix}login_attempts WHERE user_id = ?"
		);
		$baseline_login->execute(array($uid));
		$login_attempts = $baseline_login->fetchAll();

		$config = array();
		$config_rows = $pdo->query(
			"SELECT config_name, config_value FROM {$prefix}config WHERE config_name IN "
			. "('num_posts', 'num_topics', 'num_files', 'upload_dir_size', 'load_online_time')"
		)->fetchAll();
		foreach ($config_rows as $row)
		{
			$config[(string) $row['config_name']] = (string) $row['config_value'];
		}

		$state = array(
			'uid' => $uid,
			'forum_id' => null,
			'topic_id' => null,
			'post_id' => null,
			'baseline_post_id' => (int) $baseline['post_id'],
			'baseline_topic_id' => (int) $baseline['topic_id'],
			'baseline_forum_id' => (int) $baseline['forum_id'],
			'baseline_change_id' => (int) $baseline['change_id'],
			'baseline_sessions' => $sessions,
			'login_attempts' => $login_attempts,
			'user' => array(
				'user_posts' => (int) $user_row['user_posts'],
				'user_allow_viewonline' => (int) $user_row['user_allow_viewonline'],
				'user_last_active' => (int) $user_row['user_last_active'],
				'user_lastpost_time' => (int) $user_row['user_lastpost_time'],
				'user_login_attempts' => (int) $user_row['user_login_attempts'],
			),
			'config' => $config,
		);
		save_state($state_file, $state);

		try
		{
			$stmt = $pdo->prepare("SELECT parent_id FROM {$prefix}forums WHERE forum_id = ?");
			$stmt->execute(array($source_forum_id));
			$parent_id = $stmt->fetchColumn();
			if ($parent_id === false)
			{
				throw new RuntimeException("source forum $source_forum_id not found");
			}
			$parent_id = (int) $parent_id;

			$right_id = (int) $pdo->query("SELECT COALESCE(MAX(right_id), 0) FROM {$prefix}forums")->fetchColumn();
			$left_id = $right_id + 1;
			$my_right_id = $left_id + 1;

			$forum_name = 'E2E phpBB Forum ' . getmypid();
			$pdo->exec("SET SESSION sql_mode = ''");
			$stmt = $pdo->prepare(
				"INSERT INTO {$prefix}forums
					(parent_id, left_id, right_id, forum_parents, forum_name, forum_desc, forum_type, forum_status, forum_link, forum_flags)
					VALUES (?, ?, ?, '', ?, 'Temporary forum for LBBS E2E tests', 1, 0, '', 48)"
			);
			$stmt->execute(array($parent_id, $left_id, $my_right_id, $forum_name));
			$forum_id = (int) $pdo->lastInsertId();
			$state['forum_id'] = $forum_id;
			save_state($state_file, $state);

			$pdo->exec(
				"INSERT INTO {$prefix}acl_groups (group_id, forum_id, auth_option_id, auth_role_id, auth_setting)
					SELECT group_id, $forum_id, auth_option_id, auth_role_id, auth_setting
					FROM {$prefix}acl_groups WHERE forum_id = $source_forum_id"
			);

			if (!purge_cache($phpbb_root))
			{
				throw new RuntimeException('phpBB cache purge failed after creating the E2E forum');
			}

			$stmt = $pdo->prepare("UPDATE {$prefix}users SET user_allow_viewonline = 1 WHERE user_id = ?");
			$stmt->execute(array($uid));

			$end = worker_request($worker, $phpbb_root, array(
				'action' => 'post',
				'uid' => $uid,
				'forum_id' => $forum_id,
				'subject' => $subject,
				'message' => $message,
				'sign_id' => 0,
				'reply_note' => 0,
				'client_ip' => '127.0.0.1',
			));
			$post_id = (int) ($end['post_id'] ?? 0);
			$topic_id = (int) ($end['topic_id'] ?? 0);
			if ($post_id <= 0 || $topic_id <= 0)
			{
				throw new RuntimeException('worker post returned invalid post/topic id');
			}
			$state['post_id'] = $post_id;
			$state['topic_id'] = $topic_id;
			save_state($state_file, $state);
		}
		catch (Throwable $e)
		{
			try
			{
				cleanup_state($pdo, $prefix, $state, $phpbb_root);
				@unlink($state_file);
			}
			catch (Throwable $cleanup_error)
			{
				fwrite(STDERR, 'cleanup after prepare failure failed: ' . $cleanup_error->getMessage() . "\n");
			}
			throw $e;
		}

		echo "ok=1\n";
		echo "uid=$uid\n";
		echo "forum_id=$forum_id\n";
		echo "forum_name=$forum_name\n";
		echo "topic_id=$topic_id\n";
		echo "post_id=$post_id\n";
		exit(0);
	}
	elseif ($command === 'session_info')
	{
		if ($argc < 4)
		{
			fail('session_info requires state_file');
		}
		$state = load_state($argv[3]);
		$uid = (int) $state['uid'];
		$baseline_sessions = is_array($state['baseline_sessions'] ?? null) ? $state['baseline_sessions'] : array();
		$stmt = $pdo->prepare(
			"SELECT session_id, session_page, session_browser FROM {$prefix}sessions "
			. "WHERE session_user_id = ? AND session_browser = 'LBBS' ORDER BY session_start DESC, session_id DESC"
		);
		$stmt->execute(array($uid));
		$rows = array();
		foreach ($stmt->fetchAll() as $row)
		{
			if (!in_array((string) $row['session_id'], $baseline_sessions, true))
			{
				$rows[] = $row;
			}
		}
		echo 'count=' . count($rows) . "\n";
		foreach ($rows as $row)
		{
			$id = str_replace(array("\r", "\n"), ' ', (string) $row['session_id']);
			$page = str_replace(array("\r", "\n"), ' ', (string) $row['session_page']);
			$browser = str_replace(array("\r", "\n"), ' ', (string) $row['session_browser']);
			echo "session_id=$id\n";
			echo "session_page=$page\n";
			echo "session_browser=$browser\n";
		}
		exit(0);
	}
	elseif ($command === 'bookmark_count')
	{
		if ($argc < 4)
		{
			fail('bookmark_count requires state_file');
		}
		$state = load_state($argv[3]);
		$stmt = $pdo->prepare(
			"SELECT COUNT(*) FROM {$prefix}bookmarks WHERE user_id = ? AND topic_id = ?"
		);
		$stmt->execute(array((int) $state['uid'], (int) $state['topic_id']));
		echo 'count=' . (int) $stmt->fetchColumn() . "\n";
		exit(0);
	}
	elseif ($command === 'cleanup')
	{
		if ($argc < 4)
		{
			fail('cleanup requires state_file');
		}
		try
		{
			$state = load_state($argv[3]);
			cleanup_state($pdo, $prefix, $state, $phpbb_root);
			@unlink($argv[3]);
		}
		catch (Throwable $e)
		{
			fail('cleanup failed: ' . $e->getMessage());
		}
		echo "ok=1\n";
		exit(0);
	}
	else
	{
		fail("unknown command: $command");
	}
}
catch (Throwable $e)
{
	fail($e->getMessage());
}
