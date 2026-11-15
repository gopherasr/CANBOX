/*
 * Astra H CAN decoding. Byte indexes here are 0-based; the source tables in
 * docs/02-astra-h-can.md give the 1-based numbering used by the original notes.
 */
#include "astra_h.h"

#include <stddef.h>

#include "astra_h_signals.h"

/* ---- Message identifiers ------------------------------------------------- */

/* Medium-speed bus */
#define MS_ID_TIME        0x180u
#define MS_ID_STEERING    0x206u
#define MS_ID_MOTION      0x4E8u
#define MS_ID_ENGINE_TEMP 0x4ECu
#define MS_ID_LIGHTS      0x450u
#define MS_ID_IGNITION    0x4EDu
#define MS_ID_RANGE       0x4EEu
#define MS_ID_OUTDOOR     0x683u
#define MS_ID_TPMS        0x684u
#define MS_ID_FUEL        0x68Cu

/* Low-speed bus */
#define LS_ID_MOTION      0x108u
#define LS_ID_ENGINE      0x145u
#define LS_ID_COLUMN      0x175u
#define LS_ID_OUTDOOR     0x445u
#define LS_ID_VOLTAGE     0x500u

/* 0x206 event types */
#define WHEEL_EVENT_RELEASE 0x00u
#define WHEEL_EVENT_PRESS   0x01u
#define WHEEL_EVENT_TURN    0x08u

/* 0x206 button codes */
#define WHEEL_LEFT_UP       0x81u
#define WHEEL_LEFT_DOWN     0x82u
#define WHEEL_LEFT_KNOB     0x83u
#define WHEEL_LEFT_KNOB_BTN 0x84u
#define WHEEL_RIGHT_UP      0x91u
#define WHEEL_RIGHT_DOWN    0x92u
#define WHEEL_RIGHT_KNOB    0x93u

/* Timing */
#define KEY_STUCK_TIMEOUT_MS   500u  /* a held button repeats every 100 ms */
#define SIGNAL_STALE_MS       5000u  /* forget ignition/reverse after this */
#define MAX_PULSES_PER_FRAME     8
#define KNOB_REPEAT_IGNORE_MS   40u
#define KNOB_HOLD_GAP_MIN_MS   250u  /* measured: a held wheel repeats every 290 to 310 ms */
#define KNOB_HOLD_GAP_MAX_MS   350u
#define KNOB_HOLD_FAST_MS     2000u  /* volume: 2 steps per repeat from here */
#define KNOB_HOLD_FASTEST_MS  4000u  /* volume: 3 steps per repeat from here */

/* ---- Decoder state ------------------------------------------------------- */

static struct {
    vehicle_key_t held_key;
    uint32_t      held_since_refresh_ms;
    uint32_t      last_ignition_ms;
    uint32_t      last_motion_ms;
    bool          ignition_seen;
    bool          motion_seen;
    bool          lights_seen;
    uint32_t      last_lights_ms;
    bool          knob_seen;
    uint8_t       knob_button;
    uint8_t       knob_steps;
    uint32_t      knob_ms;
    uint32_t      knob_hold_start_ms;
} s;

static void reset_decoder(vehicle_state_t *state)
{
    static const vehicle_state_t EMPTY_STATE;
    *state = EMPTY_STATE;
    s.held_key = VKEY_NONE;
    s.held_since_refresh_ms = 0u;
    s.last_ignition_ms = 0u;
    s.last_motion_ms = 0u;
    s.ignition_seen = false;
    s.motion_seen = false;
    s.lights_seen = false;
    s.knob_seen = false;
}

/* ---- Steering-wheel keys ------------------------------------------------- */

/* The mapping most people will want to change. Pressing the left knob stays
 * unmapped because the Raise box sent nothing for it either. */
static vehicle_key_t wheel_button_to_key(uint8_t button)
{
    switch (button) {
    case WHEEL_RIGHT_UP:   return VKEY_NEXT;
    case WHEEL_RIGHT_DOWN: return VKEY_PREV;
    case WHEEL_LEFT_UP:    return VKEY_SOURCE;
    case WHEEL_LEFT_DOWN:  return VKEY_MUTE;
    default:               return VKEY_NONE;
    }
}

