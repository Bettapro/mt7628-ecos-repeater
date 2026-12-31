/* Host test for the commands to the radio processor (mcu/andes_core.c, mcu/andes_mt.c): two callers at
 * the same time lose no command, no message is freed under a waiting caller, a command that is not sent
 * is reported, and a single caller sees the same commands in the same order as before.
 * tools/test_wifi_ui.py cuts the driver functions and pastes them at IMPLEMENTATION.
 *
 * Every driver thread is a host thread, but only one runs at a time and it changes only where the test
 * says: in a wait, or in the preemption point chosen with preempt_at (locks released). */
#include <assert.h>
#include <pthread.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define VOID void
#define TRUE 1
#define FALSE 0
#define IN
#define RTMP_PCI_SUPPORT
#define __ECOS
#define MT_PS
typedef int INT32;
typedef long LONG;
typedef unsigned long ULONG;
typedef unsigned short UINT16;
typedef unsigned int UINT32;
typedef unsigned char UCHAR, UINT8, BOOLEAN;
#include "link_list.h"

#define MTWF_LOG(...) ((void)0)
#define printk printf
#define le2cpu32(v) (v)
#define NDIS_STATUS_SUCCESS 0
#define NDIS_STATUS_FAILURE 1
#define CMD_MSG_TIMEOUT 3000
#define RTMPMsecsToJiffies(m) ((m) / 10)
#define EXT_CID 0xed
#define EXT_CMD_PS_RETRIEVE_START 6
#define EXT_EVENT_FW_LOG_2_HOST 0x13
#define EXT_EVENT_THERMAL_PROTECT 0x22
#define MT_FW_START_RSP 1
#define MT_RESTART_DL_RSP 2
#define MT_TARGET_ADDRESS_LEN_RSP 3
#define MT_PATCH_SEM_RSP 4
#define EVENT_ACCESS_REG 5
enum { MCU_INIT };
#define OS_TEST_BIT(bit, flags) ((*(flags) >> (bit)) & 1)

typedef int NDIS_SPIN_LOCK;
typedef struct { UCHAR data[64]; } *PNDIS_PACKET;
#define GET_OS_PKT_DATAPTR(p) ((p)->data)
struct cmd_msg;
typedef struct _RTMP_ADAPTER RTMP_ADAPTER, *PRTMP_ADAPTER;
struct MCU_CTRL {
	UINT8 cmd_seq;
	ULONG flags;
	NDIS_SPIN_LOCK txq_lock, rxq_lock, ackq_lock, kickq_lock, tx_doneq_lock, rx_doneq_lock;
	MT_DL_LIST txq, rxq, ackq, kickq, tx_doneq, rx_doneq;
	ULONG tx_kickout_fail_count, tx_timeout_fail_count, rx_receive_fail_count, alloc_cmd_msg, free_cmd_msg;
};
struct _RTMP_ADAPTER {
	struct MCU_CTRL MCUCtrl;
	int flags;
	struct {
		void (*andes_fill_cmd_header)(struct cmd_msg *, PNDIS_PACKET);
		INT32 (*pci_kick_out_cmd_msg)(RTMP_ADAPTER *, struct cmd_msg *);
	} chipOps;
};
#define fRTMP_ADAPTER_MCU_SEND_IN_BAND_CMD 1
#define fRTMP_ADAPTER_NIC_NOT_EXIST 2
#define fRTMP_ADAPTER_SUSPEND 4
#define RTMP_TEST_FLAG(a, f) (((a)->flags & (f)) != 0)

enum cmd_msg_state { tx_start, tx_retransmit, wait_cmd_out_and_ack, wait_ack, tx_kickout_fail, tx_timeout_fail, tx_done };
enum cmd_msg_error_type { error_tx_kickout_fail, error_tx_timeout_fail, error_rx_receive_fail };
typedef VOID (*MSG_RSP_HANDLER)(struct cmd_msg *msg, char *payload, UINT16 len);
typedef struct { int done, wait; } RTMP_OS_COMPLETION;
typedef int cyg_bool_t, cyg_handle_t;
struct cmd_msg {
	MT_DL_LIST list;
	UINT8 cmd_type, ext_cmd_type, seq;
	UINT16 timeout, rsp_payload_len;
	BOOLEAN need_wait, need_retransmit;
	RTMP_OS_COMPLETION ack_done;
	char *rsp_payload;
	MSG_RSP_HANDLER rsp_handler;
	enum cmd_msg_state state;
	VOID *priv;
	PNDIS_PACKET net_pkt;
	int retransmit_times;
	UINT32 wcid;
};
typedef struct {
	struct { struct { UINT16 length; } field; } fw_rxd_0;
	union { struct { UINT8 eid, seq_num; } field; UINT32 word; } fw_rxd_1;
	union { struct { UINT8 ext_eid; } field; UINT32 word; } fw_rxd_2;
} EVENT_RXD;

