/*
 * Host test of the setting names (cfg_prof.c: CFG_id2str and CFG_str2id, the table of
 * cfg_data.c): every setting a backup can hold, indexed keys included, goes id -> name -> id,
 * and the static routes come back from a backup.
 * tools/test_wifi_ui.py fills in the parts marked below with the firmware code.
 */
#include <arpa/inet.h>
#include <assert.h>
#include <ctype.h>
#include <netinet/ether.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define diag_printf(...) ((void)0)
#define cfg_log(...) ((void)0)

#include "cfg_id.h"
#include "static_rt.h"

typedef unsigned int cfgid;
#define CFG_PROFILE_HEADER "#PROFILE"
#define CFG_PROFILE_VER    "#VER_2_1"
#define CFG_LOCK()   ((void)0)
#define CFG_UNLOCK() ((void)0)

/* TABLE */

/* CONSTANTS */

/* TYPES */

static char list_data[CFG_OBJ_SIZE] __attribute__((aligned(4)));
static cfgobj_list cfg_list;
static void cfg_verify_mark(void) {}
static int CFG_set2(int id, void *val) { (void)id; (void)val; return 0; }
static void set_event(int id) { (void)id; }
static void cfg_count_update(unsigned int id) { (void)id; }

/* CODE */

int CFG_set(int id, void *val) { return cfg_set(id, val, 1); }

static void reset(void)
{
	memset(list_data, 0, sizeof list_data);
	cfg_list.head = (cfgobj *)list_data;
	cfg_list.len = cfg_list.num = 0;
}

static void names(void)
{
	char name[64];
	int i, n, savable = 0;

	for (i = 0; i < CFG_ID_STR_NUM; i++) {
		int base = cfgid_str_table[i].id;
		if (base <= CFG_ID_HEADER || base >= CFG_ID_CHKSUM)
			continue;
		for (n = 0; n <= (CFG_ID_IDX(base) ? 0 : 255); n++) {
			strcpy(name, CFG_id2str(base + n));
			if (CFG_str2id(name) != base + n) {
				fprintf(stderr, "%s: id %x comes back as %x\n", name, base + n, CFG_str2id(name));
				exit(1);
			}
			savable++;
		}
	}
	assert(savable > 1000);
	assert(!strcmp(CFG_id2str(CFG_RT_ENTRY + 1), "RT_ENTRY.1"));
	/* the NAME1 lines of profile.txt must not become settings (a default admin password) */
	assert(!CFG_str2id("SYS_ADMPASS1") && !CFG_str2id("SYS_USERS1"));
	assert(!CFG_str2id("RT_ENTRY.0") && !CFG_str2id("RT_ENTRY.256") && !CFG_str2id("RT_ENTRY.1x"));
	assert(!CFG_str2id("RT_ENTRY.") && !CFG_str2id("NOPE.1") && !CFG_str2id("RT_ENTRY.-1"));
}

static void route_of(int i, char *out, int size)
{
	snprintf(out, size, "10.%d.0.0;255.255.0.0;192.168.1.2;;;%d", i + 1, i & 1);
}

static void check_routes(int count)
{
	char want[100];
	int i;

	for (i = 0; i < RT_ROUTES_MAX; i++) {
		cfgobj *p = cfg_find((char *)cfg_list.head, cfg_list.len, CFG_RT_ENTRY + i + 1);
		if (i >= count) {
			assert(!p);
			continue;
		}
		route_of(i, want, sizeof want);
		assert(p && !strcmp((char *)(p + 1), want));
	}
	assert(cfg_list.num == count);
}

static void routes(int count)
{
	static char file[8192];
	char value[100];
	int i, n;

	reset();
	for (i = 0; i < count; i++) {
		route_of(i, value, sizeof value);
		assert(CFG_set(CFG_RT_ENTRY + i + 1, value) >= 0);
	}
	if (!count) {
		/* a list with no setting at all is not written; an empty one is enough here */
		assert(CFG_set(CFG_SYS_ADMPASS, "") >= 0);
	}
	n = CFG_write_prof(file, sizeof file);
	assert(n > 0 && !strstr(file, "UNKNOWN"));
	reset();
	assert(CFG_read_prof(file, n) == 0);
	if (!count)
		assert(CFG_del(CFG_SYS_ADMPASS) == 0);
	check_routes(count);
}

/* a backup of 3.6.26 or older */
static void old_backup(void)
{
	char file[2048], value[100];
	int i, n;

	n = sprintf(file, "#PROFILE\n#VER_2_1\nUNKNOWN=somename;192.168.1.9;00:11:22:33:44:55;0;0\n");
	for (i = 0; i < 3; i++) {
		route_of(i, value, sizeof value);
		n += sprintf(file + n, "UNKNOWN=%s\n", value);
	}
	n += sprintf(file + n, "UNKNOWN=not a route\n\n");
	reset();
	assert(CFG_read_prof(file, n) == 0);
	check_routes(3);
}

/* BU139: the revision follows the user settings, not what the firmware changes by itself */
static void revision(void)
{
	static const int own[] = { CFG_SYS_RND_SEED, CFG_SYS_GROUP_GEN, CFG_SYS_GROUP_MANAGED, CFG_DNS_DEF,
		CFG_SYS_GROUP_KEY, CFG_SYS_GROUP_SALT, CFG_SYS_WG_KEY,
		CFG_LAN_DHCPD_DLEASE + 1, CFG_STS_FMW_INFO };
	unsigned int first, other;
	int i, addr = 1;

	reset();
	assert(CFG_set(CFG_SYS_NTPSRV, "one") >= 0);
	first = CFG_revision();
	assert(first && CFG_revision() == first);
	for (i = 0; i < (int)(sizeof own / sizeof *own); i++) {
		assert(CFG_set(own[i], CFG_ID_TYPE(own[i]) == CFG_TYPE_STR ? (void *)"xxx" : (void *)&addr) >= 0);
		assert(CFG_revision() == first);
	}
	assert(CFG_set(CFG_SYS_NTPSRV, "two") >= 0);
	other = CFG_revision();
	assert(other != first);
	assert(CFG_set(CFG_RT_ENTRY + 1, "rrr") >= 0 && CFG_revision() != other);
	assert(CFG_del(CFG_RT_ENTRY + 1) == 0 && CFG_revision() == other);
	/* the same settings, the same revision (also after a restart) */
	assert(CFG_set(CFG_SYS_NTPSRV, "one") >= 0 && CFG_revision() == first);
}

int main(void)
{
	revision();
	names();
	routes(0);
	routes(1);
	routes(RT_ROUTES_MAX);
	old_backup();
	printf("cfg_names_test: OK\n");
	return 0;
}
