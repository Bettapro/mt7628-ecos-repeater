/* Host test for the pure helpers of ra305x_drivers/Jedi_7628/embedded/include/os/lvwr_txd_diag.h
 * (stale line probe, TXD snapshot compare, poison check, page bitmap, message rate limit,
 * runtime log level: parser, gating of each output, summary interval).
 * Built with -DLVWR_TXD_HOST_TEST, so only the helpers that use no driver types are compiled. */
#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "lvwr_txd_diag.h"

static int fails;
#define CHECK(cond, msg) do { if (!(cond)) { printf("FAIL: %s\n", msg); fails++; } } while (0)

static void test_line_diff(void)
{
	unsigned int a[32], b[32], first = 99;

	memset(a, 0x11, sizeof a);
	memset(b, 0x11, sizeof b);
	CHECK(lvwr_line_diff(a, b, 4, &first) == 0 && first == 99, "equal views: no stale line");
	b[0] ^= 1;
	CHECK(lvwr_line_diff(a, b, 4, &first) == 1 && first == 0, "first word of line 0");
	b[0] = a[0];
	b[15] ^= 0x80000000u;	/* last word of line 1 */
	first = 99;
	CHECK(lvwr_line_diff(a, b, 4, &first) == 1 && first == 1, "last word of line 1");
	b[24] ^= 2;	/* first word of line 3 */
	first = 99;
	CHECK(lvwr_line_diff(a, b, 4, &first) == 2 && first == 1, "two lines, the first reported");
	first = 99;
	CHECK(lvwr_line_diff(a, b, 1, &first) == 0, "a difference past nlines is not seen");
	CHECK(lvwr_line_diff(a, b, 0, &first) == 0, "no lines");
}

static void test_word_mask(void)
{
	unsigned int snap[4] = { 0x227b, 0x1000, 0, 7 }, mem[4];

	memcpy(mem, snap, sizeof mem);
	CHECK(lvwr_word_mask(snap, mem, 4) == 0, "unchanged TXD");
	mem[0] = 0x6c61227b;
	mem[3] = 8;
	CHECK(lvwr_word_mask(snap, mem, 4) == 9, "words 0 and 3 differ");
	CHECK(lvwr_word_mask(snap, mem, 3) == 1, "only the first n words are compared");
}

static void test_fill_lines(void)
{
	unsigned char p[128];
	unsigned int first = 99;

	memset(p, 0xa5, sizeof p);
	CHECK(lvwr_fill_lines(p, 128, 0xa5, &first) == 0, "poison intact");
	p[32] = '{';
	CHECK(lvwr_fill_lines(p, 128, 0xa5, &first) == 1 && first == 1, "one byte in line 1");
	memset(p + 64, 'x', 32);
	first = 99;
	CHECK(lvwr_fill_lines(p, 128, 0xa5, &first) == 2 && first == 1, "lines 1 and 2");
	p[127] = 0;
	CHECK(lvwr_fill_lines(p, 128, 0xa5, &first) == 3, "last byte of line 3");
	CHECK(lvwr_fill_lines(p, 31, 0xa5, &first) == 0, "a partial line is not looked at");
}

static void test_bits(void)
{
	unsigned int map[64 / 32] = { 0, 0 };

	lvwr_bit_set(map, 64, 0);
	lvwr_bit_set(map, 64, 33);
	lvwr_bit_set(map, 64, 64);	/* outside the map: ignored */
	CHECK(map[0] == 1 && map[1] == 2, "bits 0 and 33");
	CHECK(lvwr_bit_take(map, 64, 33) == 1 && map[1] == 0, "take clears");
	CHECK(lvwr_bit_take(map, 64, 33) == 0, "second take sees nothing");
	CHECK(lvwr_bit_take(map, 64, 64) == 0 && lvwr_bit_take(map, 64, 100000) == 0, "outside the map");
	CHECK(lvwr_bit_take(map, 64, 0) == 1 && map[0] == 0, "bit 0");
}

