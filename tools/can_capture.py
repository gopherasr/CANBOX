#!/usr/bin/env python3
"""Save all CAN traffic from a box running the capture firmware, through an ST-Link.

    py tools/can_capture.py --openocd <path to openocd.exe> --seconds 300 captures/full.log

Only reads. The output is a candump log for tools/can_diff.py. It also records every
change on the MCU's input pins, as comment lines starting with "# pins".
"""
import argparse
import os
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

import car_monitor

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
DEFAULT_MAP = os.path.join(ROOT, "build", "hiworld_op01", "capture.map")

CAPTURE_MAGIC = 0x43415054
HEADER_WORDS = 4
FRAME_WORDS = 5
CAPTURE_FRAMES = 1024
IDR_OFFSET = 0x08
MAX_FRAMES_PER_READ = 256
# These toggle constantly as data passes, so they say nothing about the car's state.
BUSY_PINS = {"PB8", "PB9", "PA2", "PA3", "PA13", "PA14"}


def plan_reads(last_total, total, capacity=CAPTURE_FRAMES):
    """Return (slot, count) reads covering frames since last_total, and how many were lost."""
    lost = max(0, total - last_total - capacity)
    first = max(last_total, total - capacity)
    reads = []
    while first < total:
        slot = first % capacity
        count = min(total - first, capacity - slot, MAX_FRAMES_PER_READ)
        reads.append((slot, count))
        first += count
    return reads, lost


def frames_to_lines(words):
    """Turn a block of frame words into candump lines."""
    return [car_monitor.parse_diag_frame(words[i:i + FRAME_WORDS]) for i in range(0, len(words), FRAME_WORDS)]


def capture(ocd, address, log, seconds):
    frames_address = address + HEADER_WORDS * 4
    magic = ocd.read_words(address, 1)[0]
    if magic != CAPTURE_MAGIC:
        raise car_monitor.MonitorError("This box is not running the capture firmware.")

    started = time.monotonic()
    last_total = ocd.read_words(address + 8, 1)[0]
    last_pins = None
    total_lost = 0
    last_report = 0.0

    while seconds is None or time.monotonic() - started < seconds:
        total = ocd.read_words(address + 8, 1)[0]
        if total < last_total:
            log.write("# the box restarted\n")
            print("The box restarted.", flush=True)
            last_total = 0
        reads, lost = plan_reads(last_total, total)
        if lost:
            total_lost += lost
            log.write(f"# lost {lost} frames\n")
        for slot, count in reads:
            words = ocd.read_words(frames_address + slot * FRAME_WORDS * 4, count * FRAME_WORDS)
            log.write("\n".join(frames_to_lines(words)) + "\n")
        last_total = total

        pins = {port: ocd.read_words(base + IDR_OFFSET, 1)[0] for port, base in car_monitor.GPIO_PORTS.items()}
        elapsed = time.monotonic() - started
        if last_pins is None:
            text = " ".join(f"{port}={value:04X}" for port, value in pins.items())
            log.write(f"# pins {elapsed:7.1f} s start {text}\n")
            print(f"{elapsed:6.1f} s  input pins at start: {text}", flush=True)
        else:
            for pin, level in car_monitor.changed_output_pins(last_pins, pins):
                if pin in BUSY_PINS:
                    continue
                log.write(f"# pins {elapsed:7.1f} s {pin}={level}\n")
                print(f"{elapsed:6.1f} s  pin {pin} went {'HIGH' if level else 'low'}", flush=True)
        last_pins = pins
        log.flush()

        if elapsed - last_report >= 5.0:
            last_report = elapsed
            print(f"{elapsed:6.1f} s  {total} frames captured, {total_lost} lost", flush=True)
        time.sleep(0.2)

    print(f"Finished: {last_total} frames captured, {total_lost} lost.")


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--openocd", required=True, help="path to openocd.exe")
    parser.add_argument("--map", default=DEFAULT_MAP, help="map file of the capture firmware")
    parser.add_argument("--seconds", type=float, help="stop after this long")
    parser.add_argument("log", help="candump log to write")
    args = parser.parse_args()

    ocd = None
    try:
        with open(args.map, encoding="utf-8", errors="replace") as handle:
            address = car_monitor.find_symbol(handle.read(), "g_capture")
        ocd = car_monitor.OpenOcd(args.openocd)
        with open(args.log, "a", encoding="ascii") as log:
            capture(ocd, address, log, args.seconds)
    except KeyboardInterrupt:
        print("\nStopped.")
    except (car_monitor.MonitorError, OSError) as error:
        print(f"Error: {error}", file=sys.stderr)
        return 1
    finally:
        if ocd is not None:
            ocd.close()
    return 0


if __name__ == "__main__":
    sys.exit(main())
