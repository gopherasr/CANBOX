/*
 * Runs the Arduino sketch's real SWD code against a wire-level simulation of an
 * STM32F1 debug port and flash controller. The lines are simulated clock edge by
 * clock edge, so bit order, turnarounds, parity, posted reads and byte lanes are
 * all exercised. Commands arrive on stdin and replies leave on stdout, exactly
 * as they would over the Uno's serial port.
 *
 * Usage: sim_target [--rdp] [--no-reply] [--image file]
 *   --rdp       start with read protection on
 *   --no-reply  a dead chip: nothing answers on SWD
 *   --stray-byte  a junk byte arrives before the first command
 *   --wait N    answer WAIT to the first N memory accesses after connecting
 *   --alive-after N  stay silent for N line resets, then answer (a chip powering up)
 *
 * This proves the code against this model of the chip. It cannot prove the model
 * matches a real MH2103.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <stdbool.h>
#include <stdint.h>

static void sim_die(const char *why)
{
    fprintf(stderr, "SIM VIOLATION: %s\n", why);
    exit(3);
}

/* ---- Fake chip memory ---------------------------------------------------- */

#define FLASH_BASE 0x08000000u
#define FLASH_BYTES (256u * 1024u)

static uint8_t flash_mem[FLASH_BYTES];
static bool rdp_active;
static bool option_rdp_key_written;
static bool flash_unlocked;
static bool opt_unlocked;
static uint32_t key_stage, optkey_stage;
static uint32_t flash_cr = 0x80u;
static uint32_t flash_sr;
static uint32_t dhcsr;
static bool halted;
static uint32_t reset_count;

static bool flash_read_allowed(void) { return !rdp_active; }

static void flash_erase_all(void) { memset(flash_mem, 0xFF, sizeof(flash_mem)); }

/* Returns false for a bus fault. */
static bool mem_read(uint32_t address, uint32_t *value)
{
    if (address >= FLASH_BASE && address < FLASH_BASE + FLASH_BYTES) {
        if (!flash_read_allowed()) {
            return false;
        }
        uint32_t o = address - FLASH_BASE;
        *value = (uint32_t)flash_mem[o] | (uint32_t)flash_mem[o + 1u] << 8 |
                 (uint32_t)flash_mem[o + 2u] << 16 | (uint32_t)flash_mem[o + 3u] << 24;
        return true;
    }
    switch (address) {
    case 0xE0042000u: *value = 0x10036414u; return true;           /* IDCODE */
    case 0x1FFFF7E0u: *value = 0xFFFF0100u; return true;           /* 256 KB */
    case 0x1FFFF7E8u: *value = 0x11111111u; return true;
    case 0x1FFFF7ECu: *value = 0x22222222u; return true;
    case 0x1FFFF7F0u: *value = 0x33333333u; return true;
    case 0x4002200Cu: *value = flash_sr; return true;
    case 0x40022010u: *value = flash_cr; return true;
    case 0x4002201Cu: *value = 0x03FFFFFCu | (rdp_active ? 2u : 0u); return true;
    case 0x40022020u: *value = 0xFFFFFFFFu; return true;
    case 0x40021000u: *value = 0x03034783u; return true;           /* HSE, PLL ready */
    case 0x40021004u: *value = (2u << 2) | (4u << 8) | (1u << 16) | (1u << 17) | (7u << 18); return true;
    case 0x40021018u: *value = 1u << 14; return true;
    case 0x4002101Cu: *value = 1u << 25; return true;
    case 0x4000641Cu: *value = (2u << 24) | (3u << 20) | (15u << 16) | 17u; return true;
    case 0x40013808u: *value = 1875u; return true;
    case 0x4001380Cu: *value = 1u << 13; return true;
    case 0x40010004u: *value = 0u; return true;                    /* AFIO_MAPR */
    case 0xE0042004u: *value = 0u; return true;
    case 0xE000EDF0u: *value = dhcsr; return true;
    case 0xE000ED08u: *value = 0x08007000u; return true;
    case 0x4000440Cu: *value = 0u; return true;
    default:
        if (address >= 0x40000000u && address < 0x40030000u) {
            *value = 0x44444444u;
            return true;
        }
        return false;
    }
}

