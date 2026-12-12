/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 M-Vave-OP1 contributors */
/* The audio ISR's idle paths (the audio plan, Phase 2.5): what they skip, hold in registers or look up renders bit for
 * bit as the code before them. Each scene runs in its own fork()ed child from boot state and is one 64-bit FNV-1a hash
 * of the mix (as union_test.c); tests/idle_golden.txt holds the hashes of the code before the change (written by that
 * code: GOLDEN_UPDATE=1, only ever from the code of before). No argument: the hashes are printed.
 *   build/host/idle_test [GOLDEN_FILE]
 *  1. SLICER (slicer.c slicer_track, slicer_track_sd: the usual idle block is one compare and the add): part 1 plays a
 *     chord, re-struck now and then, while its SLICER goes OFF -> GATE -> OFF -> STUT -> a retired END (plays as OFF)
 *     -> PUMP -> OFF, the chord let go (the silent part: the clock alone) and struck again under GATE; the tempo and
 *     the SWING change while it is OFF, so the step clock's boundaries fall where the clock of before put them from
 *     the values it read at each one. Part 3 (SPREAD on: slicer_track_sd) does the same with its own settings.
 *  2. GRAIN (eng_grain.c: a voice runs the grains of its list, not the twelve): three voices come and go on two parts
 *     (a note let go while its grains run, a fourth note steals a voice, a LEGATO retrigger keeps them, RAND high:
 *     reversed grains), SRC changes under the notes (gr_reset), the engine leaves for ANALOG with the notes held (the
 *     voices cut, their grains left) and comes back (the region's owners found again), notes again.
 *  3. ROOM (fx.c rev_room: comb after comb over the block, the allpasses' indices in registers): the REVERB's send
 *     on, SIZE and DAMP turned, the note let go (the tail runs out), the send off and on, the model to HALL and back
 *     (rev_switch: ROOM's last block fades out, its buffers cleared).
 *  4. the split (fx.c mix_split: the sets' costs from a table): for every keep mask and thousands of random costs
 *     (small ones too: ties; measured on either core, with and without a load of core 0's own), the mask it picks is
 *     the one a plain enumeration picks (every mask's parts summed one by one, the busier core as mix_split weighs it:
 *     core 0's parts, its own load and the hand-over against core 1's parts). No golden: an equality. */
static unsigned char idle_fpu = 1;
#define C1_FPU() idle_fpu                            /* fx.c mix_split: 0 keeps the FPU parts (mix_fpu_parts) here */
#define main hostsim_main
#include "hostsim.c"
#undef main
#include <sys/wait.h>

static uint64_t ih = 0xcbf29ce484222325ull;
static void iblock(void)
{
    int32_t o[2 * CTL];
    uint32_t i;
    mix_block(o, CTL);
    for (i = 0; i < 2u * CTL; i++) {
        ih ^= (uint32_t)o[i];
        ih *= 0x100000001B3ull;
    }
}
static void irun(uint32_t ms)
{
    uint32_t n = ms * (FS / 1000u) / CTL;
    while (n--)
        iblock();
}
static void chord_on(track_t *t, uint32_t base)
{
    input_on(t, base, 100);
    input_on(t, base + 4u, 90);
    input_on(t, base + 7u, 80);
}
static void chord_off(track_t *t, uint32_t base)
{
    input_off(t, base);
    input_off(t, base + 4u);
    input_off(t, base + 7u);
}
static void slicer_set(track_t *t, int mode, int pat, int rate, int depth)
{
    t->p[P_SLCR] = (int16_t)mode;
    t->p[P_SLPAT] = (int16_t)pat;
    t->p[P_SLRATE] = (int16_t)rate;
    t->p[P_SLDEPTH] = (int16_t)depth;
}

