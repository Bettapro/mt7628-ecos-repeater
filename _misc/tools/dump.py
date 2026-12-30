# Dumps the SPI flash with the eCos shell command "spi rd" (read only), over the serial port
# or, with --proxy PORT, over the Telnet session of devproxy.py running on this PC.
# Writes after every block and resumes where it stopped.
# Settings and Wi-Fi calibration (0x30000-0x50000) have no CRC: every block there is read twice
# and compared, and recorded in <out_file>.verified for verify_backup.py.
# Usage: python dump.py <out_file> [start_hex] [end_hex] [--proxy PORT]
import argparse
import hashlib
import http.client
import os
import re
import struct
import sys
import time

CHUNK = 8192
TWICE_START, TWICE_END = 0x30000, 0x50000
WORD = re.compile(rb"^[0-9a-f]{8}$")
# "spi rd" gives at most 4096 bytes and a request of the proxy takes the same time for any size.
# PROXY_BLOCK leaves room for the 0..7 extra rows that tell the answers apart.
SPI_RD_MAX, FLASH_SIZE = 4096, 0x200000
PROXY_BLOCK, PROXY_TRIES = SPI_RD_MAX - 7 * 16, 4
ROW = re.compile(r"[0-9a-f]{8}(?: [0-9a-f]{8}){3}")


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


class ProxyShell:
    """The "os" shell reached through POST /__tn of devproxy.py: only "os", "up" and "spi rd"."""

    def __init__(self, port):
        self.port = port
        self.seq = 0
        self.alive = False

    def send(self, cmd):
        """The answer of one command. Any failure of the proxy or of Telnet ends the program:
        another attempt could be another login, and a series of them blocks the console."""
        self.alive = False
        c = http.client.HTTPConnection("127.0.0.1", self.port, timeout=90)
        try:
            c.request("POST", "/__tn", body=cmd.encode(), headers={"X-Devproxy": "1"})
            r = c.getresponse()
            text = r.read().decode("latin-1")
        except (OSError, http.client.HTTPException) as ex:
            sys.exit(f"proxy on port {self.port}: {ex}")
        finally:
            c.close()
        if r.status != 200 or text.startswith("ERROR:"):
            sys.exit(f"proxy: {r.status} {text.strip()[:200]} (stopped, not trying again)")
        self.alive = True
        return text

    def ensure_os(self):
        # the proxy sends a command only on a confirmed session; "up" leaves another submenu
        if "OS>" in self.send("os"):
            return
        self.send("up")
        if "OS>" not in self.send("os"):
            sys.exit('proxy: the "os" menu could not be opened')

    def block(self, addr, n):
        # The proxy gives no echo of the command, so the number of rows identifies the answer:
        # every request asks for 0..7 rows more than needed, a different number each time.
        # Output left over from an earlier request has another count, or a second prompt.
        self.seq += 1
        extra = self.seq % 8 * 16
        # at the end of the flash the extra rows are taken before the block
        before = extra if addr + n + extra > FLASH_SIZE else 0
        answer = self.send(f"spi rd {addr - before:x} {n + extra}")
        if answer.count("OS>") != 1:
            raise IOError(f"expected one prompt, got {answer.count('OS>')} @ {addr:x}")
        # whole rows only: log lines are skipped, a row broken by one is missing from the count
        lines = (l.strip() for l in answer.partition("OS>")[0].split("\n"))
        rows = [r for r in lines if ROW.fullmatch(r)]
        if len(rows) != (n + extra) // 16:
            raise IOError(f"expected {(n + extra) // 16} rows, got {len(rows)} @ {addr:x}")
        rows = rows[before // 16:][:n // 16]
        return b"".join(struct.pack("<I", int(w, 16)) for r in rows for w in r.split())

    def read(self, addr, n):
        data = b""
        for at in range(addr, addr + n, PROXY_BLOCK):
            size = min(PROXY_BLOCK, addr + n - at)
            for attempt in range(PROXY_TRIES):
                try:
                    data += self.block(at, size)
                    break
                except IOError as ex:
                    print(ex, flush=True)
                    if attempt == PROXY_TRIES - 1:
                        sys.exit(f"read failed @ {at:x}: no complete answer in {PROXY_TRIES} attempts")
                    self.ensure_os()
        return data

    def leave(self):
        """Back to the main menu, only on a session that still answers."""
        if self.alive:
            self.send("up")


def main():
    ap = argparse.ArgumentParser(description="Read the flash of the repeater into a file.")
    ap.add_argument("out")
    ap.add_argument("start", nargs="?", default="0", help="hex, default 0")
    ap.add_argument("end", nargs="?", default="200000", help="hex, default 200000")
    ap.add_argument("--proxy", type=int, metavar="PORT", help="use devproxy.py on this port, not the serial port")
    args = ap.parse_args()
    out, start, end = args.out, int(args.start, 16), int(args.end, 16)

    if args.proxy is not None:
        shell = ProxyShell(args.proxy)
        try:
            shell.ensure_os()
            dump(shell.read, out, start, end, shell.ensure_os)
        finally:
            shell.leave()
        return

    import serial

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
