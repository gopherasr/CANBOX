# Reverse-engineering your box and car

**This was written before the first box was flashed, and is for studying another box.** This box's results are in
[01-hardware.md](01-hardware.md) and [02-astra-h-can.md](02-astra-h-can.md).

**What actually found the answers, in order of usefulness:**

1. **The head unit's Factory → Protocol Print screen.** With a working box connected, it shows the exact serial traffic. It would have saved most of
   the work here, so try it first.
2. **Change logging while doing one thing at a time:** [`tools/car_changes.py`](../tools/car_changes.py) with the normal firmware. It found the lights message
   on the first try.
3. **Blinking outputs at different speeds:** `pinblink.bin`, watching the head unit. It identified the camera and illumination pins in one run.

Everything that could not be determined without your hardware. Steps 1 to 4 are **read-only** and leave the stock box
working. Do them while it still can answer questions.

Keep everything in a `captures/` folder. Git ignores it.

The commands below use OpenOCD and a USB-serial adapter. With an Arduino Uno, use the equivalents in
[07-programming-with-arduino-uno.md](07-programming-with-arduino-uno.md). Photos of one board are already recorded in
[01-hardware.md](01-hardware.md).

## Step 1: Photograph and read the board

Open the box and take clear photos of both sides. Note:

- **The crystal's marking**, such as `8.000`. It sets `BOARD_HSE_HZ`.
- **The CAN transceiver's marking**, such as `TJA1050`, `TJA1042` or `SN65HVD230`, and how many there are.
  A single-wire part, such as a `TH8056`, means a single-wire bus.
- **The SWD pads**. Confirm them with a multimeter.
- **Other chips and connectors**, especially a second transceiver or a labelled UART.

## Step 2: Capture the stock box's serial traffic

This is the most valuable capture. It records exactly what your head unit expects.

**Check the voltage first.** With the box powered, measure both UART lines against ground. Connect the adapter only if they
are 3.3 V logic. If you see 5 V, use a level shifter or a divider.

Tap the line from box to head unit by connecting adapter **RX** to it and adapter **GND** to ground. Leave the head unit
connected, and do not connect adapter TX.

```sh
py tools/hiworld_decode.py --port COM5 --save captures/stock_uart.bin
```

With the system running, work through the list slowly, pausing between actions, and write down what you did and when.

- [ ] Power on and wait. Note the version string in `0xF0`
- [ ] Each steering wheel button: press, hold 2 s, release
- [ ] Both knobs, each direction
- [ ] Open and close each door, the boot and the bonnet
- [ ] Open and close the roof, if safely possible
- [ ] Ignition on, engine on, reverse, lights on
- [ ] Change climate settings

Then repeat on the other wire, from head unit to box, to get its `0x24` model code.

### What to do with the results

| You see | Update |
|---|---|
| Key code for each button | `HIWORLD_KEY_CODES` in `hiworld.c` |
| Byte 0 of `0x11` | `BASE_INFO_FLAGS` in `hiworld.c` |
| A `0x12` frame changing with doors | Door frame layout in `service_doors()`, and proof that door data exists |
| Commands you do not recognise | Candidates for new features: compare against [the protocol notes](03-head-unit-protocols.md) |
| `0x24` model byte | Add it to the protocol notes: this is new public information |

## Step 3: Probe the stock firmware

This reads the configuration that the stock firmware has written into the chip. It should work even if flash read protection
is on, because on STM32F1 parts the protection covers flash, not peripheral registers. Whether the MH2103 behaves the same is
untested.

