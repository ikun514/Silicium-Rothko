// SPDX-License-Identifier: BSD-2-Clause-Patent
// Fixed 96 MiB transport, 112 MiB read-only FAT. The first 2 MiB of
// logical data (including VBR and root directory) must be contiguous.
#ifndef ROTHKO_SPARSE_H
#define ROTHKO_SPARSE_H

#define SPARSE_SLOT     (96U * 1024U * 1024U)
#define SPARSE_LOGICAL  (112U * 1024U * 1024U)
#define SPARSE_PAGE     4096U
#define SPARSE_START    16U
#define SPARSE_PREFIX   512U

STATIC BOOLEAN
RothkoSparseValid (CONST UINT8 *Base, UINTN Size)
{
  UINTN I, Next, Page;
  CONST UINT8 *Vbr;

  if ((Size != SPARSE_SLOT) || (CompareMem (Base, "K70USP01", 8) != 0) ||
      (Le32 (Base + 8) != SPARSE_LOGICAL) || (Le32 (Base + 12) != SPARSE_PAGE)) {
    return FALSE;
  }
  Next = SPARSE_START;
  for (I = 0; I < SPARSE_LOGICAL / SPARSE_PAGE; ++I) {
    Page = Le16 (Base + 16 + 2 * I);
    if ((Page == 0) && (I >= SPARSE_PREFIX)) {
      continue;
    }
    if ((Page != Next) || (Page >= SPARSE_SLOT / SPARSE_PAGE)) {
      return FALSE;
    }
    ++Next;
  }
  Vbr = Base + SPARSE_START * SPARSE_PAGE;
  // Root cluster two, one sector. Prove that the only directory access
  // in RothkoVolumeSize stays inside the actual contiguous prefix.
  if ((Vbr[13] != 1) || (Le32 (Vbr + 44) != 2) ||
      ((UINT64)Le16 (Vbr + 14) + 2ULL * Le32 (Vbr + 36) >=
       SPARSE_PREFIX * SPARSE_PAGE / ROTHKO_SECTOR)) {
    return FALSE;
  }
  return RothkoVolumeSize (Vbr, SPARSE_LOGICAL) == SPARSE_LOGICAL;
}

STATIC BOOLEAN
RothkoSparseRead (CONST UINT8 *Base, UINTN Offset, UINTN Bytes, UINT8 *Out)
{
  UINTN Page, Inner, Take;

  if ((Offset > SPARSE_LOGICAL) || (Bytes > SPARSE_LOGICAL - Offset)) {
    return FALSE;
  }
  while (Bytes != 0) {
    Page = Le16 (Base + 16 + 2 * (Offset / SPARSE_PAGE));
    Inner = Offset % SPARSE_PAGE;
    Take = SPARSE_PAGE - Inner;
    if (Take > Bytes) {
      Take = Bytes;
    }
    if (Page == 0) {
      ZeroMem (Out, Take);
    } else {
      if ((Page < SPARSE_START) || (Page >= SPARSE_SLOT / SPARSE_PAGE)) {
        return FALSE;
      }
      CopyMem (Out, Base + Page * SPARSE_PAGE + Inner, Take);
    }
    Out += Take;
    Offset += Take;
    Bytes -= Take;
  }
  return TRUE;
}
#endif
