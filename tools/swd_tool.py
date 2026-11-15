#!/usr/bin/env python3
"""Program and inspect the CAN box through an Arduino running arduino_swd.ino.

    py tools/swd_tool.py --port COM5 linetest
    py tools/swd_tool.py --port COM5 rawtest
    py tools/swd_tool.py --port COM5 rawsweep
    py tools/swd_tool.py --port COM5 catch
    py tools/swd_tool.py --port COM5 info
    py tools/swd_tool.py --port COM5 probe captures/probe.log
    py tools/swd_tool.py --port COM5 backup captures/stock_flash.bin
    py tools/swd_tool.py --port COM5 unlock --yes-erase-everything
    py tools/swd_tool.py --port COM5 flash build/hiworld_op01/sniffer.bin --yes-erase-everything

linetest, info, probe and backup only read. catch stops the chip until its next
power-up, and changes nothing stored on it. unlock and flash destroy what is on it.
Needs pyserial: py -m pip install pyserial
See docs/07-programming-with-arduino-uno.md.
"""
import argparse
import subprocess
import sys
import time

FLASH_BASE = 0x08000000
FLASH_SIZE = 256 * 1024
READ_CHUNK_WORDS = 64
PROGRAM_CHUNK_BYTES = 64

FLASH_KEYR = 0x40022004
FLASH_OPTKEYR = 0x40022008
FLASH_SR = 0x4002200C
FLASH_CR = 0x40022010
FLASH_OBR = 0x4002201C
FLASH_KEY1 = 0x45670123
FLASH_KEY2 = 0xCDEF89AB
SR_BSY = 0x01
SR_ERRORS = 0x14
SR_CLEAR = 0x34
CR_PG = 0x01
CR_MER = 0x04
CR_OPTPG = 0x10
CR_OPTER = 0x20
CR_STRT = 0x40
CR_LOCK = 0x80
CR_OPTWRE = 0x200
OPTION_RDP_ADDRESS = 0x1FFFF800
RDP_OFF_KEY = 0x00A5
OBR_RDPRT = 0x02

DHCSR = 0xE000EDF0
DEMCR = 0xE000EDFC
AIRCR = 0xE000ED0C
DBGMCU_CR = 0xE0042004
DHCSR_HALT = 0xA05F0003
DHCSR_RUN = 0xA05F0000
AIRCR_RESET = 0x05FA0004
DBG_KEEP_ALIVE = 0x07  # keep debug working through sleep, stop and standby

# The same registers as tools/openocd/probe.cfg, in the format decode_probe.py reads.
PROBE_REGISTERS = [
    ("IDCODE", 0xE0042000), ("FLASH_SIZE", 0x1FFFF7E0),
    ("UID0", 0x1FFFF7E8), ("UID1", 0x1FFFF7EC), ("UID2", 0x1FFFF7F0),
    ("FLASH_OBR", 0x4002201C), ("FLASH_WRPR", 0x40022020),
    ("RCC_CR", 0x40021000), ("RCC_CFGR", 0x40021004),
    ("RCC_APB2ENR", 0x40021018), ("RCC_APB1ENR", 0x4002101C),
    ("AFIO_MAPR", 0x40010004),
    ("GPIOA_CRL", 0x40010800), ("GPIOA_CRH", 0x40010804), ("GPIOA_ODR", 0x4001080C),
    ("GPIOB_CRL", 0x40010C00), ("GPIOB_CRH", 0x40010C04), ("GPIOB_ODR", 0x40010C0C),
    ("GPIOC_CRL", 0x40011000), ("GPIOC_CRH", 0x40011004), ("GPIOC_ODR", 0x4001100C),
    ("GPIOD_CRL", 0x40011400), ("GPIOD_CRH", 0x40011404), ("GPIOD_ODR", 0x4001140C),
    ("CAN_MCR", 0x40006400), ("CAN_MSR", 0x40006404), ("CAN_BTR", 0x4000641C),
    ("USART1_BRR", 0x40013808), ("USART1_CR1", 0x4001380C),
    ("USART2_BRR", 0x40004408), ("USART2_CR1", 0x4000440C),
    ("USART3_BRR", 0x40004808), ("USART3_CR1", 0x4000480C),
    ("SCB_VTOR", 0xE000ED08),
]

