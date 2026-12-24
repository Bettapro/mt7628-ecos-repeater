/* Host test for init/port_fwd.c: parsing and checking of port forwarding rules,
 * their canonical form, where they apply and the IPFilter lines they become.
 * Built by tools/test_wifi_ui.py with -DPORT_FWD_HOST_TEST. */
#include <arpa/inet.h>
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "port_fwd.c"

static char out[64][160];
static int nout;
static void collect(char *line)
{
	assert(nout < 64);
	snprintf(out[nout++], sizeof out[0], "%s", line);
}

/* number of collected lines equal to line */
static int has(const char *line)
{
	int i, n = 0;
	for (i = 0; i < nout; i++)
		n += !strcmp(out[i], line);
	return n;
}

static void parse_ok(const char *line, struct pf_rule *r)
{
	char err[96] = "";
	int rc = pf_rule_parse(line, r, err, sizeof err);
	if (rc) fprintf(stderr, "unexpected error for \"%s\": %s\n", line, err);
	assert(rc == 0);
}

static void parse_bad(const char *line, const char *expect)
{
	struct pf_rule r;
	char err[96] = "";
	assert(pf_rule_parse(line, &r, err, sizeof err) == -1);
	if (!strstr(err, expect)) fprintf(stderr, "\"%s\": got \"%s\", want \"%s\"\n", line, err, expect);
	assert(strstr(err, expect));
}

static void roundtrip(const char *line, const char *canonical)
{
	struct pf_rule r;
	char back[160];
	parse_ok(line, &r);
	pf_rule_format(&r, back, sizeof back);
	if (strcmp(back, canonical)) fprintf(stderr, "format: got \"%s\", want \"%s\"\n", back, canonical);
	assert(!strcmp(back, canonical));
}

static void add_net(struct pf_env *env, int id, const char *ip, const char *mask, const char *if1, const char *if2)
{
	struct pf_net *x = &env->net[env->nnet++];
	memset(x, 0, sizeof *x);
	x->id = id;
	x->ip = inet_addr(ip);
	x->mask = inet_addr(mask);
	strcpy(x->ifn[x->nif++], if1);
	if (if2)
		strcpy(x->ifn[x->nif++], if2);
	x->present = (1 << x->nif) - 1;
}

/* gateway mode: WAN eth1 at 192.168.1.221, LAN br0 10.0.1.1/24, routed network 2 on ra1 */
static void env_gateway(struct pf_env *env)
{
	memset(env, 0, sizeof *env);
	strcpy(env->in_if, "eth1");
	env->in_ip = inet_addr("192.168.1.221");
	add_net(env, 1, "10.0.1.1", "255.255.255.0", "br0", 0);
	add_net(env, 2, "10.0.2.1", "255.255.255.0", "ra1", 0);
}

static void check(const char *line, const struct pf_env *env, const char *status)
{
	struct pf_rule r;
	int net;
	const char *s;
	parse_ok(line, &r);
	s = pf_rule_check(&r, env, &net);
	if (strcmp(s, status)) fprintf(stderr, "\"%s\": status \"%s\", want \"%s\"\n", line, s, status);
	assert(!strcmp(s, status));
}

