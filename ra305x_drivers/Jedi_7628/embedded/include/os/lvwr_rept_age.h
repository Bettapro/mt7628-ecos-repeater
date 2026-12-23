/* LV-WR01M: age-out of the MAC repeater entries ("one MAC per client" uplink).
 * The driver removes the entry of a wired client after MAC_TABLE_AGEOUT_TIME
 * without received frames. The unit's own management address is such a client
 * too: without its entry the pages do not answer until a new one is associated,
 * so that one is kept. No driver types: tools/rept_age_test.c builds this. */
#ifndef LVWR_REPT_AGE_H
#define LVWR_REPT_AGE_H

/* orig_mac: address the entry stands for; own_mac: address of the LAN
 * interface of this unit, all zeros while it has not been read. */
static inline int lvwr_rept_aged_out(int eth_cli, unsigned long idle, unsigned long limit,
	const unsigned char *orig_mac, const unsigned char *own_mac)
{
	int i;

	if (!eth_cli || (idle < limit))
		return 0;

	for (i = 0; i < 6; i++)
	{
		if (orig_mac[i] != own_mac[i])
			return 1;
	}

	return 0;
}

#endif /* LVWR_REPT_AGE_H */
