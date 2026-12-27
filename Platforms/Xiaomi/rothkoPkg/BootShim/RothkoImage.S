// SPDX-License-Identifier: BSD-2-Clause-Patent
// K70U lab handoff, built separately from the RELEASE FD. Offline use only.
// Addresses describe the reviewed v4 vendor_boot and platform memory table.
// Do not use this as evidence of free RAM on a particular boot.
.section .text,"ax",%progbits
.global RothkoImage
RothkoImage:
.Lstart:
  b     .Lentry
  .long 0
  .quad 0                          // Image offset from a 2 MiB aligned base
#ifdef ROTHKO_FILESET
  .quad 0x07800000                 // 24 MiB firmware area plus 96 MiB read-only FAT
#else
  .quad 0x201000                   // one shim page and a 2 MiB firmware volume
#endif
  .quad 0xa                        // same flags as the reference kernel
  .quad 0, 0, 0
  .ascii "ARM\x64"
  .long 0

.Lentry:
  // Reject other placements before any store, including a self-overwrite.
  adr   x4, .Lstart
  mov   x5, #0x40000000
  cmp   x4, x5
  b.ne  .Lreject
  tst   x0, #7
  b.ne  .Lreject
  mov   x6, #0x47c80000
  subs  x7, x0, x6
  b.lo  .Lreject
  mov   x8, #0x400000
  subs  x8, x8, x7
  b.lo  .Lreject
  cmp   x8, #40
  b.lo  .Lreject
  ldp   w6, w7, [x0]
  rev   w6, w6
  rev   w7, w7
  mov   w9, #0xfeed
  movk  w9, #0xd00d, lsl #16
  cmp   w6, w9
  b.ne  .Lreject
  cmp   w7, #40
  b.lo  .Lreject
  cmp   x7, x8
  b.hi  .Lreject

  // Verify the compact FV size and signature before copying its payload.
  add   x4, x4, #0x1000
  mov   x6, #0x200000
  ldr   x7, [x4, #32]
  cmp   x6, x7
  b.ne  .Lreject
  ldr   w7, [x4, #40]
  mov   w8, #0x465f
  movk  w8, #0x4856, lsl #16
  cmp   w7, w8
  b.ne  .Lreject

  mov   x5, #0x40400000
  mov   x10, x5
.Lcopy:
  ldp   x2, x3, [x4], #16
  stp   x2, x3, [x5], #16
  subs  x6, x6, #16
  b.ne  .Lcopy

  dsb   sy
  mrs   x9, ctr_el0
  ubfx  x9, x9, #16, #4
  mov   x8, #4
  lsl   x9, x8, x9
  mov   x8, x10
.Lclean:
  dc    cvac, x8
  add   x8, x8, x9
  cmp   x8, x5
  b.lo  .Lclean
  dsb   sy
  ic    iallu
  dsb   sy
  isb
  mov   x1, xzr
  mov   x2, xzr
  mov   x3, xzr
  br    x10

.Lreject:
  wfe
  b     .Lreject
#ifdef ROTHKO_FILESET
// Only the extended image advertises a payload. Keep Linux reserved fields zero.
.org 4080, 0
  .ascii "K70UFAT1"
  .long 0x01800000
  .long 0x06000000
#endif
.org 4096, 0
