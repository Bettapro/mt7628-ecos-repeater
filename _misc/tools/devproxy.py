"""Local authenticated proxy to the repeater, for testing.

Start it and type the admin password once at the prompt (getpass).
The password is never read from argv, environment variables or files,
and it is never printed or logged. The proxy listens on 127.0.0.1 only.

  python _misc/tools/devproxy.py HOST [--port 8765] [--user admin]

  http://127.0.0.1:PORT/<path>        -> proxied to http://HOST/<path> with HTTP Basic auth
  GET  http://127.0.0.1:PORT/__ping   -> "ok" (checks that the proxy is up)
  POST http://127.0.0.1:PORT/__tn     -> body = one CLI command, run over a
                                         persistent Telnet session

CLI commands live in submenus: "net" and "cfg" open them, "up" goes back.

WARNING: POST/GET /firmware_apply.html with ACTION=install writes the flash.
Never send it without the owner's explicit authorization. The proxy does not
block it; this is only documented here.
"""
import argparse, base64, getpass, http.client, socket, sys, threading, time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

HOST = ""
USER = "admin"
PW = ""
AUTH = ""

IAC, DONT, DO, WONT, WILL, SB, SE = 255, 254, 253, 252, 251, 250, 240

HOP_BY_HOP = ("connection", "keep-alive", "proxy-connection", "proxy-authorization",
              "te", "trailer", "transfer-encoding", "upgrade")


class Telnet:
    def __init__(self):
        self.sock = None
        self.lock = threading.Lock()

    def _strip(self, data):
        out = bytearray(); i = 0
        while i < len(data):
            b = data[i]
            if b == IAC and i + 1 < len(data):
                c = data[i + 1]
                if c in (DO, DONT, WILL, WONT) and i + 2 < len(data):
                    # refuse every option the device offers
                    self.sock.sendall(bytes([IAC, WONT if c in (DO, DONT) else DONT, data[i + 2]]))
                    i += 3; continue
                if c == SB:
                    j = data.find(bytes([IAC, SE]), i)
                    i = len(data) if j < 0 else j + 2; continue
                i += 2; continue
            out.append(b); i += 1
        return bytes(out)

    def _read(self, marks, timeout, idle=1.5):
        buf = b""; end = time.time() + timeout
        while time.time() < end:
            self.sock.settimeout(max(0.1, end - time.time()))
            try:
                d = self.sock.recv(4096)
            except socket.timeout:
                break
            if not d:
                raise ConnectionError("telnet closed")
            buf += self._strip(d)
            if any(m in buf for m in marks):
                end = time.time() + idle
        return buf.decode("latin-1")

    def _login(self):
        self.sock = socket.create_connection((HOST, 23), timeout=10)
        self._read([b"Login as:"], 10, 0.3)
        self.sock.sendall(USER.encode() + b"\r\n")
        self._read([b"Password:"], 10, 0.3)
        self.sock.sendall(PW.encode() + b"\r\n")
        r = self._read([b">"], 15)
        if "denied" in r.lower():
            raise ConnectionError("telnet login refused")

    def run(self, cmd, timeout=30):
        with self.lock:
            for attempt in (1, 2):
                try:
                    if self.sock is None:
                        self._login()
                    self.sock.sendall(cmd.encode() + b"\r\n")
                    out = self._read([b">"], timeout)
                    return out.replace(PW, "***") if PW else out
                except (OSError, ConnectionError) as e:
                    try:
                        self.sock.close()
                    except Exception:
                        pass
                    self.sock = None
                    if attempt == 2:
                        return "ERROR: %s" % e


TN = Telnet()


class Handler(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.0"

    def log_message(self, *a):
        pass

    def _body(self):
        n = int(self.headers.get("Content-Length") or 0)
        return self.rfile.read(n) if n else None

    def _send(self, code, data, ctype="text/plain; charset=utf-8", extra=()):
        self.send_response(code)
        self.send_header("Content-Type", ctype)
        self.send_header("Content-Length", str(len(data)))
        for k, v in extra:
            self.send_header(k, v)
        self.end_headers()
        self.wfile.write(data)

    def _proxy(self):
        if self.path == "/__ping":
            return self._send(200, b"ok")
        body = self._body()
        if self.path.startswith("/__tn"):
            out = TN.run((body or b"").decode("utf-8", "replace").strip())
            return self._send(200, out.encode("utf-8"))
        hdrs = {k: v for k, v in self.headers.items()
                if k.lower() not in HOP_BY_HOP + ("host", "authorization", "accept-encoding")}
        hdrs["Authorization"] = AUTH
        try:
            c = http.client.HTTPConnection(HOST, 80, timeout=60)
            c.request(self.command, self.path, body=body, headers=hdrs)
            r = c.getresponse()
            data = r.read()
        except OSError as e:
            return self._send(502, ("proxy error: %s" % e).encode())
        extra = [(k, v) for k, v in r.getheaders()
                 if k.lower() not in HOP_BY_HOP + ("content-length", "content-type", "www-authenticate")]
        self._send(r.status, data, r.getheader("Content-Type") or "application/octet-stream", extra)

    do_GET = do_POST = do_HEAD = _proxy


def main():
    global HOST, USER, PW, AUTH
    ap = argparse.ArgumentParser(description="Local authenticated proxy to the repeater (testing only).")
    ap.add_argument("host", help="repeater address")
    ap.add_argument("--port", type=int, default=8765, help="local port on 127.0.0.1 (default 8765)")
    ap.add_argument("--user", default="admin", help="user for HTTP Basic and Telnet (default admin)")
    args = ap.parse_args()
    HOST, USER = args.host, args.user
    PW = getpass.getpass("Password for %s@%s: " % (USER, HOST))
    AUTH = "Basic " + base64.b64encode(("%s:%s" % (USER, PW)).encode()).decode()
    server = ThreadingHTTPServer(("127.0.0.1", args.port), Handler)
    print("Proxy for %s on http://127.0.0.1:%d (Ctrl-C to stop)" % (HOST, args.port))
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        pass
    finally:
        server.server_close()


if __name__ == "__main__":
    main()
