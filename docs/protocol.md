# EMP16 OpenFW MIDI & SysEx Protocol

Reference for controlling the Avatar EMP16's RGB LEDs, single-color button LEDs, and control-surface configuration from any DAW or host script over USB-MIDI (`EMP16 Custom MIDI`, `0x1209:0xE160`).

## Default Outgoing MIDI Map

- **16 Pads (`Banks A/B/C/D`):** MIDI Channel 10 (`0x99`/`0x89`), velocity-sensitive Notes `36–51` (Bank A), `52–67` (Bank B), `68–83` (Bank C), `84–99` (Bank D). Mirrored to TRS MIDI Out (`UART4`).
- **4 Faders (`Fader 1–4`):** MIDI Channel 1, `CC 70–73` (`0–127`, EMA smoothed with deadband).
- **5 Rotary Encoders (`Enc 0–4`):** MIDI Channel 1, `CC 16–20` (default: Absolute `0–127`; configurable to Relative 2's complement or Offset-64).
- **23 Matrix Buttons:** MIDI Channel 1, `CC 100–122` (`127` press / `0` release). Local shortcuts:
  - `A / B / C / D` — Switch pad bank (`0–3`)
  - `Full Level` — Toggle fixed velocity `127`
  - `Wireless` — Toggle BLE MIDI (`U1` on `USART1` @ `31,250` baud, power-gated via `PA15`)
  - `Menu` — Toggle External LED mode (`LOC` vs `EXT`)
  - `OK` — Save current configuration to persistent Flash (`0x0801E000`)
  - Hold `Shift + Menu` for 2 seconds — Reboot into USB DFU 1.1 bootloader

## Direct Standard MIDI LED Control (Host → EMP16)

Works directly from any DAW track (no SysEx required):

- **Note On (`0x9n`, `vel > 0`):**
  - Notes `36–51`: light logical **Pad 1–16** to palette entry (`vel` for `1–63`; `((vel - 64) % 63) + 1` for `64–127`).
  - Notes `0–24`: light raw **RGB LED index `0–24`** (see `docs/hardware.md`).
- **Note Off (`0x8n` or `vel = 0`):** turn off the corresponding pad or RGB LED.
- **CC Quick Controls (`0xBn`):**
  - `CC 0 = 0`: clear all RGB and button LEDs.
  - `CC 1`: set single-color button LEDs `0–6` bitmask.
  - `CC 2`: set single-color button LEDs `7–8` (`bit0 = Shift`, `bit1 = Note Repeat`).
  - `CC 20–44`: set raw RGB LED `0–24` to palette index `0–63`.

Default palette indices: `0` Off, `1` Red, `2` Green, `3` Blue, `4` Yellow, `5` Cyan, `6` Magenta, `7` White, `8–63` HSV rainbow.

## SysEx Protocol

All SysEx messages use non-commercial manufacturer ID `0x7D` + `'E' 'M' 'P' 0x16`:

```text
F0 7D 45 4D 50 16 <CMD> [PAYLOAD...] F7
```

| Cmd | Name | Payload (7-bit bytes) | Description / Reply |
| :---: | :--- | :--- | :--- |
| `0x01` | `PING` | *(none)* | Replies `... 01 <major> <minor> <bank> <ext_led> <ble_en> F7` |
| `0x02` | `GET_GLOBALS` | *(none)* | Replies `... 02 <bank> <ext_led> <ble_en> <trs_mirror> <th_hi7> <th_lo7> <max_hi7> <max_lo7> <curve> <scan_ms> <mask_ms> <fl> F7` |
| `0x03` | `GET_PADS` | `<bank 0..3> <start 0..15> <count 1..8>` | Replies `... 03 <bank> <start> <count> [<ch> <num> <idle_c> <hit_c> <mode>]×count F7` |
| `0x04` | `GET_CONTROLS` | *(none)* | Replies `... 04 [<ch> <cc> <min> <max>]×4 [<ch> <cc> <mode>]×5 F7` (4 faders + 5 encoders) |
| `0x05` | `GET_PALETTE` | `<start 0..63> <count 1..16>` | Replies `... 05 <start> <count> [<r> <g> <b>]×count F7` (6-bit RGB `0..63`) |
| `0x06` | `SET_BANK` | `<bank 0..3>` | Switches active pad bank (`0`=A .. `3`=D) and refreshes local LEDs/OLED |
| `0x10` | `SET_PALETTE` | `<idx 0..63> <r 0..63> <g 0..63> <b 0..63>` | Updates a 6-bit RGB palette entry and uploads to `U11` |
| `0x11` | `SET_RGB_LEDS` | `<start 0..24> <c0> [c1 ...]` | Sets 1 to 25 consecutive RGB LEDs in one message |
| `0x12` | `SET_BTN_LEDS` | `<low7> <high2>` | Sets all 9 single-color button LEDs (`U7` + `PC13`) |
| `0x13` | `SET_LED_MODE` | `<0=local \| 1=external>` | In External mode (`1`), local pad hits won't overwrite host LEDs |
| `0x14` | `SET_BLE_ENABLED` | `<0=off \| 1=on>` | Powers `U1` BLE module ON/OFF (`PA15`) and enables bidirectional BLE MIDI |
| `0x20` | `CONFIG_PAD` | `<bank> <pad> <ch> <num> <idle_c> <hit_c> <mode>` | Configures pad (`mode`: `0`=Note, `1`=Mom CC, `2`=Toggle CC) |
| `0x21` | `CONFIG_FADER` | `<fader 0..3> <ch> <cc> <min> <max>` | Configures fader MIDI CC and scaling range |
| `0x22` | `CONFIG_ENC` | `<enc 0..4> <ch> <cc> <mode>` | Configures encoder (`mode`: `0`=Abs, `1`=Rel 2's, `2`=Rel 64) |
| `0x23` | `CONFIG_DYN` | `<th_hi7> <th_lo7> <curve> <scan_ms> <mask_ms> <fl> [<max_hi7> <max_lo7>]` | Pad threshold (`(hi<<7)\|lo`), curve (`0`=Lin,`1`=Soft,`2`=Hard,`3`=Fixed), scan/mask ms, optional max ADC (`max_hi7, max_lo7`) |
| `0x30` | `SAVE_CONFIG` | *(none)* | Writes CRC-32 config to Flash `0x0801E000` (survives DFU updates) |
| `0x31` | `RESET_CONFIG` | *(none)* | Restores factory defaults in RAM |
| `0x7F` | `REBOOT_DFU` | *(none)* | Reboots cleanly into USB DFU 1.1 bootloader (`0x1209:0xE16F`) |

### Examples (`tools/midi_tool.py`)

```bash
# Query firmware version & state
python3 tools/midi_tool.py ping

# Enable pure host-owned external LED mode
python3 tools/midi_tool.py sysex 13 01

# Set Pad 1..4 (RGB indices 11, 12, 19, 20) or bulk set indices 8..11 to Red, Green, Blue, Yellow
python3 tools/midi_tool.py sysex 11 08 01 02 03 04

# Customize palette slot 1 to warm orange (R=63, G=20, B=0)
python3 tools/midi_tool.py sysex 10 01 3F 14 00

# Save configuration to Flash
python3 tools/midi_tool.py sysex 30
```
