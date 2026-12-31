/* Host test of the net task mailbox: the driver's tasklet_hi_schedule() and rt_ecos_deliver()
 * (extracted by test_wifi_ui.py) on a fake mailbox. */
#include <assert.h>
#include <stdio.h>
#include <string.h>

#define MBOX_SIZE 60
#define IN

typedef unsigned long ULONG;
typedef int INT;
typedef unsigned int cyg_uint32;
typedef void *cyg_handle_t;
struct eth_drv_sc { void *adapter; };
typedef struct { cyg_handle_t nettask_handle; } COOKIE, *POS_COOKIE;
typedef struct { void *OS_Cookie; int irq_lock; } RTMP_ADAPTER, *PRTMP_ADAPTER;

static void *mbox[MBOX_SIZE];
static int mbox_head, mbox_count, irq_off, prints;

#define HAL_DISABLE_INTERRUPTS(old)	do { (old) = irq_off; irq_off = 1; } while (0)
#define HAL_RESTORE_INTERRUPTS(old)	do { irq_off = (old); } while (0)
#define HAL_REORDER_BARRIER()		__asm__ volatile ("" : : : "memory")
#define RTMP_INT_LOCK(lock, flags)	HAL_DISABLE_INTERRUPTS(flags)
#define RTMP_INT_UNLOCK(lock, flags)	HAL_RESTORE_INTERRUPTS(flags)
#define DBGPRINT_ERR(args)			(prints++)
#define MTWF_LOG(cat, sub, level, args)	do { } while (0)
#define RtmpOsGetNetDevPriv(sc)		((sc)->adapter)

static __attribute__((unused)) void diag_printf(const char *format, ...) { (void) format; prints++; }
void spl_debug(void) { prints++; }

static int cyg_mbox_tryput(cyg_handle_t handle, void *item)
{
	assert(handle == mbox && irq_off);
	if (mbox_count == MBOX_SIZE)
		return 0;
	mbox[(mbox_head + mbox_count++) % MBOX_SIZE] = item;
	return 1;
}

static void *cyg_mbox_tryget(cyg_handle_t handle)
{
	void *item;

	assert(handle == mbox && irq_off);
	if (mbox_count == 0)
		return NULL;
	item = mbox[mbox_head];
	mbox_head = (mbox_head + 1) % MBOX_SIZE;
	mbox_count--;
	return item;
}

/* the thread rt_ecos_deliver() runs on */
static cyg_handle_t lvwr_mcu_rx_thread;
static cyg_handle_t cyg_thread_self(void) { return (cyg_handle_t)&lvwr_mcu_rx_thread; }

/* IMPLEMENTATION */

static COOKIE cookie;
static RTMP_ADAPTER adapter;
static struct eth_drv_sc device;
static RTMP_NET_TASK_STRUCT rx, tx;
static int rx_runs, tx_runs, rearm;

static void rx_run(ULONG data)
{
	(void) data;
	assert(!irq_off);
	rx_runs++;
	/* Requests arriving while the task runs */
	if (rearm) {
		rearm = 0;
		tasklet_hi_schedule(&rx);
		tasklet_hi_schedule(&rx);
		assert(mbox_count == 1);
	}
}

static void tx_run(ULONG data)
{
	(void) data;
	tx_runs++;
}

int main(void)
{
	static int filler;
	int i;

	cookie.nettask_handle = mbox;
	adapter.OS_Cookie = &cookie;
	device.adapter = &adapter;
	RTMP_NET_TASK_INIT(&rx, rx_run, &adapter);
	RTMP_NET_TASK_INIT(&tx, tx_run, &adapter);

	/* One entry per task, however many requests */
	for (i = 0; i < 1000; i++)
		tasklet_hi_schedule(&rx);
	assert(mbox_count == 1 && !irq_off);
	for (i = 0; i < 1000; i++) {
		tasklet_hi_schedule(&tx);
		tasklet_hi_schedule(&rx);
	}
	assert(mbox_count == 2);
	rt_ecos_deliver(&device);
	assert(lvwr_mcu_rx_thread == cyg_thread_self());
	assert(rx_runs == 1 && tx_runs == 1 && mbox_count == 0);

	/* A request made while the task runs queues it again, once */
	rearm = 1;
	tasklet_hi_schedule(&rx);
	rt_ecos_deliver(&device);
	assert(rx_runs == 3 && mbox_count == 0);

	/* Called with interrupts already disabled: they stay so */
	irq_off = 1;
	tasklet_hi_schedule(&tx);
	assert(irq_off && mbox_count == 1);
	irq_off = 0;
	rt_ecos_deliver(&device);
	assert(tx_runs == 2);

	/* Full mailbox: counted, not pending, nothing printed, queued by the next request */
	while (mbox_count < MBOX_SIZE)
		mbox[(mbox_head + mbox_count++) % MBOX_SIZE] = &filler;
	tasklet_hi_schedule(&rx);
	assert(rt_net_task_drops == 1 && rx.taskStatus != RTMP_NET_TASK_PENDING && !irq_off);
	mbox_count = 0;
	tasklet_hi_schedule(&rx);
	assert(mbox_count == 1 && rx.taskStatus == RTMP_NET_TASK_PENDING);
	rt_ecos_deliver(&device);
	assert(rx_runs == 4);

	/* No mailbox: the same */
	cookie.nettask_handle = 0;
	tasklet_hi_schedule(&rx);
	assert(rt_net_task_drops == 2 && rx.taskStatus != RTMP_NET_TASK_PENDING && mbox_count == 0);
	cookie.nettask_handle = mbox;
	tasklet_hi_schedule(&rx);
	rt_ecos_deliver(&device);
	assert(rx_runs == 5);

	/* A task never initialised or killed is queued as before */
	rx.taskStatus = RTMP_NET_TASK_UNKNOWN;
	tasklet_hi_schedule(&rx);
	RTMP_NET_TASK_KILL(&tx);
	tasklet_hi_schedule(&tx);
	assert(mbox_count == 2);
	rt_ecos_deliver(&device);
	assert(rx_runs == 6 && tx_runs == 3);

	assert(prints == 0);
	puts("PASS: one mailbox entry per pending net task");
	return 0;
}
