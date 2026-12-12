#ifndef YUGIOH_TYPES_H
#define YUGIOH_TYPES_H

#include "port_ptr.h"

typedef signed char s8;
typedef unsigned char u8;
typedef signed short s16;
typedef unsigned short u16;
typedef signed int s32;
typedef unsigned int u32;
#if defined(MEMORIES_PC) && defined(__i386__)
/* 32-bit x86 Linux aligns a 64-bit integer to 4 inside a structure; the
 * retail layout (MIPS) and 32-bit Windows align it to 8. This makes all three
 * agree, which the game's memory image and a mod built once for both systems
 * rely on (tools/pc/check_layouts.py). */
typedef signed long long s64 __attribute__((aligned(8)));
typedef unsigned long long u64 __attribute__((aligned(8)));
#else
typedef signed long long s64;
typedef unsigned long long u64;
#endif

/* A scratchpad address, written with its retail value (0x1F800000 to
 * 0x1F8003FF, the 1 KiB of data cache the game uses as fast RAM). The
 * console shows the same RAM at 0x9F800000 too (KSEG0), and that is where
 * the native port maps it: an Android app process has its Java heap at
 * 0x1F800000 (notes/pc-build.md, "Android"). For the console build the
 * macro is the literal itself, token for token, so the matching build is
 * unchanged. */
#ifdef MEMORIES_PC
#define SCRATCHPAD_ADDR(address) ((address) | 0x80000000u)
#else
#define SCRATCHPAD_ADDR(address) address
#endif

/* Byte offset of a struct member, for layout assertions. */
#define OFFSETOF(type, member) ((u32)&(((type *)0)->member))

/* Storage the retail image reserves but nothing in it names or references.
 * PADDING_VARIABLE(n) declares n bytes as u8 D_PADDING_<line>[n], so fillers
 * read as padding rather than as unidentified variables. Write it as
 * `static PADDING_VARIABLE(n);`: the name repeats across units. Zero-filled
 * storage is placed by byte count, so it lands where the scalar or array it
 * replaces did; initialized arrays are word-aligned, so initialized padding
 * at an unaligned offset keeps a scalar spelling. */
#define PADDING_CONCAT_(a, b) a##b
#define PADDING_CONCAT(a, b) PADDING_CONCAT_(a, b)
#define PADDING_VARIABLE(x) u8 PADDING_CONCAT(D_PADDING_, __LINE__)[x]

#endif
