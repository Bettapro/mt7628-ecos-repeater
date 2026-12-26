#!/usr/bin/env python3
"""Host test of _misc/tools/devproxy.py against a fake Telnet and HTTP device in this process."""
import contextlib
import http.client
import io
import socket
import sys
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / '_misc/tools'))
import devproxy  # noqa: E402

SECRET = 'S3cret-pw'


class FakeTelnet:
    """One case for every connection; records what each one received."""

    def __init__(self):
        self.case = 'ok'
        self.sessions = []
        self.sock = socket.create_server(('127.0.0.1', 0))
        threading.Thread(target=self.accept, daemon=True).start()

    def accept(self):
        while True:
            c = self.sock.accept()[0]
            got = []
            self.sessions.append(got)
            threading.Thread(target=self.serve, args=(c, got, self.case), daemon=True).start()

    def serve(self, c, got, case):
        lines = c.makefile('rb')

        def ask(prompt):
            c.sendall(prompt)
            line = lines.readline()
            if line:
                got.append(line.strip().decode())
            return line

        with c, lines, contextlib.suppress(OSError):
            if not ask(b'hello\r\n' if case == 'nologin' else b'Login as:'):
                return
            if not ask(b'hello\r\n' if case == 'nopassword' else b'Password:'):
                return
            if case.startswith('denied'):
                c.sendall(b'Access denied\r\n')
                if case == 'denied-close':
                    return
                ask(b'Login as:')
                return
            prompt = b'hello\r\n' if case == 'noshell' else b'CMD>'
            while ask(prompt):
                prompt = b'output ' + SECRET.encode() + b'\r\nCMD>'
                if case == 'drop':   # one answer, then the session goes stale
                    c.sendall(prompt)
                    return


class Device(BaseHTTPRequestHandler):
    def log_message(self, *a):
        pass

    seen = {}

    def do_GET(self):
        type(self).seen = {k: self.headers.get(k) for k in ('Origin', 'Referer')}
        self.send_response(200)
        self.end_headers()
        self.wfile.write(('page %s %s' % (self.path, self.headers.get('Authorization'))).encode())


def serve(handler):
    s = ThreadingHTTPServer(('127.0.0.1', 0), handler)
    threading.Thread(target=s.serve_forever, daemon=True).start()
    return s


telnet = FakeTelnet()
device = serve(Device)
devproxy.HOST, devproxy.PW, devproxy.AUTH = '127.0.0.1', SECRET, 'Basic x'
devproxy.HTTP_PORT, devproxy.TELNET_PORT = device.server_address[1], telnet.sock.getsockname()[1]
devproxy.PROMPT_WAIT = devproxy.LOGIN_WAIT = 0.5
devproxy.IDLE_WAIT = 0.1
proxy = serve(devproxy.Handler)
port = proxy.server_address[1]
LOCAL = '127.0.0.1:%d' % port


def call(method, path, headers, body=None):
    c = http.client.HTTPConnection('127.0.0.1', port, timeout=20)
    c.putrequest(method, path, skip_host=True, skip_accept_encoding=True)
    for k, v in dict({'Host': LOCAL}, **headers).items():
        c.putheader(k, v)
    if body is not None:
        c.putheader('Content-Length', str(len(body)))
    c.endheaders(body)
    r = c.getresponse()
    return r.status, r.read().decode()


def command(case, **headers):
    telnet.case = case
    devproxy.TN._close()
    devproxy.TN.denied = False
    del telnet.sessions[:]
    return call('POST', '/__tn', dict({'X-Devproxy': '1'}, **headers), b'cpuload')


def settled():
    time.sleep(0.2)   # the fake records what it receives in its own thread
    return telnet.sessions


# who may run a command
for bad in ({'X-Devproxy': '0'}, {'Host': 'evil.example:%d' % port}, {'Host': '127.0.0.1:1'},
            {'Origin': 'http://evil.example'}, {'Origin': 'null'}):
    status, _ = command('ok', **bad)
    assert status == 403 and not settled(), (bad, status)
assert call('POST', '/__tn', {}, b'cpuload')[0] == 403 and not settled(), 'no header'
assert call('GET', '/__tn', {'X-Devproxy': '1'})[0] == 403 and not settled(), 'GET'
for good in ({}, {'Host': 'localhost:%d' % port}, {'Origin': 'http://' + LOCAL}):
    status, out = command('ok', **good)
    assert status == 200 and 'output ***' in out and SECRET not in out, (good, status, out)
    assert settled() == [['admin', SECRET, 'cpuload']], telnet.sessions

# the login sends nothing without its prompt, and a login that failed is not repeated
for case, sent in (('nologin', []), ('nopassword', ['admin']), ('noshell', ['admin', SECRET]),
                   ('denied', ['admin', SECRET]), ('denied-close', ['admin', SECRET])):
    status, out = command(case)
    assert status == 200 and out.startswith('ERROR:') and SECRET not in out, (case, out)
    assert settled() == [sent], (case, telnet.sessions)
    if case.startswith('denied'):
        assert 'refused' in out, out
        status, out = call('POST', '/__tn', {'X-Devproxy': '1'}, b'cpuload')
        assert 'restart the proxy' in out and len(settled()) == 1, (case, out, telnet.sessions)

# a session that went stale is opened again once
status, out = command('drop')
assert 'output' in out, out
status, out = call('POST', '/__tn', {'X-Devproxy': '1'}, b'mbuf')
assert 'output' in out and len(settled()) == 2 and telnet.sessions[1] == ['admin', SECRET, 'mbuf'], (out, telnet.sessions)

# a browser GET needs nothing new
status, out = call('GET', '/index.html', {'Origin': 'http://' + LOCAL})
assert status == 200 and out == 'page /index.html Basic x', (status, out)
# a page opened through the proxy is the device's own page; another site stays another site
for sent, want in (('http://' + LOCAL, 'http://' + devproxy.HOST),
                   ('http://localhost:%d' % port, 'http://' + devproxy.HOST),
                   ('http://' + LOCAL + '0', 'http://' + LOCAL + '0'),
                   ('http://' + LOCAL + '.evil.example', 'http://' + LOCAL + '.evil.example'),
                   ('http://evil.example', 'http://evil.example'), ('null', 'null')):
    call('GET', '/index.html', {'Origin': sent, 'Referer': sent + '/index.html'})
    assert Device.seen == {'Origin': want, 'Referer': want + '/index.html'}, (sent, Device.seen)
assert call('GET', '/__ping', {}) == (200, 'ok')
assert call('GET', '/__ping', {'Host': 'localhost:%d' % port}) == (200, 'ok')

# every request needs a local Host, or a name rebound to 127.0.0.1 reaches the device
for host in ('evil.example:%d' % port, '127.0.0.1:1', '127.0.0.1', ''):
    for method, path, body in (('GET', '/index.html', None), ('GET', '/__ping', None),
                               ('POST', '/setup_apply.html', b'a=1')):
        status, out = call(method, path, {'Host': host}, body)
        assert status == 403 and 'Basic' not in out, (host, method, path, status, out)

# a client that goes away before the answer leaves no traceback
for error in (ConnectionAbortedError, ConnectionResetError, BrokenPipeError):
    def gone(self, error=error):
        raise error()
    original, BaseHTTPRequestHandler.handle = BaseHTTPRequestHandler.handle, gone
    try:
        h = object.__new__(devproxy.Handler)
        err = io.StringIO()
        with contextlib.redirect_stderr(err):
            h.handle()
        assert h.close_connection and not err.getvalue()
    finally:
        BaseHTTPRequestHandler.handle = original

print('PASS devproxy')
