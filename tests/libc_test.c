/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 M-Vave-OP1 contributors */
/* The firmware's own memset / memcpy / memcmp (firmware/src/libc.c, the freestanding build's only libc; the audio
 * plan's phase 2.1 made the first two copy 32-bit words) against the host's C library, built with -fno-builtin so
 * the host compiler cannot swap the loops under test for its own.
 *   memcpy  every alignment of source and destination (0..3 bytes past a word boundary, the 16 pairs: the word path
 *           runs for the 4 pairs on the same offset, the byte loop for the other 12) at every length 0..64 and a few
 *           large ones (65 .. 4096: whole flash sectors), the source random with the destination its complement (every
 *           byte differs, so a byte left out shows) and the source a run of distinct bytes; the guard bytes before and
 *           after the destination untouched, the return value the destination.
 *   memset  the same alignments and lengths with 0, 0x5a, 0xff and the int's upper bits ignored (0x17f, -1 -> 0x7f, 0xff).
 *   forward a destination below an overlapping source, both on a word boundary, comes out as memmove leaves it (the
 *           byte loop's forward order, which the word loop keeps; no caller relies on it today, scene.c scn_move is
 *           the one overlapping copy).
 *   memcmp  equal, a first difference at each position of a short buffer, and the sign.
 * Built and run by tests/run_tests.sh. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define memset felucca_memset
#define memcpy felucca_memcpy
#define memcmp felucca_memcmp
#include "../firmware/src/libc.c"
#undef memset
#undef memcpy
#undef memcmp

#define GUARD 16u                              /* untouched bytes either side of the destination */
#define BIG 4096u                              /* the largest copy: a flash sector (opstore.c, project.c) */
static const unsigned LENS_BIG[] = { 65, 100, 127, 128, 129, 255, 256, 1000, 1023, 2048, 4095, 4096 };
static unsigned char src_buf[BIG + 8], dst_a[BIG + 2 * GUARD + 8], dst_b[BIG + 2 * GUARD + 8];
static int bad, checks;
static uint32_t seed = 0x2545f491u;
static unsigned char rnd(void)
{
    seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5;
    return (unsigned char)(seed >> 8);
}
static void ck(const char *what, int ok)
{
    checks++;
    if (!ok) {
        bad++;
        printf("libc: %s FAIL\n", what);
    }
}

/* one memcpy: src_buf + sa -> dst + GUARD + da, n bytes; pattern 0 random source / complemented destination,
 * pattern 1 a run of distinct bytes; the whole destination buffer against the host's result */
static int one_copy(unsigned sa, unsigned da, unsigned n, int pattern)
{
    unsigned i, total = n + 2 * GUARD + 8;
    unsigned char *d = dst_a + GUARD + da, *e = dst_b + GUARD + da;
    for (i = 0; i < n + 8; i++)
        src_buf[i] = pattern ? (unsigned char)(i * 37u + 11u) : rnd();
    for (i = 0; i < total; i++)
        dst_a[i] = rnd();
    if (!pattern)
        for (i = 0; i < n; i++)
            d[i] = (unsigned char)~src_buf[sa + i];
    memcpy(dst_b, dst_a, total);
    memcpy(e, src_buf + sa, n);                                     /* the host's */
    return felucca_memcpy(d, src_buf + sa, n) == d && memcmp(dst_a, dst_b, total) == 0;
}

static int one_set(unsigned da, unsigned n, int c)
{
    unsigned i, total = n + 2 * GUARD + 8;
    unsigned char *d = dst_a + GUARD + da, *e = dst_b + GUARD + da;
    for (i = 0; i < total; i++)
        dst_a[i] = rnd();
    memcpy(dst_b, dst_a, total);
    memset(e, c, n);
    return felucca_memset(d, c, n) == d && memcmp(dst_a, dst_b, total) == 0;
}

int main(void)
{
    static const int FILLS[] = { 0, 0x5a, 0xff, 0x17f, -1 };
    unsigned sa, da, n, k, c;
    char what[96];
    for (sa = 0; sa < 4; sa++)
        for (da = 0; da < 4; da++) {
            int ok = 1;
            for (n = 0; n <= 64 && ok; n++)
                ok = one_copy(sa, da, n, 0) && one_copy(sa, da, n, 1);
            sprintf(what, "memcpy src+%u dst+%u, lengths 0..64 (stopped at %u)", sa, da, n - 1);
            ck(what, ok);
            ok = 1;
            for (k = 0; k < sizeof LENS_BIG / sizeof LENS_BIG[0] && ok; k++)
                ok = one_copy(sa, da, LENS_BIG[k], 0) && one_copy(sa, da, LENS_BIG[k], 1);
            sprintf(what, "memcpy src+%u dst+%u, large lengths (stopped at %u)", sa, da, LENS_BIG[k - 1]);
            ck(what, ok);
        }
    for (da = 0; da < 4; da++)
        for (c = 0; c < sizeof FILLS / sizeof FILLS[0]; c++) {
            int ok = 1;
            for (n = 0; n <= 64 && ok; n++)
                ok = one_set(da, n, FILLS[c]);
            for (k = 0; k < sizeof LENS_BIG / sizeof LENS_BIG[0] && ok; k++)
                ok = one_set(da, LENS_BIG[k], FILLS[c]);
            sprintf(what, "memset dst+%u, %d, lengths 0..64 and large", da, FILLS[c]);
            ck(what, ok);
        }
    {   /* forward overlap: dst = src - 4 and - 8, both word-aligned, 100 bytes */
        unsigned gap, ok = 1;
        for (gap = 4; gap <= 8 && ok; gap += 4) {
            for (n = 0; n < 128; n++)
                dst_a[n] = dst_b[n] = rnd();
            memmove(dst_b + 16 - gap, dst_b + 16, 100);
            felucca_memcpy(dst_a + 16 - gap, dst_a + 16, 100);
            ok = memcmp(dst_a, dst_b, 128) == 0;
        }
        ck("memcpy forward overlap (dst 4 and 8 below src) as memmove", ok);
    }
    {   /* memcmp: equal, each first difference, the sign; byte 0x80 against 0x7f must be positive (unsigned) */
        unsigned i, ok = 1;
        for (n = 0; n < 32; n++)
            src_buf[n] = dst_a[n] = (unsigned char)(n * 5u + 3u);
        ok = felucca_memcmp(src_buf, dst_a, 32) == 0 && felucca_memcmp(src_buf, dst_a, 0) == 0;
        for (i = 0; i < 32 && ok; i++) {
            dst_a[i] ^= 0x80u;
            ok = (felucca_memcmp(src_buf, dst_a, 32) > 0) == (memcmp(src_buf, dst_a, 32) > 0) &&
                 (felucca_memcmp(src_buf, dst_a, i) == 0);
            dst_a[i] ^= 0x80u;
        }
        ck("memcmp: equal, first difference at each position, unsigned order", ok);
    }
    printf("libc: %d checks, %d failed\n", checks, bad);
    return bad != 0;
}
