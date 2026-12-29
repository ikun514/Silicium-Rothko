/** @file
  Export a late, opt-in memory publisher to the matched DarwinBoot.
  SPDX-License-Identifier: BSD-2-Clause-Patent
**/
#include <Library/DxeServicesTableLib.h>
#include <Protocol/Cpu.h>

STATIC EFI_GUID mWindowGuid = {0x373bb461, 0x3c38, 0x4179, {0xa2,0x85,0xab,0x25,0xd6,0x4a,0xbe,0x50}};
STATIC CONST UINT8 *mLiveFdt;

// Subsets of System RAM on the 12 GiB K70U. Leave 32 MiB on either
// side of the rank boundary, including the DRAMC reservation below it.
STATIC CONST UINT64 mBanks[][2] = {
  { 0x16c000000ULL, 0x1be000000ULL },
  { 0x1c2000000ULL, 0x220000000ULL }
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

STATIC BOOLEAN BanksSafe (VOID)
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
  if (Node < 0) { return FALSE; }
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
    if (!Reg && Len == -FDT_ERR_NOTFOUND) { continue; } // dynamic, no assigned address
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

STATIC EFI_STATUS EFIAPI PublishBanks (VOID)
{
  EFI_CPU_ARCH_PROTOCOL *Cpu;
  EFI_GCD_MEMORY_SPACE_DESCRIPTOR D;
  EFI_STATUS Status;
  UINTN I;
  UINT64 Base, Size;

  if (!BanksSafe ()) { return EFI_SECURITY_VIOLATION; }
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
