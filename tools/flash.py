#!/usr/bin/env python3
"""Flash the box in one go: build, program, check every word, restart.

    py tools/flash.py
        Builds and flashes the normal firmware, build/hiworld_op01/canbox.bin.

    py tools/flash.py build/hiworld_op01/sniffer.bin
        Any other image. Test firmware is not for normal use: put canbox.bin back.

Connect the ST-Link first (README, step 4). The chip sleeps after 60 seconds
without CAN traffic and then does not answer, so the script keeps trying for
--wait seconds: on the desk, replug the ST-Link's USB; in the car, turn the key
on. It starts as soon as the chip answers.

  1. Builds the image with make, through WSL on Windows. --no-build skips this.
  2. Halts the chip, then erases and programs it through the flash registers, as
     make_raw_flash.py does: OpenOCD's own flash commands fail on this clone. The
     first 8 bytes, which start the firmware, are written last.
  3. Reads the image back and compares every word, with the chip still halted.
  4. Only if all of it matches, restarts the chip into the new firmware. If not,
     it erases the first page instead, so the box cannot start a damaged image;
     it stays off until a flash succeeds.

OpenOCD comes from --openocd, else tools/openocd/xpack, else your PATH.
"""
import argparse
import hashlib
import os
import re
import shlex
import shutil
import struct
import subprocess
import sys
import tempfile
import threading
import time

import make_raw_flash

TOOLS = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(TOOLS)
INTERFACE_CFG = os.path.join(TOOLS, "openocd", "interface.cfg")
BUNDLED_OPENOCD = os.path.join(TOOLS, "openocd", "xpack", "bin", "openocd.exe" if os.name == "nt" else "openocd")
DEFAULT_IMAGE = "build/hiworld_op01/canbox.bin"
FIRMWARE_NAMES = ("canbox", "sniffer", "capture", "carsim")

FLASH_BASE = make_raw_flash.FLASH_BASE
RAM_BASE = 0x20000000
RAM_LIMIT = 0x20010000  # this chip has 48 KB; allow up to 64 KB
SR_ERRORS = 0x14  # PGERR and WRPRTERR in FLASH_SR
S_HALT = 1 << 17  # in DHCSR
S_LOCKUP = 1 << 19

MARK = "@@ "  # starts each line the generated script reports a result on
DEFAULT_WAIT_S = 120
# OpenOCD lines shown while it works. With --verbose, or after a failure, all of them.
PROGRESS = re.compile(r"Erasing\.\.\.|Programming \d+ bytes\.\.\.|Checking\.\.\.|  \d+ / \d+|Error")


class FlashError(Exception):
    """A failure with a message meant for the user."""


def find_openocd(given=None):
    """Return the OpenOCD to use: the one given, the bundled one, or the one on PATH."""
    if given:
        if not os.path.isfile(given):
            raise FlashError(f"OpenOCD not found at {given}")
        return given
    if os.path.isfile(BUNDLED_OPENOCD):
        return BUNDLED_OPENOCD
    found = shutil.which("openocd")
    if found:
        return found
    raise FlashError("OpenOCD not found. Unzip xPack OpenOCD into tools/openocd/xpack, put it on your PATH, "
                     "or give its path with --openocd")


def build_command(image_path, root=ROOT, windows=os.name == "nt"):
    """Return the make command that builds this image, or None if make does not build it."""
    try:
        parts = os.path.relpath(image_path, root).replace("\\", "/").split("/")
    except ValueError:  # on another drive
        return None
    if len(parts) != 3 or parts[0] != "build" or parts[2] not in [name + ".bin" for name in FIRMWARE_NAMES]:
        return None
    make = ["make", f"BOARD={parts[1]}", "/".join(parts)]
    if windows:
        # The compiler lives in WSL, as in the README.
        return ["wsl", "--cd", root, "-e", "bash", "-lc", " ".join(shlex.quote(arg) for arg in make)]
    return make


