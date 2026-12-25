/* Host test for the MAC repeater entries that do not connect to the main router (ap/ap_repeater.c,
 * RTMPRepeaterRetryCheck): they are tried again after 2, 5, 10, then every 30 s, without touching the
 * other entries or the uplink. A client the main router refuses, silently or with a de-authentication,
 * is asked again at most every 30 s. tools/test_wifi_ui.py cuts the driver functions and pastes them at
 * IMPLEMENTATION, and the part of ApCliLinkUp that marks an entry connected at LINK_UP. The
 * authentication (6 requests, 300 ms each) runs through the driver's own control actions; the main
 * router and the address filter of the radio are simulated here. */
#include <stdio.h>
#include <string.h>

#define VOID void
#define TRUE 1
#define FALSE 0
#define IN
#define OUT
#define MAC_REPEATER_SUPPORT
#define APCLI_SUPPORT
typedef int INT, NDIS_SPIN_LOCK, RALINK_TIMER_STRUCT, NDIS_STATUS;
typedef long LONG;
typedef unsigned long ULONG, *PULONG;
typedef unsigned short USHORT;
typedef unsigned char UCHAR, BOOLEAN, *PUCHAR;
#include "os/lvwr_rept_retry.h"

#define OS_HZ 100
#define MAC_ADDR_LEN 6
#define MAX_LEN_OF_SSID 32
#define MAX_APCLI_NUM 1
#define MAX_EXT_MAC_ADDR_SIZE 24
#define MAX_LEN_OF_MAC_TABLE 60
#define VALID_WCID(w) ((w) > 0 && (w) < MAX_LEN_OF_MAC_TABLE)
#define AUTH_TIMEOUT 300
#define MLME_SUCCESS 0
#define WPA_802_1X_PORT_NOT_SECURED 1
#define WPA_802_1X_PORT_SECURED 2
#define APCLI_CTRL_DISCONNECTED 0
#define APCLI_CTRL_AUTH 2
#define APCLI_CTRL_CONNECTED 6
#define APCLI_AUTH_REQ_IDLE 0
#define APCLI_AUTH_WAIT_SEQ2 1
#define APCLI_ASSOC_IDLE 0
enum { APCLI_CTRL_STATE_MACHINE, APCLI_AUTH_STATE_MACHINE };
enum { APCLI_CTRL_MT2_AUTH_REQ, APCLI_CTRL_AUTH_REQ_TIMEOUT, APCLI_MT2_MLME_AUTH_REQ, APCLI_CTRL_PEER_DISCONNECT_REQ };
enum { Ndis802_11AuthModeOpen, Ndis802_11AuthModeShared, Ndis802_11AuthModeAutoSwitch, Ndis802_11AuthModeWPA2PSK };
#define MAC_ADDR_EQUAL(a, b) (memcmp((a), (b), 6) == 0)
#define COPY_MAC_ADDR(d, s) memcpy((d), (s), 6)
#define RTMPEqualMemory(a, b, n) (memcmp((a), (b), (n)) == 0)
#define NdisZeroMemory(p, n) memset((p), 0, (n))
#define NdisCopyMemory(d, s, n) memcpy((d), (s), (n))
#define MAC_ADDR_HASH_INDEX(a) ((a)[5] & 3)
#define PRINT_MAC(a) (a)[0], (a)[1], (a)[2], (a)[3], (a)[4], (a)[5]
#define ASSERT(x) ((void)0)
#define DBG_LVL_ERROR 1
#define DBG_LVL_TRACE 3
#define DBG_CAT_ALL 0
#define DBG_SUBCAT_ALL 0
#define LEA_PRINT(...) ((void)0)
#define MTWF_LOG(c, s, level, args) do { if ((level) <= DBG_LVL_ERROR) log_line args; } while (0)

