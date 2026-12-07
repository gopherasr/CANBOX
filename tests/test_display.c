/* The only code that transmits on the car's bus, so tested the hardest. */
#include "app.h"
#include "astra_h.h"
#include "astra_h_display.h"
#include "hal_host.h"
#include "raise.h"
#include "test.h"

#define START_DELAY 3000u
#define REFRESH 5000u

static const can_frame_t *tx(size_t index) { return host_can_tx_frame(index); }

static void start(const char *text)
{
    static app_config_t config;
    config.vehicle = &astra_h_ms_decoder;
    config.headunit = &raise_protocol;
    config.vehicle_output = astra_h_display_output(text);
    config.can_listen_only = false;
    config.sleep_enabled = false;
    host_reset();
    app_init(&config);
}

/* Run with a steady stream of ignition-on frames, so the bus stays awake. */
static void run_car_on(uint32_t ms)
{
    const uint8_t ignition_on[] = { 0x46, 0x03, 0x00, 0x00 };
    for (uint32_t i = 0u; i < ms; i++) {
        if (i % 100u == 0u) {
            host_inject_can(0x4ED, sizeof(ignition_on), ignition_on);
        }
        host_advance_ms(1u);
        (void)app_step();
    }
}

static void flow_control(uint8_t status, uint8_t block_size, uint8_t gap)
{
    const uint8_t data[] = { status, block_size, gap, 0, 0, 0, 0, 0 };
    host_inject_can(0x2C1, sizeof(data), data);
}

/* ---- Message format, against a capture of a real radio ------------------- */

static void builds_the_published_radio_message_exactly(void)
{
    static const uint8_t EXPECTED[] = {
        0xC0, 0x00, 0x2B, 0x03, 0x01, 0x01,
        0x00, 0x20, 0x23, 0x03, 0x00, 0x41, 0x00,
        0x75, 0x00, 0x78, 0x10, 0x0A, 0x00, 0x1B,
        0x00, 0x5B, 0x00, 0x66, 0x00, 0x53, 0x00,
        0x5F, 0x00, 0x67, 0x00, 0x6D, 0x00, 0x41,
        0x00, 0x75, 0x00, 0x78, 0x11, 0x01, 0x00,
        0x20, 0x12, 0x01, 0x00, 0x20,
    };
    const astra_h_display_field_t fields[] = {
        { 0x01, " " },
        { 0x23, "Aux" },
        { 0x10, "\x1B[fS_gmAux" },
        { 0x11, " " },
        { 0x12, " " },
    };
    uint8_t out[128];
    size_t n = astra_h_display_build(fields, 5u, 0xC0, 0x03, out, sizeof(out));
    CHECK_EQ(n, sizeof(EXPECTED));
    CHECK_EQ(n, 0x2E); /* the length in the captured first frame */
    CHECK(memcmp(out, EXPECTED, n) == 0);
}

static void text_message_has_the_expected_layout(void)
{
    uint8_t out[128];
    size_t n = astra_h_display_build_text("Hi", out, sizeof(out));
    static const uint8_t EXPECTED[] = {
        0x40, 0x00, 0x00, 0x03,
        0x10, 0x06, 0x00, 0x1B, 0x00, 0x5B, 0x00, 0x63, 0x00, 0x6D, 0x00, 'H', 0x00, 'i',
        0x11, 0x01, 0x00, ' ',
        0x12, 0x01, 0x00, ' ',
    };
    CHECK_EQ(n, sizeof(EXPECTED));
    CHECK_EQ(out[2], n - 3u);
    CHECK(memcmp(out + 3, EXPECTED + 3, n - 3u) == 0);
}

static void last_frame_is_never_exactly_full(void)
{
    char text[ASTRA_H_DISPLAY_MAX_TEXT + 1u];
    uint8_t out[128];
    for (size_t chars = 1u; chars <= ASTRA_H_DISPLAY_MAX_TEXT; chars++) {
        memset(text, 'x', chars);
        text[chars] = '\0';
        size_t n = astra_h_display_build_text(text, out, sizeof(out));
        CHECK(n != 0u);
        CHECK((n - 6u) % 7u != 0u);
        CHECK_EQ(out[2], n - 3u);
    }
}

static void unsupported_characters_are_replaced(void)
{
    const astra_h_display_field_t field = { 0x10, "a\xC3\xA9" };
    uint8_t out[32];
    size_t n = astra_h_display_build(&field, 1u, 0x40, 0x03, out, sizeof(out));
    CHECK_EQ(n, 12);
    CHECK_EQ(out[7], 'a');
    CHECK_EQ(out[9], '?');
    CHECK_EQ(out[11], '?');
}

static void refuses_text_it_cannot_send(void)
{
    uint8_t out[128];
    char long_text[ASTRA_H_DISPLAY_MAX_TEXT + 2u];
    memset(long_text, 'x', sizeof(long_text) - 1u);
    long_text[sizeof(long_text) - 1u] = '\0';
    CHECK_EQ(astra_h_display_build_text("", out, sizeof(out)), 0);
    CHECK_EQ(astra_h_display_build_text(long_text, out, sizeof(out)), 0);
    CHECK_EQ(astra_h_display_build_text("Hi", out, 8u), 0);
}

/* ---- Sending ------------------------------------------------------------- */

static void waits_for_the_car_before_sending_anything(void)
{
    start("Welcome");
    run_car_on(START_DELAY - 1u);
    CHECK_EQ(host_can_tx_count(), 0);
    run_car_on(3u);
    CHECK_EQ(host_can_tx_count(), 1);
}

static void silent_when_the_ignition_is_off(void)
{
    const uint8_t ignition_off[] = { 0x46, 0x00, 0x00, 0x00 };
    start("Welcome");
    for (uint32_t i = 0u; i < 20000u; i++) {
        if (i % 100u == 0u) {
            host_inject_can(0x4ED, sizeof(ignition_off), ignition_off);
        }
        host_advance_ms(1u);
        (void)app_step();
    }
    CHECK_EQ(host_can_tx_count(), 0);
}

static void silent_when_the_bus_is_asleep(void)
{
    start("Welcome");
    for (uint32_t i = 0u; i < 20000u; i++) {
        host_advance_ms(1u);
        (void)app_step();
    }
    CHECK_EQ(host_can_tx_count(), 0);
}

static void silent_in_listen_only_mode(void)
{
    static app_config_t config;
    const uint8_t ignition_on[] = { 0x46, 0x03, 0x00, 0x00 };
    config.vehicle = &astra_h_ms_decoder;
    config.headunit = &raise_protocol;
    config.vehicle_output = astra_h_display_output("Welcome");
    config.can_listen_only = true;
    host_reset();
    app_init(&config);
    for (uint32_t i = 0u; i < 10000u; i++) {
        if (i % 100u == 0u) {
            host_inject_can(0x4ED, sizeof(ignition_on), ignition_on);
        }
        host_advance_ms(1u);
        (void)app_step();
    }
    CHECK_EQ(host_can_tx_count(), 0);
}

static void first_frame_only_until_the_display_answers(void)
{
    start("Welcome");
    run_car_on(START_DELAY + 10u);
    CHECK_EQ(host_can_tx_count(), 1);
    CHECK_EQ(tx(0)->id, 0x6C1);
    CHECK_EQ(tx(0)->dlc, 8);
    CHECK_EQ(tx(0)->data[0], 0x10);
    CHECK_EQ(tx(0)->data[2], 0x40);
    CHECK_EQ(tx(0)->data[3], 0x00);
    CHECK_EQ(tx(0)->data[5], 0x03);
}