NOACK_HELP = """Nothing answered on SWD. The PC and the Arduino are fine. Next:
  1. Run the 'linetest' command, which checks the wires for you.
  2. Try swapping CLK and SWD.
  3. Run the 'catch' command, in case the stock firmware turns SWD off after boot.
See docs/07-programming-with-arduino-uno.md."""


class ToolError(Exception):
    """A failure with a message meant for the user."""


class TargetError(ToolError):
    """The board answered ERR. reason is the word after ERR."""

    def __init__(self, reason, command):
        super().__init__(f"{command!r} failed: {reason}")
        self.reason = reason


class Link:
    """Stop-and-wait line protocol over any object with write() and readline()."""

    def __init__(self, stream):
        self.stream = stream

    def sync(self):
        """Get past any stray bytes the board received while restarting.

        A stray byte would join the front of the first command and corrupt it, so
        a harmless command goes first. If it fails, its reply is simply discarded.
        """
        for _ in range(5):
            try:
                self.command("V")
                return
            except TargetError:
                continue
        raise ToolError("The board keeps rejecting commands. Upload the sketch again.")

    def command(self, line, wait_s=0):
        """Send a command and return its reply, waiting up to wait_s extra seconds.

        Slow commands wait by reading again. Never change the port's timeout while
        it is open: on a real board that corrupted the next command (ERR BADCMD).
        """
        self.stream.write((line + "\n").encode("ascii"))
        if hasattr(self.stream, "flush"):
            self.stream.flush()
        deadline = time.monotonic() + wait_s
        raw = self.stream.readline()
        while not raw.endswith(b"\n") and time.monotonic() < deadline:
            raw += self.stream.readline()
        if not raw:
            raise ToolError(f"no reply to {line.split()[0]!r}: is the sketch uploaded and the port right?")
        reply = raw.decode("ascii", errors="replace").strip()
        if reply == "OK":
            return ""
        if reply.startswith("OK "):
            return reply[3:]
        if reply.startswith("ERR"):
            raise TargetError(reply[3:].strip(), line[:40])
        raise ToolError(f"unexpected reply: {reply!r}")


class Target:
    """Chip operations, expressed as memory reads and writes."""

    def __init__(self, link):
        self.link = link

    def connect(self):
        try:
            return int(self.link.command("C"), 16)
        except TargetError as error:
            if error.reason == "NOACK":
                raise ToolError(NOACK_HELP) from error
            raise

    def read32(self, address):
        return int(self.link.command(f"R {address:08X}"), 16)

    def read_block(self, address, words):
        reply = self.link.command(f"D {address:08X} {words:X}")
        return [int(word, 16) for word in reply.split()]

    def write32(self, address, value):
        self.link.command(f"W {address:08X} {value:08X}")

    def write16(self, address, value):
        self.link.command(f"H {address:08X} {value:04X}")

    def read_protected(self):
        return bool(self.read32(FLASH_OBR) & OBR_RDPRT)

    def keep_debug_alive(self):
        """Stop the running firmware's sleep from cutting the debug link."""
        try:
            self.write32(DBGMCU_CR, self.read32(DBGMCU_CR) | DBG_KEEP_ALIVE)
        except TargetError:
            pass  # only a convenience; some chips may refuse it

    def halt(self):
        self.write32(DHCSR, DHCSR_HALT)

    def restart(self):
        """Let the chip run from reset. Clones may not answer the reset write."""
        self.write32(DHCSR, DHCSR_RUN)
        try:
            self.write32(AIRCR, AIRCR_RESET)
        except TargetError:
            pass

    def wait_flash_idle(self, timeout_s):
        deadline = time.monotonic() + timeout_s
        while True:
            status = self.read32(FLASH_SR)
            if not status & SR_BSY:
                if status & SR_ERRORS:
                    raise ToolError(f"flash controller reports an error: FLASH_SR=0x{status:08X}")
                return
            if time.monotonic() > deadline:
                raise ToolError("the flash controller stayed busy")
            time.sleep(0.01)

    def unlock_flash(self):
        self.write32(FLASH_KEYR, FLASH_KEY1)
        self.write32(FLASH_KEYR, FLASH_KEY2)
        if self.read32(FLASH_CR) & CR_LOCK:
            raise ToolError("the flash controller stayed locked. This clone may use different keys.")
        self.write32(FLASH_SR, SR_CLEAR)


