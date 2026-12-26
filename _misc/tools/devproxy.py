"""Local authenticated proxy to the repeater, for testing.

Start it and type the admin password once at the prompt (getpass).
The password is never read from argv, environment variables or files,
and it is never printed or logged. The proxy listens on 127.0.0.1 only.

  python _misc/tools/devproxy.py HOST [--port 8765] [--user admin]

  http://127.0.0.1:PORT/<path>        -> proxied to http://HOST/<path> with HTTP Basic auth
  GET  http://127.0.0.1:PORT/__ping   -> "ok" (checks that the proxy is up)
  POST http://127.0.0.1:PORT/__tn     -> body = one CLI command, run over a
                                         persistent Telnet session. It needs the
                                         header "X-Devproxy: 1" and a local Origin,
                                         if sent; else 403:
    curl -H "X-Devproxy: 1" --data "cpuload" http://127.0.0.1:PORT/__tn

Every request needs the Host 127.0.0.1:PORT or localhost:PORT, else 403
(a page of another site cannot reach the device through a DNS name).
A refused Telnet login is never tried again: restart the proxy.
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
HTTP_PORT, TELNET_PORT = 80, 23
PROMPT_WAIT, LOGIN_WAIT = 10, 15   # seconds for the Telnet prompts and for the login answer
IDLE_WAIT = 1.5   # quiet time that ends an answer
# the client went away before the answer: nothing to report
GONE = (ConnectionAbortedError, ConnectionResetError, BrokenPipeError)

IAC, DONT, DO, WONT, WILL, SB, SE = 255, 254, 253, 252, 251, 250, 240

HOP_BY_HOP = ("connection", "keep-alive", "proxy-connection", "proxy-authorization",
              "te", "trailer", "transfer-encoding", "upgrade")


class LoginError(ConnectionError):
    """The login did not complete: never tried again for the same command."""


class Telnet:
    def __init__(self):
        self.sock = None
        self.denied = False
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

    def _read(self, marks, timeout, idle=None):
        buf = b""; end = time.time() + timeout
        while time.time() < end:
            self.sock.settimeout(max(0.1, end - time.time()))
            try:
                d = self.sock.recv(4096)
            except socket.timeout:
                break
            if not d:
                # the device may close right after a complete answer
                if any(m in buf for m in marks) or b"denied" in buf.lower():
                    break
                raise ConnectionError("telnet closed")
            buf += self._strip(d)
            if any(m in buf for m in marks):
                end = time.time() + (IDLE_WAIT if idle is None else idle)
        return buf.decode("latin-1")

    def _close(self):
        if self.sock is not None:
            try:
                self.sock.close()
            except OSError:
                pass
            self.sock = None

    def _login(self):
        if self.denied:
            raise LoginError("telnet login was refused: not trying again, restart the proxy")
        self.sock = socket.create_connection((HOST, TELNET_PORT), timeout=10)
        # nothing is sent unless the device asked for it
        if "Login as:" not in self._read([b"Login as:"], PROMPT_WAIT, 0.3):
            raise LoginError("no login prompt: nothing sent")
        self.sock.sendall(USER.encode() + b"\r\n")
        if "Password:" not in self._read([b"Password:"], PROMPT_WAIT, 0.3):
            raise LoginError("no password prompt: password not sent")
        self.sock.sendall(PW.encode() + b"\r\n")
        r = self._read([b">", b"denied"], LOGIN_WAIT)
        if "denied" in r.lower():
            self.denied = True
            raise LoginError("telnet login refused")
        if ">" not in r:
            raise LoginError("no prompt after the login: command not sent")

    def run(self, cmd, timeout=30):
        with self.lock:
            while True:
                # only a session left over from an earlier command is worth one reconnection
                reused = self.sock is not None
                try:
                    if not reused:
                        self._login()
                    self.sock.sendall(cmd.encode() + b"\r\n")
                    out = self._read([b">"], timeout)
                    return out.replace(PW, "***") if PW else out
                except OSError as e:
                    self._close()
                    if not reused:
                        return "ERROR: %s" % e


TN = Telnet()


class Handler(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.0"

    def log_message(self, *a):
        pass

    def handle(self):
        try:
            super().handle()
        except GONE:
            self.close_connection = True

    def _hosts(self):
        port = self.server.server_address[1]
        return ["%s:%d" % (name, port) for name in ("127.0.0.1", "localhost")]

    def _local(self):
        """True for a command sent on purpose by a local tool, not by a web page of another site."""
        origin = self.headers.get("Origin")
        return (self.headers.get("X-Devproxy") == "1"
                and (origin is None or origin.lower() in ["http://" + h for h in self._hosts()]))

    def _origin(self, value):
        """The device refuses a POST from another site: a page opened through this proxy counts
        as its own. Any other origin is passed unchanged, so the device still refuses it."""
        for h in self._hosts():
            own = "http://" + h
            if value.lower() == own or value.lower().startswith(own + "/"):
                return "http://" + HOST + value[len(own):]
        return value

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
        body = self._body()
        # against DNS rebinding: a name of another site that resolves to this machine
        if (self.headers.get("Host") or "").lower() not in self._hosts():
            return self._send(403, b"refused: Host must be 127.0.0.1 or localhost with the proxy port")
        if self.path == "/__ping":
            return self._send(200, b"ok")
        if self.path.startswith("/__tn"):
            if self.command != "POST" or not self._local():
                return self._send(403, b"refused: POST with the header X-Devproxy: 1 from this machine")
            out = TN.run((body or b"").decode("utf-8", "replace").strip())
            return self._send(200, out.encode("utf-8"))
        hdrs = {k: v for k, v in self.headers.items()
                if k.lower() not in HOP_BY_HOP + ("host", "authorization", "accept-encoding")}
        for k in hdrs:
            if k.lower() in ("origin", "referer"):
                hdrs[k] = self._origin(hdrs[k])
        hdrs["Authorization"] = AUTH
        try:
            c = http.client.HTTPConnection(HOST, HTTP_PORT, timeout=60)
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
