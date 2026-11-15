/*
 * Line-based command protocol between tools/swd_tool.py and the board. Plain
 * text, so it can also be tried by hand in the Arduino Serial Monitor.
 *
 *   V                       -> OK arduino-swd 1
 *   C                       -> OK <dpidr>            connect
 *   R <addr>                -> OK <value>            read 32 bits
 *   D <addr> <count>        -> OK <value>...         read up to 64 words
 *   W <addr> <value>        -> OK                    write 32 bits
 *   H <addr> <value>        -> OK                    write 16 bits
 *   P <addr> <hex bytes>    -> OK                    program flash, up to 64 bytes
 *   T                       -> OK CR=1 IR=1 ...      test the wires, see swd_cmd_line_test
 *   K                       -> OK <dpidr> SLOW=n     keep connecting for about 20 s at two
 *                                                    clock speeds, and halt the chip the
 *                                                    moment it answers. On failure:
 *                                                    ERR NOACK REPLIES=n, the attempts
 *                                                    where anything but silence came back
 *   Z                       -> OK IDLE=n F=bits S=bits  raw reply bits at fast and slow clock
 *   Y <request> <idle> <wake> -> OK bits             one raw read experiment
 *
 * Numbers are hexadecimal. Any failure answers "ERR <reason>".
 *
 * The includer defines, before including this file:
 *   swd_out_char(char)
 *   swd_clk_read()    current SWCLK level, 0 or 1
 *   swd_supply_mv()   voltage on the supply-sense input, in millivolts
 *   swd_set_slow(on)  select a much slower SWD clock
 */
#ifndef SWD_COMMANDS_H
#define SWD_COMMANDS_H

#include "swd_core.h"

#define SWD_LINE_MAX 160u
#define SWD_MAX_READ_WORDS 64u

#define STM32_FLASH_SR 0x4002200Cul
#define STM32_FLASH_SR_BSY 0x01ul
#define STM32_FLASH_SR_ERRORS 0x14ul
#define STM32_FLASH_BUSY_POLLS 2000u

static void swd_out_string(const char *text)
{
    while (*text != '\0') {
        swd_out_char(*text++);
    }
}

static void swd_out_hex32(uint32_t value)
{
    static const char HEX_DIGITS[] = "0123456789ABCDEF";
    for (int8_t shift = 28; shift >= 0; shift -= 4) {
        swd_out_char(HEX_DIGITS[(value >> shift) & 0xFu]);
    }
}

static void swd_reply_error(uint8_t result)
{
    switch (result) {
    case SWD_FAULT:      swd_out_string("ERR FAULT\n"); break;
    case SWD_WAIT:       swd_out_string("ERR WAIT\n"); break;
    case SWD_ERR_PARITY: swd_out_string("ERR PARITY\n"); break;
    case SWD_ERR_TIMEOUT: swd_out_string("ERR TIMEOUT\n"); break;
    default:             swd_out_string("ERR NOACK\n"); break;
    }
}

static int8_t swd_hex_digit(char c)
{
    if (c >= '0' && c <= '9') { return (int8_t)(c - '0'); }
    if (c >= 'A' && c <= 'F') { return (int8_t)(c - 'A' + 10); }
    if (c >= 'a' && c <= 'f') { return (int8_t)(c - 'a' + 10); }
    return -1;
}

/* Parse one space-separated hex number and advance past it. */
static bool swd_parse_hex(const char **cursor, uint32_t *value)
{
    const char *p = *cursor;
    uint8_t digits = 0u;
    uint32_t result = 0u;

    while (*p == ' ') {
        p++;
    }
    while (swd_hex_digit(*p) >= 0 && digits < 9u) {
        result = (result << 4) | (uint8_t)swd_hex_digit(*p);
        p++;
        digits++;
    }
    if (digits == 0u || digits > 8u) {
        return false;
    }
    *cursor = p;
    *value = result;
    return true;
}

