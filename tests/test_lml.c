/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * test_lml
 *   - tester for LML render
 *
 * Copyright (C) 2004-2005, 2025-2026  Ling YE <leaflet@leafok.com>
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "lml.h"
#include "log.h"
#include "trie_dict.h"
#include <errno.h>
#include <locale.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

enum _test_lml_constant_t
{
	STR_OUT_BUF_SIZE = 4096,
};

static const char TRIE_DICT_SHM_FILE[] = "~trie_dict_shm.dat";

const char *str_in[] = {
	"[left]ABCD[right]EFG",
	"A[u]B[italic]CD[/i]E[/u]F[b]G[/bold]",
	"A[url BC DE]测试a网址[/url]FG",
	"AB[email CDE]F[/eMAil]G01[emaiL]23456[/email]789",
	"A[user DE]BC[/User]FG",
	"[article A B CD]EF[  /article]G[article 789]123[/article]456",
	"A[ image  BCD]EFG",
	"AB[ Flash  CDE ]FG",
	"AB[bwf]CDEFG",
	"[lef]A[rightBCD[right]EF[left[left[]G[left",
	"A[ color  BCD]EF[/color]G[color black]0[/color][color magenta]1[color cyan]23[/color]4[color red]5[/color]6[color yellOw]7[/color]8[color green]9[color blue]0[/color]",
	"A[quote]B[quote]C[quote]D[quote]E[/quote]F[/quote]G[/quote]0[/quote]1[/quote]2[quote]3[/quote]4[/quote]56789",
	": ABCDE[quote]FG\r\nab[/quote]cd[quote]ef[quote]g\r\n: : 012[/quote]345[/quote]6789\nABC[quote]DEFG",
	"\033[1;35;42mABC\033[0mDE\033[334mF\033[33mG\033[12345\033[m",
	"123456",
	"[color red]Red[/color][plain][color blue]Blue[/color][plain]",
	"[color yellow]Yellow[/color][nolml][left][color blue]Blue[/color][right][lml][color red]Red[/color]",
	"[abc][left ][ right ][ colory ][left  \nABCD[left]EFG[right ",
	"ABCD]EFG",
	": : A123456789B123456789C123456789D123456789E123456789F123456789G123456789H123456789I123456789J123456789",
	"\033[0m\033[I             \033[1;32m;,                                           ;,\033[m",
	"\n01234567890123456789012345678901234567890123456789012345678901234567890123456789\n2\n01234567890123456789012345678901234567890123456789012345678901234567890123456789\n4\n5\n",
	"A[012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789]B",
	"[nolml]发信人：feilan.bbs@bbs.sjtu.edu.cn (蓝，本是路人)，信区：cn.bbs.sci.medicine\n"
	"标  题：Re: 阑尾有益寿延年功能 尾骨是有用的“小尾巴”\n"
	"发信站：饮水思源\n"
	"转信站：LeafOK!news.ccie.net.cn!SJTU\n"
	"\n"
	"昏\n"
	"当然是阑尾\n"
	"【 在 lang (浪子~继续减肥&戒酒) 的大作中提到: 】\n"
	": 阑尾?\n"
	": 扁桃体?\n"
	": 还是尾椎?\n"
	": 【 在 feilan (蓝，本是路人) 的大作中提到: 】\n"
	": : -________________-!!!\n"
	": : 完了\n"
	": : 我已经割掉了\n"
	": : 555555555555\n"
	": : ",
	"[image http://us.ent4.yimg.com/movies.yahoo.com/images/hv/photo/movie_pix/images/hv/photo/movie_pix/]\n",
	"[tag-name-buffer-overflow abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789]\n",
};

const int str_cnt = sizeof(str_in) / sizeof(const char *);

