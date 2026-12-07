/*
 * Raise head-unit protocol. See raise.h for where each part comes from, and
 * docs/03-head-unit-protocols.md for the frames.
 *
 * Nothing here blocks: raise_tick() runs on every main loop pass and sends what is due,
 * and raise_rx_byte() handles one incoming byte at a time.
 */
#include "raise.h"

#include <string.h>

#include "hal.h"

#define FRAME_START 0x2Eu
#define ACK 0xFFu

/* Box to head unit */
#define CMD_KEY     0x01u
#define CMD_AIR_CONDITIONING 0x03u
#define CMD_STEERING 0x26u
#define CMD_VERSION 0x7Fu

#define STEERING_PERIOD_MS 100u
#define SWEEP_HALF_PERIOD_MS 4000u

/* Head unit to box */
#define CMD_QUERY_VERSION 0x81u
#define CMD_REQUEST_INFO  0x90u

/*
 * The GM RZC head-unit source reads outside temperature from data byte 5 of 0x03, only
 * when bit 7 of byte 0 ("A/C on") is set, and it also reads byte 6, so 7 bytes are sent.
 * It treats 0xF0 to 0xFF as -16 to -1 and anything lower as positive, which is why
 * colder readings are limited to -16. It opens its A/C overlay when the frame changes.
 */
#define AC_DATA_SIZE 7u
#define AC_ON_BIT 0x80u
#define AC_OUTSIDE_TEMP_INDEX 5u
#define OUTSIDE_TEMP_MIN_CHANGE_TENTHS 10

#define KEY_SPACING_MS 40u   /* keeps knob pulses distinct on the far side */
#define KEY_HOLD_REPEAT_MS 100u /* how often the car repeats a held button */
#define RX_GAP_RESET_MS 100u /* a frame arrives in one burst */
#define KEY_QUEUE_SIZE 16u   /* power of two */

/* What the Raise box answered to 0x81, including its final zero byte. */
static const uint8_t VERSION[] = "G-OP-RZ-55-0002-B1";

/* As logged. The VKEY names come from the decoder and describe the physical buttons:
 * the head unit treats left upper (07) as mute and left lower (05) as phone. Getting Siri
 * from a button was tried on 2026-11-06 and given up: 06 (SWC_KEY_SPEECH in the GM RZC
 * source) and a scan of 0A to 30 did not start it. */
static const uint8_t KEY_CODES[VKEY_COUNT] = {
    [VKEY_VOL_UP]   = 0x01u,
    [VKEY_VOL_DOWN] = 0x02u,
    /* Right upper and lower. Sent as 03 and 04 until 2026-11-20, as read from the Raise
     * box's log, but in the car that made them work the wrong way round. */
    [VKEY_NEXT]     = 0x04u, /* right up */
    [VKEY_PREV]     = 0x03u, /* right down */
    [VKEY_SOURCE]   = 0x07u, /* left upper */
    [VKEY_MUTE]     = 0x05u, /* left lower: phone */
    /* Left scroll wheel. Which direction is which comes from the order of the presses
     * (up, then down), which the user was not certain of. Only sent when enabled with
     * raise_set_left_scroll_keys: off on this car since 2026-11-20. */
    [VKEY_SCROLL_UP]   = 0x09u,
    [VKEY_SCROLL_DOWN] = 0x08u,
};

typedef enum {
    RX_START = 0,
    RX_CMD,
    RX_LENGTH,
    RX_DATA,
    RX_CHECKSUM
} rx_state_t;

static struct {
    vehicle_key_event_t key_queue[KEY_QUEUE_SIZE];
    uint8_t  key_head;
    uint8_t  key_tail;
    uint16_t refused_keys;   /* one bit per key whose press was refused */
    uint8_t  releases_owed;  /* presses queued whose release has not arrived yet */
    bool     key_sent_once;
    uint32_t last_key_ms;
    vehicle_key_t held_key;

    rx_state_t rx_state;
    uint8_t  rx_cmd;
    uint8_t  rx_remaining;
    uint8_t  rx_sum;
    uint8_t  rx_first_data;
    uint8_t  rx_length_seen;
    uint32_t rx_last_ms;

    bool     outside_temp_requested;
    bool     outside_temp_sent_once;
    int16_t  outside_temp_last_tenths;

    uint32_t steering_last_ms;
    bool     steering_sent_once;

