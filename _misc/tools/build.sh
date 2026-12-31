#!/bin/bash
# Builds the firmware from the commits of the repository (work branch main) in an Ubuntu 24.04 container.
#
# Usage: _misc/tools/build.sh [--diag] [ref]   (ref = branch, tag or commit of this repository; default $SRC_REF or HEAD)
#        _misc/tools/build.sh --clean          (only removes the old scratch copies from the container, no build)
#   --diag: diagnostic build with the Wi-Fi TX diagnostics (LVWR_TXD_DIAG 1); output files end in _diag
#   Env: SRC_REF (same as the argument), CONTAINER (default ecosbuild), OUT_DIR (default <repo>/_misc/build, ignored by git),
#        KEEP_HOURS (default 48: scratch copies changed more recently are kept)
#
# Run on the host, the script exports the committed tree of the ref (git archive: uncommitted changes of the working tree do
# not enter the build), copies it into the container, runs itself there and copies the output to $OUT_DIR.
# Run inside the container (/.dockerenv), it does the build of the tree found in $SRC_TAR.
# Every build first removes the old scratch copies left in the container (see clean_old).
set -e -o pipefail
# upstream commit this repository is based on (the container starts from the committed tree only)
UPSTREAM_COMMIT=3e0ff01e62e8d7c523c480586062c09d0e64c4fc
SRC_TAR=/router/src.tar
RUN_OUT=/router/build-out-run
DIAG=
CLEAN=
SUFFIX=
REF_ARG=
for a in "$@"; do
    case "$a" in
        --diag) DIAG=--diag; SUFFIX=_diag ;;
        --clean) CLEAN=--clean ;;
        -*) echo "unknown option $a"; exit 1 ;;
        *) REF_ARG=$a ;;
    esac
done
KEEP_HOURS=${KEEP_HOURS:-48}
case "$KEEP_HOURS" in ''|*[!0-9]*) echo "KEEP_HOURS must be a whole number of hours"; exit 1 ;; esac

if [ ! -f /.dockerenv ]; then
    # ---- host side ----
    export MSYS_NO_PATHCONV=1
    ROOT=$(cd "$(dirname "$0")/../.." && { pwd -W 2>/dev/null || pwd; })
    REF=${REF_ARG:-${SRC_REF:-HEAD}}
    CONTAINER=${CONTAINER:-ecosbuild}
    OUT_DIR=${OUT_DIR:-$ROOT/_misc/build}
    if [ -n "$CLEAN" ]; then
        docker exec "$CONTAINER" mkdir -p /router/tools
        docker cp "$ROOT/_misc/tools/build.sh" "$CONTAINER:/router/tools/build.sh"
        docker exec -e KEEP_HOURS="$KEEP_HOURS" -w / "$CONTAINER" bash /router/tools/build.sh --clean
        exit 0
    fi
    HASH=$(git -C "$ROOT" rev-parse --verify "$REF^{commit}")
    HEAD_HASH=$(git -C "$ROOT" rev-parse --verify "HEAD^{commit}")
    if [ "$HASH" != "$HEAD_HASH" ]; then
        echo "WARNING: $REF ($HASH) is not the checked-out HEAD ($HEAD_HASH): building $REF"
    fi
    if [ -n "$(git -C "$ROOT" status --porcelain)" ]; then
        echo "WARNING: the working tree has uncommitted changes: they are NOT in this build (only the commit $REF is built)"
    fi
    echo "building $REF = $HASH"
    TMP=$(mktemp -d)
    trap 'rm -rf "$TMP"' EXIT
    TMPW=$(cygpath -m "$TMP" 2>/dev/null || echo "$TMP")   # Windows path for docker.exe
    # autocrlf=false: archive would convert LF to CRLF on Windows, the container needs the committed bytes
    git -C "$ROOT" -c core.autocrlf=false archive --format=tar "$HASH" > "$TMP/src.tar"
    docker exec "$CONTAINER" rm -rf /work "$RUN_OUT"
    docker exec "$CONTAINER" mkdir -p /router/tools
    docker cp "$TMPW/src.tar" "$CONTAINER:$SRC_TAR"
    docker cp "$ROOT/_misc/tools/build.sh" "$CONTAINER:/router/tools/build.sh"
    docker exec -e KEEP_HOURS="$KEEP_HOURS" -w /tmp "$CONTAINER" bash /router/tools/build.sh $DIAG
    mkdir -p "$OUT_DIR"
    docker cp "$CONTAINER:$RUN_OUT/." "$OUT_DIR/"
    echo "output copied to $OUT_DIR"
    exit 0
