/* Host test for init/group.c: what a controller shares, how a member applies it (only the
 * settings named by the manifest, per-network items of the driver's lists, networks without
 * gaps), the sealed messages and when a member fetches the package.
 * Built by tools/test_wifi_ui.py with -DGROUP_HOST_TEST and crypto/aead.c, crypto/blake2s.c. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "group.c"

/* ---- a settings store by name ---- */
#define STORE_MAX 160
struct store { char name[STORE_MAX][32]; char val[STORE_MAX][260]; int n, writes; };
static struct store *cur;

static int st_find(struct store *s, const char *name)
{
	int i;
	for (i = 0; i < s->n; i++)
		if (!strcmp(s->name[i], name))
			return i;
	return -1;
}
static void st_put(struct store *s, const char *name, const char *val)
{
	int i = st_find(s, name);
	if (i < 0) {
		assert(s->n < STORE_MAX);
		i = s->n++;
		snprintf(s->name[i], sizeof s->name[i], "%s", name);
	}
	snprintf(s->val[i], sizeof s->val[i], "%s", val);
}
static const char *st_get(struct store *s, const char *name)
{
	int i = st_find(s, name);
	return i < 0 ? "" : s->val[i];
}
static int get_cb(const char *name, char *val, int size)
{
	snprintf(val, size, "%s", st_get(cur, name));
	return 0;
}
static int apcli_ok;	/* the uplink may follow a shared network (test_uplink_follow) */
static int set_cb(const char *name, const char *val)
{
	assert((apcli_ok || strncmp(name, "WLN_ApCli", 9)) && strncmp(name, "SYS_GROUP_", 10) && strcmp(name, "SYS_NAME"));
	st_put(cur, name, val);
	cur->writes++;
	return 0;
}

static int build(struct store *s, const char *set, char *out)
{
	struct group_set g;
	int n;
	assert(group_set_parse(set, &g) == 0);
	cur = s;
	n = group_build(&g, get_cb, out, GROUP_BLOB_MAX);
	assert(n > 0);
	return n;
}
static void apply(struct store *s, const char *blob, int n, struct group_apply_result *r)
{
	cur = s;
	assert(group_apply(blob, n, NULL, get_cb, set_cb, r) == 0);
}
static void apply_acc(struct store *s, const char *accept, const char *blob, int n, struct group_apply_result *r)
{
	struct group_set a;
	assert(group_accept_parse(accept, &a) == 0);
	cur = s;
	assert(group_apply(blob, n, &a, get_cb, set_cb, r) == 0);
}

static void controller(struct store *c)
{
	memset(c, 0, sizeof *c);
	st_put(c, "WLN_BssidNum", "3");
	st_put(c, "WLN_SSID1", "Home");
	st_put(c, "WLN_WPAPSK1", "homepassword");
	st_put(c, "WLN_SSID2", "Office");
	st_put(c, "WLN_WPAPSK2", "officepass");
	st_put(c, "WLN_SSID3", "Guests");
	st_put(c, "WLN_WPAPSK3", "");
	st_put(c, "WLN_AuthMode", "WPA2PSK;WPA2PSK;OPEN;OPEN");
	st_put(c, "WLN_EncrypType", "AES;AES;NONE;NONE");
	st_put(c, "WLN_HideSSID", "0;0;0;0");
	st_put(c, "WLN_NoForwarding", "0;0;1;0");
	st_put(c, "SYS_NET3_IP", "10.0.3.1/24");
	st_put(c, "SYS_NET3_SCHED", "08:00-20:00");
	st_put(c, "SYS_NET_OFF", "");
	st_put(c, "SYS_WIFI_BLOCK", "aa:bb:cc:dd:ee:ff=tv");
	st_put(c, "SYS_RSSI_MIN", "-80");
	st_put(c, "SYS_FWRULE1", "on;web;tcp;net3;;;wan;;80;reject;;");
	st_put(c, "SYS_TZ_OFFSET", "EU:60");
	st_put(c, "SYS_LED", "night 22:00 07:00");
	st_put(c, "SYS_ADMPASS", "controllerpw");
	st_put(c, "SYS_USERS", "admin");
	st_put(c, "WLN_ApCliSsid", "Zyxel");
	st_put(c, "WLN_ApCliWPAPSK", "mainrouterpw");
	st_put(c, "SYS_NAME", "ctl");
	st_put(c, "SYS_PFWD1", "on;nas;tcp;8080;10.0.2.5;80");
	st_put(c, "SYS_NET3_VLAN", "30");
	st_put(c, "SYS_LED1", "37;low;uplink");
	st_put(c, "SYS_BTN1", "");
	st_put(c, "SYS_DHCP_RES1", "001122334455=10.0.0.9");
	st_put(c, "SYS_LOG_SERVER", "10.0.0.2");
	st_put(c, "SYS_REBOOT_AT", "04:00");
}

static void member(struct store *m)
{
	memset(m, 0, sizeof *m);
	st_put(m, "WLN_BssidNum", "2");
	st_put(m, "WLN_SSID1", "OldHome");
	st_put(m, "WLN_WPAPSK1", "oldpassword");
	st_put(m, "WLN_SSID2", "Kitchen");			/* the member's own network 2 */
	st_put(m, "WLN_WPAPSK2", "kitchenpass");
	st_put(m, "WLN_AuthMode", "OPEN;WPA2PSK;OPEN;OPEN");
	st_put(m, "WLN_EncrypType", "NONE;AES;NONE;NONE");
	st_put(m, "WLN_HideSSID", "0;1;0;0");
	st_put(m, "WLN_NoForwarding", "0;0;0;0");
	st_put(m, "SYS_FWRULE1", "on;local;any;net1;;;device;;;accept;;");
	st_put(m, "SYS_FWRULE2", "on;old;udp;net1;;;wan;;53;drop;;");
	st_put(m, "SYS_ADMPASS", "memberpw");
	st_put(m, "WLN_ApCliSsid", "Zyxel");
	st_put(m, "WLN_ApCliWPAPSK", "mainrouterpw");
	st_put(m, "SYS_NAME", "kitchen");
	st_put(m, "SYS_PFWD1", "");
}

