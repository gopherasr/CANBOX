/*
 * Board description: Hiworld OP01.20 (label H1H2OP013A 24106). The PCB is marked
 * "Hiworld--VW V02.36", with an MH2103C CCT6 MCU, a 16 MHz crystal and a CSC1040
 * CAN transceiver.
 *
 * The clock, CAN and UART settings below were read from the running stock
 * firmware over SWD on 2026-11-05 (docs/01-hardware.md has the register values).
 * The plain outputs were identified later, in the car.
 */
#ifndef BOARD_H
#define BOARD_H

#include "astra_h.h"

#define BOARD_PINOUT_VERIFIED 1

/* Pin encoding: BOARD_PIN('A', 11) means PA11. No casts: the port tests these
 * values in #if directives. */
#define BOARD_PIN(port, number) ((((port) - 'A') << 4) | (number))
#define BOARD_PIN_NONE 0xFF

/* ---- Clock --------------------------------------------------------------- */
/* Crystal marked "16.000M". The stock PLL (HSE / 2 * 9 = 72 MHz) agrees. */
#define BOARD_HSE_HZ 16000000u

/* ---- CAN ----------------------------------------------------------------- */
/* Which bus the box is wired to. The F103 has one CAN controller, so one bus. */
#define BOARD_VEHICLE_DECODER astra_h_ms_decoder

/*
 * YOUR STARTUP MESSAGE ON THE CAR'S DISPLAY, sent once each time the key is turned on.
 * Change the text here: plain ASCII, up to 8 characters, which is the room in the
 * message copied from the Raise box.
 *
 * It is the only thing the box transmits on the car's bus. To transmit nothing at all,
 * delete this line. Do not switch to listen-only mode: see BOARD_CAN_LISTEN_ONLY below.
 */
#define BOARD_DISPLAY_TEXT "GopheRAS"

/* The head unit's "outside temperature" shows the engine temperature instead, so it can
 * be watched at all times. Delete this line to get the outside temperature back. */
#define BOARD_HU_TEMP_IS_COOLANT 1

/* Uncommented, the left scroll wheel also scrolls on the head unit (keys 09 and 08). Off
 * since 2026-11-20 as not needed. The wheel still drives the car's own menu either way.
 * #define BOARD_LEFT_SCROLL_KEYS 1
 */

/* For testing only: uncommented, the left lower steering wheel button sends a different
 * key code on each press. On 2026-11-06, codes 0A to 30 gave no voice assistant on the
 * head unit's RZC -> Opel -> Astra H setting.
 * #define BOARD_KEY_SCAN_TEST 1
 */

/* For testing only, never while driving: uncommented, this sweeps the steering angle sent
 * to the head unit in reverse, whatever the wheel does. The head unit's guide lines were
 * seen to follow it on 2026-11-06. The car's real angle is not known yet.
 * #define BOARD_STEERING_SWEEP_TEST 1
 */

/* 0 = normal: acknowledges frames like any other node. Keep it at 0 in this car.
 * With 1 (silent), only one repeating frame was seen on the real car, so the
 * firmware would miss almost everything: see capture_main.c. */
#define BOARD_CAN_LISTEN_ONLY 0

/* From the stock firmware: AFIO remap 2. */
#define BOARD_CAN_RX_PIN   BOARD_PIN('B', 8)
#define BOARD_CAN_TX_PIN   BOARD_PIN('B', 9)
#define BOARD_CAN_REMAP    2 /* 0 = PA11/PA12, 2 = PB8/PB9 */

/* The CSC1040 looks like a TJA1040, whose pin 8 (STB) pulls itself high, which
 * means standby: no CAN reception until the MCU drives it low. PB12 is very likely
 * that pin, as reception nearly stopped while it was high, but it hasn't been traced,
 * so it stays unassigned and BOARD_INIT_LOW_PINS below covers it. It also needs no
 * handling for sleep: the sleep path runs straight after a reset, when the pin floats
 * and the pull-up selects standby. */
#define BOARD_CAN_STANDBY_PIN         BOARD_PIN_NONE
#define BOARD_CAN_STANDBY_ACTIVE_HIGH 1

/* All five plain outputs the stock firmware configures, and the level it held
 * them at when probed. One should be STB. Driving all five low at boot lets CAN
 * receive without guessing which one, and matches a state stock itself uses. */
#define BOARD_INIT_LOW_PINS { \
    BOARD_PIN('B', 4), BOARD_PIN('B', 5), BOARD_PIN('B', 6), \
    BOARD_PIN('B', 12), BOARD_PIN('C', 15) }

/* Held low while the box sleeps, so the head unit's ACC, camera and lights inputs stay
 * off. PB12 is left out on purpose: floating, the transceiver's own pull-up puts it in
 * standby, where it still passes a bus wake-up to the MCU. */
#define BOARD_SLEEP_LOW_PINS { \
    BOARD_PIN('B', 4), BOARD_PIN('B', 5), BOARD_PIN('B', 6), BOARD_PIN('C', 15) }

/* Pins switched to analog mode for sleep, one bit per pin. Analog mode turns the input
 * Schmitt trigger off, "providing zero consumption" (RM0008 9.1.10), while a digital
 * input left floating can sit between levels or toggle on noise and draw current. ST's
 * own Stop-mode figures are measured this way (AN2629). These are exactly the pins the
 * stock firmware kept in analog mode (captures/probe.log, 2026-11-05), so it is known to
 * be safe on this board. Every pin it used stays as it is: the UART (PA2, PA3), SWD
 * (PA13, PA14), CAN (PB8, PB9), the outputs (PB4-6, PB12, PC15) and PC14. The CAN RX pin
 * can never be analog: it has to see the wake-up edge. */
#define BOARD_SLEEP_ANALOG_A 0x9FF3u
#define BOARD_SLEEP_ANALOG_B 0xEC8Fu
#define BOARD_SLEEP_ANALOG_C 0x3FFFu

/* ---- UART to the head unit ------------------------------------------------ */
/* 1 = USART1 (PA9/PA10), 2 = USART2 (PA2/PA3), 3 = USART3 (PB10/PB11).
 * From the stock firmware: USART2 at 38400 baud. */
#define BOARD_UART_INSTANCE 2
#define BOARD_UART_REMAP    0 /* 1 = USART1 on PB6/PB7 */

/* ---- Discrete outputs ----------------------------------------------------- */
/* ACC was found in the car on 2026-11-05: driving PB5 high starts the head unit.
 * A pin-blink test firmware (since removed) on 2026-11-06 showed the head unit's lights state following
 * PC15 and its reverse camera following PB6's timing. PB4 has no known job. */
#define BOARD_OUT_ACC_PIN      BOARD_PIN('B', 5)
#define BOARD_OUT_ILLUM_PIN    BOARD_PIN('C', 15)
#define BOARD_OUT_REVERSE_PIN  BOARD_PIN('B', 6)
#define BOARD_OUT_PARK_PIN     BOARD_PIN_NONE
#define BOARD_OUT_ACTIVE_HIGH  1

/* ---- Power ---------------------------------------------------------------- */
/* Keep at 1 unless the bring-up checklist shows a wake-up problem: at 0 the box
 * stays awake on the permanent +12 V feed and will drain the car's battery. */
#define BOARD_SLEEP_ENABLED 1

#if !BOARD_PINOUT_VERIFIED && !defined(BOARD_ALLOW_UNVERIFIED_PINOUT)
#error "board.h pins are unverified. Run the probe in docs/06, update board.h, then set BOARD_PINOUT_VERIFIED to 1. (Compile-only check: make UNVERIFIED=1)"
#endif

#endif /* BOARD_H */
