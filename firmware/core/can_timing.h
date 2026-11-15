/*
 * CAN bit-timing calculation. Pure arithmetic with no hardware access, so it
 * is shared by any port with a prescaler + TSEG1/TSEG2 style controller and is
 * covered by the host tests.
 */
#ifndef CAN_TIMING_H
#define CAN_TIMING_H

#include <stdbool.h>
#include <stdint.h>

typedef struct {
    uint16_t prescaler; /* 1..1024 */
    uint8_t  tseg1;     /* 1..16 time quanta, including the propagation segment */
    uint8_t  tseg2;     /* 1..8 time quanta */
    uint8_t  sjw;       /* 1..4 time quanta */
} can_timing_t;

/*
 * Find the timing closest to bitrate at a sample point near 80 %, preferring
 * more time quanta per bit (finer resynchronisation).
 * Returns false if nothing lands within 0.5 % of the requested bitrate, which
 * would be too far off to receive reliably.
 */
bool can_timing_calc(uint32_t clock_hz, uint32_t bitrate, can_timing_t *out);

/* Actual bitrate that a timing produces. */
uint32_t can_timing_bitrate(uint32_t clock_hz, const can_timing_t *timing);

/* Sample point in tenths of a percent, e.g. 810 for 81.0 %. */
uint32_t can_timing_sample_permille(const can_timing_t *timing);

#endif /* CAN_TIMING_H */