static void test_set(void)
{
	struct group_set g;
	char out[96];

	assert(group_set_parse("", &g) == 0 && g.cats == (GROUP_C_WIFI | GROUP_C_CLIENTS | GROUP_C_FW | GROUP_C_TIME) && g.nets == 1);
	group_set_format(&g, out, sizeof out);
	assert(!strcmp(out, "wifi:1;clients;fw;time"));
	assert(group_set_parse("fw;wifi:3,1;admin", &g) == 0 && g.nets == 5);
	group_set_format(&g, out, sizeof out);
	assert(!strcmp(out, "wifi:1,3;fw;admin"));
	assert(group_set_parse("wifi", &g) == 0 && g.cats == GROUP_C_WIFI && g.nets == 1);
	assert(group_set_parse("none", &g) == 0 && g.cats == 0);
	group_set_format(&g, out, sizeof out);
	assert(!strcmp(out, "none"));
	assert(group_set_parse("wifi:", &g) == -1);
	assert(group_set_parse("wifi:8", &g) == -1);
	assert(group_set_parse("wifi:1,,2", &g) == -1);
	assert(group_set_parse("wifi:12", &g) == -1);
	assert(group_set_parse("uplink", &g) == -1);
	assert(group_set_parse("clients;;", &g) == 0 && g.cats == GROUP_C_CLIENTS);
	assert(grp_in_numlist("1,3", 3) && grp_in_numlist("1,3", 1) && !grp_in_numlist("1,3", 2) && !grp_in_numlist("", 1));
	/* 3.6.7 categories */
	assert(group_set_parse("maint;dhcp;time", &g) == 0 && g.cats == (GROUP_C_TIME | GROUP_C_DHCP | GROUP_C_MAINT));
	group_set_format(&g, out, sizeof out);
	assert(!strcmp(out, "time;dhcp;maint"));
	group_set_parse("wifi:1,2,3,4,5,6,7;clients;fw;time;admin;dhcp;maint", &g);
	assert(g.cats == GROUP_C_ALL && g.nets == 0x7f);
	/* what a member accepts: empty is every network and category but admin and maint (opted
	 * in by naming them), "none" nothing */
	assert(group_accept_parse("", &g) == 0 && g.cats == GROUP_C_DEFAULT_ACCEPT && g.nets == 0x7f);
	assert(!(g.cats & (GROUP_C_ADMIN | GROUP_C_MAINT)) && (g.cats & GROUP_C_WIFI) && (g.cats & GROUP_C_DHCP));
	assert(group_accept_parse("wifi:1,2,3,4,5,6,7;clients;fw;time;admin;dhcp;maint", &g) == 0 && g.cats == GROUP_C_ALL);
	assert(group_accept_parse("none", &g) == 0 && g.cats == 0);
	assert(group_accept_parse("bogus", &g) == -1);
	printf("set ok\n");
}

static void test_set_and(void)
{
	struct group_set a, b, r;
	char out[96];

	group_set_parse("wifi:1,3;fw;time", &a);
	group_set_parse("wifi:3,4;time;admin", &b);
	group_set_and(&a, &b, &r);
	group_set_format(&r, out, sizeof out);
	assert(!strcmp(out, "wifi:3;time"));
	/* no network in common: no Wi-Fi category */
	group_set_parse("wifi:2;fw", &b);
	group_set_and(&a, &b, &r);
	assert(r.cats == GROUP_C_FW && r.nets == 0);
	/* accepting everything keeps the manifest; accepting nothing leaves nothing */
	group_accept_parse("", &b);
	group_set_and(&a, &b, &r);
	assert(r.cats == a.cats && r.nets == a.nets);
	group_accept_parse("none", &b);
	group_set_and(&a, &b, &r);
	assert(r.cats == 0 && r.nets == 0);
	printf("set and ok\n");
}

static void test_build(void)
{
	static struct store c;
	static char blob[GROUP_BLOB_MAX];
	int n;

	controller(&c);
	n = build(&c, "wifi:1,3;fw", blob);
	blob[n] = 0;
	assert(!strncmp(blob, "#GROUP_SET=wifi:1,3;fw\n", 23));
	assert(strstr(blob, "\nWLN_SSID1=Home\n") && strstr(blob, "\nWLN_SSID3=Guests\n"));
	assert(!strstr(blob, "WLN_SSID2") && !strstr(blob, "SYS_NET2_"));
	assert(strstr(blob, "\nWLN_AuthMode#3=OPEN\n") && strstr(blob, "\nWLN_NoForwarding#3=1\n"));
	assert(strstr(blob, "\nNET_ON#3=1\n") && strstr(blob, "\nNET_OFF#1=0\n"));
	assert(strstr(blob, "\nSYS_NET3_IP=10.0.3.1/24\n") && !strstr(blob, "SYS_NET1_"));
	assert(strstr(blob, "\nSYS_FWRULE1=on;web;tcp;net3;;;wan;;80;reject;;\n") && strstr(blob, "\nSYS_FWRULE24=\n"));
	/* never in a package, whatever is shared */
	n = build(&c, "wifi:1,2,3,4,5,6,7;clients;fw;time;admin", blob);
	blob[n] = 0;
	assert(!strstr(blob, "ApCli") && !strstr(blob, "SYS_NAME") && !strstr(blob, "SYS_PFWD") && !strstr(blob, "SYS_GROUP"));
	assert(!strstr(blob, "SYS_NET1_") && !strstr(blob, "WG_") && !strstr(blob, "Channel") && !strstr(blob, "SYS_RESTART"));
	assert(strstr(blob, "\nSYS_ADMPASS=controllerpw\n"));
	/* VLAN of networks 2-7 with the Wi-Fi networks (never network 1); LEDs and buttons with the time */
	assert(strstr(blob, "\nSYS_NET3_VLAN=30\n") && strstr(blob, "\nSYS_NET7_VLAN=\n"));
	assert(strstr(blob, "\nSYS_LED1=37;low;uplink\n") && strstr(blob, "\nSYS_BTN_RST=\n") && strstr(blob, "\nSYS_BTN2=\n"));
	n = build(&c, "dhcp;maint", blob);
	blob[n] = 0;
	assert(!strcmp(blob, "#GROUP_SET=dhcp;maint\nSYS_DHCP_RES1=001122334455=10.0.0.9\nSYS_DHCP_RES2=\n"
			     "SYS_LOG_SERVER=10.0.0.2\nSYS_UPLINK_WD=\nSYS_TELNET_OFF=\nSYS_REBOOT_AT=04:00\n"));
	/* a line break inside a value cannot add a line */
	st_put(&c, "SYS_LED", "x\nSYS_NAME=evil");
	n = build(&c, "time", blob);
	blob[n] = 0;
	assert(strstr(blob, "SYS_LED=x SYS_NAME=evil\n"));
	/* too small a buffer */
	{
		struct group_set g;
		group_set_parse("fw", &g);
		cur = &c;
		assert(group_build(&g, get_cb, blob, 60) == -1);
	}
	printf("build ok\n");
}