/* Size is 2 or 4; value is the raw 32-bit bus word. */
static bool mem_write(uint32_t address, uint32_t bus_word, unsigned size)
{
    if (address >= FLASH_BASE && address < FLASH_BASE + FLASH_BYTES) {
        if (size != 2u) {
            flash_sr |= 0x04u; /* the real controller only takes halfwords */
            return true;
        }
        if (!flash_unlocked || !(flash_cr & 0x01u) || (address & 1u)) {
            flash_sr |= 0x04u;
            return true;
        }
        /* Correct AHB-AP behaviour: the halfword travels on the lanes selected
         * by address bit 1. */
        uint16_t data = (address & 2u) ? (uint16_t)(bus_word >> 16) : (uint16_t)bus_word;
        uint32_t o = address - FLASH_BASE;
        if (flash_mem[o] != 0xFFu || flash_mem[o + 1u] != 0xFFu) {
            flash_sr |= 0x04u; /* programming without erasing first */
            return true;
        }
        flash_mem[o] = (uint8_t)data;
        flash_mem[o + 1u] = (uint8_t)(data >> 8);
        flash_sr |= 0x20u;
        return true;
    }
    if (address == 0x1FFFF800u) {
        uint16_t data = (address & 2u) ? (uint16_t)(bus_word >> 16) : (uint16_t)bus_word;
        if (size == 2u && (flash_cr & 0x10u) && data == 0x00A5u) {
            option_rdp_key_written = true;
        } else {
            flash_sr |= 0x04u;
        }
        return true;
    }
    if (size != 4u) {
        return false;
    }

    switch (address) {
    case 0x40022004u:
        if (key_stage == 0u && bus_word == 0x45670123u) {
            key_stage = 1u;
        } else if (key_stage == 1u && bus_word == 0xCDEF89ABu) {
            flash_unlocked = true;
            flash_cr &= ~0x80u;
            key_stage = 0u;
        } else {
            key_stage = 0u;
        }
        return true;
    case 0x40022008u:
        if (optkey_stage == 0u && bus_word == 0x45670123u) {
            optkey_stage = 1u;
        } else if (optkey_stage == 1u && bus_word == 0xCDEF89ABu) {
            opt_unlocked = true;
            optkey_stage = 0u;
        } else {
            optkey_stage = 0u;
        }
        return true;
    case 0x4002200Cu:
        flash_sr &= ~(bus_word & 0x34u);
        return true;
    case 0x40022010u:
        if (bus_word & 0x80u) {
            flash_unlocked = false;
            opt_unlocked = false;
            flash_cr = 0x80u;
            return true;
        }
        if (!flash_unlocked) {
            return true;
        }
        flash_cr = bus_word & ~0x40u;
        if ((bus_word & 0x40u) && (bus_word & 0x04u)) {
            flash_erase_all();                /* mass erase */
        }
        if ((bus_word & 0x40u) && (bus_word & 0x20u)) {
            if (!opt_unlocked) {
                flash_sr |= 0x10u;
            } else if (rdp_active) {
                flash_erase_all();            /* losing protection wipes the chip */
            }
        }
        return true;
    case 0xE0042004u:
        return true;
    case 0xE000EDF0u:
        if ((bus_word >> 16) == 0xA05Fu) {
            dhcsr = bus_word & 0xFFFFu;
            halted = (bus_word & 2u) != 0u;
        }
        return true;
    case 0xE000ED0Cu:
        if (bus_word == 0x05FA0004u) {
            reset_count++;
        }
        return true;
    default:
        return address >= 0x40000000u && address < 0x40030000u;
    }
}

/* ---- Fake debug port ----------------------------------------------------- */

static int config_wait_count;
static bool config_dead;
static int config_alive_after; /* start dead, answer after this many line resets */

enum sim_state {
    ST_JTAG,      /* power-up: waiting for the JTAG-to-SWD sequence */
    ST_RESET,     /* in or after a line reset */
    ST_IDLE,
    ST_REQUEST,
    ST_TURN_TO_ACK,
    ST_ACK,
    ST_READ_DATA,
    ST_READ_END,
    ST_WRITE_TURN,
    ST_WRITE_DATA,
    ST_FAIL_TURN
};

static enum sim_state state = ST_JTAG;
static bool host_low, clk_low = false;
static bool target_driving, target_bit;

static uint32_t high_run;
static uint16_t jtag_window;
static bool dpidr_read_since_reset;

static uint8_t request_bits[8];
static unsigned bit_count;
static bool req_ap, req_read;
static uint8_t req_addr;
static uint8_t ack_value;
static uint32_t data_word;
static uint8_t data_parity;

static uint32_t csw, tar, select_reg, ctrlstat;
static uint32_t rdbuff;
static bool sticky_error;

static void drive(bool bit)
{
    target_driving = true;
    target_bit = bit;
}

static void release_line(void) { target_driving = false; }

static uint8_t parity32(uint32_t v)
{
    v ^= v >> 16;
    v ^= v >> 8;
    v ^= v >> 4;
    v ^= v >> 2;
    v ^= v >> 1;
    return (uint8_t)(v & 1u);
}

