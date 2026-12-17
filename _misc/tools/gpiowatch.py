# Polls the MT7628 GPIO data registers (eCos shell "os" -> "reg r")
# and prints every bit that changes, with its GPIO number.
# Usage: python gpiowatch.py [seconds]
import re
import sys
import time

import serial

SECS = float(sys.argv[1]) if len(sys.argv) > 1 else 60
REGS = {0xB0000620: 0, 0xB0000624: 32, 0xB0000628: 64}  # GPIO_DATA_0/1/2
s = serial.Serial("COM5", 57600, timeout=0.05)


def rd(addr):
    s.reset_input_buffer()
    s.write(f"reg r 0x{addr:08x}\r".encode())
    buf = b""
    end = time.time() + 1.5
    while time.time() < end:
        buf += s.read(256)
        m = re.search(rb"Value = 0x\s*([0-9a-fA-F]+)", buf)
        if m and buf.rstrip().endswith(b"OS>"):
            return int(m.group(1), 16)
    return None


s.write(b"os\r")
time.sleep(0.5)
last = {a: rd(a) for a in REGS}
print("initial state:", {hex(a): hex(v) if v is not None else None for a, v in last.items()}, flush=True)
print("PRESS THE BUTTON NOW", flush=True)
end = time.time() + SECS
while time.time() < end:
    for a, base in REGS.items():
        v = rd(a)
        if v is None or last[a] is None:
            continue
        diff = v ^ last[a]
        for bit in range(32):
            if diff >> bit & 1:
                print(f"{time.strftime('%H:%M:%S')} GPIO{base + bit} -> {v >> bit & 1}", flush=True)
        last[a] = v
print("end", flush=True)
