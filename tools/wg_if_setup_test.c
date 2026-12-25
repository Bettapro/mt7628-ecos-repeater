/* wg0 start-up (wg/wg_ecos.c): a failed address setup is retried without attaching the interface again */
#include <assert.h>
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct ip_set { unsigned long ip; };
typedef int cyg_mutex_t;
typedef int cyg_sem_t;
#define CFG_SYS_WG_EN 1
#define CFG_SYS_ADMPASS 2
#define CFG_SYS_WG_ADDR 3
#define WG_ERROR 9

static cyg_mutex_t lock;
static cyg_sem_t tx_wake;
static int reloads, resyncs, restores, attaches, mutex_inits, sem_inits, addr_calls, addr_fails, errors;
static long now, wd_ok;
static int delays, delay_limit;
static jmp_buf gave_up; /* the only way out of a retry that never succeeds */

static long uptime(void) { return now; }
static void cyg_thread_delay(int ticks)
{
	assert(ticks >= 500); /* at least 5 s between two attempts: no busy loop */
	now += ticks / 100;
	if (++delays == delay_limit) longjmp(gave_up, 1);
}

static void cyg_mutex_init(cyg_mutex_t *m) { (void)m; mutex_inits++; }
static void cyg_semaphore_init(cyg_sem_t *s, int n) { (void)s; (void)n; sem_inits++; }
static void wg_if_attach(cyg_sem_t *s) { (void)s; attaches++; }
static int netif_alias_cfg(const char *n, struct ip_set *a)
{
	(void)n; (void)a;
	addr_calls++;
	if (addr_fails) { addr_fails--; return 0; }
	return 1;
}
void pf_nat_resync(void) { resyncs++; }	/* init/port_fwd.c */
void net_extra_nat_restore(void) { restores++; }	/* init/net_extra.c */
void pf_fw_wg_up(void) { assert(restores == 1 && resyncs == 1); reloads++; }	/* after the NAT rules */
static void CFG_get_strn(int id, char *v, int len) { (void)len; strcpy(v, id == CFG_SYS_WG_ADDR ? "a" : "1"); }
static int parse_cidr(const char *s, struct ip_set *set) { (void)s; set->ip = 1; return 0; }
static void set_status(int s, const char *m) { (void)s; (void)m; errors++; }

/* IMPLEMENTATION */

static void start(int fails)
{
	struct ip_set addr = { 1 };
	reloads = resyncs = restores = attaches = mutex_inits = sem_inits = addr_calls = errors = 0;
	addr_fails = fails;
	now = wd_ok = delays = 0;
	delay_limit = 100;
	RESET;
	early_interface();
	if (!setjmp(gave_up)) boot_interface(addr);
}

int main(void)
{
	/* the address works at once: nothing is repeated */
	start(0);
	assert(attaches == 1 && mutex_inits == 1 && sem_inits == 1);
	assert(addr_calls == 1 && if_ready && !errors && restores == 1 && reloads == 1);
	/* it fails once: only the address is retried */
	start(1);
	assert(attaches == 1);
	assert(mutex_inits == 1 && sem_inits == 1);
	assert(addr_calls == 2 && if_ready && !errors);
	/* it fails several times: retried at intervals until it works; the watchdog time starts then */
	start(10);
	assert(attaches == 1 && mutex_inits == 1 && sem_inits == 1);
	assert(resyncs == 1);	/* port forwarding from the tunnel: once, with the address */
	assert(restores == 1);	/* and the NAT rules naming wg0 */
	assert(reloads == 1);	/* and the filter lines naming it: once */
	assert(addr_calls == 11 && if_ready && errors == 1);
	assert(delays == 9 && wd_ok == now && now == 6 * 5 + 3 * 30);
	/* it keeps failing: still retrying, one attach, one error message */
	start(1000);
	assert(attaches == 1 && mutex_inits == 1 && sem_inits == 1);
	assert(delays == delay_limit && addr_calls == delay_limit + 1);
	assert(!if_ready && errors == 1 && resyncs == 0 && restores == 0 && reloads == 0);
	/* every try prints an error: after ten tries they are 5 minutes apart */
	assert(now == 6 * 5 + 3 * 30 + (delay_limit - 9) * 300);
	puts("PASS wg0 attached once, address retried");
	return 0;
}
