/* wg0 start-up (wg/wg_ecos.c): a failed address setup is retried without attaching the interface again */
#include <assert.h>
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
static int attaches, mutex_inits, sem_inits, addr_calls, addr_fails, errors;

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
static void CFG_get_strn(int id, char *v, int len) { (void)len; strcpy(v, id == CFG_SYS_WG_ADDR ? "a" : "1"); }
static int parse_cidr(const char *s, struct ip_set *set) { (void)s; set->ip = 1; return 0; }
static void set_status(int s, const char *m) { (void)s; (void)m; errors++; }

/* IMPLEMENTATION */

static void start(int fails)
{
	struct ip_set addr = { 1 };
	attaches = mutex_inits = sem_inits = addr_calls = errors = 0;
	addr_fails = fails;
	RESET;
	early_interface();
	boot_interface(addr);
}

int main(void)
{
	/* the address works at once: nothing is repeated */
	start(0);
	assert(attaches == 1 && mutex_inits == 1 && sem_inits == 1);
	assert(addr_calls == 1 && if_ready && !errors);
	/* it fails once: only the address is retried */
	start(1);
	assert(attaches == 1);
	assert(mutex_inits == 1 && sem_inits == 1);
	assert(addr_calls == 2 && if_ready && !errors);
	/* it keeps failing: still one attach, and the error is reported */
	start(2);
	assert(attaches == 1 && mutex_inits == 1 && sem_inits == 1);
	assert(addr_calls == 2 && !if_ready && errors == 1);
	puts("PASS wg0 attached once, address retried");
	return 0;
}
