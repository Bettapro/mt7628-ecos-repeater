/* Host test for the send failure message of dhcps_reply (dhcpd/src/dhcps_net.c, B46):
 * LIB_etherpacket_send returns true on success, so the message must be printed when it returns 0
 * and only then. The block that sends the packet is cut from the source by tools/test_wifi_ui.py
 * and pasted at IMPLEMENTATION; the network calls are stubs. */
#include <arpa/inet.h>
#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

struct ifnet { int unused; };
struct net { const char *ifname; };

static int stub_rc;
static int diag_calls;
static char diag_text[200];

static int LIB_etherpacket_send(struct ifnet *ifp, void *m, unsigned char *dst_hwaddr, char *data, int len)
{
	(void)ifp; (void)m; (void)dst_hwaddr; (void)data; (void)len;
	return stub_rc;
}

static void diag_printf(const char *fmt, ...)
{
	va_list ap;

	va_start(ap, fmt);
	vsnprintf(diag_text, sizeof(diag_text), fmt, ap);
	va_end(ap);
	diag_calls++;
}

static void send_block(struct ifnet *out, struct net *n, unsigned char *dst_mac, int type, unsigned long yiaddr)
{
	char p[300];

	memset(p, 0, sizeof p);
/* IMPLEMENTATION */
}

int main(void)
{
	struct ifnet ifp;
	struct net n = { "br0" };
	unsigned char mac[6] = { 0xff, 0xff, 0xff, 0xff, 0xff, 0xff };

	stub_rc = 1;
	send_block(&ifp, &n, mac, 5, htonl(0x0a000002));
	assert(diag_calls == 0);	/* sent: no message */
	stub_rc = 0;
	send_block(&ifp, &n, mac, 5, htonl(0x0a000002));
	assert(diag_calls == 1);
	assert(strstr(diag_text, "dhcps br0: send of type 5 to 10.0.0.2 failed"));
	puts("PASS: dhcps send failure message");
	return 0;
}
