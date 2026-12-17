/* Host test for the LED functions (init/led_func.c) and their interplay with the LED night
 * setting (init/sched.c). Built by tools/test_wifi_ui.py with -DLED_FUNC_HOST_TEST -DSCHED_HOST_TEST. */
#include <assert.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include "../ra305x_ap_adv/ra305x_router/init/sched.c"
#include "../ra305x_ap_adv/ra305x_router/init/led_func.c"

/* GPIO1_MODE with every group in its own function (0) except those given as GPIO (field 01) */
#define G_I2S	(1UL << 6)
#define G_GPIO0	(1UL << 0)
#define G_REFCLK	(1UL << 18)
#define G_PERST	(1UL << 16)
#define G_WDT	(1UL << 14)
#define G_UART1	(1UL << 24)
#define G_SPI	(1UL << 12)
#define G_UART0	(1UL << 8)

/* every entry unused */
static void es_clear(struct led_entry *es)
{
	int i;
	for (i = 0; i < LED_ENTRIES; i++)
		assert(!led_entry_parse("", &es[i]));
}

static int lit_ticks(int pattern, int traffic)
{
	unsigned int t;
	int n = 0;
	for (t = 0; t < 8; t++)
		n += led_pattern_lit(pattern, t, traffic);
	return n;
}

