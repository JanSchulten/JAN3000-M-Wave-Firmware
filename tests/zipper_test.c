/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 M-Vave-OP1 contributors */
/* M-Vave-OP1 (the audio plan, Phase 1): zipper noise. A parameter turned while a note sounds must not step the
 * signal audibly. Every engine the regression plays (eng_ok) with its first preset holds a chord (DRUM / VDRUM: hits
 * on four lanes, 8 a second; SAMPLE and GRAIN, whose material decays: the chord struck again every 0.25 s) through
 * mix_block (hostsim.c, as regress.c and worstcase_test.c), and one parameter at a
 * time is swept in knob-sized steps, a value every 4 blocks (2.9 ms, a half: as fast as the unit's main loop could
 * hand them in), from its lowest value to its highest and back: LEVEL and PAN, the sends (CHO DLY REV SHIM), ATK DEC
 * REL (these with the chord retriggered every 0.5 s, so the envelope is in every stage), the engine's E0..E7, the
 * DRIVE's MIX A B C and TYPE, and on ANALOG the chain's globals (BPM and the delay's tempo-synced TIME, FDBK, MIX;
 * SIZE DAMP; CRT CDP; TUNE). Twice: a detent at a time (1 value), and a flick (8 values a step: a fast turn's
 * detents of one 16 ms frame, applied together as the UI applies them).
 *
 * The measure, after regress.c chk_steal_fade and insert_test.c's TYPE change (the largest sample-to-sample step
 * against the signal's own): at every step the process forks; the child renders the next 3 blocks with the value as
 * it was, the parent with the new one, and the difference d of the two renders is the step's whole effect, with the
 * signal itself taken out (the same voices, the same noise, the same buses in both). A value the ISR takes at a
 * block's start steps d at a block's first sample: the jump is the largest |d[i] - d[i - 1]| at a block boundary
 * (d[-1] = 0), the difference's own motion the largest anywhere else in the window. A slewed value (SL_SLOPE, a
 * one-pole, a crossfade) spreads its change over many samples: the jump is then no larger than the motion. A step is
 * flagged when the jump is over 1.5 x the motion (chk_steal_fade's 1.5 x) and over 1 % of the signal's peak in the
 * window (-40 dB: a step train at a knob's turn is heard about there on a clean tone) and over 8 units. The sends
 * are measured at their bus's input (fx.c send_c send_d send_r send_sh after mix_block): the chorus, delay, shimmer
 * and reverb only delay and smear what they are given, and their delay lines would put the step anywhere in a block.
 * What this cannot see: a step that reaches the output through an engine's own delay (PRTCL's diffuser, GRAIN's
 * grains) lands off a block boundary and counts as motion, so a macro of those engines can read smoother than it is.
 *
 * Verdict: a kind of parameter that is meant to be smooth FAILs when its flick steps; every other finding is a
 * `note` line, the work list for the glides. The kinds that glide (KIND_FAIL below): LEVEL and PAN, the sends, the
 * DRIVE's MIX A B C and the chain's globals. The DRIVE's MIX slews with SL_SLOPE (fx.c ins_drive, a flick over 2.9 ms);
 * LEVEL, PAN, the sends, the DRIVE's LEVEL (C), the CHORUS's DEPTH and the DELAY's MIX ramp a sample towards the
 * value, the whole swing in a few blocks (fx.c mixg_t: GL_LVL, GL_PAN, GL_SEND, GL_CD; before them the mix read t->p
 * once a block and a flick stepped the signal by 13 .. 68 % of its peak, DEPTH 64 %). The DRIVE's A and B and the
 * other globals (BPM, TIME, CRT, TUNE) do not glide: their step reaches the output through a filter's state or a
 * delay (TIME crossfades, dly_glide) and reads under 1.5 x the motion here; a detent can still flag a glide on a
 * signal with steps of its own on the block grid (LOFI's held samples, the kits), so only the flick FAILs. Cutoff is
 * a note on every engine: no engine slews its cutoff today (the filters' states carry over, so a step in
 * the coefficient is small on an LP, but it is a step). Prints a table: engine, parameter, kind, for the detent and
 * the flick the worst jump (16-bit units, % of the peak, x the motion), where (s, from > to, the signal), the
 * verdict: ok, note, FAIL, or unseen (the value had no effect inside the window: taken at the next note, as DRUM's
 * and PHYS's are, or arriving later, as the reverb's SIZE does). Env: JOBS=n children at once (8),
 * ZIPPER_ENGINE=NAME one engine, ZIPPER_PARAM=LABEL one parameter, VERBOSE=1 every flagged step. ~10 s on 4 cores.
 *   build/host/zipper_test */
