#include "hiworld_frame.h"

enum {
    PARSE_SYNC_1 = 0,
    PARSE_SYNC_2,
    PARSE_LEN,
    PARSE_CMD,
    PARSE_PAYLOAD,
    PARSE_CHECKSUM,
    PARSE_SKIP /* discarding an oversize frame we still have to step over */
};

uint8_t hiworld_checksum(uint8_t cmd, const uint8_t *payload, uint8_t len)
{
    uint8_t sum = (uint8_t)(len + cmd);
    for (uint8_t i = 0u; i < len; i++) {
        sum = (uint8_t)(sum + payload[i]);
    }
    return (uint8_t)(sum - 1u);
}

size_t hiworld_build(uint8_t cmd, const uint8_t *payload, uint8_t len, uint8_t *out,
                     size_t out_size)
{
    size_t total = (size_t)len + HIWORLD_FRAME_OVERHEAD;
    if (total > out_size) {
        return 0u;
    }
    out[0] = HIWORLD_SYNC_1;
    out[1] = HIWORLD_SYNC_2;
    out[2] = len;
    out[3] = cmd;
    for (uint8_t i = 0u; i < len; i++) {
        out[4u + i] = payload[i];
    }
    out[4u + len] = hiworld_checksum(cmd, payload, len);
    return total;
}

void hiworld_parser_init(hiworld_parser_t *parser)
{
    parser->state = PARSE_SYNC_1;
    parser->len = 0u;
    parser->index = 0u;
    parser->cmd = 0u;
    parser->bad_checksums = 0u;
    parser->oversize_frames = 0u;
}

bool hiworld_parser_feed(hiworld_parser_t *parser, uint8_t byte)
{
    switch (parser->state) {
    case PARSE_SYNC_1:
        if (byte == HIWORLD_SYNC_1) {
            parser->state = PARSE_SYNC_2;
        }
        break;

    case PARSE_SYNC_2:
        if (byte == HIWORLD_SYNC_2) {
            parser->state = PARSE_LEN;
        } else if (byte != HIWORLD_SYNC_1) { /* 5A 5A A5 is still a valid start */
            parser->state = PARSE_SYNC_1;
        }
        break;

    case PARSE_LEN:
        parser->len = byte;
        parser->index = 0u;
        parser->state = PARSE_CMD;
        break;

    case PARSE_CMD:
        parser->cmd = byte;
        if (parser->len > HIWORLD_MAX_PAYLOAD) {
            parser->oversize_frames++;
            parser->state = PARSE_SKIP;
        } else {
            parser->state = parser->len == 0u ? PARSE_CHECKSUM : PARSE_PAYLOAD;
        }
        break;

    case PARSE_PAYLOAD:
        parser->payload[parser->index++] = byte;
        if (parser->index == parser->len) {
            parser->state = PARSE_CHECKSUM;
        }
        break;

    case PARSE_CHECKSUM:
        parser->state = PARSE_SYNC_1;
        if (byte == hiworld_checksum(parser->cmd, parser->payload, parser->len)) {
            return true;
        }
        parser->bad_checksums++;
        break;

    case PARSE_SKIP:
        /* Consume the payload plus the checksum byte of an oversize frame, so a
         * 5A inside its payload cannot be mistaken for a new frame. */
        parser->index++;
        if (parser->index > parser->len) {
            parser->state = PARSE_SYNC_1;
        }
        break;

    default:
        parser->state = PARSE_SYNC_1;
        break;
    }
    return false;
}
