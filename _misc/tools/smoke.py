#!/usr/bin/env python3
"""Smoke check of a running device, through _misc/tools/devproxy.py.

Start the proxy first (it asks for the admin password; this script never handles it):
  python _misc/tools/devproxy.py HOST
  python _misc/tools/smoke.py [URL] [--version 3.6.23] [--image FILE]

Checks: the status JSON and the firmware version, every page file of websrc/web (200, not
empty) and, with --image, the validation of a firmware image on the device (ACTION=check).
Only reads and that validation: nothing is written, run or restarted.
One line per check; exit code 0 when all pass, 1 otherwise.
"""
import argparse
import http.client
import json
import sys
import urllib.error
import urllib.request
import uuid
from pathlib import Path

WEB = Path(__file__).resolve().parents[2] / "ra305x_ap_adv/ra305x_router/websrc/web"
# pages that answer only a POST (*_apply.html too)
POST_ONLY = ("config_restore.html", "wifi_scan.html", "wifi_key.html")
# the settings backup holds the passwords: never downloaded
SECRET = ("config_backup.html",)

# the proxy is on this machine: no system HTTP proxy in between
OPENER = urllib.request.build_opener(urllib.request.ProxyHandler({}))


class Stop(Exception):
    """The device cannot be checked at all."""


def request(base, path, data=None, ctype=None, timeout=30):
    """(status, body) of a GET, or of a POST when data is given. Status 0: no answer."""
    req = urllib.request.Request(base + path, data=data, headers={"Content-Type": ctype} if ctype else {})
    try:
        with OPENER.open(req, timeout=timeout) as r:
            return r.status, r.read()
    except urllib.error.HTTPError as e:
        if e.code == 401:
            raise Stop("401 authentication required: point this script at devproxy.py "
                       "(python _misc/tools/devproxy.py HOST), or restart it if the password was mistyped")
        return e.code, e.read()
    except (OSError, http.client.HTTPException) as e:
        return 0, str(e).encode()


def short(body):
    return " ".join(body.decode("utf-8", "replace").split())[:120]


def report(name, ok, detail):
    print("%s %s: %s" % ("OK  " if ok else "FAIL", name, detail), flush=True)
    return ok


def check_state(base, version):
    status, body = request(base, "/wifi_state.html")
    if status in (0, 502):   # 502: devproxy.py runs, the device does not answer it
        raise Stop("no answer from %s (%s): is devproxy.py running?" % (base, short(body)))
    try:
        state = json.loads(body.decode("utf-8", "replace"))
        found = state["version"]
    except (ValueError, KeyError, TypeError):
        report("status JSON", False, "status %d, not a state with a version: %s" % (status, short(body)))
        return False
    ok = report("status JSON", status == 200, "status %d, %d bytes" % (status, len(body)))
    if version is None:
        return report("version", True, "%s (not compared, no --version)" % found) and ok
    return report("version", found == version, "%s, expected %s" % (found, version)) and ok


def check_page(base, name):
    status, body = request(base, "/" + name)
    ok = status == 200 and bool(body) and not body.startswith(b"ERROR:")
    # only sizes: config_backup.html holds the passwords of the device
    return report(name, ok, "status %d, %d bytes" % (status, len(body)) if ok or status != 200 or not body
                  else short(body))


def check_image(base, path):
    boundary = uuid.uuid4().hex
    data = (("--%s\r\nContent-Disposition: form-data; name=\"firmware\"; filename=\"firmware.img\"\r\n"
             "Content-Type: application/octet-stream\r\n\r\n" % boundary).encode()
            + path.read_bytes() + ("\r\n--%s--\r\n" % boundary).encode())
    status, body = request(base, "/firmware_apply.html?ACTION=check", data,
                           "multipart/form-data; boundary=" + boundary, timeout=120)
    ok = status == 200 and body.strip() == b"OK"
    return report("image check", ok, "%s, status %d: %s" % (path.name, status, short(body)))


def main():
    ap = argparse.ArgumentParser(description="Smoke check of a running device through devproxy.py (reads only).")
    ap.add_argument("url", nargs="?", default="http://127.0.0.1:8765", help="base URL (default: %(default)s)")
    ap.add_argument("--version", help="firmware version the device must report")
    ap.add_argument("--image", type=Path, help="firmware image the device must accept (validation only)")
    args = ap.parse_args()
    base = args.url.rstrip("/")
    if args.image and not args.image.is_file():
        ap.error("no such image: %s" % args.image)
    pages = sorted(p.name for p in WEB.iterdir()
                   if p.is_file() and not p.name.endswith("_apply.html") and p.name not in POST_ONLY + SECRET
                   and p.name != "wifi_state.html")
    try:
        results = [check_state(base, args.version)]
        results += [check_page(base, name) for name in pages]
        if args.image:
            results.append(check_image(base, args.image))
    except Stop as e:
        print("FAIL %s" % e)
        return 1
    return 0 if all(results) else 1


if __name__ == "__main__":
    sys.exit(main())
