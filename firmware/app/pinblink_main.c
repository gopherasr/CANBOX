/*
 * Test firmware: finds what the board's unidentified outputs are connected to. Each one
 * blinks at its own speed, so a multimeter on the connector, or the head unit reacting,
 * shows which is which:
 *     PB4   2 s on, 2 s off
 *     PB6   4 s on, 4 s off
 *     PC15  8 s on, 8 s off
 * ACC stays on, so the head unit keeps running even with the key off. CAN and serial are
 * not started, so nothing is sent on the car's bus. Not for normal use.
 */
#include <stddef.h>
#include <stdint.h>

#include "board.h"
#include "hal.h"
#include "port.h"

typedef struct {
    uint8_t  pin;
    uint32_t half_period_ms;
} blink_t;

static const blink_t BLINKS[] = {
    { BOARD_PIN('B', 4), 2000u },
    { BOARD_PIN('B', 6), 4000u },
    { BOARD_PIN('C', 15), 8000u },
};

volatile uint32_t g_pinblink_uptime_ms;

int main(void)
{
    hal_system_init();
    hal_outputs_init();
    hal_output_set(HAL_OUT_ACC, true);
    hal_watchdog_start();

    for (;;) {
        uint32_t now_ms = hal_time_ms();

        for (size_t i = 0u; i < sizeof(BLINKS) / sizeof(BLINKS[0]); i++) {
            /* On first, so every pin starts its count together at power-up. */
            int on = ((now_ms / BLINKS[i].half_period_ms) & 1u) == 0u;
            port_gpio_write(BLINKS[i].pin, on);
        }
        g_pinblink_uptime_ms = now_ms;
        hal_watchdog_kick();
    }
}
