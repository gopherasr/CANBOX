/*
 * Reset handler, vector table and the libc functions GCC may call implicitly.
 */
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "port.h"

/* Provided by linker.ld */
extern uint32_t _estack;
extern uint32_t _sidata, _sdata, _edata, _sbss, _ebss;

int main(void);

void Reset_Handler(void);
void Default_Handler(void);

typedef void (*vector_t)(void);

/* Overriding the default in the range initialiser below is intentional. */
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Woverride-init"
__attribute__((section(".isr_vector"), used))
const vector_t vector_table[16u + IRQ_COUNT] = {
    [0 ... (16u + IRQ_COUNT - 1u)] = Default_Handler,

    [0]  = (vector_t)(uintptr_t)&_estack,
    [1]  = Reset_Handler,
    [7]  = NULL, /* reserved */
    [8]  = NULL,
    [9]  = NULL,
    [10] = NULL,
    [13] = NULL,
    [15] = SysTick_Handler,

    [16u + IRQ_CAN1_RX0] = CAN1_RX0_IRQHandler,
    [16u + IRQ_USART1]   = USART_IRQHandler,
    [16u + IRQ_USART2]   = USART_IRQHandler,
    [16u + IRQ_USART3]   = USART_IRQHandler,
};
#pragma GCC diagnostic pop

void Reset_Handler(void)
{
    uint32_t *source = &_sidata;
    for (uint32_t *dest = &_sdata; dest < &_edata;) {
        *dest++ = *source++;
    }
    for (uint32_t *dest = &_sbss; dest < &_ebss;) {
        *dest++ = 0u;
    }

    (void)main();

    /* main() does not return. If it ever did, restarting is the only safe act. */
    SCB_AIRCR = SCB_AIRCR_RESET;
    for (;;) {
    }
}

/* Any unexpected fault or interrupt: restart rather than hang silently. */
void Default_Handler(void)
{
    SCB_AIRCR = SCB_AIRCR_RESET;
    for (;;) {
    }
}

/* Built without a libc, but GCC may emit calls to these. */
void *memcpy(void *restrict dest, const void *restrict src, size_t n)
{
    uint8_t *d = dest;
    const uint8_t *s = src;
    while (n-- != 0u) {
        *d++ = *s++;
    }
    return dest;
}

void *memset(void *dest, int value, size_t n)
{
    uint8_t *d = dest;
    while (n-- != 0u) {
        *d++ = (uint8_t)value;
    }
    return dest;
}
