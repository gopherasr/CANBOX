/*
 * Decoder and whole-application tests. The integration tests push CAN frames in
 * one end of the real firmware and assert the exact UART bytes out of the other.
 */
#include "app.h"
#include "astra_h.h"
#include "hal_host.h"
#include "hiworld.h"
#include "hiworld_frame.h"
#include "test.h"

/* ---- Decoder ------------------------------------------------------------- */

#define MAX_EVENTS 32

static struct {
    vehicle_key_event_t events[MAX_EVENTS];
    int count;
} sink_log;

static void record_key(vehicle_key_t key, bool pressed, void *context)
{
    (void)context;
    CHECK(sink_log.count < MAX_EVENTS);
    sink_log.events[sink_log.count].key = key;
    sink_log.events[sink_log.count].pressed = pressed;
    sink_log.count++;
}

static vehicle_state_t state;

static void decoder_reset(void)
{
    astra_h_ms_decoder.init(&state);
    memset(&sink_log, 0, sizeof(sink_log));
}

static void ms_frame(uint32_t id, uint8_t dlc, const uint8_t *data, uint32_t now_ms)
{
    can_frame_t f;
    memset(&f, 0, sizeof(f));
    f.id = id;
    f.dlc = dlc;
    memcpy(f.data, data, dlc);
    astra_h_ms_decoder.process_frame(&f, &state, record_key, NULL, now_ms);
}

#define MS_FRAME(id, now_ms, ...)                                              \
    do {                                                                       \
        const uint8_t frame_data[] = { __VA_ARGS__ };                          \
        ms_frame((id), sizeof(frame_data), frame_data, (now_ms));              \
    } while (0)

static void time_decodes_the_published_example(void)
{
    decoder_reset();
    MS_FRAME(0x180, 0, 0x46, 0x01, 0x10, 0x0B, 0xF1, 0x6F, 0x37, 0xFF);
    CHECK(state.has & VEHICLE_HAS_TIME);
    CHECK_EQ(state.time.year, 0x10);
    CHECK_EQ(state.time.month, 11);
    CHECK_EQ(state.time.day, 30);  /* 0xF1 = 11110 001 */
    CHECK_EQ(state.time.hour, 5);  /* 001 + 01 */
    CHECK_EQ(state.time.minute, 47);
    CHECK_EQ(state.time.second, 0x37);
}

static void motion_decodes_the_published_example(void)
{
    decoder_reset();
    MS_FRAME(0x4E8, 0, 0x46, 0x0F, 0x0C, 0x50, 0x19, 0x0A, 0x02);
    CHECK_EQ(state.rpm, 788); /* 0x0C50 / 4 */
    CHECK_EQ(state.speed_raw, 0x19);
    CHECK(!state.reverse);    /* 0x02 is "moving" */
}

static void reverse_is_detected(void)
{
    decoder_reset();
    MS_FRAME(0x4E8, 0, 0x46, 0x0F, 0x0C, 0x50, 0x02, 0x0A, 0x04);
    CHECK(state.reverse);
}

static void temperatures_decode_the_published_examples(void)
{
    decoder_reset();
    MS_FRAME(0x4EC, 0, 0x46, 0x07, 0x3C, 0x29, 0x00);
    CHECK_EQ(state.coolant_c, 20);
    MS_FRAME(0x683, 0, 0x46, 0x01, 0x76);
    CHECK_EQ(state.outdoor_tenths_c, 190); /* 0x76 / 2 - 40 = 19.0 C */
    MS_FRAME(0x683, 0, 0x46, 0x01, 0x00);
    CHECK_EQ(state.outdoor_tenths_c, -400);
}

static void range_fuel_and_tpms_decode(void)
{
    decoder_reset();
    MS_FRAME(0x4EE, 0, 0x46, 0x03, 0x05, 0x06);
    CHECK_EQ(state.range_km, 643); /* 0x0506 * 0.5 */
    MS_FRAME(0x68C, 0, 0x46, 0x01, 0x6B);
    CHECK_EQ(state.fuel_litres, 41); /* 94 - 107 / 2 */
    MS_FRAME(0x68C, 0, 0x46, 0x01, 0xFF);
    CHECK_EQ(state.fuel_litres, 0); /* never wraps below empty */
    MS_FRAME(0x684, 0, 0x46, 0x0F, 0x39, 0x38, 0x36, 0x38);
    CHECK_EQ(state.tpms_centibar[0], 228); /* 57 / 25 = 2.28 bar */
    CHECK_EQ(state.tpms_centibar[2], 216);
}

static void ignition_tracks_the_car_and_goes_stale(void)
{
    decoder_reset();
    CHECK_EQ(state.ignition, VEHICLE_IGN_UNKNOWN);
    MS_FRAME(0x4ED, 1000, 0x46, 0x03, 0x41, 0x43);
    CHECK_EQ(state.ignition, VEHICLE_IGN_ON);
    MS_FRAME(0x4ED, 1000, 0x46, 0x02, 0x41, 0x43);
    CHECK_EQ(state.ignition, VEHICLE_IGN_RUNNING);
    MS_FRAME(0x4ED, 1000, 0x46, 0x77, 0x41, 0x43); /* undocumented: no change */
    CHECK_EQ(state.ignition, VEHICLE_IGN_RUNNING);
    MS_FRAME(0x4ED, 1000, 0x46, 0x00, 0x41, 0x43);
    CHECK_EQ(state.ignition, VEHICLE_IGN_OFF);

    astra_h_ms_decoder.tick(&state, record_key, NULL, 6000);
    CHECK_EQ(state.ignition, VEHICLE_IGN_OFF);
    astra_h_ms_decoder.tick(&state, record_key, NULL, 6001);
    CHECK_EQ(state.ignition, VEHICLE_IGN_UNKNOWN);
}

