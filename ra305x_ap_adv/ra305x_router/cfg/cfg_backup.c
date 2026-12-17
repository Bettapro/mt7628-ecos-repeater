/*
 * Backup copy of the configuration in the last flash sector (0x1F0000).
 *
 * The configuration lives at 0x31000-0x36000, inside sector 0x30000-0x40000: whenever
 * the space fills up the sector is erased and rewritten, and a power loss at that
 * moment would lose it (on restart: factory defaults).
 * After every successful save (and before the main window is erased) the live record
 * (header .. checksum object) is appended here as a new slot, unless the newest slot
 * already holds the same bytes; the sector is erased only when the next slot does not
 * fit (or the free area is not blank, e.g. after an interrupted write). A record is a
 * few KB, so one erase covers many saves instead of one erase per save.
 * At boot, if the main copy is missing or has a bad checksum, the newest valid slot is
 * used.
 *
 * Slot format (16-byte aligned, from TF_CFGBAK_FIRST): magic "CFGS", length, CRC32 of
 * the data, CRC32 of the first three words; then the data. Data is programmed and
 * verified first, the header last: an interrupted write leaves an erased or invalid
 * header and never looks valid.
 * Old format (firmware before the slots, still read): a single header at TF_CFGBAK_FIRST,
 * magic "CFGB", length, CRC32 of the data, reserved; then the whole window.
 * The sector is excluded from the firmware area (TF_FW_END in flash_policy.h).
 */
#include <cyg/kernel/kapi.h>
#include <cyg/infra/diag.h>
#include <cyg/io/flash.h>
#include <stdlib.h>
#include <string.h>
#include <flash_policy.h>

#define CFGB_MAGIC	0x43464742U	/* "CFGB": old format, whole window */
#define CFGS_MAGIC	0x43464753U	/* "CFGS": one slot holding one record */
#define CFGB_HDR	16U
#define CFGB_SECT	(TF_CFGBAK_END - TF_CFGBAK_FIRST)
#define CFGB_CHUNK	128U
#define CFGB_ALIGN(n)	(((n) + 15U) & ~15U)

extern int flsh_read(unsigned int addr, unsigned int to, unsigned int len);

/* raw CRC32 state update: start with ~0U, complement the final value */
static unsigned int cfgb_crc(unsigned int crc, const unsigned char *p, unsigned int n)
{
	unsigned int i;
	while (n--) {
		crc ^= *p++;
		for (i = 0; i < 8; i++)
			crc = (crc >> 1) ^ (0xedb88320U & (0U - (crc & 1U)));
	}
	return crc;
}

static unsigned int cfgb_crc32(const unsigned char *p, unsigned int n)
{
	return ~cfgb_crc(~0U, p, n);
}

/* Slot header at sector offset pos: 0 if it is complete and consistent. */
static int cfgb_slot_hdr(unsigned int pos, unsigned int h[4], unsigned int maxlen)
{
	cyg_flashaddr_t err;

	if (pos + CFGB_HDR > CFGB_SECT ||
	    cyg_flash_read(TF_CFGBAK_FIRST + pos, h, CFGB_HDR, &err) != CYG_FLASH_ERR_OK)
		return -1;
	if (h[0] != CFGS_MAGIC || h[3] != cfgb_crc32((unsigned char *)h, 12))
		return -1;
	if (h[1] == 0 || h[1] > maxlen || h[1] > CFGB_SECT - CFGB_HDR - pos)
		return -1;
	return 0;
}

/* Valid backup copy into buf (sz bytes, a whole window image). Returns 0 if present
 * and intact. A slot is copied to the start of buf and the rest is left erased (0xFF),
 * as in a freshly erased window holding only that record. */
int cfg_backup_read(char *buf, unsigned int sz)
{
	unsigned int h[4], pos, best = ~0U, blen = 0, bcrc = 0, last = ~0U;
	cyg_flashaddr_t err;

	if (cyg_flash_read(TF_CFGBAK_FIRST, h, sizeof(h), &err) != CYG_FLASH_ERR_OK)
		return -1;
	if (h[0] == CFGB_MAGIC) {
		/* old format: the whole window */
		if (h[1] != sz || sz > CFGB_SECT - sizeof(h))
			return -1;
		if (cyg_flash_read(TF_CFGBAK_FIRST + sizeof(h), buf, sz, &err) != CYG_FLASH_ERR_OK)
			return -1;
		return cfgb_crc32((unsigned char *)buf, sz) == h[2] ? 0 : -1;
	}
	/* slots: the newest one with intact data wins */
	for (pos = 0; cfgb_slot_hdr(pos, h, sz) == 0; pos += CFGB_HDR + CFGB_ALIGN(h[1])) {
		last = pos;
		if (cyg_flash_read(TF_CFGBAK_FIRST + pos + CFGB_HDR, buf, h[1], &err) == CYG_FLASH_ERR_OK &&
		    cfgb_crc32((unsigned char *)buf, h[1]) == h[2]) {
			best = pos;
			blen = h[1];
			bcrc = h[2];
		}
	}
	if (best == ~0U)
		return -1;
	/* a newer slot with bad data overwrote buf: read the chosen one again */
	if (best != last &&
	    (cyg_flash_read(TF_CFGBAK_FIRST + best + CFGB_HDR, buf, blen, &err) != CYG_FLASH_ERR_OK ||
	     cfgb_crc32((unsigned char *)buf, blen) != bcrc))
		return -1;
	memset(buf + blen, 0xFF, sz - blen);
	diag_printf("CFG: backup slot at %05x (%u bytes)\n", TF_CFGBAK_FIRST + best, blen);
	return 0;
}

