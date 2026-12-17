/* LED functions (page: System > LEDs, ACTION=led LED1..LED5; console: led test [gpio]).
 * Up to 5 entries SYS_LED1..5 = "<pin>;<high|low>;<function>" (empty: unused); high/low is
 * the level that lights the LED. Functions:
 *   hardware  the pin keeps its own function: nothing is driven (GPIO39..44: the Ethernet
 *             port LEDs P4..P0 and WLED_N, driven by the switch and the Wi-Fi MAC)
 *   off, on   always off or on
 *   uplink    on: Wi-Fi uplink connected; slow blink (1 Hz): configured, not connected;
 *             off: no Wi-Fi uplink configured
 *   signal    on: uplink signal >= -65 dBm; slow blink: weaker; off: not connected
 *   clients   on: at least one Wi-Fi client associated
 *   activity  fast blink while ra0, apcli0 or eth0 count traffic (sampled every 250 ms)
 * Uplink, signal and clients come from the 30 s supervision round (init/health.c); an eCos
 * alarm every 250 ms (DSR context: counter reads and GPIO register writes only) drives the
 * pins. The night setting (SYS_LED, init/sched.c) wins: while dark, GPIO39..44 become GPIO
 * inputs (no current flows whatever the LED polarity, as before the LED functions) and the
 * other entry pins are driven inactive. A pin taken from its function (a GPIO39..44 LED
 * function, or the direction and value of a plain GPIO) gets it back when no entry and no
 * night needs it any more.
 * Usable pins (led_pin_reject): GPIO39..44, and pins whose group is already a GPIO in
 * GPIO1_MODE (SYSCTL 0x60) that are not the reset button, SPI flash, SPI CS1 or UART0; this
 * module never changes GPIO1_MODE.
 * Built for the host with -DLED_FUNC_HOST_TEST (tools/led_func_test.c): parsing, checks and
 * the state machine only. */
#ifndef LED_FUNC_HOST_TEST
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

const char *const led_func_names[LED_F_NUM] = { "hardware", "off", "on", "uplink", "signal", "clients", "activity" };

/* Pin groups of GPIO1_MODE: the pins first..last are GPIOs when the field (shift, mask) holds
 * gpio; mask 0: never usable. why: the reason a pin is not usable. */
static const struct led_group {
	unsigned char first, last, shift, mask, gpio;
	const char *why;
} led_groups[] = {
	{ 0, 3, 6, 3, 1, "I2S pins, not in GPIO mode" },
	{ 4, 5, 20, 3, 1, "I2C pins, not in GPIO mode" },
	{ 6, 6, 0, 0, 0, "SPI CS1" },
	{ 7, 10, 0, 0, 0, "SPI flash" },
	{ 11, 11, 0, 3, 1, "GPIO0 group, not in GPIO mode" },
	{ 12, 13, 0, 0, 0, "UART0, serial console" },
	{ 14, 17, 2, 3, 1, "SPI slave pins, not in GPIO mode" },
	{ 18, 18, 28, 3, 1, "PWM0, not in GPIO mode" },
	{ 19, 19, 30, 3, 1, "PWM1, not in GPIO mode" },
	{ 20, 21, 26, 3, 1, "UART2, not in GPIO mode" },
	{ 22, 29, 0, 0, 0, "Ethernet PHY port 1-4 pins" },
	{ 30, 35, 0, 0, 0, "no such pin on the MT7628" },
	{ 36, 36, 16, 1, 1, "PCIe PERST, not in GPIO mode" },
	{ 37, 37, 18, 1, 1, "REFCLK, not in GPIO mode" },
	{ 38, 38, 14, 1, 1, "watchdog pin, not in GPIO mode" },
	{ 45, 46, 24, 3, 1, "UART1, not in GPIO mode" },
};

/* NULL if pin may drive an LED, else why not; gpio1: GPIO1_MODE now */
const char *led_pin_reject(int pin, unsigned long gpio1)
{
	unsigned int i;

	if (pin < 0 || pin > LED_PIN_MAX)
		return "no such GPIO";
	if (pin == BOARD_RESET_GPIO)
		return "reset button";
	if (pin >= 39 && pin <= 44)
		return NULL;	/* LED pins: switched to GPIO while an entry or the night needs them */
	for (i = 0; i < sizeof(led_groups) / sizeof(led_groups[0]); i++) {
		const struct led_group *g = &led_groups[i];
		if (pin < g->first || pin > g->last)
			continue;
		return g->mask && ((gpio1 >> g->shift) & g->mask) == g->gpio ? NULL : g->why;
	}
	return "no such GPIO";
}