    uint8_t  key_scan_index;
} s;

/* Outside s, because the application sets it before raise_init runs. */
static bool s_steering_sweep_test;
static bool s_key_scan_test;
static bool s_temp_shows_coolant;
static bool s_left_scroll_keys;

/* Codes for the key scan test. 0C and 0A first: published as a microphone key and a phone
 * key on other cars. 01 to 09 are already known here. */
static const uint8_t KEY_SCAN_CODES[] = {
    0x0C, 0x0A, 0x0B, 0x0D, 0x0E, 0x0F, 0x10, 0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17, 0x18, 0x19,
    0x1A, 0x1B, 0x1C, 0x1D, 0x1E, 0x1F, 0x20, 0x21, 0x22, 0x23, 0x24, 0x25, 0x26, 0x27, 0x28, 0x29,
    0x2A, 0x2B, 0x2C, 0x2D, 0x2E, 0x2F, 0x30,
};

/* ---- Building frames ----------------------------------------------------- */

size_t raise_build_frame(uint8_t cmd, const uint8_t *data, uint8_t len, uint8_t *out, size_t out_size)
{
    size_t total = (size_t)len + RAISE_FRAME_OVERHEAD;
    uint8_t sum = (uint8_t)(cmd + len);

    if (out_size < total) {
        return 0u;
    }
    out[0] = FRAME_START;
    out[1] = cmd;
    out[2] = len;
    for (uint8_t i = 0u; i < len; i++) {
        out[3u + i] = data[i];
        sum = (uint8_t)(sum + data[i]);
    }
    out[total - 1u] = (uint8_t)(sum ^ 0xFFu);
    return total;
}

size_t raise_build_key_frame(uint8_t code, uint8_t status, uint8_t *out, size_t out_size)
{
    const uint8_t data[2] = { code, status };
    return raise_build_frame(CMD_KEY, data, sizeof(data), out, out_size);
}

size_t raise_build_outside_temp_frame(int16_t tenths_c, uint8_t *out, size_t out_size)
{
    uint8_t data[AC_DATA_SIZE] = { AC_ON_BIT };
    int rounded = (tenths_c >= 0 ? tenths_c + 5 : tenths_c - 5) / 10;

    if (rounded < RAISE_OUTSIDE_TEMP_MIN_C) {
        rounded = RAISE_OUTSIDE_TEMP_MIN_C;
    } else if (rounded > RAISE_OUTSIDE_TEMP_MAX_C) {
        rounded = RAISE_OUTSIDE_TEMP_MAX_C;
    }
    data[AC_OUTSIDE_TEMP_INDEX] = (uint8_t)rounded; /* two's complement when negative */
    return raise_build_frame(CMD_AIR_CONDITIONING, data, sizeof(data), out, out_size);
}

/* ---- Car data sent to the head unit -------------------------------------- */

void raise_set_temp_shows_coolant(bool enabled)
{
    s_temp_shows_coolant = enabled;
}

/* Sent when it first arrives, on a real change, and when the head unit asks. The head unit
 * has one temperature field: it gets the outside temperature, or the engine's if the board
 * asks for that. */
static void service_outside_temp(const vehicle_state_t *state)
{
    uint8_t frame[RAISE_OUTSIDE_TEMP_FRAME_SIZE];
    uint32_t needed = s_temp_shows_coolant ? VEHICLE_HAS_COOLANT : VEHICLE_HAS_OUTDOOR;
    int16_t tenths = s_temp_shows_coolant ? (int16_t)(state->coolant_c * 10) : state->outdoor_tenths_c;

    if ((state->has & needed) == 0u) {
        return; /* no reading yet: say nothing rather than report zero */
    }
    int change = (int)tenths - (int)s.outside_temp_last_tenths;
    if (!s.outside_temp_requested && s.outside_temp_sent_once &&
        change < OUTSIDE_TEMP_MIN_CHANGE_TENTHS && change > -OUTSIDE_TEMP_MIN_CHANGE_TENTHS) {
        return; /* each change may open an overlay, so ignore small wobbles */
    }
    size_t size = raise_build_outside_temp_frame(tenths, frame, sizeof(frame));
    if (hal_uart_write(frame, size)) {
        s.outside_temp_requested = false;
        s.outside_temp_sent_once = true;
        s.outside_temp_last_tenths = tenths;
    }
}

