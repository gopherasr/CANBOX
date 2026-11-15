# Programming the box with an Arduino Uno or Mega

**The sketch supports the Uno and the Mega 2560, with identical wiring on pins D2 and D3.** "Uno" below means either
board. On a Mega, select **Arduino Mega or Mega 2560** in the IDE. The USB-serial trick at the end of this document is
written for the Uno; the Mega has spare hardware serial ports, so it needs different wiring.

This replaces the ST-Link and OpenOCD described in [04-programming.md](04-programming.md). **OpenOCD** is PC software that
drives a debug probe. An Uno cannot act as a standard probe, so this project has its own sketch that speaks the chip's
debug protocol (SWD), and its own PC tool, `tools/swd_tool.py`.

> **Use a €3–5 ST-Link V2 clone instead, if you can.** On the real box this route never worked reliably: the chip answered, but the
> weak open-drain clock line picked up false edges, and an ST-Link solved it at once. The sketch passes 26 end-to-end tests against a
> simulated chip, but that doesn't cover this wiring problem.

**A different Uno job that did work:** listening to another box's serial port. Upload a small echo sketch at 38400 baud and connect the signal to **D0**.
Holding RESET low and using **D1** did not work in a loopback test on the Uno here. Finding the pin:
[`tools/arduino_pin_probe`](../tools/arduino_pin_probe/arduino_pin_probe.ino) with `tools/pin_probe.py`.

## What you need

| Item | Notes |
|---|---|
| Arduino Uno | Any genuine or clone |
| 2 resistors, 1 kΩ to 4.7 kΩ | **Required.** Both the same value is fine |
| Jumper wires | Solder to the box's four pads, or hold a pin header against them |
| Arduino IDE | Already on your PC |
| Python with pyserial | `py -m pip install pyserial` |

## The 5 V problem

The Uno's pins run at 5 V and the chip at 3.3 V. Its datasheet is not available, so don't assume it tolerates 5 V.

**Never connect an Uno pin straight to the box using normal `digitalWrite` code.** The sketch handles this by only pulling a
line low or letting go of it. The resistors pull the line up to 3.3 V, so the chip never sees more than 3.3 V.

This only protects the chip while the correct sketch is running or the pins are idle. So:

1. **Upload the sketch before connecting anything to the box.**
2. If an older sketch might be on the Uno, it could drive those pins to 5 V. That is another reason for step 1.

## Wiring

**Unplug the box from the car and from all 12 V power first.** The Uno powers only the chip, through the 3.3 V pad.

The pads are in a row on the back of the board, labelled `3.3V  CLK  SWD  GND`.

```
 Uno GND  ------------------------------ box GND
 Uno 3.3V ---------+----------+--------- box 3.3V
                  [R]        [R]
 Uno D2   ---------+----------|--------- box CLK
 Uno D3   --------------------+--------- box SWD
```

| Uno | Box pad | Also |
|---|---|---|
| GND | GND | Connect first |
| D2 | CLK | One resistor from here to 3.3V |
| D3 | SWD | The other resistor from here to 3.3V |
| 3.3V | 3.3V | Do **not** use the Uno's 5V pin |

**Never have both** the Uno's 3.3V wire and the box's 12 V connected.

### Keep the clock line strong

CLK is only held high by its resistor, which leaves it weak. On one real box with 2 kΩ resistors, every falling edge from the
chip on SWD disturbed CLK enough to act as an extra clock pulse, so the chip skipped a bit. The reply came back garbled at every
clock speed, because the edge itself is what does it. A reply starting `10111111001100000001...` is the sign of this: it matches
the ID `0x2BA01477` with those bits skipped.

To prevent it:

- Use about 680 Ω to 1 kΩ on **CLK**. Three 2 kΩ resistors in parallel give about 670 Ω. SWD can keep its single resistor.
- Keep the CLK and SWD wires short and **apart**. Do not twist or bundle them together.
- Run a second GND wire between the Arduino and the box.

## Upload the sketch

1. Open `tools/arduino_swd/arduino_swd.ino` in the Arduino IDE.
2. Select board **Arduino Uno** and its COM port.
3. Upload.
4. Open the Serial Monitor at 115200 baud, with "Newline" line ending. Type `V` and press Enter. You should see
   `OK arduino-swd 1`.
5. **Close the Serial Monitor.** Only one program can use the port.

## Step 1: Talk to the chip (read-only)

