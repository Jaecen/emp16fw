#!/usr/bin/env python3
"""Read-only live peripheral register snapshot tool for EMP16 U6 (N32G452RBL7).

Uses the official NSING.N32G45x_DFP SVD inside the container to decode RCC clocks,
AFIO pin remaps, GPIOA-D pin modes/levels, and every enabled peripheral (USB,
USART/UART, SPI, I2C, TIM, ADC, DMA) without modifying target state.
"""

from __future__ import annotations

import glob
import sys
import xml.etree.ElementTree as ET
import zipfile

from pyocd.core.helpers import ConnectHelper

TARGET_NAME = "n32g452rbl7"


def load_svd() -> ET.Element:
    packs = glob.glob("/root/.local/share/cmsis-pack-manager/NSING/N32G45x_DFP/*.pack")
    if not packs:
        raise RuntimeError("NSING.N32G45x_DFP pack not found in container")
    with zipfile.ZipFile(packs[0]) as zf:
        return ET.fromstring(zf.read("svd/N32G452.svd"))


def parse_svd_peripherals(svd: ET.Element) -> dict[str, dict]:
    periphs: dict[str, dict] = {}
    for p in svd.findall(".//peripheral"):
        name = p.findtext("name")
        base = int(p.findtext("baseAddress"), 0)
        derived = p.attrib.get("derivedFrom")
        regs: dict[str, dict] = {}
        if derived and derived in periphs:
            regs = periphs[derived]["regs"]
        else:
            for r in p.findall("./registers/register"):
                rname = r.findtext("name")
                off = int(r.findtext("addressOffset"), 0)
                fields = []
                for f in r.findall("./fields/field"):
                    fields.append(
                        (
                            f.findtext("name"),
                            int(f.findtext("bitOffset"), 0),
                            int(f.findtext("bitWidth"), 0),
                        )
                    )
                regs[rname] = {"offset": off, "fields": fields}
        periphs[name] = {"base": base, "regs": regs}
    return periphs


def decode_fields(val: int, fields: list[tuple[str, int, int]], nonzero_only: bool = True) -> str:
    parts = []
    for fname, off, width in fields:
        fval = (val >> off) & ((1 << width) - 1)
        if not nonzero_only or fval != 0:
            if width == 1:
                parts.append(fname)
            else:
                parts.append(f"{fname}=0x{fval:X}")
    return ", ".join(parts) if parts else "(none)"


def decode_gpio_mode(cfg4: int, pod_bit: int) -> str:
    mode = cfg4 & 0x3
    cnf = (cfg4 >> 2) & 0x3
    if mode == 0:
        if cnf == 0:
            return "ANALOG"
        if cnf == 1:
            return "IN_FLOAT"
        if cnf == 2:
            return "IN_PU" if pod_bit else "IN_PD"
        return "IN_RESERVED"
    spd = {1: "10M", 2: "2M", 3: "50M"}[mode]
    kind = {0: "OUT_PP", 1: "OUT_OD", 2: "AF_PP", 3: "AF_OD"}[cnf]
    return f"{kind}({spd})"


