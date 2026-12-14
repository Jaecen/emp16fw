#!/usr/bin/env python3
"""Zero-dependency macOS CoreMIDI helper for testing & mapping EMP16 Custom MIDI."""

from __future__ import annotations

import argparse
import ctypes
import queue
import sys
import time

cm = ctypes.CDLL("/System/Library/Frameworks/CoreMIDI.framework/CoreMIDI")
cf = ctypes.CDLL("/System/Library/Frameworks/CoreFoundation.framework/CoreFoundation")

cf.CFStringCreateWithCString.argtypes = [ctypes.c_void_p, ctypes.c_char_p, ctypes.c_uint32]
cf.CFStringCreateWithCString.restype = ctypes.c_void_p
cf.CFStringGetCString.argtypes = [ctypes.c_void_p, ctypes.c_char_p, ctypes.c_long, ctypes.c_uint32]
cf.CFStringGetCString.restype = ctypes.c_bool

cm.MIDIObjectGetStringProperty.argtypes = [ctypes.c_uint32, ctypes.c_void_p, ctypes.POINTER(ctypes.c_void_p)]
cm.MIDIObjectGetStringProperty.restype = ctypes.c_int32
cm.MIDIGetNumberOfSources.restype = ctypes.c_size_t
cm.MIDIGetNumberOfDestinations.restype = ctypes.c_size_t
cm.MIDIGetSource.argtypes = [ctypes.c_size_t]
cm.MIDIGetSource.restype = ctypes.c_uint32
cm.MIDIGetDestination.argtypes = [ctypes.c_size_t]
cm.MIDIGetDestination.restype = ctypes.c_uint32
cm.MIDIClientCreate.argtypes = [ctypes.c_void_p, ctypes.c_void_p, ctypes.c_void_p, ctypes.POINTER(ctypes.c_uint32)]
cm.MIDIClientCreate.restype = ctypes.c_int32
cm.MIDIInputPortCreate.argtypes = [ctypes.c_uint32, ctypes.c_void_p, ctypes.c_void_p, ctypes.c_void_p, ctypes.POINTER(ctypes.c_uint32)]
cm.MIDIInputPortCreate.restype = ctypes.c_int32
cm.MIDIOutputPortCreate.argtypes = [ctypes.c_uint32, ctypes.c_void_p, ctypes.POINTER(ctypes.c_uint32)]
cm.MIDIOutputPortCreate.restype = ctypes.c_int32
cm.MIDIPortConnectSource.argtypes = [ctypes.c_uint32, ctypes.c_uint32, ctypes.c_void_p]
cm.MIDIPortConnectSource.restype = ctypes.c_int32
cm.MIDISend.argtypes = [ctypes.c_uint32, ctypes.c_uint32, ctypes.c_void_p]
cm.MIDISend.restype = ctypes.c_int32

kMIDIPropertyName = ctypes.c_void_p.in_dll(cm, "kMIDIPropertyName")


class MIDIPacket(ctypes.Structure):
    _pack_ = 1
    _fields_ = [
        ("timeStamp", ctypes.c_uint64),
        ("length", ctypes.c_uint16),
        ("data", ctypes.c_uint8 * 256),
    ]


class MIDIPacketList(ctypes.Structure):
    _pack_ = 1
    _fields_ = [
        ("numPackets", ctypes.c_uint32),
        ("packet", MIDIPacket * 1),
    ]


def get_name(obj: int) -> str:
    s = ctypes.c_void_p()
    if cm.MIDIObjectGetStringProperty(obj, kMIDIPropertyName, ctypes.byref(s)) == 0 and s.value:
        buf = ctypes.create_string_buffer(256)
        if cf.CFStringGetCString(s, buf, 256, 0x08000100):
            return buf.value.decode("utf-8", errors="replace")
    return "?"


def find_endpoint(is_source: bool, needle: str) -> tuple[int, str]:
    count = cm.MIDIGetNumberOfSources() if is_source else cm.MIDIGetNumberOfDestinations()
    for i in range(count):
        ep = cm.MIDIGetSource(i) if is_source else cm.MIDIGetDestination(i)
        name = get_name(ep)
        if needle.lower() in name.lower():
            return ep, name
    raise RuntimeError(f"No CoreMIDI {'source' if is_source else 'destination'} matching {needle!r}")


def send_bytes(outport: int, dst: int, data: list[int]) -> None:
    pl = MIDIPacketList()
    pl.numPackets = 1
    pl.packet[0].timeStamp = 0
    pl.packet[0].length = len(data)
    for i, b in enumerate(data):
        pl.packet[0].data[i] = b & 0xFF
    err = cm.MIDISend(outport, dst, ctypes.byref(pl))
    if err != 0:
        raise RuntimeError(f"MIDISend failed with OSStatus {err}")


