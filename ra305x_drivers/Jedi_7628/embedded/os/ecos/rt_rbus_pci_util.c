/****************************************************************************
 * Ralink Tech Inc.
 * Taiwan, R.O.C.
 *
 * (c) Copyright 2002, Ralink Technology, Inc.
 *
 * All rights reserved.	Ralink's source	code is	an unpublished work	and	the
 * use of a	copyright notice does not imply	otherwise. This	source code
 * contains	confidential trade secret material of Ralink Tech. Any attemp
 * or participation	in deciphering,	decoding, reverse engineering or in	any
 * way altering	the	source code	is stricitly prohibited, unless	the	prior
 * written consent of Ralink Technology, Inc. is obtained.
 ***************************************************************************

	Module Name:
	rt_rbus_pci_util.c

	Abstract:

	Revision History:
	Who			When		What
    --------    ----------      ------------------------------------------
*/

#include "rt_config.h"

/***********************************************************************************
 *	Memory pool implement
 ***********************************************************************************/ 
#define MemPool_TYPE_Header 3
#define MemPool_TYPE_MBUF 4
#define BUFFER_HEAD_RESVERD 64


/***********************************************************************************
 *	LV-WR01M 3.6.20: cache coherency of the TX buffers taken from the cluster pool.
 *	Switches, helpers and the story: os/lvwr_txd_diag.h
 ***********************************************************************************/
#define LVWR_MM_OFF		2000	/* RTMPAllocateNdisPacket2: offset of the frame in its cluster */
#define LVWR_LINE0_OFF		1984	/* first cache line of that frame */
#define LVWR_LINES_LEN		128	/* the four lines 1984-2111 */

#if LVWR_TXD_DIAG
#define LVWR_PAGES		2048	/* 8 MB of RAM in pages of 4 KB */
#define LVWR_CELLS		(MGMT_RING_SIZE > TX_RING_SIZE ? MGMT_RING_SIZE : TX_RING_SIZE)
#define LVWR_SNAP_VALID		0x100
#define LVWR_POISON		0xa5
#define LVWR_LATE_TICKS		10	/* 100 ms from queueing to TX done */
#define LVWR_MSG_TICKS		1000	/* 10 s between two messages of one kind */

/* first 16 bytes of a queued TX buffer (TMAC TXD words 0-3), one entry per ring cell: a whole
 * cache line each, and aligned, so the table is never read or written as a part of a line */
struct lvwr_snap_ent {
	UINT32 txd[4];
	UINT32 count;	/* CP0 Count when queued */
	UINT32 pa;	/* physical address of the buffer (SDPtr0) */
	UINT32 tick;	/* cyg_current_time() when queued */
	UINT32 flags;	/* LVWR_SNAP_VALID | first byte of the 802.11 header */
};
typedef char lvwr_txd_snap_size_check[(sizeof(struct lvwr_snap_ent) == 32) ? 1 : -1];

static struct lvwr_snap_ent lvwr_snap[NUM_OF_TX_RING + 1][LVWR_CELLS] __attribute__((aligned(32)));
static UINT32 lvwr_selftest_buf[16] __attribute__((aligned(32)));
static UINT32 lvwr_poison_map[LVWR_PAGES / 32];
static struct lvwr_rl lvwr_rl_stale, lvwr_rl_clobber, lvwr_rl_poison;

/* runtime log level (LVWR_LOG_*): "iwpriv ra0 set TxdLog=N", not saved, LVWR_LOG_DEFAULT at every boot */
volatile unsigned int lvwr_txd_log = LVWR_LOG_DEFAULT;

unsigned int lvwr_stat_bar[3];
unsigned int lvwr_stat_mmfail;
static UINT32 lvwr_st_mm, lvwr_st_stale_lines, lvwr_st_stale_ev, lvwr_st_clobber, lvwr_st_late, lvwr_st_poison, lvwr_st_snaps;
static UINT32 lvwr_st_mm_type[4][16];

static UINT32 lvwr_count(void)
{
	UINT32 c;

	asm volatile ("mfc0 %0, $9" : "=r" (c));
	return c;
}

static UINT32 lvwr_page(struct mbuf *m)
{
	return CYGARC_PHYSICAL_ADDRESS((CYG_ADDRESS)m->m_ext.ext_buf) >> 12;
}

/* D1: do the hit cache operations work when given an uncached (KSEG1) address? Decides whether
 * HAL_DCACHE_FLUSH on the frame pointer in ecos_pci_map_single cleans anything. */
static void lvwr_cache_selftest(void)
{
	volatile UINT32 *c = (volatile UINT32 *)CYGARC_CACHED_ADDRESS((CYG_ADDRESS)lvwr_selftest_buf);
	volatile UINT32 *u = (volatile UINT32 *)CYGARC_UNCACHED_ADDRESS((CYG_ADDRESS)lvwr_selftest_buf);
	UINT32 irq, wb_mem, inv_cached, inv_mem;

	HAL_DISABLE_INTERRUPTS(irq);
	/* write-back and invalidate: the line is dirty (0x22222222), memory still has 0x11111111 */
	HAL_DCACHE_FLUSH(c, 32);
	*u = 0x11111111;
	asm volatile ("sync" : : : "memory");
	(void)*c;
	*c = 0x22222222;
	HAL_DCACHE_FLUSH(u, 32);
	asm volatile ("sync" : : : "memory");
	wb_mem = *u;
	HAL_DCACHE_INVALIDATE(c, 32);	/* whatever is left of the line goes */
	/* invalidate: if it works the dirty line (0x44444444) is dropped and the cache reads 0x33333333 again */
	HAL_DCACHE_FLUSH(c + 8, 32);
	u[8] = 0x33333333;
	asm volatile ("sync" : : : "memory");
	(void)c[8];
	c[8] = 0x44444444;
	HAL_DCACHE_INVALIDATE(u + 8, 32);
	asm volatile ("sync" : : : "memory");
	inv_cached = c[8];
	inv_mem = u[8];
	HAL_DCACHE_INVALIDATE(c + 8, 32);
	HAL_RESTORE_INTERRUPTS(irq);

	diag_printf("lvwr: cache selftest: kseg1 hit-wb-inv %s (mem %08x), kseg1 hit-inv %s (cached %08x, mem %08x); cluster invalidate %d, inject %d\n",
		(wb_mem == 0x22222222) ? "works" : "has no effect", wb_mem,
		(inv_cached == 0x33333333) ? "works" : "has no effect", inv_cached, inv_mem,
		LVWR_CLUSTER_INVALIDATE, LVWR_STALE_INJECT);
}

/* D5: one summary line per hour at level info, every 5 minutes at level trace, none below info (called from the
 * TX done handlers). At level trace it is followed by the frame types, and the D1 selftest line goes out once,
 * before the first summary printed at that level (at the first cluster allocation, Wi-Fi start, it did not reach
 * the console log of the web page). */
static void lvwr_summary(UINT32 now)
{
	static UINT32 last;
	static int selftest_done;
	char buf[160], st[24], po[12];
	UINT32 t, s, len = 0, level = lvwr_txd_log;

	if (!lvwr_summary_due(level, now, last))
		return;
	last = now;
	if (lvwr_log_at(level, LVWR_LOG_NEED_SELFTEST) && !selftest_done) {
		selftest_done = 1;
		lvwr_cache_selftest();
	}
	/* D2 and D4 only run at level trace: below it their counters are not measured, not zero */
	if (lvwr_log_at(level, LVWR_LOG_NEED_PROBE)) {
		sprintf(st, "%u/%u", lvwr_st_stale_lines, lvwr_st_stale_ev);
		sprintf(po, "%u", lvwr_st_poison);
	} else {
		strcpy(st, "off");
		strcpy(po, "off");
	}
	diag_printf("lvwr: txd diag: bar=%u/%u/%u mm=%u mmfail=%u stale=%s clobber=%u late=%u poison=%s snaps=%u level=%u inv=%d inj=%d\n",
		lvwr_stat_bar[0], lvwr_stat_bar[1], lvwr_stat_bar[2], lvwr_st_mm, lvwr_stat_mmfail,
		st, lvwr_st_clobber, lvwr_st_late, po, lvwr_st_snaps, level, LVWR_CLUSTER_INVALIDATE, LVWR_STALE_INJECT);
	if (!lvwr_log_at(level, LVWR_LOG_NEED_TYPES))
		return;
	buf[0] = 0;
	for (t = 0; t < 4; t++)
		for (s = 0; s < 16; s++) {
			if (lvwr_st_mm_type[t][s] == 0)
				continue;
			len += sprintf(buf + len, " t%ds%d=%u", t, s, lvwr_st_mm_type[t][s]);
			if (len > 120) {
				diag_printf("lvwr: txd diag: frames by type/subtype:%s\n", buf);
				buf[0] = 0;
				len = 0;
			}
		}
	if (len)
		diag_printf("lvwr: txd diag: frames by type/subtype:%s\n", buf);
}

/* D5: frame types handed to MiniportMMRequest (pData is the 802.11 frame) */
static void lvwr_count_mm(PUCHAR pData, UINT DataLen)
{
	lvwr_st_mm++;
	if (pData != NULL && DataLen > 0)
		lvwr_st_mm_type[(pData[0] >> 2) & 3][pData[0] >> 4]++;
}

