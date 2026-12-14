/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 M-Vave-OP1 contributors */
/* M-Vave-OP1: where the audio ISR's time goes, stage by stage, in TIMER4 ticks (24 MHz, hal/fm1_time.h). A block's
 * stages: the events (seq.c events_block and perf_begin), this core's parts (and the second core's sums added), the
 * wait for the second core, the FX (the LFOs' end, the FX layer's pre, the buses, the side mixes, the scope), the
 * master, and the rest of audio_block (USB audio, the click, the 24-bit shift); and each part's render, on whichever
 * core it ran. Summed over a half buffer (audio.c, ap_half_end), then the half into the totals: the halves' ticks summed
 * (64 bits: a half is up to 69 600 ticks, 32 bits would wrap in three minutes) and the worst half. The console's `prof`
 * prints them as us a half, average and worst, and the worst as a share of a half (console.c con_prof) and asks for a
 * fresh count. Always on: a stage costs a timer read and an add, about eight a block, a few hundredths of a percent.
 * The host's harnesses have no timer (AP_TICKS 0: nothing measured, nothing printed).
 * The second core writes its parts' ticks into a line of its own (ap_part_c1) and nothing else; this core reads them
 * after the wait, as it reads the sums (mx[1]), so the parts share nothing while they render (dualcore_test).
 * The split (fx.c mix_split) uses each part's last block on whichever core had it (c1m says which). The stages before
 * dispatch and after the join contribute to the half's total independently of which core renders a part. */
enum { AP_EV, AP_PARTS, AP_WAIT, AP_FX, AP_MASTER, AP_OUT, AP_P0, AP_N = AP_P0 + NPART };
static struct {
    uint32_t t;                              /* this core: when the stage running began */
    uint32_t half[AP_N];                     /* this half's ticks, a stage */
    uint64_t sum[AP_N];                      /* since the last reset: the halves' ticks summed */
    uint32_t max[AP_N];                      /* .. the worst half's */
    uint32_t halves;                         /* halves summed */
    uint32_t c1_half;                        /* this half: the second core's parts' ticks (its load: audio.c) */
    uint32_t fix;                            /* the last half's ev + fx + master + out: what a half costs whatever
                                              * the voices (voice.c voice_over; audio.c averages it) */
    uint32_t hall_half, hall;                /* the hall kernels the second core had: this half's ticks, the last
                                              * half's (fx.c mix_parts2; voice.c voice_c1_q4) */
    uint8_t c1m;                             /* the parts the second core rendered last block (bit k) */
    volatile uint8_t reset;                  /* the console asks for a fresh count (taken at a half's end) */
} ap;
static uint32_t c1_cpu_q8 __attribute__((unused)), c1_cpu_rem __attribute__((unused));       /* the second core's load: its parts' ticks a half averaged as song.cpu_q8
                                              * is (audio.c; console cpu2_pct, INFO's CPU row) */
static uint32_t ap_part_c0[NPART];           /* the last block: a part's render on this core */
static uint32_t ap_part_c1[NPART] __attribute__((aligned(32)));   /* .. on the second core (its line) */
#ifndef AP_TICKS
#define AP_TICKS() fm1_ticks()
#endif
#define AP_BEGIN() (ap.t = AP_TICKS())
#define AP_MARK(s) do { uint32_t ap_now = AP_TICKS(); ap.half[s] += ap_now - ap.t; ap.t = ap_now; } while (0)
#define AP_PART(slot, call) do { uint32_t ap_t0 = AP_TICKS(); call; (slot) = AP_TICKS() - ap_t0; } while (0)

static void ap_parts_done(uint32_t c1mask)   /* this core, the block's parts rendered: theirs into the half's */
{
    uint32_t k;
    ap.c1m = (uint8_t)c1mask;
    for (k = 0; k < NPART; k++) {
        uint32_t d = c1mask >> k & 1u ? ap_part_c1[k] : ap_part_c0[k];
        ap.half[AP_P0 + k] += d;
        if (c1mask >> k & 1u)
            ap.c1_half += d;
    }
}
/* a part's last block's ticks, on whichever core rendered it */
static inline uint32_t ap_part_last(uint32_t k) { return ap.c1m >> k & 1u ? ap_part_c1[k] : ap_part_c0[k]; }

static uint32_t ap_half_end(void)            /* audio ISR, a half rendered: its stages into the totals; the second
                                              * core's ticks this half */
{
    uint32_t i, c1 = ap.c1_half;
    if (ap.reset) {
        ap.reset = 0;
        ap.halves = 0;
        for (i = 0; i < AP_N; i++) {
            ap.sum[i] = 0;
            ap.max[i] = 0;
        }
    }
    ap.fix = ap.half[AP_EV] + ap.half[AP_FX] + ap.half[AP_MASTER] + ap.half[AP_OUT];
    ap.hall = ap.hall_half;
    ap.hall_half = 0;
    for (i = 0; i < AP_N; i++) {
        uint32_t h = ap.half[i];
        ap.sum[i] += h;
        if (h > ap.max[i])
            ap.max[i] = h;
        ap.half[i] = 0;
    }
    ap.halves++;
    ap.c1_half = 0;
    return c1;
}
