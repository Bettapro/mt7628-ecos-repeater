/* Buttons (page: System > Buttons, ACTION=button BTN_RST, BTN1, BTN2; console: button test).
 *
 * Reset button (BOARD_RESET_GPIO, GPIO38 on the LV-WR01M, active low): held 5 seconds or
 * more, the factory defaults are restored when it is released (always: so the device can be
 * recovered whatever the settings); a shorter press runs SYS_BTN_RST (empty: reboot, as the
 * original firmware did).
 * Extra buttons SYS_BTN1..2 = "<pin>;<low|high>;<short action>;<long action>" (empty:
 * unused); low/high = the level while the button is pressed; a press of 3 seconds or more is
 * a long press. Actions run when the button is released:
 *   none      nothing
 *   reboot    restart the device
 *   leds      LEDs off / on until the next change of the LED setting's time window
 *   uplink    reconnect to the main router (Wi-Fi uplink off and on again)
 * The button thread reads the pins every 50 ms; a level must last two samples (100 ms).
 * After a change of settings, and at boot, a button counts only from its next press.
 * Usable pins for extra buttons (btn_pin_reject): the LED rules (init/led_func.c: group
 * already a GPIO in GPIO1_MODE, never SPI flash, SPI CS1, UART0), minus the reset button and
 * the LED pins GPIO39..44; never a pin of an LED entry. The pin is made a GPIO input.
 * Console `button test [seconds]` (default 30, 5-120): prints every input pin that changes
 * level while you press the buttons, so the pin and the pressed level of a button can be
 * found; button actions (also the reset button) are paused meanwhile.
 * Built for the host with -DBTN_FUNC_HOST_TEST (tools/btn_func_test.c): parsing, checks and
 * timing only. */
#ifndef BTN_FUNC_HOST_TEST
#include <cyg/kernel/kapi.h>
#include <cyg/infra/diag.h>
#include <cyg/hal/hal_io.h>
#include <cfg_def.h>
#include <cfg_id.h>
#endif
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <board_profile.h>
#include <led_func.h>
#include <btn_func.h>
#include <restart_reason.h>

const char *const btn_action_names[BTN_A_NUM] = { "none", "reboot", "leds", "uplink" };

int btn_action_parse(const char *s)
{
	int a;

	for (a = 0; a < BTN_A_NUM; a++)
		if (s && !strcmp(s, btn_action_names[a]))
			return a;
	return -1;
}

/* "" (unused) or "<pin>;<low|high>;<short>;<long>"; 0 if valid. Invalid: *e unused. */
int btn_entry_parse(const char *s, struct btn_entry *e)
{
	char a[2][12];
	int pin = 0, n = 0, high, i, act[2];

	e->pin = -1;
	e->high = 0;
	e->short_act = e->long_act = BTN_A_NONE;
	if (!s || !s[0])
		return 0;
	for (; *s >= '0' && *s <= '9'; s++, n++)
		pin = pin * 10 + *s - '0';
	if (!n || n > 2 || pin > BTN_PIN_MAX || *s++ != ';')
		return -1;
	if (!strncmp(s, "high;", 5)) {
		high = 1;
		s += 5;
	} else if (!strncmp(s, "low;", 4)) {
		high = 0;
		s += 4;
	} else
		return -1;
	for (i = 0; i < 2; i++) {
		for (n = 0; *s && *s != ';' && n < (int)sizeof(a[i]) - 1; s++)
			a[i][n++] = *s;
		a[i][n] = 0;
		if (i == 0 && *s++ != ';')
			return -1;
		act[i] = btn_action_parse(a[i]);
		if (act[i] < 0)
			return -1;
	}
	if (*s)
		return -1;
	e->pin = pin;
	e->high = high;
	e->short_act = act[0];
	e->long_act = act[1];
	return 0;
}

void btn_entry_format(const struct btn_entry *e, char *out, int len)
{
	if (e->pin < 0)
		out[0] = 0;
	else
		snprintf(out, len, "%d;%s;%s;%s", e->pin, e->high ? "high" : "low",
			btn_action_names[e->short_act], btn_action_names[e->long_act]);
}

