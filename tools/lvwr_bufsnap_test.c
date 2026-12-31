/*
 * Host test of include/lvwr_bufsnap.h (trip levels, the reading kept, the rest, the line) and of
 * the code around it: the driver and Ethernet counts and the supervision that prints them.
 * The *.inc files are cut from the firmware sources by tools/test_wifi_ui.py, which builds it.
 */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <lvwr_bufsnap.h>

/* ---- driver: reduced structures with the field names of the real ones ---- */
#define UAPSD_SUPPORT
#define DOT11_N_SUPPORT
#define MT_MAC
#define MAX_LEN_OF_MAC_TABLE		8
#define MAX_LEN_OF_TR_TABLE			11
#define WMM_QUE_NUM					4
#define WMM_NUM_OF_AC				4
#define NUM_OF_TX_RING				5
#define TX_RING_SIZE				64
#define RX_RING_SIZE				64
#define RX1_RING_SIZE				64
#define LVWR_SWQ_QUEUES				4
#define PWR_SAVE					1
#define fRTMP_ADAPTER_START_UP		1
#define ENTRY_CLIENT				1
#define ENTRY_APCLI					2
#define IS_ENTRY_CLIENT(e)			((e)->EntryType == ENTRY_CLIENT)
#define IS_ENTRY_APCLI(e)			((e)->EntryType == ENTRY_APCLI)
#define RTMP_TEST_FLAG(p, f)		((p)->Flags & (f))
#define RTMP_OS_NETDEV_GET_PRIV(d)	((RTMP_ADAPTER *)(d))
#define NdisZeroMemory(p, n)		memset(p, 0, n)

typedef void *PNET_DEV;
typedef struct { unsigned int Number; } QUEUE_HEADER;
typedef struct { QUEUE_HEADER tx_queue[WMM_QUE_NUM], ps_queue; int PsMode; } STA_TR_ENTRY;
typedef struct {
	int EntryType;
	QUEUE_HEADER UAPSDQueue[WMM_NUM_OF_AC];
	void *pUAPSDEOSPFrame;
} MAC_TABLE_ENTRY;
struct tx_ring { unsigned int TxCpuIdx, TxSwFreeIdx; };
typedef struct {
	int Flags;
	struct {
		int BssidNum;
		struct { struct { unsigned int tr_tb_idx; } wdev; } MBSSID[3];
	} ApCfg;
	struct {
		MAC_TABLE_ENTRY Content[MAX_LEN_OF_MAC_TABLE];
		STA_TR_ENTRY tr_entry[MAX_LEN_OF_TR_TABLE];
	} MacTab;
	struct tx_ring TxRing[4], TxBmcRing;
	struct { unsigned int used[LVWR_SWQ_QUEUES]; } lvwr_swq;
	QUEUE_HEADER TxSwQueue[NUM_OF_TX_RING];
} RTMP_ADAPTER;

static unsigned int BaReorderHeld(RTMP_ADAPTER *pAd) { (void)pAd; return 21; }

#include "bufsnap_struct.inc"
#include "bufsnap_drv.inc"

/* ---- Ethernet ---- */
#define NUM_RX_DESC					64
#define CYGPKG_DEVS_ETH_MIPS_RA305X_ETH0
#define CYGPKG_DEVS_ETH_MIPS_RA305X_ETH1
struct eth_sc { struct { struct { struct { int ifq_len; } if_snd; } ac_if; } sc_arpcom; };
static struct eth_sc ra305x_eth_sc0, ra305x_eth_sc1;
static struct { struct { int num_txd, num_freetxd; } tx0; } eth, *pra305x;

#include "bufsnap_eth.inc"

/* ---- supervision ---- */
static unsigned long now;
static int locked, printed;
static char out[LVWR_SNAP_LINE + 2];
static void (*take_cb)(unsigned int, unsigned int, unsigned int);

static unsigned long uptime_s(void) { return now; }
static void cyg_scheduler_lock(void) { locked++; }
static void cyg_scheduler_unlock(void) { locked--; }
unsigned int net_ipq_len(void) { return 6; }
void lvwr_bufsnap_start(void (*take)(unsigned int, unsigned int, unsigned int)) { take_cb = take; }
#define diag_printf(...)	(printed++, snprintf(out, sizeof(out), __VA_ARGS__))

#include "bufsnap_health.inc"

static RTMP_ADAPTER ad;

static void round_at(unsigned long t)
{
	now = t;
	health_bufsnap(&ad, t);
	assert(!locked);
}

static void take_at(unsigned long t, unsigned int cl, unsigned int episode)
{
	now = t;
	take_cb(cl, 1000, episode);
}

