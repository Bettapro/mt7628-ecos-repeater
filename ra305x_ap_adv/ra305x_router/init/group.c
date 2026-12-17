/* Group of nodes with shared settings (page: System > Group; API /group_state.html and
 * /group_apply.html; keys SYS_GROUP_ROLE, _KEY, _SET, _GEN, _MANAGED).
 *
 * One node is the controller, the others are members. The controller chooses what it
 * shares (categories and, for Wi-Fi, which networks: SYS_GROUP_SET) and the members copy
 * those settings and nothing else. Every node of the group must be on the same LAN
 * (network 1 bridged: access points on cable, repeaters of the main router, or a mix).
 *
 *   announcement  UDP broadcast to port GROUP_PORT every GROUP_ANNOUNCE_S seconds:
 *                 "LVG1" | group id (8) | nonce (12) | sealed(type 1, role, uplink,
 *                 generation, hash of the package, MAC, uptime, name, firmware)
 *   transfer      the member connects to the controller's TCP port GROUP_PORT and sends
 *                 "LVG1" | group id | 2 | nonce_m (16); the controller answers
 *                 "LVG1" | group id | nonce | length | sealed(generation | package),
 *                 with nonce_m as associated data: an old answer cannot be replayed
 *   package       "#GROUP_SET=<set>" (the manifest) then NAME=value for every shared
 *                 setting. Per-network items of ';' lists are NAME#n (WLN_AuthMode#3);
 *                 NET_ON#n and NET_OFF#n say whether network n exists and is switched on.
 *
 * Sealing is ChaCha20-Poly1305 (crypto/aead.c) with a key derived from the group
 * passphrase (BLAKE2s, crypto/blake2s.c); the key is stored, not the passphrase.
 * A member writes only the settings its manifest names that differ, so the rest of its
 * configuration stays its own; settings the controller stops sharing keep their last
 * values and become local again. The controller's generation goes up when its package
 * changes (checked every GROUP_ANNOUNCE_S seconds); a member fetches the package when the
 * generation is higher than the one it applied, or, at most every GROUP_RESYNC_S seconds,
 * when its own package differs (a shared setting changed on the member).
 *
 * Built for the host with -DGROUP_HOST_TEST (tools/group_test.c): only the functions
 * without sockets, threads and settings storage. */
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
#include <group.h>

#define GROUP_ANNOUNCE_S	10	/* announcement and package check period */
#define GROUP_PEER_AGE_S	35	/* a node not heard for this long is gone */
#define GROUP_PEERS		8
#define GROUP_STACK		10240	/* group_apply, the settings save and the socket calls */

static const unsigned char grp_magic[4] = { 'L', 'V', 'G', '1' };

static const char *const grp_cat_names[] = { "wifi", "clients", "fw", "time", "admin" };
#define GRP_CATS	5

/* per-network items of ';' lists, and the value of a missing item */
static const struct { const char *name, *pad; } grp_lists[] = {
	{ "WLN_AuthMode", "OPEN" },
	{ "WLN_EncrypType", "NONE" },
	{ "WLN_HideSSID", "0" },
	{ "WLN_NoForwarding", "0" },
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
		if (g->cats & (1u << i))
			sprintf(buf + strlen(buf), "%s%s", buf[0] ? ";" : "", grp_cat_names[i]);
	snprintf(out, size, "%s", buf[0] ? buf : "none");
}

/* every shared setting name of a set (with the NAME#n items); cb returns nonzero to stop */
typedef int (*grp_key_cb)(void *ctx, const char *name, unsigned cat);

