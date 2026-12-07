# Architecture and porting

## Layers

```
          car's CAN bus                            head unit UART
               |                                         ^
  +------------v-----------------------------------------+-----------+
  | ports/<mcu>/  registers, interrupts, startup, linker script       |  MCU specific
  | boards/<box>/ pin map, crystal, options                           |  board specific
  +------------+-----------------------------------------^------------+
               |            hal/hal.h                    |
  +------------v-----------------------------------------+------------+
  | app/    main loop, ACC and sleep policy                            |
  |   |                                                  ^             |
  |   v                                                  |             |
  | vehicle/<car>/ --> vehicle_state_t, key events --> protocol/<name> |  portable
  | core/   bit timing, log formatting                                 |
  +--------------------------------------------------------------------+
```

The rules, which keep the seams clean:

- Only `ports/` touches registers.
- `vehicle/` knows CAN frames but not the head unit.
- `protocol/` knows the serial protocol to the head unit but not the car.
- `app/` knows neither format. It moves data between the interfaces.

The whole firmware except `ports/stm32f103` compiles and runs on a PC, which is how it is tested.

## Data flow for a key press

1. A CAN interrupt copies the frame into the port's receive queue.
2. `app_step()` pops it and calls the decoder's `process_frame`.
3. `astra_h.c` turns `206#019100` into `VKEY_NEXT, pressed`.
4. `raise.c` queues the key, and paces it out as `2E 01 02 03 01 F8`.
5. `hal_uart_write` queues the frame whole, and a UART interrupt sends it.

## Design decisions

**Normal CAN mode, and only the display code transmits.** This car needs the box to acknowledge frames: in silent mode only one frame was ever
seen. So `BOARD_CAN_LISTEN_ONLY` is 0, which also means the box sends error frames and relies on the bit timing being right. `astra_h_display.c` is
the only caller of `hal_can_transmit`, and it stays quiet with the ignition off, the bus quiet, or another radio present.

**Serial protocol and outputs are separate.** Keys and car data go over serial. ACC, reverse and illumination are plain output pins, driven
in `update_outputs()` in `app.c`, whatever the protocol.

**Temporary tests are board options.** `BOARD_STEERING_SWEEP_TEST` and `BOARD_KEY_SCAN_TEST` are commented out in `board.h`, and leave no code running
in the normal build.

**Sleep by restarting.** `hal_power_sleep_until_can_activity()` never returns. The independent watchdog cannot be
stopped once started and keeps running in Stop mode, so it would reset the chip out of its sleep. A reset is the only thing
that stops it, so sleep records a
flag in RAM that survives reset, resets, and only then enters Stop. On wake-up the chip resets again and boots normally.
This has the further benefit that portable code has no "resume from sleep" path to get wrong.

**Silence over invention.** An unmapped signal reports nothing. The firmware does not claim that doors are closed when it
cannot know.

**Atomic UART writes.** `hal_uart_write` takes a whole frame or nothing, so a full buffer cannot produce half a frame,
which the head unit would misread.

**Stuck keys are designed out.** A lost release frame times out after 500 ms. The key queue refuses a press unless there is
room for it, its release, and the release of every key still held, and it drops the release of a refused press.

**A waking bus is not a key.** With the key off, unlocking the car wakes the bus before any ignition frame arrives. ACC only falls
back to "the bus is awake" after `APP_IGNITION_WAIT_MS` with no ignition frame at all, so that moment can't start the head unit.

**Transmit in order.** The CAN controller sends queued frames in request order (`TXFP`). Its default, by ID and then mailbox number,
could swap two waiting frames of one display message.

**A bad clock still runs.** If the crystal fails, the firmware falls back to the internal oscillator at half speed.
CAN accuracy suffers, but the serial link stays up and reports `clock=HSI` in the sniffer.

**Wait for the FIFO release.** On this clone the receive handler must wait for `RFOM` to clear after releasing a frame, or it reads every frame
twice. Buttons hid the bug, because a repeated press is ignored while held, but it doubled every volume step. The decoder also ignores an identical
wheel frame within 40 ms, as a safety net.

## The HAL contract

Defined in [`firmware/hal/hal.h`](../firmware/hal/hal.h).

| Function | Requirement |
|---|---|
| `hal_system_init` | Clocks and the 1 ms time base. Called first |
| `hal_time_ms` | Monotonic, wraps at 2³² |
| `hal_watchdog_start`, `_kick` | Timeout of at least 1 s |
| `hal_system_clock_degraded` | True when running on a fallback clock |
| `hal_can_init` | Accept all frames, honour `listen_only`, false on failure. May be called again |
| `hal_can_receive` | Non-blocking pop |
| `hal_can_transmit` | Non-blocking. False when listen-only |
| `hal_can_abort_transmit` | Cancel anything queued but not yet sent |
| `hal_can_get_stats` | Counters |
| `hal_uart_init` | 8N1 |
| `hal_uart_write` | Non-blocking, **all or nothing** |
| `hal_uart_read` | Non-blocking pop |
| `hal_uart_rx_lost` | Counter |
| `hal_outputs_init`, `hal_output_set` | Ignore outputs the board lacks |
| `hal_power_sleep_until_can_activity` | **Does not return.** Wakes on CAN by restarting |

