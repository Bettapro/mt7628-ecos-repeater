/* Host test of the Wi-Fi calibration restore (ramboot cal-check / cal-restore) on a simulated
 * NOR flash. tools/test_wifi_ui.py builds IMPLEMENTATION from flash_policy.h, cal_policy.h, the
 * TFTP receiver, the flash helpers and command of cli/ramboot.c and cli/ramboot_cal.h. All the
 * MAC addresses are invented. */
#include <assert.h>
#include <errno.h>
#include <setjmp.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <netinet/in.h>

typedef unsigned int cyg_flashaddr_t;
typedef unsigned long cyg_tick_count_t;
typedef int cyg_sem_t;
typedef struct { unsigned int block_size, blocks; } block_info_t;
typedef struct { unsigned int start, end, num_block_infos; block_info_t *block_info; } cyg_flash_info_t;

static unsigned char flashmem[0x200000], before[0x200000];
static block_info_t blocks;
static cyg_flash_info_t geometry = { 0, 0x1fffff, 1, &blocks };
static int erases, programs, fail_erase, fail_program, flip_program, bad_reboot_guard;
/* fail_read: number of the failing read, or -1 for every read once something was programmed;
 * cut_program/cut_len: power lost during that program call, after cut_len bytes */
static int reads, fail_read, cut_program, power_off;
/* the first erase_bytes bytes from offset erase_from of the sector are erased, then it fails */
static unsigned int erase_from, erase_bytes;
static unsigned int cut_len;

#define RB_MAX_PAYLOAD (1024U * 1024U)
#define RB_LOAD 0x80500000U
#define RB_CAL_CHECK 1
#define RB_CAL_RESTORE 2
static const char *rb_error = "none", *rb_state = "idle";
static int rb_fw_incomplete, rb_flashing, rb_busy, rb_boot, rb_install, rb_install_check;
static int rb_cal, rb_cal_has_mac, rb_cal_incomplete, rb_cal_fw_before;
static unsigned char rb_cal_mac[6], *rb_cal_keep;
static unsigned int rb_received;
static struct in_addr rb_server;
static char rb_file[128];
static cyg_sem_t rb_sem;
static int posted;

static char out[8192];
static int diag_printf(const char *fmt, ...)
{
	va_list ap;
	size_t n = strlen(out);
	va_start(ap, fmt);
	if (n < sizeof(out) - 512) vsnprintf(out + n, sizeof(out) - n, fmt, ap);
	va_end(ap);
	return 0;
}
static void watchdog_tmr_func(void) {}
static void wd_hw_feed(void) {}
static int cyg_flash_get_info(int index, cyg_flash_info_t *info) { (void)index; *info = geometry; return 0; }
/* only the calibration sector may ever be erased or programmed */
static void in_sector(unsigned int addr, unsigned int len)
{
	assert(len && addr >= 0x40000 && addr < 0x50000 && len <= 0x50000 - addr);
	/* while writing, every restart is held or refused */
	if (!rb_flashing || !rb_fw_incomplete || !rb_cal_incomplete) bad_reboot_guard = 1;
}
static int cyg_flash_erase(unsigned int addr, unsigned int len, cyg_flashaddr_t *err)
{
	(void)err;
	in_sector(addr, len);
	erases++;
	if (power_off) return -1;
	if (erase_bytes) {
		memset(flashmem + 0x40000 + erase_from, 0xff, erase_bytes);
		return -1;
	}
	if (fail_erase < 0 || erases == fail_erase) return -1;
	memset(flashmem + addr, 0xff, len);
	return 0;
}
static int cyg_flash_program(unsigned int addr, const void *src, unsigned int len, cyg_flashaddr_t *err)
{
	const unsigned char *p = src;
	unsigned int i;
	(void)err;
	in_sector(addr, len);
	programs++;
	if (power_off) return -1;
	if (programs == cut_program) {
		for (i = 0; i < len && i < cut_len; i++) flashmem[addr + i] &= p[i];
		power_off = 1;
		return -1;
	}
	if (fail_program < 0 || programs == fail_program) return -1;
	for (i = 0; i < len; i++) flashmem[addr + i] &= p[i];
	if (programs == flip_program) flashmem[addr + len - 1] ^= 1;
	return 0;
}
static int cyg_flash_read(unsigned int addr, void *dst, unsigned int len, cyg_flashaddr_t *err)
{
	(void)err;
	assert(addr + len <= sizeof(flashmem));
	reads++;
	if (fail_read < 0 ? programs > 0 : reads == fail_read) return -1;
	memcpy(dst, flashmem + addr, len);
	return 0;
}

