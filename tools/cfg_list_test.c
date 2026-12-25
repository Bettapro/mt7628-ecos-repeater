/*
 * Host test of the settings list in RAM (cfg_prof.c: cfg_set and cfg_parse): the list never
 * passes the end of its array, and a refusal leaves it as it was.
 * tools/test_wifi_ui.py fills in the parts marked below with the firmware code.
 */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* CONSTANTS */

/* TYPES */

#define CFG_LAN_IP 0x10300 /* any IP key: only selects the mark of cfg_verify_mark */

static int locked, set2_calls, events, counted;

#define CFG_LOCK()   (locked++)
#define CFG_UNLOCK() (locked--)
#define cfg_log(...) ((void)0)

static int diag_printf(const char *format, ...) { (void)format; return 0; }
static void cfg_verify_mark(void) {}
static int cid_ok(int id) { return id != 0; }
static int CFG_set2(int id, void *val) { (void)id; (void)val; set2_calls++; return 0; }
static void set_event(int id) { (void)id; events++; }
static void cfg_count_update(unsigned int id) { (void)id; counted++; }

#define GUARD 4096
/* the array of cfg_data.c, followed by bytes that must stay as they are */
static struct {
	char data[CFG_OBJ_SIZE];
	unsigned char guard[GUARD];
} ram __attribute__((aligned(4)));
static cfgobj_list cfg_list;

/* the list is shifted only under the lock */
static void *locked_memmove(void *to, const void *from, size_t n)
{
	assert(locked);
	return memmove(to, from, n);
}
#define memmove locked_memmove

/* LIST */

#undef memmove

#define WINDOW     0x5000 /* CFG_FLSH_CONF_SZ */
#define BOOT_BLOCK 0x1000 /* CFG_FLSH_BOOT_SZ */

#define SYS_STR(i) CFG_ID_(1, (i) >> 8, CFG_TYPE_STR, (i) & 0xff)
#define SYS_INT(i) CFG_ID_(1, 0, CFG_TYPE_INT, i)
#define HW_STR(i)  CFG_ID_((unsigned)CFG_ID_HW, (i) >> 8, CFG_TYPE_STR, (i) & 0xff)

static void check_guard(void)
{
	int i;

	for (i = 0; i < GUARD; i++)
		assert(ram.guard[i] == 0xA5);
	assert(cfg_list.len >= 0 && cfg_list.len + (int)sizeof(cfgobj) <= CFG_OBJ_SIZE);
	assert(!locked);
}

static void reset(void)
{
	memset(&ram, 0, sizeof(ram));
	memset(ram.guard, 0xA5, GUARD);
	cfg_list.head = (cfgobj *)ram.data;
	cfg_list.len = cfg_list.num = 0;
}

/* a string value that takes `size` bytes in the list (a multiple of 4, up to CFG_MAX_OBJ_SZ) */
static char *text(int size, char c)
{
	static char v[CFG_MAX_OBJ_SZ + 8];

	memset(v, 0, sizeof(v));
	memset(v, c, size - 1);
	return v;
}

static int set(int id, void *val)
{
	int rc = cfg_set(id, val, 1);

	check_guard();
	return rc;
}

/* appends string keys until the list is `len` bytes long; returns the number of the next key */
static int fill(int key, int len)
{
	while (cfg_list.len < len) {
		int size = len - cfg_list.len - (int)sizeof(cfgobj);

		if (size > CFG_MAX_OBJ_SZ)
			size = CFG_MAX_OBJ_SZ - 16; /* leaves room for the last one */
		assert(set(SYS_STR(key), text(size, 'a')) == CFG_INSERT);
		key++;
	}
	assert(cfg_list.len == len);
	return key;
}

