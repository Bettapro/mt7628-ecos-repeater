/* Host test for the buttons (init/btn_func.c): entry parsing and formatting, usable pins,
 * checks against LED pins, debounce and press timing. Built by tools/test_wifi_ui.py with
 * -DLED_FUNC_HOST_TEST -DBTN_FUNC_HOST_TEST. */
#include <assert.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include "../ra305x_ap_adv/ra305x_router/init/led_func.c"
#include "../ra305x_ap_adv/ra305x_router/init/btn_func.c"

/* GPIO1_MODE fields set to GPIO (01), see led_groups in init/led_func.c */
#define G_GPIO0		(1UL << 0)
#define G_I2C		(1UL << 20)
#define G_REFCLK	(1UL << 18)
#define G_UART1		(1UL << 24)

/* samples of raw for ms each; the events seen, in order, as a string of digits */
static void run(struct btn_state *s, const char *raws, unsigned int ms, unsigned int long_ms, char *ev)
{
	int n = 0;
	for (; *raws; raws++) {
		int e = btn_step(s, *raws == '1', ms, long_ms);
		if (e != BTN_EV_NONE)
			ev[n++] = (char)('0' + e);
	}
	ev[n] = 0;
}

int main(void)
{
	struct btn_entry e[BTN_ENTRIES], x;
	struct btn_state s;
	char buf[64], msg[96], ev[64], raws[200];
	int led_none[LED_ENTRIES] = { -1, -1, -1, -1, -1 }, led_11[LED_ENTRIES] = { -1, 11, -1, -1, -1 };
	unsigned long g = G_GPIO0 | G_I2C | G_REFCLK | G_UART1;
	int i;

	/* actions */
	assert(btn_action_parse("none") == BTN_A_NONE && btn_action_parse("reboot") == BTN_A_REBOOT);
	assert(btn_action_parse("leds") == BTN_A_LEDS && btn_action_parse("uplink") == BTN_A_UPLINK);
	assert(btn_action_parse("") < 0 && btn_action_parse("factory") < 0 && btn_action_parse(NULL) < 0);

	/* parsing: unused, valid, invalid (an invalid entry reads as unused) */
	assert(!btn_entry_parse("", &x) && x.pin == -1);
	assert(!btn_entry_parse("11;low;leds;uplink", &x) && x.pin == 11 && !x.high && x.short_act == BTN_A_LEDS && x.long_act == BTN_A_UPLINK);
	assert(!btn_entry_parse("46;high;none;reboot", &x) && x.pin == 46 && x.high && x.short_act == BTN_A_NONE && x.long_act == BTN_A_REBOOT);
	{
		static const char *const bad[] = { "47;low;none;none", "11;low;leds", "11;low;leds;", "11;mid;leds;none",
			"11;low;leds;uplink;", "x;low;none;none", ";low;none;none", "111;low;none;none", "11;low;factory;none",
			"11;low;none;none ", "11 ;low;none;none", "11;low;verylongactionname;none" };
		for (i = 0; i < (int)(sizeof bad / sizeof bad[0]); i++) {
			assert(btn_entry_parse(bad[i], &x) && x.pin == -1);
		}
	}
	/* format and parse again */
	assert(!btn_entry_parse("5;high;uplink;leds", &x));
	btn_entry_format(&x, buf, sizeof buf);
	assert(!strcmp(buf, "5;high;uplink;leds"));
	x.pin = -1;
	btn_entry_format(&x, buf, sizeof buf);
	assert(!buf[0]);

	/* pins: never the reset button, the LED pins 39-44, SPI flash or UART0; other groups only in GPIO mode */
	assert(btn_pin_reject(BOARD_RESET_GPIO, g) && strstr(btn_pin_reject(BOARD_RESET_GPIO, g), "reset button"));
	for (i = 39; i <= 44; i++)
		assert(btn_pin_reject(i, g));
	assert(btn_pin_reject(8, g) && btn_pin_reject(12, g) && btn_pin_reject(47, g) && btn_pin_reject(-1, g));
#if BOARD_LV_WR01M
	assert(!btn_pin_reject(11, g) && !btn_pin_reject(4, g) && !btn_pin_reject(37, g) && !btn_pin_reject(45, g));
#else
	/* HX7628_L2: GPIO45 is the reset button, so it is not a free button pin */
	assert(!btn_pin_reject(11, g) && !btn_pin_reject(4, g) && !btn_pin_reject(37, g) && btn_pin_reject(45, g));
#endif
	assert(btn_pin_reject(11, 0) && btn_pin_reject(37, 0) && btn_pin_reject(45, 0));

	/* entries: usable, each pin once, none on an LED pin */
	for (i = 0; i < BTN_ENTRIES; i++)
		assert(!btn_entry_parse("", &e[i]));
	assert(!btn_entries_check(e, BTN_ENTRIES, g, led_none, LED_ENTRIES, msg, sizeof msg));
	assert(!btn_entry_parse("11;low;leds;none", &e[0]) && !btn_entry_parse("37;low;uplink;reboot", &e[1]));
	assert(!btn_entries_check(e, BTN_ENTRIES, g, led_none, LED_ENTRIES, msg, sizeof msg));
	assert(btn_entries_check(e, BTN_ENTRIES, g, led_11, LED_ENTRIES, msg, sizeof msg) && strstr(msg, "LED 2"));
	assert(!btn_entry_parse("11;high;none;none", &e[1]));
	assert(btn_entries_check(e, BTN_ENTRIES, g, led_none, LED_ENTRIES, msg, sizeof msg) && strstr(msg, "already used by button 1"));
	assert(!btn_entry_parse("38;low;none;none", &e[1]));
	assert(btn_entries_check(e, BTN_ENTRIES, g, led_none, LED_ENTRIES, msg, sizeof msg) && strstr(msg, "Button 2"));
	assert(!btn_entry_parse("11;low;none;none", &e[0]) && !btn_entry_parse("", &e[1]));
	assert(btn_entries_check(e, BTN_ENTRIES, 0, led_none, LED_ENTRIES, msg, sizeof msg) && strstr(msg, "not in GPIO mode"));

	/* timing, 50 ms samples: a one-sample glitch is no press */
	memset(&s, 0, sizeof s);
	run(&s, "0010000", 50, 3000, ev);
	assert(!ev[0]);
	/* short press: press after two samples, short on release (two samples) */
	memset(&s, 0, sizeof s);
	run(&s, "00111110000", 50, 3000, ev);
	assert(!strcmp(ev, "13"));	/* PRESS, SHORT */
	/* bounce while pressed does not end the press */
	memset(&s, 0, sizeof s);
	run(&s, "0011101111000", 50, 3000, ev);
	assert(!strcmp(ev, "13"));
	/* long press: 3 s held gives LONG_REACHED once, then LONG on release */
	memset(&s, 0, sizeof s);
	memset(raws, '1', 70);	/* 3.5 s */
	raws[70] = 0;
	strcat(raws, "000");
	run(&s, raws, 50, 3000, ev);
	assert(!strcmp(ev, "124"));	/* PRESS, LONG_REACHED, LONG */
	/* just under the threshold: still short */
	memset(&s, 0, sizeof s);
	memset(raws, '1', 58);	/* held about 2.85 s after the press is accepted */
	raws[58] = 0;
	strcat(raws, "00");
	run(&s, raws, 50, 3000, ev);
	assert(!strcmp(ev, "13"));
	/* reset button: 5 s for the factory defaults; 4.5 s is a short press */
	memset(&s, 0, sizeof s);
	memset(raws, '1', 92);
	raws[92] = 0;
	strcat(raws, "00");
	run(&s, raws, 50, BTN_FACTORY_MS, ev);
	assert(!strcmp(ev, "13"));
	memset(&s, 0, sizeof s);
	memset(raws, '1', 104);
	raws[104] = 0;
	strcat(raws, "00");
	run(&s, raws, 50, BTN_FACTORY_MS, ev);
	assert(!strcmp(ev, "124"));
	/* held at the start (state from the level now): nothing until released and pressed again */
	memset(&s, 0, sizeof s);
	s.pressed = 1;
	run(&s, "1111", 50, 3000, ev);
	assert(!ev[0] || !strcmp(ev, "2"));	/* at most the long mark of the old press, never a press */
	/* 3.6.11: a button already held when the state is loaded (boot, `button test`, new pin)
	 * is ignored until released: no factory reset or short press from a hold through boot */
	btn_state_from(&s, 1);
	memset(raws, '1', 140);	/* 7 s: past the 5 s factory hold */
	raws[140] = 0;
	strcat(raws, "000");
	run(&s, raws, 50, BTN_FACTORY_MS, ev);
	assert(!ev[0]);	/* no LONG_REACHED, no LONG, no SHORT */
	run(&s, "0011100", 50, BTN_FACTORY_MS, ev);
	assert(!strcmp(ev, "13"));	/* the next press counts */
	btn_state_from(&s, 1);
	run(&s, "1100", 50, 3000, ev);
	assert(!ev[0]);	/* a short hold from boot: no restart either */
	btn_state_from(&s, 0);
	assert(!s.pressed && !s.held_ms);
	run(&s, "0111100", 50, 3000, ev);
	assert(!strcmp(ev, "13"));	/* released at load: counts at once */
	/* a bounce at the release of a stale hold is not a new press */
	btn_state_from(&s, 1);
	run(&s, "11001000", 50, 3000, ev);
	assert(!ev[0]);
	assert(BTN_FACTORY_MS == 5000 && BTN_LONG_MS == 3000 && BTN_POLL_MS == 50);
	/* B22: factory reset refused, settings untouched, while the firmware install is incomplete */
	{
		int n = 0;
		void count_reset(void) { n++; }
		assert(btn_factory_reset(1, count_reset) == 0 && n == 0);
		assert(btn_factory_reset(0, count_reset) == 1 && n == 1);
	}
	puts("btn_func_test: all checks passed");
	return 0;
}