fi

# ---- container side ----
# Each copy of the tree takes about 500 MB and the container never frees them by itself: they had grown to 100 GB.
# Removes /w-*, /work-*, /work_* and the content of /tmp when nothing inside changed in the last KEEP_HOURS.
# The age is the inode change time: cp -a and tar restore old modification times on new copies.
# /work, /router and any other folder are never touched. CLEAN_ROOT is only for testing on a fake tree.
clean_old() {
    local root=${CLEAN_ROOT:-} list d n=0
    list=$(mktemp /router/clean.XXXXXX) || return 1
    while IFS= read -r -d '' d; do
        [ -z "$(find "$d" -xdev -cmin "-$((KEEP_HOURS * 60))" -print -quit)" ] || continue
        printf '%s\0' "$d" >> "$list"
        n=$((n + 1))
    done < <(find "$root/" -mindepth 1 -maxdepth 1 \( -name 'w-*' -o -name 'work-*' -o -name 'work_*' \) -print0
             find "$root/tmp" -mindepth 1 -maxdepth 1 -print0)
    xargs -0 -r -P4 -n4 rm -rf --one-file-system -- < "$list"
    rm -f "$list"
    echo "cleanup: $n old scratch copies removed (unchanged for $KEEP_HOURS h)"
}
clean_old || echo "WARNING: cleanup of the old scratch copies failed"
if [ -n "$CLEAN" ]; then exit 0; fi
# libstdc++5 (i386) for the MIPS compiler: verified hash of the downloaded package
LIBSTDCXX5_DEB=libstdc++5_3.3.6-30ubuntu2_i386.deb
LIBSTDCXX5_SHA256=cfb0e2db802c863026ec32dcac2edcbe76a509853c9a91cae500ad1f7af1dda0
dpkg --add-architecture i386
apt-get update -qq
DEBIAN_FRONTEND=noninteractive apt-get install -y -qq git curl ca-certificates python3 libc6:i386 libgcc-s1:i386 zlib1g:i386 make dos2unix gcc gzip tcl nodejs >/dev/null
# already downloaded and intact: no network (a network error used to stop the build)
if ! echo "$LIBSTDCXX5_SHA256  $LIBSTDCXX5_DEB" | sha256sum -c - >/dev/null 2>&1; then
    curl -sSLO --retry 3 "https://archive.ubuntu.com/ubuntu/pool/universe/g/gcc-3.3/$LIBSTDCXX5_DEB"
    echo "$LIBSTDCXX5_SHA256  $LIBSTDCXX5_DEB" | sha256sum -c -
