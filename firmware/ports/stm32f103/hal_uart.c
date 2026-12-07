/* Interrupt-driven USART with software ring buffers. */
#include "board.h"
#include "hal.h"
#include "port.h"

/* Sizes are powers of two. The transmit side is large enough for the sniffer's
 * bursts; a Raise frame is at most 36 bytes. */
#define TX_BUFFER_SIZE 1024u
#define RX_BUFFER_SIZE 256u
#define IRQ_PRIORITY_UART 0x80u

#ifndef BOARD_UART_REMAP
#define BOARD_UART_REMAP 0
#endif

#if BOARD_UART_INSTANCE == 1 && BOARD_UART_REMAP
#define UART_REGS    USART1
#define UART_TX_PIN  BOARD_PIN('B', 6)
#define UART_RX_PIN  BOARD_PIN('B', 7)
#define UART_IRQ     IRQ_USART1
#define UART_CLOCK() (RCC->APB2ENR |= RCC_APB2ENR_USART1EN)
#define UART_PCLK    port_pclk2_hz
#elif BOARD_UART_REMAP
#error "BOARD_UART_REMAP is only supported for USART1"
#elif BOARD_UART_INSTANCE == 1
#define UART_REGS    USART1
#define UART_TX_PIN  BOARD_PIN('A', 9)
#define UART_RX_PIN  BOARD_PIN('A', 10)
#define UART_IRQ     IRQ_USART1
#define UART_CLOCK() (RCC->APB2ENR |= RCC_APB2ENR_USART1EN)
#define UART_PCLK    port_pclk2_hz
#elif BOARD_UART_INSTANCE == 2
#define UART_REGS    USART2
#define UART_TX_PIN  BOARD_PIN('A', 2)
#define UART_RX_PIN  BOARD_PIN('A', 3)
#define UART_IRQ     IRQ_USART2
#define UART_CLOCK() (RCC->APB1ENR |= RCC_APB1ENR_USART2EN)
#define UART_PCLK    port_pclk1_hz
#elif BOARD_UART_INSTANCE == 3
#define UART_REGS    USART3
#define UART_TX_PIN  BOARD_PIN('B', 10)
#define UART_RX_PIN  BOARD_PIN('B', 11)
#define UART_IRQ     IRQ_USART3
#define UART_CLOCK() (RCC->APB1ENR |= RCC_APB1ENR_USART3EN)
#define UART_PCLK    port_pclk1_hz
#else
#error "BOARD_UART_INSTANCE must be 1, 2 or 3"
#endif

static uint8_t s_tx[TX_BUFFER_SIZE];
static uint8_t s_rx[RX_BUFFER_SIZE];
static volatile uint32_t s_tx_head, s_tx_tail;
static volatile uint32_t s_rx_head, s_rx_tail;
static volatile uint32_t s_rx_lost;

void hal_uart_init(uint32_t baud)
{
    UART_CLOCK();

#if BOARD_UART_REMAP
    AFIO->MAPR = (AFIO->MAPR & ~AFIO_MAPR_SWJ_MASK) | AFIO_MAPR_SWJ_SWD_ONLY | AFIO_MAPR_USART1_REMAP;
#endif

    port_gpio_configure(UART_TX_PIN, GPIO_CFG_AF_PP_50MHZ);
    port_gpio_write(UART_RX_PIN, 1); /* pull-up keeps an unconnected line idle */
    port_gpio_configure(UART_RX_PIN, GPIO_CFG_INPUT_PULL);

    UART_REGS->CR1 = 0u;
    UART_REGS->CR2 = 0u;
    UART_REGS->CR3 = 0u;
    UART_REGS->BRR = (UART_PCLK + baud / 2u) / baud;
    UART_REGS->CR1 = USART_CR1_UE | USART_CR1_TE | USART_CR1_RE | USART_CR1_RXNEIE;

    port_nvic_enable(UART_IRQ, IRQ_PRIORITY_UART);
}

void USART_IRQHandler(void)
{
    uint32_t status = UART_REGS->SR;

    /* Reading DR after SR also clears an overrun flag. */
    if ((status & (USART_SR_RXNE | USART_SR_ORE)) != 0u) {
        uint8_t byte = (uint8_t)UART_REGS->DR;
        if ((status & USART_SR_ORE) != 0u) {
            s_rx_lost++;
        }
        if ((status & USART_SR_RXNE) != 0u) {
            uint32_t head = s_rx_head;
            uint32_t next = (head + 1u) & (RX_BUFFER_SIZE - 1u);
            if (next == s_rx_tail) {
                s_rx_lost++;
            } else {
                s_rx[head] = byte;
                s_rx_head = next;
            }
        }
    }

    if ((UART_REGS->CR1 & USART_CR1_TXEIE) != 0u && (status & USART_SR_TXE) != 0u) {
        uint32_t tail = s_tx_tail;
        if (tail == s_tx_head) {
            UART_REGS->CR1 &= ~USART_CR1_TXEIE;
        } else {
            UART_REGS->DR = s_tx[tail];
            s_tx_tail = (tail + 1u) & (TX_BUFFER_SIZE - 1u);
        }
    }
}

bool hal_uart_write(const uint8_t *data, size_t len)
{
    uint32_t head = s_tx_head;
    uint32_t used = (head - s_tx_tail) & (TX_BUFFER_SIZE - 1u);

    if (len > TX_BUFFER_SIZE - 1u - used) {
        return false;
    }
    for (size_t i = 0u; i < len; i++) {
        s_tx[head] = data[i];
        head = (head + 1u) & (TX_BUFFER_SIZE - 1u);
    }
    PORT_COMPILER_BARRIER(); /* the bytes are in place before the ISR can see them */
    s_tx_head = head;

    /* Masked because the ISR also read-modify-writes CR1. */
    PORT_DISABLE_IRQ();
    UART_REGS->CR1 |= USART_CR1_TXEIE;
    PORT_ENABLE_IRQ();
    return true;
}

bool hal_uart_read(uint8_t *byte)
{
    uint32_t tail = s_rx_tail;
    if (tail == s_rx_head) {
        return false;
    }
    *byte = s_rx[tail];
    PORT_COMPILER_BARRIER();
    s_rx_tail = (tail + 1u) & (RX_BUFFER_SIZE - 1u);
    return true;
}

uint32_t hal_uart_rx_lost(void)
{
    return s_rx_lost;
}