static void whole_message_reassembles_to_what_was_built(void)
{
    uint8_t expected[128];
    uint8_t received[256];
    size_t length = astra_h_display_build_text("Welcome", expected, sizeof(expected));
    size_t got;

    start("Welcome");
    run_car_on(START_DELAY + 1u);
    flow_control(0x30, 0, 0);
    run_car_on(50u);

    CHECK_EQ(tx(0)->data[1], length);
    memcpy(received, &tx(0)->data[2], 6u);
    got = 6u;
    for (size_t i = 1u; i < host_can_tx_count(); i++) {
        CHECK_EQ(tx(i)->id, 0x6C1);
        CHECK_EQ(tx(i)->dlc, 8);
        CHECK_EQ(tx(i)->data[0], 0x20u | (i & 0x0Fu));
        memcpy(&received[got], &tx(i)->data[1], 7u);
        got += 7u;
    }
    CHECK(got >= length);
    CHECK(memcmp(received, expected, length) == 0);
}

static void honours_the_requested_frame_gap(void)
{
    start("Welcome");
    run_car_on(START_DELAY + 1u);
    flow_control(0x30, 0, 20);
    run_car_on(2u);
    CHECK_EQ(host_can_tx_count(), 2);  /* the first consecutive frame goes at once */
    run_car_on(18u);
    CHECK_EQ(host_can_tx_count(), 2);
    run_car_on(4u);
    CHECK_EQ(host_can_tx_count(), 3);
}

static void honours_the_requested_block_size(void)
{
    start("Welcome");
    run_car_on(START_DELAY + 1u);
    flow_control(0x30, 2, 0);
    run_car_on(20u);
    CHECK_EQ(host_can_tx_count(), 3);  /* first frame + a block of two */
    flow_control(0x30, 2, 0);
    run_car_on(20u);
    CHECK_EQ(host_can_tx_count(), 5);
}

static void flow_wait_extends_the_timeout(void)
{
    start("Welcome");
    run_car_on(START_DELAY + 1u);
    run_car_on(150u);
    flow_control(0x31, 0, 0);
    run_car_on(150u);
    CHECK_EQ(host_can_tx_aborts(), 0);
    flow_control(0x30, 0, 0);
    run_car_on(50u);
    CHECK(host_can_tx_count() > 1u);
}

static void display_abort_stops_the_message(void)
{
    start("Welcome");
    run_car_on(START_DELAY + 1u);
    flow_control(0x32, 0, 0);
    run_car_on(100u);
    CHECK_EQ(host_can_tx_count(), 1);
    CHECK_EQ(host_can_tx_aborts(), 1);
}

static void repeats_to_keep_the_text_on_screen(void)
{
    start("Welcome");
    run_car_on(START_DELAY + 1u);
    flow_control(0x30, 0, 0);
    run_car_on(50u);
    size_t frames = host_can_tx_count();
    host_can_tx_clear();
    run_car_on(REFRESH - 100u);
    CHECK_EQ(host_can_tx_count(), 0);
    run_car_on(100u);
    CHECK_EQ(host_can_tx_count(), 1);
    flow_control(0x30, 0, 0);
    run_car_on(50u);
    CHECK_EQ(host_can_tx_count(), frames);
}

static void gives_up_for_good_without_a_display(void)
{
    start("Welcome");
    run_car_on(START_DELAY + 1u);
    run_car_on(5u * REFRESH + 1000u); /* nothing ever answers */
    CHECK_EQ(host_can_tx_count(), 5);
    CHECK_EQ(host_can_tx_aborts(), 5);
    CHECK(astra_h_display_stopped());
    host_can_tx_clear();
    run_car_on(60000u);
    CHECK_EQ(host_can_tx_count(), 0);
}

static void success_resets_the_failure_count(void)
{
    start("Welcome");
    run_car_on(START_DELAY + 1u);
    for (int round = 0; round < 12; round++) {
        if (round % 4 == 3) {
            flow_control(0x30, 0, 0);
        }
        run_car_on(REFRESH);
    }
    CHECK(!astra_h_display_stopped());
}

static void backs_off_for_good_if_a_radio_is_present(void)
{
    const uint8_t radio[] = { 0x10, 0x2E, 0xC0, 0x00, 0x2B, 0x03, 0x01, 0x01 };
    start("Welcome");
    run_car_on(100u);
    host_inject_can(0x6C1, sizeof(radio), radio);
    run_car_on(60000u);
    CHECK(astra_h_display_stopped());
    CHECK_EQ(host_can_tx_count(), 0);
}

static void radio_appearing_mid_message_stops_it(void)
{
    const uint8_t radio[] = { 0x21, 0, 0, 0, 0, 0, 0, 0 };
    start("Welcome");
    run_car_on(START_DELAY + 1u);
    flow_control(0x30, 0, 50);
    host_inject_can(0x6C1, sizeof(radio), radio);
    run_car_on(500u);
    CHECK(astra_h_display_stopped());
    CHECK(host_can_tx_count() <= 2u);
    CHECK_EQ(host_can_tx_aborts(), 1);
}

static void busy_mailboxes_delay_but_do_not_lose_frames(void)
{
    uint8_t expected[128];
    size_t length = astra_h_display_build_text("Welcome", expected, sizeof(expected));
    size_t frames = 1u + (length - 6u + 6u) / 7u;

    start("Welcome");
    run_car_on(START_DELAY + 1u);
    flow_control(0x30, 0, 0);
    host_can_tx_block(true);
    run_car_on(50u);
    CHECK_EQ(host_can_tx_count(), 1);
    host_can_tx_block(false);
    run_car_on(50u);
    CHECK_EQ(host_can_tx_count(), frames);
}

static void only_ever_transmits_to_the_display(void)
{
    start("Welcome");
    run_car_on(START_DELAY + 1u);
    flow_control(0x30, 0, 0);
    run_car_on(200u);
    CHECK(host_can_tx_count() > 1u);
    for (size_t i = 0u; i < host_can_tx_count(); i++) {
        CHECK_EQ(tx(i)->id, 0x6C1);
        CHECK(!tx(i)->extended);
    }
}

static void diagnostics_record_what_happened(void)
{
    uint32_t before = g_display_diag.completed;
    uint32_t attempts = g_display_diag.attempts;
    start("Welcome");
    run_car_on(START_DELAY + 1u);
    flow_control(0x30, 0, 0);
    run_car_on(50u);
    CHECK_EQ(g_display_diag.completed, before + 1u);
    CHECK_EQ(g_display_diag.attempts, attempts + 1u);
    CHECK_EQ(g_app_diag.magic, APP_DIAG_MAGIC);
    CHECK_EQ(g_app_diag.ignition, VEHICLE_IGN_ON);
    CHECK(g_app_diag.frames_total > 0u);
    CHECK_EQ(g_app_diag.frames[0].id, 0x4ED);
    CHECK_EQ(g_app_diag.frames[0].dlc, 4);
    CHECK_EQ(g_app_diag.frames[0].data[1], 0x03);
}