/* Compares len bytes of the main flash at off with the backup at sector offset pos.
 * Returns 0 if equal, 1 if different, -1 on read error. */
static int cfgb_cmp(unsigned int off, unsigned int pos, unsigned int len)
{
	unsigned char a[CFGB_CHUNK], b[CFGB_CHUNK];
	unsigned int i, n;
	cyg_flashaddr_t err;

	for (i = 0; i < len; i += n) {
		n = len - i < CFGB_CHUNK ? len - i : CFGB_CHUNK;
		if (flsh_read(off + i, (unsigned int)a, n) ||
		    cyg_flash_read(TF_CFGBAK_FIRST + pos + i, b, n, &err) != CYG_FLASH_ERR_OK)
			return -1;
		if (memcmp(a, b, n))
			return 1;
	}
	return 0;
}

/* 0 if the backup area [pos, pos+len) is erased (all 0xFF). */
static int cfgb_blank(unsigned int pos, unsigned int len)
{
	unsigned char b[CFGB_CHUNK];
	unsigned int i, j, n;
	cyg_flashaddr_t err;

	for (i = 0; i < len; i += n) {
		n = len - i < CFGB_CHUNK ? len - i : CFGB_CHUNK;
		if (cyg_flash_read(TF_CFGBAK_FIRST + pos + i, b, n, &err) != CYG_FLASH_ERR_OK)
			return -1;
		for (j = 0; j < n; j++)
			if (b[j] != 0xFF)
				return -1;
	}
	return 0;
}

/* Appends the configuration record at main flash offset off (len bytes) as a new
 * backup slot, unless the newest slot already holds the same bytes. */
int cfg_backup_write(unsigned int off, unsigned int len)
{
	unsigned char buf[CFGB_CHUNK];
	unsigned int h[4], nh[4], pos, newest = ~0U, nlen = 0, ncrc = 0, crc, i, n, need;
	cyg_flashaddr_t err;

	if (len == 0 || len > CFGB_SECT - CFGB_HDR)
		return -1;
	/* CRC of the record, read from the (already verified) main copy in small chunks */
	crc = ~0U;
	for (i = 0; i < len; i += n) {
		n = len - i < CFGB_CHUNK ? len - i : CFGB_CHUNK;
		if (flsh_read(off + i, (unsigned int)buf, n))
			return -1;
		crc = cfgb_crc(crc, buf, n);
	}
	crc = ~crc;
	/* find the newest slot and the end of the used area (an old-format copy or
	 * anything else that is not a slot stops the scan at 0) */
	for (pos = 0; cfgb_slot_hdr(pos, h, CFGB_SECT) == 0; pos += CFGB_HDR + CFGB_ALIGN(h[1])) {
		newest = pos;
		nlen = h[1];
		ncrc = h[2];
	}
	/* already identical: nothing to write */
	if (newest != ~0U && nlen == len && ncrc == crc &&
	    cfgb_cmp(off, newest + CFGB_HDR, len) == 0)
		return 0;
	need = CFGB_HDR + CFGB_ALIGN(len);
	if (pos + need > CFGB_SECT || cfgb_blank(pos, need)) {
		/* sector full, old format or leftovers of an interrupted write */
		if (cyg_flash_erase(TF_CFGBAK_FIRST, CFGB_SECT, &err) != CYG_FLASH_ERR_OK)
			return -1;
		diag_printf("CFG: backup sector erased\n");
		pos = 0;
	}
	/* data first, header last: an interrupted write does not look valid */
	for (i = 0; i < len; i += n) {
		n = len - i < CFGB_CHUNK ? len - i : CFGB_CHUNK;
		if (flsh_read(off + i, (unsigned int)buf, n) ||
		    cyg_flash_program(TF_CFGBAK_FIRST + pos + CFGB_HDR + i, buf, n, &err) != CYG_FLASH_ERR_OK)
			return -1;
	}
	if (cfgb_cmp(off, pos + CFGB_HDR, len))
		return -1;
	nh[0] = CFGS_MAGIC;
	nh[1] = len;
	nh[2] = crc;
	nh[3] = cfgb_crc32((unsigned char *)nh, 12);
	if (cyg_flash_program(TF_CFGBAK_FIRST + pos, nh, sizeof(nh), &err) != CYG_FLASH_ERR_OK ||
	    cyg_flash_read(TF_CFGBAK_FIRST + pos, h, sizeof(h), &err) != CYG_FLASH_ERR_OK ||
	    memcmp(h, nh, sizeof(h)))
		return -1;
	diag_printf("CFG: backup copy written (%u bytes at %05x)\n", len, TF_CFGBAK_FIRST + pos);
	return 0;
}
