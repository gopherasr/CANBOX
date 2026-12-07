# Open Firmware for Astra H TwinTop CanBox (tested on HiWorld OP01.20)

Replacement firmware for the CAN box between an Opel Astra H and an Android head unit. It reads the car's CAN bus, passes steering wheel
keys and car data to the head unit, and writes to the car's display.

The box is a Hiworld **OP01.20** with an `MH2103C CCT6` chip, a clone of the STM32F103. **It runs in one real car** and hasn't been tested
on any other car or head unit.

> **Built with AI.** The code, tests, tools and documentation were written with [Claude Code](https://claude.com/claude-code) (Opus 5.5 and
> Fable 5.2), directed by the project's owner, who did all the work on the real car and box. Read the code before you trust it with yours.

## Status

Head unit setting: **RZC → Opel → Astra H → 2008-2010** ([Raise protocol](docs/03-head-unit-protocols.md)).

| Feature | Status |
|---|---|
| Head unit on and off with the key | **Works** |
| Volume, mute, phone | **Works** |
| Next, previous | **Works.** Swapped on 2026-11-20 as they were the wrong way round; not yet tried in the car |
| Left scroll wheel | Turned off (`BOARD_LEFT_SCROLL_KEYS` turns it back on). Still drives the car's own menu |
| Reverse camera | **Works** |
| Temperature on the head unit | **Works.** Now set to show engine temperature, not yet tried in the car |
| Text on the car's display | **Works.** `GopheRAS` once at each key-on; once-only mode not yet tried in the car |
| Lights signal | Works, but daytime running lights also trigger it |
| Sleep and wake on CAN | Built in, **not proven in the car** |
| Speed, moving guide lines, doors, roof | Not available |

What's next: [docs/08-future-improvements.md](docs/08-future-improvements.md).

## Build and flash

For a box that already runs this firmware. **Starting from a stock box? Read [04-programming.md](docs/04-programming.md) first:** erasing
the stock firmware is permanent.

**1. Tools.** These versions are the ones known to work:

| Tool | Version |
|---|---|
| Build system | Ubuntu 20.04 under WSL 2, on Windows 11: `sudo apt install gcc-arm-none-eabi make gcc` |
| ARM compiler | `arm-none-eabi-gcc` 9.2.1 |
| Host compiler, for the tests | `gcc` 9.4.0 |
| Make | GNU Make 4.2.1 |
| OpenOCD | [xPack OpenOCD](https://github.com/xpack-dev-tools/openocd-xpack/releases) 0.12.0-7. Unzip it into `tools/openocd/xpack`, so that `tools/openocd/xpack/bin/openocd.exe` exists |
| Python | 3.14 (`py` on Windows, `python3` elsewhere) |
| Debug probe | ST-Link V2 clone, firmware V2J38S7 |

**2. Settings**, in [`firmware/boards/hiworld_op01/board.h`](firmware/boards/hiworld_op01/board.h):

| Setting | What it does |
|---|---|
| `BOARD_DISPLAY_TEXT "GopheRAS"` | Startup message on the car's display, up to 8 characters. Delete the line to send nothing |
| `BOARD_HU_TEMP_IS_COOLANT` | The head unit shows engine temperature. Delete the line for outside temperature |

**3. Build**, in WSL. The result is `build/hiworld_op01/canbox.bin`, about 8 KB. The flash script in step 5 also builds it, so you can
skip this:

```sh
make test       # optional
make firmware
```

**4. Connect the ST-Link** to the box's pads ([photos](docs/01-hardware.md)): GND, SWCLK to CLK, SWDIO to SWD. Use one power source,
**never both**: the ST-Link's 3.3V wire on the desk, or the car with the key on and **no 3.3V wire**. The chip sleeps after 60 seconds
without CAN traffic, so on the desk flash within a minute of plugging in.

**5. Flash**, from Windows:

```sh
py tools/flash.py
```

It builds `canbox.bin`, programs it, reads all of it back to compare with the file, and only then restarts the box. It should end with
`The box restarted and is running the new firmware` and `Done`. If the chip is asleep, it keeps trying for two minutes: replug the
ST-Link's USB, or turn the key on in the car. If the check fails, it leaves the box unable to start rather than running a damaged image:
run it again. Flashing by hand is in [04-programming.md](docs/04-programming.md).

## Documentation

| Document | Contents |
|---|---|
| [firmware/](firmware/README.md), [tools/](tools/README.md) | What each folder and tool is |
| [01-hardware.md](docs/01-hardware.md) | The box, the chip, measured pins |
| [02-astra-h-can.md](docs/02-astra-h-can.md) | Astra H buses and messages |
| [03-head-unit-protocols.md](docs/03-head-unit-protocols.md) | The serial protocol to the head unit |
| [04-programming.md](docs/04-programming.md) | Wiring, flashing, starting from a stock box, recovery |
| [05-architecture-and-porting.md](docs/05-architecture-and-porting.md) | Code layout; adding a chip, car or protocol |
| [06-reverse-engineering-procedure.md](docs/06-reverse-engineering-procedure.md) | How to study another box and car |
| [08-future-improvements.md](docs/08-future-improvements.md) | What to do next, and what was tried and closed |
| [09-sources.md](docs/09-sources.md) | Outside sources and how far to trust them |

The docs mention `captures/` and `img/`. Those are kept out of the repository.

## Safety

This connects to a car's network and permanently modifies the box. You use it at your own risk.

- The box **transmits on the car's bus**, only with the ignition on.
- The camera and guide lines are driving aids: always look for yourself.
- The test firmware (`carsim`, `capture`, `sniffer`) is not for normal use.

## Credits

Car and protocol knowledge comes from public community work, listed in [09-sources.md](docs/09-sources.md). Facts were used; no code was
copied. Released under the [MIT License](LICENSE).
