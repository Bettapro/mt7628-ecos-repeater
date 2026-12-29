/* Host test of the settings save (ES063): the flash is failed, silently corrupted or powered
 * off at every erase and program of a complete save. After each fault the boot code must find
 * the old settings or the new ones, whole, and a save that reports success must be true.
 * A boot from the backup rewrites the window: that repair is failed and powered off the same way.
 * The real code is used: CFG_save and CFG_save_user, CFG_load (the choice of the copy at boot),
 * the repair block of CFG_start, flsh_read/write/erase (drivers/flshdrv.c) and cfg/cfg_backup.c, built as its own unit against
 * fake headers. The flash has NOR semantics (erase sets 0xFF, programming only clears bits).
 * Modelled here: the list content, CFG_get, the read-only entries, the locks, the Wi-Fi parsing
 * (CONFIG_WIRELESS off). The rest of the sector around the window is blank, as on the device. */
#include <assert.h>
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <cyg/kernel/kapi.h>
#include <cyg/infra/diag.h>
#include <cyg/io/flash.h>
#include <flash_policy.h>

/* CONSTANTS */
/* TYPES */

/* any string key with an index: stands for CFG_LAN_DHCPD_DLEASE */
#ifndef CFG_LAN_DHCPD_DLEASE
#define CFG_LAN_DHCPD_DLEASE ((int)CFG_ID_(2, 8, 3, 0))
#endif

#define CFG_LOCK() (void)0
#define CFG_UNLOCK() (void)0
#define cfg_log(...) (void)0
#define F_BLOCK_UNIT_SFT 10
#define F_FLAG_SETUP 1
#define FLASH_PROTECT_AREA 0x30000
#define CFG_SYS_FMW_IDSTR 0x7f000001

int cfg_backup_read(char *buf, unsigned int sz);
int cfg_backup_write(unsigned int off, unsigned int len);

typedef int cyg_mutex_t;
typedef unsigned int cyg_handle_t;
static void cyg_scheduler_lock(void) {}
static void cyg_scheduler_unlock(void) {}
static void cyg_mutex_init(cyg_mutex_t *m) { *m = 0; }
static void cyg_mutex_lock(cyg_mutex_t *m) { assert(!*m); *m = 1; }
static void cyg_mutex_unlock(cyg_mutex_t *m) { *m = 0; }
static cyg_handle_t cyg_thread_self(void) { return 1; }
#define untimeout(f, a) (void)0
int diag_printf(const char *format, ...) { (void)format; return 0; }
static void watchdog_tmr_func(void) {}
static struct { int flags, block_num; unsigned short block[64]; } FlshParm;
static int flsh_init(void) { return 0; }

/* what another thread does while the save allocates its copy or writes the flash */
static void (*during_malloc)(void), (*during_program)(void);

/* ---- fake NOR flash with one fault ---- */
enum { F_NONE, F_ERROR, F_CUT, F_SILENT };
static const char *mode_name[] = { "none", "error", "power cut", "silent" };
#define VARIANTS 4	/* how far the faulty operation got */
static unsigned char flashmem[0x200000];
static int ops, fault_at, fault_mode, fault_variant, fault_in_main, fault_erase, main_erases, bak_erases;
static jmp_buf power_off;

