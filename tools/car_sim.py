#!/usr/bin/env python3
"""Bench test of another CAN box, using a box flashed with the carsim firmware as the car.

    py tools/car_sim.py --openocd <openocd.exe> --serial COM3 captures/bench

Runs through key on, each steering-wheel button and key off, and saves:
    <name>_can.log     everything the other box transmits on CAN (candump format)
    <name>_serial.txt  everything it sends to the head unit, with what triggered it

Only for the bench: see firmware/app/carsim_main.c. Needs pyserial for --serial.
"""
import argparse
import os
import sys
import threading
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

import can_capture
import car_monitor

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
DEFAULT_MAP = os.path.join(ROOT, "build", "hiworld_op01", "carsim.map")
REQUEST_VALID = 0x80000000
CONTROL_IGNITION = 0
CONTROL_WHEEL = 4
CONTROL_STOPPED = 8

# (label, button). All from captures of the real car, or from published notes.
BUTTONS = [("next (right up)", 0x91), ("previous (right down)", 0x92),
           ("left up", 0x81), ("left down", 0x82), ("left knob press", 0x84)]
WHEELS = [("volume up (right wheel)", 0x93, 0x01), ("volume down (right wheel)", 0x93, 0xFF),
          ("left wheel up", 0x83, 0x01), ("left wheel down", 0x83, 0xFF)]


def wheel_word(byte0, byte1, byte2):
    return REQUEST_VALID | byte0 << 16 | byte1 << 8 | byte2


def split_frames(data):
    """Split raw serial bytes into checked frames: (protocol, bytes), or ('?', bytes)."""
    frames = []
    pos = 0
    while pos < len(data):
        if data[pos] == 0x2E and pos + 3 < len(data):
            total = data[pos + 2] + 4
            chunk = data[pos:pos + total]
            if len(chunk) == total and (sum(chunk[1:-1]) ^ 0xFF) & 0xFF == chunk[-1]:
                frames.append(("raise", chunk))
                pos += total
                continue
        if data[pos:pos + 2] == b"\x5a\xa5" and pos + 4 < len(data):
            total = data[pos + 2] + 5
            chunk = data[pos:pos + total]
            if len(chunk) == total and (sum(chunk[2:-1]) - 1) & 0xFF == chunk[-1]:
                frames.append(("hiworld", chunk))
                pos += total
                continue
        frames.append(("?", data[pos:pos + 1]))
        pos += 1
    return frames


class SerialRecorder:
    """Records raw bytes in the background, so each step's output can be labelled."""

    def __init__(self, port):
        import serial
        self.link = serial.Serial(port, 38400, timeout=0.1)
        self.buffer = bytearray()
        self.lock = threading.Lock()
        self.running = True
        self.thread = threading.Thread(target=self._run, daemon=True)
        self.thread.start()

    def _run(self):
        while self.running:
            data = self.link.read(256)
            if data:
                with self.lock:
                    self.buffer += data

    def take(self):
        with self.lock:
            data = bytes(self.buffer)
            self.buffer.clear()
        return data

    def close(self):
        self.running = False
        self.thread.join(timeout=1)
        self.link.close()