const char *btn_pin_reject(int pin, unsigned long gpio1)
{
	if (pin < 0 || pin > BTN_PIN_MAX)
		return "no such GPIO";
	if (pin == BOARD_RESET_GPIO)
		return "reset button: set its short press above";
	if (pin >= 39 && pin <= 44)
		return "Ethernet or Wi-Fi LED pin";
	return led_pin_reject(pin, gpio1);
}

int btn_entries_check(const struct btn_entry *e, int n, unsigned long gpio1, const int *led_pins, int nled, char *msg, int len)
{
	int i, j;

	for (i = 0; i < n; i++) {
		const char *why;
		if (e[i].pin < 0)
			continue;
		why = btn_pin_reject(e[i].pin, gpio1);
		if (why) {
			snprintf(msg, len, "Button %d: GPIO %d cannot be used (%s)", i + 1, e[i].pin, why);
			return -1;
		}
		for (j = 0; j < i; j++)
			if (e[j].pin == e[i].pin) {
				snprintf(msg, len, "Button %d: GPIO %d is already used by button %d", i + 1, e[i].pin, j + 1);
				return -1;
			}
		for (j = 0; j < nled; j++)
			if (led_pins[j] == e[i].pin) {
				snprintf(msg, len, "Button %d: GPIO %d is used by LED %d", i + 1, e[i].pin, j + 1);
				return -1;
			}
	}
	return 0;
}

/* held_ms of a press that was already on when the state was loaded (at boot, after
 * `button test`, a new pin): ignored until the button is released */
#define BTN_HELD_STALE	0xffffffffU

/* state from the level now: a button already pressed counts from its next press */
static void btn_state_from(struct btn_state *s, int raw)
{
	memset(s, 0, sizeof *s);
	s->pressed = (unsigned char)(raw != 0);
	if (s->pressed)
		s->held_ms = BTN_HELD_STALE;
}

int btn_step(struct btn_state *s, int raw, unsigned int ms, unsigned int long_ms)
{
	raw = raw != 0;
	if (s->pressed && s->held_ms < 0x7fffffffU - ms)
		s->held_ms += ms;
	if (raw != s->pressed) {
		if (++s->count < BTN_DEBOUNCE)
			return BTN_EV_NONE;
		s->count = 0;
		s->pressed = (unsigned char)raw;
		if (raw) {
			s->held_ms = 0;
			s->long_seen = 0;
			return BTN_EV_PRESS;
		}
		if (s->held_ms == BTN_HELD_STALE) {	/* held since before the state was loaded */
			s->held_ms = 0;
			return BTN_EV_NONE;
		}
		return s->long_seen ? BTN_EV_LONG : BTN_EV_SHORT;
	}
	s->count = 0;
	if (s->pressed && !s->long_seen && s->held_ms != BTN_HELD_STALE && s->held_ms >= long_ms) {
		s->long_seen = 1;
		return BTN_EV_LONG_REACHED;
	}
	return BTN_EV_NONE;
}

/* Factory reset of the reset button: refused, with the settings left as they are, when the
 * last firmware install did not complete (the restart that follows would be refused too, and
 * the settings would be lost for nothing). Returns 1 when the defaults were restored. */
static int btn_factory_reset(int fw_incomplete, void (*reset_default)(void))
{
	if (fw_incomplete)
		return 0;
	reset_default();
	return 1;
}

#ifndef BTN_FUNC_HOST_TEST
extern int CFG_get_str(int id, char *val);
extern void CFG_reset_default(void);
extern int mon_snd_cmd(int cmd);
extern int ramboot_fw_incomplete(void);
extern int ramboot_cal_incomplete(void);
extern int IS_SWRST_ON(void);
extern void health_event(const char *fmt, ...);
extern void sched_led_toggle(void);
extern int wlan_drv_set(const char *ifn, const char *cmd);

#define BTN_DIR(p)	HAL_PIO_REG(0x00 + (p) / 32 * 4)
#define BTN_DATA(p)	HAL_PIO_REG(0x20 + (p) / 32 * 4)
#define BTN_BIT(p)	(1UL << ((p) % 32))

static const int btn_ids[BTN_ENTRIES] = { CFG_SYS_BTN1, CFG_SYS_BTN2 };
static const int led_ids[LED_ENTRIES] = { CFG_SYS_LED1, CFG_SYS_LED2, CFG_SYS_LED3, CFG_SYS_LED4, CFG_SYS_LED5 };