static int fault_now(unsigned int addr, int is_erase)
{
	if (++ops != fault_at)
		return 0;
	fault_in_main = addr < TF_CFGBAK_FIRST;
	fault_erase = is_erase;
	return 1;
}
static int fault_end(void)
{
	if (fault_mode == F_CUT)
		longjmp(power_off, 1);
	return fault_mode == F_SILENT ? 0 : -1;
}
int cyg_flash_erase(cyg_flashaddr_t addr, unsigned int len, cyg_flashaddr_t *error)
{
	(void)error;
	assert((addr == TF_CFG_SECTOR_FIRST || addr == TF_CFGBAK_FIRST) && len == 0x10000);
	if (addr == TF_CFGBAK_FIRST) bak_erases++; else main_erases++;
	if (fault_now(addr, 1)) {
		/* nothing, the first half, the second half, all but the last byte; for the
		 * configuration sector the halves are those of the window, which holds the data */
		unsigned int a = addr == TF_CFGBAK_FIRST ? addr : TF_CFG_FIRST;
		unsigned int n = addr == TF_CFGBAK_FIRST ? len : TF_CFG_END - TF_CFG_FIRST;
		if (fault_variant == 1) memset(flashmem + a, 0xff, n / 2);
		if (fault_variant == 2) memset(flashmem + a + n / 2, 0xff, n - n / 2);
		if (fault_variant == 3) memset(flashmem + a, 0xff, n - 1);
		return fault_end();
	}
	memset(flashmem + addr, 0xff, len);
	return 0;
}
int cyg_flash_program(cyg_flashaddr_t addr, const void *source, unsigned int len, cyg_flashaddr_t *error)
{
	const unsigned char *p = source;
	unsigned int i, n = len;
	int faulty;

	(void)error;
	assert(len && ((addr >= TF_CFG_FIRST && addr + len <= TF_CFG_END) ||
		       (addr >= TF_CFGBAK_FIRST && addr + len <= TF_CFGBAK_END)));
	faulty = fault_now(addr, 0);
	if (during_program)
		during_program();
	if (faulty)
		n = fault_variant == 0 ? 0 : fault_variant == 1 ? 1 : fault_variant == 2 ? len / 2 : len - 1;
	for (i = 0; i < n; i++)
		flashmem[addr + i] &= p[i];
	return faulty ? fault_end() : 0;
}
int cyg_flash_read(cyg_flashaddr_t addr, void *dest, unsigned int len, cyg_flashaddr_t *error)
{
	(void)error;
	assert(addr + len <= sizeof(flashmem));
	memcpy(dest, flashmem + addr, len);
	return 0;
}

/* The blocks of the save (snapshot, sector buffer) are tracked: a power cut leaves them allocated. */
static void *live[4];
static int snapshots;
static void *test_malloc(size_t n)
{
	int i;
	snapshots++;
	if (during_malloc)
		during_malloc();
	for (i = 0; i < 4; i++)
		if (!live[i])
			return live[i] = malloc(n);
	assert(!"too many blocks");
	return NULL;
}
static void test_free(void *p)
{
	int i;
	for (i = 0; i < 4; i++)
		if (live[i] == p)
			live[i] = NULL;
	free(p);
}
static void drop_blocks(void)
{
	int i;
	for (i = 0; i < 4; i++)
		if (live[i])
			test_free(live[i]);
}
/* The load buffer sits above 0x80000000 like the device RAM: CFG_load relies on the address
 * arithmetic to reject a record without its checksum object. */
static int boot_low;	/* load buffer below 0x80000000: CFG_load must not depend on the address */
static void *boot_malloc(size_t n)
{
	static void *ram[2];
	void *at = (void *)(boot_low ? 0x10000000 : 0x80400000);
	if (!ram[boot_low]) {
		ram[boot_low] = mmap(at, 0x10000, PROT_READ | PROT_WRITE,
				     MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0);
		assert(ram[boot_low] == at);
	}
	assert(n <= 0x10000);
	return ram[boot_low];
}

/* ---- configuration state of cfg_prof.c ---- */
static cfgobj_list cfg_list, cfg_list_boot;
static unsigned int cfg_data[0x6800 / 4];	/* CFG_OBJ_SIZE of cfg_id.h */
#define CFG_OBJ_SIZE sizeof(cfg_data)
#define CFG_ERANGE (-3)
static struct cfg_flash_t cfg_flash;
static const unsigned int flsh_cfg_off = TF_CFG_FIRST;
static const unsigned int flsh_cfg_sz = TF_CFG_END - TF_CFG_FIRST;
static int cfg_from_backup, cfg_erase_nobak, cfg_update_cnt, cfg_state_cnt;
static char *_cfgfmw_idstr;

int CFG_save(int id);
static int cid_ok(int id) { return id != 0; }
static int cfg_load_static(void) { return 0; }
static int CFG_get(int cid, void *val);

#define malloc test_malloc
#define free test_free
/* FLASH_DRIVER */
/* LIST_AND_SAVE */
#undef malloc
#undef free
#define malloc boot_malloc
#define free(p) (void)(p)
/* LOAD */
#undef malloc
#undef free

/* what CFG_start does with the result of CFG_load */
static void start_repair(int err)
{
/* REPAIR */
}

static int CFG_get(int cid, void *val)
{
	cfgobj *p = cfg_find((char *)cfg_list.head, cfg_list.len, cid);
	if (!p)
		return -1;
	memcpy(val, p + 1, p->len);
	return 0;
}