static void test_apply(void)
{
	static struct store c, m;
	static char blob[GROUP_BLOB_MAX], again[GROUP_BLOB_MAX];
	struct group_apply_result r;
	int n, k;
	unsigned char h1[16], h2[16];

	controller(&c);
	member(&m);
	n = build(&c, "wifi:1,3;fw", blob);
	apply(&m, blob, n, &r);
	assert(r.changed == (GROUP_C_WIFI | GROUP_C_FW) && r.ignored == 0 && r.gap == 0);
	assert(r.got.cats == (GROUP_C_WIFI | GROUP_C_FW) && r.got.nets == 5);
	/* shared network 1 and 3 copied, the member's own network 2 kept */
	assert(!strcmp(st_get(&m, "WLN_SSID1"), "Home") && !strcmp(st_get(&m, "WLN_WPAPSK1"), "homepassword"));
	assert(!strcmp(st_get(&m, "WLN_SSID2"), "Kitchen") && !strcmp(st_get(&m, "WLN_WPAPSK2"), "kitchenpass"));
	assert(!strcmp(st_get(&m, "WLN_SSID3"), "Guests") && !strcmp(st_get(&m, "SYS_NET3_IP"), "10.0.3.1/24"));
	assert(!strcmp(st_get(&m, "WLN_AuthMode"), "WPA2PSK;WPA2PSK;OPEN;OPEN;OPEN;OPEN;OPEN"));
	assert(!strcmp(st_get(&m, "WLN_HideSSID"), "0;1;0;0"));	/* items 1 and 3 already right: not rewritten; 2 is the member's */
	assert(!strcmp(st_get(&m, "WLN_NoForwarding"), "0;0;1;0;0;0;0"));
	assert(!strcmp(st_get(&m, "WLN_BssidNum"), "3"));
	/* rules: copied, and an empty one clears the member's */
	assert(!strcmp(st_get(&m, "SYS_FWRULE1"), "on;web;tcp;net3;;;wan;;80;reject;;") && !strcmp(st_get(&m, "SYS_FWRULE2"), ""));
	/* not shared: untouched */
	assert(!strcmp(st_get(&m, "SYS_ADMPASS"), "memberpw") && !strcmp(st_get(&m, "SYS_NAME"), "kitchen"));
	assert(!strcmp(st_get(&m, "WLN_ApCliWPAPSK"), "mainrouterpw"));
	/* the member's package is now the controller's: same hash, and a second apply writes nothing */
	group_hash(blob, n, h1);
	cur = &m;
	k = group_build(&r.got, get_cb, again, sizeof again);
	group_hash(again, k, h2);
	assert(k == n && !memcmp(h1, h2, 16));
	m.writes = 0;
	apply(&m, blob, n, &r);
	assert(r.changed == 0 && m.writes == 0);
	/* a list item that is already right does not rewrite the list (4 items stay 4) */
	member(&m);
	st_put(&m, "WLN_AuthMode", "WPA2PSK;OPEN;OPEN;OPEN");
	st_put(&m, "WLN_EncrypType", "AES;NONE;NONE;NONE");
	st_put(&m, "WLN_HideSSID", "0;0;0;0");
	st_put(&m, "WLN_BssidNum", "1");
	n = build(&c, "wifi:1", blob);
	apply(&m, blob, n, &r);
	assert(!strcmp(st_get(&m, "WLN_AuthMode"), "WPA2PSK;OPEN;OPEN;OPEN"));
	/* the controller stops sharing the rules: the member keeps them */
	member(&m);
	n = build(&c, "fw", blob);
	apply(&m, blob, n, &r);
	n = build(&c, "time", blob);
	apply(&m, blob, n, &r);
	assert(r.got.cats == GROUP_C_TIME && !strcmp(st_get(&m, "SYS_FWRULE1"), "on;web;tcp;net3;;;wan;;80;reject;;"));
	assert(!strcmp(st_get(&m, "SYS_TZ_OFFSET"), "EU:60") && r.changed == GROUP_C_TIME);
	/* "none": nothing to apply */
	member(&m);
	n = build(&c, "none", blob);
	m.writes = 0;
	apply(&m, blob, n, &r);
	assert(r.got.cats == 0 && m.writes == 0);
	printf("apply ok\n");
}

static void test_outside_manifest(void)
{
	static struct store m;
	struct group_apply_result r;
	const char *evil = "#GROUP_SET=fw\nSYS_FWRULE1=on;x;tcp;net1;;;wan;;1;drop;;\nSYS_ADMPASS=stolen\n"
			   "WLN_ApCliWPAPSK=x\nSYS_GROUP_ROLE=off\nWLN_SSID1=Evil\nWLN_AuthMode#1=OPEN\nnoequals\n";

	member(&m);
	apply(&m, evil, (int)strlen(evil), &r);
	assert(r.ignored == 6 && r.changed == GROUP_C_FW);
	assert(!strcmp(st_get(&m, "SYS_ADMPASS"), "memberpw") && !strcmp(st_get(&m, "WLN_SSID1"), "OldHome"));
	assert(!strcmp(st_get(&m, "WLN_AuthMode"), "OPEN;WPA2PSK;OPEN;OPEN"));
	/* malformed packages */
	cur = &m;
	assert(group_apply("SYS_FWRULE1=x\n", 14, NULL, get_cb, set_cb, &r) == -1);
	assert(group_apply("#GROUP_SET=bogus\n", 17, NULL, get_cb, set_cb, &r) == -1);
	assert(group_apply("#GROUP_SET=\n", 12, NULL, get_cb, set_cb, &r) == -1);
	assert(group_apply("", 0, NULL, get_cb, set_cb, &r) == -1);
	printf("outside the manifest ok\n");
}