## Porting to another MCU

The smallest complete example is `ports/host/hal_host.c`. `ports/stm32f103/` is the real one.

1. Create `firmware/ports/<mcu>/` and implement every function in `hal.h`.
2. Provide startup code and a linker script, named `linker.ld`.
3. Reuse `can_timing_calc()` if the controller has a prescaler, TSEG1 and TSEG2. Otherwise treat 95.238 kbit/s as the
   target. For a TWAI or SJA1000-style controller at 80 MHz, EHU32 uses prescaler 42, TSEG1 15, TSEG2 4, SJW 3.
4. Create `firmware/boards/<box>/board.h` with `BOARD_VEHICLE_DECODER`, `BOARD_CAN_LISTEN_ONLY` and `BOARD_SLEEP_ENABLED`.
   Other macros are private between a board and its port.
5. Build with `make PORT=<mcu> BOARD=<box>`. You will likely need a different `CROSS` prefix and CPU flags in the Makefile.
6. Check the requirements that are easy to miss:
   - The main loop must never block. The super-loop has only one thread.
   - Queues shared with interrupts need correct access for your core.
   - Keep your debug port enabled.
   - The watchdog must not be able to wake the sleep state.

For a chip with dual CAN, such as the STM32F105, one option is to read both MS and LS buses. Doors may need this.

## Adding a car

1. Create `firmware/vehicle/<car>/` and implement `vehicle_decoder_t`.
2. Report keys through the sink, and set `VEHICLE_HAS_*` bits only for what you actually decode.
3. Add its sources to `CORE_SRC` in the Makefile, and point `BOARD_VEHICLE_DECODER` at it.
4. Expire stale signals in `tick`. Use `astra_h.c` as a template.

## Adding a head-unit protocol

1. Create `firmware/protocol/<name>/` and implement `headunit_protocol_t`.
2. Add the sources to `CORE_SRC`.
3. Change `.headunit` in `firmware/app/main.c`.

`protocol/raise/` is the one in use, and a short example. Each car setting on a head unit can use its own commands, so **log the real traffic
first** with the head unit's Protocol Print screen and a working box. A frame format that looks right may still be ignored.

## Testing

| Command | What it covers |
|---|---|
| `make test` | Every portable module, plus integration tests that push CAN frames in and assert exact UART bytes |
| `make check-port` | Type-checks and links the port, including all conditional paths via `tests/boards/all_pins` |
| `py tools/test_tools.py` | The Python tools |

`make check-port` uses the host compiler, so its output cannot run on the target. It catches type errors and linker
script mistakes, and nothing about runtime behaviour. Testing the port itself requires a real chip.

## Build-time options

| Macro | Default | Meaning |
|---|---|---|
| `BOARD_DISPLAY_TEXT` | `GopheRAS` | Startup message, up to 8 characters, sent to the car's display once at each key-on. Remove it and the box sends no messages, though it still acknowledges frames |
| `BOARD_HU_TEMP_IS_COOLANT` | On | The head unit's outside temperature shows the engine temperature instead |
| `BOARD_STEERING_SWEEP_TEST` | Off | Sweeps the guide lines in reverse. Never while driving |
| `BOARD_LEFT_SCROLL_KEYS` | Off | The left scroll wheel also scrolls on the head unit |
| `BOARD_KEY_SCAN_TEST` | Off | Left lower button tries a new key code on each press |
| `APP_BUS_IDLE_SLEEP_MS` | 60000 | Silence before sleeping |
| `APP_ACC_OFF_DELAY_MS` | 5000 | ACC hold after ignition off |
| `APP_IGNITION_WAIT_MS` | 2000 | With no ignition frame at all, wait this long before a live bus counts as key on |
| `BOARD_SLEEP_LOW_PINS` | PB4, PB5, PB6, PC15 | Outputs held low while asleep |
| `BOARD_SLEEP_ANALOG_A/B/C` | Every pin stock left unused | Pins switched to analog mode while asleep, one bit per pin, to save current. Copy them from the stock firmware's probe. The CAN RX pin cannot be one: it wakes the chip |
| `APP_BUS_ACTIVE_WINDOW_MS` | 2000 | Bus counts as active for this long |
| `SNIFFER_BAUD` | 230400 | Sniffer output speed |
| `ASTRA_H_REVERSE_MASK` | `0x04` | In `astra_h_signals.h` |

## Resource use

Normal firmware on ARM: 7920 bytes of flash out of 256 KB, 4992 bytes of RAM out of 48 KB. The design has fixed buffers and no heap. Run `make size`
to check.
