#!/usr/bin/env python3
"""Find which CAN frames and bits react to something you do in the car.

Record a log with the action absent and one with it present, then:

    py tools/can_diff.py doors_closed.log doors_open.log

For each bit, a *signal candidate* is one that held a single constant value
throughout the baseline and a different value during the action. Counters and
sensor values fail that test on their own and are filtered out.

Reads candump logs, as printed by the sniffer build. Standard library only.
"""
import argparse
import re
import sys
from collections import defaultdict

LINE = re.compile(r"^\((\d+\.\d+)\)\s+\S+\s+([0-9A-Fa-f]+)#([0-9A-Fa-f]*)\s*$")


def read_log(path):
    """Return ({id: [payload bytes, ...]}, malformed_line_count)."""
    frames = defaultdict(list)
    malformed = 0
    with open(path, encoding="ascii", errors="replace") as handle:
        for raw in handle:
            line = raw.strip()
            if not line or line.startswith("#"):
                continue
            match = LINE.match(line)
            if not match or len(match.group(3)) % 2:
                malformed += 1
                continue
            frames[int(match.group(2), 16)].append(bytes.fromhex(match.group(3)))
    return frames, malformed


def bit_values(payloads):
    """Return {(byte, bit): set of observed values} for a list of payloads."""
    values = defaultdict(set)
    for payload in payloads:
        for index, byte in enumerate(payload):
            for bit in range(8):
                values[(index, bit)].add((byte >> bit) & 1)
    return values


def compare(baseline, action):
    """Return (signal_candidates, new_ids, vanished_ids).

    signal_candidates holds (can_id, byte, bit, baseline_value, action_values).
    """
    candidates = []
    for can_id in sorted(set(baseline) & set(action)):
        before = bit_values(baseline[can_id])
        after = bit_values(action[can_id])
        for key in sorted(set(before) & set(after)):
            if len(before[key]) == 1 and after[key] != before[key]:
                constant = next(iter(before[key]))
                candidates.append((can_id, key[0], key[1], constant, sorted(after[key])))
    return (
        candidates,
        sorted(set(action) - set(baseline)),
        sorted(set(baseline) - set(action)),
    )


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("baseline", help="log recorded without the action")
    parser.add_argument("action", help="log recorded during the action")
    args = parser.parse_args()

    baseline, bad_baseline = read_log(args.baseline)
    action, bad_action = read_log(args.action)
    if bad_baseline or bad_action:
        print(f"Warning: skipped {bad_baseline + bad_action} malformed lines "
              "(a wrong baud rate looks like this)", file=sys.stderr)
    if not baseline or not action:
        print("One of the logs contains no frames.", file=sys.stderr)
        return 1

    candidates, new_ids, vanished_ids = compare(baseline, action)

    print(f"Baseline: {sum(map(len, baseline.values()))} frames, {len(baseline)} IDs")
    print(f"Action:   {sum(map(len, action.values()))} frames, {len(action)} IDs\n")

    if new_ids:
        print("IDs seen only during the action (event frames, often what you want):")
        for can_id in new_ids:
            samples = sorted({payload.hex(" ").upper() for payload in action[can_id]})
            print(f"  {can_id:03X}: {len(action[can_id])} frames, e.g. {samples[0]}")
        print()
    if vanished_ids:
        print("IDs seen only in the baseline:")
        print("  " + " ".join(f"{can_id:03X}" for can_id in vanished_ids) + "\n")

    if candidates:
        print("Bits constant in the baseline that changed during the action:")
        print("  ID   byte  mask  baseline  action")
        for can_id, byte, bit, constant, seen in candidates:
            print(f"  {can_id:03X}  {byte:4d}  0x{1 << bit:02X}  {constant:8d}  {','.join(map(str, seen))}")
        print("\nA signal in astra_h_signals.c is .can_id, .byte_index and .mask from such a row;")
        print("set .active_low = true when the baseline value is 1.")
    else:
        print("No bit changed that had been constant in the baseline.")
        print("Check the action really happened during the second log, and that the signal")
        print("is on this bus at all: it may only exist on the single-wire or high-speed bus.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
