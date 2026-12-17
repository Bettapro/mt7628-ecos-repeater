/* Host test for the Wi-Fi access lists (init/wifi_acl.c): addresses, names, parsing,
 * spreading over the settings keys, networks, lockout checks. Built by tools/test_wifi_ui.py
 * with -DWIFI_ACL_HOST_TEST. */
#include <assert.h>
#include <string.h>
#include <stdio.h>

/* settings: the keys of the two lists and the networks, numbered for this test */
#define CFG_SYS_WIFI_BLOCK	0
#define CFG_SYS_WIFI_BLOCK2	1
#define CFG_SYS_WIFI_BLOCK3	2
#define CFG_SYS_WIFI_BLOCK4	3
#define CFG_SYS_WIFI_BLOCK5	4
#define CFG_SYS_WIFI_ALLOW1	5
#define CFG_SYS_WIFI_ALLOW2	6
#define CFG_SYS_WIFI_ALLOW3	7
#define CFG_SYS_WIFI_ALLOW4	8
#define CFG_SYS_WIFI_ALLOW5	9
#define CFG_SYS_WIFI_ALLOWNET	10
static char cfg[11][257];
static int set_fail = -1;
static int CFG_get_str(int id, char *v) { strcpy(v, cfg[id]); return 0; }
static int CFG_set_str(int id, char *v) { if (id == set_fail) return -1; assert(strlen(v) <= 255); strcpy(cfg[id], v); return 0; }

#include "../ra305x_ap_adv/ra305x_router/init/wifi_acl.c"

