/* Host test of the member side of a group command (init/group.c): the announcement of the
 * controller names this member, and the group thread fetches. grp_heard, grp_controller and
 * the member part of the thread loop are cut from the source by tools/test_wifi_ui.py and
 * pasted at HEARD and MEMBER_LOOP. Then the client lists: two nodes exchanging them and the
 * snapshot for the web server.
 * Built with -DGROUP_HOST_TEST and crypto/aead.c, crypto/blake2s.c, crypto/sha2.c. */
#include <assert.h>
#include <limits.h>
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

/* node, client k of its list: mac */
static void set_mac(struct node *x, int k, const unsigned char mac[6])
{
	memcpy(x->list.client[k].mac, mac, 6);
}

static int row(const struct group_snapshot *v, const unsigned char mac[6])
{
	int i, n = 0;

	for (i = 0; i < v->n_clients; i++)
		n += !memcmp(v->client[i].mac, mac, 6);
	return n;
}

/* repeaters in a chain: "down" is connected to "up" and translates the addresses */
static void client_chain(void)
{
	static struct node up, down;
	static const unsigned char up_mac[6] = {0x00, 0x11, 0x22, 0x00, 0x00, 0x01};
	static const unsigned char down_mac[6] = {0x00, 0x11, 0x22, 0x00, 0x00, 0x02};
	static const unsigned char own[6] = {0x02, 0x11, 0x22, 0x00, 0x00, 0x02};	/* down's own address */
	static const unsigned char phone[6] = {0x0a, 0x33, 0x44, 0xaa, 0xbb, 0xcc};	/* Wi-Fi client of down */
	static const unsigned char phone_up[6] = {0x02, 0x11, 0x22, 0xaa, 0xbb, 0xcc};
	static const unsigned char wired_up[6] = {0x02, 0x11, 0x22, 0x01, 0x02, 0x03};	/* wired on down */
	static const unsigned char similar[6] = {0x02, 0x11, 0x22, 0xaa, 0xbb, 0xcd};	/* same prefix */
	static const unsigned char tail[6] = {0x06, 0x55, 0x66, 0xaa, 0xbb, 0xcc};	/* same last 3 bytes */
	struct group_snapshot *v;
	long now = 1000;

	/* only the exact address */
	assert(group_client_translated(phone_up, down_mac, phone));
	assert(group_client_translated(own, down_mac, down_mac));
	assert(!group_client_translated(similar, down_mac, phone) && !group_client_translated(tail, down_mac, phone));
	assert(!group_client_translated(down_mac, down_mac, down_mac));
	assert(!group_client_translated(phone_up, down_mac, phone_up));
	assert(!group_client_translated(own, own, own));	/* a node whose address is already local */

	boot_node(&up, 1, 5);
	boot_node(&down, 2, 1);
	memcpy(up.mac, up_mac, 6);
	memcpy(down.mac, down_mac, 6);
	set_mac(&up, 0, own);
	set_mac(&up, 1, phone_up);
	set_mac(&up, 2, wired_up);
	set_mac(&up, 3, similar);
	set_mac(&up, 4, tail);
	set_mac(&down, 0, phone);
	knows(&up, &down, "down", now);
	knows(&down, &up, "up", now);

	/* the downstream node is known but its list is not here: every row stays */
	v = snapshot(&up, 1, now, 100);
	assert(v && v->n_nodes == 2 && v->n_clients == 5 && !v->complete);
	group_snapshot_free(v);

	send_list(&up, now);
	receive(&down, &up, now);
	send_list(&down, now);
	receive(&up, &down, now);
	send_list(&up, now);
	receive(&down, &up, now);

	/* seen from upstream: the phone once, on "down"; the wired client is in no list, so its
	 * row cannot be told from a real one and stays */
	v = snapshot(&up, 1, now, 100);
	assert(v && v->complete && v->n_clients == 4);
	assert(row(v, phone) == 1 && !row(v, phone_up) && !row(v, own));
	assert(row(v, wired_up) == 1 && row(v, similar) == 1 && row(v, tail) == 1);
	group_snapshot_free(v);
	/* seen from downstream: the same */
	v = snapshot(&down, 1, now, 100);
	assert(v && v->complete && v->n_clients == 4 && row(v, phone) == 1 && !row(v, phone_up) && !row(v, own));
	group_snapshot_free(v);
	/* the group not active: the local list as it is */
	v = snapshot(&up, 0, now, 100);
	assert(v && v->n_clients == 5);
	group_snapshot_free(v);
	/* the list of "down" out of date: every row is back */
	v = snapshot(&up, 1, now + GROUP_CL_AGE_S + 1, 100);
	assert(v && !v->complete && v->n_clients == 5);
	group_snapshot_free(v);
	group_clients_clear(&up.st);
	group_clients_clear(&down.st);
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

/* ---------------- the devices for the page ---------------- */

static struct group_announce ann(int id, const char *name)
{
	struct group_announce a;

	memset(&a, 0, sizeof a);
	a.role = GROUP_ROLE_MEMBER;
	a.mac[0] = 2;
	a.mac[4] = 7;
	a.mac[5] = (unsigned char)id;
	snprintf(a.name, sizeof a.name, "%s", name);
	a.uptime = 500;
	return a;
}

static void peer_at(struct grp_peer tab[][GROUP_PATHS], int id, const char *name, long now)
{
	struct group_announce a = ann(id, name);
	int joined;

	group_peer_heard(tab, &a, 0x0100000au + id, now, &joined);
}

static const char *devices(struct grp_peer tab[][GROUP_PATHS], const struct group_announce *self,
			   const struct group_cmd *cmds, long now)
{
	static char buf[GROUP_JSON_MAX];
	static const unsigned char hash[16];
	static const struct group_cmd none[GROUP_PEERS];
	struct group_set set = { 0, 0 };
	struct grp_jbuf j;

	grp_jinit(&j, buf, sizeof buf);
	grp_devices_json(&j, tab, self, 0x0100000au, hash, &set, cmds ? cmds : none, now);
	assert(!j.bad);
	return buf;
}

static void device_list(void)
{
	static struct grp_peer tab[GROUP_PEERS][GROUP_PATHS];
	static struct node x;
	struct group_cmd cmds[GROUP_PEERS];
	struct group_announce self = ann(0, "me");
	struct group_snapshot *v;
	const char *s, *p;
	static char wide[33], fw[13];
	static char buf[GROUP_JSON_MAX];
	struct group_set set, got, applied;
	struct grp_jbuf j;
	static const unsigned char hash[16];
	long now = 1000;
	int i, n;

	/* this device first, also alone; without a role the list is empty */
	assert(!strcmp(devices(tab, NULL, NULL, now), "\"peers\":[]"));
	s = devices(tab, &self, NULL, now);
	assert(strstr(s, "\"peers\":[{\"mac\":\"02:00:00:00:07:00\",\"ip\":\"10.0.0.1\"") == s);
	assert(strstr(s, "\"self\":true,\"link\":\"online\""));

	peer_at(tab, 1, "hall", now);
	s = devices(tab, &self, NULL, now + 34);
	assert(strstr(s, "\"self\":true") < strstr(s, "\"name\":\"hall\""));
	assert(strstr(s, "\"age\":34,") && strstr(s, "\"self\":false,\"link\":\"online\",\"cmd\":\"\",\"cmd_state\":\"\""));
	assert(strstr(devices(tab, &self, NULL, now + 35), "\"self\":false,\"link\":\"online\""));
	assert(strstr(devices(tab, &self, NULL, now + 36), "\"link\":\"silent\""));
	assert(strstr(devices(tab, &self, NULL, now + 140), "\"link\":\"silent\""));
	assert(!grp_offline_count(tab, now + 140) && grp_offline_count(tab, now + 141) == 1);
	s = devices(tab, &self, NULL, now + 100000);
	assert(strstr(s, "\"name\":\"hall\"") && strstr(s, "\"age\":100000,") && strstr(s, "\"link\":\"offline\""));
	/* back: online again, not a new device */
	peer_at(tab, 1, "hall", now + 100001);
	assert(!grp_offline_count(tab, now + 100001));
	assert(!strstr(devices(tab, &self, NULL, now + 100001), "offline"));

	/* the command of a device */
	memset(cmds, 0, sizeof cmds);
	memcpy(cmds[3].mac, ann(1, "").mac, 6);
	cmds[3].cmd = cmds[3].last = GROUP_CMD_RESTART;
	cmds[3].at = now + 100001;
	s = devices(tab, &self, cmds, now + 100011);
	assert(strstr(s, "\"pending\":\"restart\"") && strstr(s, "\"cmd\":\"restart\",\"cmd_state\":\"waiting\",\"cmd_age\":10}"));
	cmds[3].cmd = 0;
	cmds[3].taken = 1;
	s = devices(tab, &self, cmds, now + 100011);
	assert(strstr(s, "\"pending\":\"\"") && strstr(s, "\"cmd_state\":\"taken\""));
	cmds[3].taken = 0;
	assert(strstr(devices(tab, &self, cmds, now + 100011), "\"cmd_state\":\"expired\""));

	/* no controller heard: only a member with a key, after it has listened */
	assert(grp_no_controller(tab, GROUP_ROLE_MEMBER, 1, now));
	assert(!grp_no_controller(tab, GROUP_ROLE_MEMBER, 1, GROUP_PEER_AGE_S));
	assert(!grp_no_controller(tab, GROUP_ROLE_CONTROLLER, 1, now) && !grp_no_controller(tab, GROUP_ROLE_MEMBER, 0, now));
	{
		struct group_announce a = ann(9, "ctl");
		int joined;

		a.role = GROUP_ROLE_CONTROLLER;
		group_peer_heard(tab, &a, 9, now, &joined);
	}
	assert(!grp_no_controller(tab, GROUP_ROLE_MEMBER, 1, now + 35));
	assert(grp_no_controller(tab, GROUP_ROLE_MEMBER, 1, now + 36));

	/* a full table: an offline row is taken only for a new device, the longest offline first;
	 * an empty row before any */
	memset(tab, 0, sizeof tab);
	peer_at(tab, 1, "old1", 100);
	peer_at(tab, 2, "old2", 50);
	peer_at(tab, 3, "new3", 1000);
	assert(group_peer_row(tab, ann(2, "").mac));
	for (i = 4; i <= GROUP_PEERS; i++)
		peer_at(tab, i, "n", 1000);
	peer_at(tab, 20, "x", 1000);
	assert(!group_peer_row(tab, ann(2, "").mac) && group_peer_row(tab, ann(1, "").mac));
	peer_at(tab, 21, "y", 1000);
	assert(!group_peer_row(tab, ann(1, "").mac) && group_peer_row(tab, ann(20, "").mac));

	/* the counter of seconds wraps: ages stay right */
	memset(tab, 0, sizeof tab);
	peer_at(tab, 1, "hall", LONG_MAX - 10);
	s = devices(tab, &self, NULL, (long)((unsigned long)LONG_MAX + 10));
	assert(strstr(s, "\"age\":20,") && !strstr(s, "silent"));
	assert(grp_offline_count(tab, (long)((unsigned long)LONG_MAX + 200)) == 1);

	/* offline devices give no clients */
	boot_node(&x, 1, 2);
	memset(x.peers, 0, sizeof x.peers);
	peer_at(x.peers, 1, "hall", 1000);
	v = grp_cl_snapshot(&x.st, x.peers, x.mac, "here", &x.list, 1141, 2000, 0);
	assert(v && v->n_nodes == 1 && v->n_clients == 2 && v->client[0].self && v->client[1].self);
	group_snapshot_free(v);

	/* a member that has not seen the manifest since its restart */
	got.cats = got.nets = 0;
	applied.cats = 3;
	applied.nets = 1;
	assert(grp_ctl_set(&got, &applied) == &applied);
	got.cats = 1;
	assert(grp_ctl_set(&got, &applied) == &got);

	/* worst case: every row taken, every text as long as it gets and escaped */
	memset(wide, 0xff, 32);
	memset(fw, 0xff, 12);
	memset(tab, 0, sizeof tab);
	memset(cmds, 0, sizeof cmds);
	for (i = 0; i < GROUP_PEERS; i++) {
		struct group_announce a = ann(30 + i, wide);
		int joined;

		memcpy(a.fw, fw, sizeof a.fw);
		a.uptime = a.gen = 0xffffffffu;
		a.accept_cats = GROUP_C_ALL;
		a.accept_nets = 0x7f;
		a.rssi = -128;
		a.rate = a.mem_kb = 65535;
		a.clients = a.channel = 255;
		a.cpu = 100;
		group_peer_heard(tab, &a, 0xffffffffu, 1, &joined);
		memcpy(cmds[i].mac, a.mac, 6);
		cmds[i].cmd = cmds[i].last = GROUP_CMD_IDENTIFY;
		cmds[i].at = 2000000000;
		if (!i)
			self = a;
	}
	set.cats = GROUP_C_ALL;
	set.nets = 0x7f;
	grp_jinit(&j, buf, sizeof buf);
	grp_devices_json(&j, tab, &self, 0xffffffffu, hash, &set, cmds, 2000000000);
	/* 1 KB stays for the fields before the list */
	assert(!j.bad && j.n + 1024 <= GROUP_JSON_MAX);
	for (n = 0, p = buf; (p = strstr(p, "\"mac\"")) != NULL; p++)
		n++;
	assert(n == GROUP_PEERS + 1);
	/* and a buffer too small says so instead of cutting the text */
	grp_jinit(&j, buf, 2000);
	grp_devices_json(&j, tab, &self, 0xffffffffu, hash, &set, cmds, 2000000000);
	assert(j.bad);
	puts("PASS: devices of the group for the page (this one first, age thresholds, offline kept and reused, return, commands, no controller, counter wrap, worst case size)");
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
	client_chain();
	device_list();
	return 0;
}
