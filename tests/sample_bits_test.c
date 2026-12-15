/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 M-Vave-OP1 contributors */
/* SAMPLE's BITS (E2, eng_sample.c sample_render): the bit reduction at every value. No SAMPLE preset sets BITS, so
 * the golden renders (tests/regress.c) and the UBSan render stage never reach its line; this test does. BITS 0..127
 * (BITS / 10 bits rounded off to the nearest step: 0 = clean, 120..127 = 12) x DRV 0 / 64 / 127 x CUT 127 / 40, on
 * SAMPLE's first preset (PIANO) on track 0: a 6-note POLY chord held 300 blocks and released for 300, through
 * mix_block. Each render in its own fork()ed child from boot state (host_tracks_init does not clear all a render
 * leaves: in one process a render's hash depends on the renders before it), the mix's bytes one 64-bit FNV-1a hash
 * (768 renders, ~2 s; ~4 s under UBSan).
 *   1. the hashes against GOLDEN_FILE (tests/sample_bits_golden.txt): a line for each step of the rounding
 *      (BITS0..9 .. BITS120..127, its renders' hashes folded in order) and ALL (every render, BITS outermost); written
 *      by this test built against the code before the rounding's left shift became a multiplication (a747f55,
 *      GOLDEN_UPDATE=1): a rounding that moved one sample changes a line.
 *   2. what needs no golden: a step's values render alike (only BITS / 10 is used), and every step past 0
 *      renders apart from BITS 0 at each DRV and CUT (the rounding is reached, and it does something there).
 *   3. tests/run_tests.sh builds it a second time with -fsanitize=undefined -fno-sanitize-recover (the UBSan stage):
 *      the samples are signed, and the old `>> sh) << sh` shifted a negative one to the left (undefined; the house
 *      form is `>> sh) * (1 << sh)`, which clang compiles to the same shift). The child stops at the line, and the
 *      test with it.
 * env: GOLDEN_UPDATE=1 rewrites GOLDEN_FILE (only from the code before: the point is the comparison). */
#define main hostsim_main
#include "hostsim.c"
#undef main
#include <sys/wait.h>

#define SB_STEPS 13u                              /* BITS / 10 over 0..127 */

static int bad;
static int ck(const char *what, int ok)
{
    printf("sample_bits: %-100s %s\n", what, ok ? "ok" : "FAIL");
    bad += !ok;
    return ok;
}

static uint64_t fnv(uint64_t h, int32_t v)
{
    uint32_t q;
    for (q = 0; q < 4u; q++) {
        h ^= ((uint32_t)v >> (8u * q)) & 0xFFu;
        h *= 0x100000001B3ull;
    }
    return h;
}

/* one render: BITS b, DRV, CUT on SAMPLE's preset 0, the chord on and off; the mix's hash (in the child) */
static uint64_t render_here(int16_t b, int16_t drv, int16_t cut)
{
    static const uint8_t NOTES[6] = {36, 48, 55, 60, 72, 84};
    uint64_t h = 0xcbf29ce484222325ull;
    int32_t o[2 * CTL];
    uint32_t i, k;
    host_tracks_init();
    host_preset(&trk[0], ENGI_SAMPLE, 0);
    trk[0].p[P_E2] = b;
    trk[0].p[P_E6] = drv;
    trk[0].p[P_E4] = cut;
    trk[0].p[P_VOICE] = V_POLY;
    for (i = 0; i < 6u; i++)
        trk_note_on(&trk[0], NOTES[i], 40u + 15u * i);
    for (k = 0; k < 600u; k++) {
        if (k == 300u)
            for (i = 0; i < 6u; i++)
                trk_note_off(&trk[0], NOTES[i]);
        mix_block(o, CTL);
        for (i = 0; i < 2u * CTL; i++)
            h = fnv(h, o[i]);
    }
    return h;
}

