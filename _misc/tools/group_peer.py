# Group of devices (firmware 3.6.15 or later, init/group.c: protocol "LVG3") seen from a PC:
# lets one device be tested against a stand-in for the others. Pure Python (hashlib's
# PBKDF2-HMAC-SHA256 and BLAKE2s, ChaCha20-Poly1305 below). Earlier firmware spoke "LVG2"
# (3.6.7-3.6.14) and "LVG1" (3.6.4-3.6.6), which this tool no longer does: it only reports an
# LVG2 announcement it hears, so a device that was not updated is noticed.
#
# Group key (LVG3): PBKDF2-HMAC-SHA256(passphrase, "lvwr-group-v3" + salt, 40000 iterations,
# 32 bytes); group id = first 8 bytes of HMAC-SHA256(key, "lvwr-group-v3 gid"). The salt is
# 16 random bytes made by the controller and sent in the clear in every announcement, so a
# listening tool learns it there: it derives a key for each salt it hears and keeps the group
# whose id matches (a wrong passphrase finds no group and says so).
#
# Usage:
#   python group_peer.py selftest
#   python group_peer.py listen --pass <passphrase> [--salt <32 hex digits>]
#       print the announcements of the group (UDP 4388 broadcast), with each device's data, and
#       the group's salt once found; --salt skips the search (and ignores other groups)
#   python group_peer.py member --pass <passphrase> [--salt HEX] [--out FILE|-] [--announce] [--ip A.B.C.D]
#       wait for the controller, fetch its package once and save it (applies nothing), by
#       default to _misc/build/group-package.grp ("--out -" prints it);
#       the controller (3.6.15 and later) serves only a device that announced itself in the last
#       35 s, and each address once in 2 s: this PC announces itself (once, to the controller)
#       just before it fetches, and asks again after 5 s if the transfer is closed (up to 3
#       tries); --announce also keeps announcing every 10 s, so the controller lists it;
#       --ip fetches from that controller at once, without waiting for its announcement:
#       the salt cannot be learned then, so --salt is required (listen prints it)
#   python group_peer.py controller --pass <passphrase> --file package.grp [--gen N] [--name pc] [--ip A.B.C.D]
#                                   [--salt HEX | --salt-file FILE | --discover]
#       act as the controller: announce and serve the package in the file (a package fetched
#       with "member", edited as needed). Changing the file publishes a new generation.
#       The group's salt: --salt, or --salt-file (read; made and written if the file is not
#       there), or --discover (learned from the announcements of an existing group of this
#       passphrase, to stand in for its controller), else a new random one is made and printed
#       (a new group: devices entering the same passphrase find the salt by listening).
#       --ip sends the announcements to that device only, instead of broadcasting them
#   python group_peer.py clients (--pass <passphrase> | --pass-file FILE) [--salt HEX] [--count N]
#                                [--mac-prefix 02:..] [--roam MAC] [--seconds S] [--name NAME]
#                                [--bind A.B.C.D] [--ip A.B.C.D]
#       stand in for a second node in the exchange of the Wi-Fi client lists (LVGC, firmware
#       3.6.31): announce as a member every 10 s, print the lists received and send every 10 s a
#       list of N fake clients (0-32, default 3; MACs --mac-prefix + index, networks 1 and 2).
#       --roam also lists that MAC, associated 5 s ago, so it wins over the same client of
#       another node; --seconds ends the run; --bind is this PC's address on the repeaters' LAN
#       (needed when the PC has more network adapters). Negative tests, the other node must
#       drop or age what it gets: --no-echo (no challenge answered), --replay (the previous
#       round's datagrams are sent again, also when silent), --corrupt (one byte altered),
#       --silent-after S (no more lists after S seconds, announcements go on).
#       --pass-file (any mode) reads the passphrase from the first line of a file.
#
# --ip is for a PC that does not get the broadcasts (another subnet, a VPN). The firmware
# still answers only addresses inside the LAN of its network 1: from another subnet the
# transfer is closed at once and the announcements are ignored.
#
# The package carries Wi-Fi and possibly admin passwords: keep the files it writes private
# (_misc/build/ and *.grp are ignored by git).
import argparse
import hashlib
import hmac
import os
import socket
import struct
import sys
import time

PORT = 4388
MAGIC = b"LVG3"
MAGIC_V2 = b"LVG2"
CL_MAGIC = b"LVGC"
CL_MAX = 32          # clients of one node
CL_PART = 16         # client records in one datagram
CL_PEERS = 8
CL_CHALS = 3         # own challenges still accepted in an echo
CL_CHAL_LEN = 8
CL_AGE_S = 35
CL_HDR = 24
CL_FIX = 32          # sealed header
CL_NETS = 7
CL_REC = 50
CL_LEN_MAX = 1208
ANN_PLAIN = 94
SALT_LEN = 16
KDF_ITER = 40000
KDF_LABEL = b"lvwr-group-v3"
GID_LABEL = b"lvwr-group-v3 gid"
ANN_HDR = 40
ANN_V2_LEN = 134
REQ_LEN = 35
CMDS = {0: "", 1: "identify", 2: "sync", 3: "restart"}
CATS = ["wifi", "clients", "fw", "time", "admin", "unused", "maint"]  # bit 5 was "dhcp" (3.6.16), now part of "clients"
DEFAULT_OUT = os.path.join(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))), "_misc", "build", "group-package.grp")
ANN_LEN = ANN_HDR + ANN_PLAIN + 16
V2_NOTE = ("an LVG2 announcement: a device with the old group protocol is on the LAN; update every device "
           "of the group to firmware 3.6.15 or later")
BLOB_MAX = 14336


# ---- ChaCha20-Poly1305 (RFC 8439) ----
def _rotl(v, n):
    return ((v << n) & 0xFFFFFFFF) | (v >> (32 - n))


