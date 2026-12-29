// SPDX-License-Identifier: BSD-2-Clause-Patent
// Publish the extended Image volume or a bounded slice of the FDT initrd.
#include <PiDxe.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/DebugLib.h>
#include <Library/FdtLib.h>
#include <Library/HobLib.h>
#include <Library/MemoryMapHelperLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Protocol/BlockIo.h>
#include <Protocol/DevicePath.h>
#include "RothkoWindow.h"
#include "RothkoSlice.h"
#include "RothkoSparse.h"

extern EFI_GUID gSiliciumEntryArgHobGuid;

STATIC CONST UINT8         *mBase;
STATIC UINTN               mLength;
STATIC BOOLEAN             mSparse;
STATIC EFI_BLOCK_IO_MEDIA  mMedia;

#pragma pack(1)
STATIC struct {
  VENDOR_DEVICE_PATH        Vendor;
  EFI_DEVICE_PATH_PROTOCOL  End;
} mPath = {
  {
    { HARDWARE_DEVICE_PATH, HW_VENDOR_DP, { sizeof (VENDOR_DEVICE_PATH), 0 } },
    { 0x6a7d1858, 0x4063, 0x476d, { 0xab, 0x22, 0xc6, 0xc3, 0x23, 0x24, 0x71, 0x37 } }
  },
  { END_DEVICE_PATH_TYPE, END_ENTIRE_DEVICE_PATH_SUBTYPE, { sizeof (EFI_DEVICE_PATH_PROTOCOL), 0 } }
};
#pragma pack()

STATIC EFI_STATUS EFIAPI
Reset (EFI_BLOCK_IO_PROTOCOL *This, BOOLEAN Extended)
{
  return EFI_SUCCESS;
}

STATIC EFI_STATUS EFIAPI
Read (EFI_BLOCK_IO_PROTOCOL *This, UINT32 Media, EFI_LBA Lba, UINTN Bytes, VOID *Buffer)
{
  UINTN Offset;
  if (Media != mMedia.MediaId) {
    return EFI_MEDIA_CHANGED;
  }
  if (Bytes % ROTHKO_SECTOR) {
    return EFI_BAD_BUFFER_SIZE;
  }
  if ((Buffer == NULL) || !RothkoReadRange (mLength, Lba, Bytes, &Offset)) {
    return EFI_INVALID_PARAMETER;
  }
  if (mSparse) {
    return RothkoSparseRead (mBase, Offset, Bytes, Buffer) ? EFI_SUCCESS : EFI_DEVICE_ERROR;
  }
  CopyMem (Buffer, mBase + Offset, Bytes);
  return EFI_SUCCESS;
}

STATIC EFI_STATUS EFIAPI
Write (EFI_BLOCK_IO_PROTOCOL *This, UINT32 Media, EFI_LBA Lba, UINTN Bytes, VOID *Buffer)
{
  return EFI_WRITE_PROTECTED;
}

STATIC EFI_STATUS EFIAPI
Flush (EFI_BLOCK_IO_PROTOCOL *This)
{
  return EFI_SUCCESS;
}

STATIC EFI_BLOCK_IO_PROTOCOL mIo = {
  EFI_BLOCK_IO_PROTOCOL_REVISION, &mMedia, Reset, Read, Write, Flush
};

STATIC BOOLEAN
ReadAddress (CONST VOID *Fdt, INT32 Chosen, CONST CHAR8 *Name, UINT64 *Address)
{
  INT32 Size;
  CONST VOID *Data = FdtGetProp (Fdt, Chosen, Name, &Size);
  if (Data == NULL) {
    return FALSE;
  }
  if (Size == 4) {
    *Address = Fdt32ToCpu (ReadUnaligned32 (Data));
  } else if (Size == 8) {
    *Address = Fdt64ToCpu (ReadUnaligned64 (Data));
  } else {
    return FALSE;
  }
  return TRUE;
}

