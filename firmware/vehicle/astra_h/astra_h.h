/*
 * Opel/Vauxhall Astra H decoders. Evidence and confidence for every message is
 * in docs/02-astra-h-can.md.
 */
#ifndef ASTRA_H_H
#define ASTRA_H_H

#include "vehicle.h"

/* Exact bitrates. GM's "95 kbit/s" bus runs at 1 / 10.5 us. */
#define ASTRA_H_MS_CAN_BITRATE 95238u
#define ASTRA_H_LS_CAN_BITRATE 33333u

/* Dual-wire medium-speed bus: the bus present at the radio connector. */
extern const vehicle_decoder_t astra_h_ms_decoder;

/* Single-wire low-speed bus. Only reachable if the box has a single-wire
 * transceiver, which tools/decode_probe.py reveals from the stock CAN bitrate. */
extern const vehicle_decoder_t astra_h_ls_decoder;

#endif /* ASTRA_H_H */
