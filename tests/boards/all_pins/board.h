/*
 * Compile-check board: every optional pin assigned, CAN remapped, 16 MHz
 * crystal and USART1 remapped. Not real hardware. It exercises the port's conditional
 * paths, which the shipped board config (with its pins unassigned) would hide.
 */
#ifndef BOARD_H
#define BOARD_H

#include "astra_h.h"

#define BOARD_PINOUT_VERIFIED 1

#define BOARD_PIN(port, number) ((((port) - 'A') << 4) | (number))
#define BOARD_PIN_NONE 0xFF

#define BOARD_HSE_HZ 16000000u

#define BOARD_VEHICLE_DECODER astra_h_ls_decoder
#define BOARD_CAN_LISTEN_ONLY 0

#define BOARD_CAN_RX_PIN   BOARD_PIN('B', 8)
#define BOARD_CAN_TX_PIN   BOARD_PIN('B', 9)
#define BOARD_CAN_REMAP    2

#define BOARD_CAN_STANDBY_PIN         BOARD_PIN('B', 6)
#define BOARD_CAN_STANDBY_ACTIVE_HIGH 1

#define BOARD_UART_INSTANCE 1
#define BOARD_UART_REMAP    1

#define BOARD_OUT_ACC_PIN      BOARD_PIN('B', 12)
#define BOARD_OUT_ILLUM_PIN    BOARD_PIN('C', 13)
#define BOARD_OUT_REVERSE_PIN  BOARD_PIN('B', 5)
#define BOARD_OUT_PARK_PIN     BOARD_PIN('B', 7)
#define BOARD_OUT_ACTIVE_HIGH  0

#define BOARD_SLEEP_ENABLED 1

#endif /* BOARD_H */
