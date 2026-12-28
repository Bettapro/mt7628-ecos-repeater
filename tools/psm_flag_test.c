/* fAnyStationInPsm, which holds broadcast and multicast for the DTIM: raised when a client goes
 * to sleep (common/mt_ps.c), recomputed once a second and the held frames sent when nobody
 * sleeps (ap/ap.c). The code under test is cut from the driver. */
#include <assert.h>
#include <stdio.h>
#include <string.h>

typedef unsigned char UCHAR, BOOLEAN;
typedef unsigned int UINT;
typedef unsigned long ULONG;
typedef int INT;
typedef void VOID;
#define TRUE 1
#define FALSE 0
#define MT_MAC

#define MTWF_LOG(a, b, c, d)
#define PWR_ACTIVE 0
#define PWR_SAVE 1
#define SST_NOT_ASSOC 0
#define SST_ASSOC 2
#define ENTRY_NONE 0
#define ENTRY_CLIENT 1
#define ENTRY_APCLI 2
#define IS_ENTRY_CLIENT(x) ((x)->EntryType == ENTRY_CLIENT)
#define IS_ENTRY_WDS(x) 0
#define APPS_RETRIEVE_IDLE 0
#define APPS_RETRIEVE_DONE 4
#define MAX_LEN_OF_MAC_TABLE 8
#define MAX_PACKETS_IN_MCAST_PS_QUEUE 32
#define NUM_OF_TX_RING 4
#define QID_AC_BE 0
#define HIF_MT 1

static int locked;
#define RTMP_IRQ_LOCK(lock, flags) { flags = 0; assert(!locked); locked = 1; }
#define RTMP_IRQ_UNLOCK(lock, flags) { assert(locked); locked = 0; }

typedef struct { UCHAR EntryType, PsMode, Sst; UINT PsmPktCount, NoDataIdleCount; } MAC_TABLE_ENTRY;
typedef struct { void *Head; UINT Number; } QUEUE_HEADER;
typedef struct { UCHAR PsMode, ps_state; QUEUE_HEADER tx_queue[4]; } STA_TR_ENTRY;
typedef struct { struct { UCHAR tr_tb_idx; } wdev; } BSS_STRUCT;
typedef struct {
	MAC_TABLE_ENTRY Content[MAX_LEN_OF_MAC_TABLE];
	STA_TR_ENTRY tr_entry[MAX_LEN_OF_MAC_TABLE];
	BOOLEAN fAnyStationInPsm;
} MAC_TABLE;
typedef struct {
	MAC_TABLE MacTab;
	struct { int hif_type; } chipCap;
	struct { UINT BssidNum; BSS_STRUCT MBSSID[2]; } ApCfg;
	int irq_lock;
} RTMP_ADAPTER;

static void MtHandleRxPsPoll(RTMP_ADAPTER *pAd, UCHAR *pAddr, UCHAR wcid, BOOLEAN active) {}

static UINT sent[MAX_LEN_OF_MAC_TABLE];
static void RTMPDeQueuePacket(RTMP_ADAPTER *pAd, BOOLEAN irq, UINT qidx, UCHAR wcid, UINT count)
{
	QUEUE_HEADER *q = &pAd->MacTab.tr_entry[wcid].tx_queue[QID_AC_BE];

	assert(!locked && count <= q->Number);
	sent[wcid] += count;
	q->Number -= count;
	if (!q->Number)
		q->Head = NULL;
}

/* IMPLEMENTATION */

/* the two steps that MacTableMaintenance() runs on the flag */
static void periodic(RTMP_ADAPTER *pAd)
{
	MAC_TABLE *pMacTable = &pAd->MacTab;

	lvwr_psm_refresh(pAd, 1);
	/* DRAIN */
}

static RTMP_ADAPTER ad;
#define FLAG ad.MacTab.fAnyStationInPsm

static void sleep_wake(UCHAR wcid, UCHAR psm)
{
	UCHAR addr[6] = { 0 };

	MtPsIndicate(&ad, addr, wcid, psm);
}

static void hold(UCHAR wcid, UINT frames)
{
	ad.MacTab.tr_entry[wcid].tx_queue[QID_AC_BE].Head = &ad;
	ad.MacTab.tr_entry[wcid].tx_queue[QID_AC_BE].Number = frames;
}

static void reset(void)
{
	int i;

	memset(&ad, 0, sizeof(ad));
	memset(sent, 0, sizeof(sent));
	ad.chipCap.hif_type = HIF_MT;
	/* two networks, their broadcast entries at 6 and 7; clients at 1..3, uplink at 4 */
	ad.ApCfg.BssidNum = 2;
	ad.ApCfg.MBSSID[0].wdev.tr_tb_idx = 6;
	ad.ApCfg.MBSSID[1].wdev.tr_tb_idx = 7;
	for (i = 1; i <= 3; i++)
	{
		ad.MacTab.Content[i].EntryType = ENTRY_CLIENT;
		ad.MacTab.Content[i].Sst = SST_ASSOC;
	}
	ad.MacTab.Content[4].EntryType = ENTRY_APCLI;
	ad.MacTab.Content[4].Sst = SST_ASSOC;
}

int main(void)
{
	/* a client falls asleep between two passes: held from that moment */
	reset();
	periodic(&ad);
	assert(!FLAG);
	sleep_wake(1, PWR_SAVE);
	assert(FLAG);
	periodic(&ad);
	assert(FLAG);

	/* the last one wakes up: the flag drops at the next pass and both networks are emptied */
	hold(6, 3);
	hold(7, 40);
	periodic(&ad);
	assert(FLAG && !sent[6] && !sent[7]);
	sleep_wake(1, PWR_ACTIVE);
	periodic(&ad);
	assert(!FLAG && sent[6] == 3 && sent[7] == MAX_PACKETS_IN_MCAST_PS_QUEUE);
	periodic(&ad);
	assert(sent[7] == 40);

	/* asleep and awake again within one pass: what was held in between is not left behind */
	reset();
	sleep_wake(1, PWR_SAVE);
	hold(6, 2);
	sleep_wake(1, PWR_ACTIVE);
	periodic(&ad);
	assert(!FLAG && sent[6] == 2);

	/* disconnected while asleep (the entry is cleared) */
	reset();
	sleep_wake(1, PWR_SAVE);
	hold(6, 2);
	memset(&ad.MacTab.Content[1], 0, sizeof(ad.MacTab.Content[1]));
	periodic(&ad);
	assert(!FLAG && sent[6] == 2);

	/* several clients: held while any of them sleeps */
	reset();
	sleep_wake(1, PWR_SAVE);
	sleep_wake(3, PWR_SAVE);
	sleep_wake(2, PWR_ACTIVE);
	assert(FLAG);
	sleep_wake(1, PWR_ACTIVE);
	periodic(&ad);
	assert(FLAG);
	sleep_wake(3, PWR_ACTIVE);
	periodic(&ad);
	assert(!FLAG);

	/* the uplink, a client not associated and an index out of range do not count */
	reset();
	sleep_wake(4, PWR_SAVE);
	assert(!FLAG);
	periodic(&ad);
	assert(!FLAG);
	ad.MacTab.Content[2].Sst = SST_NOT_ASSOC;
	sleep_wake(2, PWR_SAVE);
	sleep_wake(MAX_LEN_OF_MAC_TABLE, PWR_SAVE);
	assert(!FLAG);

	puts("psm flag tests: PASS");
	return 0;
}
