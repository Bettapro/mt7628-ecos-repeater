/* Host test for the devices list (init/wifi_acl.c): addresses, names, parsing and formatting of
 * the settings text and of the page's text, spreading over the settings keys, per-network
 * ACLs, changes of one device, lockout checks, fixed addresses for the DHCP servers. Built by
 * tools/test_wifi_ui.py with -DWIFI_ACL_HOST_TEST. */
#include <assert.h>
#include <string.h>
#include <stdio.h>

/* settings: the keys of the list and the networks, numbered for this test */
/* settings: the keys of the list, the networks and the LAN, numbered for this test */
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
#define CFG_SYS_DEV13	12
#define CFG_SYS_DEV14	13
#define CFG_SYS_DEV15	14
#define CFG_SYS_DEV16	15
#define CFG_SYS_WIFI_ALLOWNET	16
#define CFG_LAN_IP	17
#define CFG_LAN_MSK	18
static char cfg[19][257];
#define STR_(x) #x
#define XSTR(x) STR_(x)
static int set_fail = -1;
static int CFG_get_str(int id, char *v) { strcpy(v, cfg[id]); return 0; }
static int CFG_set_str(int id, char *v) { if (id == set_fail) return -1; assert(strlen(v) <= 255); strcpy(cfg[id], v); return 0; }
static char log_text[2048];
#define diag_printf(...) snprintf(log_text + strlen(log_text), sizeof(log_text) - strlen(log_text), __VA_ARGS__)

/* the routed networks of the settings: addresses as init/net_extra.c gives them (network order) */
static unsigned char nat_ip[8][4], nat_mask[8][4];
static int bridge_base;
int net_extra_bridge_base(void) { return bridge_base; }
int net_extra_routed(int n, unsigned long *ip, unsigned long *mask)
{
	unsigned int a, m;

	if ((n == 1 && !bridge_base) || !nat_mask[n][0])
		return 0;
	memcpy(&a, nat_ip[n], 4);
	memcpy(&m, nat_mask[n], 4);
	*ip = a;
	*mask = m;
	return 1;
}

static unsigned int net_off_mask;	/* bit n-1: network n switched off */
int wlan_net_off(int n) { return (net_off_mask >> (n - 1)) & 1; }

#include "../ra305x_ap_adv/ra305x_router/init/wifi_acl.c"

static const unsigned char M1[6] = { 0xaa, 0xbb, 0xcc, 0xdd, 0xee, 0x01 };
static const unsigned char M2[6] = { 0xaa, 0xbb, 0xcc, 0xdd, 0xee, 0x02 };
static const unsigned char M3[6] = { 0xaa, 0xbb, 0xcc, 0xdd, 0xee, 0x03 };
static const unsigned char M4[6] = { 0xaa, 0xbb, 0xcc, 0xdd, 0xee, 0x04 };
static const unsigned char M5[6] = { 0xaa, 0xbb, 0xcc, 0xdd, 0xee, 0x05 };
static const unsigned char M6[6] = { 0xaa, 0xbb, 0xcc, 0xdd, 0xee, 0x06 };

/* network n: routed at address ip with a prefix; prefix 0: not routed */
static void set_net(int n, const char *ip, int prefix)
{
	unsigned int m = prefix ? 0xffffffffu << (32 - prefix) : 0;

	memset(nat_ip[n], 0, 4);
	if (prefix)
		assert(!dev_ip_parse(ip, nat_ip[n]));
	num_ip(m, nat_mask[n]);
}

/* access: 7 letters; host numbers are added by the caller */
static struct dev_ent mk(const unsigned char *mac, const char *name, const char *access)
{
	struct dev_ent d;

