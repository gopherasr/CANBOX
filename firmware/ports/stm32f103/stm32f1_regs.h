/*
 * Minimal STM32F10x register definitions: only what this port uses, so the
 * project has no vendor dependency. Layouts follow ST RM0008. The register
 * compatible MH2103 is expected to match; see docs/01-hardware.md.
 */
#ifndef STM32F1_REGS_H
#define STM32F1_REGS_H

#include <stddef.h>
#include <stdint.h>

typedef volatile uint32_t reg32_t;

/* ---- RCC ----------------------------------------------------------------- */
typedef struct {
    reg32_t CR, CFGR, CIR, APB2RSTR, APB1RSTR, AHBENR, APB2ENR, APB1ENR, BDCR, CSR;
} rcc_regs_t;
#define RCC ((rcc_regs_t *)0x40021000UL)

#define RCC_CR_HSEON         (1u << 16)
#define RCC_CR_HSERDY        (1u << 17)
#define RCC_CR_PLLON         (1u << 24)
#define RCC_CR_PLLRDY        (1u << 25)
#define RCC_CFGR_SW_PLL      (2u << 0)
#define RCC_CFGR_SWS_MASK    (3u << 2)
#define RCC_CFGR_SWS_PLL     (2u << 2)
#define RCC_CFGR_PPRE1_DIV2  (4u << 8)
#define RCC_CFGR_PLLSRC_HSE  (1u << 16)
#define RCC_CFGR_PLLXTPRE    (1u << 17)
#define RCC_CFGR_PLLMUL(x)   ((uint32_t)((x) - 2u) << 18)
#define RCC_APB2ENR_AFIOEN   (1u << 0)
#define RCC_APB2ENR_IOPAEN   (1u << 2) /* port B is the next bit, and so on */
#define RCC_APB2ENR_USART1EN (1u << 14)
#define RCC_APB1ENR_USART2EN (1u << 17)
#define RCC_APB1ENR_USART3EN (1u << 18)
#define RCC_APB1ENR_CAN1EN   (1u << 25)
#define RCC_APB1ENR_PWREN    (1u << 28)
#define RCC_CSR_RMVF         (1u << 24)
#define RCC_CSR_SFTRSTF      (1u << 28)

/* ---- Flash --------------------------------------------------------------- */
typedef struct {
    reg32_t ACR;
} flash_regs_t;
#define FLASH ((flash_regs_t *)0x40022000UL)
#define FLASH_ACR_LATENCY_2 (2u << 0)
#define FLASH_ACR_PRFTBE    (1u << 4)

/* ---- GPIO and AFIO ------------------------------------------------------- */
typedef struct {
    reg32_t CRL, CRH, IDR, ODR, BSRR, BRR, LCKR;
} gpio_regs_t;
#define GPIO_PORT(index) ((gpio_regs_t *)(0x40010800UL + 0x400UL * (uint32_t)(index)))

/* A CRL/CRH nibble: CNF[1:0] MODE[1:0] */
#define GPIO_CFG_ANALOG         0x0u
#define GPIO_CFG_INPUT_FLOATING 0x4u
#define GPIO_CFG_INPUT_PULL     0x8u /* direction comes from the ODR bit */
#define GPIO_CFG_OUTPUT_PP_2MHZ 0x2u
#define GPIO_CFG_AF_PP_50MHZ    0xBu

typedef struct {
    reg32_t EVCR, MAPR, EXTICR[4], RESERVED, MAPR2;
} afio_regs_t;
#define AFIO ((afio_regs_t *)0x40010000UL)
#define AFIO_MAPR_USART1_REMAP    (1u << 2)
#define AFIO_MAPR_CAN_REMAP_SHIFT 13u
#define AFIO_MAPR_CAN_REMAP_MASK  (3u << AFIO_MAPR_CAN_REMAP_SHIFT)
#define AFIO_MAPR_SWJ_MASK        (7u << 24)
#define AFIO_MAPR_SWJ_SWD_ONLY    (2u << 24) /* frees PA15/PB3/PB4; keeps SWD */

/* ---- EXTI, PWR, IWDG ----------------------------------------------------- */
typedef struct {
    reg32_t IMR, EMR, RTSR, FTSR, SWIER, PR;
} exti_regs_t;
#define EXTI ((exti_regs_t *)0x40010400UL)

typedef struct {
    reg32_t CR, CSR;
} pwr_regs_t;
#define PWR ((pwr_regs_t *)0x40007000UL)
#define PWR_CR_LPDS (1u << 0)
#define PWR_CR_PDDS (1u << 1)
#define PWR_CR_CWUF (1u << 2)

typedef struct {
    reg32_t KR, PR, RLR, SR;
} iwdg_regs_t;
#define IWDG ((iwdg_regs_t *)0x40003000UL)
#define IWDG_KEY_RELOAD 0xAAAAu
#define IWDG_KEY_UNLOCK 0x5555u
#define IWDG_KEY_START  0xCCCCu

/* ---- USART --------------------------------------------------------------- */
typedef struct {
    reg32_t SR, DR, BRR, CR1, CR2, CR3, GTPR;
} usart_regs_t;
#define USART1 ((usart_regs_t *)0x40013800UL)
#define USART2 ((usart_regs_t *)0x40004400UL)
#define USART3 ((usart_regs_t *)0x40004800UL)
#define USART_SR_ORE    (1u << 3)
#define USART_SR_RXNE   (1u << 5)
#define USART_SR_TXE    (1u << 7)
#define USART_CR1_RE    (1u << 2)
#define USART_CR1_TE    (1u << 3)
#define USART_CR1_RXNEIE (1u << 5)
#define USART_CR1_TXEIE (1u << 7)
#define USART_CR1_UE    (1u << 13)

