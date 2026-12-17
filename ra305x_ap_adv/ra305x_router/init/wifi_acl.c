/* Wi-Fi access lists (page: Network > Client access, ACTION=client and ACTION=wifiaccess;
 * applied by wlan_apply_runtime in init/lan_start.c, at once, without a restart).
 *
 * Two lists of devices, each "mac[=name];mac[=name];..." spread over ACL_KEYS settings keys
 * (the first key of the blocked list is the older SYS_WIFI_BLOCK, which held "mac;mac"):
 *   blocked  SYS_WIFI_BLOCK, SYS_WIFI_BLOCK2..5   refused on the networks open to everyone
 *   allowed  SYS_WIFI_ALLOW1..5                   the only devices of the networks open only
 *                                                 to the allowed devices
 * SYS_WIFI_ALLOWNET = the networks open only to the allowed devices ("2,3"; empty: every
 * network is open to everyone except the blocked devices, as before). A device is in one list
 * at most: blocking it removes it from the allowed ones and allowing it unblocks it.
 * Names are optional, up to 16 bytes, without control characters, ';' or '='.
 * Built for the host with -DWIFI_ACL_HOST_TEST (tools/wifi_acl_test.c): the caller provides
 * CFG_get_str, CFG_set_str and the key numbers. */
#ifndef WIFI_ACL_HOST_TEST
#include <cfg_def.h>
#include <cfg_id.h>
#endif
#include <string.h>
#include <stdio.h>
#include <wifi_acl.h>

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
		if (*p < 32 || *p == 127 || *p == ';' || *p == '=')
			return -1;
	return 0;
}

int acl_find(const struct acl_ent *e, int n, const unsigned char mac[6])
{
	int i;

	for (i = 0; i < n; i++)
		if (!memcmp(e[i].mac, mac, 6))
			return i;
	return -1;
}

int acl_remove(struct acl_ent *e, int n, const unsigned char mac[6])
{
	int i = acl_find(e, n, mac);

	if (i < 0)
		return n;
	memmove(&e[i], &e[i + 1], (n - i - 1) * sizeof(*e));
	return n - 1;
}

int acl_parse(const char *s, struct acl_ent *e, int n, int max)
{
	char item[18 + ACL_NAME_MAX + 1], mac[18];
	int l;

	while (s && *s && n < max) {
		l = strcspn(s, ";");
		if (l < (int)sizeof(item)) {
			memcpy(item, s, l);
			item[l] = 0;
			memcpy(mac, item, 17);
			mac[17] = 0;
			if (l >= 17 && (l == 17 || item[17] == '=') && !acl_mac_parse(mac, e[n].mac)
				&& !acl_name_check(l > 17 ? item + 18 : "") && acl_find(e, n, e[n].mac) < 0) {
				strcpy(e[n].name, l > 17 ? item + 18 : "");
				n++;
			}
		}
		s += l;
		if (*s == ';')
			s++;
	}
	return n;
}

int acl_format(const struct acl_ent *e, int n, char out[][ACL_KEY_LEN + 1], int nkeys)
{
	char item[18 + ACL_NAME_MAX + 1];
	int i, k = 0, len;

	for (i = 0; i < nkeys; i++)
		out[i][0] = 0;
	for (i = 0; i < n; i++) {
		acl_mac_format(e[i].mac, item);
		if (e[i].name[0]) {
			strcat(item, "=");
			strcat(item, e[i].name);
		}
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

int acl_lockout(unsigned int nets, const struct acl_ent *allowed, int n, int req_net, const unsigned char req_mac[6], char *msg, int len)
{
	char m[18];

	if (nets && !n) {
		snprintf(msg, len, "no device is allowed yet: allow at least one before opening a network only to the allowed devices");
		return -1;
	}
	if (req_net >= 1 && req_net <= ACL_NETS && (nets & (1u << (req_net - 1))) && acl_find(allowed, n, req_mac) < 0) {
		acl_mac_format(req_mac, m);
		snprintf(msg, len, "this device (%s) is connected to network %d and is not allowed: allow it first, or it would be shut out", m, req_net);
		return -1;
	}
	return 0;
}

static const int acl_ids[2][ACL_KEYS] = {
	{ CFG_SYS_WIFI_BLOCK, CFG_SYS_WIFI_BLOCK2, CFG_SYS_WIFI_BLOCK3, CFG_SYS_WIFI_BLOCK4, CFG_SYS_WIFI_BLOCK5 },
	{ CFG_SYS_WIFI_ALLOW1, CFG_SYS_WIFI_ALLOW2, CFG_SYS_WIFI_ALLOW3, CFG_SYS_WIFI_ALLOW4, CFG_SYS_WIFI_ALLOW5 },
};

int acl_load(int list, struct acl_ent *e)
{
	char v[256 + 1];	/* CFG_get_str copies without a limit: room for a whole key */
	int k, n = 0;

	for (k = 0; k < ACL_KEYS; k++) {
		v[0] = 0;
		CFG_get_str(acl_ids[list][k], v);
		n = acl_parse(v, e, n, ACL_MAX);
	}
	return n;
}

int acl_save(int list, const struct acl_ent *e, int n)
{
	char out[ACL_KEYS][ACL_KEY_LEN + 1];
	int k;

	if (n > ACL_MAX || acl_format(e, n, out, ACL_KEYS))
		return -1;
	for (k = 0; k < ACL_KEYS; k++)
		if (CFG_set_str(acl_ids[list][k], out[k]) < 0)
			return -1;
	return 0;
}

unsigned int acl_allow_nets(void)
{
	char v[256 + 1];

	v[0] = 0;
	CFG_get_str(CFG_SYS_WIFI_ALLOWNET, v);
	return acl_nets_parse(v);
}
