/* Pure SNTP helpers of the clock in wg_ecos.c, kept free of eCos headers so that
 * tools/wg_time_test.c can include them on the host. UNIX time is an unsigned
 * 32-bit count of seconds (valid until 2106-02-07 06:28:15 UTC, NTP era 1);
 * differences of two times are signed: (long)(a - b). */
#ifndef WG_TIME_H
#define WG_TIME_H

#define WG_NTP_TO_UNIX 2208988800UL	/* seconds from 1900-01-01 to 1970-01-01 */

static inline unsigned long wg_sntp_be32(const unsigned char *p)
{
	return (unsigned long)p[0] << 24 | (unsigned long)p[1] << 16 | (unsigned long)p[2] << 8 | p[3];
}

/* Transmit timestamp seconds (modulo 2^32) and reference timestamp seconds (last sync of
 * the server) to UNIX time; 0 if believed. Before 2023 (secs < 3900000000) is not a real
 * answer in era 0; it is believed as era 1 (from 2036-02-07 06:28:16, secs < 2^32 -
 * 2208988800 = the end of the 32-bit UNIX time) only when the server's reference is era 1
 * too and not after the transmit time: a broken server answering a small value with no
 * reference would otherwise set 2036. */
static inline int wg_sntp_secs_to_unix(unsigned long secs, unsigned long ref, unsigned long *unix_time)
{
	if (secs < 3900000000UL && (secs >= WG_NTP_TO_UNIX || ref == 0 || ref > secs))
		return -1;
	/* modulo 2^32: right for both eras (the mask only matters where long is 64 bit: host tests) */
	*unix_time = (secs - WG_NTP_TO_UNIX) & 0xffffffffUL;
	return 0;
}

/* a - b as a signed number of seconds, for two UNIX times that are close (the clock correction) */
static inline long wg_time_diff(unsigned long a, unsigned long b)
{
	return (long)(a - b);
}

/* A reply packet (RFC 4330, 48 bytes) to UNIX time; 0 if usable. Refused: short packet,
 * mode other than server (4), LI 3 (server not synchronized), stratum 0 (Kiss-o'-Death) or
 * above 15, zero transmit timestamp, and what wg_sntp_secs_to_unix refuses. */
static inline int wg_sntp_parse(const unsigned char *pkt, int n, unsigned long *unix_time)
{
	int i, zero = 1;

	if (n < 48 || (pkt[0] & 7) != 4)
		return -1;
	if ((pkt[0] >> 6) == 3 || pkt[1] == 0 || pkt[1] > 15)
		return -1;
	for (i = 40; i < 48; i++)
		if (pkt[i])
			zero = 0;
	if (zero)
		return -1;
	return wg_sntp_secs_to_unix(wg_sntp_be32(pkt + 40), wg_sntp_be32(pkt + 16), unix_time);
}

#endif