typedef struct _REPEATER_CLIENT_ENTRY {
	BOOLEAN CliEnable, CliValid, bEthCli;
	UCHAR MacTabWCID, CliConnectState, CliRetry;
	BOOLEAN CliWanted, CliFailLogged;
	ULONG CtrlCurrState, AuthCurrState, AssocCurrState;
	RALINK_TIMER_STRUCT ApCliAssocTimer, ApCliAuthTimer;	/* auth: deadline in ms, 0 = stopped */
	USHORT AuthReqCnt, AssocReqCnt;
	ULONG CliTriggerTime;
	UCHAR OriginalAddress[6], CurrentAddress[6];
	struct _REPEATER_CLIENT_ENTRY *pNext;
} REPEATER_CLIENT_ENTRY, *PREPEATER_CLIENT_ENTRY;
typedef struct _REPEATER_CLIENT_ENTRY_MAP {
	PREPEATER_CLIENT_ENTRY pReptCliEntry;
	struct _REPEATER_CLIENT_ENTRY_MAP *pNext;
} REPEATER_CLIENT_ENTRY_MAP, *PREPEATER_CLIENT_ENTRY_MAP;
struct wifi_dev { UCHAR if_addr[6]; int AuthMode; };
typedef struct {
	BOOLEAN Enable, Valid;
	UCHAR MacTabWCID, Ssid[33];
	ULONG CtrlCurrState;
	USHORT AuthReqCnt;
	struct wifi_dev wdev;
	struct { UCHAR Bssid[6], Ssid[33], SsidLen; USHORT Alg; int Rssi; } MlmeAux;
	REPEATER_CLIENT_ENTRY RepeaterCli[MAX_EXT_MAC_ADDR_SIZE];
	REPEATER_CLIENT_ENTRY_MAP RepeaterCliMap[MAX_EXT_MAC_ADDR_SIZE];
	struct lvwr_rept_refused ReptRefused[LVWR_REPT_REFUSED_N];
} APCLI_STRUCT, *PAPCLI_STRUCT;
typedef struct { int wcid, Aid; UCHAR Addr[6]; } MAC_TABLE_ENTRY;
typedef struct { int PortSecured; } STA_TR_ENTRY;
typedef struct _RTMP_ADAPTER {
	struct {
		APCLI_STRUCT ApCliTab[MAX_APCLI_NUM];
		NDIS_SPIN_LOCK ReptCliEntryLock;
		REPEATER_CLIENT_ENTRY *ReptCliHash[4];
		REPEATER_CLIENT_ENTRY_MAP *ReptMapHash[4];
		int RepeaterCliSize, MACRepeaterOuiMode;
		UCHAR BridgeAddress[6];
	} ApCfg;
	struct { STA_TR_ENTRY tr_entry[MAX_LEN_OF_MAC_TABLE]; } MacTab;
	struct { ULONG Now32; } Mlme;
} RTMP_ADAPTER, *PRTMP_ADAPTER;
typedef struct { USHORT Status; UCHAR SrcAddr[6], BssIdx, CliIdx; } APCLI_CTRL_MSG_STRUCT;
typedef struct { UCHAR Addr[6]; USHORT Alg; ULONG Timeout; UCHAR BssIdx, CliIdx; } MLME_AUTH_REQ_STRUCT;
typedef struct { int Machine, MsgType; ULONG Priv; UCHAR Msg[64]; } MLME_QUEUE_ELEM;

static RTMP_ADAPTER ad;
static ULONG ms;			/* time of the test */
static int locked, scanning, lose_msgs;
static int router_answers;
static UCHAR hw_addr[MAX_EXT_MAC_ADDR_SIZE][6];	/* own-address filter of the radio */
static int fail_lines, ok_lines, other_msgs;
static int attempts;			/* first requests of an attempt */
static int requests;			/* all authentication requests */
static int mac_deleted;
static UCHAR *silent;			/* address the main router does not answer */
static UCHAR *deauth;			/* address the main router answers with a de-authentication */
static UCHAR *late_packet;		/* sends one packet every second, after the one of run() */
static ULONG attempt_at[64];
static MLME_QUEUE_ELEM queue[32];
static int q_len;