def main() -> int:
    parser = argparse.ArgumentParser(description="Send/receive MIDI messages with EMP16 Custom MIDI.")
    parser.add_argument("--port", default="EMP16", help="Substring to match CoreMIDI port name.")
    sub = parser.add_subparsers(dest="cmd", required=True)

    p_cc = sub.add_parser("cc", help="Send one or more CC pairs (cc:val ...)")
    p_cc.add_argument("pairs", nargs="+", help="CC:VALUE pairs (e.g. 0:0 20:1 21:2)")
    p_cc.add_argument("--channel", type=int, default=0, help="MIDI channel 0..15 (default 0)")

    p_note = sub.add_parser("note", help="Send Note On (vel>0) or Note Off (vel=0)")
    p_note.add_argument("note", type=int)
    p_note.add_argument("vel", type=int)
    p_note.add_argument("--channel", type=int, default=0)

    p_mon = sub.add_parser("monitor", help="Print incoming MIDI messages for N seconds")
    p_mon.add_argument("--seconds", type=float, default=15.0)

    sub.add_parser("map-buttons", help="Interactively label matrix buttons as you press them")
    sub.add_parser("reboot-dfu", help="Send SysEx command to reboot EMP16 into USB DFU bootloader")
    sub.add_parser("ping", help="Send EMP16 PING SysEx and print firmware version response")

    p_sx = sub.add_parser("sysex", help="Send custom EMP16 SysEx command bytes (hex, e.g. 13 01)")
    p_sx.add_argument("hex_bytes", nargs="+", help="Command + payload bytes in hex (without F0 7D E M P 16 ... F7)")

    args = parser.parse_args()

    cname = cf.CFStringCreateWithCString(None, b"emp16_midi_tool", 0x08000100)
    client = ctypes.c_uint32()
    cm.MIDIClientCreate(cname, None, None, ctypes.byref(client))

    if args.cmd in ("cc", "note", "reboot-dfu", "ping", "sysex"):
        dst, dname = find_endpoint(False, args.port)
        outport = ctypes.c_uint32()
        cm.MIDIOutputPortCreate(client, cname, ctypes.byref(outport))
        if args.cmd == "cc":
            for pair in args.pairs:
                cc_s, val_s = pair.split(":")
                cc, val = int(cc_s, 0), int(val_s, 0)
                send_bytes(outport.value, dst, [0xB0 | (args.channel & 0xF), cc & 0x7F, val & 0x7F])
                time.sleep(0.015)
            print(f"Sent {len(args.pairs)} CC message(s) to {dname}")
        elif args.cmd == "note":
            status = (0x90 if args.vel > 0 else 0x80) | (args.channel & 0xF)
            send_bytes(outport.value, dst, [status, args.note & 0x7F, args.vel & 0x7F])
            print(f"Sent Note {args.note} vel {args.vel} to {dname}")
        elif args.cmd == "reboot-dfu":
            sysex = [0xF0, 0x7D, 0x45, 0x4D, 0x50, 0x16, 0x7F, 0xF7]
            send_bytes(outport.value, dst, sysex)
            print(f"Sent Reboot-to-DFU SysEx ({bytes(sysex).hex(' ')}) to {dname}")
        else:
            src, _ = find_endpoint(True, args.port)
            inport = ctypes.c_uint32()
            replies: list[bytes] = []
            READPROC = ctypes.CFUNCTYPE(None, ctypes.POINTER(MIDIPacketList), ctypes.c_void_p, ctypes.c_void_p)

            @READPROC
            def on_reply(pktlist_ptr, _r1, _r2):
                pl = pktlist_ptr.contents
                ptr = ctypes.addressof(pl.packet)
                for _ in range(pl.numPackets):
                    pkt = MIDIPacket.from_address(ptr)
                    replies.append(bytes(pkt.data[: pkt.length]))
                    ptr += 10 + pkt.length

            cm.MIDIInputPortCreate(client, cname, on_reply, None, ctypes.byref(inport))
            cm.MIDIPortConnectSource(inport.value, src, None)

            payload = [0x01] if args.cmd == "ping" else [int(x, 16) & 0x7F for x in args.hex_bytes]
            sysex = [0xF0, 0x7D, 0x45, 0x4D, 0x50, 0x16, *payload, 0xF7]
            send_bytes(outport.value, dst, sysex)
            time.sleep(0.25)
            print(f"TX: {bytes(sysex).hex(' ')}")
            if not replies:
                print("RX: (no reply)")
            else:
                full = b"".join(replies)
                print(f"RX: {full.hex(' ')}")
                if args.cmd == "ping" and len(full) >= 12 and full[6] == 0x01:
                    ble_str = f" | BLE={full[11]}" if len(full) >= 13 else ""
                    print(f"  -> EMP16 OpenFW v{full[7]}.{full[8]} | Bank={chr(ord('A') + full[9])} | ExtLED={full[10]}{ble_str}")
        return 0

    if args.cmd == "monitor":
        src, sname = find_endpoint(True, args.port)
        inport = ctypes.c_uint32()

        READPROC = ctypes.CFUNCTYPE(None, ctypes.POINTER(MIDIPacketList), ctypes.c_void_p, ctypes.c_void_p)

        @READPROC
        def on_read(pktlist_ptr, _ref1, _ref2):
            pl = pktlist_ptr.contents
            # Walk packed MIDIPacket entries
            ptr = ctypes.addressof(pl.packet)
            for _ in range(pl.numPackets):
                pkt = MIDIPacket.from_address(ptr)
                data = bytes(pkt.data[: pkt.length])
                msg = data[0] & 0xF0 if data else 0
                extra = ""
                if msg in (0x90, 0x80) and len(data) >= 3:
                    note, vel = data[1], data[2]
                    idx = note - 36
                    if 0 <= idx < 24:
                        col, row = divmod(idx, 4)
                        state = "DOWN" if (msg == 0x90 and vel > 0) else "UP  "
                        extra = f"  [btn_idx={idx:2d} col=PA{col} row={row} {state}]"
                print(f"RX: {data.hex(' ')}{extra}", flush=True)
                # Next MIDIPacket is 10-byte header + pkt.length (unaligned on Apple ARM64/x64 CoreMIDI)
                ptr += 10 + pkt.length

        cm.MIDIInputPortCreate(client, cname, on_read, None, ctypes.byref(inport))
        cm.MIDIPortConnectSource(inport.value, src, None)
        print(f"Monitoring {sname} for {args.seconds:.1f}s...", flush=True)
        time.sleep(args.seconds)
        return 0

    if args.cmd == "map-buttons":
        src, sname = find_endpoint(True, args.port)
        inport = ctypes.c_uint32()
        evq: queue.Queue[tuple[int, int, int, int]] = queue.Queue()

        READPROC = ctypes.CFUNCTYPE(None, ctypes.POINTER(MIDIPacketList), ctypes.c_void_p, ctypes.c_void_p)

        @READPROC
        def on_read_map(pktlist_ptr, _ref1, _ref2):
            pl = pktlist_ptr.contents
            ptr = ctypes.addressof(pl.packet)
            for _ in range(pl.numPackets):
                pkt = MIDIPacket.from_address(ptr)
                data = bytes(pkt.data[: pkt.length])
                if len(data) >= 3 and (data[0] & 0xF0) == 0x90 and data[2] > 0:
                    note = data[1]
                    idx = note - 36
                    if 0 <= idx < 24:
                        col, row = divmod(idx, 4)
                        evq.put((idx, note, col, row))
                ptr += 10 + pkt.length

        cm.MIDIInputPortCreate(client, cname, on_read_map, None, ctypes.byref(inport))
        cm.MIDIPortConnectSource(inport.value, src, None)

        row_pins = ["PB0", "PB1", "PB10", "PB11"]
        mapping: dict[int, str] = {}
        print(f"Connected to {sname}.", flush=True)
        print("Press any button on the EMP16, then type its label and press Enter.", flush=True)
        print("Press Ctrl+C when finished to print the Markdown table.\n", flush=True)

        try:
            while True:
                # Drain any queued presses that happened while typing
                while not evq.empty():
                    evq.get_nowait()
                print(f"[{len(mapping)}/24 mapped] Waiting for button press...", flush=True)
                idx, note, col, row = evq.get()
                existing = f" (currently: {mapping[idx]!r})" if idx in mapping else ""
                print(f"  -> Pressed btn_idx={idx:2d} (Note {note}, PA{col} x {row_pins[row]}){existing}")
                label = input("  Label (Enter to keep/skip): ").strip()
                if label:
                    mapping[idx] = label
                    print(f"  Saved: btn_idx={idx} -> {label}\n")
                else:
                    print("  Skipped.\n")
        except (KeyboardInterrupt, EOFError):
            print("\n\n=== Confirmed 6x4 Button Matrix Map ===")
            print("| Index | Note | Col | Row | Button |")
            print("| :---: | :---: | :--- | :--- | :--- |")
            for idx in sorted(mapping):
                col, row = divmod(idx, 4)
                print(f"| `{idx}` | `{36 + idx}` | `PA{col}` | `{row_pins[row]}` | **{mapping[idx]}** |")
        return 0

    return 0


if __name__ == "__main__":
    raise SystemExit(main())