static void ignition_follows_frames_captured_from_the_real_car(void)
{
    decoder_reset();
    MS_FRAME(0x4EC, 0, 0x46, 0x07, 0x2E, 0x1C, 0x06);
    CHECK_EQ(state.ignition, VEHICLE_IGN_ON);
    CHECK_EQ(state.coolant_c, 6);

    MS_FRAME(0x4EC, 0, 0x46, 0x00, 0x71, 0x00, 0x00);
    CHECK_EQ(state.ignition, VEHICLE_IGN_OFF);
    CHECK_EQ(state.coolant_c, 6); /* byte 2 is junk with the ignition off */

    MS_FRAME(0x4EC, 0, 0x46, 0x06, 0x71, 0x1C, 0x06);
    CHECK_EQ(state.ignition, VEHICLE_IGN_ON);
    CHECK_EQ(state.coolant_c, 6); /* and still junk in this brief key-on state */
}

/* An overheating engine is when the reading matters most. As an int8_t, 128 C wrapped to
 * -128, which the display showed as "TEMP --C". */
static void coolant_above_127_degrees_is_not_wrapped(void)
{
    decoder_reset();
    MS_FRAME(0x4EC, 0, 0x46, 0x07, 0xA7, 0x1C, 0x06);
    CHECK_EQ(state.coolant_c, 127);
    MS_FRAME(0x4EC, 0, 0x46, 0x07, 0xA8, 0x1C, 0x06);
    CHECK_EQ(state.coolant_c, 128);
    MS_FRAME(0x4EC, 0, 0x46, 0x07, 0xFF, 0x1C, 0x06);
    CHECK_EQ(state.coolant_c, 215);
    MS_FRAME(0x4EC, 0, 0x46, 0x07, 0x00, 0x1C, 0x06);
    CHECK_EQ(state.coolant_c, -40);
}

static void reverse_clears_when_its_frame_stops(void)
{
    decoder_reset();
    MS_FRAME(0x4E8, 0, 0x46, 0x0F, 0x0C, 0x50, 0x02, 0x0A, 0x04);
    CHECK(state.reverse);
    astra_h_ms_decoder.tick(&state, record_key, NULL, 5001);
    CHECK(!state.reverse);
    CHECK(!(state.has & VEHICLE_HAS_REVERSE));
}

static void short_frames_are_ignored(void)
{
    decoder_reset();
    MS_FRAME(0x4E8, 0, 0x46, 0x0F, 0x0C);
    MS_FRAME(0x180, 0, 0x46);
    MS_FRAME(0x206, 0, 0x01, 0x91);
    MS_FRAME(0x684, 0, 0x46, 0x0F, 0x39);
    CHECK_EQ(state.has, 0);
    CHECK_EQ(sink_log.count, 0);
}

static void extended_frames_are_ignored(void)
{
    can_frame_t f;
    decoder_reset();
    memset(&f, 0, sizeof(f));
    f.id = 0x206;
    f.dlc = 3;
    f.extended = true;
    f.data[0] = 0x01;
    f.data[1] = 0x91;
    astra_h_ms_decoder.process_frame(&f, &state, record_key, NULL, 0);
    CHECK_EQ(sink_log.count, 0);
}

static void wheel_press_repeat_and_release(void)
{
    decoder_reset();
    MS_FRAME(0x206, 0, 0x01, 0x91, 0x00);
    MS_FRAME(0x206, 100, 0x01, 0x91, 0x01); /* repeats while held: one event only */
    MS_FRAME(0x206, 200, 0x01, 0x91, 0x02);
    MS_FRAME(0x206, 250, 0x00, 0x91, 0x02);
    CHECK_EQ(sink_log.count, 2);
    CHECK_EQ(sink_log.events[0].key, VKEY_NEXT);
    CHECK(sink_log.events[0].pressed);
    CHECK_EQ(sink_log.events[1].key, VKEY_NEXT);
    CHECK(!sink_log.events[1].pressed);
}

static void every_mapped_wheel_button(void)
{
    static const struct {
        uint8_t button;
        vehicle_key_t key;
    } CASES[] = {
        { 0x91, VKEY_NEXT }, { 0x92, VKEY_PREV }, { 0x81, VKEY_SOURCE }, { 0x82, VKEY_MUTE },
    };
    for (size_t i = 0u; i < sizeof(CASES) / sizeof(CASES[0]); i++) {
        decoder_reset();
        MS_FRAME(0x206, 0, 0x01, CASES[i].button, 0x00);
        CHECK_EQ(sink_log.count, 1);
        CHECK_EQ(sink_log.events[0].key, CASES[i].key);
    }
}

