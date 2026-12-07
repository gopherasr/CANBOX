/* bxCAN driver: interrupt-driven receive into a software queue. */
#include "board.h"
#include "can_timing.h"
#include "hal.h"
#include "port.h"

#define RX_QUEUE_SIZE 32u /* power of two; about 100 ms of a busy 95 kbit/s bus */
#define IRQ_PRIORITY_CAN 0x40u

static can_frame_t s_rx_queue[RX_QUEUE_SIZE];
static volatile uint32_t s_rx_head; /* written by the ISR */
static volatile uint32_t s_rx_tail; /* written by the main loop */
static volatile hal_can_stats_t s_stats;
static bool s_listen_only;
static bool s_ready; /* started and on the bus: the only state in which a frame may be queued */

static bool wait_inak(uint32_t expected)
{
    for (uint32_t i = 0u; i < PORT_WAIT_LOOPS; i++) {
        if ((CAN1->MSR & CAN_MSR_INAK) == expected) {
            return true;
        }
    }
    return false;
}

static void configure_pins(void)
{
    uint32_t mapr = AFIO->MAPR & ~(AFIO_MAPR_SWJ_MASK | AFIO_MAPR_CAN_REMAP_MASK);
    AFIO->MAPR = mapr | AFIO_MAPR_SWJ_SWD_ONLY |
                 ((uint32_t)BOARD_CAN_REMAP << AFIO_MAPR_CAN_REMAP_SHIFT);

    port_gpio_write(BOARD_CAN_RX_PIN, 1); /* pull-up */
    port_gpio_configure(BOARD_CAN_RX_PIN, GPIO_CFG_INPUT_PULL);
    port_gpio_configure(BOARD_CAN_TX_PIN, GPIO_CFG_AF_PP_50MHZ);

#if BOARD_CAN_STANDBY_PIN != BOARD_PIN_NONE
    port_gpio_write(BOARD_CAN_STANDBY_PIN, BOARD_CAN_STANDBY_ACTIVE_HIGH ? 0 : 1);
    port_gpio_configure(BOARD_CAN_STANDBY_PIN, GPIO_CFG_OUTPUT_PP_2MHZ);
#endif
}

static void accept_all_frames(void)
{
    CAN1->FMR |= CAN_FMR_FINIT;
    CAN1->FA1R = 0u;
    CAN1->FM1R = 0u;      /* mask mode */
    CAN1->FS1R = 1u;      /* filter 0 is 32-bit */
    CAN1->FFA1R = 0u;     /* to FIFO 0 */
    CAN1->FILTER[0].FR1 = 0u;
    CAN1->FILTER[0].FR2 = 0u; /* a zero mask matches everything */
    CAN1->FA1R = 1u;
    CAN1->FMR &= ~CAN_FMR_FINIT;
}

bool hal_can_init(const hal_can_config_t *config)
{
    can_timing_t timing;

    s_ready = false;
    if (!can_timing_calc(port_pclk1_hz, config->bitrate, &timing)) {
        return false;
    }

    RCC->APB1ENR |= RCC_APB1ENR_CAN1EN;
    /* Nothing queued before a restart may go out after it. */
    CAN1->TSR = CAN_TSR_ABRQ_ALL;
    configure_pins();

    CAN1->MCR = CAN_MCR_INRQ; /* also clears the SLEEP bit set by a chip reset */
    if (!wait_inak(CAN_MSR_INAK)) {
        return false;
    }

    /* TXFP keeps frames in the order they were queued. Without it, frames with the same
     * ID leave by mailbox number, so two waiting display frames could swap places. */
    CAN1->MCR = CAN_MCR_INRQ | CAN_MCR_ABOM | CAN_MCR_TXFP;

    uint32_t btr = ((uint32_t)timing.sjw - 1u) << 24 |
                   ((uint32_t)timing.tseg2 - 1u) << 20 |
                   ((uint32_t)timing.tseg1 - 1u) << 16 |
                   ((uint32_t)timing.prescaler - 1u);
    s_listen_only = config->listen_only;
    if (s_listen_only) {
        btr |= CAN_BTR_SILM;
    }
    CAN1->BTR = btr;

    accept_all_frames();

    CAN1->IER = CAN_IER_FMPIE0 | CAN_IER_FOVIE0;
    port_nvic_enable(IRQ_CAN1_RX0, IRQ_PRIORITY_CAN);

    /* Leaving init mode needs 11 recessive bits. If this fails the transceiver
     * or the pin choice is wrong; the application retries periodically. */
    CAN1->MCR &= ~CAN_MCR_INRQ;
    s_ready = wait_inak(0u);
    return s_ready;
}

