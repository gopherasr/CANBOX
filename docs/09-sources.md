# Sources

Everything this project took from outside, and how far to trust it. Facts were used; no code was copied.

**Your own car beats every source here.** Where a measurement disagrees with a source, the measurement wins: see
[Measured on this car](02-astra-h-can.md#measured-on-this-car).

## How much to trust each kind of source

| Kind | Trust | Example |
|---|---|---|
| Measured on this car | Highest | Captures, Protocol Print photos |
| Working code for a similar car | Good, but the car may differ | EHU32 |
| Decompiled head-unit app | Good for frame layouts; a different head unit brand may behave differently | darkspr1te/Work |
| Community tables | Useful leads; check them | JJToB, xymetox |
| Forum posts, listings | Hints only | Elektroda |

## Astra H and related cars: CAN messages

| Source | What it gave us | Bus and car | Status here |
|---|---|---|---|
| [JJToB/Car-CAN-Message-DB: MS-CAN Body](https://github.com/JJToB/Car-CAN-Message-DB/blob/HEAD/Opel/Astra/H/MS-CAN/Body.md) | `0x180` clock, `0x4E8` RPM, speed and reverse, `0x4EC` coolant, `0x682`/`0x683` outdoor temperature | MS, Astra H | Reverse confirmed. RPM looks right. Speed unit unconfirmed |
| [JJToB: LS-CAN list](https://github.com/JJToB/Car-CAN-Message-DB/blob/HEAD/Opel/Astra/H/LS-CAN/ALL_TYPES.md) | `0x235` dash brightness, `0x108` speed | LS, Astra H | This box cannot reach LS |
| [xymetox: OPEL CAN table](https://xymetox.github.io/) | Which IDs exist on which bus | All, Zafira B | No meanings for MS |
| [xymetox/OpelZafiraB_CanBus_dbc](https://github.com/xymetox/OpelZafiraB_CanBus_dbc) | `0x305` light switches, `0x350` rear gear, `0x188` steering angle | LS, Zafira B | Marked "not verified" by its author |
| [PNKP237/EHU32](https://github.com/PNKP237/EHU32) | `0x206` keys, bitrate, `0x6C1` display protocol | MS, Astra H and others | Keys and display confirmed |
| [cayirtepeomer/astra-h-canbus-shield](https://github.com/cayirtepeomer/astra-h-canbus-shield) | `0x206` wheel buttons at 95 kbit/s | MS, Astra H | Agrees with measurements |

## Head-unit protocols

| Source | What it gave us | Applies to | Status here |
|---|---|---|---|
| [darkspr1te/Work: RZC_GMSeriesProtocol.java](https://github.com/darkspr1te/Work/blob/HEAD/MctCoreServices/src/com/mct/carmodels/RZC_GMSeriesProtocol.java) | Command list for the `2E` format, key codes | Raise, GM family | **Main reference.** Key codes match the photos |
| [darkspr1te/Work: RZC_GMSeriesManager.java](https://github.com/darkspr1te/Work/blob/HEAD/MctCoreServices/src/com/mct/carmodels/RZC_GMSeriesManager.java) | Layouts of `0x03` temperature, `0x0B` speed, `0x26` steering | Raise, GM family | Temperature and steering work. Speed unconfirmed |
| [darkspr1te/Work: other RZC_* files](https://github.com/darkspr1te/Work/tree/HEAD/MctCoreServices/src/com/mct/carmodels) | Voice key codes on other cars; reverse read from the head unit's own chip | Raise, other cars | Background only |
| [icarome/VwRaiseCanbox](https://github.com/icarome/VwRaiseCanbox) | Raise frames for VW, including outside temperature in `0x41` | Raise, VW | Not used: a different setting |
| [morcibacsi/JunsunPSARemote](https://github.com/morcibacsi/JunsunPSARemote) | Raise frames for Peugeot and Citroën | Raise, PSA | Not used: different commands |
| [fazerxlo/canbox-core: Hiworld docs](https://github.com/fazerxlo/canbox-core/tree/main/doc) | Hiworld frames, connection sequence, keys, doors | Hiworld, PSA and VW | Written up in 03 for reference. Not in the code |

## CAN box hardware and firmware

| Source | What it gave us | Status here |
|---|---|---|
| [smartgauges/canbox](https://github.com/smartgauges/canbox) | Raise and Hiworld framing; proof boxes drive plain outputs for rear, park, ACC and illumination ([`vw_nc03/fw/hw_gpio.c`](https://github.com/smartgauges/canbox/blob/HEAD/vw_nc03/fw/hw_gpio.c)) | Different chip, so its pin numbers do not apply |
| [Saco-de-patatas/2514F062-Template](https://github.com/Saco-de-patatas/2514F062-Template) | Register layout of a sibling Megahunt chip | 118 values matched |
| [TJA1040 datasheet](https://www.nxp.com/docs/en/data-sheet/TJA1040.pdf) | Likely behaviour of the CSC1040 transceiver | By analogy: no CSC1040 datasheet found |

## Background, forums

| Source | What it gave us | Status here |
|---|---|---|
| [Elektroda: Astra H door control](https://www.elektroda.com/rtvforum/topic3918511.html) | The bus sleeping after a door closes. Search results also mentioned a door and window message on ID 352 | Could not be opened; seen in search results only |
| [Elektroda: Astra H radio wiring](https://www.elektroda.com/rtvforum/topic3687407.html) | A claim that wheel buttons are resistive | Wrong for this car: they are on CAN |
| [Elektroda: Opel CAN box write-up](https://www.elektroda.pl/news/news4000382.html) | Bus overview | Seen in search results only |
| [Hella: TwinTop folding top issue](https://www.hella.com/techworld/za/bi/opel-astra-h-twintop-folding-top-issue/) | The roof has its own controller | Background |
| [XDA: CANBOX reverse engineering](https://xdaforums.com/t/canbox-can-decoder-reverse-engineering.4057759/) | Lead to the Raise format | Blocked our tool, so only search excerpts were read |

## Searched for and not found

So nobody has to repeat the search:

- Any Raise or Hiworld documentation specific to **Opel**
- A headlight, illumination or **light sensor** message on MS-CAN (found by measuring instead, apart from the sensor)
- A **steering angle** message on MS-CAN
- **Door-open** or **TwinTop roof** messages on any bus
- A way to start **Siri** from a CAN box key on this head unit

## Tools

- [xPack OpenOCD](https://github.com/xpack-dev-tools/openocd-xpack/releases): programs and reads the chip
- [Arm GNU toolchain](https://packages.ubuntu.com/gcc-arm-none-eabi): the `gcc-arm-none-eabi` package under WSL
