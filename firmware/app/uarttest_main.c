/*
 * Bench firmware: sends a "no key pressed" frame to the head-unit serial port ten times
 * a second, with the pins set up as in the normal firmware. It shows that serial output
 * works and which connector pin it comes out on. It never touches CAN.
 */
#include "hal.h"
#include "raise.h"

#define SEND_PERIOD_MS 100u

typedef struct {
    uint32_t uptime_ms;
    uint32_t sent;
    uint32_t refused;
    uint32_t received;
} uart_test_t;

volatile uart_test_t g_uart_test;

int main(void)
{
    uint8_t frame[RAISE_KEY_FRAME_SIZE];
    size_t size = raise_build_key_frame(0u, RAISE_KEY_RELEASED, frame, sizeof(frame));
    uint32_t last_send_ms = 0u;
    uint8_t byte;

    hal_system_init();
    hal_outputs_init();
    hal_uart_init(raise_protocol.uart_baud);
    hal_watchdog_start();

    for (;;) {
        uint32_t now_ms = hal_time_ms();

        if (now_ms - last_send_ms >= SEND_PERIOD_MS) {
            last_send_ms = now_ms;
            if (hal_uart_write(frame, size)) {
                g_uart_test.sent++;
            } else {
                g_uart_test.refused++;
            }
        }
        while (hal_uart_read(&byte)) {
            g_uart_test.received++;
        }
        g_uart_test.uptime_ms = now_ms;
        hal_watchdog_kick();
    }
}
