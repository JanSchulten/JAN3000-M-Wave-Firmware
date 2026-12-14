/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 gospodindilly-ops
 * Copyright (C) 2026 M-Vave-OP1 contributors */
/* The second core (fx.c mix_block, docs/DUALCORE_PLAN.md) on the host, from Felucca 1.6.1's tests/dualcore_test.c (after
 * Jangada's, github.com/zednaked/jangada, GPL-3.0), on M-Vave-OP1's engines and track chain. Four parts of the same
 * engine at once (every preset of every engine: the Plaits engines, FM6, VDRUM, ACID, ANALOG2 too), and mixes of
 * different engines; every part with something that keeps state of its own while it renders: the DRIVE (most parts),
 * the EQ (parts 0 and 2: the mono sum, a SPREAD part's side), the SLICER and the SHIMMER send (part 1), SPREAD (part 2),
 * the matrix with LFO S&H, which draws from the shared generator (part 0) or the part's own (part 3), ENV SYNC (part
 * 0); REV / ECHO THROW and the FX layer's mutes (a solo) for a while; and PHYS's model changed under a sounding note.
 * M-Vave-OP1: the scenes with the REVERB on HALL hand its kernel and the SHIMMER's to the second core too (fx.c
 * hall_job, beside the parts; a block late on either core).
 * Each scene is rendered on one core, and again with a thread as core 1 (tests/c1_host.h) taking every split of the
 * parts in turn, the firmware's own choice (mix_split) and fixed splits. The outputs must be bit for bit the same;
 * built with -fsanitize=thread (run_tests.sh TSAN=1), nothing two parts share may be touched by both at once. Built
 * with -DDUALCORE_BREAK, the parts' own copies are put back into one (core.h C1_PI 0): the mixes must then differ, or
 * the test proves nothing (run_tests.sh runs both).
 *   build/host/dualcore_test          SCENE=text: only the scenes whose name holds it */
#include "c1_host.h"
#ifdef DUALCORE_BREAK
#define C1_PI(t) 0u                                 /* the parts' copies put back into one (the matrix, SPREAD): the
                                                     * test must see it */
#define C1_SC(sc) 0u                                /* .. and the cores' Plaits scratch (plaits_voice.c PLV): a voice
                                                     * split's two halves then share it */
#endif
#define main hostsim_main
#include "hostsim.c"
#undef main

#define SECS 3u

typedef struct { const char *name; uint8_t eng[NPART], pre[NPART]; uint8_t morph, hall; } scen_t;   /* (hall 1: REVERB
                                                     * HALL, its kernel and the SHIMMER's on the second core; 2: HALL alone;
                                                     * 3: 1 with FX1 the CLOUD, its stereo added to HALL's after the kernel) */

static int32_t peak[NPART];                         /* each part's loudest (track_t.peak), for the check */

static void part_setup(track_t *t, uint32_t k, uint32_t e)
{
    t->p[P_ITYPE] = (int16_t)((k * 4u + e) % IT_N);  /* the DRIVE on most parts (its own state, ins[]) */
    t->p[P_IA] = 70;
    t->p[P_IMIX] = 90;
    t->p[P_REV] = (int16_t)(20 + 10 * k);
    t->p[P_DLY] = (int16_t)(10 * k);
    t->p[P_CHOR] = (int16_t)(30 - 5 * k);
    if (k == 0u) {
        t->p[P_ESYNC] = 1;                          /* ENV SYNC: t->esync_k */
        t->p[P_LWAVE] = 4;                          /* S&H: lfo_rand, the shared generator (parts 0..2) */
        t->p[P_LRATE] = 110;
        t->p[P_LD_FLT] = 20;
        eq_set[k][1] = (eq_band_t){56, 12, EQT_BELL, 2};   /* the EQ: a bell +6 dB (eqa, its own) */
    }
    if (k == 1u) {
        t->p[P_SLCR] = 1;                           /* the SLICER: sl[1] */
        t->p[P_SLDEPTH] = 100;
        t->p[P_SHIM] = 90;                          /* the SHIMMER send (send_sh, the sums' flag) */
    }
    if (k == 2u) {
        t->p[P_SPRD] = 100;                         /* SPREAD: t->spread_on, its buffer */
        eq_set[k][3] = (eq_band_t){80, 0, EQT_LP, 4};   /* the EQ's LP on the mono sum and the side */
    }
    if (k == 3u) {
        t->p[P_LWAVE] = 4;                          /* S&H (part 3: its own generator) into the matrix */
        t->p[P_LRATE] = 100;
        t->p[P_M1SRC] = MS_SH;
        t->p[P_M1DST] = MD_CUT;
        t->p[P_M1AMT] = 40;
        t->p[P_M2SRC] = MS_LFO;
        t->p[P_M2DST] = MD_RATE;                    /* (a per-block destination: t->p while it renders) */
        t->p[P_M2AMT] = 20;
        t->p[P_SHIM] = 40;
    }
}

