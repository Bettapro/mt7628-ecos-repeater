/* Traffic rules: user firewall rules for the NAT networks (see fw_rules.h for
 * the format). The first part (parsing, checking, translation to IPFilter
 * lines) has no firmware dependencies and is built on the host by
 * tools/fw_rules_test.c with -DFW_RULES_HOST_TEST; the second part reads the
 * rules from the configuration, loads them with the isolation rules of the
 * routed networks (init/net_extra.c) and follows their time restrictions. */
#ifndef FW_RULES_HOST_TEST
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
#include <fw_rules.h>
#include <ipv4_strict.h>

/* ---------------- parsing and checking ---------------- */

static int fw_err(char *err, int errlen, const char *msg)
{
	if (err && errlen > 0)
		snprintf(err, errlen, "%s", msg);
	return -1;
}

/* "a.b.c.d" or "a.b.c.d/n" (empty: any). Network order; the address is reduced
 * to its network. Returns 0 if valid. */
static int fw_parse_addr(const char *s, unsigned long *ip, unsigned long *mask)
{
	char a[16];
	const char *slash = strchr(s, '/');
	size_t l = slash ? (size_t)(slash - s) : strlen(s);
	int bits = 32, dots = 0, digits = 0;
	struct in_addr in;
	size_t i;

	*ip = *mask = 0;
	if (!*s)
		return 0;
	if (l == 0 || l >= sizeof a)
		return -1;
	for (i = 0; i < l; i++) {
		if (s[i] == '.') {
			if (!digits)
				return -1;
			dots++;
			digits = 0;
		} else if (s[i] >= '0' && s[i] <= '9') {
			if (++digits > 3)
				return -1;
		} else
			return -1;
	}
	if (dots != 3 || !digits)
		return -1;
	memcpy(a, s, l);
	a[l] = 0;
	/* no leading zero in an octet: inet_aton would read it as octal ("010.0.0.1" = 8.0.0.1) */
	if (!ipv4_aton_strict(a, &in))
		return -1;
	if (slash) {
		char *end;
		long b = strtol(slash + 1, &end, 10);
		if (!slash[1] || *end || b < 0 || b > 32)
			return -1;
		bits = (int)b;
	}
	*mask = bits ? htonl(0xffffffffUL << (32 - bits)) : 0;
	*ip = in.s_addr & *mask;
	return 0;
}

