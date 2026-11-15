/*
 * Bit-banged ARM Serial Wire Debug, written against four line primitives so the
 * same code runs on an Arduino and against the simulator in tests/swd_sim.
 *
 * The includer defines, before including this file:
 *   swd_clk_low()     drive SWCLK low
 *   swd_clk_release() let SWCLK rise to 3.3 V through its pull-up
 *   swd_io_low()      drive SWDIO low
 *   swd_io_release()  let SWDIO rise through its pull-up, or be driven by the chip
 *   swd_io_read()     current SWDIO level, 0 or 1
 *   swd_delay()       half a clock period
 *
 * Both lines are only ever pulled low or released (open drain), so a 5 V board
 * never puts 5 V on the 3.3 V chip. Bit timing follows ARM's CMSIS-DAP reference.
 */
#ifndef SWD_CORE_H
#define SWD_CORE_H

#include <stdbool.h>
#include <stdint.h>

/* Result codes. 1, 2 and 4 are the acknowledge values on the wire. */
#define SWD_OK        1u
#define SWD_WAIT      2u
#define SWD_FAULT     4u
#define SWD_ERR_PARITY 8u
#define SWD_ERR_NOACK  7u /* nothing answered: wiring, power or a sleeping chip */
#define SWD_ERR_TIMEOUT 9u

#define SWD_DP_IDCODE    0x0u /* read */
#define SWD_DP_ABORT     0x0u /* write */
#define SWD_DP_CTRLSTAT  0x4u
#define SWD_DP_SELECT    0x8u
#define SWD_DP_RDBUFF    0xCu
#define SWD_AP_CSW       0x0u
#define SWD_AP_TAR       0x4u
#define SWD_AP_DRW       0xCu

#define SWD_WAIT_RETRIES 100u

/* Memory access: 32-bit or 16-bit size, no auto-increment, standard debug bits. */
#define SWD_CSW_32 0x23000002ul
#define SWD_CSW_16 0x23000001ul

static uint32_t swd_current_csw;
static uint8_t swd_last_ack; /* raw bits from the wire, for diagnostics */

static void swd_write_bit(uint8_t bit)
{
    if (bit) {
        swd_io_release();
    } else {
        swd_io_low();
    }
    swd_clk_low();
    swd_delay();
    swd_clk_release();
    swd_delay();
}

static uint8_t swd_read_bit(void)
{
    uint8_t bit;
    swd_clk_low();
    swd_delay();
    bit = swd_io_read();
    swd_clk_release();
    swd_delay();
    return bit;
}

static void swd_clock_cycle(void)
{
    swd_clk_low();
    swd_delay();
    swd_clk_release();
    swd_delay();
}

static void swd_idle_cycles(uint8_t count)
{
    swd_io_low();
    while (count-- != 0u) {
        swd_clock_cycle();
    }
    swd_io_release();
}

static uint8_t swd_transfer_once(bool ap, bool read, uint8_t addr, uint32_t *data)
{
    uint8_t a2 = (addr >> 2) & 1u;
    uint8_t a3 = (addr >> 3) & 1u;
    uint8_t parity = (uint8_t)((ap ? 1u : 0u) ^ (read ? 1u : 0u) ^ a2 ^ a3);
    uint8_t ack = 0u;

    swd_write_bit(1u);          /* start */
    swd_write_bit(ap ? 1u : 0u);
    swd_write_bit(read ? 1u : 0u);
    swd_write_bit(a2);
    swd_write_bit(a3);
    swd_write_bit(parity);
    swd_write_bit(0u);          /* stop */
    swd_write_bit(1u);          /* park */

    swd_io_release();
    swd_clock_cycle();          /* turnaround: the chip takes the line */

    for (uint8_t i = 0u; i < 3u; i++) {
        ack |= (uint8_t)(swd_read_bit() << i);
    }
    swd_last_ack = ack;

    if (ack == SWD_OK && read) {
        uint32_t value = 0u;
        uint8_t computed = 0u;
        for (uint8_t i = 0u; i < 32u; i++) {
            uint8_t bit = swd_read_bit();
            value |= (uint32_t)bit << i;
            computed ^= bit;
        }
        uint8_t received = swd_read_bit();
        swd_clock_cycle();      /* turnaround: we take the line back */
        swd_idle_cycles(8u);
        if (received != computed) {
            return SWD_ERR_PARITY;
        }
        *data = value;
        return SWD_OK;
    }

    if (ack == SWD_OK) {
        uint32_t value = *data;
        uint8_t computed = 0u;
        swd_clock_cycle();      /* turnaround */
        for (uint8_t i = 0u; i < 32u; i++) {
            uint8_t bit = (uint8_t)(value & 1u);
            swd_write_bit(bit);
            computed ^= bit;
            value >>= 1;
        }
        swd_write_bit(computed);
        swd_idle_cycles(8u);
        return SWD_OK;
    }

    /* WAIT, FAULT or silence: hand the line back and idle. */
    swd_clock_cycle();
    swd_idle_cycles(8u);
    return (ack == SWD_WAIT || ack == SWD_FAULT) ? ack : SWD_ERR_NOACK;
}