static uint64_t render(const scen_t *sc, int dual, const char *mask)
{
    static const uint8_t CH[3] = {0, 7, 12};
    uint64_t h = 0xCBF29CE484222325ull;
    uint32_t f, k, i, both = 0;
    int32_t o[2 * CTL];
    host_tracks_init();
    eq_power_on();
    c1h_off = !dual;
    voice_two = 1;                                  /* the two-core voice budget (voice.c), on the reference too */
    if (mask)
        setenv("C1_MASK", mask, 1);
    for (k = 0; k < NPART; k++) {
        host_preset(&trk[k], sc->eng[k], sc->pre[k]);
        part_setup(&trk[k], k, sc->eng[k]);
    }
    if (sc->hall) {                                 /* (M-Vave-OP1: the hall kernels in the job, fx.c hall_job) */
        song.g[G_RTYPE] = 2;
        for (k = 0; sc->hall == 2u && k < NPART; k++)
            trk[k].p[P_SHIM] = 0;
        if (sc->hall == 3u) {                           /* (fx1.c cloud_side: hl.sd's other writer) */
            fx1s.type = FX1_CLOUD;
            fx1s.size = 50; fx1s.dens = 80; fx1s.spread = 60; fx1s.pitch = 0; fx1s.rnd = 10; fx1s.fdbk = 30; fx1s.mix = 100;
        }
    }
    eq_poll();                                      /* (the main loop's: the EQ's sets to the ISR) */
    for (f = 0; f < SECS * FS; f += CTL) {
        uint32_t ms = f / (FS / 1000u);
        for (k = 0; k < NPART; k++) {
            uint32_t on = 100u + 330u * k, off = on + 1400u, base = 48u + 5u * k;
            if (sc->morph == 2u && k == 0u) {       /* eight notes at once on part 0 (the two-core budget: 7 sound) */
                if (ms == on)
                    for (i = 0; i < 8u; i++)
                        trk_note_on(&trk[0], base + 3u * i, 100);
                if (ms == off)
                    for (i = 0; i < 8u; i++)
                        trk_note_off(&trk[0], base + 3u * i);
                continue;
            }
            if (ms == on || ms == on + 700u)
                for (i = 0; i < 2u; i++)
                    trk_note_on(&trk[k], base + CH[i + (ms != on)], 90 + 10 * k);
            if (ms == off)
                for (i = 0; i < 3u; i++)
                    trk_note_off(&trk[k], base + CH[i]);
        }
        if (sc->morph == 1u && ms == 600u)          /* PHYS: MODEL changed under a sounding note (phys_render) */
            trk[0].p[P_E0] = (int16_t)((trk[0].p[P_E0] + 1) % PM_COUNT);
        perf_held = ms >= 1200u && ms < 1700u ? PF_BIT(PF_RTHR) | PF_BIT(PF_ETHR) : 0u;   /* THROW: perf_throw */
        perf_solo = ms >= 1900u && ms < 2200u ? 5u : 0u;   /* parts 1 and 3 muted a while: perf_mute(_sd) */
        mix_block(o, CTL);
        both += cld.live && hl.side && idl.rev_nz;      /* (the CLOUD's grains, their stereo onto HALL's awake: cloud_side
                                                     * took cld.side back) */
        for (k = 0; k < NPART; k++)
            if (trk[k].peak > peak[k])
                peak[k] = trk[k].peak;
        for (i = 0; i < 2u * CTL; i++) {
            uint32_t u = (uint32_t)o[i];
            for (k = 0; k < 4u; k++) {
                h ^= (u >> (8u * k)) & 0xFFu;
                h *= 0x100000001B3ull;
            }
        }
    }
    if (sc->hall == 3u && both < 100u) {               /* (a CLOUD that never met HALL proves nothing) */
        printf("dualcore: %-34s the CLOUD beside HALL in %u blocks only\n", sc->name, both);
        h = 0;
    }
    return h;
}