int main(void)
{
	struct led_entry e, es[LED_ENTRIES];
	struct led_inputs in = { 0, 0, 0, 0 };
	unsigned char plan[LED_PIN_MAX + 1];
	char buf[32], msg[96];
	unsigned long all = G_I2S | G_GPIO0 | G_REFCLK | G_PERST | G_WDT | G_UART1 | G_SPI | G_UART0;
	int p, f;

	/* parsing: empty = unused; strict "<pin>;<high|low>;<function>" */
	assert(!led_entry_parse("", &e) && e.pin == -1);
	assert(!led_entry_parse("44;low;activity", &e) && e.pin == 44 && !e.high && e.func == LED_F_ACTIVITY);
	assert(!led_entry_parse("0;high;hardware", &e) && e.pin == 0 && e.high && e.func == LED_F_HARDWARE);
	assert(!led_entry_parse("37;high;uplink", &e) && e.func == LED_F_UPLINK);
	for (f = 0; f < LED_F_NUM; f++) {
		snprintf(buf, sizeof buf, "11;low;%s", led_func_names[f]);
		assert(!led_entry_parse(buf, &e) && e.func == f);
	}
	assert(led_entry_parse("47;high;on", &e) && e.pin == -1);
	assert(led_entry_parse("-1;high;on", &e) && led_entry_parse("044;high;on", &e) && led_entry_parse(";high;on", &e));
	assert(led_entry_parse("44;High;on", &e) && led_entry_parse("44;high;On", &e) && led_entry_parse("44;high;on;", &e));
	assert(led_entry_parse("44;high", &e) && led_entry_parse("44;on", &e) && led_entry_parse("44 ;high;on", &e) && led_entry_parse("44;high;blink", &e));
	/* format: round trip, 46;high;activity fits 24 bytes (the CGI buffer) */
	e.pin = 46; e.high = 1; e.func = LED_F_ACTIVITY;
	led_entry_format(&e, buf, 24);
	assert(!strcmp(buf, "46;high;activity"));
	e.pin = -1;
	led_entry_format(&e, buf, sizeof buf);
	assert(!buf[0]);

	/* safe pins: LED pins always; reset, SPI flash, CS1, UART0, EPHY 1-4 and 30-35 never;
	 * the others only when their group is in GPIO mode */
	for (p = 39; p <= 44; p++)
		assert(!led_pin_reject(p, 0) && !led_pin_reject(p, all));
	assert(led_pin_reject(BOARD_RESET_GPIO, all) && !strcmp(led_pin_reject(BOARD_RESET_GPIO, all), "reset button"));
	for (p = 6; p <= 13; p++)
		assert(p == 11 ? !led_pin_reject(p, all) : led_pin_reject(p, all) != NULL);
	for (p = 22; p <= 35; p++)
		assert(led_pin_reject(p, 0xffffffffUL));
	assert(!strcmp(led_pin_reject(7, all), "SPI flash") && !strcmp(led_pin_reject(12, all), "UART0, serial console"));
	assert(led_pin_reject(37, 0) && !led_pin_reject(37, G_REFCLK) && led_pin_reject(37, G_REFCLK << 1));
	assert(led_pin_reject(36, 0) && !led_pin_reject(36, G_PERST));
	assert(led_pin_reject(0, 0) && !led_pin_reject(0, G_I2S) && !led_pin_reject(3, G_I2S) && led_pin_reject(0, 2UL << 6));
#if BOARD_LV_WR01M
	assert(led_pin_reject(45, 0) && !led_pin_reject(45, G_UART1) && !led_pin_reject(46, G_UART1) && led_pin_reject(45, 3UL << 24));
#else
	/* HX7628_L2: GPIO45 is the reset button, GPIO46 is in the UART1 group */
	assert(led_pin_reject(45, G_UART1) && !strcmp(led_pin_reject(45, G_UART1), "reset button") && !led_pin_reject(46, G_UART1));
#endif
	assert(led_pin_reject(11, 0) && !led_pin_reject(11, G_GPIO0) && led_pin_reject(11, 3));
	assert(led_pin_reject(-1, all) && led_pin_reject(47, all));

	/* a set of entries: usable pins, no pin twice */
	es_clear(es);
	led_entry_parse("44;low;activity", &es[0]);
	led_entry_parse("37;low;uplink", &es[1]);
	led_entry_parse("", &es[2]);
	assert(!led_entries_check(es, LED_ENTRIES, G_REFCLK, msg, sizeof msg));
	assert(led_entries_check(es, LED_ENTRIES, 0, msg, sizeof msg) && strstr(msg, "LED 2: GPIO 37 cannot be used (REFCLK"));
	led_entry_parse("44;high;on", &es[2]);
	assert(led_entries_check(es, LED_ENTRIES, G_REFCLK, msg, sizeof msg) && !strcmp(msg, "LED 3: GPIO 44 is already used by LED 1"));
	char rs[16];
	snprintf(rs, sizeof rs, "%d;high;on", BOARD_RESET_GPIO);
	led_entry_parse(rs, &es[2]);
	assert(led_entries_check(es, LED_ENTRIES, G_REFCLK, msg, sizeof msg) && strstr(msg, "reset button"));

	/* five entries (LED1..LED5): all five checked, a duplicate in LED 5 is refused */
	assert(LED_ENTRIES == 5);
	es_clear(es);
	led_entry_parse("39;high;on", &es[0]);
	led_entry_parse("40;high;off", &es[1]);
	led_entry_parse("41;low;clients", &es[2]);
	led_entry_parse("42;low;signal", &es[3]);
	led_entry_parse("43;high;activity", &es[4]);
	assert(!led_entries_check(es, LED_ENTRIES, 0, msg, sizeof msg));
	led_plan(es, LED_ENTRIES, 0, &in, plan);
	for (p = 0; p <= LED_PIN_MAX; p++)
		assert(plan[p] == (p >= 39 && p <= 43 ? LED_PIN_DRIVE : LED_PIN_KEEP));
	led_entry_parse("39;low;uplink", &es[4]);
	assert(led_entries_check(es, LED_ENTRIES, 0, msg, sizeof msg) && !strcmp(msg, "LED 5: GPIO 39 is already used by LED 1"));
	led_entry_parse("38;low;uplink", &es[4]);
	assert(led_entries_check(es, LED_ENTRIES, 0, msg, sizeof msg) && strstr(msg, "LED 5: GPIO 38"));

	/* state machine: what each function shows */
	memset(&in, 0, sizeof in);

	assert(led_func_pattern(LED_F_HARDWARE, &in) == LED_P_HW);
	assert(led_func_pattern(LED_F_OFF, &in) == LED_P_OFF && led_func_pattern(LED_F_ON, &in) == LED_P_ON);
	assert(led_func_pattern(LED_F_UPLINK, &in) == LED_P_OFF);		/* no Wi-Fi uplink configured */
	in.uplink_cfg = 1;
	assert(led_func_pattern(LED_F_UPLINK, &in) == LED_P_SLOW);		/* configured, not connected */
	assert(led_func_pattern(LED_F_SIGNAL, &in) == LED_P_OFF);
	in.uplink_up = 1; in.rssi = -50;
	assert(led_func_pattern(LED_F_UPLINK, &in) == LED_P_ON && led_func_pattern(LED_F_SIGNAL, &in) == LED_P_ON);
	in.rssi = -65;
	assert(led_func_pattern(LED_F_SIGNAL, &in) == LED_P_ON);
	in.rssi = -66;
	assert(led_func_pattern(LED_F_SIGNAL, &in) == LED_P_SLOW);
	in.rssi = 0;
	assert(led_func_pattern(LED_F_SIGNAL, &in) == LED_P_ON);		/* signal unknown: not shown as weak */
	in.uplink_cfg = 0;
	assert(led_func_pattern(LED_F_SIGNAL, &in) == LED_P_OFF && led_func_pattern(LED_F_UPLINK, &in) == LED_P_OFF);
	assert(led_func_pattern(LED_F_CLIENTS, &in) == LED_P_OFF);
	in.clients = 2;
	assert(led_func_pattern(LED_F_CLIENTS, &in) == LED_P_ON);
	assert(led_func_pattern(LED_F_ACTIVITY, &in) == LED_P_ACTIVITY);
	/* blinking at 250 ms ticks: slow 1 Hz (2 ticks on, 2 off), activity 2 Hz only with traffic */
	assert(lit_ticks(LED_P_ON, 0) == 8 && lit_ticks(LED_P_OFF, 1) == 0);
	assert(lit_ticks(LED_P_SLOW, 0) == 4 && led_pattern_lit(LED_P_SLOW, 0, 0) && led_pattern_lit(LED_P_SLOW, 1, 0) && !led_pattern_lit(LED_P_SLOW, 2, 0));
	assert(lit_ticks(LED_P_ACTIVITY, 0) == 0 && lit_ticks(LED_P_ACTIVITY, 1) == 4 && led_pattern_lit(LED_P_ACTIVITY, 0, 1) && !led_pattern_lit(LED_P_ACTIVITY, 1, 1));
	assert(lit_ticks(LED_P_HW, 1) == 0);

	/* night interplay: SYS_LED "22:30-07:00" at 23:00 is dark; then LED pins 39..44 are GPIO
	 * inputs (also those with an entry) and the other entry pins are driven off */
	{
		int mode, from, to, dark;
		es_clear(es);
		led_entry_parse("44;low;activity", &es[0]);
		led_entry_parse("37;low;on", &es[1]);
		led_entry_parse("43;high;hardware", &es[2]);
		assert(!sched_led_parse("22:30-07:00", &mode, &from, &to));
		dark = sched_led_dark(mode, from, to, 23 * 60, 1);
		assert(dark);
		assert(led_entry_pattern(&es[0], dark, &in) == LED_P_HW && led_entry_pattern(&es[1], dark, &in) == LED_P_OFF);
		led_plan(es, LED_ENTRIES, dark, &in, plan);
		for (p = 0; p <= LED_PIN_MAX; p++)
			assert(plan[p] == (p >= 39 && p <= 44 ? LED_PIN_INPUT : p == 37 ? LED_PIN_DRIVE : LED_PIN_KEEP));
		/* hardware entry on a plain GPIO while dark: driven off too */
		led_entry_parse("11;high;hardware", &es[2]);
		assert(led_entry_pattern(&es[2], dark, &in) == LED_P_OFF);
		/* day (07:00): entry pins with a function are driven, hardware and other LED pins keep their function */
		dark = sched_led_dark(mode, from, to, 7 * 60, 1);
		assert(!dark);
		led_entry_parse("43;high;hardware", &es[2]);
		led_plan(es, LED_ENTRIES, dark, &in, plan);
		for (p = 0; p <= LED_PIN_MAX; p++)
			assert(plan[p] == (p == 44 || p == 37 ? LED_PIN_DRIVE : LED_PIN_KEEP));
		assert(led_entry_pattern(&es[2], dark, &in) == LED_P_HW);
		/* time unknown: the window is not applied, the functions are */
		assert(!sched_led_dark(mode, from, to, 23 * 60, 0));
		/* "off": dark at any time */
		assert(!sched_led_parse("off", &mode, &from, &to) && sched_led_dark(mode, from, to, 0, 0));
		/* no entries: only the night setting acts (nothing changes by day) */
		es_clear(es);
		for (p = 0; p < LED_ENTRIES; p++)
			led_entry_parse("", &es[p]);
		led_plan(es, LED_ENTRIES, 0, &in, plan);
		for (p = 0; p <= LED_PIN_MAX; p++)
			assert(plan[p] == LED_PIN_KEEP);
	}
	puts("PASS: LED functions (format, safe pins, checks, state machine, blinking, night setting interplay)");
	return 0;
}