/* "" (unused) or "<pin>;<high|low>;<function>"; 0 if valid. Invalid: *e unused. */
int led_entry_parse(const char *s, struct led_entry *e)
{
	int pin = 0, n = 0, high, f;

	e->pin = -1;
	e->high = 1;
	e->func = LED_F_HARDWARE;
	if (!s || !s[0])
		return 0;
	for (; *s >= '0' && *s <= '9'; s++, n++)
		pin = pin * 10 + *s - '0';
	if (!n || n > 2 || pin > LED_PIN_MAX || *s++ != ';')
		return -1;
	if (!strncmp(s, "high;", 5)) {
		high = 1;
		s += 5;
	} else if (!strncmp(s, "low;", 4)) {
		high = 0;
		s += 4;
	} else
		return -1;
	for (f = 0; f < LED_F_NUM && strcmp(s, led_func_names[f]); f++)
		;
	if (f == LED_F_NUM)
		return -1;
	e->pin = pin;
	e->high = high;
	e->func = f;
	return 0;
}

void led_entry_format(const struct led_entry *e, char *out, int len)
{
	if (e->pin < 0)
		out[0] = 0;
	else
		snprintf(out, len, "%d;%s;%s", e->pin, e->high ? "high" : "low", led_func_names[e->func]);
}

/* n entries: usable pins, each at most once. 0 if fine, else -1 and the reason in msg. */
int led_entries_check(const struct led_entry *e, int n, unsigned long gpio1, char *msg, int len)
{
	int i, j;

	for (i = 0; i < n; i++) {
		const char *why;
		if (e[i].pin < 0)
			continue;
		why = led_pin_reject(e[i].pin, gpio1);
		if (why) {
			snprintf(msg, len, "LED %d: GPIO %d cannot be used (%s)", i + 1, e[i].pin, why);
			return -1;
		}
		for (j = 0; j < i; j++)
			if (e[j].pin == e[i].pin) {
				snprintf(msg, len, "LED %d: GPIO %d is already used by LED %d", i + 1, e[i].pin, j + 1);
				return -1;
			}
	}
	return 0;
}

/* what function func shows now */
int led_func_pattern(int func, const struct led_inputs *in)
{
	switch (func) {
	case LED_F_OFF:
		return LED_P_OFF;
	case LED_F_ON:
		return LED_P_ON;
	case LED_F_UPLINK:
		return !in->uplink_cfg ? LED_P_OFF : in->uplink_up ? LED_P_ON : LED_P_SLOW;
	case LED_F_SIGNAL:
		if (!in->uplink_cfg || !in->uplink_up)
			return LED_P_OFF;
		return in->rssi && in->rssi < LED_RSSI_GOOD ? LED_P_SLOW : LED_P_ON;	/* 0: unknown */
	case LED_F_CLIENTS:
		return in->clients > 0 ? LED_P_ON : LED_P_OFF;
	case LED_F_ACTIVITY:
		return LED_P_ACTIVITY;
	}
	return LED_P_HW;
}

/* what entry e shows: dark (night setting) wins; GPIO39..44 are then inputs (not driven) */
int led_entry_pattern(const struct led_entry *e, int dark, const struct led_inputs *in)
{
	if (e->pin < 0)
		return LED_P_HW;
	if (dark)
		return e->pin >= 39 && e->pin <= 44 ? LED_P_HW : LED_P_OFF;
	return led_func_pattern(e->func, in);
}

/* lit at alarm tick (250 ms): slow blink 1 Hz (500 ms on, 500 off), activity 2 Hz while
 * traffic passes in that tick */
int led_pattern_lit(int pattern, unsigned int tick, int traffic)
{
	switch (pattern) {
	case LED_P_ON:
		return 1;
	case LED_P_SLOW:
		return !(tick & 2);
	case LED_P_ACTIVITY:
		return traffic && !(tick & 1);
	}
	return 0;
}

/* state of every pin 0..LED_PIN_MAX (plan) for the entries and the night setting */
void led_plan(const struct led_entry *e, int n, int dark, const struct led_inputs *in, unsigned char *plan)
{
	int i, p;

	for (p = 0; p <= LED_PIN_MAX; p++)
		plan[p] = dark && p >= 39 && p <= 44 ? LED_PIN_INPUT : LED_PIN_KEEP;
	for (i = 0; i < n; i++)
		if (led_entry_pattern(&e[i], dark, in) != LED_P_HW)
			plan[e[i].pin] = LED_PIN_DRIVE;
}

