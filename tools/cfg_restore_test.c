/* Host test of CFG_backup_text and CFG_restore_text (cfg/cfg_prof.c): the restore starts from the
 * defaults, so a setting missing from the file returns to its default; the device key and the
 * seed stay. A cut or damaged file is refused before anything changes, and a setting refused
 * while applying brings back the saved settings. */
#include <arpa/inet.h>
#include <assert.h>
#include <ctype.h>
#include <netinet/ether.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CFG_PROFILE_HEADER "#PROFILE"
#define CFG_PROFILE_HEADER_LEN 8
enum { K_A = 1, K_B, K_C, K_D, K_WG, K_SEED, K_PASS, K_USER, K_INT, K_IP, K_MAC, K_RO, K_DNS, K_DNS1, K_DNS2, K_N };
static const char *const names[K_N] = { "", "A", "B", "C", "D", "SYS_WG_KEY", "SYS_RND_SEED", "SYS_ADMPASS", "SYS_USERS",
	"NUM", "ADDR", "MAC", "HW", "DNS", "DNS_SRV1", "DNS_SRV2" };
typedef unsigned int cfgid;
enum { CFG_TYPE_INT = 1, CFG_TYPE_STR, CFG_TYPE_IP, CFG_TYPE_MAC };
#define CFG_ID_TYPE(id) ((id) == K_INT ? CFG_TYPE_INT : (id) == K_IP || (id) >= K_DNS ? CFG_TYPE_IP : \
	(id) == K_MAC ? CFG_TYPE_MAC : CFG_TYPE_STR)
#define CFG_ID_HEADER 0
#define CFG_ID_CHKSUM 100
#define CFG_DNS_SVR K_DNS
#define CFG_MAX_OBJ_SZ 256
/* K_RO stands for a status or hardware item: past the checksum on the device */
static int CFG_str2id(char *var)
{
	int i;
	for (i = 1; i < K_N; i++)
		if (!strcmp(var, names[i]))
			return i == K_RO ? CFG_ID_CHKSUM + 1 : i;
	return 0;
}
#define CFG_SYS_WG_KEY K_WG
#define CFG_SYS_RND_SEED K_SEED
#define CFG_SYS_ADMPASS K_PASS
#define CFG_SYS_USERS K_USER
static char val[K_N][64];
static int present[K_N];
static int cfg_update_cnt, cfg_state_cnt;
static int init_calls, load_calls, load_fails, refuse_writes;
static const char *written;	/* what CFG_write_prof puts in the buffer */

#define diag_printf(...) do {} while (0)
static int CFG_get_strn(int id, char *out, int sz) { snprintf(out, sz, "%s", present[id] ? val[id] : ""); return present[id] ? 0 : -1; }
static int CFG_set_str(int id, char *v) { strcpy(val[id], v); present[id] = 1; cfg_update_cnt++; return 0; }
/* the built-in defaults: A has one, B is empty, C and D are absent */
static int CFG_init_prof(void)
{
	memset(val, 0, sizeof val); memset(present, 0, sizeof present);
	strcpy(val[K_A], "default-a"); present[K_A] = 1;
	present[K_B] = 1;
	init_calls++;
	return 0;
}
static int CFG_read_prof(char *buf, int n)
{
	char *p = buf, *e;
	while (p < buf + n) {
		char *eq;
		e = memchr(p, '\n', buf + n - p);
		if (!e) e = buf + n;
		*e = 0;
		eq = strchr(p, '=');
		if (eq) {
			int i;
			*eq = 0;
			for (i = 1; i < K_N; i++) if (!strcmp(p, names[i])) { strcpy(val[i], eq + 1); present[i] = 1; }
		}
		p = e + 1;
	}
	cfg_update_cnt++;
	return refuse_writes ? -1 : 0;
}
static int CFG_write_prof(char *file, int max)
{
	(void)max;
	if (!written)
		return -1;
	return sprintf(file, "%s", written);
}
/* the settings saved in flash */
static int CFG_load(int id)
{
	(void)id;
	load_calls++;
	if (load_fails)
		return -1;
	strcpy(val[K_A], "saved-a"); present[K_A] = 1;
	return 0;
}

/* IMPLEMENTATION */

static int raw(const char *text, int n)
{
	static char buf[4096];
	memcpy(buf, text, n);
	buf[n] = 0;
	return CFG_restore_text(buf, n);
}
/* a backup made before the closing line existed: the empty line at the end */
static int restore(const char *text)
{
	char buf[512];
	sprintf(buf, "%s\n", text);
	return raw(buf, (int)strlen(buf));
}

