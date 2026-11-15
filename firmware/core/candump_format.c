#include "candump_format.h"

/* Hand-rolled instead of snprintf: this must stay small, allocation-free and
 * fast enough to keep up with the bus on a target built without a libc. */

static const char HEX[] = "0123456789ABCDEF";

static char *put_decimal(char *p, uint32_t value, unsigned digits)
{
    for (unsigned i = digits; i > 0u; i--) {
        p[i - 1u] = (char)('0' + value % 10u);
        value /= 10u;
    }
    return p + digits;
}

static char *put_string(char *p, const char *s)
{
    while (*s != '\0') {
        *p++ = *s++;
    }
    return p;
}

size_t candump_format_frame(const can_frame_t *frame, char *out, size_t out_size)
{
    if (out_size < CANDUMP_LINE_MAX) {
        return 0u;
    }

    char *p = out;
    *p++ = '(';
    p = put_decimal(p, frame->timestamp_ms / 1000u, 6u);
    *p++ = '.';
    p = put_decimal(p, frame->timestamp_ms % 1000u, 3u);
    p = put_string(p, ") can0 ");

    unsigned id_digits = frame->extended ? 8u : 3u;
    for (unsigned i = id_digits; i > 0u; i--) {
        *p++ = HEX[(frame->id >> ((i - 1u) * 4u)) & 0xFu];
    }
    *p++ = '#';

    if (frame->rtr) {
        *p++ = 'R';
    } else {
        uint8_t dlc = frame->dlc > 8u ? 8u : frame->dlc;
        for (uint8_t i = 0u; i < dlc; i++) {
            *p++ = HEX[frame->data[i] >> 4];
            *p++ = HEX[frame->data[i] & 0xFu];
        }
    }
    *p++ = '\n';
    return (size_t)(p - out);
}