/* ---- the settings: KEYS strings, all different in every generation ---- */
#define KEYS 6
#define VAL 200
#define KEY(i) ((int)CFG_ID_(2, 9, 3, (i) + 1))

static void value_of(char *v, int gen, int key)
{
	int i, n;
	memset(v, 0, VAL);
	n = sprintf(v, "gen %d key %d ", gen, key);
	for (i = n; i < VAL - 1; i++)
		v[i] = 'A' + (gen * 7 + key * 3 + i) % 26;
}
static void set_values(int gen)
{
	unsigned int *w = cfg_data;
	int i;
	*w++ = CFG_ID_HEADER; *w++ = 4; *w++ = CFG_HEADER_MAGIC;
	for (i = 0; i < KEYS; i++) {
		*w++ = KEY(i); *w++ = VAL;
		value_of((char *)w, gen, i);
		w += VAL / 4;
	}
	*w++ = CFG_ID_CHKSUM; *w++ = 4; *w++ = 0;
	*w = CFG_ID_END;
	cfg_list.head = (cfgobj *)cfg_data;
	cfg_list.len = (char *)w - (char *)cfg_data;
	cfg_list.num = KEYS + 2;
	cfg_update_cnt = 1;
}

/* ---- device ---- */
struct state {
	unsigned char flash[0x200000];
	unsigned int data[0x6800 / 4];
	cfgobj_list list;
	struct cfg_flash_t pos;
	int from_backup, erase_nobak, update_cnt, state_cnt, keep_off, keep_len;
};
static void keep(struct state *s)
{
	memcpy(s->flash, flashmem, sizeof(flashmem));
	memcpy(s->data, cfg_data, sizeof(cfg_data));
	s->list = cfg_list; s->pos = cfg_flash;
	s->from_backup = cfg_from_backup; s->erase_nobak = cfg_erase_nobak;
	s->update_cnt = cfg_update_cnt; s->state_cnt = cfg_state_cnt;
	s->keep_off = cfg_keep_off; s->keep_len = cfg_keep_len;
}
static void put_back(const struct state *s)
{
	memcpy(flashmem, s->flash, sizeof(flashmem));
	memcpy(cfg_data, s->data, sizeof(cfg_data));
	cfg_list = s->list; cfg_flash = s->pos;
	cfg_from_backup = s->from_backup; cfg_erase_nobak = s->erase_nobak;
	cfg_update_cnt = s->update_cnt; cfg_state_cnt = s->state_cnt;
	cfg_keep_off = s->keep_off; cfg_keep_len = s->keep_len;
}

/* Power on: RAM is lost, CFG_load chooses the copy and CFG_start repairs the window when the
 * settings come from the backup. A fault can be set on an operation of that repair (boot_at, 0:
 * none). Returns the generation whose values are all there, -1 if the load fails (factory
 * defaults), -2 if the values are mixed or damaged, -3 if the power went off during the repair. */
static int boot_at, boot_mode, boot_variant, boot_from_backup;
static int boot(void)
{
	char want[VAL];
	int i, gen, err;
	cfgobj *p;

	fault_at = 0;
	drop_blocks();
	cfg_save_owner = 0; cfg_save_mx = 0;
	flsh_config_window(0);
	memset(cfg_data, 0, sizeof(cfg_data));
	memset(&cfg_flash, 0, sizeof(cfg_flash));
	cfg_from_backup = cfg_erase_nobak = 0;
	cfg_keep_off = cfg_keep_len = 0;
	err = CFG_load(0);
	boot_from_backup = !err && cfg_from_backup == 1;
	ops = 0; fault_at = boot_at; fault_mode = boot_mode; fault_variant = boot_variant;
	boot_at = 0;
	if (setjmp(power_off)) {
		fault_at = 0;
		return -3;
	}
	start_repair(err);
	fault_at = 0;
	if (err)
		return -1;
	p = cfg_find((char *)cfg_list.head, cfg_list.len, KEY(0));
	if (!p || p->len != VAL || sscanf((char *)(p + 1), "gen %d", &gen) != 1)
		return -2;
	for (i = 0; i < KEYS; i++) {
		p = cfg_find((char *)cfg_list.head, cfg_list.len, KEY(i));
		value_of(want, gen, i);
		if (!p || p->len != VAL || memcmp(p + 1, want, VAL))
			return -2;
	}
	return gen;
}
/* what a boot would find now, without touching the running device */
static int flash_holds(void)
{
	static struct state s;
	int gen;
	assert(!live[0] && !live[1]);	/* the finished save freed everything */
	keep(&s);
	gen = boot();
	put_back(&s);
	return gen;
}