static int test_nolml_mode(void)
{
	char buf[STR_OUT_BUF_SIZE];
	const char *in = "[nolml][color red]Red[/color]\033[1;31mRed\033[m tail";
	const char *expect = "[color red]Red[/color]\033[1;31mRed\033[m tail";
	int j;

	j = lml_render(in, buf, sizeof(buf), 80, 0);
	if (j != (int)strlen(expect) || strcmp(buf, expect) != 0)
	{
		printf("[nolml] mismatch: len=%d [%s]\n", j, buf);
		return -1;
	}

	// [nolml] is one-way: [lml] is literal text, not a re-enable marker
	in = "[nolml]A[lml][color red]B[/color]";
	expect = "A[lml][color red]B[/color]";
	j = lml_render(in, buf, sizeof(buf), 80, 0);
	if (j != (int)strlen(expect) || strcmp(buf, expect) != 0)
	{
		printf("[nolml] one-way mismatch: len=%d [%s]\n", j, buf);
		return -1;
	}

	// [plain] suppresses ANSI as well: ESC introducer dropped, rest literal
	in = "[plain]\033[1;31mX\033[m [color red]B[/color]";
	expect = "[1;31mX[m [color red]B[/color]";
	j = lml_render(in, buf, sizeof(buf), 80, 0);
	if (j != (int)strlen(expect) || strcmp(buf, expect) != 0)
	{
		printf("[plain] ANSI mismatch: len=%d [%s]\n", j, buf);
		return -1;
	}

	return 0;
}

// A tag output that is wider than a whole line on its own (a long URL) must still be emitted:
// the caller wraps lines by its own width, and dropping the output would lose the link
static int test_wide_tag_output(void)
{
	static const char url[] =
		"http://012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789";
	static char input[512];
	char out[STR_OUT_BUF_SIZE];
	int len;

	snprintf(input, sizeof(input), "[url %s]click[/url]", url);

	printf("Test #3: a tag output wider than the line\n");
	len = lml_render(input, out, sizeof(out), 80, 0);

	if (len != (int)strlen(out))
	{
		printf("Output len(%ld) != ret(%d)\n", (long)strlen(out), len);
		return -1;
	}

	if (strstr(out, url) == NULL || strstr(out, "（链接: ") == NULL)
	{
		printf("The wide URL is missing from the render: [%s]\n", out);
		return -1;
	}

	if (strstr(out, "[/url]") != NULL)
	{
		printf("The unrendered closing tag leaked into the render: [%s]\n", out);
		return -1;
	}

	// At column 0 the output is emitted without a break: a break there would only add an
	// empty line in front of a link that is still too wide for the line
	snprintf(input, sizeof(input), "[image %s]", url);
	len = lml_render(input, out, sizeof(out), 80, 1);

	if (strstr(out, url) == NULL)
	{
		printf("A wide image URL was dropped in quote mode: [%s]\n", out);
		return -1;
	}

	if (out[0] == '\n')
	{
		printf("A wide output at column 0 opened with an empty line: [%s]\n", out);
		return -1;
	}

	printf("Test #3: Done\n\n");

	return 0;
}

// A closing tag with no parameter of its own (a dangling [/url]) renders nothing: the parameter
// it would wrap belongs to an opening tag that never appeared, and the buffer starts empty
static int test_dangling_close_tag(void)
{
	char out[STR_OUT_BUF_SIZE];
	int len;

	printf("Test #4: a closing tag without a parameter\n");

	len = lml_render("[/url]", out, sizeof(out), 80, 0);
	if (len != 0 || out[0] != '\0')
	{
		printf("A dangling [/url] rendered [%s] (len=%d)\n", out, len);
		return -1;
	}

	len = lml_render("[url http://test.example.com]click[/url]", out, sizeof(out), 80, 0);
	if (strstr(out, "（链接: http://test.example.com）") == NULL)
	{
		printf("A parameterized [url] lost its link: [%s]\n", out);
		return -1;
	}

	len = lml_render("[b]x[/b]", out, sizeof(out), 80, 0);
	if (strstr(out, "\033[22m") == NULL)
	{
		printf("A closing tag without a %%s format lost its output: [%s]\n", out);
		return -1;
	}

	// A closing tag spends the parameter it wraps; the next dangling one has nothing of its
	// own and must not print the earlier tag's value as its link
	len = lml_render("[user 12]x[/user][/url]", out, sizeof(out), 80, 0);
	if (strcmp(out, "x（用户: 12）") != 0)
	{
		printf("A dangling [/url] reused a consumed parameter: [%s] (len=%d)\n", out, len);
		return -1;
	}

	// Two nested [url]s cannot both be recovered from one slot, but the inner close must not
	// leave its parameter behind for the outer one to print twice
	len = lml_render("[url http://a.example][url http://b.example]x[/url][/url]", out, sizeof(out), 80, 0);
	{
		const char *first = strstr(out, "（链接: ");

		if (first == NULL || strstr(first + 1, "（链接: ") != NULL)
		{
			printf("Nested [/url]s printed their link more than once: [%s]\n", out);
			return -1;
		}
	}

	printf("Test #4: Done\n\n");

	return 0;
}

