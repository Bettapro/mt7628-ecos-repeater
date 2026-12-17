import serial, sys, time
cmd = sys.argv[1] if len(sys.argv) > 1 else ""
wait = float(sys.argv[2]) if len(sys.argv) > 2 else 2
s = serial.Serial("COM5", 57600, timeout=0.2)
s.reset_input_buffer()
s.write((cmd + "\r").encode())
end = time.time() + wait
buf = b""
while time.time() < end:
    d = s.read(4096)
    if d:
        buf += d
        end = max(end, time.time() + 0.8)
sys.stdout.write(buf.decode("latin1"))
s.close()