#define main hostsim_main
#include "hostsim.c"
#undef main
#include <sys/wait.h>

/* ------------------------------------------------------------------ the measure --- */
#define SPACING 4u                 /* blocks between steps (a half: 2.9 ms) */
#define WIN 3u                     /* blocks measured after a step (the step's block, a one-block pipeline, one more) */
#define WIN_GLOBAL 16u             /* .. for the chain's globals (11.6 ms: the chorus's and the reverb's input stages) */
#define WIN_MAX 16u
#define SPACING_ENV_FLICK 12u      /* the ENV kinds' flick: a step every 12 blocks, so the sweep spans a retrigger */
#define SETTLE 12u                 /* blocks after a sweep before the next */
#define LEAD_IN 345u               /* blocks before the first step (0.25 s: the chord established) */
#define RATIO_X100 150             /* flagged over 1.5 x the difference's own motion (regress.c chk_steal_fade) */
#define PCT_X10 10                 /* .. and over 1.0 % of the signal's peak in the window (-40 dB) */
#define JUMP_MIN 8                 /* .. and over 8 units (rounding) */
#define PEAK_MIN 64                /* a window quieter than this is not measured (a gap between hits) */
#define NSG 6                     /* out L, out R, the four bus inputs */
static const char *const SIG_NAME[NSG] = {"outL", "outR", "busCHO", "busDLY", "busREV", "busSHM"};

enum { K_LEVEL, K_SEND, K_MIX, K_CUTOFF, K_ENV, K_MACRO, K_SWITCH, K_INSERT, K_GLOBAL, K_N };
static const char *const KIND_NAME[K_N] = {"level", "send", "mix", "cutoff", "env", "macro", "switch", "insert", "global"};
/* the kinds whose flick FAILs the test: what glides (see the top): LEVEL and PAN, the sends, the DRIVE's MIX, the
 * DRIVE's A B C (C glides; A and B read smooth by the measure), the chain's globals (DEPTH and MIX glide, TIME
 * crossfades, the rest read smooth or arrive later). Cutoff, the envelope and the macros are notes */
static const uint8_t KIND_FAIL[K_N] = {1, 1, 1, 0, 0, 0, 0, 1, 1};

typedef struct {                   /* one sweep's worst step */
    int32_t jump, own, peak;       /* 16-bit units */
    uint32_t blk, steps, measured, flagged;
    int16_t from, to;
    uint8_t sig;
} sweep_t;
typedef struct {
    sweep_t s[2];                  /* [0] a detent at a time, [1] a flick (8) */
    int crashed;
} res_t;

typedef struct {
    char eng[12], label[12];
    uint8_t kind, e, retrig, ins;  /* retrig: the chord retriggered (the ENV kinds); ins: the DRIVE on */
    uint16_t id;                   /* P_* (< 1000) or 1000 + G_* */
    int16_t lo, hi;
    uint8_t steps[2];              /* the step sizes (0: no such sweep) */
    uint8_t spacing[2];            /* blocks between the steps of each sweep */
    uint8_t win;                   /* blocks measured after a step */
} case_t;

/* ------------------------------------------------------------------ the scene --- */
static const uint8_t CHORD[3] = {48, 55, 64}, KIT[4] = {36, 38, 42, 46};
#define PERIOD 345u                /* blocks: the chord retriggered every 0.25 s .. */
#define GATE 207u                  /* .. let go after 0.15 s */
#define HITP 86u                   /* a hit every 86 blocks (62 ms, 8 a second), let go halfway */
static const case_t *cur;
static track_t *T = &trk[0];

static void scene(uint32_t bk)      /* the notes of block bk (the parent and the forked child play the same) */
{
    uint32_t i;
    if (ENGINES[cur->e]->oneshot) {
        if (bk % HITP == 0u)
            trk_note_on(T, KIT[(bk / HITP) % 4u], 100);
        else if (bk % HITP == HITP / 2u)
            trk_note_off(T, KIT[(bk / HITP) % 4u]);
    } else if (cur->retrig) {
        if (bk % PERIOD == 0u)
            for (i = 0; i < 3u; i++) trk_note_on(T, CHORD[i], 100);
        else if (bk % PERIOD == GATE)
            for (i = 0; i < 3u; i++) trk_note_off(T, CHORD[i]);
    } else if (bk == 0u)
        for (i = 0; i < 3u; i++) trk_note_on(T, CHORD[i], 100);
}
static int event_near(uint32_t bk)  /* a note event inside the step's windows (its own and the motion before it) */
{
    uint32_t b;
    for (b = bk - 2u; b < bk + cur->win + 2u; b++) {
        if (ENGINES[cur->e]->oneshot && (b % HITP == 0u || b % HITP == HITP / 2u))
            return 1;
        if (!ENGINES[cur->e]->oneshot && cur->retrig && (b % PERIOD == 0u || b % PERIOD == GATE))
            return 1;
    }
    return 0;
}

