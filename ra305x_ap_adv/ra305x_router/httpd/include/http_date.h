/* HTTP date (RFC 7231 IMF-fixdate), from an unsigned UNIX time: correct up to 2106
 * (a 32-bit signed time_t and gmtime() go wrong in 2038). No libc, no allocation. */
#ifndef HTTP_DATE_H
#define HTTP_DATE_H

/* Writes "Sun, 06 Nov 1994 08:49:37 GMT" (29 characters and the NUL) into buf;
 * returns the length, or 0 if n < 30. */
static int http_date_format(char *buf, unsigned long n, unsigned long t)
{
	static const char wd[] = "ThuFriSatSunMonTueWed";	/* 1970-01-01 was a Thursday */
	static const char mn[] = "JanFebMarAprMayJunJulAugSepOctNovDec";
	unsigned long days = t / 86400UL, sec = t % 86400UL;
	unsigned long z = days + 719468UL, era = z / 146097UL, doe = z - era * 146097UL;
	unsigned long yoe = (doe - doe / 1460UL + doe / 36524UL - doe / 146096UL) / 365UL;
	unsigned long doy = doe - (365UL * yoe + yoe / 4UL - yoe / 100UL);
	unsigned long mp = (5UL * doy + 2UL) / 153UL;
	unsigned long d = doy - (153UL * mp + 2UL) / 5UL + 1UL;
	unsigned long m = mp < 10UL ? mp + 3UL : mp - 9UL;
	unsigned long y = yoe + era * 400UL + (m <= 2UL);
	const char *w = wd + (days % 7UL) * 3, *o = mn + (m - 1UL) * 3;

	if (n < 30UL)
		return 0;
	buf[0] = w[0]; buf[1] = w[1]; buf[2] = w[2]; buf[3] = ','; buf[4] = ' ';
	buf[5] = '0' + d / 10UL; buf[6] = '0' + d % 10UL; buf[7] = ' ';
	buf[8] = o[0]; buf[9] = o[1]; buf[10] = o[2]; buf[11] = ' ';
	buf[12] = '0' + y / 1000UL; buf[13] = '0' + y / 100UL % 10UL;
	buf[14] = '0' + y / 10UL % 10UL; buf[15] = '0' + y % 10UL; buf[16] = ' ';
	buf[17] = '0' + sec / 36000UL; buf[18] = '0' + sec / 3600UL % 10UL; buf[19] = ':';
	buf[20] = '0' + sec % 3600UL / 600UL; buf[21] = '0' + sec % 600UL / 60UL; buf[22] = ':';
	buf[23] = '0' + sec % 60UL / 10UL; buf[24] = '0' + sec % 10UL;
	buf[25] = ' '; buf[26] = 'G'; buf[27] = 'M'; buf[28] = 'T'; buf[29] = '\0';
	return 29;
}

#endif /* HTTP_DATE_H */
