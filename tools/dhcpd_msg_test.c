/* Host test of the main DHCP server: dispatch on the message type (option 53), the host name
 * stored in a lease (option 12) and the saved dynamic leases read back. struct dhcpd and the functions under test are cut from the sources
 * by tools/test_wifi_ui.py and pasted at IMPLEMENTATION; the rest are stubs. */
#include <arpa/inet.h>
#include <assert.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <leases.h>
#include <lease_name.h>

#define hostname "ecos.host"	/* as in tcpip/include/sys/param.h */
#define DHCPD_DIAG(...) ((void)0)
#define OPTION_FIELD 0
#define FILE_FIELD 1
#define SNAME_FIELD 2
#define OPT_CODE 0
#define OPT_LEN 1
#define OPT_DATA 2
#define DHCP_PADDING 0x00
#define DHCP_HOST_NAME 0x0c
#define DHCP_LEASE_TIME 0x33
#define DHCP_OPTION_OVER 0x34
#define DHCP_MESSAGE_TYPE 0x35
#define DHCP_END 0xff
#define DHCPACK 5

typedef void pfun1(char *, int, void *);
struct dhcpd;
struct dhcpInfo;
static struct { uint32_t lease, min_lease; unsigned int max_leases; } server_config = { 3600, 60, 4 };
static struct dhcpOfferedAddr leases[80];
static int handled[9];

static void discover(void *p) { (void)p; handled[1]++; }
static void request(void *p) { (void)p; handled[3]++; }
static void decline(void *p) { (void)p; handled[4]++; }
static void release(void *p) { (void)p; handled[7]++; }
static void inform(void *p) { (void)p; handled[8]++; }

static uint32_t GMTtime(void *p) { (void)p; return 1000; }
static void cyg_thread_delay(int t) { (void)t; }
static char *ether_ntoa(const void *a)
{
	static char s[18];
	const unsigned char *m = a;

	sprintf(s, "%02x:%02x:%02x:%02x:%02x:%02x", m[0], m[1], m[2], m[3], m[4], m[5]);
	return s;
}
struct ether_addr;

struct dhcpOfferedAddr *DHCPD_FindLeaseByChaddr(unsigned char *chaddr)
{
	int i;

	for (i = 0; i < (int)server_config.max_leases; i++)
		if (!memcmp(leases[i].chaddr, chaddr, 6))
			return &leases[i];
	return NULL;
}
struct dhcpOfferedAddr *DHCPD_OldestExpiredLease(void)
{
	static unsigned char none[6];

	return DHCPD_FindLeaseByChaddr(none);
}
int DHCPD_LeaseExpired(struct dhcpOfferedAddr *lease) { (void)lease; return 0; }

/* configuration list: the saved dynamic leases, entry 1 onwards */
#define CFG_LAN_DHCPD_DLEASE 0
#define CFG_NO_EVENT 0
static char cfg[128][200];
static __attribute__((unused)) int CFG_get(int id, void *val)	/* unbounded read, not used by the sources */
{
	if (!cfg[id][0])
		return -1;
	strcpy(val, cfg[id]);
	return 0;
}
static int CFG_get_strn(int id, char *val, int sz)
{
	if (!cfg[id][0])
		return -1;
	snprintf(val, sz, "%s", cfg[id]);
	return 0;
}
static int CFG_set(int id, const char *val) { strcpy(cfg[id], val); return 1; }
static void CFG_del(int id) { cfg[id][0] = '\0'; }
static void CFG_commit(int event) { (void)event; }
static void diag_printf(const char *fmt, ...) { (void)fmt; }
static int ether_aton_r(const char *s, char *mac)
{
	unsigned int b[6];
	int i;

	if (sscanf(s, "%x:%x:%x:%x:%x:%x", &b[0], &b[1], &b[2], &b[3], &b[4], &b[5]) != 6)
		return 0;
	for (i = 0; i < 6; i++)
		mac[i] = (char)b[i];
	return 1;
}

/* IMPLEMENTATION */

static void add_replys(struct dhcpd *packet, uint32_t t) { (void)packet; (void)t; }
static void make_dhcpd_packet(struct dhcpd *packet, struct dhcpd *old, int type)
{
	(void)old; (void)type;
	memset(packet, 0, sizeof *packet);
}
int DHCPD_SendPacket(struct dhcpd *payload, int force_broadcast, int txifp)
{
	(void)payload; (void)force_broadcast; (void)txifp;
	return 0;
}

/* SEND_ACK */

static struct dhcpInfo info;

static void message(const unsigned char *options, int len)
{
	memset(&info, 0, sizeof info);
	memcpy(info.payload.options, options, len);
}

static void check_type(int type, int expected_handler)
{
	unsigned char o[] = { DHCP_MESSAGE_TYPE, 1, 0, DHCP_END };
	int i, total = 0;

	o[2] = (unsigned char)type;
	message(o, sizeof o);
	memset(handled, 0, sizeof handled);
	dhcpd_dispatch(dhcpd_message_type(&info.payload), &info);
	for (i = 0; i < 9; i++)
		total += handled[i];
	assert(total == (expected_handler ? 1 : 0));
	assert(!expected_handler || handled[expected_handler] == 1);
}

