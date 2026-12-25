/* Host test of DHCPD_WriteDynLeases (dhcpd/src/dynamic_leases.c): the saved leases take at most
 * DHCPD_SAVED_BYTES of the settings list, numbered without holes. The functions are cut from the
 * source by tools/test_wifi_ui.py and pasted at IMPLEMENTATION, the limit at LIMIT. */
#include <assert.h>
#include <stdio.h>
#include <string.h>

/* LIMIT */

#define CFG_LAN_DHCPD_DLEASE 0
#define CFG_NO_EVENT 0
#define SHOW_DYNAMIC 1
#define SHOW_NEWEST 2
typedef void pfun1(char *fmt, ...);

static char list[256][128];	/* entry n of the key */
static int leases, hostlen;

static int CFG_set(int id, void *val) { strcpy(list[id], val); return 1; }
static int CFG_del(int id) { list[id][0] = 0; return 0; }
static int CFG_get_strn(int id, char *buf, int size) { if (!list[id][0]) return -1; snprintf(buf, size, "%s", list[id]); return 0; }
static void CFG_commit(int ev) { }
static int DHCPD_dumplease(pfun1 *dentry, int option, void *arg)
{
	char buf[128];
	int i;

	for (i = 1; i <= leases; i++) {
		/* the last one is short: it would still fit, but no hole may precede it */
		memset(buf, 'h', sizeof buf);
		buf[i == leases ? 1 : hostlen] = 0;
		((void (*)(char *, int, void *))dentry)(buf, i, arg);
	}
	return leases;
}

/* IMPLEMENTATION */

static int saved(void)
{
	int i, n = 0, bytes = 0, end = 0;

	for (i = 1; i < 256; i++) {
		if (!list[i][0]) {
			end = 1;
			continue;
		}
		assert(!end);
		n = i;
		bytes += 8 + ((strlen(list[i]) + 4) & ~3);
	}
	assert(bytes <= DHCPD_SAVED_BYTES);
	return n;
}

int main(void)
{
	int most = DHCPD_SAVED_BYTES / 112;	/* 100 characters: 112 bytes each */

	hostlen = 60;
	leases = 64;
	DHCPD_WriteDynLeases();
	assert(saved() == 64);
	hostlen = 100;
	DHCPD_WriteDynLeases();
	assert(saved() == most && most < 63);
	leases = 3;
	DHCPD_WriteDynLeases();
	assert(saved() == 3);
	puts("PASS: DHCP server: saved leases within their share of the settings list");
	return 0;
}
