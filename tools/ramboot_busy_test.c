/* Host test for the single owner of the RAM loader (cli/ramboot.c): the web interface and the
 * console command cannot both take it. tools/test_wifi_ui.py puts the code from rb_claim to the
 * end of the file at IMPLEMENTATION. */
#include <assert.h>
#include <stdio.h>
#include <string.h>

typedef int cyg_thread, cyg_sem_t, cyg_handle_t, CYG_INTERRUPT_STATE;
struct in_addr { unsigned int s_addr; };
#define INADDR_NONE 0xffffffffU
#define RB_STACK_SIZE 8192
#define HAL_DISABLE_INTERRUPTS(x) ((x) = 0)
#define HAL_RESTORE_INTERRUPTS(x) ((void)(x))

static cyg_thread rb_thread;
static cyg_handle_t rb_handle;
static cyg_sem_t rb_sem;
static unsigned char *rb_stack;
static volatile int rb_started, rb_busy, rb_flashing, rb_fw_incomplete;
static const char * volatile rb_state = "idle";
static const char * volatile rb_error = "none";
static volatile unsigned int rb_received;
static struct in_addr rb_server;
static unsigned char *rb_buf;
static unsigned int rb_buf_size;
static void *rb_buf_owner;
static void (*rb_buf_release)(void *);
static int rb_reboot_after;
static char rb_file[128];
static int rb_boot, rb_install, rb_install_check;
/* calibration commands: covered by tools/ramboot_cal_test.c */
#define RB_CAL_CHECK 1
#define RB_CAL_RESTORE 2
static int rb_cal, rb_cal_has_mac;
static unsigned char rb_cal_mac[6];
static volatile int rb_cal_incomplete;
static int cal_parse_mac(const char *s, unsigned char *mac) { (void)s; (void)mac; return -1; }

static int locked, posted, released, no_memory, bad_header, bad_geometry;
/* what another thread does while the current request is being prepared */
static void (*meanwhile)(void);
static void preempt(void)
{
	void (*f)(void) = meanwhile;
	assert(!locked);
	meanwhile = 0;
	if (f) f();
}

static void cyg_scheduler_lock(void) { locked++; }
static void cyg_scheduler_unlock(void) { assert(locked == 1); locked--; }
static void cyg_semaphore_init(cyg_sem_t *s, int n) { (void)s; (void)n; }
static void cyg_semaphore_post(cyg_sem_t *s) { (void)s; posted++; }
static void cyg_thread_resume(cyg_handle_t h) { (void)h; }
#define cyg_thread_create(...) ((void)rb_thread, (void)rb_handle)
static void *test_malloc(unsigned int n) { static char stack[1]; (void)n; return no_memory ? 0 : stack; }
#define malloc test_malloc
static void rb_worker(int unused) { (void)unused; }
static int diag_printf(const char *fmt, ...) { (void)fmt; return 0; }
static unsigned int rb_be32(const unsigned char *p) { (void)p; return 0; }
static int rb_header(const unsigned char *p, unsigned int *total)
{
	(void)p;
	*total = 256;
	if (bad_header) rb_error = "bad header";
	return bad_header;
}
static unsigned int rb_crc32(const unsigned char *p, unsigned int n) { (void)p; (void)n; preempt(); return 0; }
static int rb_flash_geometry(unsigned int size, int print) { (void)size; (void)print; return bad_geometry; }
static int rb_flash_info(void) { return 0; }
static int rb_flash_read_config(const char *a, const char *b) { (void)a; (void)b; return 0; }
static int rb_dma_stop(unsigned int *e, unsigned int *w) { *e = *w = 0; return 0; }
static void rb_dma_restore(unsigned int e, unsigned int w) { (void)e; (void)w; }
static unsigned int inet_addr(const char *s) { preempt(); return strcmp(s, "10.0.0.1") ? INADDR_NONE : 1; }

/* IMPLEMENTATION */

static unsigned char image[256];
static void release(void *owner) { (void)owner; released++; }
static int web(int mode, const char **err) { return ramboot_web(image, sizeof image, mode, image, release, err); }
static int console(const char *cmd, const char *ip, const char *file)
{
	char a[16], b[16], c[200], d[] = "CONFIRM-FLASH";
	char *argv[4] = { a, b, c, d };
	strcpy(a, cmd); strcpy(b, ip); strcpy(c, file);
	return cmd_ramboot(strcmp(cmd, "install") ? 3 : 4, argv);
}

static void console_refused(void) { assert(console("boot", "10.0.0.1", "other.img") == -1); }
static void web_refused(void)
{
	const char *err;
	int before = released;
	assert(web(2, &err) == -1 && !strcmp(err, "busy") && released == before + 1);
}

/* the loader is free again after a refusal */
static void is_free(void) { assert(!rb_busy && !locked); }

int main(void)
{
	const char *err;
	char longname[160];
	image[73] = 4;
	image[75] = 0x80;
	memset(longname, 'a', sizeof longname - 1);
	longname[sizeof longname - 1] = 0;

	/* refusals before the worker: released, and the next request is accepted */
	bad_header = 1;
	assert(web(1, &err) == -1 && !strcmp(err, "bad header")); is_free();
	bad_header = 0;
	bad_geometry = 1;
	assert(web(2, &err) == -1); is_free();
	bad_geometry = 0;
	assert(!web(0, &err)); is_free();
	no_memory = 1;
	assert(web(1, &err) == -1); is_free();
	assert(console("boot", "10.0.0.1", "a.img") == -1); is_free();
	no_memory = 0;
	assert(console("boot", "10.0.0.1", "") == -1); is_free();
	assert(console("boot", "10.0.0.1", longname) == -1); is_free();
	assert(console("boot", "bad", "a.img") == -1); is_free();
	assert(released == 4 && !posted);

	/* a console command while the web image is being validated */
	meanwhile = console_refused;
	assert(!web(1, &err) && posted == 1 && rb_busy && rb_boot && !rb_install && rb_buf == image);
	web_refused();
	console_refused();
	assert(posted == 1 && rb_boot && !rb_install);

	/* a web install while the console command is being prepared */
	rb_busy = 0; rb_buf = 0;
	meanwhile = web_refused;
	assert(!console("boot", "10.0.0.1", "a.img") && posted == 2 && rb_busy);
	assert(rb_boot && !rb_install && !rb_buf && !strcmp(rb_file, "a.img"));
	puts("PASS: ramboot takes one request at a time, web and console");
	return 0;
}
