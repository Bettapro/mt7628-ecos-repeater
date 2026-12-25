/* Port forwarding (see port_fwd.h for the format). The first part (parsing,
 * checking, translation to IPFilter lines) has no firmware dependencies and is
 * built on the host by tools/port_fwd_test.c with -DPORT_FWD_HOST_TEST; the
 * second part reads the rules from the configuration and keeps the rdr rules
 * of the NAT table and the filter lines in line with them. */
#ifndef PORT_FWD_HOST_TEST
#include <cyg/kernel/kapi.h>
#include <cyg/infra/diag.h>
#include <network.h>
#include <sys/param.h>
#include <cfg_def.h>
#include <cfg_id.h>
#include <cfg_net.h>
#include <sys_status.h>
#endif
#include <arpa/inet.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <port_fwd.h>
#include <ipv4_strict.h>

/* ---------------- parsing and checking ---------------- */

static int pf_err(char *err, int errlen, const char *msg)
{
	if (err && errlen > 0)
		snprintf(err, errlen, "%s", msg);
	return -1;
}

/* "p" (dash 0) or "p-q" (dash 1), 1-65535 */
static int pf_ports(const char *s, int dash, int *lo, int *hi)
{
	char *end;
	long a, b;

	if (*s < '0' || *s > '9')
		return -1;
	a = strtol(s, &end, 10);
	b = a;
	if (dash && *end == '-') {
		if (end[1] < '0' || end[1] > '9')
			return -1;
		b = strtol(end + 1, &end, 10);
	}
	if (*end || a < 1 || b > 65535 || a > b)
		return -1;
	*lo = (int)a;
	*hi = (int)b;
	return 0;
}

/* ports this device answers on itself, on the side the connections come from */
static const char *pf_own_port(const struct pf_rule *r)
{
	int tcp = strcmp(r->proto, "udp") != 0, udp = strcmp(r->proto, "tcp") != 0;

	if (tcp && r->ext_lo <= 80 && r->ext_hi >= 80)
		return "TCP port 80 is this device's web page";
	if (tcp && r->ext_lo <= 23 && r->ext_hi >= 23)
		return "TCP port 23 is this device's Telnet";
	if (udp && r->ext_lo <= 68 && r->ext_hi >= 67)
		return "UDP ports 67 and 68 are this device's DHCP";
	return 0;
}

