/*
 * Simulated HAL for host tests: the test owns the clock and both wires.
 * It is also the smallest complete example of a port.
 */
#ifndef HAL_HOST_H
#define HAL_HOST_H

#include "hal.h"

void host_reset(void);
void host_advance_ms(uint32_t ms);

/* Stimulus */
void host_inject_can(uint32_t id, uint8_t dlc, const uint8_t *data);
void host_inject_uart(const uint8_t *data, size_t len);

/* Observation: everything the firmware wrote to the UART since the last clear. */
const uint8_t *host_uart_output(size_t *len);
void host_uart_output_clear(void);

/* Force hal_uart_write to report a full buffer. */
void host_uart_set_full(bool full);

bool host_output_state(hal_output_t output);
const hal_can_config_t *host_can_config(void);

/* Make hal_can_init fail, as it would on a wrong pin or missing transceiver. */
void host_can_set_init_result(bool success);
uint32_t host_can_init_calls(void);

/* Observation of what the firmware transmitted on CAN. */
size_t host_can_tx_count(void);
const can_frame_t *host_can_tx_frame(size_t index);
void host_can_tx_clear(void);
void host_can_tx_block(bool blocked);
/* Pretend the crystal failed. Lasts until host_reset(). */
void host_set_clock_degraded(bool degraded);
uint32_t host_can_tx_aborts(void);

#endif /* HAL_HOST_H */
