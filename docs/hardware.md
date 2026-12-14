# Avatar EMP16 Hardware Reference

Hardware findings verified from PCB teardown photos (`docs/media/`), host USB descriptor inspection, live read-only `U6` peripheral register snapshots over SWD (`tools/pyocd/dump_peripherals.py`), and stock firmware analysis.

## Board Architecture

The controller is split across two PCBs connected by a wide FFC ribbon cable (`J6` mainboard ↔ `J1` padboard):

- **Mainboard:** `EMP_16_MAINBOARD_V1.01` — houses `U6` (`N32G452RBL7`), `U11` (`CH552E` RGB LED co-processor), `U7` (`74HC595`), `U4` (`74HC4052`), `U1` (BLE module), 5 rotary encoders, 4 faders, OLED flex connector (`J10`), and `+5V_RGB` boost converter (`U9`/`L1`).
- **Padboard:** `EMP_16_PADBOARD_V1.02` — houses the 16 velocity-sensitive pads, addressable RGB LEDs, `U3`/`U5` (`74HC4052` pad muxes), TRS MIDI I/O (`U8`/`U12`), USB-B port, power switch, and AA battery connector.

## Key Integrated Circuits

| Designator | Board | Part / Marking | Function |
| :--- | :--- | :--- | :--- |
| `U6` | Mainboard | **Nations N32G452RBL7** (LQFP-64) | Main MCU: 144 MHz ARM Cortex-M4F (8 MHz HSE `Y1` × 18 PLL), 128 KB Flash (`0x08000000`, `0x20000`), 80 KB SRAM (`0x20000000`, `0x14000`), direct USB 2.0 FS device (`PA11`/`PA12`), dual 12-bit ADCs. Arm CMSIS pack: `NSING.N32G45x_DFP`. |
| `U11` | Mainboard | **WCH CH552E** (MSOP-10, `552E`) | **5V serial-to-WS2812 RGB LED co-processor.** Connected to `U6` via `UART5` (`150,000 baud`) through `R56` (`P1.6/RXD1`) and `R57` (`P1.7/TXD1`), driving the 5V `RGB_DIN` chain. Its USB pins (`P3.6`/`P3.7`) go only to `J5` for factory ISP flashing. |
| `U7` | Mainboard | **74HC595** (`U74HC595AG`) | 8-bit shift register with 220 Ω resistors driving 8 single-color button status LEDs (active-low) via remapped `SPI2`. |
| `U4` | Mainboard | **74HC4052** (`U74HC4052G`) | Dual 4-channel analog multiplexer on mainboard: 4 faders (`PC3`) + auxiliary/power sense (`PC2`). |
| `U1` | Mainboard | Unmarked BLE module | Standalone Bluetooth MIDI module with PCB antenna; communicates with `U6` over `USART1` (`31,250 baud`), power-gated by `PA15` (active-low via `Q3`/`Q4`). |
| `U3`, `U5` | Padboard | **74HC4052** (`U74HC4052G`) | Two dual 4-channel analog multiplexers (16 channels total) reading conductive-rubber force-sensitive pads through RC filters into `U6` `ADC2` (`PC0`, `PC1`, `PC4`, `PC5`). |
| `U8` | Padboard | **H11L1** | Optocoupler for TRS MIDI In (`J11`/`J12`) → `UART4_RX`. |
| `U12` | Padboard | **74HC04** (`U74HC04G`) | Hex inverter buffering TRS MIDI Out ← `UART4_TX`. |

## Confirmed USB Topology

**`U6` (`N32G452RBL7`) connects directly to the host USB port** (no USB bridge on `U11`).
- **Pins:** `PA11` (`USB_DM`), `PA12` (`USB_DP`), `EXTI18` USB wakeup, `APB1 USBEN = 1`, `USBPRES = ÷3` (`48 MHz` from `144 MHz` PLL).
- **Stock USB Descriptors:**
  - Vendor: `HXW Technology Co., Ltd.` (`VID = 0x35BA`)
  - Product: `MIDI PAD 16` (`PID = 0x1202`, `bcdDevice = 0x0100`, USB 2.0 Full Speed, 200 mA)
  - Class: Standard USB Audio / MIDIStreaming (`bInterfaceClass = 0x01`, `bInterfaceSubClass = 0x03`)
  - Endpoints: `EP0` Control, `EP1` Bulk IN, `EP2` Bulk OUT.