int pf_rule_parse(const char *line, struct pf_rule *r, char *err, int errlen)
{
	char buf[160], *f[7], *p;
	struct in_addr in;
	unsigned long h;
	int n = 0, i, lo, hi;
	const char *own;

	if (strlen(line) >= sizeof buf)
		return pf_err(err, errlen, "too long");
	strcpy(buf, line);
	for (p = buf, f[n++] = p; *p; p++)
		if (*p == ';') {
			if (n == 7)
				return pf_err(err, errlen, "too many fields (6 or 7 expected)");
			*p = 0;
			f[n++] = p + 1;
		}
	if (n < 6)
		return pf_err(err, errlen, "6 or 7 fields expected, separated by ';'");
	memset(r, 0, sizeof *r);
	if (n == 7) {
		r->from_wg = !strcmp(f[6], "wg") || !strcmp(f[6], "wg,nets");
		r->from_nets = !strcmp(f[6], "nets") || !strcmp(f[6], "wg,nets");
		if (f[6][0] && !r->from_wg && !r->from_nets)
			return pf_err(err, errlen, "from must be empty, wg, nets or wg,nets");
	}

	if (strcmp(f[0], "1") && strcmp(f[0], "0"))
		return pf_err(err, errlen, "on must be 1 or 0");
	r->on = f[0][0] == '1';

	if (strlen(f[1]) > 32)
		return pf_err(err, errlen, "name: at most 32 characters");
	for (i = 0; f[1][i]; i++)
		if ((unsigned char)f[1][i] < 0x20 || (unsigned char)f[1][i] > 0x7e)
			return pf_err(err, errlen, "name: printable ASCII characters only");
	strcpy(r->name, f[1]);

	if (strcmp(f[2], "tcp") && strcmp(f[2], "udp") && strcmp(f[2], "tcpudp"))
		return pf_err(err, errlen, "protocol must be tcp, udp or tcpudp");
	strcpy(r->proto, f[2]);

	if (pf_ports(f[3], 1, &r->ext_lo, &r->ext_hi))
		return pf_err(err, errlen, "external port must be p or p-q (1-65535)");

	/* a.b.c.d only: inet_aton also takes "10.1", hex and octal ("010.0.0.1" = 8.0.0.1) */
	for (i = 0, n = 0, p = f[4]; *p; p++)
		if (*p == '.')
			n++;
		else if (*p < '0' || *p > '9')
			i = 1;
	if (i || n != 3 || strlen(f[4]) > 15 || !ipv4_aton_strict(f[4], &in))
		return pf_err(err, errlen, "address must be a.b.c.d");
	h = ntohl(in.s_addr);
	if ((h >> 24) == 0 || (h >> 24) == 127 || (h >> 24) >= 224)
		return pf_err(err, errlen, "address must be a host address");
	r->ip = in.s_addr;

	if (f[5][0]) {
		if (pf_ports(f[5], 0, &lo, &hi))
			return pf_err(err, errlen, "internal port must be empty or p (1-65535)");
		if (lo + (r->ext_hi - r->ext_lo) > 65535)
			return pf_err(err, errlen, "internal port range goes past 65535");
		r->int_lo = lo == r->ext_lo ? 0 : lo;
	}
	if ((own = pf_own_port(r)))
		return pf_err(err, errlen, own);
	/* the clients of those networks may use this device as their DNS server */
	if ((r->from_wg || r->from_nets) && r->ext_lo <= 53 && r->ext_hi >= 53)
		return pf_err(err, errlen, "port 53 is this device's DNS for WireGuard and the NAT networks");
	return 0;
}

int pf_rule_format(const struct pf_rule *r, char *out, int size)
{
	char ext[12], in[8];
	struct in_addr a;

	if (r->ext_lo == r->ext_hi)
		snprintf(ext, sizeof ext, "%d", r->ext_lo);
	else
		snprintf(ext, sizeof ext, "%d-%d", r->ext_lo, r->ext_hi);
	if (r->int_lo)
		snprintf(in, sizeof in, "%d", r->int_lo);
	else
		in[0] = 0;
	a.s_addr = r->ip;
	return snprintf(out, size, "%d;%s;%s;%s;%s;%s%s", r->on, r->name, r->proto, ext, inet_ntoa(a), in,
		r->from_wg ? (r->from_nets ? ";wg,nets" : ";wg") : r->from_nets ? ";nets" : "");
}

int pf_rules_overlap(const struct pf_rule *a, const struct pf_rule *b)
{
	int ta = strcmp(a->proto, "udp") != 0, ua = strcmp(a->proto, "tcp") != 0;
	int tb = strcmp(b->proto, "udp") != 0, ub = strcmp(b->proto, "tcp") != 0;

	if (!((ta && tb) || (ua && ub)))
		return 0;
	return a->ext_lo <= b->ext_hi && b->ext_lo <= a->ext_hi;
}

const char *pf_rule_check(const struct pf_rule *r, const struct pf_env *env, int *net)
{
	int i;

	*net = -1;
	if (!r->on)
		return "off";
	if (!env->in_if[0] || !env->nnet)
		return "no NAT network";
	for (i = 0; i < env->nnet; i++) {
		const struct pf_net *x = &env->net[i];
		if ((r->ip & x->mask) != (x->ip & x->mask))
			continue;
		*net = i;
		if (r->ip == x->ip)
			return "address is this device";
		if ((r->ip & ~x->mask) == 0 || (r->ip | x->mask) == 0xffffffffUL)
			return "not a host address";
		if (x->via_wg)
			return "network uses WireGuard";
		if (!env->in_ip)
			return "waiting for the address";
		return "applied";
	}
	return "address not in a NAT network";
}