def do_info(target):
    dpidr = target.connect()
    print(f"Debug port ID: 0x{dpidr:08X}")
    print(f"Device ID:     0x{target.read32(0xE0042000):08X}")
    print(f"Flash size:    {target.read32(0x1FFFF7E0) & 0xFFFF} KB")
    protected = target.read_protected()
    print(f"Read protect:  {'ON: the stock firmware cannot be backed up' if protected else 'off: back it up now'}")


def interpret_line_test(reply):
    """Turn the board's T reply into (problems, ack, millivolts)."""
    fields = dict(item.split("=") for item in reply.split())
    value = {key: int(text) for key, text in fields.items()}
    problems = []

    if not value["CR"]:
        problems.append("CLK stays low when released: its resistor to 3.3V is missing or not "
                        "connected, the 3.3V wire is off, or CLK touches GND.")
    if not value["IR"]:
        problems.append("SWD stays low when released: its resistor to 3.3V is missing or not "
                        "connected, the 3.3V wire is off, or SWD touches GND.")
    if value["CR"] and value["CL"]:
        problems.append("CLK stays high when pulled low: it is probably wired straight to 3.3V "
                        "instead of through a resistor, or it is not on the Arduino's D2 pin.")
    if value["IR"] and value["IL"]:
        problems.append("SWD stays high when pulled low: it is probably wired straight to 3.3V "
                        "instead of through a resistor, or it is not on the Arduino's D3 pin.")
    if value["CR"] and value["IR"] and (not value["CI"] or not value["IC"]):
        problems.append("CLK and SWD are shorted together.")
    return problems, value["ACK"], value["MV"]


def do_linetest(target, a0_wired):
    problems, ack, millivolts = interpret_line_test(target.link.command("T"))

    # An unconnected A0 still gives a plausible-looking number, so only show it on request.
    if a0_wired:
        print(f"Voltage on A0: {millivolts / 1000:.2f} V (about 3.3 V is good, below 2.9 V is weak)")
    if ack == 1:
        print("The chip ANSWERED. The wiring works: run the 'info' command.")
    elif problems:
        print("Wiring problems found:")
        for problem in problems:
            print(f"  - {problem}")
    else:
        print("The Arduino's end of the wires looks correct, but the chip did not answer. Likely causes:")
        print("  - CLK and SWD are swapped at the box: swap them and test again.")
        print("  - A wire or GND is not really touching its pad on the box.")
        print("  - The box's 3.3V pad is not connected, so the chip has no power.")
        print("  - The stock firmware turned SWD off: try the 'catch' command.")
    return 0 if ack == 1 else 1


def parity_of(value):
    return bin(value).count("1") & 1


def find_id_reply(bits):
    """Find a valid "OK + ID + parity" reply in raw bits. Returns (offset, id) or None.

    Every ARM debug port ID ends in 0x477, which makes a false match very unlikely.
    """
    for offset in range(len(bits) - 35):
        if bits[offset:offset + 3] != "100":
            continue
        data = bits[offset + 3:offset + 35]
        value = int(data[::-1], 2)
        if (value & 0xFFF) == 0x477 and parity_of(value) == int(bits[offset + 35]):
            return offset, value
    return None


def describe_raw_reply(bits):
    if "0" not in bits:
        return "Silence: the line stayed high, so the chip did not reply."
    if "1" not in bits:
        return "Stuck low: something holds the SWD line down the whole time."
    found = find_id_reply(bits)
    if found is None:
        return "Activity, but no valid ID reply: something is driving this line, and it is not a clean SWD answer."
    offset, value = found
    if offset == 0:
        return f"CORRECT: the chip replied with ID 0x{value:08X}, exactly where expected."
    return (f"The chip replied with ID 0x{value:08X}, but {offset} bits late: "
            "SWD works electrically, and this tool's timing is wrong.")


