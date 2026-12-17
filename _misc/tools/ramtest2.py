# Diagnostic variant of the RAM boot (the flash is never touched):
# TFTP so the payload lands at 0x80500000, compare the cached (0x8...) and
# uncached (0xa...) views, flush the cache with a 64 KB copy,
# then "go 0x80500000" and capture the console.
# Usage: python ramtest2.py <image path> <pc_ip> <router_ip> <log> [seconds]
# The TFTP server (tftpd.py) must serve the folder that contains the image.
import os
import sys
import time

import serial

IMAGE, PC, DEV, LOG = sys.argv[1:5]
FILE = os.path.basename(IMAGE)
SECS = float(sys.argv[5]) if len(sys.argv) > 5 else 120
CR = b"\r"
size = os.path.getsize(IMAGE) - 64
s = serial.Serial("COM5", 57600, timeout=0.1)
log = open(LOG, "wb")


def until(tok, t):
    buf = b""
    end = time.time() + t
    while time.time() < end:
        d = s.read(1024)
        if d:
            buf += d
            log.write(d)
            log.flush()
            if tok in buf:
                return buf
    raise SystemExit(f"timeout waiting for {tok!r}")


def cmd(c, t=10):
    s.write(c.encode() + CR)
    out = until(b"MT7628 #", t)
    print(out.decode("latin1").replace("\r", ""), flush=True)
    return out


print("Power cycle the repeater...", flush=True)
until(b"Please choose the operation", 3600)
s.write(b"4")
until(b"MT7628 #", 10)
cmd(f"setenv ipaddr {DEV}")
cmd(f"setenv serverip {PC}")
# the payload (after the 64-byte header) must land exactly at 0x80500000:
# this U-Boot does not copy the image to its load address
out = cmd(f"tftpboot 0x804FFFC0 {FILE}", 180)
if b"Bytes transferred" not in out:
    raise SystemExit("TFTP failed")
cmd("md 0x80500000 8")
cmd("md 0xa0500000 8")
# 64 KB copy (> 32 KB dcache, cp counts in words) to force write-back of dirty lines
cmd("cp 0x80100000 0x80300000 4000", 30)
cmd("md 0xa0500000 8")
cmd(f"md 0xa{0x500000 + size - 0x20:07x} 8")
print("booting with go", flush=True)
s.write(b"go 0x80500000" + CR)
end = time.time() + SECS
while time.time() < end:
    d = s.read(4096)
    if d:
        log.write(d)
        log.flush()
print("capture finished", flush=True)
