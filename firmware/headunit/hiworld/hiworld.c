/*
 * Hiworld head-unit protocol: handshake, keep-alive, key and door reporting.
 *
 * NOT IN USE on the Astra H: main.c selects raise_protocol, because the head unit is set to
 * RZC. Kept as a tested example, and for a head unit on a Hiworld setting.
 *
 * Only frames with corroborated layouts are sent. Everything here was observed
 * on other cars' Hiworld boxes, so capture a working box first and adjust
 * HIWORLD_KEY_CODES and the base flags if its frames differ.
 */
#include "hiworld.h"

#include <string.h>

#include "hal.h"
#include "hiworld_frame.h"

/* Box to head unit */
#define CMD_BASE_INFO 0x11u
#define CMD_DOORS     0x12u
#define CMD_VERSION   0xF0u
#define CMD_HEARTBEAT 0xFFu

/* Head unit to box */
#define CMD_SET_CAR_MODEL  0x24u
#define CMD_QUERY_VERSION  0x30u

#define BASE_INFO_LEN 10u
#define DOORS_LEN     10u

/* Payload byte 0 of 0x11. Observed as 0x23 on PSA and 0x00/0x20 on VW, so its
 * meaning is car-specific. Replace with the value your stock box sends. */
#define BASE_INFO_FLAGS 0x00u

#define DOOR_BIT_FRONT_LEFT  0x80u
#define DOOR_BIT_FRONT_RIGHT 0x40u
#define DOOR_BIT_REAR_LEFT   0x20u
#define DOOR_BIT_REAR_RIGHT  0x10u
#define DOOR_BIT_BOOT        0x08u
#define DOOR_BIT_BONNET      0x04u

#define HEARTBEAT_STATUS 0x01u

#define BEACON_PERIOD_MS       1000u
#define HEARTBEAT_PERIOD_MS    1000u
#define HU_REBOOT_GAP_MS       4500u /* the head unit repeats 0x24 every 3 s */
#define KEY_SPACING_MS           40u /* keeps knob pulses distinct on the far side */
#define DOOR_REFRESH_OPEN_MS   1000u /* head units time the door overlay out */
#define DOOR_REFRESH_CLOSED_MS 30000u

#define KEY_QUEUE_SIZE 16u /* power of two */

/* Key codes in byte 2 of 0x11, from PSA captures of a stock Hiworld box.
 * VERIFY on your car: the head unit may use another table for Opel. */
static const uint8_t HIWORLD_KEY_CODES[VKEY_COUNT] = {
    [VKEY_NONE]        = 0x00u,
    [VKEY_VOL_UP]      = 0x01u,
    [VKEY_VOL_DOWN]    = 0x02u,
    [VKEY_MUTE]        = 0x03u,
    [VKEY_NEXT]        = 0x08u,
    [VKEY_PREV]        = 0x09u,
    [VKEY_SOURCE]      = 0x0Bu,
    [VKEY_SCROLL_UP]   = 0x12u,
    [VKEY_SCROLL_DOWN] = 0x11u,
};

static struct {
    hiworld_parser_t parser;

    bool     handshake_seen;
    bool     resync_requested;
    uint8_t  car_model;
    uint8_t  car_variant;
    uint32_t last_handshake_ms;
    uint32_t last_periodic_ms;

    vehicle_key_event_t key_queue[KEY_QUEUE_SIZE];
    uint8_t  key_head;
    uint8_t  key_tail;
    uint16_t refused_keys;   /* one bit per key whose press was refused */
    uint8_t  releases_owed;  /* presses queued whose release has not arrived yet */
    bool     key_sent_once;
    uint32_t last_key_ms;

    bool     door_sent_once;
    uint8_t  last_door_bits;
    uint32_t last_door_ms;
} s;

static void send_frame(uint8_t cmd, const uint8_t *payload, uint8_t len)
{
    uint8_t buffer[HIWORLD_MAX_PAYLOAD + HIWORLD_FRAME_OVERHEAD];
    size_t total = hiworld_build(cmd, payload, len, buffer, sizeof(buffer));
    if (total != 0u) {
        (void)hal_uart_write(buffer, total);
    }
}

static void send_version(void)
{
    send_frame(CMD_VERSION, (const uint8_t *)HIWORLD_VERSION_STRING,
               (uint8_t)(sizeof(HIWORLD_VERSION_STRING) - 1u));
}

static void send_heartbeat(uint8_t status)
{
    send_frame(CMD_HEARTBEAT, &status, 1u);
}

static void send_key(vehicle_key_t key, bool pressed)
{
    uint8_t payload[BASE_INFO_LEN] = { 0u };
    payload[0] = BASE_INFO_FLAGS;
    /* A release is reported as the idle key code, as stock boxes do. */
    payload[2] = pressed ? HIWORLD_KEY_CODES[key] : 0x00u;
    payload[3] = pressed ? 0x01u : 0x00u;
    send_frame(CMD_BASE_INFO, payload, sizeof(payload));
}

/* ---- Downlink ------------------------------------------------------------ */