def do_rawtest(target):
    fields = dict(item.split("=") for item in target.link.command("Z").split())
    print(f"SWD line when idle: {'high (normal)' if fields['IDLE'] == '1' else 'LOW (something is pulling it down)'}")
    print(f"Fast clock: {fields['F']}\n  {describe_raw_reply(fields['F'])}")
    print(f"Slow clock: {fields['S']}\n  {describe_raw_reply(fields['S'])}")
    print("A correct reply starts with 100, then the ID lowest bit first.")


# (label, request byte, idle clocks after waking, send the wake sequence). All only read.
RAW_EXPERIMENTS = [
    ("read ID, as normal", 0xA5, 8, 1),
    ("read ID again, no wake", 0xA5, 8, 0),
    ("read ID, 2 idle clocks", 0xA5, 2, 1),
    ("read ID, 9 idle clocks", 0xA5, 9, 1),
    ("read ID, 16 idle clocks", 0xA5, 16, 1),
    ("read ID, 40 idle clocks", 0xA5, 40, 1),
    ("no request, only clocks", 0x00, 8, 1),
    ("read status register", 0x8D, 8, 1),
    ("read buffer register", 0xBD, 8, 1),
]


def do_rawsweep(target):
    print("Each line is one experiment. All of them only read.")
    for label, request, idle, wake in RAW_EXPERIMENTS:
        bits = target.link.command(f"Y {request:02X} {idle:02X} {wake:X}")
        print(f"{label:26s} {bits}  {describe_raw_reply(bits).split(':')[0]}")


def catch_failure_text(replies):
    if replies:
        return (f"No clean connection, but something other than silence came back in {replies} attempts. "
                "The chip may be hearing us, or SWD may be stuck low. Please report this number.")
    return ("Still no answer, at either clock speed, even at power-up. SWD stayed silent on every attempt.\n"
            "Likely: no shared ground, CLK and SWD swapped, a wire not touching its pad, or firmware "
            "that turns SWD off very early. A bug in this tool is not ruled out.")


def do_catch(target):
    print("The box's power should be OFF, and off for at least 10 seconds.\n"
          "Turn it ON now. This keeps trying for about 20 seconds, at two clock speeds.\n"
          "Trying to connect...", flush=True)
    try:
        fields = target.link.command("K", wait_s=60).split()
    except TargetError as error:
        if error.reason.startswith("NOACK"):
            replies = int(error.reason.split("=")[1]) if "=" in error.reason else 0
            raise ToolError(catch_failure_text(replies)) from error
        raise
    dpidr = int(fields[0], 16)
    print(f"Caught it, debug port ID 0x{dpidr:08X}. The chip is halted before its firmware ran.")
    if "SLOW=1" in fields:
        print("It answered at the SLOW clock speed. Please report this: the normal speed may be too fast.")
    print(f"Device ID:     0x{target.read32(0xE0042000):08X}")
    print(f"Flash size:    {target.read32(0x1FFFF7E0) & 0xFFFF} KB")
    protected = target.read_protected()
    print(f"Read protect:  {'ON' if protected else 'off'}")
    print("The firmware has not run, so a probe taken now shows no pin settings.")


def do_probe(target, output):
    target.connect()
    target.keep_debug_alive()
    lines = []
    for name, address in PROBE_REGISTERS:
        try:
            value = target.read32(address)
            lines.append(f"PROBE {name} 0x{address:08x}: {value:08x}")
        except TargetError as error:
            lines.append(f"# {name} unreadable: {error.reason}")
    text = "\n".join(lines) + "\n"
    with open(output, "w", encoding="ascii") as handle:
        handle.write(text)
    unreadable = sum(line.startswith("#") for line in lines)
    print(f"Saved {len(lines) - unreadable} registers to {output}, {unreadable} unreadable.")
    print(f"Next: py tools/decode_probe.py {output} --hse-mhz 16")


