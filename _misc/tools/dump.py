# Dumps the SPI flash with the eCos shell command "spi rd" (read only).
# Writes after every block and resumes where it stopped.
# Usage: python dump.py <out_file> [start_hex] [end_hex]
import os
import re
import struct
import sys
import time

import serial

OUT = sys.argv[1]
START = int(sys.argv[2], 16) if len(sys.argv) > 2 else 0
END = int(sys.argv[3], 16) if len(sys.argv) > 3 else 0x200000
CHUNK = 8192
WORD = re.compile(rb"^[0-9a-f]{8}$")
s = serial.Serial("COM5", 57600, timeout=0.3)


def talk(cmd, timeout=30):
    s.reset_input_buffer()
    s.write((cmd + "\r").encode())
    buf = b""
    end = time.time() + timeout
    while time.time() < end:
        d = s.read(4096)
        if d:
            buf += d
            t = buf.rstrip()
            if t.endswith(b"OS>") or t.endswith(b"CMD>"):
                break
    return buf


def ensure_os():
    # re-enter the "os" submenu if the shell went back to the top level
    b = talk("", 3)
    if not b.rstrip().endswith(b"OS>"):
        talk("os", 3)


def read_chunk(addr, n):
    buf = talk(f"spi rd {addr:x} {n}")
    lines = buf.split(b"\n")[1:]
    words = [w for l in lines for w in l.split() if WORD.match(w)]
    if len(words) * 4 != n:
        raise IOError(f"expected {n // 4} words, got {len(words)} @ {addr:x}")
    return b"".join(struct.pack("<I", int(w, 16)) for w in words)


done = os.path.getsize(OUT) if os.path.exists(OUT) else 0
f = open(OUT, "ab")
ensure_os()
t0 = time.time()
for addr in range(START + done, END, CHUNK):
    for attempt in range(8):
        try:
            a = read_chunk(addr, CHUNK)
            # after an earlier error, confirm with a second read
            if attempt == 0 or read_chunk(addr, CHUNK) == a:
                f.write(a)
                f.flush()
                break
        except IOError as ex:
            print(ex, flush=True)
            ensure_os()
    else:
        sys.exit(f"read failed @ {addr:x}")
    print(f"{addr + CHUNK:#08x}/{END:#x} {time.time() - t0:.0f}s", flush=True)
print("DONE", OUT)