static const char *pf_proto(const struct pf_rule *r)
{
	return !strcmp(r->proto, "tcpudp") ? "tcp/udp" : r->proto;
}

/* the target can be reached: only the Internet side may still be without an address,
 * which the tunnel and the other networks do not need */
static int pf_target_ok(const struct pf_rule *r, const struct pf_env *env, int *net)
{
	const char *s = pf_rule_check(r, env, net);

	return !strcmp(s, "applied") || ((r->from_wg || r->from_nets) && !strcmp(s, "waiting for the address"));
}

/* connections that arrive on ifn at this device's address ip */
static int pf_rdr(const struct pf_rule *r, const char *ifn, unsigned long ip, char *out, int size)
{
	char ext[12], self[16], to[16];
	struct in_addr a;

	if (r->ext_lo == r->ext_hi)
		snprintf(ext, sizeof ext, "%d", r->ext_lo);
	else
		snprintf(ext, sizeof ext, "%d-%d", r->ext_lo, r->ext_hi);
	a.s_addr = ip;
	snprintf(self, sizeof self, "%s", inet_ntoa(a));
	a.s_addr = r->ip;
	snprintf(to, sizeof to, "%s", inet_ntoa(a));
	/* a range keeps its length: ext_lo + k -> int_lo + k */
	return snprintf(out, size, "rdr %s %s/32 port %s -> %s port %d %s\n", ifn, self, ext, to,
		r->int_lo ? r->int_lo : r->ext_lo, pf_proto(r));
}

int pf_rule_nat_line(const struct pf_rule *r, const struct pf_env *env, char *out, int size)
{
	int net;

	out[0] = 0;
	if (strcmp(pf_rule_check(r, env, &net), "applied"))
		return 0;
	return pf_rdr(r, env->in_if, env->in_ip, out, size);
}

int pf_rule_nat_lines(const struct pf_rule *r, const struct pf_env *env, void (*set)(char *))
{
	char line[96];
	int net, i, k, n = 0;

	if (!pf_target_ok(r, env, &net))
		return 0;
	if (pf_rule_nat_line(r, env, line, sizeof line)) {
		set(line);
		n++;
	}
	if (r->from_wg && env->wg_if[0] && env->wg_ip) {
		pf_rdr(r, env->wg_if, env->wg_ip, line, sizeof line);
		set(line);
		n++;
	}
	for (i = 0; r->from_nets && i < env->nnet; i++) {
		const struct pf_net *x = &env->net[i];
		for (k = 0; i != net && k < x->nif; k++) {
			if (!(x->present & (1 << k)))
				continue;
			pf_rdr(r, x->ifn[k], x->ip, line, sizeof line);
			set(line);
			n++;
			if (env->in_ip) {
				pf_rdr(r, x->ifn[k], env->in_ip, line, sizeof line);
				set(line);
				n++;
			}
		}
	}
	return n;
}

