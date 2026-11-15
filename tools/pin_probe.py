#!/usr/bin/env python3
"""Check one pin of another CAN box for serial data, on the carsim bench.

    py tools/pin_probe.py --openocd <openocd.exe> --serial COM5 <label>

The Uno runs tools/arduino_pin_probe/arduino_pin_probe.ino with the pin under test on
A0. While it reports, this cycles the simulated key and presses the wheel buttons.
"""
import argparse
import os
import re
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

import car_monitor
import car_sim

SAMPLE = re.compile(r"([\d.]+)V edges=(\d+) us=(\d+)")
UNO_START_SECONDS = 2.5
PRESSES = [(0x01, 0x91, 0x00), (0x00, 0x91, 0x01), (0x01, 0x92, 0x00), (0x00, 0x92, 0x01),
           (0x08, 0x93, 0x01), (0x08, 0x93, 0xFF)]


def parse_samples(lines):
    """Return (volts, edges, shortest_us) for each report line that is complete."""
    samples = []
    for line in lines:
        match = SAMPLE.search(line)
        if match:
            samples.append((float(match[1]), int(match[2]), int(match[3])))
    return samples


def summarise(label, samples):
    if not samples:
        return f"{label}: no reports from the Uno. Is the sketch loaded?"
    volts = [sample[0] for sample in samples]
    edges = sum(sample[1] for sample in samples)
    text = f"{label}: {min(volts):.2f} to {max(volts):.2f} V, {edges} changes"
    gaps = [sample[2] for sample in samples if sample[1]]
    if gaps:
        shortest = min(gaps)
        text += f", shortest {shortest} us (at most about {1000000 // max(shortest, 1)} baud)"
    return text


def run(ocd, control, link, label):
    time.sleep(UNO_START_SECONDS)
    link.reset_input_buffer()
    ocd.write_word(control + car_sim.CONTROL_IGNITION, 0)
    time.sleep(2)
    ocd.write_word(control + car_sim.CONTROL_IGNITION, 1)
    time.sleep(3)
    for byte0, byte1, byte2 in PRESSES:
        ocd.write_word(control + car_sim.CONTROL_WHEEL, car_sim.wheel_word(byte0, byte1, byte2))
        time.sleep(1)
    lines = link.read(link.in_waiting).decode("ascii", "replace").splitlines()
    return summarise(label, parse_samples(lines))


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--openocd", required=True, help="path to openocd.exe")
    parser.add_argument("--map", default=car_sim.DEFAULT_MAP, help="map file of the carsim firmware")
    parser.add_argument("--serial", required=True, help="serial port of the Uno, e.g. COM5")
    parser.add_argument("label", help="name of the pin under test, used in the result")
    args = parser.parse_args()

    import serial

    ocd = None
    try:
        with open(args.map, encoding="utf-8", errors="replace") as handle:
            control = car_monitor.find_symbol(handle.read(), "g_sim")
        with serial.Serial(args.serial, 115200, timeout=0.1) as link:
            ocd = car_monitor.OpenOcd(args.openocd)
            print(run(ocd, control, link, args.label))
    except (car_monitor.MonitorError, OSError) as error:
        print(f"Error: {error}", file=sys.stderr)
        return 1
    finally:
        if ocd is not None:
            ocd.close()
    return 0


if __name__ == "__main__":
    sys.exit(main())
