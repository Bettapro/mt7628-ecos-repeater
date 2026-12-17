/* Host test for init/group.c: what a controller shares, how a member applies it (only the
 * settings named by the manifest, per-network items of the driver's lists, networks without
 * gaps), the sealed messages and when a member fetches the package.
 * Built by tools/test_wifi_ui.py with -DGROUP_HOST_TEST and crypto/aead.c, crypto/blake2s.c. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "group.c"

/* ---- a settings store by name ---- */
struct store { char name[64][32]; char val[64][260]; int n, writes; };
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
		assert(s->n < 64);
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
static int set_cb(const char *name, const char *val)
{
	assert(strncmp(name, "WLN_ApCli", 9) && strncmp(name, "SYS_GROUP_", 10) && strcmp(name, "SYS_NAME"));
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
	assert(group_apply(blob, n, get_cb, set_cb, r) == 0);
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
	printf("set ok\n");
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
	assert(!strstr(blob, "SYS_NET1_") && !strstr(blob, "VLAN") && !strstr(blob, "WG_"));
	assert(strstr(blob, "\nSYS_ADMPASS=controllerpw\n"));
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
	assert(group_apply("SYS_FWRULE1=x\n", 14, get_cb, set_cb, &r) == -1);
	assert(group_apply("#GROUP_SET=bogus\n", 17, get_cb, set_cb, &r) == -1);
	assert(group_apply("#GROUP_SET=\n", 12, get_cb, set_cb, &r) == -1);
	assert(group_apply("", 0, get_cb, set_cb, &r) == -1);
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
	unsigned char key[32], key2[32], gid[8], gid2[8], nonce[12], nonce_m[16], nonce_m2[16], hash[16];
	unsigned char pkt[GROUP_ANN_LEN], req[GROUP_REQ_LEN], back[16];
	static unsigned char reply[GROUP_REPLY_HDR + 4 + GROUP_BLOB_MAX + 16], copy[sizeof reply];
	struct group_announce a, b;
	const char *pkg = "#GROUP_SET=fw\nSYS_FWRULE1=x\n";
	unsigned long gen;
	char *blob, text[64];
	int n, len;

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
	strcpy(a.fw, "3.6.0");
	assert(group_announce_seal(key, gid, nonce, &a, pkt) == GROUP_ANN_LEN);
	assert(group_announce_open(key, gid, pkt, sizeof pkt, &b) == 0);
	assert(b.role == 1 && b.uplink == 2 && b.gen == 0x01020304 && b.uptime == 1234 && !memcmp(b.hash, a.hash, 16));
	assert(!memcmp(b.mac, a.mac, 6) && !strcmp(b.name, a.name) && !strcmp(b.fw, "3.6.0"));
	assert(group_announce_open(key2, gid, pkt, sizeof pkt, &b) == -1);	/* another passphrase */
	assert(group_announce_open(key, gid2, pkt, sizeof pkt, &b) == -1);	/* another group */
	assert(group_announce_open(key, gid, pkt, sizeof pkt - 1, &b) == -1);
	pkt[40] ^= 1;
	assert(group_announce_open(key, gid, pkt, sizeof pkt, &b) == -1);	/* tampered */
	/* transfer */
	memset(nonce_m, 3, sizeof nonce_m);
	group_request(gid, nonce_m, req);
	assert(group_request_check(gid, req, sizeof req, back) == 0 && !memcmp(back, nonce_m, 16));
	assert(group_request_check(gid2, req, sizeof req, back) == -1);
	n = group_reply_seal(key, gid, nonce, nonce_m, 42, pkg, (int)strlen(pkg), reply);
	assert(n == GROUP_REPLY_HDR + 4 + (int)strlen(pkg) + 16);
	assert(group_reply_len(gid, reply) == (int)strlen(pkg) + 4 && group_reply_len(gid2, reply) == -1);
	memcpy(copy, reply, n);
	assert(group_reply_open(key, gid, nonce_m, reply, n, &gen, &blob, &len) == 0);
	assert(gen == 42 && len == (int)strlen(pkg) && !memcmp(blob, pkg, len));
	/* the same answer to another request (replay) fails, as does a wrong key */
	memcpy(reply, copy, n);
	memset(nonce_m2, 4, sizeof nonce_m2);
	assert(group_reply_open(key, gid, nonce_m2, reply, n, &gen, &blob, &len) == -1);
	memcpy(reply, copy, n);
	assert(group_reply_open(key2, gid, nonce_m, reply, n, &gen, &blob, &len) == -1);
	memcpy(reply, copy, n);
	assert(group_reply_open(key, gid, nonce_m, reply, n - 1, &gen, &blob, &len) == -1);
	/* a reply header announcing more than a package can be is refused before reading it */
	memcpy(reply, copy, n);
	reply[24] = 0x7f;
	assert(group_reply_len(gid, reply) == -1);
	/* stored generation */
	memset(hash, 0x5a, 16);
	group_gen_format(17, hash, text, sizeof text);
	assert(!strcmp(text, "17:5a5a5a5a5a5a5a5a5a5a5a5a5a5a5a5a"));
	memset(back, 0, 16);
	assert(group_gen_parse(text, &gen, back) == 0 && gen == 17 && !memcmp(back, hash, 16));
	assert(group_gen_parse("", &gen, back) == -1 && gen == 0);
	assert(group_gen_parse("5:zz", &gen, back) == -1 && gen == 0);
	assert(group_gen_parse("5", &gen, back) == -1);
	printf("messages ok\n");
}

static void test_pull(void)
{
	unsigned char a[16], b[16];
	memset(a, 1, 16);
	memset(b, 2, 16);
	assert(group_should_pull(3, a, 2, a, 100, 0) == 1);		/* newer generation */
	assert(group_should_pull(3, a, 3, a, 100, 0) == 0);		/* in sync */
	assert(group_should_pull(3, a, 3, b, 100, 50) == 0);		/* changed here: not before the resync period */
	assert(group_should_pull(3, a, 3, b, 200, 100) == 1);
	assert(group_should_pull(9, a, 2, b, 100, 97) == 0);		/* never twice within 5 s */
	assert(group_should_pull(1, a, 5, b, 500, 0) == 1);		/* a new controller with a lower generation */
	printf("pull ok\n");
}

int main(void)
{
	test_set();
	test_build();
	test_apply();
	test_outside_manifest();
	test_networks_on_off();
	test_messages();
	test_pull();
	printf("PASS group\n");
	return 0;
}
