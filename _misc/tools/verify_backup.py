# Checks a full flash dump (2 MB) of an LV-WR01M repeater:
# size, U-Boot, CRC of the uImage at 0x50000, Wi-Fi calibration and MAC.
# A file of 64 KB is taken as a copy of the calibration alone (0x40000-0x50000).
# The calibration has no CRC: it is verified only if <flash_full.bin>.verified (written by dump.py
# when two reads were equal) covers 0x30000-0x50000 (0x40000-0x50000 for 64 KB) and matches the file.
# Usage: python verify_backup.py <flash_full.bin | calibration.bin>
# Exit code: 0 valid, 1 not valid, 2 calibration not verified.
import hashlib
import os
import struct
import sys
import zlib

d = open(sys.argv[1], "rb").read()
ok = True


def check(cond, text):
    global ok
    print(("OK   " if cond else "ERR  ") + text)
    ok = ok and cond


def read_twice(path, data, start=0x30000, end=0x50000, base=0):
    """True if the record of dump.py covers start..end with blocks equal to those of data,
    which begins at the flash address base."""
    if not os.path.isfile(path):
        return False
    pos = start
    with open(path) as f:
        blocks = sorted((int(a, 16), int(n, 16), h) for a, n, h in (l.split() for l in f if len(l.split()) == 3))
    for addr, n, digest in blocks:
        if base <= addr <= pos < addr + n:
            if hashlib.sha256(data[addr - base:addr - base + n]).hexdigest() != digest:
                return False
            pos = addr + n
    return pos >= end


def calibration_only():
    check(d[:2] == b"\x28\x76", "MT7628 chip code (0x7628)")
    mac = d[4:10]
    # a station address: not a group one, not blank
    check(not mac[0] & 1 and mac not in (b"\0" * 6, b"\xff" * 6), "valid Wi-Fi MAC")
    # the rule of ramboot cal-restore (include/cal_policy.h)
    check(sum(b not in (0, 0xff) for b in d[:0x200]) >= 32,
          "calibration data not blank (32 bytes or more in the first 0x200)")
    print("     Wi-Fi MAC in calibration: " + ":".join(f"{b:02x}" for b in mac))
    print(f"     calibration CRC32 {zlib.crc32(d):08x}")
    verified = read_twice(sys.argv[1] + ".verified", d, 0x40000, 0x50000, 0x40000)
    if not verified:
        print("WARN calibration not verified: no matching record of two equal reads of 0x40000-0x50000")
    if not ok:
        print("CALIBRATION BACKUP NOT VALID: redo it before going on")
        sys.exit(1)
    print("CALIBRATION BACKUP VALID" if verified else
          "CALIBRATION BACKUP NOT VERIFIED: redo it with dump.py")
    sys.exit(0 if verified else 2)


if len(d) == 0x10000:
    calibration_only()
check(len(d) == 0x200000, f"size {len(d)} bytes (expected 2097152)")
check(b"U-Boot 1.1.3" in d[:0x30000], "U-Boot present in 0x0-0x30000")
fw = d[0x50000:]
magic, hcrc, _ts, size = struct.unpack(">IIII", fw[:16])
hdr = bytearray(fw[:64])
hdr[4:8] = b"\0\0\0\0"
check(magic == 0x27051956, "uImage header at 0x50000")
if magic == 0x27051956:
    dcrc = struct.unpack(">I", fw[24:28])[0]
    name = fw[32:64].split(b"\0")[0].decode("latin1")
    check(zlib.crc32(hdr) == hcrc, f"firmware header CRC '{name}'")
    check(zlib.crc32(fw[64:64 + size]) == dcrc, f"firmware data CRC ({size} bytes)")
cal = d[0x40000:0x50000]
check(cal[:2] == b"\x28\x76", "MT7628 Wi-Fi calibration at 0x40000")
mac = ":".join(f"{b:02x}" for b in cal[4:10])
print(f"     Wi-Fi MAC in calibration: {mac}")
print(f"     SHA256 {hashlib.sha256(d).hexdigest()}")
verified = read_twice(sys.argv[1] + ".verified", d)
if not verified:
    print("WARN calibration not verified: no matching record of two equal reads of 0x30000-0x50000")
if not ok:
    print("BACKUP NOT VALID: redo it before going on")
    sys.exit(1)
print("BACKUP VALID" if verified else "BACKUP NOT VERIFIED (calibration not verified): redo it with dump.py")
sys.exit(0 if verified else 2)