static void test_networks_on_off(void)
{
	static struct store c, m;
	static char blob[GROUP_BLOB_MAX];
	struct group_apply_result r;
	int n;

	/* shared network 3 on, the member has only network 1: 2 would need to exist first */
	controller(&c);
	member(&m);
	st_put(&m, "WLN_BssidNum", "1");
	n = build(&c, "wifi:3", blob);
	apply(&m, blob, n, &r);
	assert(!strcmp(st_get(&m, "WLN_BssidNum"), "1") && r.gap == 4);
	/* with networks 2 and 3 shared and on: both come */
	n = build(&c, "wifi:2,3", blob);
	apply(&m, blob, n, &r);
	assert(!strcmp(st_get(&m, "WLN_BssidNum"), "3") && r.gap == 0);
	/* the controller drops network 3: the member's last network goes too */
	st_put(&c, "WLN_BssidNum", "2");
	n = build(&c, "wifi:3", blob);
	apply(&m, blob, n, &r);
	assert(!strcmp(st_get(&m, "WLN_BssidNum"), "2") && r.gap == 0);
	/* shared network 2 off, the member's own network 3 on: 3 never goes off, 2 stays */
	member(&m);
	st_put(&m, "WLN_BssidNum", "3");
	st_put(&c, "WLN_BssidNum", "1");
	n = build(&c, "wifi:2", blob);
	apply(&m, blob, n, &r);
	assert(!strcmp(st_get(&m, "WLN_BssidNum"), "3") && r.gap == 2);
	/* switched off (SYS_NET_OFF) follows the shared networks only */
	controller(&c);
	member(&m);
	st_put(&c, "SYS_NET_OFF", "3");
	st_put(&m, "SYS_NET_OFF", "2");
	n = build(&c, "wifi:1,3", blob);
	apply(&m, blob, n, &r);
	assert(!strcmp(st_get(&m, "SYS_NET_OFF"), "2,3") && (r.changed & GROUP_C_NETOFF));
	st_put(&c, "SYS_NET_OFF", "");
	n = build(&c, "wifi:1,3", blob);
	apply(&m, blob, n, &r);
	assert(!strcmp(st_get(&m, "SYS_NET_OFF"), "2"));
	printf("networks on and off ok\n");
}

