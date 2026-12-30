// SPDX-License-Identifier: BSD-2-Clause-Patent
// Host-only, little endian. Mock the LK properties and EFI services consumed
// by RothkoWindow.h. No board files, physical mappings or device access.
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define STATIC static
#define CONST const
#define EFIAPI
#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))
#define TRUE 1
#define FALSE 0
#define MAX_UINT64 UINT64_MAX
#define FDT_ERR_NOTFOUND 1
#define EFI_ERROR(s) ((s) != 0)
typedef char CHAR8;
typedef void VOID;
typedef int BOOLEAN, EFI_STATUS;
typedef int32_t INT32;
typedef uint8_t UINT8;
typedef uint32_t UINT32;
typedef uint64_t UINT64, UINTN;
typedef struct { UINT32 id; uint16_t a, b; UINT8 bytes[8]; } EFI_GUID;
enum { EFI_SUCCESS, EFI_SECURITY_VIOLATION, EFI_ACCESS_DENIED,
       EfiGcdMemoryTypeNonExistent, EfiGcdMemoryTypeSystemMemory };
enum { EFI_MEMORY_UC=1, EFI_MEMORY_WC=2, EFI_MEMORY_WT=4,
       EFI_MEMORY_WB=8, EFI_MEMORY_WP=16, EFI_MEMORY_XP=32 };

static unsigned scenario, queries, changes, marks;
static UINT64 blocks[22552/8], memory[2], fixed[2], pool[2];
static UINT32 cells;
static UINT64 ReadUnaligned64(const UINT64 *p) { UINT64 n; memcpy(&n,p,8); return n; }
#define Fdt32ToCpu __builtin_bswap32
#define Fdt64ToCpu __builtin_bswap64
#define FdtCheckHeader(p) ((p) == NULL)
#define FdtGetNumberOfReserveMapEntries(p) (scenario == 1)
#define FdtPathOffset(p,k) (!strcmp(k,"/memory@40000000") ? 1 : 2)
#define FdtFirstSubnode(p,n) 3
#define FdtNextSubnode(p,n) ((n) == 3 ? 4 : -FDT_ERR_NOTFOUND)

static const void *FdtGetProp(const void *p, INT32 n, const char *k, INT32 *len) {
  assert(p);
  if (!strcmp(k,"#address-cells") || !strcmp(k,"#size-cells")) {
    *len=4; return &cells;
  }
  if (n==1 && !strcmp(k,"mblock_info")) {
    *len=sizeof blocks-(scenario==2); return blocks;
  }
  if (n==2 && !strcmp(k,"ranges")) { *len=0; return &cells; }
  *len=16;
  if (!strcmp(k,"reg")) {
    if (n==1) return memory;
    if (n==3) return fixed;
    if (n==4 && scenario==8) return pool;
  }
  if (n==4 && !strcmp(k,"alloc-ranges") && scenario!=3) return pool;
  *len=-FDT_ERR_NOTFOUND;
  return NULL;
}

typedef struct { int GcdMemoryType; UINT64 BaseAddress, Length; } EFI_GCD_MEMORY_SPACE_DESCRIPTOR;
typedef struct CPU EFI_CPU_ARCH_PROTOCOL;
struct CPU { int (*SetMemoryAttributes)(struct CPU *, UINT64, UINT64, UINT64); };
static int gEfiCpuArchProtocolGuid;
static int Locate(int *, void *, void **);
static int Describe(UINT64, EFI_GCD_MEMORY_SPACE_DESCRIPTOR *);
static int Add(unsigned, UINT64, UINT64, UINT64);
static int Set(UINT64, UINT64, UINT64);
static struct { int (*LocateProtocol)(int *, void *, void **); } services={Locate}, *gBS=&services;
static struct {
  int (*GetMemorySpaceDescriptor)(UINT64, EFI_GCD_MEMORY_SPACE_DESCRIPTOR *);
  int (*AddMemorySpace)(unsigned, UINT64, UINT64, UINT64);
  int (*SetMemorySpaceAttributes)(UINT64, UINT64, UINT64);
} dxe={Describe,Add,Set}, *gDS=&dxe;

