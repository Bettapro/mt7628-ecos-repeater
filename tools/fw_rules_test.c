/* Host test for init/fw_rules.c: parsing and checking of traffic rules, their
 * canonical form, time restrictions and the IPFilter lines they become.
 * Built by tools/test_wifi_ui.py with -DFW_RULES_HOST_TEST. */
#include <arpa/inet.h>
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "fw_rules.c"

static char out[32][256];
static int nout;
static void collect(char *line)
{
	assert(nout < 32);
	snprintf(out[nout++], sizeof out[0], "%s", line);
}

static void parse_ok(const char *line, struct fw_rule *r)
{
	char err[96] = "";
	int rc = fw_rule_parse(line, r, err, sizeof err);
	if (rc) fprintf(stderr, "unexpected error for \"%s\": %s\n", line, err);
	assert(rc == 0);
}

static void parse_bad(const char *line, const char *expect)
{
	struct fw_rule r;
	char err[96] = "";
	assert(fw_rule_parse(line, &r, err, sizeof err) == -1);
	if (!strstr(err, expect)) fprintf(stderr, "\"%s\": got \"%s\", want \"%s\"\n", line, err, expect);
	assert(strstr(err, expect));
}

static void roundtrip(const char *line, const char *canonical)
{
	struct fw_rule r;
	char back[256];
	parse_ok(line, &r);
	fw_rule_format(&r, back, sizeof back);
	if (strcmp(back, canonical)) fprintf(stderr, "format: got \"%s\", want \"%s\"\n", back, canonical);
	assert(!strcmp(back, canonical));
}

static int has_line(const char *want)
{
	int i;
	for (i = 0; i < nout; i++)
		if (!strcmp(out[i], want)) return 1;
	return 0;
}

static void env_init(struct fw_env *env)
{
	memset(env, 0, sizeof *env);
	/* network 1: the device's NAT LAN on br0 (router mode) */
	env->net[1].nat = 1;
	strcpy(env->net[1].ifn[0], "br0");
	env->net[1].nif = 1;
	env->net[1].ip = inet_addr("10.0.1.1");
	env->net[1].mask = inet_addr("255.255.255.0");
	env->net[1].reach_device = 1;
	/* network 2: routed guest network on ra1, plus the Ethernet port, no device access */
	env->net[2].nat = 1;
	strcpy(env->net[2].ifn[0], "ra1");
	strcpy(env->net[2].ifn[1], "eth1");
	env->net[2].nif = 2;
	env->net[2].ip = inet_addr("10.0.2.1");
	env->net[2].mask = inet_addr("255.255.255.0");
	env->net[2].reach_device = 0;
	/* network 3: bridged, not filtered */
	env->net[3].nat = 0;
	env->wan_ip = inet_addr("10.50.254.20");
	env->wan_mask = inet_addr("255.255.0.0");
}