static void swd_cmd_read_block(uint32_t address, uint32_t count)
{
    uint32_t value = 0u;

    if (count == 0u || count > SWD_MAX_READ_WORDS) {
        swd_out_string("ERR BADCOUNT\n");
        return;
    }
    /* Read everything before replying, so an error never follows a partial OK. */
    static uint32_t words[SWD_MAX_READ_WORDS];
    for (uint32_t i = 0u; i < count; i++) {
        uint8_t result = swd_mem_read32(address + i * 4u, &value);
        if (result != SWD_OK) {
            swd_reply_error(result);
            return;
        }
        words[i] = value;
    }
    swd_out_string("OK");
    for (uint32_t i = 0u; i < count; i++) {
        swd_out_char(' ');
        swd_out_hex32(words[i]);
    }
    swd_out_char('\n');
}

/* Write halfwords, checking the flash controller after each one. The caller has
 * already unlocked the controller and set its programming bit. */
static void swd_cmd_program(uint32_t address, const char *hex)
{
    while (*hex == ' ') {
        hex++;
    }
    while (*hex != '\0') {
        int8_t digits[4];
        for (uint8_t i = 0u; i < 4u; i++) {
            digits[i] = swd_hex_digit(hex[i]);
            if (digits[i] < 0) {
                swd_out_string("ERR BADHEX\n");
                return;
            }
        }
        hex += 4;

        /* Bytes arrive in memory order; the chip is little-endian. */
        uint16_t halfword = (uint16_t)(((uint16_t)digits[2] << 12) | ((uint16_t)digits[3] << 8) |
                                       ((uint16_t)digits[0] << 4) | (uint16_t)digits[1]);
        uint8_t result = swd_mem_write16(address, halfword);
        if (result != SWD_OK) {
            swd_reply_error(result);
            return;
        }

        uint32_t status = STM32_FLASH_SR_BSY;
        for (uint16_t poll = 0u; poll < STM32_FLASH_BUSY_POLLS && (status & STM32_FLASH_SR_BSY); poll++) {
            result = swd_mem_read32(STM32_FLASH_SR, &status);
            if (result != SWD_OK) {
                swd_reply_error(result);
                return;
            }
        }
        if (status & STM32_FLASH_SR_BSY) {
            swd_out_string("ERR BUSY\n");
            return;
        }
        if (status & STM32_FLASH_SR_ERRORS) {
            swd_out_string("ERR FLASH ");
            swd_out_hex32(status);
            swd_out_char('\n');
            return;
        }
        address += 2u;
    }
    swd_out_string("OK\n");
}

static void swd_out_field(const char *name, uint32_t value)
{
    char digits[6];
    uint8_t count = 0u;

    swd_out_char(' ');
    swd_out_string(name);
    swd_out_char('=');
    do {
        digits[count++] = (char)('0' + value % 10u);
        value /= 10u;
    } while (value != 0u && count < sizeof(digits));
    while (count != 0u) {
        swd_out_char(digits[--count]);
    }
}

/*
 * Check the wires from this end, without needing the chip to respond:
 *   CR, IR  CLK and SWD read high when released: the pull-ups work
 *   CL, IL  CLK and SWD read low when pulled low: the pins can drive them
 *   CI      CLK while SWD is pulled low: 0 means the two are shorted together
 *   IC      SWD while CLK is pulled low: 0 means the two are shorted together
 *   ACK     raw reply to a connection attempt: 7 is silence, 1 is success
 *   MV      supply-sense input, in millivolts
 */
static void swd_settle(void)
{
    for (uint8_t i = 0u; i < 50u; i++) {
        swd_delay();
    }
}