static void test_ratelimit(void)
{
	struct lvwr_rl r = { 0, 0, 0 };
	unsigned int lost = 77;

	CHECK(lvwr_rl_ok(&r, 5, 1000, &lost) == 1 && lost == 0, "first message, also right after boot");
	CHECK(lvwr_rl_ok(&r, 6, 1000, &lost) == 0, "suppressed");
	CHECK(lvwr_rl_ok(&r, 999, 1000, &lost) == 0, "suppressed until the interval is over");
	CHECK(r.suppressed == 2, "two suppressed");
	CHECK(lvwr_rl_ok(&r, 1005, 1000, &lost) == 1 && lost == 2 && r.suppressed == 0, "printed again, with the count");
	/* the tick counter wraps */
	r.last = 0xfffffff0u;
	CHECK(lvwr_rl_ok(&r, 4, 1000, &lost) == 0, "wrap: 20 ticks are not 1000");
	CHECK(lvwr_rl_ok(&r, 0xfffffff0u + 1000, 1000, &lost) == 1, "wrap: interval over");
}

static void test_log_parse(void)
{
	unsigned int lv = 77;

	CHECK(lvwr_log_parse("0", &lv) == 1 && lv == 0, "0 is valid");
	CHECK(lvwr_log_parse("1", &lv) == 1 && lv == 1, "1 is valid");
	CHECK(lvwr_log_parse("2", &lv) == 1 && lv == 2, "2 is valid");
	CHECK(lvwr_log_parse("3", &lv) == 1 && lv == 3, "3 is valid");
	lv = 77;
	CHECK(lvwr_log_parse("4", &lv) == 0 && lv == 77, "4 is out of range, level untouched");
	CHECK(lvwr_log_parse("9", &lv) == 0, "9 is out of range");
	CHECK(lvwr_log_parse("-1", &lv) == 0, "negative");
	CHECK(lvwr_log_parse("+2", &lv) == 0, "sign");
	CHECK(lvwr_log_parse("", &lv) == 0, "empty (TxdLog= shows the level)");
	CHECK(lvwr_log_parse(" 2", &lv) == 0 && lvwr_log_parse("2 ", &lv) == 0, "spaces");
	CHECK(lvwr_log_parse("22", &lv) == 0 && lvwr_log_parse("02", &lv) == 0 && lvwr_log_parse("10", &lv) == 0, "two digits");
	CHECK(lvwr_log_parse("2x", &lv) == 0 && lvwr_log_parse("x", &lv) == 0 && lvwr_log_parse("trace", &lv) == 0, "not a plain digit");
	CHECK(lvwr_log_parse("/", &lv) == 0 && lvwr_log_parse(":", &lv) == 0, "characters next to the digits");
	CHECK(lvwr_log_parse(0, &lv) == 0 && lv == 77, "null argument");
}

static void test_log_show_and_probe(void)
{
	unsigned int o, n;

	CHECK(lvwr_log_is_show("") == 1, "empty value is a show");
	CHECK(lvwr_log_is_show("2") == 0 && lvwr_log_is_show("x") == 0 && lvwr_log_is_show(" ") == 0, "anything else is not");
	CHECK(lvwr_log_is_show(0) == 0, "null is not a show");
	/* the poison map is cleared exactly when going from a level without the probes to one with them */
	for (o = 0; o < 4; o++)
		for (n = 0; n < 4; n++)
			CHECK(lvwr_log_enters_probe(o, n) == (o < 3 && n == 3), "map cleared only when entering trace from below");
	CHECK(lvwr_log_enters_probe(3, 3) == 0, "trace to trace: map kept");
	CHECK(lvwr_log_enters_probe(3, 2) == 0 && lvwr_log_enters_probe(3, 0) == 0, "leaving trace: nothing to clear");
	CHECK(lvwr_log_enters_probe(2, 3) == 1 && lvwr_log_enters_probe(0, 3) == 1 && lvwr_log_enters_probe(1, 3) == 1, "entering trace");
}

static void test_log_names(void)
{
	CHECK(strcmp(lvwr_log_name(0), "off") == 0 && strcmp(lvwr_log_name(1), "error") == 0, "names 0 and 1");
	CHECK(strcmp(lvwr_log_name(2), "info") == 0 && strcmp(lvwr_log_name(3), "trace") == 0, "names 2 and 3");
	CHECK(strcmp(lvwr_log_name(4), "?") == 0, "unknown level");
	CHECK(LVWR_LOG_DEFAULT == LVWR_LOG_INFO && LVWR_LOG_DEFAULT == 2, "default level is info");
}