static int grp_keys(const struct group_set *g, grp_key_cb cb, void *ctx)
{
	static const char *const net_keys[] = { "IP", "REACH", "INTERNET", "VIA", "SCHED" };
	static const char *const clients[] = { "SYS_WIFI_BLOCK", "SYS_WIFI_BLOCK2", "SYS_WIFI_BLOCK3",
		"SYS_WIFI_BLOCK4", "SYS_WIFI_BLOCK5", "SYS_WIFI_ALLOW1", "SYS_WIFI_ALLOW2",
		"SYS_WIFI_ALLOW3", "SYS_WIFI_ALLOW4", "SYS_WIFI_ALLOW5", "SYS_WIFI_ALLOWNET",
		"SYS_RSSI_MIN", "SYS_RATE_DOWN", "SYS_RATE_UP" };
	static const char *const timek[] = { "SYS_TZ_OFFSET", "SYS_LED" };
	static const char *const admin[] = { "SYS_USERS", "SYS_ADMPASS" };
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
				for (i = 0; i < 5; i++) {
					sprintf(name, "SYS_NET%d_%s", n, net_keys[i]);
					if (cb(ctx, name, GROUP_C_WIFI)) return 1;
				}
		}
	if (g->cats & GROUP_C_CLIENTS)
		for (i = 0; i < (int)(sizeof clients / sizeof clients[0]); i++)
			if (cb(ctx, clients[i], GROUP_C_CLIENTS)) return 1;
	if (g->cats & GROUP_C_FW)
		for (i = 1; i <= 24; i++) {
			sprintf(name, "SYS_FWRULE%d", i);
			if (cb(ctx, name, GROUP_C_FW)) return 1;
		}
	if (g->cats & GROUP_C_TIME)
		for (i = 0; i < 2; i++)
			if (cb(ctx, timek[i], GROUP_C_TIME)) return 1;
	if (g->cats & GROUP_C_ADMIN)
		for (i = 0; i < 2; i++)
			if (cb(ctx, admin[i], GROUP_C_ADMIN)) return 1;
	return 0;
}

struct grp_find { const char *name; unsigned cat; };

static int grp_find_cb(void *ctx, const char *name, unsigned cat)
{
	struct grp_find *f = ctx;
	if (strcmp(f->name, name))
		return 0;
	f->cat = cat;
	return 1;
}

/* category of a name the set shares, 0 if it does not share it */
static unsigned grp_key_cat(const struct group_set *g, const char *name)
{
	struct grp_find f;
	f.name = name;
	f.cat = 0;
	grp_keys(g, grp_find_cb, &f);
	return f.cat;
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
		if (i == idx)
			snprintf(item, sizeof item, "%s", val);
		else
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
	snprintf(base, sizeof base, "%.*s", (int)(hash - name), name);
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
	k = snprintf(b->out + b->len, b->size - b->len, "%s=%s\n", name, val);
	if (k < 0 || k >= b->size - b->len) {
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
	if (k < 0 || k >= size)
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

int group_apply(const char *blob, int len, group_get_fn get, group_set_fn set, struct group_apply_result *r)
{
	char line[300], cur[260], lists[GRP_LISTS][256], orig[GRP_LISTS][256];
	unsigned on_mask = 0, on_val = 0, off_mask = 0, off_val = 0;
	const char *p = blob, *end = blob + len;
	int first = 1, i;

	memset(r, 0, sizeof *r);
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
		cat = grp_key_cat(&r->got, line);
		if (!cat) {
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
			if (strcmp(cur, val) && grp_item_set(lists[li], sizeof lists[li], n - 1, val, grp_lists[li].pad))
				return -1;
			continue;
		}
		if (get(line, cur, sizeof cur) < 0)
			cur[0] = 0;
		if (!strcmp(cur, val))
			continue;
		if (set(line, val) < 0)
			return -1;
		r->changed |= cat;
	}
	if (first)
		return -1;
	for (i = 0; i < GRP_LISTS; i++)
		if (strcmp(lists[i], orig[i])) {
			if (set(grp_lists[i].name, lists[i]) < 0)
				return -1;
			r->changed |= GROUP_C_WIFI;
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
		}
	}
	return 0;
}

/* ---------------- keys and messages ---------------- */

void group_key_derive(const char *pass, unsigned char key[32])
{
	static const char label[] = "lvwr-group-v1";
	blake2s_ctx x;
	int i;

	blake2s_init(&x);
	blake2s_update(&x, (const unsigned char *)label, sizeof label);
	blake2s_update(&x, (const unsigned char *)pass, strlen(pass));
	blake2s_final(&x, key);
	/* stretched a little: a guessed passphrase costs a few thousand hashes */
	for (i = 0; i < 4096; i++) {
		blake2s_init(&x);
		blake2s_update(&x, key, 32);
		blake2s_update(&x, (const unsigned char *)pass, strlen(pass));
		blake2s_final(&x, key);
	}
}

