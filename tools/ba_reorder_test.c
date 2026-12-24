/* Host test for the 802.11n receive reordering (Jedi_7628/embedded/common/ba_action.c) and the
 * BlockAckReq of a repeater client (tx_rx/wdev_rx.c). tools/test_wifi_ui.py cuts the functions
 * from the driver into ba_reorder_gen.h. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef unsigned char UCHAR, BOOLEAN, *PUCHAR;
typedef unsigned short USHORT, UINT16;
typedef unsigned int UINT32, UINT;
typedef int INT;
typedef long LONG;
typedef unsigned long ULONG;
typedef void *PNDIS_PACKET;
#define VOID void
#define IN
#define TRUE 1
#define FALSE 0
#define DOT11_N_SUPPORT
#define MT_MAC
#define MAC_REPEATER_SUPPORT
#define OS_HZ 100
#define MAC_ADDR_LEN 6
#define MAX_LEN_OF_MAC_TABLE 33
#define NUM_OF_TID 8
#define MAX_LEN_OF_BA_REC_TABLE (NUM_OF_TID * MAX_LEN_OF_MAC_TABLE / 2)
#define MAX_REORDERING_MPDU_NUM 256
#define MAX_RX_PKT_LEN 1520
#define MGMT_DMA_BUFFER_SIZE 1536
#define RESERVED_WCID 0xff
#define VALID_WCID(w) ((w) > 0 && (w) < MAX_LEN_OF_MAC_TABLE)
#define MAXSEQ 0xfff
#define SEQ_STEPONE(a, b, l) ((a) == (((b) + 1) & (l)))
#define SEQ_SMALLER(a, b, l) (((a) - (b)) & (((l) + 1) >> 1))
#define RTMP_TIME_AFTER(a, b) ((long)(b) - (long)(a) < 0)
#define ASSERT(x) assert(x)
#define MTWF_LOG(c, s, l, args) do { if ((l) == DBG_LVL_ERROR) log_errors++; } while (0)
enum { DBG_LVL_ERROR = 1, DBG_LVL_TRACE, DBG_LVL_OFF };
#define DBGPRINT_ERR(args) (log_errors++)
#define PRINT_MAC(a) 0
#define NdisZeroMemory(p, n) memset(p, 0, n)
#define NdisAllocateSpinLock(p, l)
#define NdisAcquireSpinLock(l) (lock_depth++)
#define NdisReleaseSpinLock(l) (lock_depth--)
#define NdisGetSystemUpTime(p) (*(p) = now)
#define RTMP_TEST_FLAG(p, f) ((p)->Flags & (f))
#define fRTMP_ADAPTER_HALT_IN_PROGRESS 1
#define fRTMP_ADAPTER_NIC_NOT_EXIST 2
#define MAC_ADDR_EQUAL(a, b) (!memcmp(a, b, 6))
enum { fRX_AMSDU = 1, fRX_EAP = 2 };
#define RX_BLK_TEST_FLAG(b, f) ((b)->Flags & (f))
enum { NDIS_STATUS_SUCCESS, NDIS_STATUS_FAILURE };
enum { HIF_MT = 1 };
enum { SUBTYPE_BLOCK_ACK_REQ = 8, SUBTYPE_BLOCK_ACK = 9, SUBTYPE_ACK = 13 };
enum { ENTRY_NONE, ENTRY_CLIENT, ENTRY_APCLI };
#define IS_ENTRY_NONE(e) ((e)->EntryType == ENTRY_NONE)
#define IS_ENTRY_APCLI(e) ((e)->EntryType == ENTRY_APCLI)
typedef enum { Recipient_NONE, Recipient_HandleRes, Recipient_Accept } REC_BLOCKACK_STATUS;

struct reordering_mpdu { struct reordering_mpdu *next; PNDIS_PACKET pPacket; int Sequence; BOOLEAN bAMSDU; UCHAR OpMode; };
struct reordering_list { struct reordering_mpdu *next; int qlen; };
struct reordering_mpdu_pool { void *mem; int lock; struct reordering_list freelist; };
typedef struct {
	UCHAR Wcid, TID, BAWinSize;
	USHORT LastIndSeq;
	ULONG LastIndSeqAtTimer, nDropPacket, rcvSeq;
	REC_BLOCKACK_STATUS REC_BA_Status;
	int RxReRingLock;
	struct reordering_list list;
} BA_REC_ENTRY, *PBA_REC_ENTRY;
typedef struct {
	UCHAR EntryType, wcid, bReptCli, MatchReptCliIdx, Addr[6];
	USHORT BARecWcidArray[NUM_OF_TID];
} MAC_TABLE_ENTRY, *PMAC_TABLE_ENTRY;
typedef struct { BOOLEAN CliEnable, CliValid; UCHAR MatchLinkIdx, MacTabWCID, CurrentAddress[6]; } REPEATER_CLIENT_ENTRY;
typedef struct {
	ULONG Flags;
	UCHAR OpMode;
	int BATabLock;
	struct { int hif_type; } chipCap;
	struct { BOOLEAN bMACRepeaterEn; } ApCfg;
	struct { BA_REC_ENTRY BARecEntry[MAX_LEN_OF_BA_REC_TABLE]; } BATable;
	struct { MAC_TABLE_ENTRY Content[MAX_LEN_OF_MAC_TABLE]; } MacTab;
	struct reordering_mpdu_pool mpdu_blk_pool;
} RTMP_ADAPTER, *PRTMP_ADAPTER;
/* same start as FRAME_BA_REQ, as in the driver; Sequence is a field of the data frames only */
typedef struct {
	struct { USHORT Ver:2, Type:2, SubType:4, Rest:8; } FC;
	USHORT Duration;
	UCHAR Addr1[6], Addr2[6], Addr3[6];
	USHORT Frag:4, Sequence:12;
} HEADER_802_11;
typedef struct { USHORT ACKPolicy:1, MTID:1, Compressed:1, Rsv1:9, TID:4; } BAR_CONTROL, BA_CONTROL;
typedef union { struct { USHORT FragNum:4, StartSeq:12; } field; USHORT word; } BASEQ_CONTROL;
typedef struct {
	struct { USHORT Ver:2, Type:2, SubType:4, Rest:8; } FC;
	USHORT Duration;
	UCHAR Addr1[6], Addr2[6];
	BAR_CONTROL BARControl;
	BASEQ_CONTROL BAStartingSeq;
} FRAME_BA_REQ, *PFRAME_BA_REQ;
typedef struct {
	HEADER_802_11 *pHeader;
	PNDIS_PACKET pRxPacket;
	UCHAR *pData;
	UCHAR wcid, TID, OpMode;
	USHORT DataSize, MPDUtotalByteCnt;
	ULONG Flags;
} RX_BLK;