/* D2: lines of the frame area where the cached view differs from memory: stale lines of the cluster's
 * previous life (what F1 removes). Runs before F1, so it counts the same with F1 on or off. */
static void lvwr_stale_probe(struct mbuf *m, ULONG len)
{
	volatile UINT32 *c = (volatile UINT32 *)((PUCHAR)m->m_ext.ext_buf + LVWR_LINE0_OFF);
	volatile UINT32 *u = (volatile UINT32 *)CYGARC_UNCACHED_ADDRESS((CYG_ADDRESS)c);
	UINT32 nlines = (LVWR_MM_OFF - LVWR_LINE0_OFF + len + 31) / 32, first = 0, n, lost;

	if (nlines > (m->m_ext.ext_size - LVWR_LINE0_OFF) / 32)
		nlines = (m->m_ext.ext_size - LVWR_LINE0_OFF) / 32;
	n = lvwr_line_diff(c, u, nlines, &first);
	if (n == 0)
		return;
	lvwr_st_stale_lines += n;
	lvwr_st_stale_ev++;
	if (!lvwr_rl_ok(&lvwr_rl_stale, cyg_current_time(), LVWR_MSG_TICKS, &lost))
		return;
	c += first * 8;
	diag_printf("lvwr: stale cache lines in cluster %08x: %u of %u, first at +%u, cached view %08x %08x %08x %08x (%u events not shown)\n",
		(UINT32)CYGARC_PHYSICAL_ADDRESS((CYG_ADDRESS)m->m_ext.ext_buf), n, nlines, LVWR_LINE0_OFF + first * 32,
		c[0], c[1], c[2], c[3], lost);
}

/* D4: the driver wrote 0xa5 through KSEG1 into the frame area when the cluster was freed: has anything
 * changed it since? Whole 32-byte lines point to a write-back of a stale line, other changes to a write
 * into a freed cluster. The stack also legitimately reuses the cluster in between: look at the text. */
static void lvwr_poison_check(struct mbuf *m)
{
	volatile UINT32 *u = (volatile UINT32 *)(CYGARC_UNCACHED_ADDRESS((CYG_ADDRESS)m->m_ext.ext_buf) + LVWR_LINE0_OFF);
	UINT32 first = 0, n, lost;

	if (!lvwr_bit_take(lvwr_poison_map, LVWR_PAGES, lvwr_page(m)))
		return;
	n = lvwr_fill_lines((volatile unsigned char *)u, LVWR_LINES_LEN, LVWR_POISON, &first);
	if (n == 0)
		return;
	lvwr_st_poison++;
	if (!lvwr_rl_ok(&lvwr_rl_poison, cyg_current_time(), LVWR_MSG_TICKS, &lost))
		return;
	u += first * 8;
	diag_printf("lvwr: poison changed in cluster %08x: %u of %u lines, first at +%u, memory %08x %08x %08x %08x (%u events not shown)\n",
		(UINT32)CYGARC_PHYSICAL_ADDRESS((CYG_ADDRESS)m->m_ext.ext_buf), n, LVWR_LINES_LEN / 32,
		LVWR_LINE0_OFF + first * 32, u[0], u[1], u[2], u[3], lost);
}

static void lvwr_poison_set(struct mbuf *m)
{
	volatile UINT32 *u = (volatile UINT32 *)(CYGARC_UNCACHED_ADDRESS((CYG_ADDRESS)m->m_ext.ext_buf) + LVWR_LINE0_OFF);
	UINT32 i;

	for (i = 0; i < LVWR_LINES_LEN / 4; i++)
		u[i] = 0xa5a5a5a5;
	asm volatile ("sync" : : : "memory");
	lvwr_bit_set(lvwr_poison_map, LVWR_PAGES, lvwr_page(m));
}

/* what RTMP_MemPool_AllocEx adds for a cluster, before F1 drops its lines. D2 and D4 only run at level trace:
 * below it nothing is probed and no poison is written (lvwr_mm_free), so the poison map stays empty. */
static void lvwr_cluster_diag(struct mbuf *m, ULONG Length, BOOLEAN Alloc2)
{
	if (!lvwr_log_at(lvwr_txd_log, LVWR_LOG_NEED_PROBE))
		return;
	if (Alloc2) {
		lvwr_stale_probe(m, Length);
		lvwr_poison_check(m);
	} else
		(void)lvwr_bit_take(lvwr_poison_map, LVWR_PAGES, lvwr_page(m));
}

/* D3: the first 16 bytes of the buffer as queued (the TXD words), taken after the frame is complete */
void lvwr_txd_snap(unsigned int ring, unsigned int cell, void *frm, unsigned int hw_len, unsigned int pa)
{
	struct lvwr_snap_ent *s;
	volatile UINT32 *w = (volatile UINT32 *)frm;

	if (ring > NUM_OF_TX_RING || cell >= LVWR_CELLS)
		return;
	s = &lvwr_snap[ring][cell];
	s->txd[0] = w[0];
	s->txd[1] = w[1];
	s->txd[2] = w[2];
	s->txd[3] = w[3];
	s->count = lvwr_count();
	s->tick = cyg_current_time();
	s->pa = pa;
	s->flags = LVWR_SNAP_VALID | ((volatile UCHAR *)frm)[hw_len];
	lvwr_st_snaps++;
}

/* D3: at TX done, before the check of the driver: is the buffer what was queued? */
void lvwr_txd_done(unsigned int ring, unsigned int cell, unsigned int sdptr0)
{
	struct lvwr_snap_ent *s;
	volatile UINT32 *mem, *cv;
	UINT32 now = cyg_current_time(), mask, fc, lost;
	const char *kind;

	lvwr_summary(now);
	if (ring > NUM_OF_TX_RING || cell >= LVWR_CELLS)
		return;
	s = &lvwr_snap[ring][cell];
	if ((s->flags & LVWR_SNAP_VALID) == 0)
		return;
	fc = s->flags & 0xff;
	s->flags = 0;
	if ((UINT32)(now - s->tick) >= LVWR_LATE_TICKS)
		lvwr_st_late++;
	mem = (volatile UINT32 *)CYGARC_UNCACHED_ADDRESS((CYG_ADDRESS)s->pa);
	mask = lvwr_word_mask(s->txd, mem, 4);
	if (mask == 0 && s->pa == sdptr0)
		return;
	lvwr_st_clobber++;
	if (!lvwr_log_at(lvwr_txd_log, LVWR_LOG_NEED_CLOBBER))
		return;
	if (!lvwr_rl_ok(&lvwr_rl_clobber, now, LVWR_MSG_TICKS, &lost))
		return;
	cv = (volatile UINT32 *)CYGARC_CACHED_ADDRESS((CYG_ADDRESS)s->pa);
	if ((fc & 0xfc) == 0x84)
		kind = "BAR";
	else
		kind = (((fc >> 2) & 3) == 0) ? "mgmt" : ((((fc >> 2) & 3) == 1) ? "ctrl" : "data");
	diag_printf("lvwr: TXD clobbered: ring %u cell %u cluster %08x off %03x frame %s (fc %02x) after %u ticks (count +%u), words %x, sdptr0 %s (%u events not shown)\n",
		ring, cell, s->pa & ~0xfffu, s->pa & 0xfffu, kind, fc, (UINT32)(now - s->tick), lvwr_count() - s->count,
		mask, (s->pa == sdptr0) ? "same" : "changed", lost);
	diag_printf("lvwr:   queued %08x %08x %08x %08x\n", s->txd[0], s->txd[1], s->txd[2], s->txd[3]);
	diag_printf("lvwr:   memory %08x %08x %08x %08x\n", mem[0], mem[1], mem[2], mem[3]);
	diag_printf("lvwr:   cached %08x %08x %08x %08x\n", cv[0], cv[1], cv[2], cv[3]);
}

/* "iwpriv ra0 set TxdLog=N": 0 off, 1 error, 2 info, 3 trace. Not saved. "TxdLog=" (empty) shows the level. */
INT Set_TxdLog_Proc(RTMP_ADAPTER *pAd, RTMP_STRING *arg)
{
	unsigned int level = lvwr_txd_log;

	if (!lvwr_log_is_show(arg)) {
		if (!lvwr_log_parse(arg, &level)) {
			diag_printf("lvwr: txd log level unchanged (%u, %s): use TxdLog=0..3, 0 off, 1 error, 2 info, 3 trace\n",
				lvwr_txd_log, lvwr_log_name(lvwr_txd_log));
			return FALSE;
		}
		/* clusters freed while poisoning was off, or before an earlier trace period, must not be checked */
		if (lvwr_log_enters_probe(lvwr_txd_log, level))
			memset(lvwr_poison_map, 0, sizeof(lvwr_poison_map));
		lvwr_txd_log = level;
	}
	diag_printf("lvwr: txd log level %u (%s): 0 off, 1 error, 2 info, 3 trace\n", level, lvwr_log_name(level));
	return TRUE;
}
#endif /* LVWR_TXD_DIAG */

#if LVWR_STALE_INJECT
static UINT32 lvwr_st_inject;

/* D6: what the stack leaves in a cluster, made on purpose: a dirty line of text over the frame area,
 * written through the cached alias and never flushed */
