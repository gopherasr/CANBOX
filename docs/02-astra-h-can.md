# Astra H CAN reference

Measured on a real TwinTop on 2026-11-05 and 2026-11-06, plus community research, mostly from other Astra H and Zafira B models.
Nothing specific to the TwinTop has been published. Grades are defined in [01-hardware.md](01-hardware.md), and every source is
in [09-sources.md](09-sources.md).

Byte numbers are **0-based**, matching the code. Published tables count from 1.

## The three buses

| Bus | Wiring | Speed | Carries (Reported) | This box |
|---|---|---|---|---|
| HS-CAN | Dual wire | 500 kbit/s | Engine, cluster, ABS | No |
| **MS-CAN** | Dual wire | **95.238 kbit/s** | Climate, computer, radio | **Yes** |
| LS-CAN (SW-CAN, GMLAN) | Single wire | 33.333 kbit/s | Body, lights, locking | No: needs a single-wire transceiver |

**Reaching MS-CAN:** the radio connector, and the OBD-II port on pin 3 (CAN-H) and pin 11 (CAN-L) (Reported).

**The exact bitrate.** Sources say "95 kbit/s". The stock firmware and EHU32 both give 95.238 kbit/s. On this chip: 36 MHz / 18 / 21 quanta,
with an 81 % sample point.

**The box must acknowledge frames.** In listen-only mode only one frame was ever seen, `188#460A00000000`, repeating. A likely reason is
that nothing else on this part of the bus acknowledges it, so the sender keeps retrying. That's why the box runs in normal mode.

## Measured on this car

All at the box's connector. About **52 frames per second**, measured with the key on.

> **Why older numbers are double.** Early captures, including `captures/full.log`, were taken with a firmware bug that read every frame
> twice. It was found through a double volume step and fixed in `hal_can.c`. After the fix: 51.9 frames/s, and 128 of 128 frames had
> their own timestamp. Rates below marked "about" are the old capture's halved.

### Messages the firmware uses

