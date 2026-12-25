/* Host test of the DHCP client's parsing: dhcpc_rcv (dhcpc/src/packet.c) and dhcpc_get_option
 * (dhcpc/src/options.c), cut from the sources by tools/test_wifi_ui.py and pasted at RCV and
 * OPTIONS. Built with -m32: dhcpc_rcv returns a pointer as an int. */
#include <assert.h>
#include <arpa/inet.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/time.h>

struct ip { unsigned char ip_hl, tos; unsigned short len, id, ip_off; unsigned char ttl, p; unsigned short ip_sum; unsigned int src, dst; };
struct udphdr { unsigned short uh_sport, uh_dport, uh_ulen, uh_sum; };
struct ipovly { unsigned char ih_x1[9], ih_pr; unsigned short ih_len; };
#define IP_OFFMASK 0x1fff
struct mbuf { char *data; };
#define mtod(m, t) ((t)(m)->data)
struct pktsocket;
struct rcv_info { struct mbuf *m; int len; char *buf; };

static struct rcv_info *queued;
static int summed, freed;
static struct rcv_info *LIB_pktsocket_deQ(struct pktsocket *s, struct timeval *tv) { return queued; }
static unsigned short checksum(short *p, int len) { return 0; }
static int in_cksum(struct mbuf *m, int len) { assert(len >= 0); summed++; return 0; }
static void m_freem(struct mbuf *m) { freed++; }

/* RCV */

struct dhcpc { unsigned char sname[64], file[128], options[308]; };
#define OPTION_FIELD 0
#define FILE_FIELD 1
#define SNAME_FIELD 2
#define OPT_CODE 0
#define OPT_LEN 1
#define OPT_DATA 2
#define DHCP_PADDING 0
#define DHCP_OPTION_OVER 0x34
#define DHCP_END 255
#define DHCPD_DIAG(...) ((void)0)

/* OPTIONS */

/* a datagram of total bytes (20 of IP header), the UDP header saying ulen */
static int receive(int total, int ulen)
{
	static char data[64];
	struct mbuf m = { data };
	struct ip *ip = (struct ip *)data;
	struct udphdr *udp = (struct udphdr *)(data + 20);
	int rc;

	memset(data, 0, sizeof data);
	ip->ip_hl = 5;
	udp->uh_ulen = htons(ulen);
	udp->uh_sum = 1;
	queued = malloc(sizeof *queued);
	queued->m = &m;
	queued->len = total;
	rc = dhcpc_rcv(0, 0);
	if (rc != -1) {
		assert(queued->len == total - 28);
		free(queued);
	}
	return rc;
}

int main(void)
{
	static struct dhcpc *p;
	unsigned char v[4];
	unsigned char *o;

	assert(receive(48, 28) != -1 && summed == 1);
	assert(receive(28, 8) != -1);
	/* a UDP length below its own header */
	assert(receive(24, 4) == -1 && receive(20, 0) == -1 && summed == 2 && freed == 2);

	/* the packet is the last thing of its block: the sanitizer sees a read past the options */
	p = calloc(1, sizeof *p);
	/* a code in the last byte has no length byte */
	p->options[307] = 6;
	assert(!dhcpc_get_option(p, 6, 0, 0) && !dhcpc_get_option(p, 51, 0, 0));
	memset(p, 0, sizeof *p);
	/* option overload: the value says where to go on, the next option is found after it */
	o = p->options;
	memcpy(o, "\x35\x01\x02\x34\x01\x01\x36\x00\x33\x04\x00\x00\x0e\x10\xff", 15);
	memcpy(p->file, "\x0f\x02" "ab" "\xff", 5);
	assert(dhcpc_get_option(p, 0x33, 4, v) && !memcmp(v, "\x00\x00\x0e\x10", 4));
	assert(dhcpc_get_option(p, 0x0f, 4, v) && !memcmp(v, "ab", 2));
	free(p);
	puts("PASS: DHCP client: short datagrams refused, options read inside their fields");
	return 0;
}
