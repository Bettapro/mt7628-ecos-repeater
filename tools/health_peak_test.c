/* Host test for the network buffer peak and drop events (init/health.c): health_buf_peak,
 * health_buf_reported and their defines are cut from the source by tools/test_wifi_ui.py and pasted at IMPLEMENTATION. */
#include <assert.h>
#include <stdio.h>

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
	puts("PASS: network buffer peak and drop events");
	return 0;
}