static void test_messages(void)
{
	unsigned char key[32], key2[32], gid[8], gid2[8], nonce[12], nonce_m[16], nonce_m2[16], hash[16], ref[16];
	unsigned char pkt[GROUP_ANN_LEN], req[GROUP_REQ_LEN], back[16], mac[6];
	static unsigned char reply[GROUP_REPLY_HDR + 5 + GROUP_BLOB_MAX + 16], copy[sizeof reply];
	struct group_announce a, b;
	const char *pkg = "#GROUP_SET=fw\nSYS_FWRULE1=x\n";
	unsigned long gen;
	char *blob, text[100];
	int n, len, cmd;

	group_key_derive("correct horse", key);
	group_key_derive("correct horse", key2);
	assert(!memcmp(key, key2, 32));
	group_key_derive("correct horsf", key2);
	assert(memcmp(key, key2, 32));
	group_gid(key, gid);
	group_gid(key2, gid2);
	assert(memcmp(gid, gid2, 8));
	memset(nonce, 7, sizeof nonce);
	memset(&a, 0, sizeof a);
	a.role = GROUP_ROLE_CONTROLLER;
	a.uplink = 2;
	a.gen = 0x01020304;
	memset(a.hash, 0xab, 16);
	memcpy(a.mac, "\x00\x11\x22\x33\x44\x55", 6);
	a.uptime = 1234;
	strcpy(a.name, "a-name-exactly-thirty-two-chars!");
	strcpy(a.fw, "3.6.7");
	a.accept_cats = GROUP_C_WIFI | GROUP_C_TIME;
	a.accept_nets = 5;
	a.flags = GROUP_F_LOCAL | GROUP_F_GAP;
	a.rssi = -67;
	a.rate = 300;
	a.clients = 4;
	a.channel = 11;
	a.cpu = 12;
	a.mem_kb = 2345;
	memcpy(a.cmd_mac, "\x02\xaa\xbb\xcc\xdd\xee", 6);
	assert(GROUP_ANN_LEN == 134);
	assert(group_announce_seal(key, gid, nonce, &a, pkt) == GROUP_ANN_LEN);
	assert(!memcmp(pkt, "LVG2", 4));
	assert(group_announce_open(key, gid, pkt, sizeof pkt, &b) == 0);
	assert(b.role == 1 && b.uplink == 2 && b.gen == 0x01020304 && b.uptime == 1234 && !memcmp(b.hash, a.hash, 16));
	assert(!memcmp(b.mac, a.mac, 6) && !strcmp(b.name, a.name) && !strcmp(b.fw, "3.6.7"));
	assert(b.accept_cats == a.accept_cats && b.accept_nets == 5 && b.flags == a.flags && b.rssi == -67 && b.rate == 300);
	assert(b.clients == 4 && b.channel == 11 && b.cpu == 12 && b.mem_kb == 2345 && !memcmp(b.cmd_mac, a.cmd_mac, 6));
	assert(group_announce_open(key2, gid, pkt, sizeof pkt, &b) == -1);	/* another passphrase */
	assert(group_announce_open(key, gid2, pkt, sizeof pkt, &b) == -1);	/* another group */
	assert(group_announce_open(key, gid, pkt, sizeof pkt - 1, &b) == -1);
	assert(group_announce_open(key, gid, pkt, 117, &b) == -1);		/* a 3.6.6 announcement */
	pkt[40] ^= 1;
	assert(group_announce_open(key, gid, pkt, sizeof pkt, &b) == -1);	/* tampered */
	/* transfer */
	memset(nonce_m, 3, sizeof nonce_m);
	memcpy(mac, "\x02\x01\x02\x03\x04\x05", 6);
	group_request(gid, nonce_m, mac, req);
	assert(GROUP_REQ_LEN == 35);
	memset(back, 0, 16);
	memset(ref, 0, 6);
	assert(group_request_check(gid, req, sizeof req, back, ref) == 0 && !memcmp(back, nonce_m, 16) && !memcmp(ref, mac, 6));
	assert(group_request_check(gid2, req, sizeof req, back, ref) == -1);
	assert(group_request_check(gid, req, 29, back, ref) == -1);		/* a 3.6.6 request */
	n = group_reply_seal(key, gid, nonce, nonce_m, 42, GROUP_CMD_RESTART, pkg, (int)strlen(pkg), reply);
	assert(n == GROUP_REPLY_HDR + 5 + (int)strlen(pkg) + 16);
	assert(group_reply_len(gid, reply) == (int)strlen(pkg) + 5 && group_reply_len(gid2, reply) == -1);
	memcpy(copy, reply, n);
	assert(group_reply_open(key, gid, nonce_m, reply, n, &gen, &cmd, &blob, &len) == 0);
	assert(gen == 42 && cmd == GROUP_CMD_RESTART && len == (int)strlen(pkg) && !memcmp(blob, pkg, len));
	/* the same answer to another request (replay, also of its command) fails, as does a wrong key */
	memcpy(reply, copy, n);
	memset(nonce_m2, 4, sizeof nonce_m2);
	assert(group_reply_open(key, gid, nonce_m2, reply, n, &gen, &cmd, &blob, &len) == -1);
	memcpy(reply, copy, n);
	assert(group_reply_open(key2, gid, nonce_m, reply, n, &gen, &cmd, &blob, &len) == -1);
	memcpy(reply, copy, n);
	assert(group_reply_open(key, gid, nonce_m, reply, n - 1, &gen, &cmd, &blob, &len) == -1);
	/* the command byte is sealed: changing it breaks the tag */
	memcpy(reply, copy, n);
	reply[GROUP_REPLY_HDR + 4] ^= 1;
	assert(group_reply_open(key, gid, nonce_m, reply, n, &gen, &cmd, &blob, &len) == -1);
	/* a reply header announcing more than a package can be is refused before reading it */
	memcpy(reply, copy, n);
	reply[24] = 0x7f;
	assert(group_reply_len(gid, reply) == -1);
	/* the package sealed in place, where grp_serve builds it */
	memcpy(reply + GROUP_REPLY_HDR + 5, pkg, strlen(pkg));
	n = group_reply_seal(key, gid, nonce, nonce_m, 7, GROUP_CMD_NONE, (char *)reply + GROUP_REPLY_HDR + 5, (int)strlen(pkg), reply);
	assert(group_reply_open(key, gid, nonce_m, reply, n, &gen, &cmd, &blob, &len) == 0);
	assert(gen == 7 && cmd == 0 && len == (int)strlen(pkg) && !memcmp(blob, pkg, len));
	/* stored generation, with and without the member's local hash */
	memset(hash, 0x5a, 16);
	group_gen_format(17, hash, NULL, text, sizeof text);
	assert(!strcmp(text, "17:5a5a5a5a5a5a5a5a5a5a5a5a5a5a5a5a"));
	memset(back, 0, 16);
	memset(ref, 9, 16);
	assert(group_gen_parse(text, &gen, back, ref) == 0 && gen == 17 && !memcmp(back, hash, 16) && !ref[0] && !ref[15]);
	assert(group_gen_parse(text, &gen, back, NULL) == 0 && gen == 17);
	memset(ref, 0xc3, 16);
	group_gen_format(18, hash, ref, text, sizeof text);
	assert(!strcmp(text, "18:5a5a5a5a5a5a5a5a5a5a5a5a5a5a5a5a:c3c3c3c3c3c3c3c3c3c3c3c3c3c3c3c3"));
	memset(ref, 0, 16);
	assert(group_gen_parse(text, &gen, back, ref) == 0 && gen == 18 && ref[0] == 0xc3 && ref[15] == 0xc3);
	assert(group_gen_parse(text, &gen, back, NULL) == 0 && gen == 18);
	assert(group_gen_parse("", &gen, back, ref) == -1 && gen == 0);
	assert(group_gen_parse("5:zz", &gen, back, ref) == -1 && gen == 0);
	assert(group_gen_parse("5", &gen, back, ref) == -1);
	assert(group_gen_parse("5:5a5a5a5a5a5a5a5a5a5a5a5a5a5a5a5a:", &gen, back, ref) == -1);
	assert(group_gen_parse("5:5a5a5a5a5a5a5a5a5a5a5a5a5a5a5a5ax", &gen, back, ref) == -1);
	printf("messages ok\n");
}

static void test_pull(void)
{
	unsigned char a[16], b[16];
	memset(a, 1, 16);
	memset(b, 2, 16);
	assert(group_should_pull(3, a, 2, a, 0, 100, 0) == 1);		/* newer generation */
	assert(group_should_pull(3, a, 3, a, 0, 100, 0) == 0);		/* in sync */
	assert(group_should_pull(3, a, 3, b, 0, 100, 50) == 0);		/* other package: not before the resync period */
	assert(group_should_pull(3, a, 3, b, 0, 200, 100) == 1);
	assert(group_should_pull(3, a, 3, a, 1, 100, 50) == 0);		/* changed here: not before the resync period */
	assert(group_should_pull(3, a, 3, a, 1, 200, 100) == 1);
	assert(group_should_pull(9, a, 2, b, 0, 100, 97) == 0);		/* never twice within 5 s */
	assert(group_should_pull(1, a, 5, b, 0, 500, 0) == 1);		/* a new controller with a lower generation */
	printf("pull ok\n");
}