static void lvwr_stale_inject(struct mbuf *m)
{
	volatile UINT32 *c = (volatile UINT32 *)((PUCHAR)m->m_ext.ext_buf + LVWR_LINE0_OFF);
	UINT32 pat[4], i;

	NdisMoveMemory(pat, "{\"name\":\"inject\"", 16);
	for (i = 0; i < LVWR_LINES_LEN / 4; i++)
		c[i] = pat[i & 3];
	lvwr_st_inject++;
}
#endif /* LVWR_STALE_INJECT */

#if LVWR_TXD_DIAG || LVWR_STALE_INJECT
/* A packet of RTMPAllocateNdisPacket2 (frame at offset 2000 of its cluster) is being freed */
static void lvwr_mm_free(PECOS_PKT_BUFFER pPkt)
{
	struct mbuf *m = pPkt->pDataMBuf;

	if (m == NULL || (m->m_flags & M_EXT) == 0 || m->m_ext.ext_size < LVWR_LINE0_OFF + LVWR_LINES_LEN)
		return;
	if ((CYG_ADDRESS)pPkt->pDataPtr != CYGARC_UNCACHED_ADDRESS((CYG_ADDRESS)m->m_ext.ext_buf) + LVWR_MM_OFF)
		return;
#if LVWR_TXD_DIAG
	if (lvwr_log_at(lvwr_txd_log, LVWR_LOG_NEED_PROBE))
		lvwr_poison_set(m);
#endif
#if LVWR_STALE_INJECT
	lvwr_stale_inject(m);
#endif
}
#endif


/* Alloc2: the cluster is for RTMPAllocateNdisPacket2 (frame at offset 2000) */
static PUCHAR RTMP_MemPool_AllocEx (
	IN PRTMP_ADAPTER pAd,
	IN ULONG Length,
	IN INT Type,
	IN BOOLEAN Alloc2)
{
	/* Note: pAd maybe NULL */
    struct mbuf *pMBuf = NULL;

#ifdef ECOS_DEBUG
#ifdef CONFIG_NET_CLUSTER_SIZE_2048
	if(Length > 2048) panic("RTMP_MemPool_Alloc > 2048");
#else
	if(Length > 4096) panic("RTMP_MemPool_Alloc > 4096");
#endif

#endif

	switch (Type)
	{        
		case MemPool_TYPE_Header:
			MGETHDR(pMBuf, M_DONTWAIT, MT_DATA);
			if (pMBuf== NULL)
			{
				//diag_printf("%s %d MGETHDR fail!\n", __FUNCTION__,__LINE__);
				return NULL;
			}
            pMBuf->m_len = 0;
            break;
		case MemPool_TYPE_MBUF:
			MGETHDR(pMBuf, M_DONTWAIT, MT_DATA);                        
			if (pMBuf== NULL)
			{
				//diag_printf("%s %d MGETHDR fail!\n", __FUNCTION__,__LINE__);
				return NULL;
			}	
			MCLGET(pMBuf, M_DONTWAIT);
			if ((pMBuf->m_flags & M_EXT) == 0)
            {
				m_freem(pMBuf);
				//diag_printf("%s %d MCLGET fail!\n", __FUNCTION__,__LINE__);
                return NULL;
            }
#if LVWR_TXD_DIAG
			lvwr_cluster_diag(pMBuf, Length, Alloc2);
#endif
#if LVWR_CLUSTER_INVALIDATE
			/* LV-WR01M: the driver writes this cluster through the uncached alias, while the stack leaves
			 * dirty lines in it (written through the cached one, freed without a cache operation): their
			 * write-back would overwrite the frame, the TXD words first. Invalidate only, never flush. */
			HAL_DCACHE_INVALIDATE(pMBuf->m_ext.ext_buf, pMBuf->m_ext.ext_size);
			asm volatile ("sync" : : : "memory");
#endif
            pMBuf->m_len = 0;
            break;
        default:
	        diag_printf(("%s: Unknown Type %d\n", __FUNCTION__, Type));
    		break;
	}

	if (pMBuf != NULL)
		MEM_DBG_PKT_ALLOC_INC(pAd);

    return (PUCHAR)pMBuf;
}

PUCHAR RTMP_MemPool_Alloc (
	IN PRTMP_ADAPTER pAd,
	IN ULONG Length,
	IN INT Type)
{
	return RTMP_MemPool_AllocEx(pAd, Length, Type, FALSE);
}

VOID RTMP_MemPool_Free (
	IN PRTMP_ADAPTER pAd,
	IN PUCHAR pBuffer,
	IN INT Type)
{
	/* Note: pAd maybe NULL */

	if (pBuffer == NULL)
	{
		DBGPRINT_ERR(("%s: Error buffer pointer \n", __FUNCTION__));
       	goto exit;
	}

	switch (Type)
	{
        case MemPool_TYPE_Header:
            m_freem(pBuffer);
			MEM_DBG_PKT_FREE_INC(pAd);
            break;
        case MemPool_TYPE_MBUF:
            m_freem(pBuffer);
			MEM_DBG_PKT_FREE_INC(pAd);
            break;
        default:
	        DBGPRINT_ERR(("%s: Unknown Type %d\n", __FUNCTION__, Type));
            break;
    }
    
exit:
	return;
}

#ifdef CONFIG_NET_CLUSTER_GROUP2
extern  struct	mbstat mbstat_4k;
extern  union	mcluster_4k *mclfree_4k;

PUCHAR RTMP_MemPool_Alloc_4k (
	IN PRTMP_ADAPTER pAd,
	IN ULONG Length,
	IN INT Type)
{
	/* Note: pAd maybe NULL */
    struct mbuf *pMBuf = NULL;

#ifdef ECOS_DEBUG
/*
#ifdef CONFIG_NET_CLUSTER_SIZE_2048
	if(Length > 2048) panic("RTMP_MemPool_Alloc > 2048");
#else
*/
	if(Length > NET_CLUSTER_GROUP2_SIZE) panic("RTMP_MemPool_Alloc > NET_CLUSTER_GROUP2_SIZE");
//#endif

#endif

	switch (Type)
	{        
		case MemPool_TYPE_Header:
			MGETHDR(pMBuf, M_DONTWAIT, MT_DATA);
			if (pMBuf== NULL)
			{
				//diag_printf("%s %d MGETHDR fail!\n", __FUNCTION__,__LINE__);
				return NULL;
			}
            pMBuf->m_len = 0;
            break;
		case MemPool_TYPE_MBUF:
			MGETHDR(pMBuf, M_DONTWAIT, MT_DATA);                        
			if (pMBuf== NULL)
			{
				//diag_printf("%s %d MGETHDR fail!\n", __FUNCTION__,__LINE__);
				return NULL;
			}	
			MCLGET_4k(pMBuf, M_DONTWAIT);
			if ((pMBuf->m_flags & M_EXT) == 0)
            {
				m_freem_4k(pMBuf);
				//diag_printf("%s %d MCLGET fail!\n", __FUNCTION__,__LINE__);
                return NULL;
            }
            pMBuf->m_len = 0;
            break;
        default:
	        diag_printf(("%s: Unknown Type %d\n", __FUNCTION__, Type));
    		break;
	}

	if (pMBuf != NULL)
		MEM_DBG_PKT_ALLOC_INC(pAd);

    return (PUCHAR)pMBuf;
}

VOID RTMP_MemPool_Free_4k(
	IN PRTMP_ADAPTER pAd,
	IN PUCHAR pBuffer,
	IN INT Type)
{
	/* Note: pAd maybe NULL */

	if (pBuffer == NULL)
	{
		DBGPRINT_ERR(("%s: Error buffer pointer \n", __FUNCTION__));
       	goto exit;
	}

	switch (Type)
	{
        case MemPool_TYPE_Header:
            m_freem_4k(pBuffer);
			MEM_DBG_PKT_FREE_INC(pAd);
            break;
        case MemPool_TYPE_MBUF:
            m_freem_4k(pBuffer);
			MEM_DBG_PKT_FREE_INC(pAd);
            break;
        default:
	        DBGPRINT_ERR(("%s: Unknown Type %d\n", __FUNCTION__, Type));
            break;
    }
    
exit:
	return;
}

#endif


#define DescMBuf_SIZE (NUM_OF_TX_RING*3)

/* LV-WR01M: on whole 32-byte cache lines (the sizes are multiples of 32). The
 * driver uses these buffers through uncached addresses; unaligned, their first and
 * last line was shared with ordinary variables (DescMBuf_Index, error_cnt, ...),
 * and writing one of those back from the cache overwrote the bytes of the
 * descriptors in that line with an old copy: the DMA then finds a bad descriptor
 * (TxCoherent). Where they landed changed with every build. */
static char DescMBuf[DescMBuf_SIZE][MGMT_RING_SIZE * TXD_SIZE] __attribute__((aligned(32)));
//comment: should be care about MGMT_RING_SIZE/TX_RING_SIZE/RX_RING_SIZE value. set the biggest.
/* each area is flushed on its own before use: it must not share a cache line with the next one */
typedef char lvwr_desc_size_check[(sizeof(DescMBuf[0]) % 32) ? -1 : 1];

static INT DescMBuf_Index = 0;