static void left_knob_press_stays_with_the_cars_display(void)
{
    decoder_reset();
    MS_FRAME(0x206, 0, 0x01, 0x84, 0x00);
    MS_FRAME(0x206, 0, 0x00, 0x84, 0x02);
    CHECK_EQ(sink_log.count, 0);
}

static void left_knob_turns_report_scroll_keys(void)
{
    decoder_reset();
    MS_FRAME(0x206, 0, 0x08, 0x83, 0x01);
    CHECK_EQ(sink_log.count, 2);
    CHECK_EQ(sink_log.events[0].key, VKEY_SCROLL_UP);
    CHECK(sink_log.events[0].pressed);
    CHECK_EQ(sink_log.events[1].key, VKEY_SCROLL_UP);
    CHECK(!sink_log.events[1].pressed);

    decoder_reset();
    MS_FRAME(0x206, 0, 0x08, 0x83, 0xFF);
    CHECK_EQ(sink_log.count, 2);
    CHECK_EQ(sink_log.events[0].key, VKEY_SCROLL_DOWN);

    decoder_reset();
    MS_FRAME(0x206, 0, 0x08, 0x83, 0x00);
    CHECK_EQ(sink_log.count, 0);
}

static void one_knob_click_delivered_twice_counts_once(void)
{
    decoder_reset();
    MS_FRAME(0x206, 1000, 0x08, 0x93, 0x01);
    MS_FRAME(0x206, 1000, 0x08, 0x93, 0x01); /* as the photo showed: the same frame again */
    CHECK_EQ(sink_log.count, 2);
    MS_FRAME(0x206, 1039, 0x08, 0x93, 0x01); /* still inside the window */
    CHECK_EQ(sink_log.count, 2);
}

static void separate_knob_clicks_all_count(void)
{
    decoder_reset();
    MS_FRAME(0x206, 1000, 0x08, 0x93, 0x01);
    MS_FRAME(0x206, 1040, 0x08, 0x93, 0x01);
    CHECK_EQ(sink_log.count, 4);
    MS_FRAME(0x206, 1041, 0x08, 0x93, 0xFF); /* reversing direction is never a repeat */
    CHECK_EQ(sink_log.count, 6);
    CHECK_EQ(sink_log.events[4].key, VKEY_VOL_DOWN);
    MS_FRAME(0x206, 1042, 0x08, 0x83, 0xFF); /* nor is the other knob */
    CHECK_EQ(sink_log.count, 8);
    CHECK_EQ(sink_log.events[6].key, VKEY_SCROLL_DOWN);
}

/* Sends one wheel frame and returns how many steps it produced. */
static int knob_steps_at(uint32_t now_ms, uint8_t button, uint8_t direction)
{
    size_t before = sink_log.count;
    MS_FRAME(0x206, now_ms, 0x08, button, direction);
    int steps = (int)((sink_log.count - before) / 2u);
    sink_log.count = 0; /* only the number of steps matters here */
    return steps;
}

static void holding_volume_speeds_up_on_the_measured_beat(void)
{
    decoder_reset();
    uint32_t now = 122746u; /* the car's real timing: 300 ms between repeats */
    for (uint32_t held = 0u; held <= 6000u; held += 300u) {
        int expected = held >= 4000u ? 3 : held >= 2000u ? 2 : 1;
        CHECK_EQ(knob_steps_at(now + held, 0x93, 0x01), expected);
    }
}

static void slightly_uneven_repeats_still_count_as_a_hold(void)
{
    /* Measured gaps went from 290 to 310 ms. */
    static const uint32_t TIMES[] = { 0, 290, 590, 900, 1200, 1500, 1810, 2100 };
    decoder_reset();
    for (size_t i = 0u; i < sizeof(TIMES) / sizeof(TIMES[0]); i++) {
        CHECK_EQ(knob_steps_at(5000u + TIMES[i], 0x93, 0xFF), TIMES[i] >= 2000u ? 2 : 1);
    }
}

static void hand_turned_clicks_never_speed_up(void)
{
    decoder_reset();
    for (uint32_t i = 0u; i < 40u; i++) {
        CHECK_EQ(knob_steps_at(1000u + i * 150u, 0x93, 0x01), 1); /* quick spinning */
    }
    decoder_reset();
    for (uint32_t i = 0u; i < 20u; i++) {
        CHECK_EQ(knob_steps_at(1000u + i * 600u, 0x93, 0x01), 1); /* slow clicks */
    }
}

static void pausing_or_reversing_starts_the_hold_again(void)
{
    decoder_reset();
    uint32_t now = 1000u;
    for (uint32_t i = 0u; i < 10u; i++, now += 300u) {
        (void)knob_steps_at(now, 0x93, 0x01);
    }
    CHECK_EQ(knob_steps_at(now, 0x93, 0x01), 2);
    now += 300u;
    CHECK_EQ(knob_steps_at(now, 0x93, 0xFF), 1); /* reversed */
    now += 300u;
    CHECK_EQ(knob_steps_at(now, 0x93, 0xFF), 1);
    now += 1000u;
    CHECK_EQ(knob_steps_at(now, 0x93, 0xFF), 1); /* paused */
}

