/* Clocks, time base, watchdog, GPIO and interrupt helpers. */
#include <stdbool.h>

#include "board.h"
#include "hal.h"
#include "port.h"

/* PLL setup that gives 72 MHz from the board's crystal. */
#if BOARD_HSE_HZ == 8000000u
#define PLL_MULTIPLIER 9u
#define PLL_HSE_DIV2   0u
#elif BOARD_HSE_HZ == 12000000u
#define PLL_MULTIPLIER 6u
#define PLL_HSE_DIV2   0u
#elif BOARD_HSE_HZ == 16000000u
#define PLL_MULTIPLIER 9u
#define PLL_HSE_DIV2   RCC_CFGR_PLLXTPRE
#else
#error "Unsupported BOARD_HSE_HZ: add its PLL settings here"
#endif

#define SYSCLK_HSE_HZ 72000000u
#define SYSCLK_HSI_HZ 36000000u /* HSI / 2 * 9 */

uint32_t port_pclk1_hz;
uint32_t port_pclk2_hz;

static volatile uint32_t s_ms_ticks;
static bool s_clock_degraded;

static bool wait_set(reg32_t *reg, uint32_t mask, uint32_t expected)
{
    for (uint32_t i = 0u; i < PORT_WAIT_LOOPS; i++) {
        if ((*reg & mask) == expected) {
            return true;
        }
    }
    return false;
}

static uint32_t clock_init(void)
{
    uint32_t sysclk;
    uint32_t cfgr = RCC_CFGR_PPRE1_DIV2; /* APB1 must stay at or below 36 MHz */

    FLASH->ACR = FLASH_ACR_PRFTBE | FLASH_ACR_LATENCY_2;

    RCC->CR |= RCC_CR_HSEON;
    if (wait_set(&RCC->CR, RCC_CR_HSERDY, RCC_CR_HSERDY)) {
        cfgr |= RCC_CFGR_PLLSRC_HSE | PLL_HSE_DIV2 | RCC_CFGR_PLLMUL(PLL_MULTIPLIER);
        sysclk = SYSCLK_HSE_HZ;
    } else {
        /* No crystal: keep running so the UART still answers. CAN accuracy is
         * marginal on the internal oscillator, so the application switches CAN to
         * listen-only when hal_system_clock_degraded() says so. */
        RCC->CR &= ~RCC_CR_HSEON;
        cfgr |= RCC_CFGR_PLLMUL(9u);
        sysclk = SYSCLK_HSI_HZ;
        s_clock_degraded = true;
    }

    RCC->CFGR = cfgr;
    RCC->CR |= RCC_CR_PLLON;
    (void)wait_set(&RCC->CR, RCC_CR_PLLRDY, RCC_CR_PLLRDY);
    RCC->CFGR = cfgr | RCC_CFGR_SW_PLL;
    if (!wait_set(&RCC->CFGR, RCC_CFGR_SWS_MASK, RCC_CFGR_SWS_PLL)) {
        /* The PLL never locked; the core is still on the 8 MHz HSI. Restart
         * and try again rather than run with wrong baud rates. */
        SCB_AIRCR = SCB_AIRCR_RESET;
        for (;;) {
        }
    }

    port_pclk1_hz = sysclk / 2u;
    port_pclk2_hz = sysclk;
    return sysclk;
}

void hal_system_init(void)
{
    /* The second half of going to sleep: see hal_power.c. Checking the reset
     * flag as well means random RAM contents after power-up cannot match. */
    bool software_reset = (RCC->CSR & RCC_CSR_SFTRSTF) != 0u;
    bool sleep_requested = software_reset && port_sleep_request == PORT_SLEEP_REQUEST_MAGIC;
    port_sleep_request = 0u;
    RCC->CSR |= RCC_CSR_RMVF;
    if (sleep_requested) {
        port_power_stop_then_reset();
    }

    uint32_t sysclk = clock_init();

    /* AFIO, every GPIO port. Keep SWD usable at all times: losing it would make
     * the box unrecoverable once it is back in the car. */
    RCC->APB2ENR |= RCC_APB2ENR_AFIOEN | (0xFu * RCC_APB2ENR_IOPAEN);
    AFIO->MAPR = (AFIO->MAPR & ~AFIO_MAPR_SWJ_MASK) | AFIO_MAPR_SWJ_SWD_ONLY;

#ifdef BOARD_INIT_LOW_PINS
    static const uint8_t INIT_LOW_PINS[] = BOARD_INIT_LOW_PINS;
    for (size_t i = 0u; i < sizeof(INIT_LOW_PINS); i++) {
        port_gpio_write(INIT_LOW_PINS[i], 0);
        port_gpio_configure(INIT_LOW_PINS[i], GPIO_CFG_OUTPUT_PP_2MHZ);
    }
#endif

    SYSTICK->LOAD = sysclk / 1000u - 1u;
    SYSTICK->VAL = 0u;
    SYSTICK->CTRL = SYSTICK_ENABLE_INT_AHB;
}

void SysTick_Handler(void)
{
    s_ms_ticks++;
}

uint32_t hal_time_ms(void)
{
    return s_ms_ticks;
}

bool hal_system_clock_degraded(void)
{
    return s_clock_degraded;
}

void hal_watchdog_start(void)
{
    /* Do not let a debugger halt trigger a reset. */
    DBGMCU_CR |= DBGMCU_CR_IWDG_STOP;

    IWDG->KR = IWDG_KEY_UNLOCK;
    IWDG->PR = 4u;     /* 40 kHz LSI / 64 = 625 Hz (nominal) */
    IWDG->RLR = 1250u; /* about 2 s; LSI varies from 30 to 60 kHz */
    IWDG->KR = IWDG_KEY_RELOAD;
    IWDG->KR = IWDG_KEY_START;
}

void hal_watchdog_kick(void)
{
    IWDG->KR = IWDG_KEY_RELOAD;
}

void port_gpio_configure(uint8_t pin, uint32_t cfg_nibble)
{
    gpio_regs_t *port = GPIO_PORT(pin >> 4);
    uint32_t number = pin & 0x0Fu;
    reg32_t *cr = number < 8u ? &port->CRL : &port->CRH;
    uint32_t shift = (number & 7u) * 4u;

    *cr = (*cr & ~(0xFu << shift)) | (cfg_nibble << shift);
}

void port_gpio_write(uint8_t pin, int level)
{
    uint32_t bit = 1u << (pin & 0x0Fu);
    GPIO_PORT(pin >> 4)->BSRR = level != 0 ? bit : bit << 16;
}

void port_nvic_enable(uint32_t irq, uint8_t priority)
{
    NVIC_IPR[irq] = priority;
    NVIC_ISER[irq / 32u] = 1u << (irq % 32u);
}
