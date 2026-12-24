/* Host test for the DNS relay (dnsmasq/src): answers from the main router's DNS server to the
 * client, over real UDP sockets on 127.0.0.1. tools/test_wifi_ui.py writes dnsmasq_parts.h
 * (functions of dnsmasq_lib.c) and dnsmasq_recv.h (the receive step of the loop in dnsmasq.c). */
#include <arpa/inet.h>
#include <arpa/nameser.h>
#include <arpa/nameser_compat.h>
#include <assert.h>
#include <ctype.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#undef PACKETSZ
#undef MAXDNAME
#undef RRFIXEDSZ
#define PACKETSZ 512
#define MAXDNAME 1025
#define RRFIXEDSZ 10
#define DNS_DBGPRINT(level, fmt, args...) do { } while (0)
typedef HEADER DNSHEADER;
typedef union { struct sockaddr sa; struct sockaddr_in in; } MYSOCKADDR;
typedef struct { MYSOCKADDR addr; int fd; char *domain; } DNSSERVER;
typedef struct forwardEntry {
	DNSSERVER *forwardto;
	MYSOCKADDR queryaddr;
	int fd;
	char dnsname[256];
	unsigned short oid, nid;
} FORWARDENTRY;
static FORWARDENTRY entry;
static FORWARDENTRY *forwardEntryfind(unsigned short id, MYSOCKADDR *addr, char *name)
{
	(void)addr; (void)name;
	return entry.nid && entry.nid == id ? &entry : NULL;
}
static int sa_len(MYSOCKADDR *a) { return sizeof(a->in); }
#include "dnsmasq_parts.h"

static DNSSERVER dns_servers[1];
static void relay_step(void)
{
	/* guard: nothing may be written past the relay's buffer */
	struct { char packet[PACKETSZ+MAXDNAME+RRFIXEDSZ]; unsigned char guard[64]; } b;
	#define packet b.packet
	DNSSERVER *new_active_srv;
	time_t now = 0;
	int i = 0, recv_len;
	size_t k;
	memset(b.guard, 0xa5, sizeof b.guard);
#include "dnsmasq_recv.h"
	#undef packet
	(void)new_active_srv;
	for (k = 0; k < sizeof b.guard; k++) assert(b.guard[k] == 0xa5);
}

static int udp(struct sockaddr_in *a)
{
	socklen_t l = sizeof *a;
	struct timeval tv = {2, 0};
	int s = socket(AF_INET, SOCK_DGRAM, 0);
	memset(a, 0, sizeof *a);
	a->sin_family = AF_INET;
	a->sin_addr.s_addr = htonl(INADDR_LOOPBACK);
	assert(s >= 0 && !bind(s, (struct sockaddr *)a, sizeof *a) && !getsockname(s, (struct sockaddr *)a, &l));
	setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
	return s;
}

static const unsigned char question[] = "\3www\7example\3com\0\0\1\0\1";	/* + the final 0 of the string */
#define QLEN ((int)sizeof question - 1)

/* one answer of len bytes through the relay; returns what the client gets */
static int ask(int len, unsigned char *got, int max, unsigned char *sent)
{
	struct sockaddr_in up, client, server;
	int s = udp(&server), c = udp(&client), n, i;
	HEADER *h = (HEADER *)sent;
	dns_servers[0].fd = udp(&up);
	entry.forwardto = &dns_servers[0];
	entry.queryaddr.in = client;
	entry.fd = dns_servers[0].fd;
	entry.oid = 0x1234; entry.nid = 0x4321;
	for (i = 0; i < len; i++) sent[i] = (unsigned char)(i * 7);
	memset(h, 0, sizeof *h);
	h->id = htons(0x4321); h->qr = 1; h->rcode = NOERROR;
	h->qdcount = htons(1); h->ancount = htons(9); h->nscount = htons(2); h->arcount = htons(1);
	memcpy(sent + sizeof *h, question, QLEN);
	assert(sendto(s, sent, len, 0, (struct sockaddr *)&up, sizeof up) == len);
	relay_step();
	n = recv(c, got, max, 0);
	close(s); close(c); close(dns_servers[0].fd);
	return n;
}

static char cfg_name[256], cfg_domain[256];
static struct { char domain[256], after[8]; } domain_buf;
#define local_domain domain_buf.domain
#define guard domain_buf.after
#define CFG_SYS_NAME cfg_name
#define CFG_SYS_DOMAIN cfg_domain
#define CFG_get_str(id, v) strcpy(v, id)
#include "dnsmasq_domain.h"

int main(void)
{
	static unsigned char sent[4096], got[4096];
	static const int whole[] = {512, 513, 1200, 1232, 1546};
	static const int cut[] = {1547, 1548, 4000};
	HEADER *h = (HEADER *)got;
	unsigned int i;
	int n;

	for (i = 0; i < sizeof whole / sizeof *whole; i++) {
		n = ask(whole[i], got, sizeof got, sent);
		assert(n == whole[i] && ntohs(h->id) == 0x1234 && !h->tc && ntohs(h->ancount) == 9);
		assert(!memcmp(got + 2, sent + 2, n - 2));
	}
	for (i = 0; i < sizeof cut / sizeof *cut; i++) {
		n = ask(cut[i], got, sizeof got, sent);
		assert(n == (int)sizeof(HEADER) + QLEN && ntohs(h->id) == 0x1234 && h->tc && h->qr);
		assert(ntohs(h->qdcount) == 1 && !h->ancount && !h->nscount && !h->arcount);
		assert(!memcmp(got + sizeof(HEADER), question, QLEN));
	}
	/* a question that runs past the buffer: header only */
	{
		unsigned char bad[600];
		memset(bad, 63, sizeof bad);
		h = (HEADER *)bad; h->qdcount = htons(1);
		assert(dnsMasqtruncate(h, sizeof bad) == (int)sizeof(HEADER) && h->tc && !h->qdcount);
	}
	/* a name longer than dnsname of the forward entry is refused, one that fits is read */
	{
		unsigned char q[512], *p;
		char name[MAXDNAME];
		int labels;
		for (labels = 3; labels <= 5; labels++) {
			memset(name, 0, sizeof name);
			memset(q, 'a', sizeof q);
			for (n = 0; n < labels; n++) q[sizeof(HEADER) + n * 64] = 63;
			q[sizeof(HEADER) + labels * 64] = 0;
			p = q + sizeof(HEADER);
			n = msgParsename((DNSHEADER *)q, sizeof q, &p, name, 1);
			assert(!!n == (labels < 4) && strlen(name) < sizeof entry.dnsname);
		}
	}
	/* the root name (dig . NS): empty, nothing written before the buffer */
	{
		unsigned char q[sizeof(HEADER) + 5] = {0}, *p = q + sizeof(HEADER);
		char room[8] = "xxxxxxx";
		assert(msgParsename((DNSHEADER *)q, sizeof q, &p, room + 4, 1) && !strcmp(room, "xxxx") && p == q + sizeof(HEADER) + 1);
	}
	/* name and domain of the unit: the longest pair that fits, and one more */
	memset(cfg_name, 'n', 100); memset(cfg_domain, 'd', 154);
	get_localdomain(0);
	assert(strlen(local_domain) == 255 && !guard[0]);
	cfg_domain[154] = 'd';
	get_localdomain(0);
	assert(!local_domain[0] && !guard[0]);
	puts("PASS: DNS relay: answers of 512, 1200 and 1546 bytes whole, longer ones cut to the question with TC, long names refused");
	return 0;
}