/* in a child of its own: every render starts from the state at boot */
static uint64_t render_fork(const scen_t *sc, int dual, const char *mask, uint32_t *taken)
{
    int fd[2];
    uint64_t h = 0;
    pid_t pid;
    if (pipe(fd))
        return 0;
    pid = fork();
    if (!pid) {
        h = render(sc, dual, mask);
        if (write(fd[1], &h, sizeof h) != sizeof h || write(fd[1], peak, sizeof peak) != sizeof peak ||
            write(fd[1], &c1h_taken, sizeof c1h_taken) != sizeof c1h_taken)
            _exit(2);
        _exit(0);
    }
    close(fd[1]);
    if (read(fd[0], &h, sizeof h) != sizeof h || read(fd[0], peak, sizeof peak) != sizeof peak ||
        read(fd[0], taken, sizeof *taken) != sizeof *taken)
        h = 0;
    close(fd[0]);
    waitpid(pid, 0, 0);
    return h;
}

/* the split (fx.c mix_split) from the parts' measured ticks (aprof.c: the last block's on whichever core had it, the
 * test's hook: ap_part_c0 / ap_part_c1 and the mask ap.c1m, as the ISR leaves them). When C1_FPU is 0, Plaits,
 * ACID and parts with active EQ stay on core 0. A part with voices sounding now and nr == 0 was silent in the
 * last block, so the split uses the voice cost estimate. */