	memset(&d, 0, sizeof d);
	memcpy(d.mac, mac, 6);
	strcpy(d.name, name);
	assert(!dev_access_parse(access, &d));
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

/* one entry of the settings text, written again */
static const char *again(const char *in, const struct dev_nets *nets)
{
	static char out[DEV_ITEM_MAX];
	struct dev_ent d;

	if (dev_item(in, strlen(in), &d, nets))
		return "?";
	dev_item_format(&d, out);
	return out;
}

static struct dev_ent e[DEV_MAX + 4], f[DEV_MAX + 4];
static char keys[DEV_KEYS][ACL_KEY_LEN + 1], before[DEV_KEYS][ACL_KEY_LEN + 1];

static int load_keys(struct dev_ent *out, const struct dev_nets *nets)
{
	int i, n = 0;

	for (i = 0; i < DEV_KEYS; i++)
		n = dev_cfg_parse(keys[i], out, n, DEV_MAX, nets);
	return n;
}

static void settings_text(const struct dev_nets *nets)
{
	struct dev_ent d;
	int i, k, n;

	/* per network access and host number, both directions */
	n = dev_cfg_parse("aabbccddee01|TV|A250B3;AABBCCDDEE02||D27;aabbccddee03|Phone|B0;aabbccddee04|x|", e, 0, DEV_MAX, nets);
	assert(n == 4);
	assert(!strcmp(e[0].name, "TV") && e[0].allow == 0x02 && e[0].block == 0x04 && e[0].host[1] == 50 && !e[0].host[2]);
	assert(!e[1].allow && !e[1].block && e[1].host[1] == 7);
	assert(e[2].block == 0x7f && !e[2].allow && !strcmp(e[3].name, "x"));
	assert(!dev_cfg_format(e, n, keys, DEV_KEYS));
	assert(!strcmp(keys[0], "aabbccddee01|TV|A250B3;aabbccddee02||D27;aabbccddee03|Phone|B0;aabbccddee04|x|"));
	for (i = 1; i < DEV_KEYS; i++)
		assert(!keys[i][0]);
	assert(load_keys(f, nets) == n && !memcmp(f, e, n * sizeof(e[0])));
	/* digit 0: every network not named by another token */
	assert(dev_cfg_parse("aabbccddee01||A0B3D45", e, 0, 1, nets) == 1 && e[0].allow == (0x7f & ~0x0c) && e[0].block == 0x04 && e[0].host[3] == 5);
	assert(!strcmp(again("aabbccddee01||A1A2A3A4A5A6A7", nets), "aabbccddee01||A0"));
	assert(!strcmp(again("aabbccddee01||A1A2A3A4A5A6B7", nets), "aabbccddee01||A0B7"));
	assert(!strcmp(again("aabbccddee01||B1B2", nets), "aabbccddee01||B1B2"));
	assert(!strcmp(again("aabbccddee01||A19A2B3A4A5A6A7", nets), "aabbccddee01||A0A19B3"));
	/* every combination of access, and of host numbers, comes back as it was */
	for (k = 0; k < 2187; k++) {
		char acc[8], item[DEV_ITEM_MAX];
		int v = k;

		for (i = 0; i < 7; i++, v /= 3)
			acc[i] = "DAB"[v % 3];
		acc[7] = 0;
		d = mk(M1, "n", acc);
		for (i = 0; i < 7; i++)
			d.host[i] = k & (1 << i) ? i + 2 : 0;
		if (!dev_kept(&d))
			continue;
		dev_item_format(&d, item);
		assert(strlen(item) <= DEV_ENTRY_LEN && !dev_item(item, strlen(item), &f[0], nets) && !memcmp(&f[0], &d, sizeof d));
	}

	/* the largest entries: /16-/30 (up to 5 digits) and /8 (8 digits) */
	d = mk(M1, "1234567890123456", "ABABABA");
	for (i = 0; i < 7; i++)
		d.host[i] = 65534;
	assert(!dev_cfg_format(&d, 1, keys, DEV_KEYS) && strlen(keys[0]) == DEV_ENTRY_LEN && DEV_ENTRY_LEN == 79 && DEV_PER_KEY == 3);
	for (i = 0; i < 7; i++)
		d.host[i] = DEV_HOST_MAX;
	assert(!dev_cfg_format(&d, 1, keys, DEV_KEYS) && strlen(keys[0]) == DEV_ENTRY_LONG && DEV_ENTRY_LONG == 100);
	assert(load_keys(f, nets) == 1 && !memcmp(&f[0], &d, sizeof d));

	/* unreadable entries are skipped, the others stay */
	n = dev_cfg_parse("junk;aabbccddee01|a|X1;aabbccddee01|a|A;aabbccddee01|a|A8;aabbccddee01|a|A1B1;aabbccddee01|a|A105;aabbccddee01|a|A05;"
		"aabbccddee01|a|A116777215;aabbccddee01|a|A1123456789;aabbccddee01|a;b|;aabbccddee01|12345678901234567|;aabbccddee0|a|;aabbccddee0g|a|;"
		"aabbccddee05||;;aabbccddee01|a|A1|x;aabbccddee06|ok|", e, 0, DEV_MAX, nets);
	assert(n == 1 && !memcmp(e[0].mac, M6, 6) && !strcmp(e[0].name, "ok"));
	assert(dev_cfg_parse("aa:bb:cc:dd:ee:01=TV;aa:bb:cc:dd:ee:02", e, 0, DEV_MAX, nets) == 0);
	{
		char longer[400];

		memset(longer, 'a', 300);
		strcpy(longer + 300, ";aabbccddee02|b|B1");
		assert(dev_cfg_parse(longer, e, 0, DEV_MAX, nets) == 1 && e[0].block == 1);
	}
	/* a repeated MAC: first wins; a host number is unique in each network only */
	n = dev_cfg_parse("aabbccddee01|a|D19;aabbccddee01|b|D18;aabbccddee02|c|D19D29;aabbccddee03||D19;aabbccddee04||B19", e, 0, DEV_MAX, nets);
	assert(n == 3 && !strcmp(e[0].name, "a") && e[0].host[0] == 9);
	assert(!strcmp(e[1].name, "c") && !e[1].host[0] && e[1].host[1] == 9);
	assert(!memcmp(e[2].mac, M4, 6) && e[2].block == 1 && !e[2].host[0]);
	/* appended, at most max; find, remove */
	n = dev_cfg_parse("aabbccddee05|a|;aabbccddee06|b|;aabbccddee07|c|", e, 1, 3, nets);
	assert(n == 3 && !memcmp(e[1].mac, M5, 6) && !memcmp(e[2].mac, M6, 6));
	assert(dev_find(e, n, M5) == 1 && dev_find(e, n, M4) == -1);
	n = dev_remove(e, n, M5);
	assert(n == 2 && !memcmp(e[1].mac, M6, 6) && dev_remove(e, n, M5) == 2);
	d = mk(M1, "", "default");
	assert(dev_empty(&d));
	d.host[6] = 1;
	assert(!dev_empty(&d));
}

static void old_entries(const struct dev_nets *nets)
{
	int n;

	/* "mac|name|address|access|nets": no block is lost, the address goes to the NAT network that holds it */
	n = dev_cfg_parse("aabbccddee01|TV|192.168.1.20|A|13;aabbccddee02||10.0.2.5|B|;aabbccddee03|Phone||B|2;aabbccddee04|x|172.16.0.9|B|;"
		"aabbccddee05||172.16.0.10||;aabbccddee06|y||||junk;aabbccddee06|y||A|", e, 0, DEV_MAX, nets);
	assert(n == 6);
	assert(e[0].allow == 0x05 && !e[0].block && e[0].host[0] == 20 && !e[0].host[2]);
	assert(e[1].block == 0x7f && e[1].host[1] == 5);
	assert(e[2].block == 0x02 && !e[2].allow);
	assert(e[3].block == 0x7f && e[3].lost[0] == 172 && e[3].lost[3] == 9 && !e[3].host[0]);
	assert(e[4].lost[3] == 10 && !e[4].allow && !e[4].block);	/* only an address: shown until the next save */
	assert(e[5].allow == 0x7f);
	/* written in the new format, without the entry that keeps nothing */
	assert(!dev_cfg_format(e, n, keys, DEV_KEYS));
	assert(!strcmp(keys[0], "aabbccddee01|TV|A120A3;aabbccddee02||B0B25;aabbccddee03|Phone|B2;aabbccddee04|x|B0;aabbccddee06|y|A0"));
	/* the save says which addresses it drops */
	memset(cfg, 0, 16 * sizeof cfg[0]);
	strcpy(cfg[CFG_SYS_DEV2], "aabbccddee04|x|172.16.0.9|B|");
	n = dev_load(f);
	log_text[0] = 0;
	assert(n == 1 && !dev_save(f, n) && strstr(log_text, "172.16.0.9 of aa:bb:cc:dd:ee:04 dropped"));
	assert(!strcmp(cfg[CFG_SYS_DEV1], "aabbccddee04|x|B0") && !cfg[CFG_SYS_DEV2][0]);
	log_text[0] = 0;
	assert(!dev_save(f, n) && !log_text[0]);
}

static void addresses(void)
{
	static const struct { int prefix; const char *unit, *ip; unsigned int host; const char *last; unsigned int size; } cases[] = {
		{ 8, "10.0.0.1", "10.200.3.4", 0xc80304, "10.255.255.254", 0xffffff },
		{ 16, "10.0.0.1", "10.0.1.50", 306, "10.0.255.254", 0xffff },
		{ 24, "10.0.2.1", "10.0.2.50", 50, "10.0.2.254", 255 },
		{ 30, "10.0.0.5", "10.0.0.6", 2, "10.0.0.6", 3 },
	};
	struct dev_nets nets;
	unsigned char a[4], b[4];
	unsigned int host;
	char s[16];
	int i, net;

	for (i = 0; i < 4; i++) {
		memset(nat_mask, 0, sizeof nat_mask);
		set_net(3, cases[i].unit, cases[i].prefix);
		bridge_base = 1;
		dev_nets_load(&nets);
		assert(!nets.n[0].mask && !nets.n[1].mask && nets.n[2].mask);
		assert(!dev_ip_parse(cases[i].ip, a) && !dev_addr_host(&nets, a, &net, &host) && net == 3 && host == cases[i].host);
		assert(dev_host_addr(&nets, 3, host, b) == DEV_ADDR_OK && !memcmp(a, b, 4));
		assert(dev_host_addr(&nets, 3, cases[i].size - 1, b) == DEV_ADDR_OK);
		dev_ip_format(b, s);
		assert(!strcmp(s, cases[i].last));
		/* network, broadcast, beyond the subnet, the unit's own address; a network that is not NAT */
		assert(dev_host_addr(&nets, 3, 0, b) == DEV_ADDR_OUT && dev_host_addr(&nets, 3, cases[i].size, b) == DEV_ADDR_OUT);
		assert(dev_host_addr(&nets, 3, cases[i].size + 1, b) == DEV_ADDR_OUT);
		assert(dev_host_addr(&nets, 3, 1, b) == DEV_ADDR_OUT);	/* .unit is the first host in every case */
		assert(dev_host_addr(&nets, 2, 2, b) == DEV_ADDR_NONAT);
		assert(!dev_ip_parse(cases[i].unit, a) && dev_addr_host(&nets, a, &net, &host) == -1);
	}
	/* router mode: network 1 is the LAN of the settings */
	bridge_base = 0;
	memset(nat_mask, 0, sizeof nat_mask);
	strcpy(cfg[CFG_LAN_IP], "192.168.1.1");
	strcpy(cfg[CFG_LAN_MSK], "255.255.255.0");
	dev_nets_load(&nets);
	assert(nets.n[0].ip == 0xc0a80101u && nets.n[0].mask == 0xffffff00u && !nets.n[1].mask);
	/* bridge-based with network 1 bridged: the LAN settings are not a NAT network */
	bridge_base = 1;
	dev_nets_load(&nets);
	assert(!nets.n[0].mask);
	bridge_base = 0;
}

static void packing(const struct dev_nets *nets)
{
	struct dev_ent d;
	int i, k, n;

	/* DEV_FULL entries of the largest form always fit, 3 per key */
	d = mk(M1, "1234567890123456", "ABABABA");
	for (i = 0; i < DEV_MAX + 4; i++) {
		e[i] = d;
		e[i].mac[4] = (unsigned char)(i >> 8);
		e[i].mac[5] = (unsigned char)i;
		for (k = 0; k < 7; k++)
			e[i].host[k] = 60000 + i;
	}
	assert(!dev_cfg_format(e, DEV_FULL, keys, DEV_KEYS));
	for (i = 0; i < DEV_KEYS; i++)
		assert(keys[i][0] && strlen(keys[i]) <= ACL_KEY_LEN);
	assert(load_keys(f, nets) == DEV_FULL && !memcmp(f, e, DEV_FULL * sizeof(e[0])));
	assert(dev_space(e, DEV_FULL) <= 100 && dev_space(e, DEV_FULL) > 90 && dev_space(e, 0) == 0);
	assert(dev_cfg_format(e, DEV_FULL + 1, keys, DEV_KEYS) && dev_space(e, DEV_FULL + 1) > 100);
	/* refused with nothing written */
	assert(!dev_save(e, DEV_FULL) && dev_load(f) == DEV_FULL);
	dev_keys_get(before);
	assert(dev_save(e, DEV_FULL + 1) == -1);
	dev_keys_get(keys);
	assert(!memcmp(before, keys, sizeof keys));
	/* DEV_MAX normal entries (packed by their real length) */
	for (i = 0; i < DEV_MAX + 1; i++) {
		e[i] = mk(M1, "", "allow");
		e[i].mac[5] = (unsigned char)i;
		sprintf(e[i].name, "device-%03d", i);
		e[i].host[1] = 10 + i;
	}
	assert(!dev_save(e, DEV_MAX) && dev_load(f) == DEV_MAX && !memcmp(f, e, DEV_MAX * sizeof(e[0])));
	assert(dev_space(e, DEV_MAX) < 100);
	assert(dev_save(e, DEV_MAX + 1) == -1);
	/* a key that cannot be written: the keys already written are put back */
	dev_keys_get(before);
	set_fail = CFG_SYS_DEV2;
	assert(dev_save(e, 20) == -2);
	set_fail = -1;
	dev_keys_get(keys);
	assert(!memcmp(before, keys, sizeof keys));
	assert(!dev_save(e, 0));
	for (n = 0; n < DEV_KEYS; n++)
		assert(!cfg[n][0]);
}

static void page_text(const struct dev_nets *nets)
{
	static char list[DEV_MAX * 80];
	char err[200];
	int i, n, k;

	n = dev_api_parse("aa:bb:cc:dd:ee:01|TV|allow|1=192.168.1.20,2=10.0.2.20;AA:BB:CC:DD:EE:02|Phone|DBADDDD|2=10.0.2.21;;aa:bb:cc:dd:ee:03|||1=192.168.1.9;aa:bb:cc:dd:ee:04|x;aa:bb:cc:dd:ee:05||block",
		e, DEV_MAX, nets, NULL, 0, err, sizeof err);
	assert(n == 5 && e[0].allow == 0x7f && e[0].host[0] == 20 && e[0].host[1] == 20);
	assert(e[1].block == 0x02 && e[1].allow == 0x04 && e[1].host[1] == 21 && !strcmp(e[1].name, "Phone"));
	assert(e[2].host[0] == 9 && !strcmp(e[3].name, "x") && e[4].block == 0x7f);
	assert(dev_api_parse("", e, DEV_MAX, nets, NULL, 0, err, sizeof err) == 0);
	assert(dev_api_parse("aa:bb:cc:dd:ee:01||default|;aa:bb:cc:dd:ee:02||DDDDDDD;aa:bb:cc:dd:ee:03", e, DEV_MAX, nets, NULL, 0, err, sizeof err) == 0);
	/* "n=*" keeps the stored number, also one that no longer fits */
	f[0] = mk(M1, "", "default");
	f[0].host[1] = 99;
	f[0].host[4] = 7;
	assert(dev_api_parse("aa:bb:cc:dd:ee:01|a|default|2=*,5=*,3=*", e, DEV_MAX, nets, f, 1, err, sizeof err) == 1 && e[0].host[1] == 99 && e[0].host[4] == 7 && !e[0].host[2]);
	{
		static const struct { const char *in, *why; } bad[] = {
			{ "aa:bb:cc:dd:ee:01|a;zz:bb:cc:dd:ee:02|b", "zz:bb:cc:dd:ee:02: MAC must be" },
			{ "aa:bb:cc:dd:ee:02|a=b", "aa:bb:cc:dd:ee:02: name must be" },
			{ "aa:bb:cc:dd:ee:02|a|maybe", "aa:bb:cc:dd:ee:02: access must be" },
			{ "aa:bb:cc:dd:ee:02|a|ADDDDDX", "aa:bb:cc:dd:ee:02: access must be" },
			{ "aa:bb:cc:dd:ee:02|a||8=10.0.2.5", "aa:bb:cc:dd:ee:02: addresses must be" },
			{ "aa:bb:cc:dd:ee:02|a||2=10.0.2.5,2=10.0.2.6", "aa:bb:cc:dd:ee:02: addresses must be" },
			{ "aa:bb:cc:dd:ee:02|a||2=10.0.2", "aa:bb:cc:dd:ee:02: address must be a.b.c.d" },
			{ "aa:bb:cc:dd:ee:02|a||4=10.0.4.5", "aa:bb:cc:dd:ee:02: network 4 has no addresses of this device" },
			{ "aa:bb:cc:dd:ee:02|a||2=10.0.3.5", "aa:bb:cc:dd:ee:02: 10.0.3.5 is not a device address of network 2" },
			{ "aa:bb:cc:dd:ee:02|a||2=10.0.2.255", "aa:bb:cc:dd:ee:02: 10.0.2.255 is not a device address" },
			{ "aa:bb:cc:dd:ee:02|a||2=10.0.2.1", "aa:bb:cc:dd:ee:02: 10.0.2.1 is not a device address" },
			{ "aa:bb:cc:dd:ee:02|a|||x", "aa:bb:cc:dd:ee:02: too many fields" },
			{ "01:bb:cc:dd:ee:02|a", "01:bb:cc:dd:ee:02: not a device address" },
			{ "aa:bb:cc:dd:ee:01|a;aa:bb:cc:dd:ee:01|b", "aa:bb:cc:dd:ee:01: listed twice" },
			{ "aa:bb:cc:dd:ee:01|a||2=10.0.2.9;aa:bb:cc:dd:ee:02|b||2=10.0.2.9", "aa:bb:cc:dd:ee:02: 10.0.2.9 address is already the fixed address of aa:bb:cc:dd:ee:01 on network 2" },
		};

		for (i = 0; i < (int)(sizeof bad / sizeof bad[0]); i++) {
			assert(dev_api_parse(bad[i].in, e, DEV_MAX, nets, NULL, 0, err, sizeof err) == -1);
			assert(!strncmp(err, bad[i].why, strlen(bad[i].why)));
		}
	}
	/* the longest entry of the page is accepted */
	strcpy(list, "aa:bb:cc:dd:ee:01|1234567890123456|ADDDDDD|");
	for (k = 1; k <= 7; k++)
		sprintf(list + strlen(list), "%s%d=255.255.255.255", k > 1 ? "," : "", k);
	assert(strlen(list) < DEV_API_ITEM_MAX && dev_api_parse(list, e, DEV_MAX, nets, NULL, 0, err, sizeof err) == -1 && !strstr(err, "too long"));
	/* DEV_MAX fit, one more is refused (an empty one is not counted) */
	list[0] = 0;
	for (i = 0; i < DEV_MAX; i++)
		sprintf(list + strlen(list), "a0:00:00:00:00:%02x|d%d;", i + 1, i);
	assert(dev_api_parse(list, e, DEV_MAX, nets, NULL, 0, err, sizeof err) == DEV_MAX);
	strcat(list, "a0:00:00:00:00:77||default;");
	assert(dev_api_parse(list, e, DEV_MAX, nets, NULL, 0, err, sizeof err) == DEV_MAX);
	strcat(list, "a0:00:00:00:00:78|z");
	assert(dev_api_parse(list, e, DEV_MAX, nets, NULL, 0, err, sizeof err) == -1 && strstr(err, "a0:00:00:00:00:78: the list is full (at most " XSTR(DEV_MAX)));
}

#define OP(op, mac, name, arg, net) dev_op(e, n, DEV_MAX, nets, op, mac, name, arg, net, err, sizeof err)

static void changes(const struct dev_nets *nets)
{
	char err[200];
	int i, n = 0;

	n = OP("block", M1, NULL, NULL, 3);
	assert(n == 1 && e[0].block == 0x7f);
	n = OP("fixip", M1, NULL, "192.168.1.20", 1);
	n = OP("fixip", M1, NULL, "10.0.2.20", 0);	/* the network follows from the address */
	assert(n == 1 && e[0].host[0] == 20 && e[0].host[1] == 20 && e[0].block == 0x7f);
	n = OP("name", M1, "TV", NULL, 0);
	/* allow and block keep the networks the entry has an access on, and every address */
	n = OP("access", M1, NULL, "DADADDD", 0);
	assert(e[0].allow == 0x0a && !e[0].block);
	/* settings only on other networks than the client's: the client's network is the one changed */
	n = OP("block", M1, NULL, NULL, 1);
	assert(e[0].block == 0x01 && e[0].allow == 0x0a && e[0].host[1] == 20);
	n = OP("allow", M1, NULL, NULL, 1);
	assert(e[0].allow == 0x0b && !e[0].block);
	n = OP("access", M1, NULL, "DBDDDDD", 0);
	n = OP("allow", M1, NULL, NULL, 1);
	assert(e[0].allow == 0x01 && e[0].block == 0x02);
	/* the same on all seven: all of them */
	n = OP("access", M1, NULL, "block", 0);
	n = OP("allow", M1, NULL, NULL, 4);
	assert(e[0].allow == 0x7f && !e[0].block);
	n = OP("default", M1, NULL, NULL, 4);
	assert(!e[0].allow && !e[0].block);
	n = OP("block", M1, NULL, NULL, 4);
	assert(e[0].block == 0x7f);
	n = OP("access", M1, NULL, "DBDBDDD", 0);
	n = OP("default", M1, NULL, NULL, 0);
	assert(n == 1 && !e[0].block && e[0].host[0] == 20 && !strcmp(e[0].name, "TV"));
	/* allowed on some networks, blocked on others: only the client's network changes */
	n = OP("access", M1, NULL, "DABDDDD", 0);
	assert(OP("block", M1, NULL, NULL, 0) == -1 && strstr(err, "Network > Devices"));
	n = OP("block", M1, NULL, NULL, 2);
	assert(e[0].block == 0x06 && !e[0].allow);
	n = OP("access", M1, NULL, "DABDDDD", 0);
	n = OP("default", M1, NULL, NULL, 3);
	assert(e[0].allow == 0x02 && !e[0].block);
	assert(OP("access", M1, NULL, "AB", 0) == -1 && strstr(err, "ACC must be"));
	/* the client's network has no address: the others keep theirs */
	n = OP("fixip", M1, NULL, "", 3);
	assert(e[0].host[0] == 20 && e[0].host[1] == 20);
	/* clearing the address: of the client's network, all without it */
	n = OP("fixip", M1, NULL, "", 2);
	assert(e[0].host[0] == 20 && !e[0].host[1] && e[0].allow == 0x02);
	n = OP("fixip", M1, NULL, "10.0.2.20", 0);
	n = OP("fixip", M1, NULL, "", 0);
	assert(!e[0].host[0] && !e[0].host[1]);
	n = OP("access", M1, NULL, "default", 0);
	n = OP("name", M1, "", NULL, 0);
	assert(n == 0);
	/* nothing to clear on a device that is not there: no entry made */
	assert(OP("default", M3, NULL, NULL, 0) == 0 && OP("name", M3, "", NULL, 0) == 0 && OP("fixip", M3, NULL, "", 1) == 0 && OP("remove", M3, NULL, NULL, 0) == 0);
	n = OP("allow", M3, "Tablet", NULL, 0);
	n = OP("fixip", M4, NULL, "10.0.2.7", 2);
	assert(n == 2 && OP("fixip", M4, NULL, "10.0.2.7", 2) == 2);	/* its own address again */
	assert(OP("fixip", M5, NULL, "10.0.2.7", 2) == -1 && strstr(err, "10.0.2.7 is already the fixed address of aa:bb:cc:dd:ee:04"));
	assert(OP("fixip", M4, NULL, "10.9.9.9", 2) == -1 && strstr(err, "NAT network"));
	assert(OP("fixip", M4, NULL, "1.2.3", 2) == -1 && strstr(err, "IP must be a.b.c.d"));
	assert(OP("name", M4, "a;b", NULL, 0) == -1 && strstr(err, "NAME must be"));
	assert(OP("dance", M4, NULL, NULL, 0) == -1 && strstr(err, "OP must be"));
	n = OP("remove", M3, NULL, NULL, 0);
	assert(n == 1 && !memcmp(e[0].mac, M4, 6));
	for (i = 0; i < DEV_MAX; i++) {
		e[i] = mk(M1, "", "block");
		e[i].mac[5] = (unsigned char)(i + 10);
	}
	n = DEV_MAX;
	assert(OP("block", M1, NULL, NULL, 0) == -1 && strstr(err, "full (" XSTR(DEV_MAX) ")"));
	assert(OP("default", M1, NULL, NULL, 0) == DEV_MAX);
}

static void acls(void)
{
	static unsigned char macs[DEV_MAX][6];
	char msg[200];
	int i, k, n, policy;

	e[0] = mk(M1, "", "allow");
	e[1] = mk(M2, "", "DADDDDD");
	e[2] = mk(M3, "", "DDADDDD");
	e[3] = mk(M4, "", "block");
	e[4] = mk(M5, "", "BDDDDDD");
	e[5] = mk(M6, "", "BABDDDD");	/* blocked on networks 1 and 3, allowed on 2 */
	n = 6;
	k = dev_acl_build(e, n, 1, 0x02, macs, &policy);
	assert(policy == 2 && k == 3 && has_mac(macs, k, M4) && has_mac(macs, k, M5) && has_mac(macs, k, M6));
	k = dev_acl_build(e, n, 2, 0x02, macs, &policy);
	assert(policy == 1 && k == 3 && has_mac(macs, k, M1) && has_mac(macs, k, M2) && has_mac(macs, k, M6));
	k = dev_acl_build(e, n, 3, 0x02, macs, &policy);
	assert(policy == 2 && k == 2 && has_mac(macs, k, M4) && has_mac(macs, k, M6));
	k = dev_acl_build(e, n, 3, 0x06, macs, &policy);
	assert(policy == 1 && k == 2 && has_mac(macs, k, M1) && has_mac(macs, k, M3));
	k = dev_acl_build(e, 3, 2, 0, macs, &policy);
	assert(policy == 0 && k == 0);
	k = dev_acl_build(e + 3, 2, 2, 0x02, NULL, &policy);
	assert(policy == 1 && k == 0);

	/* nobody allowed on a network; the device in use */
	assert(!acl_lockout(0, e, 0, 0, M1, msg, sizeof msg));
	assert(acl_lockout(2, e, 0, 0, NULL, msg, sizeof msg) == -1 && strstr(msg, "no device is allowed on network 2"));
	assert(acl_lockout(2, e + 2, 1, 0, NULL, msg, sizeof msg) == -1);
	assert(!acl_lockout(0x06, e, 3, 0, NULL, msg, sizeof msg));
	assert(acl_lockout(2, e, 1, 2, M5, msg, sizeof msg) == -1 && strstr(msg, "aa:bb:cc:dd:ee:05") && strstr(msg, "network 2"));
	assert(!acl_lockout(2, e, 1, 1, M5, msg, sizeof msg) && !acl_lockout(2, e, 1, 0, M5, msg, sizeof msg) && !acl_lockout(2, e, 1, -1, M5, msg, sizeof msg));
	/* judged network by network */
	assert(!acl_lockout(2, e, n, 2, M6, msg, sizeof msg));
	assert(acl_lockout(0, e, n, 1, M6, msg, sizeof msg) == -1 && strstr(msg, "cannot be blocked on network 1"));
	assert(!acl_lockout(0, e, n, 2, M6, msg, sizeof msg) && !acl_lockout(0, e, n, 4, M6, msg, sizeof msg));
	assert(acl_lockout(0, e, n, 3, M6, msg, sizeof msg) == -1);
	assert(acl_lockout(0x04, e, n, 3, M6, msg, sizeof msg) == -1 && strstr(msg, "not allowed"));
	net_off_mask = 0x02;	/* a network switched off needs no allowed device */
	assert(!acl_lockout(2, e, 0, 0, NULL, msg, sizeof msg));
	net_off_mask = 0;

	/* at most DEV_ACL_MAX allowed, and as many blocked, on each network */
	for (i = 0; i <= DEV_ACL_MAX; i++) {
		e[i] = mk(M1, "", "DDADDDD");
		e[i].mac[5] = (unsigned char)i;
	}
	assert(!acl_lockout(0, e, DEV_ACL_MAX, 0, NULL, msg, sizeof msg));
	assert(acl_lockout(0, e, DEV_ACL_MAX + 1, 0, NULL, msg, sizeof msg) == -1 && strstr(msg, "more than 63 devices allowed on network 3"));
	for (i = 0; i <= DEV_ACL_MAX; i++) {
		e[i] = mk(M1, "", "DDDDBDD");
		e[i].mac[5] = (unsigned char)i;
	}
	assert(!acl_lockout(0, e, DEV_ACL_MAX, 0, NULL, msg, sizeof msg));
	assert(acl_lockout(0, e, DEV_ACL_MAX + 1, 0, NULL, msg, sizeof msg) == -1 && strstr(msg, "blocked on network 5"));
	/* 64 allowed spread over two networks are fine */
	e[0] = mk(M1, "", "DDDDDBD");
	assert(!acl_lockout(0, e, DEV_ACL_MAX + 1, 0, NULL, msg, sizeof msg));
}

static void dhcp_addresses(const struct dev_nets *nets)
{
	static struct dev_fix fx[DEV_MAX];
	unsigned char ip[4], mask[4], got[4];
	int n;

	/* one network at a time, both formats; numbers outside the subnet are left out */
	n = dev_fix_parse("aabbccddee01|a|D120D230;aabbccddee02|b|B0;aabbccddee03||A25;aabbccddee04||D2999;junk;aabbccddee05|x|10.0.2.44|B|;aabbccddee06|y|192.168.1.77||",
		fx, 0, DEV_MAX, 2, nets);
	assert(n == 3 && !memcmp(fx[0].mac, M1, 6) && fx[0].ip[3] == 30 && !memcmp(fx[1].mac, M3, 6) && fx[1].ip[3] == 5 && fx[2].ip[3] == 44);
	assert(dev_fix_parse("aabbccddee01|a|D120", fx, 0, 0, 1, nets) == 0);
	/* from the settings keys, with the subnet the server runs with */
	memset(cfg, 0, 16 * sizeof cfg[0]);
	strcpy(cfg[CFG_SYS_DEV1], "aabbccddee01|a|B2D120");
	strcpy(cfg[CFG_SYS_DEV16], "aabbccddee03||D2306");
	dev_ip_parse("10.0.0.1", ip);
	dev_ip_parse("255.255.0.0", mask);
	n = dev_fix_load(fx, DEV_MAX, 2, ip, mask);
	assert(n == 1 && fx[0].ip[1] == 0 && fx[0].ip[2] == 1 && fx[0].ip[3] == 50);
	assert(dev_fix_find(fx, n, M3, ip, mask, got) == 1 && !memcmp(got, fx[0].ip, 4) && !dev_fix_find(fx, n, M1, ip, mask, got));
	assert(!dev_fix_other(fx, n, fx[0].ip, M3) && dev_fix_other(fx, n, fx[0].ip, M1) == 1);
	assert(dev_fix_load(fx, DEV_MAX, 1, ip, mask) == 1 && fx[0].ip[3] == 20);
	assert(dev_fix_load(fx, DEV_MAX, 3, ip, mask) == 0 && dev_fix_load(fx, DEV_MAX, 8, ip, mask) == 0);
	memset(cfg, 0, 16 * sizeof cfg[0]);
}

int main(void)
{
	struct dev_nets nets;
	unsigned char m[6], ip[4];
	char s[64];
	int i;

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

	/* router mode: LAN 192.168.1.1/24, network 2 routed at 10.0.2.1/24 */
	addresses();
	set_net(2, "10.0.2.1", 24);
	dev_nets_load(&nets);
	settings_text(&nets);
	old_entries(&nets);
	packing(&nets);
	page_text(&nets);
	changes(&nets);
	acls();
	dhcp_addresses(&nets);

	puts("wifi_acl_test: all checks passed");
	return 0;
}