| ID | Bytes | Meaning | Grade |
|---|---|---|---|
| `0x206` | See [below](#steering-wheel-0x206) | Steering wheel | **Measured** |
| `0x4EC` | 1 | **Ignition:** `07` on, `06` briefly at key-on, `00` off. Also drops to `00` for about 0.9 s while cranking, which ACC's 5 s delay rides through | **Measured** |
| `0x4EC` | 2 | Coolant, °C + 40. Only valid when byte 1 is `07` | Reported; rose as the engine warmed |
| `0x4E8` | 6 | **Reverse:** mask `0x04`. `01` when standing still | **Measured**: the camera works from it |
| `0x4E8` | 2–3 | RPM × 4: about 850 at idle | Measured, looks right |
| `0x4E8` | 4 | Speed, unit unconfirmed | Reported. Not used: the head unit showed nothing for it |
| `0x450` | 3 | **Lights:** `00` off, `80` when they come on. With lights on, follows the dash wheel from `01` to `FF` | **Measured.** Not in any published source |
| `0x683` | 2 | Outside temperature as displayed: (°C + 40) × 2 | Reported; plausible on the car |
| `0x180` | 2–6 | Clock, see [below](#other-published-frames) | Reported |

**`0x450` also goes on with daytime running lights** when the switch is on Auto, so it doesn't separate day from night. Covering the
light sensor with the engine off changed nothing on `0x450`, and the engine-running test is
[still to do](08-future-improvements.md#2-features-worth-having). Logged in `captures/lights_engine_off_2026-11-06.txt`.

### Messages seen, meaning not known or not used

| ID | Rate | Seen | Notes |
|---|---|---|---|
| `0x188` | About 10/s | Byte 1: `0A` on, `05` and `0F` at key-on or crank, `00` off | Published as a distance message |
| `0x189` | About 1/s | `46 01 0F Fx`, wobbling; `46 00 00 00` off | Unknown |
| `0x2B0` | About 1/s | Changed when the left knob was pressed, and at key changes | Possibly the display page (Inferred) |
| `0x450` | About 1/s | Bytes 1–2: `07 06`; byte 2 goes `04`, `00` and `07` around key changes | Byte 3 is the lights, above |
| `0x452` | Rare | `01 01` at key-off, `02 01` at key-on | Only sent at key changes |
| `0x454` | About 0.4/s | Constant | Unknown |
| `0x4EE` | About 0.5/s | Byte 1: `03` on, `02` then `00` off | Published as range |
| `0x4F0` | About 1/s | Byte 1: `0F`, others around key changes | Unknown |
| `0x506` | About 10/s | Last byte `03`, `07` near key changes | Unknown |
| `0x680`, `0x681` | About 0.4/s | Nearly constant | Unknown |
| `0x682` | About 1/s | Same scale as `0x683` | Published as the outdoor sensor |
| `0x696` | About 0.4/s | Changed when the left knob was pressed | Unknown |

**Not seen on this car:** `0x4ED`, though published notes list it as the ignition frame, and `0x684` tyre pressures and `0x68C` fuel.

### Searched for on this bus and not found

| Signal | Test | Result |
|---|---|---|
| **Steering angle** | Engine running, wheel to one side and the other, 4468 frames, none lost (`captures/steering_engine_running_2026-11-06.txt`) | No message follows the wheel, and no new ID appears with the engine running. Only RPM dips, as expected from the power steering |
| **Doors** | One door opened during `captures/full.log` | Nothing matched with confidence |
| **Roof** | Not tested | |

## Steering wheel: `0x206`

Grade: **Measured.** Agrees with JJToB and EHU32.

| Byte | Press | Release | Wheel turn |
|---|---|---|---|
| 0 | `01` | `00` | `08` |
| 1 | Button | Button | Button |
| 2 | Counts up while held | Hold time | `01` up, `FF` down |

| Button | Control | Firmware key (`VKEY_`) | Head unit does |
|---|---|---|---|
| `0x81` | Left upper | `SOURCE` | Mute |
| `0x82` | Left lower | `MUTE` | Phone |
| `0x83` | Left wheel | `SCROLL_UP`, `SCROLL_DOWN` | Nothing: off unless `BOARD_LEFT_SCROLL_KEYS`. Drives the car's own menu |
| `0x84` | Left wheel press | None | The Raise box sent nothing |
| `0x91` | Right upper | `NEXT` | Next |
| `0x92` | Right lower | `PREV` | Previous |
| `0x93` | Right wheel | `VOL_UP`, `VOL_DOWN` | Volume |

The `SOURCE` and `MUTE` names are left over from an early guess at what those buttons do. What they actually send is set in `KEY_CODES`
in `raise.c`.

A held wheel repeats its frame every **300 ms** (measured, 290 to 310 ms). Tools: `tools/car_wheel.py`.

## Writing to the display

The car has a **BID**. Text goes on its upper line, and the car keeps its own data below, such as consumption.

**What makes text appear:** copying the working Raise box's traffic, in `astra_h_display.c`. Many earlier message formats got flow control
replies and "completed", yet showed nothing. See [03-head-unit-protocols.md](03-head-unit-protocols.md#raise-on-can-for-the-cars-display).

Messages use ISO 15765-2 on `0x6C1`, with the display's flow control on `0x2C1`:

| Offset | Value | Meaning |
|---|---|---|
| 0 | `0x40` | Command. A published radio capture shows `0xC0`; EHU32 writes text with `0x40` |
| 1 | `0x00` | Always zero |
| 2 | Length − 3 | Remaining size |
| 3 | `0x03` | Message type: main screen, audio |
| 4... | Fields | Line ID, character count, then UTF-16 text, high byte first |

Line IDs: `0x10` title, `0x11` album, `0x12` artist. An escape sequence at the start of a line sets its format, and counts towards its
characters: `ESC [cm` centered, `ESC [fS_gm` regular left, `ESC [fS_dm` small left.

**What the firmware does:**

- Waits 3 s after key-on, then sends `0x691` and the message once. After that it transmits nothing until the key has been off
  for 5 s and comes on again. If the display does not answer, it tries again every 5 s, up to five times.
- Stays silent with the ignition off or the bus quiet, so it can't keep a sleeping car awake.
- Stops until the next power-up if another node sends on `0x6C1` or `0x691`, such as a factory radio.
- Stops until the next power-up after 5 attempts in a row with no working reply.

Text limit: 8 characters, which is the room in the copied message.

## Other published frames

Not used, or not seen on this car. Grade: **Reported**, from JJToB's table.

| ID | Example | Byte | Meaning |
|---|---|---|---|
| `0x180` | `46 01 10 0B F1 6F 37 FF` | 2, 3 | Year, month |
| | | 4 | Day (high 5 bits), hour high bits (low 3) |
| | | 5 | Hour low bits (high 2), minute (low 6) |
| | | 6 | Second |
| `0x4ED` | `46 02 41 43` | 1 | `00` off, `02` running, `03` ignition on. Not on this car |
| `0x4EE` | `46 03 05 06` | 2–3 | Range, km × 2 |
| `0x684` | `46 0F 39 38 36 38` | 2–5 | Tyre pressure: bar × 25 |
| `0x68C` | `46 01 6B` | 2 | Fuel: 94 − raw / 2 litres |

Other MS IDs, from published notes:

| ID | Purpose |
|---|---|
| `0x201` | Factory radio buttons |
| `0x208` | Climate panel knob |
| `0x246` / `0x546` | Request and response for display measurement blocks: `0x0B` coolant, `0x0E` speed, `0x13` voltage |
| `0x248` / `0x548` | Same, for the climate controller |
| `0x6C8` | Climate controller to display |
| `0x501` | `data[3] == 0x18` when a CD30MP3 sleeps |

## LS-CAN frames

**This box can't read this bus.** For other hardware only. Decoder: `astra_h_ls_decoder`. Grades: **Reported**.

| ID | Byte | Meaning |
|---|---|---|
| `0x100` | | Wake-up frame, no data |
| `0x108` | 1–2 | Speed: km/h × 128 |
| | 4–5 | RPM × 4 |
| `0x110` | 1–2, 3–4 | Wheel distance: 1.5748 cm per count |
| `0x115` | | Brake and clutch switches, marked "need check" |
| `0x11A` | | Gearbox display; a 6-bit code where `0x08` is R |
| `0x135` | 0–1 | Door lock events, not door-open status |
| `0x145` | 3 | Coolant, °C + 40 |
| `0x175` | 5 | Column buttons |
| `0x188` | 1 | **Steering angle**, unscaled and marked not verified (Zafira B). On MS-CAN this ID is something else |
| `0x190` | 2–4 | Odometer: km × 64 |
| `0x235` | 1 | **Dash brightness;** `00` is day mode |
| `0x260` | 0–2 | Turn signals and hazard flashes |
| `0x305` | Bits 22, 23, 44 | **Parking light, low beam and Auto switches** (Zafira B, not verified) |
| `0x350` | Bit 4 | **Rear gear** (Zafira B, not verified) |
| `0x375` | 1 | Fuel: 94 − raw / 2 litres |
| `0x440` | 0–2 | Hours, minutes, seconds / 4 |
| `0x445` | 1 | Outdoor: (°C + 40) × 2 |
| `0x500` | 1 | Battery: volts × 8 |
| `0x530` | 2–5 | Tyre pressure: bar × 25 |

## Doors and the roof

**No public source documents door-open or TwinTop roof messages on any Astra H bus.** Published lists cover door *locking* on LS-CAN. Doors
may not be on MS-CAN at all, in which case this box can't show them without a hardware change. The roof has its own controller.

If you find a signal, add it to `astra_h_signals.c`. Nothing else changes. [The procedure](06-reverse-engineering-procedure.md#finding-door-and-roof-signals)
takes a few minutes.

## Finding a signal yourself

The fastest method found so far: with the normal firmware running and an ST-Link connected, run
[`tools/car_changes.py`](../tools/car_changes.py). It prints each change of each ID as it happens. Touch nothing for 10 s, then change
one thing at a time, about 10 s apart. It found `0x450` on the first try.
