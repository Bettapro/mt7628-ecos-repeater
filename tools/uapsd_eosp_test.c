/* Host test for the last frame of a U-APSD service period (Jedi_7628/embedded/common/uapsd.c)
 * when the software queue is full. tools/test_wifi_ui.py cuts the driver functions into
 * uapsd_gen.h. A packet given to the queue or released twice stops the test. */
#include <assert.h>
#include <stdio.h>
#include <string.h>

typedef unsigned char UCHAR, UINT8, BOOLEAN;
typedef unsigned short USHORT, UINT16;
typedef unsigned int UINT32;
typedef int INT32;
typedef unsigned long ULONG;
#define VOID void
#define IN
#define TRUE 1
#define FALSE 0
#define UAPSD_DEBUG
#define UAPSD_SP_ACCURATE
#define MT_MAC
#define MT_PS
#define CONFIG_AP_SUPPORT

typedef struct qent { struct qent *Next; } QUEUE_ENTRY, *PQUEUE_ENTRY;
typedef struct { PQUEUE_ENTRY Head, Tail; UINT32 Number; } QUEUE_HEADER;
typedef struct {
	struct { USHORT Ver:2, Type:2, SubType:4, Rest:8; } FC;
	USHORT Duration;
	UCHAR Addr1[6];
} HEADER_802_11;
struct packet {
	QUEUE_ENTRY q;
	enum { HELD, QUEUED, RELEASED, GONE } where;
	int uapsd, eosp, more, mgmt, que;
	HEADER_802_11 h;
};
typedef void *PNDIS_PACKET;
#define PKT(p) ((struct packet *)(p))
#define QUEUE_ENTRY_TO_PACKET(q) ((PNDIS_PACKET)(q))
#define RTMP_GET_PACKET_UAPSD_Flag(p) (PKT(p)->uapsd)
#define RTMP_GET_PACKET_UAPSD_QUE_ID(p) (PKT(p)->que)
#define RTMP_GET_PACKET_MGMT_PKT(p) (PKT(p)->mgmt)
#define RTMP_GET_PACKET_UP(p) 0
#define RTMP_SET_PACKET_MOREDATA(p, v) (PKT(p)->more = (v))
#define RTMP_SET_PACKET_EOSP(p, v) (PKT(p)->eosp = (v))
#define RTMP_SET_PACKET_TXTYPE(p, v)
#define RTMP_SET_PACKET_UAPSD(p, f, q) (PKT(p)->uapsd = (f), PKT(p)->que = (q))
#define GET_OS_PKT_DATAPTR(p) ((UCHAR *)&PKT(p)->h)

enum { QID_AC_BE, QID_AC_BK, QID_AC_VI, QID_AC_VO, WMM_NUM_OF_AC, NUM_OF_TX_RING = 4, MAX_TX_PROCESS = 8 };
enum { PWR_ACTIVE, PWR_SAVE };
enum { HIF_RTMP, HIF_RLT, HIF_MT };
enum { FC_TYPE_MGMT, FC_TYPE_DATA = 2, SUBTYPE_ACTION = 13, SUBTYPE_QOS_NULL = 12 };
enum { APPS_RETRIEVE_IDLE, APPS_RETRIEVE_DONE = 5 };
enum { I_PSM_DISABLE, I_PSM_ENABLE };
enum { NDIS_STATUS_FAILURE = 1 };
#define MAX_LEN_OF_MAC_TABLE 4
#define UAPSD_EPT_SP_INT 100
#define MT_INT_RX_DATA 1
#define MT_INT_SOURCE_CSR 0
#define RTMP_IO_READ32(ad, r, v) (*(v) = 0)
#define MTWF_LOG(c, s, l, args)
#define printk(...)
typedef struct {
	UCHAR wcid, PsMode, Aid, func_tb_idx, i_psm, CurrTxRate, MaxSPLength, Addr[6];
	UCHAR bAPSDFlagSPStart, bAPSDFlagEOSPOK, bAPSDFlagSpRoughUse, bAPSDFlagLegacySent, bAPSDAllAC;
	UCHAR bAPSDCapablePerAC[4], bAPSDDeliverEnabledPerAC[4];
	int ContinueTxFailCnt, UAPSDQIdleCount;
	ULONG UAPSDTimeStampLast;
	QUEUE_HEADER UAPSDQueue[4];
	PQUEUE_ENTRY pUAPSDEOSPFrame;
	USHORT UAPSDTxNum;
} MAC_TABLE_ENTRY;
typedef struct { int ContinueTxFailCnt, ps_state, bEospNullSnd, EospNullUp; QUEUE_HEADER tx_queue[4]; } STA_TR_ENTRY;
typedef struct { int uapsd_eosp_sent_task; } *POS_COOKIE;
typedef struct {
	struct { int hif_type; UINT8 TXWISize; } chipCap;
	int UAPSDEOSPLock, bAPSDFlagSPSuspend;
	void *OS_Cookie;
	struct { MAC_TABLE_ENTRY Content[MAX_LEN_OF_MAC_TABLE]; STA_TR_ENTRY tr_entry[MAX_LEN_OF_MAC_TABLE]; } MacTab;
} RTMP_ADAPTER;

static int lock_depth, queue_full, nulls;
#define RTMP_SEM_LOCK(l) (lock_depth++)
#define RTMP_SEM_UNLOCK(l) (lock_depth--)
#define RTMP_OS_TASKLET_SCHE(t)
#define RTMPDeQueuePacket(ad, i, q, w, n)
#define MtSetIgnorePsm(ad, e, v)
#define WLAN_MR_TIM_BIT_CLEAR(ad, i, a)
#define RtmpEnqueueNullFrame(...) (nulls++)
#define UAPSD_TIME_GET(ad, t) ((t) = 0)
#define UAPSD_SP_START(ad, e) (e)->bAPSDFlagSPStart = 1;
#define UAPSD_SP_END(ad, e) (e)->bAPSDFlagSPStart = 0;
static const UCHAR WMM_UP2AC_MAP[8] = { 0, 1, 1, 0, 2, 2, 3, 3 };
static UINT32 gUAPSD_SP_CloseAbnormalNum;