static RTMP_ADAPTER ad;
static ULONG now;
static int lock_depth, log_errors, wakes, dropped, torn;
/* packets are only numbers: what went up, in order */
static long up[1024];
static int nup;

/* network lock: the RX thread already has it, the MLME thread has to take it */
static int mlme, net_depth, net_taken;
static void (*on_splnet)(void);
static int splnet(void)
{
	void (*h)(void) = on_splnet;

	on_splnet = NULL;
	if (h)
		h();
	net_taken++;
	return net_depth++;
}
static void splx(int s) { net_depth = s; }

static void give(PNDIS_PACKET p)
{
	assert(!mlme || net_depth > 0);
	assert(nup < 1024);
	up[nup++] = (long)p;
}
static void hex_dump(const char *s, UCHAR *p, int n) { }
#define RELEASE_NDIS_PACKET(ad, p, s) (dropped++)
#define RTMP_SET_PACKET_WDEV(p, i)
#define RTMP_GET_PACKET_WDEV(p) 0
#define STATS_INC_RX_PACKETS(ad, i)
#define convert_reordering_packet_to_preAMSDU_or_802_3_packet conv
static void conv(RTMP_ADAPTER *pAd, RX_BLK *b, UCHAR w) { }
#define Announce_or_Forward_802_3_Packet(ad, p, w, m) give(p)
static void Announce_Reordering_Packet(RTMP_ADAPTER *pAd, struct reordering_mpdu *m) { give(m->pPacket); }
static void Indicate_AMSDU_Packet(RTMP_ADAPTER *pAd, RX_BLK *b, UCHAR w) { give(b->pRxPacket); }
static void Indicate_EAPOL_Packet(RTMP_ADAPTER *pAd, RX_BLK *b, UCHAR w) { give(b->pRxPacket); }
static void Indicate_Legacy_Packet(RTMP_ADAPTER *pAd, RX_BLK *b, UCHAR w) { give(b->pRxPacket); }
static void test_alloc_mem(void *ad, PUCHAR *p, size_t n) { *p = malloc(n); }
static void BARecSessionTearDown(RTMP_ADAPTER *pAd, UCHAR wcid, UCHAR tid, BOOLEAN passive) { torn++; }
static void RtmpOsRxThreadWake(RTMP_ADAPTER *pAd) { wakes++; }