## Clock Configuration (Stock Firmware)

- **HSE Crystal (`Y1`):** `8.000 MHz` on `PD0`/`PD1`
- **PLL:** `HSE × 18` = **`144 MHz`** SYSCLK / HCLK
- **APB2 (`PCLK2`):** `÷2` = **`72 MHz`** (`USART1`)
- **APB1 (`PCLK1`):** `÷4` = **`36 MHz`** (`UART4`, `UART5`, `SPI2`, `SPI3`; `TIM2`/`TIM3` clock = `72 MHz`)
- **USB Clock:** `÷3` = **`48 MHz`**

## Confirmed `U6` (`N32G452RBL7`) Pinout

### USB & Debug
| Pin | Mode | Peripheral / Function |
| :--- | :--- | :--- |
| `PA11` | `ANALOG` | `USB_DM` (Host USB D-) |
| `PA12` | `ANALOG` | `USB_DP` (Host USB D+) |
| `PA13` | `IN_PU` | `SWDIO` (`J8` pin `DIO`) |
| `PA14` | `IN_PD` | `SWCLK` (`J8` pin `CLK`) |
| `PD0`, `PD1` | `ANALOG` | `8.000 MHz` HSE crystal (`Y1`) |

### OLED Display (`J10` — 128×64 `SSD1306`, 4-Wire `SPI3`)
Init sequence confirms an **SSD1306** controller (`0xAE`, `0xD5 0x80`, `0xA8 0x3F`, `0xD3 0x00`, `0x40`, `0x8D 0x14` internal charge pump, `0x20 0x02` page mode, `0xC8`, `0xA1`, `0xDA 0x12`, `0x81 0xCF`, `0xD9 0xF1`, `0xDB 0x40`, `0xAF`).

| Pin | Mode | Function |
| :--- | :--- | :--- |
| `PB3` | `AF_PP` | `SPI3_SCK` (8-bit, CPOL=1, CPHA=1) |
| `PB5` | `AF_PP` | `SPI3_MOSI` |
| `PB4` | `OUT_PP` | `OLED_RES` (active-low reset) |
| `PB6` | `OUT_PP` | `OLED_CS` (active-low chip select) |
| `PB7` | `OUT_PP` | `OLED_DC` (`0` = command, `1` = data) |

### Button Status LEDs (`U7` `74HC595` via Remapped `SPI2` + `PC13`)
Requires `AFIO_RMP_CFG3.SPI2_RMP = 1`.

| Pin | Mode | Function |
| :--- | :--- | :--- |
| `PC7` | `AF_PP` | `SPI2_SCK` → `U7` `SRCLK` (pin 11) |
| `PC9` | `AF_PP` | `SPI2_MOSI` → `U7` `SER` (pin 14, 16-bit frame, active-low bits 0..7) |
| `PC6` | `OUT_PP` | `U7` `RCLK` latch (pin 12, pulsed low → high → low) |
| `PC13` | `OUT_PP` | 9th single-color button LED (direct GPIO, active-high) |

**Confirmed Single-Color Button LED Map (9 LEDs):**

| Bit | Hardware | Button |
| :---: | :--- | :--- |
| `0` | `U7` QA (active-low) | **Menu** |
| `1` | `U7` QB (active-low) | **16 Level** |
| `2` | `U7` QC (active-low) | **D** |
| `3` | `U7` QD (active-low) | **C** |
| `4` | `U7` QE (active-low) | **B** |
| `5` | `U7` QF (active-low) | **A** |
| `6` | `U7` QG (active-low) | **OK** |
| `7` | `U7` QH (active-low) | **Shift** |
| `8` | `PC13` (active-high) | **Note Repeat** |

*(The 4 directional buttons are unlit, and the Wireless button LED is powered/driven via BLE module `U1` when `PA15` is enabled.)*

### UARTs: TRS MIDI, BLE MIDI, and `U11` RGB Co-Processor
| Peripheral | TX Pin | RX Pin | Baud (8N1) | Target / Function |
| :--- | :--- | :--- | :--- | :--- |
| `USART1` | `PA9` (`AF_PP`) | `PA10` (`IN_FLOAT`) | `31,250` | BLE module (`U1`); power-gated by `PA15` (`OUT_PP`, active-low = ON) |
| `UART4` | `PC10` (`AF_PP`) | `PC11` (`IN_FLOAT`) | `31,250` | TRS MIDI In/Out (`U8` H11L1 / `U12` 74HC04; test points `UART4_TX`/`UART4_RX`) |
| `UART5` | `PC12` (`AF_PP`) | `PD2` (`IN_FLOAT`) | `150,000` | `U11` (`CH552E`) RGB LED co-processor (`PC12` → `R56` → `P1.6/RXD1`, `PD2` ← `R57` ← `P1.7/TXD1`) |