static void experiment_rotates_through_labelled_variants(void)
{
    static app_config_t config;
    static const uint8_t COMMANDS[] = { 0x40, 0x40, 0x40, 0xC0, 0xC0, 0x40 };
    static const uint8_t TYPES[] = { 0x03, 0x03, 0x01, 0x03, 0x03, 0x03 };

    config.vehicle = &astra_h_ms_decoder;
    config.headunit = &raise_protocol;
    config.vehicle_output = astra_h_display_output_experiment("GopheRAS");
    host_reset();
    app_init(&config);
    run_car_on(START_DELAY + 1u);

    for (size_t i = 0u; i < 6u; i++) {
        CHECK_EQ(host_can_tx_count(), 1);
        CHECK_EQ(tx(0)->data[2], COMMANDS[i]);
        CHECK_EQ(tx(0)->data[5], TYPES[i]);
        flow_control(0x30, 0, 0);
        run_car_on(50u);
        host_can_tx_clear();
        run_car_on(REFRESH - 50u);
    }
    CHECK(!astra_h_display_stopped());
    (void)astra_h_display_output("Welcome");
}

static void every_variant_carries_its_number(void)
{
    uint8_t out[128];
    for (unsigned v = 0u; v < ASTRA_H_DISPLAY_VARIANTS; v++) {
        size_t n = astra_h_display_build_variant(v, "GopheRAS", out, sizeof(out));
        bool found = false;
        CHECK(n != 0u);
        CHECK((n - 6u) % 7u != 0u);
        CHECK_EQ(out[2], n - 3u + astra_h_display_variant_length_extra(v));
        for (size_t i = 0u; i + 3u < n; i++) {
            found = found || (out[i] == 0x00 && out[i + 1u] == 'S' && out[i + 2u] == 0x00 && out[i + 3u] == '1' + v);
        }
        CHECK(found);
    }
    CHECK_EQ(astra_h_display_build_variant(ASTRA_H_DISPLAY_VARIANTS, "x", out, sizeof(out)), 0);
}

static void variant_one_matches_ehu32s_layout(void)
{
    uint8_t out[128];
    size_t n = astra_h_display_build_variant(0u, "H", out, sizeof(out));
    static const uint8_t EXPECTED[] = {
        0x40, 0x00, 0x00, 0x03,
        0x10, 0x09, 0x00, 0x1B, 0x00, '[', 0x00, 'f', 0x00, 'S', 0x00, '_', 0x00, 'g', 0x00, 'm',
        0x00, 'H', 0x00, '1',
        0x11, 0x08, 0x00, 0x1B, 0x00, '[', 0x00, 'f', 0x00, 'S', 0x00, '_', 0x00, 'd', 0x00, 'm', 0x00, ' ',
        0x12, 0x08, 0x00, 0x1B, 0x00, '[', 0x00, 'f', 0x00, 'S', 0x00, '_', 0x00, 'd', 0x00, 'm', 0x00, ' ',
    };
    /* The escape byte counts as a character, so the title is 9 and the rest are 8. */
    CHECK_EQ(n, sizeof(EXPECTED));
    CHECK(memcmp(out + 3, EXPECTED + 3, n - 3u) == 0);
    CHECK_EQ(out[2], n - 2u);
}

static void first_frame_carries_the_variant_length_byte(void)
{
    static app_config_t config;
    uint8_t body[128];
    size_t n = astra_h_display_build_variant(0u, "GopheRAS", body, sizeof(body));

    config.vehicle = &astra_h_ms_decoder;
    config.headunit = &raise_protocol;
    config.vehicle_output = astra_h_display_output_experiment("GopheRAS");
    host_reset();
    app_init(&config);
    run_car_on(START_DELAY + 1u);
    CHECK_EQ(tx(0)->data[1], n + 1u);
    (void)astra_h_display_output("Welcome");
}

/* ---- Against the bench recording of the working Raise box ---------------- */

static void start_raise(void)
{
    static app_config_t config;
    config.vehicle = &astra_h_ms_decoder;
    config.headunit = &raise_protocol;
    config.vehicle_output = astra_h_display_output_raise("GopheRAS");
    config.can_listen_only = false;
    config.sleep_enabled = false;
    host_reset();
    app_init(&config);
}

static void raise_key_frames_match_the_head_units_log(void)
{
    /* Read from the Protocol Print photos in img/raise_capture. */
    static const uint8_t LOGGED[][RAISE_KEY_FRAME_SIZE] = {
        { 0x2E, 0x01, 0x02, 0x01, 0x01, 0xFA },
        { 0x2E, 0x01, 0x02, 0x01, 0x00, 0xFB },
        { 0x2E, 0x01, 0x02, 0x02, 0x01, 0xF9 },
        { 0x2E, 0x01, 0x02, 0x02, 0x00, 0xFA },
        { 0x2E, 0x01, 0x02, 0x03, 0x01, 0xF8 },
        { 0x2E, 0x01, 0x02, 0x03, 0x02, 0xF7 },
        { 0x2E, 0x01, 0x02, 0x03, 0x00, 0xF9 },
        { 0x2E, 0x01, 0x02, 0x04, 0x01, 0xF7 },
        { 0x2E, 0x01, 0x02, 0x04, 0x02, 0xF6 },
        { 0x2E, 0x01, 0x02, 0x04, 0x00, 0xF8 },
        { 0x2E, 0x01, 0x02, 0x05, 0x01, 0xF6 },
        { 0x2E, 0x01, 0x02, 0x05, 0x02, 0xF5 },
        { 0x2E, 0x01, 0x02, 0x05, 0x00, 0xF7 },
        { 0x2E, 0x01, 0x02, 0x07, 0x01, 0xF4 },
        { 0x2E, 0x01, 0x02, 0x07, 0x02, 0xF3 },
    };
    for (size_t i = 0u; i < sizeof(LOGGED) / sizeof(LOGGED[0]); i++) {
        uint8_t out[RAISE_KEY_FRAME_SIZE];
        CHECK_EQ(raise_build_key_frame(LOGGED[i][3], LOGGED[i][4], out, sizeof(out)), RAISE_KEY_FRAME_SIZE);
        CHECK(memcmp(out, LOGGED[i], sizeof(out)) == 0);
    }
    uint8_t small[RAISE_KEY_FRAME_SIZE - 1u];
    CHECK_EQ(raise_build_key_frame(0x01, 0x01, small, sizeof(small)), 0u);
}

static void raise_acknowledges_each_valid_frame_from_the_head_unit(void)
{
    static const uint8_t WELCOME[] = {
        0x2E, 0xC0, 0x0D, 0x08, 0x20, 0x57, 0x45, 0x4C, 0x43, 0x4F, 0x4D, 0x45, 0x20, 0x20, 0x20, 0x20, 0x7E,
    };
    size_t length = 0u;

    start_raise();
    host_inject_uart(WELCOME, sizeof(WELCOME));
    run_car_on(2u);
    const uint8_t *output = host_uart_output(&length);
    CHECK_EQ(length, 1u);
    CHECK_EQ(output[0], 0xFF);
}

static void raise_ignores_a_frame_with_a_bad_checksum_then_recovers(void)
{
    static const uint8_t BAD[] = { 0x2E, 0x81, 0x01, 0x01, 0x7D };
    static const uint8_t GOOD[] = { 0x2E, 0xC0, 0x01, 0x20, 0x1E };
    size_t length = 0u;

    start_raise();
    host_inject_uart(BAD, sizeof(BAD));
    run_car_on(2u);
    (void)host_uart_output(&length);
    CHECK_EQ(length, 0u);

    host_inject_uart(GOOD, sizeof(GOOD));
    run_car_on(2u);
    (void)host_uart_output(&length);
    CHECK_EQ(length, 1u);
}