def build(image_path):
    command = build_command(image_path)
    if command is None or not os.path.isfile(os.path.join(ROOT, "Makefile")):
        return
    print("Building...")
    try:
        result = subprocess.run(command, cwd=ROOT)
    except OSError as error:
        raise FlashError(f"could not run {command[0]} to build the image: {error}. "
                         "Build it yourself, then add --no-build") from error
    if result.returncode != 0:
        raise FlashError("the build failed, so nothing was flashed")


def check_image(image):
    """Raise FlashError unless the image looks like firmware for this chip."""
    if len(image) < make_raw_flash.VECTOR_BYTES:
        raise FlashError(f"the image is {len(image)} bytes, too small to be firmware")
    if len(image) > make_raw_flash.FLASH_SIZE:
        raise FlashError(f"the image is {len(image)} bytes, larger than the {make_raw_flash.FLASH_SIZE} byte flash")
    if image.count(0x00) == len(image) or image.count(0xFF) == len(image):
        raise FlashError("the image is blank. A backup made while read protection was on looks like this: "
                         "never flash it")
    stack, reset = struct.unpack_from("<II", image)
    if not RAM_BASE < stack <= RAM_LIMIT or stack % 4:
        raise FlashError(f"the image starts with 0x{stack:08X}, which is not a stack address in RAM. "
                         "Is it a raw .bin firmware image?")
    if not reset & 1 or not FLASH_BASE + make_raw_flash.VECTOR_BYTES <= reset - 1 < FLASH_BASE + len(image):
        raise FlashError(f"the image's reset vector, 0x{reset:08X}, does not point into the image. "
                         "Is it a raw .bin firmware image?")


def image_words(image):
    """The image as little-endian 32-bit words, padded the way erased flash reads."""
    padded = image + b"\xFF" * (-len(image) % 4)
    return list(struct.unpack(f"<{len(padded) // 4}I", padded))


def tcl_path(path):
    """A path for an OpenOCD command: absolute, with forward slashes, in braces."""
    path = os.path.abspath(path).replace("\\", "/")
    if "{" in path or "}" in path:
        raise FlashError(f"OpenOCD cannot take a path with braces in it: {path}")
    return "{" + path + "}"


def generate(image, readback_path):
    """Return the OpenOCD script: program the image, check it, then restart or disarm the chip."""
    words = image_words(image)
    lines = [
        "# Generated by tools/flash.py",
        "gdb_port disabled",
        "tcl_port disabled",
        "telnet_port disabled",
        "init",
        # Stop the running firmware. The script only writes memory and never runs the CPU,
        # so it carries on even if the halt fails.
        "catch {halt}",
        f'echo "{MARK}connected"',
    ]
    lines += make_raw_flash.flash_commands(image)
    lines += [
        f"if {{[catch {{read_memory 0x{make_raw_flash.FLASH_SR:08X} 32 1}} flash_sr]}} {{set flash_sr unreadable}}",
        f'echo "{MARK}flash_sr $flash_sr"',
        'echo "Checking..."',
        f"catch {{dump_image {tcl_path(readback_path)} 0x{FLASH_BASE:08X} {len(image)}}}",
        "set expected {",
    ]
    lines += [" ".join(f"0x{word:08x}" for word in words[i:i + 8]) for i in range(0, len(words), 8)]
    lines += [
        "}",
        "set mismatches -1",
        f"if {{[catch {{read_memory 0x{FLASH_BASE:08X} 32 {len(words)}}} actual] == 0}} {{",
        f"    if {{[llength $actual] == {len(words)}}} {{",
        "        set mismatches 0",
        "        foreach want $expected got $actual {",
        "            if {$want != $got} {incr mismatches}",
        "        }",
        "    }",
        "}",
        f'echo "{MARK}mismatches $mismatches"',
        "if {$mismatches == 0} {",
    ]
    lines += ["    " + line for line in make_raw_flash.restart_commands()]
    lines += [
        "    sleep 300",
        f"    if {{[catch {{read_memory 0x{make_raw_flash.DHCSR:08X} 32 1}} dhcsr]}} {{set dhcsr unreadable}}",
        f'    echo "{MARK}dhcsr $dhcsr"',
        "} else {",
        "    # Leave the chip nothing to start, rather than a damaged image.",
        "    if {[catch {",
    ]
    lines += ["        " + line for line in make_raw_flash.erase_first_page_commands()]
    lines += [
        f'    }}] == 0}} {{echo "{MARK}disarmed"}}',
        "}",
        "shutdown",
    ]
    return "\n".join(lines) + "\n"


