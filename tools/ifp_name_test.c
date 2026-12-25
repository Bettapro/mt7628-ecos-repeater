/* Host test for the interface names of "ifconfig" (tcpip/os/support.c): if_indextoname() knows
 * nothing of an interface without a link address (wg0), which then takes its driver name and
 * unit. _ifp_name is cut from the source by tools/test_wifi_ui.py and pasted at IMPLEMENTATION. */
#include <assert.h>
#include <stdio.h>
#include <string.h>

struct ifnet { int if_index; const char *if_name; int if_unit; };

#define diag_snprintf snprintf

/* as the stack's: the buffer is left alone for an interface it does not list */
static void if_indextoname(int indx, char *buf, int len)
{
	if (indx == 1)
		snprintf(buf, len, "eth0");
}

/* IMPLEMENTATION */

int main(void)
{
	struct ifnet eth = { 1, "eth", 0 }, wg = { 5, "wg", 0 }, other = { 7, "lo", 3 };
	char name[64];

	memset(name, 'x', sizeof name);
	_ifp_name(&eth, name, sizeof name);
	assert(!strcmp(name, "eth0"));
	_ifp_name(&wg, name, sizeof name);
	assert(!strcmp(name, "wg0"));
	_ifp_name(&other, name, sizeof name);
	assert(!strcmp(name, "lo3"));
	puts("PASS: ifconfig and the route tree name wg0");
	return 0;
}
