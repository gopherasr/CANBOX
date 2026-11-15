/* Pure-logic tests: bit timing, Hiworld framing, candump formatting. */
#include "can_timing.h"
#include "candump_format.h"
#include "hiworld_frame.h"
#include "test.h"

/* ---- Bit timing ---------------------------------------------------------- */

static void ms_can_is_exact_at_36mhz(void)
{
    can_timing_t t;
    CHECK(can_timing_calc(36000000u, 95238u, &t));
    CHECK_EQ(t.prescaler, 18);
    CHECK_EQ(t.tseg1, 16);
    CHECK_EQ(t.tseg2, 4);
    CHECK_EQ(t.sjw, 3);
    CHECK_EQ(can_timing_bitrate(36000000u, &t), 95238);
    CHECK_EQ(can_timing_sample_permille(&t), 809);
}

static void ms_can_is_exact_on_the_fallback_clock(void)
{
    can_timing_t t;
    CHECK(can_timing_calc(18000000u, 95238u, &t));
    CHECK_EQ(can_timing_bitrate(18000000u, &t), 95238);
}

static void ls_can_is_exact_with_a_good_sample_point(void)
{
    can_timing_t t;
    CHECK(can_timing_calc(36000000u, 33333u, &t));
    CHECK_EQ(can_timing_bitrate(36000000u, &t), 33333);
    CHECK(can_timing_sample_permille(&t) >= 750u);
    CHECK(can_timing_sample_permille(&t) <= 875u);
}

static void timing_fields_stay_in_hardware_range(void)
{
    static const uint32_t CLOCKS[] = { 8000000u, 18000000u, 36000000u, 42000000u };
    static const uint32_t RATES[] = { 33333u, 83333u, 95238u, 125000u, 250000u, 500000u, 1000000u };

    for (size_t c = 0u; c < sizeof(CLOCKS) / sizeof(CLOCKS[0]); c++) {
        for (size_t r = 0u; r < sizeof(RATES) / sizeof(RATES[0]); r++) {
            can_timing_t t;
            if (!can_timing_calc(CLOCKS[c], RATES[r], &t)) {
                continue;
            }
            CHECK(t.prescaler >= 1u && t.prescaler <= 1024u);
            CHECK(t.tseg1 >= 1u && t.tseg1 <= 16u);
            CHECK(t.tseg2 >= 1u && t.tseg2 <= 8u);
            CHECK(t.sjw >= 1u && t.sjw <= 4u && t.sjw <= t.tseg2);
        }
    }
}

static void unreachable_bitrates_are_refused(void)
{
    can_timing_t t;
    CHECK(!can_timing_calc(36000000u, 0u, &t));
    CHECK(!can_timing_calc(1000000u, 1000000u, &t)); /* too few quanta available */
    CHECK(!can_timing_calc(36000000u, 100u, &t));    /* prescaler out of range */
}

/* ---- Hiworld framing: vectors published from real traffic ---------------- */

static void checksum_matches_published_frames(void)
{
    /* canbox-core spec: head unit sets Peugeot 407 */
    const uint8_t model[] = { 0x22, 0x00 };
    CHECK_EQ(hiworld_checksum(0x24, model, 2), 0x47);
    /* canbox-core spec: ACK of 0x24 */
    const uint8_t ack[] = { 0x24 };
    CHECK_EQ(hiworld_checksum(0xFF, ack, 1), 0x23);
    /* canbox-core spec: heartbeat observed from a real OEM adapter */
    const uint8_t heartbeat[] = { 0xE1 };
    CHECK_EQ(hiworld_checksum(0xFF, heartbeat, 1), 0xE0);
    /* canbox-core spec: head unit sets model 0x10 */
    const uint8_t model_10[] = { 0x10, 0x00 };
    CHECK_EQ(hiworld_checksum(0x24, model_10, 2), 0x35);
}

static void build_produces_the_published_ack(void)
{
    uint8_t out[16];
    const uint8_t payload[] = { 0x24 };
    size_t n = hiworld_build(0xFF, payload, 1, out, sizeof(out));
    CHECK_BYTES(out, n, 0x5A, 0xA5, 0x01, 0xFF, 0x24, 0x23);
}

static void build_refuses_a_small_buffer(void)
{
    uint8_t out[5];
    const uint8_t payload[] = { 0x24 };
    CHECK_EQ(hiworld_build(0xFF, payload, 1, out, sizeof(out)), 0);
}

static size_t feed_all(hiworld_parser_t *p, const uint8_t *data, size_t len)
{
    size_t frames = 0u;
    for (size_t i = 0u; i < len; i++) {
        if (hiworld_parser_feed(p, data[i])) {
            frames++;
        }
    }
    return frames;
}

static void parser_accepts_a_valid_frame(void)
{
    hiworld_parser_t p;
    const uint8_t frame[] = { 0x5A, 0xA5, 0x02, 0x24, 0x22, 0x00, 0x47 };
    hiworld_parser_init(&p);
    CHECK_EQ(feed_all(&p, frame, sizeof(frame)), 1);
    CHECK_EQ(p.cmd, 0x24);
    CHECK_EQ(p.len, 2);
    CHECK_EQ(p.payload[0], 0x22);
}

static void parser_accepts_an_empty_payload(void)
{
    hiworld_parser_t p;
    uint8_t frame[8];
    size_t n = hiworld_build(0x30, NULL, 0, frame, sizeof(frame));
    hiworld_parser_init(&p);
    CHECK_EQ(feed_all(&p, frame, n), 1);
    CHECK_EQ(p.cmd, 0x30);
}