void group_gid(const unsigned char key[32], unsigned char gid[8])
{
	unsigned char h[32];
	blake2s_ctx x;

	blake2s_init(&x);
	blake2s_update(&x, (const unsigned char *)"gid", 3);
	blake2s_update(&x, key, 32);
	blake2s_final(&x, h);
	memcpy(gid, h, 8);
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

int group_gen_parse(const char *s, unsigned long *gen, unsigned char hash[16])
{
	char *end;
	*gen = 0;
	memset(hash, 0, 16);
	if (!s || !*s)
		return -1;
	*gen = strtoul(s, &end, 10);
	if (end == s || *end != ':' || grp_unhex(hash, 16, end + 1)) {
		*gen = 0;
		memset(hash, 0, 16);
		return -1;
	}
	return 0;
}

void group_gen_format(unsigned long gen, const unsigned char hash[16], char *out, int size)
{
	char h[33];
	grp_hex(h, hash, 16);
	snprintf(out, size, "%lu:%s", gen, h);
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

int group_announce_seal(const unsigned char key[32], const unsigned char gid[8], const unsigned char nonce[12],
			const struct group_announce *a, unsigned char *out)
{
	unsigned char *pl = out + 24;

	memcpy(out, grp_magic, 4);
	memcpy(out + 4, gid, 8);
	memcpy(out + 12, nonce, 12);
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
	aead_seal(pl, key, nonce, out, 12, pl, GROUP_ANN_PLAIN);
	return GROUP_ANN_LEN;
}

int group_announce_open(const unsigned char key[32], const unsigned char gid[8], const unsigned char *in, int n,
			struct group_announce *a)
{
	unsigned char pl[GROUP_ANN_PLAIN];

	if (n != GROUP_ANN_LEN || memcmp(in, grp_magic, 4) || memcmp(in + 4, gid, 8))
		return -1;
	if (aead_open(pl, key, in + 12, in, 12, in + 24, GROUP_ANN_PLAIN + 16))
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
	return 0;
}

void group_request(const unsigned char gid[8], const unsigned char nonce_m[16], unsigned char out[GROUP_REQ_LEN])
{
	memcpy(out, grp_magic, 4);
	memcpy(out + 4, gid, 8);
	out[12] = 2;
	memcpy(out + 13, nonce_m, 16);
}

int group_request_check(const unsigned char gid[8], const unsigned char *in, int n, unsigned char nonce_m[16])
{
	if (n != GROUP_REQ_LEN || memcmp(in, grp_magic, 4) || memcmp(in + 4, gid, 8) || in[12] != 2)
		return -1;
	memcpy(nonce_m, in + 13, 16);
	return 0;
}

static void grp_reply_ad(unsigned char ad[28], const unsigned char gid[8], const unsigned char nonce_m[16])
{
	memcpy(ad, grp_magic, 4);
	memcpy(ad + 4, gid, 8);
	memcpy(ad + 12, nonce_m, 16);
}

int group_reply_seal(const unsigned char key[32], const unsigned char gid[8], const unsigned char nonce[12],
		     const unsigned char nonce_m[16], unsigned long gen, const char *blob, int len, unsigned char *out)
{
	unsigned char ad[28], *pl = out + GROUP_REPLY_HDR;

	memcpy(out, grp_magic, 4);
	memcpy(out + 4, gid, 8);
	memcpy(out + 12, nonce, 12);
	put32(out + 24, (unsigned long)(len + 4));
	put32(pl, gen);
	memmove(pl + 4, blob, len);
	grp_reply_ad(ad, gid, nonce_m);
	aead_seal(pl, key, nonce, ad, sizeof ad, pl, len + 4);
	return GROUP_REPLY_HDR + len + 4 + 16;
}

int group_reply_len(const unsigned char gid[8], const unsigned char *hdr)
{
	unsigned long len;
	if (memcmp(hdr, grp_magic, 4) || memcmp(hdr + 4, gid, 8))
		return -1;
	len = get32(hdr + 24);
	if (len < 4 || len > GROUP_BLOB_MAX + 4)
		return -1;
	return (int)len;
}

int group_reply_open(const unsigned char key[32], const unsigned char gid[8], const unsigned char nonce_m[16],
		     unsigned char *in, int n, unsigned long *gen, char **blob, int *len)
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
	*blob = (char *)in + GROUP_REPLY_HDR + 4;
	*len = l - 4;
	return 0;
}

int group_should_pull(unsigned long ctl_gen, const unsigned char ctl_hash[16], unsigned long applied_gen,
		      const unsigned char local_hash[16], long now, long last_pull)
{
	if (now - last_pull < 5)	/* never in a loop, even when applying fails */
		return 0;
	if (ctl_gen > applied_gen)
		return 1;
	return memcmp(ctl_hash, local_hash, 16) && now - last_pull >= GROUP_RESYNC_S;
}

#ifndef GROUP_HOST_TEST
/* ---------------- on the device ---------------- */

extern int CFG_commit(int flag);
extern int CFG_save_user(void);
extern char *net_get_maca(const char *interface);
extern void wlan_apply_runtime(void);
extern void sched_net_apply(void);
extern void sched_led_apply(void);
extern void fw_rules_reload(void);

struct grp_peer {
	struct group_announce a;
	unsigned long ip;
	long seen;
};

static int g_role, g_have_key;
static int g_have_set;			/* member: a package was applied (SYS_GROUP_MANAGED set) */
static unsigned char g_key[32], g_gid[8];
static struct group_set g_set;		/* controller: what it shares; member: what it was sent */
static unsigned long g_gen;		/* controller: published; member: last applied */
static unsigned char g_hash[16];	/* of the package this node's settings make now */
static struct grp_peer g_peers[GROUP_PEERS];
static const char *g_state = "off";
static char g_last[96];			/* last thing that happened, for the page */
static unsigned g_gap;
static volatile int g_wake, g_sync;
static long g_reboot_at;
static int g_started;
static cyg_handle_t g_handle;
static cyg_thread g_obj;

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

static int grp_set(const char *name, const char *val)
{
	int id = CFG_str2id((char *)name);
	if (!id)
		return -1;
	return CFG_set_str(id, (char *)val) < 0 ? -1 : 0;
}

/* save what CFG_set changed (no flash write when nothing did) */
static int grp_save(void)
{
	if (!CFG_commit(CFG_NO_EVENT))
		return 0;
	return CFG_save_user();
}

static void grp_load_cfg(void)
{
	char v[96];

	v[0] = 0;
	CFG_get_strn(CFG_SYS_GROUP_ROLE, v, sizeof v);
	g_role = !strcmp(v, "controller") ? GROUP_ROLE_CONTROLLER : !strcmp(v, "member") ? GROUP_ROLE_MEMBER : GROUP_ROLE_OFF;
	v[0] = 0;
	CFG_get_strn(CFG_SYS_GROUP_KEY, v, sizeof v);
	g_have_key = strlen(v) == 64 && !grp_unhex(g_key, 32, v);
	if (g_have_key)
		group_gid(g_key, g_gid);
	v[0] = 0;
	if (g_role == GROUP_ROLE_CONTROLLER) {
		CFG_get_strn(CFG_SYS_GROUP_SET, v, sizeof v);
		if (group_set_parse(v, &g_set))
			group_set_parse("", &g_set);
	} else {
		CFG_get_strn(CFG_SYS_GROUP_MANAGED, v, sizeof v);
		g_have_set = v[0] && !group_set_parse(v, &g_set);
		if (!g_have_set)
			g_set.cats = g_set.nets = 0;
	}
	v[0] = 0;
	CFG_get_strn(CFG_SYS_GROUP_GEN, v, sizeof v);
	{
		unsigned char h[16];
		group_gen_parse(v, &g_gen, h);
	}
}

/* the package of this node's settings now, into buf (GROUP_BLOB_MAX); length or -1 */
static int grp_package(char *buf)
{
	return group_build(&g_set, grp_get, buf, GROUP_BLOB_MAX);
}

/* controller: a new generation when the package changed; member: the hash of what it holds */
static void grp_refresh(char *buf)
{
	unsigned char h[16], stored[16];
	unsigned long gen;
	char v[64];
	int n;

	if (g_role == GROUP_ROLE_MEMBER && !g_have_set) {
		memset(g_hash, 0, 16);	/* nothing received yet */
		return;
	}
	n = grp_package(buf);
	if (n < 0) {
		g_state = "settings too large";
		return;
	}
	group_hash(buf, n, h);
	memcpy(g_hash, h, 16);
	if (g_role != GROUP_ROLE_CONTROLLER)
		return;
	v[0] = 0;
	CFG_get_strn(CFG_SYS_GROUP_GEN, v, sizeof v);
	group_gen_parse(v, &gen, stored);
	if (!memcmp(stored, h, 16) && gen) {
		g_gen = gen;
		return;
	}
	g_gen = gen + 1;
	group_gen_format(g_gen, h, v, sizeof v);
	CFG_set_str(CFG_SYS_GROUP_GEN, v);
	if (grp_save())
		diag_printf("group: saving the generation failed\n");
	snprintf(g_last, sizeof g_last, "generation %lu published", g_gen);
	diag_printf("group: generation %lu published\n", g_gen);
}

static void grp_announce(int s)
{
	struct group_announce a;
	struct sockaddr_in to;
	unsigned char out[GROUP_ANN_LEN], nonce[12];
	char v[64], *mac;

	memset(&a, 0, sizeof a);
	a.role = (unsigned char)g_role;
	v[0] = 0;
	CFG_get_strn(CFG_WLN_ApCliEnable, v, sizeof v);
	a.uplink = atoi(v) ? 2 : 1;
	a.gen = g_gen;
	memcpy(a.hash, g_hash, 16);
	mac = net_get_maca(LAN_NAME);
	if (mac) memcpy(a.mac, mac, 6);
	a.uptime = (unsigned long)grp_now();
	CFG_get_strn(CFG_SYS_MDNS_NAME, a.name, sizeof a.name);
	snprintf(a.fw, sizeof a.fw, "%s", SYS_INTERNEL_VER_STR);
	if (x_getrandom(nonce, sizeof nonce) < 0)
		return;
	group_announce_seal(g_key, g_gid, nonce, &a, out);
	memset(&to, 0, sizeof to);
	to.sin_len = sizeof to;
	to.sin_family = AF_INET;
	to.sin_port = htons(GROUP_PORT);
	to.sin_addr.s_addr = INADDR_BROADCAST;
	sendto(s, out, sizeof out, 0, (struct sockaddr *)&to, sizeof to);
}

static void grp_heard(const unsigned char *in, int n, unsigned long ip)
{
	struct group_announce a;
	char *mac = net_get_maca(LAN_NAME);
	int i, free_i = -1, old_i = 0;
	long now = grp_now();

	if (group_announce_open(g_key, g_gid, in, n, &a))
		return;
	if (mac && !memcmp(a.mac, mac, 6))
		return;		/* our own broadcast */
	for (i = 0; i < GROUP_PEERS; i++) {
		if (g_peers[i].seen && !memcmp(g_peers[i].a.mac, a.mac, 6))
			break;
		if (!g_peers[i].seen || now - g_peers[i].seen > GROUP_PEER_AGE_S * 4) {
			if (free_i < 0) free_i = i;
		} else if (g_peers[i].seen < g_peers[old_i].seen)
			old_i = i;
	}
	if (i == GROUP_PEERS)
		i = free_i >= 0 ? free_i : old_i;
	if (!g_peers[i].seen || memcmp(g_peers[i].a.mac, a.mac, 6))
		diag_printf("group: %s %02x:%02x:%02x:%02x:%02x:%02x (%s) joined\n",
			    a.role == GROUP_ROLE_CONTROLLER ? "controller" : "member",
			    a.mac[0], a.mac[1], a.mac[2], a.mac[3], a.mac[4], a.mac[5], a.name[0] ? a.name : "no name");
	g_peers[i].a = a;
	g_peers[i].ip = ip;
	g_peers[i].seen = now ? now : 1;
}

/* the controller heard most recently with the highest generation, or NULL */
static struct grp_peer *grp_controller(int *count)
{
	struct grp_peer *best = NULL;
	long now = grp_now();
	int i;

	*count = 0;
	for (i = 0; i < GROUP_PEERS; i++) {
		struct grp_peer *p = &g_peers[i];
		if (!p->seen || now - p->seen > GROUP_PEER_AGE_S || p->a.role != GROUP_ROLE_CONTROLLER)
			continue;
		(*count)++;
		if (!best || p->a.gen > best->a.gen)
			best = p;
	}
	return best;
}

static int grp_read_all(int s, unsigned char *b, int n)
{
	int got = 0;
	while (got < n) {
		int k = recv(s, b + got, n - got, 0);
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
	return SYS_lan_ip && ((ip ^ SYS_lan_ip) & SYS_lan_mask) == 0;
}

/* controller: answer one transfer request */
static void grp_serve(int ls, char *buf)
{
	struct sockaddr_in from;
	unsigned char req[GROUP_REQ_LEN], nonce_m[16], nonce[12];
	socklen_t fl = sizeof from;
	int s, n;

	s = accept(ls, (struct sockaddr *)&from, &fl);
	if (s < 0)
		return;
	if (!grp_on_lan(from.sin_addr.s_addr)) {
		close(s);
		return;
	}
	grp_timeouts(s, 3);
	if (grp_read_all(s, req, sizeof req) || group_request_check(g_gid, req, sizeof req, nonce_m)) {
		close(s);
		return;
	}
	grp_refresh(buf);		/* the generation that goes with the package sent */
	n = grp_package(buf + GROUP_REPLY_HDR + 4);
	if (n >= 0 && x_getrandom(nonce, sizeof nonce) >= 0) {
		/* sealed in place: the package already sits where the payload goes */
		n = group_reply_seal(g_key, g_gid, nonce, nonce_m, g_gen, buf + GROUP_REPLY_HDR + 4, n, (unsigned char *)buf);
		grp_write_all(s, (unsigned char *)buf, n);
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

/* member: fetch the package from the controller and apply it */
static void grp_pull(struct grp_peer *ctl, char *buf)
{
	struct group_apply_result r;
	struct in_addr ia;
	unsigned char req[GROUP_REQ_LEN], nonce_m[16], hash[16];
	unsigned long gen;
	char *blob, v[96];
	int s, len, blen;

	ia.s_addr = ctl->ip;
	if (x_getrandom(nonce_m, sizeof nonce_m) < 0)
		return;
	s = grp_connect(ctl->ip);
	if (s < 0) {
		g_state = "controller not reachable";
		snprintf(g_last, sizeof g_last, "controller %s not reachable on TCP %d", inet_ntoa(ia), GROUP_PORT);
		return;
	}
	group_request(g_gid, nonce_m, req);
	if (grp_write_all(s, req, sizeof req) || grp_read_all(s, (unsigned char *)buf, GROUP_REPLY_HDR)
	    || (len = group_reply_len(g_gid, (unsigned char *)buf)) < 0
	    || grp_read_all(s, (unsigned char *)buf + GROUP_REPLY_HDR, len + 16)
	    || group_reply_open(g_key, g_gid, nonce_m, (unsigned char *)buf, GROUP_REPLY_HDR + len + 16, &gen, &blob, &blen)) {
		close(s);
		g_state = "transfer failed";
		snprintf(g_last, sizeof g_last, "transfer from %s failed", inet_ntoa(ia));
		diag_printf("group: transfer from %s failed\n", inet_ntoa(ia));
		return;
	}
	close(s);
	if (group_apply(blob, blen, grp_get, grp_set, &r)) {
		CFG_commit(CFG_NO_EVENT);	/* nothing half-applied stays pending for the next save */
		g_state = "package refused";
		snprintf(g_last, sizeof g_last, "package of generation %lu refused (malformed)", gen);
		diag_printf("group: package of generation %lu refused\n", gen);
		return;
	}
	group_hash(blob, blen, hash);
	group_set_format(&r.got, v, sizeof v);
	CFG_set_str(CFG_SYS_GROUP_MANAGED, v);
	{
		char g[64];
		group_gen_format(gen, hash, g, sizeof g);
		CFG_set_str(CFG_SYS_GROUP_GEN, g);
	}
	if (grp_save()) {
		g_state = "saving failed";
		diag_printf("group: saving the settings of generation %lu failed\n", gen);
		return;
	}
	g_set = r.got;
	g_have_set = 1;
	g_gen = gen;
	g_gap = r.gap;
	if (r.changed & GROUP_C_CLIENTS) wlan_apply_runtime();
	if (r.changed & GROUP_C_FW) fw_rules_reload();
	if (r.changed & GROUP_C_TIME) sched_led_apply();
	if ((r.changed & GROUP_C_NETOFF) && !(r.changed & GROUP_C_WIFI)) {
		wlan_apply_runtime();
		sched_net_apply();
	}
	if (r.changed & GROUP_C_WIFI) {
		unsigned char rnd = 0;
		x_getrandom(&rnd, 1);
		/* Wi-Fi networks change at boot; not every member at the same moment */
		g_reboot_at = grp_now() + 5 + rnd % 26;
	}
	if (r.changed)
		snprintf(g_last, sizeof g_last, "generation %lu applied (%s)%s", gen, v, r.changed & GROUP_C_WIFI ? ", restarting" : "");
	else
		snprintf(g_last, sizeof g_last, "generation %lu: nothing to change", gen);
	diag_printf("group: generation %lu from %s: %s\n", gen, inet_ntoa(ia),
		    r.changed & GROUP_C_WIFI ? "applied, restarting for the Wi-Fi networks" : r.changed ? "applied" : "nothing to change");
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
	if (bind(s, (struct sockaddr *)&me, sizeof me) < 0 || listen(s, 2) < 0) {
		close(s);
		return -1;
	}
	return s;
}

static void group_thread(cyg_addrword_t arg)
{
	static unsigned char in[GROUP_ANN_LEN + 8];
	char *buf = NULL;	/* package and transfer buffer, only while a role is set */
	int us = -1, ts = -1;
	long last_cfg = -1000, last_ann = -1000, last_pull = -1000;
	(void)arg;

	/* nonces come from the entropy pool the WireGuard boot fills (about 5 s after start) */
	while (!crypto_entropy_ready())
		cyg_thread_delay(100);
	for (;;) {
		long now = grp_now();
		struct timeval tv;
		fd_set r;
		int maxfd;

		if (g_reboot_at && now >= g_reboot_at) {
			g_reboot_at = 0;
			mon_snd_cmd(MON_CMD_REBOOT);
		}
		if (g_wake || now - last_cfg >= GROUP_ANNOUNCE_S) {
			int was = g_role;
			g_wake = 0;
			grp_load_cfg();
			if (was != g_role) {
				memset(g_peers, 0, sizeof g_peers);
				last_ann = -1000;
				last_pull = -1000;
			}
			if (g_role != GROUP_ROLE_OFF && g_have_key) {
				if (!buf && !(buf = malloc(GROUP_REPLY_HDR + 4 + GROUP_BLOB_MAX + 16))) {
					g_state = "insufficient memory";
					cyg_thread_delay(GROUP_ANNOUNCE_S * 100);
					continue;
				}
				grp_refresh(buf);
			}
			last_cfg = now;
		}
		if (g_role == GROUP_ROLE_OFF || !g_have_key) {
			if (us >= 0) { close(us); us = -1; }
			if (ts >= 0) { close(ts); ts = -1; }
			if (buf) { free(buf); buf = NULL; }
			g_state = g_role == GROUP_ROLE_OFF ? "off" : "no group passphrase";
			cyg_thread_delay(100);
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
		if (now - last_ann >= GROUP_ANNOUNCE_S) {
			grp_announce(us);
			last_ann = now;
		}
		FD_ZERO(&r);
		FD_SET(us, &r);
		maxfd = us;
		if (ts >= 0) {
			FD_SET(ts, &r);
			if (ts > maxfd) maxfd = ts;
		}
		tv.tv_sec = 1;
		tv.tv_usec = 0;
		if (select(maxfd + 1, &r, 0, 0, &tv) > 0) {
			if (FD_ISSET(us, &r)) {
				struct sockaddr_in from;
				socklen_t fl = sizeof from;
				int n = recvfrom(us, in, sizeof in, 0, (struct sockaddr *)&from, &fl);
				if (n > 0 && grp_on_lan(from.sin_addr.s_addr))
					grp_heard(in, n, from.sin_addr.s_addr);
			}
			if (ts >= 0 && FD_ISSET(ts, &r))
				grp_serve(ts, buf);
		}
		if (g_role == GROUP_ROLE_CONTROLLER) {
			int c;
			g_state = grp_controller(&c) ? "another controller in the group" : "controller";
			continue;
		}
		{
			int c;
			struct grp_peer *ctl = grp_controller(&c);
			now = grp_now();
			if (!ctl) {
				g_state = "no controller heard";
				continue;
			}
			if (g_sync || group_should_pull(ctl->a.gen, ctl->a.hash, g_have_set ? g_gen : 0, g_hash, now, last_pull)) {
				g_sync = 0;
				last_pull = now;
				grp_pull(ctl, buf);
				grp_refresh(buf);
			}
			if (!memcmp(ctl->a.hash, g_hash, 16))
				g_state = c > 1 ? "in sync (two controllers heard)" : "in sync";
			else if (g_gap && g_gen == ctl->a.gen)
				g_state = "in sync, some networks could not follow";
			else if (strncmp(g_state, "controller not", 14) && strncmp(g_state, "transfer", 8) && strncmp(g_state, "package", 7) && strncmp(g_state, "saving", 6))
				g_state = "waiting";
		}
	}
}

void group_start(void)
{
	static void *stack;
	char v[32];

	if (g_started)
		return;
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

static int grp_json_str(char *out, int size, const char *s)
{
	int n = 0;
	if (size < 3)
		return 0;
	out[n++] = '"';
	for (; *s && n < size - 8; s++) {
		unsigned char c = (unsigned char)*s;
		if (c == '"' || c == '\\') { out[n++] = '\\'; out[n++] = c; }
		else if (c < 0x20 || c >= 0x7f) n += sprintf(out + n, "\\u%04x", c);
		else out[n++] = c;
	}
	out[n++] = '"';
	out[n] = 0;
	return n;
}

int group_state_json(char *buf, int size)
{
	static const char *const roles[] = { "off", "controller", "member" };
	char v[96], h[33], ctl_hash[16];
	struct grp_peer *ctl;
	long now = grp_now();
	int n = 0, i, first = 1, c;

	if (!g_started)
		grp_load_cfg();		/* no thread: show the stored settings */
	ctl = grp_controller(&c);
	memcpy(ctl_hash, g_role == GROUP_ROLE_CONTROLLER ? g_hash : ctl ? ctl->a.hash : g_hash, 16);
#define ADD(...) do { if (n < size) n += snprintf(buf + n, size - n, __VA_ARGS__); } while (0)
#define STR(s) do { if (n < size) n += grp_json_str(buf + n, size - n, s); } while (0)
	ADD("{\"role\":\"%s\",\"key\":%s,\"port\":%d,\"state\":", roles[g_role], g_have_key ? "true" : "false", GROUP_PORT);
	STR(g_started ? g_state : g_role == GROUP_ROLE_OFF ? "off" : "starting");
	v[0] = 0;
	CFG_get_strn(CFG_SYS_GROUP_SET, v, sizeof v);
	{
		struct group_set s;
		if (group_set_parse(v, &s)) group_set_parse("", &s);
		group_set_format(&s, v, sizeof v);
	}
	ADD(",\"set\":\"%s\"", v);
	v[0] = 0;
	CFG_get_strn(CFG_SYS_GROUP_MANAGED, v, sizeof v);
	ADD(",\"managed\":\"%s\"", g_role == GROUP_ROLE_MEMBER ? v : "");
	grp_hex(h, g_hash, 4);
	ADD(",\"gen\":%lu,\"hash\":\"%s\",\"gap\":%u,\"last\":", g_gen, h, g_gap);
	STR(g_last);
	ADD(",\"peers\":[");
	for (i = 0; i < GROUP_PEERS; i++) {
		struct grp_peer *p = &g_peers[i];
		struct in_addr ia;
		long age;
		if (!p->seen || (age = now - p->seen) > GROUP_PEER_AGE_S * 4)
			continue;
		ia.s_addr = p->ip;
		grp_hex(h, p->a.hash, 4);
		ADD("%s{\"mac\":\"%02x:%02x:%02x:%02x:%02x:%02x\",\"ip\":\"%s\",\"name\":", first ? "" : ",",
		    p->a.mac[0], p->a.mac[1], p->a.mac[2], p->a.mac[3], p->a.mac[4], p->a.mac[5], inet_ntoa(ia));
		STR(p->a.name);
		ADD(",\"fw\":");
		STR(p->a.fw);
		ADD(",\"role\":\"%s\",\"uplink\":\"%s\",\"gen\":%lu,\"hash\":\"%s\",\"age\":%ld,\"sync\":%s}",
		    p->a.role == GROUP_ROLE_CONTROLLER ? "controller" : "member", p->a.uplink == 2 ? "wifi" : "cable",
		    p->a.gen, h, age, !memcmp(p->a.hash, ctl_hash, 16) ? "true" : "false");
		first = 0;
	}
	ADD("]}");
#undef ADD
#undef STR
	return n < size ? n : size - 1;
}
#endif
