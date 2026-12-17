# Minimal read-only TFTP server (RRQ only, octet mode, 512-byte blocks).
# Usage: python tftpd.py <folder> [bind_ip]
import os
import socket
import struct
import sys
import threading

ROOT = os.path.abspath(sys.argv[1])
BIND = sys.argv[2] if len(sys.argv) > 2 else "0.0.0.0"


def send_file(client, name):
    path = os.path.abspath(os.path.join(ROOT, os.path.basename(name)))
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    s.bind((BIND, 0))
    s.settimeout(2)
    if not os.path.isfile(path):
        s.sendto(struct.pack("!HH", 5, 1) + b"File not found\0", client)
        print(f"{client} RRQ {name}: not found", flush=True)
        return
    data = open(path, "rb").read()
    print(f"{client} RRQ {name}: sending {len(data)} bytes", flush=True)
    block = 1
    off = 0
    while True:
        chunk = data[off:off + 512]
        pkt = struct.pack("!HH", 3, block & 0xFFFF) + chunk
        for _ in range(10):
            s.sendto(pkt, client)
            try:
                ack, addr = s.recvfrom(516)
            except socket.timeout:
                continue
            if addr == client and len(ack) >= 4 and struct.unpack("!HH", ack[:4]) == (4, block & 0xFFFF):
                break
        else:
            print(f"{client}: timeout at block {block}", flush=True)
            return
        off += 512
        block += 1
        if len(chunk) < 512:
            print(f"{client}: transfer complete", flush=True)
            return


srv = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
srv.bind((BIND, 69))
print(f"TFTP listening on {BIND}:69, folder {ROOT}", flush=True)
while True:
    pkt, client = srv.recvfrom(1024)
    if len(pkt) > 4 and struct.unpack("!H", pkt[:2])[0] == 1:
        name = pkt[2:].split(b"\0")[0].decode("latin1")
        threading.Thread(target=send_file, args=(client, name), daemon=True).start()