static REPEATER_CLIENT_ENTRY rept;
static REPEATER_CLIENT_ENTRY *RTMPLookupRepeaterCliEntry(RTMP_ADAPTER *pAd, BOOLEAN real, PUCHAR a)
{
	return rept.CliEnable && MAC_ADDR_EQUAL(rept.CurrentAddress, a) ? &rept : NULL;
}
static MAC_TABLE_ENTRY *MacTableLookup(RTMP_ADAPTER *pAd, UCHAR *a)
{
	int i;

	for (i = 1; i < MAX_LEN_OF_MAC_TABLE; i++)
		if (!IS_ENTRY_NONE(&pAd->MacTab.Content[i]) && MAC_ADDR_EQUAL(pAd->MacTab.Content[i].Addr, a))
			return &pAd->MacTab.Content[i];
	return NULL;
}

#include "ba_reorder_gen.h"

#define PKT(wcid, tid, seq) (((long)(wcid) << 20) | ((long)(tid) << 16) | (seq))

static BA_REC_ENTRY *open_ba(int idx, int wcid, int tid)
{
	BA_REC_ENTRY *e = &ad.BATable.BARecEntry[idx];

	if (ad.MacTab.Content[wcid].EntryType == ENTRY_NONE)
		ad.MacTab.Content[wcid].EntryType = ENTRY_CLIENT;
	ad.MacTab.Content[wcid].wcid = wcid;
	ad.MacTab.Content[wcid].BARecWcidArray[tid] = idx;
	e->Wcid = wcid;
	e->TID = tid;
	e->BAWinSize = 64;
	e->LastIndSeq = RESET_RCV_SEQ;
	e->REC_BA_Status = Recipient_Accept;
	return e;
}

static void setup(void)
{
	free(ad.mpdu_blk_pool.mem);
	memset(&ad, 0, sizeof(ad));
	memset(&rept, 0, sizeof(rept));
	ad.chipCap.hif_type = HIF_MT;
	assert(ba_reordering_resource_init(&ad, MAX_REORDERING_MPDU_NUM));
	ba_timeout_due = FALSE;
	ba_timeout_frames = 0;
	nup = dropped = wakes = log_errors = torn = 0;
	now = 1000;
}

static void rx(int wcid, int tid, int seq, ULONG flags)
{
	HEADER_802_11 h;
	RX_BLK b;

	memset(&h, 0, sizeof(h));
	memset(&b, 0, sizeof(b));
	h.Sequence = seq;
	b.pHeader = &h;
	b.pRxPacket = (PNDIS_PACKET)PKT(wcid, tid, seq);
	b.wcid = wcid;
	b.TID = tid;
	b.DataSize = 1000;
	b.Flags = flags;
	int before = lock_depth;	/* not 0 when the MLME thread waits inside its own */

	Indicate_AMPDU_Packet(&ad, &b, 0);
	assert(lock_depth == before);
}

/* n rounds of 100 ms: timer thread, then the RX thread if it was woken */
static void rounds(int n)
{
	while (n--) {
		int before = wakes;

		now += 10;
		BaReorderTimeoutCheck(&ad);
		if (wakes != before)
			BaReorderTimeoutRun(&ad);
		assert(lock_depth == 0);
	}
}

static void expect(const long *want, int n)
{
	int i;

	assert(nup == n);
	for (i = 0; i < n; i++)
		assert(up[i] == want[i]);
}
#define EXPECT(...) do { long w[] = { __VA_ARGS__ }; expect(w, sizeof(w) / sizeof(w[0])); } while (0)
#define P(s) PKT(1, 0, s)