int pf_rule_fw_lines(const struct pf_rule *r, const struct pf_env *env, void (*set)(char *))
{
	char line[160], port[32], to[16];
	struct in_addr a;
	int net, i, k, n = 0, lo = r->int_lo ? r->int_lo : r->ext_lo, hi = lo + (r->ext_hi - r->ext_lo);

	if (!pf_target_ok(r, env, &net))
		return 0;
	if (lo == hi)
		snprintf(port, sizeof port, "port = %d", lo);
	else if (hi == 65535)
		snprintf(port, sizeof port, "port >= %d", lo);	/* 65536 is not a port */
	else if (lo == 1)
		snprintf(port, sizeof port, "port <= %d", hi);	/* "port 0 >< hi+1" is not a range */
	else
		snprintf(port, sizeof port, "port %d >< %d", lo - 1, hi + 1);	/* >< excludes both ends */
	a.s_addr = r->ip;
	snprintf(to, sizeof to, "%s", inet_ntoa(a));
	/* the forwarded connection leaving towards the target opens a light state
	 * entry (ipfilter/ip_state.c): its replies pass before the isolation rules of
	 * the target's network and the traffic rules */
	for (k = 0; k < env->net[net].nif; k++) {
		snprintf(line, sizeof line, "pass out quick on %s proto %s from any to %s/32 %s keep state\n",
			env->net[net].ifn[k], pf_proto(r), to, port);
		set(line);
		n++;
	}
	/* out of the network they come from: the filter runs after the translation
	 * (fr_check calls ip_natin first) and the isolation rules of that network block
	 * the target's address */
	if (r->from_wg && env->wg_if[0] && env->wg_ip) {
		snprintf(line, sizeof line, "pass in quick on %s proto %s from any to %s/32 %s\n",
			env->wg_if, pf_proto(r), to, port);
		set(line);
		n++;
	}
	for (i = 0; r->from_nets && i < env->nnet; i++)
		for (k = 0; i != net && k < env->net[i].nif; k++) {
			if (!(env->net[i].present & (1 << k)))
				continue;
			snprintf(line, sizeof line, "pass in quick on %s proto %s from any to %s/32 %s\n",
				env->net[i].ifn[k], pf_proto(r), to, port);
			set(line);
			n++;
		}
	return n;
}

/* ---------------- firmware side ---------------- */

#ifndef PORT_FWD_HOST_TEST
extern int net_extra_routed(int n, unsigned long *ip, unsigned long *mask);
extern int net_extra_eth_net(void);
extern int net_extra_via_wg(int n);
extern int net_extra_wg_parse(const char *s, unsigned long *ip, unsigned long *mask);
extern struct ifnet *ifunit(const char *name);
extern int NAT_setrule(char *natcmd);
extern int NAT_delrule(char *natcmd);
extern void FW_flush(void);
extern void FW_init(void);
extern void flush_fcache(void);
extern void fw_reload_lock(void);
extern void fw_reload_unlock(void);

#define PF_ID(i)	CFG_ID_(CFG_ID_SYS, (176 + (i)), CFG_TYPE_STR, 0)	/* SYS_PFWD1 ... 16 */

/* rdr rules in the NAT table now */
struct pf_line {
	struct pf_line *next;
	int want;			/* pf_nat_sync: the settings still give it */
	char text[1];
};
static struct pf_line *pf_loaded;
static int pf_added;
static volatile int pf_synced;		/* the NAT table is ready */
static cyg_mutex_t pf_lock;
static volatile int pf_lock_ready;

/* The NAT table is changed from the monitor thread (NAT_init, NAT_flush) and from
 * the web server (a save): one at a time. Not the firewall lock: NAT_init does not
 * hold it, and net_extra_lan_changed holds it while FW_init runs. */
static void pf_lock_take(void)
{
	if (!pf_lock_ready) {
		cyg_scheduler_lock();
		if (!pf_lock_ready) {
			cyg_mutex_init(&pf_lock);
			pf_lock_ready = 1;
		}
		cyg_scheduler_unlock();
	}
	cyg_mutex_lock(&pf_lock);
}

int pf_rules_get(int i, char *line, int size)
{
	if (i < 0 || i >= PFWD_MAX)
		return -1;
	line[0] = 0;
	CFG_get_strn(PF_ID(i), line, size);
	return line[0] ? 0 : -1;
}

static int pf_opmode(void)
{
	char v[8];
	v[0] = 0;
	CFG_get_strn(CFG_SYS_OPMODE, v, sizeof v);
	return atoi(v);
}

