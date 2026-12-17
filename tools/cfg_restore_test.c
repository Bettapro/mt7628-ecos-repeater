/* Host test of CFG_restore_text (cfg/cfg_prof.c): the restore starts from the defaults, so a
 * setting missing from the file returns to its default; the device key and the seed stay. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CFG_PROFILE_HEADER "#PROFILE"
#define CFG_PROFILE_HEADER_LEN 8
enum { K_A = 1, K_B, K_C, K_D, K_WG, K_SEED, K_PASS, K_USER, K_N };
static const char *const names[K_N] = { "", "A", "B", "C", "D", "SYS_WG_KEY", "SYS_RND_SEED", "SYS_ADMPASS", "SYS_USERS" };
#define CFG_SYS_WG_KEY K_WG
#define CFG_SYS_RND_SEED K_SEED
#define CFG_SYS_ADMPASS K_PASS
#define CFG_SYS_USERS K_USER
static char val[K_N][64];
static int present[K_N];
static int cfg_update_cnt;
static int init_calls;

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
	return 0;
}
static int CFG_write_prof(char *file, int max) { (void)file; (void)max; return -1; }

/* IMPLEMENTATION */

static int restore(const char *text)
{
	char buf[512];
	strcpy(buf, text);
	return CFG_restore_text(buf, (int)strlen(buf));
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
	printf("cfg_restore_test: OK\n");
	return 0;
}