#ifndef LED_FUNC_HOST_TEST
extern int CFG_get_str(int id, char *val);
extern void *netif_lookup(const char *name);
extern unsigned long netif_bytes(void *ifp);
extern void health_led_inputs(int *uplink_up, int *rssi, int *clients);
extern void sched_led_apply(void);

/* MT7628 GPIO registers (pins 0-31, 32-63): direction (1 out), data, set, clear */
#define LED_PIO(off, p)		HAL_PIO_REG((off) + (p) / 32 * 4)
#define LED_DIR(p)		LED_PIO(0x00, p)
#define LED_DATA(p)		LED_PIO(0x20, p)
#define LED_DSET(p)		LED_PIO(0x30, p)
#define LED_DCLR(p)		LED_PIO(0x40, p)
#define LED_BIT(p)		(1UL << ((p) % 32))
#define LED_GPIO1_MODE		HAL_SYSCTL_REG(0x60)
/* GPIO2_MODE (SYSCTL 0x64): 2-bit fields of WLED (GPIO44) and P0..P4 LED (GPIO43..39), for the
 * AN (bits 0-11) and KN (16-27) variants of the chip; 01 = GPIO */
#define LED_GPIO2_MODE		HAL_SYSCTL_REG(0x64)
#define LED_G2_MASK(p)		(0x00030003UL << (2 * (44 - (p))))
#define LED_G2_GPIO(p)		(0x00010001UL << (2 * (44 - (p))))
#define LED_IS_G2(p)		((p) >= 39 && (p) <= 44)

static const int led_ids[LED_ENTRIES] = { CFG_SYS_LED1, CFG_SYS_LED2, CFG_SYS_LED3, CFG_SYS_LED4, CFG_SYS_LED5 };

/* pins taken from their function: state, direction and value before, GPIO2_MODE fields before */
static unsigned char pin_state[LED_PIN_MAX + 1], pin_dir0[LED_PIN_MAX + 1], pin_val0[LED_PIN_MAX + 1];
static unsigned long gpio2_saved;
/* alarm side, changed under the scheduler lock: entry i drives drv_pin[i] (-1: none) */
static signed char drv_pin[LED_ENTRIES] = { -1, -1, -1, -1, -1 };
static unsigned char drv_high[LED_ENTRIES];
static signed char drv_pattern[LED_ENTRIES];
static void *led_ifp[3];
static unsigned long led_bytes;
static unsigned int led_tick;
static volatile int led_testing;
static cyg_handle_t led_alarm_h;
static cyg_alarm led_alarm_obj;

unsigned long led_gpio1_mode(void)
{
	return LED_GPIO1_MODE;
}

int led_test_running(void)
{
	return led_testing;
}

static void pin_level(int p, int v)
{
	if (v)
		LED_DSET(p) = LED_BIT(p);
	else
		LED_DCLR(p) = LED_BIT(p);
}

static void pin_output(int p, int out)
{
	if (out)
		LED_DIR(p) |= LED_BIT(p);
	else
		LED_DIR(p) &= ~LED_BIT(p);
}

/* pin p to state want (LED_PIN_*), driven at level if LED_PIN_DRIVE; scheduler locked */
static void pin_set(int p, int want, int level)
{
	if (want == LED_PIN_KEEP) {
		if (pin_state[p] == LED_PIN_KEEP)
			return;
		/* given back: function first (GPIO39..44), then the GPIO value and direction */
		if (LED_IS_G2(p))
			LED_GPIO2_MODE = (LED_GPIO2_MODE & ~LED_G2_MASK(p)) | (gpio2_saved & LED_G2_MASK(p));
		pin_level(p, pin_val0[p]);
		pin_output(p, pin_dir0[p]);
		pin_state[p] = LED_PIN_KEEP;
		return;
	}
	if (pin_state[p] == LED_PIN_KEEP) {
		pin_dir0[p] = (LED_DIR(p) & LED_BIT(p)) != 0;
		pin_val0[p] = (LED_DATA(p) & LED_BIT(p)) != 0;
		if (LED_IS_G2(p))
			gpio2_saved = (gpio2_saved & ~LED_G2_MASK(p)) | (LED_GPIO2_MODE & LED_G2_MASK(p));
	}
	if (want == LED_PIN_DRIVE)
		pin_level(p, level);
	pin_output(p, want == LED_PIN_DRIVE);
	/* also when already taken: the Wi-Fi driver puts WLED back when ra0 opens again */
	if (LED_IS_G2(p))
		LED_GPIO2_MODE = (LED_GPIO2_MODE & ~LED_G2_MASK(p)) | LED_G2_GPIO(p);
	pin_state[p] = (unsigned char)want;
}

