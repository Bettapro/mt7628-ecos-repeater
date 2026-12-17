/* Host test of the restart save of cfg/cfg_prof.c (B12): at a restart only the internal state
 * keys (DUID, dynamic leases, DDNS times, cloned MAC) reach the flash; a user change that was
 * not saved explicitly is dropped. The list code (cfg_find, cfg_is_state_key, cfg_count_update,
 * cfg_keep_state_only, CFG_save_before_reboot) is the real one; the flash, the list editing and
 * the locks are modelled here. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef unsigned int cfgid;
#define CFG_ID_(mod,sub,type,i) (((mod&0xff)<<24)|((sub&0xff)<<16)|((type&0xff)<<8)|(i&0xff))
#define CFG_ID_IDX(id) ((id)&0xff)
#define CFG_ID_END 0xffffffff
#define CFG_MAX_OBJ_SZ 1024
#define CFG_DHCPV6_SDUID CFG_ID_(2,23,1,0)
#define CFG_WAN_DHCPV6_CDUID CFG_ID_(2,28,1,0)
#define CFG_LAN_DHCPD_DLEASE CFG_ID_(2,12,2,0)
#define CFG_DDNS_SET CFG_ID_(6,8,2,0)
#define CFG_WLN_CLN_MAC CFG_ID_(4,8,4,0)
#define K_USER_A CFG_ID_(2,9,3,0)
#define K_USER_B CFG_ID_(4,40,2,0)
#define CFG_LOCK() (void)0
#define CFG_UNLOCK() (void)0
#define diag_printf(...) (void)0

typedef struct cfgobj_t { cfgid cid; int len; } cfgobj;
typedef struct { cfgobj *head; int num; int len; } cfgobj_list;
static cfgobj_list cfg_list;
static unsigned char cfg_data[4096];
static unsigned char flash[4096];
static int flash_len, flash_writes, load_calls, fw_incomplete;
static int cfg_update_cnt, cfg_state_cnt;

static int CFG_load(int id);
int cfg_del(int id, int adj);
static int CFG_set_no_event(int id, void *val);
static int CFG_save(int id);
static void cfg_save_lock(void) {}
static void flsh_config_window(int open) { (void)open; }
static int ramboot_fw_incomplete(void) { return fw_incomplete; }

/* IMPLEMENTATION */

static void end_mark(void) { ((cfgobj *)((char *)cfg_list.head + cfg_list.len))->cid = CFG_ID_END; }

/* set/del on the sorted list, counting like cfg_set and cfg_del */
static int CFG_set_no_event(int id, void *val)
{
	cfgobj *p = cfg_find((char *)cfg_list.head, cfg_list.len, id);
	int n = (int)((strlen((char *)val) + 4) & ~3U);
	char tmp[64];
	char *end = (char *)cfg_list.head + cfg_list.len;
	memset(tmp, 0, sizeof tmp); strcpy(tmp, val);
	if (p) {
		if (!strcmp((char *)(p + 1), (char *)val)) return 0;
		assert(p->len == n);	/* the test values have a fixed size per key */
		memcpy(p + 1, tmp, n);
	} else {
		cfgobj *q = (cfgobj *)cfg_list.head;
		while ((char *)q < end && q->cid < (cfgid)id) q = (cfgobj *)((char *)(q + 1) + q->len);
		memmove((char *)(q + 1) + n, q, end - (char *)q);
		q->cid = id; q->len = n; memcpy(q + 1, tmp, n);
		cfg_list.len += sizeof(*q) + n; cfg_list.num++;
		end_mark();
	}
	cfg_count_update(id);
	return 1;
}
int cfg_del(int id, int adj)
{
	cfgobj *p = cfg_find((char *)cfg_list.head, cfg_list.len, id);
	char *end = (char *)cfg_list.head + cfg_list.len;
	int sz;
	(void)adj;
	if (!p) return -1;
	sz = sizeof(*p) + p->len;
	memmove(p, (char *)p + sz, end - ((char *)p + sz));
	cfg_list.len -= sz; cfg_list.num--; end_mark();
	cfg_count_update(id);
	return 0;
}
static int CFG_load(int id)
{
	(void)id; load_calls++;
	memcpy(cfg_data, flash, flash_len);
	cfg_list.head = (cfgobj *)cfg_data; cfg_list.len = flash_len;
	end_mark();
	cfg_update_cnt = cfg_state_cnt = 0;
	return 0;
}
static int CFG_save(int id)
{
	(void)id;
	memcpy(flash, cfg_list.head, cfg_list.len); flash_len = cfg_list.len; flash_writes++;
	end_mark();
	cfg_update_cnt = cfg_state_cnt = 0;
	return 0;
}
static const char *get(int id)
{
	cfgobj *p = cfg_find((char *)cfg_list.head, cfg_list.len, id);
	return p ? (const char *)(p + 1) : NULL;
}
static const char *flash_get(int id)
{
	cfgobj *p = cfg_find((char *)flash, flash_len, id);
	return p ? (const char *)(p + 1) : NULL;
}
/* a power-on state: the flash holds user A, user B, a DUID, two leases, the DDNS time */
static void boot(void)
{
	memset(cfg_data, 0, sizeof cfg_data); memset(flash, 0, sizeof flash);
	cfg_list.head = (cfgobj *)cfg_data; cfg_list.len = 0; cfg_list.num = 0; end_mark();
	CFG_set_no_event(K_USER_A, "a-old"); CFG_set_no_event(K_USER_B, "b-old");
	CFG_set_no_event(CFG_DHCPV6_SDUID, "duid-1");
	CFG_set_no_event(CFG_LAN_DHCPD_DLEASE + 1, "lease-1"); CFG_set_no_event(CFG_LAN_DHCPD_DLEASE + 2, "lease-2");
	CFG_set_no_event(CFG_DDNS_SET, "ddns-1");
	CFG_save(0); flash_writes = 0; load_calls = 0; fw_incomplete = 0;
}

