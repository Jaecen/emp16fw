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
├── docs/
│   ├── hardware.md     # PCB, IC, and pinout documentation
│   ├── project.md      # Roadmap, milestones, and tooling notes
│   └── media/          # PCB teardown photos
└── tools/
    └── pyocd/
        ├── Dockerfile             # pyOCD + libusb/hidapi + NSING.N32G45x_DFP pack
        ├── dump_peripherals.py    # Read-only live U6 peripheral/GPIO register snapshot
        └── inspect_and_backup.py  # Read-only RDP status check & stock flash dumper
```

## Documentation

- [Hardware Overview](docs/hardware.md)
- [Project Plan & Milestones](docs/project.md)