#### `U11` (`CH552E`) `UART5` RGB Protocol (Verified on Hardware)
- **Baud:** `150,000` 8N1 (`BRCF = 0x00F0` at `36 MHz` PCLK1).
- **Load 64-color palette:** `FF A5 A1 00` followed by `192` bytes (`64 × 3` **GRB** bytes — native WS2812 byte order — 6-bit values `0..63`).
- **Commit / Enable:** `FF A5 A2 00`, followed by init bytes `83 82 81 80`.
- **Single-LED update:** 2-byte command `[0x40 + led_idx, color_idx]` (`led_idx = 0..24`, `color_idx = 0..63`, `0 = off`).

**Confirmed 25 Addressable RGB LED Index Map:**

| Index | Cmd Byte | Physical Control | Index | Cmd Byte | Physical Control |
| :---: | :---: | :--- | :---: | :---: | :--- |
| `0` | `0x40` | **Rewind** | `13` | `0x4D` | **Pad 6** |
| `1` | `0x41` | **Forward** | `14` | `0x4E` | **Pad 10** |
| `2` | `0x42` | **Cycle Active** | `15` | `0x4F` | **Pad 14** |
| `3` | `0x43` | **Record** | `16` | `0x50` | **Pad 15** |
| `4` | `0x44` | **Start** | `17` | `0x51` | **Pad 11** |
| `5` | `0x45` | **Knob Bank** | `18` | `0x52` | **Pad 7** |
| `6` | `0x46` | **Step** | `19` | `0x53` | **Pad 3** |
| `7` | `0x47` | **Play/Stop** | `20` | `0x54` | **Pad 4** |
| `8` | `0x48` | **Pad 13** | `21` | `0x55` | **Pad 8** |
| `9` | `0x49` | **Pad 9** | `22` | `0x56` | **Pad 12** |
| `10` | `0x4A` | **Pad 5** | `23` | `0x57` | **Pad 16** |
| `11` | `0x4B` | **Pad 1** | `24` | `0x58` | **Full Level** (`RGB30`) |
| `12` | `0x4C` | **Pad 2** | | | |

### Analog Pads & Faders (`ADC2` + `DMA1 CH8` + 3× `74HC4052`)
- **Shared Mux Select Lines:** `PB8` (`OUT_PP`), `PB9` (`OUT_PP`)
- **ADC2 Regular Scan Sequence (6 channels → `DMA1 CH8` circular buffer):**
  `[CH5 (PC4), CH12 (PC5), CH6 (PC0), CH7 (PC1), CH8 (PC2), CH9 (PC3)]`

| Mux State | `PB8` | `PB9` | `PC4` (`CH5`) | `PC5` (`CH12`) | `PC0` (`CH6`) | `PC1` (`CH7`) | `PC2` (`CH8`) | `PC3` (`CH9`) |
| :---: | :---: | :---: | :--- | :--- | :--- | :--- | :--- | :--- |
| **0** | `0` | `0` | Pad 7 | Pad 4 | Pad 15 | Pad 12 | Power / Aux | Fader 4 |
| **1** | `0` | `1` | Pad 6 | Pad 1 | Pad 14 | Pad 9 | Aux | Fader 1 |
| **2** | `1` | `0` | Pad 5 | Pad 3 | Pad 13 | Pad 11 | Aux | Fader 3 |
| **3** | `1` | `1` | Pad 8 | Pad 2 | Pad 16 | Pad 10 | Aux | Fader 2 |

### 6×4 Button Matrix (23 Physical Buttons; Slot 23 Unused)
- **Columns (Outputs, scanned active-low one at a time):** `PA0`, `PA1`, `PA2`, `PA3`, `PA4`, `PA5` (`OUT_PP`)
- **Rows (Inputs, active-low):** `PB0`, `PB1`, `PB10`, `PB11` (`IN_FLOAT` with external pull-ups)

**Confirmed Button Matrix Map:**

