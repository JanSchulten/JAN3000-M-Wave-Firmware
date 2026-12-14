/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 M-Vave-OP1 contributors */
/* The worst case the audio ISR can meet, on the host (tests/hostsim.c): everything at once. Four parts of the costliest
 * engines (SWARM, PRTCL, GRAIN, VDRUM), a 1/16 pattern of chords on every track with the transport running, a chord
 * held live on top, and extra voices admitted as a unit under 75 % load admits them (voice.c voice_space, up to
 * NPART x NVOICE); on every part the DRIVE and all four EQ bands, the sends high, the SHIMMER send on two, the SLICER
 * on one, SPREAD on one; CHORUS deep, FX1 as the CLOUD with feedback, a HALL at its largest; HOME > MASTER's compressor
 * and gain; the FX layer's punch-ins held in turn (DUCK, GLITCH, STEREO, REPEAT 1/16) and both FX TRACKS playing lanes.
 * Checks, as regress.c's health: nothing beyond 16 bits, nothing at or near full scale (the master's limiter holds),
 * no DC in what sounds, the voices within the budget, and silence once everything has stopped and the FX have rung
 * out. Prints the cost a sample (ns of the host's clock: a figure to compare on one machine, not a check). With
 * tests/c1_host.h the scene is rendered once more with a thread as the second core taking every split of the parts in
 * turn: the output must be bit for bit the same (dualcore_test.c does this for the engines' presets; here it is the
 * whole chain at once).
 *   build/host/worstcase_test [SECS]     (the scene's length, 6 by default; the tail after it is 10 s)
 * To find what a failure comes from, leave a stage out: env WC_NOCLOUD (FX1 the DELAY), WC_NOHALL (a small HALL),
 * WC_NODYN (MASTER at its defaults), WC_NOSHIM (no SHIMMER send), WC_FDBK=n (the CLOUD's feedback, 60) */
#include "c1_host.h"
#ifdef DUALCORE_BREAK
#define C1_PI(t) 0u                                 /* (dualcore_test.c: the parts' copies put back into one; the
                                                     * second core's output must then differ, or the check proves nothing) */
#define C1_SC(sc) 0u                                /* .. and the cores' Plaits scratch (plaits_voice.c PLV), the
                                                     * part's until the audio plan's 2.8b: SWARM and PRTCL share it then */
#endif
/* The cost model's limits lifted (voice.c): it holds this scene to its basses (four parts with the DRIVE and four EQ
 * bands are some 69 % of a half before a voice), so here the voices past NVOICE come as the live load admits them: the
 * most the mix can meet. */
#define VOICE_LIMIT 60000u
#define VOICE_CORE2 60000u
#define main hostsim_main
#include "hostsim.c"
#undef main
#include <sys/wait.h>

#define LIM_NEAR 30000            /* (regress.c) */
#define LIM_DC 400
#define LIM_TAIL 6
#define LIM_TAIL_DC 2
#ifndef TAIL_S
#define TAIL_S 10u
#endif

typedef struct {
    uint64_t hash;
    uint32_t over, near, vmax, samples;
    int32_t peak, tail_peak, tail_dc;
    double dc, ns;
} res_t;

static uint32_t secs = 6;