/* the choices "from WireGuard" and "from the other NAT networks" */
static void sources(void)
{
	static const char *const from[] = { "", ";wg", ";nets", ";wg,nets" };
	static const char wg_rdr[] = "rdr wg0 10.8.0.30/32 port 8080 -> 10.0.2.50 port 80 tcp\n";
	static const char wg_in[] = "pass in quick on wg0 proto tcp from any to 10.0.2.50/32 port = 80\n";
	struct pf_env env;
	struct pf_rule r;
	char line[160];
	int i, tunnel;

	for (i = 0; i < 4; i++)
		for (tunnel = 0; tunnel < 3; tunnel++) {	/* off, on without an address, on */
			int wg = (i & 1) && tunnel == 2, nets = (i & 2) != 0;

			env_gateway(&env);
			add_net(&env, 3, "10.0.3.1", "255.255.255.0", "ra2", "eth1");
			strcpy(env.in_if, "apcli0");
			if (tunnel) strcpy(env.wg_if, "wg0");
			if (tunnel == 2) env.wg_ip = inet_addr("10.8.0.30");
			snprintf(line, sizeof line, "1;NAS;tcp;8080;10.0.2.50;80%s", from[i]);
			roundtrip(line, line);
			parse_ok(line, &r);
			assert(r.from_wg == (i & 1) && r.from_nets == nets);

			nout = 0;
			assert(pf_rule_nat_lines(&r, &env, collect) == nout && nout == 1 + wg + 6 * nets);
			assert(has("rdr apcli0 192.168.1.221/32 port 8080 -> 10.0.2.50 port 80 tcp\n") == 1);
			assert(has(wg_rdr) == wg);
			assert(has("rdr br0 10.0.1.1/32 port 8080 -> 10.0.2.50 port 80 tcp\n") == nets);
			assert(has("rdr br0 192.168.1.221/32 port 8080 -> 10.0.2.50 port 80 tcp\n") == nets);
			assert(has("rdr ra2 10.0.3.1/32 port 8080 -> 10.0.2.50 port 80 tcp\n") == nets);
			assert(has("rdr eth1 10.0.3.1/32 port 8080 -> 10.0.2.50 port 80 tcp\n") == nets);
			assert(has("rdr eth1 192.168.1.221/32 port 8080 -> 10.0.2.50 port 80 tcp\n") == nets);

			nout = 0;
			assert(pf_rule_fw_lines(&r, &env, collect) == nout && nout == 1 + wg + 3 * nets);
			assert(has("pass out quick on ra1 proto tcp from any to 10.0.2.50/32 port = 80 keep state\n") == 1);
			assert(has(wg_in) == wg);
			assert(has("pass in quick on br0 proto tcp from any to 10.0.2.50/32 port = 80\n") == nets);
			assert(has("pass in quick on ra2 proto tcp from any to 10.0.2.50/32 port = 80\n") == nets);
			assert(has("pass in quick on eth1 proto tcp from any to 10.0.2.50/32 port = 80\n") == nets);
		}
	/* never from the target's own network */
	for (i = 0; i < nout; i++)
		assert(!strstr(out[i], "in quick on ra1"));
	nout = 0;
	pf_rule_nat_lines(&r, &env, collect);
	for (i = 0; i < nout; i++)
		assert(strncmp(out[i], "rdr ra1 ", 8));

	/* an interface that does not exist yet would mean "any interface" */
	env.net[2].present = 1;
	nout = 0;
	assert(pf_rule_nat_lines(&r, &env, collect) == 6 && !has("rdr eth1 10.0.3.1/32 port 8080 -> 10.0.2.50 port 80 tcp\n"));

	/* no Internet address yet: the tunnel and the networks do not wait for it */
	env.in_ip = 0;
	nout = 0;
	assert(pf_rule_nat_lines(&r, &env, collect) == 3 && has(wg_rdr) == 1);
	nout = 0;
	assert(pf_rule_fw_lines(&r, &env, collect) == 4 && has(wg_in) == 1);
	parse_ok("1;NAS;tcp;8080;10.0.2.50;80", &r);
	assert(pf_rule_nat_lines(&r, &env, collect) == 0 && pf_rule_fw_lines(&r, &env, collect) == 0);
	env.in_ip = inet_addr("192.168.1.221");

	/* a range, both protocols */
	parse_ok("1;;tcpudp;6000-6009;10.0.2.50;7000;wg", &r);
	nout = 0;
	pf_rule_nat_lines(&r, &env, collect);
	assert(has("rdr wg0 10.8.0.30/32 port 6000-6009 -> 10.0.2.50 port 7000 tcp/udp\n") == 1);
	nout = 0;
	pf_rule_fw_lines(&r, &env, collect);
	assert(has("pass in quick on wg0 proto tcp/udp from any to 10.0.2.50/32 port 6999 >< 7010\n") == 1);

	/* off, or a target that is not reached: nothing from anywhere */
	parse_ok("0;;tcp;8080;10.0.2.50;80;wg,nets", &r);
	assert(!pf_rule_nat_lines(&r, &env, collect) && !pf_rule_fw_lines(&r, &env, collect));
	env.net[1].via_wg = 1;
	parse_ok("1;;tcp;8080;10.0.2.50;80;wg,nets", &r);
	assert(!pf_rule_nat_lines(&r, &env, collect) && !pf_rule_fw_lines(&r, &env, collect));

	/* format and reserved ports */
	roundtrip("1;NAS;tcp;8080;10.0.2.50;80;", "1;NAS;tcp;8080;10.0.2.50;80");
	parse_bad("1;x;tcp;8080;10.0.2.50;80;lan", "from must be");
	parse_bad("1;x;tcp;8080;10.0.2.50;80;nets,wg", "from must be");
	parse_bad("1;x;tcp;8080;10.0.2.50;80;wg;", "too many fields");
	parse_bad("1;x;udp;53;10.0.2.50;;wg", "DNS");
	parse_bad("1;x;tcp;50-60;10.0.2.50;;nets", "DNS");
	parse_ok("1;x;udp;53;10.0.2.50;", &r);
	parse_bad("1;x;tcp;80;10.0.2.50;;wg", "web page");
	parse_bad("1;x;tcp;23;10.0.2.50;;nets", "Telnet");
	parse_bad("1;x;udp;67;10.0.2.50;;wg,nets", "DHCP");
	/* the longest line fits the buffers of the page */
	assert(sizeof line > strlen("1;abcdefghijklmnopqrstuvwxyz012345;tcpudp;65530-65535;192.168.100.100;65530;wg,nets"));
}

