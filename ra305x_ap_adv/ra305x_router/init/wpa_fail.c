/*
 * Failed Wi-Fi handshake (usually a wrong password): the driver reports every
 * handshake message 2 whose MIC does not match (the client derived its keys from
 * another passphrase). The client retries every second, so reports are rate limited and only queued
 * here; the sched thread turns them into "Recent events" (health_tick), which
 * keeps the driver path free of formatting and logging work.
 *
 * - at most one report per client MAC per WF_MAC_HOLD seconds
 *   (small table, the oldest entry is replaced);
 * - at most one report per WF_GLOBAL_HOLD seconds overall (many MACs);
 * - at most WF_QUEUE reports wait for the sched thread.
 */
#include <string.h>

#define WF_MACS		8
#define WF_QUEUE	4
#define WF_MAC_HOLD	60	/* seconds between two reports of the same client */
#define WF_GLOBAL_HOLD	5	/* seconds between two reports of any client */

#ifdef WPA_FAIL_HOST_TEST
#define WF_LOCK()	do { } while (0)
#define WF_UNLOCK()	do { } while (0)
/* clock of the host test, in ticks (100 per second) */
static unsigned long long wf_host_ticks;
#define cyg_current_time()	wf_host_ticks
#else
#include <cyg/kernel/kapi.h>
#define WF_LOCK()	cyg_scheduler_lock()
#define WF_UNLOCK()	cyg_scheduler_unlock()
#endif

struct wf_mac {
	unsigned char mac[6];
	unsigned char used;
	unsigned long last;	/* seconds */
};
struct wf_report {
	unsigned char mac[6];
	unsigned char bss;	/* 0-based */
};

static struct wf_mac wf_tab[WF_MACS];
static struct wf_report wf_queue[WF_QUEUE];
static int wf_head, wf_count;
static int wf_global_used;
static unsigned long wf_global_last;

/* 1 if the report was queued, 0 if rate limited or the queue is full; now in seconds */
int wpa_fail_note(const unsigned char *mac, int bss, unsigned long now)
{
	int i, slot = -1, oldest = 0, queued = 0;

	WF_LOCK();
	if (wf_global_used && now - wf_global_last < WF_GLOBAL_HOLD)
		goto out;
	for (i = 0; i < WF_MACS; i++)
		if (wf_tab[i].used && !memcmp(wf_tab[i].mac, mac, 6)) {
			slot = i;
			break;
		}
	if (slot >= 0 && now - wf_tab[slot].last < WF_MAC_HOLD)
		goto out;
	if (wf_count >= WF_QUEUE)
		goto out;
	if (slot < 0) {
		/* a free entry, otherwise the one not heard of for the longest time */
		for (i = 0; i < WF_MACS; i++) {
			if (!wf_tab[i].used) {
				oldest = i;
				break;
			}
			if (now - wf_tab[i].last > now - wf_tab[oldest].last)
				oldest = i;
		}
		slot = oldest;
		memcpy(wf_tab[slot].mac, mac, 6);
		wf_tab[slot].used = 1;
	}
	wf_tab[slot].last = now;
	wf_global_used = 1;
	wf_global_last = now;
	i = (wf_head + wf_count) % WF_QUEUE;
	memcpy(wf_queue[i].mac, mac, 6);
	wf_queue[i].bss = (unsigned char)bss;
	wf_count++;
	queued = 1;
out:
	WF_UNLOCK();
	return queued;
}

/* next queued report (oldest first); returns 1 if there was one */
int wpa_fail_take(unsigned char *mac, int *bss)
{
	int got = 0;

	WF_LOCK();
	if (wf_count) {
		memcpy(mac, wf_queue[wf_head].mac, 6);
		*bss = wf_queue[wf_head].bss;
		wf_head = (wf_head + 1) % WF_QUEUE;
		wf_count--;
		got = 1;
	}
	WF_UNLOCK();
	return got;
}

/* called by the Wi-Fi driver (common/cmm_wpa.c, WPAMsgSanity) when the MIC of
 * pairwise message 2 is wrong; bss is the 0-based BSS index of the client.
 * Returns 1 if the report was accepted (not rate limited), so the driver
 * prints its own message only for the reports that are accepted. */
int wpa_fail_report(const unsigned char *mac, int bss)
{
	return wpa_fail_note(mac, bss, (unsigned long)(cyg_current_time() / 100));
}