/* ---- threads, one at a time ---- */
enum { MAIN = -1, A, B, RX, THREADS };
static pthread_mutex_t mutex = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t cond = PTHREAD_COND_INITIALIZER;
static int running = MAIN, locks;
static struct thread {
	pthread_t id;
	int (*body)(int arg);
	int arg, result, alive;
	int preempt_at;		/* stop when this many locks have been released, 0 = never */
	int time_up;		/* the next wait of this thread ends without an answer */
} th[THREADS];
static __thread int self = MAIN;

static void give(int to)
{
	pthread_mutex_lock(&mutex);
	running = to;
	pthread_cond_broadcast(&cond);
	while (running != self)
		pthread_cond_wait(&cond, &mutex);
	pthread_mutex_unlock(&mutex);
}
static void *thread_main(void *arg)
{
	struct thread *t = arg;

	self = t - th;
	pthread_mutex_lock(&mutex);
	while (running != self)
		pthread_cond_wait(&cond, &mutex);
	pthread_mutex_unlock(&mutex);
	t->result = t->body(t->arg);
	pthread_mutex_lock(&mutex);
	t->alive = 0;
	running = MAIN;
	pthread_cond_broadcast(&cond);
	pthread_mutex_unlock(&mutex);
	return NULL;
}
static void start(int i, int (*body)(int), int arg)	/* runs until it ends, waits or is preempted */
{
	th[i].body = body;
	th[i].arg = arg;
	th[i].alive = 1;
	assert(!pthread_create(&th[i].id, NULL, thread_main, &th[i]));
	give(i);
}
static void resume(int i) { assert(th[i].alive); give(i); }
static int joined(int i)
{
	assert(!th[i].alive);
	pthread_join(th[i].id, NULL);
	return th[i].result;
}

static void released(void)
{
	assert(--locks >= 0);
	if (!locks && self >= 0 && th[self].preempt_at && !--th[self].preempt_at)
		give(MAIN);
}
#define RTMP_SPIN_LOCK_IRQSAVE(l, f) ((void)(l), *(f) = 0, (void)locks++)
#define RTMP_SPIN_UNLOCK_IRQRESTORE(l, f) ((void)(l), (void)(f), released())
#define NdisAcquireSpinLock(l) ((void)(l), (void)locks++)
#define NdisReleaseSpinLock(l) ((void)(l), released())
#define in_interrupt() 0

static int waited(RTMP_OS_COMPLETION *c)
{
	assert(!locks);
	while (!c->done) {
		if (th[self].time_up) {
			th[self].time_up--;
			return 0;
		}
		give(MAIN);
	}
	c->done = 0;	/* the semaphore of eCos: one post, one wait */
	return 1;
}
/* eCos: the driver function returns what the semaphore says */
#define cyg_semaphore_timed_wait(s, t) ((void)(t), waited((RTMP_OS_COMPLETION *)((char *)(s) - offsetof(RTMP_OS_COMPLETION, wait))))
#define cyg_current_time() 0
#define RTMP_OS_WAIT_FOR_COMPLETION_TIMEOUT(c, t) wait_for_completion_timeout(c, t)
/* the thread that receives the MCU answers is RX */
static cyg_handle_t lvwr_mcu_rx_thread = RX + 2;
#define cyg_thread_self() (self + 2)
#define RTMP_OS_COMPLETE(c) ((void)((c)->done = 1))
#define RTMP_OS_INIT_COMPLETION(c) ((void)((c)->done = 0))
#define RTMP_OS_EXIT_COMPLETION(c) ((void)((c)->done = 1))

/* ---- the rest of the driver ---- */
static RTMP_ADAPTER ad;
static int packets, room;		/* packets alive, free places of the ring */
static char sent[32];			/* names of the commands given to the hardware, in order */
static UINT8 seq_of[128];

