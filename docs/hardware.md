# Avatar EMP16 Hardware Reference

Hardware findings from visual inspection of the internal PCBs. Reference photos are stored in `docs/media/`.

## Board Architecture

The controller is split across two PCBs connected by a wide FFC ribbon cable:

- **Mainboard:** `EMP_16_MAINBOARD_V1.01` — houses the main MCU, OLED flex connector, Bluetooth module, analog mux for knobs/faders, LED shift register, and secondary USB/helper MCU.
- **Padboard:** `EMP_16_PADBOARD_V1.02` — houses the 16 velocity-sensitive pads, addressable RGB LEDs, pad analog multiplexers, and TRS MIDI I/O circuitry.

## Key Integrated Circuits

| Designator | Board | Part / Marking | Function |
| :--- | :--- | :--- | :--- |
| `U6` | Mainboard | **Nations N32G452RBL7** (LQFP-64) | Main MCU: 144 MHz ARM Cortex-M4F, 128 KB Flash, 144 KB SRAM, USB 2.0 FS, dual 12-bit ADCs. STM32-like peripheral architecture with public Nations SDK and CMSIS Device Family Pack. |
| `U11` | Mainboard | **WCH CH552E** (MSOP-10, `552E`) | Secondary 8-bit USB MCU. Role TBD (likely USB-MIDI bridge, USB/power helper, or slave controller). |
| `U7` | Mainboard | **74HC595** (`U74HC595AG`) | 8-bit shift register with 220 Ω resistors driving single-color button indicator LEDs. |
| `U4` | Mainboard | **74HC4052** (`U74HC4052G`) | Dual 4-channel analog multiplexer (8 channels total — likely 4 knobs + 4 faders). |
| `U1` | Mainboard | Unmarked BLE module | Standalone Bluetooth module with PCB antenna; communicates with MCU over UART (`TX`/`RX` pads exposed). |
| `U3`, `U5` | Padboard | **74HC4052** (`U74HC4052G`) | Two dual 4-channel analog multiplexers (16 channels total) reading conductive-rubber force-sensitive pads through RC filters into the MCU's ADC. |
| `U8` | Padboard | **H11L1** | Optocoupler for TRS MIDI In (`J11`/`J12`). |
| `U12` | Padboard | **74HC04** (`U74HC04G`) | Hex inverter for TRS MIDI Out. |

## LEDs & Display

- **Pad RGB LEDs (`RGB1`–`RGB26`, `RGB30`):** 4-pin daisy-chained addressable RGB LEDs (WS2812/SK6812-style: `VDD`, `GND`, `DIN`, `DOUT`) with decoupling capacitors on the back of the padboard. Controllable from a single MCU data pin.
- **Button Status LEDs:** Single-color LEDs driven via `U7` (74HC595).
- **OLED Display:** Connected to the mainboard via FPC ribbon cable. Exact controller IC TBD (likely I2C or SPI, e.g., SSD1306).

## Debug & Programming Headers

### `J8` — Main MCU SWD Header (Mainboard, unpopulated)
Standard 4-pin SWD header for `U6` (`N32G452RBL7`):
- `GND`
- `DIO` (SWDIO)
- `CLK` (SWCLK)
- `+3.3V`

### `J5` — Secondary MCU Header (Mainboard, unpopulated)
Exposed pins for `U11` (`CH552E`):
- SPI: `SCS_P1.4`, `MISO`, `SCK`
- Control/Power: `RST`, `G` (GND), `+5V`
- USB: `P3.6`, `P3.7`

### Other Test Points
- `UART4_TX`, `UART4_RX` near `U7` on the mainboard.
- `TX`, `RX`, `V`, `S`, `G` near Bluetooth module `U1`.

## Unknowns / To Trace

- [ ] Read-Out Protection (RDP) status on `U6` (`N32G452RBL7`).
- [ ] Exact role of `U11` (`CH552E`) vs. `U6` USB peripheral (which chip enumerates to the host PC).
- [ ] Full GPIO pinout mapping from `U6` to:
  - `U3` / `U5` / `U4` mux select lines and ADC channels
  - Addressable RGB LED data pin
  - `U7` (74HC595) clock/latch/data pins
  - OLED display bus (I2C/SPI) and pins
  - TRS MIDI UART pins and BLE UART pins
  - Button matrix / direct GPIO buttons