/* "p" or "p-q" (empty: any), 1-65535 */
static int fw_parse_ports(const char *s, int *lo, int *hi)
{
	char *end;
	long a, b;

	*lo = *hi = 0;
	if (!*s)
		return 0;
	if (*s < '0' || *s > '9')
		return -1;
	a = strtol(s, &end, 10);
	b = a;
	if (*end == '-') {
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

/* "HH:MM" -> minutes, -1 if invalid */
static int fw_hhmm(const char *s)
{
	if (strlen(s) != 5 || s[2] != ':' ||
	    s[0] < '0' || s[0] > '2' || s[1] < '0' || s[1] > '9' ||
	    s[3] < '0' || s[3] > '5' || s[4] < '0' || s[4] > '9')
		return -1;
	if ((s[0] - '0') * 10 + (s[1] - '0') > 23)
		return -1;
	return ((s[0] - '0') * 10 + (s[1] - '0')) * 60 + (s[3] - '0') * 10 + (s[4] - '0');
}

static int fw_net_name(const char *s)
{
	return s[0] == 'n' && s[1] == 'e' && s[2] == 't' && s[3] >= '1' && s[3] <= '0' + FW_NETS && !s[4] ? s[3] - '0' : 0;
}

int fw_rule_parse(const char *line, struct fw_rule *r, char *err, int errlen)
{
	char buf[256], *f[12], *p;
	int n = 0, i;

	if (strlen(line) >= sizeof buf)
		return fw_err(err, errlen, "too long");
	strcpy(buf, line);
	for (p = buf, f[n++] = p; *p; p++)
		if (*p == ';') {
			if (n == 12)
				return fw_err(err, errlen, "too many fields (12 expected)");
			*p = 0;
			f[n++] = p + 1;
		}
	if (n != 12)
		return fw_err(err, errlen, "12 fields expected, separated by ';'");
	memset(r, 0, sizeof *r);

	if (strcmp(f[0], "1") && strcmp(f[0], "0"))
		return fw_err(err, errlen, "on must be 1 or 0");
	r->on = f[0][0] == '1';

	if (!f[1][0] || strlen(f[1]) > 32)
		return fw_err(err, errlen, "name must be 1-32 characters");
	for (i = 0; f[1][i]; i++)
		if ((unsigned char)f[1][i] < 0x20 || (unsigned char)f[1][i] > 0x7e)
			return fw_err(err, errlen, "name: printable ASCII characters only");
	strcpy(r->name, f[1]);

	if (strcmp(f[2], "any") && strcmp(f[2], "tcp") && strcmp(f[2], "udp") &&
	    strcmp(f[2], "tcpudp") && strcmp(f[2], "icmp"))
		return fw_err(err, errlen, "protocol must be any, tcp, udp, tcpudp or icmp");
	strcpy(r->proto, f[2]);

	if (!strcmp(f[3], "*"))
		r->src = 0;
	else if (!(r->src = fw_net_name(f[3])))
		return fw_err(err, errlen, "source must be net1 ... net7 or *");

	if (fw_parse_addr(f[4], &r->src_ip, &r->src_mask))
		return fw_err(err, errlen, "source address must be a.b.c.d or a.b.c.d/n");
	if (fw_parse_ports(f[5], &r->src_lo, &r->src_hi))
		return fw_err(err, errlen, "source port must be p or p-q (1-65535)");

	if (!strcmp(f[6], "any") || !strcmp(f[6], "device") || !strcmp(f[6], "wan") || !strcmp(f[6], "wg"))
		strcpy(r->dest, f[6]);
	else if ((r->dest_net = fw_net_name(f[6])))
		strcpy(r->dest, "net");
	else
		return fw_err(err, errlen, "destination must be any, device, net1 ... net7, wan or wg");

	if (fw_parse_addr(f[7], &r->dest_ip, &r->dest_mask))
		return fw_err(err, errlen, "destination address must be a.b.c.d or a.b.c.d/n");
	if (f[7][0] && strcmp(r->dest, "any"))
		return fw_err(err, errlen, "a destination address needs destination any");
	if (fw_parse_ports(f[8], &r->dest_lo, &r->dest_hi))
		return fw_err(err, errlen, "destination port must be p or p-q (1-65535)");
	if ((r->src_lo || r->dest_lo) && strcmp(r->proto, "tcp") && strcmp(r->proto, "udp") && strcmp(r->proto, "tcpudp"))
		return fw_err(err, errlen, "ports need protocol tcp, udp or tcpudp");

	if (strcmp(f[9], "accept") && strcmp(f[9], "reject") && strcmp(f[9], "drop"))
		return fw_err(err, errlen, "action must be accept, reject or drop");
	strcpy(r->action, f[9]);
	if (strcmp(r->action, "accept") && !strcmp(r->dest, "device"))
		return fw_err(err, errlen, "to block a network from this device use its reach setting (device)");

	r->from = r->to = -1;
	if (f[10][0]) {
		char *dash = strchr(f[10], '-');
		if (!dash)
			return fw_err(err, errlen, "time must be HH:MM-HH:MM");
		*dash = 0;
		r->from = fw_hhmm(f[10]);
		r->to = fw_hhmm(dash + 1);
		if (r->from < 0 || r->to < 0 || r->from == r->to)
			return fw_err(err, errlen, "time must be HH:MM-HH:MM with two different times");
	}

	for (i = 0, p = f[11]; *p; p++) {
		int d = *p - '0';
		if (d < 1 || d > 7 || d <= i)
			return fw_err(err, errlen, "days must be digits 1 (Monday) to 7 (Sunday) in ascending order");
		r->days |= 1 << (d - 1);
		i = d;
	}
	return 0;
}

static void fw_addr_text(char *out, int size, unsigned long ip, unsigned long mask)
{
	struct in_addr in;
	unsigned long m = ntohl(mask);
	int bits = 0;

	if (!ip && !mask) {
		out[0] = 0;
		return;
	}
	while (m & 0x80000000UL) {
		bits++;
		m <<= 1;
	}
	in.s_addr = ip;
	if (bits == 32)
		snprintf(out, size, "%s", inet_ntoa(in));
	else
		snprintf(out, size, "%s/%d", inet_ntoa(in), bits);
}

static void fw_ports_text(char *out, int size, int lo, int hi)
{
	if (!lo)
		out[0] = 0;
	else if (lo == hi)
		snprintf(out, size, "%d", lo);
	else
		snprintf(out, size, "%d-%d", lo, hi);
}

int fw_rule_format(const struct fw_rule *r, char *out, int size)
{
	char src[8], sip[20], sp[12], dest[8], dip[20], dp[12], tm[32], days[8];
	int i, k = 0;

	if (r->src)
		snprintf(src, sizeof src, "net%d", r->src);
	else
		strcpy(src, "*");
	if (!strcmp(r->dest, "net"))
		snprintf(dest, sizeof dest, "net%d", r->dest_net);
	else
		snprintf(dest, sizeof dest, "%s", r->dest);
	fw_addr_text(sip, sizeof sip, r->src_ip, r->src_mask);
	fw_addr_text(dip, sizeof dip, r->dest_ip, r->dest_mask);
	fw_ports_text(sp, sizeof sp, r->src_lo, r->src_hi);
	fw_ports_text(dp, sizeof dp, r->dest_lo, r->dest_hi);
	if (r->from >= 0)
		snprintf(tm, sizeof tm, "%02d:%02d-%02d:%02d", r->from / 60, r->from % 60, r->to / 60, r->to % 60);
	else
		tm[0] = 0;
	for (i = 0; i < 7; i++)
		if (r->days & (1 << i))
			days[k++] = (char)('1' + i);
	days[k] = 0;
	return snprintf(out, size, "%d;%s;%s;%s;%s;%s;%s;%s;%s;%s;%s;%s",
		r->on, r->name, r->proto, src, sip, sp, dest, dip, dp, r->action, tm, days);
}

int fw_rule_active(const struct fw_rule *r, int minute, int weekday, int time_known)
{
	if (!r->on)
		return 0;
	if (r->from < 0 && !r->days)
		return 1;
	if (!time_known)
		return 0;
	/* after midnight the window still belongs to the day it started on */
	if (r->from > r->to && minute < r->to)
		weekday = weekday == 1 ? 7 : weekday - 1;
	if (r->days && !(r->days & (1 << (weekday - 1))))
		return 0;
	if (r->from < 0)
		return 1;
	/* a window may cross midnight (22:00-06:00) */
	return r->from < r->to ? minute >= r->from && minute < r->to
	                       : minute >= r->from || minute < r->to;
}

void fw_local_time(unsigned long unix_time, int tz_minutes, int *minute, int *weekday)
{
	unsigned long t = unix_time + (unsigned long)((long)tz_minutes * 60);	/* modulo 2^32 */
	unsigned long days;

	days = t / 86400;
	*minute = (int)(t % 86400 / 60);
	*weekday = (int)((days + 3) % 7) + 1;	/* 1 January 1970 was a Thursday */
}

/* ---------------- translation to IPFilter lines ---------------- */

static void fw_port_clause(char *out, int size, int lo, int hi)
{
	if (!lo)
		out[0] = 0;
	else if (lo == hi)
		snprintf(out, size, " port = %d", lo);
	else if (hi == 65535)
		snprintf(out, size, " port >= %d", lo);
	else
		snprintf(out, size, " port %d >< %d", lo - 1, hi + 1);	/* >< excludes both ends */
}

static void fw_addr_clause(char *out, int size, unsigned long ip, unsigned long mask)
{
	if (!mask && !ip)
		snprintf(out, size, "any");
	else
		fw_addr_text(out, size, ip, mask);
	if (strchr(out, '/') == NULL && strcmp(out, "any"))
		strncat(out, "/32", size - strlen(out) - 1);
}

/* destination of r seen from source network n; 0 if it cannot be resolved */
static int fw_dest(const struct fw_rule *r, const struct fw_env *env, int n, unsigned long *ip, unsigned long *mask)
{
	if (!strcmp(r->dest, "any")) {
		*ip = r->dest_ip;
		*mask = r->dest_mask;
		return 1;
	}
	if (!strcmp(r->dest, "device")) {
		*ip = env->net[n].ip;
		*mask = 0xffffffffUL;
		return env->net[n].ip != 0;
	}
	if (!strcmp(r->dest, "net")) {
		const struct fw_net *d = &env->net[r->dest_net];
		*ip = d->ip & d->mask;
		*mask = d->mask;
		/* from a bridged network to the LAN or another bridged network: same bridge,
		 * the frames never reach the IP filter */
		if (env->net[n].bridged && (d->lan || d->bridged))
			return 0;
		return d->nat && d->ip;
	}
	if (!strcmp(r->dest, "wan")) {
		*ip = env->wan_ip & env->wan_mask;
		*mask = env->wan_mask;
		return env->wan_ip != 0;
	}
	*ip = env->wg_ip & env->wg_mask;	/* wg */
	*mask = env->wg_mask;
	return env->wg_ip != 0;
}

int fw_rule_lines(const struct fw_rule *r, const struct fw_env *env, void (*set)(char *))
{
	char line[256], from[24], to[24], sp[24], dp[24];
	int n, k, count = 0;

	fw_port_clause(sp, sizeof sp, r->src_lo, r->src_hi);
	fw_port_clause(dp, sizeof dp, r->dest_lo, r->dest_hi);
	fw_addr_clause(from, sizeof from, r->src_ip, r->src_mask);
	for (n = 1; n <= FW_NETS; n++) {
		const struct fw_net *net = &env->net[n];
		unsigned long dip, dmask;
		if ((r->src && r->src != n) || !(net->nat || net->bridged) || !net->nif)
			continue;
		if (!fw_dest(r, env, n, &dip, &dmask))
			continue;
		fw_addr_clause(to, sizeof to, dip, dmask);
		for (k = 0; k < net->nif; k++) {
			const char *ifn = net->ifn[k];
			if (!strcmp(r->action, "accept") || !strcmp(r->action, "drop")) {
				const char *proto = !strcmp(r->proto, "tcpudp") ? "tcp/udp" : r->proto;
				snprintf(line, sizeof line, "%s in quick on %s%s%s from %s%s to %s%s%s\n",
					!strcmp(r->action, "accept") ? "pass" : "block", ifn,
					strcmp(proto, "any") ? " proto " : "", strcmp(proto, "any") ? proto : "",
					from, sp, to, dp, !strcmp(r->action, "accept") ? " keep state" : "");
				set(line);
				count++;
				continue;
			}
			/* reject: TCP gets a reset, the rest an ICMP port unreachable */
			if (!strcmp(r->proto, "tcp") || !strcmp(r->proto, "tcpudp") || !strcmp(r->proto, "any")) {
				snprintf(line, sizeof line, "block return-rst in quick on %s proto tcp from %s%s to %s%s\n",
					ifn, from, sp, to, dp);
				set(line);
				count++;
			}
			if (strcmp(r->proto, "tcp")) {
				const char *proto = !strcmp(r->proto, "tcpudp") ? "udp" : r->proto;
				snprintf(line, sizeof line, "block return-icmp(port-unr) in quick on %s%s%s from %s%s to %s%s\n",
					ifn, strcmp(proto, "any") ? " proto " : "", strcmp(proto, "any") ? proto : "",
					from, sp, to, dp);
				set(line);
				count++;
			}
		}
	}
	return count;
}

int fw_rules_guard(const struct fw_rule *rules, int n, const struct fw_env *env, void (*set)(char *))
{
	char line[160], to[24];
	int i, net, k, count = 0;

	for (net = 1; net <= FW_NETS; net++) {
		const struct fw_net *x = &env->net[net];
		int blocked = 0;
		if (!(x->nat || x->bridged) || !x->nif || !x->ip || !x->reach_device)
			continue;
		for (i = 0; i < n; i++)
			if (strcmp(rules[i].action, "accept") && (!rules[i].src || rules[i].src == net))
				blocked = 1;
		if (!blocked)
			continue;
		fw_addr_clause(to, sizeof to, x->ip, 0xffffffffUL);
		for (k = 0; k < x->nif; k++) {
			snprintf(line, sizeof line, "pass in quick on %s proto tcp from any to %s port = 80 keep state\n", x->ifn[k], to);
			set(line);
			count++;
		}
	}
	return count;
}

/* ---------------- firmware side ---------------- */

#ifndef FW_RULES_HOST_TEST
extern int sched_tz(void);
extern unsigned long wg_ecos_unix_time(int sync);
extern int net_extra_routed(int n, unsigned long *ip, unsigned long *mask);
extern int net_extra_eth_net(void);
extern int net_extra_reaches(int n, const char *item);
extern int net_extra_wg_net(unsigned long *ip, unsigned long *mask);
extern struct ifnet *ifunit(const char *name);
extern void FW_flush(void);
extern void FW_init(void);
extern void flush_fcache(void);

#define FW_RULE_ID(i)	CFG_ID_(CFG_ID_SYS, (145 + (i)), CFG_TYPE_STR, 0)	/* SYS_FWRULE1 ... 24 */

static const char *fw_status[FW_RULES_MAX];
static unsigned long fw_active_mask;	/* rules active at the last load */
static int fw_loaded;			/* rules loaded at least once */
static cyg_mutex_t fw_lock;
static volatile int fw_lock_ready;

/* Every FW_flush/FW_init (this file, mon_task.c, net_extra.c) runs under this lock:
 * FW_init generates the traffic rules from shared state (fw_rules_gen). Not taken
 * inside FW_init itself (eCos mutexes are not recursive). */
void fw_reload_lock(void)
{
	if (!fw_lock_ready) {
		cyg_scheduler_lock();		/* single CPU: makes the first init atomic */
		if (!fw_lock_ready) {
			cyg_mutex_init(&fw_lock);
			fw_lock_ready = 1;
		}
		cyg_scheduler_unlock();
	}
	cyg_mutex_lock(&fw_lock);
}

void fw_reload_unlock(void)
{
	cyg_mutex_unlock(&fw_lock);
}

int fw_rules_get(int i, char *line, int size)
{
	if (i < 0 || i >= FW_RULES_MAX)
		return -1;
	line[0] = 0;
	CFG_get_strn(FW_RULE_ID(i), line, size);
	return line[0] ? 0 : -1;
}

static int fw_opmode(void)
{
	char v[8];
	v[0] = 0;
	CFG_get_strn(CFG_SYS_OPMODE, v, sizeof v);
	return atoi(v);
}

int fw_rules_net_kind(int n)
{
	char v[8];
	int count, op = fw_opmode();

	v[0] = 0;
	CFG_get_strn(CFG_WLN_BssidNum, v, sizeof v);
	count = atoi(v);
	if (n < 1 || n > FW_NETS || n > (count ? count : 1))
		return 0;
	if (net_extra_routed(n, 0, 0))
		return 1;
	if (op != 1 && op != 2)
		return 0;	/* access point and repeater: everything is bridged, no IP filter */
	/* gateway and router modes: network 1 is the device's own NAT network, the
	 * others are bridged into it and filtered on their raN (if_ethersubr.c) */
	return n == 1 ? 1 : 2;
}

int fw_rules_net_nat(int n)
{
	return fw_rules_net_kind(n) == 1;
}

static void fw_env_fill(struct fw_env *env)
{
	int n, op = fw_opmode(), eth = net_extra_eth_net();
	char v[CFG_STR_MAX_SZ + 1];

	memset(env, 0, sizeof *env);
	for (n = 1; n <= FW_NETS; n++) {
		struct fw_net *x = &env->net[n];
		unsigned long ip, mask;
		int kind = fw_rules_net_kind(n);
		if (!kind)
			continue;
		if (kind == 2) {
			/* bridged into the LAN: its clients' frames come in on raN, the device
			 * is the LAN address */
			x->bridged = 1;
			snprintf(x->ifn[x->nif++], sizeof x->ifn[0], "ra%d", n - 1);
			x->ip = SYS_lan_ip;
			x->mask = SYS_lan_mask;
			x->reach_device = 1;
			continue;
		}
		x->nat = 1;
		if (net_extra_routed(n, &ip, &mask)) {
			snprintf(x->ifn[x->nif++], sizeof x->ifn[0], "ra%d", n - 1);
			if (eth == n)
				snprintf(x->ifn[x->nif++], sizeof x->ifn[0], "%s", "eth1");
			x->ip = ip;
			x->mask = mask;
			x->reach_device = net_extra_reaches(n, "device");
		} else {
			snprintf(x->ifn[x->nif++], sizeof x->ifn[0], "%s", SYS_lan_if);
			x->ip = SYS_lan_ip;
			x->mask = SYS_lan_mask;
			x->reach_device = 1;
			x->lan = 1;
		}
	}
	if (op == 1 || op == 2) {
		env->wan_ip = primary_wan_ip_set[0].ip;
		env->wan_mask = primary_wan_ip_set[0].netmask;
	} else {
		env->wan_ip = SYS_lan_ip;
		env->wan_mask = SYS_lan_mask;
	}
	v[0] = 0;
	CFG_get_str(CFG_SYS_WG_EN, v);
	if (!strcmp(v, "1"))
		net_extra_wg_net(&env->wg_ip, &env->wg_mask);
}

/* which rules apply now (bit i: rule i); rules: the parsed rules (may be 0: only the
 * mask is wanted); status: why each one does not (may be 0) */
static unsigned long fw_active_now(struct fw_rule *rules, const char **status)
{
	char line[CFG_STR_MAX_SZ + 1];
	struct fw_rule one;
	unsigned long t = wg_ecos_unix_time(0);
	int i, minute = 0, weekday = 1;
	unsigned long mask = 0;

	if (t)
		fw_local_time(t, sched_tz(), &minute, &weekday);
	for (i = 0; i < FW_RULES_MAX; i++) {
		const char *st = "off";
		struct fw_rule *r = rules ? &rules[i] : &one;
		if (fw_rules_get(i, line, sizeof line) == 0) {
			if (fw_rule_parse(line, r, 0, 0))
				st = "invalid";
			else if (!r->on)
				st = "off";
			else if (fw_rule_active(r, minute, weekday, t != 0)) {
				mask |= 1UL << i;
				st = "applied";
			} else
				st = t ? "outside schedule" : "time unknown";
		}
		if (status)
			status[i] = st;
	}
	return mask;
}

/* checksum of the filter lines of the last load: a reload that would give the same
 * lines (a save that changes only names or rules that are off) leaves the filter and
 * the NAT fast path alone */
static unsigned long fw_sum, fw_sum_loaded;
static void (*fw_out)(char *);

static void fw_emit(char *line)
{
	const unsigned char *p = (const unsigned char *)line;
	while (*p)
		fw_sum = fw_sum * 31 + *p++;
	if (fw_out)
		fw_out(line);
}

/* set 0: only computes fw_sum and the statuses */
static void fw_rules_gen(void (*set)(char *))
{
	static struct fw_rule rules[FW_RULES_MAX];
	static struct fw_env env;
	unsigned char idx[FW_RULES_MAX];
	int i, n = 0, lines = 0;
	unsigned long mask = fw_active_now(rules, fw_status);

	fw_env_fill(&env);
	/* the active rules, compacted in order at the start of the array */
	for (i = 0; i < FW_RULES_MAX; i++)
		if (mask & (1UL << i)) {
			if (n != i)
				rules[n] = rules[i];
			idx[n++] = (unsigned char)i;
		}
	fw_out = set;
	fw_sum = 0;
	if (n)
		lines += fw_rules_guard(rules, n, &env, fw_emit);
	for (i = 0; i < n; i++) {
		int k = fw_rule_lines(&rules[i], &env, fw_emit), s = rules[i].src;
		if (k)
			fw_status[idx[i]] = "applied";
		else if (s && env.net[s].bridged && !strcmp(rules[i].dest, "net") &&
			 (env.net[rules[i].dest_net].lan || env.net[rules[i].dest_net].bridged))
			fw_status[idx[i]] = "same bridge";	/* never passes the IP filter */
		else if (s ? env.net[s].nat || env.net[s].bridged : 1)
			fw_status[idx[i]] = "destination unknown";	/* e.g. wan before the uplink has an address */
		else
			fw_status[idx[i]] = "source not NAT";
		lines += k;
	}
	fw_out = 0;
	if (set) {
		/* bridged networks with an active rule: if_ethersubr.c sends their frames for
		 * the device through the IP filter on their raN (the others pay nothing) */
		extern struct ifnet *fw_bridged_if[FW_NETS + 1];
		int b;
		for (b = 1; b <= FW_NETS; b++) {
			struct ifnet *ifp = 0;
			if (env.net[b].bridged)
				for (i = 0; i < n; i++)
					if (!rules[i].src || rules[i].src == b) {
						char name[8];
						snprintf(name, sizeof name, "ra%d", b - 1);
						ifp = ifunit(name);
						break;
					}
			fw_bridged_if[b] = ifp;
		}
	}
	fw_active_mask = mask;
	if (set && n)
		diag_printf("fw: %d traffic rule(s) active, %d filter line(s)\n", n, lines);
}

void fw_rules_load(void (*set)(char *))
{
	fw_rules_gen(set);
	fw_sum_loaded = fw_sum;
	fw_loaded = 1;
}

void fw_rules_reload(void)
{
	int s, val = 1;
	fw_reload_lock();
	if (fw_loaded) {
		fw_rules_gen(0);
		if (fw_sum == fw_sum_loaded) {
			fw_reload_unlock();
			return;
		}
	}
	/* With the SDK firewall off (default) FW_init only loads the isolation and
	 * traffic rules (no blocking calls): the network thread is held off meanwhile,
	 * so no packet passes while the rule list is empty. With the SDK firewall on
	 * its init does more and is left as it was. Then connections already in the
	 * NAT fast path skip the filter: back through it. */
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

void fw_rules_tick(void)
{
	unsigned long mask;

	if (!fw_loaded)
		return;
	mask = fw_active_now(0, 0);
	if (mask != fw_active_mask) {
		diag_printf("fw: traffic rules changed by their schedule, reloading\n");
		fw_rules_reload();
	}
}

void fw_rules_known(int *wan, int *wg)
{
	static struct fw_env env;
	fw_env_fill(&env);
	*wan = env.wan_ip != 0;
	*wg = env.wg_ip != 0;
}

int fw_rules_status(int i, char *text, int size)
{
	const char *s = i >= 0 && i < FW_RULES_MAX && fw_status[i] ? fw_status[i] : "off";
	snprintf(text, size, "%s", s);
	return !strcmp(s, "applied");
}
#endif