#define os_free_mem(a, p) free(p)
static void RTMPFreeNdisPacket(RTMP_ADAPTER *a, PNDIS_PACKET p) { (void)a; free(p); packets--; }
static void MtPsSendToken(RTMP_ADAPTER *a, UINT32 wcid) { (void)a; (void)wcid; }
static void AndesBhSchedule(RTMP_ADAPTER *a) { (void)a; }
static void UnsolicitedEventHandler(RTMP_ADAPTER *a, UINT8 eid, UINT8 ext, UINT8 *d, UINT32 l) { (void)a; (void)eid; (void)ext; (void)d; (void)l; }
VOID AndesQueueTailCmdMsg(MT_DL_LIST *list, struct cmd_msg *msg, enum cmd_msg_state state);
INT32 AndesDequeueAndKickOutCmdMsgs(RTMP_ADAPTER *ad);

/* as AndesMTPciKickOutCmdMsg: the packet goes to the ring, the message to ackq or tx_doneq */
static INT32 kick(RTMP_ADAPTER *a, struct cmd_msg *msg)
{
	if (!room)
		return NDIS_STATUS_FAILURE;
	room--;
	sent[strlen(sent)] = msg->cmd_type;
	seq_of[msg->cmd_type] = msg->seq;
	RTMPFreeNdisPacket(a, msg->net_pkt);
	msg->net_pkt = NULL;
	AndesQueueTailCmdMsg(msg->need_wait ? &a->MCUCtrl.ackq : &a->MCUCtrl.tx_doneq, msg, msg->need_wait ? wait_ack : tx_done);
	return NDIS_STATUS_SUCCESS;
}

/* IMPLEMENTATION */

static VOID reply(struct cmd_msg *msg, char *data, UINT16 len) { memcpy(msg->rsp_payload, data, len); }

/* a caller: lower case = no answer wanted, upper case = waits, and gets its own name back */
static int command(int name)
{
	char answer[4] = "";
	int wait = name < 'a', ret;
	struct cmd_msg *msg = calloc(1, sizeof *msg);

	msg->priv = &ad;
	msg->net_pkt = calloc(1, sizeof *msg->net_pkt);
	packets++;
	ad.MCUCtrl.alloc_cmd_msg++;
	msg->cmd_type = name;
	msg->need_wait = wait;
	if (wait) {
		RTMP_OS_INIT_COMPLETION(&msg->ack_done);
		msg->rsp_payload = answer;
		msg->rsp_payload_len = sizeof answer;
		msg->rsp_handler = reply;
	}
	ret = AndesSendCmdMsg(&ad, msg);
	assert(!wait || (answer[0] == name) == (ret == 0));
	return ret;
}

/* the receive thread: the answer of the firmware to that command */
static int answer_to(int name)
{
	struct { EVENT_RXD rxd; char data[4]; } event;
	PNDIS_PACKET pkt = calloc(1, sizeof *pkt);
	struct cmd_msg rx;

	memset(&event, 0, sizeof event);
	memset(&rx, 0, sizeof rx);
	event.rxd.fw_rxd_0.field.length = sizeof event.rxd + sizeof event.data;
	event.rxd.fw_rxd_1.field.eid = 0xed;
	event.rxd.fw_rxd_1.field.seq_num = seq_of[name];
	event.data[0] = name;
	memcpy(pkt->data, &event, sizeof event);
	rx.net_pkt = pkt;
	AndesMTRxProcessEvent(&ad, &rx);
	free(pkt);
	return 0;
}
static void answer(int name) { start(RX, answer_to, name); joined(RX); }

static void begin(void)
{
	struct MCU_CTRL *c = &ad.MCUCtrl;

	memset(&ad, 0, sizeof ad);
	memset(th, 0, sizeof th);
	memset(sent, 0, sizeof sent);
	DlListInit(&c->txq); DlListInit(&c->rxq); DlListInit(&c->ackq);
	DlListInit(&c->kickq); DlListInit(&c->tx_doneq); DlListInit(&c->rx_doneq);
	c->flags = 1 << MCU_INIT;
	ad.flags = fRTMP_ADAPTER_MCU_SEND_IN_BAND_CMD;
	ad.chipOps.pci_kick_out_cmd_msg = kick;
	room = 20;
}
static void end(const char *expected)	/* these commands were sent, nothing is left or leaked */
{
	struct MCU_CTRL *c = &ad.MCUCtrl;
	struct cmd_msg *msg;

	if (strcmp(sent, expected)) {
		fprintf(stderr, "sent \"%s\", expected \"%s\"\n", sent, expected);
		abort();
	}
	while ((msg = AndesDequeueCmdMsg(c, &c->tx_doneq)))
		AndesFreeCmdMsg(msg);
	assert(DlListEmpty(&c->txq) && DlListEmpty(&c->ackq) && !locks);
	assert(!packets && c->alloc_cmd_msg == c->free_cmd_msg);
}