static int fails;
#define CHECK(cond, msg) do { if (!(cond)) { printf("FAIL: %s (line %d)\n", msg, __LINE__); fails++; } } while (0)

static void log_line(const char *fmt, ...)
{
	if (strstr(fmt, "did not connect")) fail_lines++;
	if (strstr(fmt, "connected to the main router (")) ok_lines++;
}
static void NdisAcquireSpinLock(NDIS_SPIN_LOCK *l) { (void)l; locked++; }
static void NdisReleaseSpinLock(NDIS_SPIN_LOCK *l) { (void)l; locked--; }
static void NdisGetSystemUpTime(ULONG *t) { *t = ms / 10; }
static void RTMPCancelTimer(RALINK_TIMER_STRUCT *t, BOOLEAN *c) { *t = 0; *c = TRUE; }
static BOOLEAN ApScanRunning(RTMP_ADAPTER *p) { (void)p; return scanning; }
static MAC_TABLE_ENTRY *MacTableLookup(RTMP_ADAPTER *p, UCHAR *a) { (void)p; (void)a; return NULL; }
#define IS_ENTRY_CLIENT(e) ((e) != NULL)
static void AsicInsertRepeaterEntry(RTMP_ADAPTER *p, UCHAR i, UCHAR *a)
{
	(void)p;
	CHECK(locked > 0, "the two registers of the address filter are written under the lock");
	memcpy(hw_addr[i], a, 6);
}
static void AsicRemoveRepeaterEntry(RTMP_ADAPTER *p, UCHAR i) { (void)p; memset(hw_addr[i], 0, 6); }
static BOOLEAN MlmeEnqueue(RTMP_ADAPTER *p, int machine, int type, int len, const void *msg, ULONG priv)
{
	(void)p;
	if (machine == APCLI_CTRL_STATE_MACHINE && type != APCLI_CTRL_MT2_AUTH_REQ && type != APCLI_CTRL_AUTH_REQ_TIMEOUT)
		other_msgs++;
	if (lose_msgs || q_len == 32)
		return FALSE;
	queue[q_len].Machine = machine;
	queue[q_len].MsgType = type;
	queue[q_len].Priv = priv;
	if (msg)
		memcpy(queue[q_len].Msg, msg, len);
	q_len++;
	return TRUE;
}
#define RTMP_MLME_HANDLER(p) ((void)(p))
static void MacTableDeleteEntry(RTMP_ADAPTER *p, int wcid, UCHAR *a) { (void)p; (void)wcid; (void)a; mac_deleted++; }
static void ApCliLinkDown(RTMP_ADAPTER *p, int priv)
{
	if (priv >= 64) {
		REPEATER_CLIENT_ENTRY *e = &p->ApCfg.ApCliTab[0].RepeaterCli[priv - 64];

		e->CliValid = FALSE;
		if (VALID_WCID(e->MacTabWCID))
			p->MacTab.tr_entry[e->MacTabWCID].PortSecured = WPA_802_1X_PORT_NOT_SECURED;
	}
}

/* IMPLEMENTATION */

/* ApCliLinkUp, once the main router is in the client table for the entry */
static void link_up(RTMP_ADAPTER *pAd, UCHAR ifIndex, UCHAR CliIdx, MAC_TABLE_ENTRY *pMacEntry)
{
	do {
/* LINK_UP */
		}
	} while (0);
}

