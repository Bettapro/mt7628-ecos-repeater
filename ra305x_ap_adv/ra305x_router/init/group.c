/* Group of nodes with shared settings (page: Group tab, group.js; API /group_state.html and
 * /group_apply.html; keys SYS_GROUP_ROLE, _KEY, _SET, _GEN, _MANAGED, _ACCEPT).
 *
 * One node is the controller, the others are members. The controller chooses what it
 * shares (categories and, for Wi-Fi, which networks: SYS_GROUP_SET); each member chooses
 * what it accepts (SYS_GROUP_ACCEPT, empty = everything but admin and maint) and copies the
 * settings both name,
 * nothing else. Every node of the group must be on the same LAN (network 1 bridged: access
 * points on cable, repeaters of the main router, or a mix).
 *
 *   announcement  UDP broadcast to the LAN, port GROUP_PORT, every GROUP_ANNOUNCE_S seconds:
 *                 "LVG3" | group id (8) | salt (16) | nonce (12) | sealed(type 1, role, uplink,
 *                 generation, hash of the package, MAC, uptime, name, firmware, accepted
 *                 categories and networks, flags, uplink signal and rate, Wi-Fi clients,
 *                 channel, CPU, free memory, MAC of a member with a command waiting);
 *                 the associated data are the magic, the id and the salt
 *   client list   UDP broadcast as above, "LVGC" | group id (8) | nonce (12) |
 *                 sealed(type 1, version 1, part, parts, MAC, boot id, sequence, challenge,
 *                 counts; echoed challenges; SSIDs; up to 16 client records), in 1 or 2
 *                 datagrams; the associated data are the first 24 bytes. A list is taken
 *                 only if it echoes a recent challenge of the receiver, so a recorded one
 *                 cannot be replayed; older firmware drops the datagrams
 *   transfer      the member connects to the controller's TCP port GROUP_PORT and sends
 *                 "LVG3" | group id | 2 | nonce_m (16) | MAC (6); the controller answers
 *                 "LVG3" | group id | nonce | length | sealed(generation | command | package),
 *                 with nonce_m as associated data: an old answer, and the command in it,
 *                 cannot be replayed
 *   package       "#GROUP_SET=<set>" (the manifest) then NAME=value for every shared
 *                 setting. The SYS_DEVn keys travel as SYS_DEVNn: 3.6.24 and older cannot
 *                 read their entries, ignore the name and keep their own list; their
 *                 SYS_DEV1..12 are still accepted. Per-network items of ';' lists are NAME#n (WLN_AuthMode#3);
 *                 NET_ON#n and NET_OFF#n say whether network n exists and is switched on.
 *
 * Sealing is ChaCha20-Poly1305 (crypto/aead.c) with a key derived from the group
 * passphrase and the group's salt (PBKDF2-HMAC-SHA256, GROUP_KDF_ITER iterations, see
 * group.h); the key and the salt are stored, not the passphrase. The controller makes the
 * salt (16 random bytes) when the passphrase is set or changed and announces it; a member
 * listens for GROUP_JOIN_S seconds after a passphrase is entered and derives a key for
 * each group it hears, until one id matches. The derivation runs in the group thread, not
 * in the web server's, and the passphrase waits in RAM only until the search is over.
 * A member writes only the settings of the manifest it accepts that differ, so the rest of
 * its configuration stays its own; settings the controller stops sharing keep their last
 * values and become local again. The controller's generation goes up when its package
 * changes (checked every GROUP_ANNOUNCE_S seconds); a member fetches the package when the
 * generation is higher than the one it applied, or, at most every GROUP_RESYNC_S seconds,
 * when the controller's package or the member's accepted part changed (a shared setting
 * changed on the member). Commands (Identify, Sync now, Restart) wait on the controller: its
 * announcement names the member, which fetches the package and finds the command inside.
 * The protocol changed in 3.6.15 ("LVG2" to "LVG3", salted and slow key derivation): every
 * node needs 3.6.15 or later, and an LVG2 announcement is only reported, never answered.
 *
 * Built for the host with -DGROUP_HOST_TEST (tools/group_test.c): only the functions
 * without sockets, threads and settings storage (and crypto/sha2.c in the link). */
#ifndef GROUP_HOST_TEST
#include <cyg/kernel/kapi.h>
#include <network.h>
#include <arpa/inet.h>
#include <sys/select.h>
#include <sys/ioctl.h>
#include <errno.h>
#include <cyg/infra/diag.h>
#include <cfg_def.h>
#include <cfg_id.h>
#include <cyg/io/eth/eth_drv.h>
#include <cyg/io/eth/netdev.h>
#include <wifi_clients.h>
#include <sys_status.h>
#include <version.h>
#include "crypto_ecos.h"
#include "sys.h"
/* sys/ioctl.h hides the prototype from _KERNEL builds */
int ioctl(int, unsigned long, ...);
#endif
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include "aead.h"
#include "blake2s.h"
#include "sha2.h"
#include <group.h>
#include <net_extra.h>
#include <wifi_acl.h>
#include <restart_reason.h>

#define GROUP_ANNOUNCE_S	10	/* announcement and package check period */
#define GROUP_PEER_AGE_S	35	/* a node not heard for this long is not responding */
#define GROUP_OFFLINE_S		(GROUP_PEER_AGE_S * 4)	/* and after this long it is offline */
#define GROUP_PEERS		8
#define GROUP_PATHS		3	/* addresses remembered for one device */
#define GROUP_JOIN_RES_S	300	/* "no group matches" and "no group heard" stay on the page this long */
#define GROUP_SERVE_GAP_S	2	/* controller: at least this long between two transfers to one address */
#define GROUP_STACK		10240	/* group_apply, the settings save and the socket calls */

static const unsigned char grp_magic[4] = { 'L', 'V', 'G', '3' };
static const unsigned char grp_magic_v2[4] = { 'L', 'V', 'G', '2' };
static const unsigned char grp_magic_cl[4] = { 'L', 'V', 'G', 'C' };

/* by bit; bit 5 (0x20) is unused since the DHCP reservations joined "clients" */
static const char *const grp_cat_names[] = { "wifi", "clients", "fw", "time", "admin", "", "maint" };
#define GRP_CATS	7

/* per-network items of ';' lists, and the value of a missing item */
/* live: the LIVE_* groups that apply a change at once, 0: at the next boot */
static const struct { const char *name, *pad; unsigned live; } grp_lists[] = {
	{ "WLN_AuthMode", "OPEN", 0 },
	{ "WLN_EncrypType", "NONE", 0 },
	{ "WLN_HideSSID", "0", LIVE_WIFI },
	{ "WLN_NoForwarding", "0", LIVE_WIFI | LIVE_NET },
};
#define GRP_LISTS	4

/* ---------------- what is shared ---------------- */

int group_set_parse(const char *s, struct group_set *g)
{
	char buf[96], *t, *save;

	g->cats = 0;
	g->nets = 0;
	if (!s || !*s) {
		g->cats = GROUP_C_WIFI | GROUP_C_CLIENTS | GROUP_C_FW | GROUP_C_TIME;
		g->nets = 1;
		return 0;
	}
	if (strlen(s) >= sizeof buf)
		return -1;
	if (!strcmp(s, "none"))
		return 0;
	strcpy(buf, s);
	for (t = strtok_r(buf, ";", &save); t; t = strtok_r(0, ";", &save)) {
		int i;
		if (!strncmp(t, "wifi", 4) && (!t[4] || t[4] == ':')) {
			g->cats |= GROUP_C_WIFI;
			if (!t[4]) {
				g->nets |= 1;
				continue;
			}
			t += 5;
			if (!*t)
				return -1;
			for (;;) {
				if (*t < '1' || *t > '0' + GROUP_NET_MAX || (t[1] && t[1] != ','))
					return -1;
				g->nets |= 1u << (*t - '1');
				if (!t[1])
					break;
				t += 2;
			}
			continue;
		}
		for (i = 1; i < GRP_CATS; i++)
			if (!strcmp(t, grp_cat_names[i]))
				break;
		if (i == GRP_CATS)
			return -1;
		g->cats |= 1u << i;
	}
	if (!g->cats)
		return -1;
	return 0;
}

void group_set_format(const struct group_set *g, char *out, int size)
{
	char buf[96];
	int i, n;

	buf[0] = 0;
	if (g->cats & GROUP_C_WIFI) {
		strcpy(buf, "wifi:");
		for (n = 1; n <= GROUP_NET_MAX; n++)
			if (g->nets & (1u << (n - 1)))
				sprintf(buf + strlen(buf), "%s%d", buf[5] ? "," : "", n);
		if (!buf[5])
			strcat(buf, "1");
	}
	for (i = 1; i < GRP_CATS; i++)
		if ((g->cats & (1u << i)) && grp_cat_names[i][0])
			sprintf(buf + strlen(buf), "%s%s", buf[0] ? ";" : "", grp_cat_names[i]);
	snprintf(out, size, "%s", buf[0] ? buf : "none");
}

int group_accept_parse(const char *s, struct group_set *g)
{
	if (!s || !*s) {
		g->cats = GROUP_C_DEFAULT_ACCEPT;
		g->nets = (1u << GROUP_NET_MAX) - 1;
		return 0;
	}
	return group_set_parse(s, g);
}

int group_restart_when(const char *s)
{
	if (s && !strcmp(s, "1"))
		return GROUP_RESTART_SCHEDULED;
	if (s && !strcmp(s, "2"))
		return GROUP_RESTART_MANUAL;
	return GROUP_RESTART_NOW;
}

void group_set_and(const struct group_set *a, const struct group_set *b, struct group_set *out)
{
	struct group_set r;

	r.cats = a->cats & b->cats;
	r.nets = r.cats & GROUP_C_WIFI ? a->nets & b->nets : 0;
	if (!r.nets)
		r.cats &= ~GROUP_C_WIFI;
	*out = r;
}

/* every shared setting name of a set (with the NAME#n items); cb returns nonzero to stop */
typedef int (*grp_key_cb)(void *ctx, const char *name, unsigned cat);

/* the settings of a category without networks; NULL-terminated */
static const char *const grp_clients[] = { "SYS_DEV1", "SYS_DEV2", "SYS_DEV3", "SYS_DEV4",
	"SYS_DEV5", "SYS_DEV6", "SYS_DEV7", "SYS_DEV8", "SYS_DEV9", "SYS_DEV10", "SYS_DEV11", "SYS_DEV12",
	"SYS_DEV13", "SYS_DEV14", "SYS_DEV15", "SYS_DEV16",
	"SYS_WIFI_ALLOWNET", "SYS_RSSI_MIN", "SYS_RSSI_NET", "SYS_RATE_DOWN", "SYS_RATE_UP", NULL };
/* the SYS_DEV names are DEV_KEYS (wifi_acl.h) and the other 5 entries and the NULL follow them */
typedef char grp_clients_keys[(sizeof(grp_clients) / sizeof(grp_clients[0]) == DEV_KEYS + 6) ? 1 : -1];
/* the devices list in a package, every key full ("SYS_DEVNnn=" + 255 + newline), stays within a third of
 * GROUP_BLOB_MAX: the rest of the package (Wi-Fi, firewall, ...) keeps its room */
typedef char grp_devices_margin[(DEV_KEYS * (11 + ACL_KEY_LEN + 1) <= GROUP_BLOB_MAX / 3) ? 1 : -1];
/* name of the SYS_DEVn keys in a package: a member that cannot read the entries of this
 * format must not overwrite its list with them (it would end up empty, blocks included) */
#define GRP_DEV_WIRE	"SYS_DEVN"
/* SYS_DEV keys of a package that uses the key names themselves (3.6.24 and older) */
#define GRP_DEV_OLD_KEYS	12
/* LED and button pins: every node of a group is the same board */
static const char *const grp_time[] = { "SYS_TZ_OFFSET", "SYS_LED", "SYS_LED1", "SYS_LED2", "SYS_LED3",
	"SYS_LED4", "SYS_LED5", "SYS_BTN_RST", "SYS_BTN1", "SYS_BTN2", NULL };
static const char *const grp_admin[] = { "SYS_USERS", "SYS_ADMPASS", NULL };
/* a member restarts some minutes after SYS_REBOOT_AT (group_reboot_offset) */
static const char *const grp_maint[] = { "SYS_LOG_SERVER", "SYS_UPLINK_WD", "SYS_TELNET_OFF", "SYS_REBOOT_AT", NULL };

static int grp_list_keys(const char *const *list, unsigned cat, grp_key_cb cb, void *ctx)
{
	for (; *list; list++)
		if (cb(ctx, *list, cat))
			return 1;
	return 0;
}

static int grp_keys(const struct group_set *g, grp_key_cb cb, void *ctx)
{
	/* VLAN applies only with a cable uplink and the network bridged: ignored elsewhere */
	static const char *const net_keys[] = { "IP", "REACH", "INTERNET", "VIA", "SCHED", "VLAN", "DNS" };
	char name[32];
	int n, i;

	if (g->cats & GROUP_C_WIFI)
		for (n = 1; n <= GROUP_NET_MAX; n++) {
			if (!(g->nets & (1u << (n - 1))))
				continue;
			sprintf(name, "WLN_SSID%d", n);
			if (cb(ctx, name, GROUP_C_WIFI)) return 1;
			sprintf(name, "WLN_WPAPSK%d", n);
			if (cb(ctx, name, GROUP_C_WIFI)) return 1;
			for (i = 0; i < GRP_LISTS; i++) {
				sprintf(name, "%s#%d", grp_lists[i].name, n);
				if (cb(ctx, name, GROUP_C_WIFI)) return 1;
			}
			sprintf(name, "NET_ON#%d", n);
			if (cb(ctx, name, GROUP_C_WIFI)) return 1;
			sprintf(name, "NET_OFF#%d", n);
			if (cb(ctx, name, GROUP_C_WIFI)) return 1;
			/* network 1's own address settings follow the device's mode: never shared */
			if (n >= 2)
				for (i = 0; i < (int)(sizeof net_keys / sizeof net_keys[0]); i++) {
					sprintf(name, "SYS_NET%d_%s", n, net_keys[i]);
					if (cb(ctx, name, GROUP_C_WIFI)) return 1;
				}
		}
	if ((g->cats & GROUP_C_CLIENTS) && grp_list_keys(grp_clients, GROUP_C_CLIENTS, cb, ctx))
		return 1;
	if (g->cats & GROUP_C_FW)
		for (i = 1; i <= 24; i++) {
			sprintf(name, "SYS_FWRULE%d", i);
			if (cb(ctx, name, GROUP_C_FW)) return 1;
		}
	if ((g->cats & GROUP_C_TIME) && grp_list_keys(grp_time, GROUP_C_TIME, cb, ctx))
		return 1;
	if ((g->cats & GROUP_C_ADMIN) && grp_list_keys(grp_admin, GROUP_C_ADMIN, cb, ctx))
		return 1;
	if ((g->cats & GROUP_C_MAINT) && grp_list_keys(grp_maint, GROUP_C_MAINT, cb, ctx))
		return 1;
	return 0;
}

#ifdef GROUP_HOST_TEST
struct grp_find { const char *name; unsigned cat; };

static int grp_find_cb(void *ctx, const char *name, unsigned cat)
{
	struct grp_find *f = ctx;
	if (strcmp(f->name, name))
		return 0;
	f->cat = cat;
	return 1;
}

/* category of a name the set shares, 0 if it does not share it: by enumeration (kept for
 * the host test, which checks grp_key_cat against it) */
static unsigned grp_key_cat_enum(const struct group_set *g, const char *name)
{
	struct grp_find f;
	f.name = name;
	f.cat = 0;
	grp_keys(g, grp_find_cb, &f);
	return f.cat;
}
#endif

/* s is a number lo..hi written as grp_keys writes it (no leading zero) followed by end */
static int grp_num_is(const char *s, int lo, int hi, const char *end)
{
	int v = 0, d = 0;
	if (*s == '0')
		return 0;
	while (*s >= '0' && *s <= '9' && d < 3) {
		v = v * 10 + *s++ - '0';
		d++;
	}
	return d && v >= lo && v <= hi && !strcmp(s, end) ? v : 0;
}

static int grp_in_list(const char *const *list, const char *name)
{
	for (; *list; list++)
		if (!strcmp(*list, name))
			return 1;
	return 0;
}

/* category of a name the set shares, 0 if it does not share it: the name is classified
 * directly, with the same names grp_keys enumerates (a few strcmp per line of a package
 * instead of about 150 sprintf) */
static unsigned grp_key_cat(const struct group_set *g, const char *name)
{
	static const char *const net_keys[] = { "IP", "REACH", "INTERNET", "VIA", "SCHED", "VLAN", "DNS" };
	const char *hash = strchr(name, '#');
	unsigned cat = 0;
	int n = 0, i;

	if (hash) {
		int pl = (int)(hash - name);
		for (i = 0; i < GRP_LISTS; i++)
			if ((int)strlen(grp_lists[i].name) == pl && !strncmp(name, grp_lists[i].name, pl))
				break;
		if (i < GRP_LISTS || (pl == 6 && !strncmp(name, "NET_ON", 6)) || (pl == 7 && !strncmp(name, "NET_OFF", 7)))
			n = grp_num_is(hash + 1, 1, GROUP_NET_MAX, "");
	} else if (!strncmp(name, "WLN_SSID", 8))
		n = grp_num_is(name + 8, 1, GROUP_NET_MAX, "");
	else if (!strncmp(name, "WLN_WPAPSK", 10))
		n = grp_num_is(name + 10, 1, GROUP_NET_MAX, "");
	else if (!strncmp(name, "SYS_NET", 7) && name[7] >= '2' && name[7] <= '0' + GROUP_NET_MAX && name[8] == '_') {
		for (i = 0; i < (int)(sizeof net_keys / sizeof net_keys[0]); i++)
			if (!strcmp(name + 9, net_keys[i]))
				n = name[7] - '0';
	}
	if (n)
		cat = GROUP_C_WIFI;
	else if (grp_in_list(grp_clients, name))
		cat = GROUP_C_CLIENTS;
	else if (!strncmp(name, "SYS_FWRULE", 10) && grp_num_is(name + 10, 1, 24, ""))
		cat = GROUP_C_FW;
	else if (grp_in_list(grp_time, name))
		cat = GROUP_C_TIME;
	else if (grp_in_list(grp_admin, name))
		cat = GROUP_C_ADMIN;
	else if (grp_in_list(grp_maint, name))
		cat = GROUP_C_MAINT;
	if (!(g->cats & cat))
		return 0;
	if (cat == GROUP_C_WIFI && !(g->nets & (1u << (n - 1))))
		return 0;
	return cat;
}

/* item idx (0-based) of a ';' list; pad when missing or empty */
static void grp_item(char *out, int size, const char *list, int idx, const char *pad)
{
	const char *p = list, *e;
	int len;

	while (idx-- > 0 && p) {
		p = strchr(p, ';');
		if (p) p++;
	}
	if (!p) {
		snprintf(out, size, "%s", pad);
		return;
	}
	e = strchr(p, ';');
	len = e ? (int)(e - p) : (int)strlen(p);
	if (!len) {
		snprintf(out, size, "%s", pad);
		return;
	}
	if (len >= size)
		len = size - 1;
	memcpy(out, p, len);
	out[len] = 0;
}

/* the list with item idx replaced, padded to GROUP_NET_MAX items; -1 if it does not fit */
static int grp_item_set(char *list, int size, int idx, const char *val, const char *pad)
{
	char out[256], item[64];
	int i;

	out[0] = 0;
	for (i = 0; i < GROUP_NET_MAX; i++) {
		if (i == idx) {
			item[0] = 0;
			snprintf(item, sizeof item, "%s", val);
		} else
			grp_item(item, sizeof item, list, i, pad);
		if (strlen(out) + strlen(item) + 2 > sizeof out)
			return -1;
		if (i) strcat(out, ";");
		strcat(out, item);
	}
	if ((int)strlen(out) >= size)
		return -1;
	strcpy(list, out);
	return 0;
}

static int grp_list_index(const char *base)
{
	int i;
	for (i = 0; i < GRP_LISTS; i++)
		if (!strcmp(base, grp_lists[i].name))
			return i;
	return -1;
}

/* is network n in a "1,3" list */
static int grp_in_numlist(const char *s, int n)
{
	const char *p;
	for (p = s; *p; p++)
		if (*p == '0' + n && (p == s || p[-1] == ',') && (!p[1] || p[1] == ','))
			return 1;
	return 0;
}

/* value of a shared name, with the NAME#n items read from their lists */
static void grp_value(group_get_fn get, const char *name, char *val, int size)
{
	char base[32], list[256];
	const char *hash = strchr(name, '#');
	int n, li;

	val[0] = 0;
	if (!hash) {
		if (get(name, val, size) < 0)
			val[0] = 0;
		return;
	}
	n = hash[1] - '0';
	/* the name before '#', copied by hand: no format with a precision */
	if ((int)(hash - name) >= (int)sizeof base)
		return;
	memcpy(base, name, hash - name);
	base[hash - name] = 0;
	list[0] = 0;
	if (!strcmp(base, "NET_ON")) {
		if (get("WLN_BssidNum", list, sizeof list) < 0) list[0] = 0;
		snprintf(val, size, "%d", n <= (list[0] ? atoi(list) : 1));
		return;
	}
	if (!strcmp(base, "NET_OFF")) {
		if (get("SYS_NET_OFF", list, sizeof list) < 0) list[0] = 0;
		snprintf(val, size, "%d", grp_in_numlist(list, n));
		return;
	}
	li = grp_list_index(base);
	if (li < 0)
		return;
	if (get(base, list, sizeof list) < 0) list[0] = 0;
	grp_item(val, size, list, n - 1, grp_lists[li].pad);
}

