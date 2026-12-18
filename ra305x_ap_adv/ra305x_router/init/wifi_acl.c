/* Devices list (page: Network > Devices, ACTION=devices, ACTION=client and ACTION=wifiaccess;
 * applied by wlan_apply_runtime in init/lan_start.c, at once, without a restart, and read by
 * the DHCP servers for the fixed addresses).
 *
 * One list of devices, one entry per MAC, spread over DEV_KEYS settings keys SYS_DEV1, SYS_DEV2, ...:
 *   "aabbccddeeff|name|a.b.c.d|X|nets;..."
 *   name     0-16 bytes, no control characters, ';' '|' or '='
 *   a.b.c.d  the fixed address of the device (empty: none), one device each
 *   X        empty = default, A = allowed, B = blocked
 *   nets     the Wi-Fi networks the access applies to, digits 1-7 (empty: all)
 * SYS_WIFI_ALLOWNET = the networks open only to the allowed devices ("2,3"; empty: every
 * network is open to everyone except the blocked devices). On such a network the allowed
 * devices that apply to it are the only ones that join; on the others the blocked ones are
 * refused. The fixed address is the device's on every network (the DHCP server of the network
 * the address belongs to uses it). The older lists (SYS_WIFI_BLOCK*, SYS_WIFI_ALLOW*,
 * SYS_DHCP_RES*) are not read any more.
 * Built for the host with -DWIFI_ACL_HOST_TEST (tools/wifi_acl_test.c): the caller provides
 * CFG_get_str, CFG_set_str and the key numbers. */
#ifndef WIFI_ACL_HOST_TEST
#include <cfg_def.h>
#include <cfg_id.h>
#endif
#include <string.h>
#include <stdio.h>
#include <wifi_acl.h>
#include <ipv4_strict.h>

#define DEV_ITEM_MAX	64	/* room for the longest entry in the settings (DEV_ENTRY_LEN, 55 characters) and a NUL */
typedef char dev_item_room[(DEV_ITEM_MAX > DEV_ENTRY_LEN) ? 1 : -1];
#define DEV_API_ITEM_MAX	80	/* the longest entry of the page is 72 */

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

/* ---------------- the list ---------------- */

