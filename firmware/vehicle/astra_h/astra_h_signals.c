#include "astra_h_signals.h"

/*
 * Fill these in from your own capture. Example, if opening the driver's door
 * sets bit 0x10 of byte 2 in frame 0x123:
 *
 *     .door_front_left = { .can_id = 0x123, .byte_index = 2, .mask = 0x10 },
 *
 * The TwinTop has two side doors, so there are no rear-door signals to find.
 */
const astra_h_signal_map_t astra_h_signal_map = {
    .door_front_left  = { 0 },
    .door_front_right = { 0 },
    .boot             = { 0 },
    .bonnet           = { 0 },
    .roof_open        = { 0 },
};