static void glue_test(void)
{
	struct wifi_ui_bufhold h;
	int i, before;

	/* radio not started: nothing read */
	assert(!wifi_ui_get_bufhold(NULL, &h));
	assert(!wifi_ui_get_bufhold(&ad, &h));
	ad.Flags = fRTMP_ADAPTER_START_UP;

	ad.ApCfg.BssidNum = 3;
	for (i = 0; i < 3; i++) {	/* group of ra0, ra1, ra2 */
		ad.ApCfg.MBSSID[i].wdev.tr_tb_idx = MAX_LEN_OF_MAC_TABLE + i;
		ad.MacTab.tr_entry[MAX_LEN_OF_MAC_TABLE + i].tx_queue[0].Number = 11 + i;
	}
	ad.MacTab.Content[1].EntryType = ENTRY_CLIENT;		/* awake */
	ad.MacTab.tr_entry[1].tx_queue[1].Number = 3;
	ad.MacTab.Content[2].EntryType = ENTRY_CLIENT;		/* asleep, legacy power save */
	ad.MacTab.tr_entry[2].PsMode = PWR_SAVE;
	ad.MacTab.tr_entry[2].ps_queue.Number = 2;
	ad.MacTab.tr_entry[2].tx_queue[0].Number = 1;
	ad.MacTab.Content[3].EntryType = ENTRY_CLIENT;		/* asleep, everything in U-APSD */
	ad.MacTab.tr_entry[3].PsMode = PWR_SAVE;
	ad.MacTab.Content[3].UAPSDQueue[0].Number = 4;
	ad.MacTab.Content[3].UAPSDQueue[3].Number = 5;
	ad.MacTab.Content[3].pUAPSDEOSPFrame = &ad;
	ad.MacTab.Content[4].EntryType = ENTRY_APCLI;
	ad.MacTab.tr_entry[4].tx_queue[2].Number = 7;
	ad.TxSwQueue[1].Number = 2;
	ad.TxRing[0].TxCpuIdx = 2;
	ad.TxRing[0].TxSwFreeIdx = 62;
	ad.TxBmcRing.TxCpuIdx = 5;
	for (i = 0; i < 4; i++)
		ad.lvwr_swq.used[i] = i + 1;
	assert(wifi_ui_get_bufhold(&ad, &h));
	assert(h.rx_ring == 128 && h.reorder == 21);
	assert(h.group[0] == 11 && h.group[1] == 12 && h.group[2] == 13);
	assert(h.asleep == 13 && h.asleep_max == 10);
	assert(h.uplink == 7 && h.awake == 5 && h.radio == 9);
	assert(h.fifo[0] == 1 && h.fifo[3] == 4);

	eth.tx0.num_txd = 128;
	eth.tx0.num_freetxd = 108;
	ra305x_eth_sc0.sc_arpcom.ac_if.if_snd.ifq_len = 8;
	ra305x_eth_sc1.sc_arpcom.ac_if.if_snd.ifq_len = 9;
	pra305x = (void *)&eth;

	/* first round arms; a fresh reading waits, then is printed once */
	round_at(30);
	assert(take_cb != NULL && !printed);
	take_at(40, 480, 1);
	round_at(44);
	assert(!printed);
	round_at(60);
	assert(printed == 1);
	assert(!strcmp(out, "health: net buffers holders: 20 s ago, 480 clusters, 1000 headers; rx rings 192, "
		"reorder 21, group 11/12/13, asleep 13 (max 10), uplink 7, awake 5, radio ring 9, ipintrq 6, "
		"other 191; fifo BE/BK/VI/VO 1/2/3/4, eth ring 20, eth0/1 snd 8/9\n"));
	take_at(70, 600, 1);	/* printed episode: nothing more */
	round_at(150);
	assert(printed == 1);

	/* a round in the middle of the climb does not spend the line */
	take_at(200, 480, 2);
	round_at(201);
	take_at(202, 540, 2);
	round_at(230);
	assert(printed == 2 && strstr(out, "28 s ago, 540 clusters"));

	/* a lower episode does not replace the one waiting */
	take_at(300, 570, 3);
	take_at(302, 500, 4);
	round_at(330);
	assert(printed == 3 && strstr(out, "570 clusters"));

	/* radio stopped: only the other counts */
	ad.Flags = 0;
	take_at(400, 480, 5);
	round_at(430);
	assert(printed == 4 && strstr(out, "rx rings 64, reorder 0, group 0/0/0, asleep 0"));

	/* 20 lines since start */
	before = printed;
	for (i = 0; i < 25; i++) {
		take_at(1000 + 100 * i, 480, 6 + i);
		round_at(1030 + 100 * i);
	}
	assert(before == 4 && printed == LVWR_SNAP_LINES);
}

