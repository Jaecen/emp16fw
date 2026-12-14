#!/usr/bin/env python3
"""Read-only SWD inspection and stock firmware backup utility for EMP16 U6 (N32G452RBL7).

Strictly read-only: this script NEVER erases or writes flash or option bytes.
"""

from __future__ import annotations

import argparse
import datetime as dt
import hashlib
from pathlib import Path
import sys

from pyocd.core.exceptions import TransferError, TransferFaultError
from pyocd.core.helpers import ConnectHelper

TARGET_NAME = "n32g452rbl7"
FLASH_BASE = 0x08000000
FLASH_SIZE = 0x20000  # 128 KB (N32G452RBL7 IROM1)
OB_BASE = 0x1FFFF800
OB_SIZE = 0x10

CPUID_ADDR = 0xE000ED00
FLASH_OB_ADDR = 0x4002201C
FLASH_WRP_ADDR = 0x40022020


def decode_flash_ob(value: int) -> dict[str, int]:
    return {
        "OBERR": (value >> 0) & 0x1,
        "RDPRT1": (value >> 1) & 0x1,
        "WDG_SW": (value >> 2) & 0x1,
        "nRST_STOP0": (value >> 3) & 0x1,
        "nRST_STDBY": (value >> 4) & 0x1,
        "Data0": (value >> 10) & 0xFF,
        "Data1": (value >> 18) & 0xFF,
        "RDPRT2": (value >> 31) & 0x1,
    }


