# Agent Guidelines

Persistent constraints for working in this repository:

- **Protect stock firmware:** Never suggest or run a chip erase, mass erase, or flash write on `U6` (`N32G452RBL7`) or `U11` (`CH552E`) until Read-Out Protection (RDP) status has been verified and a stock firmware backup has been attempted/completed (or the user explicitly approves erasing without a backup).
- **Hardware safety:** Always remind/verify that `+3.3V` on `J8` is left disconnected when the EMP16 is powered via USB to avoid back-powering the probe or board.
- **Documentation:** Keep `docs/hardware.md` updated as pins, peripherals, and USB topology are confirmed.
