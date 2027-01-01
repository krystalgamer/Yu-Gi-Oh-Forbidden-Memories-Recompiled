/* The corners of the syntax that mods do use, a piece a line (as daily.c). */
#include "pieces.h"
#include "pc/mods/modapi.h"
#include <stdarg.h>
#include <stdbool.h>

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static const MemoriesModHost *hh;
#define LOG(...) hh->log(hh, __VA_ARGS__)
#define LOGF(fmt, ...) hh->log(hh, "[%s] " fmt, __func__, ##__VA_ARGS__)
#define COUNT_OF(a) (sizeof(a) / sizeof *(a))
#define FOR_EACH(i, n) for (int i = 0, i##_end = (n); i < i##_end; ++i)
#define BETWEEN(v, a, b) ({ __typeof__(v) v_ = (v); v_ >= (a) && v_ <= (b); })
_Static_assert(sizeof(s32) == 4, "s32");
typedef int Op_(int, int);
static Op_ add_, sub_; static int add_(int x, int y) { return x + y; } static int sub_(int x, int y) { return x - y; }
static s32 u0(s32 a, s32 b) { LOG("%d", a & b); LOG("plain"); LOGF("%d/%d", a, b); LOGF("x"); return 0; }
static s32 u1(s32 a, s32 b) { static const int table[] = {5, 0x10, 010, 0b101, 1 << 4}; int n = 0; FOR_EACH(i, (int)COUNT_OF(table)) n += table[i] * (i == (a & 3) ? b & 7 : 1); return n; }
static s32 u2(s32 a, s32 b) { Op_ *f = a & 1 ? add_ : &sub_; Op_ *g[2] = {f, sub_}; return f(a, b) / 3 + (g[b & 1])(b, 7) / 5; }
struct V { int x, y; }; static int dot(struct V p, struct V q) { return p.x * q.x + p.y * q.y; } static int len(const struct V *p) { return p->x * p->x + p->y * p->y; }
static s32 u3(s32 a, s32 b) { return dot((struct V){a & 63, 2}, (struct V){.y = b & 63}) + len(&(struct V){b & 15, a & 15}) + (int[]){3, 1, 4}[(u32)a % 3]; }
static s32 u4(s32 a, s32 b) { int r = 0; if (a & 1) ; else r = 5; if (b & 1) { } else if (b & 2) r++; else { r--; } for (int i = 3; i--;) if (i == (a & 3)) break; else r += i; while (r > 100) ; return r; }
static s32 u5(s32 a, s32 b) { for (int i = 0; i < 2; i++) { static int kept = 10; int fresh = 1; kept += fresh++ + (a & 1); if (i) return kept & 0xFFFF; } return b; }
static s32 u6(s32 a, s32 b) { const char *const text = "one "
    "two " "three"; s32 n = 0, *p = &n, **q = &p; for (const char *c = text; *c; ++c) **q += *c == 'e' || *c == ' ' + 0; return n * 10 + \
    (a > b) + (s32)sizeof "abc" + '\x41' + '\101'; }
static __attribute__((unused)) s32 never(s32 x) { return x; }
static __attribute__((noinline)) s32 slow(s32 x) { return x * 3; } static inline s32 fast(s32 x) { return x ^ 1; }
static s32 u7(s32 a, s32 b) { return slow(a) / 7 + fast(b); }
static s32 u8_(s32 a, s32 b) { enum { LOW = 3, HIGH = LOW * 4 }; struct { int n; enum { OFF, ON } state; } s = {a % 20, ON}; if (s.n > HIGH) s.state = OFF; switch (s.state) { case ON: return s.n + LOW; case OFF: { int t = b % 9; return t * HIGH; } } return -1; }
static s32 u9(s32 a, s32 b) { extern s32 gTest_adwNumbers[8]; s32 (*view)[4] = (s32 (*)[4])gTest_adwNumbers; view[1][a & 3] += b & 31; return view[a & 1][1] / 3 + (s32)(sizeof *view / sizeof **view); }
static s32 u10(s32 a, s32 b) { int x = a & 31, y = b & 31, z; z = (x++, y--, x * y); z += x > y ? x-- : ++y; z = -z + +x - ~y; z ^= x << 2 | y >> 1; return !z ? 1 : z; }
static s32 u11(s32 a, s32 b) { static const s8 way[4][2] = {[0] = {0, -1}, [1] = {1}, [2][1] = 1, [3] = {-1, 0}}; int x = 0, y = 0; for (u32 v = (u32)a ^ (u32)b; v; v >>= 2) x += way[v & 3][0], y += way[v & 3][1]; return x * 100 + y; }
static s32 u12(s32 a, s32 b) { s64 big = ((s64)a << 20) - b; const double d = big; float f = (float)a; return (s32)(big >> 33) + (d == (double)big) + (s32)(f / 1e4f) + (s32)(d / 1e9) + (0.1 + 0.2 == 0.3) + (0.5f == 0.5); }
static s32 u13(s32 a, s32 b) { u8 k = (u8)a; s8 m = (s8)b; k += 200; k >>= 1; m = -m; m /= 3; u16 w = k * m; w = ~w; return k * 1000 + m + (w > 0x7FFF) + (u8)(k + m) + (k - 300 < 0u) * 7; }
/* 14 an enum inside a function whose number is the length of an array of structures */
static const struct V corners[] = {{1, 2}, {3, 5}, {8, 13}};
static s32 u14(s32 a, s32 b) { enum { CORNERS = sizeof corners / sizeof corners[0], LAST = CORNERS - 1 }; s32 n = 0; for (int i = 0; i < CORNERS; i++) if (i != (b & 3)) n += corners[i].x * (a & 15); return n + corners[LAST].y; }
static s32 (*const all[])(s32, s32) = {u0, u1, u2, u3, u4, u5, u6, u7, u8_, u9, u10, u11, u12, u13, u14};
static s32 every(s32 w, s32 a, s32 b) { return all[w](a, b); }
const int piece_counts[] = {15, 0, 0, 0, 0};
int MemoriesModInit(const MemoriesModHost *from, MemoriesMod *mod) { (void)never; hh = from; mod->api = MEMORIES_MOD_API; return hh->hook(hh, (void *)Color_HslToBgr555Pixel, (void *)every, NULL); }
