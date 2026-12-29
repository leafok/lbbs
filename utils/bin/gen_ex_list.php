<?php
	function gen_ex_dir(mysqli $db_conn, int $sid, int $fid = 0, string $dir = "", string $name = "") : string | bool
	{
		$output = "";
		$output_cur_dir = "";

		// Generate menu of current dir
		$title_name = addslashes($name);
		$output_cur_dir .= <<<MENU
#---------------------------------------------------------------------
%menu M_EX_{$sid}_{$fid}
title       0, 0, "精华区 > {$title_name}"
screen      0, 0, S_EX_DIR
page        0, 0, 0

MENU;

		$sql = "SELECT FID, dir, name, dt FROM ex_dir WHERE SID = $sid AND dir REGEXP '^" .
				mysqli_real_escape_string($db_conn, $dir) .
				"[^/]+/$' AND enable ORDER BY dir";
		$rs = mysqli_query($db_conn, $sql);
		if ($rs == false)
		{
			echo ("Query dir_list error: " . mysqli_error($db_conn));
			return false;
		}

		while ($row = mysqli_fetch_array($rs))
		{
			$output_sub_dir = gen_ex_dir($db_conn, $sid, $row["FID"], $row["dir"], $row["name"]);
			if ($output_sub_dir == false)
			{
				echo ("gen_ex_dir({$sid}, {$row['dir']}) error\n");
				return false;
			}
			$output .= $output_sub_dir;

			$dir_name = addslashes($row["name"]);
			$dt = (new DateTimeImmutable($row["dt"]))->format("Y.m.d");

			// Menu item names cannot contain spaces, so store the date there and the display name in text.
			$output_cur_dir .= <<<MENU
			!M_EX_{$sid}_{$row['FID']}   0, 0, 0, 0, "{$dt}", "{$dir_name}"

			MENU;
		}
		mysqli_free_result($rs);
	
		$sql = "SELECT bbs.AID FROM bbs
				LEFT JOIN ex_file ON bbs.AID = ex_file.AID
				LEFT JOIN ex_dir ON ex_file.FID = ex_dir.FID
				WHERE bbs.SID = $sid AND TID = 0 AND visible AND gen_ex
				AND IF(dir IS NULL, '', dir) = '" .
				mysqli_real_escape_string($db_conn, $dir) .
				"' ORDER BY bbs.AID";
		$rs = mysqli_query($db_conn, $sql);
		if ($rs == false)
		{
			echo ("Query article error: " . mysqli_error($db_conn));
			return false;
		}

		while ($row = mysqli_fetch_array($rs))
		{
			$output_cur_dir .= <<<MENU
			@VIEW_EX_ARTICLE   0, 0, 0, 0, "{$row['AID']}", ""

			MENU;
		}
		mysqli_free_result($rs);

		$output_cur_dir .= <<<MENU
%

MENU;

		$output = $output_cur_dir . $output;

		return $output;
	}

	if (!isset($_SERVER["argc"]))
	{
		echo ("Invalid usage");
		exit(-1);
	}

	if ($_SERVER["argc"] > 2 || ($_SERVER["argc"] == 2 && $_SERVER["argv"][1] === ""))
	{
		echo ("Usage: php gen_ex_list.php [data-dir]\n");
		exit(-1);
	}

	// The optional [data-dir] holds the generated gen_ex/ menu files, default the tree's var/;
	// a relative name resolves against the repository root like the built-in path does
	if ($_SERVER["argc"] == 2)
	{
		$data_dir = str_starts_with($_SERVER["argv"][1], "/") ? $_SERVER["argv"][1] : __DIR__ . "/../../" . $_SERVER["argv"][1];
	}
	else
	{
		$data_dir = __DIR__ . "/../../var";
	}

	$gen_ex_dir = $data_dir . "/gen_ex";
	if (!is_dir($gen_ex_dir) && !mkdir($gen_ex_dir, 0750, true))
	{
		echo ("mkdir($gen_ex_dir) error\n");
		exit(-4);
	}

	require_once __DIR__ . "/../lib/db_open.inc.php";

	// Generate menu screen
	$menu_screen = <<<MENU
#---------------------------------------------------------------------
%S_EX_DIR
%

MENU;

	$sql = "SELECT section_config.SID, section_config.title AS s_title
			FROM section_config
			INNER JOIN section_class ON	section_config.CID = section_class.CID
			WHERE section_config.enable AND section_class.enable AND ex_menu_update
			ORDER BY section_class.sort_order, section_config.sort_order";

	$rs = mysqli_query($db_conn, $sql);
	if ($rs == false)
	{
		echo ("Query section error: " . mysqli_error($db_conn));
		exit(-2);
	}

	while ($row = mysqli_fetch_array($rs))
	{
		$buffer = gen_ex_dir($db_conn, $row["SID"], 0, "", $row["s_title"]);

		if ($buffer !== false)
		{
			$menu_output_path = $gen_ex_dir . "/" . $row["SID"];
			file_put_contents($menu_output_path, $menu_screen . $buffer);

			$sql = "UPDATE section_config SET ex_menu_tm = NOW(), ex_menu_update = 0 WHERE SID = " . $row["SID"];
			$ret = mysqli_query($db_conn, $sql);
			if ($ret == false)
			{
				echo ("Update tm error: " . mysqli_error($db_conn));
				exit(-3);
			}
		}
		else
		{
			echo ("gen_ex_dir({$row["SID"]}, /) error\n");
		}
	}
	mysqli_free_result($rs);

	mysqli_close($db_conn);
