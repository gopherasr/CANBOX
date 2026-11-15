/*
 * Text formatting for the sniffer build. Output is compatible with Linux
 * `candump -l` logs, so SavvyCAN, can-utils and tools/can_diff.py can read it:
 *
 *     (000123.456) can0 206#019100
 */
#ifndef CANDUMP_FORMAT_H
#define CANDUMP_FORMAT_H

#include <stddef.h>

#include "hal.h"

/* Longest possible line: extended id, 8 data bytes, newline. */
#define CANDUMP_LINE_MAX 48u

/* Write one line into out (not NUL-terminated). Returns the line length,
 * or 0 if out_size is smaller than CANDUMP_LINE_MAX. */
size_t candump_format_frame(const can_frame_t *frame, char *out, size_t out_size);

#endif /* CANDUMP_FORMAT_H */
