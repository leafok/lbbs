/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * test_backend_phpbb_text
 *   - unit tester for phpBB stored text and BBCode to LML conversion
 *
 * Copyright (C) 2004-2005, 2025-2027  Ling YE <leaflet@leafok.com>
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "backend_phpbb_text.h"
#include <stdio.h>
#include <string.h>

static int check_count = 0;
static int failed_count = 0;

static void check_str(const char *actual, const char *expected, const char *what)
{
	check_count++;
	if (strcmp(actual, expected) != 0)
	{
		failed_count++;
		printf("FAILED: %s\n  actual:   [%s]\n  expected: [%s]\n", what, actual, expected);
	}
}

static void test_post_text(void)
{
	char bb[8192];
	char lml[8192];

	bbs_backend_phpbb_post_text_to_bbcode(
		"<r><B><s>[b]</s>bold<e>[/b]</e></B> <I><s>[i]</s>italic<e>[/i]</e></I> "
		"<U><s>[u]</s>under<e>[/u]</e></U> [s]strike[/s]</r>",
		bb, sizeof(bb));
	check_str(bb, "[b]bold[/b] [i]italic[/i] [u]under[/u] [s]strike[/s]", "stored bold/italic/underline extraction");
	bbs_backend_phpbb_text_to_lml(
		"<r><B><s>[b]</s>bold<e>[/b]</e></B> <I><s>[i]</s>italic<e>[/i]</e></I> "
		"<U><s>[u]</s>under<e>[/u]</e></U> [s]strike[/s]</r>",
		lml, sizeof(lml));
	check_str(lml, "[b]bold[/b] [i]italic[/i] [u]under[/u] strike", "stored bold/italic/underline to LML");

	bbs_backend_phpbb_post_text_to_bbcode(
		"<r><URL url=\"http://example.com/a?x=1&amp;y=2\"><s>[url=http://example.com/a?x=1&amp;y=2]</s>"
		"link text<e>[/url]</e></URL> and <URL url=\"http://plain.example/\"><s>[url]</s>"
		"http://plain.example/<e>[/url]</e></URL></r>",
		bb, sizeof(bb));
	check_str(bb,
			  "[url=http://example.com/a?x=1&y=2]link text[/url] and [url]http://plain.example/[/url]",
			  "stored URL extraction");
	bbs_backend_phpbb_text_to_lml(
		"<r><URL url=\"http://example.com/a?x=1&amp;y=2\"><s>[url=http://example.com/a?x=1&amp;y=2]</s>"
		"link text<e>[/url]</e></URL> and <URL url=\"http://plain.example/\"><s>[url]</s>"
		"http://plain.example/<e>[/url]</e></URL></r>",
		lml, sizeof(lml));
	check_str(lml, "[url http://example.com/a?x=1&y=2]link text[/url] and http://plain.example/", "stored URL to LML");

	bbs_backend_phpbb_post_text_to_bbcode(
		"<r><EMAIL email=\"a@example.com\"><s>[email]</s>a@example.com<e>[/email]</e></EMAIL> "
		"<IMG src=\"http://example.com/img.png\"><s>[img]</s><URL url=\"http://example.com/img.png\">"
		"http://example.com/img.png</URL><e>[/img]</e></IMG></r>",
		bb, sizeof(bb));
	check_str(bb, "[email]a@example.com[/email] [img]http://example.com/img.png[/img]", "stored email/image extraction");
	bbs_backend_phpbb_text_to_lml(
		"<r><EMAIL email=\"a@example.com\"><s>[email]</s>a@example.com<e>[/email]</e></EMAIL> "
		"<IMG src=\"http://example.com/img.png\"><s>[img]</s><URL url=\"http://example.com/img.png\">"
		"http://example.com/img.png</URL><e>[/img]</e></IMG></r>",
		lml, sizeof(lml));
	check_str(lml, "a@example.com [image http://example.com/img.png]", "stored email/image to LML");

	bbs_backend_phpbb_text_to_lml(
		"<r><QUOTE><s>[quote]</s>hello world<e>[/quote]</e></QUOTE> "
		"<QUOTE author=\"alice\"><s>[quote=\"alice\"]</s>quoted<e>[/quote]</e></QUOTE></r>",
		lml, sizeof(lml));
	check_str(lml,
			  "【 在 未知用户 的大作中提到: 】\n: hello world\n"
			  "【 在 alice 的大作中提到: 】\n: quoted\n",
			  "stored quote to LML");

	bbs_backend_phpbb_text_to_lml(
		"<r>Re again<br/>\n\n<QUOTE author=\"lbbsuser\" post_id=\"9\" time=\"1798211376\" user_id=\"84\">"
		"<s>[quote=lbbsuser post_id=9 time=1798211376 user_id=84]</s>\n"
		"topic body line 1<br/>\nline 2\n<e>[/quote]</e></QUOTE></r>",
		lml, sizeof(lml));
	check_str(lml,
			  "Re again\n\n【 在 lbbsuser 的大作中提到: 】\n: topic body line 1\n: line 2\n",
			  "multiline stored quote to LML");

	bbs_backend_phpbb_text_to_lml(
		"<r><COLOR color=\"red\"><s>[color=red]</s>red text<e>[/color]</e></COLOR> "
		"<COLOR color=\"#00ff00\"><s>[color=#00ff00]</s>green<e>[/color]</e></COLOR> "
		"<SIZE size=\"150\"><s>[size=150]</s>big<e>[/size]</e></SIZE></r>",
		lml, sizeof(lml));
	check_str(lml, "[color red]red text[/color] [color green]green[/color] big", "stored color/size to LML");

	bbs_backend_phpbb_text_to_lml(
		"<r><LIST><s>[list]</s><LI><s>[*]</s>one</LI><LI><s>[*]</s>two</LI><e>[/list]</e></LIST></r>",
		lml, sizeof(lml));
	check_str(lml, "- one\n- two\n", "stored unordered list to LML");
	bbs_backend_phpbb_text_to_lml(
		"<r><LIST type=\"decimal\"><s>[list=1]</s><LI><s>[*]</s>first</LI><LI><s>[*]</s>second</LI><e>[/list]</e></LIST></r>",
		lml, sizeof(lml));
	check_str(lml, "- first\n- second\n", "stored ordered list to LML");

	bbs_backend_phpbb_text_to_lml(
		"<r><CODE><s>[code]</s>int main() { return 0; }<e>[/code]</e></CODE></r>",
		lml, sizeof(lml));
	check_str(lml, "int main() { return 0; }", "stored code to LML");

	bbs_backend_phpbb_post_text_to_bbcode(
		"<t>[center]center[/center] [left]left[/left] [right]right[/right]</t>",
		bb, sizeof(bb));
	check_str(bb, "[center]center[/center] [left]left[/left] [right]right[/right]", "stored unsupported BBCode extraction");
	bbs_backend_phpbb_text_to_lml(
		"<t>[center]center[/center] [left]left[/left] [right]right[/right]</t>",
		lml, sizeof(lml));
	check_str(lml, "center left right", "stored unsupported BBCode to LML");

	bbs_backend_phpbb_text_to_lml(
		"<r>[spoiler]spoiler text[/spoiler] [media]<URL url=\"http://example.com/v\">"
		"http://example.com/v</URL>[/media]</r>",
		lml, sizeof(lml));
	check_str(lml, "spoiler text http://example.com/v", "stored spoiler/media to LML");

	bbs_backend_phpbb_post_text_to_bbcode(
		"<r>line1<br/>\nline2<br/>\n[quote=\"alice\":1]outer <QUOTE><s>[quote]</s>inner<e>[/quote]</e></QUOTE>[/quote]</r>",
		bb, sizeof(bb));
	check_str(bb, "line1\nline2\n[quote=\"alice\":1]outer [quote]inner[/quote][/quote]", "stored line break extraction");
	bbs_backend_phpbb_text_to_lml(
		"<r>line1<br/>\nline2<br/>\n[quote=\"alice\":1]outer <QUOTE><s>[quote]</s>inner<e>[/quote]</e></QUOTE>[/quote]</r>",
		lml, sizeof(lml));
	check_str(lml,
			  "line1\nline2\n【 在 alice 的大作中提到: 】\n: outer\n"
			  ": 【 在 未知用户 的大作中提到: 】\n: : inner\n",
			  "stored line break/quote to LML");

	bbs_backend_phpbb_text_to_lml(
		"<r>smiley <E>:)</E> and magic url <URL url=\"http://example.com\">http://example.com</URL> "
		"and text with &lt;angle&gt; &amp; amp</r>",
		lml, sizeof(lml));
	check_str(lml, "smiley :) and magic url http://example.com and text with <angle> & amp", "stored smilies/entities to LML");
}

