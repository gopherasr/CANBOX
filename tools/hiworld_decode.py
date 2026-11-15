#!/usr/bin/env python3
"""Decode Hiworld serial traffic, to learn exactly what your stock box sends.

From a serial port (needs `py -m pip install pyserial`):
    py tools/hiworld_decode.py --port COM5 --save capture.bin

From a saved capture:
    py tools/hiworld_decode.py capture.bin

Capture before flashing anything: docs/06-reverse-engineering-procedure.md.
Works without pyserial when decoding a file.
"""
import argparse
import sys
import time

SYNC = b"\x5a\xa5"

COMMANDS = {
    0x11: "base info / steering keys",
    0x12: "doors",
    0x13: "trip: instant",
    0x14: "trip: page 1",
    0x15: "trip: page 2",
    0x21: "panel key",
    0x22: "panel knob",
    0x24: "head unit sets car model",
    0x30: "version query",
    0x31: "climate",
    0x41: "parking radar",
    0x42: "warnings",
    0x71: "feature mask 1",
    0x72: "feature mask 2",
    0xC1: "units",
    0xC2: "date/time",
    0xCA: "head unit sets units",
    0xCB: "head unit sets date/time",
    0xE0: "firmware upgrade request",
    0xF0: "version string",
    0xFF: "heartbeat / ack",
}


def checksum(body):
    """Checksum over the length byte, command byte and payload."""
    return (sum(body) - 1) & 0xFF


class FrameParser:
    """Resynchronising parser: yields (cmd, payload, valid) for each frame."""

    def __init__(self):
        self.buffer = bytearray()
        self.skipped = 0

    def feed(self, data):
        self.buffer.extend(data)
        while True:
            start = self.buffer.find(SYNC)
            if start < 0:
                keep = 1 if self.buffer.endswith(SYNC[:1]) else 0
                self.skipped += len(self.buffer) - keep
                del self.buffer[: len(self.buffer) - keep]
                return
            if start:
                self.skipped += start
                del self.buffer[:start]
            if len(self.buffer) < 5:
                return
            length = self.buffer[2]
            total = length + 5
            if len(self.buffer) < total:
                return
            valid = checksum(self.buffer[2 : total - 1]) == self.buffer[total - 1]
            if valid:
                yield self.buffer[3], bytes(self.buffer[4 : total - 1]), True
                del self.buffer[:total]
            else:
                # Not trustworthy: it may be a sync pair inside a payload.
                yield self.buffer[3], bytes(self.buffer[4 : total - 1]), False
                del self.buffer[:2]


def describe(cmd, payload):
    """Human-readable interpretation of the fields whose meaning is known."""
    if cmd == 0xF0:
        return repr(payload.decode("ascii", errors="replace"))
    if cmd == 0xFF and payload:
        return "ack of 0x24" if payload[0] == 0x24 else f"status 0x{payload[0]:02X}"
    if cmd == 0x24 and payload:
        return f"model 0x{payload[0]:02X}, variant 0x{payload[1] if len(payload) > 1 else 0:02X}"
    if cmd == 0x11 and len(payload) >= 4:
        return f"flags 0x{payload[0]:02X}, key 0x{payload[2]:02X}, state {payload[3]}"
    if cmd == 0x12 and len(payload) >= 3:
        names = ["bit0", "bit1", "bonnet", "boot", "RR", "RL", "FR", "FL"]
        open_flags = [names[bit] for bit in range(8) if payload[2] >> bit & 1]
        return "open: " + (", ".join(open_flags) if open_flags else "none")
    return ""


def print_frames(parser, data, previous, show_all):
    for cmd, payload, valid in parser.feed(data):
        if not valid:
            print(f"BAD CHECKSUM cmd=0x{cmd:02X} {payload.hex(' ').upper()}")
            continue
        if not show_all and previous.get(cmd) == payload:
            continue  # repeated frames hide the interesting changes
        previous[cmd] = payload
        name = COMMANDS.get(cmd, "unknown")
        print(f"0x{cmd:02X} {name:28s} [{len(payload):2d}] {payload.hex(' ').upper():40s} {describe(cmd, payload)}")


def from_file(path, show_all):
    with open(path, "rb") as handle:
        data = handle.read()
    parser = FrameParser()
    print_frames(parser, data, {}, show_all)
    if parser.skipped:
        print(f"({parser.skipped} bytes outside any frame)")
    return 0


def from_port(port, baud, save, show_all):
    try:
        import serial
    except ImportError:
        print("Reading a port needs pyserial: py -m pip install pyserial", file=sys.stderr)
        return 1
    parser = FrameParser()
    previous = {}
    output = open(save, "ab") if save else None
    try:
        with serial.Serial(port, baud, timeout=0.1) as link:
            print(f"Listening on {port} at {baud} baud. Ctrl+C to stop.")
            while True:
                data = link.read(256)
                if data:
                    if output:
                        output.write(data)
                        output.flush()
                    print_frames(parser, data, previous, show_all)
                else:
                    time.sleep(0.01)
    except KeyboardInterrupt:
        return 0
    finally:
        if output:
            output.close()


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("file", nargs="?", help="raw capture file")
    parser.add_argument("--port", help="serial port, e.g. COM5")
    parser.add_argument("--baud", type=int, default=38400)
    parser.add_argument("--save", help="also append the raw bytes to this file")
    parser.add_argument("--all", action="store_true", help="also show repeats of unchanged frames")
    args = parser.parse_args()

    if args.port:
        return from_port(args.port, args.baud, args.save, args.all)
    if args.file:
        return from_file(args.file, args.all)
    parser.error("give a capture file or --port")
    return 2


if __name__ == "__main__":
    sys.exit(main())
