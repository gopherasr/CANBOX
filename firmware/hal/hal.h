/*
 * Hardware Abstraction Layer - the complete contract between the portable
 * firmware (core/, vehicle/, protocol/, app/) and a microcontroller port
 * (ports/<mcu>/).
 *
 * Porting to a new MCU means implementing exactly the functions declared in
 * this file; nothing above this layer touches a register.
 * See docs/05-architecture-and-porting.md.
 *
 * Threading model: the portable code runs from one super-loop. A port may use
 * interrupts internally, but every function here is called from that loop and
 * must not block for longer than a few microseconds, except where noted.
 */
#ifndef HAL_H
#define HAL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ---- System -------------------------------------------------------------- */

/* Bring up clocks and the 1 ms time base. Called once, first thing in main(). */
void hal_system_init(void);

/* Milliseconds since boot. Wraps after ~49 days; compare with subtraction. */
uint32_t hal_time_ms(void);

/* Start the watchdog. Once started it must be kicked at least every ~1 s. */
void hal_watchdog_start(void);
void hal_watchdog_kick(void);

/* True if the running clock came from a fallback source (e.g. the crystal did
 * not start). CAN timing is then less accurate; reported on the debug channel. */
bool hal_system_clock_degraded(void);

/* ---- CAN ----------------------------------------------------------------- */

typedef struct {
    uint32_t id;           /* 11- or 29-bit identifier */
    uint8_t  dlc;          /* 0..8 */
    bool     extended;     /* true for a 29-bit identifier */
    bool     rtr;          /* remote frame */
    uint8_t  data[8];
    uint32_t timestamp_ms; /* hal_time_ms() at reception */
} can_frame_t;

typedef struct {
    uint32_t bitrate;      /* bits per second, e.g. 95238 */
    bool     listen_only;  /* never drive the bus: no ACK, no error frames, no TX */
} hal_can_config_t;

typedef struct {
    uint32_t rx_frames;    /* frames delivered into the software queue */
    uint32_t rx_dropped;   /* software queue was full */
    uint32_t hw_overruns;  /* hardware FIFO overrun events */
    uint32_t tx_frames;
} hal_can_stats_t;

/* Configure the controller and transceiver and accept every frame.
 * Returns false if the requested bitrate cannot be produced or the controller
 * did not join the bus; the caller may retry. */
bool hal_can_init(const hal_can_config_t *config);

/* Pop one received frame. Returns false if none is waiting. */
bool hal_can_receive(can_frame_t *frame);

/* Queue one frame. Returns false if there is no free mailbox, the controller
 * is in listen-only mode, or the last hal_can_init() did not succeed. */
bool hal_can_transmit(const can_frame_t *frame);

/* Cancel anything queued but not yet sent. */
void hal_can_abort_transmit(void);

void hal_can_get_stats(hal_can_stats_t *stats);

/* ---- UART (the serial link to the head unit) ----------------------------- */

/* Configure 8N1 at the given baud rate. */
void hal_uart_init(uint32_t baud);

/* Queue len bytes for transmission. All-or-nothing: returns false and queues
 * nothing if the whole buffer does not fit, so frames are never cut in half. */
bool hal_uart_write(const uint8_t *data, size_t len);

/* Pop one received byte. Returns false if none is waiting. */
bool hal_uart_read(uint8_t *byte);

/* Bytes lost to a full receive buffer or hardware overrun since boot. */
uint32_t hal_uart_rx_lost(void);

/* ---- Discrete outputs to the head unit ----------------------------------- */

typedef enum {
    HAL_OUT_ACC = 0,   /* +12 V switched: head unit power/wake */
    HAL_OUT_ILLUM,     /* +12 V: illumination */
    HAL_OUT_REVERSE,   /* +12 V: reverse camera trigger */
    HAL_OUT_PARK,      /* parking-brake signal */
    HAL_OUT_COUNT
} hal_output_t;

/* Configure every output present on the board, in its inactive state. */
void hal_outputs_init(void);

/* Set a logical output. A port must ignore outputs the board does not have. */
void hal_output_set(hal_output_t output, bool active);

/* ---- Power --------------------------------------------------------------- */

/* Enter the lowest-power state that can still wake on CAN activity, with all
 * outputs inactive. Does not return: on wake-up the device restarts from reset,
 * so the portable code never has to reason about resuming from sleep. */
void hal_power_sleep_until_can_activity(void) __attribute__((noreturn));

#ifdef __cplusplus
}
#endif

#endif /* HAL_H */
