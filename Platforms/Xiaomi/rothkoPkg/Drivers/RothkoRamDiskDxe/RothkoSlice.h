// SPDX-License-Identifier: BSD-2-Clause-Patent
// Bounds for the K70UTEST FAT32 and K70UMENU FAT12 fixtures. The initrd prefix is not sector-aligned.
#ifndef ROTHKO_SLICE_H
#define ROTHKO_SLICE_H

#define ROTHKO_SECTOR  512U
#define ROTHKO_LIMIT   (113U * 1024U * 1024U)

STATIC BOOLEAN
RothkoContains (UINT64 Base, UINT64 Length, UINT64 Start, UINT64 Size)
{
  return (Size != 0) && (Length <= MAX_UINT64 - Base) &&
         (Start >= Base) && (Size <= Length) && (Start - Base <= Length - Size);
}

STATIC UINT32
Le32 (CONST UINT8 *P)
{
  return P[0] | ((UINT32)P[1] << 8) | ((UINT32)P[2] << 16) | ((UINT32)P[3] << 24);
}

STATIC UINT16
Le16 (CONST UINT8 *P)
{
  return (UINT16)(P[0] | (P[1] << 8));
}

// M01 uses the fixed 1 MiB pyfatfs FAT12 geometry. The EFI directory
// follows the volume label in the fixed root directory at sector three.
STATIC UINTN
RothkoMenuSize (CONST UINT8 *Vbr, UINTN Left)
{
  CONST UINT8 *Root;

  if ((Left < 2048 * ROTHKO_SECTOR) || (Le16 (Vbr + 510) != 0xAA55) ||
      (Le16 (Vbr + 11) != ROTHKO_SECTOR) || (Vbr[13] != 64) ||
      (Le16 (Vbr + 14) != 1) || (Vbr[16] != 2) || (Le16 (Vbr + 17) != 224) ||
      (Le16 (Vbr + 19) != 2048) || (Vbr[21] != 0xF8) ||
      (Le16 (Vbr + 22) != 1) || (Le32 (Vbr + 32) != 0) ||
      (CompareMem (Vbr + 43, "K70UMENU   FAT12   ", 19) != 0)) {
    return 0;
  }

  Root = Vbr + 3 * ROTHKO_SECTOR;
  if ((CompareMem (Root, "K70UMENU   ", 11) != 0) || (Root[11] != 8) ||
      (CompareMem (Root + 32, "EFI        ", 11) != 0) || (Root[43] != 0x10) ||
      (Le16 (Root + 58) != 2)) {
    return 0;
  }

  return 2048 * ROTHKO_SECTOR;
}

// Only accept a small FAT32 volume with a primary VBR, two FATs and an EFI
// directory in the first root cluster. Reject a secondary VBR as a new volume.
STATIC UINTN
RothkoVolumeSize (CONST UINT8 *Vbr, UINTN Left)
{
  UINT32  Spc, Reserved, Total, Fat, First, Count, Root, Sector;
  UINTN   I;
  CONST UINT8 *Dir;

  if ((Left < ROTHKO_SECTOR) || (Left > ROTHKO_LIMIT) ||
      (Le16 (Vbr + 510) != 0xAA55) || (Le16 (Vbr + 11) != ROTHKO_SECTOR) ||
      (Vbr[16] != 2) || (Le16 (Vbr + 17) != 0) || (Le16 (Vbr + 19) != 0) ||
      (Le16 (Vbr + 22) != 0) || (Le16 (Vbr + 42) != 0) ||
      (CompareMem (Vbr + 71, "K70UTEST   FAT32   ", 19) != 0)) {
    return 0;
  }

  Spc      = Vbr[13];
  Reserved = Le16 (Vbr + 14);
  Total    = Le32 (Vbr + 32);
  Fat      = Le32 (Vbr + 36);
  Root     = Le32 (Vbr + 44);
  if ((Spc == 0) || (Spc > 128) || ((Spc & (Spc - 1)) != 0) ||
      (Total > Left / ROTHKO_SECTOR) || (Reserved == 0) || (Reserved >= Total) ||
      (Fat == 0) || (Fat > (Total - Reserved) / 2)) {
    return 0;
  }

  First = Reserved + 2 * Fat;
  Count = (Total - First) / Spc;
  if ((Count < 65525) || (Count + 2 > Fat * (ROTHKO_SECTOR / 4)) ||
      (Root < 2) || (Root - 2 >= Count)) {
    return 0;
  }

  Sector = First + (Root - 2) * Spc;
  Dir = Vbr + Sector * ROTHKO_SECTOR;
  for (I = 0; I < Spc * ROTHKO_SECTOR && Dir[I] != 0; I += 32) {
    if (((Dir[I + 11] & 0x18) == 0x10) && (CompareMem (Dir + I, "EFI        ", 11) == 0)) {
      return (UINTN)Total * ROTHKO_SECTOR;
    }
  }
  return 0;
}

STATIC BOOLEAN
RothkoFindSlice (CONST UINT8 *Data, UINTN Size, UINTN *Offset, UINTN *Length)
{
  UINTN I, Bytes, Start, Found;

  if ((Data == NULL) || (Offset == NULL) || (Length == NULL) ||
      (Size < ROTHKO_SECTOR) || (Size > ROTHKO_LIMIT)) {
    return FALSE;
  }
  Start = Found = 0;
  for (I = 0; I <= Size - ROTHKO_SECTOR; ++I) {
    if ((Data[I + 43] == 'K') && (Data[I + 44] == '7')) {
      Bytes = RothkoMenuSize (Data + I, Size - I);
    } else {
      Bytes = 0;
    }
    if ((Bytes == 0) && (Data[I + 71] == 'K') && (Data[I + 72] == '7')) {
      Bytes = RothkoVolumeSize (Data + I, Size - I);
    }
    if (Bytes != 0) {
      if (Found != 0) {
        return FALSE;
      }
      Start = I;
      Found = Bytes;
    }
  }
  if (!Found) {
    return FALSE;
  }
  *Offset = Start;
  *Length = Found;
  return TRUE;
}

STATIC BOOLEAN
RothkoReadRange (UINTN Length, UINT64 Lba, UINTN Bytes, UINTN *Offset)
{
  if ((Bytes % ROTHKO_SECTOR) || (Lba >= Length / ROTHKO_SECTOR)) {
    return FALSE;
  }
  *Offset = (UINTN)Lba * ROTHKO_SECTOR;
  return Bytes <= Length - *Offset;
}
#endif