/* TFTP server model: sends tftp_len bytes of tftp_data in 512-byte blocks, then falls silent */
static const unsigned char *tftp_data;
static unsigned int tftp_len, tftp_block, tftp_stop_at;
static cyg_tick_count_t ticks;
static cyg_tick_count_t cyg_current_time(void) { return ticks; }
static int fake_socket(void) { tftp_block = 0; return 7; }
static int fake_select(fd_set *rd) { (void)rd; ticks += 2; return tftp_block < tftp_stop_at; }
static int fake_recvfrom(unsigned char *p, struct sockaddr_in *from)
{
	unsigned int off = tftp_block * 512, n = off < tftp_len ? tftp_len - off : 0;
	if (n > 512) n = 512;
	tftp_block++;
	p[0] = 0; p[1] = 3; p[2] = tftp_block >> 8; p[3] = tftp_block;
	memcpy(p + 4, tftp_data + off, n);
	memset(from, 0, sizeof(*from));
	from->sin_addr = rb_server;
	return n + 4;
}
#define socket(a, b, c) fake_socket()
#define select(n, r, w, e, t) fake_select(r)
#define recvfrom(fd, p, len, fl, from, flen) fake_recvfrom(p, (struct sockaddr_in *)(from))
#define sendto(fd, p, len, fl, to, tolen) ((int)(len))
#define close(fd) ((void)(fd))
#define sin_len sin_zero[0]

static int rb_claim(void) { if (rb_busy) return 0; rb_busy = 1; return 1; }
static int rb_start_worker(void) { return 0; }
static void cyg_semaphore_post(cyg_sem_t *s) { (void)s; posted++; }
static unsigned int fake_addr(const char *s) { return strcmp(s, "10.0.0.1") ? 0xffffffffU : 1; }
#define inet_addr fake_addr
#ifndef INADDR_NONE
#define INADDR_NONE 0xffffffffU
#endif

/* the loader thread: one request per call of run_worker() */
typedef unsigned long cyg_addrword_t;
static unsigned char *rb_buf;
static unsigned int rb_buf_size;
static void *rb_buf_owner;
static void (*rb_buf_release)(void *);
static int rb_reboot_after;
static jmp_buf worker_idle;
static int waits, launched, released, reboots;
static void cyg_semaphore_wait(cyg_sem_t *s) { (void)s; if (waits++) longjmp(worker_idle, 1); }
static int rb_launch(unsigned char *image, unsigned int size) { (void)image; (void)size; launched++; return 0; }
#define RR_INSTALL 1
static void restart_reason_set(int reason, int detail) { (void)reason; (void)detail; }
static void cyg_thread_delay(int ticks_) { (void)ticks_; }
int mon_snd_cmd(int cmd) { (void)cmd; reboots++; return 0; }
static void release(void *owner) { (void)owner; released++; }

/* include/board_profile.h: the image name check is part of the extracted code */
#define BOARD_NAME "LV-WR01M"

/* IMPLEMENTATION */

/* a request of the web page (image already in memory): boot or install */
static void run_worker(int boot, int install)
{
	static unsigned char page_image[256];
	rb_buf = page_image; rb_buf_size = sizeof(page_image); rb_buf_release = release;
	rb_cal = 0; rb_boot = boot; rb_install = install; rb_install_check = 0; rb_reboot_after = install;
	rb_busy = 1; rb_error = "none";
	waits = launched = released = reboots = 0;
	if (!setjmp(worker_idle)) rb_worker(0);
	assert(released == 1 && !rb_busy);
}

static unsigned char good[0x10000];
static const unsigned char wifi[6] = { 0x02, 0x11, 0x22, 0x33, 0x44, 0x55 };

