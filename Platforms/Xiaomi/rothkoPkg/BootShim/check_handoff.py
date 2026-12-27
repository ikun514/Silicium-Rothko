#!/usr/bin/env python3
"""Emulate the db63110 handoff through the first C instruction of SEC."""
import argparse
from pathlib import Path
import struct

from unicorn import Uc, UC_ARCH_ARM64, UC_MODE_ARM, UC_PROT_READ, UC_PROT_EXEC, UC_PROT_ALL
from unicorn.arm64_const import (UC_ARM64_REG_PC, UC_ARM64_REG_X0, UC_ARM64_REG_X1,
                                UC_ARM64_REG_X2, UC_ARM64_REG_X3, UC_ARM64_REG_SP)

BASE, FD, DT = 0x40000000, 0x40400000, 0x47C80000
SIZE, PAGE = 0x200000, 4096
SEC_ENTRY, SAVED_X0 = FD + 0x2404, FD + 0x8b8


def require(ok, message):
    if not ok:
        raise ValueError(message)


def vendor_tree(path):
    with path.open("rb") as f:
        h = f.read(2128)
        require(h[:8] == b"VNDRBOOT" and struct.unpack_from("<4I", h, 8)
                == (4, PAGE, BASE, 0x66f00000), "unexpected vendor layout")
        header, length, dtaddr = struct.unpack_from("<IIQ", h, 2096)
        require(header == len(h) and dtaddr == DT and 32 <= length <= 0x400000, "vendor DT")
        ramdisk = struct.unpack_from("<I", h, 24)[0]
        f.seek(PAGE + (ramdisk + PAGE - 1) // PAGE * PAGE)
        table = f.read(length)
    magic, total, header, stride, count, start = struct.unpack_from(">6I", table)
    require(magic == 0xd7b7ab1e and total == len(table) and header == stride == 32
            and count == 1 and start + stride <= total, "expected one base DTB")
    length, off = struct.unpack_from(">II", table, start)
    require(off >= start + stride and 40 <= length <= total - off, "DT entry bounds")
    dtb = table[off:off + length]
    require(struct.unpack_from(">II", dtb) == (0xd00dfeed, length), "DT header")
    return dtb


def run(cpu, begin, end, count):
    try:
        cpu.emu_start(begin, end, count=count)
    except Exception as exc:
        raise RuntimeError(f"emulation at {cpu.reg_read(UC_ARM64_REG_PC):#x}: {exc}") from exc
    require(cpu.reg_read(UC_ARM64_REG_PC) == end,
            f"stopped at {cpu.reg_read(UC_ARM64_REG_PC):#x}, expected {end:#x}")


def check(image, tree):
    require(len(image) == SIZE + PAGE and image[56:60] == b"ARMd"
            and struct.unpack_from("<3Q", image, 8) == (0, len(image), 10), "Image header")
    reject = image[:PAGE].index(bytes.fromhex("5f2003d5"))
    for case, load, addr in (("misplaced", FD, DT), ("unaligned", BASE, DT + 1),
                             ("below", BASE, FD), ("overrun", BASE, DT + 0x400000 - 40),
                             ("DT magic", BASE, DT), ("FV size", BASE, DT),
                             ("FV magic", BASE, DT), ("valid", BASE, DT)):
        cpu = Uc(UC_ARCH_ARM64, UC_MODE_ARM)
        cpu.mem_map(load, len(image), UC_PROT_READ | UC_PROT_EXEC)
        cpu.mem_write(load, image)
        cpu.mem_map(DT, 0x400000, UC_PROT_READ)
        cpu.mem_write(DT, tree)
        if case == "overrun":
            cpu.mem_write(addr, tree[:40])
        if case == "DT magic":
            cpu.mem_write(DT, bytes(4))
        if case in ("FV size", "FV magic"):
            cpu.mem_write(load + PAGE + (32 if case == "FV size" else 40), bytes(8))
        for reg in (UC_ARM64_REG_X1, UC_ARM64_REG_X2, UC_ARM64_REG_X3):
            cpu.reg_write(reg, 0xabcdef)
        cpu.reg_write(UC_ARM64_REG_X0, addr)
        if case != "valid":
            # No writable range is mapped. A premature store faults the test.
            run(cpu, load, load + reject, 128)
            continue
        cpu.mem_map(FD, SIZE, UC_PROT_ALL)
        run(cpu, BASE, FD, 4000000)
        require(cpu.mem_read(FD, SIZE) == image[PAGE:], "bad relocation")
        require([cpu.reg_read(reg) for reg in (UC_ARM64_REG_X0, UC_ARM64_REG_X1,
                UC_ARM64_REG_X2, UC_ARM64_REG_X3)] == [DT, 0, 0, 0], "handoff registers")
        print("Relocation and seven no-store rejections passed")
        cpu.mem_map(FD + SIZE, 0x40000, UC_PROT_ALL)
        cpu.mem_write(FD + SIZE, b"\xa5" * 0x40000)
        # Discard the translated stop block installed at the previous end PC.
        cpu.ctl_flush_tb()
        run(cpu, FD, SEC_ENTRY, 3000000)
        require(cpu.reg_read(UC_ARM64_REG_SP) == 0x40640000, "wrong SEC stack")
        require(not any(cpu.mem_read(FD + SIZE, 0x40000)), "stack not cleared")
        require(cpu.mem_read(SAVED_X0, 8) == struct.pack("<Q", DT), "lost DTB pointer")
        print(f"Reached SecEntry {SEC_ENTRY:#x} with saved DTB {DT:#x} and SP 0x40640000")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for arg in ("shim", "fd", "vendor_boot"):
        parser.add_argument(arg, type=Path)
    args = parser.parse_args()
    check(args.shim.read_bytes() + args.fd.read_bytes(), vendor_tree(args.vendor_boot))