#define RFOM_WAIT_LOOPS 1000u /* far longer than a release takes; never hang in an interrupt */

void CAN1_RX0_IRQHandler(void)
{
    if ((CAN1->RF0R & CAN_RF0R_FOVR) != 0u) {
        s_stats.hw_overruns++;
        CAN1->RF0R = CAN_RF0R_FOVR; /* write 1 to clear */
    }

    while ((CAN1->RF0R & CAN_RF0R_FMP_MASK) != 0u) {
        uint32_t head = s_rx_head;
        uint32_t next = (head + 1u) & (RX_QUEUE_SIZE - 1u);

        if (next == s_rx_tail) {
            s_stats.rx_dropped++;
        } else {
            can_frame_t *frame = &s_rx_queue[head];
            uint32_t rir = CAN1->RX[0].RIR;
            uint32_t low = CAN1->RX[0].RDLR;
            uint32_t high = CAN1->RX[0].RDHR;

            frame->extended = (rir & CAN_RIR_IDE) != 0u;
            frame->rtr = (rir & CAN_RIR_RTR) != 0u;
            frame->id = frame->extended ? rir >> 3 : rir >> 21;
            frame->dlc = (uint8_t)(CAN1->RX[0].RDTR & 0x0Fu);
            if (frame->dlc > 8u) {
                frame->dlc = 8u; /* DLC 9..15 still means 8 data bytes */
            }
            for (uint32_t i = 0u; i < 4u; i++) {
                frame->data[i] = (uint8_t)(low >> (8u * i));
                frame->data[4u + i] = (uint8_t)(high >> (8u * i));
            }
            frame->timestamp_ms = hal_time_ms();

            s_rx_head = next;
            s_stats.rx_frames++;
        }
        /* Release the FIFO slot and wait until the hardware has done it. Without the
         * wait, this chip's frame count is still stale on the next pass, and captures
         * showed every frame being delivered twice. */
        CAN1->RF0R = CAN_RF0R_RFOM;
        for (uint32_t wait = 0u; wait < RFOM_WAIT_LOOPS && (CAN1->RF0R & CAN_RF0R_RFOM) != 0u; wait++) {
        }
    }
}

bool hal_can_receive(can_frame_t *frame)
{
    uint32_t tail = s_rx_tail;
    if (tail == s_rx_head) {
        return false;
    }
    *frame = s_rx_queue[tail];
    PORT_COMPILER_BARRIER(); /* finish reading the slot before the ISR may reuse it */
    s_rx_tail = (tail + 1u) & (RX_QUEUE_SIZE - 1u);
    return true;
}

bool hal_can_transmit(const can_frame_t *frame)
{
    /* A controller that did not start may still join the bus later on its own. Frames
     * queued then would leave at a time nobody chose, so queue none. */
    if (s_listen_only || !s_ready) {
        return false;
    }

    for (uint32_t box = 0u; box < 3u; box++) {
        if ((CAN1->TSR & (CAN_TSR_TME0 << box)) == 0u) {
            continue;
        }
        can_tx_mailbox_t *mailbox = &CAN1->TX[box];
        uint32_t low = 0u;
        uint32_t high = 0u;
        for (uint32_t i = 0u; i < 4u; i++) {
            low |= (uint32_t)frame->data[i] << (8u * i);
            high |= (uint32_t)frame->data[4u + i] << (8u * i);
        }
        mailbox->TDTR = frame->dlc & 0x0Fu;
        mailbox->TDLR = low;
        mailbox->TDHR = high;
        mailbox->TIR = (frame->extended ? (frame->id << 3) | CAN_RIR_IDE : frame->id << 21) |
                       (frame->rtr ? CAN_RIR_RTR : 0u) | CAN_TIR_TXRQ;
        s_stats.tx_frames++;
        return true;
    }
    return false;
}

void hal_can_abort_transmit(void)
{
    CAN1->TSR = CAN_TSR_ABRQ_ALL;
}

void hal_can_get_stats(hal_can_stats_t *stats)
{
    stats->rx_frames = s_stats.rx_frames;
    stats->rx_dropped = s_stats.rx_dropped;
    stats->hw_overruns = s_stats.hw_overruns;
    stats->tx_frames = s_stats.tx_frames;
}
