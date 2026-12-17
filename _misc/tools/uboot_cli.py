# Waits for the U-Boot menu (after a power cycle), enters the CLI (option 4)
# and runs the commands given as arguments, saving the log.
# Usage: python uboot_cli.py <log> "printenv" "help" ...
import sys
import time

import serial

LOG = sys.argv[1]
CMDS = sys.argv[2:]
s = serial.Serial("COM5", 57600, timeout=0.1)
log = open(LOG, "wb")


def read_until(token, timeout):
    buf = b""
    end = time.time() + timeout
    while time.time() < end:
        d = s.read(1024)
        if d:
            buf += d
            log.write(d)
            log.flush()
            if token in buf:
                return buf
    raise SystemExit(f"timeout waiting for {token!r}")


print("Power cycle the repeater...", flush=True)
read_until(b"Please choose the operation", 600)
s.write(b"4")
read_until(b"# ", 10)
print("U-Boot CLI reached", flush=True)
for c in CMDS:
    s.write(c.encode() + b"\r")
    out = read_until(b"# ", 30)
    print(out.decode("latin1"), flush=True)