static uint32_t split_of(const uint8_t eng[NPART], const uint32_t cost[NPART], uint32_t c1m, uint32_t eq, uint32_t fpu)
{
    uint32_t k, m;
    host_tracks_init();
    eq_power_on();
    for (k = 0; k < NPART; k++) {
        trk[k].engine = eng[k];
        trk[k].nr = 1;
        ap_part_c0[k] = c1m >> k & 1u ? 7u : cost[k];   /* (the other core's slot: stale, must not count) */
        ap_part_c1[k] = c1m >> k & 1u ? cost[k] : 7u;
        eqa.run[k] = (uint8_t)(eq >> k & 1u);
    }
    ap.c1m = (uint8_t)c1m;
    c1h_fpu = (uint8_t)fpu;
    m = mix_split();
    c1h_fpu = 1;
    ap.c1m = 0;
    for (k = 0; k < NPART; k++)
        ap_part_c0[k] = ap_part_c1[k] = 0, eqa.run[k] = 0, trk[k].nr = 0;
    return m;
}
static uint32_t vsplit_test(void);
static uint32_t split_test(void)
{
    static const uint8_t MIX[NPART] = {ENGI_WSHAPE, 0, 0, 0}, INT[NPART] = {0, 14, 0, 14},
                         FPU[NPART] = {ENGI_WSHAPE, ENGI_HARMON, ENGI_ACID, ENGI_SWARM},
                         LOAD[NPART] = {ENGI_SWARM, ENGI_PRTCL, 8, ENGI_VDRUM};
    static const uint32_t C1[NPART] = {900, 300, 300, 300}, C2[NPART] = {300, 300, 300, 300},
                          NOGAIN[NPART] = {50, 50, 50, 50},
                          /* the full-load scene of 2026-12-12 (docs/MESSLAUF_1.md): p1 SWARM 404 us, p2 PRTCL 663,
                           * p3 GRAIN 332, p4 VDRUM 95 a half, in ticks a block */
                          DEV[NPART] = {2424, 3978, 1992, 570},
                          /* 2026-12-13, no USB audio: p1..p4 418, 602, 374, 115 us per half, 24 ticks/us / 4 blocks */
                          RUN2[NPART] = {2508, 3612, 2244, 690};
    uint32_t bad = 0, m, k;
    m = split_of(MIX, C1, 0, 0, 1);
    if (m != 1u) bad++, printf("dualcore: split, FPU right: WSHAPE against three ANALOG: the heavy part goes over (1), is %u   FAIL\n", m);
    m = split_of(MIX, C1, 0, 0, 0);
    if (m != 14u) bad++, printf("dualcore: split, FPU unknown: the WSHAPE part must stay (14), is %u   FAIL\n", m);
    m = split_of(INT, C2, 0, 1u << 2, 0);
    if (!m || (m & 4u)) bad++, printf("dualcore: split, FPU unknown: the part with an EQ must stay, is %u   FAIL\n", m);
    m = split_of(INT, C2, 0, 0, 0);
    if (!m) bad++, printf("dualcore: split, FPU unknown: integer parts are split as ever, is 0   FAIL\n");
    m = split_of(FPU, C1, 0, 0, 0);
    if (m) bad++, printf("dualcore: split, FPU unknown: four FPU parts all stay (0), is %u   FAIL\n", m);
    m = split_of(FPU, C1, 0, 0, 1);
    if (!m) bad++, printf("dualcore: split, FPU right: four FPU parts are split, is 0   FAIL\n");
    if (!bad)
        printf("dualcore: until core 1's FPU is checked, the parts that compute on it stay on core 0   ok\n");
    /* the measured ticks steer it: the part that was on core 1 last block is read from core 1's slot */
    m = split_of(MIX, C1, 1u, 0, 1);
    if (m != 1u) bad++, printf("dualcore: split: the heavy part's ticks from core 1's slot (it was there), is %u   FAIL\n", m);
    m = split_of(MIX, C1, 14u, 0, 1);
    if (m != 1u) bad++, printf("dualcore: split: the light parts' ticks from core 1's slot (they were there), is %u   FAIL\n", m);
    /* The 1 189 us of events, FX, master and out are outside the parallel render. The cheapest render pairs
     * SWARM + GRAIN with PRTCL + VDRUM (792 vs 717 us), regardless of the core each pair gets. */
    ap.half[AP_EV] = 183u * 24u;
    ap.half[AP_FX] = 806u * 24u;
    ap.half[AP_MASTER] = 181u * 24u;
    ap.half[AP_OUT] = 19u * 24u;
    ap_half_end();
    m = split_of(LOAD, RUN2, 0, 0, 1);
    ap.reset = 1;
    ap_half_end();
    if (m != 5u && m != 10u)
        bad++, printf("dualcore: run 2 critical path: expected mask 5 or 10, got %u   FAIL\n", m);
    m = split_of(LOAD, DEV, 6u, 0, 1);
    if (m != 5u && m != 10u)
        bad++, printf("dualcore: run 1 critical path with mixed tick sources: expected mask 5 or 10, got %u   FAIL\n", m);
    /* Two parts on each core save 100 ticks, exactly the hand-over cost. */
    m = split_of(LOAD, NOGAIN, 0, 0, 1);
    if (m)
        bad++, printf("dualcore: no split at the hand-over cost: expected mask 0, got %u   FAIL\n", m);
    /* nothing measured (the host, the first block): the estimate from the voices sounding, ENG_VCOST */
    {
        static const uint32_t Z[NPART] = {0, 0, 0, 0};
        host_tracks_init();
        for (k = 0; k < 3u; k++)
            trk[1].v[k].active = 1;                     /* three ANALOG voices on part 1 */
        trk[0].v[0].active = 1;                         /* one WSHAPE voice on part 0: 1 125 against 1 102 + 150 */
        m = split_of(MIX, Z, 0, 0, 1);
        memset(trk, 0, sizeof trk);
        host_tracks_init();
        if (m != 1u && m != 2u) bad++, printf("dualcore: split: nothing measured, the estimate from the voices (1 or 2), is %u   FAIL\n", m);
    }
    /* a part silent last block (nr 0) whose voices started this block: the measure says a cleared buffer, the estimate
     * counts (8 HRMNC voices 12 000 against the measured 100 of the others) */
    host_tracks_init();
    for (k = 0; k < NVOICE; k++)
        trk[1].v[k].active = 1;
    for (k = 0; k < NPART; k++)
        trk[k].engine = k == 1u ? ENGI_HARMON : 0, ap_part_c0[k] = 100u, trk[k].nr = k != 1u;
    m = mix_split();
    for (k = 0; k < NPART; k++)
        ap_part_c0[k] = 0;
    memset(trk, 0, sizeof trk);
    host_tracks_init();
    /* (HRMNC: its voices may split, 2.8b: four of the eight go over with parts 0 and 2, 12 350 - 6 072 here against
     * 200 + 6 072 there, closer than the part whole either way) */
    if ((m & 15u) != 5u || (m >> 14 & 3u) != 1u || (m >> 16) != 15u)
        bad++, printf("dualcore: split: a chord struck on a silent part: its estimate counts, four of its voices over (5, part 1, voices 0..3), is %x   FAIL\n", m);
    if (!bad)
        printf("dualcore: render critical path, hand-over and fallback to estimated ticks   ok\n");
    return bad + vsplit_test();
}

