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

	LV-WR01M 3.6.21: the diagnostics have a runtime log level (lvwr_txd_log), set with
	"iwpriv ra0 set TxdLog=N" (0 off, 1 error, 2 info, 3 trace; default 2 at every boot, not saved).
	The command and the messages exist only when LVWR_TXD_DIAG is 1.
	What each level costs and prints is in the LVWR_LOG_NEED_* table below.
*/
#ifndef __LVWR_TXD_DIAG_H__
#define __LVWR_TXD_DIAG_H__

/* F1: drop the dirty lines of a cluster when the driver takes it from the pool
 * (invalidate only, never a write-back) */
#ifndef LVWR_CLUSTER_INVALIDATE
#define LVWR_CLUSTER_INVALIDATE 1
#endif

/* D1-D5: self-test of the cache operations, stale line probe, TXD guard, poison check
 * and counters; messages start with "lvwr:", are rate limited and follow the runtime log level.
 * Off by default: they cost 10 KB of RAM and reads on every frame (_misc/tools/build.sh --diag) */
#ifndef LVWR_TXD_DIAG
#define LVWR_TXD_DIAG 0
#endif

/* D6: test injector, leaves a dirty line of JSON-like text in every management cluster
 * when it is freed (what the stack leaves at random). Never on in a release. */
#ifndef LVWR_STALE_INJECT
#define LVWR_STALE_INJECT 0
#endif

/*
 * Runtime log level of the diagnostics (variable lvwr_txd_log of rt_rbus_pci_util.c).
 * The D3 snapshot and compare and all the counters run at every level; the level only decides
 * what is printed and which extra checks (D2 probe, D4 poison) run at all.
 */
#define LVWR_LOG_OFF		0	/* nothing printed */
#define LVWR_LOG_ERROR		1	/* + D3 "TXD clobbered" events */
#define LVWR_LOG_INFO		2	/* + the summary line, once per hour (default) */
#define LVWR_LOG_TRACE		3	/* + summary every 5 minutes, frame types, D1 selftest, D2 probe and lines, D4 poison */
#define LVWR_LOG_DEFAULT	LVWR_LOG_INFO

/* minimum level of each output / check */
#define LVWR_LOG_NEED_CLOBBER	LVWR_LOG_ERROR	/* D3 event lines */
#define LVWR_LOG_NEED_SUMMARY	LVWR_LOG_INFO	/* D5 counters line */
#define LVWR_LOG_NEED_TYPES	LVWR_LOG_TRACE	/* D5 frames by type/subtype */
#define LVWR_LOG_NEED_SELFTEST	LVWR_LOG_TRACE	/* D1 */
#define LVWR_LOG_NEED_PROBE	LVWR_LOG_TRACE	/* D2 stale probe and D4 poison: not run below this level */

/* summary period in ticks (100 Hz) */
#define LVWR_SUMMARY_TICKS_INFO		360000	/* 1 hour */
#define LVWR_SUMMARY_TICKS_TRACE	30000	/* 5 min */

/*
 * Pure helpers (no driver types, tested on the host by tools/txd_diag_test.c)
 */

static inline int lvwr_log_at(unsigned int level, unsigned int need)
{
	return level >= need;
}

static inline const char *lvwr_log_name(unsigned int level)
{
	return (level == LVWR_LOG_OFF) ? "off" : (level == LVWR_LOG_ERROR) ? "error" :
		(level == LVWR_LOG_INFO) ? "info" : (level == LVWR_LOG_TRACE) ? "trace" : "?";
}

/* "0".."3" and nothing else (no sign, no space, no second digit); returns 1 and sets *level when valid */
static inline int lvwr_log_parse(const char *s, unsigned int *level)
{
	if (s == 0 || s[0] < '0' || s[0] > '0' + LVWR_LOG_TRACE || s[1] != 0)
		return 0;
	*level = (unsigned int)(s[0] - '0');
	return 1;
}

/* "TxdLog=" with an empty value shows the level instead of changing it */
static inline int lvwr_log_is_show(const char *s)
{
	return s != 0 && s[0] == 0;
}

/* Going from a level without the D2/D4 checks to one with them: the poison map must be cleared first */
static inline int lvwr_log_enters_probe(unsigned int old_level, unsigned int new_level)
{
	return !lvwr_log_at(old_level, LVWR_LOG_NEED_PROBE) && lvwr_log_at(new_level, LVWR_LOG_NEED_PROBE);
}

/* Ticks between two summaries at this level, 0 = no summary */
static inline unsigned int lvwr_summary_interval(unsigned int level)
{
	if (!lvwr_log_at(level, LVWR_LOG_NEED_SUMMARY))
		return 0;
	return lvwr_log_at(level, LVWR_LOG_TRACE) ? LVWR_SUMMARY_TICKS_TRACE : LVWR_SUMMARY_TICKS_INFO;
}

/* Is a summary due? last = tick of the previous one (0 before the first; the first comes one interval after boot) */
static inline int lvwr_summary_due(unsigned int level, unsigned int now, unsigned int last)
{
	unsigned int iv = lvwr_summary_interval(level);

	return iv != 0 && (unsigned int)(now - last) >= iv;
}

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
extern volatile unsigned int lvwr_txd_log;	/* LVWR_LOG_*, set by "iwpriv ra0 set TxdLog=N" */
INT Set_TxdLog_Proc(RTMP_ADAPTER *pAd, RTMP_STRING *arg);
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