static volatile int btn_testing, btn_dirty = 1;
static int btn_started;
static cyg_handle_t btn_handle;
static cyg_thread btn_obj;
static unsigned char btn_stack[8192];

unsigned long btn_gpio1_mode(void)
{
	return HAL_SYSCTL_REG(0x60);
}

/* LV-WR01M: GPIO45 is the WPS button, and GPIO45-46 are the UART1 pin group
 * (GPIO1_MODE bits 24-25, 1 = GPIO). UART1 is not used by this firmware, so the group is made
 * GPIO before the button thread loads its settings. The vendor reset init (CONFIG_SWRST, with
 * CONFIG_RST) does the same at boot; this keeps the WPS button working without that option. */
static void btn_board_init(void)
{
#if BOARD_LV_WR01M
	unsigned long m;

	cyg_scheduler_lock();
	m = HAL_SYSCTL_REG(0x60);
	m &= ~(3UL << 24);
	m |= 1UL << 24;
	HAL_SYSCTL_REG(0x60) = m;
	cyg_scheduler_unlock();
#endif
}

/* Wi-Fi worker of the page busy (websrc/cgi/cgi_v2/cgi_api.c) */
extern int wifi_ui_is_busy(void);

/* init/lan_start.c */
extern void lan_rejoin_poll(void);

/* the settings changed (page): read again before the next sample */
void btn_reload(void)
{
	btn_dirty = 1;
}

#define BTN_REBOOT_HOLDOFF_TICKS	(120 * 100)	/* 10 ms ticks */

static int pin_raw(int p)
{
	return (BTN_DATA(p) & BTN_BIT(p)) != 0;
}

static void btn_run(int act, const char *what)
{
	char v[CFG_STR_MAX_SZ + 1];	/* CFG_get_str copies without a limit */

	switch (act) {
	case BTN_A_REBOOT:
		/* not in the first 2 minutes: a pin that floats or toggles must not keep the
		 * device in a restart loop before the page can change the setting */
		if (cyg_current_time() < BTN_REBOOT_HOLDOFF_TICKS) {
			diag_printf("button: %s -> restart ignored in the first 2 minutes\n", what);
			break;
		}
		health_event("%s: restart", what);
		diag_printf("button: %s -> restart\n", what);
		restart_reason_set(RR_BUTTON, 0);
		mon_snd_cmd(MON_CMD_REBOOT);
		break;
	case BTN_A_LEDS:
		diag_printf("button: %s -> LEDs on/off\n", what);
		sched_led_toggle();
		break;
	case BTN_A_UPLINK:
		v[0] = 0;
		CFG_get_str(CFG_WLN_ApCliEnable, v);
		if (atoi(v) == 0) {
			diag_printf("button: %s -> reconnect: no Wi-Fi uplink configured\n", what);
			break;
		}
		if (wifi_ui_is_busy()) {
			diag_printf("button: %s -> reconnect skipped: Wi-Fi is being applied\n", what);
			break;
		}
		health_event("%s: reconnecting to the main router", what);
		diag_printf("button: %s -> reconnecting the uplink\n", what);
		wlan_drv_set("apcli0", "ApCliEnable=0");
		cyg_thread_delay(100);
		wlan_drv_set("apcli0", "ApCliEnable=1");
		break;
	}
}

/* extra buttons from the settings (at boot, after a change on the page, every 10 s: the
 * settings may not be loaded yet when the thread starts). A button whose pin or level is new,
 * or every one with all set, starts from the level now: it counts from its next press. */
