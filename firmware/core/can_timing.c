#include "can_timing.h"

#define TQ_MIN 8u
#define TQ_MAX 21u /* with TSEG1 capped at 16, more quanta pull the sample point below 80 % */
#define PRESCALER_MAX 1024u
#define MAX_ERROR_PERMILLE 5u /* 0.5 % */

static uint32_t abs_diff(uint32_t a, uint32_t b)
{
    return a > b ? a - b : b - a;
}

bool can_timing_calc(uint32_t clock_hz, uint32_t bitrate, can_timing_t *out)
{
    uint32_t best_error = UINT32_MAX;
    bool found = false;

    if (bitrate == 0u || clock_hz == 0u) {
        return false;
    }

    /* Ascending quanta with <=: among equally accurate options the most quanta
     * per bit wins. */
    for (uint32_t tq = TQ_MIN; tq <= TQ_MAX; tq++) {
        uint32_t denominator = bitrate * tq;
        uint32_t prescaler = (clock_hz + denominator / 2u) / denominator;

        if (prescaler == 0u || prescaler > PRESCALER_MAX) {
            continue;
        }

        uint32_t actual = clock_hz / (prescaler * tq);
        uint32_t error = abs_diff(actual, bitrate);

        if (error <= best_error) {
            /* Sample point at 80 %, rounded. Sync is 1 quantum, so
             * TSEG1 = sample_position - 1 and TSEG2 takes the rest. */
            uint32_t tseg1 = (tq * 8u + 5u) / 10u - 1u;
            if (tseg1 > 16u) {
                tseg1 = 16u;
            }
            uint32_t tseg2 = tq - 1u - tseg1;
            if (tseg2 < 1u || tseg2 > 8u) {
                continue;
            }

            best_error = error;
            out->prescaler = (uint16_t)prescaler;
            out->tseg1 = (uint8_t)tseg1;
            out->tseg2 = (uint8_t)tseg2;
            /* A generous SJW tolerates a resonator-grade clock on a bus we
             * only listen to. It can never exceed TSEG2. */
            out->sjw = (uint8_t)(tseg2 < 3u ? tseg2 : 3u);
            found = true;
        }
    }

    if (!found) {
        return false;
    }
    /* 64-bit not needed: best_error is below bitrate, and bitrate is at most
     * 1 Mbit/s, so the product fits in 32 bits. */
    return best_error * 1000u <= bitrate * MAX_ERROR_PERMILLE;
}

uint32_t can_timing_bitrate(uint32_t clock_hz, const can_timing_t *timing)
{
    uint32_t tq = 1u + timing->tseg1 + timing->tseg2;
    return clock_hz / ((uint32_t)timing->prescaler * tq);
}

uint32_t can_timing_sample_permille(const can_timing_t *timing)
{
    uint32_t tq = 1u + timing->tseg1 + timing->tseg2;
    return (1000u * (1u + timing->tseg1)) / tq;
}