static int16_t *value_of(const case_t *c) { return c->id >= 1000u ? &song.g[c->id - 1000u] : &T->p[c->id]; }

/* a block of the mix: the output and the four bus inputs into sig[k][..] at sample offset o */
static void render_block(int32_t (*sig)[WIN_MAX * CTL], uint32_t o)
{
    int32_t out[2 * CTL];
    uint32_t i;
    mix_block(out, CTL);
    for (i = 0; i < CTL; i++) {
        sig[0][o + i] = out[2u * i];
        sig[1][o + i] = out[2u * i + 1u];
        sig[2][o + i] = send_c[i];
        sig[3][o + i] = send_d[i];
        sig[4][o + i] = send_r[i];
        sig[5][o + i] = send_sh[i];
    }
}

/* one step at block bk: v -> nv. The child keeps v and renders the case's window of blocks; the parent sets nv,
 * renders the same, and measures their difference. Returns the blocks rendered, the parent's blocks counted on */
static uint32_t step(int16_t *vp, int16_t nv, uint32_t bk, sweep_t *s, int verbose)
{
    static int32_t a[NSG][WIN_MAX * CTL], b[NSG][WIN_MAX * CTL];
    int fd[2], st;
    pid_t pid;
    uint32_t j, k, i, win = cur->win, nb = win * CTL;
    int32_t worst = 0, wown = 0, wpeak = 0;
    uint8_t wsig = 0;
    int16_t v = *vp;
    if (pipe(fd))
        exit(2);
    if (!(pid = fork())) {
        close(fd[0]);
        for (j = 0; j < win; j++) {
            if (j)
                scene(bk + j);
            render_block(b, j * CTL);
        }
        if (write(fd[1], b, sizeof b) != (ssize_t)sizeof b)
            _exit(2);
        _exit(0);
    }
    close(fd[1]);
    *vp = nv;
    for (j = 0; j < win; j++) {
        if (j)
            scene(bk + j);
        render_block(a, j * CTL);
    }
    {
        size_t got = 0;
        ssize_t r;
        while (got < sizeof b && (r = read(fd[0], (char *)b + got, sizeof b - got)) > 0)
            got += (size_t)r;
        close(fd[0]);
        waitpid(pid, &st, 0);
        if (got != sizeof b || !WIFEXITED(st) || WEXITSTATUS(st))
            exit(3);
    }
    s->steps++;
    for (k = 0; k < 2u; k++)                       /* the signal's peak: the output's, as heard */
        for (i = 0; i < nb; i++) {
            int32_t p = abs(b[k][i]) > abs(a[k][i]) ? abs(b[k][i]) : abs(a[k][i]);
            wpeak = p > wpeak ? p : wpeak;
        }
    if (wpeak < PEAK_MIN)
        return win;
    s->measured++;
    for (k = 0; k < NSG; k++) {
        int32_t jump = 0, own = 0, prev = 0;
        for (i = 0; i < nb; i++) {
            int32_t d = a[k][i] - b[k][i], m = abs(d - prev);
            if (i % CTL == 0u)
                jump = m > jump ? m : jump;
            else
                own = m > own ? m : own;
            prev = d;
        }
        if (jump > worst) {
            worst = jump;
            wown = own;
            wsig = (uint8_t)k;
        }
    }
    {
        int flag = worst > JUMP_MIN && worst * 100 > wown * RATIO_X100 && (int64_t)worst * 1000 > (int64_t)wpeak * PCT_X10;
        if (verbose && flag)
            printf("    %s %s step %d > %d at %.3f s: jump %d, motion %d, peak %d (%s)\n", cur->eng, cur->label, v, nv,
                   (double)bk * CTL / FS, worst, wown, wpeak, SIG_NAME[wsig]);
        /* kept: the worst flagged step; while none is flagged, the worst step */
        if (flag ? (!s->flagged || worst > s->jump) : (!s->flagged && worst > s->jump)) {
            s->jump = worst, s->own = wown, s->peak = wpeak, s->blk = bk, s->from = v, s->to = nv, s->sig = wsig;
        }
        s->flagged += flag;
    }
    return win;
}

