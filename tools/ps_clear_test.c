/* Host test for the "PS clear" command of the Wi-Fi driver (mcu/andes_mt.c, mcu/andes_core.c):
 * only a client still waiting for it is moved, whether the answer is repeated or late, no clear
 * reaches the firmware in the middle of a new retrieve, and an unanswered one is not sent again
 * from inside the send. tools/test_wifi_ui.py cuts AndesSendCmdMsg, CmdPsClearRsp and
 * CmdPsClearReq and pastes them at IMPLEMENTATION. */
#include <assert.h>
#include <stdio.h>
#include <string.h>

#define MT_PS
#define VOID void
#define TRUE 1
#define FALSE 0
typedef int INT32;
typedef unsigned short UINT16;
typedef unsigned int UINT32;
typedef unsigned char UCHAR, BOOLEAN;

#define MAX_LEN_OF_MAC_TABLE 8
#define NUM_OF_TX_RING 4
#define PWR_ACTIVE 0
#define PWR_SAVE 1
#define QID_AC_BE 0
/* rtmp_def.h */
#define APPS_RETRIEVE_IDLE 0
#define APPS_RETRIEVE_CR_PADDING 1
#define APPS_RETRIEVE_START_PS 2
#define APPS_RETRIEVE_GOING 3
#define APPS_RETRIEVE_WAIT_EVENT 4
#define APPS_RETRIEVE_DONE 5

#define MTWF_LOG(...) ((void)0)
#define le2cpu32(v) (v)
#define cpu2le32(v) (v)
#define NdisZeroMemory(d, n) memset(d, 0, n)
#define NDIS_STATUS_RESOURCES 1

typedef struct { UCHAR Addr[6]; } MAC_TABLE_ENTRY;
typedef struct { unsigned Number; } QUEUE_HEADER;
typedef struct {
	UCHAR ps_state, PsMode, token_enq_all_fail;
	QUEUE_HEADER ps_queue, tx_queue[NUM_OF_TX_RING];
	unsigned TokenCount[NUM_OF_TX_RING];
} STA_TR_ENTRY;
typedef struct {
	struct { MAC_TABLE_ENTRY Content[MAX_LEN_OF_MAC_TABLE]; STA_TR_ENTRY tr_entry[MAX_LEN_OF_MAC_TABLE]; } MacTab;
	struct MCU_CTRL { int txq, rxq, kickq, ackq, tx_doneq, rx_doneq, flags; } MCUCtrl;
} RTMP_ADAPTER;

struct cmd_msg;
typedef void (*MSG_RSP_HANDLER)(struct cmd_msg *, char *, UINT16);
enum cmd_msg_state { tx_start, tx_retransmit, wait_cmd_out_and_ack, wait_ack, tx_kickout_fail, tx_timeout_fail, tx_done };
struct cmd_msg {
	void *priv;
	UINT32 wcid;
	BOOLEAN need_wait, need_retransmit;
	int cmd_type, ext_cmd_type, retransmit_times, seq, timeout, ack_done;
	enum cmd_msg_state state;
};
typedef RTMP_ADAPTER *PRTMP_ADAPTER;
#define CMD_MSG_TIMEOUT 3000
#define MCU_INIT 0
#define NDIS_STATUS_SUCCESS 0
#define NDIS_STATUS_FAILURE 1
#define OS_TEST_BIT(bit, flags) 1
#define RTMP_TEST_FLAG(a, flag) ((flag) == fRTMP_ADAPTER_MCU_SEND_IN_BAND_CMD)
#define fRTMP_ADAPTER_MCU_SEND_IN_BAND_CMD 1
#define fRTMP_ADAPTER_NIC_NOT_EXIST 2
#define fRTMP_ADAPTER_SUSPEND 3
#define in_interrupt() 0
#define RTMP_OS_EXIT_COMPLETION(c) ((void)0)
#define RTMP_OS_INIT_COMPLETION(c) ((void)0)
typedef struct _CMD_AP_PS_CLEAR_STRUC_T { UINT32 u4WlanIdx, u4Status; } *P_CMD_AP_PS_CLEAR_STRUC_T;

#define EXT_CID 0
#define CMD_QUERY 0
#define EXT_CMD_PWR_SAVING 5
#define EXT_CMD_PS_RETRIEVE_START 6
#define P1_Q0 0

static RTMP_ADAPTER ad;
static struct cmd_msg message;
static int sent, polled, moved, mute;		/* mute: the firmware does not answer */

