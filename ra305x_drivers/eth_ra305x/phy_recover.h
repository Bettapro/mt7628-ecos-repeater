/*
 * Recovery of an Ethernet port that hears the device at the other end of the cable but gets
 * no link: the negotiation sometimes stops half way after a restart, and never resumes by
 * itself. No hardware access here: the caller reads the state of the port once a second and
 * carries out the action returned (if_ra305x.c, tools/phy_recover_test.c).
 */
#ifndef PHY_RECOVER_H
#define PHY_RECOVER_H

enum { PHY_DO_NONE, PHY_DO_NEGOTIATE, PHY_DO_POWER_OFF, PHY_DO_POWER_ON };
enum { PHY_EV_NONE, PHY_EV_STUCK, PHY_EV_BACK };

#define PHY_QUIET_S	5	/* silence that means no device: a new negotiation starts without its page */
#define PHY_NEGOTIATIONS 2	/* attempts before the PHY is switched off and on */

struct phy_recover {
	unsigned short secs;	/* since the first page without link, or since the last attempt */
	unsigned char tries, quiet, off;
};

static int phy_recover_step(struct phy_recover *p, int link, int partner, int *event)
{
	/* seconds before each attempt; the last one repeats */
	static const unsigned short wait[] = { 10, 15, 30, 60, 120, 300 };
	const int last = sizeof wait / sizeof wait[0] - 1;

	*event = PHY_EV_NONE;
	if (p->off) {
		/* first of all: a port must never stay switched off */
		p->off = 0;
		return PHY_DO_POWER_ON;
	}
	if (link) {
		if (p->tries)
			*event = PHY_EV_BACK;
		p->secs = p->tries = p->quiet = 0;
		return PHY_DO_NONE;
	}
	if (partner)
		p->quiet = 0;
	else if ((!p->secs && !p->tries) || ++p->quiet >= PHY_QUIET_S) {
		p->secs = p->tries = p->quiet = 0;
		return PHY_DO_NONE;
	}
	if (++p->secs < wait[p->tries < last ? p->tries : last])
		return PHY_DO_NONE;
	p->secs = 0;
	if (p->tries < 255)
		p->tries++;
	/* not at the first attempt: the page of a device just unplugged may still be there */
	if (p->tries == 2)
		*event = PHY_EV_STUCK;
	if (p->tries <= PHY_NEGOTIATIONS)
		return PHY_DO_NEGOTIATE;
	p->off = 1;
	return PHY_DO_POWER_OFF;
}

#endif
