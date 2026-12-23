/* Host test of the member side of a group command (init/group.c): the announcement of the
 * controller names this member, and the group thread fetches. grp_heard, grp_controller and
 * the member part of the thread loop are cut from the source by tools/test_wifi_ui.py and
 * pasted at HEARD and MEMBER_LOOP.
 * Built with -DGROUP_HOST_TEST and crypto/aead.c, crypto/blake2s.c, crypto/sha2.c. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "group.c"

static long clock_s = 1000;
static struct grp_peer g_peers[GROUP_PEERS][GROUP_PATHS];
static int g_role = GROUP_ROLE_MEMBER, g_have_key = 1, g_have_set = 1, g_pass_on, g_sync, g_gap, g_err, g_join_n;
static struct group_join g_join[GROUP_JOIN_MAX];
static struct group_set g_accept;
static struct { int pending; } g_retry;
static const char *g_state = "";
static long g_other_at;
static unsigned long g_gen = 7;
static unsigned char g_key[32] = { 1 }, g_gid[8] = { 2 }, g_salt[GROUP_SALT_LEN] = { 3 }, g_ctl_hash[16] = { 4 };

static const unsigned char ME[6] = { 2, 0, 0, 0, 0, 1 }, OTHER[6] = { 2, 0, 0, 0, 0, 2 },
	CTL[6] = { 2, 0, 0, 0, 0, 9 }, PEER[6] = { 2, 0, 0, 0, 0, 8 };

static long grp_now(void) { return clock_s; }
static void grp_mac(unsigned char mac[6]) { memcpy(mac, ME, 6); }
static void grp_old_protocol(long now) { (void)now; }
static void diag_printf(const char *fmt, ...) { (void)fmt; }
static int grp_local_changed(void) { return 0; }
static void grp_refresh(char *buf) { (void)buf; }

static int pulls;
static void grp_pull(struct grp_peer *ctl, char *buf)
{
	(void)buf;
	assert(!memcmp(ctl->a.mac, CTL, 6));
	pulls++;
}

/* HEARD */

static long last_pull;

static void member_step(void)
{
	static int pull_fails;
	char *buf = NULL;
	long now = grp_now();

	do {
/* MEMBER_LOOP */
	} while (0);
}

/* an announcement on the wire, naming cmd_mac (NULL: no command) */
static void hear(const unsigned char from[6], int role, const unsigned char *cmd_mac)
{
	struct group_announce a;
	unsigned char out[GROUP_ANN_LEN], nonce[12] = { 0 };
	static unsigned long count;
	int n;

	memset(&a, 0, sizeof a);
	a.role = (unsigned char)role;
	memcpy(a.mac, from, 6);
	a.gen = g_gen + (role != GROUP_ROLE_CONTROLLER);	/* a member ahead must still not be followed */
	a.uptime = (unsigned long)clock_s;
	memcpy(a.hash, g_ctl_hash, 16);
	if (cmd_mac)
		memcpy(a.cmd_mac, cmd_mac, 6);
	count++;
	memcpy(nonce, &count, sizeof count);
	n = group_announce_seal(g_key, g_gid, g_salt, nonce, &a, out);
	assert(n > 0);
	grp_heard(out, n, from == CTL ? 0x0a000009u : 0x0a000008u);
}

/* the member loop some time later: how many fetches it made */
static int step(long after)
{
	int before = pulls;

	clock_s += after;
	member_step();
	return pulls - before;
}

int main(void)
{
	g_accept.cats = 1;

	/* in sync, no command: nothing to fetch */
	hear(CTL, GROUP_ROLE_CONTROLLER, NULL);
	assert(!step(10) && !strcmp(g_state, "in sync"));

	/* a command for another member */
	hear(CTL, GROUP_ROLE_CONTROLLER, OTHER);
	assert(!step(10));

	/* named by a node that is not the controller */
	hear(CTL, GROUP_ROLE_CONTROLLER, NULL);
	hear(PEER, GROUP_ROLE_MEMBER, ME);
	assert(!step(10));

	/* for this member: fetched at once, and only once for that announcement */
	hear(CTL, GROUP_ROLE_CONTROLLER, ME);
	assert(step(10) == 1);
	assert(!step(1) && !step(10) && !step(30));

	/* named again within 5 s of a fetch: waits, then fetched */
	hear(CTL, GROUP_ROLE_CONTROLLER, ME);
	assert(step(1) == 1);
	hear(CTL, GROUP_ROLE_CONTROLLER, ME);
	assert(!step(4));
	assert(step(1) == 1);
	assert(!step(10));

	puts("PASS: group command on the member (fetched when the controller names it, not for another member, a non-controller or twice)");
	return 0;
}