/* Function for Tx/Rx/Mgmt Desc Memory allocation. */
void RtmpAllocDescBuf(
	IN PPCI_DEV pPciDev,
	IN UINT Index,
	IN ULONG Length,
	IN BOOLEAN Cached,
	OUT VOID **VirtualAddress,
	OUT PNDIS_PHYSICAL_ADDRESS PhysicalAddress)
{
	if(Length > MGMT_RING_SIZE * TXD_SIZE)	//comment: should be care about MGMT_RING_SIZE/TX_RING_SIZE/RX_RING_SIZE value. set the biggest.
		panic("RtmpAllocDescBuf Length over TX_RING_SIZE * TXD_SIZE");

	/* hal_zero_bss cleared the area through the cache: a dirty line written back later would
	 * overwrite what is from now on written through the uncached address (as if_ra305x.c does) */
	HAL_DCACHE_FLUSH(&DescMBuf[DescMBuf_Index][0], sizeof(DescMBuf[0]));
	asm volatile ("sync" : : : "memory");
	
	if (Cached)
		//*VirtualAddress = (PVOID) CYGARC_CACHED_ADDRESS(&DescMBuf[DescMBuf_Index][0]);
		*VirtualAddress = (PVOID) CYGARC_UNCACHED_ADDRESS(&DescMBuf[DescMBuf_Index][0]);
	else
		*VirtualAddress = (PVOID) CYGARC_UNCACHED_ADDRESS(&DescMBuf[DescMBuf_Index][0]);

    DescMBuf_Index++;
    if (DescMBuf_Index == DescMBuf_SIZE)
    {
    	//diag_printf("%s Error! FirstTxBuffer is not enough\n",__FUNCTION__);
		panic("Error! RtmpAllocDescBuf is not enough\n");
        //FirstTx_Index = 0;		
    }	
	*PhysicalAddress = (NDIS_PHYSICAL_ADDRESS) CYGARC_PHYSICAL_ADDRESS(*VirtualAddress);	
}


/* Function for free allocated Desc Memory. */
void RtmpFreeDescBuf(
	IN	PPCI_DEV	pPciDev,
	IN	ULONG	Length,
	IN	PVOID	VirtualAddress,
	IN	NDIS_PHYSICAL_ADDRESS PhysicalAddress)
{

}


/*EddyTODO */
/* Function for TxData DMA Memory allocation. */

#define NUM_OF_FirstTxBuffer (NUM_OF_TX_RING+1+1)	//NUM_OF_FirstTxBuffer means NUM_OF_TX_RING + 1 for BMC queue use +1 for reduce.

/* LV-WR01M: whole cache lines, as DescMBuf */
static char FirstTx_SIZE[NUM_OF_FirstTxBuffer][TX_RING_SIZE * TX_DMA_1ST_BUFFER_SIZE] __attribute__((aligned(32)));
typedef char lvwr_first_tx_size_check[(sizeof(FirstTx_SIZE[0]) % 32) ? -1 : 1];
static INT FirstTx_Index = 0;
void RTMP_AllocateFirstTxBuffer(
	IN	PPCI_DEV pPciDev,
	IN	UINT	Index,
	IN	ULONG	Length,
	IN	BOOLEAN	Cached,
	OUT	PVOID	*VirtualAddress,
	OUT	PNDIS_PHYSICAL_ADDRESS PhysicalAddress)
{
	/* as in RtmpAllocDescBuf */
	HAL_DCACHE_FLUSH(&FirstTx_SIZE[FirstTx_Index][0], sizeof(FirstTx_SIZE[0]));
	asm volatile ("sync" : : : "memory");

	if (Cached)
		//*VirtualAddress = (PVOID) CYGARC_CACHED_ADDRESS(&FirstTx_SIZE[FirstTx_Index][0]);
		*VirtualAddress = (PVOID) CYGARC_UNCACHED_ADDRESS(&FirstTx_SIZE[FirstTx_Index][0]);
	else
		*VirtualAddress = (PVOID) CYGARC_UNCACHED_ADDRESS(&FirstTx_SIZE[FirstTx_Index][0]);

    FirstTx_Index++;
    if (FirstTx_Index == NUM_OF_FirstTxBuffer)
    {
    	//diag_printf("%s Error! FirstTxBuffer is not enough\n",__FUNCTION__);
		panic("Error! FirstTxBuffer is not enough\n");
        //FirstTx_Index = 0;		
    }	
	*PhysicalAddress = (NDIS_PHYSICAL_ADDRESS) CYGARC_PHYSICAL_ADDRESS(*VirtualAddress);
}


void RTMP_FreeFirstTxBuffer(
	IN	PPCI_DEV				pPciDev,
	IN	ULONG	Length,
	IN	BOOLEAN	Cached,
	IN	PVOID	VirtualAddress,
	IN	NDIS_PHYSICAL_ADDRESS PhysicalAddress)
{
	//FirstTx_Index = 0;
}

PECOS_PKT_BUFFER RTMP_AllocatePacketHeader (
	IN	PRTMP_ADAPTER pAd)
{
    PECOS_PKT_BUFFER pPacket;
    struct mbuf     *pMBuf;

	pMBuf = (struct mbuf *)RTMP_MemPool_Alloc(pAd, sizeof(ECOS_PKT_BUFFER), MemPool_TYPE_Header);
	if (pMBuf == NULL)
		return NULL;
	pPacket = (PECOS_PKT_BUFFER) pMBuf->m_data;
	if (pPacket != NULL)
	{
        NdisZeroMemory(pPacket, sizeof(ECOS_PKT_BUFFER));
		pPacket->pHeaderMBuf = pMBuf;
	}

    return pPacket;
}


/*
 * FUNCTION: Allocate a packet buffer for DMA
 * ARGUMENTS:
 *     AdapterHandle:  AdapterHandle
 *     Length:  Number of bytes to allocate
 *     Cached:  Whether or not the memory can be cached
 *     VirtualAddress:  Pointer to memory is returned here
 *     PhysicalAddress:  Physical address corresponding to virtual address
 * Notes:
 *     Cached is ignored: always cached memory
 */

PNDIS_PACKET RTMP_AllocateRxPacketBuffer(
	IN	VOID					*pReserved,
	IN	VOID					*pPciDev,
	IN	ULONG	Length,
	IN	BOOLEAN	Cached,
	OUT	PVOID	*VirtualAddress,
	OUT	PNDIS_PHYSICAL_ADDRESS PhysicalAddress)
{
    PRTMP_ADAPTER	 pAd = (PRTMP_ADAPTER)pReserved;
    PECOS_PKT_BUFFER pPacket;

#ifdef ECOS_DEBUG
#ifdef CONFIG_NET_CLUSTER_SIZE_2048
	if(Length > (2048-BUFFER_HEAD_RESVERD))
	{
		panic("RTMP_AllocateRxPacketBuffer:Length over cluster size 2048!\n");
	}
#else
	if(Length > (4096-BUFFER_HEAD_RESVERD))
	{
		panic("RTMP_AllocateRxPacketBuffer:Length over cluster size 4096!\n");
    }
#endif
#endif

	pPacket = RTMP_AllocatePacketHeader(pReserved);
	if (pPacket == NULL)
	{
		MTWF_LOG(DBG_CAT_ALL, DBG_SUBCAT_ALL, DBG_LVL_WARN,("%s: Can't allocate packet structure\n"
		, __FUNCTION__));
        goto err;
    }

#ifdef DOT11_N_SUPPORT	//sht:comment,todo: check this define flag can remove.
    if ((mbstat.m_clfree == 0) && (pAd->ContinueMemAllocFailCount > 5))
    {
		pAd->ContinueMemAllocFailCount = 0;
        BaReOrderingBufferMaintain(pAd);
    }
#endif /* DOT11_N_SUPPORT */

    pPacket->pDataMBuf = (struct mbuf *)RTMP_MemPool_Alloc(pReserved, Length, MemPool_TYPE_MBUF);
	if (pPacket->pDataMBuf == NULL)
	{
		MTWF_LOG(DBG_CAT_ALL, DBG_SUBCAT_ALL, DBG_LVL_WARN, ("%s: Can't allocate buffer from memory pool\n"
		, __FUNCTION__));
#ifdef DOT11_N_SUPPORT
                pAd->ContinueMemAllocFailCount++;
#endif /* DOT11_N_SUPPORT */
        goto release_pkt_header;
    }

    HAL_DCACHE_INVALIDATE(mtod(pPacket->pDataMBuf, PUCHAR), Length);
	if(Cached)
        //pPacket->pDataPtr = (PUCHAR) CYGARC_CACHED_ADDRESS(mtod(pPacket->pDataMBuf, PUCHAR));
		pPacket->pDataPtr = (PUCHAR) CYGARC_UNCACHED_ADDRESS(mtod(pPacket->pDataMBuf, PUCHAR));
	else
		pPacket->pDataPtr = (PUCHAR) CYGARC_UNCACHED_ADDRESS(mtod(pPacket->pDataMBuf, PUCHAR));
    NdisZeroMemory(pPacket->pDataPtr, BUFFER_HEAD_RESVERD);
    pPacket->pDataPtr += BUFFER_HEAD_RESVERD;
    pPacket->MemPoolType = MemPool_TYPE_MBUF;
    pPacket->pktLen = 0;

	*VirtualAddress = (PVOID) GET_OS_PKT_DATAPTR(pPacket);	
   	*PhysicalAddress = (NDIS_PHYSICAL_ADDRESS) CYGARC_PHYSICAL_ADDRESS(*VirtualAddress);

    return (PNDIS_PACKET) pPacket;
    
release_pkt_header:
	RTMP_MemPool_Free(pReserved, (PUCHAR) pPacket->pHeaderMBuf, MemPool_TYPE_Header);
err:
    *VirtualAddress = (PVOID) NULL;
    *PhysicalAddress = (NDIS_PHYSICAL_ADDRESS) NULL;
    return NULL;
}