static void raise_recovers_when_a_frame_stops_halfway(void)
{
    static const uint8_t PARTIAL[] = { 0x2E, 0xC0, 0x40, 0x01 };
    static const uint8_t GOOD[] = { 0x2E, 0xC0, 0x01, 0x20, 0x1E };
    size_t length = 0u;

    start_raise();
    host_inject_uart(PARTIAL, sizeof(PARTIAL));
    run_car_on(200u);
    host_inject_uart(GOOD, sizeof(GOOD));
    run_car_on(2u);
    (void)host_uart_output(&length);
    CHECK_EQ(length, 1u);
}

static void raise_answers_the_version_query_as_the_real_box_did(void)
{
    static const uint8_t QUERY[] = { 0x2E, 0x81, 0x01, 0x01, 0x7C };
    static const uint8_t REPLY[] = {
        0xFF, 0x2E, 0x7F, 0x13, 0x47, 0x2D, 0x4F, 0x50, 0x2D, 0x52, 0x5A, 0x2D, 0x35, 0x35,
        0x2D, 0x30, 0x30, 0x30, 0x32, 0x2D, 0x42, 0x31, 0x00, 0x5B,
    };
    size_t length = 0u;

    start_raise();
    host_inject_uart(QUERY, sizeof(QUERY));
    run_car_on(2u);
    const uint8_t *output = host_uart_output(&length);
    CHECK_EQ(length, sizeof(REPLY));
    CHECK(memcmp(output, REPLY, sizeof(REPLY)) == 0);
}

static void raise_outside_temp_frame_follows_the_reference_layout(void)
{
    static const struct {
        int16_t tenths;
        uint8_t value;
        uint8_t checksum;
    } CASES[] = {
        { 60, 0x06, 0x6F },   /* 6.0 C, the reading captured from this car */
        { 64, 0x06, 0x6F },   /* rounds down */
        { 65, 0x07, 0x6E },   /* rounds up */
        { 0, 0x00, 0x75 },
        { -4, 0x00, 0x75 },   /* rounds to zero, not to -1 */
        { -10, 0xFF, 0x76 },  /* -1 C */
        { -160, 0xF0, 0x85 }, /* the coldest the head unit decodes as negative */
        { -250, 0xF0, 0x85 }, /* colder is limited, or it would read as +231 C */
        { 875, 0x58, 0x1D },  /* 87.5 C rounds to 88 */
        { 1500, 0x96, 0xDF }, /* 150 C: engine temperatures fit */
        { 2500, 0xEF, 0x86 }, /* limited to 239 C, the highest the head unit reads as positive */
    };
    for (size_t i = 0u; i < sizeof(CASES) / sizeof(CASES[0]); i++) {
        uint8_t out[RAISE_OUTSIDE_TEMP_FRAME_SIZE];
        const uint8_t expected[RAISE_OUTSIDE_TEMP_FRAME_SIZE] = {
            0x2E, 0x03, 0x07, 0x80, 0x00, 0x00, 0x00, 0x00, CASES[i].value, 0x00, CASES[i].checksum,
        };
        CHECK_EQ(raise_build_outside_temp_frame(CASES[i].tenths, out, sizeof(out)), sizeof(out));
        CHECK(memcmp(out, expected, sizeof(out)) == 0);
    }
    uint8_t small[RAISE_OUTSIDE_TEMP_FRAME_SIZE - 1u];
    CHECK_EQ(raise_build_outside_temp_frame(60, small, sizeof(small)), 0u);
}

/* Raw 0x683 byte 2 is (degrees C + 40) * 2. */
static void inject_outside_temp(uint8_t raw)
{
    const uint8_t data[] = { 0x46, 0x01, raw };
    host_inject_can(0x683, sizeof(data), data);
}

static size_t temp_frames_sent(void)
{
    size_t length = 0u;
    size_t frames = 0u;
    const uint8_t *output = host_uart_output(&length);
    for (size_t i = 0u; i + 2u < length; i++) {
        if (output[i] == 0x2E && output[i + 1u] == 0x03 && output[i + 2u] == 0x07) {
            frames++;
        }
    }
    return frames;
}

static void raise_sends_outside_temp_only_when_it_is_known_and_has_changed(void)
{
    start_raise();
    run_car_on(100u);
    CHECK_EQ(temp_frames_sent(), 0u);

    inject_outside_temp(0x5C); /* 6.0 C, captured from this car */
    run_car_on(5u);
    CHECK_EQ(temp_frames_sent(), 1u);

    run_car_on(60000u);
    CHECK_EQ(temp_frames_sent(), 1u);

    inject_outside_temp(0x5D); /* 6.5 C: a small wobble */
    run_car_on(5u);
    CHECK_EQ(temp_frames_sent(), 1u);

    inject_outside_temp(0x5E); /* 7.0 C */
    run_car_on(5u);
    CHECK_EQ(temp_frames_sent(), 2u);
}

static void raise_sends_outside_temp_again_when_the_head_unit_asks(void)
{
    static const uint8_t START[] = { 0x2E, 0x81, 0x01, 0x01, 0x7C };
    static const uint8_t REQUEST_AC[] = { 0x2E, 0x90, 0x02, 0x03, 0xFF, 0x6B };
    static const uint8_t REQUEST_DOORS[] = { 0x2E, 0x90, 0x02, 0x24, 0xFF, 0x4A };

    start_raise();
    inject_outside_temp(0x5C);
    run_car_on(5u);
    CHECK_EQ(temp_frames_sent(), 1u);

    host_inject_uart(START, sizeof(START));
    run_car_on(5u);
    CHECK_EQ(temp_frames_sent(), 2u);

    host_inject_uart(REQUEST_AC, sizeof(REQUEST_AC));
    run_car_on(5u);
    CHECK_EQ(temp_frames_sent(), 3u);

    host_inject_uart(REQUEST_DOORS, sizeof(REQUEST_DOORS));
    run_car_on(5u);
    CHECK_EQ(temp_frames_sent(), 3u);
}

/* 0x4EC: byte 1 is 07 with the key on, byte 2 is the coolant in degrees C + 40. */
static void inject_coolant(uint8_t status, uint8_t raw)
{
    const uint8_t data[] = { 0x46, status, raw };
    host_inject_can(0x4EC, sizeof(data), data);
}

static uint8_t last_temp_sent(void)
{
    size_t length = 0u;
    uint8_t value = 0u;
    const uint8_t *output = host_uart_output(&length);
    for (size_t i = 0u; i + 8u < length; i++) {
        if (output[i] == 0x2E && output[i + 1u] == 0x03 && output[i + 2u] == 0x07) {
            value = output[i + 8u];
        }
    }
    return value;
}

