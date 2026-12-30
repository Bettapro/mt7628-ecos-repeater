/* Host test for the network buffer peak and drop events (init/health.c): health_buf_peak,
 * health_buf_reported, health_buf_log and their defines are cut from the source by tools/test_wifi_ui.py and pasted at IMPLEMENTATION. */
#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "wifi_clients.h"

static int log_calls;
static char log_last[256];

static char log_detail[192];

static void diag_printf(const char *fmt, ...)
{
	va_list ap;

	va_start(ap, fmt);
	/* the second line of each pair is kept apart and not counted */
	if (strstr(fmt, "dropped detail"))
		vsnprintf(log_detail, sizeof(log_detail), fmt, ap);
	else {
		vsnprintf(log_last, sizeof(log_last), fmt, ap);
		log_calls++;
	}
	va_end(ap);
}

/* IMPLEMENTATION */

/* rounds with the same values; the number of events due */
static int rounds(struct buf_peak *b, int n, unsigned int peak, unsigned long drops)
{
	int events = 0;

	while (n--)
		events += health_buf_peak(b, peak, drops);
	return events;
}

int main(void)
{
	struct buf_peak b = { 0, 0, 0 };
	struct wifi_ui_reorder ro = { 0, 256, 0, 1 };

	/* nothing below the first threshold, then once when it is reached */
	assert(rounds(&b, 100, BUF_PEAK_MIN - 1, 0) == 0);
	assert(health_buf_peak(&b, BUF_PEAK_MIN, 0));
	assert(rounds(&b, 100, BUF_PEAK_MIN, 0) == 0);
	/* again only BUF_PEAK_STEP points higher */
	assert(rounds(&b, 100, BUF_PEAK_MIN + BUF_PEAK_STEP - 1, 0) == 0);
	assert(health_buf_peak(&b, BUF_PEAK_MIN + BUF_PEAK_STEP, 0));
	/* new drops are reported, but not within BUF_PEAK_QUIET rounds of the previous event */
	assert(rounds(&b, BUF_PEAK_QUIET - 1, BUF_PEAK_MIN + BUF_PEAK_STEP, 3) == 0);
	assert(health_buf_peak(&b, BUF_PEAK_MIN + BUF_PEAK_STEP, 3));
	assert(rounds(&b, 100, BUF_PEAK_MIN + BUF_PEAK_STEP, 3) == 0);
	/* drops with a low peak count too, and do not move the next peak threshold */
	b.next = 0;
	b.quiet = 0;
	assert(health_buf_peak(&b, 10, 4));
	assert(rounds(&b, 100, 10, 4) == 0);
	assert(health_buf_peak(&b, BUF_PEAK_MIN, 4));
	/* values carried by another event are not due again, during or after the quiet rounds */
	b = (struct buf_peak){ 0, 0, 0 };
	health_buf_reported(&b, BUF_PEAK_MIN + 5, 3);
	assert(rounds(&b, 100, BUF_PEAK_MIN + 5, 3) == 0);
	/* the next peak event is BUF_PEAK_STEP points above the reported peak */
	assert(rounds(&b, 100, BUF_PEAK_MIN + 5 + BUF_PEAK_STEP - 1, 3) == 0);
	assert(health_buf_peak(&b, BUF_PEAK_MIN + 5 + BUF_PEAK_STEP, 3));
	/* reported while still quiet; drops growing afterwards come out when the quiet ends */
	health_buf_reported(&b, BUF_PEAK_MIN + 5 + BUF_PEAK_STEP, 4);
	assert(rounds(&b, BUF_PEAK_QUIET - 1, BUF_PEAK_MIN + 5 + BUF_PEAK_STEP, 6) == 0);
	assert(health_buf_peak(&b, BUF_PEAK_MIN + 5 + BUF_PEAK_STEP, 6));
	assert(rounds(&b, 100, BUF_PEAK_MIN + 5 + BUF_PEAK_STEP, 6) == 0);
	/* the periodic log line: one every BUF_LOG_ROUNDS rounds, with the current values */
	for (b.next = 1; b.next < BUF_LOG_ROUNDS; b.next++)
		health_buf_log(20480, 262144, 153600, 2, 0, &ro);
	assert(log_calls == 0);
	/* bytes, as net_buf_stats gives them: 128 clusters of 2048 bytes */
	ro = (struct wifi_ui_reorder){ 3, 253, 12, 0, 2500, 4 };
	ro.rx_fifo_full = 1504;
	health_buf_log(24576, 262144, 194560, 7, 3, &ro);
	assert(log_calls == 1 && !strcmp(log_last, "health: net buffers 24/256 KB, peak 190 KB, 7 times full, 3 cluster failures; reorder 3 held, 253 free, 12 timed out, uplink BA no; ra0 rx dropped 2500, radio rx fifo full 1504, 4 stations\n"));
	ro.uplink_ba = 1;
	for (b.next = 0; b.next < 2 * BUF_LOG_ROUNDS; b.next++)
		health_buf_log(20480, 262144, 194560, 7, 0, &ro);
	assert(log_calls == 3 && strstr(log_last, "uplink BA yes; "));
	ro.uplink_ba = -1;
	for (b.next = 0; b.next < BUF_LOG_ROUNDS; b.next++)
		health_buf_log(20480, 262144, 194560, 7, 0, &ro);
	assert(log_calls == 4 && strstr(log_last, "uplink BA -; "));
	/* discarded frames by reason, and the channel: 0, half, maximum, not measured */
	ro.rx_drops = 2500;
	ro.rx_dup = 2000;
	ro.rx_unknown = 300;
	ro.rx_refused = 40;
	ro.rx_short = 5;
	for (b.next = 0; b.next < BUF_LOG_ROUNDS; b.next++)
		health_buf_log(20480, 262144, 194560, 7, 0, &ro);
	assert(!strcmp(log_detail, "health: ra0 rx dropped detail: 2000 duplicate, 300 unknown sender, 40 refused, 5 short, 155 other; channel busy 0%\n"));
	ro.chan_busy = 50;
	for (b.next = 0; b.next < BUF_LOG_ROUNDS; b.next++)
		health_buf_log(20480, 262144, 194560, 7, 0, &ro);
	assert(strstr(log_detail, "; channel busy 50%\n"));
	ro.chan_busy = 100;
	for (b.next = 0; b.next < BUF_LOG_ROUNDS; b.next++)
		health_buf_log(20480, 262144, 194560, 7, 0, &ro);
	assert(strstr(log_detail, "; channel busy 100%\n"));
	/* not measured: no channel part; a total read before its parts gives no negative rest */
	ro.chan_busy = -1;
	ro.rx_drops = 1;
	for (b.next = 0; b.next < BUF_LOG_ROUNDS; b.next++)
		health_buf_log(20480, 262144, 194560, 7, 0, &ro);
	assert(strstr(log_detail, "5 short, 0 other\n") && !strstr(log_detail, "channel"));
	/* the longest line fits */
	ro.rx_dup = ro.rx_unknown = ro.rx_refused = ro.rx_short = 4294967295u;
	ro.chan_busy = 100;
	for (b.next = 0; b.next < BUF_LOG_ROUNDS; b.next++)
		health_buf_log(20480, 262144, 194560, 7, 0, &ro);
	assert(strstr(log_detail, "channel busy 100%\n"));
	puts("PASS: network buffer peak and drop events, periodic log lines");
	return 0;
}
