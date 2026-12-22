/* Host test for the socket and radio supervision (init/health.c): everything between GROW_QUIET
 * and the log clock is cut from the source by tools/test_wifi_ui.py and pasted at IMPLEMENTATION. */
#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <restart_reason.h>
#include <wifi_clients.h>

#define MON_CMD_REBOOT		3
#define BUF_LOG_ROUNDS		120

static char last_log[200], last_event[96], calls[32];
static int logs, events, reboots;
static unsigned int sock_total = 256, sock_free = 200, sock_fails;
static unsigned long sock_drops;
static struct wifi_ui_radio radio;
static int radio_dev = 1;

static void diag_printf(const char *fmt, ...)
{
	va_list ap;

	va_start(ap, fmt);
	vsnprintf(last_log, sizeof(last_log), fmt, ap);
	va_end(ap);
	logs++;
}

static void health_event(const char *fmt, ...)
{
	va_list ap;

	va_start(ap, fmt);
	vsnprintf(last_event, sizeof(last_event), fmt, ap);
	va_end(ap);
	events++;
}

static void net_sock_stats(unsigned int *total, unsigned int *free_now, unsigned int *fails, unsigned long *drops)
{
	*total = sock_total;
	*free_now = sock_free;
	*fails = sock_fails;
	*drops = sock_drops;
}

void restart_reason_set(int reason, int detail)
{
	assert(reason == RR_SOCKETS && detail == 0);
	strcat(calls, "R");
}

static int mon_snd_cmd(int cmd)
{
	assert(cmd == MON_CMD_REBOOT);
	strcat(calls, "M");
	reboots++;
	return 0;
}

static void *ra0_dev(void)
{
	return radio_dev ? &radio : NULL;
}

int wifi_ui_get_radio(void *dev, struct wifi_ui_radio *r)
{
	assert(dev == &radio);
	*r = radio;
	return 1;
}

/* IMPLEMENTATION */

int main(void)
{
	/* a growing counter: at once, then at most once every GROW_QUIET rounds */
	{
		struct grow g = { 0, 0 };
		unsigned long more = 0;
		int i;

		assert(!health_grew(&g, 0, &more));
		assert(health_grew(&g, 3, &more) && more == 3);
		for (i = 0; i < GROW_QUIET - 1; i++)
			assert(!health_grew(&g, 5 + i, &more));
		assert(health_grew(&g, 20, &more) && more == 17);
		for (i = 0; i < 3 * GROW_QUIET; i++)
			assert(!health_grew(&g, 20, &more));
		assert(health_grew(&g, 21, &more) && more == 1);	/* quiet over: at once */
		for (i = 0; i < GROW_QUIET; i++)
			health_grew(&g, 21, &more);
		assert(health_grew(&g, 2, &more) && more == 2);	/* the counter started again */
	}
	/* hysteresis of the free sockets */
	{
		int low = 0;

		assert(!health_sock_low(&low, 256) && !health_sock_low(&low, SOCK_LOW));
		assert(health_sock_low(&low, SOCK_LOW - 1) == 1);
		assert(!health_sock_low(&low, 0) && !health_sock_low(&low, SOCK_LOW) && !health_sock_low(&low, SOCK_OK));
		assert(health_sock_low(&low, SOCK_OK + 1) == -1);
		assert(!health_sock_low(&low, SOCK_OK + 1) && !low);
	}
	/* rounds with no free socket */
	{
		unsigned int n = 0;
		int i;

		for (i = 0; i < SOCK_OUT_ROUNDS - 1; i++)
			assert(!health_sock_out(&n, 0, 7200));
		assert(!health_sock_out(&n, 1, 7200) && !n);		/* one free: from the start */
		for (i = 0; i < SOCK_OUT_ROUNDS - 1; i++)
			assert(!health_sock_out(&n, 0, 7200));
		assert(health_sock_out(&n, 0, 7200) && !n);
		/* never in the first hour: due at the first round after it */
		for (i = 0; i < 5 * SOCK_OUT_ROUNDS; i++)
			assert(!health_sock_out(&n, 0, 3600));
		assert(n == SOCK_OUT_ROUNDS && health_sock_out(&n, 0, 3601));
	}
	/* the round: events, log lines, restart */
	{
		int i;

		sock_total = 0;			/* zone not there: nothing happens */
		sock_free = 0;
		for (i = 0; i < 2 * SOCK_OUT_ROUNDS; i++)
			health_sockets(7200);
		assert(!events && !logs && !reboots);

		sock_total = 256;
		sock_free = 200;
		for (i = 0; i < BUF_LOG_ROUNDS - 1; i++)
			health_sockets(7200);
		assert(!events && !logs);
		health_sockets(7200);
		assert(logs == 1 && !strcmp(last_log, "health: sockets 200/256 free, 0 times none, 0 listen drops\n"));

		sock_drops = 4;
		health_sockets(7200);
		assert(logs == 2 && !strcmp(last_log, "health: 4 connection requests dropped (4 since start), sockets 200/256 free\n"));
		sock_drops = 9;
		health_sockets(7200);
		assert(logs == 2);		/* rate limited */

		sock_free = 10;
		health_sockets(7200);
		assert(events == 1 && !strcmp(last_event, "Only 10 of 256 sockets free (0 refused)"));
		sock_free = 100;
		health_sockets(7200);
		assert(events == 2 && !strcmp(last_event, "Sockets free again: 100 of 256"));

		sock_free = 0;
		for (i = 0; i < SOCK_OUT_ROUNDS - 1; i++)
			health_sockets(7200);
		assert(!reboots);
		health_sockets(7200);
		assert(reboots == 1 && !strcmp(calls, "RM") && !strcmp(last_event, "Restarting: no free socket for 5 min"));
	}
	/* radio: JSON member only when something happened, event only on a reset */
	{
		char out[200];
		int i;

		events = 0;
		health_radio();
		health_radio_json(out, sizeof(out));
		assert(!events && !out[0]);
		radio.bcn_recovery[1] = 3;
		health_radio();
		health_radio_json(out, sizeof(out));
		assert(!events);			/* beacon flushes alone are no reset */
		assert(!strcmp(out, ",\"radio\":{\"bcn\":[0,3,0,0,0,0,0,0],\"pse\":0,\"pse_fail\":0,\"dma\":0,\"dma_fail\":0}"));
		radio.pse_resets = 1;
		health_radio();
		assert(events == 1 && !strcmp(last_event, "Wi-Fi radio reset: PSE 1 (0 failed), DMA 0 (0 failed), beacon flushes 3"));
		health_radio();
		assert(events == 1);
		radio_dev = 0;
		health_radio();
		health_radio_json(out, sizeof(out));
		assert(events == 1 && !out[0]);
		radio_dev = 1;

		/* the longest member fits the buffer of the CGI; a short buffer gives nothing */
		for (i = 0; i < WIFI_UI_RADIO_BSS; i++)
			radio.bcn_recovery[i] = 4294967295u;
		radio.pse_resets = radio.pse_fails = radio.dma_resets = radio.dma_fails = 4294967295u;
		health_radio_json(out, sizeof(out));
		assert(out[0] && out[strlen(out) - 1] == '}' && strlen(out) < 199);
		health_radio_json(out, 40);
		assert(!out[0]);
	}
	puts("PASS: socket and radio supervision (thresholds, rate limit, restart rules, status member)");
	return 0;
}