EFI_STATUS EFIAPI
RothkoRamDiskEntry (IN EFI_HANDLE ImageHandle, IN EFI_SYSTEM_TABLE *SystemTable)
{
  EFI_MEMORY_REGION_DESCRIPTOR Dtb, Initrd, Source, Fat;
  EFI_HOB_GUID_TYPE *Hob;
  EFI_HANDLE Handle = NULL;
  UINT64 Address, Start, End;
  UINTN Offset, Total;
  INT32 Chosen;
  CONST UINT8 *Fdt;

  Hob = GetFirstGuidHob (&gSiliciumEntryArgHobGuid);
  if ((Hob == NULL) || (GET_GUID_HOB_DATA_SIZE (Hob) < sizeof (UINT64)) ||
      EFI_ERROR (LocateMemoryRegionByName ("LK DTB", &Dtb)) ||
      EFI_ERROR (LocateMemoryRegionByName ("Incoming Initrd", &Initrd)) ||
      (Dtb.MemoryType != EfiReservedMemoryType) || (Initrd.MemoryType != EfiReservedMemoryType)) {
    return EFI_NOT_FOUND;
  }
  Address = ReadUnaligned64 ((CONST UINT64 *)GET_GUID_HOB_DATA (Hob));
  if ((Address == 0) || (Address & 7) ||
      !RothkoContains (Dtb.Address, Dtb.Length, Address, 40)) {
    return EFI_COMPROMISED_DATA;
  }
  Fdt = (CONST UINT8 *)(UINTN)Address;
  Total = Fdt32ToCpu (ReadUnaligned32 ((CONST UINT32 *)(Fdt + 4)));
  if ((Total < 40) || !RothkoContains (Dtb.Address, Dtb.Length, Address, Total) ||
      (FdtCheckHeader (Fdt) != 0)) {
    return EFI_COMPROMISED_DATA;
  }
  Chosen = FdtPathOffset (Fdt, "/chosen");
  if ((Chosen < 0) || !ReadAddress (Fdt, Chosen, "linux,initrd-start", &Start) ||
      !ReadAddress (Fdt, Chosen, "linux,initrd-end", &End) || (Start >= End) ||
      !RothkoContains (Initrd.Address, Initrd.Length, Start, End - Start) ||
      ((Start < Address + Total) && (Address < End))) {
    return EFI_COMPROMISED_DATA;
  }
  if (!EFI_ERROR (LocateMemoryRegionByName ("BootShim Source", &Source)) &&
      (Source.Address == 0x40000000) && (Source.Length >= 4096) &&
      (ReadUnaligned64 ((CONST UINT64 *)(UINTN)(Source.Address + 16)) == 0x07800000)) {
    CONST UINT8 *Tag = (CONST UINT8 *)(UINTN)(Source.Address + 4080);
    if ((CompareMem (Tag, "K70UFAT1", 8) != 0) ||
        (Le32 (Tag + 8) != 0x01800000) || (Le32 (Tag + 12) != 0x06000000) ||
        EFI_ERROR (LocateMemoryRegionByName ("Fileset FAT", &Fat)) ||
        (Fat.MemoryType != EfiReservedMemoryType) || (Fat.Address != 0x41800000) ||
        (Fat.Length != 0x06000000) || (Fat.Address + Fat.Length > Dtb.Address) ||
        (Fat.Address + Fat.Length > Start)) {
      return EFI_COMPROMISED_DATA;
    }
    mBase = (CONST UINT8 *)(UINTN)Fat.Address;
    mSparse = CompareMem (mBase, "K70USP01", 8) == 0;
    if (mSparse) {
      if (!RothkoSparseValid (mBase, Fat.Length)) {
        return EFI_COMPROMISED_DATA;
      }
      mLength = SPARSE_LOGICAL;
    } else {
      mLength = RothkoVolumeSize (mBase, Fat.Length);
      if (mLength != Fat.Length) {
        return EFI_COMPROMISED_DATA;
      }
    }
    Offset = Fat.Address - Source.Address;
  } else {
    mSparse = FALSE;
    if (!RothkoFindSlice ((CONST UINT8 *)(UINTN)Start, (UINTN)(End - Start), &Offset, &mLength)) {
      DEBUG ((DEBUG_ERROR, "ROTHKO: no unique K70U lab volume in initrd\n"));
      return EFI_NOT_FOUND;
    }
    mBase = (CONST UINT8 *)(UINTN)(Start + Offset);
  }
  mLiveFdt = Fdt;
  mMedia.MediaId = 1;
  mMedia.MediaPresent = TRUE;
  mMedia.ReadOnly = TRUE;
  mMedia.BlockSize = ROTHKO_SECTOR;
  mMedia.IoAlign = 1;
  mMedia.LastBlock = mLength / ROTHKO_SECTOR - 1;
  DEBUG ((DEBUG_INFO, "ROTHKO: read-only FAT at +0x%lx, bytes 0x%lx\n", Offset, mLength));
  return gBS->InstallMultipleProtocolInterfaces (
                &Handle, &gEfiDevicePathProtocolGuid, &mPath, &gEfiBlockIoProtocolGuid, &mIo,
                &mWindowGuid, (VOID *)PublishBanks, NULL);
}
