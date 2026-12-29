/* Host test of init/uplink_rejoin.h: gcc -DUPLINK_REJOIN_HOST_TEST -I<router>/init */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <uplink_rejoin.h>
#include "../ra305x_ap_adv/ra305x_router/include/lvwr_snoop_ip.h"

int main(void)
{
	struct urj_state s;
	unsigned long t;

	/* no uplink: never due */
	memset(&s, 0, sizeof s);
	for (t = 0; t < 100; t++)
		assert(!urj_due(&s, 0, t));
	assert(s.phase == URJ_NO_UPLINK);

	/* first connection: due after the wait, and again until the caller ends it */
	assert(!urj_due(&s, 1, 100) && s.phase == URJ_WAITING && s.up_s == 100);
	for (t = 101; t < 100 + URJ_WAIT_S; t++)
		assert(!urj_due(&s, 1, t));
	assert(urj_due(&s, 1, 100 + URJ_WAIT_S));
	assert(urj_due(&s, 1, 101 + URJ_WAIT_S));
	s.phase = URJ_DONE;
	/* later reconnections: nothing */
	assert(!urj_due(&s, 0, 200) && !urj_due(&s, 1, 201) && !urj_due(&s, 1, 300));

	/* a short drop during the wait does not restart it */
	memset(&s, 0, sizeof s);
	assert(!urj_due(&s, 1, 10) && !urj_due(&s, 0, 12) && !urj_due(&s, 1, 14) && s.up_s == 10);
	assert(urj_due(&s, 1, 10 + URJ_WAIT_S));

	/* uplink down when the clients should be looked at: done, also after it returns */
	memset(&s, 0, sizeof s);
	assert(!urj_due(&s, 1, 10) && !urj_due(&s, 0, 10 + URJ_WAIT_S) && s.phase == URJ_DONE);
	assert(!urj_due(&s, 1, 100) && !urj_due(&s, 1, 200));

	assert(!urj_has_address(0));
	assert(!urj_has_address(0xa9fe0000UL) && !urj_has_address(0xa9feffffUL));
	assert(urj_has_address(0xa9fd0001UL) && urj_has_address(0xc0a80105UL));

	/* bridged, there before the uplink, no address: the only case */
	assert(urj_pick(1, 40, 15, 0));
	assert(urj_pick(1, 40, 15, 0xa9fe1234UL));
	assert(!urj_pick(0, 40, 15, 0));		/* NAT network: local DHCP */
	assert(!urj_pick(1, 40, 15, 0xc0a80105UL));	/* has an address */
	assert(!urj_pick(1, 15, 15, 0));		/* joined with the uplink or later */
	assert(!urj_pick(1, 3, 15, 0));
	{
		unsigned int ip = 0;
		unsigned char req = 0;
		const unsigned int a = 0x0501a8c0, b = 0x0601a8c0;

		/* INIT-REBOOT with no answer: shown, not in use */
		lvwr_snoop_ip_set(&ip, &req, a, 1);
		assert(ip == a && lvwr_snoop_ip_confirmed(ip, req) == 0);
		lvwr_snoop_ip_set(&ip, &req, a, 1);	/* asked again */
		assert(lvwr_snoop_ip_confirmed(ip, req) == 0);
		/* then the ACK */
		lvwr_snoop_ip_set(&ip, &req, a, 0);
		assert(lvwr_snoop_ip_confirmed(ip, req) == a);
		/* asking again for the address in use does not take the confirmation away */
		lvwr_snoop_ip_set(&ip, &req, a, 1);
		assert(lvwr_snoop_ip_confirmed(ip, req) == a);
		/* asking for another one does */
		lvwr_snoop_ip_set(&ip, &req, b, 1);
		assert(ip == b && lvwr_snoop_ip_confirmed(ip, req) == 0);
		/* seen in an ARP */
		lvwr_snoop_ip_set(&ip, &req, b, 0);
		assert(lvwr_snoop_ip_confirmed(ip, req) == b);
		/* release */
		lvwr_snoop_ip_set(&ip, &req, 0, 0);
		assert(!ip && !req && lvwr_snoop_ip_confirmed(ip, req) == 0);
	}

	printf("uplink_rejoin: PASS\n");
	return 0;
}
