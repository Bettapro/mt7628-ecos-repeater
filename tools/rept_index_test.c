/* Host test for the index of the MAC repeater entries. MT7628 has 24 of them and a message of entry n
 * of uplink i carries 64 + 24 * i + n: decoded with 16, the entries 16-23 wrote into ApCliTab[1],
 * which does not exist. tools/test_wifi_ui.py cuts the driver functions and pastes them at ASIC,
 * WPA_PAIR, WPA_GROUP, FRAME and IMPLEMENTATION. The two registers that write one address into the
 * filter of the radio are checked here too. */
#include <stdio.h>
#include <string.h>

#define VOID void
#define TRUE 1
#define FALSE 0
#define IN
#define OUT
#define MT7628
#define MAC_REPEATER_SUPPORT
#define APCLI_SUPPORT
#include "os/lvwr_rept_retry.h"
typedef int INT, NDIS_SPIN_LOCK, RALINK_TIMER_STRUCT, NDIS_STATUS;
typedef long LONG;
typedef unsigned long ULONG, *PULONG;
typedef unsigned int UINT32;
typedef unsigned short USHORT;
typedef unsigned char UCHAR, BOOLEAN, *PUCHAR;
typedef void *PVOID;

#define OS_HZ 100
#define MAC_ADDR_LEN 6
#define MAX_LEN_OF_SSID 32
#define MAX_APCLI_NUM 1
#define MAX_EXT_MAC_ADDR_SIZE 24
#define MAX_LEN_OF_MAC_TABLE 60
#define AUTH_TIMEOUT 300
#define MLME_SUCCESS 0
#define WPA_802_1X_PORT_NOT_SECURED 1
#define APCLI_CTRL_DISCONNECTED 0
#define APCLI_CTRL_AUTH 2
#define APCLI_CTRL_DEASSOC 5
#define APCLI_CTRL_CONNECTED 6
#define APCLI_AUTH_REQ_IDLE 0
#define APCLI_ASSOC_IDLE 0
#define REASON_DISASSOC_STA_LEAVING 8
#define REASON_DEAUTH_STA_LEAVING 3
enum { APCLI_CTRL_STATE_MACHINE, APCLI_AUTH_STATE_MACHINE, APCLI_ASSOC_STATE_MACHINE };
enum { APCLI_CTRL_MT2_AUTH_REQ, APCLI_MT2_MLME_AUTH_REQ, APCLI_MT2_AUTH_TIMEOUT, APCLI_MT2_ASSOC_TIMEOUT,
	APCLI_MT2_MLME_DISASSOC_REQ, APCLI_MT2_MLME_DEAUTH_REQ };
enum { Ndis802_11AuthModeOpen, Ndis802_11AuthModeShared, Ndis802_11AuthModeAutoSwitch };
#define MAC_ADDR_EQUAL(a, b) (memcmp((a), (b), 6) == 0)
#define COPY_MAC_ADDR(d, s) memcpy((d), (s), 6)
#define RTMPEqualMemory(a, b, n) (memcmp((a), (b), (n)) == 0)
#define NdisZeroMemory(p, n) memset((p), 0, (n))
#define NdisCopyMemory(d, s, n) memcpy((d), (s), (n))
#define MAC_ADDR_HASH_INDEX(a) ((a)[5] & 3)
#define PRINT_MAC(a) (a)[0], (a)[1], (a)[2], (a)[3], (a)[4], (a)[5]
#define ASSERT(x) ((void)0)
#define LEA_PRINT(...) ((void)0)
#define MTWF_LOG(c, s, level, args) do { } while (0)

