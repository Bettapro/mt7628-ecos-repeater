/* Host test of the life of a group command (init/group.c): queued by the controller, delivered in a
 * reply to its member, run there, also when the two ends run different firmware. The functions of
 * the device part of group.c are cut from the source by tools/test_wifi_ui.py and pasted at
 * IMPLEMENTATION and SERVE (the part of grp_serve that seals and sends the reply).
 * Built with -DGROUP_HOST_TEST and crypto/aead.c, crypto/blake2s.c, crypto/sha2.c. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "group.c"

static long clock_s = 1000;
static struct group_cmd g_cmds[GROUP_PEERS];
static struct grp_peer g_peers[GROUP_PEERS][GROUP_PATHS];
static int g_role = GROUP_ROLE_CONTROLLER, g_started = 1, g_ann_now;
static char g_last[96];
static long g_reboot_at, g_ident_until;
static unsigned long g_gen = 7;
static unsigned char g_key[32] = { 1 }, g_gid[8] = { 2 };

static long grp_now(void) { return clock_s; }
static void cyg_scheduler_lock(void) { }
static void cyg_scheduler_unlock(void) { }
static int x_getrandom(void *p, int n) { memset(p, 0, n); return n; }
static void diag_printf(const char *fmt, ...) { (void)fmt; }

typedef unsigned long long cyg_tick_count_t;
static cyg_tick_count_t cyg_current_time(void) { return 0; }

/* the reply that went to the socket */
static int write_fails;
static unsigned char sent[256];
static int sent_len;
static int grp_write_by(int s, const unsigned char *b, int n, cyg_tick_count_t deadline)
{
	(void)s; (void)deadline;
	if (write_fails)
		return -1;
	assert(n <= (int)sizeof sent);
	memcpy(sent, b, n);
	sent_len = n;
	return 0;
}

/* IMPLEMENTATION */

#define BLOB	"#GROUP_SET=fw\n"

static const unsigned char M[6] = { 2, 0, 0, 0, 0, 1 }, N[6] = { 2, 0, 0, 0, 0, 2 };
#define M_IP	0x0a00000au
#define N_IP	0x0a00000bu

static void announced(const unsigned char mac[6], unsigned long ip)
{
	struct group_announce a;
	int joined;

	memset(&a, 0, sizeof a);
	a.role = GROUP_ROLE_MEMBER;
	memcpy(a.mac, mac, 6);
	group_peer_heard(g_peers, &a, ip, clock_s, &joined);
}

/* one request of the member: the command in the reply it gets, -1 if the reply did not go out */
static int fetch(const unsigned char mac[6], unsigned long ip)
{
	static const unsigned char nonce_m[16] = { 3 };
	static char buf[sizeof sent];
	const char *blob;
	unsigned long gen;
	int cmd, blen;

	sent_len = 0;
	strcpy(buf + GROUP_REPLY_HDR + 5, BLOB);
	serve_reply(buf, strlen(BLOB), mac, ip, nonce_m);
	if (!sent_len)
		return -1;
	assert(!group_reply_open(g_key, g_gid, nonce_m, sent, sent_len, &gen, &cmd, &blob, &blen));
	assert(gen == 7 && blen == (int)strlen(BLOB) && !memcmp(blob, BLOB, blen));
	return cmd;
}

static void queue(const unsigned char mac[6], int cmd)
{
	g_ann_now = 0;
	assert(!group_command(mac, cmd) && g_ann_now);
}

static void test_delivery(void)
{
	announced(M, M_IP);
	announced(N, N_IP);
	queue(M, GROUP_CMD_RESTART);
	assert(fetch(N, N_IP) == GROUP_CMD_NONE);
	/* the request names a MAC without proof: only the address it announces from gets the command */
	assert(fetch(M, N_IP) == GROUP_CMD_NONE);
	/* a reply that did not go out keeps the command */
	write_fails = 1;
	assert(fetch(M, M_IP) == -1);
	write_fails = 0;
	assert(fetch(M, M_IP) == GROUP_CMD_RESTART);
	assert(strstr(g_last, "restart sent to"));
	assert(fetch(M, M_IP) == GROUP_CMD_NONE);	/* once */

	/* a second command before the fetch replaces the first */
	queue(M, GROUP_CMD_RESTART);
	queue(M, GROUP_CMD_IDENTIFY);
	assert(fetch(M, M_IP) == GROUP_CMD_IDENTIFY);
	assert(fetch(M, M_IP) == GROUP_CMD_NONE);
}

/* A member whose firmware ignores the command MAC of the announcements asks only at its next
 * transfer: it gets the command if that comes in time, else the command is dropped. */
