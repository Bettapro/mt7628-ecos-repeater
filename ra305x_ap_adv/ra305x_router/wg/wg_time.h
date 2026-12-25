/* Pure SNTP helpers of the clock in wg_ecos.c, kept free of eCos headers so that
 * tools/wg_time_test.c can include them on the host. UNIX time is an unsigned
 * 32-bit count of seconds (valid until 2106-02-07 06:28:15 UTC, NTP era 1);
 * differences of two times are signed: (long)(a - b). */
#ifndef WG_TIME_H
#define WG_TIME_H

#include <stddef.h>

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

/* The clock from the Date header of the WSS server (wg_ecos.c server_time). */

#define WG_DATE_MAX_AHEAD (10UL * 365 * 86400)	/* s: at most ten years after the build */

static inline int wg_digits(const unsigned char *p, int n)
{
	int v = 0;

	while (n--) {
		if (*p < '0' || *p > '9')
			return -1;
		v = v * 10 + (*p++ - '0');
	}
	return v;
}

/* "Sun, 06 Nov 1994 08:49:37 GMT" (IMF-fixdate, the only form a server may send), 29 bytes */
static inline int wg_imf_date(const unsigned char *p, unsigned long *unix_time)
{
	static const char months[] = "JanFebMarAprMayJunJulAugSepOctNovDec";
	static const unsigned char length[12] = { 31, 29, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
	int day, mon, year, h, m, s, y;
	long days;

	if (p[3] != ',' || p[4] != ' ' || p[7] != ' ' || p[11] != ' ' || p[16] != ' ' || p[19] != ':' || p[22] != ':' ||
	    p[25] != ' ' || p[26] != 'G' || p[27] != 'M' || p[28] != 'T')
		return -1;
	for (mon = 0; mon < 12; mon++)
		if (p[8] == months[3 * mon] && p[9] == months[3 * mon + 1] && p[10] == months[3 * mon + 2])
			break;
	day = wg_digits(p + 5, 2);
	year = wg_digits(p + 12, 4);
	h = wg_digits(p + 17, 2);
	m = wg_digits(p + 20, 2);
	s = wg_digits(p + 23, 2);
	if (mon == 12 || day < 1 || day > length[mon] || year < 1970 || year > 2105 ||
	    h < 0 || h > 23 || m < 0 || m > 59 || s < 0 || s > 60)
		return -1;
	if (mon == 1 && day == 29 && (year % 4 || (!(year % 100) && year % 400)))
		return -1;
	/* days since 1970, with the year counted from March: the leap day is then the last one */
	y = year - (mon < 2);
	days = 365L * y + y / 4 - y / 100 + y / 400 + (153 * ((mon + 10) % 12) + 2) / 5 + day - 1 - 719468L;
	*unix_time = (unsigned long)days * 86400UL + (unsigned long)(h * 3600 + m * 60 + s);
	return 0;
}

/* The Date header of a response head (status line and headers, lines ended by CR LF);
 * 0 if there is one and it is well formed */
static inline int wg_http_date(const unsigned char *head, size_t len, unsigned long *unix_time)
{
	size_t i, k;

	for (i = 2; i + 5 <= len; i++) {
		if (head[i - 2] != '\r' || head[i - 1] != '\n' || (head[i] | 32) != 'd' || (head[i + 1] | 32) != 'a' ||
		    (head[i + 2] | 32) != 't' || (head[i + 3] | 32) != 'e' || head[i + 4] != ':')
			continue;
		for (k = i + 5; k < len && (head[k] == ' ' || head[k] == '\t'); k++)
			;
		return len - k < 29 ? -1 : wg_imf_date(head + k, unix_time);
	}
	return -1;
}

/* not before the firmware was built: an older time would be a wrong one; and not far in the
 * future: the peer refuses every handshake dated before the newest one it has accepted */
static inline int wg_date_plausible(unsigned long t, unsigned long built)
{
	return t >= built && t - built <= WG_DATE_MAX_AHEAD;
}

#endif