/* one explicit save of generation gen with a fault at operation at (0: none) */
static int save(int gen, int at, int mode, int variant, int *cut)
{
	int rc = -1;
	set_values(gen);
	ops = 0; fault_at = at; fault_mode = mode; fault_variant = variant;
	fault_in_main = fault_erase = main_erases = bak_erases = 0;
	*cut = 0;
	if (setjmp(power_off))
		*cut = 1;
	else
		rc = CFG_save_user();
	fault_at = 0;
	return rc;
}

/* ---- scenarios ---- */
static int generation;
static void plain_save(void)
{
	int cut;
	assert(save(++generation, 0, F_NONE, 0, &cut) == 0);
}
static void factory(void)
{
	memset(flashmem, 0xff, sizeof(flashmem));
	assert(boot() == -1);
	generation = 0;
}
static int next_erases_window(void) { return cfg_flash.offset + cfg_flash.len + cfg_list.len + 12 > (int)flsh_cfg_sz; }
static void wipe_backup(void) { memset(flashmem + TF_CFGBAK_FIRST, 0xff, 0x10000); }

static void sc_append(void) { factory(); plain_save(); plain_save(); }
static void sc_runout(void)
{
	sc_append();
	while (!next_erases_window())
		plain_save();
}
static void sc_backup_full(void)
{
	static struct state s;
	sc_append();
	for (;;) {
		int erased;
		keep(&s);
		plain_save();
		erased = bak_erases;
		put_back(&s);
		generation--;
		if (erased)
			break;
		plain_save();
	}
}
/* settings written by a firmware without backup copies */
static void sc_nobak_append(void) { sc_append(); wipe_backup(); }
static void sc_nobak_runout(void) { sc_runout(); wipe_backup(); }
/* a value of the current record in the window goes bad: its checksum no longer matches */
static void damage_record(void)
{
	flashmem[TF_CFG_FIRST + cfg_flash.offset + 40] = 0;
	assert(boot() == generation && boot_from_backup);
}
/* the only record of the window is damaged: the settings come from the backup */
static void sc_from_backup(void)
{
	factory();
	plain_save();
	damage_record();
}
static const struct { const char *name; void (*build)(void); } scenarios[] = {
	{ "append", sc_append }, { "window run-out", sc_runout }, { "backup sector full", sc_backup_full },
	{ "no backup, append", sc_nobak_append }, { "no backup, run-out", sc_nobak_runout },
	{ "loaded from backup", sc_from_backup },
};

static const char *scenario;
static int failures, checks;
static void broken(const char *what, int n, int mode, int variant, int m, int found)
{
	if (failures++ < 12)
		printf("FAIL [%s] op %d %s variant %d, second cut at op %d: %s (boot found %d)\n",
		       scenario, n, mode_name[mode], variant, m, what, found);
}
/* a generation that survives: the old one or the one being written */
static int survives(int found, int old, int new) { return found == old || found == new; }

/* The next save on the same device, without fault, must get through: at most one refusal
 * (area left half programmed by the fault, erased by the following save). */
static void recovers(int n, int mode, int variant)
{
	int cut, gen = 1000, rc, found;
	rc = save(gen, 0, F_NONE, 0, &cut);
	if (rc)
		rc = save(gen, 0, F_NONE, 0, &cut);
	found = flash_holds();
	if (rc || found != gen)
		broken("later saves do not get through", n, mode, variant, 0, found);
}

/* second fault: power off during the save that follows the failed one */
static void second_cut(const struct state *after, int old, int new, int n, int mode, int variant)
{
	int m, retry_ops, got, cut;

	put_back(after);
	save(1000, 0, F_NONE, 0, &cut);
	retry_ops = ops;
	for (m = 1; m <= retry_ops; m++) {
		put_back(after);
		save(1000, m, F_CUT, 2, &cut);
		checks++;
		got = boot();
		if (got == old || got == new || got == 1000)
			continue;
		broken("no whole copy after two faults", n, mode, variant, m, got);
	}
}