struct grp_build { group_get_fn get; char *out; int size, len, full; };

static int grp_build_cb(void *ctx, const char *name, unsigned cat)
{
	struct grp_build *b = ctx;
	char val[260];
	int k;
	(void)cat;
	grp_value(b->get, name, val, sizeof val);
	/* values hold no line breaks: a stored one would end the line early */
	for (k = 0; val[k]; k++)
		if (val[k] == '\n' || val[k] == '\r')
			val[k] = ' ';
	if (!strncmp(name, "SYS_DEV", 7))
		k = snprintf(b->out + b->len, b->size - b->len, GRP_DEV_WIRE "%s=%s\n", name + 7, val);
	else
		k = snprintf(b->out + b->len, b->size - b->len, "%s=%s\n", name, val);
	/* the C library returns the length the text needs, this firmware's snprintf the number of
	 * characters written (at most size - 1): k >= room - 1 is a full buffer in both */
	if (k < 0 || k >= b->size - b->len - 1) {
		b->full = 1;
		return 1;
	}
	b->len += k;
	return 0;
}

int group_build(const struct group_set *g, group_get_fn get, char *out, int size)
{
	struct grp_build b;
	char set[96];
	int k;

	group_set_format(g, set, sizeof set);
	k = snprintf(out, size, "#GROUP_SET=%s\n", set);
	if (k < 0 || k >= size - 1)	/* as in grp_build_cb */
		return -1;
	b.get = get;
	b.out = out;
	b.size = size;
	b.len = k;
	b.full = 0;
	if (g->cats)
		grp_keys(g, grp_build_cb, &b);
	return b.full ? -1 : b.len;
}

/* ---------------- a member applies a package ---------------- */

/* the member's Wi-Fi uplink repeats shared network n (same name and password before the package): it
 * follows that network's new name, password and security */
/* the LIVE_* group of a shared SYS_NETn_ key that needs no restart, 0: at the next boot */
static unsigned grp_live_key(const char *name)
{
	if (strncmp(name, "SYS_NET", 7) || name[8] != '_')
		return 0;
	name += 9;
	if (!strcmp(name, "SCHED"))
		return LIVE_SCHED;
	return !strcmp(name, "INTERNET") || !strcmp(name, "REACH") ? LIVE_NET : 0;
}

static int grp_uplink_follow(int n, char lists[GRP_LISTS][256], group_get_fn get, group_set_fn set)
{
	char name[32], val[260], cur[260];
	static const char *const ap[] = { "WLN_ApCliSsid", "WLN_ApCliWPAPSK", "WLN_ApCliAuthMode", "WLN_ApCliEncrypType" };
	int i, pass, changed = 0;

	/* pass 0: does the name or the password differ; pass 1: write them, and the security */
	for (pass = 0; pass < 2; pass++) {
		for (i = 0; i < (pass ? 4 : 2); i++) {
			if (i < 2) {
				sprintf(name, i ? "WLN_WPAPSK%d" : "WLN_SSID%d", n);
				if (get(name, val, sizeof val) < 0) val[0] = 0;
			} else
				grp_item(val, sizeof val, lists[i - 2], n - 1, grp_lists[i - 2].pad);
			if (get(ap[i], cur, sizeof cur) < 0) cur[0] = 0;
			if (!strcmp(cur, val))
				continue;
			if (!pass)
				changed = 1;
			else if (set(ap[i], val) < 0)
				return -1;
		}
		if (!changed)
			return 0;
	}
	return 1;
}

int group_apply(const char *blob, int len, const struct group_set *accept, group_get_fn get, group_set_fn set,
		struct group_apply_result *r)
{
	char line[300], cur[260], lists[GRP_LISTS][256], orig[GRP_LISTS][256];
	unsigned on_mask = 0, on_val = 0, off_mask = 0, off_val = 0;
	const char *p = blob, *end = blob + len;
	int first = 1, i, follow = 0;
	/* networks with a new name, password or security; any other Wi-Fi change sets nowait */
	unsigned renamed = 0;
	int nowait = 0, old_count;
	char old_off[32];
	/* the devices list came under the key names: a controller with GRP_DEV_OLD_KEYS keys */
	int dev_old = 0, dev_new = 0;

	memset(r, 0, sizeof *r);
	if (get("WLN_BssidNum", cur, sizeof cur) < 0) cur[0] = 0;
	old_count = cur[0] ? atoi(cur) : 1;
	if (get("SYS_NET_OFF", old_off, sizeof old_off) < 0) old_off[0] = 0;
	for (i = 0; i < GRP_LISTS; i++) {
		if (get(grp_lists[i].name, orig[i], sizeof orig[i]) < 0)
			orig[i][0] = 0;
		strcpy(lists[i], orig[i]);
	}
	while (p < end) {
		const char *e = p;
		char *val, *hash;
		unsigned cat;
		int l;

		while (e < end && *e != '\n') e++;
		l = (int)(e - p);
		if (l >= (int)sizeof line)
			return -1;
		memcpy(line, p, l);
		line[l] = 0;
		p = e < end ? e + 1 : e;
		if (l && line[l - 1] == '\r')
			line[--l] = 0;
		if (first) {
			first = 0;
			if (strncmp(line, "#GROUP_SET=", 11) || group_set_parse(line + 11, &r->got))
				return -1;
			if (!line[11])	/* the manifest always says what it shares */
				return -1;
			if (accept)
				group_set_and(&r->got, accept, &r->used);
			else
				r->used = r->got;
			if (r->used.cats & GROUP_C_WIFI) {
				/* which accepted network the Wi-Fi uplink repeats, before anything changes */
				char ap[64], en[8], appsk[260];
				int n;
				if (get("WLN_ApCliEnable", en, sizeof en) < 0) en[0] = 0;
				if (get("WLN_ApCliSsid", ap, sizeof ap) < 0) ap[0] = 0;
				if (get("WLN_ApCliWPAPSK", appsk, sizeof appsk) < 0) appsk[0] = 0;
				for (n = 1; atoi(en) && ap[0] && n <= GROUP_NET_MAX && !follow; n++) {
					char name[16];
					if (!(r->used.nets & (1u << (n - 1))))
						continue;
					sprintf(name, "WLN_SSID%d", n);
					if (get(name, cur, sizeof cur) < 0) cur[0] = 0;
					if (strcmp(cur, ap))
						continue;
					/* the main router may use the same name with its own password. An
					 * open network and an open uplink have none, whatever key is stored */
					{
						char modes[256], mode[32], upmode[32];
						if (get("WLN_AuthMode", modes, sizeof modes) < 0) modes[0] = 0;
						grp_item(mode, sizeof mode, modes, n - 1, "OPEN");
						if (get("WLN_ApCliAuthMode", upmode, sizeof upmode) < 0) upmode[0] = 0;
						sprintf(name, "WLN_WPAPSK%d", n);
						if (get(name, cur, sizeof cur) < 0) cur[0] = 0;
						if (strcmp(cur, appsk) && (strcmp(mode, "OPEN") || strcmp(upmode, "OPEN")))
							continue;
					}
						follow = n;
				}
			}
			continue;
		}
		if (!l)
			continue;
		val = strchr(line, '=');
		if (!val) {
			r->ignored++;
			continue;
		}
		*val++ = 0;
		if (!strncmp(line, GRP_DEV_WIRE, 8) && grp_num_is(line + 8, 1, DEV_KEYS, "")) {
			memmove(line + 7, line + 8, strlen(line + 8) + 1);
			dev_new = 1;
		} else if (!strncmp(line, "SYS_DEV", 7) && grp_num_is(line + 7, 1, DEV_KEYS, ""))
			dev_old = 1;
		cat = grp_key_cat(&r->used, line);
		if (!cat) {
			if (grp_key_cat(&r->got, line))
				r->skipped++;	/* shared, not accepted here */
			else
				r->ignored++;
			continue;
		}
		hash = strchr(line, '#');
		if (hash) {
			int n = hash[1] - '0', li;
			unsigned bit = 1u << (n - 1);
			*hash = 0;
			if (!strcmp(line, "NET_ON")) {
				on_mask |= bit;
				if (!strcmp(val, "1")) on_val |= bit;
				continue;
			}
			if (!strcmp(line, "NET_OFF")) {
				off_mask |= bit;
				if (!strcmp(val, "1")) off_val |= bit;
				continue;
			}
			li = grp_list_index(line);
			if (li < 0)
				continue;
			grp_item(cur, sizeof cur, lists[li], n - 1, grp_lists[li].pad);
			if (!strcmp(cur, val))
				continue;
			if (grp_item_set(lists[li], sizeof lists[li], n - 1, val, grp_lists[li].pad))
				return -1;
			if (!grp_lists[li].live)
				renamed |= bit;
			continue;
		}
		if (get(line, cur, sizeof cur) < 0)
			cur[0] = 0;
		if (!strcmp(cur, val))
			continue;
		if (set(line, val) < 0)
			return -1;
		if (cat == GROUP_C_WIFI && grp_live_key(line)) {
			r->changed |= grp_live_key(line) << GROUP_C_LIVE_SHIFT;
			continue;
		}
		r->changed |= cat;
		if (cat != GROUP_C_WIFI)
			continue;
		if (!strncmp(line, "WLN_SSID", 8))
			renamed |= 1u << (atoi(line + 8) - 1);
		else if (!strncmp(line, "WLN_WPAPSK", 10))
			renamed |= 1u << (atoi(line + 10) - 1);
		else
			nowait = 1;
	}
	if (first)
		return -1;
	/* an old controller's list replaces the whole one: entries left in the keys it does not
	 * have could allow a device it blocks */
	if (dev_old && !dev_new && (r->used.cats & GROUP_C_CLIENTS))
		for (i = GRP_DEV_OLD_KEYS + 1; i <= DEV_KEYS; i++) {
			char name[16];
			sprintf(name, "SYS_DEV%d", i);
			if (get(name, cur, sizeof cur) < 0 || !cur[0])
				continue;
			if (set(name, "") < 0)
				return -1;
			r->changed |= GROUP_C_CLIENTS;
		}
	for (i = 0; i < GRP_LISTS; i++)
		if (strcmp(lists[i], orig[i])) {
			if (set(grp_lists[i].name, lists[i]) < 0)
				return -1;
			r->changed |= grp_lists[i].live ? grp_lists[i].live << GROUP_C_LIVE_SHIFT : GROUP_C_WIFI;
		}
	if (off_mask) {
		char o[32], n_[32];
		unsigned bits = 0;
		int n;
		if (get("SYS_NET_OFF", o, sizeof o) < 0) o[0] = 0;
		for (n = 1; n <= GROUP_NET_MAX; n++)
			if (grp_in_numlist(o, n)) bits |= 1u << (n - 1);
		bits = (bits & ~off_mask) | off_val;
		n_[0] = 0;
		for (n = 1; n <= GROUP_NET_MAX; n++)
			if (bits & (1u << (n - 1)))
				sprintf(n_ + strlen(n_), "%s%d", n_[0] ? "," : "", n);
		if (strcmp(o, n_)) {
			if (set("SYS_NET_OFF", n_) < 0)
				return -1;
			r->changed |= GROUP_C_NETOFF;
		}
	}
	if (on_mask) {
		/* networks exist from 1 up to WLN_BssidNum, without gaps: shared networks follow the
		 * controller where that keeps them contiguous; the member's own networks never go off */
		char c[16];
		unsigned want = 0, have;
		int count, k, n;
		if (get("WLN_BssidNum", c, sizeof c) < 0) c[0] = 0;
		count = c[0] ? atoi(c) : 1;
		if (count < 1) count = 1;
		if (count > GROUP_NET_MAX) count = GROUP_NET_MAX;
		for (n = 1; n <= GROUP_NET_MAX; n++) {
			unsigned bit = 1u << (n - 1);
			if (on_mask & bit ? (on_val & bit) != 0 : n <= count)
				want |= bit;
		}
		k = count;
		while (k > 1 && !(want & (1u << (k - 1)))) k--;
		while (k < GROUP_NET_MAX && (want & (1u << k))) k++;
		have = (1u << k) - 1;
		r->gap = ((want & ~have) | (~want & have)) & on_mask;
		if (k != count) {
			sprintf(c, "%d", k);
			if (set("WLN_BssidNum", c) < 0)
				return -1;
			r->changed |= GROUP_C_WIFI;
			nowait = 1;
		}
	}
	if (follow && (r->changed & GROUP_C_WIFI)) {
		int k = grp_uplink_follow(follow, lists, get, set);
		if (k < 0)
			return -1;
		if (k)
			r->changed |= GROUP_C_UPLINK;
	}
	if (r->changed & GROUP_C_WIFI) {
		/* until the restart the old name and password stay: only harmless on a network
		 * that is on before and after and has no schedule to bring it up later */
		char now_off[32], c[16], name[24], sched[16];
		int count, n;

		/* with a change for the next boot, the others wait for the same restart */
		if (r->changed & GROUP_C_LIVE) {
			r->changed &= ~GROUP_C_LIVE;
			nowait = 1;
		}
		if (get("WLN_BssidNum", c, sizeof c) < 0) c[0] = 0;
		count = c[0] ? atoi(c) : 1;
		if (get("SYS_NET_OFF", now_off, sizeof now_off) < 0) now_off[0] = 0;
		for (n = 1; n <= GROUP_NET_MAX; n++) {
			if (!(renamed & (1u << (n - 1))))
				continue;
			sprintf(name, "SYS_NET%d_SCHED", n);
			sched[0] = 0;
			if (n >= 2 && get(name, sched, sizeof sched) < 0) sched[0] = 0;
			if (n > old_count || n > count || grp_in_numlist(old_off, n) || grp_in_numlist(now_off, n) || sched[0])
				nowait = 1;
		}
		if (nowait || (r->changed & GROUP_C_NETOFF))
			r->changed |= GROUP_C_NOWAIT;
	}
	return 0;
}

/* ---------------- keys and messages ---------------- */

void group_key_derive_n(const char *pass, const unsigned char salt[GROUP_SALT_LEN], unsigned iterations,
			unsigned char key[32])
{
	static const char label[] = "lvwr-group-v3";
	unsigned char s[sizeof label - 1 + GROUP_SALT_LEN];

	memcpy(s, label, sizeof label - 1);
	memcpy(s + sizeof label - 1, salt, GROUP_SALT_LEN);
	if (pbkdf2_hmac_sha256((const uint8_t *)pass, strlen(pass), s, sizeof s, iterations, key, 32))
		memset(key, 0, 32);
}

void group_key_derive(const char *pass, const unsigned char salt[GROUP_SALT_LEN], unsigned char key[32])
{
	group_key_derive_n(pass, salt, GROUP_KDF_ITER, key);
}

/* HMAC of the key, not a hash of it: checking a guessed passphrase against an id costs the
 * whole derivation */
void group_gid(const unsigned char key[32], unsigned char gid[8])
{
	static const char label[] = "lvwr-group-v3 gid";
	unsigned char h[32];

	hmac_sha256(h, key, 32, (const uint8_t *)label, sizeof label - 1, (const uint8_t *)label, 0);
	memcpy(gid, h, 8);
	wipe(h, sizeof h);
}

int group_pass_ok(const char *pass)
{
	size_t i, n;

	if (!pass)
		return 0;
	n = strlen(pass);
	if (n < GROUP_PASS_MIN || n > GROUP_PASS_MAX)
		return 0;
	for (i = 0; i < n; i++)
		if ((unsigned char)pass[i] < 32 || (unsigned char)pass[i] > 126)
			return 0;
	return 1;
}

int group_join_offer(struct group_join *t, int *n, const unsigned char salt[GROUP_SALT_LEN], const unsigned char gid[8])
{
	int i;

	for (i = 0; i < *n; i++)
		if (!memcmp(t[i].salt, salt, GROUP_SALT_LEN) && !memcmp(t[i].gid, gid, 8)) {
			if (t[i].heard < 255)
				t[i].heard++;
			return GROUP_JOIN_KNOWN;
		}
	if (*n >= GROUP_JOIN_MAX) {
		/* full: the oldest pair already tried goes (the table keeps the order of arrival) */
		for (i = 0; i < *n && !t[i].done; i++)
			;
		if (i == *n)
			return GROUP_JOIN_FULL;
		memmove(&t[i], &t[i + 1], (size_t)(*n - i - 1) * sizeof t[0]);
		(*n)--;
	}
	memcpy(t[*n].salt, salt, GROUP_SALT_LEN);
	memcpy(t[*n].gid, gid, 8);
	t[*n].done = 0;
	t[*n].heard = 1;
	(*n)++;
	return GROUP_JOIN_NEW;
}

int group_join_next(const struct group_join *t, int n)
{
	int i, best = -1;

	for (i = 0; i < n; i++)
		if (!t[i].done && (best < 0 || t[i].heard > t[best].heard))
			best = i;
	return best;
}

void group_hash(const char *blob, int len, unsigned char hash[16])
{
	unsigned char h[32];
	blake2s_ctx x;

	blake2s_init(&x);
	blake2s_update(&x, (const unsigned char *)blob, len);
	blake2s_final(&x, h);
	memcpy(hash, h, 16);
}

static int grp_hexval(int c)
{
	if (c >= '0' && c <= '9') return c - '0';
	if (c >= 'a' && c <= 'f') return c - 'a' + 10;
	if (c >= 'A' && c <= 'F') return c - 'A' + 10;
	return -1;
}

static int grp_unhex(unsigned char *out, int n, const char *s)
{
	int i;
	for (i = 0; i < n; i++) {
		int h = grp_hexval(s[2 * i]), l = h < 0 ? -1 : grp_hexval(s[2 * i + 1]);
		if (h < 0 || l < 0)
			return -1;
		out[i] = (unsigned char)(h << 4 | l);
	}
	return s[2 * n] ? -1 : 0;
}

static void grp_hex(char *out, const unsigned char *in, int n)
{
	static const char d[] = "0123456789abcdef";
	int i;
	for (i = 0; i < n; i++) {
		out[2 * i] = d[in[i] >> 4];
		out[2 * i + 1] = d[in[i] & 15];
	}
	out[2 * n] = 0;
}

int group_gen_parse(const char *s, unsigned long *gen, unsigned char hash[16], unsigned char ref[16])
{
	char *end, h[33];
	*gen = 0;
	memset(hash, 0, 16);
	if (ref)
		memset(ref, 0, 16);
	if (!s || !*s)
		return -1;
	*gen = strtoul(s, &end, 10);
	if (end == s || *end != ':' || strlen(end + 1) < 32)
		goto bad;
	memcpy(h, end + 1, 32);
	h[32] = 0;
	end += 33;
	if (grp_unhex(hash, 16, h) || (*end && (*end != ':' || grp_unhex(ref ? ref : (unsigned char *)h, 16, end + 1))))
		goto bad;
	return 0;
bad:
	*gen = 0;
	memset(hash, 0, 16);
	if (ref)
		memset(ref, 0, 16);
	return -1;
}

void group_gen_format(unsigned long gen, const unsigned char hash[16], const unsigned char *ref, char *out, int size)
{
	char h[33], r[33];
	grp_hex(h, hash, 16);
	if (!ref) {
		snprintf(out, size, "%lu:%s", gen, h);
		return;
	}
	grp_hex(r, ref, 16);
	snprintf(out, size, "%lu:%s:%s", gen, h, r);
}

static void put32(unsigned char *p, unsigned long v)
{
	p[0] = (unsigned char)(v >> 24); p[1] = (unsigned char)(v >> 16);
	p[2] = (unsigned char)(v >> 8); p[3] = (unsigned char)v;
}

static unsigned long get32(const unsigned char *p)
{
	return (unsigned long)p[0] << 24 | (unsigned long)p[1] << 16 | (unsigned long)p[2] << 8 | p[3];
}

static void put16(unsigned char *p, unsigned v)
{
	p[0] = (unsigned char)(v >> 8);
	p[1] = (unsigned char)v;
}

static unsigned get16(const unsigned char *p)
{
	return (unsigned)p[0] << 8 | p[1];
}

int group_announce_seal(const unsigned char key[32], const unsigned char gid[8], const unsigned char salt[GROUP_SALT_LEN],
			const unsigned char nonce[12], const struct group_announce *a, unsigned char *out)
{
	unsigned char *pl = out + GROUP_ANN_HDR;

	memcpy(out, grp_magic, 4);
	memcpy(out + 4, gid, 8);
	memcpy(out + 12, salt, GROUP_SALT_LEN);
	memcpy(out + 28, nonce, 12);
	memset(pl, 0, GROUP_ANN_PLAIN);
	pl[0] = 1;
	pl[1] = a->role;
	pl[2] = a->uplink;
	put32(pl + 3, a->gen);
	memcpy(pl + 7, a->hash, 16);
	memcpy(pl + 23, a->mac, 6);
	put32(pl + 29, a->uptime);
	strncpy((char *)pl + 33, a->name, 32);
	strncpy((char *)pl + 65, a->fw, 12);
	pl[77] = a->accept_cats;
	pl[78] = a->accept_nets;
	pl[79] = a->flags;
	pl[80] = (unsigned char)a->rssi;
	put16(pl + 81, a->rate);
	pl[83] = a->clients;
	pl[84] = a->channel;
	pl[85] = a->cpu;
	put16(pl + 86, a->mem_kb);
	memcpy(pl + 88, a->cmd_mac, 6);
	aead_seal(pl, key, nonce, out, 28, pl, GROUP_ANN_PLAIN);
	return GROUP_ANN_LEN;
}