def _chacha_block(key, counter, nonce):
    c = [0x61707865, 0x3320646E, 0x79622D32, 0x6B206574]
    s = c + list(struct.unpack("<8I", key)) + [counter] + list(struct.unpack("<3I", nonce))
    x = s[:]

    def qr(a, b, c_, d):
        x[a] = (x[a] + x[b]) & 0xFFFFFFFF; x[d] = _rotl(x[d] ^ x[a], 16)
        x[c_] = (x[c_] + x[d]) & 0xFFFFFFFF; x[b] = _rotl(x[b] ^ x[c_], 12)
        x[a] = (x[a] + x[b]) & 0xFFFFFFFF; x[d] = _rotl(x[d] ^ x[a], 8)
        x[c_] = (x[c_] + x[d]) & 0xFFFFFFFF; x[b] = _rotl(x[b] ^ x[c_], 7)

    for _ in range(10):
        qr(0, 4, 8, 12); qr(1, 5, 9, 13); qr(2, 6, 10, 14); qr(3, 7, 11, 15)
        qr(0, 5, 10, 15); qr(1, 6, 11, 12); qr(2, 7, 8, 13); qr(3, 4, 9, 14)
    return struct.pack("<16I", *[(x[i] + s[i]) & 0xFFFFFFFF for i in range(16)])