static void pf_env_fill(struct pf_env *env)
{
	char v[64];
	unsigned long wg_mask;
	int n, k, count, op = pf_opmode(), eth = net_extra_eth_net();

	memset(env, 0, sizeof *env);
	if (op == 1 || op == 2) {
		/* gateway and router: the WAN address; network 1 is the device's LAN */
		struct pf_net *x = &env->net[env->nnet++];
		snprintf(env->in_if, sizeof env->in_if, "%s", primary_wan_ip_set[0].ifname);
		if (primary_wan_ip_set[0].up == CONNECTED)
			env->in_ip = primary_wan_ip_set[0].ip;
		x->id = 1;
		x->ip = SYS_lan_ip;
		x->mask = SYS_lan_mask;
		snprintf(x->ifn[x->nif++], sizeof x->ifn[0], "%s", SYS_lan_if);
	} else if (op == 3) {
		/* bridged layouts: the device's address on the main router's network */
		snprintf(env->in_if, sizeof env->in_if, "%s", SYS_lan_if);
		env->in_ip = SYS_lan_ip;
	} else
		return;		/* access point without routed networks: nothing behind NAT */
	v[0] = 0;
	CFG_get_strn(CFG_WLN_BssidNum, v, sizeof v);
	count = atoi(v);
	for (n = 1; n <= 7 && n <= (count ? count : 1) && env->nnet < PFWD_NETS; n++) {
		struct pf_net *x = &env->net[env->nnet];
		unsigned long ip, mask;
		if (!net_extra_routed(n, &ip, &mask))
			continue;
		memset(x, 0, sizeof *x);
		x->id = n;
		x->ip = ip;
		x->mask = mask;
		snprintf(x->ifn[x->nif++], sizeof x->ifn[0], "ra%d", n - 1);
		if (eth == n)
			snprintf(x->ifn[x->nif++], sizeof x->ifn[0], "%s", "eth1");
		x->via_wg = net_extra_via_wg(n);
		env->nnet++;
	}
	for (n = 0; n < env->nnet; n++)
		for (k = 0; k < env->net[n].nif; k++)
			if (ifunit(env->net[n].ifn[k]))
				env->net[n].present |= 1 << k;
	/* the tunnel's settings change only with a restart; wg0 exists while it is on */
	v[0] = 0;
	CFG_get_strn(CFG_SYS_WG_EN, v, sizeof v);
	if (atoi(v) == 1 && ifunit("wg0")) {
		v[0] = 0;
		CFG_get_strn(CFG_SYS_WG_ADDR, v, sizeof v);
		if (v[0] && net_extra_wg_parse(v, &env->wg_ip, &wg_mask) >= 0)
			strcpy(env->wg_if, "wg0");
		else
			env->wg_ip = 0;
	}
}

unsigned long pf_wg_address(void)
{
	static struct pf_env env;

	pf_env_fill(&env);
	return env.wg_ip;
}

int pf_info(unsigned long *in_ip, int *nets)
{
	static struct pf_env env;
	int i;

	pf_env_fill(&env);
	*in_ip = env.in_ip;
	*nets = 0;
	for (i = 0; i < env.nnet; i++)
		*nets |= 1 << env.net[i].id;
	return env.in_if[0] && env.nnet;
}

int pf_rules_status(int i, char *text, int size)
{
	static struct pf_env env;
	struct pf_rule r;
	char line[CFG_STR_MAX_SZ + 1];
	const char *s = "off";
	int net;

	if (pf_rules_get(i, line, sizeof line) == 0) {
		if (pf_rule_parse(line, &r, 0, 0))
			s = "invalid";
		else {
			pf_env_fill(&env);
			s = pf_rule_check(&r, &env, &net);
		}
	}
	snprintf(text, size, "%s", s);
	return !strcmp(s, "applied");
}

static struct pf_line *pf_line_find(const char *text)
{
	struct pf_line *l;

	for (l = pf_loaded; l && strcmp(l->text, text); l = l->next)
		;
	return l;
}

