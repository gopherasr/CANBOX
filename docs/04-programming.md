# Programming the box

**On this box, the stock firmware is already gone and read protection is off.** To update it, you only need
[Flashing this box](#flashing-this-box). The rest of this document is for starting from a stock box.

**On a stock box, do [06-reverse-engineering-procedure.md](06-reverse-engineering-procedure.md) first.** The stock firmware
is your source of truth for the pinout, and it can only be studied before you erase it.

## Flashing this box

OpenOCD's `program` command fails on this chip (`Error setting register xpsr`), so use the raw method, which writes the flash registers directly.
`tools/flash.py` does it all.

**Build, in WSL,** or let `flash.py` do it:

```sh
make BUILD=build firmware
```

**Connect, in one of two ways. Never both power sources:**

| Where | ST-Link wires | Power |
|---|---|---|
| **On the desk** | GND, SWCLK, SWDIO, **3.3V** | From the ST-Link. **No 12 V** |
| **In the car** | GND, SWCLK, SWDIO. **No 3.3V wire** | From the car, key on |

**The chip must be awake.** With no CAN traffic the firmware sleeps after 60 seconds and stops answering. On the desk, replug the ST-Link's
USB to wake it. `flash.py` keeps trying for two minutes (`--wait` changes this) and starts as soon as the chip answers. A try that cannot
reach the chip writes nothing.

**Flash:**

```sh
py tools/flash.py                                   # canbox.bin
py tools/flash.py build/hiworld_op01/sniffer.bin    # any other image
```

It halts the chip, erases and programs it, writing the first 8 bytes last, then reads the flash back and compares every word with the
file while the chip is still halted. Only if all of it matches does it restart the box. If not, it erases the first page, so the box
cannot start a damaged image and stays off until a flash succeeds. `--verbose` shows OpenOCD's output.

**By hand**, without `flash.py`. Use forward slashes in OpenOCD paths:

```sh
py tools/make_raw_flash.py build/hiworld_op01/canbox.bin raw_flash_run.cfg
openocd -f tools/openocd/interface.cfg -f raw_flash_run.cfg
```

Check the log for `Programming ... bytes`. The script's `verify_image` step prints errors on this chip even when the flash is good, so **read it
back and compare instead**. Replace `SIZE` with the size of the `.bin` file:

```sh
openocd -f tools/openocd/interface.cfg -c init -c "catch {halt}" -c "dump_image readback.bin 0x08000000 SIZE" -c "mww 0xE000EDF0 0xA05F0000" -c "mww 0xE000ED0C 0x05FA0004" -c shutdown
```

The two `mww` writes restart the box. Compare the hashes of `readback.bin` and the `.bin` file: they must match. Done by hand, the box
restarts before you have compared them.

**Flashing in the car over the network.** A laptop in the car, reached over SSH, can do all of this, and it's how most of the car
tests were done. Copy the `tools` folder and the `.bin` over with `scp`, and run `py tools/flash.py canbox.bin` there. Without the
Makefile beside it, it flashes the file as it is. The live tools (`car_monitor.py`, `car_changes.py`, `car_wheel.py`) work the same way,
because reading memory doesn't disturb the firmware.

**Before the box goes back in the car,** remove the 3.3V wire.

### Test firmware

Built with `make`, flashed the same way. **Put `canbox.bin` back afterwards.**

| Firmware | What it does | Use |
|---|---|---|
| `canbox.bin` | The normal firmware | Everyday |
| `capture.bin` | Records all CAN frames in RAM, for `tools/can_capture.py` | Studying the bus |
| `sniffer.bin` | Prints CAN frames on the serial port | Studying the bus |
| `carsim.bin` | **Plays the car**, for another CAN box on the bench, for `tools/car_sim.py` | Bench only: **never in a car** |

## What you need

| Item | Notes |
|---|---|
| SWD probe | ST-Link V2 or a clone, about €5. J-Link and CMSIS-DAP also work |
| 3.3 V USB-UART adapter | Must be 3.3 V, not 5 V. For serial captures and the sniffer |
| Multimeter | To identify pads and line levels |
| Bench 12 V supply | Optional but useful, ideally with a current readout |
| Fine wires or a test clip | The pads may be small |
| **Spare box** | Strongly recommended. Erasing is permanent |

## Tools

The firmware needs a compiler and make. You already have Ubuntu under WSL, which is the shortest route:

```sh
sudo apt install gcc-arm-none-eabi make gcc
```

OpenOCD has to reach the USB probe, which is simplest from Windows. Download the
[xPack OpenOCD](https://github.com/xpack-dev-tools/openocd-xpack/releases) zip, version 0.12 or later, and
add its `bin` folder to your `PATH`. The ST-Link may need its USB driver, which [Zadig](https://zadig.akeo.ie/) or
ST's installer provides. Python is already installed; use `py`. The serial commands in these documents also need
pyserial: `py -m pip install pyserial`.

Check that it all works:

```sh
make test
make check-port
```

## Wiring

| Box pad | ST-Link pin | Connect? |
|---|---|---|
| GND | GND | Always, first |
| CLK | SWCLK | Always |
| SWD | SWDIO | Always |
| 3.3V | 3.3V | **See below** |

**Power it one way only.**

- **Box powered from 12 V, which is needed to probe the stock firmware:** leave the 3.3V wire
  **disconnected** on a clone ST-Link, whose 3.3V pin is an output. Two supplies fighting can damage
  either one. A genuine ST-Link instead reads target voltage on that pin, so it needs the wire.
- **Box powered from the probe:** connect 3.3V and leave 12 V off. This is the simplest setup for
  flashing. Only the MCU side may be powered, and the transceiver may not be, which is fine for flashing.

Verify the pads with a multimeter first. GND has continuity to the harness ground, and 3.3V reads 3.3 V
with the box on.

## Check the connection

```sh
openocd -f tools/openocd/probe.cfg -l probe.log
py tools/decode_probe.py probe.log
```

This writes nothing to the chip.

| Message | Meaning |
|---|---|
| `init mode failed` or no target | Check wiring and pad identification. Try swapping CLK and SWD |
| `UNEXPECTED idcode` | Should not occur because `CPUTAPID` is 0. Check your `interface.cfg` |
| `target not halted` | Add `reset_config srst_only` if you have wired NRST |

## Before you erase

`unlock.cfg` and `raw_unlock.cfg` **permanently destroy the stock firmware** when read protection is on.
Go through this list first.

- [ ] Serial traffic captured from the working stock box
- [ ] `probe.log` saved, and `decode_probe.py` output read
- [ ] Backup attempted, and `stock_flash.bin` saved if it worked
- [ ] Crystal marking read
- [ ] `board.h` updated, and `BOARD_PINOUT_VERIFIED` set to 1
- [ ] `make` succeeds for both firmware and sniffer
- [ ] You accept that head-unit firmware updates will stop working
- [ ] You have a spare box, or accept losing this one's stock function for good

The probe tells you which situation you are in.

**Read protection off.** Back up, and keep that file. You can restore the box any time:

```sh
openocd -f tools/openocd/backup.cfg
py tools/make_raw_flash.py stock_flash.bin raw_flash_run.cfg
openocd -f tools/openocd/interface.cfg -f raw_flash_run.cfg
```

**Read protection on.** The stock firmware cannot be saved. There is no way back other than a new box.
`backup.cfg` still reports success in this case, but the file it writes is all zeros, so do not keep it as a backup.

## Remove read protection

Skip this if protection is already off.

```sh
openocd -f tools/openocd/unlock.cfg
```

If the driver refuses the clone's device ID, the fallback is `tools/openocd/raw_unlock.cfg`.

On the real box this printed `flash write failed just before address 0x1ffff802` and still exited with success, yet it had
worked: the protection key had been written before the failure, and after a power cycle protection was off and the flash blank.
Check the result with the probe rather than trusting the exit code.

**Then remove all power and reconnect.** The new option bytes only apply after a full power-up. Run the probe
again and check that it reports protection off and normal watchdog and Stop settings.

## Build and flash

Flash the **sniffer first**, using [the raw method](#flashing-this-box) with `build/hiworld_op01/sniffer.bin`. It needs no key mapping, cannot sleep,
and proves that the clock, CAN and UART all work, which makes it the ideal bring-up test.

Other programmers people use on this chip family: J-Link set to device `STM32F103CB`, and
[pyOCD](https://pyocd.io/) with the AIR32 pack.

## Bring-up checklist

Stop at the first failure. Each step depends on the ones before it.

### 1. Sniffer on the bench

Connect the USB-UART adapter to the box's UART lines at 230400 baud, then power up. Every 5 seconds you should see:

```
# rx=0 dropped=0 overruns=0 lines_dropped=0 clock=HSE
```

| Symptom | Likely cause |
|---|---|
| Nothing at all | Wrong `BOARD_UART_INSTANCE`, or RX and TX swapped |
| Garbage | Wrong `BOARD_HSE_HZ`, or the wrong baud on the adapter |
| `clock=HSI` | The crystal did not start, or is not on this board |

### 2. Sniffer in the car

Connect the CAN lines and turn the ignition on. The log should fill with frames.

```sh
py -m serial.tools.miniterm COM5 230400 > captures/test.log
```

| Symptom | Likely cause |
|---|---|
| `rx=0` with the car awake | Wrong CAN pins or remap, transceiver in standby, or wrong bus |
| Rising `overruns` | Rarely expected at this bus speed |
| Rising `lines_dropped` | The bus outruns the UART: raise `SNIFFER_BAUD` |

Press a steering wheel button. You should see frame `206`. This also settles whether your car sends
those keys over CAN.

### 3. Firmware on the bench

Flash `canbox.bin`. It is silent on the serial port until a head unit or car talks to it.

**After 60 seconds with no CAN, the box goes to sleep,** which is correct.

> While it sleeps, SWD does not respond. **Power-cycle the box to get another 60 second window**, then connect.
> For a long bench session, build with `BOARD_SLEEP_ENABLED` set to 0, but never leave that build in the car.

### 4. Firmware in the car

Connect the head unit **with every connector attached, including the small CAN one**. Forgetting it made every key test look like a firmware
failure. Set the head unit to **RZC → Opel → Astra H → 2008-2010**, and turn on **Factory → Protocol Print** to see the traffic.

- [ ] The log shows `2E 81 01 01 7C`, then `FF` and our `2E 7F 13 ...`
- [ ] Each steering wheel key does the right thing, and one volume click moves it by exactly 1. If not, see `KEY_CODES` in `raise.c`
- [ ] Reverse brings up the camera
- [ ] The head unit starts and stops with the key
- [ ] Text appears on the car's display

### 5. Sleep and battery: do not skip this

The box is on permanent power, so **a failure here will flat the car's battery.**

1. Measure the box's 12 V current with the car awake.
2. Lock the car and wait for the bus to sleep, then 60 seconds more.
3. The current must drop substantially. Compare it to the stock box if you measured that.
4. Unlock the car. The box must wake, and keys must work again.

If it does not sleep, or does not wake, take the box out of the car until that is solved. Check the probe's
option-byte report, since a `nRST_STOP` or hardware watchdog setting left by the stock firmware will interfere.

## Recovering

SWD stays enabled in this firmware, so a bad build cannot lock you out, apart from the sleep window above.

| Situation | Action |
|---|---|
| Crash loop | Reflash over SWD. A fault restarts the chip rather than hanging |
| Sleeping, no SWD | Power-cycle and connect within 60 seconds |
| Sleeps instantly, no window | Connect NRST and use `reset_config srst_only connect_assert_srst` |
| Going back to stock | Flash `stock_flash.bin`, if you got one, or buy a new box |