// A width too small for the next character must wrap once and then emit it; retrying the same
// position forever filled the output buffer from a 3-byte input
static int test_narrow_width(void)
{
	char out[256];
	int len;

	printf("Test #5: width below a wide character width\n");

	len = lml_render("\xe4\xb8\xad", out, sizeof(out), 1, 0);
	if (len != 3 || strcmp(out, "\xe4\xb8\xad") != 0)
	{
		printf("A wide character at width 1 rendered [%s] (len=%d)\n", out, len);
		return -1;
	}

	len = lml_render(": \xe4\xb8\xad", out, sizeof(out), 2, 0);
	if (len <= 0 || len >= (int)sizeof(out) || strstr(out, "\xe4\xb8\xad") == NULL || len != (int)strlen(out))
	{
		printf("A multiline quote at width 2 rendered [%s] (len=%d)\n", out, len);
		return -1;
	}

	len = lml_render("[b]\xe4\xb8\xad[/b]", out, sizeof(out), 1, 0);
	if (len <= 0 || len >= (int)sizeof(out) || strstr(out, "\xe4\xb8\xad") == NULL || len != (int)strlen(out))
	{
		printf("A bold wide character at width 1 rendered [%s] (len=%d)\n", out, len);
		return -1;
	}

	len = lml_render("[url http://example.com]\xe4\xb8\xad[/url]", out, sizeof(out), 1, 0);
	if (len <= 0 || len >= (int)sizeof(out) || strstr(out, "\xe4\xb8\xad") == NULL || len != (int)strlen(out))
	{
		printf("A link at width 1 rendered [%s] (len=%d)\n", out, len);
		return -1;
	}

	printf("Test #5: Done\n\n");

	return 0;
}

// Width limits, tab expansion and unclosed/unknown constructs exercise the remaining render paths
static int test_branch_paths(void)
{
	char out[STR_OUT_BUF_SIZE];
	int len;

	printf("Test #6: width limits, tabs and unclosed constructs\n");

	lml_cleanup();
	len = lml_render("x", out, sizeof(out), 80, 0);
	if (len != -1)
	{
		printf("Render after cleanup returned %d, expected -1\n", len);
		return -1;
	}
	if (lml_init() != 0)
	{
		printf("lml_init() after cleanup failed\n");
		return -1;
	}

	// width <= 0 means unlimited width
	len = lml_render("abc", out, sizeof(out), 0, 0);
	if (len != 3 || strcmp(out, "abc") != 0)
	{
		printf("width 0 mismatch: len=%d [%s]\n", len, out);
		return -1;
	}
	len = lml_render("abc", out, sizeof(out), -3, 1);
	if (len != 3 || strcmp(out, "abc") != 0)
	{
		printf("negative width mismatch: len=%d [%s]\n", len, out);
		return -1;
	}

	// Tab expands to the next 4-column stop, and a tab at the line edge wraps instead of overflowing
	len = lml_render("ab\tc", out, sizeof(out), 80, 0);
	if (len != 5 || strcmp(out, "ab  c") != 0)
	{
		printf("tab expansion mismatch: len=%d [%s]\n", len, out);
		return -1;
	}
	len = lml_render("abc\tx", out, sizeof(out), 3, 0);
	if (len != 5 || strcmp(out, "abc\nx") != 0)
	{
		printf("tab wrap mismatch: len=%d [%s]\n", len, out);
		return -1;
	}

	// An incomplete UTF-8 tail copies its bytes without reading past the terminator
	len = lml_render("\xe4\xb8", out, sizeof(out), 80, 0);
	if (len != 2 || memcmp(out, "\xe4\xb8", 2) != 0)
	{
		printf("incomplete UTF-8 mismatch: len=%d\n", len);
		return -1;
	}

	// An unclosed tag at the end of the input is copied literally
	len = lml_render("abc[b", out, sizeof(out), 80, 0);
	if (len != 5 || strcmp(out, "abc[b") != 0)
	{
		printf("unclosed tag mismatch: len=%d [%s]\n", len, out);
		return -1;
	}

	// An unknown tag that would overflow the line wraps first, then stays literal
	len = lml_render("abcde[unknown]", out, sizeof(out), 5, 0);
	if (len != (int)strlen(out) || strstr(out, "[unknown]") == NULL || strstr(out, "abcde\n") == NULL)
	{
		printf("unknown tag wrap mismatch: len=%d [%s]\n", len, out);
		return -1;
	}

	// A tag output that does not fit the rest of the line moves to the next line
	len = lml_render("abcde[url http://x]y[/url]", out, sizeof(out), 8, 0);
	if (len != (int)strlen(out) || strstr(out, "abcde") == NULL ||
		strstr(out, "（链接: http://x）") == NULL || strstr(out, "y") == NULL)
	{
		printf("tag wrap mismatch: len=%d [%s]\n", len, out);
		return -1;
	}

	// A tag with a default parameter renders without an explicit parameter
	len = lml_render("[image]", out, sizeof(out), 80, 0);
	if (len <= 0 || strstr(out, "图片") == NULL)
	{
		printf("default param mismatch: len=%d [%s]\n", len, out);
		return -1;
	}

	printf("Test #6: Done\n\n");

	return 0;
}

