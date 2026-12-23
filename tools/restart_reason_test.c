/* Host test for the reason of the last restart (init/restart_reason.c).
 * Built by tools/test_wifi_ui.py with -DRESTART_REASON_HOST_TEST and -I.../include. */
#include <assert.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include "../ra305x_ap_adv/ra305x_router/init/restart_reason.c"

/* the record as the firmware lays it out: magic, reason, detail, checksum */
static void poke(unsigned int m, unsigned int r, unsigned int d, unsigned int c)
{
	rr_host_rec[0] = m; rr_host_rec[1] = r; rr_host_rec[2] = d; rr_host_rec[3] = c;
}

int main(void)
{
	int d = -1, r, i;
	unsigned int save[4];

	assert(sizeof rr_host_rec == 64);

	/* RAM that never held a record (power on: zeros, or anything else) */
	poke(0, 0, 0, 0);
	assert(restart_reason_take(&d) == RR_POWER_ON && d == 0);
	assert(restart_reason_last(&d) == RR_POWER_ON && d == 0);

	/* the record is armed "running" after take(): the next boot without announcement is unannounced */
	assert(rr_host_rec[0] == RR_MAGIC_RUN && rr_host_rec[3] == rr_sum(RR_MAGIC_RUN, 0, 0));
	assert(restart_reason_take(&d) == RR_UNANNOUNCED && d == 0);
	assert(restart_reason_take(0) == RR_UNANNOUNCED);

	/* every reason that can be announced comes back with its detail, once */
	for (r = RR_REQUESTED; r <= RR_LAST_SET; r++) {
		restart_reason_set(r, 40 + r);
		assert(restart_reason_take(&d) == r && d == 40 + r);
		assert(restart_reason_last(&d) == r && d == 40 + r);
		assert(restart_reason_take(&d) == RR_UNANNOUNCED && d == 0);	/* read and re-armed */
	}

	/* a reason out of range is not stored: the record stays "running" */
	restart_reason_set(0, 1);
	restart_reason_set(RR_LAST_SET + 1, 1);
	restart_reason_set(RR_UNANNOUNCED, 1);
	restart_reason_set(-3, 1);
	assert(restart_reason_take(&d) == RR_UNANNOUNCED);

	/* the last set wins (a button press while a scheduled restart was announced) */
	restart_reason_set(RR_SCHEDULED, 0);
	restart_reason_set(RR_BUTTON, 1);
	assert(restart_reason_take(&d) == RR_BUTTON && d == 1);

	/* watchdog: the detail is the mask of the silent threads */
	restart_reason_set(RR_WATCHDOG, 0x5);
	assert(restart_reason_take(&d) == RR_WATCHDOG && d == 5);

	/* default: only when nothing was announced */
	restart_reason_default(RR_REQUESTED);
	assert(restart_reason_take(&d) == RR_REQUESTED && d == 0);
	restart_reason_set(RR_GROUP, 0);
	restart_reason_default(RR_REQUESTED);
	assert(restart_reason_take(&d) == RR_GROUP);
	poke(0x12345678, 1, 2, 3);			/* invalid record: default does not announce */
	restart_reason_default(RR_REQUESTED);
	assert(rr_host_rec[0] == 0x12345678);
	assert(restart_reason_take(&d) == RR_POWER_ON);

	/* a refused restart: back to "running", the reason is not kept */
	restart_reason_set(RR_SCHEDULED, 0);
	restart_reason_cancel();
	assert(restart_reason_take(&d) == RR_UNANNOUNCED);

	/* wrong checksum or wrong magic: power on, whatever the fields say */
	restart_reason_set(RR_REQUESTED, 7);
	memcpy(save, (const void *)rr_host_rec, sizeof save);
	rr_host_rec[3] ^= 1;
	assert(restart_reason_take(&d) == RR_POWER_ON && d == 0);
	memcpy((void *)rr_host_rec, save, sizeof save);
	rr_host_rec[2] ^= 0x100;			/* detail changed, checksum not */
	assert(restart_reason_take(&d) == RR_POWER_ON);
	poke(0x52535453U, RR_REQUESTED, 0, 0);		/* right magic, no checksum */
	assert(restart_reason_take(&d) == RR_POWER_ON);
	poke(0x52554E52U, 0, 0, 0);			/* right magic, no checksum */
	assert(restart_reason_take(&d) == RR_POWER_ON);
	poke(0xDEADBEEF, RR_REQUESTED, 0, rr_sum(0xDEADBEEF, RR_REQUESTED, 0));	/* checksum fits, magic is foreign */
	assert(restart_reason_take(&d) == RR_POWER_ON);

	/* announced with a valid checksum but a reason that does not exist */
	poke(RR_MAGIC_SET, 99, 0, rr_sum(RR_MAGIC_SET, 99, 0));
	assert(restart_reason_take(&d) == RR_POWER_ON && d == 0);
	poke(RR_MAGIC_SET, 0, 0, rr_sum(RR_MAGIC_SET, 0, 0));
	assert(restart_reason_take(&d) == RR_POWER_ON);
	poke(RR_MAGIC_SET, RR_UNANNOUNCED, 0, rr_sum(RR_MAGIC_SET, RR_UNANNOUNCED, 0));
	assert(restart_reason_take(&d) == RR_POWER_ON);

	/* random contents never give an announced reason (a hit needs magic and checksum at once) */
	srand(12345);
	for (i = 0; i < 200000; i++) {
		poke(((unsigned)rand() << 16) ^ (unsigned)rand(), (unsigned)rand() % 16, (unsigned)rand(),
		     ((unsigned)rand() << 16) ^ (unsigned)rand());
		assert(restart_reason_take(&d) == RR_POWER_ON);
	}

	/* take() with a null pointer, and the texts */
	restart_reason_set(RR_INSTALL, 0);
	assert(restart_reason_take(0) == RR_INSTALL);
	assert(!strcmp(restart_reason_text(RR_REQUESTED), "requested"));
	assert(!strcmp(restart_reason_text(RR_SCHEDULED), "scheduled"));
	assert(!strcmp(restart_reason_text(RR_RAM_TEST), "ram_test"));
	assert(!strcmp(restart_reason_text(RR_WATCHDOG), "watchdog"));
	assert(!strcmp(restart_reason_text(RR_BUTTON), "button"));
	assert(!strcmp(restart_reason_text(RR_GROUP), "group"));
	assert(!strcmp(restart_reason_text(RR_INSTALL), "install"));
	assert(!strcmp(restart_reason_text(RR_UPLINK), "uplink"));
	assert(!strcmp(restart_reason_text(RR_SOCKETS), "sockets"));
	assert(!strcmp(restart_reason_text(RR_WG), "wireguard"));
	assert(!strcmp(restart_reason_text(RR_UNANNOUNCED), "unannounced"));
	assert(!strcmp(restart_reason_text(RR_POWER_ON), "power_on"));
	assert(!strcmp(restart_reason_text(0), "power_on") && !strcmp(restart_reason_text(77), "power_on"));
	/* crash record: none after a normal restart or with random contents */
	{
		struct restart_crash c;

		restart_reason_take(0);
		assert(!restart_crash_last(&c));
		for (i = RR_CRASH; i < 16; i++)
			rr_host_rec[i] = 0xa5a5a5a5U;
		restart_reason_take(0);
		assert(!restart_crash_last(&c));

		/* saved by the exception handler, read once; a fault during the dump does not
		 * replace the first one, and announcing a restart does not touch it */
		restart_crash_save(4, 0x80001234U, 0x80005678U, 0x10000010U, 0x00000002U);
		restart_crash_save(6, 1, 2, 3, 4);
		restart_reason_default(RR_REQUESTED);
		assert(restart_reason_take(0) == RR_REQUESTED);
		assert(restart_crash_last(&c) && c.except == 4 && c.pc == 0x80001234U && c.ra == 0x80005678U &&
		       c.cause == 0x10000010U && c.badvaddr == 2);
		assert(restart_reason_take(0) == RR_UNANNOUNCED && !restart_crash_last(&c));

		/* a corrupted record is ignored */
		restart_crash_save(4, 0x80001234U, 0, 0, 0);
		rr_host_rec[RR_CRASH + 2] ^= 1;
		restart_reason_take(0);
		assert(!restart_crash_last(&c));
	}
	puts("PASS: restart reason record (set, take, re-arm, checksum, invalid and random records)");
	return 0;
}
