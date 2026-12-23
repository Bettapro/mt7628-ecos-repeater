/* Devices list (page: Network > Devices, ACTION=devices, ACTION=client and ACTION=wifiaccess;
 * applied by wlan_apply_runtime in init/lan_start.c, at once, without a restart, and read by
 * the DHCP servers for the fixed addresses).
 *
 * One list of devices, one entry per MAC, spread over DEV_KEYS settings keys SYS_DEV1, SYS_DEV2, ...:
 *   "aabbccddeeff|name|tokens;..."
 *   name     0-16 bytes, no control characters, ';' '|' or '='
 *   tokens   no separators, "A250B3": letter A (allowed), B (blocked) or D (default), network
 *            digit 1-7, then the host number of the fixed address in that network (optional).
 *            Digit 0 stands for every network no other token names ("A0": allowed everywhere).
 * The host number is the offset from the start of the network's subnet: the address follows the
 * subnet when it changes. It is used only in NAT networks; one that no longer fits is ignored (and
 * kept). Unique in each network.
 * SYS_WIFI_ALLOWNET = the networks open only to the allowed devices ("2,3"; empty: every
 * network is open to everyone except the blocked devices). On such a network the devices allowed
 * on it are the only ones that join; on the others the ones blocked on it are refused.
 * Entries "mac12|name|a.b.c.d|X|nets" (one access, one address) are read and converted; they are
 * written in the format above at the next save. The older lists (SYS_WIFI_BLOCK*, SYS_WIFI_ALLOW*,
 * SYS_DHCP_RES*) are not read.
 * Built for the host with -DWIFI_ACL_HOST_TEST (tools/wifi_acl_test.c): the caller provides
 * CFG_get_str, CFG_set_str, the key numbers, net_extra_routed and net_extra_bridge_base. */
#ifndef WIFI_ACL_HOST_TEST
#include <cfg_def.h>
#include <cfg_id.h>
#endif
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#ifndef WIFI_ACL_HOST_TEST
#include <cyg/infra/diag.h>
#endif
#include <wifi_acl.h>
#include <ipv4_strict.h>

#define DEV_ITEM_MAX	128	/* room for the longest entry in the settings (DEV_ENTRY_LONG, 100 characters) and a NUL */
typedef char dev_item_room[(DEV_ITEM_MAX > DEV_ENTRY_LONG) ? 1 : -1];
#define DEV_API_ITEM_MAX	224	/* the longest entry of the page is 193 */
#define DEV_ALL_NETS	((1u << ACL_NETS) - 1)

extern int net_extra_routed(int n, unsigned long *ip, unsigned long *mask);	/* init/net_extra.c */
extern int net_extra_bridge_base(void);

static int acl_hex(int c)
{
	if (c >= '0' && c <= '9')
		return c - '0';
	if (c >= 'a' && c <= 'f')
		return c - 'a' + 10;
	if (c >= 'A' && c <= 'F')
		return c - 'A' + 10;
	return -1;
}

int acl_mac_parse(const char *s, unsigned char mac[6])
{
	int i, h, l;

	if (!s || strlen(s) != 17)
		return -1;
	for (i = 0; i < 6; i++) {
		h = acl_hex(s[i * 3]);
		l = acl_hex(s[i * 3 + 1]);
		if (h < 0 || l < 0 || (i < 5 && s[i * 3 + 2] != ':'))
			return -1;
		mac[i] = (unsigned char)(h * 16 + l);
	}
	return 0;
}

