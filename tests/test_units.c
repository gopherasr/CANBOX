/* Pure-logic tests: bit timing, candump formatting. */
#include "can_timing.h"
#include "candump_format.h"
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

void run_candump_tests(void)
{
    RUN(candump_formats_a_standard_frame);
    RUN(candump_formats_the_longest_frame_within_bounds);
    RUN(candump_refuses_a_small_buffer);
}
