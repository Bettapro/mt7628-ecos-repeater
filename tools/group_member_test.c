/* Host test of the member side of a group command (init/group.c): the announcement of the
 * controller names this member, and the group thread fetches. grp_heard, grp_controller and
 * the member part of the thread loop are cut from the source by tools/test_wifi_ui.py and
 * pasted at HEARD and MEMBER_LOOP. Then the client lists: two nodes exchanging them and the
 * snapshot for the web server.
 * Built with -DGROUP_HOST_TEST and crypto/aead.c, crypto/blake2s.c, crypto/sha2.c. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* group.c allocates through this, so that a test can leave it without memory */
static int no_memory;
static void *test_malloc(size_t n) { return no_memory ? NULL : malloc(n); }
#define malloc test_malloc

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
static int locks;
static void grp_cl_lock(void) { locks++; }
static void grp_cl_unlock(void) { locks--; }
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

/* ---------------- the client lists ---------------- */

struct node {
	unsigned char mac[6];
	struct grp_peer peers[GROUP_PEERS][GROUP_PATHS];
	struct group_cstate st;
	struct group_list list;
	unsigned long boot, seq;
	unsigned char wire[2][GROUP_CL_LEN_MAX];
	int len[2], sent;
};

static int no_random;
static long test_random(void *b, size_t n)
{
	static unsigned long count;
	unsigned char *p = b;
	size_t i;

	if (no_random)
		return -1;
	count++;
	for (i = 0; i < n; i++)
		p[i] = (unsigned char)(i < sizeof count ? count >> (8 * i) : 0x5a);
	return (long)n;
}

static void capture(void *ctx, const unsigned char *out, int n)
{
	struct node *x = ctx;

	assert(x->sent < 2 && n <= GROUP_CL_LEN_MAX);
	memcpy(x->wire[x->sent], out, n);
	x->len[x->sent++] = n;
}

static void boot_node(struct node *x, int id, int clients)
{
	int i;

	group_clients_clear(&x->st);
	memset(x, 0, sizeof *x);
	x->mac[0] = 2;
	x->mac[5] = (unsigned char)id;
	x->boot = 100 + id;
	strcpy(x->list.ssid[0], "home");
	x->list.n = clients;
	for (i = 0; i < clients; i++) {
		struct group_client *c = &x->list.client[i];

		c->mac[0] = 4;
		c->mac[4] = (unsigned char)id;
		c->mac[5] = (unsigned char)i;
		c->net = 1;
		c->connected = 60;
		c->ip[0] = 10;
		sprintf(c->name, "dev%d-%d", id, i);
	}
}

/* the announcement of x reaches the table of at */
static void knows(struct node *at, const struct node *x, const char *name, long now)
{
	struct group_announce a;
	int joined;

	memset(&a, 0, sizeof a);
	memcpy(a.mac, x->mac, 6);
	snprintf(a.name, sizeof a.name, "%s", name);
	group_peer_heard(at->peers, &a, x->mac[5], now, &joined);
}

static void send_list(struct node *x, long now)
{
	static unsigned char out[GROUP_CL_LEN_MAX];
	struct group_chead h;

	memset(&h, 0, sizeof h);
	memcpy(h.mac, x->mac, 6);
	h.boot = x->boot;
	h.seq = x->seq++;
	x->sent = 0;
	grp_cl_send(&x->st, g_key, g_gid, &h, &x->list, now, test_random, capture, x, out);
}

/* the last datagrams of x arrive at at; the result of the last one */
static int receive(struct node *at, const struct node *x, long now)
{
	unsigned char in[GROUP_CL_LEN_MAX + 8];
	int k, r = -1;

	for (k = 0; k < x->sent; k++) {
		memcpy(in, x->wire[k], x->len[k]);
		assert(grp_cl_is(in, x->len[k]));
		r = grp_cl_heard(&at->st, at->peers, g_key, g_gid, in, x->len[k], at->mac, now);
	}
	return r;
}

static struct group_snapshot *snapshot(struct node *x, int active, long now, long up)
{
	return grp_cl_snapshot(&x->st, active ? x->peers : NULL, x->mac, "here", &x->list, now, up, !active);
}