def main() -> int:
    svd = load_svd()
    periphs = parse_svd_peripherals(svd)

    session = ConnectHelper.session_with_chosen_probe(
        blocking=False,
        options={
            "target_override": TARGET_NAME,
            "frequency": 1_000_000,
            "connect_mode": "attach",
            "reset_type": "sysresetreq",
        },
    )
    if session is None:
        print("ERROR: No debug probe found.", file=sys.stderr)
        return 1

    with session:
        t = session.target

        def r32(pname: str, rname: str) -> int:
            p = periphs[pname]
            return t.read32(p["base"] + p["regs"][rname]["offset"])

        print("=== RCC (Clock Tree & Enabled Peripherals) ===")
        for rname in ("RCC_CTRL", "RCC_CFG", "RCC_CFG2", "RCC_CFG3", "RCC_AHBPCLKEN", "RCC_APB2PCLKEN", "RCC_APB1PCLKEN"):
            v = r32("RCC", rname)
            dec = decode_fields(v, periphs["RCC"]["regs"][rname]["fields"])
            print(f"  {rname:15s} = 0x{v:08X}  [{dec}]")

        ahb_en = r32("RCC", "RCC_AHBPCLKEN")
        apb2_en = r32("RCC", "RCC_APB2PCLKEN")
        apb1_en = r32("RCC", "RCC_APB1PCLKEN")

        print("\n=== AFIO (Pin Remaps & EXTI) ===")
        for rname in ("AFIO_RMP_CFG", "AFIO_RMP_CFG3", "AFIO_RMP_CFG4", "AFIO_RMP_CFG5", "AFIO_EXTI_CFG1", "AFIO_EXTI_CFG2", "AFIO_EXTI_CFG3", "AFIO_EXTI_CFG4"):
            if rname in periphs["AFIO"]["regs"]:
                v = r32("AFIO", rname)
                dec = decode_fields(v, periphs["AFIO"]["regs"][rname]["fields"])
                print(f"  {rname:15s} = 0x{v:08X}  [{dec}]")

        print("\n=== GPIOA - GPIOD Pin Configurations ===")
        # LQFP-64 has PA0-15, PB0-15, PC0-15, PD0-2 (PD0/PD1 are OSC_IN/OUT unless remapped)
        port_pins = [("GPIOA", 16), ("GPIOB", 16), ("GPIOC", 16), ("GPIOD", 3)]
        for pname, count in port_pins:
            pl = r32(pname, "GPIOx_PL_CFG")
            ph = r32(pname, "GPIOx_PH_CFG")
            pid = r32(pname, "GPIOx_PID")
            pod = r32(pname, "GPIOx_POD")
            print(f"  {pname}: PL=0x{pl:08X} PH=0x{ph:08X} PID=0x{pid:04X} POD=0x{pod:04X}")
            for pin in range(count):
                cfg4 = ((pl if pin < 8 else ph) >> ((pin % 8) * 4)) & 0xF
                in_bit = (pid >> pin) & 1
                out_bit = (pod >> pin) & 1
                mode = decode_gpio_mode(cfg4, out_bit)
                # Print non-default or all pins compactly
                print(f"    P{pname[-1]}{pin:<2d}: {mode:12s}  IN={in_bit}  OUT={out_bit}")

        print("\n=== USB Peripheral (0x40005C00) ===")
        usb_clk = bool((apb1_en >> 23) & 1)
        print(f"  APB1 USBEN = {int(usb_clk)}")
        if usb_clk:
            for rname in ("USB_CTRL", "USB_STS", "USB_FN", "USB_ADDR", "USB_BUFTAB", "USB_EP0", "USB_EP1", "USB_EP2", "USB_EP3", "USB_EP4", "USB_EP5", "USB_EP6", "USB_EP7"):
                v = r32("USB", rname)
                if rname.startswith("USB_EP") and v == 0:
                    continue
                print(f"  {rname:12s} = 0x{v:08X}")

        print("\n=== USART / UART Peripherals ===")
        uarts = [
            ("USART1", (apb2_en >> 14) & 1),
            ("USART2", (apb1_en >> 17) & 1),
            ("USART3", (apb1_en >> 18) & 1),
            ("UART4", (apb1_en >> 19) & 1),
            ("UART5", (apb1_en >> 20) & 1),
            ("UART6", (apb2_en >> 17) & 1),
            ("UART7", (apb2_en >> 18) & 1),
        ]
        for uname, en in uarts:
            if not en:
                continue
            ctrl1 = r32(uname, "USART_CTRL1")
            ctrl2 = r32(uname, "USART_CTRL2")
            ctrl3 = r32(uname, "USART_CTRL3")
            brcf = r32(uname, "USART_BRCF")
            sts = r32(uname, "USART_STS")
            print(f"  {uname:7s}: CTRL1=0x{ctrl1:04X} CTRL2=0x{ctrl2:04X} CTRL3=0x{ctrl3:04X} BRCF=0x{brcf:04X} STS=0x{sts:04X}")

        print("\n=== SPI Peripherals ===")
        spis = [
            ("SPI1", (apb2_en >> 12) & 1),
            ("SPI2", (apb1_en >> 14) & 1),
            ("SPI3", (apb1_en >> 15) & 1),
        ]
        for sname, en in spis:
            if not en:
                continue
            c1 = r32(sname, "SPI_CTRL1")
            c2 = r32(sname, "SPI_CTRL2")
            st = r32(sname, "SPI_STS")
            print(f"  {sname:5s}: CTRL1=0x{c1:04X} CTRL2=0x{c2:04X} STS=0x{st:04X}")

        print("\n=== I2C Peripherals ===")
        i2cs = [
            ("I2C1", (apb1_en >> 21) & 1),
            ("I2C2", (apb1_en >> 22) & 1),
            ("I2C3", (apb2_en >> 19) & 1),
            ("I2C4", (apb2_en >> 20) & 1),
        ]
        for iname, en in i2cs:
            if not en:
                continue
            c1 = r32(iname, "I2C_CTRL1")
            c2 = r32(iname, "I2C_CTRL2")
            clk = r32(iname, "I2C_CLKCTRL")
            s1 = r32(iname, "I2C_STS1")
            s2 = r32(iname, "I2C_STS2")
            print(f"  {iname:5s}: CTRL1=0x{c1:04X} CTRL2=0x{c2:04X} CLKCTRL=0x{clk:04X} STS1=0x{s1:04X} STS2=0x{s2:04X}")

        print("\n=== TIM Peripherals ===")
        tims = [
            ("TIM1", (apb2_en >> 11) & 1),
            ("TIM8", (apb2_en >> 13) & 1),
            ("TIM2", (apb1_en >> 0) & 1),
            ("TIM3", (apb1_en >> 1) & 1),
            ("TIM4", (apb1_en >> 2) & 1),
            ("TIM5", (apb1_en >> 3) & 1),
            ("TIM6", (apb1_en >> 4) & 1),
            ("TIM7", (apb1_en >> 5) & 1),
        ]
        for tname, en in tims:
            if not en:
                continue
            c1 = r32(tname, "TIMx_CTRL1")
            psc = r32(tname, "TIMx_PSC")
            ar = r32(tname, "TIMx_AR")
            dint = r32(tname, "TIMx_DINTEN")
            extra = ""
            if tname not in ("TIM6", "TIM7"):
                ccen = r32(tname, "TIMx_CCEN")
                ccm1 = r32(tname, "TIMx_CCMOD1")
                ccm2 = r32(tname, "TIMx_CCMOD2")
                cc1 = r32(tname, "TIMx_CCDAT1")
                cc2 = r32(tname, "TIMx_CCDAT2")
                cc3 = r32(tname, "TIMx_CCDAT3")
                cc4 = r32(tname, "TIMx_CCDAT4")
                extra = f" CCEN=0x{ccen:04X} CCM1=0x{ccm1:04X} CCM2=0x{ccm2:04X} CC=[{cc1},{cc2},{cc3},{cc4}]"
            print(f"  {tname:5s}: CTRL1=0x{c1:04X} PSC={psc} AR={ar} DINTEN=0x{dint:04X}{extra}")

        print("\n=== ADC Peripherals ===")
        adcs = [
            ("ADC1", (ahb_en >> 12) & 1),
            ("ADC2", (ahb_en >> 13) & 1),
        ]
        for aname, en in adcs:
            if not en:
                continue
            c1 = r32(aname, "ADC_CTRL1")
            c2 = r32(aname, "ADC_CTRL2")
            rseq1 = r32(aname, "ADC_RSEQ1")
            rseq2 = r32(aname, "ADC_RSEQ2")
            rseq3 = r32(aname, "ADC_RSEQ3")
            jseq = r32(aname, "ADC_JSEQ")
            nch = ((rseq1 >> 20) & 0xF) + 1
            # Extract regular sequence channels
            seq = []
            for idx in range(nch):
                if idx < 6:
                    ch = (rseq3 >> (idx * 5)) & 0x1F
                elif idx < 12:
                    ch = (rseq2 >> ((idx - 6) * 5)) & 0x1F
                else:
                    ch = (rseq1 >> ((idx - 12) * 5)) & 0x1F
                seq.append(ch)
            print(f"  {aname:5s}: CTRL1=0x{c1:08X} CTRL2=0x{c2:08X} RSEQ_LEN={nch} CHANNELS={seq} JSEQ=0x{jseq:08X}")

        print("\n=== DMA Peripherals ===")
        dmas = [("DMA1", (ahb_en >> 0) & 1), ("DMA2", (ahb_en >> 1) & 1)]
        for dname, en in dmas:
            if not en:
                continue
            chmapen = r32(dname, "DMA_CHMAPEN")
            print(f"  {dname} (CHMAPEN=0x{chmapen:08X}):")
            for ch in range(1, 9):
                cfg = r32(dname, f"DMA_CHCFG{ch}")
                num = r32(dname, f"DMA_TXNUM{ch}")
                pa = r32(dname, f"DMA_PADDR{ch}")
                ma = r32(dname, f"DMA_MADDR{ch}")
                sel = r32(dname, f"DMA_CHSEL{ch}")
                if cfg or pa or ma:
                    print(f"    CH{ch}: CFG=0x{cfg:08X} NUM={num} PADDR=0x{pa:08X} MADDR=0x{ma:08X} CHSEL=0x{sel:08X}")

        print("\n=== EXTI ===")
        for rname in ("EXTI_IMASK", "EXTI_EMASK", "EXTI_RT_CFG", "EXTI_FT_CFG"):
            if rname in periphs["EXTI"]["regs"]:
                v = r32("EXTI", rname)
                print(f"  {rname:12s} = 0x{v:08X}")

    return 0


if __name__ == "__main__":
    raise SystemExit(main())