static void holding_left_scroll_does_not_speed_up(void)
{
    decoder_reset();
    for (uint32_t held = 0u; held <= 6000u; held += 300u) {
        CHECK_EQ(knob_steps_at(1000u + held, 0x83, 0x01), 1);
    }
}

static void volume_knob_pulses_by_step_count(void)
{
    decoder_reset();
    MS_FRAME(0x206, 0, 0x08, 0x93, 0x01);
    CHECK_EQ(sink_log.count, 2);
    CHECK_EQ(sink_log.events[0].key, VKEY_VOL_UP);
    CHECK(sink_log.events[0].pressed);
    CHECK(!sink_log.events[1].pressed);

    decoder_reset();
    MS_FRAME(0x206, 0, 0x08, 0x93, 0xFF);
    CHECK_EQ(sink_log.count, 2);
    CHECK_EQ(sink_log.events[0].key, VKEY_VOL_DOWN);

    decoder_reset();
    MS_FRAME(0x206, 0, 0x08, 0x93, 0xFD); /* three steps down */
    CHECK_EQ(sink_log.count, 6);

    decoder_reset();
    MS_FRAME(0x206, 0, 0x08, 0x93, 0x00); /* no movement */
    CHECK_EQ(sink_log.count, 0);

    decoder_reset();
    MS_FRAME(0x206, 0, 0x08, 0x93, 0x80); /* -128 must be capped, and not overflow */
    CHECK_EQ(sink_log.count, 16);
}

static void lost_release_frame_cannot_leave_a_key_stuck(void)
{
    decoder_reset();
    MS_FRAME(0x206, 0, 0x01, 0x91, 0x00);
    astra_h_ms_decoder.tick(&state, record_key, NULL, 500);
    CHECK_EQ(sink_log.count, 1);
    astra_h_ms_decoder.tick(&state, record_key, NULL, 501);
    CHECK_EQ(sink_log.count, 2);
    CHECK(!sink_log.events[1].pressed);
}

static void second_button_releases_the_first(void)
{
    decoder_reset();
    MS_FRAME(0x206, 0, 0x01, 0x91, 0x00);
    MS_FRAME(0x206, 50, 0x01, 0x92, 0x00);
    CHECK_EQ(sink_log.count, 3);
    CHECK_EQ(sink_log.events[1].key, VKEY_NEXT);
    CHECK(!sink_log.events[1].pressed);
    CHECK_EQ(sink_log.events[2].key, VKEY_PREV);
    CHECK(sink_log.events[2].pressed);
}

static void unmapped_signals_are_reported_as_unavailable(void)
{
    /* The shipped signal table has nothing mapped: no frame may look like one. */
    decoder_reset();
    for (uint32_t id = 0u; id < 0x800u; id += 7u) {
        MS_FRAME(id == 0x206u || id == 0x180u ? 1u : id, 0, 0xFF, 0xFF, 0xFF, 0xFF,
                 0xFF, 0xFF, 0xFF, 0xFF);
    }
    CHECK(!(state.has & VEHICLE_HAS_DOORS));
    CHECK(!(state.has & VEHICLE_HAS_ROOF));
}

static void ls_decoder_matches_the_published_example(void)
{
    can_frame_t f;
    const uint8_t motion[] = { 0x23, 0x20, 0x98, 0x00, 0x04, 0xE5, 0x00, 0x00 };
    astra_h_ls_decoder.init(&state);
    memset(&sink_log, 0, sizeof(sink_log));
    memset(&f, 0, sizeof(f));
    f.id = 0x108;
    f.dlc = 8;
    memcpy(f.data, motion, sizeof(motion));
    astra_h_ls_decoder.process_frame(&f, &state, record_key, NULL, 0);
    CHECK_EQ(state.speed_raw, 65); /* 0x2098 / 128 = 65.19 km/h */
    CHECK_EQ(state.rpm, 0x04E5 / 4);
}

/* ---- Whole application --------------------------------------------------- */

static const app_config_t APP_CONFIG = {
    .vehicle = &astra_h_ms_decoder,
    .headunit = &hiworld_protocol,
    .can_listen_only = true,
    .sleep_enabled = true,
};

static void app_start(void)
{
    host_reset();
    app_init(&APP_CONFIG);
    host_uart_output_clear();
}

/* Run the loop for a while in 1 ms steps; returns false if the app asked to sleep. */
static bool run_ms(uint32_t ms)
{
    for (uint32_t i = 0u; i < ms; i++) {
        host_advance_ms(1u);
        if (!app_step()) {
            return false;
        }
    }
    return true;
}

/* Remove periodic beacon and heartbeat frames, leaving what the test is about. */
static size_t strip_periodic(uint8_t *out, size_t out_size)
{
    size_t len;
    const uint8_t *in = host_uart_output(&len);
    size_t kept = 0u;
    size_t pos = 0u;
    while (pos + HIWORLD_FRAME_OVERHEAD <= len) {
        size_t total = (size_t)in[pos + 2u] + HIWORLD_FRAME_OVERHEAD;
        uint8_t cmd = in[pos + 3u];
        CHECK(pos + total <= len);
        bool ack = cmd == 0xFF && in[pos + 4u] == 0x24;
        if ((cmd != 0xFF && cmd != 0xF0) || ack) {
            CHECK(kept + total <= out_size);
            memcpy(out + kept, in + pos, total);
            kept += total;
        }
        pos += total;
    }
    CHECK_EQ(pos, len); /* ends exactly on a frame boundary: nothing was cut */
    return kept;
}