static void raise_can_send_engine_temp_in_place_of_outside_temp(void)
{
    raise_set_temp_shows_coolant(true);
    start_raise();
    inject_outside_temp(0x5C); /* outside temperature alone sends nothing now */
    run_car_on(5u);
    CHECK_EQ(temp_frames_sent(), 0u);

    inject_coolant(0x06, 0xFF); /* junk while byte 1 is not 07 */
    run_car_on(5u);
    CHECK_EQ(temp_frames_sent(), 0u);

    inject_coolant(0x07, 0x82); /* 90 C */
    run_car_on(5u);
    CHECK_EQ(temp_frames_sent(), 1u);
    CHECK_EQ(last_temp_sent(), 90u);

    inject_coolant(0x07, 0x82); /* unchanged: nothing more */
    run_car_on(5u);
    CHECK_EQ(temp_frames_sent(), 1u);

    inject_coolant(0x07, 0xA0); /* 120 C, above the old 100 C limit */
    run_car_on(5u);
    CHECK_EQ(temp_frames_sent(), 2u);
    CHECK_EQ(last_temp_sent(), 120u);

    inject_coolant(0x07, 0x1E); /* -10 C */
    run_car_on(5u);
    CHECK_EQ(last_temp_sent(), 0xF6u);

    raise_set_temp_shows_coolant(false);
    start_raise();
    inject_coolant(0x07, 0x82);
    run_car_on(5u);
    CHECK_EQ(temp_frames_sent(), 0u);
    inject_outside_temp(0x5C);
    run_car_on(5u);
    CHECK_EQ(last_temp_sent(), 6u);
}

/* A button held while the wheel reports many steps at once used to overrun the key queue,
 * which then looked empty: every queued key was lost, the button's press included. */
static void held_button_survives_a_flood_of_wheel_steps(void)
{
    const uint8_t press[] = { 0x01, 0x91, 0x00 };
    const uint8_t knob[] = { 0x08, 0x93, 0x07 };
    const uint8_t release[] = { 0x00, 0x91, 0x01 };
    size_t length = 0u;

    raise_set_key_scan_test(false);
    start_raise();
    run_car_on(5u);
    host_uart_output_clear();
    host_inject_can(0x206, sizeof(press), press);
    host_inject_can(0x206, sizeof(knob), knob);
    host_inject_can(0x206, sizeof(release), release);
    run_car_on(2000u);

    const uint8_t *output = host_uart_output(&length);
    /* Next (04) pressed, six of the seven volume steps (one refused to keep room), next released. */
    CHECK_EQ(length, 14u * RAISE_KEY_FRAME_SIZE);
    CHECK_EQ(output[3], 0x04);
    CHECK_EQ(output[4], RAISE_KEY_PRESSED);
    for (size_t i = 1u; i < 13u; i++) {
        CHECK_EQ(output[i * RAISE_KEY_FRAME_SIZE + 3u], 0x01);
        CHECK_EQ(output[i * RAISE_KEY_FRAME_SIZE + 4u], (i % 2u == 1u) ? RAISE_KEY_PRESSED : RAISE_KEY_RELEASED);
    }
    CHECK_EQ(output[13u * RAISE_KEY_FRAME_SIZE + 3u], 0x04);
    CHECK_EQ(output[13u * RAISE_KEY_FRAME_SIZE + 4u], RAISE_KEY_RELEASED);

    /* And the queue still works afterwards. */
    host_uart_output_clear();
    host_inject_can(0x206, sizeof(press), press);
    run_car_on(10u);
    (void)host_uart_output(&length);
    CHECK_EQ(length, RAISE_KEY_FRAME_SIZE);
}

static void key_scan_test_moves_to_a_new_code_after_each_press(void)
{
    const uint8_t press[] = { 0x01, 0x82, 0x00 };
    const uint8_t release[] = { 0x00, 0x82, 0x01 };
    const uint8_t other[] = { 0x01, 0x91, 0x00 };
    const uint8_t other_release[] = { 0x00, 0x91, 0x01 };
    static const uint8_t EXPECTED[] = { 0x0C, 0x0A, 0x0B };
    size_t length = 0u;

    raise_set_key_scan_test(true);
    start_raise();
    for (size_t i = 0u; i < sizeof(EXPECTED); i++) {
        host_uart_output_clear();
        host_inject_can(0x206, sizeof(press), press);
        run_car_on(60u);
        host_inject_can(0x206, sizeof(release), release);
        run_car_on(60u);
        const uint8_t *output = host_uart_output(&length);
        CHECK_EQ(length, 2u * RAISE_KEY_FRAME_SIZE);
        CHECK_EQ(output[3], EXPECTED[i]);
        CHECK_EQ(output[4], RAISE_KEY_PRESSED);
        CHECK_EQ(output[RAISE_KEY_FRAME_SIZE + 3u], EXPECTED[i]); /* released with the same code */
        CHECK_EQ(output[RAISE_KEY_FRAME_SIZE + 4u], RAISE_KEY_RELEASED);
    }

    /* Other buttons keep their codes during the test. */
    host_uart_output_clear();
    host_inject_can(0x206, sizeof(other), other);
    run_car_on(60u);
    host_inject_can(0x206, sizeof(other_release), other_release);
    run_car_on(60u);
    CHECK_EQ(host_uart_output(&length)[3], 0x04);
    raise_set_key_scan_test(false);
}

static void steering_frame_decodes_with_the_reference_formula(void)
{
    static const int16_t ANGLES[] = { 0, 16, -16, -1, 8640, -8640 };
    for (size_t i = 0u; i < sizeof(ANGLES) / sizeof(ANGLES[0]); i++) {
        uint8_t f[RAISE_STEERING_FRAME_SIZE];
        CHECK_EQ(raise_build_steering_frame(ANGLES[i], f, sizeof(f)), sizeof(f));
        CHECK_EQ(f[0], 0x2E);
        CHECK_EQ(f[1], 0x26);
        CHECK_EQ(f[2], 0x02);
        /* The GM source's decoder, as published: */
        int low = f[3];
        int high = f[4];
        int decoded = high >= 128 ? -(256 * (255 - high) + (256 - low)) : 256 * high + low;
        CHECK_EQ(decoded, ANGLES[i]);
        CHECK_EQ((unsigned)(f[1] + f[2] + f[3] + f[4]) & 0xFFu, (unsigned)(f[5] ^ 0xFFu));
    }
    uint8_t small[RAISE_STEERING_FRAME_SIZE - 1u];
    CHECK_EQ(raise_build_steering_frame(0, small, sizeof(small)), 0u);
}

static size_t steering_frames_sent(int *lowest, int *highest)
{
    size_t length = 0u;
    size_t frames = 0u;
    const uint8_t *output = host_uart_output(&length);
    *lowest = 32767;
    *highest = -32768;
    for (size_t i = 0u; i + 5u < length; i++) {
        if (output[i] == 0x2E && output[i + 1u] == 0x26 && output[i + 2u] == 0x02) {
            int value = (int16_t)(uint16_t)(output[i + 3u] | output[i + 4u] << 8);
            *lowest = value < *lowest ? value : *lowest;
            *highest = value > *highest ? value : *highest;
            frames++;
        }
    }
    return frames;
}

static void run_in_gear(uint8_t status_byte, uint32_t ms)
{
    const uint8_t motion[] = { 0x46, 0x0F, 0x00, 0x00, 0x00, 0x00, status_byte };
    for (uint32_t i = 0u; i < ms; i++) {
        if (i % 50u == 0u) {
            host_inject_can(0x4E8, sizeof(motion), motion);
        }
        host_advance_ms(1u);
        (void)app_step();
    }
}