static void release_held_key(vehicle_key_sink_t sink, void *context)
{
    if (s.held_key != VKEY_NONE) {
        sink(s.held_key, false, context);
        s.held_key = VKEY_NONE;
    }
}

static void pulse_key(vehicle_key_t key, int count, vehicle_key_sink_t sink, void *context)
{
    for (int i = 0; i < count; i++) {
        sink(key, true, context);
        sink(key, false, context);
    }
}

static void decode_knob_turn(const can_frame_t *f, vehicle_key_sink_t sink, void *context,
                             uint32_t now_ms)
{
    /* data[2] is a signed step count where 0x01 means one step up and 0xFF one
     * step down. The left knob also still drives the car's own display menu. */
    vehicle_key_t up;
    vehicle_key_t down;

    bool same_knob_event = s.knob_seen && f->data[1] == s.knob_button && f->data[2] == s.knob_steps;
    uint32_t gap_ms = now_ms - s.knob_ms;

    /* Safety net: a repeat this soon is the same click delivered twice. */
    if (same_knob_event && gap_ms < KNOB_REPEAT_IGNORE_MS) {
        return;
    }
    /* A held wheel repeats on the car's steady 300 ms beat. Hand-turned clicks do not
     * keep to it, so they never count as a hold. */
    if (!same_knob_event || gap_ms < KNOB_HOLD_GAP_MIN_MS || gap_ms > KNOB_HOLD_GAP_MAX_MS) {
        s.knob_hold_start_ms = now_ms;
    }
    s.knob_seen = true;
    s.knob_button = f->data[1];
    s.knob_steps = f->data[2];
    s.knob_ms = now_ms;

    if (f->data[1] == WHEEL_RIGHT_KNOB) {
        up = VKEY_VOL_UP;
        down = VKEY_VOL_DOWN;
    } else if (f->data[1] == WHEEL_LEFT_KNOB) {
        up = VKEY_SCROLL_UP;
        down = VKEY_SCROLL_DOWN;
    } else {
        return;
    }
    if (f->data[2] == 0u) {
        return;
    }
    int steps = (int)(int8_t)f->data[2];
    vehicle_key_t key = steps > 0 ? up : down;
    int count = steps > 0 ? steps : -steps;
    if (f->data[1] == WHEEL_RIGHT_KNOB) {
        uint32_t held_ms = now_ms - s.knob_hold_start_ms;
        if (held_ms >= KNOB_HOLD_FASTEST_MS) {
            count *= 3;
        } else if (held_ms >= KNOB_HOLD_FAST_MS) {
            count *= 2;
        }
    }
    if (count > MAX_PULSES_PER_FRAME) {
        count = MAX_PULSES_PER_FRAME;
    }
    pulse_key(key, count, sink, context);
}

static void decode_wheel(const can_frame_t *f, vehicle_key_sink_t sink, void *context,
                         uint32_t now_ms)
{
    if (f->dlc < 3u) {
        return;
    }

    switch (f->data[0]) {
    case WHEEL_EVENT_PRESS: {
        vehicle_key_t key = wheel_button_to_key(f->data[1]);
        if (key == VKEY_NONE) {
            return;
        }
        s.held_since_refresh_ms = now_ms;
        if (key != s.held_key) {
            release_held_key(sink, context);
            s.held_key = key;
            sink(key, true, context);
        }
        break;
    }
    case WHEEL_EVENT_RELEASE:
        if (wheel_button_to_key(f->data[1]) == s.held_key) {
            release_held_key(sink, context);
        }
        break;
    case WHEEL_EVENT_TURN:
        decode_knob_turn(f, sink, context, now_ms);
        break;
    default:
        break;
    }
}

/* ---- Captured (table-driven) signals ------------------------------------- */

