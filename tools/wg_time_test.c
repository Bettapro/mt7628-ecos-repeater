/* Host test for the SNTP clock helpers (wg/wg_time.h): conversion of NTP seconds to UNIX time
 * around the end of the 32-bit time (2038-01-19, 2106-02-07) and the validation of replies.
 * Expected values are calendar dates computed with Python datetime.
 * Built by tools/test_wifi_ui.py. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../ra305x_ap_adv/ra305x_router/wg/wg_time.h"

/* a server reply: li, mode, stratum, reference seconds, transmit seconds (fraction 0x12345678) */
static void reply(unsigned char *p, int li, int mode, int stratum, unsigned long ref, unsigned long tx)
{
	int i;
	memset(p, 0, 48);
	p[0] = (unsigned char)(li << 6 | 4 << 3 | mode);
	p[1] = (unsigned char)stratum;
	for (i = 0; i < 4; i++) {
		p[16 + i] = (unsigned char)(ref >> (24 - 8 * i));
		p[40 + i] = (unsigned char)(tx >> (24 - 8 * i));
	}
	p[44] = 0x12; p[45] = 0x34; p[46] = 0x56; p[47] = 0x78;
}

static int parse(unsigned long ref, unsigned long tx, unsigned long *out)
{
	unsigned char p[48];
	reply(p, 0, 4, 2, ref, tx);
	return wg_sntp_parse(p, 48, out);
}

int main(void)
{
	unsigned long u = 0;
	unsigned char p[48];

	/* era 0: NTP seconds from 1900 */
	assert(!wg_sntp_secs_to_unix(3900000000UL, 0, &u) && u == 1691011200UL);	/* 2023-08-02 21:20:00 UTC, the lowest accepted */
	assert(!wg_sntp_secs_to_unix(3972931200UL, 0, &u) && u == 1763942400UL);	/* 2025-11-24 00:00:00 */
	assert(!wg_sntp_secs_to_unix(4294967295UL, 0, &u) && u == 2085978495UL);	/* 2036-02-07 06:28:15, the last second of era 0 */
	/* before 2023 in era 0 is not a real answer */
	assert(wg_sntp_secs_to_unix(3899999999UL, 3899999000UL, &u));
	assert(wg_sntp_secs_to_unix(2208988800UL, 2208988000UL, &u));
	/* era 1 (from 2036-02-07 06:28:16): believed only with a reference of era 1 that is not in the future */
	assert(wg_sntp_secs_to_unix(1, 0, &u) && wg_sntp_secs_to_unix(0, 0, &u));	/* no reference: refused */
	assert(!wg_sntp_secs_to_unix(1, 1, &u) && u == 2085978497UL);			/* 2036-02-07 06:28:17 */
	assert(wg_sntp_secs_to_unix(61505152UL, 61505200UL, &u));			/* reference after the transmit time */
	assert(!wg_sntp_secs_to_unix(61505151UL, 61505100UL, &u) && u == 2147483647UL);	/* 2038-01-19 03:14:07 */
	assert(!wg_sntp_secs_to_unix(61505152UL, 61505100UL, &u) && u == 2147483648UL);	/* 03:14:08: accepted since 3.6.15 */
	assert(!wg_sntp_secs_to_unix(100000000UL, 99999000UL, &u) && u == 2185978496UL);	/* 2039-04-09 16:14:56 */
	assert(!wg_sntp_secs_to_unix(2208988799UL, 2208988000UL, &u) && u == 4294967295UL);	/* 2106-02-07 06:28:15, the last second */
	assert(wg_sntp_secs_to_unix(2208988800UL, 2208988000UL, &u));			/* ... and the next one is era 0 of 1970 */
	assert(wg_sntp_secs_to_unix(61505152UL, 0, &u));

	/* signed difference between two UNIX times across 2^31 */
	assert(wg_time_diff(2147483648UL, 2147483640UL) == 8);
	assert(wg_time_diff(2147483640UL, 2147483648UL) == -8);
	assert(wg_time_diff(2147483647UL, 2147483648UL) == -1);
	assert(wg_time_diff(100UL, 100UL) == 0);

	/* whole reply: era 0 and era 1 values with a good header */
	assert(!parse(3972931000UL, 3972931200UL, &u) && u == 1763942400UL);
	assert(!parse(61505100UL, 61505152UL, &u) && u == 2147483648UL);
	assert(parse(0, 61505152UL, &u));						/* era 1 without a reference */

	/* header checks */
	reply(p, 0, 4, 2, 3972931000UL, 3972931200UL);
	assert(!wg_sntp_parse(p, 48, &u) && u == 1763942400UL);
	assert(wg_sntp_parse(p, 47, &u));						/* short packet */
	reply(p, 0, 3, 2, 3972931000UL, 3972931200UL); assert(wg_sntp_parse(p, 48, &u));	/* client mode, not a server */
	reply(p, 0, 5, 2, 3972931000UL, 3972931200UL); assert(wg_sntp_parse(p, 48, &u));	/* broadcast */
	reply(p, 0, 0, 2, 3972931000UL, 3972931200UL); assert(wg_sntp_parse(p, 48, &u));
	reply(p, 3, 4, 2, 3972931000UL, 3972931200UL); assert(wg_sntp_parse(p, 48, &u));	/* LI 3: server not synchronized */
	reply(p, 1, 4, 2, 3972931000UL, 3972931200UL); assert(!wg_sntp_parse(p, 48, &u));	/* leap second warning: usable */
	reply(p, 2, 4, 2, 3972931000UL, 3972931200UL); assert(!wg_sntp_parse(p, 48, &u));
	reply(p, 0, 4, 0, 3972931000UL, 3972931200UL); assert(wg_sntp_parse(p, 48, &u));	/* stratum 0: Kiss-o'-Death */
	reply(p, 0, 4, 1, 3972931000UL, 3972931200UL); assert(!wg_sntp_parse(p, 48, &u));
	reply(p, 0, 4, 15, 3972931000UL, 3972931200UL); assert(!wg_sntp_parse(p, 48, &u));
	reply(p, 0, 4, 16, 3972931000UL, 3972931200UL); assert(wg_sntp_parse(p, 48, &u));	/* above 15: unsynchronized */
	reply(p, 0, 4, 255, 3972931000UL, 3972931200UL); assert(wg_sntp_parse(p, 48, &u));
	reply(p, 0, 4, 2, 3972931000UL, 0); memset(p + 40, 0, 8); assert(wg_sntp_parse(p, 48, &u));	/* zero transmit timestamp */
	reply(p, 0, 4, 2, 3972931000UL, 0); assert(wg_sntp_parse(p, 48, &u));		/* seconds 0 with a fraction: era 1 without a usable reference */
	puts("PASS: SNTP clock (NTP to UNIX around 2036, 2038 and 2106; reply validation; signed difference)");
	return 0;
}
