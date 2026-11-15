/*
 * Vehicle abstraction: a car-independent view of what the car is doing, plus
 * the interface a car-specific CAN decoder implements.
 *
 * To support another car, add vehicle/<car>/ implementing vehicle_decoder_t.
 * Nothing else changes.
 */
#ifndef VEHICLE_H
#define VEHICLE_H

#include <stdbool.h>
#include <stdint.h>

#include "hal.h"

/* Logical steering-wheel keys, independent of car and head-unit protocol. */
typedef enum {
    VKEY_NONE = 0,
    VKEY_VOL_UP,
    VKEY_VOL_DOWN,
    VKEY_MUTE,
    VKEY_NEXT,
    VKEY_PREV,
    VKEY_SOURCE,
    VKEY_SCROLL_UP,
    VKEY_SCROLL_DOWN,
    VKEY_COUNT
} vehicle_key_t;

typedef struct {
    vehicle_key_t key;
    bool pressed;
} vehicle_key_event_t;

typedef enum {
    VEHICLE_IGN_UNKNOWN = 0, /* no ignition frame seen recently */
    VEHICLE_IGN_OFF,
    VEHICLE_IGN_ON,
    VEHICLE_IGN_RUNNING
} vehicle_ignition_t;

typedef struct {
    bool front_left;
    bool front_right;
    bool rear_left;
    bool rear_right;
    bool boot;
    bool bonnet;
} vehicle_doors_t;

typedef struct {
    uint8_t year;   /* years since 2000 */
    uint8_t month;
    uint8_t day;
    uint8_t hour;
    uint8_t minute;
    uint8_t second;
} vehicle_time_t;

/* Fields are only meaningful when the matching VEHICLE_HAS_* bit is set. */
#define VEHICLE_HAS_SPEED       (1u << 0)
#define VEHICLE_HAS_RPM         (1u << 1)
#define VEHICLE_HAS_COOLANT     (1u << 2)
#define VEHICLE_HAS_OUTDOOR     (1u << 3)
#define VEHICLE_HAS_FUEL        (1u << 4)
#define VEHICLE_HAS_RANGE       (1u << 5)
#define VEHICLE_HAS_VOLTAGE     (1u << 6)
#define VEHICLE_HAS_TIME        (1u << 7)
#define VEHICLE_HAS_TPMS        (1u << 8)
#define VEHICLE_HAS_REVERSE     (1u << 9)
#define VEHICLE_HAS_DOORS       (1u << 10)
#define VEHICLE_HAS_ROOF        (1u << 11)
#define VEHICLE_HAS_ILLUMINATION (1u << 12)
#define VEHICLE_HAS_STEERING    (1u << 13)

typedef struct {
    uint32_t has;                /* VEHICLE_HAS_* bitmask */

    vehicle_ignition_t ignition;
    bool     reverse;
    bool     illumination; /* the car's lights are on, so screens should use night mode */
    uint8_t  dash_brightness;
    int16_t  steering_sixteenths; /* steering wheel angle in 1/16 degree, positive right */
    uint16_t rpm;
    uint8_t  speed_raw;          /* car-specific unit, see the decoder */
    int16_t  coolant_c;          /* -40 to 215: wider than int8_t, which wrapped above 127 */
    int16_t  outdoor_tenths_c;
    uint8_t  fuel_litres;
    uint16_t range_km;
    uint8_t  voltage_tenths;
    uint16_t tpms_centibar[4];   /* FL, FR, RL, RR */
    vehicle_time_t time;
    vehicle_doors_t doors;
    bool     roof_open;          /* convertibles */
} vehicle_state_t;

/* A decoder reports key activity through this callback. */
typedef void (*vehicle_key_sink_t)(vehicle_key_t key, bool pressed, void *context);

typedef struct {
    const char *name;
    uint32_t    can_bitrate;

    /* Reset all decoder state. */
    void (*init)(vehicle_state_t *state);

    /* Consume one frame. Unknown identifiers must be ignored. */
    void (*process_frame)(const can_frame_t *frame, vehicle_state_t *state,
                          vehicle_key_sink_t key_sink, void *context, uint32_t now_ms);

    /* Periodic housekeeping: expire stale signals, release stuck keys. */
    void (*tick)(vehicle_state_t *state, vehicle_key_sink_t key_sink, void *context,
                 uint32_t now_ms);
} vehicle_decoder_t;

/*
 * Optional: something the firmware actively sends to the car, such as text for
 * its display. Unlike a decoder this transmits on CAN, so it needs a board with
 * listen-only mode turned off.
 */
typedef struct {
    const char *name;
    void (*init)(void);
    void (*on_frame)(const can_frame_t *frame, uint32_t now_ms);
    void (*tick)(const vehicle_state_t *state, bool bus_active, uint32_t now_ms);
} vehicle_output_t;

#endif /* VEHICLE_H */