int main(void)
{
	struct fw_rule r, rules[4];
	struct fw_env env;
	int minute, weekday;

	/* the example of the screenshot, and canonical forms */
	roundtrip("1;Block_Guest_LAN;tcpudp;net2;;;any;10.50.0.0/16;;reject;;",
	          "1;Block_Guest_LAN;tcpudp;net2;;;any;10.50.0.0/16;;reject;;");
	roundtrip("0;Web;tcp;*;192.168.5.7;;wan;;80-443;accept;22:00-06:30;67",
	          "0;Web;tcp;*;192.168.5.7;;wan;;80-443;accept;22:00-06:30;67");
	/* host bits are dropped from a network, a single port stays single */
	roundtrip("1;x;udp;net1;10.0.1.77/24;53;net2;;53-53;drop;;",
	          "1;x;udp;net1;10.0.1.0/24;53;net2;;53;drop;;");

	/* errors */
	parse_bad("1;x;tcp;net2;;;any;;;reject;", "12 fields");
	parse_bad("1;x;tcp;net2;;;any;;;reject;;;", "too many fields");
	parse_bad("2;x;tcp;net2;;;any;;;reject;;", "on must be");
	parse_bad("1;;tcp;net2;;;any;;;reject;;", "name");
	parse_bad("1;123456789012345678901234567890123;tcp;net2;;;any;;;reject;;", "name");
	parse_bad("1;x;sctp;net2;;;any;;;reject;;", "protocol");
	parse_bad("1;x;tcp;net8;;;any;;;reject;;", "source must be");
	parse_bad("1;x;tcp;lan;;;any;;;reject;;", "source must be");
	parse_bad("1;x;tcp;net2;10.0.0;;any;;;reject;;", "source address");
	parse_bad("1;x;tcp;net2;10.0.0.1/33;;any;;;reject;;", "source address");
	parse_bad("1;x;tcp;net2;;0;any;;;reject;;", "source port");
	parse_bad("1;x;tcp;net2;;;any;;70000;reject;;", "destination port");
	parse_bad("1;x;tcp;net2;;;any;;90-80;reject;;", "destination port");
	parse_bad("1;x;icmp;net2;;;any;;80;reject;;", "ports need");
	parse_bad("1;x;any;net2;;53;any;;;reject;;", "ports need");
	parse_bad("1;x;tcp;net2;;;lan;;;reject;;", "destination must be");
	parse_bad("1;x;tcp;net2;;;wan;10.1.0.0/16;;reject;;", "needs destination any");
	parse_bad("1;x;tcp;net2;;;device;;;drop;;", "reach");
	parse_bad("1;x;tcp;net2;;;any;;;deny;;", "action");
	parse_bad("1;x;tcp;net2;;;any;;;reject;8-18;", "time");
	parse_bad("1;x;tcp;net2;;;any;;;reject;24:00-06:00;", "time");
	parse_bad("1;x;tcp;net2;;;any;;;reject;08:00-08:00;", "time");
	parse_bad("1;x;tcp;net2;;;any;;;reject;;531", "days");
	parse_bad("1;x;tcp;net2;;;any;;;reject;;18", "days");

	/* time restrictions */
	parse_ok("1;w;any;net2;;;any;;;drop;08:00-18:00;12345", &r);
	assert(fw_rule_active(&r, 9 * 60, 1, 1));		/* Monday 09:00 */
	assert(!fw_rule_active(&r, 18 * 60, 1, 1));		/* the end is excluded */
	assert(!fw_rule_active(&r, 9 * 60, 6, 1));		/* Saturday */
	assert(!fw_rule_active(&r, 9 * 60, 1, 0));		/* time unknown */
	parse_ok("1;n;any;net2;;;any;;;drop;22:00-06:00;", &r);
	assert(fw_rule_active(&r, 23 * 60, 3, 1) && fw_rule_active(&r, 5 * 60, 3, 1));
	assert(!fw_rule_active(&r, 12 * 60, 3, 1));
	/* after midnight the day is the one the window started on */
	parse_ok("1;s;any;net2;;;any;;;drop;22:00-07:00;12345", &r);
	assert(fw_rule_active(&r, 23 * 60, 5, 1) && fw_rule_active(&r, 6 * 60, 6, 1));	/* Friday night */
	assert(!fw_rule_active(&r, 23 * 60, 6, 1) && !fw_rule_active(&r, 6 * 60, 1, 1));	/* Sunday night */
	parse_ok("1;u;any;net2;;;any;;;drop;22:00-07:00;7", &r);
	assert(fw_rule_active(&r, 6 * 60, 1, 1) && !fw_rule_active(&r, 6 * 60, 7, 1));	/* Sunday -> Monday */
	parse_ok("0;a;any;net2;;;any;;;drop;;", &r);
	assert(!fw_rule_active(&r, 0, 1, 1));			/* switched off */
	parse_ok("1;a;any;net2;;;any;;;drop;;", &r);
	assert(fw_rule_active(&r, 0, 1, 0));			/* always: also without the time */
	fw_local_time(0, 0, &minute, &weekday);
	assert(minute == 0 && weekday == 4);			/* 1 January 1970, Thursday */
	fw_local_time(1763942400L + 3600, 60, &minute, &weekday);	/* 24/11/2025 01:00 UTC */
	assert(minute == 120 && weekday == 1);			/* Monday 02:00 at UTC+1 */
	/* past 2038-01-19 03:14:07 (the time is unsigned, no clamp); values from Python datetime */
	fw_local_time(2085978496UL, 60, &minute, &weekday);	/* 2036-02-07 06:28:16 UTC, Thursday */
	assert(minute == 448 && weekday == 4);
	fw_local_time(2147483647UL, -180, &minute, &weekday);	/* 2038-01-19 03:14:07 UTC, Tuesday */
	assert(minute == 14 && weekday == 2);
	fw_local_time(2147483648UL, -180, &minute, &weekday);	/* 03:14:08, Tuesday */
	assert(minute == 14 && weekday == 2);
	fw_local_time(2216250000UL, 60, &minute, &weekday);	/* 2040-03-25 01:00 UTC, Sunday */
	assert(minute == 120 && weekday == 7);
	fw_local_time(2224756800UL, -180, &minute, &weekday);	/* 2040-07-01 12:00 UTC, Sunday */
	assert(minute == 540 && weekday == 7);
	fw_local_time(4291747199UL, 60, &minute, &weekday);	/* 2105-12-31 23:59:59 UTC is Thursday; 00:59 Friday at UTC+1 */
	assert(minute == 59 && weekday == 5);
	/* The local time is computed on an unsigned long: with a 32-bit unsigned long the sum of the
	 * time and a positive zone wraps in the last seconds before 2106-02-07 06:28:16 UTC (the same
	 * as the SNTP era limit), so the cases below keep time + zone under 2^32 and are valid
	 * with 32 and 64 bits. */
	fw_local_time(4294960095UL, 120, &minute, &weekday);	/* 2106-02-07 04:28:15 UTC +2 h = 06:28:15, Sunday */
	assert(minute == 388 && weekday == 7);
	fw_local_time(4294967295UL, 0, &minute, &weekday);	/* 2106-02-07 06:28:15 UTC, no zone: no wrap */
	assert(minute == 388 && weekday == 7);
	fw_local_time(4294967295UL, 120, &minute, &weekday);	/* 06:28:15 UTC +2 h */
	if (sizeof(unsigned long) == 4)
		assert(minute == 119 && weekday == 4);		/* wraps modulo 2^32: 1970-01-01 01:59:59, Thursday */
	else
		assert(minute == 508 && weekday == 7);		/* 2106-02-07 08:28:15, Sunday */

	env_init(&env);

	/* reject TCP+UDP from network 2 (two interfaces) to a range beyond the uplink */
	nout = 0;
	parse_ok("1;Block_Guest_LAN;tcpudp;net2;;;any;10.50.0.0/16;;reject;;", &r);
	assert(fw_rule_lines(&r, &env, collect) == 4);
	assert(has_line("block return-rst in quick on ra1 proto tcp from any to 10.50.0.0/16\n"));
	assert(has_line("block return-icmp(port-unr) in quick on ra1 proto udp from any to 10.50.0.0/16\n"));
	assert(has_line("block return-rst in quick on eth1 proto tcp from any to 10.50.0.0/16\n"));
	assert(has_line("block return-icmp(port-unr) in quick on eth1 proto udp from any to 10.50.0.0/16\n"));

	/* accept with ports and addresses; every NAT network (1 and 2, not the bridged 3) */
	nout = 0;
	parse_ok("1;dns;udp;*;;;wan;;53;accept;;", &r);
	assert(fw_rule_lines(&r, &env, collect) == 3);
	assert(has_line("pass in quick on br0 proto udp from any to 10.50.0.0/16 port = 53 keep state\n"));
	assert(has_line("pass in quick on ra1 proto udp from any to 10.50.0.0/16 port = 53 keep state\n"));

	/* port ranges: inside, open-ended; protocol any; drop */
	nout = 0;
	parse_ok("1;r;tcp;net1;10.0.1.5;1000-2000;any;;8000-65535;drop;;", &r);
	assert(fw_rule_lines(&r, &env, collect) == 1);
	assert(has_line("block in quick on br0 proto tcp from 10.0.1.5/32 port 999 >< 2001 to any port >= 8000\n"));
	nout = 0;
	parse_ok("1;all;any;net1;;;net2;;;drop;;", &r);
	assert(fw_rule_lines(&r, &env, collect) == 1);
	assert(has_line("block in quick on br0 from any to 10.0.2.0/24\n"));
	nout = 0;
	parse_ok("1;rej;any;net1;;;net2;;;reject;;", &r);
	assert(fw_rule_lines(&r, &env, collect) == 2);
	assert(has_line("block return-rst in quick on br0 proto tcp from any to 10.0.2.0/24\n"));
	assert(has_line("block return-icmp(port-unr) in quick on br0 from any to 10.0.2.0/24\n"));
	nout = 0;
	parse_ok("1;ping;icmp;net2;;;device;;;accept;;", &r);
	assert(fw_rule_lines(&r, &env, collect) == 2);
	assert(has_line("pass in quick on ra1 proto icmp from any to 10.0.2.1/32 keep state\n"));

	/* unknown or unfilterable: bridged source, bridged destination, wg not configured */
	nout = 0;
	parse_ok("1;b;any;net3;;;any;;;drop;;", &r);
	assert(fw_rule_lines(&r, &env, collect) == 0);
	parse_ok("1;b;any;net1;;;net3;;;drop;;", &r);
	assert(fw_rule_lines(&r, &env, collect) == 0);
	parse_ok("1;b;any;net1;;;wg;;;drop;;", &r);
	assert(fw_rule_lines(&r, &env, collect) == 0);
	assert(nout == 0);

	/* the web page guard: only for networks that may reach the device and have a block rule */
	nout = 0;
	parse_ok("1;a;any;*;;;any;;;drop;;", &rules[0]);
	assert(fw_rules_guard(rules, 1, &env, collect) == 1);
	assert(has_line("pass in quick on br0 proto tcp from any to 10.0.1.1/32 port = 80 keep state\n"));
	nout = 0;
	parse_ok("1;a;any;net1;;;any;;;accept;;", &rules[0]);
	assert(fw_rules_guard(rules, 1, &env, collect) == 0);
	env.net[2].reach_device = 1;
	parse_ok("1;a;any;net2;;;any;;;reject;;", &rules[0]);
	assert(fw_rules_guard(rules, 1, &env, collect) == 2);

	/* network 4 bridged into the LAN (router mode): a source on its ra3, not a destination */
	env_init(&env);
	env.net[1].lan = 1;
	env.net[4].bridged = 1;
	strcpy(env.net[4].ifn[0], "ra3");
	env.net[4].nif = 1;
	env.net[4].ip = env.net[1].ip;
	env.net[4].mask = env.net[1].mask;
	env.net[4].reach_device = 1;
	nout = 0;
	parse_ok("1;iot;any;net4;;;wan;;;drop;;", &r);
	assert(fw_rule_lines(&r, &env, collect) == 1);
	assert(has_line("block in quick on ra3 from any to 10.50.0.0/16\n"));
	nout = 0;
	parse_ok("1;iot;tcp;net4;;;net2;;22;reject;;", &r);	/* to a routed network: passes the device */
	assert(fw_rule_lines(&r, &env, collect) == 1);
	assert(has_line("block return-rst in quick on ra3 proto tcp from any to 10.0.2.0/24 port = 22\n"));
	nout = 0;
	parse_ok("1;iot;any;net4;;;net1;;;drop;;", &r);	/* the LAN: same bridge, never filtered */
	assert(fw_rule_lines(&r, &env, collect) == 0);
	parse_ok("1;all;any;*;;;wan;;;drop;;", &r);		/* every network: also the bridged one */
	assert(fw_rule_lines(&r, &env, collect) == 4);
	assert(has_line("block in quick on ra3 from any to 10.50.0.0/16\n") && has_line("block in quick on br0 from any to 10.50.0.0/16\n"));
	nout = 0;
	parse_ok("1;a;any;net4;;;any;;;drop;;", &rules[0]);	/* web page guard on its raN too */
	assert(fw_rules_guard(rules, 1, &env, collect) == 1);
	assert(has_line("pass in quick on ra3 proto tcp from any to 10.0.1.1/32 port = 80 keep state\n"));

	printf("PASS: traffic rules (parsing, checks, canonical form, time windows and days, IPFilter lines, web page guard, bridged source)\n");
	return 0;
}