static void make_good(unsigned char *p)
{
	unsigned int i;
	memset(p, 0xff, 0x10000);
	for (i = 0; i < 0x200; i++) p[i] = (i * 7 + 3) & 0x7f;
	p[0] = 0x28; p[1] = 0x76;
	memcpy(p + 4, wifi, 6);
	memcpy(p + 0x28, wifi, 6); p[0x2d] = 0x56;
	memcpy(p + 0x2e, wifi, 6); p[0x33] = 0x57;
}
/* flash = same device as the file, with some calibration bytes damaged */
static void reset(void)
{
	unsigned int i;
	for (i = 0; i < sizeof(flashmem); i++) flashmem[i] = (i * 13 + 7) & 0xff;
	make_good(good);
	memcpy(flashmem + 0x40000, good, 0x10000);
	memset(flashmem + 0x40100, 0, 16);
	memcpy(before, flashmem, sizeof(before));
	erases = programs = fail_erase = fail_program = flip_program = bad_reboot_guard = 0;
	reads = fail_read = cut_program = power_off = 0; cut_len = erase_from = erase_bytes = 0;
	blocks.block_size = 0x10000; blocks.blocks = 32;
	rb_error = "none"; rb_fw_incomplete = rb_cal_incomplete = rb_cal_fw_before = rb_flashing = 0;
	free(rb_cal_keep); rb_cal_keep = 0;
	out[0] = 0;
}
static void outside_untouched(void)
{
	assert(!memcmp(flashmem, before, 0x40000));
	assert(!memcmp(flashmem + 0x50000, before + 0x50000, sizeof(flashmem) - 0x50000));
	assert(!bad_reboot_guard);
	assert(!rb_flashing);
}
static void untouched(void) { assert(!erases && !programs); assert(!memcmp(flashmem, before, sizeof(flashmem))); }
static unsigned char *copy(const unsigned char *p) { unsigned char *c = malloc(0x10000); memcpy(c, p, 0x10000); return c; }
static void job(int op, const unsigned char *file, const unsigned char *mac)
{
	rb_cal = op;
	rb_cal_has_mac = mac != 0;
	if (mac) memcpy(rb_cal_mac, mac, 6);
	out[0] = 0; rb_error = "none";
	rb_cal_job(file ? copy(file) : 0, file ? 0x10000 : 0);
	outside_untouched();
}
static void refused(const unsigned char *file, const unsigned char *mac, const char *why)
{
	int op;
	for (op = RB_CAL_CHECK; op <= RB_CAL_RESTORE; op++) {
		job(op, file, mac);
		assert(!strcmp(rb_state, "failed"));
		assert(strstr(rb_error, why));
		untouched();
		assert(!rb_fw_incomplete && !rb_cal_keep);
	}
}
static void restored(void)
{
	assert(!strcmp(rb_state, "cal_restored"));
	assert(!memcmp(flashmem + 0x40000, good, 0x10000));
	assert(!rb_fw_incomplete && !rb_cal_incomplete && !rb_cal_keep);
	assert(strstr(out, "restart the device"));
}

