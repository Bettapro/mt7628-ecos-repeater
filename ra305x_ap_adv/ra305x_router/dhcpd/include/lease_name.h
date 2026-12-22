#ifndef _LEASE_NAME_H
#define _LEASE_NAME_H

#include <string.h>

#define DHCPD_NAME_MAX 32

/* Host name of a lease as stored: at most DHCPD_NAME_MAX bytes, with control characters and the
 * characters that are separators or markup for its readers (saved leases, page) replaced.
 * dst holds DHCPD_NAME_MAX + 1 bytes. */
static inline void dhcpd_copy_hostname(char *dst, const char *src)
{
	int i;

	for (i = 0; i < DHCPD_NAME_MAX && src[i]; i++)
	{
		unsigned char c = (unsigned char)src[i];

		dst[i] = (c < 0x20 || c == 0x7f || strchr(";'\"<>\\&", c)) ? '-' : c;
	}
	dst[i] = '\0';
}

/* A saved dynamic lease is DHCPD_dumplease output, 'name;ip;mac;flag;expires', after ",\n" from
 * the second entry on. Cuts str at the closing quote and returns the text after the opening one;
 * NULL without both quotes (malformed or cut entry). */
static inline char *dhcpd_lease_fields(char *str)
{
	char *first = strchr(str, '\'');
	char *last = strrchr(str, '\'');

	if (first == NULL || first == last)
		return NULL;
	*last = '\0';
	return first + 1;
}

#endif