/* up from lo to hi and back down, a step of sz every sp blocks (steps near a note event wait for the next slot) */
static uint32_t sweep(const case_t *c, uint32_t sz, uint32_t sp, uint32_t bk, sweep_t *s, int verbose)
{
    int16_t *vp = value_of(c);
    int32_t v = c->lo, dir = 1, nv;
    uint32_t left = 2u * (uint32_t)((c->hi - c->lo + (int32_t)sz - 1) / (int32_t)sz), next = bk + sp;
    *vp = (int16_t)v;
    while (left) {
        scene(bk);
        if (bk >= next && !event_near(bk)) {
            nv = v + dir * (int32_t)sz;
            if (nv >= c->hi) {
                nv = c->hi;
                dir = -1;
            } else if (nv <= c->lo)
                nv = c->lo;
            bk += step(vp, (int16_t)nv, bk, s, verbose);
            v = nv;
            left--;
            next = bk + sp - c->win;
            continue;
        }
        {
            int32_t o[2 * CTL];
            mix_block(o, CTL);
        }
        bk++;
    }
    return bk;
}

static res_t run_case(const case_t *c, int verbose)
{
    res_t r;
    uint32_t bk, k, i;
    int32_t o[2 * CTL];
    memset(&r, 0, sizeof r);
    cur = c;
    host_tracks_init();
    host_preset(T, c->e, 0);
    T->p[P_AMODE] = 0;
    T->p[P_VOICE] = V_POLY;
    T->p[P_SUS] = 100;
    if (c->ins) {
        T->p[P_ITYPE] = IT_SOFT;
        T->p[P_IA] = 64;
        T->p[P_IB] = 96;
        T->p[P_IC] = 96;
        T->p[P_IMIX] = 127;
    }
    if (c->kind == K_GLOBAL) {                      /* the chain at work: every send up */
        T->p[P_CHOR] = 60;
        T->p[P_DLY] = 60;
        T->p[P_REV] = 60;
        T->p[P_SHIM] = 40;
    }
    *value_of(c) = c->lo;                           /* from the sweep's start (no step counted) */
    for (bk = 0; bk < LEAD_IN; bk++) {
        scene(bk);
        mix_block(o, CTL);
    }
    for (k = 0; k < 2u; k++) {
        if (!c->steps[k])
            continue;
        bk = sweep(c, c->steps[k], c->spacing[k], bk, &r.s[k], verbose);
        for (i = 0; i < SETTLE; i++, bk++) {
            scene(bk);
            mix_block(o, CTL);
        }
    }
    return r;
}

/* ------------------------------------------------------------------ the cases --- */
#define MAXC 512
static case_t C[MAXC];
static res_t R[MAXC];
static uint32_t nc;

static void add(uint32_t e, const char *label, uint32_t kind, uint32_t id, int32_t lo, int32_t hi, int retrig, int ins,
                uint32_t s0, uint32_t s1)
{
    case_t *c;
    if (nc >= MAXC || hi - lo < 1)
        return;
    c = &C[nc++];
    memset(c, 0, sizeof *c);
    snprintf(c->eng, sizeof c->eng, "%s", ENGINES[e]->name);
    snprintf(c->label, sizeof c->label, "%s", label);
    c->kind = (uint8_t)kind;
    c->e = (uint8_t)e;
    c->id = (uint16_t)id;
    c->lo = (int16_t)lo;
    c->hi = (int16_t)hi;
    c->retrig = (uint8_t)(retrig || ENGINES[e]->sampled || ENGINES[e] == &ENG_GRAIN);
    c->ins = (uint8_t)ins;
    c->steps[0] = (uint8_t)s0;
    c->steps[1] = (uint8_t)s1;
    c->spacing[0] = SPACING;
    c->spacing[1] = kind == K_ENV ? SPACING_ENV_FLICK : SPACING;
    c->win = kind == K_GLOBAL ? WIN_GLOBAL : WIN;
}
static void add_p(uint32_t e, uint32_t kind, uint32_t id, int retrig, int ins)   /* a track parameter over its range */
{
    const param_desc_t *d = param_desc_of(e, id);
    int sw = d->fmt == F_ENUM;
    add(e, d->label, sw ? K_SWITCH : kind, id, d->min, d->max, retrig, ins, 1, sw ? 0u : 8u);
}
static void add_g(uint32_t e, uint32_t gid)                                      /* a global over its range */
{
    const param_desc_t *d = &GP[gid];
    uint32_t sz = d->fmt == F_ENUM ? 0u : (uint32_t)(d->max - d->min) >= 16u ? 8u : 1u;
    add(e, d->label, K_GLOBAL, 1000u + gid, d->min, d->max, 0, 0, 1, sz == 1u ? 0u : sz);
}

