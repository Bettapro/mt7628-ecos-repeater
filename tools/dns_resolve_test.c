/* Host test of dns_resolve (crypto/util.c): the next DNS server after a silence, the total
 * wait within the budget of one SNTP attempt. Built with util.c; the sys.h calls are stubs
 * with their own clock. */
#include <arpa/inet.h>
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <sys/time.h>
#include "util.h"
#include "wg_sntp_budget.h"

/* per server: 0 silent, 1 answers, 2 refuses, 3 answers without an address */
static int server[3], servers;
static int waited, rcv_s, asked_n, asked[8], last;
static unsigned char query[300];
static size_t query_len;

int x_dns_server(int i, uint8_t ip[4])
{
	if (i >= servers) return -1;
	ip[0] = 192, ip[1] = 0, ip[2] = 2, ip[3] = (uint8_t)i;
	return 0;
}
long x_socket(int d, int t, int p) { (void)d; (void)t; (void)p; return 5; }
long x_setsockopt(int fd, int level, int opt, const void *v, unsigned len)
{
	(void)fd; (void)level; (void)len;
	if (opt == SO_RCVTIMEO) rcv_s = (int)*(const long *)v;
	return 0;
}
long x_sendto(int fd, const void *b, size_t n, const struct sockaddr_in *a)
{
	(void)fd;
	last = ntohl(a->sin_addr.s_addr) & 255;
	asked[asked_n++] = last;
	memcpy(query, b, n);
	query_len = n;
	return (long)n;
}
long x_recv(int fd, void *b, size_t n, int flags)
{
	static const unsigned char answer[16] = { 0xc0, 12, 0, 1, 0, 1, 0, 0, 0, 60, 0, 4, 203, 0, 113, 7 };
	uint8_t *r = b;
	(void)fd; (void)n; (void)flags;
	if (!server[last]) {
		waited += rcv_s;
		return -EAGAIN;
	}
	memcpy(r, query, query_len);
	r[2] = 0x81;
	r[3] = server[last] == 2 ? 0x82 : 0x80;
	if (server[last] != 1) return (long)query_len;
	r[7] = 1;
	memcpy(r + query_len, answer, sizeof answer);
	return (long)(query_len + sizeof answer);
}
long x_getrandom(void *b, size_t n) { memset(b, 0x5a, n); return (long)n; }
long x_close(int fd) { (void)fd; return 0; }
long x_open(const char *p) { (void)p; return -ENOENT; }
long x_read(int fd, void *b, size_t n) { (void)fd; (void)b; (void)n; return -1; }
long x_write(int fd, const void *b, size_t n) { (void)fd; (void)b; (void)n; return -1; }
long x_connect(int fd, const struct sockaddr_in *a) { (void)fd; (void)a; return -1; }
long x_now(void) { return 0; }

static int resolve(int count, int s0, int s1, int s2)
{
	uint8_t ip[4] = { 0 };
	int r;
	servers = count; server[0] = s0; server[1] = s1; server[2] = s2;
	waited = asked_n = 0;
	r = dns_resolve("peer.example", ip);
	assert(r || (ip[0] == 203 && ip[3] == 7));
	assert(waited * WG_SNTP_TICKS_PER_S <= WG_SNTP_BUDGET_TICKS);
	return r;
}

int main(void)
{
	/* the first answers: nothing else is asked */
	assert(!resolve(2, 1, 1, 0) && asked_n == 1 && asked[0] == 0);
	/* the first silent or refusing: the second one */
	assert(!resolve(2, 0, 1, 0) && asked_n == 2 && asked[1] == 1 && waited == 2);
	assert(!resolve(2, 2, 1, 0) && asked_n == 2 && asked[1] == 1);
	assert(!resolve(3, 0, 0, 1) && asked_n == 3 && asked[2] == 2);
	/* all silent: three waits in turns, then give up */
	assert(resolve(2, 0, 0, 0) && asked_n == 3 && asked[2] == 0 && waited == 6);
	assert(resolve(1, 0, 0, 0) && asked_n == 3);
	/* "no such address" is an answer: no other server is asked */
	assert(resolve(2, 3, 1, 0) && asked_n == 1);
	/* an address needs no server */
	{
		uint8_t ip[4];
		asked_n = 0;
		assert(!dns_resolve("198.51.100.9", ip) && ip[3] == 9 && !asked_n);
	}
	puts("PASS: DNS lookup tries the next server, within the SNTP budget");
	return 0;
}
