#ifndef LED_FUNC_H
#define LED_FUNC_H
/*
 * LED functions (init/led_func.c): up to 5 entries SYS_LED1..5 = "<pin>;<high|low>;<function>"
 * (empty: unused) give a GPIO an LED function; console: led test [gpio].
 */
#define LED_ENTRIES	5		/* LED1..LED5 */
#define LED_PIN_MAX	46		/* GPIO0..46 */
#define LED_RSSI_GOOD	-65		/* signal: on at or above this (dBm), slow blink below */

enum { LED_F_HARDWARE, LED_F_OFF, LED_F_ON, LED_F_UPLINK, LED_F_SIGNAL, LED_F_CLIENTS, LED_F_ACTIVITY, LED_F_NUM };
/* output patterns; LED_P_HW: not driven (own function, or a GPIO input while dark) */
enum { LED_P_HW = -1, LED_P_OFF, LED_P_ON, LED_P_SLOW, LED_P_ACTIVITY };
/* what a pin is: its own function, a GPIO input (GPIO39..44 while dark) or driven by an entry */
enum { LED_PIN_KEEP, LED_PIN_INPUT, LED_PIN_DRIVE };

struct led_entry {
	int pin;		/* 0..46, -1: unused */
	int high;		/* 1: the LED lights with the pin high, 0: low */
	int func;		/* LED_F_* */
};

/* state the functions show (uplink_cfg: a Wi-Fi uplink is configured; rssi 0: unknown) */
struct led_inputs {
	int uplink_cfg, uplink_up, rssi, clients;
};

extern const char *const led_func_names[LED_F_NUM];

int led_entry_parse(const char *s, struct led_entry *e);
void led_entry_format(const struct led_entry *e, char *out, int len);
const char *led_pin_reject(int pin, unsigned long gpio1);
int led_entries_check(const struct led_entry *e, int n, unsigned long gpio1, char *msg, int len);
int led_func_pattern(int func, const struct led_inputs *in);
int led_entry_pattern(const struct led_entry *e, int dark, const struct led_inputs *in);
int led_pattern_lit(int pattern, unsigned int tick, int traffic);
void led_plan(const struct led_entry *e, int n, int dark, const struct led_inputs *in, unsigned char *plan);

/* firmware only */
unsigned long led_gpio1_mode(void);
void led_func_apply(int dark);
int led_test_running(void);
int led_cmd(int argc, char **argv);

#endif /* LED_FUNC_H */