static void swd_cmd_line_test(void)
{
    uint32_t dpidr = 0u;
    uint8_t clk_released, io_released, clk_low, io_low, clk_with_io_low, io_with_clk_low;

    swd_clk_release();
    swd_io_release();
    swd_settle();
    clk_released = (uint8_t)swd_clk_read();
    io_released = (uint8_t)swd_io_read();

    swd_clk_low();
    swd_settle();
    clk_low = (uint8_t)swd_clk_read();
    io_with_clk_low = (uint8_t)swd_io_read();
    swd_clk_release();

    swd_io_low();
    swd_settle();
    io_low = (uint8_t)swd_io_read();
    clk_with_io_low = (uint8_t)swd_clk_read();
    swd_io_release();
    swd_settle();

    swd_last_ack = 7u;
    (void)swd_connect(&dpidr);

    swd_out_string("OK");
    swd_out_field("CR", clk_released);
    swd_out_field("IR", io_released);
    swd_out_field("CL", clk_low);
    swd_out_field("IL", io_low);
    swd_out_field("CI", clk_with_io_low);
    swd_out_field("IC", io_with_clk_low);
    swd_out_field("ACK", swd_last_ack);
    swd_out_field("MV", swd_supply_mv());
    swd_out_char('\n');
}

/*
 * For firmware that turns SWD off soon after boot: keep trying while the box is
 * powered up, and halt the core in the moment before the firmware can do that.
 * The lines are held low between attempts so that they do not feed the chip
 * through its pin protection while its supply is disconnected.
 */
static void swd_cmd_catch(void)
{
    uint32_t dpidr = 0u;
    uint16_t replies = 0u; /* attempts where anything other than silence came back */

    for (uint16_t attempt = 0u; attempt < 8000u; attempt++) {
        bool slow = (attempt & 3u) == 3u;
        swd_set_slow(slow);
        swd_last_ack = 7u;
        if (swd_connect(&dpidr) == SWD_OK) {
            uint8_t result = swd_mem_write32(0xE000EDF0ul, 0xA05F0003ul); /* halt */
            if (result != SWD_OK) {
                swd_reply_error(result);
                return;
            }
            swd_out_string("OK ");
            swd_out_hex32(dpidr);
            swd_out_field("SLOW", slow ? 1u : 0u);
            swd_out_char('\n');
            return;
        }
        if (swd_last_ack != 7u) {
            replies++;
        }
        swd_clk_low();
        swd_io_low();
        for (uint16_t i = 0u; i < 300u; i++) {
            swd_delay();
        }
        swd_clk_release();
        swd_io_release();
    }
    swd_set_slow(false);
    swd_out_string("ERR NOACK");
    swd_out_field("REPLIES", replies);
    swd_out_char('\n');
}

/*
 * Send the "read ID" request and print the raw bits that come back, without
 * interpreting them. A healthy reply is 100 (OK), then the 32-bit ID, lowest bit
 * first, then a parity bit. Only reads: it changes nothing on the chip.
 */
static void swd_capture_reply(void)
{
    static const uint8_t READ_ID_REQUEST = 0xA5u;

    swd_wake_sequence();
    for (uint8_t i = 0u; i < 8u; i++) {
        swd_write_bit((uint8_t)((READ_ID_REQUEST >> i) & 1u));
    }
    swd_io_release();
    swd_clock_cycle();
    for (uint8_t i = 0u; i < 44u; i++) {
        swd_out_char(swd_read_bit() ? '1' : '0');
    }
    swd_idle_cycles(8u);
}

/*
 * One raw experiment: optionally wake the port, idle for a chosen number of
 * clocks, send a chosen request byte (0 sends none), then print 44 raw bits.
 * Comparing the bits across experiments shows what the reply actually depends
 * on. Request bytes only ever ask to read, so this changes nothing on the chip.
 */