NDIS_STATUS RTMP_AllocateNdisPacket_AppandMbuf(
	IN	PRTMP_ADAPTER	pAd,
	OUT PNDIS_PACKET   *ppPacket,
	IN	struct mbuf    *pMBuf)
{
	PECOS_PKT_BUFFER	pPacket = NULL;

	if (pMBuf == NULL)
	{
		DBGPRINT_ERR(("%s: pMBuf is NULL\n"
		, __FUNCTION__));
        *ppPacket = NULL;
        return NDIS_STATUS_FAILURE;        
    }

	pPacket = RTMP_AllocatePacketHeader(pAd);
	if (pPacket == NULL)
	{
		*ppPacket = NULL;
		MTWF_LOG(DBG_CAT_ALL, DBG_SUBCAT_ALL, DBG_LVL_WARN, ("RTMP_AllocateNdisPacket_AppandMbuf Fail\n"));
		return NDIS_STATUS_FAILURE;
	}

	MEM_DBG_PKT_ALLOC_INC(pAd);
    HAL_DCACHE_FLUSH(mtod(pMBuf, PUCHAR), pMBuf->m_len);    
    pPacket->pDataMBuf = pMBuf;
    pPacket->pDataPtr = (PUCHAR) CYGARC_UNCACHED_ADDRESS(mtod(pPacket->pDataMBuf, PUCHAR));
    pPacket->MemPoolType = MemPool_TYPE_MBUF;
	pPacket->pktLen = pMBuf->m_len;
	pPacket->net_dev = pAd->net_dev;

/*
#ifdef ECOS_DEBUG
	diag_printf("---%s---\n",__FUNCTION__);
#endif
*/
	*ppPacket = (PNDIS_PACKET) pPacket;
	return NDIS_STATUS_SUCCESS;
}


/* The allocated NDIS PACKET must be freed via RTMPFreeNdisPacket() for TX */
NDIS_STATUS RTMPAllocateNdisPacket(
	IN	VOID			*pAdSrc,
	OUT PNDIS_PACKET	*ppPacket,
	IN	PUCHAR			pHeader,
	IN	UINT			HeaderLen,
	IN	PUCHAR			pData,
	IN	UINT			DataLen)
{
	PRTMP_ADAPTER		pAd = (PRTMP_ADAPTER)pAdSrc;
	PECOS_PKT_BUFFER	pPacket = NULL;

	pPacket = RTMP_AllocatePacketHeader(pAd);
	if (pPacket == NULL)
	{
		*ppPacket = NULL;
		MTWF_LOG(DBG_CAT_ALL, DBG_SUBCAT_ALL, DBG_LVL_WARN, ("RTMPAllocateNdisPacket Fail\n"));
		return NDIS_STATUS_FAILURE;
	}
#ifdef ECOS_DEBUG
#ifdef CONFIG_NET_CLUSTER_SIZE_2048
		if((HeaderLen + DataLen  + LEN_CCMP_HDR + LEN_CCMP_MIC) > (2048-BUFFER_HEAD_RESVERD))
		{
			panic("RTMPAllocateNdisPacket:Length over cluster size 2048!\n");
		}
#else
		if((HeaderLen + DataLen  + LEN_CCMP_HDR + LEN_CCMP_MIC) > (4096-BUFFER_HEAD_RESVERD))
		{
			panic("RTMPAllocateNdisPacket:Length over cluster size 4096!\n");
		}
#endif
#endif

	// 1. Allocate a packet /* TODO:add LEN_CCMP_HDR + LEN_CCMP_MIC for PMF*/
	pPacket->pDataMBuf = (struct mbuf *)RTMP_MemPool_Alloc(pAd, (HeaderLen + DataLen  + LEN_CCMP_HDR + LEN_CCMP_MIC), MemPool_TYPE_MBUF);
	if (pPacket->pDataMBuf == NULL)
	{
		MTWF_LOG(DBG_CAT_ALL, DBG_SUBCAT_ALL, DBG_LVL_WARN, ("%s: Can't allocate buffer from memory pool\n"
		, __FUNCTION__));
                *ppPacket = NULL;
		RTMP_MemPool_Free(pAd, pPacket->pHeaderMBuf, MemPool_TYPE_Header);
                return NDIS_STATUS_FAILURE;        
        }

    HAL_DCACHE_INVALIDATE(mtod(pPacket->pDataMBuf, PUCHAR), (HeaderLen + DataLen)); 
        pPacket->pDataPtr = (PUCHAR) CYGARC_UNCACHED_ADDRESS(mtod(pPacket->pDataMBuf, PUCHAR));  
        NdisZeroMemory(pPacket->pDataPtr, BUFFER_HEAD_RESVERD);
        pPacket->pDataPtr += BUFFER_HEAD_RESVERD;
        pPacket->MemPoolType = MemPool_TYPE_MBUF;
	pPacket->pktLen = 0;
	pPacket->net_dev = pAd->net_dev;

	if ((pHeader != NULL) && (HeaderLen > 0))
		NdisMoveMemory(GET_OS_PKT_DATAPTR(pPacket), pHeader, HeaderLen);

	if ((pData != NULL) && (DataLen > 0))
		NdisMoveMemory(GET_OS_PKT_DATAPTR(pPacket) + HeaderLen, pData, DataLen);

        if (pData != NULL) {
                GET_OS_PKT_LEN(pPacket) = (HeaderLen + DataLen);
                pPacket->pDataMBuf->m_len = GET_OS_PKT_LEN(pPacket);
        }
	MTWF_LOG(DBG_CAT_ALL, DBG_SUBCAT_ALL, DBG_LVL_INFO, ("%s : pPacket = %p, len = %d\n", 
				__FUNCTION__, pPacket, (HeaderLen + DataLen)));
	*ppPacket = (PNDIS_PACKET) pPacket;
        
	return NDIS_STATUS_SUCCESS;
}

/* The allocated NDIS PACKET must be freed via RTMPFreeNdisPacket() for TX */
NDIS_STATUS RTMPAllocateNdisPacket2(
	IN	VOID			*pAdSrc,
	OUT PNDIS_PACKET	*ppPacket,
	IN	PUCHAR			pHeader,
	IN	UINT			HeaderLen,
	IN	PUCHAR			pData,
	IN	UINT			DataLen)
{
	PRTMP_ADAPTER		pAd = (PRTMP_ADAPTER)pAdSrc;
	PECOS_PKT_BUFFER	pPacket = NULL;

	pPacket = RTMP_AllocatePacketHeader(pAd);
	if (pPacket == NULL)
	{
		*ppPacket = NULL;
		DBGPRINT(RT_DEBUG_WARN, ("RTMPAllocateNdisPacket Fail\n"));
		return NDIS_STATUS_FAILURE;
	}

#if LVWR_TXD_DIAG
	lvwr_count_mm(pData, DataLen);
#endif

	// 1. Allocate a packet /* TODO:add LEN_CCMP_HDR + LEN_CCMP_MIC for PMF*/
	pPacket->pDataMBuf = (struct mbuf *)RTMP_MemPool_AllocEx(pAd, (HeaderLen + DataLen  + LEN_CCMP_HDR + LEN_CCMP_MIC), MemPool_TYPE_MBUF, TRUE);
	if (pPacket->pDataMBuf == NULL)
	{
		LVWR_STAT_MMFAIL();
		DBGPRINT(RT_DEBUG_WARN, ("%s: Can't allocate buffer from memory pool\n"
		, __FUNCTION__));
                *ppPacket = NULL;
		RTMP_MemPool_Free(pAd, pPacket->pHeaderMBuf, MemPool_TYPE_Header);
                return NDIS_STATUS_FAILURE;        
        }

    HAL_DCACHE_INVALIDATE(mtod(pPacket->pDataMBuf, PUCHAR), (HeaderLen + DataLen)); 
        pPacket->pDataPtr = (PUCHAR) CYGARC_UNCACHED_ADDRESS(mtod(pPacket->pDataMBuf, PUCHAR));  
        NdisZeroMemory(pPacket->pDataPtr, BUFFER_HEAD_RESVERD);
#ifdef CONFIG_NET_CLUSTER_SIZE_2048
        pPacket->pDataPtr += 8;
#else
	    pPacket->pDataPtr += 2000;
#endif
        pPacket->MemPoolType = MemPool_TYPE_MBUF;
	pPacket->pktLen = 0;
	pPacket->net_dev = pAd->net_dev;

	if ((pHeader != NULL) && (HeaderLen > 0))
		NdisMoveMemory(GET_OS_PKT_DATAPTR(pPacket), pHeader, HeaderLen);

	if ((pData != NULL) && (DataLen > 0))
		NdisMoveMemory(GET_OS_PKT_DATAPTR(pPacket) + HeaderLen, pData, DataLen);

        if (pData != NULL) {
                GET_OS_PKT_LEN(pPacket) = (HeaderLen + DataLen);
                pPacket->pDataMBuf->m_len = GET_OS_PKT_LEN(pPacket);
        }
	DBGPRINT(RT_DEBUG_INFO, ("%s : pPacket = %p, len = %d\n", 
				__FUNCTION__, pPacket, (HeaderLen + DataLen)));
	*ppPacket = (PNDIS_PACKET) pPacket;
        
	return NDIS_STATUS_SUCCESS;
}

