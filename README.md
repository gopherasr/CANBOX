# Open firmware for a Hiworld OP01 CAN box (Opel Astra H TwinTop)

Replacement firmware for the Hiworld **OP01.20** (label `H1H2OP013A 24106`), the adapter between an Astra H and an Android head unit.
It reads the car's CAN bus, passes steering wheel keys and car data to the head unit over serial, and writes to the car's factory display.

The chip is marked `MH2103C CCT6`, a Megahunt clone of the STM32F103. The code is layered so that another MCU, car or head-unit protocol can be
added without touching the rest.

**It runs in one real car.** Everything marked working below was checked there. It has not been tested on any other car or head unit.

> **Built with AI.** The code, tests, tools and documentation were written with
> [Claude Code](https://claude.com/claude-code), using the Claude models Opus 5.5 and Fable 5.2, directed by the project's owner, who did all the
> work on the real car and box and decided what to build. Every feature marked working was checked in the car, but read the code before you
> trust it with yours.

## Status

Head unit setting: **RZC → Opel → Astra H → 2008-2010**. Serial format: [Raise, `2E` frames](docs/03-head-unit-protocols.md).

| Feature | Status |
|---|---|
| Head unit on and off with the key (ACC) | **Works** |
| Volume, with speed-up when held | **Works** |
| Next, previous, mute, left scroll | **Works** |
| Phone button | Worked; restored in the last flash, not pressed since |
| Reverse camera | **Works** |
| Outside temperature on the head unit | **Works.** Set to show the engine temperature instead (`BOARD_HU_TEMP_IS_COOLANT`), not yet tried in the car |
| Text on the car's display | **Works.** `GopheRAS` is sent once at each key-on, then the box transmits nothing. Once-only mode not yet tried in the car |
| Lights signal to the head unit | Works, but **daytime running lights also trigger it**, so CarPlay can go dark by day |
| Speed | Not sent. Tried until 2026-11-15: the head unit showed nothing for it |
| Reverse guide lines | The head unit's lines respond, but the car's steering angle isn't on this bus. **Fixed lines only** |
| Sleep and wake on CAN | Built in. **Not proven in the car, so check it for the battery's sake** |
| Doors, roof | No signal found |
| Voice assistant button | Tried and given up: "Hey Siri" works |

What's next: **[docs/08-future-improvements.md](docs/08-future-improvements.md)**.

## Tests

| What | Result |
|---|---|
| Portable logic, under ASan and UBSan | 125 host tests pass |
| Python tools | 70 tests pass |
| Arduino programmer, against a simulated chip | 26 end-to-end tests pass |
| STM32 port | Runs on the real chip. Its receive and timing code can only be tested there |

## Documentation

| Document | Contents |
|---|---|
| [01-hardware.md](docs/01-hardware.md) | The box, the MH2103 chip, measured pins |
| [02-astra-h-can.md](docs/02-astra-h-can.md) | Astra H buses and messages, measured and published |
| [03-head-unit-protocols.md](docs/03-head-unit-protocols.md) | The serial protocols to the head unit |
| [04-programming.md](docs/04-programming.md) | Wiring, flashing on the bench and in the car, recovery |
| [05-architecture-and-porting.md](docs/05-architecture-and-porting.md) | Code layout, the HAL, adding an MCU, car or protocol |
| [06-reverse-engineering-procedure.md](docs/06-reverse-engineering-procedure.md) | How to study another box and car |
| [07-programming-with-arduino-uno.md](docs/07-programming-with-arduino-uno.md) | Programming with an Uno or Mega instead of an ST-Link |
| [08-future-improvements.md](docs/08-future-improvements.md) | What to do next, and what was tried and closed |
| [09-sources.md](docs/09-sources.md) | Every outside source, what it gave and how far to trust it |

## Layout

```
firmware/
  hal/hal.h             the contract every MCU port implements
  core/                 bit timing and log formatting
  vehicle/astra_h/      Astra H decoders and display messages
  headunit/raise/       Raise protocol: in use on this car
  headunit/hiworld/     Hiworld protocol: implemented, not in use
  app/                  main loop, plus entry points for the normal and test firmware
  ports/stm32f103/      registers, startup, linker script, drivers
  ports/host/           simulated port for tests
  boards/hiworld_op01/  pin map and options for this box
tests/                  host tests
tools/                  flashing helpers, live monitors, decoders, OpenOCD scripts
```

The docs mention `captures/` (CAN and serial recordings) and `img/` (photos). They are kept out of the repository, so those links only work
on the owner's copy.

## Build and flash, step by step

This is for a box that already runs this firmware, or whose stock firmware is already erased with read protection off. **Starting from a
stock box? Read [04-programming.md](docs/04-programming.md) first:** erasing the stock firmware is permanent.

### 1. Install the tools

| Tool | Get it from |
|---|---|
| ARM compiler, `make`, `gcc` | Linux, or WSL's Ubuntu on Windows: `sudo apt install gcc-arm-none-eabi make gcc` |
| OpenOCD 0.12 or later | [xPack OpenOCD](https://github.com/xpack-dev-tools/openocd-xpack/releases). Put its `bin` folder on your `PATH` |
| Python 3 | [python.org](https://www.python.org/downloads/). On Windows the command is `py`, elsewhere `python3` |
| ST-Link V2 | Any clone works. On Windows it may need its USB driver, from [Zadig](https://zadig.akeo.ie/) |

The versions this project was built and flashed with. Newer ones should work, but these are the ones known to:

| Tool | Version |
|---|---|
| Build system | Ubuntu 20.04.6 LTS under WSL 2, Windows 11 |
| ARM compiler | `arm-none-eabi-gcc` 9.2.1 (Ubuntu package `15:9-2019-q4-0ubuntu1`) |
| Host compiler, for the tests | `gcc` 9.4.0 |
| Make | GNU Make 4.2.1 |
| OpenOCD | xPack OpenOCD 0.12.0-7 (`0.12.0+dev-02228`, built 2025-10-04), on Windows |
| Python | 3.14 on Windows for the tools and flashing; 3.8 in WSL for `make test-swd` |
| Debug probe | ST-Link V2 clone, firmware V2J38S7 |

### 2. Choose your settings

Open [`firmware/boards/hiworld_op01/board.h`](firmware/boards/hiworld_op01/board.h):

| Setting | What it does |
|---|---|
| `BOARD_DISPLAY_TEXT "GopheRAS"` | Startup message on the car's display, up to 8 characters, sent once at each key-on. Delete the line to send nothing |
| `BOARD_HU_TEMP_IS_COOLANT` | The head unit's outside temperature shows the engine temperature. Delete the line for the real outside temperature |

### 3. Build

From the project folder (in WSL on Windows):

```sh
make test       # optional: runs the tests on your PC
make firmware   # builds build/hiworld_op01/canbox.bin
```

The end of the output shows the size, about 8 KB.

### 4. Connect the ST-Link

Use one power source, **never both**:

| Where | Wires from ST-Link to the box's pads | Power |
|---|---|---|
| On the desk | GND, SWCLK to CLK, SWDIO to SWD, **3.3V** | From the ST-Link. **No 12 V** |
| In the car | GND, SWCLK to CLK, SWDIO to SWD. **No 3.3V wire** | From the car, key on |

Pad positions and photos of the board: [01-hardware.md](docs/01-hardware.md).

**The chip must be awake.** With no CAN traffic it sleeps after 60 seconds and stops answering. On the desk, plug in the ST-Link's USB just
before you flash, and flash within a minute.

### 5. Flash

The usual OpenOCD flash command fails on this clone chip, so a script writes the flash directly:

```sh
py tools/make_raw_flash.py build/hiworld_op01/canbox.bin raw_flash_run.cfg
openocd -f tools/openocd/interface.cfg -f raw_flash_run.cfg
```

It should print `Programming ... bytes` and `Done`. `Error: init mode failed (unable to connect to the target)` means the chip is asleep or
unpowered: replug the USB and try again.

### 6. Check and restart

Read the flash back, replacing `7816` with the size of your `canbox.bin` in bytes. The two `mww` commands restart the box:

```sh
openocd -f tools/openocd/interface.cfg -c init -c "catch {halt}" -c "dump_image readback.bin 0x08000000 7816" -c "mww 0xE000EDF0 0xA05F0000" -c "mww 0xE000ED0C 0x05FA0004" -c shutdown
```

Compare the two files. The hashes must be identical:

On Linux or WSL:

```sh
sha256sum readback.bin build/hiworld_op01/canbox.bin
```

On Windows:

```bat
certutil -hashfile readback.bin SHA256
certutil -hashfile build\hiworld_op01\canbox.bin SHA256
```

**Before the box goes back in the car, remove the 3.3V wire.**

Set the head unit to **RZC → Opel → Astra H → 2008-2010**, and the box is ready.

### Other build targets

```sh
make            # the firmware plus the test firmware (see 04-programming.md)
make check-port # type-check the STM32 port with the PC compiler
make test-swd   # the Arduino programmer, against a simulated chip
py tools/test_tools.py
```

## Safety

This connects to a car's network and permanently modifies the box. You use it at your own risk.

- The box **transmits on the car's bus**: display messages, `0x691`, and acknowledgements. It only sends with the ignition on.
- Nothing here drives safety-relevant functions, but reverse guide lines and the camera are driving aids, so always look for yourself.
- Test firmware, such as `carsim` and `pinblink`, is **not for normal use**.
- The stock firmware was read protected, so it couldn't be saved. **Flashing erased it for good.**

## Credits

The car and protocol knowledge comes from public community work, listed with links in
[09-sources.md](docs/09-sources.md). Facts were used; no code was copied.

Released under the [MIT License](LICENSE).
