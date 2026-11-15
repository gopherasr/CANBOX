#!/usr/bin/env python3
"""Turn tools/openocd/probe.cfg output into a hardware report and board.h values.

    py tools/decode_probe.py probe.log [--hse-mhz 8]

Reads the register snapshot of the running stock firmware and works out which
pins, CAN bitrate and serial port it uses. Standard library only.
"""
import argparse
import re
import sys

PROBE_LINE = re.compile(r"PROBE\s+(\w+)\s+0x[0-9a-fA-F]+:\s+([0-9a-fA-F]{8})")
PLAIN_LINE = re.compile(r"PROBE\s+(\w+)\s+(?:0x)?([0-9a-fA-F]{8})\s*$")

KNOWN_BITRATES = {
    95238: "Astra H MS-CAN (dual wire, at the radio connector)",
    33333: "Astra H LS-CAN (single wire)",
    500000: "Astra H HS-CAN (powertrain; unexpected for a radio box)",
    125000: "not an Astra H bus: wrong box firmware?",
}

CNF_INPUT = {0: "analog", 1: "input floating", 2: "input pull-up/down", 3: "reserved"}
CNF_OUTPUT = {0: "output push-pull", 1: "output open-drain", 2: "AF push-pull", 3: "AF open-drain"}
MODE_SPEED = {1: "10 MHz", 2: "2 MHz", 3: "50 MHz"}

CAN_REMAP = {0: ("PA11", "PA12"), 2: ("PB8", "PB9"), 3: ("PD0", "PD1")}
USART_PINS = {
    "USART1": ("PA9", "PA10"),
    "USART2": ("PA2", "PA3"),
    "USART3": ("PB10", "PB11"),
}
USART_REMAP_PINS = {"USART1": ("PB6", "PB7")}


def parse(text):
    registers = {}
    for line in text.splitlines():
        match = PROBE_LINE.search(line) or PLAIN_LINE.search(line)
        if match:
            registers[match.group(1)] = int(match.group(2), 16)
    return registers


def clock_tree(reg, hse_hz):
    """Return (sysclk, pclk1, pclk2) from RCC_CFGR, or None if it is not readable."""
    cfgr = reg.get("RCC_CFGR")
    if cfgr is None:
        return None

    source = (cfgr >> 2) & 3
    if source == 0:
        sysclk = 8_000_000
    elif source == 1:
        sysclk = hse_hz
    elif source == 2:
        multiplier = min(((cfgr >> 18) & 0xF) + 2, 16)
        if cfgr & (1 << 16):
            pll_in = hse_hz // 2 if cfgr & (1 << 17) else hse_hz
        else:
            pll_in = 4_000_000
        sysclk = pll_in * multiplier
    else:
        return None

    def divide(field, table):
        return sysclk_ahb // table.get(field, 1)

    ahb_table = {8: 2, 9: 4, 10: 8, 11: 16, 12: 64, 13: 128, 14: 256, 15: 512}
    apb_table = {4: 2, 5: 4, 6: 8, 7: 16}
    sysclk_ahb = sysclk // ahb_table.get((cfgr >> 4) & 0xF, 1)
    return sysclk, divide((cfgr >> 8) & 7, apb_table), divide((cfgr >> 11) & 7, apb_table)


def decode_pins(reg):
    """Return {pin_name: description} for every pin not left at its reset state."""
    pins = {}
    for port in "ABCD":
        crl = reg.get(f"GPIO{port}_CRL")
        crh = reg.get(f"GPIO{port}_CRH")
        odr = reg.get(f"GPIO{port}_ODR", 0)
        if crl is None or crh is None:
            continue
        for number in range(16):
            config = ((crl if number < 8 else crh) >> ((number & 7) * 4)) & 0xF
            mode, cnf = config & 3, config >> 2
            if config in (0x0, 0x4):
                continue  # analog (unused, set to save power) or reset state
            level = (odr >> number) & 1
            if mode == 0:
                text = CNF_INPUT[cnf]
                if cnf == 2:
                    text = "input pull-up" if level else "input pull-down"
            else:
                text = f"{CNF_OUTPUT[cnf]}, {MODE_SPEED[mode]}, ODR={level}"
            pins[f"P{port}{number}"] = text
    return pins


