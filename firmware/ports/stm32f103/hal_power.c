/*
 * Discrete outputs and low-power sleep.
 *
 * Sleep is entered in two steps so the portable code never has to resume:
 *
 *   1. hal_power_sleep_until_can_activity() records the request in RAM that
 *      survives a software reset, then resets. The reset is what stops the
 *      independent watchdog, which otherwise cannot be stopped and would keep
 *      waking the chip out of Stop mode.
 *   2. hal_system_init() sees the request and enters Stop with the CAN RX pin
 *      as a wake-up source. Any bus edge wakes the chip, which resets again and
 *      boots normally.
 */
#include "board.h"
#include "hal.h"
#include "port.h"

__attribute__((section(".noinit"))) uint32_t port_sleep_request;

static const uint8_t OUTPUT_PINS[HAL_OUT_COUNT] = {
    [HAL_OUT_ACC]     = BOARD_OUT_ACC_PIN,
    [HAL_OUT_ILLUM]   = BOARD_OUT_ILLUM_PIN,
    [HAL_OUT_REVERSE] = BOARD_OUT_REVERSE_PIN,
    [HAL_OUT_PARK]    = BOARD_OUT_PARK_PIN,
};

static int output_level(bool active)
{
    return active == (BOARD_OUT_ACTIVE_HIGH != 0) ? 1 : 0;
}

void hal_outputs_init(void)
{
    for (uint32_t i = 0u; i < HAL_OUT_COUNT; i++) {
        if (OUTPUT_PINS[i] != BOARD_PIN_NONE) {
            port_gpio_write(OUTPUT_PINS[i], output_level(false));
            port_gpio_configure(OUTPUT_PINS[i], GPIO_CFG_OUTPUT_PP_2MHZ);
        }
    }
}

void hal_output_set(hal_output_t output, bool active)
{
    if ((uint32_t)output < HAL_OUT_COUNT && OUTPUT_PINS[output] != BOARD_PIN_NONE) {
        port_gpio_write(OUTPUT_PINS[output], output_level(active));
    }
}

void hal_power_sleep_until_can_activity(void)
{
    port_sleep_request = PORT_SLEEP_REQUEST_MAGIC;
    PORT_DSB();
    SCB_AIRCR = SCB_AIRCR_RESET;
    for (;;) {
    }
}

static uint32_t exti_irq_for_line(uint32_t line)
{
    if (line <= 4u) {
        return IRQ_EXTI0 + line;
    }
    return line <= 9u ? IRQ_EXTI9_5 : IRQ_EXTI15_10;
}

void port_power_stop_then_reset(void)
{
    uint32_t line = BOARD_CAN_RX_PIN & 0x0Fu;
    uint32_t port_index = (uint32_t)BOARD_CAN_RX_PIN >> 4;

    RCC->APB1ENR |= RCC_APB1ENR_PWREN;
    RCC->APB2ENR |= RCC_APB2ENR_AFIOEN | (RCC_APB2ENR_IOPAEN << port_index);

    /* The pin configuration has to be repeated: this runs right after reset. */
    port_gpio_write(BOARD_CAN_RX_PIN, 1);
    port_gpio_configure(BOARD_CAN_RX_PIN, GPIO_CFG_INPUT_PULL);

#ifdef BOARD_SLEEP_LOW_PINS
    /* After a reset every pin floats, and PB4 is even pulled up as a JTAG pin. Hold the
     * outputs off for the whole sleep, as they are when the box is awake with the key
     * off. Stop mode keeps pin states. */
    static const uint8_t SLEEP_LOW_PINS[] = BOARD_SLEEP_LOW_PINS;
    RCC->APB2ENR |= 0xFu * RCC_APB2ENR_IOPAEN;
    AFIO->MAPR = (AFIO->MAPR & ~AFIO_MAPR_SWJ_MASK) | AFIO_MAPR_SWJ_SWD_ONLY;
    for (uint32_t i = 0u; i < sizeof(SLEEP_LOW_PINS); i++) {
        port_gpio_write(SLEEP_LOW_PINS[i], 0);
        port_gpio_configure(SLEEP_LOW_PINS[i], GPIO_CFG_OUTPUT_PP_2MHZ);
    }
#endif

#if BOARD_CAN_STANDBY_PIN != BOARD_PIN_NONE
    RCC->APB2ENR |= RCC_APB2ENR_IOPAEN << ((uint32_t)BOARD_CAN_STANDBY_PIN >> 4);
    port_gpio_write(BOARD_CAN_STANDBY_PIN, BOARD_CAN_STANDBY_ACTIVE_HIGH ? 1 : 0);
    port_gpio_configure(BOARD_CAN_STANDBY_PIN, GPIO_CFG_OUTPUT_PP_2MHZ);
#endif

    /* A dominant bit on an idle bus is a falling edge on RX. */
    uint32_t exticr_shift = (line & 3u) * 4u;
    AFIO->EXTICR[line / 4u] = (AFIO->EXTICR[line / 4u] & ~(0xFu << exticr_shift)) |
                              (port_index << exticr_shift);
    EXTI->FTSR |= 1u << line;
    EXTI->IMR |= 1u << line;
    EXTI->PR = 1u << line;

    /* With interrupts masked, a pending enabled interrupt still ends WFI but no
     * handler runs. Execution simply continues to the reset below. */
    PORT_DISABLE_IRQ();
    port_nvic_enable(exti_irq_for_line(line), 0u);

    PWR->CR = (PWR->CR & ~PWR_CR_PDDS) | PWR_CR_LPDS | PWR_CR_CWUF;
    SCB_SCR |= SCB_SCR_SLEEPDEEP;

    PORT_DSB();
    PORT_WFI();
    PORT_ISB();

    SCB_SCR &= ~SCB_SCR_SLEEPDEEP;
    SCB_AIRCR = SCB_AIRCR_RESET;
    for (;;) {
    }
}
