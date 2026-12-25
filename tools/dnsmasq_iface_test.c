/* Host test of the DNS relay's sockets (dnsmasq/src/dnsmasq_lib.c): one per address of the
 * device, never more than the table holds. interfaceGet and the value of MAXRECVINFACE are cut
 * from the sources by tools/test_wifi_ui.py and pasted at IMPLEMENTATION and LIMIT; built
 * with AddressSanitizer, which sees a write past recv_infaces. */
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* LIMIT */

/* the BSD structures of the target */
struct sockaddr { unsigned char sa_len, sa_family; char sa_data[14]; };
struct in_addr { unsigned int s_addr; };
struct sockaddr_in { unsigned char sin_len, sin_family; unsigned short sin_port; struct in_addr sin_addr; char sin_zero[8]; };
typedef union { struct sockaddr sa; struct sockaddr_in in; } MYSOCKADDR;
struct ifreq { char ifr_name[16]; struct sockaddr ifr_addr; };
struct ifconf { int ifc_len; union { char *ifc_buf; struct ifreq *ifc_req; }; };
typedef struct { MYSOCKADDR addr; int fd; int valid; } IFENTRY;

#define AF_INET 2
#define SOCK_DGRAM 2
#define SOL_SOCKET 1
#define SO_REUSEADDR 4
#define SIOCGIFCONF 1
#define sa_len(a) sizeof((a)->in)
#define htons(x) (x)
#define ntohs(x) (x)

IFENTRY recv_infaces[MAXRECVINFACE];
int recv_infaces_num;

static int addresses, fds, open_fds, binds, refused;

static int socket(int d, int t, int p) { (void)d; (void)t; (void)p; open_fds++; return ++fds; }
static int close(int fd) { (void)fd; open_fds--; return 0; }
static int setsockopt(int fd, int l, int o, const void *v, int n) { (void)fd; (void)l; (void)o; (void)v; (void)n; return 0; }
static int bind(int fd, const struct sockaddr *a, int n) { (void)fd; (void)a; (void)n; binds++; return 0; }
static char *inet_ntoa(struct in_addr a) { static char s[16]; snprintf(s, sizeof s, "%u", a.s_addr); return s; }
static int ioctl(int fd, int what, struct ifconf *c)
{
	int i, n = c->ifc_len / sizeof(struct ifreq);

	(void)fd; (void)what;
	if (n > addresses)
		n = addresses;
	for (i = 0; i < n; i++) {
		struct sockaddr_in in;

		memset(&c->ifc_req[i], 0, sizeof c->ifc_req[i]);
		strcpy(c->ifc_req[i].ifr_name, "ra0");
		memset(&in, 0, sizeof in);
		in.sin_len = sizeof in;
		in.sin_family = AF_INET;
		in.sin_addr.s_addr = i + 1;
		memcpy(&c->ifc_req[i].ifr_addr, &in, sizeof in);
	}
	c->ifc_len = n * sizeof(struct ifreq);
	return 0;
}
static void diag_printf(const char *fmt, ...) { if (strstr(fmt, "no DNS relay on")) refused++; }

/* IMPLEMENTATION */

static void relay(int n)
{
	int i;

	addresses = n;
	open_fds = binds = refused = 0;
	for (i = 0; i < MAXRECVINFACE; i++)	/* stopped before: nothing left to close */
		recv_infaces[i].fd = 0;
	assert(interfaceGet(53) == 0);
}

int main(void)
{
	int i;

	/* loopback, LAN, WAN, wg0, six NAT networks and the rescue address: all served */
	relay(11);
	assert(recv_infaces_num == 11 && binds == 11 && open_fds == 11 && !refused);
	/* more than the table holds: the first ones are served, the others are not bound */
	relay(MAXRECVINFACE + 8);
	assert(recv_infaces_num == MAXRECVINFACE && binds == MAXRECVINFACE && open_fds == MAXRECVINFACE && refused == 1);
	for (i = 0; i < MAXRECVINFACE; i++)
		assert(recv_infaces[i].valid && recv_infaces[i].addr.in.sin_addr.s_addr == (unsigned)i + 1);
	puts("PASS: DNS relay: one socket for each address, none past the table");
	return 0;
}