static bool signal_read(const astra_h_bit_signal_t *signal, const can_frame_t *f, bool *value)
{
    if (signal->can_id == 0u || signal->can_id != f->id || signal->byte_index >= f->dlc) {
        return false;
    }
    bool masked_set = (f->data[signal->byte_index] & signal->mask) != 0u;
    *value = signal->active_low ? !masked_set : masked_set;
    return true;
}

static void decode_mapped_signals(const can_frame_t *f, vehicle_state_t *st)
{
    const astra_h_signal_map_t *map = &astra_h_signal_map;

    /* Several signals may share one frame, so never short-circuit these reads. */
    bool door_seen = signal_read(&map->door_front_left, f, &st->doors.front_left);
    door_seen = signal_read(&map->door_front_right, f, &st->doors.front_right) || door_seen;
    door_seen = signal_read(&map->boot, f, &st->doors.boot) || door_seen;
    door_seen = signal_read(&map->bonnet, f, &st->doors.bonnet) || door_seen;

    if (door_seen) {
        st->has |= VEHICLE_HAS_DOORS;
    }
    if (signal_read(&map->roof_open, f, &st->roof_open)) {
        st->has |= VEHICLE_HAS_ROOF;
    }
}

/* ---- Medium-speed bus ---------------------------------------------------- */

static void ms_decode_time(const can_frame_t *f, vehicle_state_t *st)
{
    /* 46 01 YY MM [DDDDD HHH] [HH MMMMMM] SS .. */
    if (f->dlc < 7u) {
        return;
    }
    st->time.year = f->data[2];
    st->time.month = f->data[3];
    st->time.day = (uint8_t)(f->data[4] >> 3);
    st->time.hour = (uint8_t)(((f->data[4] & 0x07u) << 2) | (f->data[5] >> 6));
    st->time.minute = (uint8_t)(f->data[5] & 0x3Fu);
    st->time.second = f->data[6];
    st->has |= VEHICLE_HAS_TIME;
}

static void ms_decode_motion(const can_frame_t *f, vehicle_state_t *st, uint32_t now_ms)
{
    if (f->dlc < 7u) {
        return;
    }
    st->rpm = (uint16_t)((((uint16_t)f->data[2] << 8) | f->data[3]) / 4u);
    st->speed_raw = f->data[4];
    st->reverse = (f->data[6] & ASTRA_H_REVERSE_MASK) != 0u;
    st->has |= VEHICLE_HAS_RPM | VEHICLE_HAS_SPEED | VEHICLE_HAS_REVERSE;
    s.last_motion_ms = now_ms;
    s.motion_seen = true;
}

static void ms_decode_ignition(const can_frame_t *f, vehicle_state_t *st, uint32_t now_ms)
{
    if (f->dlc < 2u) {
        return;
    }
    switch (f->data[1]) {
    case 0x00u: st->ignition = VEHICLE_IGN_OFF; break;
    case 0x02u: st->ignition = VEHICLE_IGN_RUNNING; break;
    case 0x03u: st->ignition = VEHICLE_IGN_ON; break;
    default:    return; /* undocumented value: keep the last known state */
    }
    s.last_ignition_ms = now_ms;
    s.ignition_seen = true;
}

/*
 * 0x4EC byte 1 is the ignition signal on the real car (2026-11-05, three key cycles
 * with the engine off): 0x07 on, 0x06 briefly at key-on, 0x00 off. It stays 0x07 with
 * the engine running, and drops to 0x00 for about 0.9 s while cranking.
 * Byte 2 is the coolant in degrees C + 40, but holds junk unless byte 1 is 0x07. On a
 * cold car it read 6 C with 6 C outside, and it climbed as the engine idled.
 */
static void ms_decode_engine_temp(const can_frame_t *f, vehicle_state_t *st, uint32_t now_ms)
{
    if (f->dlc < 3u) {
        return;
    }
    st->ignition = f->data[1] != 0u ? VEHICLE_IGN_ON : VEHICLE_IGN_OFF;
    s.last_ignition_ms = now_ms;
    s.ignition_seen = true;
    if (f->data[1] == 0x07u) {
        st->coolant_c = (int16_t)((int16_t)f->data[2] - 40);
        st->has |= VEHICLE_HAS_COOLANT;
    }
}

