/* Buttons: reset button actions, extra buttons on GPIO pins, console `button test`
 * (init/btn_func.c). Built for the host too (tools/btn_func_test.c, -DBTN_FUNC_HOST_TEST). */
#ifndef BTN_FUNC_H
#define BTN_FUNC_H

#define BTN_ENTRIES	2	/* extra buttons BTN1..BTN2 (keys SYS_BTN1..2) */
#define BTN_PIN_MAX	46
#define BTN_POLL_MS	50	/* the button thread reads the pins every 50 ms */
#define BTN_DEBOUNCE	2	/* samples (100 ms) a new level must last */
#define BTN_FACTORY_MS	5000	/* reset button held this long: factory defaults on release */
#define BTN_LONG_MS	3000	/* extra buttons: a press this long is a long press */

/* actions; BTN_A_NONE does nothing */
enum { BTN_A_NONE, BTN_A_REBOOT, BTN_A_LEDS, BTN_A_UPLINK, BTN_A_NUM };
extern const char *const btn_action_names[BTN_A_NUM];

/* extra button: pin -1 = unused; high = level while pressed */
struct btn_entry {
	int pin, high, short_act, long_act;
};

/* debounce and press timing of one button */
struct btn_state {
	unsigned char pressed;	/* debounced */
	unsigned char count;	/* samples the raw level has differed from pressed */
	unsigned char long_seen;	/* BTN_EV_LONG_REACHED already given for this press */
	unsigned int held_ms;	/* time the current press has lasted */
};

/* events from btn_step */
enum { BTN_EV_NONE, BTN_EV_PRESS, BTN_EV_LONG_REACHED, BTN_EV_SHORT, BTN_EV_LONG };

int btn_action_parse(const char *s);	/* index, or -1; "" = -1 */
int btn_entry_parse(const char *s, struct btn_entry *e);	/* 0 ok ("" = unused), -1 invalid */
void btn_entry_format(const struct btn_entry *e, char *out, int len);
/* NULL if pin may be a button input (gpio1: GPIO1_MODE now), else why not */
const char *btn_pin_reject(int pin, unsigned long gpio1);
/* entries: usable pins, each once, none taken by an LED (led_pins: pins of the LED entries,
 * -1 = none, nled of them). 0 fine, else -1 and the reason in msg. */
int btn_entries_check(const struct btn_entry *e, int n, unsigned long gpio1, const int *led_pins, int nled, char *msg, int len);
/* one sample (raw: 1 = level of a press) taken ms after the previous one; long_ms: when a
 * press becomes long. Returns BTN_EV_*. */
int btn_step(struct btn_state *s, int raw, unsigned int ms, unsigned int long_ms);

unsigned long btn_gpio1_mode(void);	/* GPIO1_MODE now */
void btn_reload(void);			/* the settings changed: read them again */
#ifndef BTN_FUNC_HOST_TEST
void btn_start(void);			/* button thread (once) */
int btn_cmd(int argc, char **argv);	/* console: button test [seconds] */
#endif

#endif
