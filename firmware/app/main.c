/*
 * Normal firmware: translate the car's CAN bus to the head-unit protocol, and
 * optionally show a message on the car's display.
 * Which car and which protocol are chosen here and nowhere else. The head unit's setting
 * must match: raise_protocol needs RZC -> Opel -> Astra H -> 2008-2010.
 *
 * The display and test options are set in board.h.
 */
#include "app.h"
#include "astra_h.h"
#include "astra_h_display.h"
#include "board.h"
#include "hal.h"
#include "raise.h"

#if defined(BOARD_DISPLAY_TEXT) && BOARD_CAN_LISTEN_ONLY
#error "BOARD_DISPLAY_TEXT has to transmit on CAN, so it needs BOARD_CAN_LISTEN_ONLY 0"
#endif

int main(void)
{
    app_config_t config = {
        .vehicle = &BOARD_VEHICLE_DECODER,
        .headunit = &raise_protocol,
        .vehicle_output = NULL,
        .can_listen_only = BOARD_CAN_LISTEN_ONLY != 0,
        .sleep_enabled = BOARD_SLEEP_ENABLED != 0,
    };

#if defined(BOARD_DISPLAY_TEXT) && defined(BOARD_DISPLAY_EXPERIMENT)
    config.vehicle_output = astra_h_display_output_experiment(BOARD_DISPLAY_TEXT);
#elif defined(BOARD_DISPLAY_TEXT)
    config.vehicle_output = astra_h_display_output_raise_startup(BOARD_DISPLAY_TEXT);
#endif

#ifdef BOARD_STEERING_SWEEP_TEST
    raise_set_steering_sweep_test(true);
#endif
#ifdef BOARD_HU_TEMP_IS_COOLANT
    raise_set_temp_shows_coolant(true);
#endif
#ifdef BOARD_LEFT_SCROLL_KEYS
    raise_set_left_scroll_keys(true);
#endif
#ifdef BOARD_KEY_SCAN_TEST
    raise_set_key_scan_test(true);
#endif

    hal_system_init();
    app_init(&config);
    hal_watchdog_start();

    while (app_step()) {
        hal_watchdog_kick();
    }

    hal_power_sleep_until_can_activity();
}
