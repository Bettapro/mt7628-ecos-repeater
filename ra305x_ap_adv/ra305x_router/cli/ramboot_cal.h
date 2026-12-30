/* Restore of the Wi-Fi calibration sector from a copy received by TFTP. Included by ramboot.c
 * (uses its flash read helpers and state). The only code of the firmware that erases or
 * programs that sector: every address is checked against the constants of cal_policy.h. */

/* Every erase block touching the sector must lie inside it, and they must cover it: then the
 * flash erases 64 KB or less, aligned. erase = 0 only checks. */
static int rb_cal_blocks(int erase)
{
    cyg_flash_info_t info;
    cyg_flashaddr_t err;
    unsigned int pos, covered = 0;
    int i, j;
    if (cyg_flash_get_info(0,&info) || info.start != 0 || info.end != TF_FLASH_END-1) {
        rb_error = "unexpected flash geometry"; return -1;
    }
    pos = info.start;
    for (i=0; i<info.num_block_infos; i++) {
        for (j=0; j<info.block_info[i].blocks; j++) {
            unsigned int n = info.block_info[i].block_size;
            if (pos < CAL_END && pos+n > CAL_FIRST) {
                if (!cal_range_ok(pos,n)) {
                    rb_error = "erase block is larger than the calibration sector or unaligned"; return -1;
                }
                covered += n;
                if (erase) {
                    watchdog_tmr_func();
                    wd_hw_feed();
                    if (cyg_flash_erase(pos,n,&err)) { rb_error = "flash erase failed"; return -1; }
                    watchdog_tmr_func();
                    wd_hw_feed();
                }
            }
            pos += n;
        }
    }
    if (covered != CAL_SIZE) { rb_error = "calibration sector is not covered by flash blocks"; return -1; }
    return 0;
}

static int rb_cal_program(const unsigned char *image, unsigned int off, unsigned int n)
{
    cyg_flashaddr_t err;
    if (!cal_range_ok(CAL_FIRST+off,n)) return -1;
    watchdog_tmr_func();
    wd_hw_feed();
    return cyg_flash_program(CAL_FIRST+off,image+off,n,&err) ? -1 : 0;
}

/* One erase, program and read back. The first four bytes are programmed last, the chip id
 * (bytes 0-1) at the very end: after a power cut the sector reads as invalid, never half good. */
static int rb_cal_attempt(const unsigned char *image)
{
    unsigned int off;
    if (rb_cal_blocks(1)) return -1;
    for (off=4096; off<CAL_SIZE; off+=4096)
        if (rb_cal_program(image,off,4096)) { rb_error = "flash programming failed"; return -1; }
    if (rb_cal_program(image,4,4092) || rb_cal_program(image,2,2) || rb_cal_program(image,0,2)) {
        rb_error = "flash programming failed"; return -1;
    }
    if (rb_flash_verify(CAL_FIRST,image,CAL_SIZE)) { rb_error = "flash readback mismatch"; return -1; }
    return 0;
}

/* The calibration is whole again: restarts are allowed as before the restore */
static void rb_cal_complete(void)
{
    if (!rb_cal_incomplete) return;
    rb_cal_incomplete = 0;
    rb_fw_incomplete = rb_cal_fw_before;
}

/* Bytes of the sector that differ from the file, or -1 */
static int rb_cal_diff(const unsigned char *image)
{
    unsigned char buf[256];
    cyg_flashaddr_t err;
    unsigned int off, i;
    int n = 0;
    for (off=0; off<CAL_SIZE; off+=sizeof(buf)) {
        watchdog_tmr_func();
        if (cyg_flash_read(CAL_FIRST+off,buf,sizeof(buf),&err)) return -1;
        for (i=0; i<sizeof(buf); i++) if (buf[i] != image[off+i]) n++;
    }
    return n;
}

/* 1 only when the sector, read again in full, is a usable calibration and still what it was
 * before the first erase: same CRC32, same number of bytes differing from the file */
static int rb_cal_unchanged(const unsigned char *image, unsigned int crc, int diff)
{
    static unsigned char eeprom[CAL_EEPROM_LEN];
    cyg_flashaddr_t err;
    unsigned int now;
    if (cyg_flash_read(CAL_FIRST,eeprom,sizeof(eeprom),&err) || cal_check_file(eeprom,CAL_SIZE)) return 0;
    return !rb_flash_crc(CAL_FIRST,CAL_SIZE,&now) && now == crc && rb_cal_diff(image) == diff;
}

/* A write that failed keeps its image (owned by rb_cal_keep from then on), so that the restore
 * can be repeated without the PC, unless the flash is proven unchanged. crc and diff describe
 * the sector before this call */
