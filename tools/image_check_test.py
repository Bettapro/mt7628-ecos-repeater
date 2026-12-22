#!/usr/bin/env python3
"""Host test of the image checks of _misc/tools/build.sh and of the workflows: the Python
block of each one is run against images at and above the limit of ramboot."""
import re
import struct
import subprocess
import sys
import tempfile
import textwrap
import zlib
from pathlib import Path

repo = Path(__file__).resolve().parents[1]
RAMBOOT = 'ra305x_ap_adv/ra305x_router/cli/ramboot.c'
LIMIT = 1024 * 1024 + 64   # RB_MAX_PAYLOAD plus the uImage header


def image(total):
    data = bytes(total - 64)
    head = bytearray(struct.pack('>7I', 0x27051956, 0, 0, len(data), 0, 0, zlib.crc32(data))) + bytes(36)
    head[4:8] = struct.pack('>I', zlib.crc32(bytes(head)))
    return bytes(head) + data


with tempfile.TemporaryDirectory(prefix='tomada-image-') as temp:
    temp = Path(temp)
    (temp / RAMBOOT).parent.mkdir(parents=True)
    (temp / RAMBOOT).write_bytes((repo / RAMBOOT).read_bytes())
    for name, marker in (('_misc/tools/build.sh', 'PYEOF'), ('.github/workflows/build.yml', 'EOF'),
                         ('.github/workflows/release.yml', 'EOF')):
        text = (repo / name).read_text(encoding='utf-8')
        code = re.search(r"<<'%s'\n(.*?)\n *%s\n" % (marker, marker), text, re.S).group(1)
        script = temp / 'check.py'
        script.write_text(textwrap.dedent(code))
        for total, ok in ((LIMIT, True), (LIMIT + 1, False)):
            (temp / 'eCos_root.img').write_bytes(image(total))
            r = subprocess.run([sys.executable, str(script), 'eCos_root.img'], cwd=str(temp),
                               stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, timeout=60)
            assert (r.returncode == 0) == ok, (name, total, r.returncode, r.stdout)

# images are uploaded only when everything passed, logs always
steps = (repo / '.github/workflows/build.yml').read_text(encoding='utf-8').split('actions/upload-artifact')[1:]
assert len(steps) == 2, 'one upload for the images, one for the logs'
assert 'if:' not in steps[0].split('# logs')[0] and '*.img' in steps[0] and '*.log' not in steps[0].split('# logs')[0]
assert 'if: always()' in steps[1] and '*.log' in steps[1] and '*.img' not in steps[1]

print('PASS image size check and CI uploads')