/* MIDI CC 74's parameter of engine e (midi_control.c MIDI_CC_ENG: the engine's cutoff / brightness), -1 = none */
static int cutoff_of(uint32_t e)
{
    uint32_t k = MIDI_CC_ENG[e] >> 4;
    return k ? (int)(P_E0 + k - 1u) : -1;
}

static void run_jobs(uint32_t n, uint32_t nj, int verbose)   /* as regress.c: nj children at once, results by pipe */
{
    uint32_t i, k;
    for (i = 0; i < n; i += nj) {
        int fd[64];
        pid_t pid[64];
        uint32_t m = n - i < nj ? n - i : nj;
        for (k = 0; k < m; k++) {
            int p[2];
            if (pipe(p)) {
                perror("pipe");
                exit(2);
            }
            fflush(stdout);
            if (!(pid[k] = fork())) {
                res_t r;
                close(p[0]);
                r = run_case(&C[i + k], verbose);
                if (write(p[1], &r, sizeof r) != (ssize_t)sizeof r)
                    _exit(1);
                _exit(0);
            }
            close(p[1]);
            fd[k] = p[0];
        }
        for (k = 0; k < m; k++) {
            size_t got = 0;
            ssize_t r;
            int st = 0;
            while (got < sizeof(res_t) && (r = read(fd[k], (char *)&R[i + k] + got, sizeof(res_t) - got)) > 0)
                got += (size_t)r;
            close(fd[k]);
            waitpid(pid[k], &st, 0);
            R[i + k].crashed = got != sizeof(res_t) || !WIFEXITED(st) || WEXITSTATUS(st);
        }
    }
}

static void fmt_sweep(char *d, size_t n, const sweep_t *s)
{
    if (!s->steps)
        snprintf(d, n, "%-44s", "-");
    else if (!s->measured)
        snprintf(d, n, "%-44s", "(silent)");
    else if (!s->jump)
        snprintf(d, n, "%-44s", "(no effect inside the window)");
    else
        snprintf(d, n, "%5d %5.1f %% %5.1fx @%5.2fs %4d>%-4d %-6s", s->jump,
                 s->peak ? 100.0 * s->jump / s->peak : 0.0, s->own ? (double)s->jump / s->own : 99.9,
                 (double)s->blk * CTL / FS, s->from, s->to, SIG_NAME[s->sig]);
}

