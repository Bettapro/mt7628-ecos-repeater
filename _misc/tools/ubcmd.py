# Sends a command to an already open U-Boot CLI and prints the output up to the prompt.
# Usage: python ubcmd.py "<command>" [timeout_s] [log]
import sys, time, serial
cmd = sys.argv[1]
timeout = float(sys.argv[2]) if len(sys.argv) > 2 else 10
log = open(sys.argv[3], "ab") if len(sys.argv) > 3 else None
s = serial.Serial("COM5", 57600, timeout=0.1)
s.reset_input_buffer()
s.write(cmd.encode() + b"\r")
buf = b""
end = time.time() + timeout
while time.time() < end:
    d = s.read(1024)
    if d:
        buf += d
        if log: log.write(d); log.flush()
        if buf.rstrip().endswith(b"MT7628 #"):
            break
sys.stdout.write(buf.decode("latin1"))
