/*
 * Turns an Arduino Mega 2560 or Uno into a simple SWD programmer for the CAN box.
 * The PC side is tools/swd_tool.py. See docs/07-programming-with-arduino-uno.md.
 *
 * Wiring is the same on both boards (the two resistors are required, 1k to 4.7k):
 *
 *   Arduino GND  ----------------------- box GND
 *   Arduino 3.3V ----------+--------+--- box 3.3V
 *                         [R]      [R]
 *   Arduino D2   ----------+--------|--- box CLK
 *   Arduino D3   -------------------+--- box SWD
 *
 * The Arduino only ever pulls these lines low or lets go of them. The resistors
 * pull them up to 3.3 V, so the chip never sees the Arduino's 5 V. Do not use
 * digitalWrite on these pins, and do not add pinMode(..., INPUT_PULLUP): either
 * would put 5 V on the chip.
 */
#include <util/delay.h>

/* D2 and D3 are on different ports and bits on each chip. */
#if defined(__AVR_ATmega2560__) || defined(__AVR_ATmega1280__)
#define SWD_DDR   DDRE
#define SWD_PORT  PORTE
#define SWD_PIN   PINE
#define SWCLK_BIT _BV(4) /* D2 is PE4 */
#define SWDIO_BIT _BV(5) /* D3 is PE5 */
#elif defined(__AVR_ATmega328P__)
#define SWD_DDR   DDRD
#define SWD_PORT  PORTD
#define SWD_PIN   PIND
#define SWCLK_BIT _BV(2) /* D2 is PD2 */
#define SWDIO_BIT _BV(3) /* D3 is PD3 */
#else
#error "This sketch supports the Arduino Mega and Uno. Select one under Tools > Board."
#endif

/* The PORT bits stay 0, so setting a DDR bit pulls low and clearing it releases. */
#define swd_clk_low()     (SWD_DDR |= SWCLK_BIT)
#define swd_clk_release() (SWD_DDR &= (uint8_t)~SWCLK_BIT)
#define swd_io_low()      (SWD_DDR |= SWDIO_BIT)
#define swd_io_release()  (SWD_DDR &= (uint8_t)~SWDIO_BIT)
#define swd_io_read()     ((SWD_PIN & SWDIO_BIT) ? 1u : 0u)
#define swd_clk_read()    ((SWD_PIN & SWCLK_BIT) ? 1u : 0u)

/* Half a clock period: 1 us normally, 20 us in slow mode, to rule out signal speed. */
static uint8_t swd_delay_units = 1;

static void swd_delay(void)
{
    for (uint8_t i = 0; i < swd_delay_units; i++) {
        _delay_us(1);
    }
}

#define swd_set_slow(slow) (swd_delay_units = (slow) ? 20 : 1)

/* Optional wire from A0 to the 3.3 V line. Measured against the 5 V USB supply,
 * so it is approximate. analogRead is safe here: A0 is an input only. */
#define swd_supply_mv()   ((uint32_t)analogRead(A0) * 5000ul / 1023ul)

static void swd_out_char(char c)
{
    Serial.write(c);
}

#include "swd_core.h"
#include "swd_commands.h"

void setup()
{
    SWD_DDR &= (uint8_t)~(SWCLK_BIT | SWDIO_BIT);
    SWD_PORT &= (uint8_t)~(SWCLK_BIT | SWDIO_BIT);

    Serial.begin(115200);
    Serial.print(F("READY\n"));
}

void loop()
{
    if (Serial.available() > 0) {
        swd_feed_char((char)Serial.read());
    }
}
