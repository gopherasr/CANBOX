# Firmware

| Folder | Contains |
|---|---|
| `app/` | The main loop (`app.c`) and one entry point per firmware: `main.c` is the normal one; `sniffer_main.c`, `capture_main.c` and `carsim_main.c` are test firmware |
| `boards/hiworld_op01/` | Pin map and options for this box (`board.h`) |
| `core/` | CAN bit timing and log formatting |
| `hal/` | `hal.h`, the interface every MCU port implements |
| `ports/stm32f103/` | The real chip: registers, startup, linker script, CAN, UART and sleep drivers |
| `ports/host/` | A simulated chip, so the tests run on a PC |
| `protocol/raise/` | The Raise serial protocol to the head unit |
| `vehicle/astra_h/` | Astra H CAN decoding, and the messages for the car's display |

How the layers fit, and how to add a chip, car or protocol: [docs/05-architecture-and-porting.md](../docs/05-architecture-and-porting.md).
