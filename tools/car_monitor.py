#!/usr/bin/env python3
"""Watch a CAN box live in the car through an ST-Link. Needs only GND, SWCLK and SWDIO.

DO NOT connect the ST-Link's 3.3V wire when the box is powered by the car.

    py tools/car_monitor.py --openocd <path to openocd.exe> watch
        Shows every change on the MCU's output pins, for ANY box, including one
        with protected stock firmware. Turn the ignition on, engage reverse and so
        on, and see which pin follows. Only reads.

    py tools/car_monitor.py --openocd <path to openocd.exe> status --log captures/car.log
        For this project's firmware: live counters, and CAN frames saved as a
        candump log. Only reads.

    py tools/car_monitor.py --openocd <path to openocd.exe> pintest
        For this project's firmware: turns each unassigned output on in turn, so you
        can see what it does. Writes to the output pins only, never to flash.

    py tools/car_monitor.py --openocd <path to openocd.exe> pin PB12 on
        Sets one output and leaves it, for use over a remote session. It stays set
        until changed or until the box restarts. Allowed on the five outputs only.

Add --seconds N before the command to make watch or status stop by itself.
"""
import argparse
import os
import re
import socket
import subprocess
import sys
import tempfile
import time

TCL_PORT = 6666
TERMINATOR = b"\x1a"
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
DEFAULT_MAP = os.path.join(ROOT, "build", "hiworld_op01", "canbox.map")
INTERFACE_CFG = "tools/openocd/interface.cfg"

GPIO_PORTS = {"A": 0x40010800, "B": 0x40010C00, "C": 0x40011000}
ODR_OFFSET = 0x0C
BSRR_OFFSET = 0x10
CRL_OFFSET = 0x00
CRH_OFFSET = 0x04
CAN_ESR = 0x40006418
CAN_MSR = 0x40006404
CAN_TSR = 0x40006408

# The plain outputs measured on the OP01's stock firmware.
OUTPUT_PINS = [("B", 4), ("B", 5), ("B", 6), ("B", 12), ("C", 15)]

DIAG_MAGIC = 0x44494147
DIAG_HEADER_WORDS = 6
DIAG_FRAME_WORDS = 5
DIAG_FRAMES = 128
IGNITION_NAMES = {0: "unknown", 1: "off", 2: "on", 3: "running"}
DISPLAY_FIELDS = ("attempts", "flow_replies", "completed", "failures", "other_sender", "stopped")


class MonitorError(Exception):
    """A failure with a message meant for the user."""


class OpenOcd:
    """Runs OpenOCD and talks to it through its Tcl port."""

    def __init__(self, executable):
        if not os.path.isfile(executable):
            raise MonitorError(f"OpenOCD not found at {executable}")
        self.log = tempfile.TemporaryFile()
        self.process = subprocess.Popen(
            [executable, "-f", INTERFACE_CFG, "-c", f"tcl_port {TCL_PORT}", "-c", "gdb_port disabled",
             "-c", "telnet_port disabled", "-c", "init"],
            # A file, never a pipe: nothing drains a pipe during a long session, and
            # OpenOCD freezes as soon as it fills up.
            cwd=ROOT, stdout=subprocess.DEVNULL, stderr=self.log)
        self.socket = None
        deadline = time.monotonic() + 8
        while time.monotonic() < deadline:
            if self.process.poll() is not None:
                self.log.seek(0)
                error = self.log.read().decode(errors="replace")
                raise MonitorError("OpenOCD could not connect to the box:\n" + error[-800:])
            try:
                self.socket = socket.create_connection(("127.0.0.1", TCL_PORT), timeout=5)
                self.socket.settimeout(30)  # a burst of slow reads took over 5 s in the car
                return
            except OSError:
                time.sleep(0.2)
        raise MonitorError("OpenOCD did not start in time.")

    def command(self, text):
        self.socket.sendall(text.encode("ascii") + TERMINATOR)
        reply = bytearray()
        while not reply.endswith(TERMINATOR):
            chunk = self.socket.recv(65536)
            if not chunk:
                raise MonitorError("Lost contact with OpenOCD. Did the ST-Link disconnect?")
            reply += chunk
        return reply[:-1].decode("ascii", errors="replace").strip()

    def read_words(self, address, count):
        reply = self.command(f"read_memory 0x{address:08X} 32 {count}")
        try:
            words = [int(word, 16) for word in reply.split()]
        except ValueError as error:
            raise MonitorError(f"Could not read the box at 0x{address:08X}: {reply}") from error
        if len(words) != count:
            raise MonitorError(f"Could not read the box at 0x{address:08X}: {reply}")
        return words

    def write_word(self, address, value):
        self.command(f"write_memory 0x{address:08X} 32 {{0x{value:08X}}}")

    def close(self):
        try:
            if self.socket is not None:
                self.command("shutdown")
                self.socket.close()
        except (OSError, MonitorError):
            pass
        try:
            self.process.wait(timeout=3)
        except subprocess.TimeoutExpired:
            self.process.kill()


