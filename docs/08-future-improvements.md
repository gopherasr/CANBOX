# Future improvements

In suggested order. Effort is a rough guess. Details and evidence are in [02-astra-h-can.md](02-astra-h-can.md) and
[03-head-unit-protocols.md](03-head-unit-protocols.md).

## 1. Check first

These test what is already built, and the first one protects the car's battery.

| # | Task | Why | How | Effort |
|---|---|---|---|---|
| 1 | **Prove sleep and wake in the car** | A box that never sleeps could flatten the battery. Only a software-triggered wake was tried, on the bench | Lock the car, wait 5 minutes, see if SWD stops answering. Unlock, key on, head unit must start. Put a multimeter in series with the 12 V feed for the current | 15 min |
| 2 | ~~Check the speed reading~~ | Dropped 2026-11-15: the head unit showed nothing for the speed frames, so they were removed | | |
| 3 | **Compare the engine temperature with the gauge** | The coolant formula comes from a published table. It now shows in the head unit's outside temperature field | Once warm, compare with the dash | 5 min |
| 4 | **Confirm the phone button after the last flash** | `05` was restored from the desk and has not been pressed since | Press it in the car | 1 min |

## 2. Features worth having

| # | Feature | Benefit | What it needs | Effort |
|---|---|---|---|---|
| 5 | **CarPlay dark mode at night only** | Today DRLs on Auto also turn dark mode on | Daylight test: engine running, switch on Auto, log with [`car_changes.py`](../tools/car_changes.py) while covering the sensor. If no message follows the sensor, use the car's clock (`0x180`) with sunrise and sunset times, which needs a rough location | 30 min test, 1–2 h code |
| 6 | **Head unit text on the car's display** | Volume, mute, phone and media status, as with the Raise box | Parse `2E C0` frames and send their text through the display code. Decide what to do with the Raise message's unknown ending | 2–3 h |
| 7 | ~~`GopheRAS` as the startup message~~ | Done 2026-11-15: sent once at each key-on, then nothing. To check in the car: how long the display keeps it | | |

## 3. Nice extras

| # | Feature | Notes | Effort |
|---|---|---|---|
| 8 | Display pages on the left knob press (`0x84`) | Coolant, outside temperature, RPM and range, from data already read. The press is unassigned, though the knob also drives the car's own menu | 2 h |
| 9 | Tyre pressures on the display | Published as `0x684`, but that message has not been seen on this car, so it may not have the system | 1 h if present |
| 10 | Try the VW setting on the head unit | Raise VW is better documented, with a serial reverse bit and an outside temperature frame that avoids the A/C overlay. It has no negative temperatures in the published code, and it would change the head unit's screens | 3–4 h |

## 4. Would need new hardware

| # | Feature | Why it is blocked |
|---|---|---|
| 11 | **Moving reverse lines** | The head unit's lines do follow frame `0x26`, but no MS-CAN message follows the wheel. The angle is probably on HS-CAN, if the car has ESP, which would need a second CAN adapter and wiring into a safety-related bus. The firmware already sends the frame if it gets a reading |
| 12 | **Doors and roof** | Nothing could be matched on MS-CAN. Published door and light messages are on LS-CAN, which needs a single-wire transceiver. No source covers the roof |

## 5. Code and documentation cleanup

| # | Task | Why |
|---|---|---|
| 13 | Replace the fixed paths in `car_changes.py` and `car_wheel.py` with arguments | They only run on the car laptop, at `C:\CANBOX_car` |
| 14 | Halve the frame rates in `carsim_main.c`, and measure real periods per ID | They were taken from the capture with the double-read bug |
| 15 | Add `car_changes.py`, `car_wheel.py` and `pin_probe.py` to `test_tools.py` | These tools have no tests |
| 16 | Decide if `headunit/hiworld/` stays | Tested, but unused on this car. It is a working example for other cars, at a small maintenance cost |
| 17 | Assign PB12 as `BOARD_CAN_STANDBY_PIN` | It is very likely the transceiver's STB pin. Today it is only held low at boot, so the sleep code does not control it explicitly. Test with item 1 |
| 18 | Find out what PB4 does | It did nothing visible in the blink test. Possibly the park output |
| 19 | Find out if `0x691` or the exact message made the display work | Both were added at once. If `0x691` isn't needed, that's one less frame on the bus |

## Tried and closed

So these aren't repeated without new information:

| What | Result |
|---|---|
| **Voice assistant from the steering wheel** | `06` (the GM voice key) and a scan of `0A` to `30` did not start Siri. Google Assistant was removed from the head unit during at least part of this. "Hey Siri" works, so the button stays as phone. To retry: restore Assistant, then see if `06` opens it |
| **Frames `FD 09 ...` as keys** | Sent only by a Raise box with no head unit attached. The head unit logs them and ignores them |
| **Hiworld protocol on the RZC setting** | The two formats are incompatible |