/* a part's voices on both cores (2.8b, fx.c mix_split's second half): a HRMNC part with eight voices measured at
 * 12 000 ticks (1 500 a voice) beside three cheap parts of 300 */
static uint32_t vsplit_of(uint32_t eng, uint32_t nvoices, uint32_t spread, uint32_t fpu)
{
    uint32_t k, m;
    memset(trk, 0, sizeof trk);
    host_tracks_init();
    eq_power_on();
    for (k = 0; k < NPART; k++) {
        trk[k].engine = (uint8_t)(k ? 0u : eng);
        trk[k].nr = (uint8_t)(k ? 1u : nvoices);
        ap_part_c0[k] = k ? 300u : 12000u;
        trk[k].p[P_VOICE] = V_POLY;
    }
    for (k = 0; k < nvoices; k++)
        trk[0].v[k].active = 1;
    trk[0].p[P_SPRD] = (int16_t)spread;
    c1h_fpu = (uint8_t)fpu;
    m = mix_split();
    c1h_fpu = 1;
    for (k = 0; k < NPART; k++)
        ap_part_c0[k] = 0;
    memset(trk, 0, sizeof trk);
    host_tracks_init();
    return m;
}
static uint32_t vsplit_test(void)
{
    uint32_t bad = 0, m;
    /* Four voices plus one cheap part on core 1 gives 6 300 against 6 600. Sending two cheap parts instead swaps
     * those costs, so the first mask wins. Sending the part whole would take 12 000 ticks before hand-over. */
    m = vsplit_of(ENGI_HARMON, 8, 0, 1);
    if ((m & 15u) != 2u || (m >> 14 & 3u) != 0u || (m >> 16) != 15u)
        bad++, printf("dualcore: voices: 8 HRMNC voices beside three cheap parts: expected mask 2, part 0, voices 0..3, got %x   FAIL\n", m);
    /* the voices must be ones sounding: 4 of 4 active */
    m = vsplit_of(ENGI_HARMON, 4, 0, 1);
    if ((m >> 16) & ~15u)
        bad++, printf("dualcore: voices: only voices sounding go over (4 active), is %x   FAIL\n", m);
    /* not for an engine whose voices share the part's state (SWARM: its random numbers), nor a SPREAD part, nor with
     * the second core's FPU unknown: the split by parts alone */
    m = vsplit_of(ENGI_SWARM, 8, 0, 1);
    if (m >> 14) bad++, printf("dualcore: voices: SWARM's voices never split (its part's random numbers), is %x   FAIL\n", m);
    m = vsplit_of(ENGI_HARMON, 8, 100, 1);
    if (m >> 14) bad++, printf("dualcore: voices: a SPREAD part's voices never split, is %x   FAIL\n", m);
    m = vsplit_of(ENGI_HARMON, 8, 0, 0);
    if (m >> 14) bad++, printf("dualcore: voices: the second core's FPU unknown: no voice split, is %x   FAIL\n", m);
    if (!bad)
        printf("dualcore: a part's voices on both cores where that leaves the busier core lower; never for SWARM, SPREAD or an unknown FPU   ok\n");
    return bad;
}