class Bench:
    def __init__(self, ocd, capture_address, control_address, can_log, serial_log, recorder):
        self.ocd = ocd
        self.frames = capture_address + can_capture.HEADER_WORDS * 4
        self.total_address = capture_address + 8
        self.control = control_address
        self.can_log = can_log
        self.serial_log = serial_log
        self.recorder = recorder
        self.last_total = ocd.read_words(self.total_address, 1)[0]
        self.seen = {}

    def poll_can(self):
        total = self.ocd.read_words(self.total_address, 1)[0]
        reads, lost = can_capture.plan_reads(self.last_total, total)
        if lost:
            self.can_log.write(f"# lost {lost} frames\n")
        for slot, count in reads:
            words = self.ocd.read_words(self.frames + slot * can_capture.FRAME_WORDS * 4,
                                        count * can_capture.FRAME_WORDS)
            for line in can_capture.frames_to_lines(words):
                self.can_log.write(line + "\n")
                can_id = line.split()[2].split("#")[0]
                self.seen[can_id] = self.seen.get(can_id, 0) + 1
        self.last_total = total
        self.can_log.flush()

    def report_serial(self, label):
        if self.recorder is None:
            return
        data = self.recorder.take()
        lines = []
        for protocol, chunk in split_frames(data):
            lines.append(f"  {protocol:8s} {chunk.hex(' ').upper()}")
        self.serial_log.write(f"=== {label}: {len(data)} bytes\n" + "\n".join(lines) + "\n")
        self.serial_log.flush()
        known = [line for line in lines if not line.startswith("  ?")]
        print(f"{label}: {len(data)} serial bytes, {len(known)} valid frames")
        for line in known[-4:]:
            print(line)

    def step(self, label, seconds):
        self.can_log.write(f"# step: {label}\n")
        deadline = time.monotonic() + seconds
        while time.monotonic() < deadline:
            self.poll_can()
            time.sleep(0.1)
        self.report_serial(label)

    def set_ignition(self, on):
        self.ocd.write_word(self.control + CONTROL_IGNITION, 1 if on else 0)

    def send_wheel(self, byte0, byte1, byte2):
        self.ocd.write_word(self.control + CONTROL_WHEEL, wheel_word(byte0, byte1, byte2))
        time.sleep(0.02)


def run(bench):
    if bench.ocd.read_words(bench.control + CONTROL_STOPPED, 1)[0]:
        raise car_monitor.MonitorError("The simulator stopped: it saw frames that only a car sends. "
                                       "Is it really on the bench?")
    bench.set_ignition(True)
    bench.step("key on, settling", 15)
    bench.step("nothing pressed", 5)
    for label, button in BUTTONS:
        bench.send_wheel(0x01, button, 0x00)
        bench.step(f"{label}: pressed", 0.5)
        bench.send_wheel(0x00, button, 0x01)
        bench.step(f"{label}: released", 2)
    for label, button, direction in WHEELS:
        bench.send_wheel(0x08, button, direction)
        bench.step(label, 2)
    bench.set_ignition(False)
    bench.step("key off", 10)
    bench.set_ignition(True)
    bench.step("key on again", 15)
    print("\nFrames the other box sent on CAN:")
    for can_id, count in sorted(bench.seen.items()):
        print(f"  {can_id}: {count}")
    if not bench.seen:
        print("  none")


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--openocd", required=True, help="path to openocd.exe")
    parser.add_argument("--map", default=DEFAULT_MAP, help="map file of the carsim firmware")
    parser.add_argument("--serial", help="serial port listening to the other box, e.g. COM3")
    parser.add_argument("name", help="start of the output file names")
    args = parser.parse_args()

    ocd = None
    recorder = None
    try:
        with open(args.map, encoding="utf-8", errors="replace") as handle:
            map_text = handle.read()
        capture_address = car_monitor.find_symbol(map_text, "g_capture")
        control_address = car_monitor.find_symbol(map_text, "g_sim")
        if args.serial:
            recorder = SerialRecorder(args.serial)
        ocd = car_monitor.OpenOcd(args.openocd)
        with open(args.name + "_can.log", "a", encoding="ascii") as can_log, \
                open(args.name + "_serial.txt", "a", encoding="ascii") as serial_log:
            run(Bench(ocd, capture_address, control_address, can_log, serial_log, recorder))
    except KeyboardInterrupt:
        print("\nStopped.")
    except (car_monitor.MonitorError, OSError) as error:
        print(f"Error: {error}", file=sys.stderr)
        return 1
    finally:
        if recorder is not None:
            recorder.close()
        if ocd is not None:
            ocd.close()
    return 0


if __name__ == "__main__":
    sys.exit(main())