static void sweep_test_sends_the_full_range_only_in_reverse(void)
{
    int lowest;
    int highest;

    raise_set_steering_sweep_test(true);
    start_raise();
    run_in_gear(0x00, 3000u);
    CHECK_EQ(steering_frames_sent(&lowest, &highest), 0u);

    run_in_gear(0x04, 8000u);
    size_t frames = steering_frames_sent(&lowest, &highest);
    CHECK(frames >= 78u && frames <= 82u); /* ten a second */
    CHECK(lowest <= -8500);
    CHECK(highest >= 8500);

    host_uart_output_clear();
    run_in_gear(0x00, 3000u);
    CHECK_EQ(steering_frames_sent(&lowest, &highest), 0u);
    raise_set_steering_sweep_test(false);
}

static void nothing_is_sent_without_a_steering_reading(void)
{
    int lowest;
    int highest;

    raise_set_steering_sweep_test(false);
    start_raise();
    run_in_gear(0x04, 3000u);
    CHECK_EQ(steering_frames_sent(&lowest, &highest), 0u);
}

static void raise_repeats_a_held_button_until_release(void)
{
    const uint8_t press[] = { 0x01, 0x91, 0x00 };
    const uint8_t release[] = { 0x00, 0x91, 0x01 };
    size_t length = 0u;

    start_raise();
    host_inject_can(0x206, sizeof(press), press);
    run_car_on(10u);
    host_inject_can(0x206, sizeof(press), press); /* the car repeats it */
    run_car_on(95u);
    host_inject_can(0x206, sizeof(press), press);
    run_car_on(100u);
    host_inject_can(0x206, sizeof(release), release);
    run_car_on(50u);
    const uint8_t *output = host_uart_output(&length);
    CHECK_EQ(length, 4u * RAISE_KEY_FRAME_SIZE);
    CHECK_EQ(output[0u * RAISE_KEY_FRAME_SIZE + 3u], 0x04);
    CHECK_EQ(output[0u * RAISE_KEY_FRAME_SIZE + 4u], RAISE_KEY_PRESSED);
    CHECK_EQ(output[1u * RAISE_KEY_FRAME_SIZE + 4u], RAISE_KEY_HELD);
    CHECK_EQ(output[2u * RAISE_KEY_FRAME_SIZE + 4u], RAISE_KEY_HELD);
    CHECK_EQ(output[3u * RAISE_KEY_FRAME_SIZE + 4u], RAISE_KEY_RELEASED);

    host_uart_output_clear();
    run_car_on(500u);
    (void)host_uart_output(&length);
    CHECK_EQ(length, 0u);
}

static void raise_wheel_buttons_reach_the_head_unit_as_recorded(void)
{
    static const struct {
        uint8_t can[3];
        uint8_t code;
    } CASES[] = {
        { { 0x08, 0x93, 0x01 }, 0x01 }, /* volume up */
        { { 0x08, 0x93, 0xFF }, 0x02 }, /* volume down */
        { { 0x01, 0x91, 0x00 }, 0x04 }, /* right up: next */
        { { 0x01, 0x92, 0x00 }, 0x03 }, /* right down: previous */
        { { 0x01, 0x82, 0x00 }, 0x05 }, /* left lower: phone */
        { { 0x01, 0x81, 0x00 }, 0x07 }, /* left upper: mute */
        { { 0x08, 0x83, 0x01 }, 0x09 }, /* left scroll up, when enabled */
        { { 0x08, 0x83, 0xFF }, 0x08 }, /* left scroll down, when enabled */
    };
    raise_set_left_scroll_keys(true);
    for (size_t i = 0u; i < sizeof(CASES) / sizeof(CASES[0]); i++) {
        size_t length = 0u;
        start_raise();
        host_inject_can(0x206, 3u, CASES[i].can);
        run_car_on(10u);
        const uint8_t *output = host_uart_output(&length);
        CHECK(length >= RAISE_KEY_FRAME_SIZE);
        CHECK_EQ(output[3], CASES[i].code);
        CHECK_EQ(output[4], RAISE_KEY_PRESSED);
    }
    raise_set_left_scroll_keys(false);
}

static void left_scroll_wheel_sends_nothing_unless_enabled(void)
{
    const uint8_t up[] = { 0x08, 0x83, 0x01 };
    const uint8_t down[] = { 0x08, 0x83, 0xFF };
    const uint8_t next[] = { 0x01, 0x91, 0x00 };
    size_t length = 0u;

    raise_set_left_scroll_keys(false);
    start_raise();
    host_inject_can(0x206, sizeof(up), up);
    run_car_on(200u);
    host_inject_can(0x206, sizeof(down), down);
    run_car_on(200u);
    (void)host_uart_output(&length);
    CHECK_EQ(length, 0u);

    /* The other buttons still work. */
    host_inject_can(0x206, sizeof(next), next);
    run_car_on(10u);
    CHECK_EQ(host_uart_output(&length)[3], 0x04);
}

static void raise_volume_step_is_followed_by_a_release(void)
{
    const uint8_t step[] = { 0x08, 0x93, 0x01 };
    size_t length = 0u;
    start_raise();
    host_inject_can(0x206, sizeof(step), step);
    run_car_on(100u);
    const uint8_t *output = host_uart_output(&length);
    CHECK_EQ(length, 2u * RAISE_KEY_FRAME_SIZE);
    CHECK_EQ(output[3], 0x01);
    CHECK_EQ(output[4], RAISE_KEY_PRESSED);
    CHECK_EQ(output[RAISE_KEY_FRAME_SIZE + 3u], 0x01);
    CHECK_EQ(output[RAISE_KEY_FRAME_SIZE + 4u], RAISE_KEY_RELEASED);
}

static void raise_sends_nothing_with_no_key(void)
{
    size_t length = 0u;
    start_raise();
    run_car_on(5000u);
    (void)host_uart_output(&length);
    CHECK_EQ(length, 0u);
}

static void raise_message_differs_from_the_recording_only_in_the_word(void)
{
    static const uint8_t RECORDED[] = {
        0x40, 0x00, 0x3F, 0x03, 0x10, 0x18,
        0x00, 0x1B, 0x00, 0x5B, 0x00, 0x66, 0x00,
        0x53, 0x00, 0x5F, 0x00, 0x67, 0x00, 0x6D,
        0x00, 0x20, 0x00, 0x20, 0x00, 'W', 0x00,
        'E', 0x00, 'L', 0x00, 'C', 0x00, 'O',
        0x00, 'M', 0x00, 'E', 0x00, '!', 0x00,
        0x20, 0x00, 0x20, 0x00, 0x20, 0x00, 0x20,
        0x20, 0x00, 0x20, 0x00, 0x20, 0x00, 0x20,
        0x64, 0x00, 0x6D, 0x00, 0x20, 0x00, 0x4D,
        0x00, 0x41, 0x00, 0x4E, 0x00, 0x21, 0x00,
    };
    uint8_t out[128];
    CHECK_EQ(astra_h_display_build_raise("WELCOME!", out, sizeof(out)), sizeof(RECORDED));
    CHECK(memcmp(out, RECORDED, sizeof(RECORDED)) == 0);

    CHECK_EQ(astra_h_display_build_raise("GOPHERAS", out, sizeof(out)), sizeof(RECORDED));
    CHECK_EQ(out[25], 'G');
    CHECK_EQ(out[39], 'S');

    CHECK_EQ(astra_h_display_build_raise("Hi", out, sizeof(out)), sizeof(RECORDED));
    CHECK_EQ(out[27], 'i');
    CHECK_EQ(out[29], ' ');
    CHECK_EQ(out[39], ' ');

    CHECK_EQ(astra_h_display_build_raise("", out, sizeof(out)), 0u);
    CHECK_EQ(astra_h_display_build_raise("TooLongXX", out, sizeof(out)), 0u);
    CHECK_EQ(astra_h_display_build_raise("WELCOME!", out, 68u), 0u);
}