static void pf_line_keep(char *text)
{
	struct pf_line *l = pf_line_find(text);

	if (l)
		l->want = 1;
}

static void pf_line_add(char *text)
{
	struct pf_line *l;

	if (pf_line_find(text))
		return;
	l = malloc(sizeof *l + strlen(text));
	if (!l) {
		diag_printf("pfwd: out of memory\n");
		return;
	}
	strcpy(l->text, text);
	if (NAT_setrule(text)) {
		free(l);
		return;
	}
	l->want = 1;
	l->next = pf_loaded;
	pf_loaded = l;
	pf_added++;
}

static void pf_nat_each(const struct pf_env *env, void (*set)(char *))
{
	char line[CFG_STR_MAX_SZ + 1];
	struct pf_rule r;
	int i;

	for (i = 0; i < PFWD_MAX; i++)
		if (pf_rules_get(i, line, sizeof line) == 0 && !pf_rule_parse(line, &r, 0, 0))
			pf_rule_nat_lines(&r, env, set);
}

void pf_nat_sync(void)
{
	static struct pf_env env;
	struct pf_line *l, **lp;
	int added, removed = 0;

	pf_lock_take();
	pf_synced = 1;
	pf_env_fill(&env);
	/* first the rules that go, then the new ones: a rule that moves to another
	 * slot or target is replaced */
	for (l = pf_loaded; l; l = l->next)
		l->want = 0;
	pf_nat_each(&env, pf_line_keep);
	for (lp = &pf_loaded; (l = *lp); ) {
		if (l->want) {
			lp = &l->next;
			continue;
		}
		*lp = l->next;
		NAT_delrule(l->text);
		free(l);
		removed++;
	}
	pf_added = 0;
	pf_nat_each(&env, pf_line_add);
	added = pf_added;
	cyg_mutex_unlock(&pf_lock);
	if (added || removed)
		diag_printf("pfwd: %d forwarding rule(s) added, %d removed\n", added, removed);
}

void pf_nat_resync(void)
{
	if (pf_synced)
		pf_nat_sync();
}

void pf_nat_forget(void)
{
	struct pf_line *l;

	pf_lock_take();
	while ((l = pf_loaded)) {
		pf_loaded = l->next;
		free(l);
	}
	cyg_mutex_unlock(&pf_lock);
}

void pf_fw_load(void (*set)(char *))
{
	static struct pf_env env;
	char line[CFG_STR_MAX_SZ + 1];
	struct pf_rule r;
	int i;

	pf_env_fill(&env);
	for (i = 0; i < PFWD_MAX; i++)
		if (pf_rules_get(i, line, sizeof line) == 0 && !pf_rule_parse(line, &r, 0, 0))
			pf_rule_fw_lines(&r, &env, set);
}

/* the filter lines of the targets: as fw_rules_reload() */
static void pf_fw_reload(void)
{
	int s, val = 1;

	fw_reload_lock();
	CFG_get(CFG_FW_EN, &val);
	if (val == 0) {
		s = splimp();
		FW_flush();
		FW_init();
		flush_fcache();
		splx(s);
	} else {
		FW_flush();
		FW_init();
		s = splimp();
		flush_fcache();
		splx(s);
	}
	fw_reload_unlock();
}

void pf_reload(void)
{
	pf_nat_sync();
	pf_fw_reload();
}

/* wg0 is ready (wg/wg_ecos.c): the filter lines of the connections forwarded from the tunnel
 * name it and could not be loaded before. Nothing else reloads them with a static LAN
 * address. */
void pf_fw_wg_up(void)
{
	char line[CFG_STR_MAX_SZ + 1];
	struct pf_rule r;
	int i;

	for (i = 0; i < PFWD_MAX; i++)
		if (pf_rules_get(i, line, sizeof line) == 0 && !pf_rule_parse(line, &r, 0, 0) && r.from_wg) {
			pf_fw_reload();
			return;
		}
}
#endif
