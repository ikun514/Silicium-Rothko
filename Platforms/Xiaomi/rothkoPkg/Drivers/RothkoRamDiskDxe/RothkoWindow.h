/** @file
  Export a late, opt-in memory publisher to the matched DarwinBoot.
  SPDX-License-Identifier: BSD-2-Clause-Patent
**/
#include <Library/DxeServicesTableLib.h>
#include <Protocol/Cpu.h>

STATIC EFI_GUID mWindowGuid = {0x373bb462, 0x3c38, 0x4179, {0xa2,0x85,0xab,0x25,0xd6,0x4a,0xbe,0x50}};
STATIC CONST UINT8 *mLiveFdt;

// Subsets of System RAM on the 12 GiB K70U. Leave 32 MiB on either
// side of the rank boundary, including the DRAMC reservation below it.
STATIC CONST UINT64 mBanks[][2] = {
  { 0x16c000000ULL, 0x1be000000ULL },
  { 0x1c2000000ULL, 0x274000000ULL }
};

STATIC UINT64 Be64 (CONST UINT8 *P)
{
  return Fdt64ToCpu (ReadUnaligned64 ((CONST UINT64 *)P));
}

STATIC BOOLEAN TwoCells (INT32 Node, CONST CHAR8 *Key)
{
  INT32 Len;
  CONST UINT32 *Data = FdtGetProp (mLiveFdt, Node, Key, &Len);
  return Data != NULL && Len == 4 && Fdt32ToCpu (*Data) == 2;
}

// The LK mblock_info property is little-endian (unlike reg). Require
// both full banks inside sorted free extents of the corresponding rank.
STATIC BOOLEAN MblocksCoverBanks (INT32 Node)
{
  INT32 Len;
  CONST UINT8 *Data = FdtGetProp (mLiveFdt, Node, "mblock_info", &Len);
  UINT64 Count, Start, Size, Rank, End = 0;
  UINTN I, Bank = 0;

  if (!Data || Len != 22552) { return FALSE; }
  Count = ReadUnaligned64 ((CONST UINT64 *)Data);
  if (Count == 0 || Count > 128) { return FALSE; }
  Data += 8;
  for (I = 0; I < Count; ++I, Data += 24) {
    Start = ReadUnaligned64 ((CONST UINT64 *)Data);
    Size = ReadUnaligned64 ((CONST UINT64 *)(Data + 8));
    Rank = ReadUnaligned64 ((CONST UINT64 *)(Data + 16));
    if (Start < End || Size == 0 || Size > MAX_UINT64 - Start) { return FALSE; }
    End = Start + Size;
    if (Bank < ARRAY_SIZE (mBanks) && Rank == Bank &&
        Start <= mBanks[Bank][0] && End >= mBanks[Bank][1]) {
      ++Bank;
    }
  }
  return Bank == ARRAY_SIZE (mBanks);
}

STATIC BOOLEAN BanksSafe (VOID (*Mark)(CHAR8))
{
  INT32 Node, Parent, Len;
  UINTN I;
  UINT64 Start, Size;
  CONST UINT8 *Reg;
  BOOLEAN Rank = FALSE;

  if (FdtCheckHeader (mLiveFdt) != 0 || FdtGetNumberOfReserveMapEntries (mLiveFdt) != 0 ||
      !TwoCells (0, "#address-cells") || !TwoCells (0, "#size-cells")) {
    return FALSE;
  }
  Node = FdtPathOffset (mLiveFdt, "/memory@40000000");
  if (Node < 0 || !MblocksCoverBanks (Node)) { return FALSE; }
  Mark ('M');
  Reg = FdtGetProp (mLiveFdt, Node, "reg", &Len);
  if (!Reg || Len != 16 || Be64 (Reg) != 0x40000000 || Be64 (Reg + 8) != 0x300000000ULL) {
    return FALSE;
  }
  Parent = FdtPathOffset (mLiveFdt, "/reserved-memory");
  if (Parent < 0 || !TwoCells (Parent, "#address-cells") || !TwoCells (Parent, "#size-cells") ||
      FdtGetProp (mLiveFdt, Parent, "ranges", &Len) == NULL || Len != 0) {
    return FALSE;
  }
  for (Node = FdtFirstSubnode (mLiveFdt, Parent); Node >= 0; Node = FdtNextSubnode (mLiveFdt, Node)) {
    Reg = FdtGetProp (mLiveFdt, Node, "reg", &Len);
    if (!Reg && Len == -FDT_ERR_NOTFOUND) {
      // All four observed dynamic pools are confined below the window.
      Reg = FdtGetProp (mLiveFdt, Node, "alloc-ranges", &Len);
    }
    if (!Reg || Len != 16) { return FALSE; }
    Start = Be64 (Reg);
    Size = Be64 (Reg + 8);
    if (Size > MAX_UINT64 - Start) { return FALSE; }
    if (Start == 0x1bfffe000ULL && Size == 0x2000) { Rank = TRUE; }
    for (I = 0; I < ARRAY_SIZE (mBanks); ++I) {
      if (Start < mBanks[I][1] && Start + Size > mBanks[I][0]) { return FALSE; }
    }
  }
  return Rank && Node == -FDT_ERR_NOTFOUND;
}

STATIC EFI_STATUS EFIAPI PublishBanks (VOID (*Mark)(CHAR8))
{
  EFI_CPU_ARCH_PROTOCOL *Cpu;
  EFI_GCD_MEMORY_SPACE_DESCRIPTOR D;
  EFI_STATUS Status;
  UINTN I;
  UINT64 Base, Size;

  if (!BanksSafe (Mark)) { return EFI_SECURITY_VIOLATION; }
  Mark ('F');
  Status = gBS->LocateProtocol (&gEfiCpuArchProtocolGuid, NULL, (VOID **)&Cpu);
  if (EFI_ERROR (Status)) { return Status; }
  for (I = 0; I < ARRAY_SIZE (mBanks); ++I) {
    Base = mBanks[I][0];
    Status = gDS->GetMemorySpaceDescriptor (Base, &D);
    if (EFI_ERROR (Status) || D.GcdMemoryType != EfiGcdMemoryTypeNonExistent ||
        D.BaseAddress > Base || D.Length < mBanks[I][1] - D.BaseAddress) {
      return EFI_ACCESS_DENIED;
    }
  }
  for (I = 0; I < ARRAY_SIZE (mBanks); ++I) {
    Base = mBanks[I][0];
    Size = mBanks[I][1] - Base;
    Mark (I ? '2' : '1');
    // Map before publishing any allocatable pages to DXE.
    Status = Cpu->SetMemoryAttributes (Cpu, Base, Size, EFI_MEMORY_WB);
    if (EFI_ERROR (Status)) { return Status; }
    Status = gDS->AddMemorySpace (EfiGcdMemoryTypeSystemMemory, Base, Size,
                                  EFI_MEMORY_UC | EFI_MEMORY_WC | EFI_MEMORY_WT |
                                  EFI_MEMORY_WB | EFI_MEMORY_WP | EFI_MEMORY_XP);
    if (EFI_ERROR (Status)) { return Status; }
    Status = gDS->SetMemorySpaceAttributes (Base, Size, EFI_MEMORY_WB);
    if (EFI_ERROR (Status)) { return Status; }
  }
  return EFI_SUCCESS;
}
