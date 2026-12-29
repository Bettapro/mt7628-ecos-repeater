/* Host test for wlan_apply_runtime_locked (init/lan_start.c, cut out by tools/test_wifi_ui.py):
 * the driver access lists when the devices list cannot be read for lack of memory, hidden name
 * and client isolation of every network. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wifi_acl.h>

enum { CFG_WLN_BssidNum, CFG_SYS_RSSI_MIN, CFG_SYS_RSSI_NET, CFG_WLN_HideSSID, CFG_SYS_RATE_DOWN, CFG_SYS_RATE_UP, CFG_WLN_NoForwarding };
#define CFG_STR_MAX_SZ 255
#define diag_printf(...) ((void)0)

static char sent[4096];
static int no_memory, net1_off;
static const char *hidden_cfg = "", *isolate_cfg = "";

static int CFG_get_str(int id, char *v) { strcpy(v, id == CFG_WLN_BssidNum ? "2" : id == CFG_WLN_HideSSID ? hidden_cfg : id == CFG_WLN_NoForwarding ? isolate_cfg : ""); return 0; }
static void wlan_drv_set(const char *ifn, const char *cmd) { sprintf(sent + strlen(sent), "%s %s\n", ifn, cmd); }
static void *test_malloc(size_t n) { return no_memory ? NULL : malloc(n); }
int wlan_net_off(int n) { return n == 1 && net1_off; }
int dev_load(struct dev_ent *e) { (void)e; return 0; }
unsigned int acl_allow_nets(void) { return 2; }	/* network 2: only the allowed devices */
int rssi_net_get(const char *list, const char *global, int net) { (void)list; (void)global; (void)net; return 0; }
void acl_nets_format(unsigned int nets, char *out) { (void)nets; out[0] = 0; }
void acl_mac_format(const unsigned char mac[6], char out[18]) { (void)mac; out[0] = 0; }
int dev_acl_build(const struct dev_ent *e, int n, int net, unsigned int allow_nets, unsigned char (*macs)[6], int *policy)
{
	(void)e; (void)n; (void)macs;
	*policy = (allow_nets >> (net - 1)) & 1 ? 1 : 0;
	return 0;
}
void bdg_ratelimit_set(unsigned int down, unsigned int up) { (void)down; (void)up; }

#define malloc test_malloc
#include "wlan_apply_fn.c"

int main(void)
{
	wlan_apply_runtime_locked();
	assert(strstr(sent, "ra0 ACLClearAll=1\n") && strstr(sent, "ra1 AccessPolicy=1\n"));
	/* no memory: the driver's lists and policies stay as they are */
	no_memory = 1;
	sent[0] = 0;
	wlan_apply_runtime_locked();
	assert(!strstr(sent, "ACL") && !strstr(sent, "AccessPolicy") && strstr(sent, "ra1 AssocReqRssiThres=0\n"));
	/* network 1 switched off: nobody joins it, so its list is emptied before the "allow" policy */
	net1_off = 1;
	sent[0] = 0;
	wlan_apply_runtime_locked();
	{
		const char *off = strstr(sent, "ra0 AccessPolicy=0\n"), *clear = strstr(sent, "ra0 ACLClearAll=1\n"),
			*allow = strstr(sent, "ra0 AccessPolicy=1\n");
		assert(off && clear && allow && off < clear && clear < allow);
	}
	assert(!strstr(sent, "ra1 ACL") && !strstr(sent, "ra1 AccessPolicy"));
	puts("PASS: access lists without memory for the devices list (left alone; network 1 off: emptied)");
	/* each network its own item of the lists, a missing item off; network 1 off stays hidden */
	net1_off = no_memory = 0;
	hidden_cfg = "0;1";
	isolate_cfg = "1";
	sent[0] = 0;
	wlan_apply_runtime_locked();
	assert(strstr(sent, "ra0 HideSSID=0\n") && strstr(sent, "ra1 HideSSID=1\n"));
	assert(strstr(sent, "ra0 NoForwarding=1\n") && strstr(sent, "ra1 NoForwarding=0\n"));
	hidden_cfg = "1;0";
	isolate_cfg = "0;1";
	sent[0] = 0;
	wlan_apply_runtime_locked();
	assert(strstr(sent, "ra0 HideSSID=1\n") && strstr(sent, "ra1 HideSSID=0\n"));
	assert(strstr(sent, "ra0 NoForwarding=0\n") && strstr(sent, "ra1 NoForwarding=1\n"));
	net1_off = 1;
	hidden_cfg = "0;0";
	sent[0] = 0;
	wlan_apply_runtime_locked();
	assert(strstr(sent, "ra0 HideSSID=1\n") && !strstr(sent, "ra0 HideSSID=0") && strstr(sent, "ra0 NoForwarding=0\n"));
	puts("PASS: hidden name and client isolation applied to every network");
	return 0;
}