static void ms_process_frame(const can_frame_t *f, vehicle_state_t *st, vehicle_key_sink_t sink,
                             void *context, uint32_t now_ms)
{
    if (f->extended || f->rtr) {
        return;
    }

    switch (f->id) {
    case MS_ID_STEERING:
        decode_wheel(f, sink, context, now_ms);
        break;
    case MS_ID_TIME:
        ms_decode_time(f, st);
        break;
    case MS_ID_MOTION:
        ms_decode_motion(f, st, now_ms);
        break;
    case MS_ID_IGNITION:
        ms_decode_ignition(f, st, now_ms);
        break;
    case MS_ID_ENGINE_TEMP:
        ms_decode_engine_temp(f, st, now_ms);
        break;
    case MS_ID_LIGHTS:
        /* Measured on this car, 2026-11-06: byte 3 is 0x00 with the lights off, and
         * with them on it is the dash brightness wheel, 0x01 to 0xFF. */
        if (f->dlc >= 4u) {
            st->dash_brightness = f->data[3];
            st->illumination = f->data[3] != 0u;
            st->has |= VEHICLE_HAS_ILLUMINATION;
            s.last_lights_ms = now_ms;
            s.lights_seen = true;
        }
        break;
    case MS_ID_RANGE:
        if (f->dlc >= 4u) {
            st->range_km = (uint16_t)((((uint16_t)f->data[2] << 8) | f->data[3]) / 2u);
            st->has |= VEHICLE_HAS_RANGE;
        }
        break;
    case MS_ID_OUTDOOR:
        /* Byte 1 is 01 with a reading. The sister frame 0x682 was seen as 46 00 00 while
         * cranking, which would decode as -40 C, so a zero there keeps the last reading. */
        if (f->dlc >= 3u && f->data[1] != 0u) {
            /* raw / 2 - 40 degrees C, kept in tenths: raw * 5 - 400 */
            st->outdoor_tenths_c = (int16_t)((int16_t)f->data[2] * 5 - 400);
            st->has |= VEHICLE_HAS_OUTDOOR;
        }
        break;
    case MS_ID_FUEL:
        if (f->dlc >= 3u) {
            /* Published as 94 - raw / 2 litres; sensor-dependent. */
            uint8_t used = (uint8_t)(f->data[2] / 2u);
            st->fuel_litres = used < 94u ? (uint8_t)(94u - used) : 0u;
            st->has |= VEHICLE_HAS_FUEL;
        }
        break;
    case MS_ID_TPMS:
        if (f->dlc >= 6u) {
            for (uint8_t i = 0u; i < 4u; i++) {
                /* raw / 25 bar, kept in centibar: raw * 4 */
                st->tpms_centibar[i] = (uint16_t)(f->data[2u + i] * 4u);
            }
            st->has |= VEHICLE_HAS_TPMS;
        }
        break;
    default:
        break;
    }

    decode_mapped_signals(f, st);
}

static void common_tick(vehicle_state_t *st, vehicle_key_sink_t sink, void *context,
                        uint32_t now_ms)
{
    if (s.held_key != VKEY_NONE && now_ms - s.held_since_refresh_ms > KEY_STUCK_TIMEOUT_MS) {
        release_held_key(sink, context); /* the release frame was lost */
    }
    if (s.ignition_seen && now_ms - s.last_ignition_ms > SIGNAL_STALE_MS) {
        st->ignition = VEHICLE_IGN_UNKNOWN;
        s.ignition_seen = false;
    }
    if (s.motion_seen && now_ms - s.last_motion_ms > SIGNAL_STALE_MS) {
        st->reverse = false;
        st->has &= ~(uint32_t)(VEHICLE_HAS_REVERSE | VEHICLE_HAS_RPM | VEHICLE_HAS_SPEED);
        s.motion_seen = false;
    }
    if (s.lights_seen && now_ms - s.last_lights_ms > SIGNAL_STALE_MS) {
        st->illumination = false;
        st->has &= ~(uint32_t)VEHICLE_HAS_ILLUMINATION;
        s.lights_seen = false;
    }
}