static void handle_set_car_model(const hiworld_parser_t *parser, uint32_t now_ms)
{
    uint8_t model = parser->len >= 1u ? parser->payload[0] : 0u;
    uint8_t variant = parser->len >= 2u ? parser->payload[1] : 0u;

    /* A long gap means the head unit rebooted and has lost its view of the car.
     * Its model code does not change our behaviour: this firmware is built for
     * one car, and we do not know Opel's code yet. */
    bool head_unit_restarted = !s.handshake_seen ||
                               model != s.car_model || variant != s.car_variant ||
                               now_ms - s.last_handshake_ms > HU_REBOOT_GAP_MS;

    send_heartbeat(CMD_SET_CAR_MODEL); /* the 0xFF frame doubles as the ACK */

    s.handshake_seen = true;
    s.car_model = model;
    s.car_variant = variant;
    s.last_handshake_ms = now_ms;

    if (head_unit_restarted) {
        s.resync_requested = true;
    }
}

static void hiworld_rx_byte(uint8_t byte, uint32_t now_ms)
{
    if (!hiworld_parser_feed(&s.parser, byte)) {
        return;
    }

    switch (s.parser.cmd) {
    case CMD_SET_CAR_MODEL:
        handle_set_car_model(&s.parser, now_ms);
        break;
    case CMD_QUERY_VERSION:
        send_version();
        break;
    default:
        /* Climate, tuner, media, time and IAP requests: this firmware drives
         * nothing on the car and has no bootloader, so they are ignored. */
        break;
    }
}

/* ---- Uplink -------------------------------------------------------------- */

static void hiworld_key_event(vehicle_key_t key, bool pressed)
{
    uint8_t free_slots = (uint8_t)((s.key_tail - s.key_head - 1u) & (KEY_QUEUE_SIZE - 1u));

    if (key >= VKEY_COUNT || key == VKEY_NONE) {
        return;
    }

    uint16_t key_bit = (uint16_t)(1u << key);

    /* Same rule as raise.c: a press needs room for itself, its release, and the
     * release of every key still held, so a release always fits. The release of
     * a refused press is dropped with it. */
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
        return;
    }

    s.key_queue[s.key_head].key = key;
    s.key_queue[s.key_head].pressed = pressed;
    s.key_head = (uint8_t)((s.key_head + 1u) & (KEY_QUEUE_SIZE - 1u));
}

static void service_key_queue(uint32_t now_ms)
{
    if (s.key_tail == s.key_head) {
        return;
    }
    if (s.key_sent_once && now_ms - s.last_key_ms < KEY_SPACING_MS) {
        return;
    }
    const vehicle_key_event_t *event = &s.key_queue[s.key_tail];
    send_key(event->key, event->pressed);
    s.key_tail = (uint8_t)((s.key_tail + 1u) & (KEY_QUEUE_SIZE - 1u));
    s.key_sent_once = true;
    s.last_key_ms = now_ms;
}

static uint8_t door_bits(const vehicle_doors_t *doors)
{
    uint8_t bits = 0u;
    if (doors->front_left)  { bits |= DOOR_BIT_FRONT_LEFT; }
    if (doors->front_right) { bits |= DOOR_BIT_FRONT_RIGHT; }
    if (doors->rear_left)   { bits |= DOOR_BIT_REAR_LEFT; }
    if (doors->rear_right)  { bits |= DOOR_BIT_REAR_RIGHT; }
    if (doors->boot)        { bits |= DOOR_BIT_BOOT; }
    if (doors->bonnet)      { bits |= DOOR_BIT_BONNET; }
    return bits;
}

static void service_doors(const vehicle_state_t *state, bool force, uint32_t now_ms)
{
    if ((state->has & VEHICLE_HAS_DOORS) == 0u) {
        return; /* unmapped: say nothing rather than claim the doors are shut */
    }

    uint8_t bits = door_bits(&state->doors);
    uint32_t refresh = bits != 0u ? DOOR_REFRESH_OPEN_MS : DOOR_REFRESH_CLOSED_MS;

    if (force || !s.door_sent_once || bits != s.last_door_bits ||
        now_ms - s.last_door_ms >= refresh) {
        uint8_t payload[DOORS_LEN] = { 0u };
        payload[2] = bits;
        send_frame(CMD_DOORS, payload, sizeof(payload));
        s.door_sent_once = true;
        s.last_door_bits = bits;
        s.last_door_ms = now_ms;
    }
}

static void hiworld_tick(const vehicle_state_t *state, uint32_t now_ms)
{
    bool resync = s.resync_requested;
    s.resync_requested = false;

    if (resync) {
        send_version();
    }

    uint32_t period = s.handshake_seen ? HEARTBEAT_PERIOD_MS : BEACON_PERIOD_MS;
    if (now_ms - s.last_periodic_ms >= period) {
        s.last_periodic_ms = now_ms;
        if (s.handshake_seen) {
            send_heartbeat(HEARTBEAT_STATUS);
        } else {
            send_version(); /* announce ourselves until the head unit answers */
        }
    }

    /* Deliberately not gated on the handshake: if a head unit never sends 0x24,
     * the steering-wheel keys should still work. */
    service_key_queue(now_ms);
    service_doors(state, resync, now_ms);
}

static void hiworld_init(void)
{
    memset(&s, 0, sizeof(s));
    hiworld_parser_init(&s.parser);
}

const headunit_protocol_t hiworld_protocol = {
    .name = "hiworld",
    .uart_baud = 38400u,
    .init = hiworld_init,
    .rx_byte = hiworld_rx_byte,
    .key_event = hiworld_key_event,
    .tick = hiworld_tick,
};
