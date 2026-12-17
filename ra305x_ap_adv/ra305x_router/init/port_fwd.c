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
	char buf[160], *f[6], *p;
	struct in_addr in;
	unsigned long h;
	int n = 0, i, lo, hi;
	const char *own;

	if (strlen(line) >= sizeof buf)
		return pf_err(err, errlen, "too long");
	strcpy(buf, line);
	for (p = buf, f[n++] = p; *p; p++)
		if (*p == ';') {
			if (n == 6)
				return pf_err(err, errlen, "too many fields (6 expected)");
			*p = 0;
			f[n++] = p + 1;
		}
	if (n != 6)
		return pf_err(err, errlen, "6 fields expected, separated by ';'");
	memset(r, 0, sizeof *r);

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
	return snprintf(out, size, "%d;%s;%s;%s;%s;%s", r->on, r->name, r->proto, ext, inet_ntoa(a), in);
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

int pf_rule_nat_line(const struct pf_rule *r, const struct pf_env *env, char *out, int size)
{
	char ext[12], self[16], to[16];
	struct in_addr a;
	int net;

	out[0] = 0;
	if (strcmp(pf_rule_check(r, env, &net), "applied"))
		return 0;
	if (r->ext_lo == r->ext_hi)
		snprintf(ext, sizeof ext, "%d", r->ext_lo);
	else
		snprintf(ext, sizeof ext, "%d-%d", r->ext_lo, r->ext_hi);
	a.s_addr = env->in_ip;
	snprintf(self, sizeof self, "%s", inet_ntoa(a));
	a.s_addr = r->ip;
	snprintf(to, sizeof to, "%s", inet_ntoa(a));
	/* a range keeps its length: ext_lo + k -> int_lo + k */
	return snprintf(out, size, "rdr %s %s/32 port %s -> %s port %d %s\n", env->in_if, self, ext, to,
		r->int_lo ? r->int_lo : r->ext_lo, pf_proto(r));
}

int pf_rule_fw_lines(const struct pf_rule *r, const struct pf_env *env, void (*set)(char *))
{
	char line[160], port[32], to[16];
	struct in_addr a;
	int net, k, lo = r->int_lo ? r->int_lo : r->ext_lo, hi = lo + (r->ext_hi - r->ext_lo);

	if (strcmp(pf_rule_check(r, env, &net), "applied"))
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
	}
	return k;
}

/* ---------------- firmware side ---------------- */

#ifndef PORT_FWD_HOST_TEST
extern int net_extra_routed(int n, unsigned long *ip, unsigned long *mask);
extern int net_extra_eth_net(void);
extern int net_extra_via_wg(int n);
extern int NAT_setrule(char *natcmd);
extern int NAT_delrule(char *natcmd);
extern void FW_flush(void);
extern void FW_init(void);
extern void flush_fcache(void);
extern void fw_reload_lock(void);
extern void fw_reload_unlock(void);

#define PF_ID(i)	CFG_ID_(CFG_ID_SYS, (176 + (i)), CFG_TYPE_STR, 0)	/* SYS_PFWD1 ... 16 */

/* rdr rules in the NAT table now, in rule order ("" = none) */
static char pf_loaded[PFWD_MAX][96];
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
	char v[8];
	int n, count, op = pf_opmode(), eth = net_extra_eth_net();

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

void pf_nat_sync(void)
{
	static struct pf_env env;
	static char want[PFWD_MAX][96];
	char line[CFG_STR_MAX_SZ + 1];
	struct pf_rule r;
	int i, k, added = 0, removed = 0;

	pf_lock_take();
	pf_env_fill(&env);
	for (i = 0; i < PFWD_MAX; i++) {
		want[i][0] = 0;
		if (pf_rules_get(i, line, sizeof line) == 0 && !pf_rule_parse(line, &r, 0, 0))
			pf_rule_nat_line(&r, &env, want[i], sizeof want[i]);
	}
	/* first the rules that go, then the new ones: a rule that moves to another
	 * slot or target is replaced */
	for (i = 0; i < PFWD_MAX; i++) {
		if (!pf_loaded[i][0])
			continue;
		for (k = 0; k < PFWD_MAX && strcmp(pf_loaded[i], want[k]); k++)
			;
		if (k < PFWD_MAX)
			continue;
		NAT_delrule(pf_loaded[i]);
		pf_loaded[i][0] = 0;
		removed++;
	}
	for (i = 0; i < PFWD_MAX; i++) {
		if (!want[i][0])
			continue;
		for (k = 0; k < PFWD_MAX && strcmp(pf_loaded[k], want[i]); k++)
			;
		if (k < PFWD_MAX)
			continue;
		for (k = 0; k < PFWD_MAX && pf_loaded[k][0]; k++)
			;
		if (k == PFWD_MAX || NAT_setrule(want[i]))
			continue;
		strcpy(pf_loaded[k], want[i]);
		added++;
	}
	cyg_mutex_unlock(&pf_lock);
	if (added || removed)
		diag_printf("pfwd: %d forwarding rule(s) added, %d removed\n", added, removed);
}

void pf_nat_forget(void)
{
	pf_lock_take();
	memset(pf_loaded, 0, sizeof pf_loaded);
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

void pf_reload(void)
{
	int s, val = 1;

	pf_nat_sync();
	/* the filter lines of the targets: as fw_rules_reload() */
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
#endif
