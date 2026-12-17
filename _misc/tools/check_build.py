#!/usr/bin/env python3
# Checks a build copied to build-out/ before it is published (see CLAUDE.md, "Test e build"):
#   - eCos_LV-WR01M_<ver>.img: uImage magic, header CRC, data CRC, data size = file size - 64;
#   - xrouter_<ver>.elf present (symbol map for crash dumps);
#   - test_<ver>.log: PASS count, no traceback or FAIL;
#   - compiler warnings of kernel_<ver>.log and module_<ver>.log against the previous version
#     (line numbers dropped, so moved code does not count as new).
# Prints size, SHA256, build time (UTC, from the uImage header) and the new warnings.
#
# Usage: python _misc/tools/check_build.py 3.6.7 [--prev 3.6.6] [--dir _misc/build]
# (run from the repository root; the default folder is _misc/build/ of the repository)
# Exit status 1 when a check fails; new warnings are reported but do not fail.
import argparse
import hashlib
import os
import re
import struct
import sys
import time
import zlib

MAGIC = 0x27051956


def check_image(path):
    data = open(path, "rb").read()
    errors = []
    if len(data) < 64:
        return data, ["shorter than a uImage header"], None
    magic, hcrc, stamp, size, _load, _ep, dcrc = struct.unpack(">IIIIIII", data[:28])
    if magic != MAGIC:
        errors.append("magic %08x, not %08x" % (magic, MAGIC))
    head = data[:4] + b"\0\0\0\0" + data[8:64]
    if zlib.crc32(head) & 0xFFFFFFFF != hcrc:
        errors.append("header CRC wrong")
    if size != len(data) - 64:
        errors.append("data size %d, file size - 64 is %d" % (size, len(data) - 64))
    if zlib.crc32(data[64:64 + size]) & 0xFFFFFFFF != dcrc:
        errors.append("data CRC wrong")
    return data, errors, stamp


def version_key(v):
    return [int(x) if x.isdigit() else x for x in re.split(r"[.]", v)]


def previous(d, ver):
    vs = [m.group(1) for m in (re.match(r"module_(\d+(?:\.\d+)+)\.log$", f) for f in os.listdir(d)) if m]
    vs = [v for v in vs if version_key(v) < version_key(ver)]
    return max(vs, key=version_key) if vs else None


def warnings(path):
    if not os.path.isfile(path):
        return None
    out = set()
    for line in open(path, encoding="utf-8", errors="replace"):
        if "warning:" in line:
            out.add(re.sub(r":\d+(:\d+)?:", ":", line.strip()))
    return out


def main():
    ap = argparse.ArgumentParser(description="check a build in _misc/build/ before publishing it")
    ap.add_argument("version")
    ap.add_argument("--prev", help="version to compare the warnings with (default: the latest older one in the folder)")
    ap.add_argument("--dir", default=os.path.join(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))), "_misc", "build"))
    a = ap.parse_args()
    d, v, ok = a.dir, a.version, True

    img = os.path.join(d, "eCos_LV-WR01M_%s.img" % v)
    if not os.path.isfile(img):
        sys.exit("missing " + img)
    data, errors, stamp = check_image(img)
    for e in errors:
        print("FAIL image: " + e)
    ok = ok and not errors
    print("image %s: %d bytes, SHA256 %s, built %s UTC%s" % (os.path.basename(img), len(data), hashlib.sha256(data).hexdigest(),
          time.strftime("%Y-%m-%d %H:%M:%S", time.gmtime(stamp)) if stamp else "?", "" if errors else ", uImage header and CRCs correct"))

    elf = os.path.join(d, "xrouter_%s.elf" % v)
    if not os.path.isfile(elf):
        print("FAIL missing " + elf)
        ok = False

    log = os.path.join(d, "test_%s.log" % v)
    if os.path.isfile(log):
        text = open(log, encoding="utf-8", errors="replace").read()
        bad = [l for l in text.splitlines() if l.startswith(("Traceback", "FAIL", "AssertionError"))]
        print("tests: %d PASS%s" % (sum(1 for l in text.splitlines() if l.startswith("PASS")), ", " + bad[0] if bad else ""))
        skips = [l for l in text.splitlines() if l.startswith("SKIP")]
        for l in skips:
            print("  " + l)
        ok = ok and not bad
    else:
        print("FAIL missing " + log)
        ok = False

    prev = a.prev or previous(d, v)
    for part in ("kernel", "module"):
        new = warnings(os.path.join(d, "%s_%s.log" % (part, v)))
        old = warnings(os.path.join(d, "%s_%s.log" % (part, prev))) if prev else None
        if new is None:
            print("FAIL missing %s_%s.log" % (part, v))
            ok = False
        elif old is None:
            print("%s: %d warnings, no older log to compare with" % (part, len(new)))
        else:
            added = sorted(new - old)
            print("%s: %d warnings, %d new compared with %s" % (part, len(new), len(added), prev))
            for w in added:
                print("  + " + w)
    print("OK" if ok else "FAILED")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
