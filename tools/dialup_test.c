/* PPPoE dial-on-demand trigger in fr_check (ipfilter/fil.c): settings read only when they can matter */
#include <arpa/inet.h>
#include <assert.h>
#include <stdio.h>

typedef struct { unsigned short th_sport, th_dport; } tcphdr_t;
typedef struct { int fin_p; void *fin_dp; } fr_info_t;
#define CFG_POE_AUTO 1
#define CFG_WAN_IP_MODE 2
#define CFG_PTP_WANIF 3
#define PPPOEMODE 3
#define PPTPMODE 4
#define DUALWAN_PPPOEMODE 7

/* with no dial-up module built nothing reads need_dialup_flag: no settings lookup at all */
#if defined(CONFIG_PPPOE) || defined(CONFIG_PPTP) || defined(CONFIG_L2TP)
#define DIALLING 1
#else
#define DIALLING 0
#endif

static int need_dialup_flag;
static int cfg_auto, cfg_wan, cfg_wanif, reads;

static int CFG_get(int id, void *v)
{
	reads++;
	*(int *)v = id == CFG_POE_AUTO ? cfg_auto : id == CFG_WAN_IP_MODE ? cfg_wan : cfg_wanif;
	return 0;
}

static void check(fr_info_t *fin)
{
	tcphdr_t *tcp;
	(void)fin; (void)tcp;
/* IMPLEMENTATION */
}

int main(void)
{
	tcphdr_t h = { 1000, 0 };
	fr_info_t fin = { 0, &h };
	int wan, autom, wanif, port, proto, flag;
	int protos[] = { IPPROTO_UDP, IPPROTO_TCP, 1 };

	/* every mode gives the same outcome as the rule below */
	for (wan = 0; wan <= 8; wan++)
	for (autom = 0; autom <= 2; autom++)
	for (wanif = 0; wanif <= 2; wanif++)
	for (port = 52; port <= 53; port++)
	for (proto = 0; proto < 3; proto++)
	for (flag = 0; flag <= 2; flag++) {
		int pppoe = wan == PPPOEMODE || wan == DUALWAN_PPPOEMODE;
		int trigger = DIALLING && !flag && protos[proto] == IPPROTO_UDP && port == 53;
#ifdef CONFIG_PPTP_PPPOE
		pppoe |= wan == PPTPMODE && wanif == 2;
#endif
		cfg_wan = wan; cfg_auto = autom; cfg_wanif = wanif;
		h.th_dport = htons(port); fin.fin_p = protos[proto];
		need_dialup_flag = flag; reads = 0;
		check(&fin);
		assert(need_dialup_flag == (trigger && autom == 1 && pppoe ? 1 : flag));
		/* no lookup for a packet that cannot start the dialling */
		if (!trigger)
			assert(reads == 0);
	}
	/* the port is in network byte order: 13568 has the bytes of 53 swapped and is not DNS */
	cfg_wan = PPPOEMODE; cfg_auto = 1;
	h.th_dport = htons(13568); fin.fin_p = IPPROTO_UDP;
	need_dialup_flag = 0; reads = 0;
	check(&fin);
	assert(!need_dialup_flag && !reads);
	/* a DNS query of a client */
	h.th_dport = htons(53); need_dialup_flag = 0; reads = 0;
	check(&fin);
	assert(DIALLING ? need_dialup_flag == 1 && reads : !need_dialup_flag && !reads);
	puts("PASS dial-on-demand settings read only when needed, same outcome");
	return 0;
}