def _chacha_xor(key, counter, nonce, data):
    out = bytearray()
    for i in range(0, len(data), 64):
        ks = _chacha_block(key, counter + i // 64, nonce)
        out += bytes(a ^ b for a, b in zip(data[i:i + 64], ks))
    return bytes(out)


def _poly1305(key, msg):
    r = int.from_bytes(key[:16], "little") & 0x0FFFFFFC0FFFFFFC0FFFFFFC0FFFFFFF
    s = int.from_bytes(key[16:], "little")
    p = (1 << 130) - 5
    acc = 0
    for i in range(0, len(msg), 16):
        n = int.from_bytes(msg[i:i + 16] + b"\x01", "little")
        acc = (acc + n) * r % p
    return ((acc + s) & ((1 << 128) - 1)).to_bytes(16, "little")


def _pad16(b):
    return b"\0" * (-len(b) % 16)


def _tag(key, nonce, ad, ct):
    otk = _chacha_block(key, 0, nonce)[:32]
    mac = ad + _pad16(ad) + ct + _pad16(ct) + struct.pack("<QQ", len(ad), len(ct))
    return _poly1305(otk, mac)


def seal(key, nonce, ad, pt):
    ct = _chacha_xor(key, 1, nonce, pt)
    return ct + _tag(key, nonce, ad, ct)


def open_(key, nonce, ad, data):
    ct, tag = data[:-16], data[-16:]
    if len(data) < 16 or _tag(key, nonce, ad, ct) != tag:
        return None
    return _chacha_xor(key, 1, nonce, ct)


# ---- group keys and messages (as init/group.c) ----
def derive_key(passphrase, salt, iterations=KDF_ITER):
    return hashlib.pbkdf2_hmac("sha256", passphrase.encode(), KDF_LABEL + salt, iterations, 32)


def group_id(key):
    return hmac.new(key, GID_LABEL, "sha256").digest()[:8]


def pkg_hash(blob):
    return hashlib.blake2s(blob).digest()[:16]


def cats_text(cats, nets):
    # as group_set_format in init/group.c
    parts = []
    if cats & 1:
        parts.append("wifi:" + (",".join(str(n) for n in range(1, 8) if nets & (1 << (n - 1))) or "1"))
    parts += [c for i, c in enumerate(CATS) if i and cats & (1 << i)]
    return ";".join(parts) or "none"


def announce(key, gid, salt, role, gen, h, mac, name, fw="pc", uplink=1, nonce=None, uptime=None, accept=(0x2F, 0x7F), flags=0,
             rssi=0, rate=0, clients=0, channel=0, cpu=0, mem_kb=0, cmd_mac=b"\0" * 6):
    nonce = nonce or os.urandom(12)
    up = int(time.monotonic()) if uptime is None else uptime
    plain = bytes([1, role, uplink]) + struct.pack(">I", gen) + h + mac + struct.pack(">I", up & 0xFFFFFFFF)
    plain += name.encode()[:32].ljust(32, b"\0") + fw.encode()[:12].ljust(12, b"\0")
    plain += bytes([accept[0], accept[1], flags, rssi & 0xFF]) + struct.pack(">H", rate) + bytes([clients, channel, cpu])
    plain += struct.pack(">H", mem_kb) + cmd_mac
    assert len(plain) == ANN_PLAIN
    head = MAGIC + gid + salt  # magic, id and salt: the associated data
    return head + nonce + seal(key, nonce, head, plain)


def is_v2(pkt):
    return len(pkt) == ANN_V2_LEN and pkt[:4] == MAGIC_V2


def parse_head(pkt):
    # (group id, salt) of an LVG3 announcement, or None
    if len(pkt) != ANN_LEN or pkt[:4] != MAGIC:
        return None
    return pkt[4:12], pkt[12:28]


def parse_announce(key, gid, salt, pkt):
    if len(pkt) != ANN_LEN or pkt[:4] != MAGIC or pkt[4:12] != gid or pkt[12:28] != salt:
        return None
    pl = open_(key, pkt[28:40], pkt[:28], pkt[ANN_HDR:])
    if not pl or pl[0] != 1:
        return None
    mac = lambda b: ":".join("%02x" % x for x in b)
    return {"role": {1: "controller", 2: "member"}.get(pl[1], "?"), "uplink": "wifi" if pl[2] == 2 else "cable",
            "gen": struct.unpack(">I", pl[3:7])[0], "hash": pl[7:23], "mac": mac(pl[23:29]),
            "uptime": struct.unpack(">I", pl[29:33])[0], "name": pl[33:65].rstrip(b"\0").decode(errors="replace"),
            "fw": pl[65:77].rstrip(b"\0").decode(errors="replace"), "accept": cats_text(pl[77], pl[78]), "flags": pl[79],
            "rssi": struct.unpack("b", pl[80:81])[0], "rate": struct.unpack(">H", pl[81:83])[0], "clients": pl[83],
            "channel": pl[84], "cpu": pl[85], "mem_kb": struct.unpack(">H", pl[86:88])[0],
            "cmd_mac": "" if pl[88:94] == b"\0" * 6 else mac(pl[88:94])}


class Finder:
    """The group a passphrase opens, among the LVG3 announcements heard.

    With a salt given the group is known at once; without one the first announcement whose
    salt and id the passphrase reproduces gives it (each salt is derived once). Announcements
    of other groups are reported once and ignored; an LVG2 one is reported every 10 minutes."""

    def __init__(self, passphrase, salt=None):
        self.passphrase = passphrase
        self.keys = {}
        self.warned = set()
        self.v2_at = None
        self.group = self.make(salt) if salt is not None else None   # (salt, key, gid)

    def make(self, salt):
        if salt not in self.keys:
            k = derive_key(self.passphrase, salt)
            self.keys[salt] = (salt, k, group_id(k))
        return self.keys[salt]

    def feed(self, pkt):
        # the announcement (a dict) if pkt is one of the group, else None
        if is_v2(pkt):
            if self.v2_at is None or time.monotonic() - self.v2_at >= 600:
                self.v2_at = time.monotonic()
                print(V2_NOTE, flush=True)
            return None
        head = parse_head(pkt)
        if head is None:
            return None
        gid, salt = head
        if self.group is None:
            cand = self.make(salt)
            if cand[2] == gid:
                self.group = cand
                print("group %s found, salt %s" % (gid.hex(), salt.hex()), flush=True)
        if self.group is None or (salt, gid) != (self.group[0], self.group[2]):
            if (salt, gid) not in self.warned:
                self.warned.add((salt, gid))
                print("group %s (salt %s) is not opened by this passphrase: another group, or a wrong passphrase" % (gid.hex(), salt.hex()), flush=True)
            return None
        return parse_announce(self.group[1], self.group[2], self.group[0], pkt)


def request(gid, nonce_m, mac):
    return MAGIC + gid + b"\x02" + nonce_m + mac


def reply(key, gid, nonce_m, gen, blob, cmd=0, nonce=None):
    nonce = nonce or os.urandom(12)
    plain = struct.pack(">I", gen) + bytes([cmd]) + blob
    return MAGIC + gid + nonce + struct.pack(">I", len(plain)) + seal(key, nonce, MAGIC + gid + nonce_m, plain)


def open_reply(key, gid, nonce_m, data):
    # (generation, command, package) of a whole reply, or None
    if len(data) < 28 + 5 + 16 or data[:4] != MAGIC or data[4:12] != gid:
        return None
    n = struct.unpack(">I", data[24:28])[0]
    if n < 5 or n > BLOB_MAX + 5 or len(data) != 28 + n + 16:
        return None
    pl = open_(key, data[12:24], MAGIC + gid + nonce_m, data[28:])
    if pl is None:
        return None
    return struct.unpack(">I", pl[:4])[0], pl[4], pl[5:]


def recv_all(s, n):
    b = b""
    while len(b) < n:
        k = s.recv(n - len(b))
        if not k:
            raise ConnectionError("connection closed")
        b += k
    return b


def fetch(key, gid, ip, mac, port=PORT):
    nonce_m = os.urandom(16)
    with socket.create_connection((ip, port), timeout=5) as s:
        s.sendall(request(gid, nonce_m, mac))
        hdr = recv_all(s, 28)
        if hdr[:4] != MAGIC or hdr[4:12] != gid:
            raise ValueError("not a reply of this group")
        n = struct.unpack(">I", hdr[24:28])[0]
        if n < 5 or n > BLOB_MAX + 5:
            raise ValueError("bad length %d" % n)
        r = open_reply(key, gid, nonce_m, hdr + recv_all(s, n + 16))
    if r is None:
        raise ValueError("authentication failed (wrong passphrase?)")
    return r


def fetch_announced(s, group, mac, name, ip, port=PORT, tries=3, wait=5, settle=0.5, udp_port=PORT):
    # The controller serves a device that announced itself (sealed, in the last 35 s), so the
    # announcement goes first, to that controller. A transfer closed anyway (the announcement
    # not yet heard, or a request less than 2 s after another from this address) is asked
    # again after `wait` seconds, as a member does.
    salt, key, gid = group
    for n in range(tries):
        s.sendto(announce(key, gid, salt, 2, 0, b"\0" * 16, mac, name), (ip, udp_port))
        time.sleep(settle)
        try:
            return fetch(key, gid, ip, mac, port)
        except ConnectionError:
            if n == tries - 1:
                raise
            time.sleep(wait)


CLOSED = ("%s closed the transfer: not the controller of this group, another passphrase or salt (another group), "
          "firmware older than 3.6.15, or this PC is not in the LAN of its network 1")


# ---- Wi-Fi client lists (LVGC, format in include/group.h and init/group.c) ----
def mac_text(mac):
    return ":".join("%02x" % b for b in mac)


def clients_parts(n):
    return 2 if n > CL_PART else 1


def _part_count(total, part):
    return total - CL_PART if part else min(total, CL_PART)


def clients_seal(key, gid, nonce, head, ssids, clients, part):
    # head: mac, boot, seq, challenge, echo [(mac, challenge)]; the datagram of one part
    parts = clients_parts(len(clients))
    echo = head["echo"]
    assert len(clients) <= CL_MAX and 0 <= part < parts and len(echo) <= CL_PEERS
    recs = clients[part * CL_PART:(part + 1) * CL_PART]
    pl = bytes([1, 1, part, parts]) + head["mac"] + struct.pack(">II", head["boot"], head["seq"]) + head["challenge"]
    pl += bytes([len(echo), len(clients), len(recs)])
    pl = pl.ljust(CL_FIX, b"\0") + b"".join(m + c for m, c in echo)
    pl += b"".join(x.encode()[:32].ljust(32, b"\0") for x in (list(ssids) + [""] * CL_NETS)[:CL_NETS])
    for c in recs:
        assert 1 <= c["net"] <= CL_NETS
        pl += c["mac"] + struct.pack(">Bb4sIH", c["net"], c["rssi"], c["ip"], c["connected"], c["idle"])
        pl += c["name"].encode()[:32].ljust(32, b"\0")
    ad = CL_MAGIC + gid + nonce
    return ad + seal(key, nonce, ad, pl)


def clients_open(key, gid, pkt):
    # the opened datagram (a dict), or None; the same checks as group_clients_open
    echo_len, ssid_len = 6 + CL_CHAL_LEN, CL_NETS * 32
    n = len(pkt) - CL_HDR - 16
    if n < CL_FIX + ssid_len or len(pkt) > CL_LEN_MAX or pkt[:4] != CL_MAGIC or pkt[4:12] != gid:
        return None
    pl = open_(key, pkt[12:24], pkt[:CL_HDR], pkt[CL_HDR:])
    if pl is None:
        return None
    part, parts, n_echo, total, count = pl[2], pl[3], pl[26], pl[27], pl[28]
    if (pl[0] != 1 or pl[1] != 1 or n_echo > CL_PEERS or total > CL_MAX or parts != clients_parts(total) or part >= parts
            or count != _part_count(total, part) or n != CL_FIX + n_echo * echo_len + ssid_len + count * CL_REC):
        return None
    text = lambda b: b.split(b"\0")[0].decode(errors="replace")
    p = CL_FIX
    echo = [(pl[p + i * echo_len:p + i * echo_len + 6], pl[p + i * echo_len + 6:p + (i + 1) * echo_len]) for i in range(n_echo)]
    p += n_echo * echo_len
    ssids = [text(pl[p + i * 32:p + i * 32 + 32]) for i in range(CL_NETS)]
    p += ssid_len
    clients = []
    for i in range(count):
        r = pl[p + i * CL_REC:p + (i + 1) * CL_REC]
        net, rssi, ip, connected, idle = struct.unpack(">Bb4sIH", r[6:18])
        if not 1 <= net <= CL_NETS:
            return None
        clients.append({"mac": r[:6], "net": net, "rssi": rssi, "ip": ip, "connected": connected, "idle": idle,
                        "name": text(r[18:])})
    return {"mac": pl[4:10], "boot": struct.unpack(">I", pl[10:14])[0], "seq": struct.unpack(">I", pl[14:18])[0],
            "challenge": pl[18:26], "echo": echo, "part": part, "parts": parts, "total": total, "ssid": ssids,
            "clients": clients}


class ListNode:
    """This PC's side of the list exchange: challenges, echoes and sequence, as group.c."""

    def __init__(self, key, gid, mac, no_echo=False):
        self.key, self.gid, self.mac, self.no_echo = key, gid, mac, no_echo
        self.boot = struct.unpack(">I", os.urandom(4))[0]
        self.seq = 0
        self.own = []      # recent own challenges
        self.peers = {}    # mac -> challenge, heard, verified, boot, seq

    def send(self, ssids, clients, now):
        challenge = os.urandom(CL_CHAL_LEN)
        self.own = (self.own + [challenge])[-CL_CHALS:]
        echo = [] if self.no_echo else [(m, p["challenge"]) for m, p in self.peers.items() if now - p["heard"] <= CL_AGE_S]
        head = {"mac": self.mac, "boot": self.boot, "seq": self.seq, "challenge": challenge, "echo": echo[:CL_PEERS]}
        self.seq += 1
        return [clients_seal(self.key, self.gid, os.urandom(12), head, ssids, clients, part)
                for part in range(clients_parts(len(clients)))]

    def receive(self, pkt, now):
        # (message, state) of a list of another node, else None; state: "ok", "unanswered"
        # (it has not yet echoed a challenge of ours) or "old" (sequence already passed)
        m = clients_open(self.key, self.gid, pkt)
        if not m or m["mac"] == self.mac:
            return None
        p = self.peers.get(m["mac"])
        if p is None:
            if len(self.peers) >= CL_PEERS:
                del self.peers[min(self.peers, key=lambda k: self.peers[k]["heard"])]
            p = self.peers[m["mac"]] = {"challenge": m["challenge"], "heard": now, "verified": None, "boot": 0, "seq": 0}
        verified = p["verified"] is not None
        if not any(mac == self.mac and c in self.own for mac, c in m["echo"]):
            if not verified or now - p["verified"] > CL_AGE_S:
                p["challenge"], p["heard"] = m["challenge"], now
            return m, "unanswered"
        if verified and m["boot"] == p["boot"] and m["seq"] < p["seq"]:
            return m, "old"
        p.update(challenge=m["challenge"], heard=now, verified=now, boot=m["boot"], seq=m["seq"])
        return m, "ok"


SIM_SSIDS = ["SimNet1", "SimNet2"]


def parse_mac(text, lengths=(6,)):
    try:
        mac = bytes(int(x, 16) for x in text.strip().split(":"))
    except ValueError:
        mac = b""
    if len(mac) not in lengths:
        sys.exit("%s: not a MAC address%s" % (text, " prefix" if len(lengths) > 1 else ""))
    return mac


def fake_clients(count, prefix, roam, elapsed):
    out = []
    for i in range(count):
        out.append({"mac": prefix + bytes(5 - len(prefix)) + bytes([i + 1]), "net": i % 2 + 1, "rssi": -40 - i,
                    "ip": bytes([192, 0, 2, i + 1]), "connected": 100 + 10 * i + elapsed, "idle": i % 5,
                    "name": "sim-client-%02d" % (i + 1)})
    if roam:
        out.insert(0, {"mac": roam, "net": 1, "rssi": -50, "ip": bytes([192, 0, 2, 200]), "connected": 5, "idle": 0,
                       "name": "sim-roam"})
    return out


def cmd_clients(a, finder):
    prefix = parse_mac(a.mac_prefix, range(1, 6))
    if not prefix[0] & 2 or prefix[0] & 1:
        sys.exit("--mac-prefix must be a locally administered unicast prefix (02:...)")
    roam = parse_mac(a.roam) if a.roam else None
    if not 0 <= a.count <= CL_MAX - bool(roam):
        sys.exit("--count is 0 to %d%s" % (CL_MAX - bool(roam), " with --roam" if roam else ""))
    mac = b"\x02" + hashlib.blake2s(a.name.encode()).digest()[:5]   # same node at every run
    dest = (a.ip or "255.255.255.255", PORT)
    s = udp_socket(a.bind or "")
    s.settimeout(0.5)
    print("node %s %s, %d clients%s, to %s from %s" % (a.name, mac_text(mac), a.count + bool(roam),
          "" if finder.group else " (waiting for an announcement of the group)", dest[0], a.bind or "any address"), flush=True)
    node, names, sent, previous, due, silent = None, {}, set(), [], 0, False
    start = time.monotonic()
    while not a.seconds or time.monotonic() - start < a.seconds:
        now = time.monotonic()
        if finder.group and now >= due:
            salt, key, gid = finder.group
            if node is None:
                node = ListNode(key, gid, mac, a.no_echo)
            due = now + 10
            s.sendto(announce(key, gid, salt, 2, 0, b"\0" * 16, mac, a.name, clients=a.count + bool(roam)), dest)
            out = []
            if a.silent_after is None or now - start < a.silent_after:
                out = node.send(SIM_SSIDS, fake_clients(a.count, prefix, roam, int(now - start)), now)
                if a.corrupt:
                    out = [d[:-20] + bytes([d[-20] ^ 1]) + d[-19:] for d in out]
            elif not silent:
                silent = True
                print("%s no more lists, announcements go on" % time.strftime("%H:%M:%S"), flush=True)
            again = previous if a.replay else []
            for d in out + again:
                sent.add(d)
                s.sendto(d, dest)
            print("%s sent %s%s" % (time.strftime("%H:%M:%S"), "+".join(str(len(d)) for d in out) + " bytes" if out else "no list",
                  ", replayed " + "+".join(str(len(d)) for d in again) + " bytes" if again else ""), flush=True)
            previous = out or previous
        try:
            pkt, src = s.recvfrom(2048)
        except (socket.timeout, ConnectionResetError):   # Windows: ICMP port unreachable of an earlier send
            continue
        if pkt[:4] != CL_MAGIC:
            d = finder.feed(pkt)
            if d:
                names[d["mac"]] = d["name"]
            continue
        got = node.receive(pkt, time.monotonic()) if node and pkt not in sent else None
        if not got:
            continue
        m, state = got
        who = mac_text(m["mac"])
        print("%s list from %s %s %s: %d clients, part %d/%d (%d records), %d bytes%s" % (
              time.strftime("%H:%M:%S"), src[0], who, names.get(who) or "-", m["total"], m["part"] + 1, m["parts"],
              len(m["clients"]), len(pkt),
              {"ok": "", "unanswered": ", our challenge not echoed yet", "old": ", old sequence"}[state]), flush=True)
        for c in m["clients"]:
            if c["mac"] == roam:
                print("  it lists the --roam client, connected %d s" % c["connected"], flush=True)


def udp_socket(address=""):
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    s.setsockopt(socket.SOL_SOCKET, socket.SO_BROADCAST, 1)
    s.bind((address, PORT))
    s.settimeout(1)
    return s


def cmd_listen(a, finder):
    s = udp_socket()
    print("listening on UDP %d%s" % (PORT, " (group %s)" % finder.group[2].hex() if finder.group else " (looking for the group of this passphrase)"), flush=True)
    while True:
        try:
            pkt, src = s.recvfrom(2048)
        except socket.timeout:
            continue
        d = finder.feed(pkt)
        if d:
            up = d["uplink"] + (" %d dBm %d Mbps" % (d["rssi"], d["rate"]) if d["uplink"] == "wifi" and d["rssi"] else "")
            extra = " accepts %s flags %02x" % (d["accept"], d["flags"]) if d["role"] == "member" else (" command for " + d["cmd_mac"] if d["cmd_mac"] else "")
            print("%s %-10s %-15s %s %s fw %s gen %d hash %s uplink %s clients %d ch %d cpu %d%% free %d KB%s" % (
                  time.strftime("%H:%M:%S"), d["role"], src[0], d["mac"], d["name"] or "-", d["fw"], d["gen"], d["hash"][:4].hex(),
                  up, d["clients"], d["channel"], d["cpu"], d["mem_kb"], extra), flush=True)


def save_or_print(a, blob):
    if a.out == "-":
        sys.stdout.write(blob.decode(errors="replace"))
        return
    out = a.out or DEFAULT_OUT
    if os.path.dirname(out):
        os.makedirs(os.path.dirname(out), exist_ok=True)
    open(out, "wb").write(blob)
    print("saved to " + out + " (it holds passwords: keep it private)")


def cmd_member(a, finder):
    s = udp_socket()
    mac = b"\x02" + os.urandom(5)
    last = 0
    if a.ip:
        if not finder.group:
            sys.exit("--ip needs --salt: the salt is in the group's announcements, which this PC is not to hear "
                     "(run listen on a PC that does, it prints the salt)")
        salt, key, gid = finder.group
        try:
            gen, cmd, blob = fetch_announced(s, finder.group, mac, a.name, a.ip)
        except ConnectionError:
            sys.exit(CLOSED % a.ip)
        print("controller %s, generation %d, %d bytes, hash %s" % (a.ip, gen, len(blob), pkg_hash(blob)[:4].hex()), flush=True)
        save_or_print(a, blob)
        return 0
    print("waiting for the controller%s..." % (" (group %s)" % finder.group[2].hex() if finder.group else " (looking for the group of this passphrase)"), flush=True)
    while True:
        if a.announce and finder.group and time.monotonic() - last >= 10:
            salt, key, gid = finder.group
            s.sendto(announce(key, gid, salt, 2, 0, b"\0" * 16, mac, a.name), ("255.255.255.255", PORT))
            last = time.monotonic()
        try:
            pkt, src = s.recvfrom(2048)
        except socket.timeout:
            continue
        d = finder.feed(pkt)
        if not d or d["role"] != "controller":
            continue
        try:
            gen, cmd, blob = fetch_announced(s, finder.group, mac, a.name, src[0])
        except ConnectionError:
            sys.exit(CLOSED % src[0])
        ok = pkg_hash(blob) == d["hash"]
        print("controller %s, generation %d, %d bytes, hash %s%s" % (src[0], gen, len(blob), "matches" if ok else "DIFFERS from the announcement",
              ", command " + CMDS.get(cmd, str(cmd)) if cmd else ""), flush=True)
        save_or_print(a, blob)
        return 0 if ok else 1


def controller_salt(a, finder):
    # the group's salt for a controller: given, from a file, learned from a group of this passphrase, or new
    if a.salt:
        return finder.make(parse_salt(a.salt))
    if a.salt_file and os.path.isfile(a.salt_file):
        return finder.make(parse_salt(open(a.salt_file).read().strip()))
    if a.discover:
        s = udp_socket()
        print("looking for the group of this passphrase (up to 60 s)...", flush=True)
        end = time.monotonic() + 60
        while time.monotonic() < end and not finder.group:
            try:
                pkt, src = s.recvfrom(2048)
            except socket.timeout:
                continue
            finder.feed(pkt)
        s.close()
        if not finder.group:
            sys.exit("no group of this passphrase heard: check the passphrase, or give --salt")
        return finder.group
    salt = os.urandom(SALT_LEN)
    if a.salt_file:
        with open(a.salt_file, "w") as f:
            f.write(salt.hex() + "\n")
    grp = finder.make(salt)
    print("new group: salt %s, id %s (devices that enter this passphrase find the salt by listening; "
          "keep --salt %s to serve the same group again)" % (salt.hex(), grp[2].hex(), salt.hex()), flush=True)
    return grp


def cmd_controller(a, finder):
    salt, key, gid = controller_salt(a, finder)
    s = udp_socket()
    ts = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    ts.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    ts.bind(("", PORT))
    ts.listen(2)
    ts.settimeout(1)
    mac = b"\x02" + os.urandom(5)
    gen, blob, last = a.gen, None, 0
    while True:
        data = open(a.file, "rb").read().replace(b"\r\n", b"\n")
        if not data.startswith(b"#GROUP_SET=") or len(data) > BLOB_MAX:
            sys.exit("%s: not a package (first line #GROUP_SET=..., at most %d bytes)" % (a.file, BLOB_MAX))
        if blob is not None and data != blob:
            gen += 1
            print("package changed: generation %d" % gen, flush=True)
        blob = data
        if time.monotonic() - last >= 10:
            s.sendto(announce(key, gid, salt, 1, gen, pkg_hash(blob), mac, a.name), (a.ip or "255.255.255.255", PORT))
            last = time.monotonic()
        try:
            pkt, src = s.recvfrom(2048)
            d = finder.feed(pkt)
            if d and d["mac"] != ":".join("%02x" % b for b in mac):
                print("%s %s %s gen %d %s%s" % (d["role"], src[0], d["name"] or d["mac"], d["gen"],
                      "in sync" if d["hash"] == pkg_hash(blob) else "not in sync",
                      " (accepts %s)" % d["accept"] if d["role"] == "member" else ""), flush=True)
        except socket.timeout:
            pass
        try:
            c, src = ts.accept()
        except socket.timeout:
            continue
        with c:
            c.settimeout(3)
            try:
                req = recv_all(c, REQ_LEN)
                if req[:4] == MAGIC and req[4:12] == gid and req[12] == 2:
                    c.sendall(reply(key, gid, req[13:29], gen, blob))
                    print("package of generation %d sent to %s" % (gen, src[0]), flush=True)
            except (OSError, ConnectionError) as e:
                print("transfer to %s failed: %s" % (src[0], e), flush=True)


# Fixed values made with hashlib (OpenSSL), not with this file's helpers; tools/group_test.c has the
# same ones, so the firmware's PBKDF2/HMAC and Python's agree on them.
V3_PASS = "correct horse battery"
V3_SALT = bytes(range(16))
V3_KEY = "760536cf3b73e479b7cef2daee98a844e1adc8e6ef05c4cdf47007ac35d088cf"
V3_GID = "866734b9bc8384a2"
V3_KEY_N1 = "74dc0043baf72a04bc1a246fd4b8538beeda4a77552952cf22121c8fb3c48321"
V3_KEY_SALT_FF = "bd35289b38b875d4e058757467191c51a711bddf301be4cc995b668b1ad9f4cf"


def cmd_selftest():
    # RFC 8439 section 2.8.2
    key = bytes(range(0x80, 0xA0))
    nonce = bytes.fromhex("070000004041424344454647")
    ad = bytes.fromhex("50515253c0c1c2c3c4c5c6c7")
    pt = b"Ladies and Gentlemen of the class of '99: If I could offer you only one tip for the future, sunscreen would be it."
    out = seal(key, nonce, ad, pt)
    assert out[-16:].hex() == "1ae10b594f09e26a7e902ecbd0600691", out[-16:].hex()
    assert out[:16].hex() == "d31a8d34648e60db7b86afbc53ef7ec2"
    assert open_(key, nonce, ad, out) == pt and open_(key, nonce, ad + b"x", out) is None
    # RFC 7914 section 11: PBKDF2-HMAC-SHA256("passwd", "salt", c = 1, dkLen = 64)
    assert hashlib.pbkdf2_hmac("sha256", b"passwd", b"salt", 1, 64).hex() == (
        "55ac046e56e3089fec1691c22544b605f94185216dde0465e68b9d57c20dacbc49ca9cccf179b645991664b39d77ef317c71b845b1e30bd509112041d3a19783")
    # LVG3 key and id: fixed values, other salts, other passphrase
    assert KDF_ITER == 40000 and ANN_LEN == 150 and ANN_HDR == 40 and MAGIC == b"LVG3"
    k = derive_key(V3_PASS, V3_SALT)
    gid = group_id(k)
    assert k.hex() == V3_KEY and gid.hex() == V3_GID, (k.hex(), gid.hex())
    assert derive_key(V3_PASS, V3_SALT, 1).hex() == V3_KEY_N1
    assert derive_key(V3_PASS, b"\xff" * 16).hex() == V3_KEY_SALT_FF
    assert group_id(derive_key(V3_PASS, V3_SALT[:-1] + b"\x0e")) != gid and group_id(derive_key(V3_PASS + "x", V3_SALT)) != gid
    # announcements: round trip with the salt, the salt and the id are authenticated, a wrong passphrase finds nothing
    k = derive_key("correct horse", V3_SALT)
    gid = group_id(k)
    pkt = announce(k, gid, V3_SALT, 1, 7, b"\xab" * 16, b"\x00\x11\x22\x33\x44\x55", "pc")
    assert len(pkt) == ANN_LEN and pkt[:4] == b"LVG3" and pkt[4:12] == gid and pkt[12:28] == V3_SALT
    assert parse_head(pkt) == (gid, V3_SALT) and not is_v2(pkt)
    d = parse_announce(k, gid, V3_SALT, pkt)
    assert d["role"] == "controller" and d["gen"] == 7 and d["mac"] == "00:11:22:33:44:55" and d["name"] == "pc"
    salt2 = V3_SALT[:-1] + b"\x0e"
    assert parse_announce(k, gid, salt2, pkt) is None, "another salt expected"
    forged = pkt[:12] + salt2 + pkt[28:]
    assert parse_announce(k, gid, salt2, forged) is None, "the salt is in the associated data"
    assert parse_announce(derive_key("correct horsf", V3_SALT), gid, V3_SALT, pkt) is None
    assert group_id(derive_key("correct horsf", V3_SALT)) != gid
    assert parse_head(pkt[:-1]) is None and parse_head(b"LVG2" + pkt[4:]) is None
    # an LVG2 announcement (134 bytes) is recognised as the old protocol and is not an LVG3 one
    v2 = b"LVG2" + bytes(130)
    assert len(v2) == ANN_V2_LEN and is_v2(v2) and parse_head(v2) is None and not is_v2(v2[:-1])
    # the finder: learns the salt of the group the passphrase opens, ignores the others
    f = Finder("correct horse")
    other = announce(derive_key("another one", V3_SALT), group_id(derive_key("another one", V3_SALT)), V3_SALT, 1, 1, b"\0" * 16, b"\x02" * 6, "x")
    assert f.feed(other) is None and f.group is None
    assert f.feed(pkt)["name"] == "pc" and f.group[0] == V3_SALT and f.group[2] == gid
    assert f.feed(other) is None and f.feed(v2) is None
    assert Finder("correct horse", V3_SALT).feed(pkt)["gen"] == 7
    d = parse_announce(k, gid, V3_SALT, announce(k, gid, V3_SALT, 2, 3, b"\0" * 16, b"\x02" * 6, "m", accept=(0x09, 0x05), rssi=-70, rate=72, mem_kb=999))
    assert d["accept"] == "wifi:1,3;time" and d["rssi"] == -70 and d["rate"] == 72 and d["mem_kb"] == 999 and d["cmd_mac"] == ""
    nm = os.urandom(16)
    assert open_reply(k, gid, nm, reply(k, gid, nm, 9, b"#GROUP_SET=fw\n", 3)) == (9, 3, b"#GROUP_SET=fw\n")
    assert open_reply(k, gid, os.urandom(16), reply(k, gid, nm, 9, b"#GROUP_SET=fw\n", 3)) is None
    assert request(gid, nm, b"\x02" * 6)[:4] == b"LVG3"
    # a member announces before it asks, and asks again when the transfer is closed
    import threading
    # every port is given by the system, so that two runs do not collide; every wait is bounded
    srv = socket.socket()
    srv.bind(("127.0.0.1", 0))
    srv.listen(4)
    srv.settimeout(10)
    port = srv.getsockname()[1]
    served = []

    def serve():
        for n in range(2):
            c, _ = srv.accept()
            c.settimeout(10)
            if n == 0:
                c.close()                      # refused: not announced yet
            else:
                req = recv_all(c, REQ_LEN)
                c.sendall(reply(k, gid, req[13:29], 5, b"#GROUP_SET=fw\n"))
                c.close()
            served.append(n)

    t = threading.Thread(target=serve, daemon=True)
    t.start()
    us = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    ann = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    ann.bind(("127.0.0.1", 0))
    got = fetch_announced(us, (V3_SALT, k, gid), b"\x02" * 6, "t", "127.0.0.1", port=port, wait=0.1, settle=0.05,
                          udp_port=ann.getsockname()[1])
    t.join(20)
    assert got == (5, 0, b"#GROUP_SET=fw\n") and served == [0, 1], (got, served)
    ann.settimeout(1)
    pkt, _ = ann.recvfrom(512)
    assert parse_announce(k, gid, V3_SALT, pkt)["role"] == "member", "the announcement comes first"
    ann.close()
    us.close()
    srv.close()
    selftest_clients()
    print("selftest ok")


# SHA-256 of the datagrams group_clients_seal (init/group.c) makes from the values of
# selftest_clients, by number of clients
CL_VECTORS = {0: "aed0c2070fce92e6b06a6ab86a1ceabacef78bd6593500be13bf76055b1b6382",
              16: "e2cadb136aecd883094f054f8c3c18da74c9a7dbe56bebed32eaa5616f6a040e",
              17: "8ccf83b219432263fc0b8cf43824af2a8f0ed2dfc9465bbbd2e75414eae70ba6",
              32: "68cc803012f3da66b5078a945a51979e4836977753a7034212ad577f4f30de80"}


def selftest_clients():
    key, gid = bytes.fromhex(V3_KEY), bytes.fromhex(V3_GID)
    head = {"mac": b"\x02\0\0\0\0\x01", "boot": 0x01020304, "seq": 5, "challenge": bytes(range(8)),
            "echo": [(b"\x02\0\0\0\0\x02", bytes(range(8, 16)))]}
    for total in (0, 16, 17, 32):
        clients = fake_clients(total, b"\x02", None, 7)
        pkts = [clients_seal(key, gid, bytes([part]) * 12, head, SIM_SSIDS, clients, part)
                for part in range(clients_parts(total))]
        assert hashlib.sha256(b"".join(pkts)).hexdigest() == CL_VECTORS[total], total
        msgs = [clients_open(key, gid, p) for p in pkts]
        assert [c for m in msgs for c in m["clients"]] == clients
        for i, m in enumerate(msgs):
            assert m["total"] == total and m["part"] == i and m["parts"] == len(pkts) and m["echo"] == head["echo"]
            assert m["mac"] == head["mac"] and (m["boot"], m["seq"]) == (0x01020304, 5) and m["ssid"][:3] == SIM_SSIDS + [""]
    pkt = pkts[0]
    assert len(pkt) == 24 + 32 + 14 + 224 + 16 * 50 + 16
    for at in (0, 4, 12, 24, len(pkt) - 1):
        assert clients_open(key, gid, pkt[:at] + bytes([pkt[at] ^ 1]) + pkt[at + 1:]) is None, at
    assert clients_open(key, gid, pkt[:-1]) is None and clients_open(bytes(32), gid, pkt) is None
    # two nodes: a list counts once the sender has echoed a challenge of the receiver
    one, two = ListNode(key, gid, b"\x02" * 6), ListNode(key, gid, b"\x04" * 6)
    mute = ListNode(key, gid, b"\x06" * 6, no_echo=True)
    first = one.send(SIM_SSIDS, [], 1)[0]
    assert one.receive(first, 1) is None and two.receive(first, 1)[1] == "unanswered"
    assert mute.receive(first, 1)[1] == "unanswered"
    assert one.receive(two.send(SIM_SSIDS, [], 2)[0], 2)[1] == "ok"
    old = one.send(SIM_SSIDS, [], 3)[0]
    assert two.receive(old, 3)[1] == "ok"
    assert two.receive(one.send(SIM_SSIDS, [], 4)[0], 4)[1] == "ok"
    assert two.receive(old, 5)[1] == "old"
    assert one.receive(mute.send(SIM_SSIDS, [], 5)[0], 5)[1] == "unanswered"


def parse_salt(text):
    try:
        salt = bytes.fromhex(text.strip())
    except ValueError:
        salt = b""
    if len(salt) != SALT_LEN:
        sys.exit("a salt is %d bytes: %d hexadecimal digits" % (SALT_LEN, 2 * SALT_LEN))
    return salt


def main():
    ap = argparse.ArgumentParser(description="Group of devices (UDP/TCP 4388, protocol LVG3) from a PC")
    ap.add_argument("mode", choices=["selftest", "listen", "member", "controller", "clients"])
    ap.add_argument("--pass", dest="passphrase")
    ap.add_argument("--pass-file", help="file whose first line is the passphrase")
    ap.add_argument("--count", type=int, default=3, help="clients: fake clients to list (0-32)")
    ap.add_argument("--mac-prefix", default="02:00:00:00:00", help="clients: first bytes of the fake MACs")
    ap.add_argument("--roam", help="clients: also list this MAC, just associated")
    ap.add_argument("--seconds", type=float, default=0, help="clients: stop after this long")
    ap.add_argument("--bind", help="clients: this PC's address on the LAN")
    ap.add_argument("--no-echo", action="store_true", help="clients: answer no challenge")
    ap.add_argument("--replay", action="store_true", help="clients: send the previous datagrams again")
    ap.add_argument("--corrupt", action="store_true", help="clients: alter one byte of every list")
    ap.add_argument("--silent-after", type=float, help="clients: no more lists after this long")
    ap.add_argument("--salt", help="the group's salt, 32 hex digits (listen and member learn it from the announcements without it)")
    ap.add_argument("--salt-file", help="controller: file holding the salt (made if missing)")
    ap.add_argument("--discover", action="store_true", help="controller: learn the salt of an existing group of this passphrase")
    ap.add_argument("--out", help="where member saves the package (default _misc/build/group-package.grp; - prints it)")
    ap.add_argument("--file")
    ap.add_argument("--gen", type=int, default=1)
    ap.add_argument("--name", default="pc")
    ap.add_argument("--announce", action="store_true")
    ap.add_argument("--ip", help="the device to talk to, when this PC does not get the broadcasts")
    a = ap.parse_args()
    if a.mode == "selftest":
        return cmd_selftest()
    if a.pass_file:
        if a.passphrase:
            ap.error("--pass and --pass-file are alternatives")
        with open(a.pass_file, encoding="utf-8-sig") as f:
            a.passphrase = f.readline().rstrip("\r\n")
    if not a.passphrase:
        ap.error("--pass or --pass-file is required")
    if a.mode != "controller" and (a.salt_file or a.discover):
        ap.error("--salt-file and --discover are for controller")
    finder = Finder(a.passphrase, parse_salt(a.salt) if a.salt and a.mode != "controller" else None)
    if a.mode == "listen":
        return cmd_listen(a, finder)
    if a.mode == "member":
        return cmd_member(a, finder)
    if a.mode == "clients":
        try:
            return cmd_clients(a, finder)
        except KeyboardInterrupt:
            return 0
    if not a.file:
        ap.error("controller needs --file")
    if (a.salt and (a.salt_file or a.discover)) or (a.salt_file and a.discover):
        ap.error("--salt, --salt-file and --discover are alternatives")
    return cmd_controller(a, finder)


if __name__ == "__main__":
    sys.exit(main())
