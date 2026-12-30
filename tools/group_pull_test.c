/* Host test of the member's fetch and of the controller's save of the shared set
 * (init/group.c). The functions of the device part of group.c are cut from the source by
 * tools/test_wifi_ui.py and pasted at IMPLEMENTATION. Built with -DGROUP_HOST_TEST. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <netinet/in.h>
#include <arpa/inet.h>

/* group.c allocates through this, so that a test can leave it without the devices list */
static size_t no_memory_size;
static void *test_malloc(size_t n) { return n == no_memory_size ? NULL : malloc(n); }
#define malloc test_malloc

#include "group.c"
#include <wifi_acl.h>

#define CFG_SYS_GROUP_ROLE	1
#define CFG_SYS_GROUP_SET	2
#define CFG_SYS_GROUP_ACCEPT	3
#define CFG_SYS_GROUP_GEN	4
#define CFG_SYS_GROUP_MANAGED	5
#define CFG_SYS_GROUP_KEY	6
#define CFG_NO_EVENT		0
#define GRP_J_NONE		0
#define GRP_J_NOMATCH		3
#define GRP_J_NOGROUP		4
#define close(s)		((void)(s))

typedef unsigned long cyg_tick_count_t;

static char cfg[8][128];
static struct { char name[32], val[128]; } keys[32];
static int n_keys;

static void CFG_get_strn(int id, char *v, int size) { snprintf(v, size, "%s", cfg[id]); }
static void CFG_set_str(int id, const char *v) { snprintf(cfg[id], sizeof cfg[id], "%s", v); }
static void CFG_commit(int flag) { (void)flag; }

static const char *value(const char *name)
{
	int i;

	for (i = 0; i < n_keys; i++)
		if (!strcmp(keys[i].name, name))
			return keys[i].val;
	return "";
}

static int grp_set(const char *name, const char *val)
{
	int i;

	for (i = 0; i < n_keys && strcmp(keys[i].name, name); i++)
		;
	assert(i < 32);
	if (i == n_keys)
		snprintf(keys[n_keys++].name, sizeof keys[0].name, "%s", name);
	snprintf(keys[i].val, sizeof keys[i].val, "%s", val);
	return 0;
}

static int grp_get(const char *name, char *val, int size)
{
	snprintf(val, size, "%s", value(name));
	return 0;
}

static long clock_s = 1000;
static int g_role, g_have_key = 1, g_have_set, g_started = 1, g_err, g_gap, g_undo_on, g_have_wifi_ref;
static volatile int g_ann_now, g_join_res, cfg_user_unsaved;
static volatile long g_wait_until;
static long g_reboot_at;
static unsigned g_unsaved;
static struct group_save_retry g_retry;
static const char *g_state = "";
static char g_last[96];
static unsigned long g_gen;
static unsigned char g_key[32] = { 1 }, g_gid[8] = { 2 }, g_hash[16], g_ctl_hash[16], g_ref[16], g_wifi_ref[16];
static struct group_set g_set, g_accept, g_got;
static struct grp_peer g_peers[GROUP_PEERS][GROUP_PATHS];

static long grp_now(void) { return clock_s; }
static void diag_printf(const char *fmt, ...) { (void)fmt; }
static void group_cfg_lock(void) {}
static void group_cfg_unlock(void) {}
static void grp_mac(unsigned char mac[6]) { memset(mac, 2, 6); }
static cyg_tick_count_t cyg_current_time(void) { return 0; }
static long x_getrandom(void *p, size_t n) { memset(p, 0, n); return (long)n; }
static int saves, undone, after_saves;
static int grp_save(void) { saves++; return 0; }
static void grp_undo_end(int undo) { undone += undo; g_undo_on = 0; }
static void grp_run_cmd(int cmd) { (void)cmd; }
static void grp_after_save(unsigned changed) { (void)changed; after_saves++; }

/* the devices list: the lockout check passes whenever it runs */
int dev_load(struct dev_ent *e) { (void)e; return 0; }
unsigned int acl_allow_nets(void) { return 1; }
int acl_lockout(unsigned int nets, const struct dev_ent *e, int n, int req_net, const unsigned char req_mac[6], char *msg, int len)
{
	(void)nets; (void)e; (void)n; (void)req_net; (void)req_mac; (void)msg; (void)len;
	return 0;
}

/* the controller's side of the transfer */
static unsigned char reply[GROUP_REPLY_HDR + 5 + GROUP_BLOB_MAX + 16];
static int reply_at;
static int grp_connect(unsigned long ip) { (void)ip; reply_at = 0; return 1; }
static int grp_write_all(int s, const unsigned char *p, int n) { (void)s; (void)p; (void)n; return 0; }
static int grp_read_all(int s, unsigned char *p, int n, cyg_tick_count_t until)
{
	(void)s; (void)until;
	memcpy(p, reply + reply_at, n);
	reply_at += n;
	return 0;
}

/* IMPLEMENTATION */

static char buf[GROUP_REPLY_HDR + 5 + GROUP_BLOB_MAX + 16];