/* ------------------------------------------------------------ 1. SLICER --- */
static void scene_slicer(void)
{
    track_t *t1 = &trk[0], *t3 = &trk[2];
    uint32_t k;
    host_tracks_init();
    song.g[G_BPM] = 128;
    host_preset(t1, 0, 0);                              /* ANALOG */
    host_preset(t3, 0, 1);
    t3->p[P_VOICE] = V_POLY;
    t3->p[P_SPRD] = 90;                                 /* SPREAD: mix_spread, slicer_track_sd */
    t1->p[P_REV] = t3->p[P_REV] = 0;
    slicer_start();
    chord_on(t1, 57);
    chord_on(t3, 64);
    irun(300);                                          /* OFF */
    slicer_set(t1, SL_GATE, 6, 1, 120);
    slicer_set(t3, SL_GATE, 3, 2, 100);
    irun(400);
    slicer_set(t1, SL_OFF, 6, 1, 120);                  /* OFF: the gate's ramp runs out, then the clock alone */
    slicer_set(t3, SL_OFF, 3, 2, 100);
    irun(150);
    song.g[G_BPM] = 97;                                 /* .. the boundaries move while nothing listens */
    song.g[G_SWING] = 30;
    t1->p[P_SSWING] = 20;
    irun(200);
    for (k = 0; k < 2u; k++) {                          /* re-struck */
        chord_off(t1, 57);
        chord_on(t1, 57);
        irun(100);
    }
    slicer_set(t1, SL_STUT, 7, 2, 127);
    slicer_set(t3, SL_STUT, 9, 0, 110);
    irun(450);
    slicer_set(t1, 4, 7, 2, 127);                       /* a retired END value: OFF */
    slicer_set(t3, 5, 9, 0, 110);
    irun(200);
    song.g[G_BPM] = 140;
    irun(100);
    slicer_set(t1, SL_PUMP, 5, 6, 100);
    slicer_set(t3, SL_PUMP, 14, 1, 80);
    irun(400);
    slicer_set(t1, SL_OFF, 5, 6, 100);
    slicer_set(t3, SL_OFF, 14, 1, 80);
    chord_off(t1, 57);                                  /* let go: the silent part's clock (b 0) */
    chord_off(t3, 64);
    irun(700);
    slicer_set(t1, SL_GATE, 1, 0, 127);
    slicer_set(t3, SL_GATE, 2, 1, 127);
    irun(100);
    chord_on(t1, 50);
    chord_on(t3, 69);
    irun(400);
}

/* ------------------------------------------------------------ 2. GRAIN --- */
#define ENGI_GRAIN_ 8u
static void scene_grain(void)
{
    track_t *t1 = &trk[0], *t3 = &trk[2];
    host_tracks_init();
    host_preset(t1, ENGI_GRAIN_, 0);                    /* CLOUD PAD, SRC 0 */
    host_preset(t3, ENGI_GRAIN_, 1);                    /* GLITCH: RAND 90, reversed grains */
    t3->p[P_VOICE] = V_LEGATO;
    t1->p[P_E6] = 60;                                   /* RAND: some reversed */
    irun(800);                                          /* the index builds */
    chord_on(t1, 60);
    input_on(t3, 48, 100);
    irun(600);
    input_off(t1, 64);                                  /* a voice ends while its grains run */
    irun(300);
    input_on(t1, 71, 100);                              /* a fourth note: a voice stolen */
    input_on(t3, 55, 100);                              /* LEGATO: the voice retriggered, its grains kept */
    irun(400);
    t1->p[P_E0] = 1;                                    /* SRC: gr_reset under the notes */
    irun(500);
    host_preset_req(t1, 0, 0);                          /* ANALOG, the notes held: the voices cut, grains left */
    irun(400);
    chord_off(t1, 60);
    input_off(t1, 71);
    irun(400);
    chord_on(t1, 57);
    irun(300);
    chord_off(t1, 57);
    irun(500);
    host_preset_req(t1, ENGI_GRAIN_, 0);                /* back: the region as it was left */
    irun(300);
    chord_on(t1, 62);
    input_off(t3, 55);
    irun(700);
    chord_off(t1, 62);
    input_off(t3, 48);
    irun(900);
}