/* ---- states in which the next boot repairs the window ---- */
static void dmg_first(void)
{
	factory();
	plain_save();
	flashmem[TF_CFG_FIRST + cfg_flash.offset + 40] = 0;
}
static void dmg_second(void)
{
	sc_append();
	flashmem[TF_CFG_FIRST + cfg_flash.offset + 40] = 0;
}
/* power went off between the erase of the window and the new record */
static void dmg_blank(void)
{
	sc_append();
	memset(flashmem + TF_CFG_FIRST, 0xff, TF_CFG_END - TF_CFG_FIRST);
}
static const struct { const char *name; void (*build)(void); } repairs[] = {
	{ "repair, first record", dmg_first }, { "repair, second record", dmg_second },
	{ "repair, blank window", dmg_blank },
};

/* only a whole record (header, checksum object, matching checksum) is taken for the backup copy */
static void check_record(void)
{
	int off, len;

	sc_append();
	off = cfg_flash.offset;
	len = cfg_flash.len;
	flsh_config_window(0);
	assert(cfg_record_ok(off, len));
	assert(!cfg_record_ok(off, len - 4) && !cfg_record_ok(off + 4, len - 4));
	assert(!cfg_record_ok(-4, len) && !cfg_record_ok(off, 0) && !cfg_record_ok(off, (int)flsh_cfg_sz));
	assert(!cfg_record_ok((int)flsh_cfg_sz - 8, len));
	flashmem[TF_CFG_FIRST + off + 40] ^= 1;
	assert(!cfg_record_ok(off, len));
	memset(flashmem + TF_CFG_FIRST, 0xff, TF_CFG_END - TF_CFG_FIRST);
	assert(!cfg_record_ok(off, len));
}

/* power went off before the checksum object of the new record was written */
static void check_no_chksum(void)
{
	int low;

	for (low = 0; low <= 1; low++) {
		factory();
		plain_save();
		memset(flashmem + TF_CFG_FIRST + cfg_flash.offset + cfg_flash.len - 12, 0xff, 12);
		boot_low = low;
		assert(boot() == generation && boot_from_backup);	/* the backup copy */
		factory();
		plain_save();
		memset(flashmem + TF_CFG_FIRST + cfg_flash.offset + cfg_flash.len - 12, 0xff, 12);
		wipe_backup();
		assert(boot() == -1);					/* never a part of a record */
		assert(cfg_flash.len == (int)flsh_cfg_sz);		/* the next save erases */
		boot_low = 0;
	}
}

/* the next area is not erased (BS107): the first save gets through, by erasing */
static void check_not_blank(void)
{
	unsigned char head[4];
	int off, cut;

	/* power went off between the append of a record and the retirement of the old one:
	 * the boot takes the old record, the new one still follows it */
	sc_append();
	off = cfg_flash.offset;
	memcpy(head, flashmem + TF_CFG_FIRST + off, 4);
	plain_save();
	memcpy(flashmem + TF_CFG_FIRST + off, head, 4);
	assert(boot() == generation - 1);
	assert(save(++generation, 0, F_NONE, 0, &cut) == 0 && "first save after the cut");
	assert(main_erases && flash_holds() == generation);

	/* a single programmed byte at the end of the target area */
	sc_append();
	flashmem[TF_CFG_FIRST + cfg_flash.offset + 2 * cfg_flash.len - 1] = 0;
	assert(save(++generation, 0, F_NONE, 0, &cut) == 0);
	assert(main_erases && flash_holds() == generation);

	/* an erased area is still appended to */
	sc_append();
	assert(save(++generation, 0, F_NONE, 0, &cut) == 0);
	assert(!main_erases && flash_holds() == generation);
}

