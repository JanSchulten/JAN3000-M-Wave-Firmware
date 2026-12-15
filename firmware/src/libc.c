/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
/* The few libc routines the compiler may call implicitly (struct copies,
 * zeroing). Freestanding: no other libc.
 * memset and memcpy run inside the audio ISR (fx.c hall_up / hall_down copy the
 * half-band's histories every block, track_insert zeroes a starting DRIVE's
 * state, eq.c and dyn.c take their new terms) and in the flash paths (opstore.c,
 * project.c: whole 4 KB / 8 KB copies), so they move
 * 32-bit words where the pointers allow it: memset brings its destination to a
 * word boundary with a byte head; memcpy takes the word path only when source and
 * destination sit the same distance from a word boundary (the pi32v2 is not
 * assumed to take an unaligned 32-bit access), and both end with a byte tail.
 * Under two words, or a misaligned pair, the byte loop stays. memcpy copies
 * forwards in both paths, so a destination below an overlapping source still
 * comes out as the byte loop left it (no caller does that today: scene.c
 * scn_move is the one overlapping copy, with no memmove here). On the pi32v2 the
 * word loop is 3 instructions per word against 3 per byte (memset 2 per word
 * against 2 per byte); tests/libc_test.c checks both against the host's libc. */
void *memset(void *d, int c, unsigned n)
{
    unsigned char *p = d;
    if (n >= 8u) {
        uint32_t *w, v = (unsigned char)c * 0x01010101u;
        unsigned k;
        for (; (uintptr_t)p & 3u; n--)
            *p++ = (unsigned char)c;
        for (w = (uint32_t *)p, k = n >> 2; k--;)      /* (a count: the pi32v2's decrement-and-branch loop) */
            *w++ = v;
        p = (unsigned char *)w;
        n &= 3u;
    }
    while (n--)
        *p++ = (unsigned char)c;
    return d;
}

void *memcpy(void *d, const void *s, unsigned n)
{
    unsigned char *p = d;
    const unsigned char *q = s;
    if (n >= 8u && !(((uintptr_t)p ^ (uintptr_t)q) & 3u)) {
        uint32_t *w;
        const uint32_t *r;
        unsigned k;
        for (; (uintptr_t)p & 3u; n--)
            *p++ = *q++;
        for (w = (uint32_t *)p, r = (const uint32_t *)q, k = n >> 2; k--;)
            *w++ = *r++;
        p = (unsigned char *)w;
        q = (const unsigned char *)r;
        n &= 3u;
    }
    while (n--)
        *p++ = *q++;
    return d;
}

int memcmp(const void *a, const void *b, unsigned n)
{
    const unsigned char *p = a, *q = b;
    for (; n; n--, p++, q++)
        if (*p != *q)
            return *p - *q;
    return 0;
}

static int str_eq(const char *a, const char *b)
{
    while (*a && *a == *b) {
        a++;
        b++;
    }
    return *a == *b;
}

static unsigned str_len(const char *s)
{
    unsigned n = 0;
    while (s[n])
        n++;
    return n;
}

static void str_cpy(char *d, const char *s, unsigned max)
{
    unsigned i = 0;
    while (s[i] && i + 1 < max) {
        d[i] = s[i];
        i++;
    }
    d[i] = 0;
}

/* decimal with an optional fixed point: fmt_fix(buf, -63, 1) -> "-6.3" */
static void fmt_fix(char *b, int32_t v, int decimals)
{
    char t[12];
    int n = 0, neg = v < 0, i;
    uint32_t u = (uint32_t)(neg ? -v : v);
    do {
        t[n++] = (char)('0' + u % 10u);
        u /= 10u;
        if (n == decimals)
            t[n++] = '.';
    } while (u || n <= decimals);
    if (neg)
        t[n++] = '-';
    for (i = 0; i < n; i++)
        b[i] = t[n - 1 - i];
    b[n] = 0;
}

static void fmt_int(char *b, int32_t v) { fmt_fix(b, v, 0); }

static uint32_t rng_state = 0x1234567u;
static uint32_t rng(void)
{
    rng_state ^= rng_state << 13;
    rng_state ^= rng_state >> 17;
    rng_state ^= rng_state << 5;
    return rng_state;
}
