/* Host test for include/ipv4_strict.h: a dotted quad is refused when an octet has a leading zero
 * (inet_aton would read it as octal) and for every other form that is not a.b.c.d. */
#include <arpa/inet.h>
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "ipv4_strict.h"

static int ok(const char *s)
{
	return ipv4_quad_ok(s, strlen(s));
}

int main(void)
{
	struct in_addr in;

	assert(ok("0.0.0.0") && ok("10.0.0.1") && ok("192.168.1.254") && ok("255.255.255.255") && ok("1.20.100.200"));
	/* leading zeros: octal for inet_aton */
	assert(!ok("010.0.0.1") && !ok("10.00.0.1") && !ok("10.0.0.01") && !ok("10.0.00.1") && !ok("00.0.0.0") && !ok("0.0.0.00"));
	assert(!ok("09.1.1.1") && !ok("192.168.001.001") && !ok("0192.1.1.1"));
	/* not a.b.c.d */
	assert(!ok("") && !ok("1.2.3") && !ok("1.2.3.4.5") && !ok("1..3.4") && !ok(".1.2.3") && !ok("1.2.3.") && !ok("1.2.3.4."));
	assert(!ok("256.1.1.1") && !ok("1.1.1.256") && !ok("1000.1.1.1") && !ok("0x10.0.0.1") && !ok("1.2.3.4 ") && !ok(" 1.2.3.4") && !ok("a.b.c.d"));
	assert(!ok("1.2.3.4/24") && !ok("-1.2.3.4") && !ok("1,2,3,4"));
	/* the length is respected: a longer string cut at len */
	assert(ipv4_quad_ok("1.2.3.4:80", 7) && !ipv4_quad_ok("1.2.3.4:80", 8));
	/* the wrapper */
	assert(ipv4_aton_strict("10.0.0.1", &in) && ntohl(in.s_addr) == 0x0a000001u);
	assert(!ipv4_aton_strict("010.0.0.1", &in));
	puts("PASS: strict dotted quad (no leading zero)");
	return 0;
}