fi
dpkg -i "$LIBSTDCXX5_DEB" >/dev/null
# clean tree: only the committed content of the ref (git archive stores the commit id in the tar header)
[ -f "$SRC_TAR" ] || { echo "missing $SRC_TAR: run _misc/tools/build.sh from the host"; exit 1; }
HASH=$(git get-tar-commit-id < "$SRC_TAR")
SHORT=$(echo "$HASH" | cut -c1-7)
rm -rf /work
mkdir /work
tar -xf "$SRC_TAR" -C /work
cd /work
# safety net: the Makefiles now rebuild webcomp_sin when its source changes, but a stale prebuilt binary (upstream, no GZIP support) must never be used
rm -f ra305x_ap_adv/ra305x_router/webpages/webcomp_sin
echo "building commit $HASH (this repository is based on upstream ${UPSTREAM_COMMIT%"${UPSTREAM_COMMIT#???????}"})"
# blocking tests: a failed test stops the build
python3 tools/test_wifi_ui.py > test.log 2>&1 || { tail -40 test.log; echo "TESTS FAILED"; exit 1; }
tail -3 test.log
echo "PASS count: $(grep -c PASS test.log)"
# the tests above check the committed default (off): the switch is turned on afterwards
if [ -n "$DIAG" ]; then
    TXD_H=ra305x_drivers/Jedi_7628/embedded/include/os/lvwr_txd_diag.h
    sed -i 's/^#define LVWR_TXD_DIAG 0$/#define LVWR_TXD_DIAG 1/' "$TXD_H"
    grep -q '^#define LVWR_TXD_DIAG 1$' "$TXD_H" || { echo "cannot turn LVWR_TXD_DIAG on"; exit 1; }
    echo "diagnostic build: LVWR_TXD_DIAG 1"
fi
sh ra305x_ap_adv/ra305x_router/scripts/mkautoconf.sh
# the web server refuses (500) pages larger than the limit: better to stop the build
MAXPG=$(sed -n 's/^#define[[:space:]]*LVWR_ZWEB_PAGE_MAX[[:space:]]*\([0-9]*\).*/\1/p' ra305x_ap_adv/ra305x_router/init/config_options.c)
for f in ra305x_ap_adv/ra305x_router/websrc/web/*; do
    if [ -f "$f" ] && [ "$(wc -c < "$f")" -gt "${MAXPG:-0}" ]; then echo "PAGE TOO LARGE: $f ($(wc -c < "$f") > $MAXPG)"; exit 1; fi
done
echo "web pages within the $MAXPG byte limit"
make kernel > kernel.log 2>&1 || { tail -40 kernel.log; exit 1; }
make module > module.log 2>&1 || { tail -80 module.log; exit 1; }
ls -la *.img *.bin || true
# uImage check: magic, header CRC, data CRC, data size = file size - 64, size within the limit of ramboot
python3 - eCos_root.img <<'PYEOF'
import re, struct, sys, zlib
d = open(sys.argv[1], 'rb').read()
magic, hcrc, _, size, _, _, dcrc = struct.unpack('>7I', d[:28])
h = bytearray(d[:64]); h[4:8] = b'\0\0\0\0'
ok = (magic == 0x27051956, zlib.crc32(bytes(h)) & 0xffffffff == hcrc,
      zlib.crc32(d[64:]) & 0xffffffff == dcrc, size == len(d) - 64)
print("uImage check: magic=%s header_crc=%s data_crc=%s size=%s (%d bytes)" % (ok + (len(d),)))
m = re.search(r"#define\s+RB_MAX_PAYLOAD\s+\((\d+)U\s*\*\s*(\d+)U\)",
              open("ra305x_ap_adv/ra305x_router/cli/ramboot.c", encoding="latin-1").read())
limit = int(m.group(1)) * int(m.group(2)) + 64   # largest payload that ramboot accepts, plus the uImage header
if len(d) > limit:
    print("IMAGE TOO LARGE: %d bytes > %d" % (len(d), limit))
# the firmware takes an image for a RAM trial when its header is more than 600 s newer than the time compiled
# into it (init/health.c): such a release would restart by itself once installed
built = int(re.search(r"#define\s+SYS_BUILD_TIME\s+(\d+)",
                      open("ra305x_ap_adv/ra305x_router/include/build_time.h").read()).group(1))
gap = struct.unpack('>I', d[8:12])[0] - built
late = not 0 <= gap <= 300
if late:
    print("BUILD TIME MISMATCH: image header %d s after SYS_BUILD_TIME (0..300 allowed): "
          "paused container or clock step during the build, run it again" % gap)
sys.exit(0 if all(ok) and len(d) <= limit and not late else 1)
PYEOF
# the firmware refuses an image whose name tells another board (rb_name, cli/ramboot.c); plain "zxrouter"
# is the name of the older commits, which can still be built
NAME=$(head -c 64 eCos_root.img | tail -c 32 | tr -d '\0')
case "$NAME" in
    zxrouter|zxrouter-LV-WR01M|zxrouter-HX7628_L2) echo "image name: $NAME" ;;
    *) echo "BAD IMAGE NAME: '$NAME'"; exit 1 ;;
esac
# output named with the commit hash: image, logs and the xrouter ELF
rm -rf "$RUN_OUT"
mkdir -p "$RUN_OUT"
for f in *.img *.log; do cp -v "$f" "$RUN_OUT/${f%.*}_$SHORT$SUFFIX.${f##*.}"; done
for f in *.bin; do if [ -f "$f" ]; then cp -v "$f" "$RUN_OUT/${f%.*}_$SHORT$SUFFIX.${f##*.}"; fi; done
# symbol map (ELF with symbols), needed to decode crashes
cp -v ra305x_ap_adv/ra305x_router/xrouter "$RUN_OUT/xrouter_$SHORT$SUFFIX.elf"
echo "built commit $HASH"