/* every cut of a complete file is refused and nothing is touched; keep: trailing bytes a cut
 * may drop without losing a setting */
static void cuts(const char *text, int keep)
{
	int n, len = (int)strlen(text);
	init_calls = 0;
	for (n = 0; n < len - keep; n++)
		assert(raw(text, n) == -1 && "a cut file is refused");
	assert(init_calls == 0 && "a refused file resets nothing");
	assert(raw(text, len) == 0 && init_calls == 1);
}

static void refused(const char *line, const char *why)
{
	char text[1024];
	sprintf(text, "#PROFILE\nB=x\n%s\n#END 2\n", line);
	init_calls = 0;
	strcpy(val[K_A], "mine-a");
	if (raw(text, (int)strlen(text)) != -1) { fprintf(stderr, "accepted: %.80s\n", line); assert(0); }
	assert(init_calls == 0 && !strcmp(val[K_A], "mine-a") && "checked before the reset");
	if (!strstr(CFG_restore_error(), why) || !strstr(CFG_restore_error(), "line 3")) {
		printf("wrong message: %s (expected %s)\n", CFG_restore_error(), why);
		assert(0);
	}
}

static void file_checks(void)
{
	static char backup[4096];
	char body[2048], longline[400], value[270];
	int i, n, r;

	/* a backup: closing line with the number of settings, private lines not counted */
	n = sprintf(body, "#PROFILE\n#VER_2_1\n");
	for (i = 0; i < 12; i++)
		n += sprintf(body + n, "A=value %d\n", i);
	sprintf(body + n, "SYS_WG_KEY=k\nB=\n\n");
	written = body;
	r = CFG_backup_text(backup, sizeof backup);
	assert(r == (int)strlen(backup));
	assert(strstr(backup, "\nB=\n#END 13\n") && !strstr(backup, "SYS_WG_KEY"));
	assert(!strstr(backup, "\n\n") && "no empty line: a cut copy cannot pass for an old backup");
	written = NULL;
	assert(CFG_backup_text(backup + 2048, 2048) == -1);
	cuts(backup, 1);	/* only the newline after the closing line may miss */

	/* an old backup (no closing line) is complete only with its final empty line */
	cuts("#PROFILE\n#VER_2_1\nA=1\nB=\nC=3\n\n", 0);
	cuts("#PROFILE\r\n#VER_2_1\r\nA=1\r\nB=\r\n\r\n", 0);
	init_calls = 0;
	assert(raw("#PROFILE\nA=1\n", 13) == -1 && strstr(CFG_restore_error(), "closing line is missing"));
	assert(raw("#PROFILE\nA=1\n#END 2\n", 20) == -1 && strstr(CFG_restore_error(), "settings are missing"));
	assert(raw("#PROFILE\n#END 0\n", 16) == -1 && strstr(CFG_restore_error(), "no settings"));
	assert(raw("#PROFILE\nA=1\n#END 1\nB=2\n", 24) == -1 && strstr(CFG_restore_error(), "after the closing line"));
	assert(raw("#PROFILE\nA=1\n#END x\n", 20) == -1 && strstr(CFG_restore_error(), "damaged closing line"));
	assert(raw("#PROFILE\nA=1\0\n#END 1\n", 22) == -1 && strstr(CFG_restore_error(), "zero byte"));
	assert(init_calls == 0);

	refused("garbage", "not NAME=value");
	refused("NUM=12x", "invalid number");
	refused("NUM=", "invalid number");
	refused("ADDR=10.0.0.999", "invalid IP");
	refused("DNS_SRV2=nope", "invalid IP");
	refused("MAC=zz", "invalid MAC");
	refused("HW=1", "read-only");
	memset(longline, 'x', 300);
	longline[0] = '#';
	longline[300] = 0;
	refused(longline, "too long");
	memset(value, 'v', 258);
	memcpy(value, "C=", 2);
	value[2 + 256] = 0;
	refused(value, "value that is too long");

	/* good values of every type, a comment and a setting of another version */
	init_calls = 0;
	assert(restore("#PROFILE\nNUM=-3\nADDR=10.0.0.1\nDNS_SRV1=10.0.0.2\nMAC=0:1:2:a:b:c\nNEW_KEY=1\n# note\n") == 0);
	value[2 + 255] = 0;
	sprintf(body, "#PROFILE\nSYS_USERS=u\n%.60s\n#END 2\n\n", value);
	assert(raw(body, (int)strlen(body)) == 0 && init_calls == 2);
}

