/* Host test for the console lists of NAT and of the filter (ipfilter/ipnat.c, printnat.c, filcmd.c):
 * printing is slow, and meanwhile sessions and rules may be removed. Every printf below may remove
 * what is being listed; the address sanitizer reports any use of removed memory.
 * tools/test_wifi_ui.py cuts the functions into console_list_parts.h. */
#include <assert.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <arpa/inet.h>
#include <netdb.h>

typedef unsigned int u_32_t;
typedef struct ipnat { struct ipnat *in_next; int in_redir; unsigned in_hits; int in_use, deleted; } ipnat_t;
typedef struct nat {
	unsigned long nat_age;
	int nat_flags;
	u_32_t nat_sumd[2];
	void *nat_aps, *nat_ifp;
	struct in_addr nat_inip, nat_outip, nat_oip;
	u_short nat_oport, nat_inport, nat_outport;
	u_char nat_tcpstate[2], nat_p;
	ipnat_t *nat_ptr;
	struct nat *nat_next;
	struct { int gs_call; } nat_gre;
} nat_t;
typedef struct { unsigned long ns_mapped[2], ns_added, ns_expire, ns_memfail, ns_badnat, ns_inuse, ns_rules;
	unsigned ns_wilds, ns_maxuse; void *ns_table; ipnat_t *ns_list; nat_t *ns_instances; } natstat_t;
typedef struct frentry { struct frentry *fr_next, *fr_grp; unsigned long fr_hits; int id; } frentry_t;
typedef struct { frentry_t *f_fin[2], *f_fout[2]; char f_active; } friostat_t;
#define OPT_STAT 1
#define OPT_LIST 2
#define OPT_SESSION 4
#define OPT_VERBOSE 8
#define OPT_DEBUG 16
#define OPT_HITS 32
#define IPN_TCPUDP 3
#define IPN_REFLECT 0x00400000
#define NAT_MAP 1
#define NAT_REDIRECT 2
#define NAT_BIMAP 3
#define NAT_MAPBLK 4
#define NAT_HASH_FN(a, b, c) 0
#define NAT_TABLE_SZ 127
#define IPL_LOGIPF 0
#define SIOCGETFS 1
#define SIOCGNATS 2

#define SESSIONS 8
int nat_table_max = SESSIONS;
nat_t *nat_instances;
ipnat_t *nat_list;
static nat_t pool[SESSIONS], *free_nat;
static frentry_t *filter[2];
static int locked;
static int splnet(void) { return locked++; }
#define splimp splnet
static void splx(int s) { locked = s; }
static void panic(const char *s) { fprintf(stderr, "panic: %s\n", s); abort(); }
static const char *getifname(void *p) { return "x"; }
static char *getsumd(u_32_t s) { return "0"; }

/* the list as SIOCGNATS returns it */
static int nat_ioctl(void *data, int cmd, int mode)
{
	natstat_t *ns = *(natstat_t **)data;

	ns->ns_list = nat_list;
	ns->ns_instances = nat_instances;
	return 0;
}
static int iplioctl(int unit, int cmd, void *data, int mode, void *p)
{
	friostat_t *f = *(friostat_t **)data;

	assert(locked);
	memset(f, 0, sizeof *f);
	f->f_active = 1;
	f->f_fin[1] = filter[0];
	f->f_fout[1] = filter[1];
	return 0;
}

/* removal of the first session, as nat_delete and nat_free do; the free node is cleared as when new */
static void session_end(void)
{
	nat_t *n = nat_instances;
	ipnat_t *r;

	if (!n) return;
	if ((r = n->nat_ptr) && !--r->in_use && r->deleted) free(r);
	nat_instances = n->nat_next;
	memset(n, 0, sizeof *n);
	n->nat_next = free_nat;
	free_nat = n;
}
static void session_new(ipnat_t *rule, int port)
{
	nat_t *n = free_nat;

	assert(n);
	free_nat = n->nat_next;
	memset(n, 0, sizeof *n);
	n->nat_ptr = rule;
	if (rule) rule->in_use++;
	n->nat_p = 6;
	n->nat_flags = 1;
	n->nat_inport = htons(port);
	n->nat_next = nat_instances;
	nat_instances = n;
}
/* removal of the first rule, as SIOCRMNAT does: the last session that uses it frees it */
static void rule_del(void)
{
	ipnat_t *r = nat_list;

	if (!r) return;
	nat_list = r->in_next;
	r->in_next = NULL;
	r->deleted = 1;
	if (!r->in_use) free(r);
}
static ipnat_t *rule_new(int redir)
{
	ipnat_t *r = calloc(1, sizeof *r);

	r->in_redir = redir;
	r->in_next = nat_list;
	return nat_list = r;
}
static void filter_free(frentry_t *f)
{
	while (f) { frentry_t *n = f->fr_next; filter_free(f->fr_grp); free(f); f = n; }
}
static frentry_t *filter_new(int id, frentry_t *next)
{
	frentry_t *f = calloc(1, sizeof *f);

	f->id = id;
	f->fr_next = next;
	return f;
}

