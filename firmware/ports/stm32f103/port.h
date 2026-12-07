/* Private to the STM32F103 port. */
#ifndef PORT_H
#define PORT_H

#include <stdint.h>

#include "stm32f1_regs.h"

/* Stops the compiler moving memory accesses across this point. A ring buffer shared
 * with an interrupt needs it between filling a slot and publishing the new index,
 * and between reading a slot and handing it back. */
#define PORT_COMPILER_BARRIER() __asm__ volatile("" ::: "memory")

#if defined(__arm__)
#define PORT_WFI()         __asm__ volatile("wfi")
#define PORT_DSB()         __asm__ volatile("dsb" ::: "memory")
#define PORT_ISB()         __asm__ volatile("isb" ::: "memory")
#define PORT_DISABLE_IRQ() __asm__ volatile("cpsid i" ::: "memory")
#define PORT_ENABLE_IRQ()  __asm__ volatile("cpsie i" ::: "memory")
#else /* compiled on the build machine by `make check-port` only */
#define PORT_WFI()         ((void)0)
#define PORT_DSB()         ((void)0)
#define PORT_ISB()         ((void)0)
#define PORT_DISABLE_IRQ() ((void)0)
#define PORT_ENABLE_IRQ()  ((void)0)
#endif

/* Upper bound for waiting on a hardware flag; about 10 ms at 72 MHz. */
#define PORT_WAIT_LOOPS 100000u

/* Bus clocks, set up by hal_system_init(). */
extern uint32_t port_pclk1_hz;
extern uint32_t port_pclk2_hz;

/* Pins use the BOARD_PIN() encoding from board.h. */
void port_gpio_configure(uint8_t pin, uint32_t cfg_nibble);
void port_gpio_write(uint8_t pin, int level);

void port_nvic_enable(uint32_t irq, uint8_t priority);

/* Enter Stop mode until the CAN RX pin sees an edge, then reset. Runs straight
 * after reset, before clocks are configured or the watchdog can be running. */
void port_power_stop_then_reset(void) __attribute__((noreturn));

/* Interrupt handlers, referenced by the vector table in startup.c. */
void SysTick_Handler(void);
void CAN1_RX0_IRQHandler(void);
void USART_IRQHandler(void);

/* Set by hal_power_sleep_until_can_activity(), checked after the reset. */
extern uint32_t port_sleep_request;
#define PORT_SLEEP_REQUEST_MAGIC 0x534C4550u /* "SLEP" */

#endif /* PORT_H */