static void test_timeout(void)
{
	BA_REC_ENTRY *e;

	setup();
	e = open_ba(1, 1, 0);
	rx(1, 0, 10, 0);
	rounds(50);
	assert(wakes == 0);		/* nothing held: the RX thread is never woken */

	/* 11..15 lost, nothing else arrives: 16-18 go up in order, the whole gap at once */
	rx(1, 0, 18, 0);
	rx(1, 0, 16, 0);
	rx(1, 0, 17, 0);
	EXPECT(P(10));
	rounds(1);
	EXPECT(P(10));			/* not more than 100 ms yet */
	assert(BaReorderHeld(&ad) == 3);
	rounds(1);
	EXPECT(P(10), P(16), P(17), P(18));
	assert(BaReorderHeld(&ad) == 0 && e->LastIndSeq == 18 && BaReorderTimeoutFrames() == 3 && wakes == 2);
	/* the session goes on; a missing frame that turns up now is old */
	rx(1, 0, 19, 0);
	rx(1, 0, 12, 0);
	EXPECT(P(10), P(16), P(17), P(18), P(19));
	assert(dropped == 1);

	/* two gaps: one timeout each. Sequence wraparound and tick counter wraparound */
	setup();
	e = open_ba(1, 1, 0);
	now = (ULONG)-12;
	rx(1, 0, 4093, 0);
	rx(1, 0, 4095, 0);
	rx(1, 0, 0, 0);
	rx(1, 0, 2, 0);
	rounds(2);
	EXPECT(P(4093), P(4095), P(0));
	rounds(1);
	assert(nup == 3);
	rounds(1);
	EXPECT(P(4093), P(4095), P(0), P(2));
	assert(e->LastIndSeq == 2 && BaReorderHeld(&ad) == 0);
}

static void test_in_time(void)
{
	setup();
	open_ba(1, 1, 0);
	rx(1, 0, 10, 0);
	rx(1, 0, 12, 0);
	rx(1, 0, 13, fRX_AMSDU);
	rounds(1);
	rx(1, 0, 11, 0);
	EXPECT(P(10), P(11), P(12), P(13));
	rounds(20);
	EXPECT(P(10), P(11), P(12), P(13));
	assert(BaReorderTimeoutFrames() == 0 && BaReorderHeld(&ad) == 0 && dropped == 0);
	/* duplicate of a held frame: dropped, its block goes back */
	rx(1, 0, 15, 0);
	rx(1, 0, 15, 0);
	assert(dropped == 1 && BaReorderHeld(&ad) == 1);
}

static void test_many(void)
{
	setup();
	open_ba(1, 1, 0);
	open_ba(2, 1, 5);
	open_ba(131, 2, 0);
	rx(1, 0, 10, 0);
	rx(1, 5, 500, 0);
	rx(2, 0, 90, 0);
	rx(1, 0, 12, 0);
	rx(1, 5, 502, 0);
	nup = 0;
	now += 5;
	rx(2, 0, 92, 0);	/* 50 ms later than the others */
	now -= 5;
	rounds(2);
	EXPECT(PKT(1, 0, 12), PKT(1, 5, 502), PKT(2, 0, 92));
	/* a session with traffic does not wait for, or release, the others */
	nup = 0;
	rx(1, 0, 14, 0);
	rx(2, 0, 94, 0);
	rounds(1);
	rx(1, 0, 13, 0);
	EXPECT(PKT(1, 0, 13), PKT(1, 0, 14));
	rounds(1);
	EXPECT(PKT(1, 0, 13), PKT(1, 0, 14), PKT(2, 0, 94));
}

static void test_closed(void)
{
	BA_REC_ENTRY *e;

	/* closed with frames held: the release of the teardown, nothing left for the timer */
	setup();
	e = open_ba(1, 1, 0);
	rx(1, 0, 10, 0);
	rx(1, 0, 12, 0);
	BaReorderTimeoutCheck(&ad);
	assert(ba_timeout_due);
	ba_refresh_reordering_mpdus(&ad, e);
	e->REC_BA_Status = Recipient_NONE;
	ad.MacTab.Content[1].BARecWcidArray[0] = 0;
	now += 50;
	BaReorderTimeoutRun(&ad);
	EXPECT(P(10), P(12));
	assert(e->LastIndSeq == RESET_RCV_SEQ && BaReorderTimeoutFrames() == 0);

	/* a frame queued by the RX thread between that release and the end of the teardown */
	setup();
	e = open_ba(1, 1, 0);
	rx(1, 0, 10, 0);
	rx(1, 0, 12, 0);
	e->REC_BA_Status = Recipient_NONE;
	e->LastIndSeq = RESET_RCV_SEQ;
	ad.MacTab.Content[1].BARecWcidArray[0] = 0;
	rounds(2);
	EXPECT(P(10), P(12));
	assert(e->LastIndSeq == RESET_RCV_SEQ && BaReorderHeld(&ad) == 0);

	/* the interface is going down: the lists are left to ba_reordering_resource_release() */
	setup();
	open_ba(1, 1, 0);
	rx(1, 0, 10, 0);
	rx(1, 0, 12, 0);
	ad.Flags = fRTMP_ADAPTER_HALT_IN_PROGRESS;
	rounds(5);
	EXPECT(P(10));
}