int group_announce_head(const unsigned char *in, int n, unsigned char gid[8], unsigned char salt[GROUP_SALT_LEN])
{
	if (n != GROUP_ANN_LEN || memcmp(in, grp_magic, 4))
		return -1;
	memcpy(gid, in + 4, 8);
	memcpy(salt, in + 12, GROUP_SALT_LEN);
	return 0;
}

int group_is_v2_announce(const unsigned char *in, int n)
{
	return n == GROUP_ANN_V2_LEN && !memcmp(in, grp_magic_v2, 4);
}

int group_announce_open(const unsigned char key[32], const unsigned char gid[8], const unsigned char salt[GROUP_SALT_LEN],
			const unsigned char *in, int n, struct group_announce *a)
{
	unsigned char pl[GROUP_ANN_PLAIN];

	if (n != GROUP_ANN_LEN || memcmp(in, grp_magic, 4) || memcmp(in + 4, gid, 8) || memcmp(in + 12, salt, GROUP_SALT_LEN))
		return -1;
	if (aead_open(pl, key, in + 28, in, 28, in + GROUP_ANN_HDR, GROUP_ANN_PLAIN + 16))
		return -1;
	if (pl[0] != 1)
		return -1;
	memset(a, 0, sizeof *a);
	a->role = pl[1];
	a->uplink = pl[2];
	a->gen = get32(pl + 3);
	memcpy(a->hash, pl + 7, 16);
	memcpy(a->mac, pl + 23, 6);
	a->uptime = get32(pl + 29);
	memcpy(a->name, pl + 33, 32);
	a->name[32] = 0;
	memcpy(a->fw, pl + 65, 12);
	a->fw[12] = 0;
	a->accept_cats = pl[77];
	a->accept_nets = pl[78];
	a->flags = pl[79];
	a->rssi = (signed char)pl[80];
	a->rate = (unsigned short)get16(pl + 81);
	a->clients = pl[83];
	a->channel = pl[84];
	a->cpu = pl[85];
	a->mem_kb = (unsigned short)get16(pl + 86);
	memcpy(a->cmd_mac, pl + 88, 6);
	return 0;
}

/* ---- Wi-Fi client lists of the group (format and functions: group.h) ---- */
#define GRP_CL_FIX	32	/* sealed header */
#define GRP_CL_ECHO	(6 + GROUP_CL_CHAL_LEN)
#define GRP_CL_SSIDS	(GROUP_NET_MAX * 32)
#define GRP_CL_REC	50	/* MAC 6, network 1, signal 1, IP 4, connected 4, idle 2, name 32 */
typedef char grp_cl_size[(GROUP_CL_HDR + GRP_CL_FIX + GROUP_CL_PEERS * GRP_CL_ECHO + GRP_CL_SSIDS
			  + GROUP_CL_PART * GRP_CL_REC + 16 == GROUP_CL_LEN_MAX) ? 1 : -1];
typedef char grp_cl_peers[(GROUP_CL_PEERS == GROUP_PEERS) ? 1 : -1];

int group_clients_parts(int n)
{
	return n > GROUP_CL_PART ? 2 : 1;
}

/* records of one part of a list of total clients */
static int grp_cl_count(int total, int part)
{
	if (part)
		return total - GROUP_CL_PART;
	return total > GROUP_CL_PART ? GROUP_CL_PART : total;
}

int group_clients_seal(const unsigned char key[32], const unsigned char gid[8], const unsigned char nonce[12],
		       const struct group_chead *h, const struct group_list *l, int part, unsigned char *out)
{
	unsigned char *pl = out + GROUP_CL_HDR, *p;
	int i, n, len;

	if (l->n < 0 || l->n > GROUP_CL_MAX || part < 0 || part >= group_clients_parts(l->n)
	    || h->n_echo < 0 || h->n_echo > GROUP_CL_PEERS)
		return -1;
	n = grp_cl_count(l->n, part);
	for (i = 0; i < n; i++)
		if (l->client[part * GROUP_CL_PART + i].net < 1 || l->client[part * GROUP_CL_PART + i].net > GROUP_NET_MAX)
			return -1;
	len = GRP_CL_FIX + h->n_echo * GRP_CL_ECHO + GRP_CL_SSIDS + n * GRP_CL_REC;
	memcpy(out, grp_magic_cl, 4);
	memcpy(out + 4, gid, 8);
	memcpy(out + 12, nonce, 12);
	memset(pl, 0, len);
	pl[0] = 1;
	pl[1] = 1;
	pl[2] = (unsigned char)part;
	pl[3] = (unsigned char)group_clients_parts(l->n);
	memcpy(pl + 4, h->mac, 6);
	put32(pl + 10, h->boot);
	put32(pl + 14, h->seq);
	memcpy(pl + 18, h->challenge, GROUP_CL_CHAL_LEN);
	pl[26] = (unsigned char)h->n_echo;
	pl[27] = (unsigned char)l->n;
	pl[28] = (unsigned char)n;
	p = pl + GRP_CL_FIX;
	for (i = 0; i < h->n_echo; i++, p += GRP_CL_ECHO) {
		memcpy(p, h->echo[i].mac, 6);
		memcpy(p + 6, h->echo[i].challenge, GROUP_CL_CHAL_LEN);
	}
	for (i = 0; i < GROUP_NET_MAX; i++, p += 32)
		strncpy((char *)p, l->ssid[i], 32);
	for (i = 0; i < n; i++, p += GRP_CL_REC) {
		const struct group_client *c = &l->client[part * GROUP_CL_PART + i];

		memcpy(p, c->mac, 6);
		p[6] = c->net;
		p[7] = (unsigned char)c->rssi;
		memcpy(p + 8, c->ip, 4);
		put32(p + 12, c->connected);
		put16(p + 16, c->idle);
		strncpy((char *)p + 18, c->name, 32);
	}
	aead_seal(pl, key, nonce, out, GROUP_CL_HDR, pl, len);
	return GROUP_CL_HDR + len + 16;
}

int group_clients_open(const unsigned char key[32], const unsigned char gid[8], unsigned char *in, int n,
		       struct group_cmsg *m)
{
	unsigned char *pl = in + GROUP_CL_HDR, *p;
	int i, len = n - GROUP_CL_HDR - 16;

	if (n < GROUP_CL_HDR + GRP_CL_FIX + GRP_CL_SSIDS + 16 || n > GROUP_CL_LEN_MAX
	    || memcmp(in, grp_magic_cl, 4) || memcmp(in + 4, gid, 8))
		return -1;
	if (aead_open(pl, key, in + 12, in, GROUP_CL_HDR, pl, len + 16))
		return -1;
	/* sealed by a holder of the key, still every count is checked against the length */
	if (pl[0] != 1 || pl[1] != 1 || pl[26] > GROUP_CL_PEERS || pl[27] > GROUP_CL_MAX
	    || pl[3] != group_clients_parts(pl[27]) || pl[2] >= pl[3] || pl[28] != grp_cl_count(pl[27], pl[2])
	    || len != GRP_CL_FIX + pl[26] * GRP_CL_ECHO + GRP_CL_SSIDS + pl[28] * GRP_CL_REC)
		return -1;
	p = pl + GRP_CL_FIX + pl[26] * GRP_CL_ECHO + GRP_CL_SSIDS;
	for (i = 0; i < pl[28]; i++)
		if (p[i * GRP_CL_REC + 6] < 1 || p[i * GRP_CL_REC + 6] > GROUP_NET_MAX)
			return -1;
	memset(m, 0, sizeof *m);
	m->part = pl[2];
	m->parts = pl[3];
	memcpy(m->head.mac, pl + 4, 6);
	m->head.boot = get32(pl + 10);
	m->head.seq = get32(pl + 14);
	memcpy(m->head.challenge, pl + 18, GROUP_CL_CHAL_LEN);
	m->head.n_echo = pl[26];
	m->total = pl[27];
	m->n = pl[28];
	p = pl + GRP_CL_FIX;
	for (i = 0; i < m->head.n_echo; i++, p += GRP_CL_ECHO) {
		memcpy(m->head.echo[i].mac, p, 6);
		memcpy(m->head.echo[i].challenge, p + 6, GROUP_CL_CHAL_LEN);
	}
	/* the strings may fill their field: the 33rd byte stays zero */
	for (i = 0; i < GROUP_NET_MAX; i++, p += 32)
		memcpy(m->ssid[i], p, 32);
	for (i = 0; i < m->n; i++, p += GRP_CL_REC) {
		struct group_client *c = &m->client[i];

		memcpy(c->mac, p, 6);
		c->net = p[6];
		c->rssi = (signed char)p[7];
		memcpy(c->ip, p + 8, 4);
		c->connected = (unsigned int)get32(p + 12);
		c->idle = (unsigned short)get16(p + 16);
		memcpy(c->name, p + 18, 32);
	}
	return 0;
}

void group_clients_challenge(struct group_cstate *st, const unsigned char rnd[GROUP_CL_CHAL_LEN])
{
	memcpy(st->own[st->own_pos], rnd, GROUP_CL_CHAL_LEN);
	st->own_pos = (st->own_pos + 1) % GROUP_CL_CHALS;
	if (st->n_own < GROUP_CL_CHALS)
		st->n_own++;
}

void group_clients_echo(const struct group_cstate *st, long now, struct group_chead *h)
{
	int i;

	h->n_echo = 0;
	for (i = 0; i < GROUP_CL_PEERS; i++) {
		const struct group_cpeer *p = &st->peer[i];

		if (!p->used || now - p->heard > GROUP_CL_AGE_S)
			continue;
		memcpy(h->echo[h->n_echo].mac, p->mac, 6);
		memcpy(h->echo[h->n_echo].challenge, p->challenge, GROUP_CL_CHAL_LEN);
		h->n_echo++;
	}
}

static const struct group_cpeer *grp_cl_find(const struct group_cstate *st, const unsigned char mac[6])
{
	int i;

	for (i = 0; i < GROUP_CL_PEERS; i++)
		if (st->peer[i].used && !memcmp(st->peer[i].mac, mac, 6))
			return &st->peer[i];
	return NULL;
}

/* the entry of this node, else a free one, else the one silent longest */
static struct group_cpeer *grp_cl_slot(struct group_cstate *st, const unsigned char mac[6])
{
	struct group_cpeer *p = (struct group_cpeer *)grp_cl_find(st, mac);
	int i;

	if (p)
		return p;
	p = &st->peer[0];
	for (i = 0; i < GROUP_CL_PEERS && p->used; i++)
		if (!st->peer[i].used || st->peer[i].heard < p->heard)
			p = &st->peer[i];
	free(p->list);
	free(p->pend);
	memset(p, 0, sizeof *p);
	memcpy(p->mac, mac, 6);
	p->used = 1;
	return p;
}

/* does the sender answer one of the own recent challenges? */
static int grp_cl_answers(const struct group_cstate *st, const struct group_chead *h, const unsigned char own_mac[6])
{
	int i, k;

	for (i = 0; i < h->n_echo; i++)
		if (!memcmp(h->echo[i].mac, own_mac, 6))
			for (k = 0; k < st->n_own; k++)
				if (!memcmp(h->echo[i].challenge, st->own[k], GROUP_CL_CHAL_LEN))
					return 1;
	return 0;
}

int group_clients_rx(struct group_cstate *st, const struct group_cmsg *m, const unsigned char own_mac[6], long now)
{
	const struct group_chead *h = &m->head;
	struct group_cpeer *p;
	struct group_list *l;
	long at = now ? now : 1;
	int bit = 1 << m->part, same;

	if (!memcmp(h->mac, own_mac, 6))
		return -1;
	p = grp_cl_slot(st, h->mac);
	if (!grp_cl_answers(st, h, own_mac)) {
		/* its challenge is echoed so that it can answer, unless the node is verified:
		 * then a recorded message must not replace the challenge it waits for */
		if (!p->verified || now - p->verified > GROUP_CL_AGE_S) {
			memcpy(p->challenge, h->challenge, GROUP_CL_CHAL_LEN);
			p->heard = at;
		}
		return 0;
	}
	same = p->verified && h->boot == p->boot && h->seq == p->seq;
	if (p->verified && h->boot == p->boot && (h->seq < p->seq || (same && (p->got & bit))))
		return -1;
	if (same && m->parts == 2 && p->got && (!p->pend || p->pend->n != m->total))
		return -1;
	if (m->parts == 1) {
		if (!p->list && !(p->list = (struct group_list *)malloc(sizeof *p->list)))
			return -1;
		l = p->list;
	} else {
		if (!p->pend && !(p->pend = (struct group_list *)malloc(sizeof *p->pend)))
			return -1;
		l = p->pend;
	}
	if (!same) {
		p->boot = h->boot;
		p->seq = h->seq;
		p->got = 0;
	}
	p->got |= bit;
	memcpy(p->challenge, h->challenge, GROUP_CL_CHAL_LEN);
	p->heard = p->verified = at;
	l->n = m->total;
	memcpy(l->ssid, m->ssid, sizeof l->ssid);
	memcpy(l->client + m->part * GROUP_CL_PART, m->client, m->n * sizeof m->client[0]);
	if (m->parts == 2) {
		if (p->got != 3)
			return 0;
		p->pend = p->list;	/* the old one is the next buffer */
		p->list = l;
	}
	p->at = at;
	return 1;
}

void group_clients_clear(struct group_cstate *st)
{
	int i;

	for (i = 0; i < GROUP_CL_PEERS; i++) {
		free(st->peer[i].list);
		free(st->peer[i].pend);
	}
	memset(st, 0, sizeof *st);
}

int group_clients_node_state(const struct group_cstate *st, const unsigned char mac[6], long now)
{
	const struct group_cpeer *p = grp_cl_find(st, mac);

	if (!p || !p->at)
		return GROUP_NODE_NO_DATA;
	return now - p->at <= GROUP_CL_AGE_S ? GROUP_NODE_OK : GROUP_NODE_STALE;
}

const struct group_list *group_clients_list(const struct group_cstate *st, const unsigned char mac[6], long now,
					     long *age)
{
	const struct group_cpeer *p = grp_cl_find(st, mac);

	if (group_clients_node_state(st, mac, now) != GROUP_NODE_OK)
		return NULL;
	*age = now > p->at ? now - p->at : 0;
	return p->list;
}

int group_clients_complete(const struct group_cstate *st, const unsigned char (*macs)[6], int n, long now, long up,
			   int have_key)
{
	int i;

	if (!have_key || up < GROUP_CL_START_S)
		return 0;
	for (i = 0; i < n; i++)
		if (group_clients_node_state(st, macs[i], now) != GROUP_NODE_OK)
			return 0;
	return 1;
}

/* since when the lists are exchanged with the group in reach (0: they are not): a Wi-Fi
 * uplink that is down hides the other nodes, so the start period begins again after it */
long group_clients_since(long since, long now, int wifi_uplink, int connected)
{
	if (wifi_uplink && !connected)
		return 0;
	return since ? since : now ? now : 1;
}

int group_clients_wins(const struct group_src *src, int n, int s, int i)
{
	const struct group_client *c = &src[s].list->client[i], *d;
	unsigned long long mine = (unsigned long long)c->connected + src[s].age, other;
	int t, k;

	for (t = 0; t < n; t++)
		for (k = 0; k < src[t].list->n; k++) {
			d = &src[t].list->client[k];
			if ((t == s && k == i) || memcmp(c->mac, d->mac, 6))
				continue;
			other = (unsigned long long)d->connected + src[t].age;
			if (other < mine || (other == mine && (d->idle < c->idle
							      || (d->idle == c->idle && (t < s || (t == s && k < i))))))
				return 0;
		}
	return 1;
}

int group_client_translated(const unsigned char mac[6], const unsigned char node[6], const unsigned char device[6])
{
	return mac[0] == (node[0] | 2) && mac[0] != node[0] && !memcmp(mac + 1, node + 1, 2)
		&& !memcmp(mac + 3, device + 3, 3) && memcmp(mac, device, 6);
}

/* 1 if client i of src[s] is a repeater further down, or one of its clients, under its
 * translated address: the node of another list explains it. Anything else stays. */
static int grp_cl_translated(const struct group_src *src, const int *src_node, const struct group_node *node,
			     int n, int s, int i)
{
	const unsigned char *mac = src[s].list->client[i].mac, *via;
	int t, k;

	for (t = 0; t < n; t++) {
		if (t == s)
			continue;
		via = node[src_node[t]].mac;
		if (group_client_translated(mac, via, via))
			return 1;
		for (k = 0; k < src[t].list->n; k++)
			if (group_client_translated(mac, via, src[t].list->client[k].mac))
				return 1;
	}
	return 0;
}

const char *group_peer_state(const struct group_announce *p, const unsigned char ctl_hash[16], const struct group_set *ctl_set)
{
	struct group_set acc, both;

	if (p->role != GROUP_ROLE_MEMBER)
		return "controller";
	if (p->flags & GROUP_F_PAUSED)
		return "paused";
	if (p->flags & GROUP_F_ERROR)
		return "error";
	if (memcmp(p->hash, ctl_hash, 16))
		return "waiting";
	if (p->flags & GROUP_F_LOCAL)
		return "changed here";
	acc.cats = p->accept_cats;
	acc.nets = p->accept_nets;
	group_set_and(ctl_set, &acc, &both);
	return both.cats == ctl_set->cats && both.nets == (ctl_set->cats & GROUP_C_WIFI ? ctl_set->nets : 0)
		? "in sync" : "in sync (partial)";
}

void group_request(const unsigned char gid[8], const unsigned char nonce_m[16], const unsigned char mac[6],
		   unsigned char out[GROUP_REQ_LEN])
{
	memcpy(out, grp_magic, 4);
	memcpy(out + 4, gid, 8);
	out[12] = 2;
	memcpy(out + 13, nonce_m, 16);
	memcpy(out + 29, mac, 6);
}

int group_request_check(const unsigned char gid[8], const unsigned char *in, int n, unsigned char nonce_m[16],
			unsigned char mac[6])
{
	if (n != GROUP_REQ_LEN || memcmp(in, grp_magic, 4) || memcmp(in + 4, gid, 8) || in[12] != 2)
		return -1;
	memcpy(nonce_m, in + 13, 16);
	memcpy(mac, in + 29, 6);
	return 0;
}

static void grp_reply_ad(unsigned char ad[28], const unsigned char gid[8], const unsigned char nonce_m[16])
{
	memcpy(ad, grp_magic, 4);
	memcpy(ad + 4, gid, 8);
	memcpy(ad + 12, nonce_m, 16);
}

int group_reply_seal(const unsigned char key[32], const unsigned char gid[8], const unsigned char nonce[12],
		     const unsigned char nonce_m[16], unsigned long gen, int cmd, const char *blob, int len,
		     unsigned char *out)
{
	unsigned char ad[28], *pl = out + GROUP_REPLY_HDR;

	memcpy(out, grp_magic, 4);
	memcpy(out + 4, gid, 8);
	memcpy(out + 12, nonce, 12);
	put32(out + 24, (unsigned long)(len + 5));
	memmove(pl + 5, blob, len);	/* first: blob may sit where the header goes */
	put32(pl, gen);
	pl[4] = (unsigned char)cmd;
	grp_reply_ad(ad, gid, nonce_m);
	aead_seal(pl, key, nonce, ad, sizeof ad, pl, len + 5);
	return GROUP_REPLY_HDR + len + 5 + 16;
}

int group_reply_len(const unsigned char gid[8], const unsigned char *hdr)
{
	unsigned long len;
	if (memcmp(hdr, grp_magic, 4) || memcmp(hdr + 4, gid, 8))
		return -1;
	len = get32(hdr + 24);
	if (len < 5 || len > GROUP_BLOB_MAX + 5)
		return -1;
	return (int)len;
}

int group_reply_open(const unsigned char key[32], const unsigned char gid[8], const unsigned char nonce_m[16],
		     unsigned char *in, int n, unsigned long *gen, int *cmd, char **blob, int *len)
{
	unsigned char ad[28], nonce[12];
	int l = group_reply_len(gid, in);

	if (l < 0 || n != GROUP_REPLY_HDR + l + 16)
		return -1;
	memcpy(nonce, in + 12, 12);
	grp_reply_ad(ad, gid, nonce_m);
	if (aead_open(in + GROUP_REPLY_HDR, key, nonce, ad, sizeof ad, in + GROUP_REPLY_HDR, l + 16))
		return -1;
	*gen = get32(in + GROUP_REPLY_HDR);
	*cmd = in[GROUP_REPLY_HDR + 4];
	*blob = (char *)in + GROUP_REPLY_HDR + 5;
	*len = l - 5;
	return 0;
}

