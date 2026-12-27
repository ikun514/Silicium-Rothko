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

Use the db63110 RELEASE FD for this test. The simulator stops before the
first C instruction of SecEntry at 0x40402404. Its symbol and saved x0
locations are build-specific. The test uses the base DTB extracted in memory,
with no bootloader changes. No write permission exists in the emulator
until the successful copy test. Seven invalid inputs must reach the reject
loop without stores. A valid input copies the FD, preserves the DTB pointer
and enters SEC with a cleared 256 KiB stack ending at 0x40640000.

The shim accepts only the reviewed source address and checks the DTB and
FV headers. It cannot establish that the FD, stack or DXE heap ranges are
free in a live memory map. Rejection parks the CPU. This is an offline
experiment. Do not flash this image or modify LK.