static void refused_while_applying(void)
{
	CFG_init_prof(); init_calls = 0; load_calls = 0; cfg_update_cnt = 3; cfg_state_cnt = 2;
	refuse_writes = 1;
	assert(restore("#PROFILE\nB=x\n") == -2);
	assert(load_calls == 1 && !strcmp(val[K_A], "saved-a") && "the saved settings are loaded again");
	assert(cfg_update_cnt == 0 && cfg_state_cnt == 0 && "nothing is saved");
	load_fails = 1;
	cfg_update_cnt = 3;
	assert(restore("#PROFILE\nB=x\n") == -3);
	assert(cfg_update_cnt == 0 && "nothing is saved");
	refuse_writes = load_fails = 0;
}

int main(void)
{
	/* current settings: everything set, the device key and the seed too */
	CFG_init_prof(); init_calls = 0;
	strcpy(val[K_A], "mine-a"); strcpy(val[K_B], "mine-b"); strcpy(val[K_C], "mine-c"); strcpy(val[K_D], "mine-d");
	present[K_C] = present[K_D] = 1;
	strcpy(val[K_WG], "own-key"); present[K_WG] = 1;
	strcpy(val[K_SEED], "own-seed"); present[K_SEED] = 1;
	cfg_update_cnt = 0;

	/* the file has only B and D, and tries to bring a key and a seed of its own */
	assert(restore("#PROFILE\nB=file-b\nD=file-d\nSYS_WG_KEY=evil\nSYS_RND_SEED=evil\n") == 0);
	assert(init_calls == 1);
	assert(!strcmp(val[K_B], "file-b") && !strcmp(val[K_D], "file-d") && "keys in the file are applied");
	assert(!strcmp(val[K_A], "default-a") && "a key missing from the file returns to its default");
	assert(!present[K_C] && "a key missing from the file with no default is gone");
	assert(!strcmp(val[K_WG], "own-key") && !strcmp(val[K_SEED], "own-seed") && "device key and seed are kept, never replaced");
	assert(cfg_update_cnt > 0 && "a save is pending");

	/* no key or seed on the device: none is invented */
	CFG_init_prof(); init_calls = 0; cfg_update_cnt = 0;
	assert(restore("#PROFILE\nB=x\n") == 0);
	assert(!present[K_WG] && !present[K_SEED]);
	/* the defaults equal the values in RAM: the save still has to run */
	assert(cfg_update_cnt > 0);

	/* admin: a file without SYS_ADMPASS keeps the password and user name of the device */
	CFG_init_prof(); init_calls = 0; cfg_update_cnt = 0;
	strcpy(val[K_PASS], "dev-pass"); present[K_PASS] = 1;
	strcpy(val[K_USER], "dev-user"); present[K_USER] = 1;
	assert(restore("#PROFILE\nB=x\nSYS_USERS=file-user\n") == 0);
	assert(!strcmp(val[K_PASS], "dev-pass") && !strcmp(val[K_USER], "dev-user") && "no SYS_ADMPASS line: admin password and user stay");
	assert(!strcmp(val[K_B], "x"));
	/* a line that only ends in the name is not the key */
	assert(restore("#PROFILE\nXSYS_ADMPASS=evil\n") == 0);
	assert(!strcmp(val[K_PASS], "dev-pass") && "only a line that starts with SYS_ADMPASS= counts");
	/* a file with SYS_ADMPASS: the value of the file wins, also an empty one */
	CFG_init_prof(); init_calls = 0; cfg_update_cnt = 0;
	strcpy(val[K_PASS], "dev-pass"); present[K_PASS] = 1;
	strcpy(val[K_USER], "dev-user"); present[K_USER] = 1;
	assert(restore("#PROFILE\nSYS_USERS=file-user\nSYS_ADMPASS=file-pass\n") == 0);
	assert(!strcmp(val[K_PASS], "file-pass") && !strcmp(val[K_USER], "file-user") && "SYS_ADMPASS in the file: the file wins");
	strcpy(val[K_PASS], "dev-pass"); present[K_PASS] = 1;
	assert(restore("#PROFILE\nSYS_ADMPASS=\n") == 0);
	assert(!val[K_PASS][0] && "an empty SYS_ADMPASS in the file is applied");

	/* not a backup: nothing changes */
	CFG_init_prof(); init_calls = 0;
	strcpy(val[K_A], "mine-a");
	assert(restore("A=1\n") == -1 && restore("") == -1);
	assert(init_calls == 0 && !strcmp(val[K_A], "mine-a") && "a wrong file leaves the settings alone");
	file_checks();
	refused_while_applying();
	printf("cfg_restore_test: OK\n");
	return 0;
}
