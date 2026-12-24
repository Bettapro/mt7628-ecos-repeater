/* Host test for the recovery of an Ethernet port without link (ra305x_drivers/eth_ra305x/phy_recover.h) */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "phy_recover.h"

static struct phy_recover p;
static int negotiations, offs, ons, stuck, back;

static int second(int link, int partner)
{
	int ev, act = phy_recover_step(&p, link, partner, &ev);

	negotiations += act == PHY_DO_NEGOTIATE;
	offs += act == PHY_DO_POWER_OFF;
	ons += act == PHY_DO_POWER_ON;
	stuck += ev == PHY_EV_STUCK;
	back += ev == PHY_EV_BACK;
	return act;
}
static void clear(void)
{
	memset(&p, 0, sizeof p);
	negotiations = offs = ons = stuck = back = 0;
}
#define ACTIONS (negotiations + offs + ons)

int main(void)
{
	int i, gap, last;

	/* a port with link, and one without a cable: never touched */
	clear();
	for (i = 0; i < 100000; i++) assert(second(1, i & 1) == PHY_DO_NONE);
	for (i = 0; i < 100000; i++) assert(second(0, 0) == PHY_DO_NONE);
	assert(!stuck && !back);

	/* a normal negotiation of a few seconds: left alone, no message */
	clear();
	for (i = 0; i < 9; i++) second(0, 1);
	second(1, 1);
	for (i = 0; i < 9; i++) second(0, 1);
	second(1, 1);
	assert(!ACTIONS && !stuck && !back);

	/* stuck: negotiation after 10 s; the page of the partner comes back 2 s later, then the link */
	clear();
	for (i = 1; i < 10; i++) assert(second(0, 1) == PHY_DO_NONE);
	assert(second(0, 1) == PHY_DO_NEGOTIATE && !stuck);
	second(0, 0); second(0, 0); second(0, 1); second(1, 1);
	assert(back == 1 && ACTIONS == 1);
	for (i = 0; i < 1000; i++) assert(second(1, 1) == PHY_DO_NONE);
	assert(back == 1);

	/* the pause without pages after an attempt does not restart the sequence from the beginning */
	clear();
	for (i = 1; i <= 10; i++) second(0, 1);
	for (i = 1; i <= 15; i++) assert(second(0, i > 3) == (i == 15 ? PHY_DO_NEGOTIATE : PHY_DO_NONE));
	assert(stuck == 1);
	/* third attempt: the PHY goes off for one second and always comes back on */
	for (i = 1; i <= 30; i++) assert(second(0, 1) == (i == 30 ? PHY_DO_POWER_OFF : PHY_DO_NONE));
	assert(second(0, 0) == PHY_DO_POWER_ON);
	second(1, 1);
	assert(back == 1 && stuck == 1);
	clear();
	p.off = 1; assert(second(1, 0) == PHY_DO_POWER_ON);

	/* never any link: longer and longer pauses, up to 5 minutes, one message in a day */
	clear();
	for (i = last = gap = 0; i < 86400; i++) {
		int act = second(0, 1);

		if (act == PHY_DO_NEGOTIATE || act == PHY_DO_POWER_OFF) {
			assert(i - last >= gap && i - last <= 301);
			gap = i - last > 300 ? 300 : i - last;
			last = i;
		}
	}
	assert(gap == 300 && negotiations == 2 && offs == ons && offs > 200 && offs < 300 && stuck == 1 && !back);

	/* device unplugged, its page still in the register until the next negotiation: one silent attempt */
	clear();
	second(1, 1);
	for (i = 1; i <= 10; i++) second(0, 1);
	for (i = 0; i < 100000; i++) second(0, 0);
	assert(ACTIONS == 1 && !stuck);
	second(1, 1);	/* plugged in much later: nothing was recovered */
	assert(!back);
	puts("PASS: Ethernet port without link: negotiation, then PHY off and on, at growing intervals; link or no cable untouched");
	return 0;
}
