# Avatar EMP16 Custom Firmware

Reverse-engineering notes, tooling, and custom firmware for the **Avatar (HXW) EMP16** MIDI pad controller.

## Goals

- Easier, direct configuration of control surfaces (pads, knobs, faders, and buttons).
- External control of the pad RGB LEDs (using pad LEDs as MIDI/SysEx-addressable outputs).
- Clean-slate custom firmware (or documented hardware abstraction) for the onboard `N32G452RBL7` MCU.

## Repository Structure

```text
.
├── AGENTS.md           # Persistent rules/constraints for AI coding agents
├── README.md
├── docker-compose.yml  # Cross-platform Docker wrapper for pyOCD (OrbStack / Rancher Desktop)
├── pyocd.yaml          # Default pyOCD settings for U6 (n32g452rbl7)
├── bootloader/
│   ├── Makefile              # 16 KB USB DFU 1.1 bootloader (0x08000000)
│   ├── n32g452rbl7_boot.ld   # Bootloader linker script (16 KB Flash)
│   └── src/                  # DFU 1.1 stack, WinUSB WCID, Flash programmer, Shift+Menu recovery
├── docs/
│   ├── hardware.md     # PCB, IC, and pinout documentation
│   ├── project.md      # Roadmap, milestones, and tooling notes
│   └── media/          # PCB teardown photos
├── firmware/
│   ├── Makefile        # Bare-metal Cortex-M4F build (arm-none-eabi-gcc)
│   ├── include/        # Shared Flash map & DFU mailbox header (emp16_boot.h)
│   ├── n32g452rbl7.ld  # App linker script (104 KB Flash @ 0x08004000)
│   └── src/            # Custom EMP16 firmware (LEDs, buttons, USB-MIDI, DFU SysEx trigger)
├── tools/
│   ├── midi_tool.py               # macOS CoreMIDI CLI helper for LED testing & button mapping
│   └── pyocd/
│       ├── Dockerfile             # Multi-stage pyOCD + ARM GCC build toolchain + NSING.N32G45x_DFP
│       ├── dump_peripherals.py    # Read-only live U6 peripheral/GPIO register snapshot
│       └── inspect_and_backup.py  # Read-only RDP status check & stock flash dumper
└── web/
    ├── index.html      # Zero-dependency client-side Web MIDI companion studio
    ├── styles.css
    ├── midi.js         # Web MIDI API + SysEx transport (Firefox / Chrome / Edge)
    └── app.js          # Pad/fader/encoder editor, dynamics curve, 64-color palette & live monitor
```

## Companion Web UI

`web/` is a 100% client-side Web MIDI companion app with no build step or backend server:

- **Hosted (GitHub Pages):** <https://jaecen.github.io/emp16fw/> (auto-deployed from `web/` via `.github/workflows/pages.yml`)
- **Local:** serve over `http://localhost` (Web MIDI with SysEx requires HTTPS or `localhost`):

```bash
python3 -m http.server 8000 -d web
```

Open the URL in **Firefox** (approve the one-time Firefox Web MIDI Site Permission Add-on prompt) or Chrome/Edge, and click **Connect MIDI**.

## Documentation

- [Hardware Overview](docs/hardware.md)
- [Project Plan & Milestones](docs/project.md)
- [MIDI & SysEx Protocol](docs/protocol.md)
