#!/usr/bin/env python3
"""Host test of _misc/tools/smoke.py against a fake device in this process."""
import subprocess
import sys
import tempfile
import threading
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

repo = Path(__file__).resolve().parents[1]
SMOKE = repo / '_misc/tools/smoke.py'


class Fake(BaseHTTPRequestHandler):
    case = ''
    seen = []

    def log_message(self, *a):
        pass

    def answer(self, status, body):
        self.send_response(status)
        self.send_header('Content-Length', str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def do_GET(self):
        Fake.seen.append(('GET', self.path, b''))
        if Fake.case == 'auth':
            return self.answer(401, b'unauthorized')
        if Fake.case == 'proxy':
            return self.answer(502, b'proxy error')
        if self.path == '/wifi_state.html':
            return self.answer(200, b'<html>' if Fake.case == 'json' else b'{"version":"9.9.9"}')
        if self.path == '/log.html' and Fake.case == 'empty':
            return self.answer(200, b'')
        if self.path == '/routes.html' and Fake.case == 'missing':
            return self.answer(404, b'not found')
        self.answer(200, b'content')

    def do_POST(self):
        body = self.rfile.read(int(self.headers['Content-Length']))
        Fake.seen.append(('POST', self.path, body))
        self.answer(200, b'ERROR: bad image' if Fake.case == 'image' else b'OK')


def smoke(case, *extra):
    Fake.case = case
    Fake.seen = []
    r = subprocess.run([sys.executable, str(SMOKE), url] + list(extra), stdout=subprocess.PIPE,
                       stderr=subprocess.STDOUT, text=True, timeout=60)
    return r.returncode, r.stdout


server = ThreadingHTTPServer(('127.0.0.1', 0), Fake)
threading.Thread(target=server.serve_forever, daemon=True).start()
url = 'http://127.0.0.1:%d' % server.server_address[1]

with tempfile.TemporaryDirectory(prefix='tomada-smoke-') as temp:
    image = Path(temp) / 'test.img'
    image.write_bytes(b'\x27\x05\x19\x56\x00\r\nimage')

    code, out = smoke('', '--version', '9.9.9', '--image', str(image))
    assert code == 0 and 'FAIL' not in out and all(line.startswith('OK  ') for line in out.splitlines()), out
    gets = [path for method, path, _ in Fake.seen if method == 'GET']
    posts = [(path, body) for method, path, body in Fake.seen if method == 'POST']
    web = repo / 'ra305x_ap_adv/ra305x_router/websrc/web'
    expected = {'/' + p.name for p in web.iterdir() if p.is_file()
                and not p.name.endswith('_apply.html') and p.name not in ('config_restore.html', 'wifi_scan.html', 'wifi_key.html', 'config_backup.html')}
    assert sorted(gets) == sorted(expected), gets
    assert len(out.splitlines()) == len(expected) + 2, out  # one line per check: the version and the image too
    assert len(posts) == 1 and posts[0][0] == '/firmware_apply.html?ACTION=check'
    assert b'name="firmware"' in posts[0][1] and image.read_bytes() in posts[0][1]

    code, out = smoke('')
    assert code == 0 and 'not compared' in out and all(method == 'GET' for method, _, _ in Fake.seen), out
    code, out = smoke('', '--version', '1.0.0')
    assert code == 1 and 'FAIL version: 9.9.9, expected 1.0.0' in out, out
    code, out = smoke('auth')
    assert code == 1 and 'devproxy.py' in out and len(out.splitlines()) == 1 and len(Fake.seen) == 1, out
    code, out = smoke('proxy')
    assert code == 1 and 'no answer' in out and len(out.splitlines()) == 1 and len(Fake.seen) == 1, out
    code, out = smoke('json')
    assert code == 1 and 'FAIL status JSON' in out, out
    code, out = smoke('empty')
    assert code == 1 and 'FAIL log.html: status 200, 0 bytes' in out, out
    code, out = smoke('missing')
    assert code == 1 and 'FAIL routes.html: status 404' in out, out
    code, out = smoke('image', '--image', str(image))
    assert code == 1 and 'FAIL image check' in out and 'ERROR: bad image' in out, out

server.shutdown()
server.server_close()
code, out = smoke('')
assert code == 1 and 'no answer' in out, out

# reads and the validation of an image only
source = SMOKE.read_text(encoding='utf-8')
assert source.count('ACTION=') == source.count('ACTION=check') and 'setup_apply' not in source and 'getpass' not in source
print('PASS: device smoke script (status and version, pages, image check only, 401, wrong version, no answer, proxy 502)')