int main(int argc, char **argv)
{
    uint32_t e, i, k, nj = getenv("JOBS") ? (uint32_t)atoi(getenv("JOBS")) : 8u;
    int verbose = getenv("VERBOSE") != 0, bad = 0;
    const char *only = getenv("ZIPPER_ENGINE"), *onlyp = getenv("ZIPPER_PARAM");
    uint32_t over[K_N][2] = {{0}}, cases[K_N] = {0}, crashed = 0;
    uint64_t t0 = now_ns();
    (void)argc;
    (void)argv;
    setvbuf(stdout, NULL, _IONBF, 0);
    if (nj < 1u || nj > 64u)
        nj = 8;
    for (e = 0; e < NENGINES; e++) {
        int cut;
        if (!eng_ok(e) || (only && strcmp(only, ENGINES[e]->name)))
            continue;
        cut = cutoff_of(e);
        add_p(e, K_LEVEL, P_LEVEL, 0, 0);
        add_p(e, K_LEVEL, P_PAN, 0, 0);
        add_p(e, K_SEND, P_CHOR, 0, 0);
        add_p(e, K_SEND, P_DLY, 0, 0);
        add_p(e, K_SEND, P_REV, 0, 0);
        add_p(e, K_SEND, P_SHIM, 0, 0);
        add_p(e, K_ENV, P_ATK, 1, 0);
        add_p(e, K_ENV, P_DEC, 1, 0);
        add_p(e, K_ENV, P_REL, 1, 0);
        for (k = 0; k < 8u; k++) {
            const param_desc_t *d = param_desc_of(e, P_E0 + k);
            if (d->label[0] == '-' || d->max <= d->min)
                continue;
            add_p(e, (int)(P_E0 + k) == cut ? K_CUTOFF : K_MACRO, P_E0 + k, 0, 0);
        }
        add_p(e, K_MIX, P_IMIX, 0, 1);
        add_p(e, K_INSERT, P_IA, 0, 1);
        add_p(e, K_INSERT, P_IB, 0, 1);
        add_p(e, K_INSERT, P_IC, 0, 1);
        add(e, "TYPE", K_SWITCH, P_ITYPE, 0, IT_N - 1, 0, 1, 1, 0);
        if (e == 0u) {                                   /* the chain's globals, once */
            add_g(e, G_BPM);
            add_g(e, G_DTIME);
            add_g(e, G_DFDBK);
            add_g(e, G_DMIX);
            add_g(e, G_RSIZE);
            add_g(e, G_RDAMP);
            add_g(e, G_CRATE);
            add_g(e, G_CDEPTH);
            add_g(e, G_TUNE);
        }
    }
    if (onlyp) {
        for (i = k = 0; i < nc; i++)
            if (!strcmp(C[i].label, onlyp))
                C[k++] = C[i];
        nc = k;
    }
    run_jobs(nc, nj, verbose);

    printf("zipper: a value swept a step every 4 blocks while a chord sounds; at each step the render with the new\n"
           "zipper: value minus a fork's with the old one: the jump at a block's first sample against the difference's\n"
           "zipper: own motion. Flagged over %.1fx the motion, %.1f %% of the signal's peak and %d units. Per sweep: the\n"
           "zipper: worst flagged step (else the worst step): jump, %% of peak, x motion, when, from>to, the signal.\n"
           "zipper: FAIL kinds (a flick must glide): ", RATIO_X100 / 100.0, PCT_X10 / 10.0, JUMP_MIN);
    for (k = 0; k < K_N; k++)
        if (KIND_FAIL[k])
            printf("%s ", KIND_NAME[k]);
    printf("; the rest are notes\n");
    printf("zipper: %-7s %-6s %-7s %-44s   %-44s %s\n", "engine", "param", "kind", "a detent (1 value a step)",
           "a flick (8 values a step)", "verdict");
    for (i = 0; i < nc; i++) {
        const case_t *c = &C[i];
        const res_t *r = &R[i];
        char s0[64], s1[64];
        const char *verdict;
        int f0, f1;
        cases[c->kind]++;
        if (r->crashed) {
            printf("zipper: %-7s %-6s %-7s CRASH\n", c->eng, c->label, KIND_NAME[c->kind]);
            crashed++;
            continue;
        }
        f0 = r->s[0].flagged != 0;
        f1 = r->s[1].flagged != 0;
        over[c->kind][0] += f0;
        over[c->kind][1] += f1;
        fmt_sweep(s0, sizeof s0, &r->s[0]);
        fmt_sweep(s1, sizeof s1, &r->s[1]);
        verdict = f0 || f1 ? (KIND_FAIL[c->kind] && f1 ? "FAIL" : "note")
                : (r->s[0].measured && !r->s[0].jump && (!r->s[1].steps || (r->s[1].measured && !r->s[1].jump)))
                      ? "unseen" : "ok";   /* unseen: no effect inside the window (taken at the next note, or arriving later) */
        printf("zipper: %-7s %-6s %-7s %s   %s %s%s\n", c->eng, c->label, KIND_NAME[c->kind], s0, s1, verdict,
               f0 && !f1 ? " (the detent only)" : "");
        bad += KIND_FAIL[c->kind] && f1;
    }
    printf("zipper: per kind: cases, flagged at a detent, flagged at a flick\n");
    for (k = 0; k < K_N; k++)
        if (cases[k])
            printf("zipper:   %-7s %3u cases  %3u detent  %3u flick  %s\n", KIND_NAME[k], cases[k], over[k][0], over[k][1],
                   KIND_FAIL[k] ? (over[k][1] ? "FAIL" : "ok") : over[k][0] | over[k][1] ? "note" : "ok");
    bad += (int)crashed;
    printf("zipper: %u cases in %.0f s; %s\n", nc, (double)(now_ns() - t0) / 1e9,
           bad ? "FAILED" : "all passed (the notes above are the work list)");
    printf(bad ? "zipper: %d FAILED\n" : "zipper: all passed\n", bad);
    return bad != 0;
}