def parse_marks(lines):
    """Return {name: value} for the results the generated script reported."""
    marks = {}
    for line in lines:
        position = line.find(MARK)
        if position >= 0:
            name, _, value = line[position + len(MARK):].strip().partition(" ")
            marks[name] = value.strip()
    return marks


def as_int(text):
    try:
        return int(text, 0)
    except (TypeError, ValueError):
        return None


def judge(marks, image, readback):
    """Return (success, lines for the user) from what the script reported."""
    if "connected" not in marks:
        return False, ["Could not reach the chip, so nothing was written. It is asleep, unpowered or not wired: "
                       "see README step 4."]
    mismatches = as_int(marks.get("mismatches"))
    if mismatches is None:
        return False, ["The flash stopped partway. The box may not start until a flash succeeds: run this again."]
    report = []
    flash_sr = as_int(marks.get("flash_sr"))
    if flash_sr is not None and flash_sr & SR_ERRORS:
        report.append(f"The flash controller reported an error (FLASH_SR 0x{flash_sr:02X}).")
    if mismatches != 0:
        if mismatches < 0:
            report.append("Check FAILED: the flash could not be read back.")
        else:
            report.append(f"Check FAILED: {mismatches} of {len(image_words(image))} words differ from the image.")
        if "disarmed" in marks:
            report.append("The first page was erased, so the box will not start until a flash succeeds: "
                          "run this again.")
        else:
            report.append("Erasing the first page failed too. Do not use the box until a flash succeeds: "
                          "run this again.")
        return False, report
    if readback is not None and readback != image:
        report.append("Check FAILED: the read-back copy differs from the image, though the word check passed. "
                      "Run this again.")
        return False, report
    report.append(f"Checked: the flash matches the image, all {len(image)} bytes.")
    dhcsr = as_int(marks.get("dhcsr"))
    if dhcsr is None:
        report.append("Could not confirm the restart: power-cycle the box.")
    elif dhcsr & S_LOCKUP:
        report.append("The new firmware locked up the CPU as it started. Flash the previous firmware.")
        return False, report
    elif dhcsr & S_HALT:
        report.append("The chip is still halted: power-cycle the box to start the new firmware.")
    else:
        report.append("The box restarted and is running the new firmware.")
    return True, report


def session_timeout_s(image):
    """Far longer than a session can take: programming runs at a few kilobytes a minute."""
    return 10 * 60 + 60 * len(image) // 1024


