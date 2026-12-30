#ifndef LVWR_CAL_POLICY_H
#define LVWR_CAL_POLICY_H
/* Checks of the Wi-Fi calibration restore (ramboot cal-check / cal-restore): no I/O, tested on
 * the host. The sector holds the radio EEPROM image and the MAC addresses of the device. */
#include <flash_policy.h>
/* the only range the restore may erase or program */
#define CAL_FIRST 0x40000U
#define CAL_END 0x50000U
#define CAL_SIZE (CAL_END - CAL_FIRST)
#define CAL_EEPROM_LEN 0x200U	/* radio EEPROM; the rest of the sector is normally blank */
#define CAL_MIN_DATA 32U	/* bytes of the EEPROM that are neither 0x00 nor 0xFF */
#define CAL_WIFI_MAC 0x04U
#define CAL_LAN_MAC 0x28U
#define CAL_WAN_MAC 0x2eU
#define CAL_HEAD_LEN 0x34U	/* covers the chip id and the three addresses */

static __inline__ int cal_range_ok(unsigned int addr, unsigned int len)
{
    return tf_span(addr, len, CAL_FIRST, CAL_END);
}

/* chip id 0x7628, little-endian */
static __inline__ int cal_chip_ok(const unsigned char *p)
{
    return p[0] == 0x28 && p[1] == 0x76;
}

/* unicast and not all zero (all 0xFF has the multicast bit) */
static __inline__ int cal_mac_valid(const unsigned char *m)
{
    return !(m[0] & 1) && (m[0] | m[1] | m[2] | m[3] | m[4] | m[5]) != 0;
}

static __inline__ int cal_hex(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

/* "aa:bb:cc:dd:ee:ff" (or with '-'): 0, or -1 */
static __inline__ int cal_parse_mac(const char *s, unsigned char *mac)
{
    int i, h, l;
    for (i = 0; i < 6; i++, s += 3) {
        if ((h = cal_hex(s[0])) < 0 || (l = cal_hex(s[1])) < 0) return -1;
        if (i < 5 ? (s[2] != ':' && s[2] != '-') : s[2] != 0) return -1;
        mac[i] = (unsigned char)(h << 4 | l);
    }
    return 0;
}

/* NULL when the file can be a calibration sector, otherwise the reason */
static __inline__ const char *cal_check_file(const unsigned char *p, unsigned int size)
{
    unsigned int i, data = 0;
    if (size != CAL_SIZE) return "file is not 65536 bytes";
    if (!cal_chip_ok(p)) return "chip id of the file is not 0x7628";
    if (!cal_mac_valid(p + CAL_WIFI_MAC)) return "Wi-Fi MAC of the file is zero, multicast or ff:ff:ff:ff:ff:ff";
    for (i = 0; i < CAL_EEPROM_LEN; i++)
        if (p[i] != 0 && p[i] != 0xff) data++;
    if (data < CAL_MIN_DATA) return "file is almost empty";
    return 0;
}

/* May this (already checked) file replace the sector whose first CAL_HEAD_LEN bytes are
 * flash? mac = the address typed by the user, or NULL. It is needed whenever the flash does
 * not prove that the file belongs to this device. NULL when allowed. */
static __inline__ const char *cal_decide(const unsigned char *file, const unsigned char *flash,
                                         const unsigned char *mac)
{
    static const unsigned int at[3] = { CAL_WIFI_MAC, CAL_LAN_MAC, CAL_WAN_MAC };
    unsigned int i;
    if (mac && memcmp(mac, file + CAL_WIFI_MAC, 6))
        return "the MAC argument is not the Wi-Fi MAC of the file";
    if (mac) return 0;
    if (!cal_chip_ok(flash) || !cal_mac_valid(flash + CAL_WIFI_MAC))
        return "the calibration in flash is not valid: the MAC argument is required";
    for (i = 0; i < 3; i++)
        if (cal_mac_valid(flash + at[i]) && memcmp(flash + at[i], file + at[i], 6))
            return "the MAC addresses in flash differ from the file: the MAC argument is required";
    return 0;
}
#endif