static int rb_cal_write(unsigned char *image, unsigned int crc, int diff)
{
    int attempt, bad = -1, was_open = rb_cal_incomplete, unchanged = 0;
    rb_flashing = 1;
    /* restarts are refused through the same flag as an incomplete firmware install */
    if (!rb_cal_incomplete) rb_cal_fw_before = rb_fw_incomplete;
    rb_cal_incomplete = 1;
    rb_fw_incomplete |= 1;
    for (attempt=1; attempt<=3 && bad; attempt++) {
        diag_printf("ramboot: writing calibration, attempt %d of 3: do not power off or restart\n",attempt);
        bad = rb_cal_attempt(image);
        if (bad) diag_printf("ramboot: attempt %d failed: %s\n",attempt,rb_error);
    }
    /* a restore that was already open before this call may have damaged the sector itself */
    if (bad && !was_open) unchanged = rb_cal_unchanged(image,crc,diff);
    if (!bad || unchanged) {
        rb_cal_complete();
        if (unchanged)
            diag_printf("ramboot: the calibration in flash is unchanged: %s\n", rb_fw_incomplete ?
                        "install the firmware before restarting, do not power off" :
                        "the device can be restarted");
    } else if (rb_cal_keep != image) {
        free(rb_cal_keep);
        rb_cal_keep = image;
    }
    rb_flashing = 0;
    return bad;
}

static void rb_cal_show(const char *what, const unsigned char *head)
{
    const unsigned char *w = head+CAL_WIFI_MAC, *l = head+CAL_LAN_MAC;
    diag_printf("ramboot: %s: chip %02x%02x, Wi-Fi MAC %02x:%02x:%02x:%02x:%02x:%02x, "
                "LAN MAC %02x:%02x:%02x:%02x:%02x:%02x\n",
                what,head[1],head[0],w[0],w[1],w[2],w[3],w[4],w[5],l[0],l[1],l[2],l[3],l[4],l[5]);
}

static int rb_cal_run(unsigned char *image, unsigned int size, int write,
                      const unsigned char *mac)
{
    unsigned char head[CAL_HEAD_LEN];
    cyg_flashaddr_t err;
    unsigned int crc;
    const char *why;
    int diff;
    if ((why = cal_check_file(image,size))) { rb_error = why; return -1; }
    if (cyg_flash_read(CAL_FIRST,head,sizeof(head),&err) || rb_flash_crc(CAL_FIRST,CAL_SIZE,&crc) ||
        (diff = rb_cal_diff(image)) < 0) { rb_error = "flash read failed"; return -1; }
    rb_cal_show("file ",image);
    rb_cal_show("flash",head);
    diag_printf("ramboot: file crc32=%08x, flash calibration crc32=%08x, %d bytes differ\n",
                rb_crc32(image,CAL_SIZE),crc,diff);
    if (rb_cal_blocks(0)) return -1;
    if (!diff) {
        /* only the copy being restored ends an incomplete restore */
        if (write && rb_cal_incomplete && memcmp(image,rb_cal_keep,CAL_SIZE)) {
            rb_error = "the flash holds this file, not the copy of the failed restore"; return -1;
        }
        diag_printf("ramboot: the flash already holds this file: nothing to write\n");
        if (write) rb_cal_complete();
        return 0;
    }
    if ((why = cal_decide(image,head,mac))) {
        rb_error = why;
        diag_printf("ramboot: compare the two lines above. Only if the file is the copy of THIS device, "
                    "add its Wi-Fi MAC as the last argument, taken from the device label, the client list "
                    "of the main router or the note made with the backup\n");
        return -1;
    }
    if (!write) {
        diag_printf("ramboot: check passed, flash untouched; cal-restore would change %d bytes\n",diff);
        return 0;
    }
    return rb_cal_write(image,crc,diff);
}

/* One cal-check or cal-restore request. image (may be NULL: download failed) is owned here:
 * unless a failed write kept it (rb_cal_write). */
static void rb_cal_job(unsigned char *image, unsigned int size)
{
    int write = rb_cal == RB_CAL_RESTORE;
    if (!image) {
        if (!write || !rb_cal_keep) {
            rb_state = "failed";
            diag_printf("ramboot: calibration %s refused: %s\n",write ? "restore" : "check",rb_error);
            goto out;
        }
        diag_printf("ramboot: download failed (%s): using the copy kept in RAM\n",rb_error);
        image = rb_cal_keep; size = CAL_SIZE; rb_error = "none";
    }
    if (rb_cal_run(image,size,write,rb_cal_has_mac ? rb_cal_mac : 0)) {
        rb_state = "failed";
        diag_printf("ramboot: calibration %s refused/failed: %s\n",write ? "restore" : "check",rb_error);
    } else {
        rb_state = write ? "cal_restored" : "cal_checked";
        if (write && !rb_cal_incomplete)
            diag_printf("ramboot: calibration in flash verified: %s\n", rb_fw_incomplete ?
                        "the firmware install is incomplete, install the firmware before restarting, do not power off" :
                        "restart the device to use it");
    }
    if (image != rb_cal_keep) free(image);
    if (!rb_cal_incomplete && rb_cal_keep) { free(rb_cal_keep); rb_cal_keep = 0; }
out:
    if (rb_cal_incomplete)
        diag_printf("ramboot: !!! CALIBRATION INCOMPLETE: DO NOT RESTART OR POWER OFF. "
                    "Run ramboot cal-restore again (the MAC argument is normally needed too) !!!\n");
}
