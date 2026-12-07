/*
 * Bench firmware: plays the part of the car for another CAN box, with no car present.
 * It replays frames recorded from the real car, sends steering-wheel presses on
 * request, answers display messages as the display would, and records everything the
 * other box transmits. tools/car_sim.py drives it over SWD.
 *
 * NEVER FOR USE IN A CAR. As a safeguard, it stops transmitting for good if it ever
 * receives a frame only a real car would send: frames it sends itself never come back.
 * It also listens for QUIET_START_MS before sending anything, so in a car whose bus is
 * awake it stops without having sent a single frame.
 */
#include <stdbool.h>
#include <stddef.h>

#include "astra_h.h"
#include "board.h"
#include "hal.h"

#define CAPTURE_MAGIC  0x43415054u /* "CAPT", the same layout as capture_main.c */
#define CAPTURE_FRAMES 1024u
#define SIM_REQUEST_VALID 0x80000000u
#define IGNITION_BYTE_INDEX 1u
#define QUIET_START_MS 3000u /* a car's bus carries about 100 frames a second */

typedef struct {
    uint32_t id;
    uint32_t timestamp_ms;
    uint32_t dlc;
    uint8_t  data[8];
} capture_frame_t;

typedef struct {
    uint32_t magic;
    uint32_t uptime_ms;
    uint32_t frames_total;
    uint32_t can_up;
    capture_frame_t frames[CAPTURE_FRAMES];
} capture_t;

/* Written by the tool. */
typedef struct {
    uint32_t ignition_on;    /* 1 = key on */
    uint32_t wheel_request;  /* SIM_REQUEST_VALID | byte0 << 16 | byte1 << 8 | byte2 */
    uint32_t stopped;        /* set if a real car seems to be connected */
    uint32_t sent;
} sim_control_t;

volatile capture_t g_capture;
volatile sim_control_t g_sim = { .ignition_on = 1u };

typedef struct {
    uint16_t id;
    uint16_t period_ms;
    uint8_t  dlc;
    uint8_t  on[8];
    uint8_t  off[8];
    bool     key_dependent;
} sim_frame_t;

/* Payloads as measured on the real car, key on and key off. The periods came from a capture
 * taken with the double-read bug, so they are about half the real ones. The bench doesn't
 * mind, but don't use this table as a reference for real rates. */
static const sim_frame_t FRAMES[] = {
    { 0x4E8,   25u, 7u, { 0x46, 0x0F }, { 0x46, 0x0D }, true },
    { 0x188,   50u, 6u, { 0x46, 0x0A }, { 0x46, 0x00 }, true },
    { 0x506,   50u, 8u, { 0x66, 0x00, 0x40, 0x12, 0xA4, 0x00, 0x00, 0x03 }, { 0 }, false },
    { 0x4EC,  150u, 5u, { 0x46, 0x07, 0x2E, 0x1C, 0x06 }, { 0x46, 0x00, 0x71, 0x00, 0x00 }, true },
    { 0x180,  500u, 8u, { 0x46, 0x03, 0x08, 0x04, 0x31, 0x8F, 0x1B, 0xFF }, { 0 }, false },
    { 0x189,  500u, 4u, { 0x46, 0x01, 0x0F, 0xF9 }, { 0x46, 0x00, 0x00, 0x00 }, true },
    { 0x2B0,  500u, 8u, { 0x46, 0x04, 0x08, 0x8C }, { 0x46, 0x0C, 0x00, 0xC8 }, true },
    { 0x683,  500u, 3u, { 0x46, 0x01, 0x5C }, { 0 }, false },
    { 0x450,  667u, 4u, { 0x46, 0x07, 0x06, 0x00 }, { 0x46, 0x07, 0x00, 0x00 }, true },
    { 0x4F0,  667u, 5u, { 0x46, 0x0F, 0x10 }, { 0 }, false },
    { 0x682,  667u, 3u, { 0x46, 0x01, 0x5D }, { 0 }, false },
    { 0x4EE, 1000u, 4u, { 0x46, 0x03, 0x00, 0x50 }, { 0x46, 0x00 }, true },
    { 0x454, 1250u, 8u, { 0x46, 0x00, 0x01, 0x00, 0x01 }, { 0 }, false },
    { 0x680, 1250u, 6u, { 0x46, 0x00, 0x41 }, { 0 }, false },
    { 0x681, 1250u, 5u, { 0x46 }, { 0 }, false },
    { 0x696, 1250u, 8u, { 0x46, 0x00, 0x60, 0x82, 0x85, 0x00, 0x38, 0x10 }, { 0 }, false },
};
#define FRAME_COUNT (sizeof(FRAMES) / sizeof(FRAMES[0]))