int main(void)
{
	unsigned int trip = LVWR_SNAP_OFF, rearm = 0, ep = 0;
	struct lvwr_bufsnap s;
	char line[LVWR_SNAP_LINE];
	int n;

	/* not started, or pool unknown: nothing */
	assert(!lvwr_snap_on_alloc(600, 600, &trip, &rearm, &ep));
	trip = 0;
	assert(!lvwr_snap_on_alloc(0, 0, &trip, &rearm, &ep));

	/* 80%: 479 no, 480 yes */
	trip = lvwr_snap_level(600, LVWR_SNAP_HIGH_PCT);
	assert(trip == 480);
	assert(!lvwr_snap_on_alloc(479, 600, &trip, &rearm, &ep));
	assert(lvwr_snap_on_alloc(480, 600, &trip, &rearm, &ep));
	assert(ep == 1 && rearm == 360 && trip == 510);
	/* again only 5 points higher, same episode */
	assert(!lvwr_snap_on_alloc(509, 600, &trip, &rearm, &ep));
	assert(lvwr_snap_on_alloc(510, 600, &trip, &rearm, &ep));
	assert(ep == 1 && trip == 540);
	/* re-armed only below 60% */
	lvwr_snap_on_free(360, 600, &trip, &rearm);
	assert(trip == 540 && rearm == 360);
	assert(!lvwr_snap_on_alloc(480, 600, &trip, &rearm, &ep));
	lvwr_snap_on_free(359, 600, &trip, &rearm);
	assert(trip == 480 && rearm == 0);
	assert(lvwr_snap_on_alloc(480, 600, &trip, &rearm, &ep));
	assert(ep == 2);

	/* the highest reading is kept; a printed episode gets no second one */
	memset(&s, 0, sizeof(s));
	assert(lvwr_snap_keep(&s, 480, 1, 0));
	s.valid = 1;
	s.cl = 540;
	assert(!lvwr_snap_keep(&s, 510, 2, 0));
	assert(lvwr_snap_keep(&s, 570, 2, 0));
	s.valid = 0;
	assert(lvwr_snap_keep(&s, 480, 3, 2));
	assert(!lvwr_snap_keep(&s, 600, 2, 2));

	/* rest: what nothing explains, never negative */
	memset(&s, 0, sizeof(s));
	assert(lvwr_snap_other(&s) == 0);
	s.cl = 500;
	s.rx = 192;
	s.reorder = 100;
	s.group[0] = 10;
	s.group[1] = 11;
	s.group[2] = 12;
	s.asleep = 20;
	s.asleep_max = 20;
	s.uplink = 30;
	s.awake = 5;
	s.radio = 40;
	s.ipq = 7;
	s.fifo[0] = 128;	/* not subtracted */
	s.eth_ring = 100;
	s.eth_snd[0] = 100;
	assert(lvwr_snap_other(&s) == 500 - 427);
	s.reorder = ~0u;
	s.awake = ~0u;
	assert(lvwr_snap_other(&s) == 0);
	s.cl = 0;
	assert(lvwr_snap_other(&s) == 0);

	/* one line a minute, 20 since start */
	assert(lvwr_snap_due(5, 0, 0));
	assert(!lvwr_snap_due(159, 100, 1));
	assert(lvwr_snap_due(160, 100, 1));
	assert(lvwr_snap_due(10000, 100, 19));
	assert(!lvwr_snap_due(10000, 100, 20));

	/* extreme values fit */
	memset(&s, 0xff, sizeof(s));
	s.at = 0;
	s.rx = s.reorder = s.group[0] = s.group[1] = s.group[2] = 0;
	s.asleep = s.uplink = s.awake = s.radio = s.ipq = 0;
	n = lvwr_snap_format(line, sizeof(line), &s, ~0ul);
	assert(n > 0 && n < LVWR_SNAP_LINE);
	memset(&s, 0xff, sizeof(s));
	s.at = 0;
	n = lvwr_snap_format(line, sizeof(line), &s, ~0ul);
	assert(n > 0 && n < LVWR_SNAP_LINE);

	memset(&s, 0, sizeof(s));
	s.at = 100;
	s.cl = 512;
	s.rx = 192;
	s.reorder = 200;
	lvwr_snap_format(line, sizeof(line), &s, 112);
	assert(!strncmp(line, "health: net buffers holders: 12 s ago, 512 clusters,", 52));
	assert(strstr(line, "reorder 200,") && strstr(line, "other 120;"));

	glue_test();

	printf("PASS lvwr_bufsnap\n");
	return 0;
}
