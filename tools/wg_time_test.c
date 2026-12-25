/* Host test for the SNTP clock helpers (wg/wg_time.h): conversion of NTP seconds to UNIX time
 * around the end of the 32-bit time (2038-01-19, 2106-02-07), the validation of replies, and the
 * Date header of the WSS server (parsing and plausibility).
 * Expected values are calendar dates computed with Python datetime.
 * Built by tools/test_wifi_ui.py. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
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

static int date(const char *head, unsigned long *out)
{
	return wg_http_date((const unsigned char *)head, strlen(head), out);
}

/* the date header alone, behind a status line */
static int value(const char *v, unsigned long *out)
{
	char head[96];
	snprintf(head, sizeof head, "HTTP/1.1 101 Switching Protocols\r\ndate: %s\r\n\r\n", v);
	return date(head, out);
}

static void http_date(void)
{
	static const char *const bad[] = {
		"", "Sun, 06 Nov 1994", "Sun, 06 Nov 1994 08:49:37 UTC", "Sunday, 06-Nov-94 08:49:37 GMT",
		"Sun Nov  6 08:49:37 1994", "Sun, 00 Nov 1994 08:49:37 GMT", "Sun, 31 Nov 1994 08:49:37 GMT",
		"Wed, 29 Feb 2023 08:49:37 GMT", "Mon, 29 Feb 2100 08:49:37 GMT", "Sun, 06 Nox 1994 08:49:37 GMT",
		"Sun, 06 Nov 1969 08:49:37 GMT", "Sun, 06 Nov 2106 08:49:37 GMT", "Sun, 06 Nov 1994 24:49:37 GMT",
		"Sun, 06 Nov 1994 08:60:37 GMT", "Sun, 06 Nov 1994 08:49:61 GMT", "Sun, 6 Nov 1994 08:49:37 GMT",
		"Sun, 06 Nov 1994 0x:49:37 GMT", "Sun, -6 Nov 1994 08:49:37 GMT",
	};
	/* as wstunnel v10.5.1 (hyper) answers: lower case header names */
	static const char wstunnel[] = "HTTP/1.1 101 Switching Protocols\r\nupgrade: websocket\r\nconnection: upgrade\r\n"
		"sec-websocket-accept: s3pPLMBiTxaQ9kYGzzhZRbK+xOo=\r\nsec-websocket-protocol: v1\r\n"
		"date: Fri, 25 Dec 2026 00:26:57 GMT\r\n\r\n";
	unsigned long u = 0;
	unsigned int i;
	long long t;
	char v[64];

	assert(!date(wstunnel, &u) && u == 1798158417UL);
	assert(!value("Sun, 06 Nov 1994 08:49:37 GMT", &u) && u == 784111777UL);
	assert(!value("Tue, 29 Feb 2028 23:59:59 GMT", &u) && u == 1835481599UL);
	assert(!date("HTTP/1.1 101 x\r\nDATE:\tSun, 06 Nov 1994 08:49:37 GMT\r\n\r\n", &u) && u == 784111777UL);
	for (i = 0; i < sizeof bad / sizeof bad[0]; i++)
		assert(value(bad[i], &u));
	assert(date("HTTP/1.1 101 x\r\nupgrade: websocket\r\n\r\n", &u));	/* no Date at all */
	assert(date("HTTP/1.1 101 x\r\nx-date: Sun, 06 Nov 1994 08:49:37 GMT\r\n\r\n", &u));	/* another header */
	assert(date("date: Sun, 06 Nov 1994 08:49:37 GMT\r\n", &u));	/* not a header: no status line before it */
	/* cut short at every length: never read past the end */
	for (i = 0; i < sizeof wstunnel - 1; i++) {
		unsigned char *p = malloc(i ? i : 1);
		memcpy(p, wstunnel, i);
		if (i < sizeof wstunnel - 5)
			assert(wg_http_date(p, i, &u));
		free(p);
	}
	/* against the C library, a time in every 11 days or so up to 2105 */
	for (t = 0; t < 4260000000LL; t += 987653) {
		time_t tt = (time_t)t;
		struct tm tm;
		assert(gmtime_r(&tt, &tm) && strftime(v, sizeof v, "%a, %d %b %Y %H:%M:%S GMT", &tm));
		assert(!value(v, &u) && u == (unsigned long)t);
	}

	/* plausible: from the build of the firmware to ten years after it */
	assert(!wg_date_plausible(1798000000UL - 1, 1798000000UL) && !wg_date_plausible(0, 1798000000UL));
	assert(wg_date_plausible(1798000000UL, 1798000000UL));
	assert(wg_date_plausible(1798000000UL + 315360000UL, 1798000000UL));
	assert(!wg_date_plausible(1798000000UL + 315360001UL, 1798000000UL));
	assert(!wg_date_plausible(4200000000UL, 1798000000UL));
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
	http_date();
	puts("PASS: SNTP clock (NTP to UNIX around 2036, 2038 and 2106; reply validation; signed difference) and the WSS server's Date");
	return 0;
}