static void part_setup(track_t *t, uint32_t k)
{
    uint32_t b;
    t->p[P_VOICE] = V_POLY;
    t->p[P_SUS] = 110;
    t->p[P_ITYPE] = (int16_t)(1u + k % (IT_N - 1u));   /* the DRIVE, a type a part */
    t->p[P_IA] = 90;
    t->p[P_IMIX] = 100;
    t->p[P_CHOR] = 70;
    t->p[P_DLY] = 80;
    t->p[P_REV] = 90;
    t->p[P_LEVEL] = 110;
    if ((k == 0u || k == 2u) && !getenv("WC_NOSHIM"))
        t->p[P_SHIM] = 100;                         /* the SHIMMER send */
    if (k == 1u) {
        t->p[P_SLCR] = 1;                           /* the SLICER */
        t->p[P_SLDEPTH] = 100;
    }
    if (k == 2u)
        t->p[P_SPRD] = 100;                         /* SPREAD: its own buffer and the EQ on the side too */
    for (b = 0; b < EQ_NB; b++)                     /* all four EQ bands at work: three bells and a low pass */
        eq_set[k][b] = b < 3u ? (eq_band_t){(int16_t)(25 + 30 * b), (int16_t)(b == 1u ? 12 : -8), EQT_BELL, 3}
                              : (eq_band_t){110, 0, EQT_LP, 5};
    t->p[P_SLEN] = 16;
    t->p[P_SDIV] = 2;                               /* a 1/16 track */
    t->p[P_SSWING] = 0;
    t->p[P_SGATE] = 90;
}

