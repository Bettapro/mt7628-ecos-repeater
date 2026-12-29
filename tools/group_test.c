/* Host test for init/group.c: what a controller shares, how a member applies it (only the
 * settings named by the manifest, per-network items of the driver's lists, networks without
 * gaps), the LVG3 key derivation and sealed messages, the search for a group, the JSON state
 * and when a member fetches the package.
 * Built by tools/test_wifi_ui.py with -DGROUP_HOST_TEST and crypto/aead.c, crypto/blake2s.c,
 * crypto/sha2.c. */
#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The firmware's snprintf (diag.cxx) returns the number of characters written, at most
 * size - 1, where the C library returns the length the text needs: group.c must work with
 * both (fw_semantic 0 or 1). Until 3.6.15 it did not do "%.*s" either, so group.c must not
 * use one: the wrapper refuses it. */
static int fw_semantic = 1;
static int fw_snprintf(char *buf, size_t size, const char *fmt, ...)
{
	va_list ap;
	int r;

	assert(!strstr(fmt, ".*"));
	va_start(ap, fmt);
	r = vsnprintf(buf, size, fmt, ap);
	va_end(ap);
	if (fw_semantic && size && r >= (int)size)
		r = (int)size - 1;
	return r;
}
#undef snprintf
#define snprintf fw_snprintf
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
	st_put(c, "SYS_DEV1", "aabbccddeeff|tv|10.0.0.9|B|");
	st_put(c, "SYS_RSSI_MIN", "-80");
	st_put(c, "SYS_RSSI_NET", "-75;0;-80;0;0;0;0");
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
	st_put(c, "SYS_NET3_POOL", "10.0.3.20-10.0.3.60");
	st_put(c, "SYS_LED1", "37;low;uplink");
	st_put(c, "SYS_BTN1", "");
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
	assert(group_set_parse("maint;clients;time", &g) == 0 && g.cats == (GROUP_C_TIME | GROUP_C_CLIENTS | GROUP_C_MAINT));
	group_set_format(&g, out, sizeof out);
	assert(!strcmp(out, "clients;time;maint"));
	/* 3.6.17: the DHCP reservations are part of "clients" (the devices list): no "dhcp" category, its bit is not used */
	assert(group_set_parse("dhcp", &g) == -1 && group_set_parse("clients;dhcp;maint", &g) == -1);
	assert(!(GROUP_C_ALL & 0x20) && GROUP_C_ALL == (GROUP_C_WIFI | GROUP_C_CLIENTS | GROUP_C_FW | GROUP_C_TIME | GROUP_C_ADMIN | GROUP_C_MAINT));
	g.cats = GROUP_C_ALL | 0x20;
	g.nets = 1;
	group_set_format(&g, out, sizeof out);
	assert(!strcmp(out, "wifi:1;clients;fw;time;admin;maint"));
	group_set_parse("wifi:1,2,3,4,5,6,7;clients;fw;time;admin;maint", &g);
	assert(g.cats == GROUP_C_ALL && g.nets == 0x7f);
	/* what a member accepts: empty is every network and category but admin and maint (opted
	 * in by naming them), "none" nothing */
	assert(group_accept_parse("", &g) == 0 && g.cats == GROUP_C_DEFAULT_ACCEPT && g.nets == 0x7f);
	assert(!(g.cats & (GROUP_C_ADMIN | GROUP_C_MAINT)) && (g.cats & GROUP_C_WIFI) && (g.cats & GROUP_C_CLIENTS));
	assert(group_accept_parse("wifi:1,2,3,4,5,6,7;clients;fw;time;admin;maint", &g) == 0 && g.cats == GROUP_C_ALL);
	assert(group_accept_parse("none", &g) == 0 && g.cats == 0);
	assert(group_accept_parse("bogus", &g) == -1);
	/* when a member restarts for Wi-Fi changes: at once unless the setting says otherwise */
	assert(group_restart_when("") == GROUP_RESTART_NOW && group_restart_when("0") == GROUP_RESTART_NOW);
	assert(group_restart_when("1") == GROUP_RESTART_SCHEDULED && group_restart_when("2") == GROUP_RESTART_MANUAL);
	assert(group_restart_when("3") == GROUP_RESTART_NOW && group_restart_when("12") == GROUP_RESTART_NOW);
	assert(group_restart_when("x") == GROUP_RESTART_NOW && group_restart_when(0) == GROUP_RESTART_NOW);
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
	/* the DHCP address range stays each unit's own */
	assert(!strstr(blob, "_POOL"));
	/* VLAN of networks 2-7 with the Wi-Fi networks (never network 1); LEDs and buttons with the time */
	assert(strstr(blob, "\nSYS_NET3_VLAN=30\n") && strstr(blob, "\nSYS_NET7_VLAN=\n"));
	assert(strstr(blob, "\nSYS_LED1=37;low;uplink\n") && strstr(blob, "\nSYS_BTN_RST=\n") && strstr(blob, "\nSYS_BTN2=\n"));
	/* "clients" carries the devices list (DEV_KEYS keys, with the names, fixed addresses and access), the networks only for the allowed devices and the client limits */
	n = build(&c, "clients;maint", blob);
	blob[n] = 0;
	{
		char want[2048];
		int k, w;
		w = sprintf(want, "#GROUP_SET=clients;maint\nSYS_DEVN1=aabbccddeeff|tv|10.0.0.9|B|\n");
		for (k = 2; k <= DEV_KEYS; k++)
			w += sprintf(want + w, "SYS_DEVN%d=\n", k);
		strcat(want, "SYS_WIFI_ALLOWNET=\nSYS_RSSI_MIN=-80\nSYS_RSSI_NET=-75;0;-80;0;0;0;0\nSYS_RATE_DOWN=\nSYS_RATE_UP=\n"
			     "SYS_LOG_SERVER=10.0.0.2\nSYS_UPLINK_WD=\nSYS_TELNET_OFF=\nSYS_REBOOT_AT=04:00\n");
		assert(!strcmp(blob, want));
	}
	/* every device key full (DEV_MAX full entries): all keys travel, and the package keeps its room */
	{
		char full[ACL_KEY_LEN + 1], nm[16], line[20];
		int k;
		memset(full, 'x', ACL_KEY_LEN);
		full[ACL_KEY_LEN] = 0;
		for (k = 1; k <= DEV_KEYS; k++) {
			sprintf(nm, "SYS_DEV%d", k);
			st_put(&c, nm, full);
		}
		n = build(&c, "clients", blob);
		assert(n > 0 && n < GROUP_BLOB_MAX);
		blob[n] = 0;
		for (k = 1; k <= DEV_KEYS; k++) {
			sprintf(line, "\nSYS_DEVN%d=x", k);
			assert(strstr(blob, line));
		}
		assert(n < GROUP_BLOB_MAX / 3 + 200);	/* the devices are most of this package: under a third of the maximum */
		st_put(&c, "SYS_DEV1", "aabbccddeeff|tv|10.0.0.9|B|");
		for (k = 2; k <= DEV_KEYS; k++) {
			sprintf(nm, "SYS_DEV%d", k);
			st_put(&c, nm, "");
		}
	}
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

