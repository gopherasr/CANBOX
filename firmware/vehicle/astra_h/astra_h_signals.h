/*
 * Signals that NO public source documents for the Astra H: door-ajar switches
 * and the TwinTop roof.
 *
 * They are deliberately data, not code. Capture them with the sniffer build and
 * tools/can_diff.py (docs/06-reverse-engineering-procedure.md), then fill in the
 * table in astra_h_signals.c. No other source file needs to change.
 *
 * Until a signal is mapped the firmware reports it as unavailable; it never
 * invents a value, and no door frame is sent to the head unit.
 */
#ifndef ASTRA_H_SIGNALS_H
#define ASTRA_H_SIGNALS_H

#include <stdbool.h>
#include <stdint.h>

typedef struct {
    uint16_t can_id;      /* 0 means "not mapped yet" */
    uint8_t  byte_index;  /* 0-based */
    uint8_t  mask;
    bool     active_low;  /* signal is active when the masked bits are all zero */
} astra_h_bit_signal_t;

typedef struct {
    astra_h_bit_signal_t door_front_left;
    astra_h_bit_signal_t door_front_right;
    astra_h_bit_signal_t boot;
    astra_h_bit_signal_t bonnet;
    astra_h_bit_signal_t roof_open;
} astra_h_signal_map_t;

extern const astra_h_signal_map_t astra_h_signal_map;

/* The bit mask in 0x4E8 byte 6 that means reverse. Published notes are
 * ambiguous; see docs/02-astra-h-can.md. Verify on the car, then adjust. */
#define ASTRA_H_REVERSE_MASK 0x04u

#endif /* ASTRA_H_SIGNALS_H */
