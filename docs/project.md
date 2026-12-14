# Project Plan & Tooling

## Objective

Build open, custom firmware for the Avatar EMP16 that allows direct, flexible configuration of all control surfaces and exposes the 16 addressable pad RGB LEDs as controllable outputs (e.g., via MIDI Note/CC or SysEx).

## Debug Hardware Setup

- **SWD Probe:** RP2040 board flashed with the official `raspberrypi/debugprobe` firmware (`debugprobe_on_pico.uf2`).
- **Wiring to `J8` (EMP16 Mainboard):**
  - `GP2` → `CLK`
  - `GP3` → `DIO`
  - `GND` → `GND`
  - Leave `+3.3V` disconnected; power the EMP16 via its own USB port.

## Software Tooling

- **Flashing & Debugging (Dockerized `pyOCD`):**
  - Defined in `tools/pyocd/Dockerfile`, `docker-compose.yml`, and `pyocd.yaml`.
  - Pre-installs `pyocd` (`0.47.x`), `libusb`/`libhidapi`, `usbutils`, and the official `NSING.N32G45x_DFP` CMSIS Device Family Pack (target: `n32g452rbl7`).
  - Uses `connect_mode: attach`, `reset_type: sysresetreq`, and a conservative `1 MHz` SWD clock because `J8` does not expose `NRST`.
  - **Build once:**
    ```bash
    docker compose build pyocd
    ```
  - **USB passthrough on macOS (OrbStack):**
    1. Plug in the RP2040 `debugprobe`.
    2. Open OrbStack → **Devices** tab → **Attach** the Raspberry Pi Debug Probe (CMSIS-DAP) so it is passed through to OrbStack's Linux VM (`/dev/bus/usb`).
  - **USB passthrough on Windows (Rancher Desktop + `usbipd-win`):**
    1. Install `usbipd-win` (`winget install dorssel.usbipd-win`) in an elevated PowerShell.
    2. Find the probe's `<BUSID>` with `usbipd list`.
    3. One-time bind (Admin PowerShell): `usbipd bind --busid <BUSID>`.
    4. Attach to Rancher Desktop's WSL2 distro (re-run after replug/restart):
       ```powershell
       usbipd attach --wsl --distribution rancher-desktop --busid <BUSID>
       ```
  - **Verify probe visibility inside Docker:**
    ```bash
    docker compose run --rm --entrypoint lsusb pyocd
    docker compose run --rm pyocd list
    ```
  - **Milestone 1 read-only RDP check & stock firmware backup:**
    *(Confirm `+3.3V` on `J8` is left disconnected while the EMP16 is powered via USB!)*
    ```bash
    # Inspect CPUID, FLASH_OB (RDPRT1/RDPRT2), FLASH_WRP, option bytes, and reset vectors (read-only)
    docker compose run --rm --entrypoint python3 pyocd tools/pyocd/inspect_and_backup.py

    # If RDP is unlocked, dump 128 KB flash + option bytes to gitignored backups/
    docker compose run --rm --entrypoint python3 pyocd tools/pyocd/inspect_and_backup.py --backup
    ```
- **Firmware Build Toolchain (Dockerized ARM GCC):**
  - Defined as the `build` target in `tools/pyocd/Dockerfile` and `docker-compose.yml` (`gcc-arm-none-eabi`, `libnewlib-arm-none-eabi`, `make`, plus CMSIS core/device headers extracted from `NSING.N32G45x_DFP` into `/opt/n32g45x-dfp`).
  - **Build toolchain once & compile firmware:**
    ```bash
    docker compose build build
    docker compose run --rm build
    ```
  - **Flash bootloader once over SWD** *(only after verifying stock backup exists in `backups/` and `+3.3V` on `J8` is disconnected)*:
    ```bash
    docker compose run --rm build-boot
    docker compose run --rm pyocd flash bootloader/build/emp16boot.elf
    ```
  - **Update main app firmware over USB DFU (no SWD / case closed!):**
    ```bash
    # 1. Build app firmware (linked at 0x08004000)
    docker compose run --rm build

    # 2. Enter DFU mode via MIDI SysEx (or hold Shift + Menu for 2s / on power-on)
    python3 tools/midi_tool.py reboot-dfu

    # 3. Flash via Dockerized dfu-util (attach "EMP16 DFU Bootloader" in OrbStack / usbipd)
    #    or run native `dfu-util -d 1209:e16f -a 0 -D firmware/build/emp16fw.bin`
    docker compose run --rm dfu -d 1209:e16f -a 0 -D firmware/build/emp16fw.bin
    ```
  - **Restore stock firmware anytime (over SWD):**
    ```bash
    docker compose run --rm pyocd flash backups/<stock_flash_dump>.bin --base-address 0x08000000
    ```