int main(void)
{
	struct pf_rule r, a, b;
	struct pf_env env;
	char line[160];

	/* canonical form: the internal port equal to the external one is dropped */
	roundtrip("1;NAS;tcp;8080;10.0.2.50;80", "1;NAS;tcp;8080;10.0.2.50;80");
	roundtrip("1;;udp;5000-5010;10.0.1.20;", "1;;udp;5000-5010;10.0.1.20;");
	roundtrip("0;Game;tcpudp;3074;10.0.1.30;3074", "0;Game;tcpudp;3074;10.0.1.30;");
	roundtrip("1;Range;tcp;6000-6009;10.0.1.30;7000", "1;Range;tcp;6000-6009;10.0.1.30;7000");

	/* invalid input, with the message the page shows */
	parse_bad("1;x;tcp;8080;10.0.2.50", "6 or 7 fields");
	parse_bad("1;x;tcp;8080;10.0.2.50;80;1", "from must be");
	sources();
	parse_bad("2;x;tcp;8080;10.0.2.50;80", "on must be 1 or 0");
	parse_bad("1;abcdefghijklmnopqrstuvwxyz0123456;tcp;8080;10.0.2.50;", "at most 32");
	parse_bad("1;caf\xc3\xa9;tcp;8080;10.0.2.50;", "printable ASCII");
	parse_bad("1;x;icmp;8080;10.0.2.50;", "tcp, udp or tcpudp");
	parse_bad("1;x;tcp;;10.0.2.50;", "external port");
	parse_bad("1;x;tcp;0;10.0.2.50;", "external port");
	parse_bad("1;x;tcp;65536;10.0.2.50;", "external port");
	parse_bad("1;x;tcp;90-81;10.0.2.50;", "external port");
	parse_bad("1;x;tcp;8080;10.0.2;", "a.b.c.d");
	parse_bad("1;x;tcp;8080;10.0.2.0x1;", "a.b.c.d");
	parse_bad("1;x;tcp;8080;224.0.0.1;", "host address");
	parse_bad("1;x;tcp;8080;127.0.0.1;", "host address");
	parse_bad("1;x;tcp;8080;10.0.2.50;80-81", "internal port");
	parse_bad("1;x;tcp;8080-8090;10.0.2.50;65530", "past 65535");
	/* the device's own services on the side the connections come from */
	parse_bad("1;x;tcp;80;10.0.2.50;8080", "web page");
	parse_bad("1;x;tcpudp;1-1000;10.0.2.50;", "web page");
	parse_bad("1;x;tcp;23;10.0.2.50;", "Telnet");
	parse_bad("1;x;udp;60-70;10.0.2.50;", "DHCP");
	parse_ok("1;x;udp;80;10.0.2.50;", &r);	/* UDP 80 is not the web page */
	parse_ok("1;x;tcp;67;10.0.2.50;", &r);

	/* overlap: same protocol (tcpudp counts for both) and crossing ranges */
	parse_ok("1;a;tcp;8000-8010;10.0.1.2;", &a);
	parse_ok("1;b;udp;8005;10.0.1.3;", &b);
	assert(!pf_rules_overlap(&a, &b));
	parse_ok("1;b;tcpudp;8010-8020;10.0.1.3;", &b);
	assert(pf_rules_overlap(&a, &b) && pf_rules_overlap(&b, &a));
	parse_ok("1;b;tcp;8011;10.0.1.3;", &b);
	assert(!pf_rules_overlap(&a, &b));

	/* where a rule applies */
	env_gateway(&env);
	check("1;;tcp;8080;10.0.2.50;80", &env, "applied");
	check("1;;tcp;8080;10.0.1.50;80", &env, "applied");
	check("0;;tcp;8080;10.0.1.50;80", &env, "off");
	check("1;;tcp;8080;10.0.3.50;80", &env, "address not in a NAT network");
	check("1;;tcp;8080;10.0.2.1;", &env, "address is this device");
	check("1;;tcp;8080;10.0.2.255;", &env, "not a host address");
	check("1;;tcp;8080;10.0.2.0;", &env, "not a host address");
	env.net[1].via_wg = 1;
	check("1;;tcp;8080;10.0.2.50;80", &env, "network uses WireGuard");
	env.net[1].via_wg = 0;
	env.in_ip = 0;
	check("1;;tcp;8080;10.0.2.50;80", &env, "waiting for the address");
	memset(&env, 0, sizeof env);	/* access point: nothing behind NAT */
	check("1;;tcp;8080;10.0.2.50;80", &env, "no NAT network");
	strcpy(env.in_if, "br0");	/* repeater without routed networks */
	env.in_ip = inet_addr("192.168.1.50");
	check("1;;tcp;8080;10.0.2.50;80", &env, "no NAT network");

	/* IPFilter lines: rdr on the WAN at its address, pass out towards the target */
	env_gateway(&env);
	parse_ok("1;NAS;tcp;8080;10.0.2.50;80", &r);
	assert(pf_rule_nat_line(&r, &env, line, sizeof line) > 0);
	assert(!strcmp(line, "rdr eth1 192.168.1.221/32 port 8080 -> 10.0.2.50 port 80 tcp\n"));
	nout = 0;
	assert(pf_rule_fw_lines(&r, &env, collect) == 1);
	assert(!strcmp(out[0], "pass out quick on ra1 proto tcp from any to 10.0.2.50/32 port = 80 keep state\n"));
	/* a range keeps its length; tcpudp is tcp/udp; the LAN interface for network 1 */
	parse_ok("1;;tcpudp;6000-6009;10.0.1.30;7000", &r);
	pf_rule_nat_line(&r, &env, line, sizeof line);
	assert(!strcmp(line, "rdr eth1 192.168.1.221/32 port 6000-6009 -> 10.0.1.30 port 7000 tcp/udp\n"));
	nout = 0;
	pf_rule_fw_lines(&r, &env, collect);
	assert(nout == 1 && !strcmp(out[0], "pass out quick on br0 proto tcp/udp from any to 10.0.1.30/32 port 6999 >< 7010 keep state\n"));
	/* a range ending at 65535: ">< 65536" would not parse */
	parse_ok("1;;tcp;65530-65535;10.0.1.30;", &r);
	nout = 0;
	pf_rule_fw_lines(&r, &env, collect);
	assert(nout == 1 && !strcmp(out[0], "pass out quick on br0 proto tcp from any to 10.0.1.30/32 port >= 65530 keep state\n"));
	/* a range starting at 1: "port 0 >< 11" would not be a range */
	parse_ok("1;;tcp;1-10;10.0.1.30;", &r);
	nout = 0;
	pf_rule_fw_lines(&r, &env, collect);
	assert(nout == 1 && !strcmp(out[0], "pass out quick on br0 proto tcp from any to 10.0.1.30/32 port <= 10 keep state\n"));
	parse_ok("1;;udp;5000;10.0.1.30;", &r);
	pf_rule_nat_line(&r, &env, line, sizeof line);
	assert(!strcmp(line, "rdr eth1 192.168.1.221/32 port 5000 -> 10.0.1.30 port 5000 udp\n"));
	/* a network with the Ethernet port: both interfaces */
	env.net[1].nif = 0;
	strcpy(env.net[1].ifn[env.net[1].nif++], "ra1");
	strcpy(env.net[1].ifn[env.net[1].nif++], "eth1");
	parse_ok("1;;tcp;2222;10.0.2.9;22", &r);
	nout = 0;
	assert(pf_rule_fw_lines(&r, &env, collect) == 2);
	assert(!strcmp(out[1], "pass out quick on eth1 proto tcp from any to 10.0.2.9/32 port = 22 keep state\n"));
	/* repeater with a routed network: from the LAN bridge at the device's address */
	memset(&env, 0, sizeof env);
	strcpy(env.in_if, "br0");
	env.in_ip = inet_addr("192.168.1.50");
	add_net(&env, 2, "10.0.2.1", "255.255.255.0", "ra1", 0);
	parse_ok("1;;tcp;8443;10.0.2.7;443", &r);
	pf_rule_nat_line(&r, &env, line, sizeof line);
	assert(!strcmp(line, "rdr br0 192.168.1.50/32 port 8443 -> 10.0.2.7 port 443 tcp\n"));
	/* nothing for rules that are not applied */
	parse_ok("0;;tcp;8443;10.0.2.7;443", &r);
	nout = 0;
	assert(pf_rule_nat_line(&r, &env, line, sizeof line) == 0 && !line[0]);
	assert(pf_rule_fw_lines(&r, &env, collect) == 0 && nout == 0);
	parse_ok("1;;tcp;8443;10.0.9.7;443", &r);
	assert(pf_rule_nat_line(&r, &env, line, sizeof line) == 0);

	puts("PASS: port forwarding (parsing, checks, overlap, status, rdr and filter lines)");
	return 0;
}