int group_cmd_pick(const struct group_cmd *t, int n, int last, long now)
{
	int k;

	for (k = 1; k <= n; k++) {
		int i = ((last < 0 ? -1 : last) + k) % n;
		if (t[i].cmd && now - t[i].at <= GROUP_CMD_AGE_S)
			return i;
	}
	return -1;
}

/* seconds from at to now, also across a wrap of the counter; 0 if at is ahead */
static long grp_elapsed(long now, long at)
{
	long d = (long)((unsigned long)now - (unsigned long)at);

	return d < 0 ? 0 : d;
}

int group_cmd_state(const struct group_cmd *c, long now)
{
	if (!c->last)
		return GROUP_CMD_ST_NONE;
	if (c->taken)
		return GROUP_CMD_ST_TAKEN;
	/* one picked up at the last second is still on its way: not yet expired */
	if (c->cmd && grp_elapsed(now, c->at) <= GROUP_CMD_AGE_S + GROUP_CMD_WRITE_S)
		return GROUP_CMD_ST_WAITING;
	return GROUP_CMD_ST_EXPIRED;
}

int group_cmd_parse(const char *s)
{
	if (!s) return GROUP_CMD_NONE;
	if (!strcmp(s, "identify")) return GROUP_CMD_IDENTIFY;
	if (!strcmp(s, "sync")) return GROUP_CMD_SYNC;
	if (!strcmp(s, "restart")) return GROUP_CMD_RESTART;
	return GROUP_CMD_NONE;
}

int group_should_pull(unsigned long ctl_gen, const unsigned char ctl_hash[16], unsigned long applied_gen,
		      const unsigned char applied_hash[16], int local_changed, long now, long last_pull)
{
	if (now - last_pull < 5)	/* never in a loop, even when applying fails */
		return 0;
	if (ctl_gen > applied_gen)
		return 1;
	return (memcmp(ctl_hash, applied_hash, 16) || local_changed) && now - last_pull >= GROUP_RESYNC_S;
}

/* seconds before a member fetches again on its own after fails failed transfers or refused
 * packages in a row: 5, 10, 20 ... up to 300 (it used to retry every 5 s for ever) */
int group_retry_wait(int fails)
{
	if (fails <= 0)
		return 0;
	if (fails > 7)
		return 300;
	return 5 << (fails - 1) > 300 ? 300 : 5 << (fails - 1);
}

/* member: seconds before save retry number tries (from 0) of a pulled configuration; -1: no
 * more. Every attempt writes the flash, so the waits double and they end. */
int group_save_wait(int tries)
{
	return tries < 0 || tries >= GROUP_SAVE_TRIES ? -1 : 30 << tries;
}

/* the save of a pulled configuration failed (again) */
void group_save_failed(struct group_save_retry *r, long now)
{
	r->pending = 1;
	r->at = now + group_save_wait(r->tries);
}

/* what to do now with a pulled configuration not saved yet. unsaved: the settings in RAM are
 * not in the flash (0: a later save of anybody wrote them); busy: the web server is applying a
 * change and will save it. GROUP_SAVE_DONE resets r, GROUP_SAVE_TRY counts the attempt. */
int group_save_step(struct group_save_retry *r, long now, int unsaved, int busy)
{
	if (!r->pending)
		return GROUP_SAVE_NONE;
	if (!unsaved) {
		r->pending = r->tries = 0;
		return GROUP_SAVE_DONE;
	}
	if (busy || group_save_wait(r->tries) < 0 || now < r->at)
		return GROUP_SAVE_NONE;
	r->tries++;
	return GROUP_SAVE_TRY;
}

/* member: may the package fetched with key still be applied? role and key_hex are the stored
 * settings now: a change saved during the transfer (role off, group left) wins */
int group_still_member(const char *role, const char *key_hex, const unsigned char key[32])
{
	unsigned char k[32];
	int ok;

	ok = !strcmp(role, "member") && strlen(key_hex) == 64 && !grp_unhex(k, 32, key_hex) && !memcmp(k, key, 32);
	wipe(k, sizeof k);
	return ok;
}

int group_reboot_offset(const unsigned char mac[6])
{
	return (mac[3] ^ mac[4] ^ mac[5]) % 10 + 1;
}

int group_on_lan(unsigned long ip, unsigned long lan_ip, unsigned long mask)
{
	return lan_ip && ((ip ^ lan_ip) & mask) == 0;
}

int group_serve_ok(long now, long peer_seen, long age, long last, long gap)
{
	return peer_seen && now - peer_seen <= age && (!last || now - last >= gap);
}

int group_join_res_stale(long now, long at, long limit)
{
	return at && now - at >= limit;
}

/* ---------------- the state as JSON ---------------- */

/* A buffer being filled with JSON. The C library's snprintf returns the length the text
 * needs, this firmware's the number of characters written (at most size - 1): k >= room - 1
 * means the text did not fit, or just fit, in both. Then bad is set, nothing more is
 * written, and the caller answers with an error instead of a JSON cut off in the middle. */
struct grp_jbuf {
	char *buf;
	int size, n, bad;
};

static void grp_jinit(struct grp_jbuf *j, char *buf, int size)
{
	j->buf = buf;
	j->size = size;
	j->n = 0;
	j->bad = size < 2;
	if (!j->bad)
		buf[0] = 0;
}

static void grp_jstep(struct grp_jbuf *j, int k)
{
	if (k < 0 || k >= j->size - j->n - 1)
		j->bad = 1;
	else
		j->n += k;
}
#define GRP_JADD(j, ...) do { if (!(j)->bad) grp_jstep((j), snprintf((j)->buf + (j)->n, (j)->size - (j)->n, __VA_ARGS__)); } while (0)

/* how a log line or the page names a device: its name, else its MAC. The name comes from the
 * network: at most 32 characters, printable ASCII only and no '%' */