static res_t render(int dual)
{
    static const uint8_t ENG[NPART] = {ENGI_SWARM, ENGI_PRTCL, 8u /* GRAIN */, ENGI_VDRUM};
    static const uint8_t CHORD[4] = {48, 55, 60, 64}, KIT[4] = {36, 38, 42, 46};
    static const uint8_t HELD[4] = {72, 76, 79, 83};
    res_t r = {0};
    uint64_t h = 0xCBF29CE484222325ull;
    double sum = 0;
    int32_t o[2 * CTL], tmin = 0, tmax = 0;
    uint64_t t0, tsum = 0;
    uint32_t f, k, i, n_sound = 0, tail_from = secs * FS / CTL * CTL, end = (secs + TAIL_S) * FS / CTL * CTL, tail_dc_n = 0;
    double tail_dc = 0;
    host_tracks_init();
    eq_power_on();
    dyn_power_on();
    c1h_off = !dual;
    setenv("C1_MASK", "rot", 1);
    for (k = 0; k < NPART; k++) {
        uint8_t notes[4];
        host_preset(&trk[k], ENG[k], 0);
        part_setup(&trk[k], k);
        for (i = 0; i < 16u; i += 2u) {              /* a chord of three (a drum a lane) every other 1/16 */
            uint32_t j;
            for (j = 0; j < 3u; j++)
                notes[j] = (uint8_t)((ENGINES[ENG[k]]->oneshot ? KIT[(i / 2u + j) % 4u] : CHORD[(i / 2u + j) % 4u]) + (ENGINES[ENG[k]]->oneshot ? 0u : 12u * (k % 2u)));
            put_step(&trk[k], i, 3, notes, 0, 0);
        }
    }
    song.g[G_BPM] = 150;
    song.g[G_RTYPE] = 2;                            /* HALL, at its largest */
    song.g[G_RSIZE] = getenv("WC_NOHALL") ? 40 : 127;
    song.g[G_RDAMP] = 10;
    song.g[G_CDEPTH] = 127;
    song.g[G_DFDBK] = 70;
    song.g[G_DMIX] = 100;
    fx1s.type = getenv("WC_NOCLOUD") ? FX1_DELAY : FX1_CLOUD;   /* FX1: the CLOUD, full */
    fx1s.size = 90; fx1s.dens = 100; fx1s.spread = 100; fx1s.pitch = 12; fx1s.rnd = 60; fx1s.fdbk = (int16_t)(getenv("WC_FDBK") ? atoi(getenv("WC_FDBK")) : 60); fx1s.mix = 100;
    if (!getenv("WC_NODYN")) { dyn_set[DYN_COMP] = 90; dyn_set[DYN_REL] = 30; dyn_set[DYN_GAIN] = 12; }   /* MASTER: the compressor, +6 dB */
    dyn_poll();
    eq_poll();
    memset(fxt_lane, 0, sizeof fxt_lane);           /* FX TRACKS: filters on lane 1, REVERSE and REPEAT on lane 2 */
    fxt_lane[0].len = 16; fxt_lane[1].len = 12;
    fxt_lane[0].step[0] = fxt_code(PF_LPF); fxt_lane[0].step[1] = FXT_TIE; fxt_lane[0].step[2] = FXT_TIE;
    fxt_lane[0].step[6] = fxt_code(PF_HPF); fxt_lane[0].step[7] = FXT_TIE;
    fxt_lane[0].step[12] = fxt_code(PF_TAPE); fxt_lane[0].step[13] = FXT_TIE; fxt_lane[0].step[14] = FXT_TIE;
    fxt_lane[1].step[0] = fxt_code(PF_REV); fxt_lane[1].step[1] = FXT_TIE;
    fxt_lane[1].step[8] = fxt_code(PF_R16); fxt_lane[1].step[9] = FXT_TIE; fxt_lane[1].step[10] = FXT_TIE;
    for (i = 0; i < CL_CLEAR + 2u; i++)             /* the CLOUD's line cleared (a TYPE change), nothing sounding */
        mix_block(o, CTL);
    transport_req = 1;                              /* PLAY (seq.c events_block takes it) */
    perf_start();
    t0 = now_ns();
    for (f = 0; f < end; f += CTL) {
        uint32_t ms = f / (FS / 1000u);
        if (f < tail_from) {
            voice_load_q8 = 0;                      /* a unit under 75 % load: voices past NVOICE admitted */
            if (f % HALF_FRAMES == 0u)
                voice_extra = 0;                    /* (audio.c: one a half) */
            if (ms == 200u)
                for (i = 0; i < 4u; i++)
                    trk_note_on(&trk[0], HELD[i], 110);   /* a chord held live on part 1, on top of its pattern */
            if (ms == 500u) perf_press(PF_DUCK, 1);       /* the punch-ins, in turn */
            if (ms == 1500u) { perf_press(PF_DUCK, 0); perf_press(PF_GLT, 1); }
            if (ms == 2500u) { perf_press(PF_GLT, 0); perf_press(PF_STER, 1); }
            if (ms == 3500u) { perf_press(PF_STER, 0); perf_press(PF_R16, 1); }
            if (ms == 4500u) { perf_press(PF_R16, 0); perf_press(PF_DUCK, 1); perf_press(PF_LPF, 1); }
        } else if (f == tail_from) {
            r.ns = (double)(now_ns() - t0) / (double)tail_from;
            transport_req = 2;                      /* STOP: the tracks' and the lanes' notes end (the CLOUD keeps its
                                                     * FDBK: its loop's gain is below 1 at these settings since fx1.c
                                                     * scaled the feedback by the grains' sum, cloud_test.c proves it) */
            perf_press(PF_DUCK, 0); perf_press(PF_LPF, 0);
            for (i = 0; i < 4u; i++)
                trk_note_off(&trk[0], HELD[i]);
            voice_load_q8 = 255;
        }
        mix_block(o, CTL);
        if (f < tail_from) {
            uint32_t busy = busy_now();
            if (busy > r.vmax)
                r.vmax = busy;
            for (i = 0; i < 2u * CTL; i++) {
                int32_t x = o[i], a = x < 0 ? -x : x;
                uint32_t u = (uint32_t)x;
                if (a > 32767) r.over++;
                if (a >= LIM_NEAR) r.near++;
                if (a > r.peak) r.peak = a;
                if (f >= FS / 2u) { sum += x; n_sound++; }   /* the DC of what sounds (after the first half second) */
                for (k = 0; k < 4u; k++) {
                    h ^= (u >> (8u * k)) & 0xFFu;
                    h *= 0x100000001B3ull;
                }
            }
        } else if (f >= end - FS / 4u) {            /* the last quarter second: the tail */
            for (i = 0; i < 2u * CTL; i++) {
                if (o[i] < tmin) tmin = o[i];
                if (o[i] > tmax) tmax = o[i];
                tail_dc += o[i];
                tail_dc_n++;
            }
        }
    }
    (void)tsum;
    r.hash = h;
    r.samples = tail_from * 2u;
    r.dc = n_sound ? sum / n_sound : 0;
    r.tail_dc = (int32_t)(tail_dc_n ? tail_dc / tail_dc_n : 0);
    r.tail_peak = (tmax - tmin) / 2;
    return r;
}