Power the box from 12 V so the stock firmware is running. Connect GND, CLK and SWD. See the
[wiring notes](04-programming.md#wiring) about the 3.3V wire.

```sh
openocd -f tools/openocd/probe.cfg -l captures/probe.log
py tools/decode_probe.py captures/probe.log --hse-mhz 8
```

Use your real crystal value in `--hse-mhz`, because it affects the computed bitrates. The report contains:

- **Chip identity:** device ID and flash size
- **Read protection, watchdog and Stop options**
- **Bootloader:** from the vector table address
- **CAN:** pins, bit timing and bitrate, which identifies the bus
- **Serial ports:** pins and baud rate
- **Every other configured pin**
- **Suggested `board.h` lines**

**Caveats.**
- On some chips with read protection on, attaching a debugger can stop the CPU fetching from flash until power-cycle. The
  registers are already set by then, so the snapshot is still good. Power-cycle afterwards.
- Probing halts the CPU for an instant, so power-cycle the box before relying on it.

### Finding the discrete outputs

The report lists plain output pins, but not their purpose. There are two ways to find out:

**Comparing.** Probe twice in different car states and compare the output-data values:

```sh
openocd -f tools/openocd/probe.cfg -l captures/probe_ign_off.log
# Change the state: ignition on, or engage reverse
openocd -f tools/openocd/probe.cfg -l captures/probe_reverse.log
py tools/decode_probe.py captures/probe_ign_off.log > a.txt
py tools/decode_probe.py captures/probe_reverse.log > b.txt
git diff --no-index a.txt b.txt
```

The pin whose `ODR` changes with reverse is the reverse output.

**Tracing.** Follow the harness wire back through its transistor to the MCU with a continuity tester, with the power off.

Update `board.h`, including the active level, and set `BOARD_PINOUT_VERIFIED` to 1.

## Step 4: Back up the stock firmware

```sh
openocd -f tools/openocd/backup.cfg
```

If read protection is off, you now have `stock_flash.bin`. **Keep it safe.** It lets you restore the box.

It is also the definitive source of truth. Load it in [Ghidra](https://ghidra-sre.org/) as ARM Cortex little-endian, at base
`0x08000000`, then look for:

- Immediate comparisons against the CAN IDs in [the CAN notes](02-astra-h-can.md), which lead straight to the decoder
- The sequence `0x5A, 0xA5`, which leads to the frame builder
- Its key table

For your own interoperability work only. Do not publish the dump.

If read protection is on, these reads fail or give junk, and this step is simply over.

## Step 5: Capture the car's CAN bus

Flash the sniffer ([instructions](04-programming.md#build-and-flash)), or use any CAN adapter set to 95.238 kbit/s and
**listen-only** mode. Connecting a normal-mode adapter at the wrong speed can disturb a running car.

A CAN adapter at the OBD port, on pins 3 and 11, avoids erasing the stock box to do this. That is worth considering.

## Finding door and roof signals

Each signal needs a baseline log and an action log.

```sh
# Doors closed, ignition on, nothing changing, for 30 s
py -m serial.tools.miniterm COM5 230400 > captures/base.log

# Same, but with the driver's door held open
py -m serial.tools.miniterm COM5 230400 > captures/door_fl.log

py tools/can_diff.py captures/base.log captures/door_fl.log
```

Sample output:

```
Bits constant in the baseline that changed during the action:
  ID   byte  mask  baseline  action
  123     2  0x10         0  1
```

**Confirm it.** Close the door and check the bit goes back. A real signal follows the action every time, and random bits do not.

Then add it to `firmware/vehicle/astra_h/astra_h_signals.c`:

```c
.door_front_left = { .can_id = 0x123, .byte_index = 2, .mask = 0x10 },
```

Set `.active_low = true` if the signal reads 1 when closed.

Then repeat for:

- [ ] Each door
- [ ] Boot
- [ ] Bonnet
- [ ] Roof, fully open against fully closed. Do this parked and in a safe place
- [ ] Reverse, to confirm `ASTRA_H_REVERSE_MASK`

**If nothing changes,** the signal is not on this bus. The notes suggest body data may be on the single-wire bus, which
this box may be unable to read. A check at the same time on the stock box's `0x12` frame helps: if the stock box reports
doors, the data does reach it somehow.

Please share what you find. No public record of Astra H door or TwinTop roof frames exists.

## What to send back

With these, the remaining unknowns can be resolved and the firmware tuned to your exact box:

1. Board photos, both sides
2. `captures/probe.log`
3. The decoded stock serial capture
4. A short CAN log, plus the `can_diff` results