/* a refused write: an error, and the list, its counters and the listeners are not touched */
static void refused(int id, void *val)
{
	static char before[CFG_OBJ_SIZE];
	int len = cfg_list.len, num = cfg_list.num;
	int s = set2_calls, e = events, c = counted;

	memcpy(before, ram.data, CFG_OBJ_SIZE);
	assert(set(id, val) == CFG_ERANGE);
	assert(cfg_list.len == len && cfg_list.num == num);
	assert(!memcmp(before, ram.data, CFG_OBJ_SIZE));
	assert(set2_calls == s && events == e && counted == c);
}

/* the most flash accepts, plus everything that lives only in RAM */
static void test_all_lists_full(void)
{
	static unsigned int boot[BOOT_BLOCK / 4];
	char *p = (char *)boot;
	int i, val = 0, used = 0;

	reset();
	assert(set(CFG_ID_CHKSUM, &val) == CFG_INSERT);
	/* CFG_save accepts WINDOW - 12 bytes before the checksum object */
	fill(0, cfg_list.len + WINDOW - 12);

	/* a factory block as large as its flash sector */
	for (i = 0; used + (int)sizeof(cfgobj) + 64 <= BOOT_BLOCK; i++) {
		cfgobj *o = (cfgobj *)(p + used);

		o->cid = HW_STR(i);
		o->len = 64;
		memcpy(o + 1, text(64, 'h'), 64);
		used += sizeof(*o) + 64;
	}
	assert(cfg_parse(p, used, &cfg_list) == 0);
	check_guard();

	/* firmware version and build info */
	assert(set(HW_STR(200), text(CFG_MAX_OBJ_SZ, 'v')) == CFG_INSERT);
	assert(set(HW_STR(201), text(CFG_MAX_OBJ_SZ, 'i')) == CFG_INSERT);
}

static void test_limit(void)
{
	int i, key, val = 1, last, room;

	/* inserts until the list is full */
	reset();
	assert(set(CFG_ID_CHKSUM, &val) == CFG_INSERT);
	for (i = 0; ; i++) {
		assert(i <= CFG_OBJ_SIZE / CFG_MAX_OBJ_SZ);
		if (cfg_list.len + 2 * (int)sizeof(cfgobj) + CFG_MAX_OBJ_SZ > CFG_OBJ_SIZE)
			break;
		assert(set(SYS_STR(i), text(CFG_MAX_OBJ_SZ, 'x')) == CFG_INSERT);
	}
	refused(SYS_STR(i), text(CFG_MAX_OBJ_SZ, 'x'));
	refused(HW_STR(0), text(CFG_MAX_OBJ_SZ, 'x')); /* no write to the factory block */
	/* a list that refuses something is also too long for flash (nothing truncated is saved),
	 * even without a whole factory block and 0x400 bytes of status items, that are not saved */
	assert(cfg_list.len - BOOT_BLOCK - 0x400 > WINDOW - 12);

	/* the exact limit: one object and the end marker fit, four bytes more do not */
	reset();
	room = 40;
	key = fill(0, CFG_OBJ_SIZE - 2 * (int)sizeof(cfgobj) - room);
	refused(SYS_STR(key), text(room + 4, 'y'));
	assert(set(SYS_STR(key), text(room, 'y')) == CFG_INSERT);
	assert(cfg_list.len == CFG_OBJ_SIZE - (int)sizeof(cfgobj));
	refused(SYS_STR(key + 1), text(4, 'z'));
	refused(SYS_INT(1), &val);
	refused(SYS_STR(key), text(room + 4, 'w'));         /* growth of the last one */
	refused(SYS_STR(0), text(CFG_MAX_OBJ_SZ, 'w'));     /* growth in the middle */
	/* a full list still takes what does not make it longer */
	assert(set(SYS_STR(key), text(room, 'q')) == CFG_CHANGE);
	assert(set(SYS_STR(key), text(room - 8, 'r')) == CFG_CHANGE);
	refused(SYS_STR(key), text(room + 4, 's'));
	/* growth up to the limit */
	last = cfg_list.num;
	assert(set(SYS_STR(key), text(room, 't')) == CFG_CHANGE);
	assert(cfg_list.num == last && cfg_list.len == CFG_OBJ_SIZE - (int)sizeof(cfgobj));
}