int dev_empty(const struct dev_ent *e)
{
	return !e->name[0] && dev_ip_none(e->ip) && e->access == DEV_DEFAULT;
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

/* index of the entry that has this fixed address (other than skip, -1 for none), or -1 */
static int dev_ip_owner(const struct dev_ent *e, int n, const unsigned char ip[4], int skip)
{
	int i;

	for (i = 0; i < n; i++)
		if (i != skip && !memcmp(e[i].ip, ip, 4))
			return i;
	return -1;
}

/* one entry of the settings text, l characters at s: 0, or -1 if it is not valid */
static int dev_item(const char *s, int l, struct dev_ent *d)
{
	char item[DEV_ITEM_MAX], *f[5], *p;
	int i, h, k;

	if (l >= DEV_ITEM_MAX)
		return -1;
	memcpy(item, s, l);
	item[l] = 0;
	f[0] = item;
	for (i = 1, p = item; i < 5; i++) {
		p = strchr(p, '|');
		if (!p)
			return -1;
		*p++ = 0;
		f[i] = p;
	}
	if (strchr(p, '|'))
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
	if (f[2][0] && (dev_ip_parse(f[2], d->ip) || !dev_ip_valid(d->ip)))
		return -1;
	if (f[3][0] && (f[3][1] || (f[3][0] != 'A' && f[3][0] != 'B')))
		return -1;
	d->access = f[3][0] == 'A' ? DEV_ALLOW : f[3][0] == 'B' ? DEV_BLOCK : DEV_DEFAULT;
	if (strlen(f[4]) > ACL_NETS)
		return -1;
	for (p = f[4]; *p; p++) {
		if (*p < '1' || *p > '0' + ACL_NETS)
			return -1;
		d->nets |= (unsigned char)(1u << (*p - '1'));
	}
	return 0;
}

int dev_cfg_parse(const char *s, struct dev_ent *e, int n, int max)
{
	struct dev_ent d;
	int l;

	while (s && *s && n < max) {
		l = strcspn(s, ";");
		if (!dev_item(s, l, &d) && dev_find(e, n, d.mac) < 0) {
			if (!dev_ip_none(d.ip) && dev_ip_owner(e, n, d.ip, -1) >= 0)
				memset(d.ip, 0, 4);
			if (!dev_empty(&d))
				e[n++] = d;
		}
		s += l;
		if (*s == ';')
			s++;
	}
	return n;
}

int dev_cfg_format(const struct dev_ent *e, int n, char out[][ACL_KEY_LEN + 1], int nkeys)
{
	char item[DEV_ITEM_MAX], ip[16], nets[ACL_NETS + 1];
	int i, k = 0, len, b, j;

	for (i = 0; i < nkeys; i++)
		out[i][0] = 0;
	for (i = 0; i < n; i++) {
		ip[0] = 0;
		if (!dev_ip_none(e[i].ip))
			dev_ip_format(e[i].ip, ip);
		for (b = 1, j = 0; b <= ACL_NETS; b++)
			if (e[i].nets & (1u << (b - 1)))
				nets[j++] = (char)('0' + b);
		nets[j] = 0;
		sprintf(item, "%02x%02x%02x%02x%02x%02x|%s|%s|%s|%s", e[i].mac[0], e[i].mac[1], e[i].mac[2],
			e[i].mac[3], e[i].mac[4], e[i].mac[5], e[i].name, ip,
			e[i].access == DEV_ALLOW ? "A" : e[i].access == DEV_BLOCK ? "B" : "", nets);
		len = strlen(item);
		while (k < nkeys && strlen(out[k]) + (out[k][0] ? 1 : 0) + len > ACL_KEY_LEN)
			k++;
		if (k >= nkeys)
			return -1;
		if (out[k][0])
			strcat(out[k], ";");
		strcat(out[k], item);
	}
	return 0;
}

/* ---------------- the page's text and changes ---------------- */

int dev_api_parse(const char *s, struct dev_ent *e, int max, char *err, int len)
{
	char item[DEV_API_ITEM_MAX], ms[18], ips[16], mo[18], *f[5], *p;
	struct dev_ent d;
	int n = 0, l, i, o, nf;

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
			if (nf == 5) {
				snprintf(err, len, "%.17s: too many fields", f[0]);
				return -1;
			}
		}
		for (i = nf; i < 5; i++)
			f[i] = (char *)"";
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
		if (f[2][0] && dev_ip_parse(f[2], d.ip)) {
			snprintf(err, len, "%s: address must be a.b.c.d", ms);
			return -1;
		}
		if (!dev_ip_none(d.ip) && !dev_ip_valid(d.ip)) {
			snprintf(err, len, "%s: not a usable device address", ms);
			return -1;
		}
		if (!strcmp(f[3], "allow"))
			d.access = DEV_ALLOW;
		else if (!strcmp(f[3], "block"))
			d.access = DEV_BLOCK;
		else if (f[3][0] && strcmp(f[3], "default")) {
			snprintf(err, len, "%s: access must be default, allow or block", ms);
			return -1;
		}
		if (acl_nets_check(f[4])) {
			snprintf(err, len, "%s: networks must be empty or 1-%d separated by commas, each once", ms, ACL_NETS);
			return -1;
		}
		d.nets = (unsigned char)acl_nets_parse(f[4]);
		if (dev_find(e, n, d.mac) >= 0) {
			snprintf(err, len, "%s: listed twice", ms);
			return -1;
		}
		o = dev_ip_none(d.ip) ? -1 : dev_ip_owner(e, n, d.ip, -1);
		if (o >= 0) {
			dev_ip_format(d.ip, ips);
			acl_mac_format(e[o].mac, mo);
			snprintf(err, len, "%s: address %s is already the fixed address of %s", ms, ips, mo);
			return -1;
		}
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

int dev_op(struct dev_ent *e, int n, int max, const char *op, const unsigned char mac[6], const char *name, const char *ip, char *err, int len)
{
	struct dev_ent *d;
	unsigned char a[4] = { 0, 0, 0, 0 };
	char ips[16], os[18];
	int i, o, acc = -1;

	if (!strcmp(op, "remove"))
		return dev_remove(e, n, mac);
	if (!strcmp(op, "allow"))
		acc = DEV_ALLOW;
	else if (!strcmp(op, "block"))
		acc = DEV_BLOCK;
	else if (!strcmp(op, "default"))
		acc = DEV_DEFAULT;
	else if (strcmp(op, "name") && strcmp(op, "fixip")) {
		snprintf(err, len, "OP must be disconnect, allow, block, default, name, fixip or remove");
		return -1;
	}
	if (name && acl_name_check(name)) {
		snprintf(err, len, "NAME must be up to %d bytes, without control characters, ';', '|' or '='", ACL_NAME_MAX);
		return -1;
	}
	i = dev_find(e, n, mac);
	if (!strcmp(op, "fixip") && ip && *ip) {
		if (dev_ip_parse(ip, a)) {
			snprintf(err, len, "IP must be a.b.c.d");
			return -1;
		}
		if (!dev_ip_valid(a)) {
			snprintf(err, len, "%s is not a usable device address", ip);
			return -1;
		}
		o = dev_ip_owner(e, n, a, i);
		if (o >= 0) {
			dev_ip_format(a, ips);
			acl_mac_format(e[o].mac, os);
			snprintf(err, len, "%s is already the fixed address of %s", ips, os);
			return -1;
		}
	}
	if (i < 0) {
		/* nothing to clear on a device that is not in the list */
		if (acc == DEV_DEFAULT || (!strcmp(op, "name") && !(name && *name)) || (!strcmp(op, "fixip") && !(ip && *ip)))
			return n;
		if (n >= max) {
			snprintf(err, len, "the list of devices is full (%d)", max);
			return -1;
		}
		memset(&e[n], 0, sizeof(e[n]));
		memcpy(e[n].mac, mac, 6);
		i = n++;
	}
	d = &e[i];
	if (acc >= 0) {
		d->access = (unsigned char)acc;
		if (name && *name)
			strcpy(d->name, name);
	} else if (!strcmp(op, "name"))
		strcpy(d->name, name ? name : "");
	else
		memcpy(d->ip, a, 4);
	if (dev_empty(d))
		n = dev_remove(e, n, mac);
	return n;
}

/* ---------------- Wi-Fi access ---------------- */

int dev_acl_build(const struct dev_ent *e, int n, int net, unsigned int allow_nets, unsigned char (*macs)[6], int *policy)
{
	int i, cnt = 0, allow = net >= 1 && net <= ACL_NETS && ((allow_nets >> (net - 1)) & 1);
	int want = allow ? DEV_ALLOW : DEV_BLOCK;

	for (i = 0; i < n; i++)
		if (e[i].access == want && (!e[i].nets || (net >= 1 && (e[i].nets & (1u << (net - 1))))))
			memcpy(macs[cnt++], e[i].mac, 6);
	*policy = allow ? 1 : cnt ? 2 : 0;
	return cnt;
}

extern int wlan_net_off(int n);	/* init/lan_start.c; a stub in the host test */

int acl_lockout(unsigned int nets, const struct dev_ent *e, int n, int req_net, const unsigned char req_mac[6], char *msg, int len)
{
	char m[18];
	unsigned char macs[DEV_MAX][6];
	const struct dev_ent *me;
	int net, policy, i, applies;

	if (n > DEV_MAX)
		n = DEV_MAX;
	/* a network switched off has no clients to shut out: it does not need an allowed device */
	for (net = 1; net <= ACL_NETS; net++)
		if ((nets & (1u << (net - 1))) && !wlan_net_off(net) && !dev_acl_build(e, n, net, nets, macs, &policy)) {
			snprintf(msg, len, "no device is allowed on network %d yet: allow at least one before opening it only to the allowed devices", net);
			return -1;
		}
	if (req_net < 1 || req_net > ACL_NETS)
		return 0;
	i = dev_find(e, n, req_mac);
	me = i >= 0 ? &e[i] : NULL;
	applies = me && (!me->nets || (me->nets & (1u << (req_net - 1))));
	acl_mac_format(req_mac, m);
	if (nets & (1u << (req_net - 1))) {
		if (!applies || me->access != DEV_ALLOW) {
			snprintf(msg, len, "this device (%s) is connected to network %d and is not allowed: allow it first, or it would be shut out", m, req_net);
			return -1;
		}
	} else if (applies && me->access == DEV_BLOCK) {
		snprintf(msg, len, "this device (%s) is the one you are using this page from: it cannot be blocked on network %d", m, req_net);
		return -1;
	}
	return 0;
}

/* ---------------- fixed addresses ---------------- */

int dev_fix_parse(const char *s, struct dev_fix *f, int n, int max)
{
	struct dev_ent d;
	int l;

	while (s && *s && n < max) {
		l = strcspn(s, ";");
		if (!dev_item(s, l, &d) && !dev_ip_none(d.ip)) {
			memcpy(f[n].mac, d.mac, 6);
			memcpy(f[n].ip, d.ip, 4);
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
};
/* no key missing (a short initializer would leave a silent zero) and none extra */
typedef char dev_ids_full[(sizeof(dev_ids) / sizeof(dev_ids[0]) == DEV_KEYS) ? 1 : -1];

int dev_load(struct dev_ent *e)
{
	char v[256 + 1];	/* CFG_get_str copies without a limit: room for a whole key */
	int k, n = 0;

	for (k = 0; k < DEV_KEYS; k++) {
		v[0] = 0;
		CFG_get_str(dev_ids[k], v);
		n = dev_cfg_parse(v, e, n, DEV_MAX);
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

int dev_save(const struct dev_ent *e, int n)
{
	char out[DEV_KEYS][ACL_KEY_LEN + 1], old[DEV_KEYS][ACL_KEY_LEN + 1];
	int k;

	if (n > DEV_MAX || dev_cfg_format(e, n, out, DEV_KEYS))
		return -1;
	dev_keys_get(old);
	for (k = 0; k < DEV_KEYS; k++)
		if (CFG_set_str(dev_ids[k], out[k]) < 0) {
			dev_keys_set(old);	/* no half-written list stays in RAM */
			return -2;
		}
	return 0;
}

int dev_fix_load(struct dev_fix *f, int max)
{
	char v[256 + 1];
	int k, n = 0;

	for (k = 0; k < DEV_KEYS; k++) {
		v[0] = 0;
		CFG_get_str(dev_ids[k], v);
		n = dev_fix_parse(v, f, n, max);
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