#define INJECT_CAN(id, ...)                                                    \
    do {                                                                       \
        const uint8_t can_data[] = { __VA_ARGS__ };                            \
        host_inject_can((id), sizeof(can_data), can_data);                     \
    } while (0)

#define INJECT_UART(...)                                                       \
    do {                                                                       \
        const uint8_t uart_data[] = { __VA_ARGS__ };                           \
        host_inject_uart(uart_data, sizeof(uart_data));                        \
    } while (0)

static void can_is_configured_silent_at_the_exact_bitrate(void)
{
    app_start();
    CHECK(host_can_config()->listen_only);
    CHECK_EQ(host_can_config()->bitrate, 95238);
}

static void can_init_is_retried_after_failure(void)
{
    host_reset();
    host_can_set_init_result(false);
    app_init(&APP_CONFIG);
    CHECK_EQ(host_can_init_calls(), 1);
    (void)run_ms(999);
    CHECK_EQ(host_can_init_calls(), 1);
    (void)run_ms(2);
    CHECK_EQ(host_can_init_calls(), 2);
    host_can_set_init_result(true);
    (void)run_ms(1001);
    CHECK_EQ(host_can_init_calls(), 3);
    (void)run_ms(5000);
    CHECK_EQ(host_can_init_calls(), 3); /* success ends the retries */
}

static void beacons_version_until_the_head_unit_answers(void)
{
    uint8_t expected[64];
    size_t expected_len = hiworld_build(0xF0, (const uint8_t *)HIWORLD_VERSION_STRING,
                                        sizeof(HIWORLD_VERSION_STRING) - 1u, expected,
                                        sizeof(expected));
    size_t len;
    app_start();
    (void)run_ms(1000);
    const uint8_t *out = host_uart_output(&len);
    CHECK_EQ(len, expected_len);
    CHECK(memcmp(out, expected, len) == 0);
}

static void handshake_gets_an_immediate_ack_then_heartbeat(void)
{
    size_t len;
    app_start();
    INJECT_UART(0x5A, 0xA5, 0x02, 0x24, 0x22, 0x00, 0x47);
    (void)run_ms(1);
    const uint8_t *out = host_uart_output(&len);
    /* ACK first, then the version from the resync, in the same step. */
    CHECK(len >= 6u);
    CHECK(memcmp(out, "\x5A\xA5\x01\xFF\x24\x23", 6) == 0);
    CHECK_EQ(out[6 + 3], 0xF0);

    host_uart_output_clear();
    (void)run_ms(1000);
    out = host_uart_output(&len);
    CHECK_BYTES(out, len, 0x5A, 0xA5, 0x01, 0xFF, 0x01, 0x00); /* heartbeat only */
}

static void repeated_handshake_does_not_resend_the_version(void)
{
    size_t len;
    app_start();
    INJECT_UART(0x5A, 0xA5, 0x02, 0x24, 0x22, 0x00, 0x47);
    (void)run_ms(100);
    host_uart_output_clear();

    host_advance_ms(2899); /* the head unit repeats 0x24 every 3 s */
    INJECT_UART(0x5A, 0xA5, 0x02, 0x24, 0x22, 0x00, 0x47);
    (void)run_ms(1);
    const uint8_t *out = host_uart_output(&len);
    for (size_t i = 0u; i < len; i += (size_t)out[i + 2u] + HIWORLD_FRAME_OVERHEAD) {
        CHECK(out[i + 3u] != 0xF0);
    }
}

static void head_unit_reboot_triggers_a_resync(void)
{
    size_t len;
    bool saw_version = false;
    app_start();
    INJECT_UART(0x5A, 0xA5, 0x02, 0x24, 0x22, 0x00, 0x47);
    (void)run_ms(100);
    (void)run_ms(5000); /* silence longer than the 4.5 s reboot gap */
    host_uart_output_clear();
    INJECT_UART(0x5A, 0xA5, 0x02, 0x24, 0x22, 0x00, 0x47);
    (void)run_ms(1);
    const uint8_t *out = host_uart_output(&len);
    for (size_t i = 0u; i < len; i += (size_t)out[i + 2u] + HIWORLD_FRAME_OVERHEAD) {
        saw_version = saw_version || out[i + 3u] == 0xF0;
    }
    CHECK(saw_version);
}

static void version_query_is_answered(void)
{
    size_t len;
    uint8_t frame[8];
    size_t n = hiworld_build(0x30, NULL, 0, frame, sizeof(frame));
    app_start();
    host_inject_uart(frame, n);
    (void)run_ms(1);
    const uint8_t *out = host_uart_output(&len);
    CHECK(len > 4u);
    CHECK_EQ(out[3], 0xF0);
}

