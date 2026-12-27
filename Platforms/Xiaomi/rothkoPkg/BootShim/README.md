# K70U offline Image handoff

Build these inputs separately from the firmware FD. The original shared
BootShim uses the absolute FD base as the Linux Image text offset. The
[arm64 boot protocol](https://docs.kernel.org/arch/arm64/booting.html)
defines an offset from an aligned base. The matched local kernel has zero
offset and flags 0xa. Its v4 vendor header specifies kernel 0x40000000,
ramdisk 0x66f00000 and DTB 0x47c80000.

From this directory with Zig 0.13, Python 3 and Unicorn 2.1.4

```sh
zig cc -target aarch64-freestanding-none -c RothkoImage.S -o /tmp/shim.o
zig objcopy -O binary /tmp/shim.o /tmp/shim.bin
python check_handoff.py /tmp/shim.bin "$FD" "$VENDOR_BOOT"
```

Use the db63110 RELEASE FD for this test. The simulator checks the
first C instruction of SecEntry at 0x40402404. Its symbol and saved x0
locations are build-specific. The test uses the base DTB extracted in memory,
with no bootloader changes. No write permission exists in the emulator
until the successful copy test. Seven invalid inputs must reach the reject
loop without stores. A valid input copies the FD, preserves the DTB pointer
and enters SEC with a cleared 256 KiB stack ending at 0x40640000.

The next stage supplies an emulated AArch64 non-secure EL1 environment,
including the RW bits of SCR_EL3 and HCR_EL2. Zero defaults caused an
instruction fetch exception at 0x40401b68 when the EL1 MMU came online.
With the corrected register state and a 16 MiB DXE heap, the unmodified FD
created an entry-argument HOB at 0x40681688 and reached ArmGicDxe, PC
0x40aeadbc. The test identifies the relocated PE in memory and checks the
first unmapped access is a 32-bit read of GICD_TYPER at 0x0c400004. It
does not model the interrupt controller, dispatch all drivers or run XNU.

The shim accepts only the reviewed source address and checks the DTB and
FV headers. It cannot establish that the FD, stack or DXE heap ranges are
free in a live memory map. Rejection parks the CPU. This is an offline
experiment. Do not flash this image or modify LK.