Replace `COM5` with your Uno's port.

```powershell
py tools/swd_tool.py --port COM5 info
```

You should see something like this:

```
Debug port ID: 0x1BA01477
Device ID:     0x...
Flash size:    256 KB
Read protect:  ON: the stock firmware cannot be backed up
```

### If it says nothing answered

That message means the PC and the Uno are working, and the problem is between the Uno and the chip.

**1. Test the wires:**

```powershell
py tools/swd_tool.py --port COM5 linetest
```

To measure the 3.3V line as well, wire Uno **A0** to it and add `--a0-wired` to the command.

**2. Swap CLK and SWD at the box** if it finds no problems, and run `linetest` again.

**3. Check the pads.** The four pads are small solder-filled holes. A wire resting on one may not be making contact, so solder
the wires or hold a pin header firmly in the holes. GND matters as much as the others.

**4. Try connecting at power-up:**

```powershell
py tools/swd_tool.py --port COM5 catch
```

Turn the box's power off for 10 seconds first, and turn it on when the command says so.

Stock firmware can turn SWD off soon after boot, or put the chip to sleep. This command keeps trying while you power the box
up, at two clock speeds, and stops the chip the moment it answers. If it fails, it says whether anything other than silence came
back. It reads the chip ID and read protection, and changes nothing stored on the chip.
Since the firmware has not run at that point, a `probe` taken afterwards shows no pin settings, and the chip stays halted until
it next loses power.

If even `catch` gets no answer, the remaining option is to use the chip's reset pin (pin 7), which needs a fine solder joint.

## Step 2: Record the hardware setup (read-only)

**This is the most important step, and it can only be done while the stock firmware is on the chip.**

```powershell
mkdir captures
py tools/swd_tool.py --port COM5 probe captures\probe.log
py tools/decode_probe.py captures\probe.log
```

Power-cycle the box's 3.3V wire first, so the stock firmware has freshly started. If the report's CAN or UART sections look
empty, the stock firmware may be waiting for the car. In that case it may not have set everything up on the Uno's power alone.

**Send me `captures\probe.log`.** With it, I can fill in `board.h`.

## Step 3: Save the stock firmware (read-only)

```powershell
py tools/swd_tool.py --port COM5 backup captures\stock_flash.bin
```

This takes a couple of minutes. If read protection is on, the tool says so and saves nothing, and **the stock firmware cannot
be saved by any means**.

## Step 4: Build the firmware

Building needs an ARM compiler. You have Ubuntu under WSL, so in an Ubuntu terminal run:

```sh
sudo apt install gcc-arm-none-eabi make
cd /mnt/c/Users/razva/Desktop/CANBOX
make
```

This will refuse to build until the pins in `board.h` are confirmed from step 2.

## Step 5: Erase and flash: permanent

Go through [Before you erase](04-programming.md#before-you-erase) first. **After this, the box is no longer a stock box.**

```powershell
# Only if read protection is on. Then unplug and replug the 3.3V wire.
py tools/swd_tool.py --port COM5 unlock --yes-erase-everything

py tools/swd_tool.py --port COM5 flash build\hiworld_op01\sniffer.bin --yes-erase-everything
```

The tool erases, programs and reads everything back to verify. Then continue with the
[bring-up checklist](04-programming.md#bring-up-checklist).

## Using the Uno as a USB-serial adapter

The checklist and the capture steps need a serial connection to the box. An Uno can do this too. These steps have not
been checked for the Mega, whose USB chip is wired differently:

1. Connect the Uno's **RESET** pin to its **GND**. This holds its own chip in reset, out of the way.
2. Connect Uno **GND** to the box's ground.
3. To **listen** to the box, connect the box's TX line to Uno pin **D1**. Yes, the pin labelled TX: with the Uno's chip held in
   reset, D1 leads into its USB chip and on to the PC.

Listening alone is safe, as signals only flow into the Uno.

**Do not connect Uno D0 to the box**, unless you have measured the line and added a level shifter, because it would drive 5 V.

## Limits of this route

- **No CAN capture without flashing.** Finding the door and roof signals needs the sniffer firmware flashed on the box, or a
  separate CAN adapter. A cheap MCP2515 module on the Uno could do it, but that is not built here.
- **No debugging.** The tool reads, erases, and programs. There are no breakpoints.
- **Speed.** Flashing takes tens of seconds and a backup a couple of minutes, which is fine at this size.