static int render_fork(int dual, res_t *out)       /* in a child of its own: every render starts from the state at boot */
{
    int fd[2], st = 0;
    pid_t pid;
    if (pipe(fd))
        return 0;
    pid = fork();
    if (!pid) {
        res_t r = render(dual);
        if (write(fd[1], &r, sizeof r) != (ssize_t)sizeof r)
            _exit(2);
        _exit(0);
    }
    close(fd[1]);
    if (read(fd[0], out, sizeof *out) != (ssize_t)sizeof *out)
        st = -1;
    close(fd[0]);
    waitpid(pid, &st, 0);
    return WIFEXITED(st) && WEXITSTATUS(st) == 0;
}

static int bad;
static void check(const char *what, int ok)
{
    printf("worstcase: %-80s %s\n", what, ok ? "ok" : "FAIL");
    bad += !ok;
}

int main(int argc, char **argv)
{
    res_t one = {0}, two = {0};
    int ok1, ok2;
    char msg[160];
    setvbuf(stdout, NULL, _IONBF, 0);
    if (argc > 1)
        secs = (uint32_t)atoi(argv[1]);
    ok1 = render_fork(0, &one);
    check("the scene renders on one core without a crash", ok1);
    snprintf(msg, sizeof msg, "nothing beyond 16 bits, nothing at or near full scale (%u over, %u >= %d of %u samples; peak %d)",
             one.over, one.near, LIM_NEAR, one.samples, one.peak);
    check(msg, one.over == 0u && one.near == 0u);
    snprintf(msg, sizeof msg, "no DC in what sounds (%.1f, limit %d)", one.dc, LIM_DC);
    check(msg, one.dc < LIM_DC && one.dc > -LIM_DC);
    snprintf(msg, sizeof msg, "the voices within the budget, past NVOICE as a unit admits them (most at once %u of %u)",
             one.vmax, NPART * NVOICE);
    check(msg, one.vmax > NVOICE && one.vmax <= NPART * NVOICE);
    snprintf(msg, sizeof msg, "silence %u s after everything stopped (tail peak %d, limit %d; DC %d, limit %d)", TAIL_S,
             one.tail_peak, LIM_TAIL, one.tail_dc, LIM_TAIL_DC);
    check(msg, one.tail_peak <= LIM_TAIL && one.tail_dc <= LIM_TAIL_DC && one.tail_dc >= -LIM_TAIL_DC);
    printf("worstcase: cost %.0f ns a sample on this host (%u s of the scene; a figure, not a check)\n", one.ns, secs);
    ok2 = render_fork(1, &two);
#ifdef DUALCORE_BREAK
    {   /* the mutation (C1_PI, C1_SC above) corrupts only where the two threads overlap on what they now share, and
         * one scene is one chance (dualcore_test has 39 scenes for the same proof): up to five two-core renders, the
         * first that differs is the proof; five alike and the check below passes, which the suite reads as unseen */
        int tries;
        for (tries = 1; tries < 5 && ok2 && one.hash == two.hash; tries++)
            ok2 = render_fork(1, &two);
        printf("worstcase: the parts' copies put back into one: %d two-core render(s) until one differs (must differ)\n",
               tries);
    }
#endif
    check("the scene renders with a thread as the second core, every split of the parts in turn", ok2);
    snprintf(msg, sizeof msg, "the second core's output is bit for bit one core's (%016llx)", (unsigned long long)one.hash);
    check(msg, ok1 && ok2 && one.hash == two.hash);
    printf(bad ? "worstcase: %d FAILED\n" : "worstcase: all passed\n", bad);
    return bad != 0;
}
