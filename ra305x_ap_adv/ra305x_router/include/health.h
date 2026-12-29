#ifndef HEALTH_H
#define HEALTH_H
/*
 * Reliability: threads watched by the watchdog (watchdog/watchdog_main.c).
 * Each calls wd_alive() at least every few minutes; if one is silent for more than WD_LIMIT_S
 * the watchdog logs it and stops feeding the hardware (restart within 10 s).
 */
enum { WD_HTTPD, WD_MON, WD_SCHED, WD_NETALARM, WD_NUM };
#define WD_LIMIT_S	300
void wd_alive(int id);
void wd_hw_feed(void);

/* size of the text of a recent event (init/health.c), also used by the CGI that sends them */
#define HEALTH_EVENT_TEXT_MAX	112

#define MON_CMD_ALIVE	0x40000000	/* empty command: proves that the mon thread responds */

#endif /* HEALTH_H */
