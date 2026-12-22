# Dumps the SPI flash with the eCos shell command "spi rd" (read only).
# Writes after every block and resumes where it stopped.
# Settings and Wi-Fi calibration (0x30000-0x50000) have no CRC: every block there is read twice
# and compared, and recorded in <out_file>.verified for verify_backup.py.
# Usage: python dump.py <out_file> [start_hex] [end_hex]
import hashlib
import os
import re
import struct
import sys
import time

CHUNK = 8192
TWICE_START, TWICE_END = 0x30000, 0x50000
WORD = re.compile(rb"^[0-9a-f]{8}$")


def needs_two_reads(addr, n):
    return addr < TWICE_END and addr + n > TWICE_START


def read_block(read, addr, n, recover=lambda: None, tries=8):
    """The n bytes at addr, or None. Two equal reads are needed in the area without a CRC
    and after a failed attempt."""
    for attempt in range(tries):
        try:
            a = read(addr, n)
            if (attempt == 0 and not needs_two_reads(addr, n)) or read(addr, n) == a:
                return a
            print(f"reads differ @ {addr:x}", flush=True)
        except IOError as ex:
            print(ex, flush=True)
            recover()
    return None


def dump(read, out, start, end, recover=lambda: None):
    done = os.path.getsize(out) if os.path.exists(out) else 0
    t0 = time.time()
    with open(out, "ab") as f, open(out + ".verified", "a" if done else "w") as v:
        for addr in range(start + done, end, CHUNK):
            a = read_block(read, addr, CHUNK, recover)
            if a is None:
                sys.exit(f"read failed @ {addr:x}: the flash could not be read the same way twice")
            f.write(a)
            f.flush()
            if needs_two_reads(addr, CHUNK):
                v.write(f"{addr:x} {len(a):x} {hashlib.sha256(a).hexdigest()}\n")
                v.flush()
            print(f"{addr + CHUNK:#08x}/{end:#x} {time.time() - t0:.0f}s", flush=True)
    print("DONE", out)


def main():
    import serial

    out = sys.argv[1]
    start = int(sys.argv[2], 16) if len(sys.argv) > 2 else 0
    end = int(sys.argv[3], 16) if len(sys.argv) > 3 else 0x200000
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

    ensure_os()
    dump(read_chunk, out, start, end, ensure_os)


if __name__ == "__main__":
    main()