int main(void)
{
    static scen_t sc[256];
    static char names[256][40];
    static const char *const MASKS[] = {"rot", "auto", "5", "10", "3", "12", "1", "v0:170", "v1:85", "v2:255", "v3:1"};
    uint32_t n = 0, e, i, k, g, fail = 0;
    for (e = 0; e < NENGINES; e++) {                    /* every preset: four parts at a time */
        if (!eng_ok(e))                                 /* (a retired number) */
            continue;
        for (g = 0; g * NPART < ENGINES[e]->npresets; g++) {
            snprintf(names[n], sizeof names[n], "4 x %s %u..%u", ENGINES[e]->name, g * NPART, g * NPART + NPART - 1u);
            sc[n].name = names[n];
            for (k = 0; k < NPART; k++) {
                sc[n].eng[k] = (uint8_t)e;
                sc[n].pre[k] = (uint8_t)((g * NPART + k) % ENGINES[e]->npresets);
            }
            sc[n++].morph = 0;
        }
    }
    sc[n++] = (scen_t){"PHYS FM6 ANALOG DRUM", {ENGI_PHYS, ENGI_FM6, 0, ENGI_DRUM}, {1, 4, 7, 0}, 0};
    sc[n++] = (scen_t){"GRAIN NOISE WSHAPE LOFI", {8, 11, ENGI_WSHAPE, 3}, {1, 2, 3, 4}, 0};
    sc[n++] = (scen_t){"WHEEL HRMNC WTABLE FM6", {7, ENGI_HARMON, ENGI_WTABLE, ENGI_FM6}, {1, 4, 3, 6}, 0};
    sc[n++] = (scen_t){"PRTCL SWARM ACID VDRUM", {ENGI_PRTCL, ENGI_SWARM, ENGI_ACID, ENGI_VDRUM}, {0, 1, 2, 0}, 0};
    sc[n++] = (scen_t){"PHYS morph + DRUM GRAIN ANALOG2", {ENGI_PHYS, ENGI_DRUM, 8, 14}, {2, 1, 3, 5}, 1};   /* (morph 1) */
    sc[n++] = (scen_t){"SAMPLE ANALOG2 PRTCL WSHAPE", {ENGI_SAMPLE, 14, ENGI_PRTCL, ENGI_WSHAPE}, {0, 2, 3, 4}, 0};
    sc[n++] = (scen_t){"AIR PAD chord + LOFI ANALOG VDRUM", {ENGI_HARMON, 3, 0, ENGI_VDRUM}, {1, 0, 1, 0}, 2};   /* (morph 2:
                                                     * eight notes on part 0, the voice split's case: every mask of them) */
    sc[n++] = (scen_t){"HALL: PHYS FM6 ANALOG DRUM", {ENGI_PHYS, ENGI_FM6, 0, ENGI_DRUM}, {1, 4, 7, 0}, 0, 1};
    sc[n++] = (scen_t){"HALL alone: GRAIN NOISE WSHAPE LOFI", {8, 11, ENGI_WSHAPE, 3}, {1, 2, 3, 4}, 0, 2};
    sc[n++] = (scen_t){"HALL: AIR PAD chord + LOFI ANALOG VDRUM", {ENGI_HARMON, 3, 0, ENGI_VDRUM}, {1, 0, 1, 0}, 2, 1};
    sc[n++] = (scen_t){"HALL + CLOUD: WHEEL HRMNC WTABLE FM6", {7, ENGI_HARMON, ENGI_WTABLE, ENGI_FM6}, {1, 4, 3, 6}, 0, 3};
    for (i = 0; i < n; i++) {
        uint64_t ref;
        uint32_t m, bad = 0, quiet = 0, taken = 0, took = 0;
        if (getenv("SCENE") && !strstr(sc[i].name, getenv("SCENE")))
            continue;
#ifdef DUALCORE_BREAK
        if (!strncmp(sc[i].name, "4 x", 3))             /* (the mixes are enough to see it) */
            continue;
#endif
        ref = render_fork(&sc[i], 0, 0, &taken);
        for (k = 0; k < NPART; k++)
            quiet += peak[k] < 200;
        if (quiet) {                                    /* a silent part proves nothing */
            printf("dualcore: %-34s %u part(s) silent: peaks %d %d %d %d   FAIL\n", sc[i].name, quiet, peak[0],
                   peak[1], peak[2], peak[3]);
            fail++;
            continue;
        }
        for (m = 0; m < sizeof MASKS / sizeof MASKS[0]; m++) {
            uint64_t h = render_fork(&sc[i], 1, MASKS[m], &taken);
            took += taken != 0;
            if (h != ref || !h) {
                printf("dualcore: %-34s split %-4s FAIL (%016llx, one core %016llx)\n", sc[i].name, MASKS[m],
                       (unsigned long long)h, (unsigned long long)ref);
                bad++;
            }
        }
        if (took < 2u) {                                /* the thread must have rendered parts (auto may hand none) */
            printf("dualcore: %-34s the second core never took parts   FAIL\n", sc[i].name);
            bad++;
        }
        if (!bad)
            printf("dualcore: %-34s the same on two cores, every split   ok\n", sc[i].name);
        fail += bad != 0;
    }
#ifndef DUALCORE_BREAK
    if (!getenv("SCENE"))
        fail += split_test();
#endif
#ifdef DUALCORE_BREAK
    printf("dualcore: the parts' copies put back into one: %u scenes differ (must be some)   %s\n", fail,
           fail ? "ok" : "FAIL");
    return fail == 0;
#else
    printf("dualcore: %u of %u scenes differ\n", fail, n);
    return fail != 0;
#endif
}