int main(void)
{
	int preempt;

	/* the thread that receives the answers may not wait for one: refused at once, nothing sent */
	begin();
	start(RX, command, 'A');
	assert(joined(RX) == NDIS_STATUS_FAILURE);
	start(RX, command, 'b');
	assert(joined(RX) == 0);
	end("b");

	/* one caller, as at the Wi-Fi start: every command is sent at once, by the caller itself */
	begin();
	start(A, command, 'A');
	assert(!strcmp(sent, "A") && th[A].alive);
	answer('A');
	resume(A);
	assert(joined(A) == 0);
	start(A, command, 'f'); assert(joined(A) == 0 && !strcmp(sent, "Af"));
	start(A, command, 'g'); assert(joined(A) == 0 && !strcmp(sent, "Afg"));
	start(A, command, 'S');
	assert(!strcmp(sent, "AfgS"));
	answer('S');
	resume(A);
	assert(joined(A) == 0);
	end("AfgS");

	/* A waits for its answer: a command without answer from B is sent after it, not dropped */
	begin();
	start(A, command, 'A');
	start(B, command, 'b');
	assert(joined(B) == 0 && !strcmp(sent, "A"));
	answer('A');
	assert(!strcmp(sent, "Ab"));
	resume(A);
	assert(joined(A) == 0);
	end("Ab");

	/* the same with two callers that wait: one command at a time, each gets its own answer */
	begin();
	start(A, command, 'A');
	start(B, command, 'B');
	assert(th[B].alive && !strcmp(sent, "A"));
	answer('A');
	assert(!strcmp(sent, "AB"));
	resume(A);
	assert(joined(A) == 0);
	answer('B');
	resume(B);
	assert(joined(B) == 0);
	end("AB");

	/* A preempted just after it queued its command, B just after its own: whoever goes on sends the
	 * commands of both, and neither leaves while its answer can still arrive */
	for (preempt = 1; preempt <= 12; preempt++) {
		begin();
		th[A].preempt_at = 1;
		start(A, command, 'A');
		assert(!sent[0]);
		th[B].preempt_at = preempt;
		start(B, command, 'B');
		resume(A);
		if (th[B].alive && strlen(sent) < 2)
			resume(B);
		assert(th[A].alive && th[B].alive && !strcmp(sent, "A"));
		answer('A');
		resume(A);
		assert(joined(A) == 0 && !strcmp(sent, "AB"));
		answer('B');
		th[B].preempt_at = 0;
		resume(B);
		assert(joined(B) == 0);
		end("AB");
	}

	/* no answer to A: it fails, and B is sent then, with the whole time for its answer */
	begin();
	start(A, command, 'A');
	start(B, command, 'B');
	th[B].time_up = 1;
	resume(B);
	assert(th[B].alive && !strcmp(sent, "A"));
	th[A].time_up = 1;
	resume(A);
	assert(joined(A) == NDIS_STATUS_FAILURE && !strcmp(sent, "AB"));
	answer('A');		/* late: belongs to nobody */
	answer('B');
	resume(B);
	assert(joined(B) == 0);
	end("AB");

	/* B gives up before it was sent: it is not sent later */
	begin();
	start(A, command, 'A');
	start(B, command, 'B');
	th[B].time_up = 2;
	resume(B);
	assert(joined(B) == NDIS_STATUS_FAILURE);
	answer('A');
	resume(A);
	assert(joined(A) == 0);
	end("A");

	/* the time ends while the receive thread is handling the answer */
	begin();
	start(A, command, 'A');
	th[RX].preempt_at = 1;
	start(RX, answer_to, 'A');
	assert(th[RX].alive);
	th[A].time_up = 1;
	resume(A);
	assert(th[A].alive);
	resume(RX);
	joined(RX);
	resume(A);
	assert(joined(A) == 0);
	end("A");

	/* not sent (ring full, or commands switched off meanwhile): reported, and nothing is leaked */
	begin();
	room = 0;
	start(A, command, 'A'); assert(joined(A) == NDIS_STATUS_FAILURE);
	start(A, command, 'a'); assert(joined(A) == NDIS_STATUS_FAILURE);
	end("");
	begin();
	th[A].preempt_at = 1;
	start(A, command, 'A');
	ad.flags = 0;
	resume(A);
	assert(joined(A) == NDIS_STATUS_FAILURE);
	end("");
	puts("PASS: radio processor commands: none lost or freed under a waiting caller with two callers, failures reported, one caller unchanged");
	return 0;
}