int main(void)
{
	struct acl_ent e[ACL_MAX + 4], f[ACL_MAX];
	unsigned char m[6];
	char s[64], msg[200], keys[ACL_KEYS][ACL_KEY_LEN + 1];
	int i, n;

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
	/* names: up to 16 bytes, no control characters, ';' or '=' */
	assert(!acl_name_check("") && !acl_name_check("Living room TV") && !acl_name_check("1234567890123456"));
	assert(!acl_name_check("\xc3\xa8\xc3\xa8"));	/* UTF-8 */
	assert(acl_name_check("12345678901234567") && acl_name_check("a;b") && acl_name_check("a=b") && acl_name_check("a\nb") && acl_name_check("a\x7f") && acl_name_check(NULL));

	/* parsing: the old form "mac;mac", names, junk skipped, repeated addresses once */
	n = acl_parse("aa:bb:cc:dd:ee:01;AA:BB:CC:DD:EE:02=TV;junk;aa:bb:cc:dd:ee:01=again;aa:bb:cc:dd:ee:03=a;b;aa:bb:cc:dd:ee:04=12345678901234567;;aa:bb:cc:dd:ee:05=", e, 0, ACL_MAX);
	assert(n == 4);
	acl_mac_format(e[1].mac, s);
	assert(!strcmp(s, "aa:bb:cc:dd:ee:02") && !strcmp(e[1].name, "TV") && !e[0].name[0]);
	assert(!strcmp(e[2].name, "a") && e[3].mac[5] == 5 && !e[3].name[0]);
	/* appended, at most max */
	n = acl_parse("aa:bb:cc:dd:ee:06;aa:bb:cc:dd:ee:07", e, n, 5);
	assert(n == 5 && e[4].mac[5] == 6);
	/* find, remove */
	m[0] = 0xaa; m[1] = 0xbb; m[2] = 0xcc; m[3] = 0xdd; m[4] = 0xee; m[5] = 0x02;
	assert(acl_find(e, n, m) == 1);
	n = acl_remove(e, n, m);
	assert(n == 4 && acl_find(e, n, m) < 0 && e[1].mac[5] == 3);
	assert(acl_remove(e, n, m) == 4);

	/* spread over the keys: 32 entries with 16-byte names fit in 5 keys, in order */
	for (i = 0; i < ACL_MAX; i++) {
		memset(e[i].mac, 0, 6);
		e[i].mac[4] = 0xab;
		e[i].mac[5] = (unsigned char)i;
		sprintf(e[i].name, "device-name-%04d", i);
	}
	assert(!acl_format(e, ACL_MAX, keys, ACL_KEYS));
	for (i = 0; i < ACL_KEYS; i++)
		assert(strlen(keys[i]) <= ACL_KEY_LEN && keys[i][0]);
	for (n = 0, i = 0; i < ACL_KEYS; i++)
		n = acl_parse(keys[i], f, n, ACL_MAX);
	assert(n == ACL_MAX);
	for (i = 0; i < ACL_MAX; i++)
		assert(!memcmp(f[i].mac, e[i].mac, 6) && !strcmp(f[i].name, e[i].name));
	/* too many for the keys */
	for (i = 0; i < ACL_MAX + 4; i++) {
		memset(e[i].mac, 0, 6);
		e[i].mac[5] = (unsigned char)i;
		sprintf(e[i].name, "device-name-%04d", i);
	}
	assert(acl_format(e, ACL_MAX + 4, keys, ACL_KEYS));
	/* none: every key empty */
	assert(!acl_format(e, 0, keys, ACL_KEYS) && !keys[0][0] && !keys[ACL_KEYS - 1][0]);

	/* settings: save and load both lists, the old SYS_WIFI_BLOCK value read as the first key */
	strcpy(cfg[CFG_SYS_WIFI_BLOCK], "aa:bb:cc:dd:ee:01;aa:bb:cc:dd:ee:02");
	strcpy(cfg[CFG_SYS_WIFI_BLOCK3], "aa:bb:cc:dd:ee:03=Old phone");
	n = acl_load(ACL_BLOCKED, f);
	assert(n == 3 && !strcmp(f[2].name, "Old phone"));
	assert(acl_load(ACL_ALLOWED, f) == 0);
	assert(!acl_save(ACL_ALLOWED, e, ACL_MAX));
	n = acl_load(ACL_ALLOWED, f);
	assert(n == ACL_MAX && !strcmp(f[ACL_MAX - 1].name, "device-name-0031"));
	assert(acl_save(ACL_ALLOWED, e, ACL_MAX + 1));	/* more than ACL_MAX */
	set_fail = CFG_SYS_WIFI_ALLOW2;
	assert(acl_save(ACL_ALLOWED, e, 3));
	set_fail = -1;
	assert(!acl_save(ACL_BLOCKED, e, 0) && !cfg[CFG_SYS_WIFI_BLOCK][0] && !cfg[CFG_SYS_WIFI_BLOCK3][0]);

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

	/* lockout: nobody allowed; the device in use on a limited network and not allowed */
	n = acl_parse("aa:bb:cc:dd:ee:01", f, 0, ACL_MAX);
	assert(!acl_lockout(0, f, 0, 0, m, msg, sizeof msg));
	assert(acl_lockout(2, f, 0, 0, m, msg, sizeof msg) && strstr(msg, "no device is allowed"));
	acl_mac_parse("aa:bb:cc:dd:ee:09", m);
	assert(acl_lockout(2, f, n, 2, m, msg, sizeof msg) && strstr(msg, "aa:bb:cc:dd:ee:09") && strstr(msg, "network 2"));
	assert(!acl_lockout(2, f, n, 1, m, msg, sizeof msg));	/* on network 1, open to everyone */
	assert(!acl_lockout(2, f, n, 0, m, msg, sizeof msg));	/* not a Wi-Fi client */
	assert(!acl_lockout(2, f, n, -1, m, msg, sizeof msg));	/* address unknown */
	acl_mac_parse("aa:bb:cc:dd:ee:01", m);
	assert(!acl_lockout(2, f, n, 2, m, msg, sizeof msg));	/* allowed */
	puts("wifi_acl_test: all checks passed");
	return 0;
}