#include "../RothkoWindow.h"

static int Change(UINT64 base, UINT64 size, unsigned phase) {
  const unsigned bank=changes/3;
  assert(queries==2 && bank<2 && changes%3==phase);
  assert(base==mBanks[bank][0] && size==mBanks[bank][1]-base);
  ++changes;
  return EFI_SUCCESS;
}
static int Map(struct CPU *cpu, UINT64 base, UINT64 size, UINT64 attr) {
  assert(cpu && attr==EFI_MEMORY_WB);
  if (scenario==12) return EFI_ACCESS_DENIED;
  return Change(base,size,0);
}
static int Locate(int *id, void *registration, void **out) {
  static struct CPU cpu={Map};
  assert(id==&gEfiCpuArchProtocolGuid && !registration);
  *out=&cpu;
  return EFI_SUCCESS;
}
static int Describe(UINT64 base, EFI_GCD_MEMORY_SPACE_DESCRIPTOR *d) {
  assert(queries<2 && !changes && base==mBanks[queries][0]);
  d->GcdMemoryType=(queries && scenario==10) ? EfiGcdMemoryTypeSystemMemory : EfiGcdMemoryTypeNonExistent;
  d->BaseAddress=base;
  d->Length=mBanks[queries][1]-base-(queries && scenario==11);
  ++queries;
  return EFI_SUCCESS;
}
static int Add(unsigned type, UINT64 base, UINT64 size, UINT64 attr) {
  assert(type==EfiGcdMemoryTypeSystemMemory && (attr & EFI_MEMORY_WB));
  return Change(base,size,1);
}
static int Set(UINT64 base, UINT64 size, UINT64 attr) {
  assert(attr==EFI_MEMORY_WB);
  return Change(base,size,2);
}
static void Mark(CHAR8 stage) {
  assert(marks<4 && stage=="MF12"[marks]);
  ++marks;
}

int main(void) {
  assert(mWindowGuid.id==0x373bb463);
  assert(mBanks[0][0]==0x144000000ULL && mBanks[0][1]==0x1be000000ULL);
  assert(mBanks[1][0]==0x1c2000000ULL && mBanks[1][1]==0x32a000000ULL);
  mLiveFdt=(UINT8 *)&cells;
  for (scenario=0; scenario<=14; ++scenario) {
    queries=changes=marks=0;
    cells=Fdt32ToCpu(2);
    memory[0]=Fdt64ToCpu(0x40000000);
    memory[1]=Fdt64ToCpu(0x300000000ULL);
    fixed[0]=Fdt64ToCpu(0x1bfffe000ULL);
    fixed[1]=Fdt64ToCpu(0x2000);
    pool[0]=Fdt64ToCpu(0x100000000ULL);
    pool[1]=Fdt64ToCpu(0x40000000);
    blocks[0]=2;
    blocks[1]=mBanks[0][0]; blocks[2]=mBanks[0][1]-blocks[1]; blocks[3]=0;
    blocks[4]=mBanks[1][0]; blocks[5]=mBanks[1][1]-blocks[4]; blocks[6]=1;
    switch (scenario) {
      case 4: blocks[6]=0; break;
      case 5: --blocks[5]; break;
      case 6: blocks[5]=UINT64_MAX; break;
      case 7: pool[0]=Fdt64ToCpu(mBanks[0][0]); break;
      case 8: pool[0]=Fdt64ToCpu(mBanks[1][0]); break;
      case 9: pool[1]=Fdt64ToCpu(UINT64_MAX); break;
      case 13: blocks[0]=129; break;
      case 14: blocks[4]=mBanks[0][1]-1; blocks[5]=mBanks[1][1]-blocks[4]; break;
    }
    int result=PublishBanks(Mark);
    if (!scenario) assert(result==EFI_SUCCESS && changes==6 && marks==4);
    else if (scenario>=10 && scenario<=12) assert(result==EFI_ACCESS_DENIED && queries==2 && !changes);
    else assert(result==EFI_SECURITY_VIOLATION && !queries && !changes);
  }
  puts("RothkoWindow: publication order and 14 rejection paths passed");
}
