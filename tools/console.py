"""Serial console: python tools/console.py PORT [command | -] [seconds]        (needs pyserial)

Commands: a = Atkinson dithering, b = Bayer, c = near-black cut on/off, d = mute the buzzer, z = dump the OLED frame.
Opening the port does not reset the board. If USB is unplugged, the console waits and reconnects.
"""
import sys
import time

import serial

sys.stdout.reconfigure(encoding="utf-8")
port = sys.argv[1]
command = sys.argv[2] if len(sys.argv) > 2 and sys.argv[2] != "-" else ""
end = time.time() + float(sys.argv[3] if len(sys.argv) > 3 else 1e9)


def say(text):
    print(time.strftime("%X"), text, flush=True)


s, lost = None, False
while time.time() < end:
    try:
        if s is None:
            s = serial.Serial(baudrate=115200, timeout=0.2)
            s.port, s.dtr, s.rts = port, False, False
            s.open()
            say(f"[{port} open]")
            lost = False
            if command:
                s.write(command.encode())
                command = ""
        line = s.readline().decode("utf-8", "replace").rstrip()
        if line:
            say(line)
    except (serial.SerialException, OSError):
        if not lost:
            say(f"[{port} not available, waiting]")
            lost = True
        try:
            s.close()
        except Exception:
            pass
        s = None
        time.sleep(0.5)
