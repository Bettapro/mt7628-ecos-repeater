/* Port forwarding (init/port_fwd.c): connections that arrive at this device's
 * address on the Internet side are redirected (IPFilter rdr) to a host in one
 * of its NAT networks.
 *
 * A rule is one line of 6 or 7 fields separated by ';' (stored in SYS_PFWD1..16,
 * sent to POST /port_fwd_apply.html one per line):
 *   on;name;proto;ext_port;ip;int_port[;from]
 *   on        1 or 0
 *   name      empty or up to 32 printable ASCII characters, no ';'
 *   proto     tcp, udp or tcpudp
 *   ext_port  p or p-q (1-65535): the port(s) on this device's address
 *   ip        a.b.c.d: the host in a NAT network that gets the connections
 *   int_port  empty (the same port(s)) or p: the host's port (the first one
 *             for a range, which keeps its length)
 *   from      missing or empty: only the connections described below;
 *             wg, nets or wg,nets: also those of the WireGuard tunnel and of the
 *             other NAT networks
 * Examples: 1;NAS;tcp;8080;10.0.2.50;80   1;NAS;tcp;8080;10.0.2.50;80;wg,nets
 *
 * Where the connections come from:
 *   gateway and router modes: the WAN interface (cable or Wi-Fi uplink) at the
 *     WAN address; the target is in network 1 (the LAN) or in a routed network
 *   repeater and access point modes with routed networks: the LAN bridge at the
 *     device's address on the main router's network; the target is in a routed
 *     network
 *   from wg: wg0, at this device's WireGuard address
 *   from nets: the interfaces of every NAT network but the target's, at this
 *     device's address on that network and at the Internet-side address. Not the
 *     target's own network: the target would answer its neighbour directly, from
 *     an address the neighbour did not connect to.
 * The session is bound to the interface the connection arrived on, and the
 * replies leave by the same one, where their source is translated back.
 * These networks get a "pass in" rule for the target's port only, before their
 * isolation rules (the filter sees the address already translated).
 * The target's network accepts the forwarded connections and their replies
 * whatever its isolation and the traffic rules say (a "pass out ... keep state"
 * rule on its interfaces: the replies pass through the light state table).
 * A network that sends its Internet traffic through WireGuard is refused as a
 * target (its replies would leave through the tunnel).
 */
#ifndef PORT_FWD_H
#define PORT_FWD_H

#define PFWD_MAX		16
#define PFWD_NETS		8

struct pf_rule {
	int on;
	char name[33];
	char proto[8];			/* tcp, udp, tcpudp */
	int ext_lo, ext_hi;		/* external ports */
	unsigned long ip;		/* target, network order */
	int int_lo;			/* target's first port, 0 = ext_lo */
	int from_wg, from_nets;		/* also from the tunnel, from the other NAT networks */
};

/* a NAT network a target can be in */
struct pf_net {
	int id;				/* 1..7 */
	unsigned long ip, mask;		/* this device's address on it, network order */
	char ifn[2][8];			/* its interfaces (LAN interface, raN, eth1) */
	int nif;
	int present;			/* bit k: interface ifn[k] exists. IPFilter takes the name of a
					 * missing one as "any interface" */
	int via_wg;			/* 1: its Internet traffic goes through WireGuard */
};

/* What the rules are translated against (filled by the firmware, or by a test). */
struct pf_env {
	char in_if[16];			/* interface the connections arrive on, "" = none (no NAT) */
	unsigned long in_ip;		/* this device's address there, 0 = not known yet */
	char wg_if[8];			/* the tunnel's interface, "" = off or not there yet */
	unsigned long wg_ip;		/* this device's address in the tunnel, 0 = none */
	int nnet;
	struct pf_net net[PFWD_NETS];
};

/* Parses and checks one line. Returns 0, or -1 with a message in err. */
int pf_rule_parse(const char *line, struct pf_rule *r, char *err, int errlen);
/* The canonical line for r (as stored); returns its length. */
int pf_rule_format(const struct pf_rule *r, char *out, int size);
/* 1 if the two rules take the same external port of the same protocol. */
int pf_rules_overlap(const struct pf_rule *a, const struct pf_rule *b);
/* "applied", or why r is not applied in env; *net = index in env->net of the
 * target's network (-1 if none). */
const char *pf_rule_check(const struct pf_rule *r, const struct pf_env *env, int *net);
/* The IPFilter rdr line for the Internet side of an applied rule; returns its
 * length, 0 if not applied. */
int pf_rule_nat_line(const struct pf_rule *r, const struct pf_env *env, char *out, int size);
/* All the rdr lines of a rule (that one, the tunnel, the other networks), passed to
 * set(); returns how many. */
int pf_rule_nat_lines(const struct pf_rule *r, const struct pf_env *env, void (*set)(char *));
/* The filter lines that let the forwarded connections out of the networks they come
 * from and into the target's one (and their replies back), passed to set(); returns
 * how many. */
int pf_rule_fw_lines(const struct pf_rule *r, const struct pf_env *env, void (*set)(char *));

#ifndef PORT_FWD_HOST_TEST
/* firmware side */
int pf_rules_get(int i, char *line, int size);	/* stored line i (0..15), 0 if present */
int pf_rules_status(int i, char *text, int size);/* 1 applied, 0 not, with the reason */
void pf_nat_sync(void);				/* rdr rules as the settings say (NAT_cmd2rule, ...) */
void pf_nat_resync(void);			/* an interface came up or the rules were flushed:
						 * as pf_nat_sync, nothing before its first call */
void pf_nat_forget(void);			/* the NAT rules were flushed (NAT_flush) */
void pf_fw_wg_up(void);			/* wg0 is ready: reload the filter lines naming it */
void pf_fw_load(void (*set)(char *));		/* from net_extra_fw_rules() */
void pf_reload(void);				/* rules saved: apply them now */
/* for the page: 1 if forwarding is possible in this mode; the address the
 * connections arrive at (0: not known yet) and the NAT networks (bit n: network n) */
int pf_info(unsigned long *in_ip, int *nets);
unsigned long pf_wg_address(void);		/* where the tunnel's connections arrive, 0: no tunnel */
#endif

#endif