- **Firmware Stack:** C11 bare-metal CMSIS (`NSING.N32G45x_DFP`) with a self-contained USB 2.0 FS Audio/MIDIStreaming driver directly on `U6` (`PA11`/`PA12`).

## Milestones

1. **Probe & Backup (Completed)**
   - [x] Set up Dockerized `pyocd` environment and verified SWD connection to `U6` via RP2040 `debugprobe`.
   - [x] Checked Read-Out Protection (RDP) level: **Unlocked (RDP Level 0)** (`FLASH_OB = 0x03FFFFFC`, `RDPRT1 = 0`, `RDPRT2 = 0`).
   - [x] Dumped full 128 KB stock flash + 16-byte option bytes backup locally into `backups/` (gitignored).
2. **Hardware & Pinout Mapping (Completed)**
   - [x] Confirmed USB topology: `U6` (`N32G452RBL7`) enumerates directly as USB-MIDI (`0x35BA:0x1202`); `U11` (`CH552E`) is a 5V `UART5` (`150,000 baud`) → WS2812 RGB LED co-processor.
   - [x] Mapped all 51 `U6` GPIO pins and active peripherals (SSD1306 OLED on `SPI3`, `74HC595` on remapped `SPI2`, 16 pads + 4 faders via `ADC2`/`DMA1` + `PB8`/`PB9`, 6×4 button matrix, 5 rotary encoders, TRS MIDI on `UART4`, BLE on `USART1` + `PA15`).
3. **Minimal Bring-Up Firmware (Completed)**
   - [x] Added Dockerized ARM Cortex-M4F build toolchain (`arm-none-eabi-gcc`, `make`, CMSIS headers from `NSING.N32G45x_DFP`).
   - [x] Verified all 25 addressable RGB LEDs (16 pads + 9 RGB buttons via `U11` on `UART5`) and all 9 single-color button LEDs (`U7` `74HC595` on remapped `SPI2` + `PC13`).
   - [x] Enumerated as a class-compliant USB 2.0 FS USB-MIDI device (`EMP16 Custom MIDI`, `0x1209:0xE160`) and verified bidirectional USB-MIDI TX/RX loopback.
3.5. **USB DFU 1.1 Bootloader (Completed)**
   - [x] Implemented 16 KB USB DFU 1.1 bootloader (`bootloader/`, `4.3 KB` used) at `0x08000000–0x08003FFF` with strict app-region `[0x08004000, 0x0801E000)` write/verify protection and Microsoft OS 1.0 `WINUSB` descriptor (driverless on Windows).
   - [x] Relocated main app to `0x08004000` (`104 KB` app slot + `8 KB` persistent config slot at `0x0801E000`).
   - [x] Verified hands-free `reboot-dfu` MIDI SysEx (`F0 7D 45 4D 50 16 7F F7`), clean exit-0 `dfu-util` flashing over USB, and automatic reboot into `EMP16 Custom MIDI`.
4. **Full Control Surface & LED Output Firmware (Core Complete)**
   - [x] Velocity-sensitive 16-pad scanning (`ADC2` + `DMA1 CH8` + `PB8/PB9` @ `1 kHz`, baseline auto-calibration, peak-hold window, 4 velocity curves, retrigger mask, 4 banks `A/B/C/D`, `Full Level`).
   - [x] 4 smoothed analog faders (`EMA` + hysteresis + mechanical end-stop calibration `0..127`) and 5 quadrature rotary encoders (`Knob 1–4` + `Nav`, ordered to match physical layout).
   - [x] MIDI/SysEx protocol (`docs/protocol.md`) for live pad/button LED control, custom RGB palette editing, and control-surface configuration persisted to CRC-32 Flash (`0x0801E000`, verified surviving USB DFU updates).
   - [x] 128×64 SSD1306 OLED live status UI (`SPI3`, MPC bottom-to-top 4×4 pad grid), TRS MIDI Out mirror (`UART4`), and bidirectional **BLE MIDI** (`U1` on `USART1` @ `31,250` baud, toggled via `Wireless` button or SysEx `0x14`).
   - [ ] Optional follow-up: fine-tune pad velocity curve/threshold feel in a DAW.