def run_openocd(openocd, script_path, work_dir, timeout_s, verbose):
    """Run one OpenOCD session, showing its progress, and return all of its output lines."""
    command = [openocd, "-f", INTERFACE_CFG.replace("\\", "/"), "-f", script_path.replace("\\", "/")]
    process = subprocess.Popen(command, cwd=work_dir, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    timed_out = threading.Event()

    def stop():
        timed_out.set()
        process.kill()

    timer = threading.Timer(timeout_s, stop)
    timer.start()
    lines = []
    connected = False
    try:
        for raw in process.stdout:
            line = raw.decode("ascii", errors="replace").rstrip()
            lines.append(line)
            if verbose:
                print(line)
            elif MARK + "connected" in line:
                connected = True
                print("Connected, and the chip is halted.")
            elif connected and MARK not in line and PROGRESS.match(line):
                print("  " + line.strip())
        process.wait()
    finally:
        timer.cancel()
        if process.poll() is None:
            process.kill()
            process.wait()
    if timed_out.is_set():
        lines.append(f"Error: OpenOCD was stopped after {timeout_s // 60} minutes")
    return lines


def run_when_reachable(openocd, script_path, work_dir, timeout_s, wait_s, verbose):
    """Run the script, trying again while the chip does not answer. Return the last session's output.

    A session that did not connect wrote nothing, so trying again is safe. One that
    connected is never repeated."""
    deadline = time.monotonic() + wait_s
    told = False
    while True:
        lines = run_openocd(openocd, script_path, work_dir, timeout_s, verbose)
        if "connected" in parse_marks(lines) or time.monotonic() >= deadline:
            return lines
        if not told:
            print(f"The chip does not answer: it is asleep or unpowered. Trying for up to {wait_s} s.")
            print("  On the desk, replug the ST-Link's USB. In the car, turn the key on.")
            told = True
        time.sleep(1)


def flash(args):
    image_path = os.path.abspath(args.image)
    openocd = find_openocd(args.openocd)
    if not args.no_build:
        build(image_path)
    try:
        with open(image_path, "rb") as handle:
            image = handle.read()
    except OSError as error:
        raise FlashError(f"cannot read the image: {error}") from error
    check_image(image)

    name = os.path.basename(image_path)
    print(f"Flashing {name}: {len(image)} bytes, SHA-256 {hashlib.sha256(image).hexdigest()}")
    if name == "carsim.bin":
        print("  carsim plays the car: bench only, never in a car.")
    elif name != "canbox.bin":
        print("  This is test firmware, not for normal use. Flash canbox.bin back afterwards.")

    started = time.monotonic()
    work_dir = tempfile.mkdtemp(prefix="canbox_flash_")
    try:
        script_path = os.path.join(work_dir, "flash.cfg")
        readback_path = os.path.join(work_dir, "readback.bin")
        with open(script_path, "w", encoding="ascii") as handle:
            handle.write(generate(image, readback_path))
        lines = run_when_reachable(openocd, script_path, work_dir, session_timeout_s(image), args.wait, args.verbose)
        readback = None
        if os.path.isfile(readback_path):
            with open(readback_path, "rb") as handle:
                readback = handle.read()
    finally:
        shutil.rmtree(work_dir, ignore_errors=True)

    success, report = judge(parse_marks(lines), image, readback)
    if not success and not args.verbose:
        print("OpenOCD's last lines:")
        for line in lines[-25:]:
            print("  | " + line)
    for line in report:
        print(line)
    minutes, seconds = divmod(int(time.monotonic() - started), 60)
    print(f"Done in {minutes} min {seconds} s." if success else "FAILED.")
    return 0 if success else 1


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("image", nargs="?", help=f"raw .bin firmware image (default: {DEFAULT_IMAGE})")
    parser.add_argument("--openocd", help="path to openocd.exe")
    parser.add_argument("--no-build", action="store_true", help="flash the image as it is, without running make")
    parser.add_argument("--wait", type=int, default=DEFAULT_WAIT_S, metavar="SECONDS",
                        help="how long to keep trying to reach the chip (default: %(default)s)")
    parser.add_argument("--verbose", action="store_true", help="show all of OpenOCD's output")
    args = parser.parse_args()
    if args.image is None:
        args.image = os.path.join(ROOT, DEFAULT_IMAGE)
    sys.stdout.reconfigure(line_buffering=True)
    try:
        return flash(args)
    except FlashError as error:
        print(f"Error: {error}", file=sys.stderr)
        return 1
    except KeyboardInterrupt:
        print("\nStopped. If it had started writing, the box will not start until a flash succeeds: "
              "run this again.", file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())
