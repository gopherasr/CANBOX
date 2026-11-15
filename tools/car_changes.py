"""Log every change in the payload of each CAN ID seen on the car.

    py car_changes.py [seconds]

The quickest way to find a signal: touch nothing for 10 s, then change one thing at a time,
about 10 s apart. It reads the normal firmware's diagnostic ring (g_app_diag) over an
ST-Link, so canbox.map must match the firmware on the chip. Every frame is read as long as
the "lost" count at the end stays 0.

Runs on the car laptop: the paths below assume the project at C:\\CANBOX_car\\CANBOX.
"""
import struct
import sys
import time

sys.path.insert(0, r"C:\CANBOX_car\CANBOX\tools")
import car_monitor

SECONDS = float(sys.argv[1]) if len(sys.argv) > 1 else 120.0
RING = 128
text = open(r"C:\CANBOX_car\CANBOX\canbox.map", encoding="utf-8", errors="replace").read()
base = car_monitor.find_symbol(text, "g_app_diag")
ocd = car_monitor.OpenOcd(r"C:\CANBOX_car\openocd\bin\openocd.exe")
out = open(r"C:\CANBOX_car\CANBOX\lights_changes.log", "w", encoding="ascii")
try:
    last_total = ocd.read_words(base + 8, 1)[0]
    latest = {}
    start_stamp = None
    lost = 0
    frames = 0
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
                can_id, stamp = words[i], words[i + 1]
                data = struct.pack("<II", words[i + 3], words[i + 4])[: words[i + 2] & 0xFF].hex(" ")
                frames += 1
                if start_stamp is None:
                    start_stamp = stamp
                if can_id not in latest:
                    print("%7.1f %03X first %s" % ((stamp - start_stamp) / 1000.0, can_id, data), file=out)
                elif latest[can_id] != data:
                    print("%7.1f %03X %s -> %s" % ((stamp - start_stamp) / 1000.0, can_id, latest[can_id], data), file=out)
                latest[can_id] = data
            last_total = total
            out.flush()
        time.sleep(0.15)
    print("frames", frames, "lost", lost, file=out)
finally:
    out.close()
    ocd.close()
print(open(r"C:\CANBOX_car\CANBOX\lights_changes.log", encoding="ascii").read())
