# Open firmware for a Hiworld OP01 CAN box (Opel Astra H TwinTop)

Replacement firmware for the Hiworld **OP01.20** (label `H1H2OP013A 24106`), the adapter between an Astra H and an Android head unit.
It reads the car's CAN bus, passes steering wheel keys and car data to the head unit over serial, and writes to the car's factory display.

The chip is marked `MH2103C CCT6`, a Megahunt clone of the STM32F103. The code is layered so that another MCU, car or head-unit protocol can be
added without touching the rest.

**It runs in one real car.** Everything marked working below was checked there. It has not been tested on any other car or head unit.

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
| Portable logic, under ASan and UBSan | 123 host tests pass |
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
captures/               recordings from the real box and car
img/                    board photos and head unit log photos
```

## Building

```sh
make test          # portable logic; needs gcc
make check-port    # type-check and link-check the port; needs gcc
make test-swd      # Uno programmer against a simulated chip; needs gcc and python3
make               # all firmware; needs arm-none-eabi-gcc
make size
py tools/test_tools.py
```

To change the display text or features, edit [`board.h`](firmware/boards/hiworld_op01/board.h), then flash as in
[04-programming.md](docs/04-programming.md).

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
