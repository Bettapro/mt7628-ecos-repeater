/* Host test for the devices list (init/wifi_acl.c): addresses, names, parsing and formatting of
 * the settings text and of the page's text, spreading over the settings keys, per-network
 * ACLs, changes of one device, lockout checks, fixed addresses for the DHCP servers. Built by
 * tools/test_wifi_ui.py with -DWIFI_ACL_HOST_TEST. */
#include <assert.h>
#include <string.h>
#include <stdio.h>

/* settings: the keys of the list and the networks, numbered for this test */
#define CFG_SYS_DEV1	0
#define CFG_SYS_DEV2	1
#define CFG_SYS_DEV3	2
#define CFG_SYS_DEV4	3
#define CFG_SYS_DEV5	4
#define CFG_SYS_DEV6	5
#define CFG_SYS_DEV7	6
#define CFG_SYS_DEV8	7
#define CFG_SYS_DEV9	8
#define CFG_SYS_DEV10	9
#define CFG_SYS_DEV11	10
#define CFG_SYS_DEV12	11
#define CFG_SYS_WIFI_ALLOWNET	12
static char cfg[13][257];
#define STR_(x) #x
#define XSTR(x) STR_(x)
static int set_fail = -1;
static int CFG_get_str(int id, char *v) { strcpy(v, cfg[id]); return 0; }
static int CFG_set_str(int id, char *v) { if (id == set_fail) return -1; assert(strlen(v) <= 255); strcpy(cfg[id], v); return 0; }

static unsigned int net_off_mask;	/* bit n-1: network n switched off */
int wlan_net_off(int n) { return (net_off_mask >> (n - 1)) & 1; }

#include "../ra305x_ap_adv/ra305x_router/init/wifi_acl.c"

static const unsigned char M1[6] = { 0xaa, 0xbb, 0xcc, 0xdd, 0xee, 0x01 };
static const unsigned char M2[6] = { 0xaa, 0xbb, 0xcc, 0xdd, 0xee, 0x02 };
static const unsigned char M3[6] = { 0xaa, 0xbb, 0xcc, 0xdd, 0xee, 0x03 };
static const unsigned char M4[6] = { 0xaa, 0xbb, 0xcc, 0xdd, 0xee, 0x04 };
static const unsigned char M5[6] = { 0xaa, 0xbb, 0xcc, 0xdd, 0xee, 0x05 };
static const unsigned char M6[6] = { 0xaa, 0xbb, 0xcc, 0xdd, 0xee, 0x06 };

static struct dev_ent mk(const unsigned char *mac, const char *name, const char *ip, int access, unsigned nets)
{
	struct dev_ent d;

	memset(&d, 0, sizeof d);
	memcpy(d.mac, mac, 6);
	strcpy(d.name, name);
	if (ip[0])
		assert(!dev_ip_parse(ip, d.ip));
	d.access = (unsigned char)access;
	d.nets = (unsigned char)nets;
	return d;
}

static int has_mac(unsigned char (*macs)[6], int n, const unsigned char *mac)
{
	int i;

	for (i = 0; i < n; i++)
		if (!memcmp(macs[i], mac, 6))
			return 1;
	return 0;
}