static void rx_thread_first(void)
{
	mlme = 0;
	rx(1, 0, 11, 0);	/* fills the hole: the list is empty when the MLME thread goes on */
	mlme = 1;
}

/* sessions closed by the MLME thread: frames go up only under the network lock */
static void test_mlme(void)
{
	BA_REC_ENTRY *e;

	setup();
	e = open_ba(1, 1, 0);
	rx(1, 0, 10, 0);
	mlme = 1;
	net_taken = 0;
	ba_refresh_reordering_mpdus(&ad, e);
	assert(net_taken == 0);		/* nothing held: the lock, which can sleep, is not asked for */
	mlme = 0;

	rx(1, 0, 10, 0);
	rx(1, 0, 12, 0);
	rx(1, 0, 14, 0);
	mlme = 1;
	ba_refresh_reordering_mpdus(&ad, e);
	assert(net_taken == 1 && net_depth == 0 && lock_depth == 0);
	EXPECT(P(10), P(10), P(12), P(14));
	mlme = 0;

	/* while it waits for the lock, the RX thread that has it empties the list */
	setup();
	e = open_ba(1, 1, 0);
	rx(1, 0, 10, 0);
	rx(1, 0, 12, 0);
	mlme = 1;
	on_splnet = rx_thread_first;
	ba_refresh_reordering_mpdus(&ad, e);
	mlme = 0;
	EXPECT(P(10), P(11), P(12));
	assert(BaReorderHeld(&ad) == 0 && e->LastIndSeq == RESET_RCV_SEQ && net_depth == 0 && lock_depth == 0);
}

static void test_blocks(void)
{
	BA_REC_ENTRY *e;
	int i;

	/* EAPOL out of order: up at once, no block lost, whatever the number */
	setup();
	e = open_ba(1, 1, 0);
	rx(1, 0, 0, 0);
	for (i = 1; i <= 600; i++)
		rx(1, 0, i * 2, fRX_EAP);
	assert(nup == 601 && BaReorderHeld(&ad) == 0 && log_errors == 0);
	/* the frames before it go first */
	setup();
	e = open_ba(1, 1, 0);
	rx(1, 0, 10, 0);
	rx(1, 0, 12, 0);
	rx(1, 0, 14, fRX_EAP);
	EXPECT(P(10), P(12), P(14));
	assert(e->LastIndSeq == 14 && BaReorderHeld(&ad) == 0);

	/* no block left: the frame goes up without waiting, one error line, and nothing is freed twice */
	setup();
	e = open_ba(1, 1, 0);
	rx(1, 0, 10, 0);
	ad.mpdu_blk_pool.freelist.qlen = 0;
	rx(1, 0, 12, 0);
	EXPECT(P(10), P(12));
	assert(log_errors == 1 && ad.mpdu_blk_pool.freelist.qlen == 0 && e->LastIndSeq == 12);
}

static const UCHAR ROUTER[6] = { 2, 0, 0, 0, 0, 1 }, CLI[6] = { 2, 0, 0, 0, 0, 2 }, OWN[6] = { 2, 0, 0, 0, 0, 3 };

static void bar(int wcid, const UCHAR *to, int seq, int size)
{
	FRAME_BA_REQ f;
	RX_BLK b;

	memset(&f, 0, sizeof(f));
	memset(&b, 0, sizeof(b));
	f.FC.SubType = SUBTYPE_BLOCK_ACK_REQ;
	memcpy(f.Addr1, to, 6);
	memcpy(f.Addr2, ROUTER, 6);
	f.BARControl.Compressed = 1;
	f.BAStartingSeq.field.StartSeq = seq;
	b.pHeader = (HEADER_802_11 *)&f;
	b.wcid = wcid;
	b.MPDUtotalByteCnt = size;
	dev_rx_ctrl_frm(&ad, &b);
	assert(lock_depth == 0);
}

