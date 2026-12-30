# Rothko UEFI Platform

## K70U iPhone build branch

Experimental firmware for [K70U-UniXNU-Port](https://github.com/ikun514/K70U-UniXNU-Port).
Use sibling checkout `../UniXNU` at UniXNU/UniXNU revision
`988d8affbe863b62a4101cef5164b8acfd1e555e` with `drivers/DarwinBoot` at
`e27fa7b0708023282b7bc9850e2b913efe96b51c`. The device repository holds
the iPhone profile separately. This target omits the UFS stack and the
24 GiB high memory extension. The older upstream notes below describe
a different configuration.

Do not flash this build. Only test the read-only slice driver in isolation.
Real initrd bounds, memory reservations and framebuffer placement are unknown.
The DEBUG path can write to fixed pstore and display addresses. The
RELEASE target omits those early debug hooks and requires a live display
handoff and a validated scanout. It still uses the assumed stack, heap and
other memory regions. Never write or erase LK on either slot, directly
or indirectly.

### RELEASE firmware build

Tested at `db6311053464bbd1dbbfe313ce7b8d14eb68eed7` on Ubuntu 24.04
with Clang 18.1.3 and Python 3.12.3. Use sibling checkouts as specified
above. Initialize the DarwinBoot submodule in the core checkout first.
Run these commands from the firmware checkout. A full Mono installation
provides the assemblies needed by the packaged NuGet client.

```sh
sudo apt-get install -y git ca-certificates build-essential clang llvm lld uuid-dev nasm \
  gcc-aarch64-linux-gnu python3-venv python3-pip gettext acpica-tools unzip curl mono-devel
git submodule update --init --jobs=6
python3 -m venv ../venv
. ../venv/bin/activate
pip install -r pip-requirements.txt
dev=Platforms/Xiaomi/rothkoPkg/DeviceBuild.py
python3 "$dev" --update
python3 "$dev" --setup
export CLANGDWARF_BIN=/usr/bin/
python3 "$dev" TARGET=RELEASE ENABLE_SECUREBOOT=0 FD_BASE=0x40400000 \
  FD_SIZE=0x200000 FD_BLOCKS=0x200 DEVICE_MODEL=0 DISABLE_DEBUG_MACRO_CHECK=TRUE
```

The build emitted `Build/rothkoPkg/RELEASE_CLANGDWARF/FV/SILICIUM_UEFI.fd`
(2,097,152 bytes). Image validation covered 54 modules. The build report
listed DiskIoDxe, PartitionDxe, Fat, UniXNUDxe, RothkoRamDiskDxe, DarwinBoot
and UniXNU. It omitted MtkUfsDxe, UFS pass-through, SCSI and RothkoHighMemDxe.
SEC used MDEPKG_NDEBUG and null debug/serial libraries. The compressed
volume occupied 0x55420 bytes. This build excludes the Android boot
container, user firmware, kernel prelink and an actual device boot.

### Isolated build with Zig 0.13

From the firmware repository root with Mu_Basecore at the recorded gitlink

```sh
d=Platforms/Xiaomi/rothkoPkg/Drivers/RothkoRamDiskDxe
inc="-IMu_Basecore/MdePkg/Include -IMu_Basecore/MdePkg/Include/AArch64 -ISilicon/Silicium/SiliciumPkg/Include"
zig cc -target aarch64-freestanding-none -ffreestanding -fshort-wchar \
  -fno-stack-protector -fno-builtin -D__EDKII__ -DMDEPKG_NDEBUG \
  -Wall -Werror -Oz $inc -c "$d/RothkoRamDiskDxe.c" -o /tmp/rothko.o
zig cc -target aarch64-linux-musl -static -fno-lto -fshort-wchar \
  -DMDEPKG_NDEBUG -Wall -Werror -O2 -s $inc "$d/Test/AndroidHarness.c" \
  -o /tmp/rothko-dxe-check
```

Run the second program under Android with a single argument pointing to
the local 40 MiB K70UTEST fixture. It wraps the volume in dummy bytes,
supplies synthetic HOB, FDT and boot services and invokes the actual entry
and Block I/O callbacks. The K70U process found 81,920 sectors at offset
55,688,480 and rejected ambiguous, truncated and out-of-range input and writes.
This does not establish real firmware dispatch or an XNU boot.

### Optional FAT12 menu fixture

UniXNU 988d8af supports a built-in menu without a volume. To test the
external configuration path separately, generate K70U-M01-v1.menu.fat
with scripts/entry/menu_volume.py in the device repository. The driver
accepts a single K70UMENU FAT12 fixture with the specified geometry or
the previous K70UTEST FAT32 fixture. Mixing both is ambiguous.

The Android harness takes the FAT12 file followed by the literal argument
`menu`. The real driver in the AArch64 test process located 2,048 sectors
at synthetic offset 41,094,836, using the observed B normal fragment length.
Truncation, duplicate volumes, invalid reads and writes were rejected.
The freestanding driver also compiled. This is separate from the full FD
build and does not prove FDT placement, firmware dispatch or menu rendering.

### Sparse fileset volume

The extended Image still occupies 120 MiB. In the existing reserved
96 MiB slot the driver also accepts K70USP01, a read-only 112 MiB FAT32.
The 64 KiB header contains the 8-byte tag, little-endian 32-bit logical
size and page size (4096), then 28672 little-endian 16-bit page numbers.
Zero represents an all-zero page. Other entries must be consecutive from
page 16 within the physical slot. The first 512 pages are mandatory and
contain the boot sector and root directory. No memory map changes, UFS
requests or new firmware protocols are required.

Pass the packed slot, fileset shim and the word sparse to AndroidHarness.
It checks header, index and VBR rejection, a read crossing into a hole,
the last sector and write refusal. Retain the original fileset argument
for a dense 96 MiB disk.

## Upstream notes


Device platform for the Xiaomi Redmi K70 Ultra (`rothko`, MT6989).

`DeviceBuild.py` exposes this package to `stuart` and adds the sibling
`UniXNU/package` directory to the EDK II package search path. The platform
uses reviewed MT6989 paths; inactive inherited constants do not establish
support for their original hardware targets.

## Platform components

- `UniXNUComponents.dsc.inc` and `UniXNUComponents.fdf.inc` register the
  UniXNU application, registrar and initrd block driver.
- `rothko.dsc` and `rothko.fdf` build the 2 MiB firmware volume at
  `0x40400000`.
- `Drivers/RothkoDisplayDxe` publishes the board display and the active CMD
  framebuffer path.
- `Drivers/RothkoHighMemDxe` publishes the MT6989 high-memory ranges.
- `Drivers/RothkoWatchdogDxe` handles the board watchdog.
- `Drivers/MtkUfsDxe` provides the bounded MT6989 UFS transport.
- `Library/MemoryMapLib` maps the live LK mblock free extents while excluding
  UEFI, BootShim, DTB and initrd ranges.
- `Library/KeypadDeviceLib` and `Library/GpioImplLib` provide the three-key
  physical input route.

## UFS policy

The current UFS interfaces have several write restrictions:

- the device refclk property is preserved;
- the device-reset and refclk SMC paths are disabled;
- PHY power-on programming is skipped before any MMIO write;
- the UFS Device Config protocol is not published to applications;
- the retained filter rejects FORMAT UNIT, WRITE(6/10/12/16), WRITE BUFFER,
  UNMAP and SECURITY PROTOCOL OUT; other opcodes are still forwarded;
- the published Block I/O interface is marked read-only.

The filter is not a complete write prohibition: WRITE SAME, for example, is
not rejected at this boundary. PreHce still sends RTFF SMC BIT9 off/on and
changes host HCI/options and link state despite the separate PHY/reset/refclk
switches. No same-run evidence establishes those paths caused BROM.

The unx18 FD build passed offline. That build does not qualify later source
edits. UFS command completion, DMA behavior, complete storage-command policy
and a post-BROM hardware run remain open.

## Device assumptions

The memory map and FD placement come from the OS3.0.303 FDT and live LK mblock
snapshot used during K70U bring-up. Re-capture and compare those inputs before
using this platform with another LK or Android release.

The v4 vendor-ramdisk prefix is measured as `0x02719743`. The initrd size PCD
must match the sector-aligned FAT image used by the matching device build.
Never expose the vendor ramdisk table or its envelope as a filesystem.

## Build entry point

```sh
python3 Platforms/Xiaomi/rothkoPkg/DeviceBuild.py \
  TARGET=DEBUG \
  ENABLE_SECUREBOOT=0 \
  FD_BASE=0x40400000 \
  FD_SIZE=0x200000 \
  FD_BLOCKS=0x200 \
  DEVICE_MODEL=0 \
  DISABLE_DEBUG_MACRO_CHECK=TRUE
```

See the repository root README for submodule setup, the matching
`UniXNU-rothko` package layout and the current verification boundary.

### F46bx opt-in high window (12 GiB test unit)

The read-only volume driver exposes a private callback. Only the matching
loader invokes it after the inputs are read. Apply the board overlay once
to the clean DarwinBoot gitlink above from the firmware checkout before
the RELEASE build.

```sh
git -C ../UniXNU/drivers/DarwinBoot apply "$PWD/Platforms/Xiaomi/rothkoPkg/DarwinBoot-window.patch"
```

The normal contiguous request keeps the old path. For a span, require
window-auto=0, floor 0x144000000, size 0x1e4000000, three exclusion slots
and an adjacent blank 40-byte rothko-map. Its five little-endian u64s
carry the original largest run base and length, largest aligned capacity,
selected base and span. Only the final exclusion table after EBS describes
holes. The 12 GiB FDT must have an empty reserve map, the expected memory
node and DRAMC reservation, and no assigned reserved-memory overlap.
Only two independently checked GCD gaps become WB system RAM.
Require the live LK mblock_info free list to cover [0x144000000,0x1be000000)
on rank 0 and [0x1c2000000,0x32a000000) on rank 1. Check alloc-ranges
for dynamic reservations too. The 7744 MiB window ends at or below 0x32a000000.
Reject any EBS map except a single 64 MiB hole at 0x1be000000.
F46bx targets 7680 MiB usable on this 12 GiB unit. The lower edge is
64 MiB above the highest observed dynamic pool limit (0x140000000).
The upper limit is below the first nested reservation (0x32d310000).
Recheck /proc/iomem and LK properties before using this profile.
F46bu verified 4096 MiB under XNU using 13bc5be. Use aa80428 for the
6208 MiB span and ae66897 for 2816 MiB. Verify the
final EFISPAN, EFIHOLE and MEMORY records on the target. Keep e759131
for payloads that request the prior 2560 MiB profile.
The 24 GiB RothkoHighMemDxe remains omitted. Do not use other capacities or
enable outside-window adoption with this profile.

On the matched board only, short W records in the existing pmsg buffer
identify protocol dispatch (P), mblock coverage (M), FDT reservations (F),
GCD preflight and mapping attempts (1/2), publication (G), head allocation
(A), exclusion validation (D), exit from boot services (E) and transfer
to the entry stub (X). A mark precedes the indicated operation for P, 1,
2 and X. No mark is appended after an XNU start, to a wrapped log or
when more than 4096 bytes are already present.

#### Checking a RELEASE build

Use a clean RELEASE_CLANGDWARF output directory when switching window
profiles. Two incremental builds retained the previous RothkoRamDiskDxe
even though DarwinBoot changed. The FD name alone cannot establish which
publisher was linked. The port repository's scripts/entry/check_window_image.py
checks the LZMA section, each driver FFS GUID, the shared protocol GUID
and the publisher's mblock_info marker for the 4160, 6208 and 7744 MiB profiles.

From this board directory, run the following on a little-endian host.

```sh
python3 Drivers/RothkoRamDiskDxe/Test/test_window.py clang
```

The fixture runs PublishBanks from RothkoWindow.h against synthetic LK
properties and mocked EFI services. It verifies both GCD checks precede
any mapping, the WB mapping precedes publication, and short, overlapping,
wrong-rank or wrapping extents fail before memory is published. It cannot
test page table construction or the final map at ExitBootServices.