size_t raise_build_steering_frame(int16_t sixteenths, uint8_t *out, size_t out_size)
{
    uint16_t raw = (uint16_t)sixteenths;
    const uint8_t data[2] = { (uint8_t)raw, (uint8_t)(raw >> 8) };
    return raise_build_frame(CMD_STEERING, data, sizeof(data), out, out_size);
}

void raise_set_steering_sweep_test(bool enabled)
{
    s_steering_sweep_test = enabled;
}

/* Left limit to right limit and back. */
static int16_t steering_sweep_value(uint32_t now_ms)
{
    const int32_t limit = RAISE_STEERING_SWEEP_LIMIT_SIXTEENTHS;
    uint32_t phase = now_ms % (2u * SWEEP_HALF_PERIOD_MS);
    int32_t progress = phase < SWEEP_HALF_PERIOD_MS ? (int32_t)phase : (int32_t)(2u * SWEEP_HALF_PERIOD_MS - phase);
    return (int16_t)(-limit + progress * 2 * limit / (int32_t)SWEEP_HALF_PERIOD_MS);
}

static void service_steering(const vehicle_state_t *state, uint32_t now_ms)
{
    uint8_t frame[RAISE_STEERING_FRAME_SIZE];
    int16_t sixteenths;

    if (!state->reverse) {
        return; /* the guide lines only show in reverse */
    }
    if (s_steering_sweep_test) {
        sixteenths = steering_sweep_value(now_ms);
    } else if ((state->has & VEHICLE_HAS_STEERING) != 0u) {
        sixteenths = state->steering_sixteenths;
    } else {
        return; /* no reading from the car: send nothing */
    }
    if (s.steering_sent_once && now_ms - s.steering_last_ms < STEERING_PERIOD_MS) {
        return;
    }
    size_t size = raise_build_steering_frame(sixteenths, frame, sizeof(frame));
    if (hal_uart_write(frame, size)) {
        s.steering_sent_once = true;
        s.steering_last_ms = now_ms;
    }
}

/* ---- Steering-wheel keys ------------------------------------------------- */

void raise_set_key_scan_test(bool enabled)
{
    s_key_scan_test = enabled;
}

void raise_set_left_scroll_keys(bool enabled)
{
    s_left_scroll_keys = enabled;
}

/* Returns false if the serial buffer had no room, so the caller can try again. */
static bool send_key(vehicle_key_t key, uint8_t status)
{
    uint8_t frame[RAISE_KEY_FRAME_SIZE];
    uint8_t code = KEY_CODES[key];
    bool scanning = s_key_scan_test && key == VKEY_MUTE;

    if (scanning) {
        code = KEY_SCAN_CODES[s.key_scan_index];
    }
    size_t size = raise_build_key_frame(code, status, frame, sizeof(frame));
    if (!hal_uart_write(frame, size)) {
        return false;
    }
    if (scanning && status == RAISE_KEY_RELEASED) {
        s.key_scan_index = (uint8_t)((s.key_scan_index + 1u) % sizeof(KEY_SCAN_CODES));
    }
    return true;
}

static void raise_key_event(vehicle_key_t key, bool pressed)
{
    uint8_t free_slots = (uint8_t)((s.key_tail - s.key_head - 1u) & (KEY_QUEUE_SIZE - 1u));

    if (key >= VKEY_COUNT || KEY_CODES[key] == 0u) {
        return;
    }
    if (!s_left_scroll_keys && (key == VKEY_SCROLL_UP || key == VKEY_SCROLL_DOWN)) {
        return;
    }
    uint16_t key_bit = (uint16_t)(1u << key);

    /* A press is only accepted if there is room for it, for its release, and for the
     * release of every key still held. So a release always fits, even when a button
     * is held while the wheel floods the queue. The release of a refused press is
     * dropped with it. Losing a knob step is harmless; a stuck or lost key is not. */
    if (pressed) {
        if (free_slots < 2u + s.releases_owed) {
            s.refused_keys |= key_bit;
            return;
        }
        s.refused_keys &= (uint16_t)~key_bit;
        s.releases_owed++;
    } else if ((s.refused_keys & key_bit) != 0u) {
        s.refused_keys &= (uint16_t)~key_bit;
        return;
    } else if (s.releases_owed != 0u) {
        s.releases_owed--;
    } else if (free_slots == 0u) {
        return; /* a release nobody is waiting for, and no room: never overrun the queue */
    }

    s.key_queue[s.key_head].key = key;
    s.key_queue[s.key_head].pressed = pressed;
    s.key_head = (uint8_t)((s.key_head + 1u) & (KEY_QUEUE_SIZE - 1u));
}