static void test_bbcode(void)
{
	char lml[8192];
	char small[8];

	bbs_backend_phpbb_bbcode_to_lml(
		"[b]B[/b] [i]I[/i] [u]U[/u] [s]S[/s] [color=red]R[/color] "
		"[quote=\"alice\"]Q[/quote] [url=http://example.com]site[/url] [url]http://raw.example/[/url] "
		"[email=a@example.com]mail[/email] [img]http://example.com/a.png[/img]",
		lml, sizeof(lml));
	check_str(lml,
			  "[b]B[/b] [i]I[/i] [u]U[/u] S [color red]R[/color]\n"
			  "【 在 alice 的大作中提到: 】\n: Q\n"
			  "[url http://example.com]site[/url] http://raw.example/ "
			  "[email a@example.com]mail[/email] [image http://example.com/a.png]",
			  "raw BBCode mapping");

	bbs_backend_phpbb_bbcode_to_lml(
		"[quote='John Smith' post_id=2 time=1 user_id=1]\n"
		"[b]bold[/b]\nline2[quote=bob]inner[/quote][/quote]",
		lml, sizeof(lml));
	check_str(lml,
			  "【 在 John Smith 的大作中提到: 】\n"
			  ": [b]bold[/b]\n: line2\n"
			  ": 【 在 bob 的大作中提到: 】\n: : inner\n",
			  "raw quoted author/nest mapping");

	bbs_backend_phpbb_bbcode_to_lml(
		"[quote=alice][url=http://example.com]http://example.com[/url]\nline2[/quote]",
		lml, sizeof(lml));
	check_str(lml,
			  "【 在 alice 的大作中提到: 】\n: http://example.com\n: line2\n",
			  "raw quoted self labelled URL mapping");

	bbs_backend_phpbb_bbcode_to_lml("[url=http://example.com]http://example.com[/url]", lml, sizeof(lml));
	check_str(lml, "http://example.com", "self labelled URL becomes plain text");
	bbs_backend_phpbb_bbcode_to_lml("[url=http://example.com][/url]", lml, sizeof(lml));
	check_str(lml, "http://example.com", "empty labelled URL becomes plain text");
	bbs_backend_phpbb_bbcode_to_lml("[email=a@example.com]a@example.com[/email]", lml, sizeof(lml));
	check_str(lml, "a@example.com", "self labelled email becomes plain text");
	bbs_backend_phpbb_bbcode_to_lml("[list][*]A[*]B[/list]", lml, sizeof(lml));
	check_str(lml, "- A\n- B\n", "raw list mapping");
	bbs_backend_phpbb_bbcode_to_lml("[code][b]not bold[/b] &amp; [x][/code]", lml, sizeof(lml));
	check_str(lml, "[b]not bold[/b] & [x]", "raw code mapping keeps content");
	bbs_backend_phpbb_bbcode_to_lml("a < b &amp; [spoiler]x[/spoiler] [foo]bar[/foo]", lml, sizeof(lml));
	check_str(lml, "a < b & x [foo]bar[/foo]", "literal angle brackets, entities and unknown tags");

	small[0] = 'x';
	check_count++;
	if (bbs_backend_phpbb_bbcode_to_lml("[b]hello[/b]", small, sizeof(small)) != 0 ||
		strlen(small) >= sizeof(small) || small[sizeof(small) - 1] != '\0')
	{
		failed_count++;
		printf("FAILED: truncated output is terminated\n");
	}
}

int main(void)
{
	printf("Testing phpBB text conversion ...\n");
	test_post_text();
	test_bbcode();

	if (failed_count > 0)
	{
		printf("Failed: %d of %d checks\n", failed_count, check_count);
		return -1;
	}
	printf("Done: %d checks passed\n", check_count);
	return 0;
}
