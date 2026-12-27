// SPDX-License-Identifier: BSD-2-Clause-Patent
// Mock platform services only. Compile the real driver, including its entry and Block I/O callbacks.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#undef NULL
#include "../RothkoRamDiskDxe.c"

#define CHECK(c) do { if (!(c)) { fprintf(stderr, "failure at line %d\n", __LINE__); return 1; } } while (0)
EFI_GUID gSiliciumEntryArgHobGuid, gEfiBlockIoProtocolGuid, gEfiDevicePathProtocolGuid;
static struct { EFI_HOB_GUID_TYPE Header; UINT64 Address; } Arg;
static UINT64 Range[2];
static UINT8 *Arena;
static UINTN ArenaSize;
static _Alignas(8) UINT32 FakeTree[10];
static int Installed;

VOID *EFIAPI CopyMem (VOID *To, CONST VOID *From, UINTN N) { return memcpy (To, From, N); }
INTN EFIAPI CompareMem (CONST VOID *A, CONST VOID *B, UINTN N) { return memcmp (A, B, N); }
UINT32 EFIAPI ReadUnaligned32 (CONST VOID *P) { UINT32 V; memcpy (&V, P, 4); return V; }
UINT64 EFIAPI ReadUnaligned64 (CONST VOID *P) { UINT64 V; memcpy (&V, P, 8); return V; }
UINT32 EFIAPI Fdt32ToCpu (UINT32 V) { return __builtin_bswap32 (V); }
UINT64 EFIAPI Fdt64ToCpu (UINT64 V) { return __builtin_bswap64 (V); }
INT32 EFIAPI FdtCheckHeader (CONST VOID *P) { return P != FakeTree; }
INT32 EFIAPI FdtPathOffset (CONST VOID *P, CONST CHAR8 *Name) { return strcmp (Name, "/chosen"); }
CONST VOID *EFIAPI FdtGetProp (CONST VOID *P, INT32 Node, CONST CHAR8 *Name, INT32 *Len) {
  *Len = 8;
  if (!strcmp (Name, "linux,initrd-start")) return Range;
  if (!strcmp (Name, "linux,initrd-end")) return Range + 1;
  return NULL;
}
VOID *EFIAPI GetFirstGuidHob (CONST EFI_GUID *Guid) { return &Arg; }
EFI_STATUS EFIAPI LocateMemoryRegionByName (CHAR8 *Name, EFI_MEMORY_REGION_DESCRIPTOR *D) {
  D->MemoryType = EfiReservedMemoryType;
  if (!strcmp (Name, "LK DTB")) {
    D->Address = (UINTN)FakeTree; D->Length = sizeof FakeTree;
  } else if (!strcmp (Name, "Incoming Initrd")) {
    D->Address = (UINTN)Arena; D->Length = ArenaSize;
  } else return EFI_NOT_FOUND;
  return EFI_SUCCESS;
}
static EFI_STATUS EFIAPI Install (EFI_HANDLE *Handle, ...) { Installed++; return EFI_SUCCESS; }
static EFI_BOOT_SERVICES Services = { .InstallMultipleProtocolInterfaces = Install };
EFI_BOOT_SERVICES *gBS = &Services;

int main (int argc, char **argv) {
  const int Menu = argc == 3 && !strcmp (argv[2], "menu");
  const UINTN Prefix = Menu ? 41094836 : 55688480;
  const UINTN Volume = (Menu ? 1 : 40) * 1024 * 1024, Tail = Menu ? 512 : 2790449;
  UINT8 Block[512];
  CHECK (argc == 2 || Menu);
  FILE *File = fopen (argv[1], "rb");
  CHECK (File != NULL);
  ArenaSize = Prefix + Volume + Tail;
  Arena = calloc (1, ArenaSize);
  CHECK (Arena && fread (Arena + Prefix, 1, Volume, File) == Volume && fgetc (File) == EOF);
  fclose (File);
  Arg.Header.Header.HobLength = sizeof Arg;
  Arg.Address = (UINTN)FakeTree;
  FakeTree[1] = Fdt32ToCpu (sizeof FakeTree);
  Range[0] = Fdt64ToCpu ((UINTN)Arena);
  Range[1] = Fdt64ToCpu ((UINTN)Arena + ArenaSize + 1);
  CHECK (RothkoRamDiskEntry (NULL, NULL) == EFI_COMPROMISED_DATA);
  Range[1] = Fdt64ToCpu ((UINTN)Arena + Prefix + Volume - 1);
  CHECK (RothkoRamDiskEntry (NULL, NULL) == EFI_NOT_FOUND);
  Range[1] = Fdt64ToCpu ((UINTN)Arena + ArenaSize);
  memcpy (Arena, Arena + Prefix, Volume);
  CHECK (RothkoRamDiskEntry (NULL, NULL) == EFI_NOT_FOUND && !Installed);
  memset (Arena, 0, Volume);
  CHECK (RothkoRamDiskEntry (NULL, NULL) == EFI_SUCCESS && Installed == 1);
  CHECK (mBase == Arena + Prefix && mMedia.ReadOnly && mMedia.LastBlock == Volume / 512 - 1);
  CHECK (mIo.ReadBlocks (&mIo, 1, 0, 512, Block) == EFI_SUCCESS);
  CHECK (!memcmp (Block + (Menu ? 43 : 71),
                  Menu ? "K70UMENU   FAT12   " : "K70UTEST   FAT32   ", 19));
  CHECK (mIo.ReadBlocks (&mIo, 1, mMedia.LastBlock, 512, Block) == EFI_SUCCESS);
  CHECK (mIo.ReadBlocks (&mIo, 1, mMedia.LastBlock + 1, 512, Block) == EFI_INVALID_PARAMETER);
  CHECK (mIo.ReadBlocks (&mIo, 1, MAX_UINT64, 512, Block) == EFI_INVALID_PARAMETER);
  CHECK (mIo.ReadBlocks (&mIo, 1, 0, 511, Block) == EFI_BAD_BUFFER_SIZE);
  CHECK (mIo.ReadBlocks (&mIo, 0, 0, 512, Block) == EFI_MEDIA_CHANGED);
  CHECK (mIo.WriteBlocks (&mIo, 1, 0, 512, Block) == EFI_WRITE_PROTECTED);
  printf ("PASS: driver entry, offset %llu, %llu blocks, bounds, ambiguity, read-only\n",
          (UINT64)(mBase - Arena), mMedia.LastBlock + 1);
  free (Arena);
  return 0;
}