static char listed[255];
static void entry(char *buf, int id, void *arg)
{
	(void)id; (void)arg;
	assert(strlen(buf) < 100);	/* lease_str of dynamic_leases.c */
	strcpy(listed, buf);
}

/* ACK for a request whose option 12 is name; returns the stored name */
static const char *ack_name(const char *name)
{
	unsigned char o[308];
	struct in_addr a;
	int len = (int)strlen(name);

	o[0] = DHCP_HOST_NAME;
	o[1] = (unsigned char)len;
	memcpy(o + 2, name, len);
	o[2 + len] = DHCP_END;
	message(o, len + 3);
	memcpy(info.payload.chaddr, "\x02\x00\x00\x00\x00\x01", 6);
	a.s_addr = inet_addr("192.168.1.100");
	send_ack(&info, a);
	assert(leases[0]._hostname);
	DHCPD_dumplease(entry, SHOW_DYNAMIC, NULL);
	return (const char *)leases[0]._hostname;
}

static void flush(void)
{
	int i;

	for (i = 0; i < (int)server_config.max_leases; i++)
		DHCPD_FlushLeaseEntry(&leases[i]);
}

static void add(int n, const char *name)
{
	unsigned char mac[6] = { 2, 0, 0, 0, 0, 0 };
	struct in_addr a;

	mac[5] = (unsigned char)n;
	a.s_addr = htonl(0xc0a80164 + n);
	assert(DHCPD_AddLease(mac, a, 100 * n, (unsigned char *)name, 0));
}

static void check(int i, int n, const char *name)
{
	assert(leases[i].chaddr[0] == 2 && leases[i].chaddr[5] == n);
	assert(leases[i].yiaddr.s_addr == htonl(0xc0a80164 + n));
	assert(leases[i].expires == 1000u + 100 * n);
	assert(leases[i].flag == DYNAMICL);
	assert(!strcmp((const char *)leases[i]._hostname, name));
}

/* leases written, the table lost as at a reboot, read back */
static void round_trip(int count, const char *const *names)
{
	int i;

	flush();
	for (i = 0; i < count; i++)
		add(i + 1, names[i]);
	DHCPD_WriteDynLeases();
	flush();
	DHCPD_LoadDynLeases();
	for (i = 0; i < count; i++)
		check(i, i + 1, names[i]);
	for (; i < 4; i++)
		assert(!leases[i].yiaddr.s_addr);
}

static void saved_leases(void)
{
	static const char *const names[] = { "bob", "abcdefghijklmnopqrstuvwxyz012345", "" };
	static const char *const bad[] = {
		"bob;192.168.1.101;02:00:00:00:00:01;0;1100",
		"'bob;192.168.1.101;02:00:00:00:00:01;0;1100",
		"'bob;192.168.1.101;02:00:00:00:00:01'",
		",\n'",
		"'"
	};
	unsigned int i;

	assert(strlen(names[1]) == DHCPD_NAME_MAX);
	round_trip(3, names);
	assert(!strncmp(cfg[1], "'bob;", 5) && !strncmp(cfg[2], ",\n'", 3));
	round_trip(2, names);
	assert(!cfg[3][0]);
	round_trip(1, names);
	assert(!cfg[2][0]);
	round_trip(1, names + 1);
	round_trip(1, names + 2);

	/* a malformed or too long entry is skipped, the others are read */
	for (i = 0; i <= sizeof(bad) / sizeof(bad[0]); i++)
	{
		memset(cfg, 0, sizeof cfg);
		if (i < sizeof(bad) / sizeof(bad[0]))
			strcpy(cfg[1], bad[i]);
		else
		{
			cfg[1][0] = '\'';
			memset(cfg[1] + 1, 'n', 150);
			strcpy(cfg[1] + 151, ";192.168.1.101;02:00:00:00:00:01;0;1100'");
		}
		strcpy(cfg[2], ",\n'eve;192.168.1.102;02:00:00:00:00:02;0;1200'");
		flush();
		DHCPD_LoadDynLeases();
		check(0, 2, "eve");
		assert(!leases[1].yiaddr.s_addr);
	}
	flush();
}

/* dhcpd_pickup_opt stays inside the options (heap copy: the sanitizer sees a
 * read past them) and follows the option overload */