/* the render from boot state in a fork()ed child; 0 in *ok when the child did not finish (UBSan stops it) */
static uint64_t render(int16_t b, int16_t drv, int16_t cut, int *ok)
{
    pid_t pid;
    int fd[2], st = 0;
    uint64_t h = 0;
    if (pipe(fd))
        return *ok = 0, 0;
    fflush(stdout);                               /* (a child UBSan stops flushes its copy of the buffer) */
    if (!(pid = fork())) {
        close(fd[0]);
        h = render_here(b, drv, cut);
        _exit(write(fd[1], &h, 8) != 8);
    }
    close(fd[1]);
    if (read(fd[0], &h, 8) != 8)
        *ok = 0;
    close(fd[0]);
    if (waitpid(pid, &st, 0) != pid || !WIFEXITED(st) || WEXITSTATUS(st))
        *ok = 0;
    return h;
}

int main(int argc, char **argv)
{
    static const int16_t DRV[3] = {0, 64, 127}, CUT[2] = {127, 40};
    static uint64_t hs[128][3][2];
    static char got[SB_STEPS + 1u][80];
    const char *gf = argc > 1 ? argv[1] : 0;
    uint64_t all = 0xcbf29ce484222325ull, step[SB_STEPS];
    uint32_t b, d, c, i, n = 0;
    int alike = 1, apart = 1, done = 1;
    FILE *f;
    if (!ck("ENGINES[ENGI_SAMPLE] is SAMPLE (the engine this test renders)", ENGINES[ENGI_SAMPLE] == &ENG_SAMPLE))
        return 1;
    for (i = 0; i < SB_STEPS; i++)
        step[i] = 0xcbf29ce484222325ull;
    for (b = 0; b < 128u; b++)
        for (d = 0; d < 3u; d++)
            for (c = 0; c < 2u; c++) {
                uint64_t h = hs[b][d][c] = render((int16_t)b, DRV[d], CUT[c], &done);
                if (!done) {
                    char what[80];
                    snprintf(what, sizeof what, "the render of BITS %u DRV %d CUT %d finished (UBSan stops it there)",
                             b, DRV[d], CUT[c]);
                    ck(what, 0);
                    printf("sample_bits_test: FAILED\n");
                    return 1;
                }
                for (i = 0; i < 64u; i += 8u)     /* the render's hash into its step's, a byte at a time */
                    step[b / 10u] = (step[b / 10u] ^ ((h >> i) & 0xFFu)) * 0x100000001B3ull;
                all ^= h;
                all *= 0x100000001B3ull;
            }
    for (i = 0; i < SB_STEPS; i++)
        snprintf(got[n++], 80, "BITS%u..%u %016llx", 10u * i, i < SB_STEPS - 1u ? 10u * i + 9u : 127u,
                 (unsigned long long)step[i]);
    snprintf(got[n++], 80, "ALL %016llx", (unsigned long long)all);
    if (gf && getenv("GOLDEN_UPDATE")) {
        if (!(f = fopen(gf, "w")))
            return 1;
        for (i = 0; i < n; i++)
            fprintf(f, "%s\n", got[i]);
        fclose(f);
        printf("sample_bits_test: %u hashes written to %s\n", n, gf);
        return 0;
    }
    if (gf) {
        char line[80];
        uint32_t seen = 0;
        if (!(f = fopen(gf, "r"))) {
            printf("sample_bits_test: no %s\n", gf);
            return 1;
        }
        while (fgets(line, sizeof line, f)) {
            line[strcspn(line, "\n")] = 0;
            for (i = 0; i < n; i++)
                if (!strncmp(line, got[i], strcspn(got[i], " ") + 1u)) {
                    ck(got[i], !strcmp(line, got[i]));
                    seen++;
                }
        }
        fclose(f);
        ck("every step and ALL have their hash in the file", seen == n);
    } else
        for (i = 0; i < n; i++)
            printf("%s\n", got[i]);
    for (b = 0; b < 128u; b++)
        for (d = 0; d < 3u; d++)
            for (c = 0; c < 2u; c++) {
                alike &= hs[b][d][c] == hs[b / 10u * 10u][d][c];
                apart &= b < 10u || hs[b][d][c] != hs[0][d][c];
            }
    ck("a step's values render alike (BITS / 10), at each DRV and CUT", alike);
    ck("every step past BITS 0..9 renders apart from BITS 0 (the rounding reached), at each DRV and CUT", apart);
    printf("sample_bits_test: %s\n", bad ? "FAILED" : "all ok");
    return bad ? 1 : 0;
}