static void unknown_and_corrupt_downlink_is_ignored(void)
{
    uint8_t out[64];
    app_start();
    INJECT_UART(0x5A, 0xA5, 0x02, 0xCB, 0x01, 0x02, 0xCF); /* time set: valid but unused */
    INJECT_UART(0x5A, 0xA5, 0x02, 0x24, 0x22, 0x00, 0x00); /* bad checksum */
    (void)run_ms(10);
    CHECK_EQ(strip_periodic(out, sizeof(out)), 0);
}

static void steering_key_reaches_the_uart_exactly(void)
{
    uint8_t out[64];
    app_start();
    INJECT_CAN(0x206, 0x01, 0x91, 0x00);
    (void)run_ms(1);
    size_t n = strip_periodic(out, sizeof(out));
    /* 5A A5 0A 11 | flags 00 key=08 state=01 ... | sum(0A 11 08 01) - 1 = 23 */
    CHECK_BYTES(out, n, 0x5A, 0xA5, 0x0A, 0x11, 0x00, 0x00, 0x08, 0x01, 0x00, 0x00,
                0x00, 0x00, 0x00, 0x00, 0x23);

    host_uart_output_clear();
    INJECT_CAN(0x206, 0x00, 0x91, 0x03);
    (void)run_ms(50);
    n = strip_periodic(out, sizeof(out));
    CHECK_BYTES(out, n, 0x5A, 0xA5, 0x0A, 0x11, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
                0x00, 0x00, 0x00, 0x00, 0x1A);
}

static void keys_work_without_any_handshake(void)
{
    uint8_t out[64];
    app_start();
    INJECT_CAN(0x206, 0x01, 0x92, 0x00);
    (void)run_ms(1);
    CHECK(strip_periodic(out, sizeof(out)) > 0u);
    CHECK_EQ(out[6], 0x09); /* PREV */
}

static void knob_pulses_are_paced_and_balanced(void)
{
    uint8_t out[512];
    app_start();
    INJECT_CAN(0x206, 0x08, 0x93, 0x03);
    (void)run_ms(1);
    CHECK_EQ(strip_periodic(out, sizeof(out)), 15); /* the first press only */
    (void)run_ms(39);
    CHECK_EQ(strip_periodic(out, sizeof(out)), 15);
    (void)run_ms(1);
    CHECK_EQ(strip_periodic(out, sizeof(out)), 30); /* its release, 40 ms later */
    (void)run_ms(400);
    size_t n = strip_periodic(out, sizeof(out));
    CHECK_EQ(n, 6u * 15u);
    for (unsigned i = 0u; i < 6u; i++) {
        CHECK_EQ(out[i * 15u + 6u], i % 2u == 0u ? 0x01 : 0x00);
        CHECK_EQ(out[i * 15u + 7u], i % 2u == 0u ? 0x01 : 0x00);
    }
}

static void key_flood_cannot_leave_a_press_without_its_release(void)
{
    uint8_t out[1024];
    app_start();
    /* Far more knob steps than the queue can hold, in one go. */
    for (int i = 0; i < 6; i++) {
        INJECT_CAN(0x206, 0x08, 0x93, 0x08);
    }
    (void)run_ms(3000);
    size_t n = strip_periodic(out, sizeof(out));
    CHECK(n > 0u);
    CHECK_EQ(n % 15u, 0);
    CHECK_EQ(out[n - 15u + 7u], 0x00); /* the final frame is a release */

    int balance = 0;
    for (size_t i = 0u; i < n; i += 15u) {
        balance += out[i + 7u] != 0u ? 1 : -1;
        CHECK(balance == 0 || balance == 1);
    }
    CHECK_EQ(balance, 0);
}

static void full_uart_never_cuts_a_frame(void)
{
    uint8_t out[256];
    app_start();
    host_uart_set_full(true);
    INJECT_CAN(0x206, 0x01, 0x91, 0x00);
    (void)run_ms(1000);
    host_uart_set_full(false);
    (void)run_ms(1000);
    (void)strip_periodic(out, sizeof(out)); /* asserts frame alignment */
}

static void reverse_follows_the_car_to_the_output(void)
{
    app_start();
    INJECT_CAN(0x4E8, 0x46, 0x0F, 0x0C, 0x50, 0x02, 0x0A, 0x04);
    (void)run_ms(1);
    CHECK(host_output_state(HAL_OUT_REVERSE));
    INJECT_CAN(0x4E8, 0x46, 0x0F, 0x0C, 0x50, 0x02, 0x0A, 0x02);
    (void)run_ms(1);
    CHECK(!host_output_state(HAL_OUT_REVERSE));
}

static void lights_output_follows_0x450_as_measured_on_the_car(void)
{
    app_start();
    INJECT_CAN(0x450, 0x46, 0x07, 0x06, 0x00); /* lights off */
    (void)run_ms(1);
    CHECK(!host_output_state(HAL_OUT_ILLUM));
    INJECT_CAN(0x450, 0x46, 0x07, 0x06, 0x80); /* low beam on */
    (void)run_ms(1);
    CHECK(host_output_state(HAL_OUT_ILLUM));
    INJECT_CAN(0x450, 0x46, 0x07, 0x06, 0x01); /* brightness wheel at its lowest */
    (void)run_ms(1);
    CHECK(host_output_state(HAL_OUT_ILLUM));
    CHECK_EQ(app_vehicle_state()->dash_brightness, 0x01);
    INJECT_CAN(0x450, 0x46, 0x07, 0x06, 0x00);
    (void)run_ms(1);
    CHECK(!host_output_state(HAL_OUT_ILLUM));
}

