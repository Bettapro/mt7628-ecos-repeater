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

/* option 6 of a reply: both upstream servers, or the one set for the network */
#define DHCP_END 0xff
#define DHCP_PADDING 0
#define DHCP_DNS_SERVER 6
#define OPT_CODE 0
#define OPT_LEN 1
#define OPT_DATA 2
#define DHCPD_DIAG(...) ((void)0)
struct dns_net { unsigned long dns, dns2; };
struct dhcpd { unsigned char options[308]; };
static unsigned int upstream[2];
/* net_extra.c, with the address type of the target (32 bits) */
static unsigned long net_extra_dns(void) { return upstream[0]; }
static unsigned long DNS_group_get(int i) { return upstream[i]; }
/* DNS2 */

/* ADD_OPTION */

static int dns_option(struct dns_net *n, unsigned char *out)
{
	struct dhcpd reply, *d = &reply;
	int len;

	memset(&reply, 0, sizeof reply);
	d->options[0] = DHCP_END;
/* DNS_BLOCK */
	if (d->options[0] == DHCP_END)
		return 0;
	assert(d->options[0] == DHCP_DNS_SERVER);
	len = d->options[1];
	assert(d->options[2 + len] == DHCP_END);
	memcpy(out, d->options + 2, len);
	return len;
}

static void test_dns_option(void)
{
	struct dns_net upstream_net = { 0 }, fixed = { 0 };
	unsigned char got[16];
	unsigned int a = inet_addr("10.0.1.53"), b = inet_addr("10.0.1.54"), c = inet_addr("1.1.1.1");

	assert(dns_option(&upstream_net, got) == 0);
	upstream[0] = a;
	assert(dns_option(&upstream_net, got) == 4 && !memcmp(got, &a, 4));
	upstream[1] = a;
	assert(dns_option(&upstream_net, got) == 4);
	upstream[1] = b;
	assert(dns_option(&upstream_net, got) == 8 && !memcmp(got, &a, 4) && !memcmp(got + 4, &b, 4));
	fixed.dns = c;
	assert(dns_option(&fixed, got) == 4 && !memcmp(got, &c, 4));
	fixed.dns2 = b;
	assert(dns_option(&fixed, got) == 8 && !memcmp(got, &c, 4) && !memcmp(got + 4, &b, 4));
}

int main(void)
{
	test_dns_option();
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