int main(void)
{
	static unsigned char file[0x10000], image[0x10001];
	unsigned char other[6] = { 0x02, 0x99, 0x88, 0x77, 0x66, 0x55 }, *got;
	unsigned int size, i;

	/* valid file: check writes nothing, restore writes the sector only */
	reset();
	job(RB_CAL_CHECK, good, 0);
	assert(!strcmp(rb_state, "cal_checked") && strstr(out, "16 bytes differ") && strstr(out, "crc32="));
	untouched();
	job(RB_CAL_RESTORE, good, 0);
	restored(); assert(erases == 1 && programs == 18);

	/* identical: nothing written */
	memcpy(before, flashmem, sizeof(before)); erases = programs = 0;
	job(RB_CAL_RESTORE, good, 0);
	assert(strstr(out, "nothing to write")); untouched();

	/* each reason to refuse the file */
	reset(); make_good(file); file[1] = 0x86; refused(file, 0, "chip id");
	reset(); make_good(file); memset(file + 4, 0, 6); refused(file, 0, "Wi-Fi MAC of the file");
	reset(); make_good(file); file[4] = 0x01; refused(file, 0, "Wi-Fi MAC of the file");
	reset(); make_good(file); memset(file + 4, 0xff, 6); refused(file, 0, "Wi-Fi MAC of the file");
	reset(); memset(file, 0xff, sizeof(file)); memcpy(file, good, 10); refused(file, 0, "almost empty");
	assert(cal_check_file(good, 0xffff) && cal_check_file(good, 0x10001) && !cal_check_file(good, 0x10000));

	/* MAC in flash damaged: the argument is required and must be the one of the file */
	reset(); memset(flashmem + 0x40000, 0xff, 0x1000); memcpy(before, flashmem, sizeof(before));
	refused(good, 0, "not valid");
	assert(strstr(out, "Wi-Fi MAC 02:11:22:33:44:55") && strstr(out, "Wi-Fi MAC ff:ff:ff:ff:ff:ff"));
	refused(good, other, "not the Wi-Fi MAC of the file");
	job(RB_CAL_RESTORE, good, wifi); restored();
	/* another device: same rule */
	reset(); memcpy(flashmem + 0x40004, other, 6); memcpy(before, flashmem, sizeof(before));
	refused(good, 0, "differ from the file");
	refused(good, other, "not the Wi-Fi MAC of the file");
	job(RB_CAL_RESTORE, good, wifi); restored();
	reset(); memcpy(flashmem + 0x40028, other, 6); memcpy(before, flashmem, sizeof(before));
	refused(good, 0, "differ from the file");

	/* erase block larger than the sector, or across its boundary */
	reset(); blocks.block_size = 0x20000; blocks.blocks = 16; refused(good, 0, "erase block");
	reset(); blocks.block_size = 0x30000; blocks.blocks = 11; refused(good, 0, "erase block");
	reset(); blocks.block_size = 0x1000; blocks.blocks = 512;
	job(RB_CAL_RESTORE, good, 0); restored(); assert(erases == 16);
	assert(cal_range_ok(0x40000, 0x10000) && !cal_range_ok(0x3ffff, 2) && !cal_range_ok(0x4ffff, 2) &&
	       !cal_range_ok(0x50000, 1) && !cal_range_ok(0x40000, 0) && !cal_range_ok(0x40000, 0x10001));

	/* one failure, then success: erase, program, readback */
	reset(); fail_erase = 1; job(RB_CAL_RESTORE, good, 0); restored(); assert(erases == 2);
	reset(); fail_program = 3; job(RB_CAL_RESTORE, good, 0); restored(); assert(erases == 2);
	reset(); flip_program = 18; job(RB_CAL_RESTORE, good, 0); restored(); assert(erases == 2);

	/* permanent error: three attempts, copy kept, restarts refused, loud message */
	reset(); fail_program = -1;
	job(RB_CAL_RESTORE, good, 0);
	assert(erases == 3 && !strcmp(rb_state, "failed") && rb_fw_incomplete && rb_cal_incomplete);
	assert(rb_cal_keep && !memcmp(rb_cal_keep, good, 0x10000) && strstr(out, "DO NOT RESTART"));
	/* a check does not drop the state or the copy */
	job(RB_CAL_CHECK, good, wifi);
	assert(rb_fw_incomplete && rb_cal_keep && strstr(out, "DO NOT RESTART"));
	/* repeated without the PC: the flash is erased now, so the MAC is asked */
	fail_program = 0;
	job(RB_CAL_RESTORE, 0, 0);
	assert(rb_fw_incomplete && rb_cal_keep && strstr(rb_error, "not valid"));
	job(RB_CAL_RESTORE, 0, wifi); restored(); assert(strstr(out, "copy kept in RAM"));

	/* every erase fails and the valid sector is as before: nothing to hold, restarts allowed */
	reset(); fail_erase = -1; job(RB_CAL_RESTORE, good, 0);
	assert(erases == 3 && !programs && !strcmp(rb_state, "failed") && !strcmp(rb_error, "flash erase failed"));
	assert(!rb_fw_incomplete && !rb_cal_incomplete && !rb_cal_keep);
	assert(!memcmp(flashmem, before, sizeof(flashmem)));
	assert(strstr(out, "unchanged: the device can be restarted") && !strstr(out, "DO NOT RESTART"));
	fail_erase = 0; job(RB_CAL_RESTORE, good, 0); restored();
	/* a partial erase, down to one byte, keeps it incomplete: the sector still passes the checks */
	reset(); erase_from = 0x10; erase_bytes = 1; job(RB_CAL_RESTORE, good, 0);
	assert(erases == 3 && !programs && !cal_check_file(flashmem + 0x40000, 0x10000));
	assert(rb_fw_incomplete && rb_cal_incomplete && rb_cal_keep && !strstr(out, "unchanged"));
	/* opened by an earlier command: a later one that changes nothing does not close it */
	erase_bytes = 0; fail_erase = -1; job(RB_CAL_RESTORE, 0, 0);
	assert(rb_fw_incomplete && rb_cal_incomplete && rb_cal_keep && !strstr(out, "unchanged"));
	/* an unchanged sector that is not a calibration stays incomplete */
	reset(); memset(flashmem + 0x40000, 0xff, 0x1000); memcpy(before, flashmem, sizeof(before));
	fail_erase = -1; job(RB_CAL_RESTORE, good, wifi);
	assert(!memcmp(flashmem, before, sizeof(flashmem)) && rb_cal_incomplete && rb_cal_keep);
	/* the sector cannot be read again (header, CRC, byte count): incomplete */
	{
		static const int at[] = { 514, 515, 771 };
		for (i = 0; i < 3; i++) {
			reset(); fail_erase = -1; fail_read = at[i];
			job(RB_CAL_RESTORE, good, 0);
			assert(erases == 3 && rb_fw_incomplete && rb_cal_incomplete && rb_cal_keep);
		}
	}
	/* a firmware install that was already incomplete stays so, and no restart is suggested */
	reset(); rb_fw_incomplete = 1; job(RB_CAL_RESTORE, good, 0);
	assert(rb_fw_incomplete == 1 && !rb_cal_incomplete && !strcmp(rb_state, "cal_restored"));
	assert(strstr(out, "install the firmware before restarting, do not power off"));
	assert(!strstr(out, "restart the device"));
	job(RB_CAL_RESTORE, good, 0);
	assert(strstr(out, "nothing to write") && strstr(out, "install the firmware before restarting"));
	reset(); rb_fw_incomplete = 1; fail_erase = -1; job(RB_CAL_RESTORE, good, 0);
	assert(rb_fw_incomplete == 1 && !rb_cal_incomplete && !rb_cal_keep);
	assert(strstr(out, "unchanged: install the firmware before restarting"));
	assert(!strstr(out, "can be restarted"));

	/* read failure before the write: refused, flash untouched */
	{
		static const int at[] = { 1, 2, 258 };
		for (i = 0; i < 3; i++) {
			reset(); fail_read = at[i];
			job(RB_CAL_RESTORE, good, 0);
			assert(!strcmp(rb_state, "failed") && strstr(rb_error, "flash read failed"));
			untouched(); assert(!rb_fw_incomplete && !rb_cal_keep);
		}
	}
	/* read failure after the write: incomplete until a restore can read the flash back */
	reset(); fail_read = -1; job(RB_CAL_RESTORE, good, 0);
	assert(erases == 3 && !strcmp(rb_state, "failed") && rb_fw_incomplete && rb_cal_keep);
	job(RB_CAL_RESTORE, good, 0);
	assert(strstr(rb_error, "flash read failed") && rb_fw_incomplete && rb_cal_keep);
	fail_read = 0; job(RB_CAL_RESTORE, good, 0); restored(); assert(erases == 3);

	/* while incomplete, a file that is refused does not replace the good copy */
	reset(); fail_program = -1; job(RB_CAL_RESTORE, good, 0);
	got = rb_cal_keep; assert(got);
	make_good(file); file[1] = 0x86; job(RB_CAL_RESTORE, file, wifi);
	assert(strstr(rb_error, "chip id") && rb_cal_keep == got && !memcmp(got, good, 0x10000));
	make_good(file); memcpy(file + 4, other, 6); job(RB_CAL_RESTORE, file, 0);
	assert(strstr(rb_error, "not valid") && rb_cal_keep == got && !memcmp(got, good, 0x10000));
	assert(strstr(out, "device label") && !strstr(out, "\"file\" line"));
	job(RB_CAL_RESTORE, 0, wifi);	/* TFTP failed: the copy is written, the flash still fails */
	assert(rb_cal_keep == got && !memcmp(got, good, 0x10000));
	fail_program = 0; job(RB_CAL_RESTORE, 0, wifi); restored();
	/* a file equal to what the flash still holds is not the copy being restored */
	reset(); erase_from = 0x100; erase_bytes = 0x100; job(RB_CAL_RESTORE, good, 0);
	got = rb_cal_keep; assert(got);
	erase_bytes = 0;
	memcpy(file, flashmem + 0x40000, 0x10000);
	job(RB_CAL_RESTORE, file, 0);
	assert(strstr(rb_error, "not the copy") && rb_cal_incomplete && rb_cal_keep == got && !memcmp(got, good, 0x10000));
	job(RB_CAL_RESTORE, 0, 0); restored();
	/* a file that passes the checks and reaches the write becomes the copy */
	reset(); fail_program = -1; job(RB_CAL_RESTORE, good, 0);
	make_good(file); file[0x100] ^= 1; job(RB_CAL_RESTORE, file, wifi);
	assert(rb_cal_keep && !memcmp(rb_cal_keep, file, 0x10000));

	/* power lost in any program call: the sector is then invalid or complete */
	{
		unsigned int n, k;
		for (n = 1; n <= 18; n++) {
			unsigned int len = n <= 15 ? 4096 : n == 16 ? 4092 : 2;
			unsigned int cuts[5] = { 0, 1, len / 2, len - 1, len };
			for (k = 0; k < 5; k++) {
				reset(); cut_program = n; cut_len = cuts[k];
				job(RB_CAL_RESTORE, good, 0);
				assert(power_off && rb_cal_incomplete);
				assert(!cal_chip_ok(flashmem + 0x40000) || !memcmp(flashmem + 0x40000, good, 0x10000));
			}
		}
	}

	/* no boot and no install while incomplete: both restart and lose the copy */
	reset(); fail_program = -1; job(RB_CAL_RESTORE, good, 0);
	memcpy(before, flashmem, sizeof(before));
	for (i = 0; i < 2; i++) {
		run_worker(!i, i);
		assert(!strcmp(rb_state, "failed") && !strcmp(rb_error, "calibration restore incomplete"));
		assert(!launched && !reboots && rb_cal_keep && ramboot_cal_incomplete());
		assert(!memcmp(flashmem, before, sizeof(flashmem)));
	}
	fail_program = 0; job(RB_CAL_RESTORE, 0, wifi); restored();
	run_worker(1, 0); assert(launched == 1 && !strcmp(rb_state, "booting"));

	/* TFTP: exact size only, truncated transfers refused */
	make_good(good); memcpy(image, good, 0x10000); strcpy(rb_file, "cal.bin"); rb_server.s_addr = 1;
	rb_cal = RB_CAL_CHECK; tftp_data = image;
	tftp_len = 0x10000; tftp_stop_at = 1000;
	got = 0; assert(!rb_fetch(&got, &size) && size == 0x10000 && !memcmp(got, good, size)); free(got);
	tftp_len = 0xffff; assert(rb_fetch(&got, &size) < 0 && strstr(rb_error, "65536"));
	tftp_len = 0x10001; assert(rb_fetch(&got, &size) < 0 && strstr(rb_error, "exceeds"));
	tftp_len = 0; assert(rb_fetch(&got, &size) < 0 && strstr(rb_error, "65536"));
	tftp_len = 0x10000; tftp_stop_at = 100; assert(rb_fetch(&got, &size) < 0 && strstr(rb_error, "TFTP"));

	/* command line; a request already running (install or restore) refuses another one */
	{
		char *check[] = { "cal-check", "10.0.0.1", "cal.bin", "02:11:22:33:44:55" };
		char *restore[] = { "cal-restore", "10.0.0.1", "cal.bin", "CONFIRM-CALIBRATION", "02-11-22-33-44-55" };
		char *wrong[] = { "cal-restore", "10.0.0.1", "cal.bin", "CONFIRM-FLASH" };
		char *badmac[] = { "cal-check", "10.0.0.1", "cal.bin", "02:11:22:33:44" };
		rb_busy = 0; assert(!rb_cal_cmd(3, check) && rb_cal == RB_CAL_CHECK && !rb_cal_has_mac && posted == 1);
		assert(rb_cal_cmd(5, restore) < 0 && rb_cal == RB_CAL_CHECK && posted == 1);
		rb_busy = 0; assert(!rb_cal_cmd(5, restore) && rb_cal == RB_CAL_RESTORE && rb_cal_has_mac);
		assert(!memcmp(rb_cal_mac, wifi, 6) && !rb_install && !rb_boot);
		rb_busy = 0; posted = 0;
		assert(rb_cal_cmd(3, restore) < 0 && rb_cal_cmd(4, wrong) < 0 && rb_cal_cmd(4, badmac) < 0);
		assert(!posted && !rb_busy);
	}
	puts("PASS: calibration restore: file checks, MAC rule, sector-only writes, retries, kept copy, TFTP size");
	return 0;
}
