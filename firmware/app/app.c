#include "app.h"

#include <stddef.h>

#include "hal.h"

#define MAX_FRAMES_PER_STEP  16u /* bound the work so the UART is always served */
#define MAX_BYTES_PER_STEP   64u
#define CAN_RETRY_PERIOD_MS 1000u

static struct {
    app_config_t    config;
    vehicle_state_t state;
    bool     can_up;
    uint32_t last_can_try_ms;
    uint32_t last_frame_ms;
    bool     frame_seen;
    uint32_t idle_since_ms;  /* start of the current silence */
    bool     acc_on;
    uint32_t acc_demand_last_ms;
    bool     ignition_wait_running; /* bus awake, ignition still unknown */
    uint32_t ignition_wait_since_ms;
} s;

volatile app_diag_t g_app_diag;

static void diag_record_frame(const can_frame_t *frame)
{
    volatile app_diag_frame_t *slot = &g_app_diag.frames[g_app_diag.frames_total & (APP_DIAG_FRAMES - 1u)];

    slot->id = frame->id;
    slot->timestamp_ms = frame->timestamp_ms;
    slot->dlc = frame->dlc;
    for (unsigned i = 0u; i < 8u; i++) {
        slot->data[i] = frame->data[i];
    }
    g_app_diag.frames_total++;
}

static void key_sink(vehicle_key_t key, bool pressed, void *context)
{
    (void)context;
    s.config.headunit->key_event(key, pressed);
}

static void try_can_up(uint32_t now_ms)
{
    hal_can_config_t config = {
        .bitrate = s.config.vehicle->can_bitrate,
        /* On the internal oscillator the bit timing is not accurate enough to take part
         * in the bus: a node that misreads frames answers with error frames, which would
         * disturb the car. So only listen then. */
        .listen_only = s.config.can_listen_only || hal_system_clock_degraded(),
    };
    s.last_can_try_ms = now_ms;
    s.can_up = hal_can_init(&config);
}

static bool bus_active(uint32_t now_ms)
{
    return s.frame_seen && now_ms - s.last_frame_ms <= APP_BUS_ACTIVE_WINDOW_MS;
}

/*
 * ACC follows the ignition. If no ignition frame is visible (unknown), it falls
 * back to "the bus is awake", so a head unit still powers up on a car where the
 * ignition signal turns out to be different. That fallback waits
 * APP_IGNITION_WAIT_MS first: without the wait, every bus wake-up with the key
 * off switched ACC on until the first ignition frame arrived, and the off delay
 * then held it for seconds.
 */
static void update_outputs(uint32_t now_ms)
{
    bool demand;
    bool waiting_for_ignition = s.state.ignition == VEHICLE_IGN_UNKNOWN && bus_active(now_ms);

    if (!waiting_for_ignition) {
        s.ignition_wait_running = false;
    } else if (!s.ignition_wait_running) {
        s.ignition_wait_running = true;
        s.ignition_wait_since_ms = now_ms;
    }

    switch (s.state.ignition) {
    case VEHICLE_IGN_ON:
    case VEHICLE_IGN_RUNNING:
        demand = true;
        break;
    case VEHICLE_IGN_OFF:
        demand = false;
        break;
    case VEHICLE_IGN_UNKNOWN:
    default:
        demand = waiting_for_ignition &&
                 now_ms - s.ignition_wait_since_ms >= APP_IGNITION_WAIT_MS;
        break;
    }

    if (demand) {
        s.acc_demand_last_ms = now_ms;
        s.acc_on = true;
    } else if (s.acc_on && now_ms - s.acc_demand_last_ms >= APP_ACC_OFF_DELAY_MS) {
        s.acc_on = false;
    }

    hal_output_set(HAL_OUT_ACC, s.acc_on);
    /* The head unit's reverse camera and night mode come from these pins, not from serial
     * frames. Illumination also goes on with daytime running lights on Auto: see docs/02. */
    hal_output_set(HAL_OUT_REVERSE, s.state.reverse);
    hal_output_set(HAL_OUT_ILLUM, s.state.illumination);
}

void app_init(const app_config_t *config)
{
    static const vehicle_state_t EMPTY_STATE;
    uint32_t now_ms = hal_time_ms();

    g_app_diag.frames_total = 0u;

    s.config = *config;
    s.state = EMPTY_STATE;
    s.can_up = false;
    s.frame_seen = false;
    s.last_frame_ms = now_ms;
    s.idle_since_ms = now_ms;
    s.acc_on = false;
    s.acc_demand_last_ms = now_ms;
    s.ignition_wait_running = false;

    hal_outputs_init();
    hal_uart_init(config->headunit->uart_baud);
    config->vehicle->init(&s.state);
    config->headunit->init();
    if (config->vehicle_output != NULL) {
        config->vehicle_output->init();
    }
    try_can_up(now_ms);
}

bool app_step(void)
{
    uint32_t now_ms = hal_time_ms();
    can_frame_t frame;
    uint8_t byte;

    if (!s.can_up && now_ms - s.last_can_try_ms >= CAN_RETRY_PERIOD_MS) {
        try_can_up(now_ms);
    }

    for (unsigned i = 0u; i < MAX_FRAMES_PER_STEP && hal_can_receive(&frame); i++) {
        s.frame_seen = true;
        s.last_frame_ms = now_ms;
        s.idle_since_ms = now_ms;
        diag_record_frame(&frame);
        s.config.vehicle->process_frame(&frame, &s.state, key_sink, NULL, now_ms);
        if (s.config.vehicle_output != NULL) {
            s.config.vehicle_output->on_frame(&frame, now_ms);
        }
    }

    for (unsigned i = 0u; i < MAX_BYTES_PER_STEP && hal_uart_read(&byte); i++) {
        s.config.headunit->rx_byte(byte, now_ms);
    }

    s.config.vehicle->tick(&s.state, key_sink, NULL, now_ms);
    s.config.headunit->tick(&s.state, now_ms);
    if (s.config.vehicle_output != NULL) {
        s.config.vehicle_output->tick(&s.state, bus_active(now_ms), now_ms);
    }
    update_outputs(now_ms);

    g_app_diag.magic = APP_DIAG_MAGIC;
    g_app_diag.uptime_ms = now_ms;
    g_app_diag.ignition = (uint32_t)s.state.ignition;
    g_app_diag.acc_on = s.acc_on ? 1u : 0u;
    g_app_diag.can_up = s.can_up ? 1u : 0u;

    return !(s.config.sleep_enabled && !s.acc_on &&
             now_ms - s.idle_since_ms >= APP_BUS_IDLE_SLEEP_MS);
}

const vehicle_state_t *app_vehicle_state(void)
{
    return &s.state;
}
