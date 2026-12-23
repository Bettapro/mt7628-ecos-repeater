/* Host test for the minimum signal per network (rssi_net_get / rssi_net_parse in init/wifi_acl.c):
 * the list of 7 values, the older global value standing in while the list is empty, values out
 * of range, the page's list. Built by tools/test_wifi_ui.py with -DWIFI_ACL_HOST_TEST. */
#include <assert.h>
#include <string.h>
#include <stdio.h>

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
static int CFG_get_str(int id, char *v) { strcpy(v, cfg[id]); return 0; }
static int CFG_set_str(int id, char *v) { strcpy(cfg[id], v); return 0; }
#define diag_printf(...) ((void)0)
int net_extra_bridge_base(void) { return 0; }
int net_extra_routed(int n, unsigned long *ip, unsigned long *mask) { (void)n; (void)ip; (void)mask; return 0; }
int wlan_net_off(int n) { (void)n; return 0; }

#include "../ra305x_ap_adv/ra305x_router/init/wifi_acl.c"

int main(void)
{
	char out[ACL_NETS * 4 + 1], out2[ACL_NETS * 4 + 1];
	int n;

	/* list: one value per network, empty field or 0 = off, short list = off for the rest */
	assert(rssi_net_get("-80;;-75;0;-60;-95;-50", "", 1) == -80);
	assert(rssi_net_get("-80;;-75;0;-60;-95;-50", "", 2) == 0);
	assert(rssi_net_get("-80;;-75;0;-60;-95;-50", "", 3) == -75);
	assert(rssi_net_get("-80;;-75;0;-60;-95;-50", "", 4) == 0);
	assert(rssi_net_get("-80;;-75;0;-60;-95;-50", "", 5) == -60);
	assert(rssi_net_get("-80;;-75;0;-60;-95;-50", "", 6) == -95);
	assert(rssi_net_get("-80;;-75;0;-60;-95;-50", "", 7) == -50);
	assert(rssi_net_get("-80;-70", "", 2) == -70 && rssi_net_get("-80;-70", "", 3) == 0 && rssi_net_get("-80;-70", "", 7) == 0);
	/* out of range or not a number: off; network out of 1-7: off */
	assert(rssi_net_get("-96;-49;5;abc;-8x;--5;-1000", "", 1) == 0);
	for (n = 2; n <= 7; n++)
		assert(rssi_net_get("-96;-49;5;abc;-8x;--5;-1000", "", n) == 0);
	assert(rssi_net_get("-80;-80", "", 0) == 0 && rssi_net_get("-80;-80", "", 8) == 0 && rssi_net_get(NULL, NULL, 1) == 0);
	/* migration: an empty list means the older global value on every network, valid or not */
	for (n = 1; n <= ACL_NETS; n++) {
		assert(rssi_net_get("", "-80", n) == -80 && rssi_net_get(NULL, "-75", n) == -75);
		assert(rssi_net_get("", "", n) == 0 && rssi_net_get("", "-120", n) == 0 && rssi_net_get("", "-40", n) == 0);
	}
	/* a saved list wins over the global value, even all off */
	assert(rssi_net_get("0;0;0;0;0;0;0", "-80", 1) == 0 && rssi_net_get("-70;0;0;0;0;0;0", "-80", 2) == 0);

	/* the page's list: exactly 7 fields, each 0 or -90..-60, stored in the same form */
	assert(rssi_net_parse("0;-60;-65;-70;-75;-80;-90", out, sizeof(out)) == 0 && !strcmp(out, "0;-60;-65;-70;-75;-80;-90"));
	assert(rssi_net_parse("0;0;0;0;0;0;0", out, sizeof(out)) == 0 && !strcmp(out, "0;0;0;0;0;0;0"));
	assert(rssi_net_parse("-0;0;0;0;0;0;-77", out, sizeof(out)) == 0 && !strcmp(out, "0;0;0;0;0;0;-77"));
	assert(rssi_net_parse("0;0;0;0;0;0", out, sizeof(out)) < 0);		/* 6 fields */
	assert(rssi_net_parse("0;0;0;0;0;0;0;0", out, sizeof(out)) < 0);	/* 8 fields */
	assert(rssi_net_parse("", out, sizeof(out)) < 0 && rssi_net_parse(NULL, out, sizeof(out)) < 0);
	assert(rssi_net_parse("0;0;0;;0;0;0", out, sizeof(out)) < 0);		/* empty field */
	assert(rssi_net_parse("-91;0;0;0;0;0;0", out, sizeof(out)) < 0);	/* weaker than -90 */
	assert(rssi_net_parse("0;0;0;0;0;0;-59", out, sizeof(out)) < 0);	/* stronger than -60 */
	assert(rssi_net_parse("-75;0;0;0;0;0;5", out, sizeof(out)) < 0);
	assert(rssi_net_parse("-75;0;0;a;0;0;0", out, sizeof(out)) < 0 && rssi_net_parse("-;0;0;0;0;0;0", out, sizeof(out)) < 0);
	assert(rssi_net_parse("-75;0;0;0;0;0;0", out, 28) < 0);			/* output too small */
	/* one network saved with the network: only its field changes, the others keep their value */
	assert(rssi_net_set("-70;0;-77;0;0;0;0", "", 2, -85, out, sizeof(out)) == 0 && !strcmp(out, "-70;-85;-77;0;0;0;0"));
	assert(rssi_net_set("-70;-85;-77;0;0;0;0", "", 1, 0, out, sizeof(out)) == 0 && !strcmp(out, "0;-85;-77;0;0;0;0"));
	assert(rssi_net_set("-70;0;0;0;0;0;0", "", 7, -90, out, sizeof(out)) == 0 && !strcmp(out, "-70;0;0;0;0;0;-90"));
	/* empty list: the older global value stays on the other networks */
	assert(rssi_net_set("", "-80", 3, -65, out, sizeof(out)) == 0 && !strcmp(out, "-80;-80;-65;-80;-80;-80;-80"));
	assert(rssi_net_set("", "", 1, -60, out, sizeof(out)) == 0 && !strcmp(out, "-60;0;0;0;0;0;0"));
	assert(rssi_net_set(NULL, NULL, 4, 0, out, sizeof(out)) == 0 && !strcmp(out, "0;0;0;0;0;0;0"));
	/* the result is a list rssi_net_parse accepts */
	assert(rssi_net_set("-70;0;-77;0;0;0;0", "", 5, -75, out, sizeof(out)) == 0 && rssi_net_parse(out, out2, sizeof(out2)) == 0 && !strcmp(out, out2));
	assert(rssi_net_set("", "", 0, -70, out, sizeof(out)) < 0 && rssi_net_set("", "", 8, -70, out, sizeof(out)) < 0);
	assert(rssi_net_set("", "", 1, -59, out, sizeof(out)) < 0 && rssi_net_set("", "", 1, -91, out, sizeof(out)) < 0);
	assert(rssi_net_set("", "", 1, -70, out, 28) < 0);
	printf("rssi_net_test: ok\n");
	return 0;
}
