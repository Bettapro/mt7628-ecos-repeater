/* Host test for the pure helpers of ra305x_drivers/Jedi_7628/embedded/include/os/lvwr_txd_diag.h
 * (stale line probe, TXD snapshot compare, poison check, page bitmap, message rate limit).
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

int main(void)
{
	assert(sizeof(unsigned int) == 4);
	test_line_diff();
	test_word_mask();
	test_fill_lines();
	test_bits();
	test_ratelimit();
	if (fails) {
		printf("%d FAILED\n", fails);
		return 1;
	}
	printf("txd_diag_test: all passed\n");
	return 0;
}