static void option_bounds(void)
{
	/* allocated up to the last option byte, without the padding of the struct */
	size_t size = offsetof(struct dhcpd, options) + sizeof ((struct dhcpd *)0)->options;
	struct dhcpd *p = calloc(1, size);
	unsigned char v = 0;

	/* a code in the last byte has no length byte */
	p->options[307] = DHCP_MESSAGE_TYPE;
	assert(!dhcpd_pickup_opt(p, DHCP_MESSAGE_TYPE, 1, &v));
	assert(!dhcpd_pickup_opt(p, DHCP_HOST_NAME, 1, &v));
	p->options[307] = DHCP_HOST_NAME; /* skipped option, same case */
	assert(!dhcpd_pickup_opt(p, DHCP_MESSAGE_TYPE, 1, &v));

	/* overload: the value is the first data byte, the step is its length */
	memset(p, 0, size);
	p->options[0] = DHCP_OPTION_OVER; p->options[1] = 1; p->options[2] = FILE_FIELD;
	p->options[3] = DHCP_END;
	p->file[0] = DHCP_MESSAGE_TYPE; p->file[1] = 1; p->file[2] = 3; p->file[3] = DHCP_END;
	assert(dhcpd_pickup_opt(p, DHCP_MESSAGE_TYPE, 1, &v) && v == 3);
	/* an option after the overload one is still found */
	p->options[3] = DHCP_LEASE_TIME; p->options[4] = 1; p->options[5] = 9; p->options[6] = DHCP_END;
	assert(dhcpd_pickup_opt(p, DHCP_LEASE_TIME, 1, &v) && v == 9);
	/* sname only */
	memset(p, 0, size);
	p->options[0] = DHCP_OPTION_OVER; p->options[1] = 1; p->options[2] = SNAME_FIELD;
	p->options[3] = DHCP_END;
	p->sname[0] = DHCP_MESSAGE_TYPE; p->sname[1] = 1; p->sname[2] = 7; p->sname[3] = DHCP_END;
	assert(dhcpd_pickup_opt(p, DHCP_MESSAGE_TYPE, 1, &v) && v == 7);
	free(p);
}

/* more leases than are saved: the latest expiry wins, whatever the table order */
static void saved_limit(void)
{
	unsigned char mac[6] = { 2, 0, 0, 0, 0, 0 };
	struct in_addr a;
	int i, n, total;

	flush();
	server_config.max_leases = 80;
	for (i = 0; i < 70; i++)
		add(i * 37 % 70 + 1, "h");	/* 1..70, expiry 1000 + 100 n */
	for (i = 1; i <= 70; i++)	/* a longer list saved earlier */
		CFG_set(CFG_LAN_DHCPD_DLEASE + i, "stale");
	DHCPD_WriteDynLeases();
	assert(cfg[64][0] && !cfg[65][0] && !cfg[70][0]);
	assert(DHCPD_dumplease(NULL, SHOW_DYNAMIC, NULL) == 70);	/* served ones: no limit */
	flush();
	DHCPD_LoadDynLeases();
	for (n = 1; n <= 70; n++) {
		mac[5] = (unsigned char)n;
		assert(!DHCPD_FindLeaseByChaddr(mac) == (n <= 6));
	}

	/* equal expiry: still exactly the limit */
	flush();
	for (n = 1; n <= 70; n++) {
		mac[5] = (unsigned char)n;
		a.s_addr = htonl(0xc0a80164 + n);
		assert(DHCPD_AddLease(mac, a, 100, (unsigned char *)"h", 0));
	}
	DHCPD_WriteDynLeases();
	for (total = 0, i = 1; i < 128; i++)
		total += cfg[i][0] != '\0';
	assert(total == 64);
	flush();
	server_config.max_leases = 4;
}

int main(void)
{
	static const unsigned char empty[] = { DHCP_MESSAGE_TYPE, 0, DHCP_END };
	static const unsigned char none[] = { DHCP_END };
	char longname[255], expected[64];
	int i;

	check_type(1, 1);
	check_type(3, 3);
	check_type(8, 8);
	check_type(0, 0);
	check_type(2, 0);
	check_type(9, 0);
	check_type(255, 0);

	message(empty, sizeof empty);
	assert(dhcpd_message_type(&info.payload) == 0);
	memset(handled, 0, sizeof handled);
	dhcpd_dispatch(dhcpd_message_type(&info.payload), &info);
	for (i = 0; i < 9; i++)
		assert(!handled[i]);
	message(none, sizeof none);
	assert(dhcpd_message_type(&info.payload) == -1);

	assert(!strcmp(ack_name("laptop-1"), "laptop-1"));
	assert(!strncmp(listed, "'laptop-1;192.168.1.100;02:00:00:00:00:01;0;", 44));

	memset(longname, 'n', 254);
	longname[254] = '\0';
	memset(expected, 'n', DHCPD_NAME_MAX);
	expected[DHCPD_NAME_MAX] = '\0';
	assert(DHCPD_NAME_MAX == 32);
	assert(!strcmp(ack_name(longname), expected));

	assert(!strcmp(ack_name("a;b'c\"d<e>f\\g&h\ni\rj\tk\x01l\x7fm n"), "a-b-c-d-e-f-g-h-i-j-k-l-m n"));
	assert(!strcmp(ack_name("%s%n%x"), "%s%n%x"));
	assert(!strncmp(listed, "'%s%n%x;192.168.1.100;", 22));
	assert(!strcmp(ack_name(""), ""));

	saved_leases();
	saved_limit();
	option_bounds();
	puts("PASS: dhcpd message type bounds, lease host name and saved leases");
	return 0;
}
