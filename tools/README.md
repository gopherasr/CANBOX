# Tools

Each script explains its options at the top of its file.

| Tool | What it does |
|---|---|
| `make_raw_flash.py` | Makes the OpenOCD script that flashes the box. The one tool you need |
| `car_monitor.py` | Shows what the box sees and does, live in the car, through an ST-Link |
| `car_changes.py` | Prints each CAN message as it changes, to find a signal |
| `car_wheel.py` | Logs the steering wheel buttons with timing |
| `can_capture.py` | Saves all CAN traffic from a box running the `capture` firmware |
| `can_diff.py` | Compares two CAN logs and shows which bits differ |
| `car_sim.py` | Bench-tests another CAN box, using a box running the `carsim` firmware as the car |
| `decode_probe.py` | Turns a `probe.cfg` log into a pin and hardware report |
| `test_tools.py` | Tests for these tools |

## `openocd/`

| Script | What it does |
|---|---|
| `interface.cfg` | ST-Link setup, used by all the others |
| `probe.cfg` | Reads a stock box's hardware setup. Read-only |
| `backup.cfg` | Tries to save the stock firmware. Read-only |
| `unlock.cfg` | Removes read protection. **Erases the chip for good** |
| `raw_unlock.cfg` | The same, for when `unlock.cfg` refuses the clone chip |
