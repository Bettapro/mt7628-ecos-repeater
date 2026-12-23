/* Host test of the Wi-Fi profile built from the settings (cfg/cfg_prof.c, CFG_parse_wlan): long
 * settings and no memory. The code is cut from the source by tools/test_wifi_ui.py and pasted
 * at IMPLEMENTATION. */
#include <arpa/inet.h>
#include <assert.h>
#include <netinet/ether.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct { unsigned int cid, len; } cfgobj;
struct cfgobj_list_t { void *head; unsigned int len; };

#define CFG_TYPE_STR	1
#define CFG_TYPE_INT	2
#define CFG_TYPE_IP	3
#define CFG_TYPE_MAC	4
#define CFG_ID_TYPE(id)	((id) >> 16)

static unsigned char *wlanbuf;
static int no_memory;
static char last_log[200];

static void *test_malloc(size_t n) { return no_memory ? NULL : malloc(n); }
static int cid_ok(unsigned int cid) { return cid != 0; }
static char *CFG_id2str(unsigned int cid)
{
	static char name[32];
	sprintf(name, "WLN_Key%u", cid & 0xffff);
	return name;
}
static void diag_printf(const char *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(last_log, sizeof last_log, fmt, ap);
	va_end(ap);
}

#define malloc test_malloc
/* IMPLEMENTATION */
#undef malloc

static unsigned int store[20000];
static struct cfgobj_list_t list = { store, 0 };

static void add(int type, int key, const void *val, int len)
{
	cfgobj *o = (cfgobj *)((char *)store + list.len);

	o->cid = (type << 16) | key;
	o->len = (len + 3) & ~3;
	memset(o + 1, 0, o->len);
	memcpy(o + 1, val, len);
	list.len += sizeof *o + o->len;
}

static void strings(int n)
{
	char v[256];
	int i;

	memset(v, 'x', 255);
	v[255] = 0;
	list.len = 0;
	for (i = 0; i < n; i++)
		add(CFG_TYPE_STR, i + 1, v, 256);
}

/* a header, then whole "name=value" lines */
static int lines(const char *p)
{
	int n = 0;

	assert(!strncmp(p, "#The word of \"Default\" must not be removed\nDefault\n", 51));
	for (p += 51; *p; p = strchr(p, '\n') + 1, n++) {
		assert(strchr(p, '\n') && strchr(p, '=') && strchr(p, '=') < strchr(p, '\n'));
	}
	return n;
}

int main(void)
{
	int num = 7;

	/* no memory at the first use: a whole profile whose network nobody can join */
	strings(2);
	no_memory = 1;
	assert(CFG_parse_wlan(&list) == 0);
	assert(wlanbuf && lines((char *)wlanbuf) == 6 && strstr((char *)wlanbuf, "\nAccessPolicy0=1\n"));
	assert(strstr(last_log, "no memory"));
	/* and replaced as soon as there is */
	no_memory = 0;
	assert(CFG_parse_wlan(&list) == 0);
	assert(lines((char *)wlanbuf) == 2);

	/* every type of value */
	list.len = 0;
	add(CFG_TYPE_INT, 1, &num, sizeof num);
	add(CFG_TYPE_STR, 2, "", 0);
	assert(CFG_parse_wlan(&list) == 0);
	assert(strstr((char *)wlanbuf, "\nKey1=7\nKey2=\n"));

	/* longer than the usual buffer and no memory for it: the profile before stays */
	strings(120);
	no_memory = 1;
	assert(CFG_parse_wlan(&list) == 0);
	assert(lines((char *)wlanbuf) == 2 && strstr(last_log, "no memory"));
	/* with memory every line is there, whole */
	no_memory = 0;
	assert(CFG_parse_wlan(&list) == 0);
	assert(lines((char *)wlanbuf) == 120 && strlen((char *)wlanbuf) > 30000);

	puts("PASS: Wi-Fi profile from long settings and without memory");
	return 0;
}