static void test_late_fetch(void)
{
	queue(M, GROUP_CMD_RESTART);
	clock_s += GROUP_CMD_AGE_S;
	announced(M, M_IP);
	assert(fetch(M, M_IP) == GROUP_CMD_RESTART);
	queue(M, GROUP_CMD_RESTART);
	clock_s += GROUP_CMD_AGE_S + 1;
	announced(M, M_IP);
	assert(fetch(M, M_IP) == GROUP_CMD_NONE);
	clock_s -= GROUP_CMD_AGE_S + 1;			/* dropped, not only skipped */
	assert(fetch(M, M_IP) == GROUP_CMD_NONE);
}

/* what became of the last command of a member, as the page sees it */
static int cmd_state(const unsigned char mac[6])
{
	int i;

	for (i = 0; i < GROUP_PEERS; i++)
		if (g_cmds[i].last && !memcmp(g_cmds[i].mac, mac, 6))
			return group_cmd_state(&g_cmds[i], clock_s);
	return GROUP_CMD_ST_NONE;
}

static void test_outcome(void)
{
	unsigned char mac[6] = { 2, 0, 0, 0, 1, 0 };
	int i;

	memset(g_cmds, 0, sizeof g_cmds);
	announced(M, M_IP);
	assert(cmd_state(M) == GROUP_CMD_ST_NONE);
	queue(M, GROUP_CMD_RESTART);
	assert(cmd_state(M) == GROUP_CMD_ST_WAITING);
	assert(fetch(M, M_IP) == GROUP_CMD_RESTART);
	assert(cmd_state(M) == GROUP_CMD_ST_TAKEN);
	clock_s += 1000;
	assert(cmd_state(M) == GROUP_CMD_ST_TAKEN);	/* never turns into expired */

	/* not taken: waiting while a reply could still be on its way, then expired for good */
	queue(M, GROUP_CMD_SYNC);
	clock_s += GROUP_CMD_AGE_S + GROUP_CMD_WRITE_S;
	assert(cmd_state(M) == GROUP_CMD_ST_WAITING);
	clock_s++;
	assert(cmd_state(M) == GROUP_CMD_ST_EXPIRED);
	announced(M, M_IP);
	assert(fetch(M, M_IP) == GROUP_CMD_NONE);
	assert(cmd_state(M) == GROUP_CMD_ST_EXPIRED);

	/* replaced: only the new one counts */
	queue(M, GROUP_CMD_RESTART);
	queue(M, GROUP_CMD_IDENTIFY);
	for (i = 0; i < GROUP_PEERS && !g_cmds[i].last; i++)
		;
	assert(g_cmds[i].last == GROUP_CMD_IDENTIFY && cmd_state(M) == GROUP_CMD_ST_WAITING);

	/* a member keeps its slot; others take unused ones, then the oldest with nothing waiting */
	for (i = 1; i < GROUP_PEERS; i++) {
		clock_s++;
		mac[5] = (unsigned char)i;
		queue(mac, GROUP_CMD_SYNC);
	}
	mac[5] = 100;
	assert(group_command(mac, GROUP_CMD_SYNC) == -1);	/* all waiting */
	clock_s += GROUP_CMD_AGE_S + 1;
	queue(mac, GROUP_CMD_SYNC);
	assert(cmd_state(M) == GROUP_CMD_ST_NONE && cmd_state(mac) == GROUP_CMD_ST_WAITING);
	mac[5] = 1;
	assert(cmd_state(mac) == GROUP_CMD_ST_EXPIRED);
	memset(g_cmds, 0, sizeof g_cmds);
}

/* a command added by a newer controller reaches this member: ignored */
static void test_member(void)
{
	g_last[0] = 0;
	grp_run_cmd(GROUP_CMD_RESTART + 1);
	grp_run_cmd(255);
	grp_run_cmd(GROUP_CMD_NONE);
	assert(!g_reboot_at && !g_ident_until && !g_last[0]);
	grp_run_cmd(GROUP_CMD_SYNC);
	assert(!g_reboot_at && !g_ident_until && strstr(g_last, "sync asked"));
	grp_run_cmd(GROUP_CMD_IDENTIFY);
	assert(g_ident_until == clock_s + GROUP_IDENTIFY_S && !g_reboot_at);
	grp_run_cmd(GROUP_CMD_RESTART);
	assert(g_reboot_at >= clock_s + 3 && g_reboot_at <= clock_s + 5);
}

int main(void)
{
	test_delivery();
	test_late_fetch();
	test_outcome();
	test_member();
	puts("PASS: group commands (delivered once to the announcing address, kept until a reply goes out, expiry, outcome taken or expired, replaced, unknown command ignored)");
	return 0;
}