/* ---- bxCAN --------------------------------------------------------------- */
typedef struct {
    reg32_t TIR, TDTR, TDLR, TDHR;
} can_tx_mailbox_t;

typedef struct {
    reg32_t RIR, RDTR, RDLR, RDHR;
} can_rx_fifo_t;

typedef struct {
    reg32_t FR1, FR2;
} can_filter_t;

typedef struct {
    reg32_t MCR, MSR, TSR, RF0R, RF1R, IER, ESR, BTR;
    reg32_t RESERVED0[88];
    can_tx_mailbox_t TX[3];
    can_rx_fifo_t    RX[2];
    reg32_t RESERVED1[12];
    reg32_t FMR, FM1R;
    reg32_t RESERVED2;
    reg32_t FS1R;
    reg32_t RESERVED3;
    reg32_t FFA1R;
    reg32_t RESERVED4;
    reg32_t FA1R;
    reg32_t RESERVED5[8];
    can_filter_t FILTER[14];
} can_regs_t;
#define CAN1 ((can_regs_t *)0x40006400UL)

#define CAN_MCR_INRQ   (1u << 0)
#define CAN_MCR_TXFP   (1u << 2) /* send mailboxes in request order, not by ID then number */
#define CAN_MCR_ABOM   (1u << 6)
#define CAN_MSR_INAK   (1u << 0)
#define CAN_TSR_TME0   (1u << 26)
#define CAN_TSR_ABRQ_ALL ((1u << 7) | (1u << 15) | (1u << 23))
#define CAN_RF0R_FMP_MASK 3u
#define CAN_RF0R_FOVR  (1u << 4)
#define CAN_RF0R_RFOM  (1u << 5)
#define CAN_IER_FMPIE0 (1u << 1)
#define CAN_IER_FOVIE0 (1u << 3)
#define CAN_BTR_SILM   (1u << 31)
#define CAN_RIR_RTR    (1u << 1)
#define CAN_RIR_IDE    (1u << 2)
#define CAN_TIR_TXRQ   (1u << 0)
#define CAN_FMR_FINIT  (1u << 0)

/* ---- Cortex-M3 system peripherals ---------------------------------------- */
typedef struct {
    reg32_t CTRL, LOAD, VAL, CALIB;
} systick_regs_t;
#define SYSTICK ((systick_regs_t *)0xE000E010UL)
#define SYSTICK_ENABLE_INT_AHB 7u

#define NVIC_ISER   ((reg32_t *)0xE000E100UL)
#define NVIC_IPR    ((volatile uint8_t *)0xE000E400UL)
#define SCB_AIRCR   (*(reg32_t *)0xE000ED0CUL)
#define SCB_SCR     (*(reg32_t *)0xE000ED10UL)
#define SCB_AIRCR_RESET    (0x05FA0000u | (1u << 2))
#define SCB_SCR_SLEEPDEEP  (1u << 2)
#define DBGMCU_CR   (*(reg32_t *)0xE0042004UL) /* only a power-on reset clears it */
#define DBGMCU_CR_DBG_SLEEP   (1u << 0)
#define DBGMCU_CR_DBG_STOP    (1u << 1)
#define DBGMCU_CR_DBG_STANDBY (1u << 2)
#define DBGMCU_CR_IWDG_STOP   (1u << 8)

/* IRQ numbers (STM32F103 high density) */
#define IRQ_EXTI0        6u
#define IRQ_CAN1_RX0    20u
#define IRQ_EXTI9_5     23u
#define IRQ_USART1      37u
#define IRQ_USART2      38u
#define IRQ_USART3      39u
#define IRQ_EXTI15_10   40u
#define IRQ_COUNT       60u

/* Layout checks catch a miscounted reserved block at compile time. */
#define REG_LAYOUT_CHECK(type, field, offset) \
    _Static_assert(offsetof(type, field) == (offset), #type "." #field " offset")

REG_LAYOUT_CHECK(rcc_regs_t, CSR, 0x24);
REG_LAYOUT_CHECK(afio_regs_t, MAPR, 0x04);
REG_LAYOUT_CHECK(afio_regs_t, EXTICR, 0x08);
REG_LAYOUT_CHECK(usart_regs_t, CR1, 0x0C);
REG_LAYOUT_CHECK(can_regs_t, BTR, 0x01C);
REG_LAYOUT_CHECK(can_regs_t, TX, 0x180);
REG_LAYOUT_CHECK(can_regs_t, RX, 0x1B0);
REG_LAYOUT_CHECK(can_regs_t, FMR, 0x200);
REG_LAYOUT_CHECK(can_regs_t, FM1R, 0x204);
REG_LAYOUT_CHECK(can_regs_t, FS1R, 0x20C);
REG_LAYOUT_CHECK(can_regs_t, FFA1R, 0x214);
REG_LAYOUT_CHECK(can_regs_t, FA1R, 0x21C);
REG_LAYOUT_CHECK(can_regs_t, FILTER, 0x240);

#endif /* STM32F1_REGS_H */