def do_backup(target, output):
    target.connect()
    target.keep_debug_alive()
    if target.read_protected():
        raise ToolError("Read protection is ON, so the stock firmware cannot be read out.\n"
                        "Removing the protection erases it. Nothing was saved.")
    data = bytearray()
    started = time.monotonic()
    for offset in range(0, FLASH_SIZE, READ_CHUNK_WORDS * 4):
        for word in target.read_block(FLASH_BASE + offset, READ_CHUNK_WORDS):
            data += word.to_bytes(4, "little")
        if offset % 0x4000 == 0:
            print(f"  {offset // 1024} / {FLASH_SIZE // 1024} KB")
    with open(output, "wb") as handle:
        handle.write(data)
    if data.count(0xFF) == len(data):
        print("Warning: the flash reads as completely empty.", file=sys.stderr)
    print(f"Saved {len(data)} bytes to {output} in {time.monotonic() - started:.0f} s. Keep this file safe.")


def do_unlock(target):
    target.connect()
    target.halt()
    if not target.read_protected():
        print("Read protection is already off. Nothing to do.")
        return
    print("Removing read protection. This erases the whole chip...")
    target.unlock_flash()
    target.write32(FLASH_OPTKEYR, FLASH_KEY1)
    target.write32(FLASH_OPTKEYR, FLASH_KEY2)
    target.write32(FLASH_CR, CR_OPTER | CR_OPTWRE)
    target.write32(FLASH_CR, CR_OPTER | CR_OPTWRE | CR_STRT)
    target.wait_flash_idle(timeout_s=10)
    target.write32(FLASH_CR, CR_OPTPG | CR_OPTWRE)
    target.write16(OPTION_RDP_ADDRESS, RDP_OFF_KEY)
    target.wait_flash_idle(timeout_s=2)
    target.write32(FLASH_CR, CR_LOCK)
    print("Done. Unplug the box's 3.3V wire, plug it back in, then flash.")


def program_image(target, image):
    print("Erasing...")
    target.unlock_flash()
    target.write32(FLASH_CR, CR_MER)
    target.write32(FLASH_CR, CR_MER | CR_STRT)
    target.wait_flash_idle(timeout_s=10)

    print(f"Programming {len(image)} bytes...")
    target.write32(FLASH_CR, CR_PG)
    for offset in range(0, len(image), PROGRAM_CHUNK_BYTES):
        chunk = image[offset:offset + PROGRAM_CHUNK_BYTES]
        target.link.command(f"P {FLASH_BASE + offset:08X} {chunk.hex().upper()}")
        if offset % 0x1000 == 0:
            print(f"  {offset} / {len(image)}")
    target.write32(FLASH_CR, CR_LOCK)