static unsigned access_size(void)
{
    switch (csw & 7u) {
    case 1u: return 2u;
    case 2u: return 4u;
    default: sim_die("unsupported CSW size");
    }
    return 0u;
}

/* Decide the acknowledge and, for a read, produce the data. */
static void prepare_response(void)
{
    if (config_dead) {
        ack_value = 7u; /* released line reads as all ones */
        return;
    }
    if (!dpidr_read_since_reset && !(req_read && !req_ap && req_addr == 0u)) {
        ack_value = 7u; /* before DPIDR is read, the port does not respond */
        return;
    }
    if (sticky_error && !(!req_ap && (req_addr == 0u || req_addr == 4u))) {
        ack_value = 4u;
        return;
    }
    if (req_ap && config_wait_count > 0) {
        config_wait_count--;
        ack_value = 2u;
        return;
    }
    ack_value = 1u;

    if (!req_read) {
        return;
    }
    if (!req_ap) {
        switch (req_addr) {
        case 0x0u:
            data_word = 0x1BA01477u;
            dpidr_read_since_reset = true;
            break;
        case 0x4u:
            data_word = ctrlstat;
            if (ctrlstat & 0x50000000u) {
                data_word |= 0xA0000000u;
            }
            if (sticky_error) {
                data_word |= 0x20u;
            }
            break;
        case 0xCu:
            data_word = rdbuff;
            break;
        default:
            sim_die("unexpected DP read");
        }
    } else {
        /* Posted: the reply is the previous result; this access's result lands
         * in RDBUFF. */
        data_word = rdbuff;
        if (req_addr == 0xCu) {
            if (!(ctrlstat & 0x10000000u)) {
                sim_die("memory access before powering up debug");
            }
            if (!mem_read(tar, &rdbuff)) {
                sticky_error = true;
            }
            if (csw & 0x30u) {
                sim_die("auto-increment not expected");
            }
        } else if (req_addr == 0x0u) {
            rdbuff = csw;
        } else {
            rdbuff = tar;
        }
    }
}

static void apply_write(void)
{
    if (!req_ap) {
        switch (req_addr) {
        case 0x0u:
            if (data_word & 0x04u) { sticky_error = false; }
            break;
        case 0x4u: ctrlstat = data_word; break;
        case 0x8u: select_reg = data_word; break;
        default: sim_die("unexpected DP write");
        }
        return;
    }
    if (select_reg != 0u) {
        sim_die("AP access with SELECT not pointing at the memory AP");
    }
    switch (req_addr) {
    case 0x0u: csw = data_word; break;
    case 0x4u: tar = data_word; break;
    case 0xCu:
        if (!mem_write(tar, data_word, access_size())) {
            sticky_error = true;
        }
        break;
    default:
        sim_die("unexpected AP write");
    }
}