static void RELEASE_NDIS_PACKET(RTMP_ADAPTER *ad, PNDIS_PACKET p, int s)
{
	assert(PKT(p)->where == HELD);
	PKT(p)->where = RELEASED;
}
static int rtmp_enq_req(RTMP_ADAPTER *ad, PNDIS_PACKET p, UCHAR q, STA_TR_ENTRY *tr, BOOLEAN locked, QUEUE_HEADER *h)
{
	assert(PKT(p)->where == HELD);
	if (queue_full)
		return FALSE;
	PKT(p)->where = QUEUED;
	tr->tx_queue[q].Number = 1;
	return TRUE;
}
static PQUEUE_ENTRY RemoveHeadQueue(QUEUE_HEADER *q)
{
	PQUEUE_ENTRY e = q->Head;

	q->Head = e->Next;
	q->Number--;
	return e;
}
static RTMP_ADAPTER ad;
static MAC_TABLE_ENTRY *MacTableLookup(RTMP_ADAPTER *pAd, UCHAR *a) { return &ad.MacTab.Content[1]; }
VOID UAPSD_SP_Close(RTMP_ADAPTER *pAd, MAC_TABLE_ENTRY *pEntry);

#include "uapsd_gen.h"

static MAC_TABLE_ENTRY *sta = &ad.MacTab.Content[1];
static struct packet p[4];

static void deliver(int n)
{
	int i;

	memset(p, 0, sizeof(p));
	for (i = 0; i < n; i++) {
		p[i].h.FC.Type = FC_TYPE_DATA;
		p[i].q.Next = i + 1 < n ? &p[i + 1].q : NULL;
	}
	sta->UAPSDQueue[QID_AC_BE].Head = &p[0].q;
	sta->UAPSDQueue[QID_AC_BE].Number = n;
	UAPSD_TriggerFrameHandle(&ad, sta, 0);
	assert(lock_depth == 0);
}

/* a sent frame, reported by the DMA (data or management) or by the counters of older chips */
enum { DATA, MGMT, COUNTERS, PATHS };
static void sent(struct packet *q, int path)
{
	assert(q->where == QUEUED);
	if (path == MGMT) {
		q->h.FC.Type = FC_TYPE_MGMT;
		q->h.FC.SubType = SUBTYPE_ACTION;
		q->mgmt = 1;
	}
	if (path == COUNTERS) {
		sta->bAPSDFlagSpRoughUse = 0;
		UAPSD_SP_AUE_Handle(&ad, sta, TRUE);
	} else
		UAPSD_SP_PacketCheck(&ad, q, (UCHAR *)&q->h);
	q->where = GONE;
	assert(lock_depth == 0);
}

int main(void)
{
	int path, wakes, i;

	ad.chipCap.hif_type = HIF_MT;
	sta->wcid = 1;
	sta->PsMode = PWR_SAVE;
	sta->bAPSDAllAC = 1;
	for (i = 0; i < 4; i++)
		sta->bAPSDCapablePerAC[i] = sta->bAPSDDeliverEnabledPerAC[i] = 1;

	for (path = DATA; path < PATHS; path++) {
		/* room in the queue: the last frame goes after the others and closes the period */
		deliver(3);
		assert(p[0].where == QUEUED && p[1].where == QUEUED && p[2].where == HELD && p[2].eosp);
		sent(&p[0], path);
		assert(p[2].where == HELD && sta->UAPSDTxNum == 1);
		sent(&p[1], path);
		assert(p[2].where == QUEUED && !sta->pUAPSDEOSPFrame && sta->bAPSDFlagSPStart);
		sent(&p[2], path);
		assert(!sta->bAPSDFlagSPStart && sta->UAPSDTxNum == 0);

		for (wakes = 0; wakes < 2; wakes++) {
			/* no room: the last frame is lost, the period closed, nothing left behind */
			deliver(3);
			sent(&p[0], path);
			queue_full = 1;
			sent(&p[1], path);
			queue_full = 0;
			assert(p[2].where == RELEASED);
			assert(!sta->bAPSDFlagSPStart && sta->UAPSDTxNum == 0);
			/* the client wakes up: the released frame is not used again */
			if (wakes)
				UAPSD_AllPacketDeliver(&ad, sta);
			assert(!sta->pUAPSDEOSPFrame);
			/* the next trigger is served */
			deliver(2);
			assert(p[0].where == QUEUED && sta->bAPSDFlagSPStart);
			sent(&p[0], path);
			assert(p[1].where == QUEUED);
			sent(&p[1], path);
			assert(!sta->bAPSDFlagSPStart);
		}
	}

	/* the period kept open while suspended (older chips): closed when a trigger finds it stale */
	deliver(2);
	ad.bAPSDFlagSPSuspend = 1;
	queue_full = 1;
	sent(&p[0], COUNTERS);
	queue_full = ad.bAPSDFlagSPSuspend = 0;
	assert(sta->bAPSDFlagSPStart && sta->bAPSDFlagEOSPOK && !sta->pUAPSDEOSPFrame && sta->UAPSDTxNum == 0);
	UAPSD_SP_Close(&ad, sta);
	assert(!sta->bAPSDFlagSPStart && p[1].where == RELEASED);
	puts("PASS: last U-APSD frame with a full queue (released once, period closed, next trigger served)");
	return 0;
}
