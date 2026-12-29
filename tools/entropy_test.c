/* Host test of the random pool (crypto/sys_ecos.c) and of the driver's GenRandom.
 * tools/test_wifi_ui.py replaces the two markers with the code cut from the sources. */
#include <assert.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "blake2s.h"
#include "crypto_ecos.h"

typedef unsigned long long cyg_tick_count_t;
static cyg_tick_count_t ticks;
static uint32_t cycles, delays, locked, logs;

static uint32_t cp0_count(void) { return cycles += 977; }
static void cyg_thread_delay(cyg_tick_count_t n) { assert(!locked); ticks += n; delays += n; }
static cyg_tick_count_t cyg_current_time(void) { return ticks; }
static void cyg_scheduler_lock(void) { locked++; }
static void cyg_scheduler_unlock(void) { assert(locked); locked--; }

/* ENTROPY_POOL */

typedef void VOID;
typedef int INT;
typedef unsigned char UCHAR, BOOLEAN;
typedef unsigned long ULONG;
typedef uint32_t CYG_WORD32;
typedef void *PRTMP_ADAPTER;
#define IN
#define OUT
#define TRUE 1
#define MAC_ADDR_LEN 6
#define COPY_MAC_ADDR(d, s) memcpy(d, s, MAC_ADDR_LEN)
#define NdisZeroMemory(d, n) memset(d, 0, n)
#define NdisMoveMemory(d, s, n) memcpy(d, s, n)
#define NdisGetSystemUpTime(t) (*(t) = (ULONG)ticks)
#define HAL_CLOCK_READ(v) (*(v) = cp0_count())
#define diag_printf(...) (logs++)

/* stand-in for the driver's PRF: a hash of key and input */
static void PRF(UCHAR *key, INT klen, UCHAR *prefix, INT plen, UCHAR *data, INT dlen, UCHAR *out, INT len)
{
	blake2s_ctx x;
	uint8_t h[32];

	blake2s_init(&x);
	blake2s_update(&x, key, klen);
	blake2s_update(&x, prefix, plen);
	blake2s_update(&x, data, dlen);
	blake2s_final(&x, h);
	assert(len == 32);
	memcpy(out, h, len);
}

/* GENRANDOM */

static void reset(void)
{
	memset(&pool, 0, sizeof pool);
	memset(pool_key, 0, sizeof pool_key);
	pool_ctr = pool_ready = pool_full = 0;
	ticks = cycles = delays = 0;
}

int main(void)
{
	static UCHAR mac[6] = { 2, 0, 0, 0, 0, 1 };
	UCHAR a[32], b[32], zero[32] = { 0 };
	uint8_t key[32], first[32];

	/* not ready: the fallback still answers, one log line per boot */
	assert(x_getrandom(a, 32) == -EAGAIN && !crypto_entropy_ready());
	GenRandom(0, mac, a);
	GenRandom(0, mac, b);
	assert(logs == 1 && memcmp(a, zero, 32) && memcmp(a, b, 32));

	/* short collection: the generator answers, the full one is still to come */
	reset();
	logs = 0;
	crypto_entropy_add("seed", 4);
	crypto_entropy_boot();
	assert(delays == ENTROPY_SAMPLES && !crypto_entropy_ready() && !locked);
	memcpy(key, pool_key, 32);
	crypto_entropy_boot();
	assert(delays == ENTROPY_SAMPLES && !memcmp(key, pool_key, 32));

	/* ready: two consecutive calls differ, the fallback is not used */
	GenRandom(0, mac, a);
	GenRandom(0, mac, b);
	assert(!logs && memcmp(a, zero, 32) && memcmp(a, b, 32) && !locked);

	/* full collection: once, and repeating either one leaves the key alone */
	memcpy(key, pool_key, 32);
	delays = 0;
	crypto_entropy_collect();
	assert(delays == ENTROPY_SAMPLES * ENTROPY_ROUNDS && crypto_entropy_ready() && memcmp(key, pool_key, 32));
	memcpy(key, pool_key, 32);
	crypto_entropy_collect();
	crypto_entropy_boot();
	assert(delays == ENTROPY_SAMPLES * ENTROPY_ROUNDS && !memcmp(key, pool_key, 32));

	/* the full collection is folded into the early key, not put in its place:
	 * same later samples, different seed, different key */
	reset();
	crypto_entropy_add("seed-1", 6);
	crypto_entropy_boot();
	crypto_entropy_collect();
	memcpy(first, pool_key, 32);
	reset();
	crypto_entropy_add("seed-2", 6);
	crypto_entropy_boot();
	crypto_entropy_collect();
	assert(memcmp(first, pool_key, 32));

	/* the full collection alone also keys the pool */
	reset();
	crypto_entropy_collect();
	assert(x_getrandom(a, 32) == 32 && crypto_entropy_ready());

	printf("PASS: random pool and GenRandom\n");
	return 0;
}
