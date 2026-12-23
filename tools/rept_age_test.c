/* Host test for ra305x_drivers/Jedi_7628/embedded/include/os/lvwr_rept_age.h (which MAC repeater
 * entries are removed for inactivity). */
#include <stdio.h>

#include "lvwr_rept_age.h"

#define LIMIT 300

static int fails;
#define CHECK(cond, msg) do { if (!(cond)) { printf("FAIL: %s\n", msg); fails++; } } while (0)

int main(void)
{
	static const unsigned char own[6] = { 0x00, 0x11, 0x22, 0x33, 0x44, 0x55 };
	static const unsigned char pc[6] = { 0x00, 0x11, 0x22, 0x33, 0x44, 0x56 };
	static const unsigned char other[6] = { 0x02, 0x11, 0x22, 0x33, 0x44, 0x55 };
	static const unsigned char unread[6] = { 0 };

	CHECK(!lvwr_rept_aged_out(1, LIMIT - 1, LIMIT, pc, own), "a client below the limit stays");
	CHECK(lvwr_rept_aged_out(1, LIMIT, LIMIT, pc, own), "a wired client at the limit is removed (last byte differs)");
	CHECK(lvwr_rept_aged_out(1, LIMIT, LIMIT, other, own), "a wired client at the limit is removed (first byte differs)");
	CHECK(!lvwr_rept_aged_out(1, LIMIT, LIMIT, own, own), "the own entry stays at the limit");
	CHECK(!lvwr_rept_aged_out(1, 100000UL, LIMIT, own, own), "the own entry stays long after the limit");
	CHECK(!lvwr_rept_aged_out(0, LIMIT, LIMIT, pc, own), "a wireless client is not aged out here");
	CHECK(lvwr_rept_aged_out(1, LIMIT, LIMIT, pc, unread), "without the own address clients are still removed");

	if (fails)
		return 1;
	printf("PASS: repeater entry age-out (clients removed, own entry kept)\n");
	return 0;
}