int main(void)
{
	struct dev_ent e[DEV_MAX + 4], f[DEV_MAX + 4], d;
	struct dev_fix fx[DEV_MAX];
	unsigned char m[6], ip[4], macs[DEV_MAX][6], net[4], mask[4], got[4];
	char s[64], msg[200], keys[DEV_KEYS][ACL_KEY_LEN + 1], err[200];
	int i, n, k, policy;

	/* addresses */
	assert(!acl_mac_parse("AA:bb:0c:Dd:ee:0F", m) && m[0] == 0xaa && m[2] == 0x0c && m[5] == 0x0f);
	acl_mac_format(m, s);
	assert(!strcmp(s, "aa:bb:0c:dd:ee:0f"));
	{
		static const char *const bad[] = { "", "aa:bb:cc:dd:ee", "aa:bb:cc:dd:ee:ff:", "aa-bb-cc-dd-ee-ff", "aa:bb:cc:dd:ee:fg", "aabbccddeeff00000", " aa:bb:cc:dd:ee:f" };
		for (i = 0; i < (int)(sizeof bad / sizeof bad[0]); i++)
			assert(acl_mac_parse(bad[i], m));
		assert(acl_mac_parse(NULL, m));
	}
	/* names: up to 16 bytes, no control characters, ';' '|' or '=' */
	assert(!acl_name_check("") && !acl_name_check("Living room TV") && !acl_name_check("1234567890123456"));
	assert(!acl_name_check("\xc3\xa8\xc3\xa8"));	/* UTF-8 */
	assert(acl_name_check("12345678901234567") && acl_name_check("a;b") && acl_name_check("a=b") && acl_name_check("a|b")
		&& acl_name_check("a\nb") && acl_name_check("a\x7f") && acl_name_check(NULL));
	/* IPv4 addresses: strict dotted quad; usable device addresses */
	assert(!dev_ip_parse("192.168.1.20", ip) && ip[0] == 192 && ip[3] == 20);
	dev_ip_format(ip, s);
	assert(!strcmp(s, "192.168.1.20"));
	{
		static const char *const bad[] = { "", "1.2.3", "1.2.3.4.5", "1.2.3.256", "1.2.3.", ".1.2.3", "a.b.c.d", "1.2.3.4 ", " 1.2.3.4", "1..2.3", "1234.1.1.1", "1.2.3.-4",
			"010.0.0.1", "10.00.0.1", "10.0.0.01", "192.168.001.1", "00.1.1.1" };
		for (i = 0; i < (int)(sizeof bad / sizeof bad[0]); i++)
			assert(dev_ip_parse(bad[i], ip));
		assert(dev_ip_parse(NULL, ip));
	}
	dev_ip_parse("10.0.0.1", ip); assert(dev_ip_valid(ip));
	dev_ip_parse("223.1.1.1", ip); assert(dev_ip_valid(ip));
	dev_ip_parse("0.0.0.5", ip); assert(!dev_ip_valid(ip));
	dev_ip_parse("127.0.0.1", ip); assert(!dev_ip_valid(ip));
	dev_ip_parse("224.0.0.1", ip); assert(!dev_ip_valid(ip));
	dev_ip_parse("255.255.255.255", ip); assert(!dev_ip_valid(ip));

	/* networks */
	assert(acl_nets_parse("") == 0 && acl_nets_parse("2,3") == 6 && acl_nets_parse("1,7") == 0x41 && acl_nets_parse("8,0") == 0);
	assert(!acl_nets_check("") && !acl_nets_check("2") && !acl_nets_check("1,2,7") && !acl_nets_check("3,1"));
	assert(acl_nets_check("2,2") && acl_nets_check("8") && acl_nets_check("0") && acl_nets_check("2,") && acl_nets_check(",2")
		&& acl_nets_check("2;3") && acl_nets_check("23") && acl_nets_check("x") && acl_nets_check(NULL));
	acl_nets_format(0x46, s);
	assert(!strcmp(s, "2,3,7"));
	acl_nets_format(0, s);
	assert(!s[0]);
	strcpy(cfg[CFG_SYS_WIFI_ALLOWNET], "2");
	assert(acl_allow_nets() == 2);

	/* the settings text: all fields, round trip */
	n = dev_cfg_parse("aabbccddeeff|TV|192.168.1.20|A|13;AABBCCDDEE02||10.0.0.5||;aabbccddee03|Phone||B|;aabbccddee04|x||A|", e, 0, DEV_MAX);
	assert(n == 4);
	assert(!memcmp(e[0].mac, "\xaa\xbb\xcc\xdd\xee\xff", 6) && !strcmp(e[0].name, "TV") && e[0].ip[0] == 192 && e[0].ip[3] == 20
		&& e[0].access == DEV_ALLOW && e[0].nets == 0x05);
	assert(!memcmp(e[1].mac, M2, 6) && !e[1].name[0] && e[1].ip[0] == 10 && e[1].access == DEV_DEFAULT && e[1].nets == 0);
	assert(!strcmp(e[2].name, "Phone") && !(e[2].ip[0] | e[2].ip[3]) && e[2].access == DEV_BLOCK && e[2].nets == 0);
	assert(!dev_cfg_format(e, n, keys, DEV_KEYS));
	assert(!strcmp(keys[0], "aabbccddeeff|TV|192.168.1.20|A|13;aabbccddee02||10.0.0.5||;aabbccddee03|Phone||B|;aabbccddee04|x||A|"));
	for (i = 1; i < DEV_KEYS; i++)
		assert(!keys[i][0]);
	k = 0;
	for (i = 0; i < DEV_KEYS; i++)
		k = dev_cfg_parse(keys[i], f, k, DEV_MAX);
	assert(k == n && !memcmp(f, e, n * sizeof(e[0])));
	/* the largest entry: 55 characters */
	d = mk(M1, "1234567890123456", "223.255.255.255", DEV_ALLOW, 0x7f);	/* not a valid address, parse refuses it */
	d = mk(M1, "1234567890123456", "223.255.255.255", DEV_ALLOW, 0x7f);
	assert(!dev_cfg_format(&d, 1, keys, DEV_KEYS) && strlen(keys[0]) == 55 && strstr(keys[0], "|1234567"));
	assert(dev_cfg_parse(keys[0], f, 0, DEV_MAX) == 1 && !memcmp(&f[0], &d, sizeof d));

	/* tolerance: junk, old formats, wrong fields, repeated MACs and addresses, nothing set, at most max */
	n = dev_cfg_parse("junk;aa:bb:cc:dd:ee:01=tv;aabbccddee01;aabbccddee01|a|b;aabbccddee01|a|1.2.3.4|X|;aabbccddee01|a|1.2.3.4||9;"
		"aabbccddee01|a|1.2.3.4||0;aabbccddee01|a|999.1.1.1||;aabbccddee01|a|127.0.0.1||;aabbccddee01|a;b||;aabbccddee01|a||||;"
		"aabbccddee01|12345678901234567|||;aabbccddee01|a|||12345678;aabbccddee0|a|||;aabbccddee0g|a|||;aabbccddee05|||||;;"
		"aabbccddee06|ok|||", e, 0, DEV_MAX);
	assert(n == 1 && !memcmp(e[0].mac, M6, 6) && !strcmp(e[0].name, "ok"));
	/* the older keys' text (mac=name) is not read */
	assert(dev_cfg_parse("aa:bb:cc:dd:ee:01=TV;aa:bb:cc:dd:ee:02", e, 0, DEV_MAX) == 0);
	/* a repeated MAC: first wins; a repeated address: dropped from the later entry, which stays if it keeps a name or access */
	n = dev_cfg_parse("aabbccddee01|a|10.0.0.1||;aabbccddee01|b|10.0.0.2||;aabbccddee02|c|10.0.0.1||;aabbccddee03||10.0.0.1||;aabbccddee04||10.0.0.1|B|", e, 0, DEV_MAX);
	assert(n == 3 && !strcmp(e[0].name, "a") && e[0].ip[3] == 1);
	assert(!memcmp(e[1].mac, M2, 6) && !strcmp(e[1].name, "c") && !(e[1].ip[0]));
	assert(!memcmp(e[2].mac, M4, 6) && e[2].access == DEV_BLOCK && !(e[2].ip[0]));
	/* appended, at most max */
	n = dev_cfg_parse("aabbccddee05|a|||;aabbccddee06|b|||;aabbccddee07|c|||", e, 1, 3);
	assert(n == 3 && !memcmp(e[1].mac, M5, 6) && !memcmp(e[2].mac, M6, 6));
	/* find, remove, empty */
	assert(dev_find(e, n, M5) == 1 && dev_find(e, n, M4) < 0);
	n = dev_remove(e, n, M5);
	assert(n == 2 && dev_find(e, n, M5) < 0 && !memcmp(e[1].mac, M6, 6));
	assert(dev_remove(e, n, M5) == 2);
	d = mk(M1, "", "", DEV_DEFAULT, 0x05);
	assert(dev_empty(&d));
	d = mk(M1, "x", "", DEV_DEFAULT, 0);
	assert(!dev_empty(&d));
	d = mk(M1, "", "1.2.3.4", DEV_DEFAULT, 0);
	assert(!dev_empty(&d));
	d = mk(M1, "", "", DEV_BLOCK, 0);
	assert(!dev_empty(&d));

	/* packing: DEV_MAX devices with 10-byte names and an address fit in the DEV_KEYS keys, each key within 255 characters, in order */
	for (i = 0; i < DEV_MAX; i++) {
		memset(&e[i], 0, sizeof e[i]);
		e[i].mac[4] = 0xab;
		e[i].mac[5] = (unsigned char)i;
		sprintf(e[i].name, "device-%03d", i);
		sprintf(s, "192.168.1.%d", 100 + i);
		dev_ip_parse(s, e[i].ip);
		e[i].access = (unsigned char)(i % 3);
		e[i].nets = (unsigned char)(i % 4 ? 0 : 0x05);
	}
	assert(!dev_cfg_format(e, DEV_MAX, keys, DEV_KEYS));
	for (i = 0; i < DEV_KEYS; i++)
		assert(strlen(keys[i]) <= ACL_KEY_LEN);
	for (n = 0, i = 0; i < DEV_KEYS; i++)
		n = dev_cfg_parse(keys[i], f, n, DEV_MAX);
	assert(n == DEV_MAX);
	for (i = 0; i < DEV_MAX; i++)
		assert(!memcmp(&f[i], &e[i], sizeof e[i]));
	/* the largest entry: DEV_ENTRY_LEN is exactly its length (and longest MAC, name, address, nets) */
	d = mk(M1, "1234567890123456", "223.255.255.255", DEV_ALLOW, 0x7f);
	assert(!dev_cfg_format(&d, 1, keys, DEV_KEYS) && strlen(keys[0]) == DEV_ENTRY_LEN && DEV_ENTRY_LEN == 55);
	assert(strlen(d.name) == ACL_NAME_MAX);
	/* DEV_PER_KEY entries of the largest form fit in a key; DEV_MAX of them fit in DEV_KEYS keys (the guarantee) */
	for (i = 0; i < DEV_MAX + 4; i++) {
		e[i] = d;
		e[i].mac[4] = (unsigned char)(i >> 8);
		e[i].mac[5] = (unsigned char)i;
		e[i].ip[2] = (unsigned char)(200 + i / 50);	/* 223.255.2xx.2xx: 15 characters, one address each */
		e[i].ip[3] = (unsigned char)(200 + i % 50);
	}
	assert(!dev_cfg_format(e, DEV_PER_KEY, keys, DEV_KEYS) && strlen(keys[0]) == DEV_PER_KEY * (DEV_ENTRY_LEN + 1) - 1 && !keys[1][0]);
	assert(dev_cfg_format(e, DEV_PER_KEY + 1, keys, 1));	/* one more does not fit in one key */
	assert(!dev_cfg_format(e, DEV_MAX, keys, DEV_KEYS));
	for (i = 0; i < DEV_KEYS; i++)
		assert(strlen(keys[i]) <= ACL_KEY_LEN && keys[i][0]);
	for (n = 0, i = 0; i < DEV_KEYS; i++)
		n = dev_cfg_parse(keys[i], f, n, DEV_MAX);
	assert(n == DEV_MAX);
	for (i = 0; i < DEV_MAX; i++)
		assert(!memcmp(&f[i], &e[i], sizeof e[i]));
	/* saved and loaded through the settings keys */
	assert(!dev_save(e, DEV_MAX) && dev_load(f) == DEV_MAX);
	for (i = 0; i < DEV_MAX; i++)
		assert(!memcmp(&f[i], &e[i], sizeof e[i]));
	for (i = 0; i < DEV_KEYS; i++)
		assert(cfg[i][0]);	/* every key is used: the keys are distinct and all reached */
	/* beyond DEV_MAX is refused, and when the keys hold exactly DEV_MAX full entries they would not hold one more */
	assert(dev_save(e, DEV_MAX + 1) == -1);
	if (DEV_PER_KEY * DEV_KEYS == DEV_MAX)
		assert(dev_cfg_format(e, DEV_MAX + 1, keys, DEV_KEYS));
	dev_save(e, 0);
	/* none: every key empty */
	assert(!dev_cfg_format(e, 0, keys, DEV_KEYS) && !keys[0][0] && !keys[DEV_KEYS - 1][0]);

	/* settings: save and load; too many for the keys writes nothing; a key that cannot be saved */
	for (i = 0; i < DEV_MAX; i++) {
		memset(&e[i], 0, sizeof e[i]);
		e[i].mac[5] = (unsigned char)(i + 1);
		e[i].access = DEV_BLOCK;
	}
	assert(!dev_save(e, DEV_MAX));
	n = dev_load(f);
	assert(n == DEV_MAX && !memcmp(f[DEV_MAX - 1].mac, e[DEV_MAX - 1].mac, 6) && f[0].access == DEV_BLOCK);
	assert(dev_save(e, DEV_MAX + 1) == -1);
	/* (DEV_MAX entries of the largest form fit in the keys, tested above: nothing within DEV_MAX is refused for room) */
	{
		/* a key that cannot be written: the keys already written are put back */
		char before[DEV_KEYS][ACL_KEY_LEN + 1], after[DEV_KEYS][ACL_KEY_LEN + 1];
		dev_keys_get(before);
		set_fail = CFG_SYS_DEV2;
		assert(dev_save(e, 8) == -2);
		set_fail = -1;
		dev_keys_get(after);
		for (i = 0; i < DEV_KEYS; i++) assert(!strcmp(before[i], after[i]));
	}
	assert(!dev_save(e, 0) && !cfg[CFG_SYS_DEV1][0] && !cfg[CFG_SYS_DEV8][0] && dev_load(f) == 0);
	/* the old keys' text in the new ones is not mistaken for a list */
	strcpy(cfg[CFG_SYS_DEV1], "aa:bb:cc:dd:ee:01=TV");
	assert(dev_load(f) == 0);
	cfg[CFG_SYS_DEV1][0] = 0;

	/* the page's text: all fields, defaults, missing fields, empty items */
	n = dev_api_parse("aa:bb:cc:dd:ee:01|TV|192.168.1.20|allow|1,3;AA:BB:CC:DD:EE:02|Phone||block|;aa:bb:cc:dd:ee:03||10.0.0.9|default|;;aa:bb:cc:dd:ee:04|x;aa:bb:cc:dd:ee:05|||block", e, DEV_MAX, err, sizeof err);
	assert(n == 5 && !memcmp(e[0].mac, M1, 6) && e[0].access == DEV_ALLOW && e[0].nets == 0x05 && e[0].ip[3] == 20 && !strcmp(e[0].name, "TV"));
	assert(!memcmp(e[1].mac, M2, 6) && e[1].access == DEV_BLOCK && !e[1].nets && !strcmp(e[1].name, "Phone"));
	assert(e[2].access == DEV_DEFAULT && e[2].ip[0] == 10 && !strcmp(e[3].name, "x") && e[4].access == DEV_BLOCK);
	/* empty list, entries with nothing set are dropped (also with networks only) */
	assert(dev_api_parse("", e, DEV_MAX, err, sizeof err) == 0);
	assert(dev_api_parse("aa:bb:cc:dd:ee:01|||default|;aa:bb:cc:dd:ee:02|||default|2,3;aa:bb:cc:dd:ee:03", e, DEV_MAX, err, sizeof err) == 0);
	/* the first bad entry is named by its address */
	{
		static const struct { const char *in, *why; } bad[] = {
			{ "aa:bb:cc:dd:ee:01|a||default|;zz:bb:cc:dd:ee:02|b|||", "zz:bb:cc:dd:ee:02: MAC must be" },
			{ "aa:bb:cc:dd:ee:01|a||default|;aa:bb:cc:dd:ee:02|a=b|||", "aa:bb:cc:dd:ee:02: name must be" },
			{ "AA:BB:CC:DD:EE:02|12345678901234567|||", "aa:bb:cc:dd:ee:02: name must be" },
			{ "aa:bb:cc:dd:ee:02|a|1.2.3||", "aa:bb:cc:dd:ee:02: address must be a.b.c.d" },
			{ "aa:bb:cc:dd:ee:02|a|127.0.0.1||", "aa:bb:cc:dd:ee:02: not a usable device address" },
			{ "aa:bb:cc:dd:ee:02|a|10.0.0.1|maybe|", "aa:bb:cc:dd:ee:02: access must be" },
			{ "aa:bb:cc:dd:ee:02|a|10.0.0.1|A|", "aa:bb:cc:dd:ee:02: access must be" },
			{ "aa:bb:cc:dd:ee:02|a||allow|8", "aa:bb:cc:dd:ee:02: networks must be" },
			{ "aa:bb:cc:dd:ee:02|a||allow|1,1", "aa:bb:cc:dd:ee:02: networks must be" },
			{ "aa:bb:cc:dd:ee:02|a||allow|13", "aa:bb:cc:dd:ee:02: networks must be" },
			{ "aa:bb:cc:dd:ee:02|a||allow||x", "aa:bb:cc:dd:ee:02: too many fields" },
			{ "01:bb:cc:dd:ee:02|a|||", "01:bb:cc:dd:ee:02: not a device address" },
			{ "aa:bb:cc:dd:ee:01|a|||;aa:bb:cc:dd:ee:01|b|||", "aa:bb:cc:dd:ee:01: listed twice" },
			{ "aa:bb:cc:dd:ee:01|a|10.0.0.1||;aa:bb:cc:dd:ee:02|b|10.0.0.1||", "aa:bb:cc:dd:ee:02: address 10.0.0.1 is already the fixed address of aa:bb:cc:dd:ee:01" },
			{ "aa:bb:cc:dd:ee:01|a|10.0.0.1||;aa:bb:cc:dd:ee:02|b|10.0.0.1||;zz", "aa:bb:cc:dd:ee:02: address" },
			{ "aa:bb:cc:dd:ee:01|aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa|||", "aa:bb:cc:dd:ee:01: entry too long" },
		};
		for (i = 0; i < (int)(sizeof bad / sizeof bad[0]); i++) {
			assert(dev_api_parse(bad[i].in, e, DEV_MAX, err, sizeof err) == -1);
			assert(!strncmp(err, bad[i].why, strlen(bad[i].why)));
		}
	}
	/* DEV_MAX fit, one more is refused (and an empty one is not counted) */
	{
		char list[4096];
		list[0] = 0;
		for (i = 0; i < DEV_MAX; i++)
			sprintf(list + strlen(list), "%02x:00:00:00:00:%02x|d%d|||;", 0xa0, i + 1, i);
		assert(dev_api_parse(list, e, DEV_MAX, err, sizeof err) == DEV_MAX);
		strcat(list, "a0:00:00:00:00:77|||default|;");
		assert(dev_api_parse(list, e, DEV_MAX, err, sizeof err) == DEV_MAX);
		strcat(list, "a0:00:00:00:00:78|z|||");
		assert(dev_api_parse(list, e, DEV_MAX, err, sizeof err) == -1 && strstr(err, "a0:00:00:00:00:78: the list is full (at most " XSTR(DEV_MAX)));
	}

	/* one change of a device, merged into its entry */
	n = 0;
	n = dev_op(e, n, DEV_MAX, "block", M1, NULL, NULL, err, sizeof err);
	assert(n == 1 && e[0].access == DEV_BLOCK && !e[0].name[0] && !e[0].nets);	/* created */
	n = dev_op(e, n, DEV_MAX, "name", M1, "TV", NULL, err, sizeof err);
	assert(n == 1 && !strcmp(e[0].name, "TV") && e[0].access == DEV_BLOCK);
	n = dev_op(e, n, DEV_MAX, "fixip", M1, NULL, "192.168.1.20", err, sizeof err);
	assert(n == 1 && e[0].ip[3] == 20 && e[0].access == DEV_BLOCK && !strcmp(e[0].name, "TV"));
	e[0].nets = 0x05;	/* the networks of an entry are kept by a change */
	n = dev_op(e, n, DEV_MAX, "allow", M1, NULL, NULL, err, sizeof err);
	assert(n == 1 && e[0].access == DEV_ALLOW && e[0].nets == 0x05 && !strcmp(e[0].name, "TV") && e[0].ip[3] == 20);
	n = dev_op(e, n, DEV_MAX, "block", M2, "Phone", NULL, err, sizeof err);
	assert(n == 2 && !memcmp(e[1].mac, M2, 6) && e[1].access == DEV_BLOCK && !strcmp(e[1].name, "Phone"));
	n = dev_op(e, n, DEV_MAX, "allow", M2, "", NULL, err, sizeof err);	/* an empty NAME keeps the name */
	assert(e[1].access == DEV_ALLOW && !strcmp(e[1].name, "Phone"));
	/* an entry that keeps nothing goes: default with no name or address, cleared name and address */
	n = dev_op(e, n, DEV_MAX, "default", M2, NULL, NULL, err, sizeof err);
	assert(n == 2 && e[1].access == DEV_DEFAULT && !strcmp(e[1].name, "Phone"));
	n = dev_op(e, n, DEV_MAX, "name", M2, "", NULL, err, sizeof err);
	assert(n == 1 && dev_find(e, n, M2) < 0);
	n = dev_op(e, n, DEV_MAX, "default", M1, NULL, NULL, err, sizeof err);
	assert(n == 1 && e[0].access == DEV_DEFAULT);
	n = dev_op(e, n, DEV_MAX, "fixip", M1, NULL, "", err, sizeof err);
	assert(n == 1 && !e[0].ip[0] && !strcmp(e[0].name, "TV"));
	n = dev_op(e, n, DEV_MAX, "name", M1, NULL, NULL, err, sizeof err);	/* NAME absent = empty */
	assert(n == 0);
	/* nothing to clear on a device that is not there: no entry made */
	n = dev_op(e, n, DEV_MAX, "default", M3, NULL, NULL, err, sizeof err);
	assert(n == 0);
	n = dev_op(e, n, DEV_MAX, "name", M3, "", NULL, err, sizeof err);
	assert(n == 0);
	n = dev_op(e, n, DEV_MAX, "fixip", M3, NULL, "", err, sizeof err);
	assert(n == 0);
	n = dev_op(e, n, DEV_MAX, "remove", M3, NULL, NULL, err, sizeof err);
	assert(n == 0);
	/* remove */
	n = dev_op(e, n, DEV_MAX, "allow", M3, "Tablet", NULL, err, sizeof err);
	n = dev_op(e, n, DEV_MAX, "block", M4, NULL, NULL, err, sizeof err);
	assert(n == 2);
	n = dev_op(e, n, DEV_MAX, "remove", M3, NULL, NULL, err, sizeof err);
	assert(n == 1 && !memcmp(e[0].mac, M4, 6));
	/* refused: bad name, bad or used address, wrong op, full list */
	assert(dev_op(e, n, DEV_MAX, "name", M4, "a;b", NULL, err, sizeof err) == -1 && strstr(err, "NAME must be"));
	assert(dev_op(e, n, DEV_MAX, "allow", M4, "a|b", NULL, err, sizeof err) == -1 && strstr(err, "NAME must be"));
	assert(dev_op(e, n, DEV_MAX, "fixip", M4, NULL, "1.2.3", err, sizeof err) == -1 && strstr(err, "IP must be a.b.c.d"));
	assert(dev_op(e, n, DEV_MAX, "fixip", M4, NULL, "127.0.0.2", err, sizeof err) == -1 && strstr(err, "not a usable device address"));
	assert(dev_op(e, n, DEV_MAX, "fixip", M4, NULL, "10.0.0.7", err, sizeof err) == 1);
	assert(dev_op(e, n, DEV_MAX, "fixip", M4, NULL, "10.0.0.7", err, sizeof err) == 1);	/* its own address again */
	assert(dev_op(e, n, DEV_MAX, "fixip", M5, NULL, "10.0.0.7", err, sizeof err) == -1 && strstr(err, "10.0.0.7 is already the fixed address of aa:bb:cc:dd:ee:04"));
	assert(dev_op(e, n, DEV_MAX, "dance", M4, NULL, NULL, err, sizeof err) == -1 && strstr(err, "OP must be"));
	for (i = 0; i < DEV_MAX; i++) {
		memset(&e[i], 0, sizeof e[i]);
		e[i].mac[5] = (unsigned char)(i + 10);
		e[i].access = DEV_BLOCK;
	}
	assert(dev_op(e, DEV_MAX, DEV_MAX, "block", M1, NULL, NULL, err, sizeof err) == -1 && strstr(err, "full (" XSTR(DEV_MAX) ")"));
	assert(dev_op(e, DEV_MAX, DEV_MAX, "default", M1, NULL, NULL, err, sizeof err) == DEV_MAX);	/* nothing to add */
	m[0] = 0; m[1] = 0; m[2] = 0; m[3] = 0; m[4] = 0; m[5] = 10;
	assert(dev_op(e, DEV_MAX, DEV_MAX, "default", m, NULL, NULL, err, sizeof err) == DEV_MAX - 1);	/* a full list can still change */

	/* the ACL of each network: allowed devices on a network open only to them, else the blocked ones */
	e[0] = mk(M1, "all-allowed", "", DEV_ALLOW, 0);
	e[1] = mk(M2, "net2-allowed", "", DEV_ALLOW, 0x02);
	e[2] = mk(M3, "net3-allowed", "", DEV_ALLOW, 0x04);
	e[3] = mk(M4, "all-blocked", "", DEV_BLOCK, 0);
	e[4] = mk(M5, "net1-blocked", "", DEV_BLOCK, 0x01);
	e[5] = mk(M6, "net13-blocked", "10.0.0.6", DEV_BLOCK, 0x05);
	n = 6;
	/* only network 2 open only to the allowed devices */
	k = dev_acl_build(e, n, 1, 0x02, macs, &policy);	/* network 1: open, the blocked ones that apply */
	assert(policy == 2 && k == 3 && has_mac(macs, k, M4) && has_mac(macs, k, M5) && has_mac(macs, k, M6));
	k = dev_acl_build(e, n, 2, 0x02, macs, &policy);	/* network 2: only the allowed ones that apply */
	assert(policy == 1 && k == 2 && has_mac(macs, k, M1) && has_mac(macs, k, M2));
	k = dev_acl_build(e, n, 3, 0x02, macs, &policy);	/* network 3: open; M5 is for network 1 only */
	assert(policy == 2 && k == 2 && has_mac(macs, k, M4) && has_mac(macs, k, M6));
	k = dev_acl_build(e, n, 4, 0x02, macs, &policy);
	assert(policy == 2 && k == 1 && has_mac(macs, k, M4));
	/* networks 2 and 3 only for the allowed ones: network 3 has its own allowed device */
	k = dev_acl_build(e, n, 3, 0x06, macs, &policy);
	assert(policy == 1 && k == 2 && has_mac(macs, k, M1) && has_mac(macs, k, M3));
	k = dev_acl_build(e, n, 1, 0x06, macs, &policy);
	assert(policy == 2 && k == 3);
	/* every network open to everyone: only the blocked ones; none blocked: policy off */
	k = dev_acl_build(e, n, 2, 0, macs, &policy);
	assert(policy == 2 && k == 1 && has_mac(macs, k, M4));
	k = dev_acl_build(e, 3, 2, 0, macs, &policy);
	assert(policy == 0 && k == 0);
	/* a network only for the allowed devices without any: policy allow, nobody joins */
	k = dev_acl_build(e + 3, 3, 2, 0x02, macs, &policy);
	assert(policy == 1 && k == 0);
	/* a default entry (name or address only) is in no ACL */
	e[0] = mk(M1, "named", "10.0.0.1", DEV_DEFAULT, 0);
	k = dev_acl_build(e, 1, 1, 0, macs, &policy);
	assert(policy == 0 && k == 0);
	k = dev_acl_build(e, 1, 1, 0x01, macs, &policy);
	assert(policy == 1 && k == 0);

	/* lockout on the merged list: nobody allowed on a network, the device in use */
	e[0] = mk(M1, "", "", DEV_ALLOW, 0);
	e[1] = mk(M2, "", "", DEV_BLOCK, 0);
	e[2] = mk(M3, "", "", DEV_ALLOW, 0x04);
	assert(!acl_lockout(0, e, 0, 0, m, msg, sizeof msg));
	assert(acl_lockout(2, e, 0, 0, m, msg, sizeof msg) == -1 && strstr(msg, "no device is allowed on network 2"));
	assert(!acl_lockout(2, e, 1, 0, m, msg, sizeof msg));
	/* an allowed device that is for another network does not count */
	assert(acl_lockout(2, e + 2, 1, 0, m, msg, sizeof msg) == -1 && strstr(msg, "network 2"));
	assert(!acl_lockout(0x06, e, 2, 0, m, msg, sizeof msg));	/* M1 is allowed on every network */
	assert(!acl_lockout(0x06, e, 3, 0, m, msg, sizeof msg));
	assert(acl_lockout(0x06, e + 1, 2, 0, m, msg, sizeof msg) == -1 && strstr(msg, "network 2"));
	/* the device in use (M5 here, not in the list) on a network only for the allowed devices */
	assert(acl_lockout(2, e, 1, 2, M5, msg, sizeof msg) == -1 && strstr(msg, "aa:bb:cc:dd:ee:05") && strstr(msg, "network 2"));
	assert(!acl_lockout(2, e, 1, 1, M5, msg, sizeof msg));	/* on network 1, open to everyone */
	assert(!acl_lockout(2, e, 1, 0, M5, msg, sizeof msg));	/* not a Wi-Fi client */
	assert(!acl_lockout(2, e, 1, -1, M5, msg, sizeof msg));	/* address unknown */
	assert(!acl_lockout(2, e, 1, 2, M1, msg, sizeof msg));	/* allowed */
	assert(acl_lockout(2, e, 3, 2, M3, msg, sizeof msg) == -1);	/* allowed only on network 3 */
	assert(!acl_lockout(0x04, e, 3, 3, M3, msg, sizeof msg));
	/* B51: a network switched off does not need an allowed device (empty list, allow-only) */
	net_off_mask = 0x02;	/* network 2 off */
	assert(!acl_lockout(2, e, 0, 0, m, msg, sizeof msg));
	assert(acl_lockout(0x06, e, 0, 0, m, msg, sizeof msg) == -1 && strstr(msg, "network 3"));	/* network 3 still on */
	net_off_mask = 0x06;
	assert(!acl_lockout(0x06, e, 0, 0, m, msg, sizeof msg));
	net_off_mask = 0;
	assert(acl_lockout(2, e, 0, 0, m, msg, sizeof msg) == -1);	/* back on: refused again */
	/* B48: the group pull calls it without a requester (req_net 0, no MAC): per-network check only */
	assert(acl_lockout(2, e, 0, 0, NULL, msg, sizeof msg) == -1);
	assert(!acl_lockout(2, e, 1, 0, NULL, msg, sizeof msg));
	/* the device in use blocked on the network it is on (not for a network only for the allowed devices) */
	assert(acl_lockout(0, e, 2, 1, M2, msg, sizeof msg) == -1 && strstr(msg, "cannot be blocked on network 1"));
	assert(!acl_lockout(0, e, 2, 0, M2, msg, sizeof msg));
	e[1].nets = 0x04;	/* blocked on network 3 only */
	assert(!acl_lockout(0, e, 2, 1, M2, msg, sizeof msg));
	assert(acl_lockout(0, e, 2, 3, M2, msg, sizeof msg) == -1);
	e[1].nets = 0;
	assert(!acl_lockout(0x02, e, 2, 2, M1, msg, sizeof msg));	/* blocked is moot where only allowed ones join */
	e[0].access = DEV_BLOCK;
	assert(acl_lockout(0x02, e, 2, 2, M1, msg, sizeof msg) == -1);	/* M1 blocked and nobody allowed */

	/* fixed addresses for the DHCP servers: from the same text, only entries that have one */
	n = dev_fix_parse("aabbccddee01|a|192.168.1.20|B|;aabbccddee02|b|||;aabbccddee03||10.0.0.5||2;AABBCCDDEE04||10.0.0.6|A|;junk;aabbccddee05|x|300.1.1.1||", fx, 0, DEV_MAX);
	assert(n == 3 && !memcmp(fx[0].mac, M1, 6) && fx[0].ip[3] == 20 && !memcmp(fx[1].mac, M3, 6) && fx[2].ip[3] == 6);
	assert(dev_fix_parse("aabbccddee01|a|192.168.1.20||;aabbccddee03||10.0.0.5||", fx, 0, 1) == 1);
	/* from the settings keys, over all 8 */
	strcpy(cfg[CFG_SYS_DEV1], "aabbccddee01|a|192.168.1.20|B|");
	strcpy(cfg[CFG_SYS_DEV3], "aabbccddee03||10.0.0.5||2");
	strcpy(cfg[CFG_SYS_DEV8], "aabbccddee04||10.0.0.6|A|");
	assert(dev_fix_load(fx, DEV_MAX) == 3 && fx[2].ip[3] == 6);
	assert(dev_fix_load(fx, 2) == 2);
	/* the address of a device inside a network (interface address, mask): not the interface, network or broadcast address */
	dev_ip_parse("192.168.1.1", net); dev_ip_parse("255.255.255.0", mask);
	assert(dev_fix_find(fx, 3, M1, net, mask, got) == 1 && got[0] == 192 && got[3] == 20);
	assert(!dev_fix_find(fx, 3, M3, net, mask, got));	/* 10.0.0.5 is in another network */
	assert(!dev_fix_find(fx, 3, M2, net, mask, got));	/* no address for this device */
	dev_ip_parse("10.0.0.1", net); dev_ip_parse("255.255.255.0", mask);
	assert(dev_fix_find(fx, 3, M3, net, mask, got) == 1 && got[3] == 5);
	assert(!dev_fix_find(fx, 3, M1, net, mask, got));
	dev_ip_parse("10.0.0.5", net);	/* the interface's own address */
	assert(!dev_fix_find(fx, 3, M3, net, mask, got));
	dev_ip_parse("10.0.0.1", net);
	dev_ip_parse("255.255.255.252", mask);	/* 10.0.0.0/30: .5 is outside */
	assert(!dev_fix_find(fx, 3, M3, net, mask, got));
	dev_ip_parse("10.0.0.4", net); dev_ip_parse("255.255.255.252", mask);	/* 10.0.0.4/30: .5 is a host, .4 is the interface */
	assert(dev_fix_find(fx, 3, M3, net, mask, got) == 1 && got[3] == 5);
	dev_ip_parse("10.0.0.6", net);	/* .5 is a host of the /30 whose network address is .4 and broadcast .7 */
	assert(dev_fix_find(fx, 3, M3, net, mask, got) == 1);
	memcpy(fx[1].ip, "\x0a\x00\x00\x07", 4);	/* the broadcast address of that /30 */
	assert(!dev_fix_find(fx, 3, M3, net, mask, got));
	memcpy(fx[1].ip, "\x0a\x00\x00\x04", 4);	/* its network address */
	assert(!dev_fix_find(fx, 3, M3, net, mask, got));
	assert(dev_fix_other(fx, 3, fx[0].ip, M1) == 0 && dev_fix_other(fx, 3, fx[0].ip, M2) == 1 && dev_fix_other(fx, 3, (const unsigned char *)"\x01\x02\x03\x04", M2) == 0);
	for (i = 0; i < 8; i++)
		cfg[i][0] = 0;
	assert(dev_fix_load(fx, DEV_MAX) == 0);

	puts("wifi_acl_test: all checks passed");
	return 0;
}