/* every 250 ms, DSR context: traffic counters and pin writes only */
static void led_alarm(cyg_handle_t h, cyg_addrword_t data)
{
	unsigned long b = 0;
	int i, traffic;

	(void)h;
	(void)data;
	led_tick++;
	if (led_testing)
		return;
	for (i = 0; i < 3; i++)
		if (led_ifp[i])
			b += netif_bytes(led_ifp[i]);
	traffic = b != led_bytes;
	led_bytes = b;
	for (i = 0; i < LED_ENTRIES; i++)
		if (drv_pin[i] >= 0)
			pin_level(drv_pin[i], led_pattern_lit(drv_pattern[i], led_tick, traffic) == drv_high[i]);
}

/* entries and night setting applied: at boot, every 30 s and on save (sched_led_apply) */
void led_func_apply(int dark)
{
	static const char *const ifn[3] = { "ra0", "apcli0", "eth0" };
	static char warned[LED_ENTRIES];
	char v[CFG_STR_MAX_SZ + 1];	/* CFG_get_str copies without a limit */
	struct led_entry e[LED_ENTRIES];
	struct led_inputs in;
	unsigned char plan[LED_PIN_MAX + 1];
	unsigned long gpio1 = LED_GPIO1_MODE;
	int i, j, p, pat[LED_ENTRIES], drive = 0;

	for (i = 0; i < LED_ENTRIES; i++) {
		v[0] = 0;
		CFG_get_str(led_ids[i], v);
		if (led_entry_parse(v, &e[i]) || (e[i].pin >= 0 && led_pin_reject(e[i].pin, gpio1))) {
			if (!warned[i])
				diag_printf("led: LED %d \"%s\" ignored\n", i + 1, v);
			warned[i] = 1;
			e[i].pin = -1;
		}
		for (j = 0; j < i; j++)
			if (e[i].pin >= 0 && e[j].pin == e[i].pin)
				e[i].pin = -1;
	}
	v[0] = 0;
	CFG_get_str(CFG_WLN_ApCliEnable, v);
	in.uplink_cfg = atoi(v) != 0;
	health_led_inputs(&in.uplink_up, &in.rssi, &in.clients);
	for (i = 0; i < LED_ENTRIES; i++)
		pat[i] = led_entry_pattern(&e[i], dark, &in);
	led_plan(e, LED_ENTRIES, dark, &in, plan);
	for (i = 0; i < 3; i++)
		if (!led_ifp[i])
			led_ifp[i] = netif_lookup(ifn[i]);	/* NULL until the interface exists */

	if (!led_alarm_h) {
		cyg_handle_t counter;
		cyg_clock_to_counter(cyg_real_time_clock(), &counter);
		cyg_alarm_create(counter, led_alarm, 0, &led_alarm_h, &led_alarm_obj);
		cyg_alarm_initialize(led_alarm_h, cyg_current_time() + 25, 25);	/* 250 ms */
		cyg_alarm_disable(led_alarm_h);
	}
	cyg_scheduler_lock();
	if (led_testing) {	/* `led test` owns the pins: applied again when it ends */
		cyg_scheduler_unlock();
		return;
	}
	for (i = 0; i < LED_ENTRIES; i++)
		drv_pin[i] = -1;	/* the alarm writes no pin given back below */
	for (p = 0; p <= LED_PIN_MAX; p++)
		if (plan[p] != LED_PIN_DRIVE)
			pin_set(p, plan[p], 0);
	for (i = 0; i < LED_ENTRIES; i++) {
		if (pat[i] == LED_P_HW)
			continue;
		drv_high[i] = (unsigned char)e[i].high;
		drv_pattern[i] = (signed char)pat[i];
		pin_set(e[i].pin, LED_PIN_DRIVE, led_pattern_lit(pat[i], led_tick, 0) == e[i].high);
		drv_pin[i] = (signed char)e[i].pin;
		drive = 1;
	}
	/* the alarm runs only while an entry is driven; under the lock with the entries, so
	 * two callers (sched thread, web server) cannot leave it off while one is driven */
	if (drive)
		cyg_alarm_enable(led_alarm_h);
	else
		cyg_alarm_disable(led_alarm_h);
	cyg_scheduler_unlock();
}