static void bar_setup(void)
{
	setup();
	ad.ApCfg.bMACRepeaterEn = TRUE;
	/* the uplink itself and one repeater client, both with the router's address */
	ad.MacTab.Content[1].EntryType = ad.MacTab.Content[5].EntryType = ENTRY_APCLI;
	memcpy(ad.MacTab.Content[1].Addr, ROUTER, 6);
	memcpy(ad.MacTab.Content[5].Addr, ROUTER, 6);
	ad.MacTab.Content[5].bReptCli = TRUE;
	ad.MacTab.Content[5].MatchReptCliIdx = 3;
	rept.CliEnable = rept.CliValid = TRUE;
	rept.MatchLinkIdx = 3;
	rept.MacTabWCID = 5;
	memcpy(rept.CurrentAddress, CLI, 6);
	open_ba(1, 1, 0);
	open_ba(2, 5, 0);
	rx(1, 0, 10, 0);
	rx(1, 0, 12, 0);
	rx(5, 0, 10, 0);
	rx(5, 0, 12, 0);
	nup = 0;
}

static void test_bar(void)
{
	int i;

	assert(sizeof(FRAME_BA_REQ) == 20);
	/* without WCID, for the client: its session, not the one of the uplink */
	bar_setup();
	bar(RESERVED_WCID, CLI, 13, 20);
	EXPECT(PKT(5, 0, 12));
	assert(ad.BATable.BARecEntry[2].LastIndSeq == 12 && BaReorderHeld(&ad) == 1 && torn == 0);
	/* without WCID, for the unit itself */
	bar(RESERVED_WCID, OWN, 13, 20);
	EXPECT(PKT(5, 0, 12), PKT(1, 0, 12));
	/* with the WCID of the hardware: used as it is */
	bar_setup();
	bar(5, CLI, 13, 20);
	EXPECT(PKT(5, 0, 12));
	/* entries that are not the one of the client any more: ignored, the timeout does the rest */
	for (i = 0; i < 6; i++) {
		bar_setup();
		if (i == 0) rept.MacTabWCID = 0;
		if (i == 1) rept.MacTabWCID = MAX_LEN_OF_MAC_TABLE;
		if (i == 2) ad.MacTab.Content[5].EntryType = ENTRY_CLIENT;
		if (i == 3) ad.MacTab.Content[5].bReptCli = FALSE;
		if (i == 4) ad.MacTab.Content[5].MatchReptCliIdx = 4;
		if (i == 5) ad.MacTab.Content[5].Addr[5] ^= 0x80;
		bar(RESERVED_WCID, CLI, 13, 20);
		assert(nup == 0 && BaReorderHeld(&ad) == 2);
		rounds(2);
		assert(nup == 2 && BaReorderHeld(&ad) == 0);
	}
	/* the start of the BAR is held, with others behind it: all go up, no hole is left before them.
	 * The same across the sequence wraparound */
	for (i = 0; i < 2; i++) {
		int s = i ? 4094 : 10, k;

		setup();
		open_ba(1, 1, 0);
		rx(1, 0, (s - 1) & MAXSEQ, 0);
		for (k = 1; k <= 5; k++)
			rx(1, 0, (s + k) & MAXSEQ, 0);
		assert(nup == 1 && BaReorderHeld(&ad) == 5);
		bar(1, CLI, (s + 1) & MAXSEQ, 20);
		rx(1, 0, (s + 6) & MAXSEQ, 0);
		EXPECT(P((s - 1) & MAXSEQ), P((s + 1) & MAXSEQ), P((s + 2) & MAXSEQ), P((s + 3) & MAXSEQ), P((s + 4) & MAXSEQ), P((s + 5) & MAXSEQ), P((s + 6) & MAXSEQ));
		assert(BaReorderHeld(&ad) == 0 && dropped == 1);	/* the BAR itself */
	}
	/* wrong length: ignored */
	bar_setup();
	bar(RESERVED_WCID, CLI, 13, 24);
	assert(nup == 0);
}

int main(void)
{
	test_timeout();
	test_in_time();
	test_many();
	test_closed();
	test_mlme();
	test_blocks();
	test_bar();
	puts("PASS: receive reordering (timeout without traffic, gaps, sessions, EAPOL, no blocks, BAR of a repeater client)");
	return 0;
}