def report(reg, hse_hz, out):
    print("=== Chip ===", file=out)
    idcode = reg.get("IDCODE")
    if idcode is not None:
        device, revision = idcode & 0xFFF, idcode >> 16
        print(f"DBGMCU_IDCODE  0x{idcode:08X}  device 0x{device:03X}, revision 0x{revision:04X}", file=out)
        known = {0x410: "medium density", 0x412: "low density", 0x414: "high density", 0x430: "XL density"}
        print(f"               {known.get(device, 'not a known STM32F1 device ID: use tools/make_raw_flash.py if flash.cfg refuses it')}", file=out)
    if "FLASH_SIZE" in reg:
        print(f"Flash size     {reg['FLASH_SIZE'] & 0xFFFF} KB (as reported by the chip)", file=out)

    print("\n=== Protection ===", file=out)
    obr = reg.get("FLASH_OBR")
    protected = None
    if obr is not None:
        protected = bool(obr & 2)
        print(f"Read protection: {'ON: the stock firmware CANNOT be backed up' if protected else 'off: back up the stock firmware now'}", file=out)
        print(f"Watchdog:        {'software (normal)' if obr & (1 << 2) else 'HARDWARE, always on: Stop-mode sleep will reset periodically'}", file=out)
        print(f"Reset on Stop:   {'no (normal)' if obr & (1 << 3) else 'YES: Stop-mode sleep will not work until option bytes are reset'}", file=out)
    wrpr = reg.get("FLASH_WRPR")
    if wrpr is not None and wrpr != 0xFFFFFFFF:
        print(f"Write protection active: WRPR=0x{wrpr:08X}", file=out)

    print("\n=== Firmware layout ===", file=out)
    vtor = reg.get("SCB_VTOR")
    if vtor is not None:
        print(f"Vector table at 0x{vtor:08X}", file=out)
        if vtor > 0x08000000:
            print(f"-> application at offset 0x{vtor - 0x08000000:X}: a bootloader occupies the start of flash", file=out)

    print("\n=== Clocks ===", file=out)
    clocks = clock_tree(reg, hse_hz)
    rcc_cr = reg.get("RCC_CR", 0)
    print(f"External crystal {'running' if rcc_cr & (1 << 17) else 'NOT running'}", file=out)
    if clocks:
        print(f"SYSCLK {clocks[0] / 1e6:.2f} MHz, APB1 {clocks[1] / 1e6:.2f} MHz, APB2 {clocks[2] / 1e6:.2f} MHz (assuming a {hse_hz / 1e6:g} MHz crystal; read its marking)", file=out)

    print("\n=== CAN ===", file=out)
    apb1 = reg.get("RCC_APB1ENR", 0)
    mapr = reg.get("AFIO_MAPR", 0)
    can_enabled = bool(apb1 & (1 << 25))
    print(f"Controller clock {'enabled' if can_enabled else 'DISABLED'}", file=out)
    can_remap = (mapr >> 13) & 3
    can_pins = CAN_REMAP.get(can_remap)
    if can_enabled:
        print(f"Pins: RX={can_pins[0]} TX={can_pins[1]} (remap {can_remap})" if can_pins else "Pins: invalid remap value", file=out)
    btr = reg.get("CAN_BTR")
    if btr is not None and can_enabled and clocks:
        prescaler = (btr & 0x3FF) + 1
        tseg1 = ((btr >> 16) & 0xF) + 1
        tseg2 = ((btr >> 20) & 0x7) + 1
        bitrate = clocks[1] / (prescaler * (1 + tseg1 + tseg2))
        print(f"BTR 0x{btr:08X}: prescaler {prescaler}, TSEG1 {tseg1}, TSEG2 {tseg2}, sample point {100 * (1 + tseg1) / (1 + tseg1 + tseg2):.0f} %", file=out)
        print(f"Bitrate {bitrate / 1000:.2f} kbit/s", file=out)
        nearest = min(KNOWN_BITRATES, key=lambda rate: abs(rate - bitrate))
        if abs(nearest - bitrate) / nearest < 0.02:
            print(f"-> {KNOWN_BITRATES[nearest]}", file=out)
        else:
            print("-> unrecognised: check the crystal value with --hse-mhz", file=out)
        print(f"Mode: {'listen-only' if btr & (1 << 31) else 'normal (stock firmware can transmit)'}", file=out)

    print("\n=== Serial ports ===", file=out)
    active_uarts = []
    for name, enable_register, bit, pclk_index in (
        ("USART1", "RCC_APB2ENR", 14, 2), ("USART2", "RCC_APB1ENR", 17, 1), ("USART3", "RCC_APB1ENR", 18, 1),
    ):
        cr1 = reg.get(f"{name}_CR1", 0)
        brr = reg.get(f"{name}_BRR", 0)
        clocked = bool(reg.get(enable_register, 0) & (1 << bit))
        if not (clocked and cr1 & (1 << 13)):
            print(f"{name}: not in use", file=out)
            continue
        baud = clocks[pclk_index] / brr if clocks and brr else 0
        pins = USART_PINS[name]
        if name == "USART1" and mapr & (1 << 2):
            pins = USART_REMAP_PINS[name]
        print(f"{name}: TX={pins[0]} RX={pins[1]}, about {baud:.0f} baud", file=out)
        active_uarts.append((name, baud))

    print("\n=== Pins the stock firmware configured ===", file=out)
    pins = decode_pins(reg)
    claimed = set()
    if can_enabled and can_pins:
        claimed.update(can_pins)
    for name, _ in active_uarts:
        remapped = name == "USART1" and mapr & (1 << 2)
        claimed.update(USART_REMAP_PINS[name] if remapped else USART_PINS[name])
    for name in sorted(pins, key=lambda pin: (pin[1], int(pin[2:]))):
        role = " <- CAN or UART" if name in claimed else ""
        print(f"{name:5s} {pins[name]}{role}", file=out)
    print("\nPlain outputs above are candidates for ACC, ILLUM, REVERSE, PARK and the", file=out)
    print("transceiver standby pin (CSC1040 pin 8, which must be driven low for CAN to", file=out)
    print("work). Trace them, or toggle the car state and re-probe to see which ODR", file=out)
    print("bit follows it. See docs/06.", file=out)

    print("\n=== Suggested board.h values (review before use) ===", file=out)
    if can_pins:
        print(f"#define BOARD_CAN_RX_PIN  BOARD_PIN('{can_pins[0][1]}', {can_pins[0][2:]})", file=out)
        print(f"#define BOARD_CAN_TX_PIN  BOARD_PIN('{can_pins[1][1]}', {can_pins[1][2:]})", file=out)
        print(f"#define BOARD_CAN_REMAP   {can_remap}", file=out)
    near_38400 = [name for name, baud in active_uarts if 36000 < baud < 41000]
    candidates = near_38400 or [name for name, _ in active_uarts]
    if len(candidates) == 1:
        print(f"#define BOARD_UART_INSTANCE {candidates[0][-1]}", file=out)
        if candidates[0] == "USART1" and mapr & (1 << 2):
            print("#define BOARD_UART_REMAP    1", file=out)
    elif candidates:
        print(f"/* Several UARTs active ({', '.join(candidates)}): confirm which reaches the harness. */", file=out)
    if rcc_cr & (1 << 17):
        print(f"#define BOARD_HSE_HZ {hse_hz}u  /* confirm against the crystal's marking */", file=out)
    return protected


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("log", help="file written by tools/swd_tool.py probe, or an OpenOCD probe.cfg log")
    parser.add_argument("--hse-mhz", type=float, default=16.0, help="crystal frequency (default 16, as on the OP01)")
    args = parser.parse_args()

    with open(args.log, encoding="utf-8", errors="replace") as handle:
        registers = parse(handle.read())
    if not registers:
        print("No PROBE lines found in that file. Did OpenOCD connect?", file=sys.stderr)
        return 1
    report(registers, int(args.hse_mhz * 1e6), sys.stdout)
    return 0


if __name__ == "__main__":
    sys.exit(main())