static void auth_req(int cli)
{
	REPEATER_CLIENT_ENTRY *e = &ad.ApCfg.ApCliTab[0].RepeaterCli[cli];

	requests++;
	if (e->AuthReqCnt == 0 && attempts < 64)
		attempt_at[attempts++] = ms;
	if (deauth && MAC_ADDR_EQUAL(e->OriginalAddress, deauth)) {
		e->AuthCurrState = APCLI_AUTH_REQ_IDLE;
		MlmeEnqueue(&ad, APCLI_CTRL_STATE_MACHINE, APCLI_CTRL_PEER_DISCONNECT_REQ, 0, NULL, 64 + cli);
	} else if (router_answers && memcmp(hw_addr[cli], e->CurrentAddress, 6) == 0
			&& !(silent && MAC_ADDR_EQUAL(e->OriginalAddress, silent))) {
		e->AuthCurrState = APCLI_AUTH_REQ_IDLE;
		e->CtrlCurrState = APCLI_CTRL_CONNECTED;
		e->MacTabWCID = 30 + cli;
		e->CliValid = TRUE;
		ad.MacTab.tr_entry[30 + cli].PortSecured = WPA_802_1X_PORT_SECURED;
	} else {
		e->AuthCurrState = APCLI_AUTH_WAIT_SEQ2;
		e->ApCliAuthTimer = ms + AUTH_TIMEOUT;
	}
}

static void pump(void)
{
	while (q_len) {
		MLME_QUEUE_ELEM m = queue[0];

		memmove(queue, queue + 1, --q_len * sizeof(queue[0]));
		if (m.Machine == APCLI_AUTH_STATE_MACHINE)
			auth_req(m.Priv - 64);
		else if (m.MsgType == APCLI_CTRL_MT2_AUTH_REQ) {
			if (ad.ApCfg.ApCliTab[0].CtrlCurrState == APCLI_CTRL_CONNECTED)
				ApCliCtrlProbeRspAction(&ad, &m);
		} else if (m.MsgType == APCLI_CTRL_PEER_DISCONNECT_REQ) {
			ULONG state = ad.ApCfg.ApCliTab[0].RepeaterCli[m.Priv - 64].CtrlCurrState;

			if (state == APCLI_CTRL_AUTH || state == APCLI_CTRL_CONNECTED)
				ApCliCtrlPeerDeAssocReqAction(&ad, &m);
		} else if (m.MsgType == APCLI_CTRL_AUTH_REQ_TIMEOUT) {
			if (ad.ApCfg.ApCliTab[0].RepeaterCli[m.Priv - 64].CtrlCurrState == APCLI_CTRL_AUTH)
				ApCliCtrlAuthReqTimeoutAction(&ad, &m);
		}
	}
}

static void send(UCHAR *who)
{
	REPEATER_CLIENT_ENTRY *e = RTMPLookupRepeaterCliEntry(&ad, TRUE, who);

	if (!(e && e->CliValid))
		RTMPInsertRepeaterEntry(&ad, 0, who);
}

/* packet: address that sends one packet every second, or NULL */
static void run(int seconds, UCHAR *packet)
{
	ULONG end = ms + seconds * 1000UL;
	int i;

	while (ms < end) {
		ms += 100;
		for (i = 0; i < MAX_EXT_MAC_ADDR_SIZE; i++) {
			REPEATER_CLIENT_ENTRY *e = &ad.ApCfg.ApCliTab[0].RepeaterCli[i];

			if (e->ApCliAuthTimer && (ULONG)e->ApCliAuthTimer <= ms) {
				e->ApCliAuthTimer = 0;
				e->AuthCurrState = APCLI_AUTH_REQ_IDLE;
				MlmeEnqueue(&ad, APCLI_CTRL_STATE_MACHINE, APCLI_CTRL_AUTH_REQ_TIMEOUT, 0, NULL, 64 + i);
			}
		}
		pump();
		if (ms % 1000 == 500 && packet)
			send(packet);
		if (ms % 1000 == 700 && late_packet)
			send(late_packet);
		if (ms % 1000 == 0) {
			ad.Mlme.Now32 = ms / 10;
#ifndef WITHOUT_RETRY
			RTMPRepeaterRetryCheck(&ad, 0);
#endif
		}
		pump();
		CHECK(locked == 0, "lock released");
	}
}

static UCHAR own[6] = { 0x00, 0x11, 0x22, 0x33, 0x44, 0x55 };
static UCHAR pc[6] = { 0x02, 0xaa, 0xbb, 0x33, 0x44, 0x66 };
static UCHAR tv[6] = { 0x02, 0xaa, 0xbb, 0x33, 0x44, 0x77 };