void group_label(const char *name, const unsigned char mac[6], char *out, int size)
{
	int i;

	if (!name || !name[0]) {
		snprintf(out, size, "%02x:%02x:%02x:%02x:%02x:%02x", mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
		return;
	}
	for (i = 0; i < 32 && i < size - 1 && name[i]; i++) {
		unsigned char c = (unsigned char)name[i];
		out[i] = c < 0x20 || c >= 0x7f || c == '%' ? '?' : (char)c;
	}
	out[i] = 0;
}

/* the name alone does not tell units apart (they share the default one): with the MAC */
void group_log_label(const char *name, const unsigned char mac[6], char *out, int size)
{
	int n;

	group_label(name, mac, out, size);
	if (!name || !name[0])
		return;
	n = strlen(out);
	snprintf(out + n, size - n, " (%02x:%02x:%02x:%02x:%02x:%02x)", mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
}

/* a controller announces and serves only settings that are saved: not while a Wi-Fi change is
 * applied (busy), nor while the settings in RAM are not in the flash (unsaved) */
int group_publish_ok(int busy, int unsaved)
{
	return !busy && !unsaved;
}

/* s as a JSON string; characters outside printable ASCII as \u00xx (the bytes of a name) */
static void grp_jstr(struct grp_jbuf *j, const char *s)
{
	static const char d[] = "0123456789abcdef";
	char *o = j->buf;
	int n = j->n;

	if (j->bad || j->size - n < 3) {
		j->bad = 1;
		return;
	}
	o[n++] = '"';
	for (; *s; s++) {
		unsigned char c = (unsigned char)*s;
		int need = c == '"' || c == '\\' ? 2 : c < 0x20 || c >= 0x7f ? 6 : 1;
		if (n + need + 2 > j->size) {	/* room for the closing quote and the NUL */
			j->bad = 1;
			return;
		}
		if (need == 2) {
			o[n++] = '\\';
			o[n++] = (char)c;
		} else if (need == 6) {
			o[n++] = '\\'; o[n++] = 'u'; o[n++] = '0'; o[n++] = '0';
			o[n++] = d[c >> 4]; o[n++] = d[c & 15];
		} else
			o[n++] = (char)c;
	}
	o[n++] = '"';
	o[n] = 0;
	j->n = n;
}

/* one device of the group: first is 1 for the first of the list (no comma before it) */
static void grp_peer_json(struct grp_jbuf *j, int first, const struct group_announce *a, const char *ip, long age,
			  const unsigned char ctl_hash[16], const struct group_set *ctl_set, const char *pending,
			  int self, const char *cmd, const char *cmd_state, long cmd_age)
{
	struct group_set acc;
	char v[96], h[33];

	grp_hex(h, a->hash, 4);
	GRP_JADD(j, "%s{\"mac\":\"%02x:%02x:%02x:%02x:%02x:%02x\",\"ip\":\"%s\",\"name\":", first ? "" : ",",
		 a->mac[0], a->mac[1], a->mac[2], a->mac[3], a->mac[4], a->mac[5], ip);
	grp_jstr(j, a->name);
	GRP_JADD(j, ",\"fw\":");
	grp_jstr(j, a->fw);
	GRP_JADD(j, ",\"role\":\"%s\",\"uplink\":\"%s\",\"gen\":%lu,\"hash\":\"%s\",\"age\":%ld,\"sync\":%s,\"state\":\"%s\"",
		 a->role == GROUP_ROLE_CONTROLLER ? "controller" : "member", a->uplink == 2 ? "wifi" : "cable",
		 a->gen, h, age, !memcmp(a->hash, ctl_hash, 16) ? "true" : "false",
		 group_peer_state(a, ctl_hash, ctl_set));
	acc.cats = a->accept_cats;
	acc.nets = a->accept_nets;
	group_set_format(&acc, v, sizeof v);
	GRP_JADD(j, ",\"accept\":\"%s\",\"uptime\":%lu,\"rssi\":%d,\"rate\":%u,\"clients\":%u,\"channel\":%u,\"cpu\":%u,\"mem_kb\":%u,\"pending\":\"%s\"",
		 a->role == GROUP_ROLE_MEMBER ? v : "", a->uptime, a->rssi, a->rate, a->clients, a->channel,
		 a->cpu, a->mem_kb, pending);
	GRP_JADD(j, ",\"self\":%s,\"link\":\"%s\",\"cmd\":\"%s\",\"cmd_state\":\"%s\",\"cmd_age\":%ld}",
		 self ? "true" : "false", age > GROUP_OFFLINE_S ? "offline" : age > GROUP_PEER_AGE_S ? "silent" : "online",
		 cmd, cmd_state, cmd_age);
}

/* One address a device was heard from. An announcement carries no nonce of the receiver, so a
 * recorded one can be sent again from another address: a device (a row of GROUP_PATHS, keyed
 * by MAC) keeps each address apart, and none of them shuts out the others. Which one is used
 * is settled by the transfers, never by what an announcement says. */
struct grp_peer {
	struct group_announce a;
	unsigned long ip;
	long seen;
	long served;		/* controller: when this address last fetched a package (0: never) */
	unsigned char proven;	/* a transfer with this address authenticated (member) or asked right (controller) */
	unsigned char fails;	/* member: failed transfers in a row */
	unsigned tried;		/* order of the last transfer with this address (0: never) */
};

static unsigned grp_tries;	/* transfers so far, the order kept in tried */

static int grp_path_fresh(const struct grp_peer *p, long now)
{
	return p->seen && grp_elapsed(now, p->seen) <= GROUP_PEER_AGE_S;
}

/* how far back the last transfer is: the difference holds when the counter wraps */
static unsigned grp_path_rest(const struct grp_peer *p)
{
	return p->tried ? grp_tries - p->tried : ~0u;
}

/* failures that count against an address, one forgiven to a proven one */
static int grp_path_score(const struct grp_peer *p)
{
	int score = p->fails - p->proven;

	return score > 2 ? 2 : score;
}

static int grp_path_better(const struct grp_peer *p, const struct grp_peer *q, long now)
{
	int f = grp_path_fresh(p, now);

	if (f != grp_path_fresh(q, now))
		return f;
	if (!f)
		return p->seen > q->seen;
	/* one failure does not yet put a proven address behind one never tried */
	if (grp_path_score(p) != grp_path_score(q))
		return grp_path_score(p) < grp_path_score(q);
	/* addresses that keep failing take turns, proven or not: none is left out for good */
	if (grp_path_score(p) < 2 && p->proven != q->proven)
		return p->proven;
	if (grp_path_rest(p) != grp_path_rest(q))
		return grp_path_rest(p) > grp_path_rest(q);
	return p->a.gen > q->a.gen;
}

/* the address to use for the device of this row, or NULL for an empty row */
static struct grp_peer *group_peer_best(struct grp_peer *row, long now)
{
	struct grp_peer *best = NULL;
	int k;

	for (k = 0; k < GROUP_PATHS; k++)
		if (row[k].seen && (!best || grp_path_better(&row[k], best, now)))
			best = &row[k];
	return best;
}

static struct grp_peer *group_peer_row(struct grp_peer tab[][GROUP_PATHS], const unsigned char mac[6])
{
	int i, k;

	for (i = 0; i < GROUP_PEERS; i++)
		for (k = 0; k < GROUP_PATHS; k++)
			if (tab[i][k].seen && !memcmp(tab[i][k].a.mac, mac, 6))
				return tab[i];
	return NULL;
}

/* an authenticated announcement heard from ip; *joined is 1 for a device not in the table */
static void group_peer_heard(struct grp_peer tab[][GROUP_PATHS], const struct group_announce *a, unsigned long ip,
			     long now, int *joined)
{
	struct grp_peer *row = group_peer_row(tab, a->mac), *p = NULL;
	int i, k;

	*joined = !row;
	if (!row) {
		/* an empty row, else the one offline longest, else the one silent longest, proven devices
		 * last: a device that went offline stays listed until its row is needed */
		struct grp_peer *off = NULL;
		long low = 0, off_age = 0;
		int low_proven = 0;
		for (i = 0; i < GROUP_PEERS; i++) {
			long last = 0;
			int proven = 0;
			for (k = 0; k < GROUP_PATHS; k++) {
				if (tab[i][k].seen > last)
					last = tab[i][k].seen;
				proven |= tab[i][k].proven;
			}
			if (!last) {
				off = tab[i];
				break;
			}
			if (grp_elapsed(now, last) > GROUP_OFFLINE_S && grp_elapsed(now, last) > off_age) {
				off = tab[i];
				off_age = grp_elapsed(now, last);
			}
			if (!row || proven < low_proven || (proven == low_proven && last < low)) {
				row = tab[i];
				low = last;
				low_proven = proven;
			}
		}
		if (off)
			row = off;
		memset(row, 0, GROUP_PATHS * sizeof *row);
	}
	for (k = 0; k < GROUP_PATHS; k++)
		if (row[k].seen && row[k].ip == ip)
			p = &row[k];
	if (!p) {
		/* a silent address, else the unproven one heard longest ago */
		for (k = 0; k < GROUP_PATHS; k++) {
			if (!grp_path_fresh(&row[k], now)) {
				p = &row[k];
				break;
			}
			if (!p || row[k].proven < p->proven || (row[k].proven == p->proven && row[k].seen < p->seen))
				p = &row[k];
		}
		memset(p, 0, sizeof *p);
		p->ip = ip;
	}
	p->a = *a;
	p->seen = now ? now : 1;
}

/* the outcome of a transfer with this address */
static void group_peer_result(struct grp_peer *p, int ok)
{
	if (!++grp_tries)
		grp_tries = 1;
	p->tried = grp_tries;
	if (ok) {
		p->proven = 1;
		p->fails = 0;
	} else if (p->fails < 3)
		p->fails++;
}

/* 1 if the device is heard from several addresses and the one in use is not proven yet */
static int group_peer_unsure(struct grp_peer *row, long now)
{
	struct grp_peer *best = group_peer_best(row, now);
	int k, n = 0;

	for (k = 0; k < GROUP_PATHS; k++)
		n += grp_path_fresh(&row[k], now);
	return n > 1 && !best->proven;
}

/* the controller heard recently with the highest generation, or NULL; *count: how many */
static struct grp_peer *group_peer_controller(struct grp_peer tab[][GROUP_PATHS], long now, int *count)
{
	struct grp_peer *best = NULL;
	int i;

	*count = 0;
	for (i = 0; i < GROUP_PEERS; i++) {
		struct grp_peer *p = group_peer_best(tab[i], now);
		if (!p || !grp_path_fresh(p, now) || p->a.role != GROUP_ROLE_CONTROLLER)
			continue;
		(*count)++;
		if (!best || p->a.gen > best->a.gen)
			best = p;
	}
	return best;
}

/* ---------------- the devices of the group, for the page ---------------- */

/* a member does not keep the manifest of the last package across a restart: what it applied
 * from it is then the part of the controller's set it knows */
static const struct group_set *grp_ctl_set(const struct group_set *got, const struct group_set *applied)
{
	return got->cats ? got : applied;
}

/* the hashes the page compares for a member: its own card does not show a package not saved yet
 * (as its announcement), and with no controller heard and nothing applied nothing is in sync */
static void grp_page_hashes(unsigned char self_hash[16], unsigned char ctl_hash[16], int heard, int have_set, int unsaved)
{
	if (unsaved)
		memset(self_hash, 0, 16);
	if (!heard && !have_set)
		memset(ctl_hash, 0xff, 16);
}

/* devices of the table that are offline */
static int grp_offline_count(struct grp_peer tab[][GROUP_PATHS], long now)
{
	int i, n = 0;

	for (i = 0; i < GROUP_PEERS; i++) {
		struct grp_peer *p = group_peer_best(tab[i], now);
		n += p && grp_elapsed(now, p->seen) > GROUP_OFFLINE_S;
	}
	return n;
}

/* 1 on a member with a key that hears no controller, once it has listened long enough */
static int grp_no_controller(struct grp_peer tab[][GROUP_PATHS], int role, int have_key, long now)
{
	int c;

	if (role != GROUP_ROLE_MEMBER || !have_key || now <= GROUP_PEER_AGE_S)
		return 0;
	group_peer_controller(tab, now, &c);
	return !c;
}

/* "peers": this device first (self, NULL without a role), then every device of the table,
 * offline ones included. cmds: a copy of the GROUP_PEERS command slots */
static void grp_devices_json(struct grp_jbuf *j, struct grp_peer tab[][GROUP_PATHS], const struct group_announce *self,
			     unsigned long self_ip, const unsigned char ctl_hash[16], const struct group_set *ctl_set,
			     const struct group_cmd *cmds, long now)
{
	static const char *const states[] = { "", "waiting", "taken", "expired" };
	static const char *const names[] = { "", "identify", "sync", "restart" };	/* GROUP_CMD_* */
	const unsigned char *b;
	char ip[16];
	int i, k, first = 1;

	GRP_JADD(j, "\"peers\":[");
	if (self) {
		b = (const unsigned char *)&self_ip;	/* network byte order */
		snprintf(ip, sizeof ip, "%u.%u.%u.%u", b[0], b[1], b[2], b[3]);
		grp_peer_json(j, first, self, ip, 0, ctl_hash, ctl_set, "", 1, "", "", 0);
		first = 0;
	}
	for (i = 0; i < GROUP_PEERS; i++) {
		struct grp_peer *p = group_peer_best(tab[i], now);
		const char *pending = "", *cmd = "", *state = "";
		long cmd_age = 0;

		if (!p)
			continue;
		for (k = 0; k < GROUP_PEERS; k++) {
			const struct group_cmd *c = &cmds[k];

			if (!c->last || memcmp(c->mac, p->a.mac, 6))
				continue;
			cmd = names[c->last & 3];
			state = states[group_cmd_state(c, now)];
			cmd_age = grp_elapsed(now, c->at);
			if (c->cmd && cmd_age <= GROUP_CMD_AGE_S)
				pending = names[c->cmd & 3];
		}
		b = (const unsigned char *)&p->ip;
		snprintf(ip, sizeof ip, "%u.%u.%u.%u", b[0], b[1], b[2], b[3]);
		grp_peer_json(j, first, &p->a, ip, grp_elapsed(now, p->seen), ctl_hash, ctl_set, pending, 0, cmd, state, cmd_age);
		first = 0;
	}
	GRP_JADD(j, "]");
}

/* ---------------- the client lists of the group ---------------- */

/* 1 if the datagram is a client list: it is not an announcement */
static int grp_cl_is(const unsigned char *in, int n)
{
	return n >= 4 && !memcmp(in, grp_magic_cl, 4);
}

/* a client list from the LAN, taken only from a device whose announcement was heard; in is
 * decrypted in place. The result of group_clients_rx, -1 for anything refused */
static int grp_cl_heard(struct group_cstate *st, struct grp_peer tab[][GROUP_PATHS], const unsigned char key[32],
			const unsigned char gid[8], unsigned char *in, int n, const unsigned char own_mac[6], long now)
{
	static struct group_cmsg m;	/* one caller, the group thread: not on its stack */

	if (group_clients_open(key, gid, in, n, &m) || !group_peer_row(tab, m.head.mac))
		return -1;
	return group_clients_rx(st, &m, own_mac, now);
}

/* sends list l (h: mac, boot and seq set), every datagram with its own nonce; out takes
 * GROUP_CL_LEN_MAX bytes. Nothing more is sent without random numbers */
static void grp_cl_send(struct group_cstate *st, const unsigned char key[32], const unsigned char gid[8],
			struct group_chead *h, const struct group_list *l, long now, long (*rnd)(void *, size_t),
			void (*send)(void *, const unsigned char *, int), void *ctx, unsigned char *out)
{
	unsigned char nonce[12];
	int part, n;

	if (rnd(h->challenge, sizeof h->challenge) < 0)
		return;
	group_clients_challenge(st, h->challenge);
	group_clients_echo(st, now, h);
	for (part = 0; part < group_clients_parts(l->n); part++) {
		if (rnd(nonce, sizeof nonce) < 0)
			return;
		n = group_clients_seal(key, gid, nonce, h, l, part, out);
		if (n > 0)
			send(ctx, out, n);
	}
}

/* the snapshot for group_snapshot_get: local is this node's list; tab NULL while the group
 * is not active; up: seconds the exchange runs with the group in reach */
static struct group_snapshot *grp_cl_snapshot(const struct group_cstate *st, struct grp_peer tab[][GROUP_PATHS],
					      const unsigned char own_mac[6], const char *own_name,
					      const struct group_list *local, long now, long up, int off)
{
	struct group_node node[GROUP_NODE_MAX];
	struct group_src src[GROUP_NODE_MAX];
	int src_node[GROUP_NODE_MAX];
	unsigned char macs[GROUP_PEERS][6];
	struct group_snapshot *v;
	int i, k, s, n_src = 1, n_peers = 0, count = 0, pass;

	memset(node, 0, sizeof node);
	snprintf(node[0].name, sizeof node[0].name, "%s", own_name);
	memcpy(node[0].mac, own_mac, 6);
	node[0].self = 1;
	node[0].state = GROUP_NODE_OK;
	src[0].list = local;
	src[0].age = 0;
	src_node[0] = 0;
	for (i = 0; tab && i < GROUP_PEERS; i++) {
		struct grp_peer *p = group_peer_best(tab[i], now);
		struct group_node *d;
		long last = 0;

		for (k = 0; k < GROUP_PATHS; k++)
			if (tab[i][k].seen > last)
				last = tab[i][k].seen;
		if (!p || now - last > GROUP_PEER_AGE_S * 4)
			continue;
		memcpy(macs[n_peers], p->a.mac, 6);
		d = &node[++n_peers];
		snprintf(d->name, sizeof d->name, "%.32s", p->a.name);
	}
	/* a node whose list arrives without announcements (a controller whose save fails
	 * does not announce) is still known */
	for (s = 0; tab && s < GROUP_CL_PEERS && n_peers < GROUP_PEERS; s++) {
		const struct group_cpeer *c = &st->peer[s];

		if (!c->used || !c->verified || now - c->verified > GROUP_PEER_AGE_S * 4)
			continue;
		for (i = 0; i < n_peers && memcmp(macs[i], c->mac, 6); i++)
			;
		if (i < n_peers)
			continue;
		memcpy(macs[n_peers], c->mac, 6);
		n_peers++;
		/* the name of its last announcement, if still in the table */
		for (i = 0; i < GROUP_PEERS; i++)
			for (k = 0; k < GROUP_PATHS; k++)
				if (tab[i][k].seen && !memcmp(tab[i][k].a.mac, c->mac, 6))
					snprintf(node[n_peers].name, sizeof node[0].name, "%.32s", tab[i][k].a.name);
	}
	for (i = 0; i < n_peers; i++) {
		struct group_node *d = &node[i + 1];

		memcpy(d->mac, macs[i], 6);
		d->state = (unsigned char)group_clients_node_state(st, d->mac, now);
		d->age = -1;
		for (k = 0; k < GROUP_CL_PEERS; k++)
			if (st->peer[k].used && st->peer[k].at && !memcmp(st->peer[k].mac, d->mac, 6))
				d->age = now - st->peer[k].at;
		src[n_src].list = group_clients_list(st, d->mac, now, &src[n_src].age);
		if (src[n_src].list)
			src_node[n_src++] = i + 1;
	}

	/* first pass: how many clients; second: fill the one block */
	v = NULL;
	for (pass = 0; pass < 2; pass++) {
		int out = 0;

		for (s = 0; s < n_src; s++)
			for (i = 0; i < src[s].list->n; i++) {
				const struct group_client *cl = &src[s].list->client[i];
				struct group_view_client *o;

				if (!group_clients_wins(src, n_src, s, i)
				    || grp_cl_translated(src, src_node, node, n_src, s, i))
					continue;
				if (!v) {
					count++;
					continue;
				}
				o = &v->client[out++];
				o->node = (unsigned char)src_node[s];
				o->self = !s;
				o->net = cl->net;
				o->rssi = cl->rssi;
				memcpy(o->mac, cl->mac, 6);
				memcpy(o->ip, cl->ip, 4);
				o->idle = cl->idle;
				o->connected = cl->connected;
				if (cl->net >= 1 && cl->net <= GROUP_NET_MAX)
					snprintf(o->ssid, sizeof o->ssid, "%.32s", src[s].list->ssid[cl->net - 1]);
				snprintf(o->name, sizeof o->name, "%.32s", cl->name);
			}
		if (!v) {
			v = malloc(sizeof *v + count * sizeof *v->client);
			if (!v)
				return NULL;
			memset(v, 0, sizeof *v + count * sizeof *v->client);
			v->client = (struct group_view_client *)(v + 1);
			v->n_clients = count;
		}
	}
	v->active = tab != NULL;
	/* with every row taken there may be more nodes than the table holds */
	v->complete = tab ? n_peers < GROUP_PEERS
		&& group_clients_complete(st, (const unsigned char (*)[6])macs, n_peers, now, up, 1) : off;
	v->n_nodes = 1 + n_peers;
	memcpy(v->node, node, sizeof node);
	return v;
}

void group_snapshot_free(struct group_snapshot *s)
{
	free(s);
}

#ifndef GROUP_HOST_TEST
/* ---------------- on the device ---------------- */

extern int CFG_commit(int flag);
extern int CFG_save_user(void);
extern volatile int cfg_user_unsaved;	/* cfg/cfg_prof.c: the settings in RAM are not in the flash */
extern int wifi_ui_is_busy(void);	/* websrc/cgi: a Wi-Fi change is being applied and saved */
extern char *net_get_maca(const char *interface);
extern void wlan_apply_runtime(void);
extern void sched_net_apply(void);
extern void sched_led_apply(void);
extern void fw_rules_reload(void);
extern void btn_reload(void);
extern void DHCPD_reservations_reload(void);
extern void led_func_apply(int dark);
extern int led_test_running(void);
extern void health_group_inputs(int *rssi, int *rate, int *clients, int *channel);
extern void cpuload_averages(unsigned int *m1, unsigned int *m5, unsigned int *m15);

static int g_role, g_have_key;
static int g_have_set;			/* member: a package was applied (SYS_GROUP_MANAGED set) */
static unsigned char g_key[32], g_gid[8], g_salt[GROUP_SALT_LEN];
static struct group_set g_set;		/* controller: what it shares; member: what it applied */
static struct group_set g_accept;	/* member: what it accepts (SYS_GROUP_ACCEPT) */
static struct group_set g_got;		/* member: the manifest of the last package (not kept) */
static unsigned long g_gen;		/* controller: published; member: last applied */
static unsigned char g_hash[16];	/* of the package this node's settings make now (member: accepted part) */
static unsigned char g_ctl_hash[16];	/* member: of the controller's package applied */
static unsigned char g_ref[16];		/* member: g_hash right after that package was applied */
static struct grp_peer g_peers[GROUP_PEERS][GROUP_PATHS];
/* g_cl_mx: g_cl and g_peers, written by the group thread and read by group_snapshot_get */
static struct group_cstate g_cl;
static cyg_mutex_t g_cl_mx;
static int g_cl_mx_ok;
static long g_cl_since;			/* group_clients_since, 0: not yet */
static struct group_cmd g_cmds[GROUP_PEERS];	/* controller: commands waiting for members */
static int g_cmd_last = -1;
static unsigned g_unsaved;		/* member: GROUP_C_* applied in RAM whose save failed */
static struct group_save_retry g_retry;	/* member: a pulled configuration still to be saved */
static const char *g_state = "off";
static char g_last[96];			/* last thing that happened, for the page */
static unsigned g_gap;
static int g_err;			/* member: the last transfer or apply failed */
static volatile int g_wake, g_sync, g_ann_now;
static long g_reboot_at, g_ident_until;
/* member: Wi-Fi changes saved and not active yet: 1 waiting, 2 restart asked (still shown,
 * should the restart be refused). In RAM only: any restart applies the settings */
static int g_restart_pending;
/* controller: its own restart waits for the members until this time (0: no wait), so those
 * that reach it over Wi-Fi get the new password while the old one still works */
static volatile long g_wait_until;
static volatile int g_reboot_wanted;		/* restart asked, sent when the wait ends */
static unsigned char g_wifi_ref[16];		/* shared names, passwords and security already saved */
static int g_have_wifi_ref;
static int g_started;
static cyg_handle_t g_handle;
static cyg_thread g_obj;
static cyg_mutex_t g_cfg_mx;
static int g_cfg_mx_ok;
static volatile cyg_handle_t g_cfg_owner;
static int g_cfg_depth;

/* The passphrase: group_set_pass (web server) leaves it in g_pend; the group thread takes it
 * into g_pass, derives with it (controller) or searches with it (member), and wipes it in
 * every exit: key made or confirmed, no group found after GROUP_JOIN_S seconds, an error,
 * another role. It is never stored. */
#define GRP_J_NONE	0
#define GRP_J_DERIVING	1	/* controller: deriving the key */
#define GRP_J_SEARCHING	2	/* member: looking for the group the passphrase opens */
#define GRP_J_NOMATCH	3	/* member: groups heard, none opened by the passphrase */
#define GRP_J_NOGROUP	4	/* member: no group heard */
#define GRP_J_ERROR	5
static char g_pend[GROUP_PASS_MAX + 1];
static volatile int g_pend_on;
static char g_pass[GROUP_PASS_MAX + 1];
static int g_pass_on;
static long g_pass_until;			/* member: the end of the search */
static struct group_join g_join[GROUP_JOIN_MAX];
static int g_join_n;				/* groups heard during the search */
static volatile int g_join_res;			/* GRP_J_* */
static long g_join_res_at;			/* when NOMATCH or NOGROUP was set */
static long g_v2_at, g_v2_logged;		/* last LVG2 announcement heard, last log line about it */
static long g_other_at;				/* last announcement of another group (LVG3) heard */

/* Settings changes and saves of httpd (every POST) and of the group thread, one at a time,
 * so neither saves or rewrites the other's half-made changes. Recursive: a POST holds it
 * and its handler takes it again around the save (cfg_commit_save). */
void group_cfg_lock(void)
{
	cyg_handle_t self = cyg_thread_self();
	cyg_scheduler_lock();
	if (!g_cfg_mx_ok) {
		cyg_mutex_init(&g_cfg_mx);
		g_cfg_mx_ok = 1;
	}
	cyg_scheduler_unlock();
	if (g_cfg_owner == self) {
		g_cfg_depth++;
		return;
	}
	cyg_mutex_lock(&g_cfg_mx);
	g_cfg_owner = self;
	g_cfg_depth = 1;
}

void group_cfg_unlock(void)
{
	if (--g_cfg_depth > 0)
		return;
	g_cfg_owner = 0;
	cyg_mutex_unlock(&g_cfg_mx);
}

static long grp_now(void)
{
	return (long)(cyg_current_time() / 100);
}

static int grp_get(const char *name, char *val, int size)
{
	int id = CFG_str2id((char *)name);
	val[0] = 0;
	if (!id)
		return -1;
	CFG_get_strn(id, val, size);
	return 0;
}

/* a value written as it is: CFG_set_str turns the text "null" into an empty value, so a
 * network called "null" or such a password would arrive empty on a member */
static int grp_set_id(int id, const char *val)
{
	if (CFG_ID_TYPE(id) == CFG_TYPE_STR)
		return CFG_set(id, (void *)val);
	return CFG_set_str(id, (char *)val);
}

/* the old values of the settings a package changes, restored if the package turns out to be
 * malformed halfway (CFG_commit does not undo CFG_set): newest first */
struct grp_undo {
	struct grp_undo *next;
	int id;
	char val[1];
};
static struct grp_undo *g_undo;
static int g_undo_on, g_undo_lost;

static int grp_set(const char *name, const char *val)
{
	int id = CFG_str2id((char *)name);
	if (!id)
		return -1;
	if (g_undo_on) {
		char old[CFG_STR_MAX_SZ + 1];
		struct grp_undo *u;
		old[0] = 0;
		CFG_get_str(id, old);
		u = malloc(sizeof *u + strlen(old));
		if (u) {
			u->id = id;
			strcpy(u->val, old);
			u->next = g_undo;
			g_undo = u;
		} else
			g_undo_lost = 1;
	}
	return grp_set_id(id, val) < 0 ? -1 : 0;
}

/* restore (undo) or forget the old values; called with the lock held */
static void grp_undo_end(int undo)
{
	while (g_undo) {
		struct grp_undo *u = g_undo;
		g_undo = u->next;
		if (undo)
			grp_set_id(u->id, u->val);
		free(u);
	}
	if (undo && g_undo_lost)
		diag_printf("group: out of memory, a refused package may have left settings changed\n");
	g_undo_on = 0;
	g_undo_lost = 0;
}

/* 1 after a failed save: CFG_save clears the change count even then, so the next save must
 * write although nothing differs from the settings in RAM */
static int g_save_failed;

/* save what CFG_set changed (no flash write when nothing did, unless the last save failed);
 * called with the lock held */
static int grp_save(void)
{
	int rc;
	char k[65], sl[33];

	/* a key of the old protocol (KEY without SALT) is useless: it goes with a save that
	 * happens anyway, never with a flash write of its own */
	k[0] = sl[0] = 0;
	CFG_get_strn(CFG_SYS_GROUP_KEY, k, sizeof k);
	CFG_get_strn(CFG_SYS_GROUP_SALT, sl, sizeof sl);
	if (k[0] && !sl[0])
		CFG_set_str(CFG_SYS_GROUP_KEY, "");
	wipe(k, sizeof k);
	if (!CFG_commit(CFG_NO_EVENT) && !g_save_failed)
		return 0;
	rc = CFG_save_user();
	g_save_failed = rc != 0;
	return rc;
}

static void grp_mac(unsigned char mac[6])
{
	char *m = net_get_maca(LAN_NAME);
	if (m)
		memcpy(mac, m, 6);
	else
		memset(mac, 0, 6);
}

static void grp_cl_lock(void)
{
	if (g_cl_mx_ok)
		cyg_mutex_lock(&g_cl_mx);
}

static void grp_cl_unlock(void)
{
	if (g_cl_mx_ok)
		cyg_mutex_unlock(&g_cl_mx);
}

/* the client lists of the other nodes are dropped and their memory freed */
static void grp_cl_forget(void)
{
	grp_cl_lock();
	group_clients_clear(&g_cl);
	g_cl_since = 0;
	grp_cl_unlock();
}

/* another role or key: the devices heard and their lists belong to the old one */
static void grp_peers_forget(void)
{
	grp_cl_lock();
	memset(g_peers, 0, sizeof g_peers);
	grp_cl_unlock();
	grp_cl_forget();
}

/* the Wi-Fi clients of this node, with name and IP as the clients page finds them; -1 if
 * there is no memory */
static int grp_cl_local(struct group_list *l)
{
	static const int ssid_ids[GROUP_NET_MAX] = { CFG_WLN_SSID1, CFG_WLN_SSID2, CFG_WLN_SSID3, CFG_WLN_SSID4,
						     CFG_WLN_SSID5, CFG_WLN_SSID6, CFG_WLN_SSID7 };
	extern void netarp_get_one_by_mac(unsigned int *adr, char *buf);
	cyg_netdevtab_entry_t *t;
	struct wifi_ui_client *c;
	int i, n = 0;

	memset(l, 0, sizeof *l);
	c = malloc(sizeof(*c) * WIFI_UI_MAX_CLIENTS);
	if (!c)
		return -1;
	for (t = &__NETDEVTAB__[0]; t != &__NETDEVTAB_END__; t++) {
		struct eth_drv_sc *sc = (struct eth_drv_sc *)t->device_instance;
		if (!strcmp(sc->dev_name, "ra0")) {
			n = WIFI_UI_CLIENT_LIST ? wifi_ui_get_clients(sc, c, WIFI_UI_MAX_CLIENTS) : 0;
			break;
		}
	}
	for (i = 0; i < n && l->n < GROUP_CL_MAX; i++) {
		struct group_client *o;
		unsigned int ip = 0;
		int net = c[i].apidx + 1;

		if (net < 1 || net > GROUP_NET_MAX)
			continue;
		o = &l->client[l->n++];
		memcpy(o->mac, c[i].mac, 6);
		o->net = (unsigned char)net;
		o->rssi = c[i].rssi;
		o->connected = c[i].connected;
		o->idle = (unsigned short)(c[i].idle > 65535 ? 65535 : c[i].idle);
		if (!l->ssid[net - 1][0])
			CFG_get_strn(ssid_ids[net - 1], l->ssid[net - 1], sizeof l->ssid[0]);
		if ((dhcp_snoop_lookup(c[i].mac, &ip, o->name, sizeof o->name) || !ip) && WIFI_UI_ARP_LOOKUP) {
			unsigned int arp_ip = 0;
			char mac[6];

			memcpy(mac, c[i].mac, 6);
			netarp_get_one_by_mac(&arp_ip, mac);
			if (arp_ip)
				ip = arp_ip;
		}
		memcpy(o->ip, &ip, 4);	/* network byte order */
	}
	free(c);
	return 0;
}

static long grp_cl_since(long now)
{
	extern int rt28xx_apcli_connected(struct eth_drv_sc *net_dev);
	extern int rt28xx_apcli_auth_pending(struct eth_drv_sc *net_dev);
	cyg_netdevtab_entry_t *t;
	char v[8];
	int wifi, up = 0;

	v[0] = 0;
	CFG_get_strn(CFG_WLN_ApCliEnable, v, sizeof v);
	wifi = atoi(v) != 0;
	for (t = &__NETDEVTAB__[0]; wifi && t != &__NETDEVTAB_END__; t++) {
		struct eth_drv_sc *sc = (struct eth_drv_sc *)t->device_instance;

		/* associated, and the keys exchanged */
		if (!strcmp(sc->dev_name, "ra0"))
			up = rt28xx_apcli_auth_pending(sc) <= 0 && rt28xx_apcli_connected(sc) == 1;
	}
	return group_clients_since(g_cl_since, now, wifi, up);
}

struct group_snapshot *group_snapshot_get(void)
{
	struct group_list *local = malloc(sizeof *local);
	struct group_snapshot *v;
	unsigned char mac[6];
	char name[33], role[32];
	long now, since;
	int active, off;

	if (!local || grp_cl_local(local)) {
		free(local);
		return NULL;
	}
	grp_mac(mac);
	name[0] = 0;
	CFG_get_strn(CFG_SYS_MDNS_NAME, name, sizeof name);
	/* the configured role: g_role is not loaded if the thread could not start */
	role[0] = 0;
	CFG_get_strn(CFG_SYS_GROUP_ROLE, role, sizeof role);
	off = !role[0] || !strcmp(role, "off");
	grp_cl_lock();
	active = g_started && g_role != GROUP_ROLE_OFF && g_have_key;
	now = grp_now();
	since = grp_cl_since(now);
	v = grp_cl_snapshot(&g_cl, active ? g_peers : NULL, mac, name, local, now, since ? now - since : 0, off);
	grp_cl_unlock();
	free(local);
	return v;
}

/* controller: what it shares, as stored now (parsed aside: other threads read g_set) */
static void grp_load_set(void)
{
	struct group_set g;
	char v[96];

	v[0] = 0;
	CFG_get_strn(CFG_SYS_GROUP_SET, v, sizeof v);
	if (group_set_parse(v, &g))
		group_set_parse("", &g);
	g_set = g;
}

/* member: what it accepts, as stored now */
static void grp_load_accept(void)
{
	struct group_set g;
	char v[96];

	v[0] = 0;
	CFG_get_strn(CFG_SYS_GROUP_ACCEPT, v, sizeof v);
	if (group_accept_parse(v, &g))
		group_accept_parse("", &g);
	g_accept = g;
}

static void grp_load_cfg(void)
{
	char v[96], k[65], s[33];

	v[0] = 0;
	CFG_get_strn(CFG_SYS_GROUP_ROLE, v, sizeof v);
	g_role = !strcmp(v, "controller") ? GROUP_ROLE_CONTROLLER : !strcmp(v, "member") ? GROUP_ROLE_MEMBER : GROUP_ROLE_OFF;
	/* a key is valid with its salt: a key without one (LVG2, or a save cut short) is not */
	k[0] = s[0] = 0;
	CFG_get_strn(CFG_SYS_GROUP_KEY, k, sizeof k);
	CFG_get_strn(CFG_SYS_GROUP_SALT, s, sizeof s);
	g_have_key = strlen(k) == 64 && !grp_unhex(g_key, 32, k) && strlen(s) == 32 && !grp_unhex(g_salt, GROUP_SALT_LEN, s);
	wipe(k, sizeof k);
	if (g_have_key) {
		group_gid(g_key, g_gid);
	} else {
		/* no valid key (also a key without its salt): none stays in RAM */
		wipe(g_key, sizeof g_key);
		wipe(g_gid, sizeof g_gid);
		wipe(g_salt, sizeof g_salt);
	}
	if (g_role == GROUP_ROLE_CONTROLLER) {
		grp_load_set();
	} else {
		v[0] = 0;
		CFG_get_strn(CFG_SYS_GROUP_MANAGED, v, sizeof v);
		g_have_set = v[0] && !group_set_parse(v, &g_set);
		if (!g_have_set)
			g_set.cats = g_set.nets = 0;
	}
	grp_load_accept();
	v[0] = 0;
	CFG_get_strn(CFG_SYS_GROUP_GEN, v, sizeof v);
	group_gen_parse(v, &g_gen, g_ctl_hash, g_ref);
}

/* the package of this node's settings now, into buf (GROUP_BLOB_MAX); length or -1 */
static int grp_package(char *buf)
{
	return group_build(&g_set, grp_get, buf, GROUP_BLOB_MAX);
}

/* digest of what a member needs to stay connected to the shared networks */
static void grp_wifi_digest(unsigned char out[16])
{
	static const char *const lists_name[] = { "WLN_AuthMode", "WLN_EncrypType" };
	static const char *const pad[] = { "OPEN", "NONE" };
	char lists[2][256], name[16], buf[16 + 2 * 260 + 2 * 32];
	int n, i;

	memset(out, 0, 16);
	if (!(g_set.cats & GROUP_C_WIFI))
		return;
	for (i = 0; i < 2; i++)
		if (grp_get(lists_name[i], lists[i], sizeof lists[i]) < 0)
			lists[i][0] = 0;
	for (n = 1; n <= GROUP_NET_MAX; n++) {
		int len = 16;

		if (!(g_set.nets & (1u << (n - 1))))
			continue;
		memcpy(buf, out, 16);
		for (i = 0; i < 2; i++) {
			char val[260];

			sprintf(name, i ? "WLN_WPAPSK%d" : "WLN_SSID%d", n);
			if (grp_get(name, val, sizeof val) < 0)
				val[0] = 0;
			len += snprintf(buf + len, sizeof buf - len, "%s\n", val);
		}
		for (i = 0; i < 2; i++) {
			char item[32];

			grp_item(item, sizeof item, lists[i], n - 1, pad[i]);
			len += snprintf(buf + len, sizeof buf - len, "%s\n", item);
		}
		group_hash(buf, len, out);
	}
}

/* controller, called with the settings lock held. save 0: a change about to be saved, which
 * arms the wait when it renames a shared network or changes its password or security */
static void grp_wait_track(int save)
{
	static unsigned char armed[16];		/* what the running wait was started for */
	unsigned char d[16];

	grp_wifi_digest(d);
	if (!g_have_wifi_ref || (save && !g_wait_until && !cfg_user_unsaved)) {
		memcpy(g_wifi_ref, d, 16);
		g_have_wifi_ref = 1;
	} else if (!save && memcmp(g_wifi_ref, d, 16) && (!g_wait_until || memcmp(armed, d, 16))) {
		/* the reference stays old while waiting: without armed, a later save that leaves
		 * the shared networks as they are would extend the wait */
		memcpy(armed, d, 16);
		g_wait_until = grp_now() + GROUP_REBOOT_WAIT_S;
		g_ann_now = 1;		/* goes out as soon as the change is saved */
	}
}

/* the shared Wi-Fi networks, bit 0: network 1 */
unsigned group_shared_nets(void)
{
	return (g_set.cats & GROUP_C_WIFI) ? g_set.nets : 0;
}

/* controller: seconds the restart still waits, 0 when no member is left to wait for. Every
 * active member with a Wi-Fi uplink counts until it announces the new package */
int group_wait_left(void)
{
	long now = grp_now();
	int i;

	if (!g_wait_until || now >= g_wait_until || g_role != GROUP_ROLE_CONTROLLER)
		return 0;
	for (i = 0; i < GROUP_PEERS; i++) {
		struct grp_peer *p = group_peer_best(g_peers[i], now);

		if (p && grp_path_fresh(p, now) && p->a.role == GROUP_ROLE_MEMBER && p->a.uplink == 2
		    && memcmp(p->a.hash, g_hash, 16))
			return (int)(g_wait_until - now);
	}
	return 0;
}

/* restart after a settings change: at once, or from the group thread when the members are done */
void group_reboot(void)
{
	int left = g_started ? group_wait_left() : 0;

	if (left) {
		g_reboot_wanted = 1;
		diag_printf("group: restart waits for the members (at most %d s)\n", left);
		return;
	}
	g_wait_until = 0;
	mon_snd_cmd(MON_CMD_REBOOT);
}

static void grp_wait_tick(long now)
{
	if (g_reboot_wanted && !group_wait_left()) {
		g_reboot_wanted = 0;
		g_wait_until = 0;
		mon_snd_cmd(MON_CMD_REBOOT);
	} else if (g_wait_until && now >= g_wait_until)
		g_wait_until = 0;
}

/* a change being applied holds back announcements and transfers, except while it waits for
 * the members (the settings are saved by then, or cfg_user_unsaved still holds them back) */
static int grp_busy(void)
{
	return wifi_ui_is_busy() && !g_wait_until;
}

/* controller: a new generation when the package changed; member: the hash of its accepted part */
/* the package in buf (its length; -1 when none is built) and its hash; a controller
 * publishes a new generation when the package changed. save 0: the new generation is only
 * set (CFG_set), the caller saves it together with its own change (group_cfg_precommit) */
static int grp_refresh2(char *buf, int save)
{
	unsigned char h[16], stored[16];
	unsigned long gen;
	char v[100];
	int n;

	if (g_role == GROUP_ROLE_MEMBER && !g_have_set) {
		memset(g_hash, 0, 16);	/* nothing received yet */
		return -1;
	}
	/* the settings are read under the settings lock: a POST of the web server changes several
	 * of them one after the other, and the package must not be made from half of that (the
	 * lock is recursive, the generation is written under it below) */
	group_cfg_lock();
	n = grp_package(buf);
	if (n < 0) {
		group_cfg_unlock();
		g_state = "settings too large";
		return -1;
	}
	group_hash(buf, n, h);
	memcpy(g_hash, h, 16);
	if (g_role != GROUP_ROLE_CONTROLLER) {
		group_cfg_unlock();
		return n;
	}
	grp_wait_track(save);
	v[0] = 0;
	CFG_get_strn(CFG_SYS_GROUP_GEN, v, sizeof v);
	group_gen_parse(v, &gen, stored, NULL);
	if (!memcmp(stored, h, 16) && gen) {
		g_gen = gen;
		group_cfg_unlock();
		return n;
	}
	g_gen = gen + 1;
	group_gen_format(g_gen, h, NULL, v, sizeof v);
	CFG_set_str(CFG_SYS_GROUP_GEN, v);
	if (save && grp_save())
		diag_printf("group: saving the generation failed\n");
	group_cfg_unlock();
	snprintf(g_last, sizeof g_last, "generation %lu published", g_gen);
	diag_printf("group: generation %lu published\n", g_gen);
	return n;
}

static int grp_refresh(char *buf)
{
	return grp_refresh2(buf, 1);
}

/* Controller, called by the code that is about to save a settings change (web server POSTs, the
 * Wi-Fi worker), with the settings lock held: the new generation of the package is set now, so
 * the change and its generation go to the flash in one save. Without this the group thread
 * published the generation later with a second save (two erases of the settings sector for one
 * change). Nothing else is done here: no flash write, no network. If the package cannot be built
 * (no memory) the group thread publishes the generation later, as before. A new shared set being
 * saved counts too: the group thread reads it only after the save. */
void group_cfg_precommit(void)
{
	char *buf;
	char role[16];

	if (!g_started || g_role != GROUP_ROLE_CONTROLLER || !g_have_key)
		return;
	buf = malloc(GROUP_BLOB_MAX);
	if (!buf)
		return;
	role[0] = 0;
	CFG_get_strn(CFG_SYS_GROUP_ROLE, role, sizeof role);
	if (!strcmp(role, "controller")) {	/* a node that leaves keeps its set */
		struct group_set was = g_set;
		unsigned char d[16];
		int same;

		/* with the old set: are the networks shared until now as the members have them?
		 * A restored backup can change the set and a password in one save */
		grp_wifi_digest(d);
		same = g_have_wifi_ref && !memcmp(d, g_wifi_ref, 16);
		grp_load_set();
		/* only other networks shared, no new password: nothing to wait for */
		if (same && (was.cats != g_set.cats || was.nets != g_set.nets))
			g_have_wifi_ref = 0;
	}
	grp_refresh2(buf, 0);
	free(buf);
}

static int grp_local_changed(void)
{
	return g_role == GROUP_ROLE_MEMBER && g_have_set && memcmp(g_hash, g_ref, 16);
}

/* ---- the passphrase: from the web server to a key (all but group_set_pass in the group thread) ---- */

void group_set_pass(const char *pass)
{
	size_t n = strlen(pass);

	if (n > GROUP_PASS_MAX)
		n = GROUP_PASS_MAX;
	cyg_scheduler_lock();
	wipe(g_pend, sizeof g_pend);
	memcpy(g_pend, pass, n);
	g_pend_on = 1;
	g_wake = 1;		/* the role it belongs to is read before it is taken */
	cyg_scheduler_unlock();
	group_wake();
	if (!g_started) {	/* no thread to take it */
		cyg_scheduler_lock();
		wipe(g_pend, sizeof g_pend);
		g_pend_on = 0;
		cyg_scheduler_unlock();
	}
}

/* the thread's copy goes, whatever the reason */
static void grp_pass_end(void)
{
	wipe(g_pass, sizeof g_pass);
	g_pass_on = 0;
}

static int grp_pass_take(void)
{
	int got = 0;

	cyg_scheduler_lock();
	if (g_pend_on && !g_wake) {	/* a wake: the saved role is not read yet */
		memcpy(g_pass, g_pend, sizeof g_pass);
		wipe(g_pend, sizeof g_pend);
		g_pend_on = 0;
		got = 1;
	}
	cyg_scheduler_unlock();
	return got;
}

/* one derivation, with its time in the log (GROUP_KDF_ITER is set from these times) */
static void grp_derive_timed(const unsigned char salt[GROUP_SALT_LEN], unsigned char key[32])
{
	cyg_tick_count_t t0 = cyg_current_time();

	group_key_derive(g_pass, salt, key);
	diag_printf("group: key derived in %u ms (%u iterations)\n", (unsigned)((cyg_current_time() - t0) * 10), (unsigned)GROUP_KDF_ITER);
}

/* key and salt saved (reset_gen: a member that changes group fetches that group's package at
 * once), then read back like at boot; the devices heard belong to the old key */
static void grp_key_store(const unsigned char key[32], const unsigned char salt[GROUP_SALT_LEN], int reset_gen)
{
	char kh[65], sh[33];

	grp_hex(kh, key, 32);
	grp_hex(sh, salt, GROUP_SALT_LEN);
	group_cfg_lock();
	CFG_set_str(CFG_SYS_GROUP_KEY, kh);
	CFG_set_str(CFG_SYS_GROUP_SALT, sh);
	if (reset_gen)
		CFG_set_str(CFG_SYS_GROUP_GEN, "");
	if (grp_save())
		diag_printf("group: saving the key failed\n");
	group_cfg_unlock();
	wipe(kh, sizeof kh);
	grp_load_cfg();
	grp_peers_forget();
	g_other_at = 0;
}

/* controller: the key of the passphrase. The same passphrase again (key made from it with the
 * saved salt equals the saved key) changes nothing, so the members are not lost; another one
 * gets a new salt, a new key and so a new group id. 1 if the key changed. */
static int grp_controller_key(void)
{
	unsigned char salt[GROUP_SALT_LEN], key[32];
	int changed = 0;

	g_join_res = GRP_J_DERIVING;
	g_state = "deriving the group key";
	if (g_have_key) {
		grp_derive_timed(g_salt, key);
		if (!memcmp(key, g_key, 32)) {
			wipe(key, sizeof key);
			g_join_res = GRP_J_NONE;
			snprintf(g_last, sizeof g_last, "passphrase unchanged: the key and salt are kept");
			diag_printf("group: passphrase unchanged, the key and salt are kept\n");
			return 0;
		}
	}
	if (x_getrandom(salt, sizeof salt) < 0) {
		wipe(key, sizeof key);
		g_join_res = GRP_J_ERROR;
		snprintf(g_last, sizeof g_last, "no random numbers yet: the passphrase was not used, save again");
		diag_printf("group: no random numbers yet, the passphrase was not used\n");
		return 0;
	}
	grp_derive_timed(salt, key);
	grp_key_store(key, salt, 0);
	changed = 1;
	wipe(key, sizeof key);
	g_join_res = GRP_J_NONE;
	snprintf(g_last, sizeof g_last, "new salt and key made from the passphrase");
	diag_printf("group: new salt and key saved\n");
	return changed;
}

/* member: the search is over or the passphrase opened a group; 1 if the key changed */
static int grp_search_step(long now)
{
	unsigned char key[32], gid[8];
	int i, changed = 0;

	if (now >= g_pass_until) {
		int n = g_join_n;
		g_join_res = n ? GRP_J_NOMATCH : GRP_J_NOGROUP;
		g_join_res_at = now ? now : 1;
		if (n)
			snprintf(g_last, sizeof g_last, "no group matches this passphrase (heard %d group%s)", n, n > 1 ? "s" : "");
		else
			snprintf(g_last, sizeof g_last, "no group heard");
		diag_printf("group: %s\n", g_last);
		grp_pass_end();
		return 0;
	}
	/* the pairs heard most often first: the real controller announces every 10 s, an
	 * invented one is usually heard once */
	i = group_join_next(g_join, g_join_n);
	if (i < 0)
		return 0;
	g_join[i].done = 1;
	grp_derive_timed(g_join[i].salt, key);
	group_gid(key, gid);
	if (!memcmp(gid, g_join[i].gid, 8)) {
		if (g_have_key && !memcmp(g_join[i].salt, g_salt, GROUP_SALT_LEN) && !memcmp(gid, g_gid, 8)) {
			snprintf(g_last, sizeof g_last, "passphrase confirmed: it opens the group of this device");
			diag_printf("group: passphrase confirmed, it opens the group already joined\n");
		} else {
			grp_key_store(key, g_join[i].salt, 1);
			changed = 1;
			snprintf(g_last, sizeof g_last, "joined the group of this passphrase");
			diag_printf("group: joined the group %02x%02x%02x%02x\n", gid[0], gid[1], gid[2], gid[3]);
		}
		g_join_res = GRP_J_NONE;
		grp_pass_end();
	}
	wipe(key, sizeof key);
	return changed;
}

/* each turn of the group thread: a new passphrase starts the key (controller) or the search
 * (member); a search goes on, one group at a time. 1 if the key changed. */
static int grp_pass_tick(long now)
{
	if (grp_pass_take()) {
		int changed;

		g_join_n = 0;
		memset(g_join, 0, sizeof g_join);
		g_join_res = GRP_J_NONE;
		g_pass_on = 1;
		if (g_role == GROUP_ROLE_CONTROLLER) {
			changed = grp_controller_key();
			grp_pass_end();
			return changed;
		}
		if (g_role != GROUP_ROLE_MEMBER) {
			grp_pass_end();
			return 0;
		}
		g_pass_until = now + GROUP_JOIN_S;
		g_join_res = GRP_J_SEARCHING;
		snprintf(g_last, sizeof g_last, "searching for the group this passphrase opens");
		diag_printf("group: searching for the group of this passphrase (up to %d s)\n", GROUP_JOIN_S);
		return 0;
	}
	if (!g_pass_on)
		return 0;
	if (g_role != GROUP_ROLE_MEMBER) {
		grp_pass_end();
		return 0;
	}
	return grp_search_step(now);
}

/* an LVG2 announcement: a device of the old protocol is on the LAN (one log line every 10 minutes) */
static void grp_old_protocol(long now)
{
	g_v2_at = now ? now : 1;
	if (!g_v2_logged || now - g_v2_logged >= 600) {
		g_v2_logged = now ? now : 1;
		diag_printf("group: LVG2 announcement heard: a device with the old group protocol is on the LAN, update every device of the group to firmware %s or later\n",
			    SYS_INTERNEL_VER_STR);
	}
}

/* this device as its announcement says it (no command MAC): for the announcement and the page */
static void grp_self_info(struct group_announce *a)
{
	struct mallinfo mi;
	unsigned int m1, m5, m15;
	int rssi, rate, clients, channel;
	char v[64];

	memset(a, 0, sizeof *a);
	a->role = (unsigned char)g_role;
	v[0] = 0;
	CFG_get_strn(CFG_WLN_ApCliEnable, v, sizeof v);
	a->uplink = atoi(v) ? 2 : 1;
	a->gen = g_gen;
	memcpy(a->hash, g_role == GROUP_ROLE_MEMBER ? g_ctl_hash : g_hash, 16);
	grp_mac(a->mac);
	a->uptime = (unsigned long)grp_now();
	CFG_get_strn(CFG_SYS_MDNS_NAME, a->name, sizeof a->name);
	snprintf(a->fw, sizeof a->fw, "%s", SYS_INTERNEL_VER_STR);
	if (g_role == GROUP_ROLE_MEMBER) {
		a->accept_cats = (unsigned char)g_accept.cats;
		a->accept_nets = (unsigned char)g_accept.nets;
		a->flags = (grp_local_changed() ? GROUP_F_LOCAL : 0) | (g_gap ? GROUP_F_GAP : 0)
			| (g_err ? GROUP_F_ERROR : 0) | (!g_accept.cats ? GROUP_F_PAUSED : 0);
	}
	health_group_inputs(&rssi, &rate, &clients, &channel);
	if (!channel) {
		v[0] = 0;
		CFG_get_strn(CFG_WLN_Channel, v, sizeof v);
		channel = atoi(v);
	}
	a->rssi = (signed char)rssi;
	a->rate = (unsigned short)(rate > 65535 ? 65535 : rate);
	a->clients = (unsigned char)(clients > 255 ? 255 : clients);
	a->channel = (unsigned char)channel;
	cpuload_averages(&m1, &m5, &m15);
	a->cpu = (unsigned char)(m1 / 10 > 100 ? 100 : m1 / 10);
	mi = mallinfo();
	a->mem_kb = (unsigned short)(mi.fordblks / 1024 > 65535 ? 65535 : mi.fordblks / 1024);
}

static void grp_announce(int s)
{
	struct group_announce a;
	struct sockaddr_in to;
	unsigned char out[GROUP_ANN_LEN], nonce[12];

	grp_self_info(&a);
	/* the controller restarts once it sees its hash: not before the package is in the flash */
	if (g_role == GROUP_ROLE_MEMBER && g_retry.pending)
		memset(a.hash, 0, 16);
	if (g_role != GROUP_ROLE_MEMBER) {
		int i;
		cyg_scheduler_lock();	/* g_cmds is also written by httpd (group_command) */
		i = group_cmd_pick(g_cmds, GROUP_PEERS, g_cmd_last, grp_now());
		if (i >= 0) {
			memcpy(a.cmd_mac, g_cmds[i].mac, 6);
			g_cmd_last = i;
		}
		cyg_scheduler_unlock();
	}
	if (x_getrandom(nonce, sizeof nonce) < 0)
		return;
	group_announce_seal(g_key, g_gid, g_salt, nonce, &a, out);
	memset(&to, 0, sizeof to);
	to.sin_len = sizeof to;
	to.sin_family = AF_INET;
	to.sin_port = htons(GROUP_PORT);
	/* the LAN of network 1 only, not every interface */
	to.sin_addr.s_addr = SYS_lan_brstip ? SYS_lan_brstip : INADDR_BROADCAST;
	sendto(s, out, sizeof out, 0, (struct sockaddr *)&to, sizeof to);
}

static void grp_heard(const unsigned char *in, int n, unsigned long ip)
{
	struct group_announce a;
	unsigned char mac[6], gid[8], salt[GROUP_SALT_LEN];
	int joined;
	long now = grp_now();

	if (group_is_v2_announce(in, n)) {
		grp_old_protocol(now);
		return;
	}
	if (group_announce_head(in, n, gid, salt))
		return;
	/* a member searching for its group: each group heard is a candidate for the passphrase
	 * (at most GROUP_JOIN_MAX, each derived once by the thread, never here) */
	if (g_pass_on && g_role == GROUP_ROLE_MEMBER)
		group_join_offer(g_join, &g_join_n, salt, gid);
	if (!g_have_key)
		return;
	/* in normal running only the group's own salt and id are opened: any other announcement
	 * costs no derivation, it is only noted for the page */
	if (memcmp(salt, g_salt, GROUP_SALT_LEN) || memcmp(gid, g_gid, 8)) {
		g_other_at = now ? now : 1;
		return;
	}
	if (group_announce_open(g_key, g_gid, g_salt, in, n, &a))
		return;
	grp_mac(mac);
	if (!memcmp(a.mac, mac, 6))
		return;		/* our own broadcast */
	grp_cl_lock();
	group_peer_heard(g_peers, &a, ip, now, &joined);
	grp_cl_unlock();
	if (joined) {
		char who[GROUP_LOG_LABEL];

		group_log_label(a.name, a.mac, who, sizeof who);
		diag_printf("group: %s %s joined\n", a.role == GROUP_ROLE_CONTROLLER ? "controller" : "member", who);
	}
}

static void grp_cl_sendto(void *ctx, const unsigned char *out, int n)
{
	struct sockaddr_in to;

	memset(&to, 0, sizeof to);
	to.sin_len = sizeof to;
	to.sin_family = AF_INET;
	to.sin_port = htons(GROUP_PORT);
	to.sin_addr.s_addr = SYS_lan_brstip ? SYS_lan_brstip : INADDR_BROADCAST;
	sendto(*(int *)ctx, out, n, 0, (struct sockaddr *)&to, sizeof to);
}

/* the list of this node to the group, also with no client and while paused */
static void grp_cl_announce(int s, long now)
{
	static unsigned char boot[4];
	static int have_boot;
	static unsigned long seq;
	struct group_chead h;
	struct {
		struct group_list list;
		unsigned char out[GROUP_CL_LEN_MAX];
	} *b;

	if (!have_boot) {
		if (x_getrandom(boot, sizeof boot) < 0)
			return;
		have_boot = 1;
	}
	b = malloc(sizeof *b);
	if (b && !grp_cl_local(&b->list)) {
		memset(&h, 0, sizeof h);
		grp_mac(h.mac);
		h.boot = get32(boot);
		h.seq = seq++;
		grp_cl_send(&g_cl, g_key, g_gid, &h, &b->list, now, x_getrandom, grp_cl_sendto, &s, b->out);
	}
	free(b);
}

static void grp_cl_input(unsigned char *in, int n)
{
	unsigned char mac[6];

	if (!g_have_key)
		return;
	grp_mac(mac);
	grp_cl_lock();
	grp_cl_heard(&g_cl, g_peers, g_key, g_gid, in, n, mac, grp_now());
	grp_cl_unlock();
}

static struct grp_peer *grp_controller(int *count)
{
	return group_peer_controller(g_peers, grp_now(), count);
}

/* n bytes before the tick deadline: SO_RCVTIMEO bounds each recv only, and a peer sending
 * one byte at a time could hold the group thread (no announcements) for minutes */
static int grp_read_all(int s, unsigned char *b, int n, cyg_tick_count_t deadline)
{
	int got = 0;
	while (got < n) {
		int k;
		if (cyg_current_time() > deadline)
			return -1;
		k = recv(s, b + got, n - got, 0);
		if (k <= 0)
			return -1;
		got += k;
	}
	return 0;
}

static int grp_write_all(int s, const unsigned char *b, int n)
{
	while (n > 0) {
		int k = send(s, b, n, 0);
		if (k <= 0)
			return -1;
		b += k;
		n -= k;
	}
	return 0;
}

/* controller: the reply to a member, whole by the deadline or not at all. Non-blocking: a
 * blocking send with SO_SNDTIMEO keeps going as long as the reader takes a few bytes a
 * second, and the group thread (announcements, other members) would wait for it. */
static int grp_write_by(int s, const unsigned char *b, int n, cyg_tick_count_t deadline)
{
	int on = 1, off = 0, rc = 0;

	ioctl(s, FIONBIO, &on);
	while (n > 0) {
		int k;
		if (cyg_current_time() > deadline) {
			rc = -1;
			break;
		}
		k = send(s, b, n, 0);
		if (k > 0) {
			b += k;
			n -= k;
		} else if (k < 0 && errno == EWOULDBLOCK) {
			fd_set w;
			struct timeval tv;
			FD_ZERO(&w);
			FD_SET(s, &w);
			tv.tv_sec = 0;
			tv.tv_usec = 100000;
			select(s + 1, 0, &w, 0, &tv);
		} else {
			rc = -1;
			break;
		}
	}
	ioctl(s, FIONBIO, &off);
	return rc;
}

static void grp_timeouts(int s, int sec)
{
	struct timeval tv;
	tv.tv_sec = sec;
	tv.tv_usec = 0;
	setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
	setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
}

/* only the LAN of network 1 talks to the group: never the Internet side in NAT modes */
static int grp_on_lan(unsigned int ip)
{
	return group_on_lan(ip, SYS_lan_ip, SYS_lan_mask);
}

static const char *grp_cmd_name(int cmd)
{
	return cmd == GROUP_CMD_IDENTIFY ? "identify" : cmd == GROUP_CMD_SYNC ? "sync" : cmd == GROUP_CMD_RESTART ? "restart" : "none";
}

/* the name announced by the device with this MAC, or NULL */
static const char *grp_peer_name(const unsigned char mac[6])
{
	struct grp_peer *row = group_peer_row(g_peers, mac);

	return row ? group_peer_best(row, grp_now())->a.name : NULL;
}

/* the announced name, else the MAC */
static void grp_who(const unsigned char mac[6], char *out, int size)
{
	group_label(grp_peer_name(mac), mac, out, size);
}

/* controller: the command waiting for mac (GROUP_CMD_NONE if none), copied under the lock. The request names the
 * MAC without proof, so the command goes only to the address that member announces from
 * (its announcements are sealed): another host of the LAN cannot fetch and so drop it.
 * Expired commands are cleared on the way. */
static int grp_cmd_find(const unsigned char mac[6], unsigned long ip)
{
	long now = grp_now();
	int i, k, cmd = GROUP_CMD_NONE;

	cyg_scheduler_lock();	/* g_cmds is also written by httpd (group_command) */
	for (i = 0; i < GROUP_PEERS; i++)
		if (g_cmds[i].cmd && !memcmp(g_cmds[i].mac, mac, 6)) {
			if (now - g_cmds[i].at > GROUP_CMD_AGE_S) {
				g_cmds[i].cmd = GROUP_CMD_NONE;
				continue;
			}
			struct grp_peer *row = group_peer_row(g_peers, mac);
			for (k = 0; row && k < GROUP_PATHS; k++)
				if (row[k].seen && row[k].ip == ip)
					cmd = g_cmds[i].cmd;
		}
	cyg_scheduler_unlock();
	return cmd;
}

/* controller: may this address have a package now? The request is not authenticated until
 * its bytes are read (the thread waits for them), so only a device that announced itself
 * (sealed, in the last GROUP_PEER_AGE_S seconds) is served, and each address once in
 * GROUP_SERVE_GAP_S seconds. A member announces before it asks (at once when it gets its
 * key, then every GROUP_ANNOUNCE_S); a refused or failed request is repeated by the member
 * after 5 s at the earliest (group_retry_wait). The time of the request is kept for every
 * entry of that address. */
static int grp_serve_allowed(unsigned long ip)
{
	long now = grp_now(), seen = 0, last = 0;
	struct grp_peer *p, *end = &g_peers[0][0] + GROUP_PEERS * GROUP_PATHS;
	int ok;

	for (p = &g_peers[0][0]; p < end; p++) {
		if (!p->seen || p->ip != ip)
			continue;
		if (p->seen > seen)
			seen = p->seen;
		if (p->served > last)
			last = p->served;
	}
	ok = group_serve_ok(now, seen, GROUP_PEER_AGE_S, last, GROUP_SERVE_GAP_S);
	if (ok)
		for (p = &g_peers[0][0]; p < end; p++)
			if (p->seen && p->ip == ip)
				p->served = now ? now : 1;
	return ok;
}

/* controller: the member asked from this address, so it is the one to list */
static void grp_serve_proven(const unsigned char mac[6], unsigned long ip)
{
	struct grp_peer *row = group_peer_row(g_peers, mac);
	int k;

	for (k = 0; row && k < GROUP_PATHS; k++)
		if (row[k].seen && row[k].ip == ip)
			group_peer_result(&row[k], 1);
}


/* controller: answer one transfer request */
static void grp_serve(int ls, char *buf)
{
	struct sockaddr_in from;
	unsigned char req[GROUP_REQ_LEN], nonce_m[16], nonce[12], mac[6];
	char who[33], who_log[GROUP_LOG_LABEL];
	socklen_t fl = sizeof from;
	int s, n, i, cmd;

	s = accept(ls, (struct sockaddr *)&from, &fl);
	if (s < 0)
		return;
	if (!grp_on_lan(from.sin_addr.s_addr) || !grp_serve_allowed(from.sin_addr.s_addr)) {
		close(s);
		return;
	}
	grp_timeouts(s, 1);
	/* the member writes the request as soon as it is connected: 1.5 s is plenty */
	if (grp_read_all(s, req, sizeof req, cyg_current_time() + 150) || group_request_check(g_gid, req, sizeof req, nonce_m, mac)) {
		close(s);
		return;
	}
	grp_serve_proven(mac, from.sin_addr.s_addr);
	/* the generation that goes with the package sent, and the package itself (built once) */
	n = grp_refresh(buf);
	/* a change not saved (yet, or because the save failed): its generation is only in RAM, the
	 * member asks again. Checked after grp_refresh, which waits for the POST making the change */
	if (!group_publish_ok(grp_busy(), cfg_user_unsaved)) {
		close(s);
		return;
	}
	if (n >= 0)
		memmove(buf + GROUP_REPLY_HDR + 5, buf, n);
	if (n >= 0 && x_getrandom(nonce, sizeof nonce) >= 0) {
		cmd = grp_cmd_find(mac, from.sin_addr.s_addr);
		/* sealed in place: the package already sits where the payload goes */
		n = group_reply_seal(g_key, g_gid, nonce, nonce_m, g_gen, cmd, buf + GROUP_REPLY_HDR + 5, n, (unsigned char *)buf);
		/* 5 s for the whole reply; the command stays until a reply carrying it went out */
		if (!grp_write_by(s, (unsigned char *)buf, n, cyg_current_time() + 500) && cmd) {
			cyg_scheduler_lock();
			for (i = 0; i < GROUP_PEERS; i++)
				if (g_cmds[i].cmd == cmd && !memcmp(g_cmds[i].mac, mac, 6)) {
					g_cmds[i].cmd = GROUP_CMD_NONE;
					g_cmds[i].taken = 1;
				}
			cyg_scheduler_unlock();
			grp_who(mac, who, sizeof who);
			snprintf(g_last, sizeof g_last, "%s sent to %s", grp_cmd_name(cmd), who);
			group_log_label(grp_peer_name(mac), mac, who_log, sizeof who_log);
			diag_printf("group: %s sent to %s\n", grp_cmd_name(cmd), who_log);
		}
	}
	close(s);
}

/* TCP connection with a connect deadline; -1 on failure */
static int grp_connect(unsigned long ip)
{
	struct sockaddr_in to;
	struct timeval tv;
	fd_set w;
	int s, on = 1, off = 0, err = 0;
	socklen_t el = sizeof err;

	s = socket(AF_INET, SOCK_STREAM, 0);
	if (s < 0)
		return -1;
	memset(&to, 0, sizeof to);
	to.sin_len = sizeof to;
	to.sin_family = AF_INET;
	to.sin_port = htons(GROUP_PORT);
	to.sin_addr.s_addr = ip;
	ioctl(s, FIONBIO, &on);
	if (connect(s, (struct sockaddr *)&to, sizeof to) < 0 && errno != EINPROGRESS) {
		close(s);
		return -1;
	}
	FD_ZERO(&w);
	FD_SET(s, &w);
	tv.tv_sec = 3;
	tv.tv_usec = 0;
	if (select(s + 1, 0, &w, 0, &tv) <= 0 || getsockopt(s, SOL_SOCKET, SO_ERROR, &err, &el) < 0 || err) {
		close(s);
		return -1;
	}
	ioctl(s, FIONBIO, &off);
	grp_timeouts(s, 5);
	return s;
}

/* member: a command found in the controller's reply */
static void grp_run_cmd(int cmd)
{
	unsigned char rnd = 0;

	switch (cmd) {
	case GROUP_CMD_IDENTIFY:
		g_ident_until = grp_now() + GROUP_IDENTIFY_S;
		diag_printf("group: identify (LEDs blinking for %d s)\n", GROUP_IDENTIFY_S);
		break;
	case GROUP_CMD_SYNC:
		diag_printf("group: sync now, asked by the controller\n");
		break;
	case GROUP_CMD_RESTART:
		x_getrandom(&rnd, 1);
		if (!g_reboot_at)
			g_reboot_at = grp_now() + 3 + rnd % 3;
		diag_printf("group: restart, asked by the controller\n");
		break;
	default:
		return;
	}
	snprintf(g_last + strlen(g_last), sizeof g_last - strlen(g_last), "; %s asked by the controller", grp_cmd_name(cmd));
}

static int grp_restart_when(void)
{
	char v[96];

	v[0] = 0;
	CFG_get_strn(CFG_SYS_GROUP_RESTART, v, sizeof v);
	return group_restart_when(v);
}

/* member: restart for the Wi-Fi networks, not every member at the same moment */
static void grp_restart_soon(void)
{
	unsigned char rnd = 0;

	x_getrandom(&rnd, 1);
	g_reboot_at = grp_now() + 5 + rnd % 26;
}

/* member: Wi-Fi networks change at boot. The restart can be left for later only when nothing
 * but names, passwords and security of networks that are on changed (GROUP_C_NOWAIT): the
 * running firmware applies on/off, schedules and firewall rules from the new settings. A
 * followed uplink cannot wait either: the device upstream has the new password */
static void grp_wifi_restart(unsigned changed)
{
	if (!(changed & (GROUP_C_UPLINK | GROUP_C_NOWAIT)) && grp_restart_when() != GROUP_RESTART_NOW) {
		g_restart_pending = 1;
		return;
	}
	grp_restart_soon();
}

/* a network switched on or off while changes wait would go on air with the old values */
void group_restart_if_pending(void)
{
	if (!g_restart_pending || g_reboot_at)
		return;
	grp_restart_soon();
	diag_printf("group: restarting for the pending Wi-Fi changes\n");
}

/* member: the option was set back to "at once" while changes were waiting */
static void grp_restart_option(void)
{
	if (g_restart_pending != 1 || grp_restart_when() != GROUP_RESTART_NOW)
		return;
	g_restart_pending = 2;
	if (!g_reboot_at)
		grp_restart_soon();
	diag_printf("group: restarting for the pending Wi-Fi changes\n");
}

/* member: what the settings of an applied package need, once they are saved */
static void grp_after_save(unsigned changed)
{
	unsigned live = (changed & GROUP_C_LIVE) >> GROUP_C_LIVE_SHIFT;

	if (changed & GROUP_C_ADMIN) {
		/* the web server keeps its own copy of the credentials (user_config) */
		extern int HTTPD_reconf;
		HTTPD_reconf = 1;
	}
	if (changed & GROUP_C_CLIENTS) {
		wlan_apply_runtime();
		DHCPD_reservations_reload();	/* the fixed addresses are in the devices list */
		live &= ~LIVE_WIFI;
	}
	if (changed & GROUP_C_FW) fw_rules_reload();
	if (changed & GROUP_C_TIME) {
		sched_led_apply();
		btn_reload();
	}
	if ((changed & GROUP_C_NETOFF) && !(changed & GROUP_C_WIFI)) {
		wlan_apply_runtime();
		sched_net_apply();
		live &= ~(LIVE_WIFI | LIVE_SCHED);
	}
	if (changed & GROUP_C_WIFI)
		grp_wifi_restart(changed);
	else if (changed & GROUP_C_NETOFF)
		group_restart_if_pending();
	/* a new schedule could bring up a network whose new password waits for the restart */
	if ((live & LIVE_SCHED) && g_restart_pending) {
		group_restart_if_pending();
		live &= ~LIVE_SCHED;
	}
	/* nothing to apply before a restart that cannot wait */
	if (live && !(changed & (GROUP_C_UPLINK | GROUP_C_NOWAIT)))
		live_apply(live);
}

/* member: the stored role and key still allow the package fetched with g_key; called with the
 * lock held */
static int grp_still_member(void)
{
	char role[16], k[65];
	int ok;

	role[0] = k[0] = 0;
	CFG_get_strn(CFG_SYS_GROUP_ROLE, role, sizeof role);
	CFG_get_strn(CFG_SYS_GROUP_KEY, k, sizeof k);
	ok = group_still_member(role, k, g_key);
	wipe(k, sizeof k);
	return ok;
}

/* member: try again to save a pulled configuration, or take note that it is in the flash, and
 * then do what it needs. 1 when it has just been saved */
static int grp_save_retry(long now)
{
	int step = group_save_step(&g_retry, now, cfg_user_unsaved, wifi_ui_is_busy());
	unsigned changed;

	if (step == GROUP_SAVE_NONE)
		return 0;
	if (step == GROUP_SAVE_TRY) {
		int rc;
		group_cfg_lock();
		rc = grp_save();
		group_cfg_unlock();
		if (rc) {
			group_save_failed(&g_retry, grp_now());
			diag_printf("group: saving the settings failed again (retry %d of %d)\n", g_retry.tries, GROUP_SAVE_TRIES);
			return 0;
		}
		g_retry.pending = g_retry.tries = 0;
	}
	g_save_failed = 0;
	g_err = 0;
	changed = g_unsaved;
	g_unsaved = 0;
	g_ann_now = 1;		/* a controller may be waiting for it */
	diag_printf("group: settings of generation %lu saved\n", g_gen);
	grp_after_save(changed);
	snprintf(g_last, sizeof g_last, "generation %lu saved%s", g_gen,
		 !(changed & GROUP_C_WIFI) ? "" : g_reboot_at ? ", restarting" : ", restart pending");
	return 1;
}

/* member: fetch the package from the controller and apply it */
static void grp_pull(struct grp_peer *ctl, char *buf)
{
	struct group_apply_result r;
	struct in_addr ia;
	unsigned char req[GROUP_REQ_LEN], nonce_m[16], mac[6], ctl_hash[16];
	unsigned long gen;
	char *blob, v[96], g[100];
	int s, len, blen, cmd, n;
	cyg_tick_count_t until;

	ia.s_addr = ctl->ip;
	if (x_getrandom(nonce_m, sizeof nonce_m) < 0)
		return;
	s = grp_connect(ctl->ip);
	if (s < 0) {
		group_peer_result(ctl, 0);
		g_state = "controller not reachable";
		g_err = 1;
		snprintf(g_last, sizeof g_last, "controller %s not reachable on TCP %d", inet_ntoa(ia), GROUP_PORT);
		return;
	}
	grp_mac(mac);
	group_request(g_gid, nonce_m, mac, req);
	until = cyg_current_time() + 1000;	/* 10 s for the whole reply */
	if (grp_write_all(s, req, sizeof req) || grp_read_all(s, (unsigned char *)buf, GROUP_REPLY_HDR, until)
	    || (len = group_reply_len(g_gid, (unsigned char *)buf)) < 0
	    || grp_read_all(s, (unsigned char *)buf + GROUP_REPLY_HDR, len + 16, until)
	    || group_reply_open(g_key, g_gid, nonce_m, (unsigned char *)buf, GROUP_REPLY_HDR + len + 16, &gen, &cmd, &blob, &blen)) {
		close(s);
		group_peer_result(ctl, 0);
		g_state = "transfer failed";
		g_err = 1;
		snprintf(g_last, sizeof g_last, "transfer from %s failed", inet_ntoa(ia));
		diag_printf("group: transfer from %s failed\n", inet_ntoa(ia));
		return;
	}
	close(s);
	group_peer_result(ctl, 1);
	group_hash(blob, blen, ctl_hash);
	group_cfg_lock();
	if (!grp_still_member()) {
		group_cfg_unlock();
		g_err = 0;
		diag_printf("group: package of generation %lu dropped, the role or the key changed\n", gen);
		return;
	}
	/* a POST may have saved another ACCEPT during the transfer */
	grp_load_accept();
	g_undo_on = 1;
	if (group_apply(blob, blen, &g_accept, grp_get, grp_set, &r)) {
		/* nothing half-applied stays: the old values back, then no change pending for
		 * the next save (only the restored ones, equal to the flash) */
		grp_undo_end(1);
		CFG_commit(CFG_NO_EVENT);
		group_cfg_unlock();
		g_state = "package refused";
		g_err = 1;
		snprintf(g_last, sizeof g_last, "package of generation %lu refused (malformed)", gen);
		diag_printf("group: package of generation %lu refused\n", gen);
		grp_run_cmd(cmd);
		return;
	}
	if (r.changed & GROUP_C_CLIENTS) {
		/* the controller's devices list must not leave a network that is open only to the allowed
		 * devices with nobody allowed (the owner of this member would be shut out). A pull has no
		 * requester, so only the per-network check applies; refused like a malformed package */
		struct dev_ent *de = malloc(DEV_MAX * sizeof(*de));
		char lerr[160];
		const char *why = "devices list would shut out every device";
		int bad;

		if (de) {
			bad = acl_lockout(acl_allow_nets(), de, dev_load(de), 0, NULL, lerr, sizeof lerr);
			free(de);
		} else {
			/* not checked is not safe: fetched again later */
			bad = 1;
			why = "no memory to check the devices list";
			snprintf(lerr, sizeof lerr, "%s", why);
		}
		if (bad) {
			grp_undo_end(1);
			CFG_commit(CFG_NO_EVENT);
			group_cfg_unlock();
			g_state = "package refused";
			g_err = 1;
			snprintf(g_last, sizeof g_last, "package of generation %lu refused (%s)", gen, why);
			diag_printf("group: package of generation %lu refused: %s\n", gen, lerr);
			grp_run_cmd(cmd);
			return;
		}
	}
	grp_undo_end(0);
	/* blob is not needed any more: buf holds the member's own accepted part now */
	group_set_format(&r.used, v, sizeof v);
	CFG_set_str(CFG_SYS_GROUP_MANAGED, v);
	g_set = r.used;
	g_got = r.got;
	g_have_set = 1;
	n = grp_package(buf);
	if (n >= 0)
		group_hash(buf, n, g_ref);
	else
		memset(g_ref, 0, 16);
	memcpy(g_hash, g_ref, 16);
	memcpy(g_ctl_hash, ctl_hash, 16);
	group_gen_format(gen, ctl_hash, g_ref, g, sizeof g);
	CFG_set_str(CFG_SYS_GROUP_GEN, g);
	if (grp_save()) {
		/* the values are in RAM: the next pull finds nothing different, so what they need
		 * (restart, reloads) is kept for the save that works */
		g_unsaved |= r.changed;
		g_gen = gen;	/* in RAM already: not a reason to fetch (and write) again */
		g_gap = r.gap;
		group_save_failed(&g_retry, grp_now());
		group_cfg_unlock();
		g_state = "saving failed";
		g_err = 1;
		diag_printf("group: saving the settings of generation %lu failed\n", gen);
		return;
	}
	group_cfg_unlock();
	r.changed |= g_unsaved;
	g_unsaved = 0;
	g_retry.pending = g_retry.tries = 0;
	g_gen = gen;
	g_gap = r.gap;
	g_err = 0;
	if (g_join_res == GRP_J_NOMATCH || g_join_res == GRP_J_NOGROUP)
		g_join_res = GRP_J_NONE;	/* the group answers: the old search result is moot */
	g_ann_now = 1;		/* a controller may be waiting for it */
	grp_after_save(r.changed);
	if (!r.used.cats)
		snprintf(g_last, sizeof g_last, "generation %lu: nothing accepted (paused)", gen);
	else if (r.changed & (GROUP_C_ALL | GROUP_C_LIVE))
		snprintf(g_last, sizeof g_last, "generation %lu applied (%s)%s%s", gen, v,
			 r.changed & GROUP_C_UPLINK ? ", uplink follows" : "",
			 !(r.changed & GROUP_C_WIFI) ? "" : g_reboot_at ? ", restarting" : ", restart pending");
	else
		snprintf(g_last, sizeof g_last, "generation %lu: nothing to change", gen);
	diag_printf("group: generation %lu from %s: %s%s\n", gen, inet_ntoa(ia),
		    !(r.changed & GROUP_C_WIFI) ? r.changed ? "applied" : "nothing to change" :
		    g_reboot_at ? "applied, restarting for the Wi-Fi networks" : "applied, restart pending for the Wi-Fi networks",
		    r.changed & GROUP_C_UPLINK ? " (the uplink follows the shared network)" : "");
	grp_run_cmd(cmd);
}

static int grp_udp_open(void)
{
	struct sockaddr_in me;
	int s, one = 1;

	s = socket(AF_INET, SOCK_DGRAM, 0);
	if (s < 0)
		return -1;
	setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
	setsockopt(s, SOL_SOCKET, SO_BROADCAST, &one, sizeof one);
	memset(&me, 0, sizeof me);
	me.sin_len = sizeof me;
	me.sin_family = AF_INET;
	me.sin_port = htons(GROUP_PORT);
	if (bind(s, (struct sockaddr *)&me, sizeof me) < 0) {
		close(s);
		return -1;
	}
	return s;
}

static int grp_tcp_listen(void)
{
	struct sockaddr_in me;
	int s, one = 1;

	s = socket(AF_INET, SOCK_STREAM, 0);
	if (s < 0)
		return -1;
	setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
	memset(&me, 0, sizeof me);
	me.sin_len = sizeof me;
	me.sin_family = AF_INET;
	me.sin_port = htons(GROUP_PORT);
	if (bind(s, (struct sockaddr *)&me, sizeof me) < 0 || listen(s, 4) < 0) {
		close(s);
		return -1;
	}
	return s;
}

/* Identify: the LEDs off and on every half second (the night setting's pins), then as set */
static void grp_identify_tick(long now)
{
	static int phase, active;

	if (g_ident_until && now < g_ident_until && !led_test_running()) {
		phase = !phase;
		led_func_apply(phase);
		active = 1;
		return;
	}
	g_ident_until = 0;
	if (active) {
		active = 0;
		sched_led_apply();
	}
}

/* The pool starts from the seed in flash, the MAC and the boot jitter; with restarts one
 * after the other the seed does not change before an hour of uptime. So the time of the
 * first randomness the group asks for and the arrival times of its first network
 * packets (the CPU cycle counter with them, added by the pool) are mixed in too. Nothing is
 * written to flash. */
#define GROUP_ENTROPY_EVENTS	16
static int g_ent_n;

static void grp_entropy_time(void)
{
	cyg_tick_count_t t;

	if (g_ent_n >= GROUP_ENTROPY_EVENTS)
		return;
	g_ent_n++;
	t = cyg_current_time();
	crypto_entropy_add(&t, sizeof t);
}

static void group_thread(cyg_addrword_t arg)
{
	static unsigned char in[GROUP_CL_LEN_MAX + 8];	/* the longest datagram: a client list */
	char *buf = NULL;	/* package and transfer buffer, only while a role is set */
	int us = -1, ts = -1;
	long last_cfg = -1000, last_ann = -1000, last_pull = -1000;
	long last_cl = -1000;
	int pull_fails = 0;	/* failed fetches in a row (group_retry_wait) */
	(void)arg;

	/* nonces come from the entropy pool the WireGuard boot fills (about 5 s after start) */
	while (!crypto_entropy_ready())
		cyg_thread_delay(100);
	grp_entropy_time();	/* the first request for random numbers of the group */
	for (;;) {
		long now = grp_now();
		struct timeval tv;
		fd_set r;
		int maxfd, refresh = 0, searching;

		if (g_reboot_at && now >= g_reboot_at) {
			g_reboot_at = 0;
			restart_reason_set(RR_GROUP, 0);
			mon_snd_cmd(MON_CMD_REBOOT);
		}
		grp_wait_tick(now);
		grp_identify_tick(now);
		if ((g_join_res == GRP_J_NOMATCH || g_join_res == GRP_J_NOGROUP) && group_join_res_stale(now, g_join_res_at, GROUP_JOIN_RES_S))
			g_join_res = GRP_J_NONE;
		if (g_wake || now - last_cfg >= GROUP_ANNOUNCE_S) {
			int was = g_role;
			g_wake = 0;
			grp_load_cfg();
			grp_restart_option();
			if (was != g_role) {
				grp_peers_forget();
				last_cl = -1000;
				g_have_wifi_ref = 0;
				cyg_scheduler_lock();
				memset(g_cmds, 0, sizeof g_cmds);
				cyg_scheduler_unlock();
				last_ann = -1000;
				last_pull = -1000;
				pull_fails = 0;
				/* the passphrase and the search belong to the old role (a new passphrase
				 * saved with this role waits in g_pend) */
				grp_pass_end();
				g_join_res = GRP_J_NONE;
			}
			refresh = 1;
			last_cfg = now;
		}
		if (grp_pass_tick(now)) {	/* the key changed */
			refresh = 1;
			last_ann = -1000;
			last_cl = -1000;
			last_pull = -1000;
			pull_fails = 0;
		}
		if (grp_save_retry(now))
			pull_fails = 0;
		if (g_role != GROUP_ROLE_OFF && g_have_key) {
			if (!buf && !(buf = malloc(GROUP_REPLY_HDR + 5 + GROUP_BLOB_MAX + 16))) {
				g_state = "insufficient memory";
				cyg_thread_delay(GROUP_ANNOUNCE_S * 100);
				continue;
			}
			if (refresh)
				grp_refresh(buf);
		}
		/* a member without a valid key listens while it searches for its group */
		searching = g_role == GROUP_ROLE_MEMBER && g_pass_on;
		if (g_role == GROUP_ROLE_OFF || (!g_have_key && !searching)) {
			if (us >= 0) { close(us); us = -1; }
			if (ts >= 0) { close(ts); ts = -1; }
			if (buf) { free(buf); buf = NULL; }
			grp_cl_forget();
			g_state = g_role == GROUP_ROLE_OFF ? "off" : "no group passphrase";
			cyg_thread_delay(g_ident_until ? 50 : 100);
			continue;
		}
		if (us < 0 && (us = grp_udp_open()) < 0) {
			g_state = "UDP port in use";
			cyg_thread_delay(GROUP_ANNOUNCE_S * 100);
			continue;
		}
		if (g_role == GROUP_ROLE_CONTROLLER && ts < 0 && (ts = grp_tcp_listen()) < 0) {
			g_state = "TCP port in use";
			cyg_thread_delay(GROUP_ANNOUNCE_S * 100);
			continue;
		}
		if (g_role != GROUP_ROLE_CONTROLLER && ts >= 0) { close(ts); ts = -1; }
		/* a controller does not announce a generation it will not serve yet; g_ann_now and
		 * last_ann stay, so the announcement goes out as soon as the change is saved */
		if (g_have_key && (g_ann_now || now - last_ann >= GROUP_ANNOUNCE_S)
		    && !(g_role == GROUP_ROLE_CONTROLLER && !group_publish_ok(grp_busy(), cfg_user_unsaved))) {
			g_ann_now = 0;
			grp_announce(us);
			last_ann = now;
		}
		if (g_have_key)
			g_cl_since = grp_cl_since(now);
		if (g_have_key && now - last_cl >= GROUP_ANNOUNCE_S) {
			grp_cl_announce(us, now);
			last_cl = now;
		}
		FD_ZERO(&r);
		FD_SET(us, &r);
		maxfd = us;
		if (ts >= 0) {
			FD_SET(ts, &r);
			if (ts > maxfd) maxfd = ts;
		}
		/* half a second while the LEDs blink for Identify */
		tv.tv_sec = g_ident_until ? 0 : 1;
		tv.tv_usec = g_ident_until ? 500000 : 0;
		if (select(maxfd + 1, &r, 0, 0, &tv) > 0) {
			if (FD_ISSET(us, &r)) {
				struct sockaddr_in from;
				socklen_t fl = sizeof from;
				int n = recvfrom(us, in, sizeof in, 0, (struct sockaddr *)&from, &fl);
				if (n > 0)
					grp_entropy_time();
				if (n > 0 && grp_on_lan(from.sin_addr.s_addr)) {
					if (grp_cl_is(in, n))
						grp_cl_input(in, n);
					else
						grp_heard(in, n, from.sin_addr.s_addr);
				}
			}
			if (ts >= 0 && FD_ISSET(ts, &r)) {
				grp_entropy_time();
				grp_serve(ts, buf);
			}
		}
		if (g_role == GROUP_ROLE_CONTROLLER) {
			int c;
			if (cfg_user_unsaved && !wifi_ui_is_busy())	/* nothing is announced or served */
				g_state = "changes not saved, the group gets no updates";
			else
				g_state = grp_controller(&c) ? "another controller in the group" : "controller";
			continue;
		}
		if (!g_have_key) {
			g_state = "searching for the group";
			continue;
		}
		{
			int c, local;
			unsigned char mac[6];
			struct grp_peer *ctl = grp_controller(&c);
			now = grp_now();
			if (!ctl) {
				g_state = g_other_at && now - g_other_at <= 60 ? "no controller heard (another group heard: other passphrase or salt)" : "no controller heard";
				continue;
			}
			grp_mac(mac);
			if (!memcmp(ctl->a.cmd_mac, mac, 6) && now - last_pull >= 5)
				g_sync = 1;	/* a command waits for this member */
			local = grp_local_changed();
			/* a transfer tells which of the controller's addresses is the real one */
			if (now - last_pull >= 5 && now - last_pull >= group_retry_wait(pull_fails) &&
			    group_peer_unsure(group_peer_row(g_peers, ctl->a.mac), now))
				g_sync = 1;
			if (g_sync || (now - last_pull >= group_retry_wait(pull_fails) &&
				       group_should_pull(ctl->a.gen, ctl->a.hash, g_have_set ? g_gen : 0, g_ctl_hash, local, now, last_pull))) {
				g_sync = 0;
				last_pull = now;
				grp_pull(ctl, buf);
				/* the command was taken with this fetch: the announcement that named
				 * it is no reason to fetch again before the next one */
				{
					struct grp_peer *row = group_peer_row(g_peers, ctl->a.mac);
					int k;
					for (k = 0; row && k < GROUP_PATHS; k++)
						memset(row[k].a.cmd_mac, 0, 6);
				}
				pull_fails = g_err ? pull_fails + 1 : 0;
				grp_refresh(buf);
				local = grp_local_changed();
			}
			if (g_retry.pending)
				g_state = "saving failed";	/* never "in sync" before it is in the flash */
			else if (!g_accept.cats && g_have_set)
				g_state = "paused (accepts nothing)";
			else if (!memcmp(ctl->a.hash, g_ctl_hash, 16) && g_have_set && !local)
				g_state = g_gap ? "in sync, some networks could not follow" : c > 1 ? "in sync (two controllers heard)" : "in sync";
			else if (strncmp(g_state, "controller not", 14) && strncmp(g_state, "transfer", 8) && strncmp(g_state, "package", 7) && strncmp(g_state, "saving", 6))
				g_state = local ? "changed here, waiting to be replaced" : "waiting";
		}
	}
}

void group_start(void)
{
	static void *stack;
	char v[32];

	if (g_started)
		return;
	if (!g_cl_mx_ok) {	/* at boot, also without a role: the snapshot locks it */
		cyg_mutex_init(&g_cl_mx);
		g_cl_mx_ok = 1;
	}
	v[0] = 0;
	CFG_get_strn(CFG_SYS_GROUP_ROLE, v, sizeof v);
	if (!v[0] || !strcmp(v, "off"))
		return;		/* no role: no thread, no socket, no memory */
	stack = malloc(GROUP_STACK);
	if (!stack) {
		diag_printf("group: insufficient memory for the thread\n");
		return;
	}
	g_started = 1;
	cyg_thread_create(14, group_thread, 0, "group", stack, GROUP_STACK, &g_handle, &g_obj);
	cyg_thread_resume(g_handle);
}

void group_wake(void)
{
	g_wake = 1;
	group_start();
}

void group_sync_now(void)
{
	g_sync = 1;
}

int group_command(const unsigned char mac[6], int cmd)
{
	long now = grp_now();
	int i, slot = -1;
	char who[33];

	if (g_role != GROUP_ROLE_CONTROLLER || !g_started || cmd == GROUP_CMD_NONE)
		return -1;
	cyg_scheduler_lock();	/* g_cmds is also used by the group thread */
	for (i = 0; i < GROUP_PEERS; i++) {
		if (g_cmds[i].last && !memcmp(g_cmds[i].mac, mac, 6)) {
			slot = i;
			break;
		}
		/* else a slot never used, or the oldest with nothing waiting */
		if ((!g_cmds[i].cmd || now - g_cmds[i].at > GROUP_CMD_AGE_S)
		    && (slot < 0 || (g_cmds[slot].last
				     && (!g_cmds[i].last || grp_elapsed(now, g_cmds[i].at) > grp_elapsed(now, g_cmds[slot].at)))))
			slot = i;
	}
	if (slot < 0) {
		cyg_scheduler_unlock();
		return -1;
	}
	memcpy(g_cmds[slot].mac, mac, 6);
	g_cmds[slot].at = now;
	g_cmds[slot].cmd = (unsigned char)cmd;
	g_cmds[slot].last = (unsigned char)cmd;
	g_cmds[slot].taken = 0;
	cyg_scheduler_unlock();
	g_ann_now = 1;		/* announced at once: the member fetches it within a second */
	grp_who(mac, who, sizeof who);
	snprintf(g_last, sizeof g_last, "%s waiting for %s", grp_cmd_name(cmd), who);
	return 0;
}

int group_reboot_minutes(void)
{
	struct group_set s;
	unsigned char mac[6];
	char v[96];

	v[0] = 0;
	CFG_get_strn(CFG_SYS_GROUP_ROLE, v, sizeof v);
	if (strcmp(v, "member"))
		return 0;
	v[0] = 0;
	CFG_get_strn(CFG_SYS_GROUP_MANAGED, v, sizeof v);
	if (!v[0] || group_set_parse(v, &s) || !(s.cats & GROUP_C_MAINT))
		return 0;
	grp_mac(mac);
	return group_reboot_offset(mac);
}

int group_restart_pending(void)
{
	return g_restart_pending != 0;
}

int group_state_json(char *buf, int size)
{
	static const char *const roles[] = { "off", "controller", "member" };
	static const char *const joins[] = { "", "deriving", "searching", "nomatch", "nogroup", "error" };
	char v[96], h[33];
	unsigned char ctl_hash[16];
	struct group_set ctl_set;
	struct grp_peer *ctl;
	struct grp_jbuf jb, *j = &jb;
	long now = grp_now();
	int c, join;
	struct group_announce self;
	struct group_cmd cmds[GROUP_PEERS];

	if (!g_started)
		grp_load_cfg();		/* no thread: show the stored settings */
	ctl = grp_controller(&c);
	if (g_role == GROUP_ROLE_CONTROLLER) {
		memcpy(ctl_hash, g_hash, 16);
		ctl_set = g_set;
	} else {
		memcpy(ctl_hash, ctl ? ctl->a.hash : g_ctl_hash, 16);
		ctl_set = *grp_ctl_set(&g_got, &g_set);
	}
	join = g_started ? g_join_res : GRP_J_NONE;
	if (join < 0 || join > GRP_J_ERROR)
		join = GRP_J_NONE;
	if (g_role != GROUP_ROLE_OFF)
		grp_self_info(&self);
	if (g_role == GROUP_ROLE_MEMBER)
		grp_page_hashes(self.hash, ctl_hash, ctl != NULL, g_have_set, g_retry.pending);
	grp_jinit(j, buf, size);
	GRP_JADD(j, "{\"role\":\"%s\",\"key\":%s,\"port\":%d,\"state\":", roles[g_role], g_have_key ? "true" : "false", GROUP_PORT);
	grp_jstr(j, g_started ? g_state : g_role == GROUP_ROLE_OFF ? "off" : "starting");
	/* join: deriving (controller), searching (member), nomatch, nogroup or error once a search is over */
	GRP_JADD(j, ",\"join\":\"%s\",\"heard\":%d,\"old_protocol\":%s,\"other_group\":%s", joins[join], g_join_n,
		 g_v2_at && now - g_v2_at <= 60 ? "true" : "false", g_other_at && now - g_other_at <= 60 ? "true" : "false");
	v[0] = 0;
	CFG_get_strn(CFG_SYS_GROUP_SET, v, sizeof v);
	{
		struct group_set s;
		if (group_set_parse(v, &s)) group_set_parse("", &s);
		group_set_format(&s, v, sizeof v);
	}
	GRP_JADD(j, ",\"set\":\"%s\"", v);
	v[0] = 0;
	CFG_get_strn(CFG_SYS_GROUP_MANAGED, v, sizeof v);
	GRP_JADD(j, ",\"managed\":\"%s\"", g_role == GROUP_ROLE_MEMBER ? v : "");
	v[0] = 0;
	CFG_get_strn(CFG_SYS_GROUP_ACCEPT, v, sizeof v);
	{
		struct group_set s;
		if (group_accept_parse(v, &s)) group_accept_parse("", &s);
		group_set_format(&s, v, sizeof v);
	}
	GRP_JADD(j, ",\"accept\":\"%s\"", v);
	GRP_JADD(j, ",\"restart_when\":%d,\"restart_pending\":%s", grp_restart_when(), g_restart_pending ? "true" : "false");
	grp_hex(h, g_role == GROUP_ROLE_MEMBER ? g_ctl_hash : g_hash, 4);
	GRP_JADD(j, ",\"gen\":%lu,\"hash\":\"%s\",\"gap\":%u,\"local\":%s,\"last\":", g_gen, h, g_gap, grp_local_changed() ? "true" : "false");
	grp_jstr(j, g_last);
	GRP_JADD(j, ",");
	cyg_scheduler_lock();	/* g_cmds is also written by httpd and the group thread */
	memcpy(cmds, g_cmds, sizeof cmds);
	cyg_scheduler_unlock();
	grp_cl_lock();
	group_peer_controller(g_peers, now, &c);
	GRP_JADD(j, "\"offline\":%d,\"controllers\":%d,\"no_controller\":%s,", grp_offline_count(g_peers, now), c,
		 grp_no_controller(g_peers, g_role, g_have_key, now) ? "true" : "false");
	grp_devices_json(j, g_peers, g_role != GROUP_ROLE_OFF ? &self : NULL, SYS_lan_ip, ctl_hash, &ctl_set, cmds, now);
	grp_cl_unlock();
	GRP_JADD(j, "}");
	if (j->bad) {
		/* never a JSON cut off in the middle: a short answer the page reads as an error */
		if (size < 32)
			return 0;
		snprintf(buf, size, "{\"error\":\"state too large\"}");
		return (int)strlen(buf);
	}
	return j->n;
}

void group_health(int *offline, int *no_controller)
{
	long now = grp_now();

	*offline = *no_controller = 0;
	if (!g_started || g_role == GROUP_ROLE_OFF)
		return;
	grp_cl_lock();
	*offline = grp_offline_count(g_peers, now);
	*no_controller = grp_no_controller(g_peers, g_role, g_have_key, now);
	grp_cl_unlock();
}
#endif