static struct cmd_msg *AndesAllocCmdMsg(RTMP_ADAPTER *a, unsigned len) { (void)len; message.priv = a; return &message; }
static void AndesInitCmdMsg(struct cmd_msg *m, int q, int type, int query, int ext, int wait, int timeout,
	int retransmit, int rsp, int len, char *payload, MSG_RSP_HANDLER handler)
{
	(void)q; (void)query; (void)timeout; (void)retransmit; (void)rsp; (void)len; (void)payload; (void)handler;
	m->cmd_type = type;
	m->ext_cmd_type = ext;
	m->need_wait = wait;
	m->need_retransmit = 0;	/* as AndesInitCmdMsg of the driver */
	m->retransmit_times = 0;
	m->state = tx_start;
}
static void AndesAppendCmdMsg(struct cmd_msg *m, char *data, unsigned len) { (void)m; (void)data; (void)len; }
static int AndesDequeueAndKickOutCmdMsgs(RTMP_ADAPTER *a) { (void)a; assert(++sent < 20); return NDIS_STATUS_SUCCESS; }
static int AndesWaitForCompleteTimeout(struct cmd_msg *m, long t) { (void)m; (void)t; return !mute; }
static void AndesQueueTailCmdMsg(int *list, struct cmd_msg *m, enum cmd_msg_state s) { (void)list; m->state = s; }
static void AndesQueueHeadCmdMsg(int *list, struct cmd_msg *m, enum cmd_msg_state s) { (void)list; m->state = s; }
static void AndesUnlinkCmdMsg(struct cmd_msg *m, int *list) { (void)m; (void)list; }
static void AndesIncErrorCount(struct MCU_CTRL *c, int type) { (void)c; (void)type; }
#define error_tx_timeout_fail 0
static void AndesFreeCmdMsg(struct cmd_msg *m) { (void)m; }
static void AndesForceFreeCmdMsg(struct cmd_msg *m) { (void)m; }
static void MtPsSendToken(RTMP_ADAPTER *a, UINT32 wcid) { (void)a; (void)wcid; }
INT32 CmdPsClearReq(RTMP_ADAPTER *ad, UINT32 wlanidx, BOOLEAN p_wait);
static void MtEnqTxSwqFromPsQueue(RTMP_ADAPTER *a, unsigned q, STA_TR_ENTRY *t)
{
	(void)a;
	moved += t->ps_queue.Number;
	t->tx_queue[q].Number += t->ps_queue.Number;
	t->ps_queue.Number = 0;
}
static void MtHandleRxPsPoll(RTMP_ADAPTER *a, UCHAR *addr, unsigned wcid, int active) { (void)a; (void)addr; (void)wcid; (void)active; polled++; }

/* IMPLEMENTATION */

#define TR (ad.MacTab.tr_entry[1])

static void client(int state, int mode, int all_fail, int queued)
{
	memset(&ad, 0, sizeof ad);
	TR.ps_state = state;
	TR.PsMode = mode;
	TR.token_enq_all_fail = all_fail;
	TR.ps_queue.Number = queued;
	sent = polled = moved = 0;
}

static void answer(UINT32 wcid)
{
	struct _CMD_AP_PS_CLEAR_STRUC_T event = { wcid, 0 };

	message.priv = &ad;
	CmdPsClearRsp(&message, (char *)&event, sizeof event);
}

int main(void)
{
	static const int cycle[] = { APPS_RETRIEVE_CR_PADDING, APPS_RETRIEVE_START_PS, APPS_RETRIEVE_GOING };
	static const int other[] = { APPS_RETRIEVE_IDLE, APPS_RETRIEVE_DONE };
	unsigned i, mode;

	/* the answer waited for: still asleep, then awake; with the packets no token could carry */
	client(APPS_RETRIEVE_WAIT_EVENT, PWR_SAVE, TRUE, 3);
	answer(1);
	assert(TR.ps_state == APPS_RETRIEVE_DONE && moved == 3 && TR.TokenCount[0] == 3 && !TR.token_enq_all_fail && !polled);
	client(APPS_RETRIEVE_WAIT_EVENT, PWR_ACTIVE, FALSE, 0);
	answer(1);
	assert(TR.ps_state == APPS_RETRIEVE_IDLE && polled == 1);

	/* repeated or late: a retrieve started meanwhile, or a new client, is left alone */
	for (mode = PWR_ACTIVE; mode <= PWR_SAVE; mode++) {
		for (i = 0; i < sizeof cycle / sizeof cycle[0]; i++) {
			client(cycle[i], mode, TRUE, 2);
			answer(1);
			assert(TR.ps_state == cycle[i] && TR.ps_queue.Number == 2 && TR.token_enq_all_fail && !moved && !polled);
		}
		for (i = 0; i < sizeof other / sizeof other[0]; i++) {
			client(other[i], mode, FALSE, 0);
			answer(1);
			assert(TR.ps_state == other[i] && !polled);
		}
	}
	client(APPS_RETRIEVE_WAIT_EVENT, PWR_SAVE, FALSE, 0);
	answer(MAX_LEN_OF_MAC_TABLE);
	assert(TR.ps_state == APPS_RETRIEVE_WAIT_EVENT);

	/* a request left in the queue while the client started again: not sent */
	for (i = 0; i < sizeof cycle / sizeof cycle[0]; i++) {
		client(cycle[i], PWR_SAVE, FALSE, 0);
		assert(CmdPsClearReq(&ad, 1, TRUE) == 0 && !sent);
	}
	/* sent for the client that waits, and as before for one that has gone */
	client(APPS_RETRIEVE_WAIT_EVENT, PWR_SAVE, FALSE, 0);
	assert(CmdPsClearReq(&ad, 1, TRUE) == 0 && sent == 1 && message.wcid == 1);
	for (i = 0; i < sizeof other / sizeof other[0]; i++) {
		client(other[i], PWR_SAVE, FALSE, 0);
		assert(CmdPsClearReq(&ad, 1, TRUE) == 0 && sent == 1);
	}
	/* no answer from the firmware: one command, the client keeps waiting for the watchdog */
	client(APPS_RETRIEVE_WAIT_EVENT, PWR_SAVE, FALSE, 0);
	mute = 1;
	CmdPsClearReq(&ad, 1, TRUE);
	assert(sent == 1 && TR.ps_state == APPS_RETRIEVE_WAIT_EVENT);
	puts("PASS: PS clear: a repeated or late command moves no client and does not reach a new retrieve; an unanswered one is not sent from inside the send");
	return 0;
}