static void swd_cmd_experiment(uint32_t request, uint32_t idle_clocks, uint32_t wake)
{
    if (request > 0xFFul || idle_clocks > 0xFFul || (request != 0u && (request & 0x04ul) == 0u)) {
        swd_out_string("ERR BADCMD\n"); /* bit 2 clear would be a write request */
        return;
    }
    if (wake != 0u) {
        swd_wake_sequence();
    }
    swd_idle_cycles((uint8_t)idle_clocks);
    for (uint8_t i = 0u; request != 0u && i < 8u; i++) {
        swd_write_bit((uint8_t)((request >> i) & 1u));
    }
    swd_io_release();
    swd_clock_cycle();
    swd_out_string("OK ");
    for (uint8_t i = 0u; i < 44u; i++) {
        swd_out_char(swd_read_bit() ? '1' : '0');
    }
    swd_idle_cycles(8u);
    swd_out_char('\n');
}

static void swd_cmd_raw_capture(void)
{
    swd_io_release();
    swd_clk_release();
    swd_settle();
    swd_out_string("OK");
    swd_out_field("IDLE", swd_io_read() ? 1u : 0u);
    swd_out_string(" F=");
    swd_capture_reply();
    swd_set_slow(true);
    swd_out_string(" S=");
    swd_capture_reply();
    swd_set_slow(false);
    swd_out_char('\n');
}

static void swd_execute_line(const char *line)
{
    const char *cursor = line + 1;
    uint32_t a = 0u;
    uint32_t b = 0u;
    uint8_t result;

    switch (line[0]) {
    case 'V':
        swd_out_string("OK arduino-swd 1\n");
        return;
    case 'T':
        swd_cmd_line_test();
        return;
    case 'K':
        swd_cmd_catch();
        return;
    case 'Z':
        swd_cmd_raw_capture();
        return;
    case 'Y': {
        uint32_t wake = 0u;
        if (!swd_parse_hex(&cursor, &a) || !swd_parse_hex(&cursor, &b) || !swd_parse_hex(&cursor, &wake)) {
            break;
        }
        swd_cmd_experiment(a, b, wake);
        return;
    }
    case 'C':
        result = swd_connect(&a);
        if (result != SWD_OK) {
            swd_reply_error(result);
            return;
        }
        swd_out_string("OK ");
        swd_out_hex32(a);
        swd_out_char('\n');
        return;
    case 'R':
        if (!swd_parse_hex(&cursor, &a)) {
            break;
        }
        swd_cmd_read_block(a, 1u);
        return;
    case 'D':
        if (!swd_parse_hex(&cursor, &a) || !swd_parse_hex(&cursor, &b)) {
            break;
        }
        swd_cmd_read_block(a, b);
        return;
    case 'W':
        if (!swd_parse_hex(&cursor, &a) || !swd_parse_hex(&cursor, &b)) {
            break;
        }
        result = swd_mem_write32(a, b);
        if (result == SWD_OK) {
            swd_out_string("OK\n");
        } else {
            swd_reply_error(result);
        }
        return;
    case 'H':
        if (!swd_parse_hex(&cursor, &a) || !swd_parse_hex(&cursor, &b) || b > 0xFFFFul) {
            break;
        }
        result = swd_mem_write16(a, (uint16_t)b);
        if (result == SWD_OK) {
            swd_out_string("OK\n");
        } else {
            swd_reply_error(result);
        }
        return;
    case 'P':
        if (!swd_parse_hex(&cursor, &a)) {
            break;
        }
        swd_cmd_program(a, cursor);
        return;
    default:
        break;
    }
    swd_out_string("ERR BADCMD\n");
}

/* Feed one received character; runs the command when a line completes. */
static void swd_feed_char(char c)
{
    static char line[SWD_LINE_MAX];
    static uint8_t length;
    static bool overflow;

    if (c == '\r') {
        return;
    }
    if (c != '\n') {
        if (length < SWD_LINE_MAX - 1u) {
            line[length++] = c;
        } else {
            overflow = true;
        }
        return;
    }
    line[length] = '\0';
    if (overflow) {
        swd_out_string("ERR TOOLONG\n");
    } else if (length != 0u) {
        swd_execute_line(line);
    }
    length = 0u;
    overflow = false;
}

#endif /* SWD_COMMANDS_H */
