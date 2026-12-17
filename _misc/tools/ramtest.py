# After a power cycle: enters the U-Boot CLI, sets temporary IPs (no saveenv),
# loads <file> over TFTP at 0x80100000, stops the Ethernet DMA, starts it with bootm
# and logs the console. The flash is never touched.
# Usage: python ramtest.py <file> <pc_ip> <router_ip> <log> [seconds]
import re
import sys
import time

import serial

FILE, PC, DEV, LOG = sys.argv[1:5]
SECS = float(sys.argv[5]) if len(sys.argv) > 5 else 120
CR = b"\r"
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
    return until(b"MT7628 #", t)


def pdma():
    m = re.search(rb"b0100a04: ([0-9a-f]{8})", cmd("md 0xb0100a04 1"))
    return int(m.group(1), 16)


print("Power cycle the repeater...", flush=True)
until(b"Please choose the operation", 900)
s.write(b"4")
until(b"MT7628 #", 10)
cmd(f"setenv ipaddr {DEV}")
cmd(f"setenv serverip {PC}")
out = cmd(f"tftpboot 0x80100000 {FILE}", 180)
if b"Bytes transferred" not in out:
    raise SystemExit("TFTP failed")
print("TFTP ok", flush=True)

# The frame engine DMA stays active after TFTP and would corrupt eCos RAM:
# clear TX_DMA_EN (bit0) and RX_DMA_EN (bit2) in PDMA_GLO_CFG, as ramboot.c does
v = pdma()
s.write(b"nm 0xb0100a04" + CR)
until(b"?", 5)
s.write(f"{v & ~5:08x}".encode() + CR)
until(b"?", 5)
s.write(b"q" + CR)
until(b"MT7628 #", 5)
print(f"PDMA_GLO_CFG {v:08x} -> {pdma():08x}", flush=True)

print("booting", flush=True)
s.write(b"bootm 0x80100000" + CR)
end = time.time() + SECS
while time.time() < end:
    d = s.read(4096)
    if d:
        log.write(d)
        log.flush()
print("capture finished", flush=True)
