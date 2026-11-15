# The box

## Evidence grades used in these documents

| Grade | Meaning |
|---|---|
| **Measured** | Read from this box or car |
| **Known** | Stated by you, or independently confirmed by two or more sources |
| **Reported** | One source, not independently confirmed |
| **Inferred** | Reasoned from other facts; could be wrong |
| **Unknown** | No evidence. Must be measured |

## Identification

| Item | Value | Grade |
|---|---|---|
| Product | Hiworld OP01.20 | Known |
| Firmware or hardware label | `H1H2OP013A 24106` | Known |
| PCB marking | `Hiworld--VW V02.36`, apparently a board shared with VW products | Known, from photo |
| MCU marking | `MH2103C CCT6`, lot `2330R826` | Known, from photo |
| Debug pads | Row of four on the back: 3.3V, CLK, SWD, GND | Known, from photo |

## What the board photos show

| Part | Marking | What it is | Grade |
|---|---|---|---|
| Crystal | `16.000M` | 16 MHz. Sets `BOARD_HSE_HZ` | Known |
| CAN transceiver | `CSC1040`, one only, SOIC-8 | Looks like a TJA1040 dual-wire transceiver | Inferred |
| Regulator | `7550-1` | 5 V, most likely for the transceiver | Inferred |
| Regulator | `7533-1` | 3.3 V, for the MCU | Inferred |
| Capacitors | 47 µF 16 V, three | Supply filtering | Known |
| Connector | 16-pin, 2 × 8 | Harness | Known |
| Small transistors | About eight on the back | Likely output drivers and level shifting | Inferred |

**What follows from this:**

- **There is one dual-wire transceiver and no single-wire part.** So this box listens to one dual-wire bus, almost
  certainly MS-CAN, and cannot read the single-wire LS bus. Anything only on the LS bus is out of reach for this hardware.