/* a fault at every operation of the repair itself */
static void sweep_repair(void)
{
	static struct state start, after;
	unsigned int s;

	for (s = 0; s < sizeof(repairs) / sizeof(repairs[0]); s++) {
		int total, n, mode, variant, got, found, gen;

		scenario = repairs[s].name;
		repairs[s].build();
		keep(&start);
		gen = generation;
		assert(boot() == gen && boot_from_backup);
		total = ops;
		assert(total && flash_holds() == gen && !boot_from_backup);
		for (n = 1; n <= total; n++)
		for (mode = F_ERROR; mode <= F_SILENT; mode++)
		for (variant = 0; variant < VARIANTS; variant++) {
			put_back(&start);
			boot_at = n; boot_mode = mode; boot_variant = variant;
			got = boot();
			checks++;
			assert((got == -3) == (mode == F_CUT));
			if (got == -3) {
				found = boot();
				if (found != gen)
					broken("no whole copy", n, mode, variant, 0, found);
				else
					recovers(n, mode, variant);
				continue;
			}
			if (got != gen)
				broken("wrong settings after a failed repair", n, mode, variant, 0, got);
			found = flash_holds();
			if (found != gen)
				broken("no whole copy", n, mode, variant, 0, found);
			keep(&after);
			recovers(n, mode, variant);
			second_cut(&after, gen, gen, n, mode, variant);
		}
		printf("cfg_save: %-22s %3d flash operations\n", scenario, total);
	}
}

/* BN128: a list too large for the window loses the saved leases in flash, never in RAM, and
 * only them; too large without them: refused, the flash untouched. */
#define BIG_VAL 252
#define BIG_KEY(i) ((int)CFG_ID_(2, 9, 3, (i) + 1))
#define LEASE(i) (CFG_LAN_DHCPD_DLEASE + (i))
static unsigned int *put_string(unsigned int *w, int key, int len, int fill)
{
	*w++ = key; *w++ = len;
	memset(w, 0, len);
	memset(w, fill, len - 1);
	return w + len / 4;
}
/* settings objects, then leases, then one more setting after them */
static void set_large(int settings, int leases)
{
	unsigned int *w = cfg_data;
	int i;

	memset(cfg_data, 0, sizeof(cfg_data));
	*w++ = CFG_ID_HEADER; *w++ = 4; *w++ = CFG_HEADER_MAGIC;
	for (i = 1; i <= leases; i++)
		w = put_string(w, LEASE(i), 80, 'L');
	for (i = 0; i < settings; i++)
		w = put_string(w, BIG_KEY(i), BIG_VAL, 'a' + i % 26);
	*w++ = CFG_ID_CHKSUM; *w++ = 4; *w++ = 0;
	*w = CFG_ID_END;
	cfg_list.head = (cfgobj *)cfg_data;
	cfg_list.len = (char *)w - (char *)cfg_data;
	cfg_list.num = settings + leases + 2;
	cfg_update_cnt = 1;
}
static int count(int settings, int leases)
{
	int i, n = 0;

	for (i = 0; i < settings; i++) {
		cfgobj *p = cfg_find((char *)cfg_list.head, cfg_list.len, BIG_KEY(i));
		assert(p && p->len == BIG_VAL && ((char *)(p + 1))[BIG_VAL - 2] == 'a' + i % 26);
	}
	for (i = 1; i <= leases; i++)
		if (cfg_find((char *)cfg_list.head, cfg_list.len, LEASE(i)))
			n++;
	return n;
}
static void check_full_with_leases(void)
{
	static unsigned char before[sizeof(flashmem)];
	int settings = 70, leases = 64, len;	/* 18.2 KB of settings, 5.6 KB of leases, window 20 KB */

	/* fits with the leases: they are saved */
	factory();
	set_large(10, leases);
	assert(CFG_save_user() == 0);
	assert(boot() != -1 && count(10, leases) == leases);

	factory();
	set_large(settings, leases);
	len = cfg_list.len;
	assert(len > (int)flsh_cfg_sz);
	assert(CFG_save_user() == 0 && !cfg_update_cnt);
	/* RAM keeps them */
	assert(cfg_list.len == len && count(settings, leases) == leases);
	boot();
	assert(cfg_from_backup == 0 && count(settings, leases) == 0);
	assert(cfg_find((char *)cfg_list.head, cfg_list.len, CFG_ID_CHKSUM));

	/* too large without leases: an error, nothing written */
	factory();
	set_large(10, 0);
	assert(CFG_save_user() == 0);
	memcpy(before, flashmem, sizeof(flashmem));
	ops = 0;
	set_large(80, leases);
	assert(CFG_save_user() != 0 && ops == 0 && cfg_update_cnt);
	assert(!memcmp(before, flashmem, sizeof(flashmem)));
	set_large(80, 0);
	assert(CFG_save_user() != 0 && ops == 0);
	assert(boot() != -1 && count(10, 0) == 0);
}

