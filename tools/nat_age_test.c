/* Host test of ipfilter/lvwr_nat_age.h: life of a UDP session with no answer yet, which packet
 * is an answer, one scan of a full NAT table per expiry period. */
#include <assert.h>
#include <stdio.h>
#include "lvwr_nat_age.h"

int main(void)
{
	int done = 0;

	/* capped only while unanswered, never lengthened */
	assert(lvwr_nat_udp_age(180, 1) == LVWR_NAT_UDP_UNREPLIED_AGE);
	assert(lvwr_nat_udp_age(180, 0) == 180);
	assert(lvwr_nat_udp_age(61, 1) == 60);
	assert(lvwr_nat_udp_age(60, 1) == 60);
	assert(lvwr_nat_udp_age(6, 1) == 6);

	/* full table: freed below half of its own life, so an unanswered one still sending stays */
	assert(lvwr_nat_udp_idle_age(180, 0) == 90);
	assert(lvwr_nat_udp_idle_age(180, 1) == LVWR_NAT_UDP_UNREPLIED_AGE / 2);
	assert(!(59 < lvwr_nat_udp_idle_age(180, 1)));
	assert(29 < lvwr_nat_udp_idle_age(180, 1));

	/* opened from inside: the incoming packet answers */
	assert(lvwr_nat_udp_reply(17, 0, 1));
	assert(!lvwr_nat_udp_reply(17, 0, 0));
	/* port forward: the outgoing packet answers */
	assert(lvwr_nat_udp_reply(17, 1, 0));
	assert(!lvwr_nat_udp_reply(17, 1, 1));
	/* an ICMP error about the session is not an answer, TCP is not concerned */
	assert(!lvwr_nat_udp_reply(1, 0, 1));
	assert(!lvwr_nat_udp_reply(6, 0, 1));

	assert(lvwr_nat_speedup_due(&done));
	assert(!lvwr_nat_speedup_due(&done));
	assert(!lvwr_nat_speedup_due(&done));
	done = 0;	/* ip_natexpire() */
	assert(lvwr_nat_speedup_due(&done));

	puts("nat_age: all tests passed");
	return 0;
}