- **The transceiver's pin 8 must be driven by the firmware.** On a TJA1040, pin 8 (STB) has an internal pull-up that selects
  standby, so the transceiver receives nothing until the MCU drives that pin low. No CSC1040 datasheet could be found, so
  this is by analogy. PB12 is very likely this pin: see [the pin table](#discrete-outputs).
- **The transceiver runs from 5 V, so powering only the 3.3 V pad leaves it off.** That is fine for programming, but CAN will
  not work in that state.
- **Standby supports sleep.** On a TJA1040, a bus wake-up still shows on RXD during standby, which is what this firmware's
  sleep relies on.

TJA1040 pins for reference: 1 TXD, 2 GND, 3 VCC, 4 RXD, 5 SPLIT, 6 CANL, 7 CANH, 8 STB
([datasheet](https://www.nxp.com/docs/en/data-sheet/TJA1040.pdf)).

**What the label probably means (Inferred).** A published stock Hiworld version string reads
`H1H2PA123A-240717` for a Peugeot/Citroën box. That suggests `H1H2` is the product family,
`OP` means Opel where `PA` means PSA, and the last field is a build date.

**Box variants (Reported).** Listings sell OP01.20 and OP02.20 for the Astra H, Zafira B,
Vectra C, Antara, Corsa D and Meriva A. A forum thread reports an Astra H install failing
because of a wrong variant.

## The MCU

The `MH2103C CCT6` marking matches the Megahunt (兆讯) MH2103 family, sold as a replacement for the
STM32F103. Rebranded relatives include AIR32F103 and MH32F103.

| Property | STM32F103CC | MH2103 family | Grade |
|---|---|---|---|
| Core | Cortex-M3 | Cortex-M3 | Reported |
| Top speed | 72 MHz | 216 MHz | Reported |
| Flash | 256 KB | 256 KB for the "CC" size | Reported |
| RAM | 48 KB | 64 KB, some hidden behind a key | Reported |
| Package | LQFP48 | LQFP48 | Reported |
| CAN controllers | 1 | 1 | Reported |

### What this firmware assumes about the clone

It deliberately uses the chip as if it were a plain STM32F103CC:

- **72 MHz.** Faster modes are unnecessary and poorly documented.
- **48 KB of RAM,** ignoring anything hidden.
- **ST's register layout.** Checked against the vendor header of a sibling part, the 2514F062:
  118 addresses, bit masks, IRQ numbers and struct layouts all match. That is strong evidence
  but not proof for your exact die. The check was a one-off and is not part of the repository.

### Open questions about the clone (Unknown)

- **OpenOCD's flash algorithm.** Its `program` command fails on this chip with `Error setting register xpsr`, both on the bench and in
  the car. Writing the flash registers directly with `tools/make_raw_flash.py` works every time.
- **Stop-mode wake-up from CAN RX.** The firmware relies on it. Only a software-triggered wake has been tried, on the bench
  (`captures/wake_test.log`). A real wake in the car is [still to test](08-future-improvements.md#1-check-first).

**One clone behaviour is now known:** after a CAN FIFO release, the frame count can still be stale, so an interrupt handler that doesn't
wait for the release reads every frame twice. See `CAN1_RX0_IRQHandler` in `hal_can.c`. Whether a genuine STM32 does this wasn't tested.

A related clone is reported to have a broken timer compare channel. This firmware uses no
timer peripherals.

## One CAN controller means one bus (Inferred)

The Astra H has three buses. An F103-class chip has one CAN controller, so this box can
normally listen to only one of them at a time. The radio connector carries the dual-wire
medium-speed bus, so that is the expected choice.

This limits what the box can ever see. See
[02-astra-h-can.md](02-astra-h-can.md#doors-and-the-roof).

The board photo supports this: it has a single dual-wire transceiver. `tools/decode_probe.py`
confirms the bus from the stock firmware's own bit timing.

## Discrete outputs

The box generates these signals from CAN, for the head unit. Found by driving each pin and watching the car.

| Pin | Job | How it was found |
|---|---|---|
| PB5 | **ACC**: starts the head unit | Driven high in the car: the head unit started |
| PB6 | **Reverse camera**, high in reverse | Blink test: the camera came and went on this pin's 8 s cycle. Then confirmed working from CAN |
| PC15 | **Illumination**, high with the lights on | Blink test: the head unit's lights state followed this pin's 16 s cycle. Then confirmed working from CAN |
| PB12 | Very likely the transceiver's **STB** | CAN reception nearly stopped while it was high. Kept low |
| PB4 | **Unknown**, possibly park | Nothing visible in the blink test. Kept low |

These pins were found with a test firmware that blinked PB4, PB6 and PC15 at different speeds. It was removed once they were known, and is in the git history up to commit `647ebf2`.

**The serial link needs no enable pin.** With a serial test firmware running (also removed), 320 edges a second appeared at the harness pin, which is exactly what 10 of its
frames should make.

## Measured from the stock firmware

Read from the running box over SWD with an ST-Link on 2026-11-05, powered from the 3.3 V pad only, before it was erased.
These are **Measured**, for this one box. Read protection is now off, and the stock firmware is gone.

| Item | Value | Register |
|---|---|---|
| Chip | Cortex-M3 r2p0, device ID `0x414` (high density), 256 KB | `IDCODE` `0x10010414` |
| Read protection | **On.** The stock firmware cannot be backed up | `FLASH_OBR` `0x03FFFC3E` |
| Watchdog, Stop options | Software watchdog, no reset on Stop | `FLASH_OBR` |
| Bootloader | None visible: the running vector table is at the start of flash | `SCB_VTOR` `0x08000000` |
| Clock | 16 MHz / 2 × 9 = 72 MHz, APB1 and APB2 both 18 MHz | `RCC_CFGR` `0x001F2D0A` |
| CAN pins | RX PB8, TX PB9 (remap 2) | `AFIO_MAPR` `0x00004000` |
| CAN bitrate | 18 MHz / 21 / 9 quanta = **95.238 kbit/s: MS-CAN** | `CAN_BTR` `0x00330014` |
| CAN mode | Normal, so the stock box can transmit | `CAN_BTR` |
| Head-unit UART | USART2 on TX PA2, RX PA3, 38400 baud (actual 38380) | `USART2_BRR` `0x000001D5` |
| Plain outputs | PB4, PB5, PB6, PB12, PC15, all low when read | `GPIOB`, `GPIOC` |

The exact bitrate match also confirms the crystal reading and the MS-CAN bus.

## Pinouts of other boxes

The following come from **other** boxes, and don't apply to this one. They're hints for porting to another box.

| Signal | Other boards | Source |
|---|---|---|
| CAN RX, TX | PA11, PA12 | Volvo OD2 and generic F103 |
| CAN transceiver standby | PB6 | Volvo OD2, canbox-core |
| Head-unit UART | USART1 on PA9, PA10 | Volvo OD2, generic F103 |
| Head-unit UART | USART2 | A Hiworld STM32F105 box |
| Reverse | PB5 | Volvo OD2, canbox-core |
| Park brake | PB8 | Volvo OD2, canbox-core |
| ACC | PB9 | Volvo OD2, canbox-core |
| Illumination | PC13 | Volvo OD2 |
| Rear, park, ACC, illumination | PA13, PA12, PA8, PA9 | smartgauges `vw_nc03`, a NUC131 board |

For the real values on another box, run the probe in
[06-reverse-engineering-procedure.md](06-reverse-engineering-procedure.md).

## Updating

This firmware runs from `0x08000000` and replaces everything. **Updates from the head unit don't work**, so SWD is the only way to update the box.

A Hiworld STM32F105 box is reported to keep an update bootloader at `0x08000000`–`0x08006FFF`. This box had none: the stock vector
table was at the start of flash.
