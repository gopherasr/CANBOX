"""Print every steering-wheel frame (0x206) seen on the car for a while, with timing.

    py car_wheel.py [seconds]

This showed that a held volume wheel repeats every 300 ms. Runs on the car laptop, like
car_changes.py, with the same paths and the same need for a matching canbox.map.
"""
import struct
import sys
import time

sys.path.insert(0, r"C:\CANBOX_car\CANBOX\tools")
import car_monitor

SECONDS = float(sys.argv[1]) if len(sys.argv) > 1 else 25.0
RING = 128
text = open(r"C:\CANBOX_car\CANBOX\canbox.map", encoding="utf-8", errors="replace").read()
base = car_monitor.find_symbol(text, "g_app_diag")
ocd = car_monitor.OpenOcd(r"C:\CANBOX_car\openocd\bin\openocd.exe")
try:
    last_total = ocd.read_words(base + 8, 1)[0]
    last_stamp = None
    lost = 0
    end = time.monotonic() + SECONDS
    while time.monotonic() < end:
        total = ocd.read_words(base + 8, 1)[0]
        count = total - last_total
        if count > RING:
            lost += count - RING
            last_total = total - RING
            count = RING
        if count:
            words = ocd.read_words(base + 24, RING * 5)
            for n in range(last_total, last_total + count):
                i = (n % RING) * 5
                if words[i] == 0x206:
                    data = struct.pack("<II", words[i + 3], words[i + 4])
                    stamp = words[i + 1]
                    gap = "" if last_stamp is None else " +%d ms" % (stamp - last_stamp)
                    print("%8d 206 %s%s" % (stamp, data[: words[i + 2] & 0xFF].hex(" "), gap), flush=True)
                    last_stamp = stamp
            last_total = total
        time.sleep(0.2)
    print("frames lost between reads:", lost)
finally:
    ocd.close()
