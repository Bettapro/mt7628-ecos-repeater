/* Host test of seed_renew (wg/wg_ecos.c): the automatic renewal of the entropy seed must not
 * save the settings while there are unsaved changes, and stays pending. test_wifi_ui.py puts
 * the real function in place of the mark below. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define CFG_SYS_RND_SEED 1
#define CFG_NO_EVENT 1

static int unsaved, sets, saves, locked;
static volatile int seed_renew_pending;
static long x_getrandom(void *b, size_t n) { memset(b, 7, n); return (long)n; }
static void wg_b64_encode32(char *out, const uint8_t *in) { (void)in; strcpy(out, "seed"); }
static void group_cfg_lock(void) { assert(!locked); locked = 1; }
static void group_cfg_unlock(void) { assert(locked); locked = 0; }
static int CFG_unsaved_changes(void) { assert(locked); return unsaved; }
static int CFG_set_str(int id, char *v) { assert(locked && id == CFG_SYS_RND_SEED && v[0]); sets++; unsaved++; return 1; }
static int CFG_commit(int id) { (void)id; return 0; }
static int CFG_save_user(void) { assert(locked); saves++; unsaved = 0; return 0; }
static int diag_printf(const char *f, ...) { (void)f; return 0; }

/* SEED_RENEW */

int main(void)
{
	/* unsaved changes: nothing is set or saved, the renewal stays pending */
	unsaved = 1;
	seed_renew(1);
	assert(!sets && !saves && seed_renew_pending && !locked && unsaved == 1);

	/* saved meanwhile: the next check renews the seed */
	unsaved = 0;
	seed_renew_pending = 0;
	seed_renew(1);
	assert(sets == 1 && saves == 1 && !seed_renew_pending && !locked);

	/* a new key at boot is itself an unsaved change: saved at once */
	unsaved = 1;
	seed_renew(0);
	assert(sets == 2 && saves == 2 && !seed_renew_pending && !locked);
	printf("PASS: the delayed seed renewal waits for unsaved changes\n");
	return 0;
}
