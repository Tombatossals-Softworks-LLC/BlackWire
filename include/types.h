/*
 * types.h - Primitive types and fixed-point helpers for BLACK WIRE.
 *
 * These typedefs are the foundation every other header builds on. They are
 * deliberately tiny and dependency-free so the same code compiles under vbcc
 * (Amiga m68k target) and under a host C compiler (GCC/Clang) for the test
 * harness.  See docs/01_TECHNICAL_DESIGN.md section 6 (coordinate systems &
 * fixed point) for the rationale.
 */
#ifndef BW_TYPES_H
#define BW_TYPES_H

/* ------------------------------------------------------------------------- *
 * Fixed-width integer types.
 *
 * On the 68000 'short' is 16-bit and 'long' is 32-bit, which is what we want.
 * On a modern host these widths also hold for the LP64/LLP64 ABIs we target,
 * so the same names mean the same sizes in both builds.  We avoid <stdint.h>
 * so the Amiga build does not depend on a particular NDK revision.
 * ------------------------------------------------------------------------- */
typedef unsigned char  u8;   /* 0..255                                       */
typedef signed   char  s8;   /* -128..127                                    */
typedef unsigned short u16;  /* 0..65535                                     */
typedef signed   short s16;  /* -32768..32767                                */
typedef unsigned long  u32;  /* 0..4294967295                                */
typedef signed   long  s32;  /* -2147483648..2147483647                      */

/* ------------------------------------------------------------------------- *
 * Fixed point: signed 8.8 for sub-tile motion and camera scroll.
 * FIX_ONE represents 1.0.  Gameplay logic stays integer/tile-based; only
 * smooth movement and scrolling use these.  No division in the hot path.
 * ------------------------------------------------------------------------- */
typedef s16 fix8;                       /* signed 8.8 fixed point             */
#define FIX_SHIFT      8
#define FIX_ONE        256
#define FIX_FROM_INT(i)  ((fix8)((i) << FIX_SHIFT))
#define FIX_TO_INT(f)    ((s16)((f) >> FIX_SHIFT))
#define FIX_FRAC(f)      ((f) & (FIX_ONE - 1))
#define FIX_MUL(a, b)    ((fix8)(((s32)(a) * (s32)(b)) >> FIX_SHIFT))

/* ------------------------------------------------------------------------- *
 * Small helpers used throughout.  Implemented as macros to avoid call cost
 * on the 68000 and to remain branch-cheap.
 * ------------------------------------------------------------------------- */
#define BW_MIN(a, b)     ((a) < (b) ? (a) : (b))
#define BW_MAX(a, b)     ((a) > (b) ? (a) : (b))
#define BW_ABS(a)        ((a) < 0 ? -(a) : (a))
#define BW_CLAMP(v, lo, hi)  BW_MAX((lo), BW_MIN((v), (hi)))

/* Mark an intentionally unused parameter without a compiler warning.        */
#define BW_UNUSED(x)     ((void)(x))

/* Boolean spelled out for clarity in a pre-C99 dialect (vbcc default).      */
#ifndef TRUE
#define TRUE  1
#define FALSE 0
#endif
#ifndef NULL
#define NULL  ((void *)0)
#endif

#endif /* BW_TYPES_H */