static void raise_tick(const vehicle_state_t *state, uint32_t now_ms)
{
    service_outside_temp(state);
    service_steering(state, now_ms);

    if (s.key_tail == s.key_head) {
        /* A held button: the Raise box keeps sending state 02 until the release. */
        if (s.held_key != VKEY_NONE && now_ms - s.last_key_ms >= KEY_HOLD_REPEAT_MS) {
            (void)send_key(s.held_key, RAISE_KEY_HELD); /* a missed repeat is harmless */
            s.last_key_ms = now_ms;
        }
        return;
    }
    if (s.key_sent_once && now_ms - s.last_key_ms < KEY_SPACING_MS) {
        return;
    }
    const vehicle_key_event_t *event = &s.key_queue[s.key_tail];
    /* Never drop a press or a release: a lost release would leave the head unit holding
     * the key, the volume for one. With no room now, it stays queued for a later pass. */
    if (!send_key(event->key, event->pressed ? RAISE_KEY_PRESSED : RAISE_KEY_RELEASED)) {
        return;
    }
    s.held_key = event->pressed ? event->key : VKEY_NONE;
    s.key_tail = (uint8_t)((s.key_tail + 1u) & (KEY_QUEUE_SIZE - 1u));
    s.key_sent_once = true;
    s.last_key_ms = now_ms;
}

/* ---- Frames from the head unit ------------------------------------------- */

/* Every valid frame is acknowledged. The text frames (0xC0) go no further for now. */
static void frame_received(uint8_t cmd, uint8_t first_data)
{
    static const uint8_t ACK_BYTE = ACK;

    (void)hal_uart_write(&ACK_BYTE, 1u);
    if (cmd == CMD_QUERY_VERSION) {
        uint8_t frame[sizeof(VERSION) + RAISE_FRAME_OVERHEAD];
        size_t size = raise_build_frame(CMD_VERSION, VERSION, sizeof(VERSION), frame, sizeof(frame));
        (void)hal_uart_write(frame, size);
        /* The head unit has only just started listening, so tell it again. */
        s.outside_temp_requested = true;
    } else if (cmd == CMD_REQUEST_INFO && first_data == CMD_AIR_CONDITIONING) {
        s.outside_temp_requested = true;
    }
}

static void raise_rx_byte(uint8_t byte, uint32_t now_ms)
{
    if (s.rx_state != RX_START && now_ms - s.rx_last_ms > RX_GAP_RESET_MS) {
        s.rx_state = RX_START;
    }
    s.rx_last_ms = now_ms;

    switch (s.rx_state) {
    case RX_START:
        if (byte == FRAME_START) {
            s.rx_state = RX_CMD;
        }
        break;
    case RX_CMD:
        s.rx_cmd = byte;
        s.rx_sum = byte;
        s.rx_state = RX_LENGTH;
        break;
    case RX_LENGTH:
        s.rx_remaining = byte;
        s.rx_sum = (uint8_t)(s.rx_sum + byte);
        s.rx_first_data = 0u;
        s.rx_length_seen = byte;
        s.rx_state = byte != 0u ? RX_DATA : RX_CHECKSUM;
        break;
    case RX_DATA:
        if (s.rx_remaining == s.rx_length_seen) {
            s.rx_first_data = byte;
        }
        s.rx_sum = (uint8_t)(s.rx_sum + byte);
        if (--s.rx_remaining == 0u) {
            s.rx_state = RX_CHECKSUM;
        }
        break;
    case RX_CHECKSUM:
    default:
        if (((unsigned)byte ^ (unsigned)s.rx_sum) == 0xFFu) {
            frame_received(s.rx_cmd, s.rx_first_data);
        }
        s.rx_state = RX_START;
        break;
    }
}

static void raise_init(void)
{
    memset(&s, 0, sizeof(s));
}

const headunit_protocol_t raise_protocol = {
    .name = "raise",
    .uart_baud = 38400u,
    .init = raise_init,
    .rx_byte = raise_rx_byte,
    .key_event = raise_key_event,
    .tick = raise_tick,
};
