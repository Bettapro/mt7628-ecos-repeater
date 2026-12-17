/* Traffic rules (init/fw_rules.c): user firewall rules for the NAT networks,
 * in the spirit of OpenWrt "Firewall - Traffic Rules".
 *
 * A rule is one line of 12 fields separated by ';' (stored in SYS_FWRULE1..24,
 * sent to POST /fw_apply.html one per line):
 *   on;name;proto;src;src_ip;src_port;dest;dest_ip;dest_port;action;time;days
 *   on        1 or 0
 *   name      1-32 printable ASCII characters, no ';'
 *   proto     any, tcp, udp, tcpudp or icmp
 *   src       net1 ... net7 (a NAT network) or * (every NAT network)
 *   src_ip    empty, a.b.c.d or a.b.c.d/n
 *   src_port  empty, p or p-q (1-65535; tcp, udp and tcpudp only)
 *   dest      any, device (this device's address on the source network),
 *             net1 ... net7 (a NAT network), wan (the network on the Internet
 *             side) or wg (the WireGuard network)
 *   dest_ip   empty, a.b.c.d or a.b.c.d/n (only with dest any)
 *   dest_port as src_port
 *   action    accept, reject (TCP reset, ICMP unreachable for the rest) or drop
 *   time      empty (always) or HH:MM-HH:MM local time, may cross midnight
 *   days      empty (every day) or the days it applies, 1 Monday ... 7 Sunday,
 *             ascending, e.g. 12345
 * Example: 1;Block_Guest_LAN;tcpudp;net2;;;any;10.147.0.0/16;;reject;;
 *
 * The rules are checked in order, first match wins, before the isolation of
 * the routed networks (REACH): a rule can block what REACH allows or allow
 * what REACH blocks. reject/drop towards "device" are refused (use the
 * network's REACH); the device's web page (TCP 80) on a network that may
 * reach the device is never blocked by a rule. Bridged networks are not
 * filtered (their traffic does not pass the IP filter).
 */
#ifndef FW_RULES_H
#define FW_RULES_H

#define FW_RULES_MAX	24
#define FW_NETS		7

struct fw_rule {
	int on;
	char name[33];
	char proto[8];
	int src;			/* 1..7, 0 = every NAT network */
	unsigned long src_ip, src_mask;	/* network order; mask 0 = any */
	int src_lo, src_hi;		/* ports, 0 = any */
	char dest[8];			/* any, device, net, wan, wg */
	int dest_net;			/* 1..7 with dest "net" */
	unsigned long dest_ip, dest_mask;
	int dest_lo, dest_hi;
	char action[8];
	int from, to;			/* minutes, from < 0: always */
	int days;			/* bit 0 Monday ... bit 6 Sunday, 0 = every day */
};

/* What the rules are translated against (filled by the firmware, or by a test). */
struct fw_net {
	int nat;			/* 1: a NAT network whose traffic can be filtered */
	int bridged;			/* 1: bridged into the LAN in a router mode: filtered only as a
					 * source, for what passes the device (to it, the Internet, a
					 * routed network), on its raN (if_ethersubr.c) */
	int lan;			/* 1: the LAN of a router mode (network 1, the bridge itself) */
	char ifn[2][8];			/* interfaces its clients send on (raN, eth1, the LAN interface) */
	int nif;
	unsigned long ip, mask;		/* this device's address on it, network order */
	int reach_device;		/* 1: it may open connections to this device */
};

struct fw_env {
	struct fw_net net[FW_NETS + 1];	/* 1..7 */
	unsigned long wan_ip, wan_mask;	/* the network on the Internet side (0: unknown) */
	unsigned long wg_ip, wg_mask;	/* WireGuard network (0: none) */
};

/* Parses and checks one line. Returns 0, or -1 with a message in err. */
int fw_rule_parse(const char *line, struct fw_rule *r, char *err, int errlen);
/* The canonical line for r (as stored); returns its length. */
int fw_rule_format(const struct fw_rule *r, char *out, int size);
/* 1 if r applies now: on, and inside its time and days (minute of the local
 * day, weekday 1 Monday ... 7 Sunday; time_known 0: rules with a time or days
 * are not applied). */
int fw_rule_active(const struct fw_rule *r, int minute, int weekday, int time_known);
/* IPFilter lines for r, passed to set() in order; returns how many (0: the
 * source is not a NAT network or a destination is unknown). */
int fw_rule_lines(const struct fw_rule *r, const struct fw_env *env, void (*set)(char *));
/* The web page guard for the networks the rules in use block from: called
 * before the first rule. Returns how many lines. */
int fw_rules_guard(const struct fw_rule *rules, int n, const struct fw_env *env, void (*set)(char *));
/* minute of the day and weekday (1 Monday ... 7 Sunday) of a UNIX time with tz minutes */
void fw_local_time(unsigned long unix_time, int tz_minutes, int *minute, int *weekday);

#ifndef FW_RULES_HOST_TEST
/* firmware side */
void fw_rules_load(void (*set)(char *));	/* from net_extra_fw_rules() */
void fw_rules_tick(void);			/* from the sched thread, every 30 s */
void fw_rules_reload(void);			/* rules saved: load them again now */
int fw_rules_get(int i, char *line, int size);	/* stored line i (0..23), 0 if present */
int fw_rules_status(int i, char *text, int size);/* 1 active, 0 not, with the reason */
/* 0: not filterable now, 1: NAT network, 2: bridged network filtered as a source */
int fw_rules_net_kind(int n);
int fw_rules_net_nat(int n);			/* 1 if network n is a NAT network now */
void fw_rules_known(int *wan, int *wg);		/* 1 if the wan / wg destinations are known now */
#endif

#endif
