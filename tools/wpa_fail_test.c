/* Host test for the wrong-password report limiter (init/wpa_fail.c).
 * Built by tools/test_wifi_ui.py with -DWPA_FAIL_HOST_TEST. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../ra305x_ap_adv/ra305x_router/init/wpa_fail.c"

static const unsigned char A[6] = { 2, 0, 0, 0, 0, 1 }, B[6] = { 2, 0, 0, 0, 0, 2 };

int main(void)
{
	unsigned char mac[6];
	int bss, i;
	unsigned long t;

	/* clock far ahead of the report times used below: they are all old enough to be taken */
	wf_host_ticks = 100ULL * 100000;

	/* the first report passes; the same client every second is held for 60 s */
	assert(wpa_fail_note(A, 0, 1000) == 1);
	for (t = 1001; t < 1060; t++) assert(wpa_fail_note(A, 0, t) == 0);
	assert(wpa_fail_take(mac, &bss) && !memcmp(mac, A, 6) && bss == 0);
	assert(!wpa_fail_take(mac, &bss));
	assert(wpa_fail_note(A, 2, 1060) == 1);
	assert(wpa_fail_take(mac, &bss) && bss == 2);

	/* another client within 5 s of any report is held (flood guard), after 5 s it passes */
	assert(wpa_fail_note(B, 1, 1062) == 0);
	assert(wpa_fail_note(B, 1, 1065) == 1);
	assert(wpa_fail_take(mac, &bss) && !memcmp(mac, B, 6) && bss == 1);

	/* many MACs: one every 5 s at most, the table replaces the oldest entry without losing the limit */
	{
		unsigned char m[6] = { 4, 0, 0, 0, 0, 0 };
		int accepted = 0;
		for (t = 2000; t < 2100; t++) {
			m[5] = (unsigned char)(t % 50);
			m[4] = (unsigned char)(t / 50);
			accepted += wpa_fail_note(m, 0, t);
			while (wpa_fail_take(mac, &bss)) ;
		}
		assert(accepted == 20); /* 100 s / 5 s */
	}

	/* the queue holds WF_QUEUE reports when nobody takes them; the rest is dropped */
	{
		unsigned char m[6] = { 6, 0, 0, 0, 0, 0 };
		int accepted = 0;
		for (i = 0; i < 10; i++) {
			m[5] = (unsigned char)i;
			accepted += wpa_fail_note(m, 0, 5000 + 6 * i);
		}
		assert(accepted == WF_QUEUE);
		for (i = 0; i < WF_QUEUE; i++) assert(wpa_fail_take(mac, &bss) && mac[5] == i); /* oldest first */
		assert(!wpa_fail_take(mac, &bss));
	}

	/* wpa_fail_report() tells the driver whether the report was accepted (ticks = 100 per second) */
	{
		unsigned char m[6] = { 8, 0, 0, 0, 0, 1 };
		while (wpa_fail_take(mac, &bss)) ;
		wf_host_ticks = 100ULL * 9000;
		assert(wpa_fail_report(m, 1) == 1);
		wf_host_ticks += 100ULL * 30;
		assert(wpa_fail_report(m, 1) == 0); /* same client within 60 s */
		wf_host_ticks += 100ULL * 31;
		assert(wpa_fail_report(m, 1) == 2); /* 61 s later, with the one left out */
		wf_host_ticks += 100ULL * WF_SETTLE;
		assert(wpa_fail_take(mac, &bss) && !memcmp(mac, m, 6) && bss == 1);
	}

	/* the next accepted report carries the number of the refused ones, once */
	{
		unsigned char m[6] = { 9, 0, 0, 0, 0, 1 }, o[6] = { 9, 0, 0, 0, 0, 2 };
		while (wpa_fail_take(mac, &bss)) ;
		wf_host_ticks = 100ULL * 15000;
		assert(wpa_fail_report(m, 0) == 1);
		for (i = 0; i < 3; i++) assert(wpa_fail_report(m, 0) == 0);
		assert(wpa_fail_report(o, 0) == 0);
		wf_host_ticks += 100ULL * WF_GLOBAL_HOLD;
		assert(wpa_fail_report(o, 0) == 5);
		wf_host_ticks += 100ULL * WF_MAC_HOLD;
		assert(wpa_fail_report(o, 0) == 1);
		wf_host_ticks += 100ULL * WF_SETTLE;
		while (wpa_fail_take(mac, &bss)) ;
	}

	/* a report waits WF_SETTLE seconds; a client that gets in meanwhile is not reported */
	{
		unsigned char m[6] = { 10, 0, 0, 0, 0, 1 }, o[6] = { 10, 0, 0, 0, 0, 2 };
		while (wpa_fail_take(mac, &bss)) ;
		wf_host_ticks = 100ULL * 20000;
		assert(wpa_fail_report(m, 0) == 1);
		wf_host_ticks += 100ULL * (WF_SETTLE - 1);
		assert(!wpa_fail_take(mac, &bss));
		assert(wpa_fail_report(o, 1) == 1);
		wpa_fail_forget(m);
		wf_host_ticks += 100ULL * WF_SETTLE;
		assert(wpa_fail_take(mac, &bss) && !memcmp(mac, o, 6) && bss == 1); /* the other one stays */
		assert(!wpa_fail_take(mac, &bss));
		/* after the success a new failure of that client is not held for 60 s */
		assert(wpa_fail_report(m, 0) == 1);
		wf_host_ticks += 100ULL * WF_SETTLE;
		assert(wpa_fail_take(mac, &bss) && !memcmp(mac, m, 6));
		/* a success without a waiting report keeps the 60 s limit */
		wpa_fail_forget(m);
		assert(wpa_fail_report(m, 0) == 0);
	}

	puts("PASS: wrong Wi-Fi password reports (per client and global rate limit, queue)");
	return 0;
}
