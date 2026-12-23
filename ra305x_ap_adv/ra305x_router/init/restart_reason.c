/* Reason for the last restart: 16-byte record in RAM, plus the crash record, see
 * include/restart_reason.h.
 *
 * Record: magic, reason, detail, checksum (four aligned 32-bit words). It is accessed through
 * the uncached alias (0xA0...), so no cache line holds a stale copy of it and nothing has to be
 * flushed before the reset. Random contents are harmless: magic and checksum must both match. */
#include <restart_reason.h>

#define RR_MAGIC_SET	0x52535453U	/* restart announced */
#define RR_MAGIC_RUN	0x52554E52U	/* running, nothing announced */

#ifdef RESTART_REASON_HOST_TEST
static unsigned int rr_host_rec[16];
#define RR_REC		((volatile unsigned int *)rr_host_rec)
#define RR_SYNC()	do { } while (0)
#else
/* linker script: 64 bytes aligned to a cache line, between the BSS and the heap */
extern unsigned char restart_reason_area[];
#define RR_REC		((volatile unsigned int *)((unsigned int)restart_reason_area | 0x20000000U))
#define RR_SYNC()	__asm__ volatile("sync" ::: "memory")
#endif

static int rr_last = RR_POWER_ON;
static int rr_last_detail;

/* crash record, words of the area: magic, except, pc, ra, cause, badvaddr, checksum. In its own
 * cache line, so that writing the reason never touches it */
#define RR_MAGIC_CRASH	0x43525348U
#define RR_CRASH	8
#define RR_CRASH_REGS	5
static struct restart_crash rr_crash;
static int rr_crashed;

static unsigned int rr_crash_sum(const unsigned int *reg)
{
	unsigned int sum = RR_MAGIC_CRASH;
	int i;

	for (i = 0; i < RR_CRASH_REGS; i++)
		sum = sum * 0x9E3779B1U + reg[i];
	return sum ^ 0xC0DE5A17U;
}

/* 1 and the registers when the area holds a valid crash record */
static int rr_crash_read(unsigned int *reg)
{
	volatile unsigned int *r = RR_REC + RR_CRASH;
	int i;

	for (i = 0; i < RR_CRASH_REGS; i++)
		reg[i] = r[1 + i];
	return r[0] == RR_MAGIC_CRASH && r[1 + RR_CRASH_REGS] == rr_crash_sum(reg);
}

void restart_crash_save(unsigned int except, unsigned int pc, unsigned int ra,
	unsigned int cause, unsigned int badvaddr)
{
	volatile unsigned int *r = RR_REC + RR_CRASH;
	unsigned int reg[RR_CRASH_REGS];
	int i;

	if (rr_crash_read(reg))
		return;
	reg[0] = except;
	reg[1] = pc;
	reg[2] = ra;
	reg[3] = cause;
	reg[4] = badvaddr;
	r[0] = 0;
	for (i = 0; i < RR_CRASH_REGS; i++)
		r[1 + i] = reg[i];
	r[1 + RR_CRASH_REGS] = rr_crash_sum(reg);
	r[0] = RR_MAGIC_CRASH;
	RR_SYNC();
}

int restart_crash_last(struct restart_crash *c)
{
	if (rr_crashed)
		*c = rr_crash;
	return rr_crashed;
}

static unsigned int rr_sum(unsigned int magic, unsigned int reason, unsigned int detail)
{
	return (magic + reason * 0x9E3779B1U + detail * 0x85EBCA6BU) ^ 0xC0DE5A17U;
}

/* checksum and fields first, magic last: an interrupted write is never taken for a valid record */
static void rr_write(unsigned int magic, unsigned int reason, unsigned int detail)
{
	volatile unsigned int *r = RR_REC;
	r[0] = 0;
	r[1] = reason;
	r[2] = detail;
	r[3] = rr_sum(magic, reason, detail);
	r[0] = magic;
	RR_SYNC();
}

void restart_reason_set(int reason, int detail)
{
	if (reason < 1 || reason > RR_LAST_SET)
		return;
	rr_write(RR_MAGIC_SET, (unsigned int)reason, (unsigned int)detail);
}

void restart_reason_default(int reason)
{
	volatile unsigned int *r = RR_REC;
	if (r[0] == RR_MAGIC_RUN && r[3] == rr_sum(RR_MAGIC_RUN, r[1], r[2]))
		restart_reason_set(reason, 0);
}

void restart_reason_cancel(void)
{
	rr_write(RR_MAGIC_RUN, 0, 0);
}

int restart_reason_take(int *detail)
{
	volatile unsigned int *r = RR_REC;
	unsigned int magic = r[0], reason = r[1], det = r[2], chk = r[3];
	unsigned int reg[RR_CRASH_REGS];
	int res = RR_POWER_ON, d = 0;

	rr_crashed = rr_crash_read(reg);
	if (rr_crashed) {
		rr_crash.except = reg[0];
		rr_crash.pc = reg[1];
		rr_crash.ra = reg[2];
		rr_crash.cause = reg[3];
		rr_crash.badvaddr = reg[4];
	}
	RR_REC[RR_CRASH] = 0;	/* reported once */

	if (chk == rr_sum(magic, reason, det)) {
		if (magic == RR_MAGIC_RUN) {
			res = RR_UNANNOUNCED;
		} else if (magic == RR_MAGIC_SET && reason >= 1 && reason <= RR_LAST_SET) {
			res = (int)reason;
			d = (int)det;
		}
	}
	rr_write(RR_MAGIC_RUN, 0, 0);
	rr_last = res;
	rr_last_detail = d;
	if (detail)
		*detail = d;
	return res;
}

int restart_reason_last(int *detail)
{
	if (detail)
		*detail = rr_last_detail;
	return rr_last;
}

const char *restart_reason_text(int reason)
{
	switch (reason) {
	case RR_REQUESTED:	return "requested";
	case RR_SCHEDULED:	return "scheduled";
	case RR_RAM_TEST:	return "ram_test";
	case RR_WATCHDOG:	return "watchdog";
	case RR_BUTTON:		return "button";
	case RR_GROUP:		return "group";
	case RR_INSTALL:	return "install";
	case RR_UPLINK:		return "uplink";
	case RR_SOCKETS:		return "sockets";
	case RR_WG:		return "wireguard";
	case RR_RAM_TRIAL:	return "ram_trial";
	case RR_RADIO:		return "radio";
	case RR_UNANNOUNCED:	return "unannounced";
	default:		return "power_on";
	}
}
