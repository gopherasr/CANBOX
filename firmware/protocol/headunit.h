/*
 * Head-unit protocol interface. To support another protocol (Raise, Bagoo, ...)
 * add headunit/<protocol>/ implementing headunit_protocol_t. Nothing else
 * changes.
 */
#ifndef HEADUNIT_H
#define HEADUNIT_H

#include <stdbool.h>
#include <stdint.h>

#include "vehicle.h"

typedef struct {
    const char *name;
    uint32_t    uart_baud;

    void (*init)(void);

    /* Feed one byte received from the head unit. */
    void (*rx_byte)(uint8_t byte, uint32_t now_ms);

    /* Report a steering-wheel key change. The protocol queues and paces it. */
    void (*key_event)(vehicle_key_t key, bool pressed);

    /* Periodic work: handshake, heartbeat, queued frames, state refresh. */
    void (*tick)(const vehicle_state_t *state, uint32_t now_ms);
} headunit_protocol_t;

#endif /* HEADUNIT_H */
