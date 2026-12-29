/* Host test of the entropy seed renewed inside a save made by a page request. test_wifi_ui.py
 * puts the real functions of wg/wg_ecos.c and of the CGI in place of the marks below. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define CFG_SYS_RND_SEED 1
#define CFG_NO_EVENT 1

static int ready, changed, saves, sets, locked, save_fail, random_calls;
static char ram[48], flash[48];
volatile int cfg_user_unsaved;
static const char *wifi_ui_stage;
static int wifi_ui_error, wifi_ui_saved;

static int crypto_entropy_ready(void) { return ready; }
static long x_getrandom(void *b, size_t n) { memset(b, ++random_calls, n); return (long)n; }
static void wg_b64_encode32(char *out, const uint8_t *in) { sprintf(out, "seed-%d", in[0]); }
static int CFG_set_no_event(int id, void *v) { assert(id == CFG_SYS_RND_SEED); sets++; strcpy(ram, v); return 1; }
void group_cfg_lock(void) { locked++; }
void group_cfg_unlock(void) { assert(locked); locked--; }
void group_cfg_precommit(void) {}
static int CFG_commit(int flags) { (void)flags; return changed; }
static int CFG_save_user(void)
{
	assert(locked);
	saves++;
	cfg_user_unsaved = save_fail;
	if (save_fail)
		return -1;
	strcpy(flash, ram);	/* the seed travels in the one write of the settings */
	return 0;
}

/* SEED_HELPERS */

/* COMMIT_SAVE */

/* WIFI_SAVE */

int main(void)
{
	strcpy(ram, "old");
	strcpy(flash, "old");

	/* generator not complete: the saved seed stays, the save goes on */
	changed = 1;
	assert(!cfg_commit_save() && saves == 1 && !sets && !random_calls && !strcmp(flash, "old") && !locked);

	/* complete: one new seed, written by the same save */
	ready = 1;
	assert(!cfg_commit_save() && saves == 2 && sets == 1 && !strcmp(flash, "seed-1") && !locked);

	/* nothing changed: no write, and the seed does not force one */
	changed = 0;
	assert(!cfg_commit_save() && saves == 2 && sets == 1 && !locked);

	/* a failed save is reported, and written again by the next request */
	changed = 1;
	save_fail = 1;
	assert(cfg_commit_save() && !strcmp(flash, "seed-1") && !locked);
	changed = 0;
	save_fail = 0;
	assert(!cfg_commit_save() && saves == 4 && !strcmp(flash, "seed-3"));

	/* the Wi-Fi worker's save */
	wifi_ui_save();
	assert(saves == 5 && wifi_ui_saved && !wifi_ui_error && !strcmp(flash, "seed-4") && !locked);
	printf("PASS: the entropy seed is renewed only inside a save that is made anyway\n");
	return 0;
}