/* ------------------------------------------------------------- 3. ROOM --- */
static void scene_room(void)
{
    track_t *t1 = &trk[0], *t2 = &trk[1];
    host_tracks_init();
    host_preset(t1, TRK_DEF[1][0], TRK_DEF[1][1]);      /* the power-on pad */
    host_preset(t2, 0, 2);                              /* ANALOG */
    t1->p[P_REV] = 100;
    t2->p[P_REV] = 60;
    song.g[G_RTYPE] = 0;                                /* ROOM */
    song.g[G_RSIZE] = 20;
    song.g[G_RDAMP] = 0;
    chord_on(t1, 60);
    input_on(t2, 36, 110);
    irun(500);
    song.g[G_RSIZE] = 100;
    song.g[G_RDAMP] = 90;
    irun(300);
    chord_off(t1, 60);
    input_off(t2, 36);
    irun(900);                                          /* the tail */
    t1->p[P_REV] = 0;
    chord_on(t1, 55);
    irun(300);
    t1->p[P_REV] = 80;
    irun(300);
    song.g[G_RTYPE] = 2;                                /* HALL: ROOM's last block fades out (rev_switch), cleared */
    irun(300);
    song.g[G_RTYPE] = 0;
    irun(300);
    chord_off(t1, 55);
    irun(600);
}

/* ------------------------------------------------------- 4. the split --- */
/* fx.c mix_split without the table: every mask's cost summed from the parts one by one, 1 .. 15, the busier core as
 * mix_split weighs it (core 0: its parts, its own load fix, the hand-over; core 1: its parts) */
static uint32_t split_ref(const uint32_t *cost, uint32_t fix, uint32_t keep)
{
    uint32_t m, i, best = 0, all = 0, lo;
    for (i = 0; i < NPART; i++)
        all += cost[i];
    lo = fix + all;
    for (m = 1; m < 1u << NPART; m++) {
        uint32_t a = 0, w0, w;
        if (m & keep)
            continue;
        for (i = 0; i < NPART; i++)
            if (m >> i & 1u)
                a += cost[i];
        w0 = fix + all - a + C1_HAND;
        w = w0 > a ? w0 : a;
        if (w < lo) {
            lo = w;
            best = m;
        }
    }
    return best;
}
static int test_split(void)
{
    uint32_t keep, n, bad = 0, seed = 0x2545F491u, cases = 0, cost[NPART];
    host_tracks_init();
    eq_power_on();
    for (keep = 0; keep < 1u << NPART; keep++) {
        uint32_t k;
        for (k = 0; k < NPART; k++) {
            eqa.run[k] = (uint8_t)(keep >> k & 1u);     /* mix_fpu_parts: the parts kept here */
            trk[k].nr = 1;                              /* (a measure of a sounding part: it counts) */
        }
        idle_fpu = keep ? 0 : 1;
        for (n = 0; n < 4000u; n++) {
            uint32_t r, ref, got, c1m, fix;
            for (k = 0; k < NPART; k++) {
                seed ^= seed << 13;
                seed ^= seed >> 17;
                seed ^= seed << 5;
                r = seed;
                /* wide (a part's cost: 8 voices x 2 250 ticks), narrow (ties), small, one big part, equal parts */
                cost[k] = n % 5u == 0u ? (r & 7u) + 1u : n % 5u == 1u ? (k == (r & 3u) ? 17000u : 1u) :
                          n % 5u == 2u ? 500u + (r & 1u) : r % 18000u + 1u;
            }
            seed ^= seed << 13;
            seed ^= seed >> 17;
            seed ^= seed << 5;
            c1m = seed & 15u;                           /* measured on either core: the other core's slot is stale */
            fix = n & 1u ? seed >> 4 & 16383u : 0u;     /* core 0's own load, or none (the host: the symmetric case) */
            for (k = 0; k < NPART; k++) {
                ap_part_c0[k] = c1m >> k & 1u ? 31u : cost[k];
                ap_part_c1[k] = c1m >> k & 1u ? cost[k] : 31u;
            }
            ap.c1m = (uint8_t)c1m;
            ap.fixb = fix;
            ref = split_ref(cost, fix, keep);
            got = mix_split();
            if (ref != got) {
                if (bad < 10u)
                    printf("idle: split keep %u costs %u %u %u %u own %u: %u, the plain enumeration %u\n", keep, cost[0],
                           cost[1], cost[2], cost[3], fix, got, ref);
                bad++;
            }
            cases++;
        }
    }
    idle_fpu = 1;
    ap.c1m = 0;
    ap.fixb = 0;
    for (keep = 0; keep < NPART; keep++)
        ap_part_c0[keep] = ap_part_c1[keep] = 0, eqa.run[keep] = 0, trk[keep].nr = 0;
    printf("idle: the split's mask as the enumeration of before, %u cases, every keep mask ... %s\n", cases,
           bad ? "FAIL" : "ok");
    return bad != 0;
}

