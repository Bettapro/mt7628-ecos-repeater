/* Network schedule (init/sched.c) */
#ifndef SCHED_H
#define SCHED_H

int sched_parse(const char *s, int *from, int *to);
int sched_on(int now, int from, int to);
int sched_minute(unsigned long unix_time, int tz_minutes);
int sched_eu_dst(unsigned long unix_time);
void sched_stamp(unsigned long when, unsigned long now, int tz_minutes, char *out, int len);
int sched_hhmm(const char *s);
int sched_due(int last, int now, int at);
int sched_reboot_due(int last, int now, int at);
void sched_reboot_mark_sent(void);
void sched_reboot_refused(void);
int sched_is_off(int n);
int sched_tz(void);
int sched_led_parse(const char *s, int *mode, int *from, int *to);
int sched_led_dark(int mode, int from, int to, int now, int time_known);
void sched_led_apply(void);
int sched_led_off_now(void);
void sched_start(void);

#endif