/* the devices list across firmware versions: new names on the wire, the old ones still accepted */
static void test_dev_names(void)
{
	static struct store c, m;
	static char blob[GROUP_BLOB_MAX];
	struct group_apply_result r;
	char old[1024], nm[16];
	int n, k, w;

	/* new controller: no line a 3.6.24 member knows, so it keeps its own list */
	controller(&c);
	st_put(&c, "SYS_DEV13", "001122334455|cam|B2");
	n = build(&c, "clients", blob);
	blob[n] = 0;
	for (k = 1; k <= DEV_KEYS; k++) {
		sprintf(nm, "\nSYS_DEV%d=", k);
		assert(!strstr(blob, nm));
	}
	/* new member: the names map to its keys */
	memset(&m, 0, sizeof m);
	st_put(&m, "SYS_DEV2", "ffeeddccbbaa|old|A0");
	apply(&m, blob, n, &r);
	assert(!strcmp(st_get(&m, "SYS_DEV1"), "aabbccddeeff|tv|10.0.0.9|B|"));
	assert(!strcmp(st_get(&m, "SYS_DEV2"), "") && !strcmp(st_get(&m, "SYS_DEV13"), "001122334455|cam|B2"));
	assert((r.changed & GROUP_C_CLIENTS) && !r.ignored);
	/* old controller (12 keys under their names): its list is the whole list */
	w = sprintf(old, "#GROUP_SET=clients\nSYS_DEV1=aabbccddeeff|tv||B|\n");
	for (k = 2; k <= 12; k++)
		w += sprintf(old + w, "SYS_DEV%d=\n", k);
	st_put(&m, "SYS_DEV16", "aabbccddeeff|tv|A0");
	apply(&m, old, w, &r);
	assert(!strcmp(st_get(&m, "SYS_DEV1"), "aabbccddeeff|tv||B|") && (r.changed & GROUP_C_CLIENTS));
	for (k = 2; k <= DEV_KEYS; k++) {
		sprintf(nm, "SYS_DEV%d", k);
		assert(!strcmp(st_get(&m, nm), ""));
	}
	/* a member that does not take the devices keeps every key */
	st_put(&m, "SYS_DEV13", "001122334455|cam|B2");
	apply_acc(&m, "time", old, w, &r);
	assert(!strcmp(st_get(&m, "SYS_DEV13"), "001122334455|cam|B2"));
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
	assert((r.changed & ~GROUP_C_NOWAIT) == (GROUP_C_WIFI | GROUP_C_FW) && r.ignored == 0 && r.gap == 0);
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
	assert((r.changed & ~GROUP_C_NOWAIT) == 0 && m.writes == 0);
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
	assert(!strcmp(st_get(&m, "SYS_TZ_OFFSET"), "EU:60") && (r.changed & ~GROUP_C_NOWAIT) == GROUP_C_TIME);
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
	assert(r.ignored == 6 && (r.changed & ~GROUP_C_NOWAIT) == GROUP_C_FW);
	assert(!strcmp(st_get(&m, "SYS_ADMPASS"), "memberpw") && !strcmp(st_get(&m, "WLN_SSID1"), "OldHome"));
	assert(!strcmp(st_get(&m, "WLN_AuthMode"), "OPEN;WPA2PSK;OPEN;OPEN"));
	/* malformed packages */
	cur = &m;
	assert(group_apply("SYS_FWRULE1=x\n", 14, NULL, get_cb, set_cb, &r) == -1);
	assert(group_apply("#GROUP_SET=bogus\n", 17, NULL, get_cb, set_cb, &r) == -1);
	assert(group_apply("#GROUP_SET=\n", 12, NULL, get_cb, set_cb, &r) == -1);
	assert(group_apply("", 0, NULL, get_cb, set_cb, &r) == -1);
	/* a newer controller: a setting unknown here is left out, an unknown category refuses all */
	member(&m);
	apply(&m, "#GROUP_SET=fw\nSYS_FUTURE=1\n", 27, &r);
	assert(r.ignored == 1 && !strcmp(st_get(&m, "SYS_FUTURE"), ""));
	member(&m);
	cur = &m;
	assert(group_apply("#GROUP_SET=fw;future\nSYS_FWRULE1=x\n", 35, NULL, get_cb, set_cb, &r) == -1);
	assert(strcmp(st_get(&m, "SYS_FWRULE1"), "x"));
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
	unsigned char pkt[GROUP_ANN_LEN], req[GROUP_REQ_LEN], back[16], mac[6], salt[GROUP_SALT_LEN], salt2[GROUP_SALT_LEN];
	static unsigned char reply[GROUP_REPLY_HDR + 5 + GROUP_BLOB_MAX + 16], copy[sizeof reply];
	struct group_announce a, b;
	const char *pkg = "#GROUP_SET=fw\nSYS_FWRULE1=x\n";
	unsigned long gen;
	char *blob, text[100];
	int n, len, cmd;

	memset(salt, 0x5a, sizeof salt);
	memset(salt2, 0x5b, sizeof salt2);
	group_key_derive("correct horse", salt, key);
	group_key_derive("correct horse", salt, key2);
	assert(!memcmp(key, key2, 32));
	group_key_derive("correct horsf", salt, key2);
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
	assert(GROUP_ANN_LEN == 150 && GROUP_ANN_HDR == 40);
	assert(group_announce_seal(key, gid, salt, nonce, &a, pkt) == GROUP_ANN_LEN);
	assert(!memcmp(pkt, "LVG3", 4) && !memcmp(pkt + 4, gid, 8) && !memcmp(pkt + 12, salt, 16) && !memcmp(pkt + 28, nonce, 12));
	assert(group_announce_open(key, gid, salt, pkt, sizeof pkt, &b) == 0);
	assert(b.role == 1 && b.uplink == 2 && b.gen == 0x01020304 && b.uptime == 1234 && !memcmp(b.hash, a.hash, 16));
	assert(!memcmp(b.mac, a.mac, 6) && !strcmp(b.name, a.name) && !strcmp(b.fw, "3.6.7"));
	assert(b.accept_cats == a.accept_cats && b.accept_nets == 5 && b.flags == a.flags && b.rssi == -67 && b.rate == 300);
	assert(b.clients == 4 && b.channel == 11 && b.cpu == 12 && b.mem_kb == 2345 && !memcmp(b.cmd_mac, a.cmd_mac, 6));
	assert(group_announce_open(key2, gid, salt, pkt, sizeof pkt, &b) == -1);	/* another passphrase */
	assert(group_announce_open(key, gid2, salt, pkt, sizeof pkt, &b) == -1);	/* another group */
	assert(group_announce_open(key, gid, salt2, pkt, sizeof pkt, &b) == -1);	/* another salt */
	assert(group_announce_open(key, gid, salt, pkt, sizeof pkt - 1, &b) == -1);
	assert(group_announce_open(key, gid, salt, pkt, 117, &b) == -1);	/* a 3.6.6 announcement */
	assert(group_announce_open(key, gid, salt, pkt, GROUP_ANN_V2_LEN, &b) == -1);	/* an LVG2 one */
	/* the salt is authenticated: the same bytes with another salt written in them, and that
	 * salt expected, still fail (the tag covers the first 28 bytes) */
	memcpy(copy, pkt, sizeof pkt);
	memcpy(copy + 12, salt2, 16);
	assert(group_announce_open(key, gid, salt2, copy, sizeof pkt, &b) == -1);
	/* so is the group id */
	memcpy(copy, pkt, sizeof pkt);
	memcpy(copy + 4, gid2, 8);
	assert(group_announce_open(key, gid2, salt, copy, sizeof pkt, &b) == -1);
	/* the nonce is not part of the associated data, but the tag depends on it */
	memcpy(copy, pkt, sizeof pkt);
	copy[28] ^= 1;
	assert(group_announce_open(key, gid, salt, copy, sizeof pkt, &b) == -1);
	pkt[40] ^= 1;
	assert(group_announce_open(key, gid, salt, pkt, sizeof pkt, &b) == -1);	/* tampered */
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
	assert((r.changed & ~GROUP_C_NOWAIT) == 0 && m.writes == 0);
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
	assert(r.used.cats == 0 && m.writes == 0 && (r.changed & ~GROUP_C_NOWAIT) == 0);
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
	/* the main router has the name of network 1 and another password: only network 2 changes
	 * here, and the uplink stays (set_cb refuses ApCli) */
	controller(&c);
	member(&m);
	st_put(&m, "WLN_ApCliEnable", "1");
	st_put(&m, "WLN_ApCliSsid", "OldHome");
	st_put(&m, "WLN_ApCliWPAPSK", "routerpassword");
	n = build(&c, "wifi:1,2", blob);
	apply(&m, blob, n, &r);
	assert((r.changed & GROUP_C_WIFI) && !(r.changed & GROUP_C_UPLINK));
	assert(!strcmp(st_get(&m, "WLN_ApCliWPAPSK"), "routerpassword"));
	/* an open shared network has no password, whatever key is still stored for it */
	controller(&c);
	member(&m);
	st_put(&m, "WLN_AuthMode", "OPEN;OPEN;OPEN;OPEN");
	st_put(&m, "WLN_ApCliEnable", "1");
	st_put(&m, "WLN_ApCliSsid", "OldHome");
	st_put(&m, "WLN_ApCliWPAPSK", "");
	st_put(&m, "WLN_ApCliAuthMode", "OPEN");
	n = build(&c, "wifi:1", blob);
	apcli_ok = 1;
	apply(&m, blob, n, &r);
	assert(r.changed & GROUP_C_UPLINK);
	apcli_ok = 0;
	controller(&c);
	n = build(&c, "wifi:1", blob);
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
static const unsigned char io_salt[GROUP_SALT_LEN] = { 0xa0, 0xa1, 0xa2, 0xa3, 0xa4, 0xa5, 0xa6, 0xa7,
	0xa8, 0xa9, 0xaa, 0xab, 0xac, 0xad, 0xae, 0xaf };
static const char io_blob[] = "#GROUP_SET=fw;time\nSYS_TZ_OFFSET=60\n";

static void io_key(unsigned char key[32], unsigned char gid[8])
{
	group_key_derive(IO_PASS, io_salt, key);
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
	io_print("key", key, 32);
	io_print("gid", gid, 8);
	memset(nonce, 0x11, sizeof nonce);
	assert(group_announce_seal(key, gid, io_salt, nonce, &a, out) == GROUP_ANN_LEN);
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
	if (grp_unhex(buf, GROUP_ANN_LEN, ann_hex) || group_announce_open(key, gid, io_salt, buf, GROUP_ANN_LEN, &a))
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

/* ---- LVG3: key derivation, the group id, the passphrase check ---- */
/* values made with Python's hashlib.pbkdf2_hmac and hmac, not with this code; the same ones are
 * in the selftest of tools/group_peer.py */
#define V3_PASS "correct horse battery"
static const unsigned char v3_salt[GROUP_SALT_LEN] = { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15 };
#define V3_KEY "760536cf3b73e479b7cef2daee98a844e1adc8e6ef05c4cdf47007ac35d088cf"
#define V3_GID "866734b9bc8384a2"
#define V3_KEY_N1 "74dc0043baf72a04bc1a246fd4b8538beeda4a77552952cf22121c8fb3c48321"
#define V3_KEY_SALT_FF "bd35289b38b875d4e058757467191c51a711bddf301be4cc995b668b1ad9f4cf"

static void test_v3_keys(void)
{
	unsigned char key[32], key2[32], gid[8], gid2[8], salt[GROUP_SALT_LEN], zero[32];
	char hex[65];
	int i;

	assert(GROUP_KDF_ITER == 40000);
	group_key_derive(V3_PASS, v3_salt, key);
	grp_hex(hex, key, 32);
	assert(!strcmp(hex, V3_KEY));
	group_gid(key, gid);
	grp_hex(hex, gid, 8);
	assert(!strcmp(hex, V3_GID));
	group_key_derive_n(V3_PASS, v3_salt, 1, key2);
	grp_hex(hex, key2, 32);
	assert(!strcmp(hex, V3_KEY_N1));
	memset(salt, 0xff, sizeof salt);
	group_key_derive(V3_PASS, salt, key2);
	grp_hex(hex, key2, 32);
	assert(!strcmp(hex, V3_KEY_SALT_FF));
	/* a salt that differs in one bit: another key and another id (two groups with the same
	 * passphrase share nothing) */
	memcpy(salt, v3_salt, sizeof salt);
	salt[15] ^= 1;
	group_key_derive(V3_PASS, salt, key2);
	group_gid(key2, gid2);
	assert(memcmp(key, key2, 32) && memcmp(gid, gid2, 8));
	/* another passphrase: another id */
	group_key_derive(V3_PASS "x", v3_salt, key2);
	group_gid(key2, gid2);
	assert(memcmp(key, key2, 32) && memcmp(gid, gid2, 8));
	/* the id says nothing of the key: it is not part of it */
	assert(memcmp(gid, key, 8) && memcmp(gid, key + 24, 8));
	/* the same inputs, the same key; no iterations: no key rather than an unmixed one */
	group_key_derive(V3_PASS, v3_salt, key2);
	assert(!memcmp(key, key2, 32));
	memset(zero, 0, sizeof zero);
	memset(key2, 0x77, sizeof key2);
	group_key_derive_n(V3_PASS, v3_salt, 0, key2);
	assert(!memcmp(key2, zero, 32));
	/* the passphrase is the whole text: no NUL, no length limit but the terminator */
	group_key_derive_n("abc", v3_salt, 3, key);
	group_key_derive_n("abcd", v3_salt, 3, key2);
	assert(memcmp(key, key2, 32));
	/* passphrase check: 12-63 printable ASCII */
	assert(!group_pass_ok(NULL) && !group_pass_ok("") && !group_pass_ok("elevenchars"));
	assert(group_pass_ok("twelvechars!") && group_pass_ok("with some spaces in"));
	{
		char p[80];
		for (i = 0; i < 70; i++) p[i] = 'a';
		p[63] = 0;
		assert(group_pass_ok(p));
		p[63] = 'a'; p[64] = 0;
		assert(!group_pass_ok(p));
	}
	assert(!group_pass_ok("tab\there is bad") && !group_pass_ok("delete\x7f is bad!!") && !group_pass_ok("caf\xc3\xa9 is not ASCII"));
	assert(group_pass_ok("~ and ! are fine") && group_pass_ok("   spaces only 12"));
	printf("v3 keys ok\n");
}

/* ---- LVG3: announcement header, LVG2 recognised, the table of groups heard ---- */
static void test_v3_announce(void)
{
	unsigned char key[32], gid[8], salt[GROUP_SALT_LEN], g2[8], s2[GROUP_SALT_LEN], nonce[12], pkt[GROUP_ANN_LEN + 4], v2[GROUP_ANN_V2_LEN];
	struct group_announce a, b;
	struct group_join t[GROUP_JOIN_MAX];
	int i, n = 0;

	group_key_derive_n(V3_PASS, v3_salt, 5, key);	/* the cost is not under test here */
	group_gid(key, gid);
	memset(nonce, 9, sizeof nonce);
	memset(&a, 0, sizeof a);
	a.role = GROUP_ROLE_MEMBER;
	memcpy(a.mac, "\x02\x01\x02\x03\x04\x05", 6);
	assert(group_announce_seal(key, gid, v3_salt, nonce, &a, pkt) == GROUP_ANN_LEN);
	assert(group_announce_head(pkt, GROUP_ANN_LEN, g2, s2) == 0 && !memcmp(g2, gid, 8) && !memcmp(s2, v3_salt, 16));
	assert(group_announce_open(key, g2, s2, pkt, GROUP_ANN_LEN, &b) == 0 && b.role == GROUP_ROLE_MEMBER && !memcmp(b.mac, a.mac, 6));
	assert(group_announce_head(pkt, GROUP_ANN_LEN - 1, g2, s2) == -1 && group_announce_head(pkt, GROUP_ANN_LEN + 1, g2, s2) == -1);
	pkt[3] = '2';
	assert(group_announce_head(pkt, GROUP_ANN_LEN, g2, s2) == -1 && !group_is_v2_announce(pkt, GROUP_ANN_LEN));
	pkt[3] = '3';
	assert(!group_is_v2_announce(pkt, GROUP_ANN_LEN));
	/* an LVG2 announcement: 134 bytes with the old magic; refused as a v3 message, known as v2 */
	memset(v2, 0x33, sizeof v2);
	memcpy(v2, "LVG2", 4);
	assert(group_is_v2_announce(v2, GROUP_ANN_V2_LEN));
	assert(!group_is_v2_announce(v2, GROUP_ANN_V2_LEN - 1) && !group_is_v2_announce(v2, GROUP_ANN_V2_LEN + 1) && !group_is_v2_announce(v2, 4));
	assert(group_announce_head(v2, GROUP_ANN_V2_LEN, g2, s2) == -1);
	assert(group_announce_open(key, gid, v3_salt, v2, GROUP_ANN_V2_LEN, &b) == -1);
	memcpy(v2, "LVG3", 4);
	assert(!group_is_v2_announce(v2, GROUP_ANN_V2_LEN) && group_announce_head(v2, GROUP_ANN_V2_LEN, g2, s2) == -1);
	/* a request or a reply of LVG2 is not one of this group either */
	{
		unsigned char req[GROUP_REQ_LEN], nm[16], mac[6];
		group_request(gid, nm, a.mac, req);
		memcpy(req, "LVG2", 4);
		assert(group_request_check(gid, req, sizeof req, nm, mac) == -1);
	}
	/* the table of groups heard during a search */
	memset(salt, 1, sizeof salt);
	memset(g2, 2, sizeof g2);
	assert(group_join_offer(t, &n, salt, g2) == GROUP_JOIN_NEW && n == 1 && !t[0].done);
	assert(group_join_offer(t, &n, salt, g2) == GROUP_JOIN_KNOWN && n == 1);
	g2[7] ^= 1;
	assert(group_join_offer(t, &n, salt, g2) == GROUP_JOIN_NEW && n == 2);		/* same salt, other id */
	salt[0] ^= 1;
	assert(group_join_offer(t, &n, salt, g2) == GROUP_JOIN_NEW && n == 3);		/* other salt, same id */
	for (i = n; i < GROUP_JOIN_MAX; i++) {
		salt[1] = (unsigned char)i;
		assert(group_join_offer(t, &n, salt, g2) == GROUP_JOIN_NEW);
	}
	assert(n == GROUP_JOIN_MAX);
	salt[2] = 0x99;
	assert(group_join_offer(t, &n, salt, g2) == GROUP_JOIN_FULL && n == GROUP_JOIN_MAX);	/* a flood fills it, no more */
	assert(group_join_offer(t, &n, t[0].salt, t[0].gid) == GROUP_JOIN_KNOWN && n == GROUP_JOIN_MAX);
	/* nothing is written past the table, and what is there is unchanged: checked below */
	/* full of pairs not tried yet: still FULL; once some were tried, the oldest of those makes
	 * room, so the real controller (it announces every 10 s) gets a turn in spite of the flood
	 * (on a copy: the checks after this block are about the table above) */
	{
		struct group_join u[GROUP_JOIN_MAX], keep[GROUP_JOIN_MAX];
		unsigned char real_salt[GROUP_SALT_LEN], real_gid[8];
		int un = n, k, tried = 0;

		memcpy(u, t, sizeof u);
		memcpy(keep, t, sizeof keep);
		memset(real_salt, 0x77, sizeof real_salt);
		memset(real_gid, 0x78, sizeof real_gid);
		assert(group_join_offer(u, &un, real_salt, real_gid) == GROUP_JOIN_FULL);
		assert(!memcmp(keep, u, sizeof keep) && group_join_next(u, un) == 0);
		u[0].done = 1;
		u[1].done = 1;
		assert(group_join_offer(u, &un, real_salt, real_gid) == GROUP_JOIN_NEW && un == GROUP_JOIN_MAX);
		assert(!memcmp(u[GROUP_JOIN_MAX - 1].salt, real_salt, GROUP_SALT_LEN) && !memcmp(u[GROUP_JOIN_MAX - 1].gid, real_gid, 8) && u[GROUP_JOIN_MAX - 1].heard == 1);
		/* the oldest tried pair left, the order kept: what was second is first, and was tried */
		assert(u[0].done == 1 && !memcmp(u[0].salt, keep[1].salt, GROUP_SALT_LEN) && !memcmp(u[1].salt, keep[2].salt, GROUP_SALT_LEN) && !u[1].done);
		/* heard again, 10 s later: more often than the invented ones, so tried first */
		assert(group_join_offer(u, &un, real_salt, real_gid) == GROUP_JOIN_KNOWN && u[GROUP_JOIN_MAX - 1].heard == 2);
		assert(group_join_next(u, un) == GROUP_JOIN_MAX - 1);
		u[GROUP_JOIN_MAX - 1].done = 1;
		assert(group_join_next(u, un) == 1 && group_join_next(u, 1) == -1);
		for (k = 0; k < 300; k++)
			group_join_offer(u, &un, real_salt, real_gid);
		assert(u[GROUP_JOIN_MAX - 1].heard == 255);	/* the count stops at 255 */
		/* a burst of 20 invented pairs (more than the table holds), then quiet, while the thread
		 * tries one for every two heard: the real controller, announcing every 10 s, gets its turn
		 * (before: the table stayed full of untried pairs and the real one was dropped, then
		 * dropped again). A flood that never stops, faster than the pairs are tried, can still keep
		 * it out for a while: the search lasts GROUP_JOIN_S seconds and is started again. */
		memset(u, 0, sizeof u);
		un = 0;
		for (k = 0; k < 60 && !tried; k++) {
			unsigned char fs[GROUP_SALT_LEN], fg[8];
			int j;

			if (k < 20) {
				memset(fs, k + 1, sizeof fs);
				memset(fg, 0x40, sizeof fg);
				group_join_offer(u, &un, fs, fg);
			}
			if (k % 10 == 5)
				group_join_offer(u, &un, real_salt, real_gid);
			if (k % 2 && (j = group_join_next(u, un)) >= 0) {
				u[j].done = 1;
				tried = !memcmp(u[j].salt, real_salt, GROUP_SALT_LEN);
			}
		}
		assert(tried && k < 60);
	}
	/* nothing is written past the table, and what is there is unchanged */
	assert(!memcmp(t[0].salt, "\x01\x01\x01\x01", 4) && t[0].gid[0] == 2);
	printf("v3 announcement and search ok\n");
}

/* ---- the package and the state: no truncation goes unnoticed, with either snprintf ---- */
static void test_truncation(void)
{
	struct store c;
	struct group_set g;
	static char full[GROUP_BLOB_MAX], part[GROUP_BLOB_MAX];
	int mode, n, size, r;

	controller(&c);
	cur = &c;
	assert(group_set_parse("wifi:1,3;clients;fw;time", &g) == 0);
	for (mode = 0; mode < 2; mode++) {
		fw_semantic = mode;
		n = group_build(&g, get_cb, full, sizeof full);
		assert(n > 100 && n < GROUP_BLOB_MAX - 1);
		/* every size: the whole package or an error, never a cut one */
		for (size = 1; size <= n + 2; size++) {
			memset(part, 'x', sizeof part);
			r = group_build(&g, get_cb, part, size);
			if (r >= 0) {
				assert(r == n && !memcmp(part, full, n) && part[n] == 0);
				assert(size >= n + 2);	/* a text filling the buffer to its last byte counts as full */
			}
		}
		assert(group_build(&g, get_cb, part, n + 2) == n);
		assert(group_build(&g, get_cb, part, n + 1) == -1);
		assert(group_build(&g, get_cb, part, 10) == -1);
		/* the header alone does not fit, or just fits */
		assert(group_build(&g, get_cb, part, 20) == -1);
	}
	fw_semantic = 1;
	printf("truncation of packages ok\n");
}

/* the card of a member itself: what its hashes make of its state */
static void test_page_hashes(void)
{
	struct group_announce a;
	struct group_set cs;
	unsigned char self[16], ctl[16];

	memset(&a, 0, sizeof a);
	a.role = GROUP_ROLE_MEMBER;
	group_set_parse("", &cs);
	/* saved, controller heard */
	memset(self, 5, 16);
	memset(ctl, 5, 16);
	grp_page_hashes(self, ctl, 1, 1, 0);
	memcpy(a.hash, self, 16);
	assert(!strncmp(group_peer_state(&a, ctl, &cs), "in sync", 7));
	/* a package applied and not saved */
	grp_page_hashes(self, ctl, 1, 1, 1);
	memcpy(a.hash, self, 16);
	assert(!strcmp(group_peer_state(&a, ctl, &cs), "waiting"));
	/* no controller: what was applied stays in sync, nothing applied is waiting */
	memset(self, 5, 16);
	memset(ctl, 5, 16);
	grp_page_hashes(self, ctl, 0, 1, 0);
	memcpy(a.hash, self, 16);
	assert(!strncmp(group_peer_state(&a, ctl, &cs), "in sync", 7));
	memset(self, 0, 16);
	memset(ctl, 0, 16);
	grp_page_hashes(self, ctl, 0, 0, 0);
	memcpy(a.hash, self, 16);
	assert(!strcmp(group_peer_state(&a, ctl, &cs), "waiting"));
	puts("PASS: card of a member (package not saved, no controller and nothing received)");
}

static void test_json(void)
{
	static char big[GROUP_JSON_MAX * 2];
	char small[64];
	struct grp_jbuf j;
	struct group_announce a;
	struct group_set cs;
	unsigned char ch[16];
	int mode, i, peer_max = 0, peers;

	for (mode = 0; mode < 2; mode++) {
		fw_semantic = mode;
		grp_jinit(&j, small, sizeof small);
		GRP_JADD(&j, "{\"a\":%d}", 12);
		assert(!j.bad && j.n == 8 && !strcmp(small, "{\"a\":12}"));
		/* a text of the room's size or one less fills the buffer: an error (the firmware's snprintf
		 * cannot tell a fit from a cut); two less is kept */
		for (i = 55; i <= 70; i++) {
			char s[80];
			memset(s, 'x', i);
			s[i] = 0;
			grp_jinit(&j, small, sizeof small);
			GRP_JADD(&j, "%s", s);
			assert(j.bad == (i >= (int)sizeof small - 1));
			assert(j.bad || (j.n == i && !strcmp(small, s)));
		}
		grp_jinit(&j, small, 1);
		assert(j.bad);
		/* once bad, nothing more is written */
		grp_jinit(&j, small, 8);
		GRP_JADD(&j, "%s", "too long for it");
		assert(j.bad);
		GRP_JADD(&j, "%s", "x");
		grp_jstr(&j, "y");
		assert(j.bad && j.n == 0);
		/* strings: escapes, bytes outside ASCII as \u00xx, a string cut by the buffer is an error */
		grp_jinit(&j, small, sizeof small);
		grp_jstr(&j, "a\"b\\c\n\xc3\xa9");
		assert(!j.bad && !strcmp(small, "\"a\\\"b\\\\c\\u000a\\u00c3\\u00a9\""));
		grp_jinit(&j, small, sizeof small);
		grp_jstr(&j, "0123456789012345678901234567890123456789012345678901234567890123456789");	/* 70 */
		assert(j.bad);
		for (i = 3; i < 39; i++) {
			char s[40];
			memset(s, 'q', 36);
			s[36] = 0;
			grp_jinit(&j, small, i);
			grp_jstr(&j, s);
			assert(j.bad);		/* 36 characters and two quotes never fit in under 39 bytes */
		}
		{
			char s[40];
			memset(s, 'q', 36);
			s[36] = 0;
			grp_jinit(&j, small, 39);
			grp_jstr(&j, s);
			assert(!j.bad && j.n == 38);
		}
		grp_jinit(&j, small, 2);
		grp_jstr(&j, "");
		assert(j.bad);			/* no room for two quotes and a NUL */
		grp_jinit(&j, small, 3);
		grp_jstr(&j, "");
		assert(!j.bad && !strcmp(small, "\"\""));
	}
	fw_semantic = 1;

	/* worst case of the device list: 8 devices, names and firmware of bytes outside ASCII,
	 * every number at its largest. The buffer of the page's request must hold them with the
	 * rest of the state (GROUP_JSON_MAX). */
	memset(&a, 0, sizeof a);
	a.role = GROUP_ROLE_MEMBER;
	a.uplink = 2;
	a.gen = 0xffffffffUL;
	memset(a.hash, 0xff, 16);
	memset(a.mac, 0xff, 6);
	a.uptime = 0xffffffffUL;
	memset(a.name, 0xff, 32);
	memset(a.fw, 0xff, 12);
	a.accept_cats = GROUP_C_ALL;
	a.accept_nets = 0x7f;
	a.flags = 0xff;
	a.rssi = -128;
	a.rate = 65535;
	a.clients = 255;
	a.channel = 255;
	a.cpu = 255;
	a.mem_kb = 65535;
	memset(ch, 0, sizeof ch);
	cs.cats = GROUP_C_ALL;
	cs.nets = 0x7f;
	grp_jinit(&j, big, sizeof big);
	for (peers = 0; peers <= GROUP_PEERS; peers++) {	/* and this one */
		int before = j.n;
		grp_peer_json(&j, !peers, &a, "255.255.255.255", 2147483647L, ch, &cs, "identify", 0, "identify", "waiting", 2147483647L);
		assert(!j.bad);
		if (j.n - before > peer_max)
			peer_max = j.n - before;
	}
	/* the rest (about 600 bytes at the most): the state text, the join fields, the sets, the last
	 * event of 96 characters, the brackets; 800 with a margin */
	printf("json worst case: %d bytes per device, %d for 9; buffer %d\n", peer_max, j.n, GROUP_JSON_MAX);
	fflush(stdout);
	assert(j.n + 800 <= GROUP_JSON_MAX);
	/* a device that does not fit: the state is an error, never half a JSON */
	grp_jinit(&j, small, sizeof small);
	grp_peer_json(&j, 1, &a, "10.0.0.2", 3, ch, &cs, "", 0, "", "", 0);
	assert(j.bad);
	printf("json ok\n");
}

/* ---- a package with UTF-8 and numbered items goes from a controller to a member intact:
 * what the old "%.*s" in grp_value (not supported by the firmware's snprintf before 3.6.15)
 * would have lost is NET_ON#n and the WLN_AuthMode#n items ---- */
static void test_roundtrip_utf8(void)
{
	struct store c, m;
	struct group_apply_result r;
	static char blob[GROUP_BLOB_MAX], blob2[GROUP_BLOB_MAX];
	int n, n2, mode;
	static const char ssid2[] = "Caf\xc3\xa9 \xe2\x98\x95 \xe2\x80\x9cOffice\xe2\x80\x9d";	/* "Café ☕ “Office”" */

	for (mode = 0; mode < 2; mode++) {
		fw_semantic = mode;
		controller(&c);
		st_put(&c, "WLN_SSID2", ssid2);
		st_put(&c, "WLN_WPAPSK2", "p\xc3\xa4ss w\xc3\xb6rd #2");
		st_put(&c, "WLN_AuthMode", "WPA2PSK;WPA3PSK;WPA2PSK;OPEN");
		st_put(&c, "WLN_EncrypType", "AES;AES;TKIP;NONE");
		st_put(&c, "WLN_HideSSID", "0;1;0;0");
		st_put(&c, "SYS_NET_OFF", "3");
		n = build(&c, "wifi:1,2,3", blob);
		assert(strstr(blob, "NET_ON#1=1\n") && strstr(blob, "NET_ON#2=1\n") && strstr(blob, "NET_ON#3=1\n"));
		assert(strstr(blob, "NET_OFF#3=1\n") && strstr(blob, "NET_OFF#2=0\n"));
		assert(strstr(blob, "WLN_AuthMode#2=WPA3PSK\n") && strstr(blob, "WLN_EncrypType#3=TKIP\n") && strstr(blob, "WLN_HideSSID#2=1\n"));
		assert(strstr(blob, "WLN_SSID2=Caf\xc3\xa9 \xe2\x98\x95 \xe2\x80\x9cOffice\xe2\x80\x9d\n"));
		member(&m);
		apply(&m, blob, n, &r);
		assert(!strcmp(st_get(&m, "WLN_SSID2"), ssid2));
		assert(!strcmp(st_get(&m, "WLN_WPAPSK2"), "p\xc3\xa4ss w\xc3\xb6rd #2"));
		assert(!strcmp(st_get(&m, "WLN_AuthMode"), "WPA2PSK;WPA3PSK;WPA2PSK;OPEN;OPEN;OPEN;OPEN"));
		assert(!strcmp(st_get(&m, "WLN_HideSSID"), "0;1;0;0"));	/* unchanged: its items already agree */
		assert(!strcmp(st_get(&m, "WLN_BssidNum"), "3") && !strcmp(st_get(&m, "SYS_NET_OFF"), "3"));
		/* the member's package is the controller's, byte for byte */
		n2 = build(&m, "wifi:1,2,3", blob2);
		assert(n2 == n && !memcmp(blob, blob2, n));
	}
	fw_semantic = 1;
	printf("UTF-8 round trip ok\n");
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
		{ GROUP_C_CLIENTS | GROUP_C_FW, 0 }, { GROUP_C_TIME | GROUP_C_ADMIN | GROUP_C_MAINT, 0 },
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

static void test_label_publish(void)
{
	static const unsigned char mac[6] = { 2, 0, 0, 0xab, 0xcd, 0xef };
	char log[GROUP_LOG_LABEL];
	char out[33], small[5], raw[32];

	group_label("kitchen", mac, out, sizeof out);
	assert(!strcmp(out, "kitchen"));
	group_label("", mac, out, sizeof out);
	assert(!strcmp(out, "02:00:00:ab:cd:ef"));
	group_label(NULL, mac, out, sizeof out);
	assert(!strcmp(out, "02:00:00:ab:cd:ef"));
	/* from the network: no control characters, no format sequences, no high bytes */
	group_label("a\r\nb%s\x1b\x7f\xc3", mac, out, sizeof out);
	assert(!strcmp(out, "a??b?s???"));
	/* a name read while it is being replaced may miss its NUL: 32 characters at most */
	memset(raw, 'x', sizeof raw);
	group_label(raw, mac, out, sizeof out);
	assert(strlen(out) == 32);
	group_log_label("kitchen", mac, log, sizeof log);
	assert(!strcmp(log, "kitchen (02:00:00:ab:cd:ef)"));
	group_log_label("", mac, log, sizeof log);
	assert(!strcmp(log, "02:00:00:ab:cd:ef"));
	group_log_label("0123456789012345678901234567890%", mac, log, sizeof log);
	assert(!strcmp(log, "0123456789012345678901234567890? (02:00:00:ab:cd:ef)"));
	group_log_label("01234567890123456789012345678901", mac, log, sizeof log);
	assert(strlen(log) == GROUP_LOG_LABEL - 2);
	group_label("kitchen", mac, small, sizeof small);
	assert(!strcmp(small, "kitc"));
	assert(group_publish_ok(0, 0));
	assert(!group_publish_ok(1, 0) && !group_publish_ok(0, 1) && !group_publish_ok(1, 1));
}

/* the transfer request of an address that did not announce; the search result that stays on the page */
static void test_replay_serve(void)
{
	/* the transfer: announced in the last 35 s, once in 2 s */
	assert(!group_serve_ok(100, 0, 35, 0, 2));			/* never announced */
	assert(!group_serve_ok(100, 64, 35, 0, 2));			/* announced 36 s ago */
	assert(group_serve_ok(100, 65, 35, 0, 2));
	assert(!group_serve_ok(100, 95, 35, 99, 2) && group_serve_ok(101, 95, 35, 99, 2));	/* once in 2 s */
	assert(!group_serve_ok(101, 95, 35, 100, 2) && group_serve_ok(102, 95, 35, 100, 2) && group_serve_ok(105, 95, 35, 100, 2));
	/* a member that was refused asks again after 5 s (group_retry_wait(1)) and is served */
	assert(group_retry_wait(1) >= 2 && group_serve_ok(100 + group_retry_wait(1), 100, 35, 100, 2));
	/* NOMATCH and NOGROUP are cleared after 5 minutes */
	assert(!group_join_res_stale(1000, 0, 300) && !group_join_res_stale(1299, 1000, 300) && group_join_res_stale(1300, 1000, 300));
}

static void test_retry_wait(void)
{
	assert(group_retry_wait(0) == 0 && group_retry_wait(-1) == 0);
	assert(group_retry_wait(1) == 5 && group_retry_wait(2) == 10 && group_retry_wait(3) == 20);
	assert(group_retry_wait(6) == 160 && group_retry_wait(7) == 300 && group_retry_wait(8) == 300 && group_retry_wait(1000) == 300);
}

static void test_save_retry(void)
{
	struct group_save_retry r;
	int i;
	long now = 1000;

	/* growing waits, then no more: every attempt writes the flash */
	assert(group_save_wait(0) == 30 && group_save_wait(1) == 60 && group_save_wait(4) == 480);
	assert(group_save_wait(GROUP_SAVE_TRIES) == -1 && group_save_wait(-1) == -1);
	memset(&r, 0, sizeof r);
	assert(group_save_step(&r, now, 1, 0) == GROUP_SAVE_NONE);		/* nothing pending */
	group_save_failed(&r, now);
	for (i = 0; i < GROUP_SAVE_TRIES; i++) {
		assert(group_save_step(&r, now + group_save_wait(i) - 1, 1, 0) == GROUP_SAVE_NONE);
		now += group_save_wait(i);
		assert(group_save_step(&r, now, 1, 1) == GROUP_SAVE_NONE);	/* the web server is saving */
		assert(group_save_step(&r, now, 1, 0) == GROUP_SAVE_TRY);
		group_save_failed(&r, now);
	}
	assert(r.pending && group_save_step(&r, now + 100000, 1, 0) == GROUP_SAVE_NONE);	/* gave up, still pending */
	/* somebody else's save writes it: done, and the next failure starts over */
	assert(group_save_step(&r, now, 0, 0) == GROUP_SAVE_DONE && !r.pending && !r.tries);
	assert(group_save_step(&r, now, 0, 0) == GROUP_SAVE_NONE);
}

static void test_still_member(void)
{
	static const char hex[] = "000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f";
	unsigned char key[32];
	int i;

	for (i = 0; i < 32; i++)
		key[i] = (unsigned char)i;
	assert(group_still_member("member", hex, key));
	assert(!group_still_member("off", hex, key) && !group_still_member("", hex, key));
	assert(!group_still_member("controller", hex, key));
	assert(!group_still_member("member", "", key));
	key[31] ^= 1;
	assert(!group_still_member("member", hex, key));
}

/* the table of devices: announcements sealed earlier and sent again from other addresses */
static struct grp_peer tab[GROUP_PEERS][GROUP_PATHS];

static int peer_hear(int dev, int role, unsigned long gen, unsigned long uptime, unsigned long ip, long now)
{
	struct group_announce a;
	int joined;

	memset(&a, 0, sizeof a);
	a.mac[5] = (unsigned char)dev;
	a.role = (unsigned char)role;
	a.gen = gen;
	a.uptime = uptime;
	group_peer_heard(tab, &a, ip, now, &joined);
	return joined;
}

static struct grp_peer *peer_of(int dev, long now)
{
	unsigned char mac[6] = { 0 };
	struct grp_peer *row;

	mac[5] = (unsigned char)dev;
	row = group_peer_row(tab, mac);
	return row ? group_peer_best(row, now) : NULL;
}

static int peer_rows(void)
{
	int i, n = 0;

	for (i = 0; i < GROUP_PEERS; i++)
		n += group_peer_best(tab[i], 0) != NULL;
	return n;
}

static void test_peer_replay(void)
{
	const int ctl = GROUP_ROLE_CONTROLLER, mem = GROUP_ROLE_MEMBER;
	unsigned char mac[6] = { 0, 0, 0, 0, 0, 1 };
	struct grp_peer *p;
	long t;
	int c, i;

	/* the replay (high uptime, address 9) is heard first after the controller restarted:
	 * the controller (address 2) is taken in all the same */
	memset(tab, 0, sizeof tab);
	assert(peer_hear(1, ctl, 4, 5000, 9, 100));
	assert(!peer_hear(1, ctl, 4, 3, 2, 101));
	p = peer_of(1, 101);
	/* one device in the list and in the count, whatever the addresses */
	assert(peer_rows() == 1 && group_peer_controller(tab, 101, &c) == p && c == 1);
	assert(group_peer_unsure(group_peer_row(tab, mac), 101));
	/* the transfer with the replayed address fails: the other one is tried and stays */
	assert(p->ip == 9);
	group_peer_result(p, 0);
	p = peer_of(1, 106);
	assert(p->ip == 2);
	group_peer_result(p, 1);
	assert(!group_peer_unsure(group_peer_row(tab, mac), 106));
	/* replays from many addresses, newer generation included: the proven one is kept */
	for (i = 0; i < 40; i++) {
		assert(!peer_hear(1, ctl, 5, 9000, 20 + i, 107));
		assert(peer_of(1, 107)->ip == 2);
	}
	assert(peer_rows() == 1);
	/* one failed transfer does not give way to an address never tried; two do, and the
	 * proven one comes back once the others failed too */
	group_peer_result(peer_of(1, 108), 0);
	assert(peer_of(1, 108)->ip == 2);
	group_peer_result(peer_of(1, 108), 0);
	assert(peer_of(1, 108)->ip != 2);
	for (i = 0; i < GROUP_PATHS - 1 && peer_of(1, 108)->ip != 2; i++)
		group_peer_result(peer_of(1, 108), 0);
	assert(peer_of(1, 108)->ip == 2);

	/* a new address (DHCP): used once the old one is silent, with or without a restart */
	memset(tab, 0, sizeof tab);
	peer_hear(1, ctl, 4, 500, 2, 100);
	group_peer_result(peer_of(1, 100), 1);
	for (t = 105; t <= 140; t += 5)
		assert(!peer_hear(1, ctl, 4, t - 104, 3, t));
	assert(peer_of(1, 135)->ip == 2);
	assert(peer_of(1, 136)->ip == 3 && peer_rows() == 1);
	/* all silent: the address heard last is listed */
	assert(peer_of(1, 500)->ip == 3 && !group_peer_controller(tab, 500, &c) && !c);

	/* a full table: a new device takes the place of an unproven one, never of a proven one */
	memset(tab, 0, sizeof tab);
	for (i = 1; i <= GROUP_PEERS; i++)
		peer_hear(i, i == 1 ? ctl : mem, 1, 50, i, 100 + i);
	group_peer_result(peer_of(1, 110), 1);
	assert(peer_hear(100, mem, 1, 50, 100, 112));
	assert(peer_of(1, 112) && !peer_of(2, 112) && peer_of(100, 112) && peer_rows() == GROUP_PEERS);
}

/* transfers that only the address real answers; the attempt that reached it, 0 if none did */
static int peer_reach(unsigned long real, int tries, long now)
{
	int i;

	for (i = 1; i <= tries; i++) {
		struct grp_peer *p = peer_of(1, now);
		group_peer_result(p, p->ip == real);
		if (p->ip == real)
			return i;
	}
	return 0;
}

static void test_peer_saturated(void)
{
	const int ctl = GROUP_ROLE_CONTROLLER;
	int i, proven;

	/* both addresses failed for long (the replay at 9 heard first, same generation): the
	 * controller at 2, once it answers, is asked again within two attempts, also when the
	 * replayed address was proven once and across the wrap of the counter */
	for (proven = 0; proven <= 1; proven++) {
		memset(tab, 0, sizeof tab);
		grp_tries = ~0u - 3;
		peer_hear(1, ctl, 4, 5000, 9, 100);
		if (proven)
			group_peer_result(peer_of(1, 100), 1);
		peer_hear(1, ctl, 4, 3, 2, 101);
		for (i = 0; i < 12; i++) {
			int n = peer_reach(0, 1, 101);
			assert(!n);
		}
		i = peer_reach(2, 2, 101);
		assert(i && peer_of(1, 101)->ip == 2);
	}
}

/* what a member's restart can be left waiting for (GROUP_C_NOWAIT not set): a new name,
 * password or security of a network that is on and has no schedule */
static unsigned waits(struct store *c, struct store *m, const char *key, const char *val)
{
	static char blob[GROUP_BLOB_MAX];
	struct group_apply_result r;

	st_put(c, key, val);
	apply(m, blob, build(c, "wifi:1,2,3", blob), &r);
	assert(r.changed & (GROUP_C_WIFI | GROUP_C_NETOFF));
	return !(r.changed & GROUP_C_NOWAIT);
}

/* the groups applied at once after one change, which must need no restart */
static unsigned live(struct store *c, struct store *m, const char *key, const char *val)
{
	static char blob[GROUP_BLOB_MAX];
	struct group_apply_result r;

	st_put(c, key, val);
	apply(m, blob, build(c, "wifi:1,2,3", blob), &r);
	assert(!(r.changed & (GROUP_C_WIFI | GROUP_C_NOWAIT)));
	return (r.changed & GROUP_C_LIVE) >> GROUP_C_LIVE_SHIFT;
}

/* controller and member with the same three networks, all on, no schedule */
static void in_step(struct store *c, struct store *m)
{
	static char blob[GROUP_BLOB_MAX];
	struct group_apply_result r;

	controller(c);
	st_put(c, "SYS_NET3_SCHED", "");
	member(m);
	st_put(m, "WLN_BssidNum", "1");
	st_put(m, "WLN_ApCliSsid", "");
	apply(m, blob, build(c, "wifi:1,2,3", blob), &r);
	assert(!strcmp(st_get(m, "WLN_BssidNum"), "3"));
}

static void test_restart_wait(void)
{
	static struct store c, m;

	/* password, name, security alone: can wait, also one generation after the other */
	in_step(&c, &m);
	assert(waits(&c, &m, "WLN_WPAPSK2", "newpassword"));
	assert(waits(&c, &m, "WLN_SSID3", "Visitors"));
	assert(waits(&c, &m, "WLN_AuthMode", "WPA2PSK;WPA2PSK;WPA2PSK;OPEN"));
	/* a later generation that removes a network or changes an address cannot */
	assert(!waits(&c, &m, "WLN_BssidNum", "2"));
	in_step(&c, &m);
	assert(!waits(&c, &m, "SYS_NET3_IP", "10.0.33.1/24"));
	in_step(&c, &m);
	assert(live(&c, &m, "SYS_NET3_SCHED", "08:00-20:00") == LIVE_SCHED);
	/* a scheduled network comes up by itself: not with the old password */
	assert(!waits(&c, &m, "WLN_WPAPSK3", "newpassword"));
	/* a network that is off with a new password, then switched on */
	in_step(&c, &m);
	assert(waits(&c, &m, "WLN_WPAPSK1", "another-password"));
	st_put(&c, "SYS_NET_OFF", "3");
	st_put(&c, "WLN_WPAPSK3", "newpassword");
	assert(!waits(&c, &m, "SYS_NET_OFF", "3"));
	assert(!waits(&c, &m, "WLN_WPAPSK3", "newer-password"));
	st_put(&c, "WLN_WPAPSK3", "newest-password");
	assert(!waits(&c, &m, "SYS_NET_OFF", ""));
	printf("restart wait ok\n");
}

static void test_live_fields(void)
{
	static struct store c, m;
	static char blob[GROUP_BLOB_MAX];
	static const struct { const char *key, *val; unsigned live; } f[] = {
		{ "SYS_NET3_SCHED", "08:00-20:00", LIVE_SCHED },
		{ "SYS_NET3_INTERNET", "0", LIVE_NET },
		{ "SYS_NET3_REACH", "device,lan", LIVE_NET },
		{ "WLN_HideSSID", "0;1;1;0", LIVE_WIFI },
		{ "WLN_NoForwarding", "1;0;0;0;0;0;0", LIVE_WIFI | LIVE_NET },
	};
	struct group_apply_result r;
	unsigned i;

	for (i = 0; i < sizeof f / sizeof f[0]; i++) {
		in_step(&c, &m);
		st_put(&c, f[i].key, f[i].val);
		m.writes = 0;
		apply(&m, blob, build(&c, "wifi:1,2,3", blob), &r);
		assert(r.changed == f[i].live << GROUP_C_LIVE_SHIFT && m.writes == 1);
		/* the same package again: nothing to apply, nothing written */
		m.writes = 0;
		apply(&m, blob, build(&c, "wifi:1,2,3", blob), &r);
		assert(!r.changed && !m.writes);
	}
	in_step(&c, &m);
	assert(!waits(&c, &m, "SYS_NET3_VIA", "wg"));
	/* the clients keep the old DNS server until they renew: restart at once */
	in_step(&c, &m);
	assert(!waits(&c, &m, "SYS_NET3_DNS", "9.9.9.9"));
	in_step(&c, &m);
	assert(waits(&c, &m, "WLN_SSID3", "Visitors"));
	/* a live change with one for the next boot: restart at once, nothing applied before */
	for (i = 0; i < 2; i++) {
		in_step(&c, &m);
		st_put(&c, "SYS_NET3_INTERNET", "0");
		st_put(&c, "WLN_HideSSID", "0;1;1;0");
		st_put(&c, i ? "WLN_SSID3" : "SYS_NET3_VIA", i ? "Visitors" : "wg");
		apply(&m, blob, build(&c, "wifi:1,2,3", blob), &r);
		assert((r.changed & GROUP_C_WIFI) && (r.changed & GROUP_C_NOWAIT) && !(r.changed & GROUP_C_LIVE));
	}
	printf("live fields ok\n");
}

/* ---- Wi-Fi client lists of the group ---- */
static const unsigned char cl_key[32] = { 1, 2, 3 }, cl_gid[8] = { 9, 8, 7, 6, 5, 4, 3, 2 };
static unsigned cl_nonce_count;

struct cl_node {
	struct group_cstate st;
	struct group_chead head;
	struct group_list list;
	unsigned char mac[6];
	unsigned char wire[2][GROUP_CL_LEN_MAX];
	int len[2], parts;
};

static void cl_boot(struct cl_node *n, int dev, unsigned long boot, int clients)
{
	int i;

	group_clients_clear(&n->st);
	memset(n, 0, sizeof *n);
	n->mac[0] = 2;
	n->mac[5] = (unsigned char)dev;
	memcpy(n->head.mac, n->mac, 6);
	n->head.boot = boot;
	n->list.n = clients;
	strcpy(n->list.ssid[0], "home");
	for (i = 0; i < clients; i++) {
		struct group_client *c = &n->list.client[i];

		c->mac[0] = 4;
		c->mac[4] = (unsigned char)dev;
		c->mac[5] = (unsigned char)i;
		c->net = (unsigned char)(i % GROUP_NET_MAX + 1);
		c->rssi = -50;
		c->ip[0] = 192; c->ip[3] = (unsigned char)i;
		c->connected = 1000 + i;
		c->idle = 3;
		sprintf(c->name, "client %d", i);
	}
}

/* what the thread does at every send */
static void cl_make(struct cl_node *n, long now)
{
	unsigned char chal[GROUP_CL_CHAL_LEN], nonce[12];
	static unsigned count;
	int k;

	count++;
	memset(chal, 0x5a, sizeof chal);
	memcpy(chal, &count, sizeof count);
	group_clients_challenge(&n->st, chal);
	memcpy(n->head.challenge, chal, sizeof chal);
	group_clients_echo(&n->st, now, &n->head);
	n->head.seq++;
	n->parts = group_clients_parts(n->list.n);
	for (k = 0; k < n->parts; k++) {
		memset(nonce, 0, sizeof nonce);
		cl_nonce_count++;
		memcpy(nonce, &cl_nonce_count, sizeof cl_nonce_count);
		n->len[k] = group_clients_seal(cl_key, cl_gid, nonce, &n->head, &n->list, k, n->wire[k]);
		assert(n->len[k] > 0 && n->len[k] <= GROUP_CL_LEN_MAX);
	}
}

static int cl_take(struct cl_node *to, const unsigned char *wire, int len, long now)
{
	unsigned char buf[GROUP_CL_LEN_MAX];
	static struct group_cmsg m;

	memcpy(buf, wire, len);
	if (group_clients_open(cl_key, cl_gid, buf, len, &m))
		return -2;
	return group_clients_rx(&to->st, &m, to->mac, now);
}

/* all the parts of the last send of from; the result of the last one */
static int cl_deliver(struct cl_node *from, struct cl_node *to, long now)
{
	int k, r = -2;

	for (k = 0; k < from->parts; k++)
		r = cl_take(to, from->wire[k], from->len[k], now);
	return r;
}

/* b hears a, answers, and a's next list is accepted by b */
static void cl_meet(struct cl_node *a, struct cl_node *b, long now)
{
	cl_make(b, now);
	assert(cl_deliver(b, a, now) >= 0);
	cl_make(a, now);
	assert(cl_deliver(a, b, now) == 1);
}

static int cl_shown(const struct group_src *src, int n)
{
	int s, i, shown = 0;

	for (s = 0; s < n; s++)
		for (i = 0; i < src[s].list->n; i++)
			shown += group_clients_wins(src, n, s, i);
	return shown;
}

static void test_client_format(void)
{
	static const int counts[] = { 0, 1, 16, 17, 32 };
	static struct cl_node a, b;
	static struct group_cmsg m;
	static struct group_list bad;
	unsigned char buf[GROUP_CL_LEN_MAX + 1], nonce[12] = { 0 }, key2[32] = { 1, 2, 4 }, gid2[8] = { 9 };
	unsigned char salt[GROUP_SALT_LEN] = { 0 };
	struct group_announce ann;
	const struct group_list *got;
	long age;
	int c, i, k, n;

	for (c = 0; c < (int)(sizeof counts / sizeof counts[0]); c++) {
		cl_boot(&a, 1, 11, counts[c]);
		cl_boot(&b, 2, 22, 0);
		cl_meet(&a, &b, 100);
		assert(a.parts == (counts[c] > 16 ? 2 : 1));
		got = group_clients_list(&b.st, a.mac, 100, &age);
		assert(got && age == 0 && got->n == counts[c] && !strcmp(got->ssid[0], "home"));
		for (i = 0; i < counts[c]; i++) {
			const struct group_client *x = &got->client[i], *y = &a.list.client[i];
			assert(!memcmp(x->mac, y->mac, 6) && x->net == y->net && x->rssi == y->rssi && !memcmp(x->ip, y->ip, 4));
			assert(x->connected == y->connected && x->idle == y->idle && !strcmp(x->name, y->name));
		}
	}

	/* the largest datagram: 8 echoes and 16 records; full length names and SSIDs */
	cl_boot(&a, 1, 11, 16);
	a.head.n_echo = GROUP_CL_PEERS;
	memset(a.list.ssid, 'S', sizeof a.list.ssid);
	memset(a.list.client[15].name, 'N', sizeof a.list.client[15].name);
	n = group_clients_seal(cl_key, cl_gid, nonce, &a.head, &a.list, 0, a.wire[0]);
	assert(n == GROUP_CL_LEN_MAX && n == 1208);
	memcpy(buf, a.wire[0], n);
	assert(!group_clients_open(cl_key, cl_gid, buf, n, &m));
	assert(strlen(m.ssid[6]) == 32 && strlen(m.client[15].name) == 32 && m.head.n_echo == 8 && m.n == 16);

	/* every byte altered, every truncation, one byte more */
	for (i = 0; i < n; i++) {
		memcpy(buf, a.wire[0], n);
		buf[i] ^= 1;
		assert(group_clients_open(cl_key, cl_gid, buf, n, &m) == -1);
	}
	for (i = 0; i <= n + 1; i++) {
		if (i == n)
			continue;
		memcpy(buf, a.wire[0], n);
		buf[n] = 0;
		assert(group_clients_open(cl_key, cl_gid, buf, i, &m) == -1);
	}
	memcpy(buf, a.wire[0], n);
	assert(group_clients_open(key2, cl_gid, buf, n, &m) == -1);
	memcpy(buf, a.wire[0], n);
	assert(group_clients_open(cl_key, gid2, buf, n, &m) == -1);
	/* never taken for an announcement or a transfer reply, nor the other way round */
	assert(group_announce_head(a.wire[0], n, key2, salt) == -1 && !group_is_v2_announce(a.wire[0], n));
	assert(group_reply_len(cl_gid, a.wire[0]) == -1);
	memset(&ann, 0, sizeof ann);
	group_announce_seal(cl_key, cl_gid, salt, nonce, &ann, buf);
	assert(group_clients_open(cl_key, cl_gid, buf, GROUP_ANN_LEN, &m) == -1);

	/* sealed with the right key but wrong inside: type, version, part, parts, counts, network */
	{
		static const struct { int off, val; } wrong[] = {
			{ 0, 2 }, { 1, 2 }, { 2, 1 }, { 3, 2 }, { 3, 0 }, { 26, 9 }, { 26, 7 },
			{ 27, 33 }, { 27, 17 }, { 27, 15 }, { 28, 17 }, { 28, 15 },
			{ 32 + 8 * 14 + 224 + 6, 0 }, { 32 + 8 * 14 + 224 + 15 * 50 + 6, 8 },
		};
		int len = n - GROUP_CL_HDR - 16;

		for (k = 0; k < (int)(sizeof wrong / sizeof wrong[0]); k++) {
			memcpy(buf, a.wire[0], n);
			assert(!aead_open(buf + GROUP_CL_HDR, cl_key, buf + 12, buf, GROUP_CL_HDR, buf + GROUP_CL_HDR, len + 16));
			buf[GROUP_CL_HDR + wrong[k].off] = (unsigned char)wrong[k].val;
			aead_seal(buf + GROUP_CL_HDR, cl_key, buf + 12, buf, GROUP_CL_HDR, buf + GROUP_CL_HDR, len);
			assert(group_clients_open(cl_key, cl_gid, buf, n, &m) == -1);
		}
	}

	/* bad input is not sealed */
	bad = a.list;
	bad.n = 33;
	assert(group_clients_seal(cl_key, cl_gid, nonce, &a.head, &bad, 0, buf) == -1);
	bad.n = 16;
	assert(group_clients_seal(cl_key, cl_gid, nonce, &a.head, &bad, 1, buf) == -1);
	bad.client[3].net = 8;
	assert(group_clients_seal(cl_key, cl_gid, nonce, &a.head, &bad, 0, buf) == -1);
	group_clients_clear(&a.st);
	group_clients_clear(&b.st);
	printf("client list format ok\n");
}

static void test_client_replay(void)
{
	static struct cl_node a, b;
	static unsigned char old[2][GROUP_CL_LEN_MAX];
	static struct group_cstate before;
	const struct group_list *got;
	int old_len[2];
	long age;

	cl_boot(&a, 1, 11, 2);
	cl_boot(&b, 2, 22, 0);
	/* a first message answers nothing: only its challenge is noted */
	cl_make(&a, 100);
	assert(cl_deliver(&a, &b, 100) == 0 && group_clients_node_state(&b.st, a.mac, 100) == GROUP_NODE_NO_DATA);
	cl_meet(&a, &b, 100);
	memcpy(old[0], a.wire[0], a.len[0]);
	old_len[0] = a.len[0];
	/* the same datagram again, and an older one */
	assert(cl_take(&b, old[0], old_len[0], 101) == -1);
	cl_make(&a, 110);
	assert(cl_deliver(&a, &b, 110) == 1);
	before = b.st;
	assert(cl_take(&b, old[0], old_len[0], 111) == -1 && !memcmp(&before, &b.st, sizeof before));
	/* the challenge it answered has expired: nothing of it is taken */
	cl_make(&b, 120);
	cl_make(&b, 130);
	cl_make(&b, 140);
	assert(cl_take(&b, old[0], old_len[0], 140) == 0);
	assert(group_clients_node_state(&b.st, a.mac, 140) == GROUP_NODE_OK);	/* the list of 110 */
	assert(!memcmp(&before.peer[0].challenge, &b.st.peer[0].challenge, GROUP_CL_CHAL_LEN));
	/* own broadcast */
	assert(cl_deliver(&a, &a, 140) == -1);

	/* the receiver restarts: a recorded message is not a list any more */
	cl_boot(&b, 2, 23, 0);
	cl_make(&b, 5);
	assert(cl_take(&b, old[0], old_len[0], 5) == 0);
	assert(group_clients_node_state(&b.st, a.mac, 5) == GROUP_NODE_NO_DATA);
	/* the true node is verified within one exchange, though the recording came first */
	cl_meet(&a, &b, 10);

	/* the sender restarts (new boot id, sequence from 1) long after or right away */
	cl_boot(&a, 1, 12, 3);
	cl_make(&a, 20);
	assert(cl_deliver(&a, &b, 20) == 0);	/* b still waits for the old challenge */
	cl_make(&b, 20);
	assert(cl_deliver(&b, &a, 20) == 0);
	cl_make(&a, 30);
	assert(cl_deliver(&a, &b, 30) == 1);
	got = group_clients_list(&b.st, a.mac, 30, &age);
	assert(got && got->n == 3);

	/* two parts: the old list stays until both arrived, in any order */
	a.list.n = 20;
	{
		int i;
		for (i = 3; i < 20; i++)
			a.list.client[i] = a.list.client[0], a.list.client[i].mac[5] = (unsigned char)i;
	}
	cl_make(&b, 40);
	assert(cl_deliver(&b, &a, 40) == 1);
	cl_make(&a, 40);
	memcpy(old[0], a.wire[0], a.len[0]);
	memcpy(old[1], a.wire[1], a.len[1]);
	old_len[0] = a.len[0];
	old_len[1] = a.len[1];
	assert(cl_take(&b, old[1], old_len[1], 40) == 0);
	got = group_clients_list(&b.st, a.mac, 40, &age);
	assert(got && got->n == 3 && age == 10);
	assert(cl_take(&b, old[1], old_len[1], 40) == -1);
	/* the other part of this send is lost: a part of the next one does not complete it */
	cl_make(&a, 50);
	assert(cl_take(&b, a.wire[0], a.len[0], 50) == 0);
	assert(cl_take(&b, old[0], old_len[0], 50) == -1);
	got = group_clients_list(&b.st, a.mac, 50, &age);
	assert(got && got->n == 3);
	assert(cl_take(&b, a.wire[1], a.len[1], 50) == 1);
	got = group_clients_list(&b.st, a.mac, 50, &age);
	assert(got && got->n == 20 && got->client[19].mac[5] == 19 && age == 0);
	/* a third send reuses the buffers; parts missing until the list expires */
	cl_make(&b, 60);
	cl_make(&a, 60);
	assert(cl_take(&b, a.wire[0], a.len[0], 60) == 0);
	assert(group_clients_node_state(&b.st, a.mac, 85) == GROUP_NODE_OK);
	assert(group_clients_node_state(&b.st, a.mac, 86) == GROUP_NODE_STALE);
	assert(!group_clients_list(&b.st, a.mac, 86, &age));
	group_clients_clear(&a.st);
	group_clients_clear(&b.st);
	printf("client list replay ok\n");
}

static void test_client_union(void)
{
	static struct cl_node a, b, c, x;
	static struct group_cstate empty;
	unsigned char macs[2][6];
	struct group_src src[3];
	long age;
	int i;

	cl_boot(&a, 1, 11, 2);
	cl_boot(&b, 2, 22, 2);
	cl_boot(&c, 3, 33, 0);
	/* the phone moved from a to b: newer association there */
	b.list.client[0] = a.list.client[0];
	b.list.client[0].connected = 5;
	cl_meet(&a, &c, 100);
	cl_meet(&b, &c, 100);
	src[0].list = group_clients_list(&c.st, a.mac, 100, &age);
	src[0].age = age;
	src[1].list = group_clients_list(&c.st, b.mac, 100, &age);
	src[1].age = age;
	assert(cl_shown(src, 2) == 3 && !group_clients_wins(src, 2, 0, 0) && group_clients_wins(src, 2, 1, 0));
	/* the age of a list counts: the association seen 20 s ago with 5 s is now 25 s old */
	a.list.client[0].connected = 15;
	src[0].list = &a.list; src[0].age = 0;
	src[1].list = &b.list; src[1].age = 20;
	assert(group_clients_wins(src, 2, 0, 0) && !group_clients_wins(src, 2, 1, 0));
	/* same time: the one with less idle, then the first */
	src[1].age = 10;
	b.list.client[0].idle = 1;
	assert(!group_clients_wins(src, 2, 0, 0) && group_clients_wins(src, 2, 1, 0));
	b.list.client[0].idle = a.list.client[0].idle;
	assert(group_clients_wins(src, 2, 0, 0) && !group_clients_wins(src, 2, 1, 0));
	/* a MAC twice in one list is shown once */
	a.list.client[1] = a.list.client[0];
	src[1].list = &a.list;
	src[1].age = 0;
	assert(cl_shown(src, 2) == 1);

	/* node states and complete */
	memcpy(macs[0], a.mac, 6);
	memcpy(macs[1], b.mac, 6);
	assert(group_clients_complete(&c.st, (const unsigned char (*)[6])macs, 2, 100, GROUP_CL_START_S, 1));
	assert(!group_clients_complete(&c.st, (const unsigned char (*)[6])macs, 2, 100, GROUP_CL_START_S - 1, 1));
	assert(!group_clients_complete(&c.st, (const unsigned char (*)[6])macs, 2, 100, 1000, 0));
	assert(!group_clients_complete(&c.st, (const unsigned char (*)[6])macs, 2, 136, 1000, 1));
	assert(group_clients_complete(&empty, (const unsigned char (*)[6])macs, 0, 100, 1000, 1));
	assert(!group_clients_complete(&empty, (const unsigned char (*)[6])macs, 1, 100, 1000, 1));

	/* a Wi-Fi uplink never up: nothing counts; up: the start period runs from then */
	assert(group_clients_since(0, 100, 1, 0) == 0);
	assert(group_clients_since(0, 140, 1, 1) == 140 && group_clients_since(140, 150, 1, 1) == 140);
	/* dropped and back: the period starts again */
	assert(group_clients_since(140, 200, 1, 0) == 0 && group_clients_since(0, 400, 1, 1) == 400);
	/* no Wi-Fi uplink (cable): from the first exchange, whatever the radio says */
	assert(group_clients_since(0, 100, 0, 0) == 100 && group_clients_since(100, 500, 0, 0) == 100);
	assert(group_clients_since(0, 0, 0, 0) == 1);
	assert(group_clients_node_state(&empty, a.mac, 100) == GROUP_NODE_NO_DATA);

	/* a peer silent for too long is not echoed any more */
	group_clients_echo(&c.st, 100, &c.head);
	assert(c.head.n_echo == 2);
	group_clients_echo(&c.st, 136, &c.head);
	assert(c.head.n_echo == 0);

	/* more nodes than entries: the one silent longest makes room */
	for (i = 0; i < GROUP_CL_PEERS; i++) {
		cl_boot(&x, 10 + i, 40 + i, 1);
		cl_meet(&x, &c, 110 + i);
		group_clients_clear(&x.st);
	}
	assert(group_clients_node_state(&c.st, a.mac, 117) == GROUP_NODE_NO_DATA);
	assert(group_clients_node_state(&c.st, x.mac, 117) == GROUP_NODE_OK);

	group_clients_clear(&a.st);
	group_clients_clear(&b.st);
	group_clients_clear(&c.st);
	printf("client list union ok\n");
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
	test_dev_names();
	test_apply();
	test_outside_manifest();
	test_networks_on_off();
	test_restart_wait();
	test_live_fields();
	test_messages();
	test_v3_keys();
	test_v3_announce();
	test_truncation();
	test_json();
	test_roundtrip_utf8();
	test_pull();
	test_accept();
	test_uplink_follow();
	test_peer_state();
	test_page_hashes();
	test_commands();
	test_on_lan();
	test_key_cat();
	test_retry_wait();
	test_save_retry();
	test_still_member();
	test_replay_serve();
	test_peer_replay();
	test_peer_saturated();
	test_label_publish();
	test_client_format();
	test_client_replay();
	test_client_union();
	printf("PASS group\n");
	return 0;
}