static void raise_output_sends_its_frames_on_the_bus(void)
{
    start_raise();
    run_car_on(START_DELAY + 1u);
    CHECK_EQ(host_can_tx_count(), 2u);
    CHECK_EQ(tx(0)->id, 0x691);
    const uint8_t periodic[] = { 0x41, 0x00, 0x60, 0x0D, 0x82, 0x00, 0x40, 0x4E };
    CHECK(memcmp(tx(0)->data, periodic, sizeof(periodic)) == 0);
    CHECK_EQ(tx(1)->id, 0x6C1);
    CHECK_EQ(tx(1)->data[0], 0x10);
    CHECK_EQ(tx(1)->data[1], 0x42);

    flow_control(0x30, 0x00, 0x02);
    run_car_on(50u);
    CHECK_EQ(host_can_tx_count(), 11u); /* first frame, 691 and nine more */
    const can_frame_t *last = tx(10);
    CHECK_EQ(last->data[0], 0x29);
    const uint8_t tail[] = { 0x00, 0x41, 0x00, 0x4E, 0x00, 0x21, 0x00 };
    CHECK(memcmp(&last->data[1], tail, sizeof(tail)) == 0);
}

static void raise_periodic_frame_repeats_and_stops_with_the_key(void)
{
    const uint8_t ignition_off[] = { 0x46, 0x00, 0x00, 0x00 };
    size_t count = 0u;

    start_raise();
    run_car_on(START_DELAY + 1u);
    flow_control(0x30, 0x00, 0x02);
    run_car_on(3100u);
    for (size_t i = 0u; i < host_can_tx_count(); i++) {
        count += tx(i)->id == 0x691 ? 1u : 0u;
    }
    CHECK_EQ(count, 2u);

    host_inject_can(0x4ED, sizeof(ignition_off), ignition_off);
    for (uint32_t i = 0u; i < 100u; i++) {
        host_advance_ms(1u);
        (void)app_step();
    }
    host_can_tx_clear();
    for (uint32_t i = 0u; i < 10000u; i++) {
        if (i % 100u == 0u) {
            host_inject_can(0x4ED, sizeof(ignition_off), ignition_off);
        }
        host_advance_ms(1u);
        (void)app_step();
    }
    CHECK_EQ(host_can_tx_count(), 0u);
}

static void another_radio_on_0x691_makes_it_back_off(void)
{
    const uint8_t data[8] = { 0x41 };
    start_raise();
    run_car_on(100u);
    host_inject_can(0x691, sizeof(data), data);
    run_car_on(10000u);
    CHECK_EQ(host_can_tx_count(), 0u);
    CHECK(astra_h_display_stopped());
}

/* ---- Startup message ------------------------------------------------------ */

static void start_startup_message(void)
{
    static app_config_t config;
    config.vehicle = &astra_h_ms_decoder;
    config.headunit = &raise_protocol;
    config.vehicle_output = astra_h_display_output_raise_startup("GopheRAS");
    config.can_listen_only = false;
    config.sleep_enabled = false;
    host_reset();
    app_init(&config);
}

/* 0x4EC as on the real car: byte 1 is 07 with the key on and 00 with it off. */
static void run_with_key(bool on, uint32_t ms)
{
    const uint8_t data[] = { 0x46, on ? 0x07 : 0x00, 0x82, 0x1C, 0x06 };
    for (uint32_t i = 0u; i < ms; i++) {
        if (i % 100u == 0u) {
            host_inject_can(0x4EC, sizeof(data), data);
        }
        host_advance_ms(1u);
        (void)app_step();
    }
}

static void startup_message_is_sent_once_then_the_box_is_silent(void)
{
    start_startup_message();
    run_with_key(true, START_DELAY + 1u);
    CHECK_EQ(host_can_tx_count(), 2u); /* 0x691, then the first frame */
    flow_control(0x30, 0x00, 0x02);
    run_with_key(true, 50u);
    CHECK_EQ(host_can_tx_count(), 11u);
    CHECK_EQ(tx(4)->data[6], 'G'); /* message byte 25, where the word starts */

    host_can_tx_clear();
    run_with_key(true, 60000u);
    CHECK_EQ(host_can_tx_count(), 0u);
}

static void startup_message_is_not_repeated_by_cranking(void)
{
    start_startup_message();
    run_with_key(true, START_DELAY + 1u);
    flow_control(0x30, 0x00, 0x02);
    run_with_key(true, 50u);
    host_can_tx_clear();

    run_with_key(false, 900u); /* measured: reads as off for about 0.9 s while cranking */
    run_with_key(true, 30000u);
    CHECK_EQ(host_can_tx_count(), 0u);
}

static void startup_message_returns_at_the_next_key_on(void)
{
    start_startup_message();
    run_with_key(true, START_DELAY + 1u);
    flow_control(0x30, 0x00, 0x02);
    run_with_key(true, 50u);
    host_can_tx_clear();

    run_with_key(false, 10000u);
    CHECK_EQ(host_can_tx_count(), 0u);
    run_with_key(true, START_DELAY + 1u);
    CHECK_EQ(host_can_tx_count(), 2u);
}

static void startup_message_is_retried_until_the_display_answers(void)
{
    start_startup_message();
    run_with_key(true, START_DELAY + 1u); /* first try: no answer */
    run_with_key(true, REFRESH);          /* second try */
    flow_control(0x30, 0x00, 0x02);
    run_with_key(true, 50u);
    host_can_tx_clear();
    run_with_key(true, 30000u);
    CHECK_EQ(host_can_tx_count(), 0u);
    CHECK(!astra_h_display_stopped());
}

/* A failed crystal leaves the chip on its internal oscillator, which is too inaccurate
 * to take part in the car's bus. */
static void without_its_crystal_the_box_only_listens(void)
{
    static app_config_t config;
    config.vehicle = &astra_h_ms_decoder;
    config.headunit = &raise_protocol;
    config.vehicle_output = astra_h_display_output_raise_startup("GopheRAS");
    config.can_listen_only = false;
    config.sleep_enabled = false;
    host_reset();
    host_set_clock_degraded(true);
    app_init(&config);
    CHECK(host_can_config()->listen_only);
    run_with_key(true, 20000u);
    CHECK_EQ(host_can_tx_count(), 0u);

    start_startup_message();
    CHECK(!host_can_config()->listen_only);
}

/* The bus awake but no ignition frame at all: just woken, or the frame has gone quiet.
 * That is not "key on", so nothing is sent. */
static void silent_while_the_ignition_is_unknown(void)
{
    const uint8_t outdoor[] = { 0x46, 0x01, 0x60 }; /* keeps the bus awake, says nothing about the key */
    start("Welcome");
    for (uint32_t i = 0u; i < 20000u; i++) {
        if (i % 100u == 0u) {
            host_inject_can(0x683, sizeof(outdoor), outdoor);
        }
        host_advance_ms(1u);
        (void)app_step();
    }
    CHECK_EQ(app_vehicle_state()->ignition, VEHICLE_IGN_UNKNOWN);
    CHECK_EQ(host_can_tx_count(), 0);
}