#ifdef CONFIG_NET_CLUSTER_GROUP2

/* The allocated NDIS PACKET must be freed via RTMPFreeNdisPacket() for TX */
NDIS_STATUS RTMPAllocateNdisPacket_4k(
	IN	VOID			*pAdSrc,
	OUT PNDIS_PACKET	*ppPacket,
	IN	PUCHAR			pHeader,
	IN	UINT			HeaderLen,
	IN	PUCHAR			pData,
	IN	UINT			DataLen)
{
	PRTMP_ADAPTER		pAd = (PRTMP_ADAPTER)pAdSrc;
	PECOS_PKT_BUFFER	pPacket = NULL;

	pPacket = RTMP_AllocatePacketHeader(pAd);
	if (pPacket == NULL)
	{
		*ppPacket = NULL;
		DBGPRINT(RT_DEBUG_WARN, ("RTMPAllocateNdisPacket Fail\n"));
		return NDIS_STATUS_FAILURE;
	}

	// 1. Allocate a packet /* TODO:add LEN_CCMP_HDR + LEN_CCMP_MIC for PMF*/
	pPacket->pDataMBuf = (struct mbuf *)RTMP_MemPool_Alloc_4k(pAd, (HeaderLen + DataLen  + LEN_CCMP_HDR + LEN_CCMP_MIC), MemPool_TYPE_MBUF);
	if (pPacket->pDataMBuf == NULL)
	{
		DBGPRINT(RT_DEBUG_WARN, ("%s: Can't allocate buffer from memory pool\n"
		, __FUNCTION__));
                *ppPacket = NULL;
		RTMP_MemPool_Free(pAd, pPacket->pHeaderMBuf, MemPool_TYPE_Header);
                return NDIS_STATUS_FAILURE;        
        }

    	HAL_DCACHE_INVALIDATE(mtod(pPacket->pDataMBuf, PUCHAR), (HeaderLen + DataLen)); 
        pPacket->pDataPtr = (PUCHAR) CYGARC_UNCACHED_ADDRESS(mtod(pPacket->pDataMBuf, PUCHAR));  
        NdisZeroMemory(pPacket->pDataPtr, BUFFER_HEAD_RESVERD);
		//add flag for 4k cluster usage:offset 8 location set 0x7628ffff
		*(UINT32 *)(pPacket->pDataPtr + 8) = 0x7628ffff;	
		//diag_printf("allocate 4k*****>>>>\n");
	    pPacket->pDataPtr += BUFFER_HEAD_RESVERD;//2000;

        pPacket->MemPoolType = MemPool_TYPE_MBUF;
		pPacket->pktLen = 0;
		pPacket->net_dev = pAd->net_dev;

	if ((pHeader != NULL) && (HeaderLen > 0))
		NdisMoveMemory(GET_OS_PKT_DATAPTR(pPacket), pHeader, HeaderLen);

	if ((pData != NULL) && (DataLen > 0))
		NdisMoveMemory(GET_OS_PKT_DATAPTR(pPacket) + HeaderLen, pData, DataLen);

    if (pData != NULL) {
            GET_OS_PKT_LEN(pPacket) = (HeaderLen + DataLen);
            pPacket->pDataMBuf->m_len = GET_OS_PKT_LEN(pPacket);
    }
	
	DBGPRINT(RT_DEBUG_INFO, ("%s : pPacket = %p, len = %d\n", 
				__FUNCTION__, pPacket, (HeaderLen + DataLen)));
	*ppPacket = (PNDIS_PACKET) pPacket;
        
	return NDIS_STATUS_SUCCESS;
}
#endif

/*
  ========================================================================
  Description:
	This routine frees a miniport internally allocated NDIS_PACKET and its
	corresponding NDIS_BUFFER and allocated memory.
  ========================================================================
*/
VOID RTMPFreeNdisPacket(
	IN VOID 		*pAd,
	IN PNDIS_PACKET  pPacket)
{
	PECOS_PKT_BUFFER pPkt;
	static int error_cnt=0;

	if (pPacket != NULL)
	{
        pPkt = (PECOS_PKT_BUFFER) pPacket;
       	switch (pPkt->MemPoolType)
       	{
            case MemPool_TYPE_MBUF:
                if (pPkt->pDataMBuf != NULL)
                {
#if LVWR_TXD_DIAG || LVWR_STALE_INJECT
					lvwr_mm_free(pPkt);
#endif
#ifdef CONFIG_NET_CLUSTER_GROUP2
                	if((*(UINT32 *)(pPkt->pDataMBuf->m_ext.ext_buf + 8) == 0x7628ffff) && (pPkt->pDataMBuf->m_ext.ext_size == NET_CLUSTER_GROUP2_SIZE))
                    	{RTMP_MemPool_Free_4k(pAd, (PUCHAR) pPkt->pDataMBuf, pPkt->MemPoolType);/*diag_printf("free 4k*****<<<<\n");*/}
					else
#endif						
                		RTMP_MemPool_Free(pAd, (PUCHAR) pPkt->pDataMBuf, pPkt->MemPoolType);
                }
				if (pPkt->pHeaderMBuf != NULL)
                    RTMP_MemPool_Free(pAd, (PUCHAR) pPkt->pHeaderMBuf, MemPool_TYPE_Header);
                pPacket = NULL;            
                break;
            default:
				diag_printf("\n*****************ZIQIANG.YU***************************\n");
				diag_printf("[%s]:this is not correct\n",__FUNCTION__);
				diag_printf("pPacket=%p\n pPkt->pDataMBuf=%p\n pPkt->pHeaderMBuf=%p pPkt->MemPoolType=%d\n",
				pPacket,pPkt->pDataMBuf,pPkt->pHeaderMBuf,pPkt->MemPoolType	);
				error_cnt++;
				diag_printf("error_cnt =%d\n",error_cnt);
				diag_printf("*************************************************\n");
                //kfree(pPkt);				
				//diag_printf("%s:Free successful\n",__FUNCTION__);
                break;
        }
    }
    else
        MTWF_LOG(DBG_CAT_ALL, DBG_SUBCAT_ALL, DBG_LVL_ERROR, ("%s: Packet is  NULL\n", __FUNCTION__));    
}

PNDIS_PACKET RtmpOSNetPktAlloc(
	IN VOID 		*pAdSrc,
	IN int size)
{
	PRTMP_ADAPTER pAd = (PRTMP_ADAPTER)pAdSrc;
    PECOS_PKT_BUFFER        pPacket;
	PVOID					AllocVa;
	NDIS_PHYSICAL_ADDRESS	AllocPa;

    pPacket = (PECOS_PKT_BUFFER) RTMP_AllocateRxPacketBuffer(pAd, ((POS_COOKIE)(pAd->OS_Cookie))->pci_dev, size, FALSE, &AllocVa, &AllocPa);
    return (PNDIS_PACKET) pPacket;    
}

PNDIS_PACKET RTMP_AllocateFragPacketBuffer(
	IN VOID 		*pAdSrc,
	IN	ULONG	Length)
{
	PRTMP_ADAPTER pAd = (PRTMP_ADAPTER)pAdSrc;
    PECOS_PKT_BUFFER        pPacket;
	PVOID					AllocVa;
	NDIS_PHYSICAL_ADDRESS	AllocPa;

    pPacket = (PECOS_PKT_BUFFER) RTMP_AllocateRxPacketBuffer(pAd, ((POS_COOKIE)(pAd->OS_Cookie))->pci_dev, Length, FALSE, &AllocVa, &AllocPa);
    return (PNDIS_PACKET) pPacket;
}

VOID build_tx_packet(
	IN	PRTMP_ADAPTER	pAd,
	IN	PNDIS_PACKET	pPacket,
	IN	PUCHAR	pFrame,
	IN	ULONG	FrameLen)
{
	PECOS_PKT_BUFFER	pPkt;

	ASSERT(pPacket);
    pPkt = (PECOS_PKT_BUFFER) pPacket;
    if (FrameLen > 0) {
    	NdisMoveMemory(GET_OS_PKT_DATAPTR(pPkt), pFrame, FrameLen);
    	GET_OS_PKT_TOTAL_LEN(pPkt) += FrameLen;
    }
}


void * skb_put(PECOS_PKT_BUFFER skb, INT len)
{
	PUCHAR p;

	ASSERT(skb);
	p = GET_OS_PKT_DATATAIL(skb);
	GET_OS_PKT_LEN(skb) += len;
	
	return p;
}

void * skb_pull(PECOS_PKT_BUFFER skb, INT len)
{
	ASSERT(skb);
	
	GET_OS_PKT_DATAPTR(skb) += len;
	GET_OS_PKT_LEN(skb) -= len;
		
	return GET_OS_PKT_DATAPTR(skb);

}

void * skb_trim(PECOS_PKT_BUFFER skb, INT newlen)
{
	ASSERT(skb);
	
	//GET_OS_PKT_DATAPTR(skb) += len;
	GET_OS_PKT_LEN(skb) = newlen;
		
	return GET_OS_PKT_DATAPTR(skb);

}