/* a member that accepts only part of what is shared */
static void test_accept(void)
{
	static struct store c, m;
	static char blob[GROUP_BLOB_MAX], mine[GROUP_BLOB_MAX];
	struct group_apply_result r;
	char out[96];
	int n, k;
	unsigned char h1[16], h2[16];

	controller(&c);
	member(&m);
	n = build(&c, "wifi:1,3;fw;time", blob);
	apply_acc(&m, "wifi:3;time;admin", blob, n, &r);
	group_set_format(&r.got, out, sizeof out);
	assert(!strcmp(out, "wifi:1,3;fw;time"));
	group_set_format(&r.used, out, sizeof out);
	assert(!strcmp(out, "wifi:3;time"));		/* what MANAGED becomes */
	assert(r.ignored == 0 && r.skipped > 0);
	/* network 3 and the time came; network 1 and the rules stayed the member's */
	assert(!strcmp(st_get(&m, "WLN_SSID3"), "Guests") && !strcmp(st_get(&m, "SYS_TZ_OFFSET"), "EU:60"));
	assert(!strcmp(st_get(&m, "WLN_SSID1"), "OldHome") && !strcmp(st_get(&m, "SYS_FWRULE1"), "on;local;any;net1;;;device;;;accept;;"));
	assert(!strcmp(st_get(&m, "WLN_AuthMode"), "OPEN;WPA2PSK;OPEN;OPEN"));	/* item 3 already right */
	assert(!strcmp(st_get(&m, "WLN_NoForwarding"), "0;0;1;0;0;0;0") && !strcmp(st_get(&m, "WLN_BssidNum"), "3"));
	/* the accepted part, built again on the member, does not change by applying again */
	cur = &m;
	k = group_build(&r.used, get_cb, mine, sizeof mine);
	group_hash(mine, k, h1);
	m.writes = 0;
	apply_acc(&m, "wifi:3;time;admin", blob, n, &r);
	assert(r.changed == 0 && m.writes == 0);
	k = group_build(&r.used, get_cb, mine, sizeof mine);
	group_hash(mine, k, h2);
	assert(!memcmp(h1, h2, 16));
	/* a change here on an accepted setting changes that hash; on another setting it does not */
	st_put(&m, "SYS_FWRULE1", "on;mine;any;net1;;;device;;;accept;;");
	k = group_build(&r.used, get_cb, mine, sizeof mine);
	group_hash(mine, k, h2);
	assert(!memcmp(h1, h2, 16));
	st_put(&m, "SYS_TZ_OFFSET", "0");
	k = group_build(&r.used, get_cb, mine, sizeof mine);
	group_hash(mine, k, h2);
	assert(memcmp(h1, h2, 16));
	/* accepting nothing: a pause, nothing written */
	member(&m);
	m.writes = 0;
	apply_acc(&m, "none", blob, n, &r);
	assert(r.used.cats == 0 && m.writes == 0 && r.changed == 0);
	/* no choice takes everything of this manifest (no admin or maint in it) */
	member(&m);
	apply_acc(&m, "", blob, n, &r);
	assert(r.used.cats == r.got.cats && r.used.nets == r.got.nets && r.skipped == 0);
	/* admin and maint shared: taken only by a member that names them */
	n = build(&c, "wifi:1;admin;maint", blob);
	member(&m);
	apply_acc(&m, "", blob, n, &r);
	assert(r.used.cats == GROUP_C_WIFI && !(r.changed & (GROUP_C_ADMIN | GROUP_C_MAINT)));
	assert(!strcmp(st_get(&m, "SYS_ADMPASS"), "memberpw"));
	member(&m);
	apply_acc(&m, "wifi:1;admin;maint", blob, n, &r);
	assert(r.used.cats == (GROUP_C_WIFI | GROUP_C_ADMIN | GROUP_C_MAINT));
	assert(!strcmp(st_get(&m, "SYS_ADMPASS"), "controllerpw") && (r.changed & GROUP_C_ADMIN));
	printf("accept ok\n");
}

/* the member's uplink repeats a shared network: it follows its new name and password */
static void test_uplink_follow(void)
{
	static struct store c, m;
	static char blob[GROUP_BLOB_MAX];
	struct group_apply_result r;
	int n;

	controller(&c);
	member(&m);
	st_put(&m, "WLN_ApCliEnable", "1");
	st_put(&m, "WLN_ApCliSsid", "OldHome");		/* repeats the group's network 1 */
	st_put(&m, "WLN_ApCliWPAPSK", "oldpassword");
	st_put(&m, "WLN_ApCliAuthMode", "OPEN");
	st_put(&m, "WLN_ApCliEncrypType", "NONE");
	n = build(&c, "wifi:1", blob);
	apcli_ok = 1;
	apply(&m, blob, n, &r);
	assert(r.changed & GROUP_C_UPLINK);
	assert(!strcmp(st_get(&m, "WLN_ApCliSsid"), "Home") && !strcmp(st_get(&m, "WLN_ApCliWPAPSK"), "homepassword"));
	assert(!strcmp(st_get(&m, "WLN_ApCliAuthMode"), "WPA2PSK") && !strcmp(st_get(&m, "WLN_ApCliEncrypType"), "AES"));
	/* again: nothing more to follow */
	apply(&m, blob, n, &r);
	assert(!(r.changed & GROUP_C_UPLINK));
	apcli_ok = 0;
	/* the uplink repeats the main router (another name): untouched (set_cb refuses ApCli) */
	member(&m);
	st_put(&m, "WLN_ApCliEnable", "1");
	apply(&m, blob, n, &r);
	assert(!(r.changed & GROUP_C_UPLINK) && !strcmp(st_get(&m, "WLN_ApCliSsid"), "Zyxel"));
	/* cable uplink: untouched, even with the same name */
	member(&m);
	st_put(&m, "WLN_ApCliEnable", "0");
	st_put(&m, "WLN_ApCliSsid", "OldHome");
	apply(&m, blob, n, &r);
	assert(!(r.changed & GROUP_C_UPLINK) && !strcmp(st_get(&m, "WLN_ApCliSsid"), "OldHome"));
	/* a shared network not accepted: untouched */
	member(&m);
	st_put(&m, "WLN_ApCliEnable", "1");
	st_put(&m, "WLN_ApCliSsid", "OldHome");
	apply_acc(&m, "wifi:3", blob, n, &r);
	assert(!(r.changed & GROUP_C_UPLINK) && !strcmp(st_get(&m, "WLN_ApCliSsid"), "OldHome"));
	printf("uplink follow ok\n");
}

