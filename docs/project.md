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

## Software Tooling (Planned)

- **Flashing & Debugging:** `pyocd` with the Nations `N32G45x` CMSIS Device Family Pack (or OpenOCD).
  - On Linux, `pyocd` can be containerized with USB passthrough (`--device=/dev/bus/usb`) and host `udev` rules.
  - On macOS, a local Python environment (e.g., `uv` / `venv`) avoids Docker VM USB passthrough issues.
- **Firmware Stack (TBD):** C/C++ with Nations N32G45x SDK or bare-metal CMSIS + TinyUSB (pending confirmation of whether `U6` or `U11` handles host USB).

## Milestones

1. **Probe & Backup (Current Stage)**
   - Set up `pyocd` environment and verify SWD connection to `U6` via RP2040 `debugprobe`.
   - Check Read-Out Protection (RDP) level.
   - If unlocked, dump a full backup of the stock firmware before modifying flash.
2. **Hardware & Pinout Mapping**
   - Determine USB topology (`U6` vs. `U11` CH552E) by checking host USB descriptors and tracing D+/D-.
   - Trace MCU pins for LEDs, muxes, shift register, buttons, OLED, and MIDI UARTs.
3. **Minimal Bring-Up Firmware**
   - Blink/control a single pad LED and button LED.
   - Enumerate as a USB-MIDI device and send/receive basic messages.
4. **Full Control Surface & LED Output Firmware**
   - Velocity-sensitive pad scanning + curve/threshold calibration.
   - Knob/fader ADC sampling + smoothing.
   - MIDI/SysEx protocol for live pad LED control and control-surface configuration.
   - Optional: OLED UI and BLE MIDI bridge.