static void lights_output_turns_off_if_the_message_stops(void)
{
    app_start();
    INJECT_CAN(0x450, 0x46, 0x07, 0x06, 0x80);
    (void)run_ms(1);
    CHECK(host_output_state(HAL_OUT_ILLUM));
    (void)run_ms(5002);
    CHECK(!host_output_state(HAL_OUT_ILLUM));
}

static void acc_follows_ignition_with_an_off_delay(void)
{
    app_start();
    CHECK(!host_output_state(HAL_OUT_ACC));
    INJECT_CAN(0x4ED, 0x46, 0x03, 0x00, 0x00);
    (void)run_ms(1);
    CHECK(host_output_state(HAL_OUT_ACC));

    /* Key off with the bus still awake. */
    INJECT_CAN(0x4ED, 0x46, 0x00, 0x00, 0x00);
    (void)run_ms(4999);
    CHECK(host_output_state(HAL_OUT_ACC));
    INJECT_CAN(0x4ED, 0x46, 0x00, 0x00, 0x00);
    (void)run_ms(2);
    CHECK(!host_output_state(HAL_OUT_ACC));
}

static void acc_goes_off_with_the_key_while_the_bus_stays_awake(void)
{
    /* The real car's bus keeps running after key-off, which is what kept the head
     * unit on when ACC only followed bus activity. */
    app_start();
    for (uint32_t i = 0u; i < 2000u; i++) {
        if (i % 100u == 0u) {
            INJECT_CAN(0x4EC, 0x46, 0x07, 0x2E, 0x1C, 0x06);
        }
        (void)run_ms(1);
    }
    CHECK(host_output_state(HAL_OUT_ACC));

    for (uint32_t i = 0u; i < 7000u; i++) {
        if (i % 100u == 0u) {
            INJECT_CAN(0x4EC, 0x46, 0x00, 0x71, 0x00, 0x00);
        }
        (void)run_ms(1);
        if (i == 4000u) {
            CHECK(host_output_state(HAL_OUT_ACC)); /* still within the hold-off */
        }
    }
    CHECK(!host_output_state(HAL_OUT_ACC));
}

static void acc_falls_back_to_bus_activity_without_an_ignition_frame(void)
{
    app_start();
    for (uint32_t i = 0u; i < 2100u; i++) {
        if (i % 100u == 0u) {
            INJECT_CAN(0x123, 0x00);
        }
        (void)run_ms(1);
        if (i == 1990u) {
            CHECK(!host_output_state(HAL_OUT_ACC)); /* still waiting for an ignition frame */
        }
    }
    CHECK(host_output_state(HAL_OUT_ACC));
    (void)run_ms(2000 + 5000 + 2);
    CHECK(!host_output_state(HAL_OUT_ACC));
}

/* Unlocking the car wakes the bus with the key off. Frames as captured from the car. */
static void acc_stays_off_when_the_bus_wakes_with_the_key_off(void)
{
    uint32_t acc_on_ms = 0u;

    app_start();
    for (uint32_t i = 0u; i < 20000u; i++) {
        if (i % 50u == 0u) {
            INJECT_CAN(0x4E8, 0x46, 0x0D, 0x00, 0x00, 0x00, 0x00, 0x00);
        }
        if (i % 300u == 150u) {
            INJECT_CAN(0x4EC, 0x46, 0x00, 0x71, 0x00, 0x00);
        }
        (void)run_ms(1);
        acc_on_ms += host_output_state(HAL_OUT_ACC) ? 1u : 0u;
    }
    CHECK_EQ(acc_on_ms, 0u);
}

static void acc_still_starts_at_once_when_the_key_is_already_on(void)
{
    app_start();
    INJECT_CAN(0x4E8, 0x46, 0x0F, 0x00, 0x00, 0x00, 0x00, 0x00);
    (void)run_ms(150);
    CHECK(!host_output_state(HAL_OUT_ACC));
    INJECT_CAN(0x4EC, 0x46, 0x07, 0x3E, 0x20, 0x06);
    (void)run_ms(1);
    CHECK(host_output_state(HAL_OUT_ACC));
}

static void invalid_outdoor_reading_keeps_the_last_one(void)
{
    decoder_reset();
    MS_FRAME(0x683, 0, 0x46, 0x01, 0x5C);
    CHECK_EQ(state.outdoor_tenths_c, 60);
    MS_FRAME(0x683, 0, 0x46, 0x00, 0x00); /* as 0x682 showed while cranking */
    CHECK_EQ(state.outdoor_tenths_c, 60);
    CHECK((state.has & VEHICLE_HAS_OUTDOOR) != 0u);

    decoder_reset();
    MS_FRAME(0x683, 0, 0x46, 0x00, 0x00);
    CHECK((state.has & VEHICLE_HAS_OUTDOOR) == 0u);
}

static void sleeps_after_the_bus_goes_quiet(void)
{
    app_start();
    INJECT_CAN(0x123, 0x00);
    CHECK(run_ms(59999));
    CHECK(!run_ms(2));
}