/* one pin: high 2 s, low 2 s, then direction, value and function exactly as before */
static void led_test_pin(int p)
{
	unsigned long g2 = 0;
	int dir, val;

	cyg_scheduler_lock();
	dir = (LED_DIR(p) & LED_BIT(p)) != 0;
	val = (LED_DATA(p) & LED_BIT(p)) != 0;
	if (LED_IS_G2(p))
		g2 = LED_GPIO2_MODE & LED_G2_MASK(p);
	cyg_scheduler_unlock();
	if (LED_IS_G2(p)) {
		static const char *const g2name[6] = { "Ethernet P4", "Ethernet P3", "Ethernet P2", "Ethernet P1", "Ethernet P0", "Wi-Fi WLED_N" };
		diag_printf("GPIO %d (%s LED pin, GPIO2_MODE fields %08lx, 01 = GPIO): %s, %s\n", p, g2name[p - 39],
			g2, dir ? "output" : "input", val ? "high" : "low");
	} else
		diag_printf("GPIO %d: %s, %s\n", p, dir ? "output" : "input", val ? "high" : "low");
	diag_printf("GPIO %d: high\n", p);
	cyg_scheduler_lock();
	pin_level(p, 1);
	pin_output(p, 1);
	if (LED_IS_G2(p))
		LED_GPIO2_MODE = (LED_GPIO2_MODE & ~LED_G2_MASK(p)) | LED_G2_GPIO(p);
	cyg_scheduler_unlock();
	cyg_thread_delay(200);
	diag_printf("GPIO %d: low\n", p);
	pin_level(p, 0);
	cyg_thread_delay(200);
	cyg_scheduler_lock();
	if (LED_IS_G2(p))
		LED_GPIO2_MODE = (LED_GPIO2_MODE & ~LED_G2_MASK(p)) | g2;
	pin_level(p, val);
	pin_output(p, dir);
	cyg_scheduler_unlock();
}

/* console: led test [gpio] - each usable pin in turn high 2 s, low 2 s, then restored, to find
 * which pin lights which LED; the pins that cannot be tested are listed with the reason */
int led_cmd(int argc, char **argv)
{
	unsigned long gpio1;
	int pin = -1, p, q, n = 0, busy;

	if (argc == 2) {
		char *end;
		pin = (int)strtol(argv[1], &end, 10);
		if (!argv[1][0] || *end || pin < 0 || pin > LED_PIN_MAX)
			pin = -2;
	}
	if (argc < 1 || argc > 2 || strcmp(argv[0], "test") || pin == -2) {
		diag_printf("led test [gpio]: drive each usable pin (or only gpio, 0-%d) high for 2 s, then low\n"
			"for 2 s, then restore it, to find which pin lights which LED\n", LED_PIN_MAX);
		return -1;
	}
	gpio1 = LED_GPIO1_MODE;
	if (pin >= 0 && led_pin_reject(pin, gpio1)) {
		diag_printf("GPIO %d: cannot be tested (%s)\n", pin, led_pin_reject(pin, gpio1));
		return -1;
	}
	cyg_scheduler_lock();
	busy = led_testing;
	led_testing = 1;	/* the alarm and led_func_apply leave the pins alone */
	cyg_scheduler_unlock();
	if (busy) {
		diag_printf("led: a test is already running\n");
		return -1;
	}
	diag_printf("led test: GPIO1_MODE %08lx, GPIO2_MODE %08lx; each pin high 2 s, then low 2 s\n",
		gpio1, (unsigned long)LED_GPIO2_MODE);
	for (p = 0; p <= LED_PIN_MAX; p = q + 1) {
		const char *why = pin >= 0 ? (p == pin ? NULL : "") : led_pin_reject(p, gpio1);
		q = p;
		if (!why) {
			led_test_pin(p);
			n++;
			continue;
		}
		if (pin >= 0)
			continue;
		while (q < LED_PIN_MAX && led_pin_reject(q + 1, gpio1) == why)
			q++;
		if (q > p)
			diag_printf("GPIO %d-%d: skipped (%s)\n", p, q, why);
		else
			diag_printf("GPIO %d: skipped (%s)\n", p, why);
	}
	cyg_scheduler_lock();
	led_testing = 0;
	cyg_scheduler_unlock();
	sched_led_apply();	/* the night setting and the entries again, with changes saved meanwhile */
	diag_printf("led test: %d pin%s tested and restored\n", n, n == 1 ? "" : "s");
	return 0;
}
#endif