static char out[8192];
static void (*during)(void);	/* what another thread does while a line goes to the serial port */
static int say(const char *fmt, ...)
{
	size_t n = strlen(out);
	va_list ap;

	assert(!locked);	/* never print with the network stack stopped */
	va_start(ap, fmt);
	vsnprintf(out + n, sizeof out - n, fmt, ap);
	va_end(ap);
	if (during) during();
	return 0;
}
#define printf say
#define perror(s) abort()
static void printnat(ipnat_t *r, int opts) { printf("rule %d\n", r->in_redir); }
static void printfr(frentry_t *f) { printf("filter %d\n", f->id); }
#include "console_list_parts.h"
#undef printf

static int count(const char *what)
{
	int n = 0;
	const char *p;

	for (p = out; (p = strstr(p, what)); p++) n++;
	return n;
}
static void reset(void)
{
	int i;

	during = NULL;
	while (nat_instances) session_end();
	while (nat_list) rule_del();
	free_nat = NULL;
	memset(pool, 0, sizeof pool);
	for (i = 0; i < SESSIONS; i++) { pool[i].nat_next = free_nat; free_nat = &pool[i]; }
	out[0] = 0;
}
static void list(int opts)
{
	natstat_t ns, *p = &ns;

	memset(&ns, 0, sizeof ns);
	nat_ioctl(&p, SIOCGNATS, 0);	/* as ipnat_cmd: long before the list is read */
	dostats(p, opts);
}
static void all_end(void) { while (nat_instances) session_end(); }
static void rules_and_sessions_end(void) { all_end(); while (nat_list) rule_del(); }
static void end_after_rules(void)
{
	if (strstr(out, "MAP ")) rules_and_sessions_end();
}
static void filter_reload(void)
{
	filter_free(filter[0]);
	filter[0] = filter_new(9, NULL);
}

int main(void)
{
	char info[SESSIONS * 32];
	int i;

	/* nothing happens meanwhile: everything is listed, with the type of its rule */
	reset();
	rule_new(NAT_REDIRECT);
	rule_new(NAT_MAP);
	session_new(nat_list, 1000);
	session_new(nat_list->in_next, 1001);
	list(OPT_LIST);
	assert(count("rule ") == 2 && count("MAP ") == 1 && count("RDR ") == 1 && strstr(out, "Total 2 active sessions"));

	/* a session without a rule */
	session_new(NULL, 1002);
	out[0] = 0;
	list(OPT_LIST);
	assert(count("??? ") == 1 && strstr(out, "Total 3 active sessions"));

	/* a session of nat_reflect_rule: named by its flag, with or without a rule */
	session_new(NULL, 1003);
	nat_instances->nat_flags |= IPN_REFLECT;
	session_new(nat_list, 1004);
	nat_instances->nat_flags |= IPN_REFLECT;
	out[0] = 0;
	list(OPT_LIST);
	assert(count("REFLECT ") == 2 && count("??? ") == 1 && count("MAP ") == 1 && strstr(out, "Total 5 active sessions"));

	/* the first session ends while the rules are printed: its node leads into the free list */
	during = session_end;
	out[0] = 0;
	list(OPT_LIST);
	assert(!strstr(out, "Total 8") && strstr(out, "Total "));

	/* rules and sessions go away while the first rule is printed */
	reset();
	for (i = 0; i < 4; i++) session_new(rule_new(NAT_MAP), 2000 + i);
	during = rules_and_sessions_end;
	list(OPT_LIST | OPT_HITS);
	assert(strstr(out, "Total 0 active sessions"));

	/* sessions and their rules go away while the sessions are printed */
	reset();
	for (i = 0; i < 4; i++) session_new(rule_new(NAT_MAP), 2000 + i);
	during = end_after_rules;
	list(OPT_LIST);
	assert(count("rule ") == 4 && count("MAP ") == 4 && !nat_instances && !nat_list);

	/* table full: never past the copy */
	reset();
	rule_new(NAT_MAP);
	for (i = 0; i < SESSIONS; i++) session_new(nat_list, 3000 + i);
	nat_table_max = SESSIONS - 2;
	list(OPT_LIST);
	assert(strstr(out, "Total 6 active sessions"));
	nat_table_max = SESSIONS;

	/* the list of the page */
	assert(ipnat_session_list(info, sizeof info) == SESSIONS * (int)sizeof(nat_sessinfo_t));
	assert(((nat_sessinfo_t *)info)[0].sport == 3007 && ((nat_sessinfo_t *)info)[7].sport == 3000);
	assert(ipnat_session_list(NULL, 0) == -(SESSIONS * (int)sizeof(nat_sessinfo_t)));

	/* filter rules, groups after their head; then a reload during each line */
	filter[1] = filter_new(1, NULL);
	filter[0] = filter_new(2, filter_new(4, NULL));
	filter[0]->fr_grp = filter_new(3, NULL);
	reset();
	printlist(1);
	printlist(0);
	assert(!strcmp(out, "[0 hits] filter 1\n[0 hits] filter 2\n[0 hits] filter 3\n[0 hits] filter 4\n"));
	out[0] = 0;
	during = filter_reload;
	printlist(0);
	assert(!strcmp(out, "[0 hits] filter 2\n"));
	reset();
	filter_free(filter[0]);
	filter_free(filter[1]);
	puts("PASS: NAT sessions, NAT rules and filter rules removed while the console lists them");
	return 0;
}