/* what each level prints or runs: the table of the header, level by level */
static void test_log_gating(void)
{
	unsigned int lv;
	/* expected per level 0..3: clobber lines, summary, types line, selftest, probe (D2 + D4) */
	static const int want[4][5] = {
		{ 0, 0, 0, 0, 0 },
		{ 1, 0, 0, 0, 0 },
		{ 1, 1, 0, 0, 0 },
		{ 1, 1, 1, 1, 1 },
	};

	for (lv = 0; lv < 4; lv++) {
		CHECK(lvwr_log_at(lv, LVWR_LOG_NEED_CLOBBER) == want[lv][0], "D3 event lines from level error");
		CHECK(lvwr_log_at(lv, LVWR_LOG_NEED_SUMMARY) == want[lv][1], "summary from level info");
		CHECK(lvwr_log_at(lv, LVWR_LOG_NEED_TYPES) == want[lv][2], "type/subtype line only at trace");
		CHECK(lvwr_log_at(lv, LVWR_LOG_NEED_SELFTEST) == want[lv][3], "selftest only at trace");
		CHECK(lvwr_log_at(lv, LVWR_LOG_NEED_PROBE) == want[lv][4], "D2 probe and D4 poison only at trace");
	}
}

static void test_summary_interval(void)
{
	unsigned int hour = 3600 * 100, five = 5 * 60 * 100;

	CHECK(LVWR_SUMMARY_TICKS_INFO == hour && LVWR_SUMMARY_TICKS_TRACE == five, "1 hour and 5 minutes in 10 ms ticks");
	CHECK(lvwr_summary_interval(0) == 0 && lvwr_summary_interval(1) == 0, "no summary at off and error");
	CHECK(lvwr_summary_interval(2) == hour, "hourly at info");
	CHECK(lvwr_summary_interval(3) == five, "every 5 minutes at trace");

	/* first summary one interval after boot (last = 0) */
	CHECK(lvwr_summary_due(2, five, 0) == 0 && lvwr_summary_due(2, hour - 1, 0) == 0, "info: not after 5 minutes");
	CHECK(lvwr_summary_due(2, hour, 0) == 1, "info: after one hour");
	CHECK(lvwr_summary_due(3, five - 1, 0) == 0 && lvwr_summary_due(3, five, 0) == 1, "trace: after 5 minutes");
	CHECK(lvwr_summary_due(0, hour * 10, 0) == 0 && lvwr_summary_due(1, hour * 10, 0) == 0, "never at off and error");
	/* the interval counts from the last summary */
	CHECK(lvwr_summary_due(2, hour + five, hour) == 0 && lvwr_summary_due(2, 2 * hour, hour) == 1, "info: next one hour later");
	CHECK(lvwr_summary_due(3, hour + five, hour) == 1, "trace: next one 5 minutes later");
	/* raising the level after a long quiet time prints at once, lowering it waits the longer interval */
	CHECK(lvwr_summary_due(3, 20 * five, 0) == 1, "switch to trace after 100 minutes of silence: due");
	CHECK(lvwr_summary_due(2, hour + five, hour) == 0, "back to info right after a summary: not due");
	/* tick counter wrap */
	CHECK(lvwr_summary_due(2, 5, 0u - hour) == 1 && lvwr_summary_due(2, 5, 0u - hour + 6) == 0, "wrap: interval over");
	CHECK(lvwr_summary_due(2, 5, 0xfffffff0u) == 0, "wrap: 21 ticks are not an hour");
}

int main(void)
{
	assert(sizeof(unsigned int) == 4);
	test_line_diff();
	test_word_mask();
	test_fill_lines();
	test_bits();
	test_ratelimit();
	test_log_parse();
	test_log_show_and_probe();
	test_log_names();
	test_log_gating();
	test_summary_interval();
	if (fails) {
		printf("%d FAILED\n", fails);
		return 1;
	}
	printf("txd_diag_test: all passed\n");
	return 0;
}