static void bus_traffic_postpones_sleep(void)
{
    app_start();
    for (int i = 0; i < 5; i++) {
        CHECK(run_ms(59000));
        INJECT_CAN(0x123, 0x00);
    }
    CHECK(run_ms(1000));
}

static void sleep_waits_for_a_late_acc_off(void)
{
    /* Ignition frames stop: 5 s until the signal is stale, 5 s of ACC hold-off,
     * and then the 60 s idle timer (running since the last frame) ends the wake
     * period. */
    app_start();
    INJECT_CAN(0x4ED, 0x46, 0x03, 0x00, 0x00);
    CHECK(run_ms(1));
    CHECK(host_output_state(HAL_OUT_ACC));
    CHECK(run_ms(9990));
    CHECK(host_output_state(HAL_OUT_ACC));
    CHECK(run_ms(20));
    CHECK(!host_output_state(HAL_OUT_ACC));
    CHECK(run_ms(49980));
    CHECK(!run_ms(20));
}

static void sleep_can_be_disabled(void)
{
    static const app_config_t NO_SLEEP = {
        .vehicle = &astra_h_ms_decoder,
        .headunit = &hiworld_protocol,
        .can_listen_only = true,
        .sleep_enabled = false,
    };
    host_reset();
    app_init(&NO_SLEEP);
    CHECK(run_ms(200000));
}

static void clock_wraparound_is_harmless(void)
{
    uint8_t out[64];
    host_reset();
    host_advance_ms(UINT32_MAX - 500u);
    app_init(&APP_CONFIG);
    host_uart_output_clear();
    INJECT_CAN(0x206, 0x01, 0x91, 0x00);
    CHECK(run_ms(1000)); /* crosses zero */
    CHECK(strip_periodic(out, sizeof(out)) > 0u);
}

void run_astra_h_tests(void)
{
    RUN(time_decodes_the_published_example);
    RUN(motion_decodes_the_published_example);
    RUN(reverse_is_detected);
    RUN(temperatures_decode_the_published_examples);
    RUN(range_fuel_and_tpms_decode);
    RUN(ignition_tracks_the_car_and_goes_stale);
    RUN(ignition_follows_frames_captured_from_the_real_car);
    RUN(reverse_clears_when_its_frame_stops);
    RUN(short_frames_are_ignored);
    RUN(extended_frames_are_ignored);
    RUN(wheel_press_repeat_and_release);
    RUN(every_mapped_wheel_button);
    RUN(left_knob_press_stays_with_the_cars_display);
    RUN(left_knob_turns_report_scroll_keys);
    RUN(holding_volume_speeds_up_on_the_measured_beat);
    RUN(slightly_uneven_repeats_still_count_as_a_hold);
    RUN(hand_turned_clicks_never_speed_up);
    RUN(pausing_or_reversing_starts_the_hold_again);
    RUN(holding_left_scroll_does_not_speed_up);
    RUN(one_knob_click_delivered_twice_counts_once);
    RUN(separate_knob_clicks_all_count);
    RUN(volume_knob_pulses_by_step_count);
    RUN(lost_release_frame_cannot_leave_a_key_stuck);
    RUN(second_button_releases_the_first);
    RUN(unmapped_signals_are_reported_as_unavailable);
    RUN(ls_decoder_matches_the_published_example);
}

void run_integration_tests(void)
{
    RUN(can_is_configured_silent_at_the_exact_bitrate);
    RUN(can_init_is_retried_after_failure);
    RUN(beacons_version_until_the_head_unit_answers);
    RUN(handshake_gets_an_immediate_ack_then_heartbeat);
    RUN(repeated_handshake_does_not_resend_the_version);
    RUN(head_unit_reboot_triggers_a_resync);
    RUN(version_query_is_answered);
    RUN(unknown_and_corrupt_downlink_is_ignored);
    RUN(steering_key_reaches_the_uart_exactly);
    RUN(keys_work_without_any_handshake);
    RUN(knob_pulses_are_paced_and_balanced);
    RUN(key_flood_cannot_leave_a_press_without_its_release);
    RUN(full_uart_never_cuts_a_frame);
    RUN(reverse_follows_the_car_to_the_output);
    RUN(lights_output_follows_0x450_as_measured_on_the_car);
    RUN(lights_output_turns_off_if_the_message_stops);
    RUN(acc_follows_ignition_with_an_off_delay);
    RUN(acc_goes_off_with_the_key_while_the_bus_stays_awake);
    RUN(acc_falls_back_to_bus_activity_without_an_ignition_frame);
    RUN(coolant_above_127_degrees_is_not_wrapped);
    RUN(acc_stays_off_when_the_bus_wakes_with_the_key_off);
    RUN(acc_still_starts_at_once_when_the_key_is_already_on);
    RUN(invalid_outdoor_reading_keeps_the_last_one);
    RUN(sleeps_after_the_bus_goes_quiet);
    RUN(bus_traffic_postpones_sleep);
    RUN(sleep_waits_for_a_late_acc_off);
    RUN(sleep_can_be_disabled);
    RUN(clock_wraparound_is_harmless);
}