static int test_extract_article_links(void)
{
	char out[STR_OUT_BUF_SIZE];
	int32_t aids[8];
	int count;
	int len;

	printf("Test #8: article link extraction\n");

	// Multiple tags are collected in order, repeated ids are collapsed, and malformed or
	// non-positive ids are ignored
	count = -1;
	len = lml_extract_article_links("a[article 34]b[ARTICLE 12 ]c[article 34]d[article 0]"
									"[article x]e[article -5]f[article 56]g[/article]",
									aids, 8, &count);
	if (len != 0 || count != 3 || aids[0] != 12 || aids[1] != 34 || aids[2] != 56)
	{
		printf("article link extraction mismatch: len=%d count=%d [%d,%d,%d]\n",
			   len, count, count > 0 ? aids[0] : -1, count > 1 ? aids[1] : -1, count > 2 ? aids[2] : -1);
		return -1;
	}

	// An unclosed tag, a dangling close tag and an overflowing id contribute nothing
	count = -1;
	len = lml_extract_article_links("[article 21[article 999999999999[/article][article 22]",
									aids, 8, &count);
	if (len != 0 || count != 1 || aids[0] != 22)
	{
		printf("malformed article tag mismatch: len=%d count=%d\n", len, count);
		return -1;
	}

	// Capacity bounds the collected array while ids before it still arrive
	count = -1;
	len = lml_extract_article_links("[article 1][article 2][article 3]", aids, 2, &count);
	if (len != 0 || count != 2 || aids[0] != 1 || aids[1] != 2)
	{
		printf("article link capacity mismatch: len=%d count=%d\n", len, count);
		return -1;
	}

	// [plain] and [nolml] disable tag parsing, so tags behind them are literal text
	count = -1;
	len = lml_extract_article_links("[article 7][plain][article 8][article 9]", aids, 8, &count);
	if (len != 0 || count != 1 || aids[0] != 7)
	{
		printf("[plain] article extraction mismatch: len=%d count=%d\n", len, count);
		return -1;
	}

	count = -1;
	len = lml_extract_article_links("[article 10][nolml][article 11]", aids, 8, &count);
	if (len != 0 || count != 1 || aids[0] != 10)
	{
		printf("[nolml] article extraction mismatch: len=%d count=%d\n", len, count);
		return -1;
	}

	// Extracting does not replace the normal rendering output
	len = lml_render("[article 12]click[/article]", out, sizeof(out), 80, 0);
	if (len != (int)strlen(out) || strcmp(out, "click（文章: 12）") != 0)
	{
		printf("article render output mismatch: len=%d [%s]\n", len, out);
		return -1;
	}

	if (lml_extract_article_links(NULL, aids, 8, &count) != -1 ||
		lml_extract_article_links("[article 1]", NULL, 8, &count) != -1 ||
		lml_extract_article_links("[article 1]", aids, 8, NULL) != -1)
	{
		printf("article link extraction accepted a NULL argument\n");
		return -1;
	}

	printf("Test #8: Done\n\n");

	return 0;
}

