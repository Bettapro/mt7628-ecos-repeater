#!/usr/bin/env python3
"""Host test of the flash backup: _misc/tools/dump.py (no serial port) and verify_backup.py."""
import contextlib
import http.server
import io
import struct
import subprocess
import sys
import tempfile
import threading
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
flash[0x40004:0x4000a] = b'\x02\x00\x00\x00\x00\x01'   # made-up MAC
flash[0x40010:0x40040] = bytes(range(1, 49))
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

# --proxy, against a fake devproxy.py on a free port
class FakeProxy(http.server.BaseHTTPRequestHandler):
    """fault(command, answer) returns the answer to send for the n-th "spi rd"."""

    def log_message(self, *a):
        pass

    def do_POST(self):
        s = self.server
        cmd = self.rfile.read(int(self.headers['Content-Length'])).decode()
        s.commands.append(cmd)
        assert self.path == '/__tn' and self.headers['X-Devproxy'] == '1'
        if s.denied:
            answer = 'ERROR: telnet login refused'
        elif cmd == 'os':
            s.menu = 'OS'
            answer = 'OS>\nOS>'   # as the real one: no echo
        elif cmd == 'up':
            s.menu = 'CMD'
            answer = 'CMD>'
        else:
            assert s.menu == 'OS' and cmd.startswith('spi rd '), cmd
            addr, n = int(cmd.split()[2], 16), int(cmd.split()[3])
            assert n <= 4096 and n % 16 == 0 and addr + n <= len(flash), cmd
            words = struct.unpack(f'<{n // 4}I', flash[addr:addr + n])
            rows = [''.join(f'{w:08x} ' for w in words[i:i + 4]) for i in range(0, len(words), 4)]
            answer = '\r\n'.join(rows) + '\r\n\r\n\r\n\r\nOS>'
            s.reads += 1
            answer = s.fault(s.reads, answer)
        body = answer.encode('latin-1')
        self.send_response(200)
        self.send_header('Content-Length', str(len(body)))
        self.end_headers()
        self.wfile.write(body)


def run_proxy(out, fault=lambda i, a: a, denied=False, start=0x40000, end=0x50000):
    server = http.server.HTTPServer(('127.0.0.1', 0), FakeProxy)
    server.commands, server.menu, server.reads = [], 'CMD', 0
    server.fault, server.denied = fault, denied
    thread = threading.Thread(target=server.serve_forever, daemon=True)
    thread.start()
    try:
        r = subprocess.run([sys.executable, '-B', str(tools / 'dump.py'), str(out), f'{start:x}', f'{end:x}',
                            '--proxy', str(server.server_address[1])],
                           stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, timeout=60)
    finally:
        server.shutdown()
        server.server_close()
    return r.returncode, r.stdout, server.commands


def log_lines(i, answer):
    lines = answer.split('\n')
    lines.insert(3, 'wlan: station joined\r')
    lines.insert(1, 'deadbeef link up')
    return '\n'.join(lines)


cal = flash[0x40000:0x50000]
blocks = len(cal) // dump.CHUNK * len(range(0, dump.CHUNK, dump.PROXY_BLOCK))
with tempfile.TemporaryDirectory(prefix='tomada-proxy-') as temp:
    out = Path(temp) / 'calibration.bin'
    code, text, commands = run_proxy(out)
    assert code == 0 and out.read_bytes() == cal, text[-500:]
    assert commands[0] == 'os' and commands[-1] == 'up', commands[:3]
    # two real reads of every block
    assert sum(c.startswith('spi rd ') for c in commands) == 2 * blocks
    code, text = verify(out)
    assert code == 0 and 'CALIBRATION BACKUP VALID' in text, text
    assert f'calibration CRC32 {zlib.crc32(cal):08x}' in text, text

    # log lines between the rows are skipped; one inside a row makes the block read again
    out = Path(temp) / 'noisy.bin'

    def noisy(i, answer):
        answer = log_lines(i, answer)
        if i != 3:
            return answer
        return answer.replace(' ', ' arp: timeout\n', 6)

    code, text, commands = run_proxy(out, noisy)
    assert code == 0 and out.read_bytes() == cal and 'rows, got' in text, text[-500:]

    # a cut answer; the previous answer instead of the new one; both in one answer
    out = Path(temp) / 'cut.bin'
    last = {}

    def cut(i, answer):
        previous, last['answer'] = last.get('answer'), answer
        if i == 2:
            return answer[:len(answer) // 2]
        if i == 5:
            return previous
        return previous + answer if i == 8 else answer

    code, text, commands = run_proxy(out, cut)
    assert code == 0 and out.read_bytes() == cal, text[-500:]
    assert 'got 0 @' in text and 'rows, got' in text and 'got 2 @' in text, text[-500:]

    # the last block of the flash: the extra rows are read before it
    out = Path(temp) / 'last.bin'
    code, text, commands = run_proxy(out, start=0x1fe000, end=0x200000)
    assert code == 0 and out.read_bytes() == flash[0x1fe000:], text[-500:]

    # an answer that is always cut: a limited number of attempts, then back to the main menu
    out = Path(temp) / 'broken.bin'
    code, text, commands = run_proxy(out, lambda i, a: a[:100])
    assert code == 1 and f'in {dump.PROXY_TRIES} attempts' in text, text[-500:]
    assert sum(c.startswith('spi rd ') for c in commands) == dump.PROXY_TRIES and commands[-1] == 'up'
    assert out.stat().st_size == 0

    # refused login: one request, nothing else
    code, text, commands = run_proxy(Path(temp) / 'denied.bin', denied=True)
    assert code == 1 and 'login refused' in text and commands == ['os'], (text, commands)

    # calibration copies that are not valid
    record = Path(temp) / 'calibration.bin.verified'
    good = record.read_text()
    out = Path(temp) / 'calibration.bin'
    for bad, message in ((b'\0\0' + cal[2:], 'chip code'), (cal[:4] + bytes(6) + cal[10:], 'valid Wi-Fi MAC'),
                         (cal[:10] + b'\xff' * (len(cal) - 10), 'not blank')):
        out.write_bytes(bad)
        code, text = verify(out)
        assert code == 1 and 'ERR  ' in text and message in text and 'NOT VALID' in text, text
    # the limit of ramboot cal-restore: 32 bytes neither 00 nor FF in the first 0x200
    for extra, valid in ((27, False), (28, True)):   # 4 more in the chip code and MAC
        few = cal[:10] + bytes(22) + b'\x11' * extra
        out.write_bytes(few + b'\xff' * (0x200 - len(few)) + cal[0x200:])
        code, text = verify(out)
        assert ('OK   calibration data not blank' in text) == valid and (code == 1) != valid, text
    out.write_bytes(cal[:-1] + bytes([cal[-1] ^ 1]))
    code, text = verify(out)
    assert code == 2 and 'NOT VERIFIED' in text, text
    out.write_bytes(cal)
    record.unlink()
    assert verify(out)[0] == 2
    record.write_text(good)
    assert verify(out)[0] == 0

print('PASS dump and verify_backup')
