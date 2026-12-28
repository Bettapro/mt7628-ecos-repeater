/* LAN DHCP server start (dhcpd/src/dhcpd.c, DHCPD_init): never in repeater/AP
 * mode, else as LAN_DHCPD_EN says. The function is cut from the source; the
 * configuration and the kernel are stubbed. */
#include <assert.h>
#include <stdio.h>

#define CFG_SYS_OPMODE 1
#define CFG_LAN_DHCPD_EN 2
#define INITIATE 1

typedef unsigned int cyg_handle_t;
typedef int cyg_thread_entry_t;

static int cfg_opmode, cfg_enabled;
static int created, resumed, posted;
static int dhcpd_running, dhcpd_cmd;
static int dhcpd_wake, dhcpd_thread;
static cyg_handle_t dhcpd_thread_h;
static char dhcpd_stack[5120];

static int CFG_get(int id, void *val)
{
	*(int *)val = id == CFG_SYS_OPMODE ? cfg_opmode : cfg_enabled;
	return 0;
}

static void DHCPD_daemon(void) {}
#define cyg_semaphore_init(s, v) ((void)(s))
#define cyg_semaphore_post(s) ((void)(s), posted++)
#define cyg_thread_create(...) ((void)DHCPD_daemon, (void)dhcpd_stack, (void)&dhcpd_thread, created++)
#define cyg_thread_resume(h) ((void)(h), resumed++)

/* IMPLEMENTATION */

int main(void)
{
	int opmode, enabled;

	for (opmode = 1; opmode <= 3; opmode++) {
		for (enabled = 0; enabled <= 1; enabled++) {
			int expected = enabled && opmode != 3;

			cfg_opmode = opmode;
			cfg_enabled = enabled;
			created = resumed = posted = dhcpd_running = dhcpd_cmd = 0;
			DHCPD_init();
			printf("opmode %d LAN_DHCPD_EN %d: started %d\n", opmode, enabled, created);
			fflush(stdout);
			assert(created == expected && resumed == expected && dhcpd_running == expected);
			assert(dhcpd_cmd == (expected ? INITIATE : 0));
			/* second call (configuration change): wakes the running server only */
			DHCPD_init();
			assert(created == expected && posted == expected);
		}
	}
	puts("PASS dhcpd_init");
	return 0;
}