static void test_peer_state(void)
{
	struct group_announce p;
	struct group_set ctl;
	unsigned char h[16], other[16];

	memset(&p, 0, sizeof p);
	memset(h, 1, 16);
	memset(other, 2, 16);
	group_set_parse("wifi:1,3;fw", &ctl);
	p.role = GROUP_ROLE_MEMBER;
	memcpy(p.hash, h, 16);
	p.accept_cats = GROUP_C_ALL;
	p.accept_nets = 0x7f;
	assert(!strcmp(group_peer_state(&p, h, &ctl), "in sync"));
	p.accept_nets = 1;
	assert(!strcmp(group_peer_state(&p, h, &ctl), "in sync (partial)"));
	p.accept_nets = 0x7f;
	p.accept_cats = GROUP_C_WIFI;
	assert(!strcmp(group_peer_state(&p, h, &ctl), "in sync (partial)"));
	p.accept_cats = GROUP_C_ALL;
	p.flags = GROUP_F_LOCAL;
	assert(!strcmp(group_peer_state(&p, h, &ctl), "changed here"));
	assert(!strcmp(group_peer_state(&p, other, &ctl), "waiting"));
	p.flags = GROUP_F_ERROR;
	assert(!strcmp(group_peer_state(&p, h, &ctl), "error"));
	p.flags = GROUP_F_PAUSED;
	assert(!strcmp(group_peer_state(&p, h, &ctl), "paused"));
	p.role = GROUP_ROLE_CONTROLLER;
	assert(!strcmp(group_peer_state(&p, h, &ctl), "controller"));
	printf("peer state ok\n");
}

static void test_commands(void)
{
	struct group_cmd t[4];
	unsigned char m[6] = { 2, 0, 0, 0, 0, 0 };

	memset(t, 0, sizeof t);
	assert(group_cmd_pick(t, 4, -1, 100) == -1);
	t[1].cmd = GROUP_CMD_IDENTIFY;
	t[1].at = 90;
	t[3].cmd = GROUP_CMD_RESTART;
	t[3].at = 95;
	assert(group_cmd_pick(t, 4, -1, 100) == 1);
	assert(group_cmd_pick(t, 4, 1, 100) == 3);		/* round robin */
	assert(group_cmd_pick(t, 4, 3, 100) == 1);
	assert(group_cmd_pick(t, 4, 1, 90 + GROUP_CMD_AGE_S + 1) == 3);	/* slot 1 expired */
	assert(group_cmd_pick(t, 4, 3, 95 + GROUP_CMD_AGE_S + 1) == -1);
	assert(group_cmd_parse("identify") == GROUP_CMD_IDENTIFY && group_cmd_parse("sync") == GROUP_CMD_SYNC);
	assert(group_cmd_parse("restart") == GROUP_CMD_RESTART && group_cmd_parse("reboot") == 0 && group_cmd_parse(NULL) == 0);
	/* restart offset: 1-10 minutes, from the MAC */
	assert(group_reboot_offset(m) == 1);
	m[5] = 9;
	assert(group_reboot_offset(m) == 10);
	m[3] = 0xff; m[4] = 0x0f; m[5] = 0x37;
	assert(group_reboot_offset(m) >= 1 && group_reboot_offset(m) <= 10);
	printf("commands ok\n");
}

static void test_on_lan(void)
{
	/* addresses as the stack keeps them; the check does not depend on the byte order */
	unsigned long lan = 0x0101a8c0, mask = 0x00ffffff;	/* 192.168.1.1/24, network order */

	assert(group_on_lan(0x3201a8c0, lan, mask));		/* 192.168.1.50 */
	assert(!group_on_lan(0x3202a8c0, lan, mask));		/* 192.168.2.50 */
	assert(!group_on_lan(0x02018f0a, lan, mask));		/* 10.143.1.2, a VPN */
	assert(group_on_lan(0x3202a8c0, lan, 0x0000ffff));	/* /16 */
	assert(!group_on_lan(0x3201a8c0, 0, mask));		/* no LAN address yet */
	printf("on lan ok\n");
}

/* ---- interop with tools/group_peer.py: fixed nonces, so both sides make the same bytes ---- */
#define IO_PASS "interop test passphrase"
static const char io_blob[] = "#GROUP_SET=fw;time\nSYS_TZ_OFFSET=60\n";

static void io_key(unsigned char key[32], unsigned char gid[8])
{
	group_key_derive(IO_PASS, key);
	group_gid(key, gid);
}

static void io_announce(struct group_announce *a)
{
	static const unsigned char mac[6] = { 0x02, 0x11, 0x22, 0x33, 0x44, 0x55 };

	memset(a, 0, sizeof *a);
	a->role = GROUP_ROLE_MEMBER;
	a->uplink = 2;
	a->gen = 7;
	memset(a->hash, 0xab, 16);
	memcpy(a->mac, mac, 6);
	a->uptime = 3600;
	strcpy(a->name, "node-b");
	strcpy(a->fw, "3.6.7");
	a->accept_cats = GROUP_C_WIFI | GROUP_C_TIME;
	a->accept_nets = 5;
	a->flags = GROUP_F_PAUSED;
	a->rssi = -61;
	a->rate = 144;
	a->clients = 3;
	a->channel = 6;
	a->cpu = 12;
	a->mem_kb = 1234;
}

static void io_print(const char *what, const unsigned char *b, int n)
{
	static char hex[2 * (GROUP_REPLY_HDR + 5 + sizeof io_blob + 16) + 2 * GROUP_ANN_LEN + 1];
	grp_hex(hex, b, n);
	printf("%s %s\n", what, hex);
}

