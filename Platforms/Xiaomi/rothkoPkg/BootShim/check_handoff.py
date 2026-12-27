#!/usr/bin/env python3
"""Emulate the shim and RELEASE FD through the first GIC read. No FAT or MMIO model."""
import argparse
from pathlib import Path
import struct
from uuid import UUID

from unicorn import UC_ERR_READ_UNMAPPED, UC_HOOK_MEM_INVALID, UC_MEM_READ_UNMAPPED, UcError
from unicorn.arm64_const import UC_CPU_ARM64_MAX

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


def reach_gic(cpu):
    # Allow the 16 MiB heap used for SEC page tables, FV decompression and DXE.
    # Stop before the first unmodelled MMIO access. Supply no hardware values.
    heap = 0x40680000
    cpu.mem_map(heap, 0x1000000)
    faults = []

    def fault(cpu, access, address, size, value, user):
        faults.append((access, address, size))
        return False

    cpu.hook_add(UC_HOOK_MEM_INVALID, fault)
    cpu.ctl_flush_tb()
    try:
        cpu.emu_start(SEC_ENTRY, 0xffffffff, timeout=15000000, count=100000000)
    except UcError as error:
        if error.errno != UC_ERR_READ_UNMAPPED:
            raise
    require(faults == [(UC_MEM_READ_UNMAPPED, 0x0c400004, 4)], f"unexpected faults {faults}")
    require(cpu.cpr_read(3, 0, 1, 0, 0) & 1, "EL1 MMU not active")
    pc = cpu.reg_read(UC_ARM64_REG_PC)
    # Find the relocated driver and confirm this PC falls within its PE image.
    require(heap <= pc < heap + 0x1000000, "PC outside DXE heap")
    for base in range(pc & ~4095, heap - 1, -4096):
        if cpu.mem_read(base, 2) != b"MZ":
            continue
        pe = base + int.from_bytes(cpu.mem_read(base + 60, 4), "little")
        require(base <= pe <= base + 0x1000 and cpu.mem_read(pe, 6) == b"PE\0\0d\xaa",
                "unexpected AArch64 PE")
        size = int.from_bytes(cpu.mem_read(pe + 24 + 56, 4), "little")
        require(pc < base + size <= heap + 0x1000000 and
                b"ArmGicDxe.dll" in cpu.mem_read(base, size), "fault outside ArmGicDxe")
        break
    else:
        raise ValueError("no loaded PE image")
    # Walk the original firmware HOB list. A literal GUID in code is insufficient.
    entry = UUID("daee82e6-8090-4e72-bfb9-78c13cd4e359").bytes_le
    ptr = heap
    for _ in range(4096):
        kind, length = struct.unpack("<HH", cpu.mem_read(ptr, 4))
        if kind == 0xffff:
            break
        require(length >= 8 and length % 8 == 0 and ptr + length <= heap + 0x1000000, "bad HOB")
        if kind == 4 and length == 32 and cpu.mem_read(ptr + 8, 16) == entry:
            require(cpu.mem_read(ptr + 24, 8) == struct.pack("<Q", DT), "bad DTB HOB")
            print(f"DTB HOB at {ptr:#x}, MMU active, ArmGicDxe at {pc:#x} read GICD_TYPER")
            return
        ptr += length
    raise ValueError("missing entry argument HOB")


def check(image, tree):
    # Only shim+FD execute in this test. The extended Image's volume is
    # outside the emulated heap, and DXE never reaches the disk driver here.
    extent = len(image)
    if image[4080:4088] == b"K70UFAT1":
        offset, size = struct.unpack_from("<II", image, 4088)
        require((offset, size) == (24 << 20, 96 << 20), "bad extended Image bounds")
        extent = offset + size
        require(BASE + extent <= DT, "extended Image overlaps the live DTB")
        print("Extended Image header checked. FAT tail not emulated.")
    require(len(image) == SIZE + PAGE and image[56:60] == b"ARMd"
            and struct.unpack_from("<3Q", image, 8) == (0, extent, 10), "Image header")
    reject = image[:PAGE].index(bytes.fromhex("5f2003d5"))
    for case, load, addr in (("misplaced", FD, DT), ("unaligned", BASE, DT + 1),
                             ("below", BASE, FD), ("overrun", BASE, DT + 0x400000 - 40),
                             ("DT magic", BASE, DT), ("FV size", BASE, DT),
                             ("FV magic", BASE, DT), ("valid", BASE, DT)):
        cpu = Uc(UC_ARCH_ARM64, UC_MODE_ARM)
        cpu.ctl_set_cpu_model(UC_CPU_ARM64_MAX)
        # AArch64 non-secure EL1 handoff. Default zero RW bits select the wrong
        # translation regime when the firmware enables the MMU.
        cpu.cpr_write(3, 6, 1, 1, 0, 0x401)       # SCR_EL3.RW | NS
        cpu.cpr_write(3, 4, 1, 1, 0, 0x80000000)  # HCR_EL2.RW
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
        reach_gic(cpu)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for arg in ("shim", "fd", "vendor_boot"):
        parser.add_argument(arg, type=Path)
    args = parser.parse_args()
    check(args.shim.read_bytes() + args.fd.read_bytes(), vendor_tree(args.vendor_boot))
