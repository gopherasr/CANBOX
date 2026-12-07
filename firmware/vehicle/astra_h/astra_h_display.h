/*
 * Shows a text message on the Astra H's factory display (a BID on this car), in the same
 * way the factory radio does: ISO 15765-2 multi-frame messages on MS-CAN, sent
 * on ID 0x6C1 with the display's flow control coming back on 0x2C1.
 * See docs/02-astra-h-can.md.
 *
 * This is the only code in the firmware that transmits on the car's bus. It only
 * sends to the display, plus 0x691 in the Raise format. It is deliberately timid:
 *   - it only transmits while the bus is awake and the car reports the key on; when
 *     either stops, it drops whatever it has not sent yet
 *   - it stops for good if another node, such as a factory radio, sends on 0x6C1
 *   - it stops for good after repeated failures, rather than retry forever
 */
#ifndef ASTRA_H_DISPLAY_H
#define ASTRA_H_DISPLAY_H

#include <stddef.h>
#include <stdint.h>

#include "vehicle.h"

#define ASTRA_H_DISPLAY_MAX_TEXT 32u

typedef struct {
    uint8_t     id;   /* display line: 0x10 title, 0x11 album, 0x12 artist */
    const char *text; /* ASCII; anything else is replaced by '?' */
} astra_h_display_field_t;

/* Build a message body (everything after the ISO 15765-2 length byte). Returns
 * its length, or 0 if it does not fit. */
size_t astra_h_display_build(const astra_h_display_field_t *fields, size_t field_count,
                             uint8_t command, uint8_t message_type,
                             uint8_t *out, size_t out_size);

/* Build the complete "one centered line of text" message. Returns its length, or
 * 0 if the text is empty or longer than ASTRA_H_DISPLAY_MAX_TEXT. */
size_t astra_h_display_build_text(const char *text, uint8_t *out, size_t out_size);

/* Returns the output that keeps text on the display. Text must stay valid. */
const vehicle_output_t *astra_h_display_output(const char *text);

/* Like astra_h_display_output, but sends exactly what the working Raise box sends,
 * with only its word replaced, plus its periodic 0x691 frame. Text must stay valid.
 * THIS IS THE ONE THAT WORKS on this car's BID; the other outputs here showed nothing. */
#define ASTRA_H_DISPLAY_RAISE_MAX_TEXT 8u
const vehicle_output_t *astra_h_display_output_raise(const char *text);

/* The same, as a startup message: sent once after each key-on, then nothing more is
 * transmitted, the 0x691 frame included, until the key has been off and comes on again. */
const vehicle_output_t *astra_h_display_output_raise_startup(const char *text);

/* Build the Raise box's message. Returns its size including the three unused bytes
 * in its last frame, or 0 if the text is empty, too long or does not fit. */
size_t astra_h_display_build_raise(const char *text, uint8_t *out, size_t out_size);

/* Like astra_h_display_output, but rotates through message formats on each send,
 * ending the text in 1, 2 and so on, to find which the display shows. */
#define ASTRA_H_DISPLAY_VARIANTS 5u
const vehicle_output_t *astra_h_display_output_experiment(const char *text);

/* Build one experiment variant, 0 to ASTRA_H_DISPLAY_VARIANTS - 1. Returns its
 * length, or 0 if it does not fit. */
size_t astra_h_display_build_variant(unsigned variant, const char *text, uint8_t *out, size_t out_size);

/* How much higher than the real length the variant's length byte is. */
size_t astra_h_display_variant_length_extra(unsigned variant);

/* Counters read over SWD by tools/car_monitor.py. */
typedef struct {
    uint32_t attempts;       /* first frames sent */
    uint32_t flow_replies;   /* flow-control frames received from the display */
    uint32_t completed;      /* whole messages sent */
    uint32_t failures;       /* attempts that timed out or were refused */
    uint32_t other_sender;   /* another node was seen sending to the display */
    uint32_t stopped;        /* gave up until the next power-up */
} astra_h_display_diag_t;

extern volatile astra_h_display_diag_t g_display_diag;

/* True once it has stopped for good, for tests and debugging. */
bool astra_h_display_stopped(void);

#endif /* ASTRA_H_DISPLAY_H */