static void btn_load(struct btn_entry *e, struct btn_state *st, int all)
{
	char v[CFG_STR_MAX_SZ + 1];	/* CFG_get_str copies without a limit */
	static char warned[BTN_ENTRIES];
	struct led_entry le;
	struct btn_entry ne;
	int led_pins[LED_ENTRIES], i, j;
	unsigned long gpio1 = btn_gpio1_mode();

	for (j = 0; j < LED_ENTRIES; j++) {
		v[0] = 0;
		CFG_get_str(led_ids[j], v);
		led_entry_parse(v, &le);
		led_pins[j] = le.pin;
	}
	for (i = 0; i < BTN_ENTRIES; i++) {
		char msg[80];
		v[0] = 0;
		CFG_get_str(btn_ids[i], v);
		if (btn_entry_parse(v, &ne) || btn_entries_check(&ne, 1, gpio1, led_pins, LED_ENTRIES, msg, sizeof msg)) {
			if (!warned[i])
				diag_printf("button: button %d \"%s\" ignored\n", i + 1, v);
			warned[i] = 1;
			ne.pin = -1;
		}
		for (j = 0; j < i; j++)
			if (ne.pin >= 0 && e[j].pin == ne.pin)
				ne.pin = -1;
		if (all || ne.pin != e[i].pin || ne.high != e[i].high) {
			memset(&st[i], 0, sizeof st[i]);
			if (ne.pin >= 0) {
				cyg_scheduler_lock();
				BTN_DIR(ne.pin) &= ~BTN_BIT(ne.pin);	/* input */
				cyg_scheduler_unlock();
				btn_state_from(&st[i], pin_raw(ne.pin) == ne.high);
			}
		}
		e[i] = ne;
	}
}

static void btn_thread(cyg_addrword_t arg)
{
	struct btn_entry e[BTN_ENTRIES];
	struct btn_state st[BTN_ENTRIES], rst;
	char v[CFG_STR_MAX_SZ + 1], what[16];	/* CFG_get_str copies without a limit */
	int i, ev, act, paused = 1, polls = 0, secs = 0;

	(void)arg;
	for (i = 0; i < BTN_ENTRIES; i++)
		e[i].pin = -1;
	memset(&rst, 0, sizeof rst);
	for (;;) {
		cyg_thread_delay(BTN_POLL_MS / 10);
		/* this thread already sends driver commands: the uplink check shares it */
		if (++secs >= 1000 / BTN_POLL_MS) {
			secs = 0;
			lan_rejoin_poll();
		}
		if (btn_testing) {
			paused = 1;
			continue;
		}
		if (btn_dirty || paused || ++polls >= 10000 / BTN_POLL_MS) {
			btn_dirty = 0;
			polls = 0;
			btn_load(e, st, paused);
			if (paused)	/* at boot or after `button test`: a held reset button counts from its next press */
				btn_state_from(&rst, IS_SWRST_ON() != 0);
			paused = 0;
		}
		ev = btn_step(&rst, IS_SWRST_ON(), BTN_POLL_MS, BTN_FACTORY_MS);
		if (ev == BTN_EV_LONG_REACHED)
			diag_printf("Factory default! Release the button to reset.\n");
		else if (ev == BTN_EV_LONG) {
			if (!btn_factory_reset(ramboot_fw_incomplete(), CFG_reset_default)) {
				int cal = ramboot_cal_incomplete();
				health_event(cal ? "Reset button: factory defaults refused, calibration restore incomplete" :
					"Reset button: factory defaults refused, firmware install incomplete");
				diag_printf(cal ? "button: factory defaults refused: the calibration restore did not complete; settings kept, run ramboot cal-restore again\n" :
					"button: factory defaults refused: the firmware install did not complete; settings kept, install the firmware again\n");
			} else {
				health_event("Reset button: factory defaults");
				diag_printf("button: reset button held 5 s -> factory defaults\n");
				restart_reason_set(RR_BUTTON, 1);
				mon_snd_cmd(MON_CMD_REBOOT);
			}
		} else if (ev == BTN_EV_SHORT) {
			v[0] = 0;
			CFG_get_str(CFG_SYS_BTN_RST, v);
			act = v[0] ? btn_action_parse(v) : BTN_A_REBOOT;
			btn_run(act < 0 ? BTN_A_REBOOT : act, "Reset button");
		}
		for (i = 0; i < BTN_ENTRIES; i++) {
			if (e[i].pin < 0)
				continue;
			ev = btn_step(&st[i], pin_raw(e[i].pin) == e[i].high, BTN_POLL_MS, BTN_LONG_MS);
			if (ev != BTN_EV_SHORT && ev != BTN_EV_LONG)
				continue;
			snprintf(what, sizeof what, "Button %d", i + 1);
			btn_run(ev == BTN_EV_LONG ? e[i].long_act : e[i].short_act, what);
		}
	}
}