static int test_quote_level_underflow(void)
{
	static const char input[] = ": : [/quote]\n: : [/quote]\n[quote]";
	char out[256];
	int len;

	printf("Test #7: quote level stays non-negative after nested prefixes and closes\n");

	len = lml_render(input, out, sizeof(out), 80, 0);
	if (len < 0 || len != (int)strlen(out))
	{
		printf("Quote underflow rendered len=%d out=[%s]\n", len, out);
		return -1;
	}

	len = lml_render(input, out, sizeof(out), 80, 1);
	if (len < 0 || len != (int)strlen(out))
	{
		printf("Quote underflow in quote mode rendered len=%d out=[%s]\n", len, out);
		return -1;
	}

	printf("Test #7: Done\n\n");

	return 0;
}

int main(int argc, char *argv[])
{
	clock_t clock_begin;
	clock_t clock_end;
	double prog_time_spent;
	double lml_time_spent;

	char str_out_buf[STR_OUT_BUF_SIZE];
	FILE *fp;
	int i;
	int j;

	// Apply the specified locale
	if (setlocale(LC_ALL, "en_US.UTF-8") == NULL)
	{
		fprintf(stderr, "setlocale(LC_ALL, en_US.UTF-8) error\n");
		return -1;
	}

	if (log_begin("~test_lml.log", "~test_lml_error.log") < 0)
	{
		printf("Open log error\n");
		return -1;
	}

	log_common_redir(STDOUT_FILENO);
	log_error_redir(STDERR_FILENO);

	if ((fp = fopen(TRIE_DICT_SHM_FILE, "w")) == NULL)
	{
		log_error("fopen(%s) error", TRIE_DICT_SHM_FILE);
		return -1;
	}
	fclose(fp);

	if (trie_dict_init(TRIE_DICT_SHM_FILE, TRIE_NODE_PER_POOL) < 0)
	{
		printf("trie_dict_init failed\n");
		return -1;
	}

	clock_begin = clock();

	if (lml_init() < 0)
	{
		printf("lml_init() error\n");
		log_end();
		return -1;
	}

	printf("Test #1: quote_mode = 0\n");
	for (i = 0; i < str_cnt; i++)
	{
		j = lml_render(str_in[i], str_out_buf, sizeof(str_out_buf), 80, 0);

		printf("Input(len=%ld): %s\nOutput(len=%d): %s\n",
			   strlen(str_in[i]), str_in[i], j, str_out_buf);
		if (j != strlen(str_out_buf))
		{
			printf("Output len(%ld) != ret(%d)\n", strlen(str_out_buf), j);
			return -1;
		}
	}
	printf("Test #1: Done\n\n");

	printf("Test #2: quote_mode = 1\n");
	for (i = 0; i < str_cnt; i++)
	{
		j = lml_render(str_in[i], str_out_buf, sizeof(str_out_buf), 80, 1);

		printf("Input(len=%ld): %s\nOutput(len=%d): %s\n",
			   strlen(str_in[i]), str_in[i], j, str_out_buf);
		if (j != strlen(str_out_buf))
		{
			printf("Output len(%ld) != ret(%d)\n", strlen(str_out_buf), j);
			return -1;
		}
	}
	printf("Test #2: Done\n\n");

	if (test_nolml_mode() != 0)
	{
		return -1;
	}

	if (test_wide_tag_output() != 0)
	{
		return -1;
	}

	if (test_dangling_close_tag() != 0)
	{
		return -1;
	}

	if (test_narrow_width() != 0)
	{
		return -1;
	}

	if (test_quote_level_underflow() != 0)
	{
		return -1;
	}

	if (test_extract_article_links() != 0)
	{
		return -1;
	}

	if (test_branch_paths() != 0)
	{
		return -1;
	}

	clock_end = clock();
	prog_time_spent = (double)(clock_end - clock_begin) / (CLOCKS_PER_SEC / 1000);
	lml_time_spent = (double)lml_total_exec_duration / (CLOCKS_PER_SEC / 1000);

	printf("\npage_exec_duration=%.2f, lml_exec_duration=%.2f\n", prog_time_spent, lml_time_spent);

	lml_cleanup();
	trie_dict_cleanup();

	if (unlink(TRIE_DICT_SHM_FILE) < 0)
	{
		log_error("unlink(%s) error", TRIE_DICT_SHM_FILE);
		return -1;
	}

	log_end();

	unlink("~test_lml.log");
	unlink("~test_lml_error.log");
	return 0;
}
