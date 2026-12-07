#include "hal_host.h"

#include <stdlib.h>
#include <string.h>

#define CAN_QUEUE_SIZE 64u
#define UART_BUFFER_SIZE 8192u

static struct {
    uint32_t now_ms;

    can_frame_t can_queue[CAN_QUEUE_SIZE];
    size_t can_head, can_count;
    hal_can_stats_t can_stats;
    hal_can_config_t can_config;
    bool can_init_result;
    bool can_up; /* the last hal_can_init succeeded */
    uint32_t can_init_calls;
    can_frame_t can_tx_log[CAN_QUEUE_SIZE];
    size_t can_tx_count;
    bool can_tx_blocked;
    uint32_t can_tx_aborts;

    uint8_t uart_in[UART_BUFFER_SIZE];
    size_t uart_in_pos, uart_in_len;
    uint8_t uart_out[UART_BUFFER_SIZE];
    size_t uart_out_len;
    bool uart_full;

    bool outputs[HAL_OUT_COUNT];
    bool clock_degraded;
} h;

void host_reset(void)
{
    memset(&h, 0, sizeof(h));
    h.can_init_result = true;
}

void host_advance_ms(uint32_t ms) { h.now_ms += ms; }

void host_inject_can(uint32_t id, uint8_t dlc, const uint8_t *data)
{
    if (h.can_count == CAN_QUEUE_SIZE) {
        abort(); /* a test bug, not a behaviour to simulate */
    }
    can_frame_t *frame = &h.can_queue[(h.can_head + h.can_count) % CAN_QUEUE_SIZE];
    memset(frame, 0, sizeof(*frame));
    frame->id = id;
    frame->dlc = dlc;
    memcpy(frame->data, data, dlc);
    frame->timestamp_ms = h.now_ms;
    h.can_count++;
}

void host_inject_uart(const uint8_t *data, size_t len)
{
    if (h.uart_in_len + len > UART_BUFFER_SIZE) {
        abort();
    }
    memcpy(&h.uart_in[h.uart_in_len], data, len);
    h.uart_in_len += len;
}

const uint8_t *host_uart_output(size_t *len)
{
    *len = h.uart_out_len;
    return h.uart_out;
}

void host_uart_output_clear(void) { h.uart_out_len = 0u; }
void host_uart_set_full(bool full) { h.uart_full = full; }
bool host_output_state(hal_output_t output) { return h.outputs[output]; }
const hal_can_config_t *host_can_config(void) { return &h.can_config; }
void host_can_set_init_result(bool success) { h.can_init_result = success; }
uint32_t host_can_init_calls(void) { return h.can_init_calls; }
size_t host_can_tx_count(void) { return h.can_tx_count; }
const can_frame_t *host_can_tx_frame(size_t index) { return &h.can_tx_log[index]; }
void host_can_tx_clear(void) { h.can_tx_count = 0u; }
void host_can_tx_block(bool blocked) { h.can_tx_blocked = blocked; }
void host_set_clock_degraded(bool degraded) { h.clock_degraded = degraded; }
uint32_t host_can_tx_aborts(void) { return h.can_tx_aborts; }

/* ---- HAL ----------------------------------------------------------------- */

void hal_system_init(void) {}
uint32_t hal_time_ms(void) { return h.now_ms; }
void hal_watchdog_start(void) {}
void hal_watchdog_kick(void) {}
bool hal_system_clock_degraded(void) { return h.clock_degraded; }

bool hal_can_init(const hal_can_config_t *config)
{
    h.can_init_calls++;
    h.can_config = *config;
    h.can_up = h.can_init_result;
    return h.can_up;
}

bool hal_can_receive(can_frame_t *frame)
{
    if (h.can_count == 0u) {
        return false;
    }
    *frame = h.can_queue[h.can_head];
    h.can_head = (h.can_head + 1u) % CAN_QUEUE_SIZE;
    h.can_count--;
    h.can_stats.rx_frames++;
    return true;
}

bool hal_can_transmit(const can_frame_t *frame)
{
    if (h.can_config.listen_only || !h.can_up || h.can_tx_blocked || h.can_tx_count == CAN_QUEUE_SIZE) {
        return false;
    }
    h.can_tx_log[h.can_tx_count++] = *frame;
    h.can_stats.tx_frames++;
    return true;
}

void hal_can_abort_transmit(void) { h.can_tx_aborts++; }

void hal_can_get_stats(hal_can_stats_t *stats) { *stats = h.can_stats; }

void hal_uart_init(uint32_t baud) { (void)baud; }

bool hal_uart_write(const uint8_t *data, size_t len)
{
    if (h.uart_full || h.uart_out_len + len > UART_BUFFER_SIZE) {
        return false;
    }
    memcpy(&h.uart_out[h.uart_out_len], data, len);
    h.uart_out_len += len;
    return true;
}

bool hal_uart_read(uint8_t *byte)
{
    if (h.uart_in_pos == h.uart_in_len) {
        return false;
    }
    *byte = h.uart_in[h.uart_in_pos++];
    return true;
}

uint32_t hal_uart_rx_lost(void) { return 0u; }

void hal_outputs_init(void) { memset(h.outputs, 0, sizeof(h.outputs)); }
void hal_output_set(hal_output_t output, bool active) { h.outputs[output] = active; }

void hal_power_sleep_until_can_activity(void)
{
    abort(); /* tests observe app_step() returning false instead */
}
