/* Host test for init/static_rt.c: parsing and checking of static routes and the
 * RT_ENTRY values they are stored as. Built by tools/test_wifi_ui.py with
 * -DSTATIC_RT_HOST_TEST. */
#include <arpa/inet.h>
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "static_rt.c"

static void parse_bad(const char *line, const char *expect)
{
	struct rt_route r;
	char err[96] = "";
	assert(rt_route_parse(line, &r, err, sizeof err) == -1);
	if (!strstr(err, expect)) fprintf(stderr, "\"%s\": got \"%s\", want \"%s\"\n", line, err, expect);
	assert(strstr(err, expect));
}

static void roundtrip(const char *line, const char *page, const char *entry)
{
	struct rt_route r, back;
	char err[96] = "", out[64];
	int rc = rt_route_parse(line, &r, err, sizeof err);
	if (rc) fprintf(stderr, "unexpected error for \"%s\": %s\n", line, err);
	assert(rc == 0);
	rt_route_format(&r, out, sizeof out);
	if (strcmp(out, page)) fprintf(stderr, "format: got \"%s\", want \"%s\"\n", out, page);
	assert(!strcmp(out, page));
	rt_route_entry(&r, out, sizeof out);
	if (strcmp(out, entry)) fprintf(stderr, "entry: got \"%s\", want \"%s\"\n", out, entry);
	assert(!strcmp(out, entry));
	/* and back from the stored value */
	assert(rt_entry_parse(out, &back) == 0);
	assert(back.on == r.on && back.dst == r.dst && back.mask == r.mask && back.gw == r.gw);
}

int main(void)
{
	struct rt_route r;

	roundtrip("1;10.9.0.0/16;192.168.1.2", "1;10.9.0.0/16;192.168.1.2", "10.9.0.0;255.255.0.0;192.168.1.2;;;1");
	roundtrip("0;172.16.5.0/24;10.0.1.254", "0;172.16.5.0/24;10.0.1.254", "172.16.5.0;255.255.255.0;10.0.1.254;;;0");
	roundtrip("1;10.20.30.40/32;192.168.1.2", "1;10.20.30.40/32;192.168.1.2", "10.20.30.40;255.255.255.255;192.168.1.2;;;1");
	/* host bits of the destination are dropped */
	roundtrip("1;10.9.8.7/16;192.168.1.2", "1;10.9.0.0/16;192.168.1.2", "10.9.0.0;255.255.0.0;192.168.1.2;;;1");

	parse_bad("1;10.9.0.0/16", "3 fields");
	parse_bad("1;10.9.0.0/16;192.168.1.2;x", "3 fields");
	parse_bad("yes;10.9.0.0/16;192.168.1.2", "on must be 1 or 0");
	parse_bad("1;10.9.0.0;192.168.1.2", "a.b.c.d/prefix");
	parse_bad("1;10.9.0/16;192.168.1.2", "a.b.c.d/prefix");
	parse_bad("1;10.9.0.0/33;192.168.1.2", "a.b.c.d/prefix");
	parse_bad("1;10.9.0.0/x;192.168.1.2", "a.b.c.d/prefix");
	parse_bad("1;0.0.0.0/0;192.168.1.2", "default route");
	parse_bad("1;224.0.0.0/4;192.168.1.2", "unicast");
	parse_bad("1;127.0.0.0/8;192.168.1.2", "unicast");
	parse_bad("1;10.9.0.0/16;192.168.1", "gateway must be a.b.c.d");
	parse_bad("1;10.9.0.0/16;0.0.0.0", "host address");
	parse_bad("1;10.9.0.0/16;255.255.255.255", "host address");
	parse_bad("1;10.9.0.0/16;10.9.0.1", "inside the destination");

	/* values written by the SDK or the CLI: 3 and 4 fields are on, 6 fields carry the flag */
	assert(rt_entry_parse("10.9.0.0;255.255.0.0;192.168.1.2", &r) == 0 && r.on);
	assert(rt_entry_parse("10.9.0.0;255.255.0.0;192.168.1.2;5", &r) == 0 && r.on);
	assert(rt_entry_parse("10.9.0.0;255.255.0.0;192.168.1.2;;eth1;0", &r) == 0 && !r.on);
	assert(rt_entry_parse("10.9.0.0;255.0.255.0;192.168.1.2;;;1", &r) == -1);	/* mask not contiguous */
	assert(rt_entry_parse("10.9.0.0;255.255.0.0", &r) == -1);
	assert(rt_entry_parse("", &r) == -1);

	puts("PASS: static routes (parsing, checks, page and RT_ENTRY formats)");
	return 0;
}
