/*
 * Head-unit protocol of the working Raise box (G-RZ-OP55, SW V000.21), as logged by the
 * head unit's own Protocol Print screen, set to RZC -> Opel -> Astra H -> 2008-2010.
 * Frames are 2E cmd len data checksum, where checksum = (cmd + len + data) ^ 0xFF.
 * See docs/03-head-unit-protocols.md.
 *
 * Copied from the logs: the 0xFF answer to each valid frame, the identification answer to
 * 0x81, and the key frames. Text the head unit sends for the car's display (0xC0) is
 * acknowledged but not shown yet.
 *
 * Not from the Raise box: outside temperature (0x03) and steering angle (0x26). Their
 * layouts come from a decompiled head-unit source for the GM RZC family, whose key table
 * matches this car's. Temperature and the guide lines were seen working on this head unit.
 * Speed (0x0B, 2E 0B 02 high low checksum, in 1/16 km/h) was sent until 2026-11-15 and
 * removed: this head unit showed nothing for it.
 */
#ifndef RAISE_H
#define RAISE_H

#include <stddef.h>
#include <stdint.h>

#include "headunit.h"

#define RAISE_KEY_FRAME_SIZE 6u
#define RAISE_MAX_DATA 32u
#define RAISE_FRAME_OVERHEAD 4u

#define RAISE_KEY_RELEASED 0x00u
#define RAISE_KEY_PRESSED  0x01u
#define RAISE_KEY_HELD     0x02u

#define RAISE_OUTSIDE_TEMP_FRAME_SIZE 11u
#define RAISE_OUTSIDE_TEMP_MIN_C (-16)
#define RAISE_OUTSIDE_TEMP_MAX_C 239 /* 0xEF: from 0xF0 up the head unit reads negative */

/* Steering angle for the reverse guide lines, in 1/16 degree. Layout from the GM RZC
 * source: 2E 26 02 low high checksum, signed, positive means right. The head unit's lines
 * follow it, but the unit and direction have not been checked against a real wheel: no
 * message on the bus this box reaches carries the angle. */
#define RAISE_STEERING_FRAME_SIZE 6u
#define RAISE_STEERING_SWEEP_LIMIT_SIXTEENTHS (540 * 16)

extern const headunit_protocol_t raise_protocol;

size_t raise_build_steering_frame(int16_t sixteenths, uint8_t *out, size_t out_size);

/* TEST ONLY, never while driving. While in reverse, sweep the angle left and right instead
 * of using the car's value, to show whether the head unit's guide lines respond. Enabled by
 * BOARD_STEERING_SWEEP_TEST. */
void raise_set_steering_sweep_test(bool enabled);

/* TEST ONLY. The left lower button sends a different key code on each press, to explore what
 * the head unit does with each. Enabled by BOARD_KEY_SCAN_TEST. */
void raise_set_key_scan_test(bool enabled);

/* Send the left scroll wheel to the head unit as keys 09 (up) and 08 (down). Off unless
 * enabled, by BOARD_LEFT_SCROLL_KEYS. The wheel still drives the car's own menu either way. */
void raise_set_left_scroll_keys(bool enabled);

/* Send the engine (coolant) temperature in the head unit's outside temperature field,
 * instead of the outside temperature. Enabled by BOARD_HU_TEMP_IS_COOLANT. */
void raise_set_temp_shows_coolant(bool enabled);

/* Build the frame carrying the outside temperature, from tenths of a degree C.
 * Returns its size, or 0 if out is too small. */
size_t raise_build_outside_temp_frame(int16_t tenths_c, uint8_t *out, size_t out_size);

/* Build a frame. Returns its size, or 0 if it does not fit. */
size_t raise_build_frame(uint8_t cmd, const uint8_t *data, uint8_t len, uint8_t *out, size_t out_size);

/* Build a key frame with one of the RAISE_KEY_ states. Returns its size, or 0. */
size_t raise_build_key_frame(uint8_t code, uint8_t status, uint8_t *out, size_t out_size);

#endif /* RAISE_H */
