// SPDX-License-Identifier: BSD-2-Clause-Patent
// Mock platform services only. Compile the real driver, including its entry and Block I/O callbacks.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#undef NULL
#include "../RothkoRamDiskDxe.c"

#define CHECK(c) do { if (!(c)) { fprintf(stderr, "failure at line %d\n", __LINE__); return 1; } } while (0)
EFI_GUID gSiliciumEntryArgHobGuid, gEfiBlockIoProtocolGuid, gEfiDevicePathProtocolGuid;
static struct { EFI_HOB_GUID_TYPE Header; UINT64 Address; } Arg;
static UINT64 Range[2];
static UINT8 *Arena;
static UINTN ArenaSize;
static _Alignas(8) UINT32 Tree[10];
static UINT32 *FakeTree = Tree;
static UINT8 *Shim;
static int Installed;

VOID *EFIAPI ZeroMem (VOID *To, UINTN N) { return memset (To, 0, N); }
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
    D->Address = (UINTN)FakeTree; D->Length = sizeof Tree;
  } else if (Shim && !strcmp (Name, "BootShim Source")) {
    D->Address = (UINTN)Shim; D->Length = 0x201000;
  } else if (Shim && !strcmp (Name, "Fileset FAT")) {
    D->Address = 0x41800000; D->Length = 0x06000000;
  } else if (!strcmp (Name, "Incoming Initrd")) {
    D->Address = (UINTN)Arena; D->Length = ArenaSize;
  } else return EFI_NOT_FOUND;
  return EFI_SUCCESS;
}
static EFI_STATUS EFIAPI Install (EFI_HANDLE *Handle, ...) { Installed++; return EFI_SUCCESS; }
static EFI_BOOT_SERVICES Services = { .InstallMultipleProtocolInterfaces = Install };
EFI_BOOT_SERVICES *gBS = &Services;

int main (int argc, char **argv) {
  if (argc == 4 && (!strcmp (argv[3], "fileset") || !strcmp (argv[3], "sparse"))) {
    // Private process mappings only. Never replace existing mappings.
    const int Flags = MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE;
    const UINTN Bytes = 0x06000000;
    UINT8 *Fat = mmap ((void *)0x41800000, Bytes, 3, Flags, -1, 0);
    Shim = mmap ((void *)0x40000000, 4096, 3, Flags, -1, 0);
    FakeTree = mmap ((void *)0x47c80000, 4096, 3, Flags, -1, 0);
    CHECK ((UINTN)Fat == 0x41800000 && (UINTN)Shim == 0x40000000 && (UINTN)FakeTree == 0x47c80000);
    FILE *Image = fopen (argv[2], "rb");
    CHECK (Image && fread (Shim, 1, 4096, Image) == 4096 && fgetc (Image) == EOF);
    fclose (Image);
    FILE *Disk = fopen (argv[1], "rb");
    CHECK (Disk && fread (Fat, 1, Bytes, Disk) == Bytes && fgetc (Disk) == EOF);
    fclose (Disk);
    Arena = (UINT8 *)0x66f00000;
    ArenaSize = 0x07100000;
    Arg.Header.Header.HobLength = sizeof Arg;
    Arg.Address = (UINTN)FakeTree;
    FakeTree[1] = Fdt32ToCpu (sizeof Tree);
    Range[0] = Fdt64ToCpu ((UINTN)Arena);
    Range[1] = Fdt64ToCpu ((UINTN)Arena + 0x3700000);
    Shim[4080] ^= 1;
    CHECK (RothkoRamDiskEntry (NULL, NULL) == EFI_COMPROMISED_DATA);
    Shim[4080] ^= 1;
    Fat[32] ^= 1;
    CHECK (RothkoRamDiskEntry (NULL, NULL) == EFI_COMPROMISED_DATA && !Installed);
    Fat[32] ^= 1;
    if (!strcmp (argv[3], "sparse")) {
      UINT8 Sample[8192];
      UINTN I, Hole = SPARSE_PREFIX;
      UINT8 *Vbr = Fat + SPARSE_PAGE * SPARSE_START;
      CHECK (RothkoSparseValid (Fat, Bytes));
      CHECK (!RothkoSparseValid (Fat, Bytes - 1));
      Vbr[39] ^= 0x40;
      CHECK (!RothkoSparseValid (Fat, Bytes));
      Vbr[39] ^= 0x40;
      while (Hole < SPARSE_LOGICAL / SPARSE_PAGE && Le16 (Fat + 16 + Hole * 2)) ++Hole;
      CHECK (Hole < SPARSE_LOGICAL / SPARSE_PAGE);
      CHECK (RothkoRamDiskEntry (NULL, NULL) == EFI_SUCCESS && Installed == 1);
      CHECK (mMedia.ReadOnly && mMedia.LastBlock == SPARSE_LOGICAL / 512 - 1);
      CHECK (mIo.ReadBlocks (&mIo, 1, Hole * 8 - 1, 4608, Sample) == EFI_SUCCESS);
      CHECK (!memcmp (Sample, Vbr + Hole * SPARSE_PAGE - 512, 512));
      for (I = 512; I < 4608; ++I) CHECK (!Sample[I]);
      CHECK (mIo.ReadBlocks (&mIo, 1, mMedia.LastBlock, 512, Sample) == EFI_SUCCESS);
      CHECK (mIo.ReadBlocks (&mIo, 1, mMedia.LastBlock, 1024, Sample) == EFI_INVALID_PARAMETER);
      CHECK (mIo.WriteBlocks (&mIo, 1, 0, 512, Sample) == EFI_WRITE_PROTECTED);
      puts ("PASS: sparse 112 MiB FAT, physical limit, root bounds, hole, final block and write refusal");
      return 0;
    }
    CHECK (RothkoRamDiskEntry (NULL, NULL) == EFI_SUCCESS && Installed == 1);
    CHECK (mBase == Fat && mMedia.ReadOnly && mMedia.LastBlock == Bytes / 512 - 1);
    UINT8 Last[512];
    CHECK (mIo.ReadBlocks (&mIo, 1, mMedia.LastBlock, 512, Last) == EFI_SUCCESS);
    CHECK (!memcmp (Last, Fat + Bytes - 512, 512));
    CHECK (mIo.ReadBlocks (&mIo, 1, mMedia.LastBlock + 1, 512, Last) == EFI_INVALID_PARAMETER);
    CHECK (mIo.WriteBlocks (&mIo, 1, 0, 512, Last) == EFI_WRITE_PROTECTED);
    puts ("PASS: 96 MiB read-only Image volume, tag, geometry, last sector and bounds");
    return 0;
  }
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
  FakeTree[1] = Fdt32ToCpu (sizeof Tree);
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