def find_symbol(map_text, name):
    """Find a variable's address in a GNU ld map, built with -fdata-sections."""
    match = re.search(r"\.(?:bss|data)\." + re.escape(name) + r"\s+(0x[0-9a-fA-F]+)\s+0x[0-9a-fA-F]+", map_text)
    if match is None:
        raise MonitorError(f"{name} is not in the map file. Rebuild the firmware.")
    return int(match.group(1), 16)


def changed_output_pins(previous, current):
    """Return [(pin name, level)] for every output-register bit that changed."""
    changes = []
    for port in sorted(current):
        difference = previous[port] ^ current[port]
        for bit in range(16):
            if difference & (1 << bit):
                changes.append((f"P{port}{bit}", (current[port] >> bit) & 1))
    return changes


def describe_can_errors(esr):
    tx_errors = (esr >> 16) & 0xFF
    rx_errors = esr >> 24
    if esr & 0x04:
        state = "BUS-OFF"
    elif esr & 0x02:
        state = "error passive"
    elif esr & 0x01:
        state = "error warning"
    else:
        state = "OK"
    return f"{state}, TX errors {tx_errors}, RX errors {rx_errors}"


def parse_diag(words):
    """Turn the diagnostics block's words into a dictionary."""
    if words[0] != DIAG_MAGIC:
        raise MonitorError("This box is not running firmware with diagnostics. "
                           "Flash the current build, or use 'watch'.")
    return {"uptime_ms": words[1], "frames_total": words[2], "ignition": IGNITION_NAMES.get(words[3], "?"),
            "acc_on": words[4], "can_up": words[5]}


def parse_diag_frame(words):
    """Turn one logged frame's five words into a candump log line."""
    can_id, timestamp_ms, dlc_word, low, high = words
    dlc = min(dlc_word & 0xFF, 8)
    data = (low.to_bytes(4, "little") + high.to_bytes(4, "little"))[:dlc]
    return f"({timestamp_ms // 1000:06d}.{timestamp_ms % 1000:03d}) can0 {can_id:03X}#{data.hex().upper()}"


def parse_output_pin(name):
    """Turn 'PB12' into ('B', 12), refusing anything but the known plain outputs."""
    match = re.fullmatch(r"P([A-Z])(\d{1,2})", name.upper())
    pin = (match.group(1), int(match.group(2))) if match else None
    if pin not in OUTPUT_PINS:
        allowed = ", ".join(f"P{port}{number}" for port, number in OUTPUT_PINS)
        raise MonitorError(f"{name} is not one of the box's plain outputs: {allowed}")
    return pin


def do_pin(ocd, name, state):
    port, number = parse_output_pin(name)
    configure_output(ocd, port, number)
    set_pin(ocd, port, number, state == "on")
    level = (ocd.read_words(GPIO_PORTS[port] + ODR_OFFSET, 1)[0] >> number) & 1
    print(f"P{port}{number} is now {'ON' if level else 'off'}")


def time_is_up(started, seconds):
    return seconds is not None and time.monotonic() - started >= seconds


def do_watch(ocd, seconds=None):
    print("Watching the output pins. Press Ctrl+C to stop. Now, one at a time:")
    print("  ignition on, start the engine, reverse, lights on, then back again.\n")
    previous = None
    started = time.monotonic()
    while not time_is_up(started, seconds):
        current = {port: ocd.read_words(base + ODR_OFFSET, 1)[0] for port, base in GPIO_PORTS.items()}
        stamp = f"{time.monotonic() - started:7.1f} s"
        if previous is None:
            high = [pin for pin, level in changed_output_pins({p: 0 for p in current}, current) if level]
            print(f"{stamp}  high now: {', '.join(high) or 'none'}")
        else:
            for pin, level in changed_output_pins(previous, current):
                print(f"{stamp}  {pin} went {'HIGH' if level else 'low'}", flush=True)
        previous = current
        time.sleep(0.25)


