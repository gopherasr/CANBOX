/*
 * Hiworld ("WC") serial framing, as used on the UART between box and head unit:
 *
 *     5A A5 <len> <cmd> <payload: len bytes> <checksum>
 *
 * checksum = (len + cmd + sum(payload) - 1) & 0xFF
 *
 * See docs/03-head-unit-protocols.md.
 */
#ifndef HIWORLD_FRAME_H
#define HIWORLD_FRAME_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define HIWORLD_SYNC_1 0x5Au
#define HIWORLD_SYNC_2 0xA5u
#define HIWORLD_FRAME_OVERHEAD 5u
#define HIWORLD_MAX_PAYLOAD 64u

uint8_t hiworld_checksum(uint8_t cmd, const uint8_t *payload, uint8_t len);

/* Build a complete frame. Returns its total length, or 0 if it does not fit. */
size_t hiworld_build(uint8_t cmd, const uint8_t *payload, uint8_t len, uint8_t *out,
                     size_t out_size);

typedef struct {
    uint8_t state;
    uint8_t len;
    uint16_t index; /* wider than len: the skip path counts up to len + 1 */
    uint8_t cmd;
    uint8_t payload[HIWORLD_MAX_PAYLOAD];
    uint32_t bad_checksums;
    uint32_t oversize_frames;
} hiworld_parser_t;

void hiworld_parser_init(hiworld_parser_t *parser);

/* Feed one byte. Returns true when a complete, valid frame is available in
 * parser->cmd, parser->payload and parser->len. Valid until the next call. */
bool hiworld_parser_feed(hiworld_parser_t *parser, uint8_t byte);

#endif /* HIWORLD_FRAME_H */