const vehicle_decoder_t astra_h_ms_decoder = {
    .name = "astra_h_ms",
    .can_bitrate = ASTRA_H_MS_CAN_BITRATE,
    .init = reset_decoder,
    .process_frame = ms_process_frame,
    .tick = common_tick,
};

/* ---- Low-speed bus ------------------------------------------------------- */

static vehicle_key_t ls_column_to_key(uint8_t code)
{
    switch (code) {
    case 0x01u: return VKEY_VOL_UP;
    case 0x02u: return VKEY_VOL_DOWN;
    case 0x04u: return VKEY_NEXT;
    case 0x05u: return VKEY_PREV;
    case 0x50u: return VKEY_SOURCE;
    default:    return VKEY_NONE;
    }
}

static void ls_decode_column(const can_frame_t *f, vehicle_key_sink_t sink, void *context,
                             uint32_t now_ms)
{
    if (f->dlc < 6u) {
        return;
    }
    vehicle_key_t key = ls_column_to_key(f->data[5]);
    if (key == VKEY_NONE) {
        release_held_key(sink, context);
        return;
    }
    s.held_since_refresh_ms = now_ms;
    if (key != s.held_key) {
        release_held_key(sink, context);
        s.held_key = key;
        sink(key, true, context);
    }
}

static void ls_process_frame(const can_frame_t *f, vehicle_state_t *st, vehicle_key_sink_t sink,
                             void *context, uint32_t now_ms)
{
    if (f->extended || f->rtr) {
        return;
    }

    switch (f->id) {
    case LS_ID_COLUMN:
        ls_decode_column(f, sink, context, now_ms);
        break;
    case LS_ID_MOTION:
        if (f->dlc >= 6u) {
            uint16_t speed = (uint16_t)(((uint16_t)f->data[1] << 8) | f->data[2]);
            st->speed_raw = (uint8_t)(speed / 128u); /* km/h on this bus */
            st->rpm = (uint16_t)((((uint16_t)f->data[4] << 8) | f->data[5]) / 4u);
            st->has |= VEHICLE_HAS_SPEED | VEHICLE_HAS_RPM;
            s.last_motion_ms = now_ms;
            s.motion_seen = true;
        }
        break;
    case LS_ID_ENGINE:
        if (f->dlc >= 4u) {
            st->ignition = (f->data[1] & 0x01u) != 0u ? VEHICLE_IGN_RUNNING : VEHICLE_IGN_ON;
            st->coolant_c = (int16_t)((int16_t)f->data[3] - 40);
            st->has |= VEHICLE_HAS_COOLANT;
            s.last_ignition_ms = now_ms;
            s.ignition_seen = true;
        }
        break;
    case LS_ID_OUTDOOR:
        if (f->dlc >= 2u) {
            st->outdoor_tenths_c = (int16_t)((int16_t)f->data[1] * 5 - 400);
            st->has |= VEHICLE_HAS_OUTDOOR;
        }
        break;
    case LS_ID_VOLTAGE:
        if (f->dlc >= 2u) {
            /* raw / 8 volts, kept in tenths: raw * 10 / 8 */
            st->voltage_tenths = (uint8_t)((uint16_t)f->data[1] * 10u / 8u);
            st->has |= VEHICLE_HAS_VOLTAGE;
        }
        break;
    default:
        break;
    }

    decode_mapped_signals(f, st);
}

const vehicle_decoder_t astra_h_ls_decoder = {
    .name = "astra_h_ls",
    .can_bitrate = ASTRA_H_LS_CAN_BITRATE,
    .init = reset_decoder,
    .process_frame = ls_process_frame,
    .tick = common_tick,
};