static void test_parse_too_large(void)
{
	static unsigned int from[(CFG_OBJ_SIZE + 2048) / 4];
	char *p = (char *)from;
	int used = 0, i, len, num;

	for (i = 0; used + (int)sizeof(cfgobj) + 128 <= (int)sizeof(from); i++) {
		cfgobj *o = (cfgobj *)(p + used);

		o->cid = SYS_STR(i);
		o->len = 128;
		memcpy(o + 1, text(128, 'p'), 128);
		used += sizeof(*o) + 128;
	}

	/* more than the array holds, into an empty list */
	reset();
	assert(cfg_parse(p, used, &cfg_list) == CFG_ERANGE);
	check_guard();
	assert(cfg_list.len == 0 && cfg_list.num == 0);

	/* into a nearly full list */
	fill(0, CFG_OBJ_SIZE - 512);
	len = cfg_list.len;
	num = cfg_list.num;
	assert(cfg_parse(p, 8 * (128 + (int)sizeof(cfgobj)), &cfg_list) == CFG_ERANGE);
	check_guard();
	assert(cfg_list.len == len && cfg_list.num == num);
	/* what fits is taken */
	assert(cfg_parse(p, 128 + (int)sizeof(cfgobj), &cfg_list) == 0);
	check_guard();
	assert(cfg_list.num == num + 1);
}

static void test_del(void)
{
	int e, len;

	reset();
	assert(set(SYS_STR(1), text(16, 'a')) == CFG_INSERT);
	assert(set(SYS_STR(2), text(32, 'b')) == CFG_INSERT);
	assert(set(SYS_STR(3), text(16, 'c')) == CFG_INSERT);
	len = cfg_list.len;
	e = events;
	assert(cfg_del(SYS_STR(2), 0) == CFG_OK);
	check_guard();
	assert(cfg_list.num == 2 && cfg_list.len == len - 32 - (int)sizeof(cfgobj) && events == e + 1);
	assert(!strcmp((char *)(cfg_find((char *)cfg_list.head, cfg_list.len, SYS_STR(3)) + 1), text(16, 'c')));
	/* a missing key releases the lock too */
	assert(cfg_del(SYS_STR(2), 1) == CFG_NFOUND);
	check_guard();
	assert(cfg_del(SYS_STR(1), 1) == CFG_OK);
	check_guard();
	assert(cfg_list.num == 1);
}

/* a value in a block that ends at its terminator, of every length modulo 4: nothing is read
 * past it (AddressSanitizer), the object is padded with zeros */
static void test_string_bounds(void)
{
	int n, i, step;

	for (n = 1; n <= 12; n++) {
		reset();
		assert(set(SYS_STR(1), text(64, 'o')) == CFG_INSERT);
		assert(set(SYS_STR(2), text(8, 'z')) == CFG_INSERT);
		/* insert, replace longer to shorter, same size, shorter to longer */
		for (step = 0; step < 4; step++) {
			int id = step ? SYS_STR(1) : SYS_STR(0);
			int len = step == 1 ? n : step == 3 ? n + 20 : n;
			char *v = malloc(len + 1);
			cfgobj *p;

			memset(v, 'a' + step, len);
			v[len] = 0;
			assert(set(id, v) == (step ? CFG_CHANGE : CFG_INSERT));
			p = cfg_find((char *)cfg_list.head, cfg_list.len, id);
			assert(p && p->len == ((len + 1 + 3) & ~3) && !strcmp((char *)(p + 1), v));
			for (i = len; i < p->len; i++)
				assert(!((char *)(p + 1))[i]);
			free(v);
		}
		assert(!strcmp((char *)(cfg_find((char *)cfg_list.head, cfg_list.len, SYS_STR(2)) + 1), text(8, 'z')));
	}
}

int main(void)
{
	test_del();
	test_string_bounds();
	test_all_lists_full();
	test_limit();
	test_parse_too_large();
	puts("PASS: settings list limits");
	return 0;
}