/* Runs on each rising SWCLK edge: sample the host's line, update our output. */
static void on_rising_edge(void)
{
    bool bit = !host_low;

    if (target_driving && host_low) {
        sim_die("bus contention: host pulled SWDIO low while the chip drives it");
    }
    if (!target_driving) {
        high_run = bit ? high_run + 1u : 0u;
    } else {
        high_run = 0u;
    }

    if (high_run >= 50u && state != ST_JTAG) {
        if (high_run == 50u && config_alive_after > 0 && --config_alive_after == 0) {
            config_dead = false;
        }
        state = ST_RESET;
        dpidr_read_since_reset = false;
        release_line();
    }

    switch (state) {
    case ST_JTAG:
        jtag_window = (uint16_t)((jtag_window >> 1) | (bit ? 0x8000u : 0u));
        if (jtag_window == 0xE79Eu) {
            state = ST_RESET;
        }
        break;

    case ST_RESET:
        if (!bit) {
            state = ST_IDLE;
        }
        break;

    case ST_IDLE:
        if (bit) {
            request_bits[0] = 1u;
            bit_count = 1u;
            state = ST_REQUEST;
        }
        break;

    case ST_REQUEST:
        request_bits[bit_count++] = bit ? 1u : 0u;
        if (bit_count == 8u) {
            uint8_t parity = request_bits[1] ^ request_bits[2] ^ request_bits[3] ^ request_bits[4];
            /* A line left high after a reply reads as a request with a bad stop bit.
             * A real port treats that as a protocol error and waits for a line reset. */
            if (request_bits[6] != 0u) {
                state = ST_RESET;
                break;
            }
            /* A JTAG-to-SWD sequence sent to a port already in SWD mode looks like
             * a garbled request. A real port ignores it until the next line reset. */
            if (!dpidr_read_since_reset &&
                (parity != request_bits[5] || request_bits[6] != 0u || request_bits[7] != 1u)) {
                state = ST_RESET;
                break;
            }
            if (parity != request_bits[5]) { sim_die("bad request parity"); }
            if (request_bits[6] != 0u)     { sim_die("bad stop bit"); }
            if (request_bits[7] != 1u)     { sim_die("bad park bit"); }
            req_ap = request_bits[1] != 0u;
            req_read = request_bits[2] != 0u;
            req_addr = (uint8_t)(request_bits[3] << 2 | request_bits[4] << 3);
            prepare_response();
            state = ST_TURN_TO_ACK;
        }
        break;

    case ST_TURN_TO_ACK:
        if (ack_value == 7u) {
            /* Silence: the line stays released and reads as ones. */
            release_line();
        } else {
            drive((ack_value & 1u) != 0u);
        }
        bit_count = 1u;
        state = ST_ACK;
        break;

    case ST_ACK:
        if (bit_count < 3u) {
            if (ack_value != 7u) {
                drive(((ack_value >> bit_count) & 1u) != 0u);
            }
            bit_count++;
        } else if (ack_value == 1u && req_read) {
            drive((data_word & 1u) != 0u);
            bit_count = 1u;
            state = ST_READ_DATA;
        } else if (ack_value == 1u) {
            release_line();
            state = ST_WRITE_TURN;
        } else {
            release_line();
            state = ST_FAIL_TURN;
        }
        break;

    case ST_READ_DATA:
        if (bit_count < 32u) {
            drive(((data_word >> bit_count) & 1u) != 0u);
            bit_count++;
        } else {
            drive(parity32(data_word) != 0u);
            state = ST_READ_END;
        }
        break;

    case ST_READ_END:
        release_line();
        state = ST_FAIL_TURN; /* one turnaround clock, then idle */
        break;

    case ST_WRITE_TURN:
        data_word = 0u;
        data_parity = 0u;
        bit_count = 0u;
        state = ST_WRITE_DATA;
        break;

    case ST_WRITE_DATA:
        if (bit_count < 32u) {
            data_word |= (uint32_t)(bit ? 1u : 0u) << bit_count;
            data_parity ^= bit ? 1u : 0u;
            bit_count++;
        } else {
            if ((bit ? 1u : 0u) != data_parity) {
                sim_die("bad write parity");
            }
            apply_write();
            state = ST_IDLE;
        }
        break;

    case ST_FAIL_TURN:
        state = ST_IDLE;
        break;
    }
}

/* ---- The four line primitives the sketch's code expects ------------------ */

#define swd_delay() ((void)0)

static void swd_clk_low(void) { clk_low = true; }
static void swd_clk_release(void)
{
    if (clk_low) {
        clk_low = false;
        on_rising_edge();
    }
}
static void swd_io_low(void) { host_low = true; }
static void swd_io_release(void) { host_low = false; }
static unsigned swd_io_read(void)
{
    if (host_low) {
        return 0u;
    }
    return target_driving ? (target_bit ? 1u : 0u) : 1u;
}

static void swd_out_char(char c) { putchar(c); }
static unsigned swd_clk_read(void) { return clk_low ? 0u : 1u; }
static unsigned long swd_supply_mv(void) { return 3290ul; }
#define swd_set_slow(slow) ((void)(slow)) /* the simulation has no real time */

#include "swd_commands.h"

int main(int argc, char **argv)
{
    flash_erase_all();

    bool config_stray_byte = false;

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--stray-byte") == 0) {
            config_stray_byte = true;
        } else if (strcmp(argv[i], "--rdp") == 0) {
            rdp_active = true;
        } else if (strcmp(argv[i], "--no-reply") == 0) {
            config_dead = true;
        } else if (strcmp(argv[i], "--alive-after") == 0 && i + 1 < argc) {
            config_dead = true;
            config_alive_after = atoi(argv[++i]);
        } else if (strcmp(argv[i], "--wait") == 0 && i + 1 < argc) {
            config_wait_count = atoi(argv[++i]);
        } else if (strcmp(argv[i], "--image") == 0 && i + 1 < argc) {
            FILE *f = fopen(argv[++i], "rb");
            if (f == NULL) {
                sim_die("cannot open image");
            }
            size_t n = fread(flash_mem, 1, sizeof(flash_mem), f);
            (void)n;
            fclose(f);
        } else {
            sim_die("unknown argument");
        }
    }

    setvbuf(stdout, NULL, _IOLBF, 0);
    puts("READY");
    if (config_stray_byte) {
        swd_feed_char((char)0xFF); /* seen on a real Mega after opening its port */
    }

    int c;
    while ((c = getchar()) != EOF) {
        swd_feed_char((char)c);
    }
    return 0;
}