/* button thread: started by the reset button setup (drivers/swrst.c), once */
void btn_start(void)
{
	if (btn_started)
		return;
	btn_started = 1;
	btn_board_init();
	cyg_thread_create(10, btn_thread, 0, "button", btn_stack, sizeof btn_stack, &btn_handle, &btn_obj);
	cyg_thread_resume(btn_handle);
}

/* console: button test [seconds] - every input pin that changes level, with the time, while
 * the buttons are pressed; pins that change too often (signals, not buttons) are left out */
int btn_cmd(int argc, char **argv)
{
	enum { STEP = 2, NOISY = 40 };	/* 20 ms samples; more changes than this: not a button */
	unsigned long dir[2], last[2], cand[2], now[2], ok[2] = { 0, 0 }, gpio1 = btn_gpio1_mode();
	unsigned short changes[BTN_PIN_MAX + 1];
	int secs = 30, p, w, t, ticks, n = 0, busy;

	if (argc == 2) {
		char *end;
		secs = (int)strtol(argv[1], &end, 10);
		if (!argv[1][0] || *end || secs < 5 || secs > 120)
			secs = -1;
	}
	if (argc < 1 || argc > 2 || strcmp(argv[0], "test") || secs < 0) {
		diag_printf("button test [seconds]: for 5-120 seconds (30 if omitted) print every input pin\n"
			"that changes level: press each button a few times to find its GPIO and pressed level\n");
		return -1;
	}
	cyg_scheduler_lock();
	busy = btn_testing;
	btn_testing = 1;	/* button actions paused, also the reset button */
	cyg_scheduler_unlock();
	if (busy) {
		diag_printf("button: a test is already running\n");
		return -1;
	}
	for (w = 0; w < 2; w++) {
		dir[w] = HAL_PIO_REG(0x00 + w * 4);
		last[w] = cand[w] = HAL_PIO_REG(0x20 + w * 4);
	}
	for (p = 0; p <= BTN_PIN_MAX; p++) {
		changes[p] = 0;
		if (!(dir[p / 32] & (1UL << (p % 32))) && p != 12 && p != 13 && !(p >= 7 && p <= 10))
			ok[p / 32] |= 1UL << (p % 32), n++;
	}
	diag_printf("button test: %d s, watching %d input pins (GPIO1_MODE %08lx); press each button a few times\n",
		secs, n, gpio1);
	diag_printf("button actions are paused meanwhile (the reset button does not restart or reset)\n");
	ticks = secs * 100 / STEP;
	for (t = 1; t <= ticks; t++) {
		cyg_thread_delay(STEP);
		for (w = 0; w < 2; w++) {
			unsigned long diff;
			now[w] = HAL_PIO_REG(0x20 + w * 4);
			diff = (now[w] ^ last[w]) & ok[w];
			for (p = w * 32; diff && p < w * 32 + 32 && p <= BTN_PIN_MAX; p++) {
				unsigned long b = 1UL << (p % 32);
				/* debounce: the new level in two samples in a row */
				if (!(diff & b) || (now[w] & b) != (cand[w] & b))
					continue;
				last[w] = (last[w] & ~b) | (now[w] & b);
				if (++changes[p] == NOISY) {
					diag_printf("GPIO %d: changes too often, ignored from now (a signal, not a button)\n", p);
					ok[w] &= ~b;
					continue;
				}
				diag_printf("%3d.%02d s  GPIO %d: %s%s\n", t * STEP / 100, t * STEP % 100, p,
					now[w] & b ? "high" : "low", p == BOARD_RESET_GPIO ? " (reset button)" : "");
			}
			cand[w] = now[w];
		}
	}
	n = 0;
	for (p = 0; p <= BTN_PIN_MAX; p++)
		if (changes[p] && changes[p] < NOISY) {
			const char *why = p == BOARD_RESET_GPIO ? "reset button" : btn_pin_reject(p, gpio1);
			diag_printf("GPIO %d: %d change%s%s%s%s\n", p, changes[p], changes[p] == 1 ? "" : "s",
				why ? " (" : "", why ? why : "", why ? ")" : ", usable as a button");
			n++;
		}
	if (!n)
		diag_printf("no input pin changed: the button may be on a pin that is not a GPIO input now\n");
	cyg_scheduler_lock();
	btn_testing = 0;
	cyg_scheduler_unlock();
	diag_printf("button test: done; button actions active again\n");
	return 0;
}
#endif
