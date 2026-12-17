/*
	LV-WR01M 3.6.20: cache coherency of the TX buffers taken from the network cluster pool,
	and the diagnostics around it.

	The Wi-Fi driver builds its own management frames (block ack requests, QoS null, probe,
	authentication and association replies) in a 4096-byte cluster of the TCP/IP stack, at
	offset 2000, writing them through the uncached alias (KSEG1). The stack writes the same
	clusters through the cached alias (KSEG0) and frees them without a cache operation, so a
	cluster can come back with dirty lines. When such a line is written back it overwrites
	the first 16 bytes of the frame, that is the TXD words 0-3 (seen as the "SDLen0 52 !=
	<TxByteCnt>" message with a piece of the status page JSON in the dump).

	The three switches below can be overridden from the compiler command line (-D...), or by
	editing the number on the line of the #define.
*/
#ifndef __LVWR_TXD_DIAG_H__
#define __LVWR_TXD_DIAG_H__

/* F1: drop the dirty lines of a cluster when the driver takes it from the pool
 * (invalidate only, never a write-back) */
#ifndef LVWR_CLUSTER_INVALIDATE
#define LVWR_CLUSTER_INVALIDATE 1
#endif

/* D1-D5: self-test of the cache operations, stale line probe, TXD guard, poison check
 * and counters; messages start with "lvwr:" and are rate limited */
#ifndef LVWR_TXD_DIAG
#define LVWR_TXD_DIAG 1
#endif

/* D6: test injector, leaves a dirty line of JSON-like text in every management cluster
 * when it is freed (what the stack leaves at random). Never on in a release. */
#ifndef LVWR_STALE_INJECT
#define LVWR_STALE_INJECT 0
#endif

/*
 * Pure helpers (no driver types, tested on the host by tools/txd_diag_test.c)
 */

/* Number of 32-byte lines (of nlines) in which the two views differ; *first is the index of the first one */
static inline unsigned int lvwr_line_diff(const volatile unsigned int *a, const volatile unsigned int *b,
	unsigned int nlines, unsigned int *first)
{
	unsigned int l, w, n = 0;

	for (l = 0; l < nlines; l++) {
		for (w = 0; w < 8; w++)
			if (a[l * 8 + w] != b[l * 8 + w])
				break;
		if (w < 8) {
			if (n == 0)
				*first = l;
			n++;
		}
	}
	return n;
}

/* Bit i set when word i of the snapshot differs from the memory (n <= 32) */
static inline unsigned int lvwr_word_mask(const unsigned int *snap, const volatile unsigned int *mem, unsigned int n)
{
	unsigned int i, mask = 0;

	for (i = 0; i < n; i++)
		if (snap[i] != mem[i])
			mask |= 1u << i;
	return mask;
}

/* Number of 32-byte lines (of len/32) holding a byte other than fill; *first is the index of the first one */
static inline unsigned int lvwr_fill_lines(const volatile unsigned char *p, unsigned int len, unsigned char fill,
	unsigned int *first)
{
	unsigned int l, b, n = 0;

	for (l = 0; l < len / 32; l++) {
		for (b = 0; b < 32; b++)
			if (p[l * 32 + b] != fill)
				break;
		if (b < 32) {
			if (n == 0)
				*first = l;
			n++;
		}
	}
	return n;
}

/* A bit per 4 KB page, to remember which clusters were poisoned (a page beyond the map is ignored) */
static inline void lvwr_bit_set(unsigned int *map, unsigned int nbits, unsigned int bit)
{
	if (bit < nbits)
		map[bit / 32] |= 1u << (bit % 32);
}

/* Returns the old value of the bit and clears it */
static inline int lvwr_bit_take(unsigned int *map, unsigned int nbits, unsigned int bit)
{
	int was;

	if (bit >= nbits)
		return 0;
	was = (map[bit / 32] >> (bit % 32)) & 1;
	map[bit / 32] &= ~(1u << (bit % 32));
	return was;
}

/* At most one message per interval (ticks); *lost is the number suppressed since the last one printed */
struct lvwr_rl {
	unsigned int last;
	unsigned int suppressed;
	unsigned int primed;
};

static inline int lvwr_rl_ok(struct lvwr_rl *r, unsigned int now, unsigned int interval, unsigned int *lost)
{
	if (r->primed && (unsigned int)(now - r->last) < interval) {
		r->suppressed++;
		return 0;
	}
	r->primed = 1;
	r->last = now;
	*lost = r->suppressed;
	r->suppressed = 0;
	return 1;
}

/*
 * Hooks of the driver (rt_rbus_pci_util.c has the code)
 */
#ifndef LVWR_TXD_HOST_TEST

/* ring number of the management ring in the snapshot table (the data rings are 0 .. NUM_OF_TX_RING - 1) */
#define LVWR_RING_MGMT	NUM_OF_TX_RING

#if LVWR_TXD_DIAG
extern unsigned int lvwr_stat_bar[3];	/* calls of SendRefreshBAR: PS retrieve end, STA wake-up, ADDBA */
extern unsigned int lvwr_stat_mmfail;	/* management frames not sent: no cluster, ring full */
void lvwr_txd_snap(unsigned int ring, unsigned int cell, void *frm, unsigned int hw_len, unsigned int pa);
void lvwr_txd_done(unsigned int ring, unsigned int cell, unsigned int sdptr0);
#define LVWR_STAT_BAR(_src)			(lvwr_stat_bar[(_src)]++)
#define LVWR_STAT_MMFAIL()			(lvwr_stat_mmfail++)
#define LVWR_TXD_SNAP(_ring, _cell, _frm, _hw_len, _pa)	lvwr_txd_snap((_ring), (_cell), (_frm), (_hw_len), (_pa))
#define LVWR_TXD_DONE(_ring, _cell, _sdptr0)	lvwr_txd_done((_ring), (_cell), (_sdptr0))
#else
#define LVWR_STAT_BAR(_src)			do { } while (0)
#define LVWR_STAT_MMFAIL()			do { } while (0)
#define LVWR_TXD_SNAP(_ring, _cell, _frm, _hw_len, _pa)	do { } while (0)
#define LVWR_TXD_DONE(_ring, _cell, _sdptr0)	do { } while (0)
#endif

#endif /* LVWR_TXD_HOST_TEST */

#endif /* __LVWR_TXD_DIAG_H__ */