typedef struct _REPEATER_CLIENT_ENTRY {
	BOOLEAN CliEnable, CliValid, bEthCli;
	UCHAR MacTabWCID, CliConnectState, CliRetry, MatchApCliIdx, MatchLinkIdx;
	BOOLEAN CliWanted, CliFailLogged;
	ULONG CtrlCurrState, AuthCurrState, AssocCurrState;
	RALINK_TIMER_STRUCT ApCliAssocTimer, ApCliAuthTimer;
	USHORT AuthReqCnt, AssocReqCnt;
	ULONG CliTriggerTime;
	UCHAR OriginalAddress[6], CurrentAddress[6];
	struct _RTMP_ADAPTER *pAd;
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
typedef struct { int wcid; } MAC_TABLE_ENTRY;
typedef struct { int PortSecured; } STA_TR_ENTRY;
struct rtmp_mac_ctrl { UINT32 wtbl_base_addr[4], wtbl_entry_size[4]; };
typedef struct _RTMP_ADAPTER {
	struct {
		APCLI_STRUCT ApCliTab[MAX_APCLI_NUM];
		UCHAR guard[sizeof(APCLI_STRUCT)];	/* where ApCliTab[1] would be */
		NDIS_SPIN_LOCK ReptCliEntryLock;
		REPEATER_CLIENT_ENTRY *ReptCliHash[4];
		REPEATER_CLIENT_ENTRY_MAP *ReptMapHash[4];
		int RepeaterCliSize, MACRepeaterOuiMode, bMACRepeaterEn;
	} ApCfg;
	struct { STA_TR_ENTRY tr_entry[MAX_LEN_OF_MAC_TABLE]; } MacTab;
	struct rtmp_mac_ctrl mac_ctrl;
} RTMP_ADAPTER, *PRTMP_ADAPTER;
typedef struct { USHORT Status; UCHAR SrcAddr[6], BssIdx, CliIdx; } APCLI_CTRL_MSG_STRUCT;
typedef struct { UCHAR Addr[6]; USHORT Alg; ULONG Timeout; UCHAR BssIdx, CliIdx; } MLME_AUTH_REQ_STRUCT;
typedef struct { UCHAR Addr[6]; USHORT Reason; } MLME_DEAUTH_REQ_STRUCT, MLME_DISASSOC_REQ_STRUCT;
typedef struct { ULONG Priv; UCHAR Msg[64]; } MLME_QUEUE_ELEM;
typedef struct { struct { UCHAR Addr1[6]; } Hdr; } FRAME;

/* registers of the address filter and of the client table of the radio */
typedef union { UINT32 addr_31_0; } RMAC_MAR0_STRUC;
typedef union {
	struct {
		UINT32 addr_39_32:8, addr_47_40:8, multicast_addr_index:6, group:2, rsv:6, readwrite:1, access_start:1;
	} field;
	UINT32 word;
} RMAC_MAR1_STRUC;
union WTBL_1_DW0 { struct { UINT32 wm, muar_idx, rc_a1; } field; UINT32 word; };
union WTBL_1_DW1 { UINT32 word; };
union WTBL_1_DW2 { UINT32 word; };
struct wtbl_entry {
	UINT32 wtbl_addr[4];
	struct { union WTBL_1_DW0 wtbl_1_d0; union WTBL_1_DW1 wtbl_1_d1; union WTBL_1_DW2 wtbl_1_d2; } wtbl_1;
};
enum { RMAC_MAR0 = 1, RMAC_MAR1 = 2 };

static RTMP_ADAPTER ad;
static int locked, section;		/* depth of the lock, number of the outermost section */
static int mar0_section, filter_writes, filter_bad;
static int filter_idx[8];
static int removed_idx, removes;
static ULONG sent_priv;
static int sent_type, down_priv;

static int fails;
#define CHECK(cond, msg) do { if (!(cond)) { printf("FAIL: %s (entry %d, line %d)\n", msg, n, __LINE__); fails++; } } while (0)

static void NdisAcquireSpinLock(NDIS_SPIN_LOCK *l) { (void)l; if (!locked++) section++; }
static void NdisReleaseSpinLock(NDIS_SPIN_LOCK *l) { (void)l; locked--; }
static void MAC_IO_WRITE32(RTMP_ADAPTER *p, int reg, UINT32 v)
{
	(void)p;
	if (reg == RMAC_MAR0) {
		mar0_section = locked ? section : 0;
	} else {
		RMAC_MAR1_STRUC m;

		m.word = v;
		/* both writes of one address in the same locked section */
		if (!locked || mar0_section != section)
			filter_bad++;
		mar0_section = 0;
		if (filter_writes < 8)
			filter_idx[filter_writes] = m.field.multicast_addr_index;
		filter_writes++;
	}
}
#define HW_IO_READ32(p, a, v) (*(v) = 0)
#define HW_IO_WRITE32(p, a, v) ((void)(v))

/* ASIC */

static void AsicInsertRepeaterEntry(RTMP_ADAPTER *p, UCHAR i, UCHAR *a) { (void)p; (void)i; (void)a; }
static void AsicRemoveRepeaterEntry(RTMP_ADAPTER *p, UCHAR i)
{
	removes++;
	removed_idx = i;
	MtAsicRemoveRepeaterEntry(p, i);
}
static void NdisGetSystemUpTime(ULONG *t) { *t = 1000; }
static void RTMPCancelTimer(RALINK_TIMER_STRUCT *t, BOOLEAN *c) { *t = 0; *c = TRUE; }
static MAC_TABLE_ENTRY *MacTableLookup(RTMP_ADAPTER *p, UCHAR *a) { (void)p; (void)a; return NULL; }
#define IS_ENTRY_CLIENT(e) ((e) != NULL)
static BOOLEAN MlmeEnqueue(RTMP_ADAPTER *p, int machine, int type, int len, const void *msg, ULONG priv)
{
	(void)p; (void)machine; (void)len; (void)msg;
	sent_type = type;
	sent_priv = priv;
	return TRUE;
}
#define RTMP_MLME_HANDLER(p) ((void)(p))
/* tools/rept_retry_test.c */
static void RTMPRepeaterRefused(RTMP_ADAPTER *p, UCHAR a, UCHAR i) { (void)p; (void)a; (void)i; }
static BOOLEAN ApCliLinkUp(RTMP_ADAPTER *p, UCHAR i) { (void)p; (void)i; return FALSE; }
static void ApCliLinkDown(RTMP_ADAPTER *p, UCHAR i) { (void)p; down_priv = i; }
static void DisassocParmFill(RTMP_ADAPTER *p, MLME_DISASSOC_REQ_STRUCT *r, UCHAR *a, USHORT reason)
{
	(void)p;
	COPY_MAC_ADDR(r->Addr, a);
	r->Reason = reason;
}

/* IMPLEMENTATION */

/* end of PeerPairMsg3Action and of PeerGroupMsg1Action: the key handshake of an entry is done */
static void wpa_pair(RTMP_ADAPTER *pAd, USHORT ifIndex, UCHAR CliIdx)
{
/* WPA_PAIR */
}
static void wpa_group(RTMP_ADAPTER *pAd, USHORT ifIndex, UCHAR CliIdx)
{
/* WPA_GROUP */
}

/* MlmeEnqueueForRecv: the index a received frame carries */
static ULONG frame_priv(RTMP_ADAPTER *pAd, UCHAR ApCliIdx, FRAME *pFrame)
{
	struct { struct { ULONG Priv; } Entry[1]; } q, *Queue = &q;
	int Tail = 0;
	UCHAR CliIdx;

	q.Entry[0].Priv = ApCliIdx;
/* FRAME */
	return q.Entry[0].Priv;
}

#define CLI(i) (ad.ApCfg.ApCliTab[0].RepeaterCli[i])

/* all 24 places taken and connected */
static void start(void)
{
	int n;

	memset(&ad, 0, sizeof(ad));
	memset(ad.ApCfg.guard, 0xa5, sizeof(ad.ApCfg.guard));
	ad.ApCfg.bMACRepeaterEn = TRUE;
	ad.ApCfg.ApCliTab[0].Enable = ad.ApCfg.ApCliTab[0].Valid = TRUE;
	ad.ApCfg.ApCliTab[0].CtrlCurrState = APCLI_CTRL_CONNECTED;
	for (n = 0; n < MAX_EXT_MAC_ADDR_SIZE; n++) {
		UCHAR mac[6] = { 0x02, 0xaa, 0xbb, 0x33, 0x44, 0 };

		mac[5] = n;
		RTMPInsertRepeaterEntry(&ad, 0, mac);
		CLI(n).pAd = &ad;
		CLI(n).MatchApCliIdx = 0;
		CLI(n).MatchLinkIdx = n;
		CLI(n).CliValid = TRUE;
		CLI(n).CtrlCurrState = APCLI_CTRL_CONNECTED;
	}
	section = mar0_section = filter_writes = filter_bad = removes = 0;
	removed_idx = down_priv = -1;
}

/* every entry but n, and what follows the table, as before */
static int others_untouched(int n)
{
	unsigned int i;

	for (i = 0; i < sizeof(ad.ApCfg.guard); i++)
		if (ad.ApCfg.guard[i] != 0xa5)
			return 0;
	for (i = 0; i < MAX_EXT_MAC_ADDR_SIZE; i++)
		if ((int)i != n && !(CLI(i).CliEnable && CLI(i).CliValid && CLI(i).CliConnectState == 1
				&& CLI(i).CtrlCurrState == APCLI_CTRL_CONNECTED))
			return 0;
	return ad.ApCfg.ApCliTab[0].Valid == TRUE;
}

typedef void (*ACTION)(RTMP_ADAPTER *, MLME_QUEUE_ELEM *);

int main(void)
{
	static const int entry[] = { 0, 15, 16, 23 };
	/* hardware numbering of the address filter: entry itself, then the main router for it */
	static const int hw_own[] = { 0, 15, 0x20, 0x27 }, hw_root[] = { 0x10, 0x1f, 0x28, 0x2f };
	static const struct { ACTION run; const char *name; } removal[] = {
		{ ApCliCtrlDisconnectReqAction, "disconnect request" },
		{ ApCliCtrlPeerDeAssocReqAction, "de-authenticated by the main router" },
		{ ApCliCtrlDeAssocAction, "disconnect while associating" },
		{ ApCliCtrlDeAuthAction, "disconnect while connected" },
	};
	MLME_QUEUE_ELEM m;
	MAC_TABLE_ENTRY root = { 5 };
	UCHAR bssid[6] = { 0x02, 0x10, 0x20, 0x30, 0x40, 0x50 };
	FRAME frame;
	int n = -1, k;
	unsigned int r;

	CHECK(sizeof(RMAC_MAR1_STRUC) == 4, "register layout of the test");

	for (k = 0; k < 4; k++) {
		APCLI_CTRL_MSG_STRUCT *msg = (APCLI_CTRL_MSG_STRUCT *)m.Msg;

		n = entry[k];
		start();

		/* the index in the messages of the entry */
		COPY_MAC_ADDR(frame.Hdr.Addr1, CLI(n).CurrentAddress);
		CHECK(frame_priv(&ad, 0, &frame) == (ULONG)(64 + n), "index of a received frame");
		ApCliAuthTimeoutExt(NULL, &CLI(n), NULL, NULL);
		CHECK(sent_type == APCLI_MT2_AUTH_TIMEOUT && sent_priv == (ULONG)(64 + n), "authentication timeout");
		ApCliAssocTimeoutExt(NULL, &CLI(n), NULL, NULL);
		CHECK(sent_type == APCLI_MT2_ASSOC_TIMEOUT && sent_priv == (ULONG)(64 + n), "association timeout");
		memset(&m, 0, sizeof(m));
		msg->Status = MLME_SUCCESS;
		msg->CliIdx = n;
		ApCliCtrlProbeRspAction(&ad, &m);
		CHECK(sent_type == APCLI_MT2_MLME_AUTH_REQ && sent_priv == (ULONG)(64 + n), "authentication request");

		/* key handshake done */
		start();
		wpa_pair(&ad, 64 + n, n);
		CHECK(CLI(n).CliConnectState == 2 && others_untouched(n), "4-way handshake marks this entry connected");
		start();
		wpa_group(&ad, 64 + n, n);
		CHECK(CLI(n).CliConnectState == 2 && others_untouched(n), "group handshake marks this entry connected");

		/* association answered, the main router not added to the table */
		start();
		memset(&m, 0, sizeof(m));
		m.Priv = 64 + n;
		msg->Status = MLME_SUCCESS;
		ApCliCtrlAssocRspAction(&ad, &m);
		CHECK(!CLI(n).CliValid && CLI(n).CtrlCurrState == APCLI_CTRL_DISCONNECTED, "failed link up");
		CLI(n).CliValid = TRUE;
		CLI(n).CtrlCurrState = APCLI_CTRL_CONNECTED;
		CHECK(others_untouched(-1), "failed link up: nothing else written");

		/* every way an entry is removed */
		for (r = 0; r < sizeof(removal) / sizeof(removal[0]); r++) {
			start();
			memset(&m, 0, sizeof(m));
			m.Priv = 64 + n;
			removal[r].run(&ad, &m);
			CHECK(removes == 1 && removed_idx == n && !CLI(n).CliEnable && !CLI(n).CliValid, removal[r].name);
			CHECK(down_priv == 64 + n, "link down of this entry");
			CHECK(ad.ApCfg.RepeaterCliSize == MAX_EXT_MAC_ADDR_SIZE - 1, "its place is free again");
			CHECK(others_untouched(n), "the other entries stay");
			/* the address filter: cleared at the right places, each address under the lock */
			CHECK(filter_writes == 2 && filter_idx[0] == hw_own[k] && filter_idx[1] == hw_root[k], "address filter cleared");
			CHECK(!filter_bad && !locked, "filter removal: both registers under one lock");
		}

		/* the address of the main router for the entry, also with the lock already held */
		for (r = 0; r < 2; r++) {
			start();
			if (r)
				NdisAcquireSpinLock(&ad.ApCfg.ReptCliEntryLock);
			insert_repeater_root_entry(&ad, &root, bssid, n);
			if (r)
				NdisReleaseSpinLock(&ad.ApCfg.ReptCliEntryLock);
			CHECK(filter_writes == 1 && filter_idx[0] == hw_root[k], "address of the main router written");
			CHECK(!filter_bad && !locked, "main router address: both registers under one lock");
		}
	}

	/* nothing outside the two tables */
	n = 24;
	start();
	RTMPRemoveRepeaterEntry(&ad, 1, 0);
	RTMPRemoveRepeaterEntry(&ad, 0, MAX_EXT_MAC_ADDR_SIZE);
	RTMPRemoveRepeaterEntry(&ad, 0, 0xff);
	CHECK(!removes && others_untouched(-1), "removal with an index out of the table");
	ad.ApCfg.RepeaterCliSize = 0;
	RTMPInsertRepeaterEntry(&ad, 1, bssid);
	CHECK(!ad.ApCfg.RepeaterCliSize && others_untouched(-1), "insert for an uplink that does not exist");
	wpa_pair(&ad, 64 + MAX_EXT_MAC_ADDR_SIZE, 0);
	wpa_group(&ad, 64 + MAX_EXT_MAC_ADDR_SIZE, 0);
	CHECK(others_untouched(-1), "handshake with an index out of the table");

	if (fails)
		return 1;
	printf("PASS: repeater entries 0, 15, 16 and 23 stay inside the table; address filter written under the lock\n");
	return 0;
}
