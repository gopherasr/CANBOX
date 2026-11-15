/*
 * Sniffer firmware: print every CAN frame on the head-unit UART as a candump
 * log. This is the tool for finding the door and roof messages on your car.
 *
 * It transmits no messages, never sleeps and drives no outputs. It acknowledges
 * frames, because listen-only mode showed only one repeating frame on the real car:
 * see capture_main.c. Connect a 3.3 V USB-UART
 * adapter to the box's UART lines at SNIFFER_BAUD instead of the head unit.
 * See docs/06-reverse-engineering-procedure.md.
 */
#include <stddef.h>

#include "astra_h.h"
#include "board.h"
#include "candump_format.h"
#include "hal.h"

#ifndef SNIFFER_BAUD
#define SNIFFER_BAUD 230400u
#endif

#define STATS_PERIOD_MS 5000u
#define CAN_RETRY_PERIOD_MS 1000u

static size_t put_literal(char *p, const char *s)
{
    size_t n = 0u;
    while (s[n] != '\0') {
        p[n] = s[n];
        n++;
    }
    return n;
}

static size_t put_u32(char *p, uint32_t value)
{
    char reversed[10];
    size_t count = 0u;
    do {
        reversed[count++] = (char)('0' + value % 10u);
        value /= 10u;
    } while (value != 0u);
    for (size_t i = 0u; i < count; i++) {
        p[i] = reversed[count - 1u - i];
    }
    return count;
}

static void report_stats(uint32_t lines_dropped)
{
    /* Lines starting with '#' are ignored by tools/can_diff.py. A rising
     * lines_dropped means the bus outruns this baud rate. */
    hal_can_stats_t stats;
    char line[96];
    size_t n = 0u;

    hal_can_get_stats(&stats);
    n += put_literal(line + n, "# rx=");
    n += put_u32(line + n, stats.rx_frames);
    n += put_literal(line + n, " dropped=");
    n += put_u32(line + n, stats.rx_dropped);
    n += put_literal(line + n, " overruns=");
    n += put_u32(line + n, stats.hw_overruns);
    n += put_literal(line + n, " lines_dropped=");
    n += put_u32(line + n, lines_dropped);
    n += put_literal(line + n, hal_system_clock_degraded() ? " clock=HSI\n" : " clock=HSE\n");
    (void)hal_uart_write((const uint8_t *)line, n);
}

int main(void)
{
    const hal_can_config_t can_config = {
        .bitrate = BOARD_VEHICLE_DECODER.can_bitrate,
        .listen_only = false,
    };
    char line[CANDUMP_LINE_MAX];
    uint32_t last_stats_ms = 0u;
    uint32_t lines_dropped = 0u;
    uint32_t last_can_try_ms;
    bool can_up;

    hal_system_init();
    hal_uart_init(SNIFFER_BAUD);
    can_up = hal_can_init(&can_config);
    last_can_try_ms = hal_time_ms();
    hal_watchdog_start();

    for (;;) {
        can_frame_t frame;
        uint32_t now_ms = hal_time_ms();

        if (!can_up && now_ms - last_can_try_ms >= CAN_RETRY_PERIOD_MS) {
            can_up = hal_can_init(&can_config);
            last_can_try_ms = now_ms;
        }

        while (hal_can_receive(&frame)) {
            size_t length = candump_format_frame(&frame, line, sizeof(line));
            if (!hal_uart_write((const uint8_t *)line, length)) {
                lines_dropped++;
            }
        }

        if (now_ms - last_stats_ms >= STATS_PERIOD_MS) {
            last_stats_ms = now_ms;
            report_stats(lines_dropped);
        }

        hal_watchdog_kick();
    }
}
