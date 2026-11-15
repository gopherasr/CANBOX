/*
 * Debug firmware: records every CAN frame in RAM, for tools/can_capture.py to read
 * over SWD while the box runs in the car. No serial adapter is needed.
 *
 * It transmits no messages, sends nothing to the display, never sleeps, and leaves
 * every output low, so the head unit stays off under this build.
 *
 * It must NOT use listen-only mode. Tried in the car on 2026-11-05: in that mode only
 * 0x188 was ever seen, identical, over and over, whatever the key and doors did.
 * Normal mode, which acknowledges frames like any other node, shows the real traffic.
 */
#include <stddef.h>

#include "astra_h.h"
#include "board.h"
#include "hal.h"

#define CAPTURE_MAGIC  0x43415054u /* "CAPT" */
#define CAPTURE_FRAMES 1024u       /* about 10 s at this car's 100 frames/s */
#define CAN_RETRY_PERIOD_MS 1000u

typedef struct {
    uint32_t id;
    uint32_t timestamp_ms;
    uint32_t dlc;
    uint8_t  data[8];
} capture_frame_t;

typedef struct {
    uint32_t magic;
    uint32_t uptime_ms;
    uint32_t frames_total; /* frames[frames_total % CAPTURE_FRAMES] is written next */
    uint32_t can_up;
    capture_frame_t frames[CAPTURE_FRAMES];
} capture_t;

volatile capture_t g_capture;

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

int main(void)
{
    const hal_can_config_t can_config = {
        .bitrate = BOARD_VEHICLE_DECODER.can_bitrate,
        .listen_only = false, /* see the note at the top of this file */
    };
    uint32_t last_can_try_ms;
    bool can_up;

    hal_system_init();
    can_up = hal_can_init(&can_config);
    last_can_try_ms = hal_time_ms();
    g_capture.magic = CAPTURE_MAGIC;
    hal_watchdog_start();

    for (;;) {
        can_frame_t frame;
        uint32_t now_ms = hal_time_ms();

        if (!can_up && now_ms - last_can_try_ms >= CAN_RETRY_PERIOD_MS) {
            can_up = hal_can_init(&can_config);
            last_can_try_ms = now_ms;
        }
        while (hal_can_receive(&frame)) {
            record(&frame);
        }
        g_capture.uptime_ms = now_ms;
        g_capture.can_up = can_up ? 1u : 0u;
        hal_watchdog_kick();
    }
}