static int io_seal(void)
{
	unsigned char key[32], gid[8], nonce[12], nonce_m[16], out[GROUP_REPLY_HDR + 5 + sizeof io_blob + 16 + GROUP_ANN_LEN];
	unsigned char req[GROUP_REQ_LEN];
	struct group_announce a;
	int n;

	io_key(key, gid);
	io_announce(&a);
	memset(nonce, 0x11, sizeof nonce);
	assert(group_announce_seal(key, gid, nonce, &a, out) == GROUP_ANN_LEN);
	io_print("ann", out, GROUP_ANN_LEN);
	memset(nonce, 0x33, sizeof nonce);
	memset(nonce_m, 0x22, sizeof nonce_m);
	n = group_reply_seal(key, gid, nonce, nonce_m, 42, GROUP_CMD_RESTART, io_blob, strlen(io_blob), out);
	io_print("reply", out, n);
	group_request(gid, nonce_m, a.mac, req);
	io_print("req", req, GROUP_REQ_LEN);
	return 0;
}

/* opens what group_peer.py sealed with the same values */
static int io_open(const char *ann_hex, const char *reply_hex)
{
	unsigned char key[32], gid[8], nonce_m[16], buf[GROUP_ANN_LEN + 512];
	struct group_announce a, want;
	unsigned long gen;
	char *blob;
	int n, cmd, len;

	io_key(key, gid);
	io_announce(&want);
	if (grp_unhex(buf, GROUP_ANN_LEN, ann_hex) || group_announce_open(key, gid, buf, GROUP_ANN_LEN, &a))
		return printf("announcement not opened\n"), 1;
	if (a.role != want.role || a.gen != want.gen || memcmp(a.mac, want.mac, 6) || strcmp(a.name, want.name) || strcmp(a.fw, want.fw)
	    || a.accept_cats != want.accept_cats || a.accept_nets != want.accept_nets || a.flags != want.flags || a.rssi != want.rssi
	    || a.rate != want.rate || a.clients != want.clients || a.channel != want.channel || a.cpu != want.cpu || a.mem_kb != want.mem_kb)
		return printf("announcement fields differ\n"), 1;
	n = strlen(reply_hex) / 2;
	memset(nonce_m, 0x22, sizeof nonce_m);
	if (n > (int)sizeof buf || grp_unhex(buf, n, reply_hex) || group_reply_len(gid, buf) != n - GROUP_REPLY_HDR - 16
	    || group_reply_open(key, gid, nonce_m, buf, n, &gen, &cmd, &blob, &len))
		return printf("reply not opened\n"), 1;
	if (gen != 42 || cmd != GROUP_CMD_RESTART || len != (int)strlen(io_blob) || memcmp(blob, io_blob, len))
		return printf("reply fields differ\n"), 1;
	printf("opened\n");
	return 0;
}

/* grp_key_cat classifies a name directly: the same answers as the enumeration of grp_keys */
static const struct group_set *kc_set;
static int kc_count;
static int kc_check(void *ctx, const char *name, unsigned cat)
{
	(void)ctx;
	assert(grp_key_cat(kc_set, name) == cat && grp_key_cat_enum(kc_set, name) == cat);
	kc_count++;
	return 0;
}

/* a name of the full set against a smaller set: both lookups agree */
static int kc_cross(void *ctx, const char *name, unsigned cat)
{
	(void)ctx; (void)cat;
	assert(grp_key_cat(kc_set, name) == grp_key_cat_enum(kc_set, name));
	return 0;
}

static void test_key_cat(void)
{
	static const char *const odd[] = { "WLN_SSID0", "WLN_SSID8", "WLN_SSID01", "WLN_SSID", "WLN_SSID1x",
		"WLN_WPAPSK9", "SYS_FWRULE0", "SYS_FWRULE25", "SYS_FWRULE01", "SYS_FWRULE", "SYS_NET1_IP",
		"SYS_NET8_IP", "SYS_NET2_IPX", "SYS_NET2_", "SYS_NET22_IP", "WLN_AuthMode#0", "WLN_AuthMode#8",
		"WLN_AuthMode#", "WLN_AuthMode#1x", "WLN_AuthMode", "NET_ON#1x", "NET_ONX#1", "NET_OF#1",
		"#1", "FOO", "", "SYS_LED6", "SYS_USERS2", "WLN_HideSSID#7", "NET_OFF#7", "SYS_NET7_VLAN" };
	static const struct group_set sets[] = { { GROUP_C_ALL, 0x7f }, { GROUP_C_WIFI, 0x05 },
		{ GROUP_C_CLIENTS | GROUP_C_FW, 0 }, { GROUP_C_TIME | GROUP_C_ADMIN | GROUP_C_DHCP | GROUP_C_MAINT, 0 },
		{ 0, 0 }, { GROUP_C_WIFI | GROUP_C_FW, 0x40 } };
	static const struct group_set all = { GROUP_C_ALL, 0x7f };
	unsigned i, j;

	for (i = 0; i < sizeof sets / sizeof sets[0]; i++) {
		kc_set = &sets[i];
		grp_keys(kc_set, kc_check, NULL);		/* every name the set shares */
		grp_keys(&all, kc_cross, NULL);			/* every name of the full set */
		for (j = 0; j < sizeof odd / sizeof odd[0]; j++)
			assert(grp_key_cat(&sets[i], odd[j]) == grp_key_cat_enum(&sets[i], odd[j]));
	}
	kc_count = 0;
	kc_set = &all;
	grp_keys(&all, kc_check, NULL);
	assert(kc_count > 100);
}

static void test_retry_wait(void)
{
	assert(group_retry_wait(0) == 0 && group_retry_wait(-1) == 0);
	assert(group_retry_wait(1) == 5 && group_retry_wait(2) == 10 && group_retry_wait(3) == 20);
	assert(group_retry_wait(6) == 160 && group_retry_wait(7) == 300 && group_retry_wait(8) == 300 && group_retry_wait(1000) == 300);
}

int main(int argc, char **argv)
{
	if (argc == 2 && !strcmp(argv[1], "seal"))
		return io_seal();
	if (argc == 4 && !strcmp(argv[1], "open"))
		return io_open(argv[2], argv[3]);
	test_set();
	test_set_and();
	test_build();
	test_apply();
	test_outside_manifest();
	test_networks_on_off();
	test_messages();
	test_pull();
	test_accept();
	test_uplink_follow();
	test_peer_state();
	test_commands();
	test_on_lan();
	test_key_cat();
	test_retry_wait();
	printf("PASS group\n");
	return 0;
}