/* the package of a controller that shares the devices list, its minimum signal now rssi */
static void controller_sends(const char *rssi)
{
	static const unsigned char nonce[12] = { 1 }, nonce_m[16] = { 0 };
	static char blob[GROUP_BLOB_MAX];
	struct group_set g;
	int n;

	n_keys = 0;
	grp_set("SYS_RSSI_MIN", rssi);
	assert(!group_set_parse("clients", &g));
	n = group_build(&g, grp_get, blob, sizeof blob);
	assert(n > 0 && group_reply_seal(g_key, g_gid, nonce, nonce_m, 5, 0, blob, n, reply) > 0);
	n_keys = 0;
	grp_set("SYS_RSSI_MIN", "-80");
}

static void member(const char *in_ram, const char *stored)
{
	g_role = GROUP_ROLE_MEMBER;
	memset(cfg, 0, sizeof cfg);
	strcpy(cfg[CFG_SYS_GROUP_ROLE], "member");
	memset(cfg[CFG_SYS_GROUP_KEY], '0', 64);
	memcpy(cfg[CFG_SYS_GROUP_KEY], "01", 2);
	strcpy(cfg[CFG_SYS_GROUP_ACCEPT], stored);
	assert(!group_accept_parse(in_ram, &g_accept));
	g_gen = 0;
	g_err = saves = undone = after_saves = 0;
}

static void pull(void)
{
	struct grp_peer ctl;

	memset(&ctl, 0, sizeof ctl);
	grp_pull(&ctl, buf);
}

/* a controller sharing network 1, its generation saved */
static void controller(void)
{
	g_role = GROUP_ROLE_CONTROLLER;
	memset(cfg, 0, sizeof cfg);
	strcpy(cfg[CFG_SYS_GROUP_ROLE], "controller");
	strcpy(cfg[CFG_SYS_GROUP_SET], "wifi:1");
	n_keys = 0;
	grp_set("WLN_SSID1", "Home");
	grp_set("WLN_WPAPSK1", "homepassword");
	grp_set("WLN_SSID2", "Office");
	grp_set("WLN_WPAPSK2", "officepassword");
	assert(!group_set_parse("wifi:1", &g_set));
	g_have_wifi_ref = 0;
	g_wait_until = 0;
	g_gen = 0;
	assert(grp_refresh2(buf, 1) > 0 && g_gen == 1);
	saves = 0;
}

int main(void)
{
	/* the fetch as it is */
	member("", "");
	controller_sends("-70");
	pull();
	assert(!g_err && saves == 1 && g_gen == 5 && !strcmp(value("SYS_RSSI_MIN"), "-70"));

	/* another ACCEPT saved during the transfer, the thread has not read it yet */
	member("none", "clients");
	controller_sends("-70");
	pull();
	assert(!strcmp(value("SYS_RSSI_MIN"), "-70"));
	member("", "none");
	controller_sends("-70");
	pull();
	assert(!strcmp(value("SYS_RSSI_MIN"), "-80"));

	/* no memory for the devices list: the lockout check cannot run, the package is refused
	 * and the generation stays to be fetched */
	member("", "");
	controller_sends("-70");
	no_memory_size = DEV_MAX * sizeof(struct dev_ent);
	pull();
	no_memory_size = 0;
	assert(g_err && undone == 1 && !saves && !after_saves && !g_gen);
	assert(!strcmp(g_state, "package refused") && strstr(g_last, "no memory"));

	/* another shared set: its generation goes with the POST's own save, and nothing to
	 * wait for */
	controller();
	strcpy(cfg[CFG_SYS_GROUP_SET], "wifi:1,2");
	group_cfg_precommit();
	assert(g_gen == 2 && !saves && !g_wait_until);
	assert(!group_set_parse(cfg[CFG_SYS_GROUP_SET], &g_set));	/* the thread, after the save */
	assert(grp_refresh2(buf, 1) > 0 && g_gen == 2 && !saves);

	/* a new password of a shared network still arms the wait */
	controller();
	grp_set("WLN_WPAPSK1", "newpassword");
	group_cfg_precommit();
	assert(g_gen == 2 && g_wait_until);

	/* a restored backup changes the set and a password together: the members still need
	 * the wait, also when the renamed network is no longer shared */
	controller();
	strcpy(cfg[CFG_SYS_GROUP_SET], "wifi:1,2");
	grp_set("WLN_WPAPSK1", "newpassword");
	group_cfg_precommit();
	assert(g_gen == 2 && !saves && g_wait_until);
	controller();
	strcpy(cfg[CFG_SYS_GROUP_SET], "wifi:2");
	grp_set("WLN_WPAPSK1", "newpassword");
	group_cfg_precommit();
	assert(g_gen == 2 && !saves && g_wait_until);

	/* a node leaving the group keeps its set */
	controller();
	strcpy(cfg[CFG_SYS_GROUP_ROLE], "off");
	cfg[CFG_SYS_GROUP_SET][0] = 0;
	group_cfg_precommit();
	assert(g_gen == 1 && g_set.nets == 1);

	puts("PASS: group fetch (ACCEPT saved during the transfer, no memory for the lockout check) and the shared set saved with its generation");
	return 0;
}