static uint32_t s_next_due[FRAME_COUNT];

static void record(const can_frame_t *frame)
{
    volatile capture_frame_t *slot = &g_capture.frames[g_capture.frames_total % CAPTURE_FRAMES];

    slot->id = frame->id;
    slot->timestamp_ms = frame->timestamp_ms;
    slot->dlc = frame->dlc;
    for (unsigned i = 0u; i < 8u; i++) {
        slot->data[i] = frame->data[i];
    }
    g_capture.frames_total++;
}

static bool only_a_car_sends(uint32_t id)
{
    return id == 0x4E8u || id == 0x188u || id == 0x4ECu || id == 0x180u || id == 0x206u;
}

/* Say "go ahead" to the first frame of a display message, as the display does. */
static void answer_display(const can_frame_t *frame)
{
    if (frame->id == 0x6C1u && (frame->data[0] & 0xF0u) == 0x10u) {
        can_frame_t reply = { .id = 0x2C1u, .dlc = 8u, .data = { 0x30, 0x00, 0x02 } };
        (void)hal_can_transmit(&reply);
    }
}

static void send_scheduled(uint32_t now_ms)
{
    for (size_t i = 0u; i < FRAME_COUNT; i++) {
        if ((int32_t)(now_ms - s_next_due[i]) < 0) {
            continue;
        }
        const sim_frame_t *entry = &FRAMES[i];
        const uint8_t *data = (entry->key_dependent && g_sim.ignition_on == 0u) ? entry->off : entry->on;
        can_frame_t frame = { .id = entry->id, .dlc = entry->dlc };
        for (unsigned b = 0u; b < entry->dlc; b++) {
            frame.data[b] = data[b];
        }
        if (hal_can_transmit(&frame)) {
            s_next_due[i] = now_ms + entry->period_ms;
            g_sim.sent++;
        }
        return; /* at most one per pass, like the spacing on a real bus */
    }
}

static void send_wheel_request(void)
{
    uint32_t request = g_sim.wheel_request;

    if ((request & SIM_REQUEST_VALID) == 0u) {
        return;
    }
    can_frame_t frame = {
        .id = 0x206u,
        .dlc = 3u,
        .data = { (uint8_t)(request >> 16), (uint8_t)(request >> 8), (uint8_t)request },
    };
    if (hal_can_transmit(&frame)) {
        g_sim.wheel_request = 0u;
    }
}

int main(void)
{
    const hal_can_config_t can_config = {
        .bitrate = BOARD_VEHICLE_DECODER.can_bitrate,
        .listen_only = false,
    };
    uint32_t last_can_try_ms;
    uint32_t started_ms;
    bool can_up;

    hal_system_init();
    can_up = hal_can_init(&can_config);
    last_can_try_ms = hal_time_ms();
    started_ms = last_can_try_ms;
    g_capture.magic = CAPTURE_MAGIC;
    hal_watchdog_start();

    for (;;) {
        can_frame_t frame;
        uint32_t now_ms = hal_time_ms();
        bool quiet = now_ms - started_ms < QUIET_START_MS;

        if (!can_up && now_ms - last_can_try_ms >= 1000u) {
            can_up = hal_can_init(&can_config);
            last_can_try_ms = now_ms;
        }
        while (hal_can_receive(&frame)) {
            record(&frame);
            if (only_a_car_sends(frame.id)) {
                g_sim.stopped = 1u;
                hal_can_abort_transmit(); /* and nothing already queued goes out either */
            }
            if (g_sim.stopped == 0u && !quiet) {
                answer_display(&frame);
            }
        }
        if (g_sim.stopped == 0u && !quiet) {
            send_wheel_request();
            send_scheduled(now_ms);
        }
        g_capture.uptime_ms = now_ms;
        g_capture.can_up = can_up ? 1u : 0u;
        hal_watchdog_kick();
    }
}
