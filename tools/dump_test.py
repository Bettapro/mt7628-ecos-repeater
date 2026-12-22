#!/usr/bin/env python3
"""Host test of the flash backup: _misc/tools/dump.py (no serial port) and verify_backup.py."""
import contextlib
import io
import struct
import subprocess
import sys
import tempfile
import zlib
from pathlib import Path

tools = Path(__file__).resolve().parents[1] / '_misc/tools'
sys.dont_write_bytecode = True
sys.path.insert(0, str(tools))
import dump  # noqa: E402

# a flash that verify_backup.py accepts
flash = bytearray(0x200000)
flash[0x100:0x10c] = b'U-Boot 1.1.3'
flash[0x40000:0x40002] = b'\x28\x76'
flash[0x41000:0x41100] = bytes(range(256))
data = b'firmware' * 100
head = bytearray(struct.pack('>7I', 0x27051956, 0, 0, len(data), 0, 0, zlib.crc32(data))) + bytes(36)
head[4:8] = struct.pack('>I', zlib.crc32(bytes(head)))
flash[0x50000:0x50000 + 64 + len(data)] = bytes(head) + data
flash = bytes(flash)


class Reader:
    """bad: {address: how many reads of that block come back with a wrong byte}"""

    def __init__(self, bad=None):
        self.bad = dict(bad or {})
        self.reads = []

    def __call__(self, addr, n):
        self.reads.append(addr)
        block = flash[addr:addr + n]
        if self.bad.get(addr, 0):
            self.bad[addr] -= 1
            return bytes([block[0] ^ self.bad[addr] % 250 + 1]) + block[1:]
        return block


def run_dump(reader, out, start=0, end=0x60000):
    with contextlib.redirect_stdout(io.StringIO()) as log:
        dump.dump(reader, str(out), start, end)
    return log.getvalue()


def verify(path):
    r = subprocess.run([sys.executable, '-B', str(tools / 'verify_backup.py'), str(path)],
                       stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, timeout=60)
    return r.returncode, r.stdout


with tempfile.TemporaryDirectory(prefix='tomada-dump-') as temp:
    out = Path(temp) / 'flash.bin'
    reader = Reader({0x40000: 1})   # one wrong read of the calibration
    log = run_dump(reader, out, end=0x200000)
    assert out.read_bytes() == flash and 'reads differ @ 40000' in log, log[-500:]
    for addr in range(0, 0x60000, dump.CHUNK):
        expected = 1 if addr < 0x30000 or addr >= 0x50000 else 4 if addr == 0x40000 else 2
        assert reader.reads.count(addr) == expected, (hex(addr), reader.reads.count(addr))
    code, text = verify(out)
    assert code == 0 and 'BACKUP VALID' in text and 'not verified' not in text, text

    # a corrupted byte of the calibration after the dump
    broken = bytearray(flash)
    broken[0x41010] ^= 1
    out.write_bytes(bytes(broken))
    code, text = verify(out)
    assert code == 2 and 'calibration not verified' in text and 'BACKUP VALID' not in text, text

    # no record, or a record that does not cover the whole area
    out.write_bytes(flash)
    record = Path(str(out) + '.verified')
    record.write_text(''.join(record.read_text().splitlines(True)[:-1]))
    code, text = verify(out)
    assert code == 2 and 'calibration not verified' in text, text
    record.unlink()
    code, text = verify(out)
    assert code == 2 and 'calibration not verified' in text, text

    # a resumed dump keeps the record of the first part
    out = Path(temp) / 'resumed.bin'
    run_dump(Reader(), out, end=0x42000)
    run_dump(Reader(), out, end=0x200000)
    assert verify(out)[0] == 0

    # reads that never agree: stop, without writing the block
    out = Path(temp) / 'unstable.bin'
    try:
        run_dump(Reader({0x32000: 1000}), out)
        raise AssertionError('unstable reads accepted')
    except SystemExit as e:
        assert '32000' in str(e), e
    assert out.stat().st_size == 0x32000

print('PASS dump and verify_backup')