def main() -> int:
    parser = argparse.ArgumentParser(
        description="Inspect U6 (N32G452RBL7) RDP status and optionally dump a stock flash backup (read-only)."
    )
    parser.add_argument(
        "--backup",
        action="store_true",
        help="Dump 128 KB main flash and 16-byte option bytes into backups/ if RDP is disabled.",
    )
    parser.add_argument(
        "--out-dir",
        type=Path,
        default=Path("backups"),
        help="Output directory for firmware dumps (default: backups).",
    )
    parser.add_argument(
        "--frequency",
        type=int,
        default=1_000_000,
        help="SWD clock frequency in Hz (default: 1000000).",
    )
    parser.add_argument(
        "--probe",
        default=None,
        help="Optional pyOCD probe unique ID (default: auto-select).",
    )
    args = parser.parse_args()

    print("SAFETY CHECK: Verify +3.3V on J8 is DISCONNECTED while the EMP16 is USB-powered.")
    print(f"Connecting (read-only attach) to {TARGET_NAME} at {args.frequency} Hz...")

    session_options = {
        "target_override": TARGET_NAME,
        "frequency": args.frequency,
        "connect_mode": "attach",
        "reset_type": "sysresetreq",
    }

    session = ConnectHelper.session_with_chosen_probe(
        unique_id=args.probe,
        blocking=False,
        options=session_options,
    )
    if session is None:
        print("ERROR: No debug probe found. Verify USB passthrough and run 'pyocd list'.", file=sys.stderr)
        return 1

    with session:
        target = session.target
        print(f"Connected to target: {target.part_number}")

        cpuid = target.read32(CPUID_ADDR)
        flash_ob = target.read32(FLASH_OB_ADDR)
        flash_wrp = target.read32(FLASH_WRP_ADDR)
        ob_fields = decode_flash_ob(flash_ob)

        print(f"CPUID      (0x{CPUID_ADDR:08X}): 0x{cpuid:08X}")
        print(f"FLASH_OB   (0x{FLASH_OB_ADDR:08X}): 0x{flash_ob:08X}")
        print(f"  OBERR      = {ob_fields['OBERR']}")
        print(f"  RDPRT1     = {ob_fields['RDPRT1']}  ({'LOCKED (RDP Level 1)' if ob_fields['RDPRT1'] else 'UNLOCKED'})")
        print(f"  RDPRT2     = {ob_fields['RDPRT2']}  ({'LOCKED (RDP Level 2)' if ob_fields['RDPRT2'] else 'UNLOCKED'})")
        print(f"  WDG_SW     = {ob_fields['WDG_SW']}")
        print(f"  nRST_STOP0 = {ob_fields['nRST_STOP0']}")
        print(f"  nRST_STDBY = {ob_fields['nRST_STDBY']}")
        print(f"  Data0      = 0x{ob_fields['Data0']:02X}")
        print(f"  Data1      = 0x{ob_fields['Data1']:02X}")
        print(f"FLASH_WRP  (0x{FLASH_WRP_ADDR:08X}): 0x{flash_wrp:08X}")

        try:
            ob_bytes = bytes(target.read_memory_block8(OB_BASE, OB_SIZE))
            print(f"Option Bytes (0x{OB_BASE:08X}): {ob_bytes.hex(' ')}")
        except (TransferError, TransferFaultError) as exc:
            ob_bytes = None
            print(f"Option Bytes read faulted: {exc}")

        rdp_locked = bool(ob_fields["RDPRT1"] or ob_fields["RDPRT2"])

        try:
            vec = target.read_memory_block32(FLASH_BASE, 4)
            print(
                f"Flash vectors (0x{FLASH_BASE:08X}): "
                + " ".join(f"0x{w:08X}" for w in vec)
            )
            flash_readable = True
        except (TransferError, TransferFaultError) as exc:
            print(f"Flash read at 0x{FLASH_BASE:08X} faulted: {exc}")
            flash_readable = False

        if rdp_locked:
            print("\nRESULT: Read-Out Protection (RDP) is ENABLED. Stock flash cannot be read over SWD.")
            print("Do NOT run erase/unlock commands unless you explicitly accept permanently wiping stock firmware.")
            return 2 if args.backup else 0

        if not flash_readable:
            print("\nRESULT: RDP bits appear clear, but flash read faulted. Aborting backup.", file=sys.stderr)
            return 3

        print("\nRESULT: RDP is UNLOCKED and main flash is readable!")

        if not args.backup:
            print("Re-run with --backup to save a full 128 KB flash + option bytes dump.")
            return 0

        print(f"\nDumping {FLASH_SIZE} bytes from 0x{FLASH_BASE:08X}...")
        flash_bytes = bytes(target.read_memory_block8(FLASH_BASE, FLASH_SIZE))

        if all(b == 0x00 for b in flash_bytes) or all(b == 0xFF for b in flash_bytes):
            print(
                "WARNING: Dump is entirely 0x00 or 0xFF — double-check SWD connection/RDP status!",
                file=sys.stderr,
            )

        args.out_dir.mkdir(parents=True, exist_ok=True)
        stamp = dt.datetime.now(dt.timezone.utc).strftime("%Y%m%dT%H%M%SZ")
        flash_path = args.out_dir / f"emp16_u6_n32g452rbl7_flash_{stamp}.bin"
        ob_path = args.out_dir / f"emp16_u6_n32g452rbl7_ob_{stamp}.bin"
        meta_path = args.out_dir / f"emp16_u6_n32g452rbl7_meta_{stamp}.txt"

        flash_path.write_bytes(flash_bytes)
        flash_sha = hashlib.sha256(flash_bytes).hexdigest()
        print(f"Saved Flash dump : {flash_path} ({len(flash_bytes)} bytes, sha256={flash_sha})")

        ob_sha = "N/A"
        if ob_bytes is not None:
            ob_path.write_bytes(ob_bytes)
            ob_sha = hashlib.sha256(ob_bytes).hexdigest()
            print(f"Saved Option Bytes: {ob_path} ({len(ob_bytes)} bytes, sha256={ob_sha})")

        meta_lines = [
            f"timestamp_utc={stamp}",
            f"target={TARGET_NAME}",
            f"cpuid=0x{cpuid:08X}",
            f"flash_ob=0x{flash_ob:08X}",
            f"flash_wrp=0x{flash_wrp:08X}",
            f"flash_file={flash_path.name}",
            f"flash_size={len(flash_bytes)}",
            f"flash_sha256={flash_sha}",
            f"ob_file={ob_path.name if ob_bytes is not None else 'N/A'}",
            f"ob_sha256={ob_sha}",
        ]
        meta_path.write_text("\n".join(meta_lines) + "\n", encoding="utf-8")
        print(f"Saved Metadata   : {meta_path}")
        return 0


if __name__ == "__main__":
    raise SystemExit(main())