static void client_lists(void)
{
	static struct node a, b, old, stranger, filler;
	struct group_snapshot *v;
	long now = 1000;
	int i;

	boot_node(&a, 1, 2);
	boot_node(&b, 2, 0);
	boot_node(&old, 3, 0);
	boot_node(&stranger, 4, 1);
	knows(&a, &b, "kitchen", now);
	knows(&b, &a, "hall", now);
	knows(&a, &old, "attic", now);

	/* no random numbers: nothing is sent */
	no_random = 1;
	send_list(&a, now);
	assert(!a.sent);
	no_random = 0;

	/* no client: still one datagram; first noted only, then accepted once it answers us */
	send_list(&a, now);
	assert(a.sent == 1 && receive(&b, &a, now) == 0);
	send_list(&b, now);
	assert(b.sent == 1 && receive(&a, &b, now) == 1);
	send_list(&a, now);
	assert(receive(&b, &a, now) == 1);

	/* a node whose announcement was never heard */
	send_list(&stranger, now);
	assert(receive(&a, &stranger, now) == -1);
	assert(group_clients_node_state(&a.st, stranger.mac, now) == GROUP_NODE_NO_DATA);

	/* the group not active: this node alone, with its clients */
	v = snapshot(&b, 0, now, 100);
	assert(v && !v->active && v->complete && v->n_nodes == 1 && !v->n_clients);
	group_snapshot_free(v);
	/* a role but no key or no thread: the other nodes are not known */
	v = grp_cl_snapshot(&b.st, NULL, b.mac, "here", &b.list, now, 100, 0);
	assert(v && !v->active && !v->complete && v->n_nodes == 1);
	group_snapshot_free(v);
	v = snapshot(&a, 0, now, 100);
	assert(v && v->n_nodes == 1 && v->n_clients == 2 && v->client[1].self && !strcmp(v->client[1].ssid, "home"));
	group_snapshot_free(v);

	/* active: the other nodes, their clients, and an old firmware that never sends */
	v = snapshot(&b, 1, now + 5, 100);
	assert(v && v->active && v->complete && v->n_nodes == 2 && v->n_clients == 2);
	assert(v->node[0].self && v->node[0].state == GROUP_NODE_OK && !strcmp(v->node[0].name, "here"));
	assert(!strcmp(v->node[1].name, "hall") && v->node[1].state == GROUP_NODE_OK && v->node[1].age == 5);
	assert(v->client[0].node == 1 && !v->client[0].self && v->client[0].net == 1 && v->client[0].ip[0] == 10);
	assert(!strcmp(v->client[0].name, "dev1-0") && !strcmp(v->client[0].ssid, "home") && v->client[0].connected == 60);
	group_snapshot_free(v);
	v = snapshot(&a, 1, now, 100);
	assert(v && !v->complete && v->n_nodes == 3 && v->n_clients == 2);
	for (i = 1; i < v->n_nodes; i++)
		if (!memcmp(v->node[i].mac, old.mac, 6))
			assert(v->node[i].state == GROUP_NODE_NO_DATA && v->node[i].age == -1);
		else
			assert(v->node[i].state == GROUP_NODE_OK);
	group_snapshot_free(v);

	/* a list not renewed: stale, its clients leave, the group is not complete */
	knows(&b, &a, "hall", now + GROUP_CL_AGE_S + 1);
	v = snapshot(&b, 1, now + GROUP_CL_AGE_S + 1, 100);
	assert(v && !v->complete && !v->n_clients && v->node[1].state == GROUP_NODE_STALE
	       && v->node[1].age == GROUP_CL_AGE_S + 1);
	group_snapshot_free(v);

	/* b stops announcing but its list still arrives: it stays known, with its name while the
	 * table has it; long after the last list it is gone */
	a.peers[0][0].seen = a.peers[1][0].seen = 0;
	v = snapshot(&a, 1, now, 100);
	assert(v && v->n_nodes == 2 && !memcmp(v->node[1].mac, b.mac, 6) && v->node[1].state == GROUP_NODE_OK);
	assert(v->complete && v->n_clients == 2);
	group_snapshot_free(v);
	v = snapshot(&a, 1, now + GROUP_PEER_AGE_S * 4, 1000);
	assert(v && v->n_nodes == 2 && !v->complete && v->node[1].state == GROUP_NODE_STALE);
	group_snapshot_free(v);
	v = snapshot(&a, 1, now + GROUP_PEER_AGE_S * 4 + 1, 1000);
	assert(v && v->n_nodes == 1);
	group_snapshot_free(v);

	/* no memory: no snapshot, and a list that cannot be kept is refused */
	boot_node(&filler, 5, 1);
	knows(&a, &filler, "new", now);
	knows(&filler, &a, "hall", now);
	send_list(&a, now);
	assert(receive(&filler, &a, now) == 0);
	send_list(&filler, now);
	assert(receive(&a, &filler, now) == 1);
	send_list(&a, now);
	no_memory = 1;
	assert(!snapshot(&a, 1, now, 100) && !snapshot(&a, 0, now, 100));
	assert(receive(&filler, &a, now) == -1);
	assert(group_clients_node_state(&filler.st, a.mac, now) == GROUP_NODE_NO_DATA);
	no_memory = 0;

	/* released: every list is gone */
	group_clients_clear(&a.st);
	assert(group_clients_node_state(&a.st, b.mac, now) == GROUP_NODE_NO_DATA);

	/* 2 parts, each with its own nonce */
	a.list.n = GROUP_CL_PART + 1;
	for (i = 0; i < a.list.n; i++)
		a.list.client[i].net = 1;
	send_list(&a, now);
	assert(a.sent == 2 && memcmp(a.wire[0] + 12, a.wire[1] + 12, 12));

	/* every row of the table taken: there may be more nodes */
	boot_node(&a, 1, 0);
	for (i = 0; i < GROUP_PEERS; i++) {
		static struct node peer;

		boot_node(&peer, 10 + i, 0);
		boot_node(&filler, 1, 0);
		knows(&a, &peer, "n", now);
		knows(&peer, &a, "a", now);
		send_list(&a, now);
		receive(&peer, &a, now);
		send_list(&peer, now);
		assert(receive(&a, &peer, now) == 1);
		v = snapshot(&a, 1, now, 100);
		assert(v && v->n_nodes == 2 + i && v->complete == (i < GROUP_PEERS - 1));
		group_snapshot_free(v);
	}
	assert(!locks);
	puts("PASS: client lists of the group (two nodes, no client, unknown sender, old firmware, snapshot, stale, no memory, release)");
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
	client_lists();
	return 0;
}