static void parser_rejects_a_bad_checksum_then_recovers(void)
{
    hiworld_parser_t p;
    const uint8_t bad[] = { 0x5A, 0xA5, 0x02, 0x24, 0x22, 0x00, 0x48 };
    const uint8_t good[] = { 0x5A, 0xA5, 0x02, 0x24, 0x22, 0x00, 0x47 };
    hiworld_parser_init(&p);
    CHECK_EQ(feed_all(&p, bad, sizeof(bad)), 0);
    CHECK_EQ(p.bad_checksums, 1);
    CHECK_EQ(feed_all(&p, good, sizeof(good)), 1);
}

static void parser_resynchronises_after_garbage(void)
{
    hiworld_parser_t p;
    const uint8_t stream[] = {
        0x00, 0xFF, 0x5A, 0x00, 0xA5, 0x5A, 0x5A, /* noise, doubled sync byte */
        0xA5, 0x02, 0x24, 0x22, 0x00, 0x47,
    };
    hiworld_parser_init(&p);
    CHECK_EQ(feed_all(&p, stream, sizeof(stream)), 1);
}

static void parser_skips_oversize_frames_of_any_length(void)
{
    /* 255 is the case that overflowed an 8-bit counter in the skip path. The
     * payload is full of sync bytes so that a wrong skip length is visible. */
    const unsigned lengths[] = { HIWORLD_MAX_PAYLOAD + 1u, 200u, 255u };
    for (size_t i = 0u; i < sizeof(lengths) / sizeof(lengths[0]); i++) {
        hiworld_parser_t p;
        const uint8_t good[] = { 0x5A, 0xA5, 0x02, 0x24, 0x22, 0x00, 0x47 };

        hiworld_parser_init(&p);
        CHECK(!hiworld_parser_feed(&p, 0x5A));
        CHECK(!hiworld_parser_feed(&p, 0xA5));
        CHECK(!hiworld_parser_feed(&p, (uint8_t)lengths[i]));
        CHECK(!hiworld_parser_feed(&p, 0x99));
        for (unsigned b = 0u; b < lengths[i] + 1u; b++) {
            CHECK(!hiworld_parser_feed(&p, 0x5A));
        }
        CHECK_EQ(p.oversize_frames, 1);
        CHECK_EQ(feed_all(&p, good, sizeof(good)), 1);
    }
}

static void parser_survives_every_byte_value_at_every_state(void)
{
    /* Deterministic noise: must not overrun payload[] (ASan would catch it). */
    hiworld_parser_t p;
    uint32_t x = 0x12345678u;
    hiworld_parser_init(&p);
    for (unsigned i = 0u; i < 2000000u; i++) {
        x ^= x << 13;
        x ^= x >> 17;
        x ^= x << 5;
        /* Bias towards sync bytes so that real paths are reached often. */
        uint8_t byte = (x & 0x700u) == 0u ? 0x5A : (x & 0x700u) == 0x100u ? 0xA5 : (uint8_t)x;
        (void)hiworld_parser_feed(&p, byte);
    }
}

/* ---- Candump ------------------------------------------------------------- */

static void candump_formats_a_standard_frame(void)
{
    can_frame_t f;
    char line[CANDUMP_LINE_MAX];
    memset(&f, 0, sizeof(f));
    f.id = 0x206;
    f.dlc = 3;
    f.data[0] = 0x01;
    f.data[1] = 0x91;
    f.timestamp_ms = 123456u;
    size_t n = candump_format_frame(&f, line, sizeof(line));
    const char expected[] = "(000123.456) can0 206#019100\n";
    CHECK_EQ(n, sizeof(expected) - 1u);
    CHECK(memcmp(line, expected, n) == 0);
}

static void candump_formats_the_longest_frame_within_bounds(void)
{
    can_frame_t f;
    char line[CANDUMP_LINE_MAX];
    memset(&f, 0xFF, sizeof(f));
    f.id = 0x1FFFFFFFu;
    f.dlc = 8;
    f.extended = true;
    f.rtr = false;
    f.timestamp_ms = UINT32_MAX;
    size_t n = candump_format_frame(&f, line, sizeof(line));
    /* The seconds field keeps its low 6 digits, so column widths never change. */
    const char expected[] = "(294967.295) can0 1FFFFFFF#FFFFFFFFFFFFFFFF\n";
    CHECK_EQ(n, sizeof(expected) - 1u);
    CHECK(n <= CANDUMP_LINE_MAX);
    CHECK(memcmp(line, expected, n) == 0);
}

static void candump_refuses_a_small_buffer(void)
{
    can_frame_t f;
    char line[8];
    memset(&f, 0, sizeof(f));
    CHECK_EQ(candump_format_frame(&f, line, sizeof(line)), 0);
}

void run_can_timing_tests(void)
{
    RUN(ms_can_is_exact_at_36mhz);
    RUN(ms_can_is_exact_on_the_fallback_clock);
    RUN(ls_can_is_exact_with_a_good_sample_point);
    RUN(timing_fields_stay_in_hardware_range);
    RUN(unreachable_bitrates_are_refused);
}

void run_hiworld_frame_tests(void)
{
    RUN(checksum_matches_published_frames);
    RUN(build_produces_the_published_ack);
    RUN(build_refuses_a_small_buffer);
    RUN(parser_accepts_a_valid_frame);
    RUN(parser_accepts_an_empty_payload);
    RUN(parser_rejects_a_bad_checksum_then_recovers);
    RUN(parser_resynchronises_after_garbage);
    RUN(parser_skips_oversize_frames_of_any_length);
    RUN(parser_survives_every_byte_value_at_every_state);
}

void run_candump_tests(void)
{
    RUN(candump_formats_a_standard_frame);
    RUN(candump_formats_the_longest_frame_within_bounds);
    RUN(candump_refuses_a_small_buffer);
}