static uint8_t swd_transfer(bool ap, bool read, uint8_t addr, uint32_t *data)
{
    uint8_t result = SWD_WAIT;
    for (uint8_t attempt = 0u; attempt < SWD_WAIT_RETRIES && result == SWD_WAIT; attempt++) {
        result = swd_transfer_once(ap, read, addr, data);
    }
    return result;
}

static uint8_t swd_dp_read(uint8_t addr, uint32_t *value) { return swd_transfer(false, true, addr, value); }
static uint8_t swd_dp_write(uint8_t addr, uint32_t value) { return swd_transfer(false, false, addr, &value); }
static uint8_t swd_ap_write(uint8_t addr, uint32_t value) { return swd_transfer(true, false, addr, &value); }

/* Clear sticky errors so one failed access cannot poison the next. */
static void swd_clear_errors(void)
{
    (void)swd_dp_write(SWD_DP_ABORT, 0x1Eul);
}

static void swd_line_reset(void)
{
    swd_io_release();
    for (uint8_t i = 0u; i < 56u; i++) {
        swd_clock_cycle();
    }
}

/* The ARM-defined sequence that switches a debug port into SWD mode. */
static void swd_wake_sequence(void)
{
    static const uint16_t JTAG_TO_SWD = 0xE79Eu;

    swd_line_reset();
    for (uint8_t i = 0u; i < 16u; i++) {
        swd_write_bit((uint8_t)((JTAG_TO_SWD >> i) & 1u));
    }
    swd_line_reset();
    swd_idle_cycles(8u);
}

/* Wake the debug port and return its ID. Safe to call at any time. */
static uint8_t swd_connect(uint32_t *dpidr)
{
    uint32_t status = 0u;
    uint8_t result;

    swd_wake_sequence();

    result = swd_dp_read(SWD_DP_IDCODE, dpidr);
    if (result != SWD_OK) {
        return result;
    }

    swd_clear_errors();
    result = swd_dp_write(SWD_DP_SELECT, 0ul); /* AP 0, bank 0: the memory AP */
    if (result != SWD_OK) {
        return result;
    }
    result = swd_dp_write(SWD_DP_CTRLSTAT, 0x50000000ul); /* power up debug and system */
    if (result != SWD_OK) {
        return result;
    }
    for (uint8_t attempt = 0u; attempt < SWD_WAIT_RETRIES; attempt++) {
        result = swd_dp_read(SWD_DP_CTRLSTAT, &status);
        if (result != SWD_OK) {
            return result;
        }
        if ((status & 0xA0000000ul) == 0xA0000000ul) {
            swd_current_csw = 0u;
            return SWD_OK;
        }
    }
    return SWD_ERR_TIMEOUT;
}

static uint8_t swd_set_access(uint32_t csw, uint32_t address)
{
    uint8_t result = SWD_OK;
    if (swd_current_csw != csw) {
        result = swd_ap_write(SWD_AP_CSW, csw);
        if (result != SWD_OK) {
            return result;
        }
        swd_current_csw = csw;
    }
    return swd_ap_write(SWD_AP_TAR, address);
}

static uint8_t swd_mem_read32(uint32_t address, uint32_t *value)
{
    uint32_t discard = 0u;
    uint8_t result = swd_set_access(SWD_CSW_32, address);
    if (result == SWD_OK) {
        /* AP reads are posted: this one starts the access, RDBUFF collects it. */
        result = swd_transfer(true, true, SWD_AP_DRW, &discard);
    }
    if (result == SWD_OK) {
        result = swd_dp_read(SWD_DP_RDBUFF, value);
    }
    if (result != SWD_OK) {
        swd_clear_errors();
    }
    return result;
}

static uint8_t swd_mem_write32(uint32_t address, uint32_t value)
{
    uint32_t discard = 0u;
    uint8_t result = swd_set_access(SWD_CSW_32, address);
    if (result == SWD_OK) {
        result = swd_ap_write(SWD_AP_DRW, value);
    }
    if (result == SWD_OK) {
        result = swd_dp_read(SWD_DP_RDBUFF, &discard); /* surfaces a write fault */
    }
    if (result != SWD_OK) {
        swd_clear_errors();
    }
    return result;
}

static uint8_t swd_mem_write16(uint32_t address, uint16_t value)
{
    uint32_t discard = 0u;
    uint8_t result = swd_set_access(SWD_CSW_16, address);
    if (result == SWD_OK) {
        /* Repeating the value puts it on the correct byte lanes for either
         * halfword position. */
        result = swd_ap_write(SWD_AP_DRW, ((uint32_t)value << 16) | value);
    }
    if (result == SWD_OK) {
        result = swd_dp_read(SWD_DP_RDBUFF, &discard);
    }
    if (result != SWD_OK) {
        swd_clear_errors();
    }
    return result;
}

#endif /* SWD_CORE_H */