static void start(int answers)
{
	APCLI_STRUCT *a = &ad.ApCfg.ApCliTab[0];

	memset(&ad, 0, sizeof(ad));
	memset(hw_addr, 0, sizeof(hw_addr));
	q_len = scanning = lose_msgs = fail_lines = ok_lines = other_msgs = attempts = requests = mac_deleted = 0;
	silent = deauth = late_packet = NULL;
	ms = 100000;
	ad.Mlme.Now32 = ms / 10;
	router_answers = answers;
	a->Enable = a->Valid = TRUE;
	a->CtrlCurrState = APCLI_CTRL_CONNECTED;
	a->MacTabWCID = 25;
	a->wdev.AuthMode = Ndis802_11AuthModeWPA2PSK;
	memcpy(a->wdev.if_addr, own, 6);
	ad.MacTab.tr_entry[25].PortSecured = WPA_802_1X_PORT_SECURED;
	memcpy(ad.ApCfg.BridgeAddress, own, 6);
}
#define CLI(n) (ad.ApCfg.ApCliTab[0].RepeaterCli[n])

/* the main router de-authenticates an entry that is in the client table */
static void kick(int cli)
{
	MlmeEnqueue(&ad, APCLI_CTRL_STATE_MACHINE, APCLI_CTRL_PEER_DISCONNECT_REQ, 0, NULL, 64 + cli);
	pump();
}

/* a new entry for the address at its next packet, or is it held? */
static int accepts(UCHAR *who)
{
	int before = ad.ApCfg.RepeaterCliSize;

	RTMPInsertRepeaterEntry(&ad, 0, who);
	return ad.ApCfg.RepeaterCliSize == before + 1;
}