void acl_mac_format(const unsigned char mac[6], char out[18])
{
	sprintf(out, "%02x:%02x:%02x:%02x:%02x:%02x", mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
}

int acl_name_check(const char *s)
{
	const unsigned char *p = (const unsigned char *)s;

	if (!s || strlen(s) > ACL_NAME_MAX)
		return -1;
	for (; *p; p++)
		if (*p < 32 || *p == 127 || *p == ';' || *p == '|' || *p == '=')
			return -1;
	return 0;
}

unsigned int acl_nets_parse(const char *s)
{
	unsigned int nets = 0;

	for (; s && *s; s++)
		if (*s >= '1' && *s <= '0' + ACL_NETS)
			nets |= 1u << (*s - '1');
	return nets;
}

int acl_nets_check(const char *s)
{
	unsigned int seen = 0;

	if (!s)
		return -1;
	while (*s) {
		if (*s < '1' || *s > '0' + ACL_NETS || (seen & (1u << (*s - '1'))))
			return -1;
		seen |= 1u << (*s - '1');
		s++;
		if (*s == ',' && s[1])
			s++;
		else if (*s)
			return -1;
	}
	return 0;
}

void acl_nets_format(unsigned int nets, char *out)
{
	int n;

	*out = 0;
	for (n = 1; n <= ACL_NETS; n++)
		if (nets & (1u << (n - 1)))
			sprintf(out + strlen(out), "%s%d", *out ? "," : "", n);
}

/* ---------------- addresses ---------------- */

int dev_ip_parse(const char *s, unsigned char ip[4])
{
	int i, v, d;

	/* a.b.c.d, no leading zero (the DHCP servers and inet_aton would read it as octal) */
	if (!s || !ipv4_quad_ok(s, strlen(s)))
		return -1;
	for (i = 0; i < 4; i++) {
		v = 0;
		for (d = 0; d < 3 && *s >= '0' && *s <= '9'; d++, s++)
			v = v * 10 + (*s - '0');
		if (!d || v > 255 || (i < 3 && *s != '.'))
			return -1;
		ip[i] = (unsigned char)v;
		if (i < 3)
			s++;
	}
	return *s ? -1 : 0;
}

int dev_ip_valid(const unsigned char ip[4])
{
	return ip[0] >= 1 && ip[0] <= 223 && ip[0] != 127;
}

void dev_ip_format(const unsigned char ip[4], char out[16])
{
	sprintf(out, "%d.%d.%d.%d", ip[0], ip[1], ip[2], ip[3]);
}

static int dev_ip_none(const unsigned char ip[4])
{
	return !(ip[0] | ip[1] | ip[2] | ip[3]);
}

/* ---------------- addresses in the networks ---------------- */

static unsigned int ip_num(const unsigned char ip[4])
{
	return ((unsigned int)ip[0] << 24) | ((unsigned int)ip[1] << 16) | ((unsigned int)ip[2] << 8) | ip[3];
}

static void num_ip(unsigned int v, unsigned char ip[4])
{
	ip[0] = (unsigned char)(v >> 24);
	ip[1] = (unsigned char)(v >> 16);
	ip[2] = (unsigned char)(v >> 8);
	ip[3] = (unsigned char)v;
}

void dev_nets_load(struct dev_nets *nets)
{
	unsigned long ip, mask;
	unsigned char a[4], m[4];
	char v[256 + 1];
	unsigned int w;
	int n;

	memset(nets, 0, sizeof(*nets));
	for (n = 1; n <= ACL_NETS; n++)
		if (net_extra_routed(n, &ip, &mask)) {
			w = (unsigned int)ip;	/* network order: the 4 bytes as they are */
			memcpy(a, &w, 4);
			w = (unsigned int)mask;
			memcpy(m, &w, 4);
			nets->n[n - 1].ip = ip_num(a);
			nets->n[n - 1].mask = ip_num(m);
		}
	/* router and gateway modes: network 1 is the LAN, served by the main DHCP server */
	if (!net_extra_bridge_base()) {
		v[0] = 0;
		CFG_get_str(CFG_LAN_IP, v);
		if (dev_ip_parse(v, a))
			return;
		v[0] = 0;
		CFG_get_str(CFG_LAN_MSK, v);
		if (dev_ip_parse(v, m))
			return;
		nets->n[0].ip = ip_num(a);
		nets->n[0].mask = ip_num(m);
	}
}

int dev_host_addr(const struct dev_nets *nets, int net, unsigned int host, unsigned char ip[4])
{
	const struct dev_net *d;

	if (!nets || net < 1 || net > ACL_NETS || !nets->n[net - 1].mask)
		return DEV_ADDR_NONAT;
	d = &nets->n[net - 1];
	if (!host || host >= ~d->mask || ((d->ip & d->mask) | host) == d->ip)
		return DEV_ADDR_OUT;
	num_ip((d->ip & d->mask) | host, ip);
	return DEV_ADDR_OK;
}

int dev_addr_host(const struct dev_nets *nets, const unsigned char ip[4], int *net, unsigned int *host)
{
	unsigned char a[4];
	unsigned int v = ip_num(ip), h;
	int n;

	for (n = 1; n <= ACL_NETS; n++) {
		if (!nets || !nets->n[n - 1].mask || (v & nets->n[n - 1].mask) != (nets->n[n - 1].ip & nets->n[n - 1].mask))
			continue;
		h = v & ~nets->n[n - 1].mask;
		if (h > DEV_HOST_MAX || dev_host_addr(nets, n, h, a) != DEV_ADDR_OK)
			continue;
		*net = n;
		*host = h;
		return 0;
	}
	return -1;
}

/* ---------------- the list ---------------- */

/* 1 if there is something to save */
static int dev_kept(const struct dev_ent *e)
{
	int k;

	if (e->name[0] || e->allow || e->block)
		return 1;
	for (k = 0; k < ACL_NETS; k++)
		if (e->host[k])
			return 1;
	return 0;
}

int dev_empty(const struct dev_ent *e)
{
	/* an old entry whose address cannot be converted stays visible on the page until a save */
	return !dev_kept(e) && dev_ip_none(e->lost);
}

int dev_find(const struct dev_ent *e, int n, const unsigned char mac[6])
{
	int i;

	for (i = 0; i < n; i++)
		if (!memcmp(e[i].mac, mac, 6))
			return i;
	return -1;
}

int dev_remove(struct dev_ent *e, int n, const unsigned char mac[6])
{
	int i = dev_find(e, n, mac);

	if (i < 0)
		return n;
	memmove(&e[i], &e[i + 1], (n - i - 1) * sizeof(*e));
	return n - 1;
}

/* index of the entry that has this host number in network net (other than skip, -1 for none), or -1 */
static int dev_host_owner(const struct dev_ent *e, int n, int net, unsigned int host, int skip)
{
	int i;

	for (i = 0; i < n; i++)
		if (i != skip && e[i].host[net - 1] == host)
			return i;
	return -1;
}

static void dev_access(struct dev_ent *d, unsigned int nets, int access)
{
	d->allow = (unsigned char)(access == DEV_ALLOW ? d->allow | nets : d->allow & ~nets);
	d->block = (unsigned char)(access == DEV_BLOCK ? d->block | nets : d->block & ~nets);
}

/* "allow", "block", "default" or one letter A, B, D per network, into d: 0 or -1 */
static int dev_access_parse(const char *s, struct dev_ent *d)
{
	int k;

	d->allow = d->block = 0;
	if (!s[0] || !strcmp(s, "default"))
		return 0;
	if (!strcmp(s, "allow")) {
		d->allow = DEV_ALL_NETS;
		return 0;
	}
	if (!strcmp(s, "block")) {
		d->block = DEV_ALL_NETS;
		return 0;
	}
	if (strlen(s) != ACL_NETS)
		return -1;
	for (k = 0; k < ACL_NETS; k++) {
		if (s[k] != 'A' && s[k] != 'B' && s[k] != 'D')
			return -1;
		dev_access(d, 1u << k, s[k] == 'A' ? DEV_ALLOW : s[k] == 'B' ? DEV_BLOCK : DEV_DEFAULT);
	}
	return 0;
}

static int dev_tokens(const char *p, struct dev_ent *d)
{
	unsigned int seen = 0, host;
	int access, net, digits, rest = -1;

	while (*p) {
		if (*p != 'A' && *p != 'B' && *p != 'D')
			return -1;
		access = *p == 'A' ? DEV_ALLOW : *p == 'B' ? DEV_BLOCK : DEV_DEFAULT;
		p++;
		if (*p < '0' || *p > '0' + ACL_NETS)
			return -1;
		net = *p++ - '0';
		if (seen & (1u << net))
			return -1;
		seen |= 1u << net;
		if (*p == '0')
			return -1;
		for (host = 0, digits = 0; *p >= '0' && *p <= '9'; p++, digits++) {
			if (digits == 8)
				return -1;
			host = host * 10 + (*p - '0');
		}
		if (host > DEV_HOST_MAX || (!net && digits))
			return -1;
		if (!net) {
			rest = access;
			continue;
		}
		d->host[net - 1] = host;
		dev_access(d, 1u << (net - 1), access);
	}
	if (rest >= 0)
		dev_access(d, DEV_ALL_NETS & ~(seen >> 1), rest);
	return 0;
}

/* "a.b.c.d|X|nets" of an entry with one access and one address */
static int dev_item_old(char *ip, char *acc, const char *nets_txt, struct dev_ent *d, const struct dev_nets *nets)
{
	unsigned char a[4] = { 0, 0, 0, 0 };
	unsigned int bits = 0, host;
	const char *p;
	int net;

	if (ip[0] && (dev_ip_parse(ip, a) || !dev_ip_valid(a)))
		return -1;
	if (acc[0] && (acc[1] || (acc[0] != 'A' && acc[0] != 'B')))
		return -1;
	if (strlen(nets_txt) > ACL_NETS)
		return -1;
	for (p = nets_txt; *p; p++) {
		if (*p < '1' || *p > '0' + ACL_NETS)
			return -1;
		bits |= 1u << (*p - '1');
	}
	if (acc[0])
		dev_access(d, bits ? bits : DEV_ALL_NETS, acc[0] == 'A' ? DEV_ALLOW : DEV_BLOCK);
	if (ip[0]) {
		if (!dev_addr_host(nets, a, &net, &host))
			d->host[net - 1] = host;
		else
			memcpy(d->lost, a, 4);
	}
	return 0;
}

/* one entry of the settings text, l characters at s: 0, or -1 if it is not valid */
static int dev_item(const char *s, int l, struct dev_ent *d, const struct dev_nets *nets)
{
	char item[DEV_ITEM_MAX], *f[5], *p;
	int i, h, k, nf;

	if (l >= DEV_ITEM_MAX)
		return -1;
	memcpy(item, s, l);
	item[l] = 0;
	p = item;
	for (nf = 0;;) {
		f[nf++] = p;
		p = strchr(p, '|');
		if (!p)
			break;
		*p++ = 0;
		if (nf == 5)
			return -1;
	}
	if (nf != 3 && nf != 5)
		return -1;
	memset(d, 0, sizeof(*d));
	if (strlen(f[0]) != 12)
		return -1;
	for (i = 0; i < 6; i++) {
		h = acl_hex(f[0][2 * i]);
		k = acl_hex(f[0][2 * i + 1]);
		if (h < 0 || k < 0)
			return -1;
		d->mac[i] = (unsigned char)(h * 16 + k);
	}
	if (acl_name_check(f[1]))
		return -1;
	strcpy(d->name, f[1]);
	return nf == 3 ? dev_tokens(f[2], d) : dev_item_old(f[2], f[3], f[4], d, nets);
}

int dev_cfg_parse(const char *s, struct dev_ent *e, int n, int max, const struct dev_nets *nets)
{
	struct dev_ent d;
	int l, k;

	while (s && *s && n < max) {
		l = strcspn(s, ";");
		if (!dev_item(s, l, &d, nets) && dev_find(e, n, d.mac) < 0) {
			for (k = 0; k < ACL_NETS; k++)
				if (d.host[k] && dev_host_owner(e, n, k + 1, d.host[k], -1) >= 0)
					d.host[k] = 0;
			if (!dev_empty(&d))
				e[n++] = d;
		}
		s += l;
		if (*s == ';')
			s++;
	}
	return n;
}

static void dev_token(char *item, int access, int net, unsigned int host)
{
	item += strlen(item);
	item += sprintf(item, "%c%d", access == DEV_ALLOW ? 'A' : access == DEV_BLOCK ? 'B' : 'D', net);
	if (host)
		sprintf(item, "%u", host);
}

static void dev_item_format(const struct dev_ent *e, char item[DEV_ITEM_MAX])
{
	int acc[ACL_NETS], count[3] = { 0, 0, 0 }, k, rest = 0, plain = 0, best;

	sprintf(item, "%02x%02x%02x%02x%02x%02x|%s|", e->mac[0], e->mac[1], e->mac[2], e->mac[3], e->mac[4], e->mac[5], e->name);
	for (k = 0; k < ACL_NETS; k++) {
		acc[k] = (e->allow >> k) & 1 ? DEV_ALLOW : (e->block >> k) & 1 ? DEV_BLOCK : DEV_DEFAULT;
		if (!e->host[k]) {
			count[acc[k]]++;
			plain++;
		}
	}
	/* the shortest form: list the networks with an access (rest = 0), or "A0"/"B0" and the ones that differ */
	best = count[DEV_ALLOW] + count[DEV_BLOCK];
	for (k = DEV_ALLOW; k <= DEV_BLOCK; k++)
		if (1 + plain - count[k] < best) {
			best = 1 + plain - count[k];
			rest = k;
		}
	if (rest)
		dev_token(item, rest, 0, 0);
	for (k = 0; k < ACL_NETS; k++)
		if (e->host[k] || acc[k] != rest)
			dev_token(item, acc[k], k + 1, e->host[k]);
}

/* fills out (NULL: only measures) and returns the characters the entries take in keys of
 * ACL_KEY_LEN + 1, which may go beyond nkeys of them */
static int dev_pack(const struct dev_ent *e, int n, char out[][ACL_KEY_LEN + 1], int nkeys)
{
	char item[DEV_ITEM_MAX];
	int i, k = 0, used = 0, len;

	for (i = 0; out && i < nkeys; i++)
		out[i][0] = 0;
	for (i = 0; i < n; i++) {
		if (!dev_kept(&e[i]))
			continue;
		dev_item_format(&e[i], item);
		len = strlen(item);
		if (used && used + 1 + len > ACL_KEY_LEN) {
			k++;
			used = 0;
		}
		if (out && k < nkeys) {
			if (used)
				strcat(out[k], ";");
			strcat(out[k], item);
		}
		used += len + (used ? 1 : 0);
	}
	return k * (ACL_KEY_LEN + 1) + used;
}

int dev_cfg_format(const struct dev_ent *e, int n, char out[][ACL_KEY_LEN + 1], int nkeys)
{
	return dev_pack(e, n, out, nkeys) <= nkeys * (ACL_KEY_LEN + 1) ? 0 : -1;
}

int dev_space(const struct dev_ent *e, int n)
{
	int all = DEV_KEYS * (ACL_KEY_LEN + 1);

	return (dev_pack(e, n, NULL, DEV_KEYS) * 100 + all - 1) / all;
}

/* ---------------- the page's text and changes ---------------- */

/* "n=a.b.c.d,n=*,..." of one entry of the page into d: 0, or -1 and the reason in err */
static int dev_api_addr(char *s, struct dev_ent *d, const char *ms, const struct dev_nets *nets, const struct dev_ent *cur, int ncur, char *err, int len)
{
	unsigned char a[4];
	unsigned int seen = 0, host;
	char *p, *next;
	int net, at, i;

	for (p = s; p && *p; p = next) {
		next = strchr(p, ',');
		if (next)
			*next++ = 0;
		if (p[0] < '1' || p[0] > '0' + ACL_NETS || p[1] != '=' || (seen & (1u << (p[0] - '1')))) {
			snprintf(err, len, "%s: addresses must be n=a.b.c.d, one for each network 1-%d", ms, ACL_NETS);
			return -1;
		}
		net = p[0] - '0';
		seen |= 1u << (net - 1);
		p += 2;
		if (!strcmp(p, "*")) {
			i = dev_find(cur, ncur, d->mac);
			if (i >= 0)
				d->host[net - 1] = cur[i].host[net - 1];
			continue;
		}
		if (dev_ip_parse(p, a)) {
			snprintf(err, len, "%s: address must be a.b.c.d", ms);
			return -1;
		}
		if (!nets->n[net - 1].mask) {
			snprintf(err, len, "%s: network %d has no addresses of this device: reserve %s on the main router", ms, net, p);
			return -1;
		}
		if (dev_addr_host(nets, a, &at, &host) || at != net) {
			snprintf(err, len, "%s: %s is not a device address of network %d", ms, p, net);
			return -1;
		}
		d->host[net - 1] = host;
	}
	return 0;
}

/* 0, or -1 and the reason in err when a host number of d is taken by another entry */
static int dev_addr_free(const struct dev_ent *e, int n, const struct dev_ent *d, int skip, const struct dev_nets *nets, const char *ms, char *err, int len)
{
	unsigned char a[4];
	char ips[16], mo[18];
	int k, o;

	for (k = 0; k < ACL_NETS; k++) {
		if (!d->host[k])
			continue;
		o = dev_host_owner(e, n, k + 1, d->host[k], skip);
		if (o < 0)
			continue;
		acl_mac_format(e[o].mac, mo);
		if (dev_host_addr(nets, k + 1, d->host[k], a) == DEV_ADDR_OK)
			dev_ip_format(a, ips);
		else
			snprintf(ips, sizeof ips, "stored");
		snprintf(err, len, "%s%s%s address is already the fixed address of %s on network %d", ms, *ms ? ": " : "", ips, mo, k + 1);
		return -1;
	}
	return 0;
}

int dev_api_parse(const char *s, struct dev_ent *e, int max, const struct dev_nets *nets, const struct dev_ent *cur, int ncur, char *err, int len)
{
	char item[DEV_API_ITEM_MAX], ms[18], *f[4], *p;
	struct dev_ent d;
	int n = 0, l, i, nf;

	while (s && *s) {
		l = strcspn(s, ";");
		if (l >= DEV_API_ITEM_MAX) {
			snprintf(err, len, "%.17s: entry too long", s);
			return -1;
		}
		memcpy(item, s, l);
		item[l] = 0;
		s += l;
		if (*s == ';')
			s++;
		if (!l)
			continue;
		nf = 0;
		p = item;
		for (;;) {
			f[nf++] = p;
			p = strchr(p, '|');
			if (!p)
				break;
			*p++ = 0;
			if (nf == 4) {
				snprintf(err, len, "%.17s: too many fields", f[0]);
				return -1;
			}
		}
		for (i = nf; i < 4; i++)
			f[i] = item + l;	/* the empty string */
		memset(&d, 0, sizeof d);
		if (acl_mac_parse(f[0], d.mac)) {
			snprintf(err, len, "%.17s: MAC must be aa:bb:cc:dd:ee:ff", f[0]);
			return -1;
		}
		acl_mac_format(d.mac, ms);
		if (d.mac[0] & 1) {
			snprintf(err, len, "%s: not a device address (multicast)", ms);
			return -1;
		}
		if (acl_name_check(f[1])) {
			snprintf(err, len, "%s: name must be up to %d bytes, without control characters, ';', '|' or '='", ms, ACL_NAME_MAX);
			return -1;
		}
		strcpy(d.name, f[1]);
		if (dev_access_parse(f[2], &d)) {
			snprintf(err, len, "%s: access must be default, allow, block or one of A, B, D for each network", ms);
			return -1;
		}
		if (dev_api_addr(f[3], &d, ms, nets, cur, ncur, err, len))
			return -1;
		if (dev_find(e, n, d.mac) >= 0) {
			snprintf(err, len, "%s: listed twice", ms);
			return -1;
		}
		if (dev_addr_free(e, n, &d, -1, nets, ms, err, len))
			return -1;
		if (dev_empty(&d))
			continue;
		if (n >= max) {
			snprintf(err, len, "%s: the list is full (at most %d devices)", ms, max);
			return -1;
		}
		e[n++] = d;
	}
	return n;
}

int dev_op(struct dev_ent *e, int n, int max, const struct dev_nets *nets, const char *op, const unsigned char mac[6], const char *name, const char *arg, int net, char *err, int len)
{
	struct dev_ent *d, t;
	unsigned char a[4];
	unsigned int host = 0, target;
	int i, at = 0, acc = -1;

	if (!strcmp(op, "remove"))
		return dev_remove(e, n, mac);
	if (!strcmp(op, "allow"))
		acc = DEV_ALLOW;
	else if (!strcmp(op, "block"))
		acc = DEV_BLOCK;
	else if (!strcmp(op, "default"))
		acc = DEV_DEFAULT;
	else if (strcmp(op, "name") && strcmp(op, "fixip") && strcmp(op, "access")) {
		snprintf(err, len, "OP must be disconnect, allow, block, default, access, name, fixip or remove");
		return -1;
	}
	if (name && acl_name_check(name)) {
		snprintf(err, len, "NAME must be up to %d bytes, without control characters, ';', '|' or '='", ACL_NAME_MAX);
		return -1;
	}
	i = dev_find(e, n, mac);
	if (i >= 0)
		t = e[i];
	else {
		memset(&t, 0, sizeof(t));
		memcpy(t.mac, mac, 6);
	}
	if (acc >= 0) {
		target = t.allow | t.block;
		if (net >= 1 && net <= ACL_NETS) {
			/* the client is on NET: a change that skipped it would leave it as it was, so
			 * only an entry alike on every network is changed on all of them */
			if (!target || t.allow == DEV_ALL_NETS || t.block == DEV_ALL_NETS)
				target = DEV_ALL_NETS;
			else
				target = 1u << (net - 1);
		} else if (t.allow && t.block) {
			snprintf(err, len, "this device is allowed on some networks and blocked on others: change it in Network > Devices");
			return -1;
		}
		dev_access(&t, target ? target : DEV_ALL_NETS, acc);
		if (name && *name)
			strcpy(t.name, name);
	} else if (!strcmp(op, "access")) {
		if (!arg || dev_access_parse(arg, &t)) {
			snprintf(err, len, "ACC must be default, allow, block or one of A, B, D for each network");
			return -1;
		}
	} else if (!strcmp(op, "name"))
		strcpy(t.name, name ? name : "");
	else if (arg && *arg) {
		if (dev_ip_parse(arg, a)) {
			snprintf(err, len, "IP must be a.b.c.d");
			return -1;
		}
		if (dev_addr_host(nets, a, &at, &host)) {
			snprintf(err, len, "%s is not a device address of a NAT network of this unit: reserve it on the main router", arg);
			return -1;
		}
		t.host[at - 1] = host;
		memset(t.lost, 0, 4);
		if (dev_host_owner(e, n, at, host, i) >= 0) {
			char mo[18];

			acl_mac_format(e[dev_host_owner(e, n, at, host, i)].mac, mo);
			snprintf(err, len, "%s is already the fixed address of %s", arg, mo);
			return -1;
		}
	} else {
		/* with the client's network given, the addresses of the other networks stay */
		if (net >= 1 && net <= ACL_NETS)
			t.host[net - 1] = 0;
		else {
			memset(t.host, 0, sizeof(t.host));
			memset(t.lost, 0, 4);
		}
	}
	if (dev_empty(&t))
		return dev_remove(e, n, mac);
	if (i < 0) {
		if (n >= max) {
			snprintf(err, len, "the list of devices is full (%d)", max);
			return -1;
		}
		i = n++;
	}
	d = &e[i];
	*d = t;
	return n;
}

/* ---------------- Wi-Fi access ---------------- */

int dev_acl_build(const struct dev_ent *e, int n, int net, unsigned int allow_nets, unsigned char (*macs)[6], int *policy)
{
	unsigned int bit = net >= 1 && net <= ACL_NETS ? 1u << (net - 1) : 0;
	int i, cnt = 0, allow = (allow_nets & bit) != 0;

	for (i = 0; i < n; i++)
		if ((allow ? e[i].allow : e[i].block) & bit) {
			if (macs)
				memcpy(macs[cnt], e[i].mac, 6);
			cnt++;
		}
	*policy = allow ? 1 : cnt ? 2 : 0;
	return cnt;
}

extern int wlan_net_off(int n);	/* init/lan_start.c; a stub in the host test */

int acl_lockout(unsigned int nets, const struct dev_ent *e, int n, int req_net, const unsigned char req_mac[6], char *msg, int len)
{
	char m[18];
	const struct dev_ent *me;
	unsigned int bit;
	int net, policy, i;

	/* more than the driver takes would be left out without a word */
	for (net = 1; net <= ACL_NETS; net++) {
		bit = 1u << (net - 1);
		if (dev_acl_build(e, n, net, bit, NULL, &policy) > DEV_ACL_MAX) {
			snprintf(msg, len, "more than %d devices allowed on network %d: the Wi-Fi driver takes no more", DEV_ACL_MAX, net);
			return -1;
		}
		if (dev_acl_build(e, n, net, 0, NULL, &policy) > DEV_ACL_MAX) {
			snprintf(msg, len, "more than %d devices blocked on network %d: the Wi-Fi driver takes no more", DEV_ACL_MAX, net);
			return -1;
		}
	}
	/* a network switched off has no clients to shut out: it does not need an allowed device */
	for (net = 1; net <= ACL_NETS; net++)
		if ((nets & (1u << (net - 1))) && !wlan_net_off(net) && !dev_acl_build(e, n, net, nets, NULL, &policy)) {
			snprintf(msg, len, "no device is allowed on network %d yet: allow at least one before opening it only to the allowed devices", net);
			return -1;
		}
	if (req_net < 1 || req_net > ACL_NETS)
		return 0;
	i = dev_find(e, n, req_mac);
	me = i >= 0 ? &e[i] : NULL;
	bit = 1u << (req_net - 1);
	acl_mac_format(req_mac, m);
	if (nets & bit) {
		if (!me || !(me->allow & bit)) {
			snprintf(msg, len, "this device (%s) is connected to network %d and is not allowed: allow it first, or it would be shut out", m, req_net);
			return -1;
		}
	} else if (me && (me->block & bit)) {
		snprintf(msg, len, "this device (%s) is the one you are using this page from: it cannot be blocked on network %d", m, req_net);
		return -1;
	}
	return 0;
}

/* ---------------- fixed addresses ---------------- */

int dev_fix_parse(const char *s, struct dev_fix *f, int n, int max, int net, const struct dev_nets *nets)
{
	struct dev_ent d;
	int l;

	while (s && *s && n < max) {
		l = strcspn(s, ";");
		if (!dev_item(s, l, &d, nets) && d.host[net - 1] &&
		    dev_host_addr(nets, net, d.host[net - 1], f[n].ip) == DEV_ADDR_OK) {
			memcpy(f[n].mac, d.mac, 6);
			n++;
		}
		s += l;
		if (*s == ';')
			s++;
	}
	return n;
}

int dev_fix_find(const struct dev_fix *f, int n, const unsigned char mac[6], const unsigned char net[4], const unsigned char mask[4], unsigned char ip[4])
{
	int i, k, inside, host, bcast;

	for (i = 0; i < n; i++) {
		if (memcmp(f[i].mac, mac, 6))
			continue;
		inside = 1;
		host = 0;
		bcast = 1;
		for (k = 0; k < 4; k++) {
			if ((f[i].ip[k] & mask[k]) != (net[k] & mask[k]))
				inside = 0;
			if (f[i].ip[k] & ~mask[k] & 0xff)
				host = 1;
			if ((f[i].ip[k] | mask[k]) != 0xff)
				bcast = 0;
		}
		if (inside && host && !bcast && memcmp(f[i].ip, net, 4)) {
			memcpy(ip, f[i].ip, 4);
			return 1;
		}
	}
	return 0;
}

int dev_fix_other(const struct dev_fix *f, int n, const unsigned char ip[4], const unsigned char mac[6])
{
	int i;

	for (i = 0; i < n; i++)
		if (!memcmp(f[i].ip, ip, 4) && memcmp(f[i].mac, mac, 6))
			return 1;
	return 0;
}

/* ---------------- settings ---------------- */

static const int dev_ids[] = {
	CFG_SYS_DEV1, CFG_SYS_DEV2, CFG_SYS_DEV3, CFG_SYS_DEV4, CFG_SYS_DEV5, CFG_SYS_DEV6,
	CFG_SYS_DEV7, CFG_SYS_DEV8, CFG_SYS_DEV9, CFG_SYS_DEV10, CFG_SYS_DEV11, CFG_SYS_DEV12,
	CFG_SYS_DEV13, CFG_SYS_DEV14, CFG_SYS_DEV15, CFG_SYS_DEV16,
};
/* no key missing (a short initializer would leave a silent zero) and none extra */
typedef char dev_ids_full[(sizeof(dev_ids) / sizeof(dev_ids[0]) == DEV_KEYS) ? 1 : -1];

int dev_load(struct dev_ent *e)
{
	char v[256 + 1];	/* CFG_get_str copies without a limit: room for a whole key */
	struct dev_nets nets;
	int k, n = 0;

	dev_nets_load(&nets);
	for (k = 0; k < DEV_KEYS; k++) {
		v[0] = 0;
		CFG_get_str(dev_ids[k], v);
		n = dev_cfg_parse(v, e, n, DEV_MAX, &nets);
	}
	return n;
}

/* the current text of the SYS_DEV keys, to put back after a failed change */
void dev_keys_get(char out[][ACL_KEY_LEN + 1])
{
	int k;

	for (k = 0; k < DEV_KEYS; k++) {
		out[k][0] = 0;
		CFG_get_str(dev_ids[k], out[k]);
	}
}

void dev_keys_set(char in[][ACL_KEY_LEN + 1])
{
	int k;

	for (k = 0; k < DEV_KEYS; k++)
		CFG_set_str(dev_ids[k], in[k]);
}

/* an old entry's address that is in no NAT network leaves the settings with this save */
static void dev_log_lost(char old[][ACL_KEY_LEN + 1])
{
	struct dev_nets nets;
	struct dev_ent d;
	const char *s;
	char ips[16], ms[18];
	int k, l;

	dev_nets_load(&nets);
	for (k = 0; k < DEV_KEYS; k++)
		for (s = old[k]; *s; s += s[l] ? l + 1 : l) {
			l = strcspn(s, ";");
			if (dev_item(s, l, &d, &nets) || dev_ip_none(d.lost))
				continue;
			dev_ip_format(d.lost, ips);
			acl_mac_format(d.mac, ms);
			diag_printf("Devices list: fixed address %s of %s dropped (in no NAT network of this unit)\n", ips, ms);
		}
}

int dev_save(const struct dev_ent *e, int n)
{
	char (*out)[ACL_KEY_LEN + 1], (*old)[ACL_KEY_LEN + 1];
	int k, rc = 0;

	if (n > DEV_MAX || dev_space(e, n) > 100)
		return -1;
	/* 4 KB each: too much for the caller's stack */
	out = malloc(2 * DEV_KEYS * (ACL_KEY_LEN + 1));
	if (!out)
		return -2;
	old = out + DEV_KEYS;
	dev_cfg_format(e, n, out, DEV_KEYS);
	dev_keys_get(old);
	for (k = 0; k < DEV_KEYS; k++)
		if (CFG_set_str(dev_ids[k], out[k]) < 0) {
			dev_keys_set(old);	/* no half-written list stays in RAM */
			rc = -2;
			break;
		}
	if (!rc)
		dev_log_lost(old);
	free(out);
	return rc;
}

int dev_fix_load(struct dev_fix *f, int max, int net, const unsigned char ip[4], const unsigned char mask[4])
{
	struct dev_nets nets;
	char v[256 + 1];
	int k, n = 0;

	if (net < 1 || net > ACL_NETS)
		return 0;
	/* the subnet the server runs with: the settings may already hold the next one */
	memset(&nets, 0, sizeof(nets));
	nets.n[net - 1].ip = ip_num(ip);
	nets.n[net - 1].mask = ip_num(mask);
	for (k = 0; k < DEV_KEYS; k++) {
		v[0] = 0;
		CFG_get_str(dev_ids[k], v);
		n = dev_fix_parse(v, f, n, max, net, &nets);
	}
	return n;
}

unsigned int acl_allow_nets(void)
{
	char v[256 + 1];

	v[0] = 0;
	CFG_get_str(CFG_SYS_WIFI_ALLOWNET, v);
	return acl_nets_parse(v);
}

/* the whole text is a number -95..-50 (the driver accepts -100..-1, this is the range the page
 * and the old global key use), else 0 */
static int rssi_val(const char *s, int len)
{
	int i = 0, v = 0, neg = 0;

	if (len > 0 && s[0] == '-') {
		neg = 1;
		i = 1;
	}
	if (i >= len || len - i > 3)
		return 0;
	for (; i < len; i++) {
		if (s[i] < '0' || s[i] > '9')
			return 0;
		v = v * 10 + (s[i] - '0');
	}
	v = neg ? -v : v;
	return v < -95 || v > -50 ? 0 : v;
}

int rssi_net_get(const char *list, const char *global, int net)
{
	int k = 1;
	const char *p, *e;

	if (net < 1 || net > ACL_NETS)
		return 0;
	if (!list || !list[0])
		return global ? rssi_val(global, (int)strlen(global)) : 0;
	for (p = list; k < net; k++) {
		e = strchr(p, ';');
		if (!e)
			return 0;
		p = e + 1;
	}
	e = strchr(p, ';');
	return rssi_val(p, e ? (int)(e - p) : (int)strlen(p));
}

int rssi_net_parse(const char *in, char *out, int len)
{
	int k, o = 0;
	const char *p = in, *e;

	if (!in || len < ACL_NETS * 4 + 1)
		return -1;
	for (k = 0; k < ACL_NETS; k++) {
		int v = 0, neg = 0, i = 0, n;

		e = strchr(p, ';');
		if (k < ACL_NETS - 1 ? e == NULL : e != NULL)
			return -1;
		n = e ? (int)(e - p) : (int)strlen(p);
		if (n < 1 || n > 3)
			return -1;
		if (p[0] == '-') {
			neg = 1;
			i = 1;
		}
		if (i >= n)
			return -1;
		for (; i < n; i++) {
			if (p[i] < '0' || p[i] > '9')
				return -1;
			v = v * 10 + (p[i] - '0');
		}
		if (neg)
			v = -v;
		if (v != 0 && (v < -90 || v > -60))
			return -1;
		o += snprintf(out + o, len - o, "%s%d", k ? ";" : "", v);
		p = e ? e + 1 : p;
	}
	return 0;
}

int rssi_net_set(const char *list, const char *global, int net, int value, char *out, int len)
{
	int k, o = 0;

	if (net < 1 || net > ACL_NETS || !out || len < ACL_NETS * 4 + 1)
		return -1;
	if (value != 0 && (value < -90 || value > -60))
		return -1;
	for (k = 1; k <= ACL_NETS; k++) {
		int v = k == net ? value : rssi_net_get(list, global, k);

		o += snprintf(out + o, len - o, "%s%d", k > 1 ? ";" : "", v);
	}
	return 0;
}