/* ------------------------------------------------------------------------- */
typedef struct { const char *name; void (*run)(void); } scene_t;
static const scene_t SCENES[] = {
    {"slicer_off_on_off", scene_slicer},
    {"grain_voices", scene_grain},
    {"room_send_size_damp", scene_room},
};

static uint64_t scene_fork(const scene_t *s)
{
    int fd[2];
    uint64_t h = 0;
    pid_t p;
    if (pipe(fd))
        return 0;
    if (!(p = fork())) {
        close(fd[0]);
        s->run();
        if (write(fd[1], &ih, sizeof ih) != (ssize_t)sizeof ih)
            _exit(2);
        _exit(0);
    }
    close(fd[1]);
    if (read(fd[0], &h, sizeof h) != (ssize_t)sizeof h)
        h = 0;
    close(fd[0]);
    waitpid(p, 0, 0);
    return h;
}

int main(int argc, char **argv)
{
    const char *gf = argc > 1 ? argv[1] : 0;
    char got[NELEM(SCENES)][80];
    uint32_t i, n = NELEM(SCENES), bad = 0;
    FILE *f;
    for (i = 0; i < n; i++)
        snprintf(got[i], sizeof got[i], "%s %016llx", SCENES[i].name, (unsigned long long)scene_fork(&SCENES[i]));
    if (!gf) {
        for (i = 0; i < n; i++)
            printf("%s\n", got[i]);
        return test_split();
    }
    if (getenv("GOLDEN_UPDATE")) {
        if (!(f = fopen(gf, "w")))
            return 1;
        fprintf(f, "# M-Vave-OP1 idle paths (tests/idle_test.c): scene, FNV-1a 64 of the mix, from the code before\n"
                   "# the audio plan's Phase 2.5 (rewrite only from that code).\n");
        for (i = 0; i < n; i++)
            fprintf(f, "%s\n", got[i]);
        fclose(f);
        printf("idle: %u hashes written to %s\n", n, gf);
        return test_split();
    }
    if (!(f = fopen(gf, "r"))) {
        printf("idle: no %s\n", gf);
        return 1;
    }
    for (i = 0; i < n; i++) {
        char ln[96];
        int ok;
        do {
            if (!fgets(ln, sizeof ln, f))
                ln[0] = 0;
        } while (ln[0] == '#');
        ln[strcspn(ln, "\n")] = 0;
        ok = !strcmp(ln, got[i]);
        printf("idle: %-56s %s ... %s\n", got[i], ok ? "as before" : ln, ok ? "ok" : "FAIL");
        bad += !ok;
    }
    fclose(f);
    bad += (uint32_t)test_split();
    printf("idle: %u scenes against %s, the split: %s\n", n, gf, bad ? "FAIL" : "ok");
    return bad != 0;
}