int main(void)
{
	static const int due[] = { 0, 2, 7, 17, 47, 77 };
	int i;

	/* delays; signed age */
	CHECK(!lvwr_rept_retry_due(0, 0, 199, 100) && lvwr_rept_retry_due(0, 0, 200, 100), "first delay 2 s");
	CHECK(!lvwr_rept_retry_due(0, 1, 499, 100) && lvwr_rept_retry_due(0, 1, 500, 100), "an attempt in progress has 5 s");
	CHECK(lvwr_rept_retry_delay(1) == 5 && lvwr_rept_retry_delay(2) == 10 && lvwr_rept_retry_delay(3) == 30
		&& lvwr_rept_retry_delay(255) == 30, "delays 5, 10, 30, 30");
	CHECK(!lvwr_rept_retry_due(0, 0, -3, 100), "entry newer than the time of the caller");

	/* normal start: one attempt, no line, nothing more */
	start(1);
	RTMPInsertRepeaterEntry(&ad, 0, own);
	run(60, own);
	CHECK(CLI(0).CliValid && attempts == 1 && !fail_lines && !ok_lines, "a normal start is unchanged");

	/* the case of 25/12: own entry refused for 100 s, PC entry connected */
	start(1);
	RTMPInsertRepeaterEntry(&ad, 0, own);
	RTMPInsertRepeaterEntry(&ad, 0, pc);
	pump();
	CHECK(CLI(1).CliValid, "PC connected");
	start(0);
	RTMPInsertRepeaterEntry(&ad, 0, own);
	run(100, NULL);
	CHECK(!CLI(0).CliValid && CLI(0).CliEnable, "the own entry stays also without packets");
	CHECK(fail_lines == 1 && !ok_lines, "one line for the failure");
	CHECK(attempts == 6, "attempts in 100 s");
	for (i = 0; i < attempts && i < 6; i++)
		CHECK((attempt_at[i] - 100000) / 1000 == (ULONG)due[i], "attempts after 2, 5, 10, 30, 30 s");
	router_answers = 1;
	run(31, NULL);
	CHECK(CLI(0).CliValid, "the own entry connects within 30 s once the main router answers");
	CHECK(fail_lines == 1 && ok_lines == 1 && CLI(0).CliRetry == 0, "one line for the recovery");
	CHECK(other_msgs == 0 && ad.ApCfg.ApCliTab[0].Valid && ad.ApCfg.RepeaterCliSize == 1, "uplink not touched");

	/* the other entries go on during the attempts */
	start(0);
	RTMPInsertRepeaterEntry(&ad, 0, own);
	run(1, NULL);
	router_answers = 1;
	hw_addr[0][0] ^= 1;	/* wrong address filter: no answer received for this entry */
	RTMPInsertRepeaterEntry(&ad, 0, pc);
	pump();
	CHECK(CLI(1).CliValid && !CLI(0).CliValid, "client connected, own entry not");
	run(3, pc);
	CHECK(CLI(0).CliValid, "a new attempt writes the address filter again");
	CHECK(CLI(1).CliValid && CLI(1).CliRetry == 0 && attempts == 3, "the client entry is not touched");

	/* client that keeps sending: tried again, line at the third attempt */
	start(0);
	RTMPInsertRepeaterEntry(&ad, 0, pc);
	run(6, pc);
	CHECK(fail_lines == 0 && attempts == 2, "client: no line yet");
	run(60, pc);
	CHECK(fail_lines == 1 && CLI(0).CliEnable && ad.ApCfg.RepeaterCliSize == 1, "client: one line, same place");
	router_answers = 1;
	run(31, pc);
	CHECK(CLI(0).CliValid && ok_lines == 1, "client recovered");

	/* client gone: place freed after the third attempt, a later packet makes a new entry */
	start(0);
	RTMPInsertRepeaterEntry(&ad, 0, pc);
	run(46, NULL);
	CHECK(CLI(0).CliEnable && attempts == 4, "a client is not freed before the third new attempt");
	run(2, NULL);
	CHECK(!CLI(0).CliEnable && ad.ApCfg.RepeaterCliSize == 0 && attempts == 4, "entry without packets freed");
	CHECK(RTMPLookupRepeaterCliEntry(&ad, TRUE, pc) == NULL, "no trace in the hash table");
	router_answers = 1;
	run(2, pc);
	CHECK(CLI(0).CliValid, "new entry from the next packet");

	/* a free place before an entry still connecting: no second entry for the same address */
	start(0);
	RTMPInsertRepeaterEntry(&ad, 0, tv);
	RTMPInsertRepeaterEntry(&ad, 0, pc);
	RTMPRemoveRepeaterEntry(&ad, 0, 0);
	RTMPInsertRepeaterEntry(&ad, 0, pc);
	CHECK(ad.ApCfg.RepeaterCliSize == 1 && !CLI(0).CliEnable && CLI(1).CliWanted, "one entry for one address");
	RTMPInsertRepeaterEntry(&ad, 0, tv);
	CHECK(CLI(0).CliEnable && ad.ApCfg.RepeaterCliSize == 2, "the free place is used");

	/* uplink down: no attempts; short delays when it is back */
	start(0);
	RTMPInsertRepeaterEntry(&ad, 0, own);
	run(60, own);
	i = attempts;
	ad.ApCfg.ApCliTab[0].Valid = FALSE;
	ad.ApCfg.ApCliTab[0].CtrlCurrState = APCLI_CTRL_DISCONNECTED;
	run(60, own);
	CHECK(attempts == i, "no attempt without the uplink");
	ad.ApCfg.ApCliTab[0].Valid = TRUE;
	ad.ApCfg.ApCliTab[0].CtrlCurrState = APCLI_CTRL_CONNECTED;
	router_answers = 1;
	run(2, own);
	CHECK(CLI(0).CliValid, "connected as soon as the uplink is back");

	/* no attempt during a scan */
	start(0);
	RTMPInsertRepeaterEntry(&ad, 0, own);
	scanning = 1;
	run(20, own);
	CHECK(attempts == 1, "no attempt while the radio is off channel");

	/* the message of the first attempt was lost; one lost half way */
	start(1);
	lose_msgs = 1;
	RTMPInsertRepeaterEntry(&ad, 0, own);
	lose_msgs = 0;
	run(3, NULL);
	CHECK(CLI(0).CliValid, "first message lost");
	start(1);
	lose_msgs = 1;
	RTMPInsertRepeaterEntry(&ad, 0, own);
	lose_msgs = 0;
	CLI(0).CtrlCurrState = APCLI_CTRL_AUTH;
	run(4, NULL);
	CHECK(!CLI(0).CliValid, "an attempt in progress is left alone");
	run(2, NULL);
	CHECK(CLI(0).CliValid, "attempt without timers started again");

	/* entry being removed by the MLME thread (CONNECTED, no longer valid): not touched */
	start(1);
	RTMPInsertRepeaterEntry(&ad, 0, own);
	pump();
	CLI(0).CliValid = FALSE;
	run(40, NULL);
	CHECK(attempts == 1 && CLI(0).CtrlCurrState == APCLI_CTRL_CONNECTED, "entry being removed not touched");

	/* a refused client that sends now and then: the delays still grow */
	{
		static const int period[] = { 1, 2, 5, 24 };
		int p, s;

		for (p = 0; p < 4; p++) {
			start(0);
			for (s = 0; s < 300; s++)
				run(1, s % period[p] ? NULL : pc);
			CHECK(requests >= 60 && requests <= 80, "about 80 requests in 300 s, whatever the rate of the packets");
			CHECK(fail_lines == 1, "one line in 300 s");
		}
	}

	/* full table: a new client takes the place of an entry that does not connect, even one that sends first */
	{
		UCHAR mac[6] = { 0x02, 0xaa, 0xbb, 0x33, 0x55, 0 };

		start(1);
		for (i = 0; i < MAX_EXT_MAC_ADDR_SIZE - 1; i++) {
			mac[5] = i;
			RTMPInsertRepeaterEntry(&ad, 0, mac);
			pump();
		}
		silent = tv;
		RTMPInsertRepeaterEntry(&ad, 0, tv);
		CHECK(ad.ApCfg.RepeaterCliSize == MAX_EXT_MAC_ADDR_SIZE, "table full");
		late_packet = pc;
		run(61, tv);
		CHECK(RTMPLookupRepeaterCliEntry(&ad, TRUE, pc) && CLI(MAX_EXT_MAC_ADDR_SIZE - 1).CliValid,
			"the new client gets a place within 60 s");
		for (i = 0; i < MAX_EXT_MAC_ADDR_SIZE - 1; i++)
			CHECK(CLI(i).CliEnable && CLI(i).CliValid, "the connected entries stay");
	}

	/* an entry freed while its first message waits in the queue: no request */
	start(1);
	RTMPInsertRepeaterEntry(&ad, 0, pc);
	RTMPRemoveRepeaterEntry(&ad, 0, 0);
	pump();
	CHECK(requests == 0 && !CLI(0).CliValid, "no request for a freed entry");
	/* nor for the timeout of a request */
	start(0);
	RTMPInsertRepeaterEntry(&ad, 0, pc);
	pump();
	MlmeEnqueue(&ad, APCLI_CTRL_STATE_MACHINE, APCLI_CTRL_AUTH_REQ_TIMEOUT, 0, NULL, 64);
	RTMPRemoveRepeaterEntry(&ad, 0, 0);
	pump();
	CHECK(requests == 1, "no new request after the entry was freed");

	/* association answered after the entry was freed: not marked connected, client table entry given back */
	{
		MAC_TABLE_ENTRY mac_entry = { 30, 30, { 0 } };

		start(0);
		RTMPInsertRepeaterEntry(&ad, 0, pc);
		link_up(&ad, 0, 0, &mac_entry);
		CHECK(CLI(0).CliValid && CLI(0).MacTabWCID == 30 && !mac_deleted, "link up of an entry");
		RTMPRemoveRepeaterEntry(&ad, 0, 0);
		link_up(&ad, 0, 0, &mac_entry);
		CHECK(!CLI(0).CliValid && mac_deleted == 1, "freed entry not marked connected");
	}

	/* refused with a de-authentication: held 2, 5, 10, then 30 s, the other addresses not */
	{
		static const int gap[] = { 2, 5, 10, 30, 30, 30 };

		start(1);
		deauth = tv;
		run(150, tv);
		CHECK(attempts == 8, "attempts of a refused client in 150 s");
		for (i = 0; i < 6; i++)
			CHECK((attempt_at[i + 1] - attempt_at[i]) / 1000 == (ULONG)gap[i], "delays 2, 5, 10, 30 s");
		CHECK(!accepts(tv), "held");
		CHECK(accepts(pc), "another address is not held");
		pump();
		CHECK(CLI(0).CliValid, "and connects");

		/* accepted after all: the delays start again at the next refusal */
		deauth = NULL;
		run(31, tv);
		CHECK(RTMPLookupRepeaterCliEntry(&ad, TRUE, tv) && CLI(1).CliValid, "connects within 30 s once accepted");
		run(2, NULL);
		ad.MacTab.tr_entry[CLI(1).MacTabWCID].PortSecured = WPA_802_1X_PORT_SECURED;
		kick(1);
		CHECK(accepts(tv), "no delay for a connected entry that is de-authenticated");
		deauth = tv;
		pump();
		CHECK(!accepts(tv), "refused again: held");
		run(2, NULL);
		CHECK(accepts(tv), "the first delay again after a success");
	}

	/* associated but the key handshake not done: a refusal */
	start(1);
	RTMPInsertRepeaterEntry(&ad, 0, pc);
	pump();
	ad.MacTab.tr_entry[CLI(0).MacTabWCID].PortSecured = WPA_802_1X_PORT_NOT_SECURED;
	kick(0);
	CHECK(!accepts(pc), "de-authenticated during the key handshake: held");

	/* the uplink or the main router restarted: no delay */
	start(1);
	deauth = tv;
	run(60, tv);
	CHECK(!accepts(tv), "held before the uplink drop");
	ad.ApCfg.ApCliTab[0].Valid = FALSE;
	run(1, NULL);
	ad.ApCfg.ApCliTab[0].Valid = TRUE;
	CHECK(accepts(tv), "no delay after the uplink was down");
	/* a de-authentication while the uplink is already gone is not a refusal */
	start(0);
	RTMPInsertRepeaterEntry(&ad, 0, tv);
	pump();
	ad.MacTab.tr_entry[25].PortSecured = WPA_802_1X_PORT_NOT_SECURED;
	kick(0);
	CHECK(accepts(tv), "not held without the uplink");

	/* fixed table: the oldest refusal is forgotten first; longest delay 30 s */
	{
		struct lvwr_rept_refused t[LVWR_REPT_REFUSED_N];
		UCHAR a[6] = { 0x02, 0, 0, 0, 0, 0 };
		ULONG now = 0xffffff00UL;	/* the tick counter wraps */

		memset(t, 0, sizeof(t));
		for (i = 0; i <= LVWR_REPT_REFUSED_N; i++) {
			a[5] = i;
			lvwr_rept_refused_add(t, a, now + i);
		}
		for (i = 0; i <= LVWR_REPT_REFUSED_N; i++) {
			a[5] = i;
			CHECK(lvwr_rept_refused_held(t, a, now + 20, 100) == (i != 0), "the oldest one forgotten");
		}
		for (i = 0; i < 10; i++)
			lvwr_rept_refused_add(t, a, now);
		CHECK(lvwr_rept_refused_held(t, a, now + 2999, 100) && !lvwr_rept_refused_held(t, a, now + 3000, 100), "at most 30 s");
		lvwr_rept_refused_clear(t, a);
		CHECK(!lvwr_rept_refused_held(t, a, now, 100), "cleared");
	}

	if (fails)
		return 1;
	printf("PASS: repeater entries that did not connect are tried again, own address always; refused clients wait\n");
	return 0;
}