INT skb_headroom(PECOS_PKT_BUFFER skb)
{
	INT headroom=0;
	struct mbuf *pMBuf = NULL;
	PUCHAR pDataPtr = NULL;
	ASSERT(skb);
	pMBuf = RTPKT_TO_OSPKT(skb)->pDataMBuf;
	pDataPtr = (PUCHAR) CYGARC_CACHED_ADDRESS(GET_OS_PKT_DATAPTR(skb));
	//diag_printf("dataptr:%x %x,m_data:%x,ext_buf:%x\n", GET_OS_PKT_DATAPTR(skb), pDataPtr, pMBuf->m_data, pMBuf->m_ext.ext_buf);
	if (pMBuf->m_flags & M_EXT)
		headroom = (caddr_t)(pDataPtr) - (pMBuf->m_ext.ext_buf);
	else
		diag_printf("skb has not ext buf\n");
		
	return headroom;
}


void * skb_push(PECOS_PKT_BUFFER skb, INT len)
{
	ASSERT(skb);

	GET_OS_PKT_DATAPTR(skb) -= len;
	GET_OS_PKT_LEN(skb) += len;
		
	return GET_OS_PKT_DATAPTR(skb);
}

void * skb_reserve(PECOS_PKT_BUFFER skb, INT len)
{
	ASSERT(skb);
    
	GET_OS_PKT_DATAPTR(skb) += len;
	GET_OS_PKT_LEN(skb) -= len;
    if (GET_OS_PKT_LEN(skb) < 0)
        GET_OS_PKT_LEN(skb) = 0;
		
	return GET_OS_PKT_DATAPTR(skb);
}


PNDIS_PACKET skb_copy(PNDIS_PACKET pSrcPkt, INT flags)
{
    PRTMP_ADAPTER           pAd = NULL;
    PNET_DEV                pNetDev = NULL;
	POS_COOKIE			    pOSCookie = NULL;
    PECOS_PKT_BUFFER        pPacket = NULL;
    PECOS_PKT_BUFFER        pNewPacket = NULL;
	PVOID					AllocVa;
	NDIS_PHYSICAL_ADDRESS	AllocPa;
    NDIS_STATUS             Status;

    pPacket = (PECOS_PKT_BUFFER) pSrcPkt;
    if (pPacket == NULL) {
        MTWF_LOG(DBG_CAT_ALL, DBG_SUBCAT_ALL, DBG_LVL_ERROR, ("%s: pSrcPkt is NULL\n", __FUNCTION__));
        goto err;
    }

	pNetDev = GET_OS_PKT_NETDEV(pPacket);
    if (pNetDev == NULL) {
        MTWF_LOG(DBG_CAT_ALL, DBG_SUBCAT_ALL, DBG_LVL_ERROR, ("%s: pNetDev is NULL\n", __FUNCTION__));
        goto err;
	}

	pAd = (PRTMP_ADAPTER) RtmpOsGetNetDevPriv(GET_OS_PKT_NETDEV(pPacket));
    if (pAd == NULL) {
        MTWF_LOG(DBG_CAT_ALL, DBG_SUBCAT_ALL, DBG_LVL_ERROR, ("%s: pAd is NULL\n", __FUNCTION__));
        goto err;
	}
	pOSCookie = (POS_COOKIE) pAd->OS_Cookie;

	pNewPacket = (PECOS_PKT_BUFFER) RTMP_AllocateRxPacketBuffer(pAd, pPacket->net_dev, RX_BUFFER_AGGRESIZE, FALSE, &AllocVa, &AllocPa);
	
    if (pNewPacket != NULL) {
        pNewPacket->net_dev = pPacket->net_dev;
        pNewPacket->pktLen = pPacket->pktLen;
        NdisCopyMemory(pNewPacket->cb, pPacket->cb, 48);
	pNewPacket->pDataPtr += pPacket->pDataPtr - (PUCHAR) ROUND_UP(pPacket->pDataPtr, 4);
        NdisCopyMemory(pNewPacket->pDataPtr, pPacket->pDataPtr, pPacket->pktLen);
    }

    return (PNDIS_PACKET) pNewPacket;
err:
    return NULL;
}

//#if 0
PNDIS_PACKET skb_clone(PNDIS_PACKET pSrcPkt, INT flags)
{
    PRTMP_ADAPTER           pAd = NULL;
    PNET_DEV                pNetDev = NULL;
	POS_COOKIE			    pOSCookie = NULL;
    PECOS_PKT_BUFFER        pPacket = NULL;
    PECOS_PKT_BUFFER        pNewPacket = NULL;
	PVOID					AllocVa;
	NDIS_PHYSICAL_ADDRESS	AllocPa;
    NDIS_STATUS             Status;

    pPacket = (PECOS_PKT_BUFFER) pSrcPkt;
    if (pPacket == NULL) {
        MTWF_LOG(DBG_CAT_ALL, DBG_SUBCAT_ALL, DBG_LVL_ERROR, ("%s: pSrcPkt is NULL\n", __FUNCTION__));
        goto err;
    }

	pNetDev = GET_OS_PKT_NETDEV(pPacket);
    if (pNetDev == NULL) {
        MTWF_LOG(DBG_CAT_ALL, DBG_SUBCAT_ALL, DBG_LVL_ERROR, ("%s: pNetDev is NULL\n", __FUNCTION__));
        goto err;
    }

	pAd = (PRTMP_ADAPTER) RtmpOsGetNetDevPriv(GET_OS_PKT_NETDEV(pPacket));
    if (pAd == NULL) {
        MTWF_LOG(DBG_CAT_ALL, DBG_SUBCAT_ALL, DBG_LVL_ERROR, ("%s: pAd is NULL\n", __FUNCTION__));
        goto err;
    }
	pOSCookie = (POS_COOKIE) pAd->OS_Cookie;

	pNewPacket = RTMP_AllocatePacketHeader(pAd);
	if (pNewPacket == NULL)
	{
		MTWF_LOG(DBG_CAT_ALL, DBG_SUBCAT_ALL, DBG_LVL_WARN, ("%s: Can't allocate packet structure\n"
		, __FUNCTION__));
        goto err;
    }

    pNewPacket->pDataMBuf = m_copym(pPacket->pDataMBuf, 0, M_COPYALL, M_DONTWAIT);
	if (pNewPacket->pDataMBuf == NULL)
	{
		MTWF_LOG(DBG_CAT_ALL, DBG_SUBCAT_ALL, DBG_LVL_WARN, ("%s: Can't allocate buffer from memory pool\n", __FUNCTION__));
        goto release_pkt_header;
    }

    pNewPacket->MemPoolType = MemPool_TYPE_MBUF;
        pNewPacket->net_dev = pPacket->net_dev;
    NdisCopyMemory(pNewPacket->cb, pPacket->cb, 48);
    pNewPacket->pDataPtr = pPacket->pDataPtr;
        pNewPacket->pktLen = pPacket->pktLen;

    return (PNDIS_PACKET) pNewPacket;

release_pkt_header:
	RTMP_MemPool_Free(pAd, (PUCHAR) pNewPacket->pHeaderMBuf, MemPool_TYPE_Header);
err:
    return NULL;
}
//#endif

void RTMP_QueryPacketInfo(
	IN  PNDIS_PACKET pPacket,
	OUT PACKET_INFO  *pPacketInfo,
	OUT PUCHAR		 *pSrcBufVA,
	OUT	UINT		 *pSrcBufLen)
{
	pPacketInfo->BufferCount = 1;
	pPacketInfo->pFirstBuffer = (PNDIS_BUFFER) GET_OS_PKT_DATAPTR(pPacket);
	pPacketInfo->PhysicalBufferCount = 1;
	pPacketInfo->TotalPacketLength = (UINT) GET_OS_PKT_LEN(pPacket);

	*pSrcBufVA = GET_OS_PKT_DATAPTR(pPacket);
	*pSrcBufLen = GET_OS_PKT_LEN(pPacket); 
}