/* drop the first key: the part of the list to save gets shorter */
static void list_shrinks(void)
{
	char *first = (char *)cfg_data + 3 * 4;
	int size = 2 * 4 + VAL;

	memmove(first, first + size, cfg_list.len - 3 * 4 - size + 4);
	cfg_list.len -= size;
	cfg_list.num--;
}
static void list_shrinks_once(void) { during_malloc = NULL; list_shrinks(); }
static void change_once(void) { during_program = NULL; cfg_update_cnt++; cfg_state_cnt++; }
static void reload_once(void) { during_program = NULL; cfg_update_cnt = cfg_state_cnt = 0; }

static void check_concurrent(void)
{
	int len;

	/* changes made while the record is written stay pending */
	factory();
	set_values(1);
	cfg_state_cnt = 2;
	during_program = change_once;
	assert(CFG_save_user() == 0);
	assert(cfg_update_cnt == 1 && cfg_state_cnt == 1);
	assert(CFG_save_user() == 0 && !cfg_update_cnt && !cfg_state_cnt);

	/* counters zeroed by a reload meanwhile do not go negative */
	set_values(2);
	during_program = reload_once;
	assert(CFG_save_user() == 0 && !cfg_update_cnt && !cfg_state_cnt);

	/* the list changes while allocating: the copy is taken again */
	factory();
	set_values(1);
	len = cfg_list.len;
	during_malloc = list_shrinks_once;
	assert(CFG_save_user() == 0 && !cfg_update_cnt);
	boot();
	assert(cfg_list.len == len - (2 * 4 + VAL));

	/* it keeps changing: three attempts, nothing written, still pending */
	factory();
	set_values(1);
	during_malloc = list_shrinks;
	snapshots = 0;
	ops = 0;
	assert(CFG_save_user() != 0 && snapshots == 3 && ops == 0 && cfg_update_cnt);
	during_malloc = NULL;
}

int main(void)
{
	static struct state start, after;
	unsigned int s;

	FlshParm.flags = F_FLAG_SETUP;
	FlshParm.block_num = 32;
	for (s = 0; s < 32; s++)
		FlshParm.block[s] = 64;

	check_record();
	check_full_with_leases();
	check_concurrent();
	check_no_chksum();
	check_not_blank();

	/* loaded from the backup with a record that is not the first damaged: the repair at boot
	 * leaves a window in which the first save works */
	{
		int cut;
		sc_append();
		damage_record();
		assert(save(generation + 1, 0, F_NONE, 0, &cut) == 0 && flash_holds() == generation + 1);
	}

	for (s = 0; s < sizeof(scenarios) / sizeof(scenarios[0]); s++) {
		int total, old, new, n, mode, variant, cut, rc, found;

		scenario = scenarios[s].name;
		scenarios[s].build();
		keep(&start);
		old = generation;
		new = old + 1;
		assert(flash_holds() == old);
		assert(save(new, 0, F_NONE, 0, &cut) == 0);
		total = ops;
		assert(total && flash_holds() == new);
		for (n = 1; n <= total; n++)
		for (mode = F_ERROR; mode <= F_SILENT; mode++)
		for (variant = 0; variant < VARIANTS; variant++) {
			put_back(&start);
			rc = save(new, n, mode, variant, &cut);
			checks++;
			assert(cut == (mode == F_CUT));
			if (cut) {
				found = boot();
				if (!survives(found, old, new)) {
					broken("no whole copy", n, mode, variant, 0, found);
					continue;
				}
				recovers(n, mode, variant);
				continue;
			}
			found = flash_holds();
			if (!survives(found, old, new))
				broken("no whole copy", n, mode, variant, 0, found);
			if (!rc && found != new)
				broken("success reported, new settings not in flash", n, mode, variant, 0, found);
			if (mode == F_ERROR && fault_in_main && !rc)
				broken("error in the configuration window not reported", n, mode, variant, 0, found);
			keep(&after);
			recovers(n, mode, variant);
			second_cut(&after, old, new, n, mode, variant);
		}
		printf("cfg_save: %-18s %3d flash operations\n", scenario, total);
	}
	sweep_repair();
	if (failures) {
		printf("cfg_save: %d failure(s)\n", failures);
		return 1;
	}
	printf("PASS: settings save and boot repair survive an error, silent corruption or power cut at every flash operation (%d cases)\n", checks);
	return 0;
}