def verify_image(target, image):
    print("Verifying...")
    for offset in range(0, len(image), READ_CHUNK_WORDS * 4):
        chunk = image[offset:offset + READ_CHUNK_WORDS * 4]
        words = target.read_block(FLASH_BASE + offset, (len(chunk) + 3) // 4)
        actual = b"".join(word.to_bytes(4, "little") for word in words)
        if actual[:len(chunk)] != chunk:
            for index, expected in enumerate(chunk):
                if actual[index] != expected:
                    raise ToolError(f"verify failed at 0x{FLASH_BASE + offset + index:08X}: "
                                    f"wrote {expected:02X}, read {actual[index]:02X}")


def load_image(path):
    with open(path, "rb") as handle:
        image = handle.read()
    if not image:
        raise ToolError(f"{path} is empty")
    if len(image) > FLASH_SIZE:
        raise ToolError(f"{path} is larger than the {FLASH_SIZE // 1024} KB flash")
    if len(image) % 2:
        image += b"\xFF"
    # The first word is the stack pointer. Catches flashing an .elf or a wrong file.
    stack_pointer = int.from_bytes(image[:4], "little")
    if not 0x20000000 <= stack_pointer <= 0x20010000:
        raise ToolError(f"{path} does not look like firmware for this chip. "
                        f"Its initial stack pointer is 0x{stack_pointer:08X}. Use the .bin, not the .elf.")
    return image


def do_flash(target, path):
    image = load_image(path)
    target.connect()
    target.halt()
    if target.read_protected():
        raise ToolError("Read protection is on. Run the unlock command first.")
    program_image(target, image)
    verify_image(target, image)
    target.restart()
    print("Flashed and verified. Unplug the box's 3.3V wire and plug it back in to start clean.")


def open_serial(port):
    try:
        import serial
    except ImportError as error:
        raise ToolError("This tool needs pyserial: py -m pip install pyserial") from error
    try:
        stream = serial.Serial(port, 115200, timeout=15)
    except serial.SerialException as error:
        raise ToolError(f"Cannot open {port}: {error}\nIs the Arduino IDE's Serial Monitor still open?") from error
    # Opening the port restarts the Uno, which then announces itself.
    deadline = time.monotonic() + 5
    while time.monotonic() < deadline:
        if stream.readline().strip() == b"READY":
            return stream
    raise ToolError(f"No READY from {port}. Upload tools/arduino_swd/arduino_swd.ino first.")


class ProcessStream:
    """Talk to the simulator over pipes. Used only by tests."""

    def __init__(self, command):
        self.process = subprocess.Popen(command, shell=True, stdin=subprocess.PIPE, stdout=subprocess.PIPE)
        if self.process.stdout.readline().strip() != b"READY":
            raise ToolError("simulator did not start")

    def write(self, data):
        self.process.stdin.write(data)

    def flush(self):
        self.process.stdin.flush()

    def readline(self):
        return self.process.stdout.readline()


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--port", help="the Arduino's serial port, e.g. COM5")
    parser.add_argument("--simulator", help=argparse.SUPPRESS)
    commands = parser.add_subparsers(dest="command", required=True)

    linetest = commands.add_parser("linetest", help="check the wires from the Arduino's end")
    linetest.add_argument("--a0-wired", action="store_true",
                          help="A0 is wired to the 3.3V line: also show its voltage")
    commands.add_parser("rawtest", help="show the raw bits the chip sends back")
    commands.add_parser("rawsweep", help="compare the raw reply across several read-only experiments")
    commands.add_parser("catch", help="connect at power-up, for firmware that turns SWD off")
    commands.add_parser("info", help="identify the chip (read-only)")
    probe = commands.add_parser("probe", help="save the stock firmware's hardware setup (read-only)")
    probe.add_argument("output")
    backup = commands.add_parser("backup", help="save the flash to a file (read-only)")
    backup.add_argument("output")
    unlock = commands.add_parser("unlock", help="remove read protection: ERASES THE CHIP")
    unlock.add_argument("--yes-erase-everything", action="store_true")
    flash = commands.add_parser("flash", help="write firmware: ERASES THE CHIP")
    flash.add_argument("image")
    flash.add_argument("--yes-erase-everything", action="store_true")
    args = parser.parse_args()

    if args.command in ("unlock", "flash") and not args.yes_erase_everything:
        print(f"'{args.command}' permanently erases everything on the chip, including the stock firmware.\n"
              "Read 'Before you erase' in docs/04-programming.md, then add --yes-erase-everything.",
              file=sys.stderr)
        return 2
    if not args.port and not args.simulator:
        parser.error("--port is required")

    try:
        stream = ProcessStream(args.simulator) if args.simulator else open_serial(args.port)
        link = Link(stream)
        link.sync()
        target = Target(link)
        if args.command == "linetest":
            return do_linetest(target, args.a0_wired)
        if args.command == "rawtest":
            do_rawtest(target)
        elif args.command == "rawsweep":
            do_rawsweep(target)
        elif args.command == "catch":
            do_catch(target)
        elif args.command == "info":
            do_info(target)
        elif args.command == "probe":
            do_probe(target, args.output)
        elif args.command == "backup":
            do_backup(target, args.output)
        elif args.command == "unlock":
            do_unlock(target)
        elif args.command == "flash":
            do_flash(target, args.image)
    except ToolError as error:
        print(f"Error: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