PNDIS_PACKET skb_clone_ndev(PNET_DEV ndev, PNDIS_PACKET pSrcPkt, INT flags)
{
    PRTMP_ADAPTER           pAd = NULL;
    PNET_DEV                pNetDev = NULL;
	POS_COOKIE			    pOSCookie = NULL;
    PECOS_PKT_BUFFER        pPacket = NULL;
    PECOS_PKT_BUFFER        pNewPacket = NULL;
	PVOID					AllocVa;
	NDIS_PHYSICAL_ADDRESS	AllocPa;
    NDIS_STATUS             Status;

    pPacket = (PECOS_PKT_BUFFER) pSrcPkt;
    if (pPacket == NULL) {
        MTWF_LOG(DBG_CAT_ALL, DBG_SUBCAT_ALL, DBG_LVL_ERROR, ("%s: pSrcPkt is NULL\n", __FUNCTION__));
        goto err;
    }

	pNetDev = ndev;//GET_OS_PKT_NETDEV(pPacket);
    if (pNetDev == NULL) {
        MTWF_LOG(DBG_CAT_ALL, DBG_SUBCAT_ALL, DBG_LVL_ERROR, ("%s: pNetDev is NULL\n", __FUNCTION__));
        goto err;
    }

	pAd = (PRTMP_ADAPTER) RtmpOsGetNetDevPriv(ndev);
    if (pAd == NULL) {
        MTWF_LOG(DBG_CAT_ALL, DBG_SUBCAT_ALL, DBG_LVL_ERROR, ("%s: pAd is NULL\n", __FUNCTION__));
        goto err;
    }
	pOSCookie = (POS_COOKIE) pAd->OS_Cookie;

	pNewPacket = RTMP_AllocatePacketHeader(pAd);
	if (pNewPacket == NULL)
	{
		MTWF_LOG(DBG_CAT_ALL, DBG_SUBCAT_ALL, DBG_LVL_WARN, ("%s: Can't allocate packet structure\n"
		, __FUNCTION__));
        goto err;
    }

    pNewPacket->pDataMBuf = m_copym(pPacket->pDataMBuf, 0, M_COPYALL, M_DONTWAIT);
	if (pNewPacket->pDataMBuf == NULL)
	{
		MTWF_LOG(DBG_CAT_ALL, DBG_SUBCAT_ALL, DBG_LVL_WARN, ("%s: Can't allocate buffer from memory pool\n", __FUNCTION__));
        goto release_pkt_header;
    }

    pNewPacket->MemPoolType = MemPool_TYPE_MBUF;
        pNewPacket->net_dev = pPacket->net_dev;
    NdisCopyMemory(pNewPacket->cb, pPacket->cb, 48);
    pNewPacket->pDataPtr = pPacket->pDataPtr;
        pNewPacket->pktLen = pPacket->pktLen;

    return (PNDIS_PACKET) pNewPacket;

release_pkt_header:
	RTMP_MemPool_Free(pAd, (PUCHAR) pNewPacket->pHeaderMBuf, MemPool_TYPE_Header);
err:
    return NULL;
}


PNDIS_PACKET ClonePacket(PNET_DEV ndev, PNDIS_PACKET pkt, UCHAR *buf, ULONG sz)
{
	PECOS_PKT_BUFFER pClonedMblk;

	ASSERT(sz < 1530);	
    
	pClonedMblk = (PECOS_PKT_BUFFER) skb_clone_ndev(ndev, pkt, MEM_ALLOC_FLAG);
	if (pClonedMblk != NULL)
	{
		/* set the correct dataptr and data len */
		pClonedMblk->pDataPtr = pClonedMblk->pDataPtr + (buf - GET_OS_PKT_DATAPTR(pkt));
		pClonedMblk->pktLen = sz;
	}
	//diag_printf("---%s---\n",__FUNCTION__);
    return (PNDIS_PACKET) pClonedMblk;
}


PNDIS_PACKET DuplicatePacket(PNET_DEV pNetDev, PNDIS_PACKET pPacket)
{
	PNDIS_PACKET	pRetPacket = NULL;
	USHORT			DataSize;
	UCHAR			*pData;

	DataSize = (USHORT) GET_OS_PKT_LEN(pPacket);
	pData = (PUCHAR) GET_OS_PKT_DATAPTR(pPacket);	

	pRetPacket = skb_copy(RTPKT_TO_OSPKT(pPacket), MEM_ALLOC_FLAG);
	if (pRetPacket)
		SET_OS_PKT_NETDEV(pRetPacket, pNetDev);
	
	return pRetPacket;
}

	
PNDIS_PACKET duplicate_pkt_vlan(
	IN	PNET_DEV		pNetDev,
	IN	USHORT			VLAN_VID,
	IN	USHORT			VLAN_Priority,
	IN	PUCHAR			pHeader802_3,
	IN	UINT			HdrLen,
	IN	PUCHAR			pData,
	IN	ULONG			DataSize,
	IN	UCHAR			*TPID)
{
	RTMP_ADAPTER		*pAd = NULL;
	NDIS_STATUS			Status;
	PECOS_PKT_BUFFER	pPacket = NULL;
	UINT16              VLAN_Size;
	INT skb_len = HdrLen + DataSize + 2;
	pAd = (PRTMP_ADAPTER) RtmpOsGetNetDevPriv(pNetDev);

#ifdef WIFI_VLAN_SUPPORT
	if (VLAN_VID != 0)
		skb_len += LENGTH_802_1Q;
#endif /* WIFI_VLAN_SUPPORT */

    Status = RTMPAllocateNdisPacket(pAd, &pPacket, NULL, 0, NULL, skb_len);
    if (Status != NDIS_STATUS_SUCCESS)
    {
        MTWF_LOG(DBG_CAT_ALL, DBG_SUBCAT_ALL, DBG_LVL_WARN, ("%s:can't allocate NDIS PACKET\n", __FUNCTION__));
        return NULL;
    }

	skb_reserve(pPacket, 2);

	/* copy header (maybe +VLAN tag) */
	VLAN_Size = VLAN_8023_Header_Copy(VLAN_VID, VLAN_Priority, pHeader802_3, HdrLen,
											pPacket->pDataPtr, TPID);
	skb_put(pPacket, HdrLen + VLAN_Size);

	/* copy data body */
	NdisMoveMemory(pPacket->pDataPtr + HdrLen + VLAN_Size, pData, DataSize);
	skb_put(pPacket, DataSize);
	pPacket->net_dev = pNetDev;
    
    return (PNDIS_PACKET) pPacket;
}


#define TKIP_TX_MIC_SIZE		8
PNDIS_PACKET duplicate_pkt_with_TKIP_MIC(
	IN	VOID			*pAd,
	IN	PNDIS_PACKET	pPacket)
{
        PECOS_PKT_BUFFER pBuf = (PECOS_PKT_BUFFER) pPacket;
        pBuf->pDataMBuf->m_len = pBuf->pktLen;
        if (M_TRAILINGSPACE(pBuf->pDataMBuf) < TKIP_TX_MIC_SIZE)
        {
                MTWF_LOG(DBG_CAT_ALL, DBG_SUBCAT_ALL, DBG_LVL_ERROR, ("Extend Tx.MIC for packet failed!, dropping packet!\n"));
                return NULL;
        }
        return pPacket;
}


/*
 * invaild or writeback cache 
 * and convert virtual address to physical address 
 */
ra_dma_addr_t ecos_pci_map_single(void *handle, void *ptr, size_t size, int sd_idx, int direction)
{	
	if (sd_idx == 1)
	{
		TX_BLK *pTxBlk = (TX_BLK *)ptr;
		if (pTxBlk->SrcBufLen > 0) {
			HAL_DCACHE_FLUSH((pTxBlk->pSrcBufData), pTxBlk->SrcBufLen);
			/* LV-WR01M: the write-backs reach memory before the DMA is started */
			asm volatile ("sync" : : : "memory");
			return CYGARC_PHYSICAL_ADDRESS(CYGARC_UNCACHED_ADDRESS(pTxBlk->pSrcBufData));
		} else
			return NULL;
	}
	else
	{
		HAL_DCACHE_FLUSH(ptr, size);    
		asm volatile ("sync" : : : "memory");	/* LV-WR01M: as above */
		return CYGARC_PHYSICAL_ADDRESS(CYGARC_UNCACHED_ADDRESS(ptr));
	}
}


#ifdef PLATFORM_BUTTON_SUPPORT
/* Polling reset button in APSOC */
extern void CGI_reset_default(void);
VOID Restore_button_CheckHandler(
	IN	PRTMP_ADAPTER	pAd)
{
	UINT32 gpio_value, gpio_pol;
	BOOLEAN flg_pressed = 0;
	
    gpio_value = HAL_REG32(RTMP_PIO_CTL_ADDR + RTMP_PIO2100_DIR_OFFSET);
#ifdef RT5350
    gpio_value &= 0xfdff; /* GPIO 9 */
    HAL_REG32(RTMP_PIO_CTL_ADDR + RTMP_PIO2100_DIR_OFFSET) = gpio_value;
    gpio_value = HAL_REG32(RTMP_PIO_CTL_ADDR + RTMP_PIO2100_DATA_OFFSET);
    flg_pressed = ((~gpio_value) & 0x400)?1:0;
#endif

#ifdef MT7628 
	{	/* GPIO 38 */						
		gpio_value = HAL_REG32(RTMP_PIO_CTL_ADDR + RTMP_PIO2100_DIR_OFFSET); 
		gpio_value &= ~(1<<6);						
		HAL_REG32(RTMP_PIO_CTL_ADDR + RTMP_PIO2100_DIR_OFFSET) = gpio_value; 
		gpio_value = HAL_REG32(RTMP_PIO_CTL_ADDR + RTMP_PIO2100_DATA_OFFSET); 
		flg_pressed = ((~gpio_value) & (1<<6))?1:0;					
	}
#endif

	if (flg_pressed)
	{
	        ULONG nowtime;
	        NdisGetSystemUpTime(&nowtime);

                if (pAd->CommonCfg.RestoreHdrBtnTimestamp == 0)
                        pAd->CommonCfg.RestoreHdrBtnTimestamp = nowtime; 
                else if (((nowtime - pAd->CommonCfg.RestoreHdrBtnTimestamp) / HZ) > 4)
                {
        		/* execute Reset function */
	        	MTWF_LOG(DBG_CAT_ALL, DBG_SUBCAT_ALL, DBG_LVL_ERROR, ("Restore to factory default settings...\n"));			
				CGI_reset_default();
                        pAd->CommonCfg.RestoreHdrBtnTimestamp = 0;
                }
	}
	else
	{
		/* the button is released */
		pAd->CommonCfg.RestoreHdrBtnTimestamp = 0;		
	}
}
#endif /* PLATFORM_BUTTON_SUPPORT */