def do_status(ocd, map_path, log_path, seconds=None):
    started = time.monotonic()
    with open(map_path, encoding="utf-8", errors="replace") as handle:
        map_text = handle.read()
    diag_address = find_symbol(map_text, "g_app_diag")
    display_address = find_symbol(map_text, "g_display_diag")
    frames_address = diag_address + DIAG_HEADER_WORDS * 4
    log = open(log_path, "a", encoding="ascii") if log_path else None
    seen_total = None
    seen_ids = {}

    print("Press Ctrl+C to stop.\n")
    try:
        while not time_is_up(started, seconds):
            diag = parse_diag(ocd.read_words(diag_address, DIAG_HEADER_WORDS))
            total = diag["frames_total"]
            start = total if seen_total is None else seen_total
            start = max(start, total - DIAG_FRAMES)
            for index in range(start, total):
                slot = index % DIAG_FRAMES
                line = parse_diag_frame(ocd.read_words(frames_address + slot * DIAG_FRAME_WORDS * 4, DIAG_FRAME_WORDS))
                can_id = line.split()[2].split("#")[0]
                seen_ids[can_id] = seen_ids.get(can_id, 0) + 1
                if log:
                    log.write(line + "\n")
            seen_total = total
            if log:
                log.flush()

            display = dict(zip(DISPLAY_FIELDS, ocd.read_words(display_address, len(DISPLAY_FIELDS))))
            esr = ocd.read_words(CAN_ESR, 1)[0]
            print(f"up {diag['uptime_ms'] / 1000:6.1f} s | CAN {'up' if diag['can_up'] else 'DOWN'}, "
                  f"{total} frames, {describe_can_errors(esr)} | ignition {diag['ignition']} | "
                  f"display: {display}", flush=True)
            for key in ("206", "2C1", "4ED", "6C1"):
                if key in seen_ids:
                    print(f"    saw {key}: {seen_ids[key]} frames")
            time.sleep(1.0)
    finally:
        if log:
            log.close()


def configure_output(ocd, port, number):
    base = GPIO_PORTS[port]
    register = base + (CRL_OFFSET if number < 8 else CRH_OFFSET)
    shift = (number & 7) * 4
    value = ocd.read_words(register, 1)[0]
    ocd.write_word(register, (value & ~(0xF << shift) & 0xFFFFFFFF) | (0x2 << shift))


def set_pin(ocd, port, number, level):
    bit = 1 << number
    ocd.write_word(GPIO_PORTS[port] + BSRR_OFFSET, bit if level else bit << 16)


def do_pintest(ocd):
    print("Each output goes on for you to look, then back off. Ignition on, please.")
    print("Watch the head unit, the reverse camera and the screen brightness.")
    print("One pin may be the CAN chip's standby: CAN stops while that one is on, which is harmless.\n")
    for port, number in OUTPUT_PINS:
        input(f"Press Enter to turn ON P{port}{number}...")
        configure_output(ocd, port, number)
        set_pin(ocd, port, number, True)
        try:
            input(f"  P{port}{number} is ON. What happened? Note it, then press Enter to turn it off.")
        finally:
            set_pin(ocd, port, number, False)
    print("\nAll done, and all five are off again. Tell me what each one did.")


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--openocd", required=True, help="path to openocd.exe")
    parser.add_argument("--map", default=DEFAULT_MAP, help="map file of the firmware on the box")
    parser.add_argument("--seconds", type=float, help="make watch or status stop after this long")
    commands = parser.add_subparsers(dest="command", required=True)
    commands.add_parser("watch")
    status = commands.add_parser("status")
    status.add_argument("--log", help="save CAN frames to this candump log")
    commands.add_parser("pintest")
    pin = commands.add_parser("pin")
    pin.add_argument("name", help="PB4, PB5, PB6, PB12 or PC15")
    pin.add_argument("state", choices=("on", "off"))
    args = parser.parse_args()

    ocd = None
    try:
        ocd = OpenOcd(args.openocd)
        if args.command == "watch":
            do_watch(ocd, args.seconds)
        elif args.command == "status":
            do_status(ocd, args.map, args.log, args.seconds)
        elif args.command == "pin":
            do_pin(ocd, args.name, args.state)
        else:
            do_pintest(ocd)
    except KeyboardInterrupt:
        print("\nStopped.")
    except (MonitorError, OSError) as error:
        print(f"Error: {error}", file=sys.stderr)
        return 1
    finally:
        if ocd is not None:
            ocd.close()
    return 0


if __name__ == "__main__":
    sys.exit(main())