| Index | Col | Row | Button | Index | Col | Row | Button |
| :---: | :--- | :--- | :--- | :---: | :--- | :--- | :--- |
| `0` | `PA0` | `PB0` | **A** | `12` | `PA3` | `PB0` | **D** |
| `1` | `PA0` | `PB1` | **Menu** | `13` | `PA3` | `PB1` | **Note Repeat** |
| `2` | `PA0` | `PB10` | **Up** | `14` | `PA3` | `PB10` | **Left** |
| `3` | `PA0` | `PB11` | **Start / Play** | `15` | `PA3` | `PB11` | **Forward** |
| `4` | `PA1` | `PB0` | **B** | `16` | `PA4` | `PB0` | **16 Level** |
| `5` | `PA1` | `PB1` | **OK** | `17` | `PA4` | `PB1` | **Step** |
| `6` | `PA1` | `PB10` | **Right** | `18` | `PA4` | `PB10` | **Down** |
| `7` | `PA1` | `PB11` | **Record** | `19` | `PA4` | `PB11` | **Rewind** |
| `8` | `PA2` | `PB0` | **C** | `20` | `PA5` | `PB0` | **Full Level** |
| `9` | `PA2` | `PB1` | **Wireless** | `21` | `PA5` | `PB1` | **Play/Stop** |
| `10` | `PA2` | `PB10` | **Shift** | `22` | `PA5` | `PB10` | **Knob Bank** |
| `11` | `PA2` | `PB11` | **Cycle Active** | `23` | `PA5` | `PB11` | *(unused)* |

### 5 Quadrature Rotary Encoders (10 Direct Inputs — Confirmed on Hardware)
All configured as `IN_FLOAT` with external RC debounce networks (ordered left-to-right across the top row, followed by the navigation encoder):
- **Knob 1 (leftmost):** `PA6`, `PA7`
- **Knob 2:** `PA8`, `PC8`
- **Knob 3:** `PB13`, `PB12`
- **Knob 4 (rightmost):** `PB15`, `PB14`
- **Nav / Data Encoder:** `PC14`, `PC15`

*(Unused/boot pin: `PB2` = `BOOT1`, configured `IN_PD`.)*

## Debug & Programming Headers

### `J8` — Main MCU SWD Header (Mainboard, unpopulated)
Standard 4-pin SWD header for `U6` (`N32G452RBL7`):
- `GND`
- `DIO` (`PA13` / SWDIO)
- `CLK` (`PA14` / SWCLK)
- `+3.3V` *(leave disconnected when EMP16 is USB-powered)*

### `J5` — Secondary MCU Header (Mainboard, unpopulated)
Exposed pins for `U11` (`CH552E` — WCH factory ISP header):
- `SCS_P1.4`, `MISO` (`P1.6/RXD1` via `R56`), `SCK` (`P1.7/TXD1` via `R57`)
- `RST`, `G` (GND), `+5V`
- `P3.6` (USB D+), `P3.7` (USB D-)

## Status / Remaining Details

- [x] Read-Out Protection (RDP) status on `U6` (`N32G452RBL7`): **Unlocked (RDP Level 0)** — verified via SWD (`CPUID=0x410FC241`, `FLASH_OB=0x03FFFFFC`, `RDPRT1=0`, `RDPRT2=0`, `FLASH_WRP=0xFFFFFFFF`, Option Bytes `A5 5A FF ...`). Full 128 KB stock flash backup dumped and double-verified locally (gitignored in `backups/`).
- [x] Exact role of `U11` (`CH552E`) vs. `U6` USB peripheral: **`U6` handles host USB-MIDI directly (`PA11`/`PA12`); `U11` is a 5V `UART5`-to-WS2812 RGB LED co-processor.**
- [x] Full GPIO pinout mapping for `U6` (all 51 I/O pins mapped: USB, OLED `SPI3`, `74HC595` `SPI2`, `ADC2` + `74HC4052` muxes, 6×4 button matrix, 5 encoders, TRS MIDI `UART4`, BLE `USART1` + `PA15`, RGB `UART5`).
- [x] Physical label-to-index lookup tables for all **25 RGB LEDs** (`0..24`, **GRB** byte order), all **9 single-color button LEDs** (`U7` bits `0..7` + `PC13`), all **23 matrix buttons** (`PA0..5 × PB0/1/10/11`), and all **5 rotary encoders** (`Knob 1–4` + `Nav`).
