# Head-unit protocols

The serial link between the box and the Android head unit: 38400 baud, 8N1, at 3.3 V on this box.

The firmware speaks **Raise** (below), and the head unit is set to **RZC → Opel → Astra H → 2008-2010**. A second protocol,
[Hiworld](#hiworld-reference-only), is described for reference only.

**How it was worked out.** The head unit has a log screen, **Factory → Protocol Print**, which shows all serial traffic. Lines
starting `WR--->` go from the head unit to the box, and the rest come from the box. Photographs of that screen with a working Raise
box (G-RZ-OP55, SW V000.21) are in `img/raise_capture`, `img/raise_left` and `img/raise_lights`. **This screen is the best tool
for anything on this link.**

Evidence grades are defined in [01-hardware.md](01-hardware.md#evidence-grades-used-in-these-documents). Links to every source
are in [09-sources.md](09-sources.md).

## Raise: frame format

```
2E | cmd | len | data (len bytes) | checksum

checksum = (cmd + len + sum(data)) XOR 0xFF
```

The box answers every valid frame from the head unit with one byte, `FF`. Grade: **Known**: photos and published code agree.

## Raise: what the firmware sends

| Cmd | Frame | Purpose | When | Status |
|---|---|---|---|---|
| `01` | `2E 01 02 KK SS CS` | Steering-wheel keys | On change | **Works** |
| `03` | `2E 03 07 80 00 00 00 00 TT 00 CS` | Outside temperature | See below | **Works** |
| `0B` | `2E 0B 02 HI LO CS` | Speed | No longer sent | Removed 2026-11-15: the head unit showed nothing for it |
| `26` | `2E 26 02 LO HI CS` | Steering angle | Ten times a second, in reverse, only with a reading | **Lines moved** with a test sweep. The car's angle is not known |
| `7F` | `2E 7F 13 "G-OP-RZ-55-0002-B1" 00 5B` | Identification | After `81` | **Works** |

### Keys

`SS`: `01` pressed, `02` repeated while held, `00` released.

| Button | CAN `0x206` | `KK` | On the head unit |
|---|---|---|---|
| Volume up | `93`, `01` | `01` | Volume up |
| Volume down | `93`, `FF` | `02` | Volume down |
| Right up | `91` | `04` | Next |
| Right down | `92` | `03` | Previous |
| Left lower | `82` | `05` | Phone |
| Left upper | `81` | `07` | Mute |
| Left scroll up | `83`, `01` | `09` | Scroll. **Off:** see below |
| Left scroll down | `83`, `FF` | `08` | Scroll. **Off:** see below |
| Left knob press | `84` | None | The Raise box sends nothing for it |

The left button and scroll directions come from the order they were pressed in the photos. The photos gave `03` for right up and
`04` for right down, but in the car that made next and previous work the wrong way round, so they were swapped on 2026-11-20.

**The left scroll wheel is not sent to the head unit** since 2026-11-20, as it was not needed. It still drives the car's own menu.
To send it again, uncomment `BOARD_LEFT_SCROLL_KEYS` in `board.h`.

**Holding the volume wheel speeds it up.** A feature of this firmware, not the Raise box. The car repeats the wheel frame every
300 ms while held (measured, 290 to 310 ms). So the firmware sends 1 step per repeat, 2 after 2 s, and 3 after 4 s. Hand-turned
clicks don't keep that rhythm, so they stay at 1 step. Volume only.

Published GM codes not used here: `06` is "speech". On this head unit it did not start Siri. See
[Tried and closed](08-future-improvements.md#tried-and-closed).

### Outside temperature

Frame `03` is really the air-conditioning frame. Its layout comes from the GM head-unit source, not the Raise box:

- `TT` is whole °C. The source reads `F0` to `FF` as -16 to -1 and everything else as positive, so **colder than -16 °C is sent
  as -16**. Otherwise -17 would read as +239.
- The source ignores the temperature unless the "A/C on" bit (`80`) is set.
- The source shows its A/C overlay for 8.5 s when the frame changes. Nobody has reported that overlay on this head unit.
- It reads a seventh byte while only checking for six, so 7 are sent.

The firmware sends it when a reading first arrives, when it changes by 1 °C or more, and when the head unit sends `81` or asks with
`2E 90 02 03 FF 6B`. The value comes from CAN `0x683` byte 2.

**With `BOARD_HU_TEMP_IS_COOLANT` (on now), the same field carries the engine temperature** from CAN `0x4EC` byte 2, and the
outside temperature is not sent. Positive values go up to 239 °C (`EF`), so the car's whole range fits.

### Speed

`(HI × 256 + LO) / 16`, in a unit the source doesn't name, taken as km/h. Example, 50 km/h: `2E 0B 02 03 20 CF`. The value comes from
CAN `0x4E8` byte 4, whose unit is also unconfirmed. No `0B` frame has been seen from the Raise box, but it has only been logged
while parked.

**Not sent any more.** The firmware sent it twice a second from 2026-11-06 to 2026-11-15, and the head unit showed nothing for it.

### Steering angle

Signed 16-bit, low byte first, 1/16 degree, positive right. The source's unit is unnamed, and the VW version has the opposite sign and
no /16. `BOARD_STEERING_SWEEP_TEST` sweeps ±540° in reverse, and the head unit's guide lines followed it. **Never leave that on while
driving.** Without it nothing is sent, as no MS-CAN message follows the wheel.

## Raise: what the head unit sends

| Frame | Meaning | Firmware |
|---|---|---|
| `2E 81 01 01 7C` | Start. The Raise box answered with its identification | `FF`, identification, then temperature |
| `2E C0 0D TT` + 12 characters | Text for the car's display, repeated | `FF`. **Not shown yet** |
| `2E 90 02 XX FF CS` | Request frame `XX` (GM source) | `FF`. Answers `XX` = `03` |
| Any other | | `FF` |

`C0` examples: `08` `WELCOME`, `20` `VOL  2`, `20` `MUTE`, `05` `PHONE`, `08` `MP3000 00 00`. The car's display showed the same text
with the Raise box, so it passes this along.

**Not on this link:** no serial frame was seen for reverse or lights. The photos can't rule out a one-off frame, but the plain outputs
are enough: see [01-hardware.md](01-hardware.md#discrete-outputs).

## Raise: on CAN, for the car's display

The working Raise box also transmits on CAN with the key on. Our firmware copies both, and that made text appear. Which of the two is
essential has not been tested.

| ID | Period | Data |
|---|---|---|
| `0x691` | About 3 s | `41 00 60 0D 82 00 40 4E` |
| `0x6C1` | About 5 s | ISO 15765-2, announced length `0x42`. Body `40 00 3F 03 10 18`, then UTF-16 `ESC[fS_gm  WELCOME!`. The end doesn't parse as display fields and contains "dm MAN", so it is copied unchanged |

Only the 8 letters of `WELCOME!` are replaced. The car's flow control is `2C1 30 00 02`.

## Raise box with no head unit attached

On the bench, the same Raise box sends something else:

```
FD 09 00 03 00 KK 00 02 00 CS       CS = low byte of the sum of bytes 1 to 8
```

`KK`: `01` volume up, `02` down, `04` left up, `05` right up, `06` right down, `07` left down, `00` released. **Ignore this format:** the
head unit logged these frames from our box and did nothing with them. It is recorded in `captures/bench8_serial.txt`.

## Hiworld: reference only

Its code was removed on 2026-11-16, since this car uses Raise. It is still in the git history, up to commit `647ebf2`. Using it would need
the head unit on a Hiworld setting. **No Opel documentation exists:** this comes from Peugeot and Volkswagen work. Key codes are PSA's, and have never been
tried on this car.

### Frame format

```
5A A5 | len | cmd | payload (len bytes) | checksum

checksum = (len + cmd + sum(payload) - 1) & 0xFF
```

| Frame | Meaning |
|---|---|
| `5A A5 02 24 22 00 47` | Head unit sets car model `0x22` |
| `5A A5 01 FF 24 23` | Box acknowledges `0x24` |
| `5A A5 01 FF E1 E0` | Heartbeat seen from a real OEM box |

### Connection

1. The box sends its version (`F0`) once a second until it hears from the head unit.
2. The head unit sends its car model (`24`) every 3 seconds.
3. The box acknowledges each `24`, and sends a heartbeat (`FF`) about once a second.
4. If `24` arrives after more than 4.5 s of silence, the head unit restarted, so the box repeats its version and door state.

### Frames

| Direction | Cmd | Purpose |
|---|---|---|
| Box to head unit | `F0` | Version string |
| Box to head unit | `FF` | Acknowledgement or heartbeat |
| Box to head unit | `11` | Keys: byte 0 flags, byte 2 key code, byte 3 `01` pressed |
| Box to head unit | `12` | Doors: byte 2 bits `80` FL, `40` FR, `20` RL, `10` RR, `08` boot, `04` bonnet |
| Head unit to box | `24` | Car model |
| Head unit to box | `30` | Version query |
| Head unit to box | `CB`, `CA`, `9A`, `E0`, others | Time, units, language, update and so on: ignored |

PSA key codes: `01` volume up, `02` down, `03` mute, `08` next, `09` previous, `0B` source, `11` scroll down, `12` scroll up.

Documented for PSA and not sent: `13`–`15` trip, `21`–`22` panel keys, `31` climate, `41` radar, `42` warnings, `71`–`72` feature masks,
`C1`–`C2` units and time.