int main(void)
{
	/* the classification */
	assert(cfg_is_state_key(CFG_DHCPV6_SDUID) && cfg_is_state_key(CFG_WAN_DHCPV6_CDUID));
	assert(cfg_is_state_key(CFG_LAN_DHCPD_DLEASE + 7) && cfg_is_state_key(CFG_DDNS_SET + 1));
	assert(cfg_is_state_key(CFG_WLN_CLN_MAC) && !cfg_is_state_key(K_USER_A) && !cfg_is_state_key(K_USER_B));

	/* (d) nothing changed: no write */
	boot();
	CFG_save_before_reboot();
	assert(flash_writes == 0 && load_calls == 0);

	/* (a) an unsaved user change is dropped: the flash is not written and keeps the old value */
	boot();
	CFG_set_no_event(K_USER_A, "a-new");
	assert(cfg_update_cnt == 1 && cfg_state_cnt == 0);
	CFG_save_before_reboot();
	assert(flash_writes == 0 && !strcmp(flash_get(K_USER_A), "a-old"));
	assert(!strcmp(get(K_USER_A), "a-old") && cfg_update_cnt == 0);

	/* (b) a state change alone is saved, the user keys of the flash are unchanged */
	boot();
	CFG_set_no_event(CFG_DHCPV6_SDUID, "duid-2");
	CFG_set_no_event(CFG_LAN_DHCPD_DLEASE + 3, "lease-3");
	assert(cfg_state_cnt == 2 && cfg_update_cnt == 0);
	CFG_save_before_reboot();
	assert(flash_writes == 1 && !strcmp(flash_get(CFG_DHCPV6_SDUID), "duid-2") && !strcmp(flash_get(CFG_LAN_DHCPD_DLEASE + 3), "lease-3"));
	assert(!strcmp(flash_get(K_USER_A), "a-old") && load_calls == 0);

	/* (c) both: only the state goes to the flash; a lease that ended is removed, user keys as saved */
	boot();
	CFG_set_no_event(K_USER_A, "a-new"); CFG_set_no_event(K_USER_B, "b-new");
	CFG_set_no_event(CFG_DHCPV6_SDUID, "duid-2");
	cfg_del(CFG_LAN_DHCPD_DLEASE + 2, 0);
	CFG_set_no_event(CFG_LAN_DHCPD_DLEASE + 4, "lease-4");
	CFG_set_no_event(CFG_WLN_CLN_MAC, "mac-1");
	CFG_save_before_reboot();
	assert(load_calls == 1 && flash_writes == 1);
	assert(!strcmp(flash_get(K_USER_A), "a-old") && !strcmp(flash_get(K_USER_B), "b-old"));
	assert(!strcmp(flash_get(CFG_DHCPV6_SDUID), "duid-2") && !strcmp(flash_get(CFG_LAN_DHCPD_DLEASE + 1), "lease-1"));
	assert(!flash_get(CFG_LAN_DHCPD_DLEASE + 2) && !strcmp(flash_get(CFG_LAN_DHCPD_DLEASE + 4), "lease-4"));
	assert(!strcmp(flash_get(CFG_WLN_CLN_MAC), "mac-1") && !strcmp(flash_get(CFG_DDNS_SET), "ddns-1"));

	/* a user change and a state equal to the flash: dropped, no write at all */
	boot();
	CFG_set_no_event(K_USER_B, "b-new");
	CFG_save_before_reboot();
	assert(flash_writes == 0 && load_calls == 1);

	/* an explicit save (CFG_save) writes everything, as before, and clears both counters */
	boot();
	CFG_set_no_event(K_USER_A, "a-new"); CFG_set_no_event(CFG_DDNS_SET, "ddns-2");
	CFG_save(0);
	assert(!strcmp(flash_get(K_USER_A), "a-new") && !strcmp(flash_get(CFG_DDNS_SET), "ddns-2") && !cfg_update_cnt && !cfg_state_cnt);
	CFG_save_before_reboot();
	assert(flash_writes == 1);

	/* an incomplete firmware install: nothing is written */
	boot();
	CFG_set_no_event(CFG_DHCPV6_SDUID, "duid-2"); fw_incomplete = 1;
	CFG_save_before_reboot();
	assert(flash_writes == 0);

	printf("cfg_state_test OK\n");
	return 0;
}
