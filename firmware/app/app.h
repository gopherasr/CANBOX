/*
 * Application glue: moves frames from the HAL through the vehicle decoder to
 * the head-unit protocol, and decides what the discrete outputs and power state
 * should be. Knows no car, protocol or MCU details.
 */
#ifndef APP_H
#define APP_H

#include <stdbool.h>

#include "headunit.h"
#include "vehicle.h"

/* Time without any CAN traffic before the box goes to sleep to protect the
 * car's battery. The box is on permanent +12 V. */
#ifndef APP_BUS_IDLE_SLEEP_MS
#define APP_BUS_IDLE_SLEEP_MS 60000u
#endif

/* Keep ACC on for this long after the ignition goes off. */
#ifndef APP_ACC_OFF_DELAY_MS
#define APP_ACC_OFF_DELAY_MS 5000u
#endif

/* Treat the bus as active for this long after the last frame. */
#ifndef APP_BUS_ACTIVE_WINDOW_MS
#define APP_BUS_ACTIVE_WINDOW_MS 2000u
#endif

/* With the bus awake but no ignition frame at all, wait this long before treating the
 * bus itself as "key on". A car that reports its ignition does so well within this, so
 * waking the bus with the key off (unlocking, a door) never switches ACC on. */
#ifndef APP_IGNITION_WAIT_MS
#define APP_IGNITION_WAIT_MS 2000u
#endif

typedef struct {
    const vehicle_decoder_t   *vehicle;
    const headunit_protocol_t *headunit;
    const vehicle_output_t    *vehicle_output; /* optional; NULL for none */
    bool can_listen_only;
    bool sleep_enabled;
} app_config_t;

/*
 * Live diagnostics, kept in RAM and read over SWD by tools/car_monitor.py while the
 * box runs in the car. No wires other than the debug pads are needed.
 */
#define APP_DIAG_MAGIC  0x44494147u /* "DIAG" */
#define APP_DIAG_FRAMES 128u        /* power of two */

typedef struct {
    uint32_t id;
    uint32_t timestamp_ms;
    uint8_t  dlc;
    uint8_t  reserved[3];
    uint8_t  data[8];
} app_diag_frame_t;

typedef struct {
    uint32_t magic;
    uint32_t uptime_ms;
    uint32_t frames_total;  /* frames[frames_total % APP_DIAG_FRAMES] is written next */
    uint32_t ignition;      /* vehicle_ignition_t */
    uint32_t acc_on;
    uint32_t can_up;
    app_diag_frame_t frames[APP_DIAG_FRAMES];
} app_diag_t;

extern volatile app_diag_t g_app_diag;

void app_init(const app_config_t *config);

/* One pass of the super-loop. Returns false once the app wants to sleep; the
 * caller then invokes hal_power_sleep_until_can_activity(). */
bool app_step(void);

/* Read-only view, for tests and debugging. */
const vehicle_state_t *app_vehicle_state(void);

#endif /* APP_H */