/* The key goes off between the first frame and the display's answer: the message is
 * dropped there, and a late answer does not restart it. */
static void key_off_mid_message_stops_it(void)
{
    const uint8_t ignition_off[] = { 0x46, 0x00, 0x00, 0x00 };
    start("Welcome");
    run_car_on(START_DELAY + 1u);
    CHECK_EQ(host_can_tx_count(), 1);
    uint32_t aborts = host_can_tx_aborts();

    host_inject_can(0x4ED, sizeof(ignition_off), ignition_off);
    host_advance_ms(1u);
    (void)app_step();
    CHECK_EQ(host_can_tx_aborts(), aborts + 1u);

    flow_control(0x30, 0, 0);
    for (uint32_t i = 0u; i < 1000u; i++) {
        if (i % 100u == 0u) {
            host_inject_can(0x4ED, sizeof(ignition_off), ignition_off);
        }
        host_advance_ms(1u);
        (void)app_step();
    }
    CHECK_EQ(host_can_tx_count(), 1);
    CHECK(!astra_h_display_stopped());
}

/* A controller that did not start is never handed a frame. */
static void nothing_is_queued_while_can_is_down(void)
{
    static app_config_t config;
    config.vehicle = &astra_h_ms_decoder;
    config.headunit = &raise_protocol;
    config.vehicle_output = astra_h_display_output_raise_startup("GopheRAS");
    config.can_listen_only = false;
    config.sleep_enabled = false;
    host_reset();
    host_can_set_init_result(false);
    app_init(&config);
    run_with_key(true, 20000u);
    CHECK(host_can_init_calls() > 1u); /* still retrying */
    CHECK_EQ(host_can_tx_count(), 0);
}

/* Whatever the head unit sends, valid frames of every command or line noise, none of it
 * reaches the car's bus: the serial side has no path to CAN. */
static void feed_head_unit_traffic(void)
{
    uint32_t seed = 12345u;
    for (unsigned cmd = 0u; cmd < 256u; cmd++) {
        uint8_t data[16];
        uint8_t frame[16 + RAISE_FRAME_OVERHEAD];
        uint8_t len = (uint8_t)(cmd % 16u);
        for (uint8_t i = 0u; i < len; i++) {
            seed = seed * 1103515245u + 12345u;
            data[i] = (uint8_t)(seed >> 16);
        }
        size_t size = raise_build_frame((uint8_t)cmd, data, len, frame, sizeof(frame));
        host_inject_uart(frame, size);
        uint8_t noise[8];
        for (size_t i = 0u; i < sizeof(noise); i++) {
            seed = seed * 1103515245u + 12345u;
            noise[i] = (uint8_t)(seed >> 16);
        }
        host_inject_uart(noise, sizeof(noise));
        run_with_key(true, 5u);
        host_uart_output_clear();
    }
}

static void head_unit_traffic_never_reaches_the_bus(void)
{
    static app_config_t config;
    config.vehicle = &astra_h_ms_decoder;
    config.headunit = &raise_protocol;
    config.vehicle_output = NULL; /* BOARD_DISPLAY_TEXT deleted */
    config.can_listen_only = false;
    config.sleep_enabled = false;
    host_reset();
    app_init(&config);
    feed_head_unit_traffic();
    run_with_key(true, 10000u);
    CHECK_EQ(host_can_tx_count(), 0);

    /* With the startup message, once it is out the box stays silent whatever arrives. */
    start_startup_message();
    run_with_key(true, START_DELAY + 1u);
    flow_control(0x30, 0x00, 0x02);
    run_with_key(true, 50u);
    CHECK_EQ(host_can_tx_count(), 11u);
    host_can_tx_clear();
    feed_head_unit_traffic();
    run_with_key(true, 10000u);
    CHECK_EQ(host_can_tx_count(), 0);
}

void run_display_tests(void)
{
    RUN(startup_message_is_sent_once_then_the_box_is_silent);
    RUN(startup_message_is_not_repeated_by_cranking);
    RUN(startup_message_returns_at_the_next_key_on);
    RUN(startup_message_is_retried_until_the_display_answers);
    RUN(without_its_crystal_the_box_only_listens);
    RUN(raise_key_frames_match_the_head_units_log);
    RUN(raise_acknowledges_each_valid_frame_from_the_head_unit);
    RUN(raise_ignores_a_frame_with_a_bad_checksum_then_recovers);
    RUN(raise_recovers_when_a_frame_stops_halfway);
    RUN(raise_answers_the_version_query_as_the_real_box_did);
    RUN(raise_outside_temp_frame_follows_the_reference_layout);
    RUN(raise_sends_outside_temp_only_when_it_is_known_and_has_changed);
    RUN(raise_sends_outside_temp_again_when_the_head_unit_asks);
    RUN(raise_can_send_engine_temp_in_place_of_outside_temp);
    RUN(held_button_survives_a_flood_of_wheel_steps);
    RUN(key_scan_test_moves_to_a_new_code_after_each_press);
    RUN(steering_frame_decodes_with_the_reference_formula);
    RUN(sweep_test_sends_the_full_range_only_in_reverse);
    RUN(nothing_is_sent_without_a_steering_reading);
    RUN(raise_repeats_a_held_button_until_release);
    RUN(raise_wheel_buttons_reach_the_head_unit_as_recorded);
    RUN(left_scroll_wheel_sends_nothing_unless_enabled);
    RUN(raise_volume_step_is_followed_by_a_release);
    RUN(raise_sends_nothing_with_no_key);
    RUN(raise_message_differs_from_the_recording_only_in_the_word);
    RUN(raise_output_sends_its_frames_on_the_bus);
    RUN(raise_periodic_frame_repeats_and_stops_with_the_key);
    RUN(another_radio_on_0x691_makes_it_back_off);
    RUN(experiment_rotates_through_labelled_variants);
    RUN(every_variant_carries_its_number);
    RUN(variant_one_matches_ehu32s_layout);
    RUN(first_frame_carries_the_variant_length_byte);
    RUN(diagnostics_record_what_happened);
    RUN(builds_the_published_radio_message_exactly);
    RUN(text_message_has_the_expected_layout);
    RUN(last_frame_is_never_exactly_full);
    RUN(unsupported_characters_are_replaced);
    RUN(refuses_text_it_cannot_send);
    RUN(waits_for_the_car_before_sending_anything);
    RUN(silent_when_the_ignition_is_off);
    RUN(silent_when_the_bus_is_asleep);
    RUN(silent_in_listen_only_mode);
    RUN(first_frame_only_until_the_display_answers);
    RUN(whole_message_reassembles_to_what_was_built);
    RUN(honours_the_requested_frame_gap);
    RUN(honours_the_requested_block_size);
    RUN(flow_wait_extends_the_timeout);
    RUN(display_abort_stops_the_message);
    RUN(repeats_to_keep_the_text_on_screen);
    RUN(gives_up_for_good_without_a_display);
    RUN(success_resets_the_failure_count);
    RUN(backs_off_for_good_if_a_radio_is_present);
    RUN(radio_appearing_mid_message_stops_it);
    RUN(busy_mailboxes_delay_but_do_not_lose_frames);
    RUN(only_ever_transmits_to_the_display);
    RUN(silent_while_the_ignition_is_unknown);
    RUN(key_off_mid_message_stops_it);
    RUN(nothing_is_queued_while_can_is_down);
    RUN(head_unit_traffic_never_reaches_the_bus);
}
