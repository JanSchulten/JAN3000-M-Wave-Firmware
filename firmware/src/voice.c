/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
/* Voice allocation, envelopes, LFO and per-track rendering.
 * Runs in the audio ISR.
 *
 * Each synth part has its own NVOICE voices (so MONO / LEGATO / UNISON keep using
 * v[0..]), but only NVOICE of all the parts' voices sound at once, more while the CPU has room (M-Vave-OP1:
 * voice_space): a part that starts a voice while the budget is full takes one from any part (voice_victim): the oldest
 * released voice, else the oldest extra UNISON voice, else the oldest held voice of a
 * POLY part that is not its lowest note. A voice taken from another part fades out
 * over one block (stage 4: the envelope goes to 0, the block's amplitude ramp
 * declicks it); one of the part's own is restarted in place, as before. Extra UNISON
 * voices only start when there is room. */
static uint32_t vage;                                   /* voice ages: one clock for every part */
static int32_t lfo_wave(track_t *t, uint32_t ph)
{
    switch (t->p[P_LWAVE]) {
    case 1:
        return osc_tri(ph);
    case 2:
        return (int32_t)(ph >> 16) - 32768;
    case 3:
        return ph < 0x80000000u ? 32767 : -32767;
    case 4:
        return (int32_t)(t->lfo_rnd >> 16) - 32768;
    default:
        return osc_sine(ph);
    }
}

/* the S&H value of a new LFO cycle. Parts 1..3 draw it from the shared generator (rng); part 4 has its
 * own xorshift, so the shared sequence, which also seeds the engines' noise (PHYS, VOICE, ..), does not
 * depend on part 4's LFO (the golden renders rely on it) */
#define LFO_SHARED_RNG 3u
static uint32_t lfo_rand(track_t *t)
{
    uint32_t s = t->lfo_rnd ? t->lfo_rnd : 0x9E3779B9u;
    if (trk_index(t) < LFO_SHARED_RNG)
        return rng();
    s ^= s << 13;
    s ^= s >> 17;
    s ^= s << 5;
    return s;
}

/* LFO 2 (1.2, #154; params.c N_LSYNC): with SYNC on, one cycle lasts the note value of the tempo (fx.c div_samples:
 * BPM, or the external clock's measured tempo while it runs), whatever RATE says (the matrix's RATE too): the phase
 * advances 2^32 x CTL / cycle a block (two 32-bit divides; the 1-bit truncation of 0xFFFFFFFF drifts by less than a
 * millionth of a cycle a cycle). OFF: RATE's table, as before */
static uint32_t div_samples(uint32_t div);         /* (fx.c) */
static uint32_t beat_samples(void);                /* (fx.c) */
static __attribute__((noinline)) uint32_t lfo_sync_calc(const track_t *t)   /* (not inlined: its divides stay out of
                                                                            * the audio ISR's loop over the tracks) */
{
    uint32_t cyc, q, r;
    cyc = div_samples(LSYNC_DIV[(uint32_t)t->p[P_LSYNC] % NELEM(LSYNC_DIV)]);
    cyc = cyc ? cyc : 1u;
    q = 0xFFFFFFFFu / cyc;
    r = 0xFFFFFFFFu % cyc;
    return q * CTL + (r * CTL + CTL) / cyc;
}
/* M-Vave-OP1 (the audio plan, Phase 2.2): the step is a function of SYNC and the quarter alone, so it is made once a
 * change of either (three divides a part a block before, the index's modulo and the two of 2^32 / cycle): lsync_c, the
 * part's own (indexed by its part: the second core), keyed on both. At boot q 0 and sync 0: never a key (SYNC 0 is OFF,
 * and lfo_sync_inc is not asked; the quarter is never 0) */
static struct { uint32_t q, inc; int16_t sync; } lsync_c[NTRK];
static __attribute__((noinline)) uint32_t lfo_sync_inc(const track_t *t)   /* (out of line: off the ISR's loop budget) */
{
    uint32_t q = beat_samples(), k = trk_index(t) % NTRK;
    int16_t sync = t->p[P_LSYNC];
    if (lsync_c[k].q != q || lsync_c[k].sync != sync) {
        lsync_c[k].inc = lfo_sync_calc(t);
        lsync_c[k].q = q;
        lsync_c[k].sync = sync;
    }
    return lsync_c[k].inc;
}

#if FELUCCA_CPU2
/* the LFO's block, in two (after Felucca 1.6.1): its phase on the part's own core, in track_render (at the RATE the
 * matrix may have moved, mod.c), and the rest after the parts (fx.c mix_block, part by part in their order: lfo_rand
 * draws parts 1..3 from the shared generator, so its sequence is the same on one core or two). Nothing reads the LFO
 * between the two: track_render took this block's value before the phase moved, mod_begin reads it at the next
 * block's start, and the rest reads only values the matrix never moves (WAVE, POL, FADE) */
static void track_lfo_adv(track_t *t)
{
    uint32_t old = t->lfo_ph;
    t->lfo_ph += t->p[P_LSYNC] ? lfo_sync_inc(t) : LFO_INC[t->p[P_LRATE] & 127];
    t->lfo_wrap = t->lfo_ph < old;
}
static void track_lfo_end(track_t *t)
{
    if (t->lfo_wrap) {
        t->lfo_wrap = 0;
        t->lfo_prev = (int16_t)mod_sh(t);               /* mod.c SLEW: it glides on from there */
        t->lfo_rnd = lfo_rand(t);
    }
#else
static void track_lfo_tick(track_t *t)                  /* (one core: the whole block in track_render) */
{
    uint32_t old = t->lfo_ph;
    t->lfo_ph += t->p[P_LSYNC] ? lfo_sync_inc(t) : LFO_INC[t->p[P_LRATE] & 127];
    if (t->lfo_ph < old) {
        t->lfo_prev = (int16_t)mod_sh(t);               /* mod.c SLEW: it glides on from there */
        t->lfo_rnd = lfo_rand(t);
    }
#endif
    t->lfo_val = lfo_wave(t, t->lfo_ph);
    if (t->p[P_LPOL])                                   /* UNI: 0..+1 (the depths reach as far, one way only) */
        t->lfo_val = (t->lfo_val + 32768) >> 1;
    if (t->lfo_fade < 32767) {
        int32_t step = (int32_t)(ENV_LIN[t->p[P_LFADE] & 127] >> 9);
        t->lfo_fade = t->p[P_LFADE] ? clamp(t->lfo_fade + (step ? step : 1), 0, 32767) : 32767;
    }
}
#if FELUCCA_CPU2
static void track_lfo_tick(track_t *t)                  /* the whole block at once (the host tests) */
{
    track_lfo_adv(t);
    track_lfo_end(t);
}
#endif

/* voices the engine may use (POLY and UNISON): its cap, else all of them */
static uint32_t trk_nvoice(const track_t *t)
{
    uint32_t c = ENGINES[t->engine]->poly;
    return c && c < NVOICE ? c : NVOICE;
}

/* the part's voice mode: P_VOICE, POLY for an engine of hits (engine_t.oneshot: DRUM) */
static uint32_t trk_vmode(const track_t *t)
{
    return ENGINES[t->engine]->oneshot ? V_POLY : (uint32_t)t->p[P_VOICE];
}

/* ------------------------------------------------- the shared voice budget --- */
static uint32_t voices_busy(void)                       /* sounding voices of all parts (not the fading ones) */
{
    uint32_t p, i, n = 0;
    for (p = 0; p < NPART; p++)
        for (i = 0; i < NVOICE; i++)
            n += trk[p].v[i].active && trk[p].v[i].stage != 4u;
    return n;
}

/* M-Vave-OP1 (the audio plan's 2.8c): what a part costs, in tenths of a percent of a half buffer (2.9 ms): its own
 * while a voice of it sounds (PART_PM: the prelude, the mix into the sums, the render's end; and INS_PM while its INSERT
 * has a TYPE, EQ_BAND_PM a band its EQ plays) and each voice sounding (VOICE_PM), ENGINES[] order, a retired number 0.
 * Both are the mean of a steady hold on the unit (the device run of 2026-12-14, docs/MESSLAUF_1.md: build/device-test/
 * engine_cost_runner.py, the engine's dearest POLY preset on the host, one note and four held 7 s on track 1, its stage
 * p1 averaged over 5 s, both cores' ticks when its voices split, 2ND CORE ON; the voices sounding from the host): a
 * voice is the slope from one note to four, the part's own what one note has over it. Not the worst half, as until
 * then (2026-12-12, 8 notes: HRMNC 19.5 %, PRTCL 12, SWARM 10.6, the integer engines from ENG_VCOST's host estimates,
 * GRAIN 1.2 where it costs 4.3 and PHYS 2.2 where it costs 12.2): the limits below leave the spread around the mean.
 * HRMNC by AIR PAD's AUX: OUT and AUX 17.7 %, OUT alone (AUX 0) 13.7, AUX alone (127) 8.8 (plaits_voice.c plv_params
 * derives the outputs from AUX). DRUM and VDRUM: the hits of fm1_devtest.py vdrum_scene (8 lanes 1/16 apart) over the
 * lanes sounding (4.4, 3.4). ACID (MONO): its one voice less the part's own of the others. SAMPLE (nothing on the unit to
 * play) from the host's instructions against ANALOG's, and its own as the others'. The same figures are in hardware.md */
static const uint8_t VOICE_PM[NENGINES] = {
    38,                 /* 0 ANALOG (PWM STR) */
    0, 0,               /* 1 DIGITAL, 2 PHASE (retired) */
    11,                 /* 3 LOFI (ARP 8BIT) */
    27,                 /* 4 SAMPLE (the host's SAX x ANALOG) */
    0, 0,               /* 5 VOICE, 6 TRIO (retired) */
    45,                 /* 7 WHEEL (FULL ORGAN) */
    43,                 /* 8 GRAIN (CLOUD PAD) */
    122,                /* 9 PHYS (BOWED METAL) */
    37,                 /* 10 DRUM (a lane, 808 KIT) */
    30,                 /* 11 NOISE (RAIN) */
    43,                 /* 12 FM6 (BRASS) */
    0,                  /* 13 SLICE (retired) */
    38,                 /* 14 ANALOG2 (SWEEP PAD) */
    30,                 /* 15 VDRUM (a lane) */
    0,                  /* 16 DBOX (retired) */
    73,                 /* 17 WSHAPE (SWEEP) */
    177,                /* 18 HRMNC with OUT and AUX (AIR PAD; voice_pm: OUT alone 137, AUX alone 88) */
    82,                 /* 19 PRTCL (DUST CLOUD) */
    92,                 /* 20 WTABLE (WAVE SCAN) */
    89,                 /* 21 SWARM (DRONE; SAW CLOUD 81) */
    34,                 /* 22 ACID */
};
static uint32_t voice_pm(const track_t *t)      /* a voice of part t (the engine it renders; HRMNC by AUX) */
{
    uint32_t e = eng_idx(t->engine);
    if (e == ENGI_HARMON)
        return !t->p[P_E3] ? 137u : t->p[P_E3] >= 127 ? 88u : 177u;
    return VOICE_PM[e];
}
/* a part's own (one note's cost over its voice's, less track 1's EQ band the run had on: 1.9 %, the same rows on track 2
 * without it): 4.3 to 5.5 % whatever the engine, PRTCL 10.1 (its own buffers), WTABLE 6.9; those not measured 4.7. A
 * silent part costs 1.4 % (the LFO tick, a cleared buffer), which the fixed share holds. The INSERT 3.5 % (ANALOG PWM
 * STR with and without, one note and four alike; TYPE SOFT measured, the others taken as the same), an EQ band 1.9 %
 * (one LOW SHELF measured; more bands taken as that many times it). The sends are not counted: on the host a tenth of
 * the part's own */
static const uint8_t PART_PM[NENGINES] = {
    47, 0, 0, 43, 47, 0, 0, 48, 48, 55, 47, 47, 53, 0, 46, 47, 0, 49, 44, 101, 69, 46, 47,
};
#define INS_PM 35u
#define EQ_BAND_PM 19u
static uint32_t eq_bands(uint32_t k);           /* (eq.c) */
static uint32_t part_pm(const track_t *t)       /* part t's own while a voice of it sounds, whatever their number */
{
    return PART_PM[eng_idx(t->engine)] + (t->p[P_ITYPE] ? INS_PM : 0u) + eq_bands(trk_index(t) % NTRK) * EQ_BAND_PM;
}
/* the parts may cost 77 % of a half less a fixed share for the events, the master, out and the silent parts (the run
 * of 2026-12-12: ev 8 %, master 5, out 9 with the USB tap running, 2 to 3 without): 62 %, VOICE_LIMIT. The FX chain's
 * cost varies with the types and the sends, so it is measured: audio.c keeps the last halves' events, FX, master and
 * out (aprof.c ap.fix) as an average in voice_fix_q4, and what it has over the fixed 15 % comes off the limit
 * (voice_over; the device run of 2026-12-13, docs/MESSLAUF_1.md run 3: 41 % in the full load with DELAY CLOUD, the
 * FLANGER, the EQ and the COMP, where the model without it admitted voices the shedding then took, 4 116 in five
 * minutes), down to 22 % at the least. The host has no timer (nothing over: the limit is 62 %, deterministic); a chain
 * that wakes under a chord struck on silence is measured a half late, and audio.c's shedding (85 % twice in a row)
 * stays the guard behind it. 77 % and not more (2026-12-14): the costs are means, and a half's spread around them (the
 * notes' starts in ev, the voices' own) put CPU0's halves 13 points over their median at the 99th percentile in the full
 * load (docs/MESSLAUF_1.md: the host replay); at 83 % the guard did the model's work there, 4 200 voices shed in five
 * minutes.
 * With the second core rendering (voice_two: cpu2.c sets it once the core is up with its FPU right, clears it when the
 * core retires; the tests set it) a half is the fixed share and the longer of the two cores' renders (fx.c mix_split
 * balances those alone), so the limit is on the busier core at the best split the model finds (voice_sum), not on the
 * sum: VOICE_CORE2, the same 62 %. A split part's own stays on this core (its prelude, and the part after its voices).
 * Eight AIR PAD notes are then 6 (three a core, 57.5 % here with the part's own; a seventh is 70.8 % on one of them,
 * shed on the unit in runs 2 and 3), eight GLASS BELL all 8 (four a core, 59.2 %); a part whose voices cannot be split
 * (engine_t.vsplit 0) goes to a core whole. The hall kernels the second core has (fx.c hall_job: a block late, beside
 * the parts) are measured as the chain is (voice_c1_q4) and are its load before any part: on the unit's run 2026-12-14
 * up to 21 % of a half */
#ifndef VOICE_LIMIT                             /* (tests/worstcase_test.c lifts both: the most voices the mix can meet) */
#define VOICE_LIMIT 620u
#endif
#ifndef VOICE_CORE2
#define VOICE_CORE2 620u
#endif
#define VOICE_FIXED 150u                        /* the fixed share the limits leave room for */
#define VOICE_OVER_MAX 400u                     /* .. and the most a dearer chain takes off them */
static volatile uint16_t voice_fix_q4;          /* audio.c: the halves' ev + fx + master + out averaged, tenths of a
                                                 * percent of a half, Q4 (0: nothing measured) */
static volatile uint16_t voice_c1_q4;           /* audio.c: the second core's hall kernels a half averaged, the same */
static uint32_t voice_over(void)                /* what the chain costs over the fixed share */
{
    uint32_t f = voice_fix_q4 >> 4;
    return f <= VOICE_FIXED ? 0u : f - VOICE_FIXED > VOICE_OVER_MAX ? VOICE_OVER_MAX : f - VOICE_FIXED;
}
static uint8_t voice_two;                       /* the second core renders: the two-core limit */

/* M-Vave-OP1: as many voices as the CPU allows. First the cost model (2.8c): a new voice starts without taking one only
 * while the voices sounding (the fading ones aside; those started this half are among them) and the new one are within
 * VOICE_LIMIT, so a chord that would not fit the half steals as a ninth note always did (voice_alloc: the oldest held
 * note goes, never the bass) instead of being admitted and shed held two halves later (the run: 8 AIR PAD notes at 156 %,
 * 6 of them shed, the chord thinning 6 ms after it was struck; now 3 sound from the start). A part whose voices are all
 * its basses is over the model with nothing to take: then the note is admitted over it (voice_room, hard) and the
 * shedding guards. Deterministic on the unit and the host alike (nothing measured goes in). Then the live load: NVOICE
 * sound at once always; one more (up to every part's NVOICE) while the last half buffer's load (audio.c, the render and
 * TIMER5 nested in it) was under VOICE_ADMIT, one a half at the most, so the next half measures it before another comes
 * (a chord on four parts at once: the ninth voice now, the rest taken as before). Before the first half, and on the
 * host (no audio.c), the load reads full: the budget is NVOICE, as Felucca's */
#define VOICE_ADMIT (75u * 256u / 100u)         /* the load under which a voice past NVOICE may start, Q8 */
static volatile uint8_t voice_load_q8 = 255;    /* audio.c: the last half's load, Q8 (255: full or unknown) */
static volatile uint8_t voice_extra;            /* a voice past NVOICE started this half (audio.c clears it) */
/* the model's sum: the voices sounding (the fading ones aside) and a new one of part t; *busy their count (out of line:
 * a note-on's work, not the ISR's every block). Returns 0 while it fits, else the sum. One core: the sum within
 * VOICE_LIMIT less the chain's (voice_over). Both: the busier core within VOICE_CORE2 less the chain's at the best
 * split, found as fx.c mix_split finds it: every set of parts on the second core, and the dearest part whose voices
 * may split (two at least) a voice at a time over while the busier core falls */
static __attribute__((noinline)) uint32_t voice_sum(const track_t *t, uint32_t *busy)
{
    uint32_t p, i, n = 0, pm = 0, over = voice_over(), s[NPART], nv[NPART], k = NPART, m, lo, h = voice_c1_q4 >> 4u;
    for (p = 0; p < NPART; p++) {
        nv[p] = &trk[p] == t;                           /* the part's voices, the new one in it */
        for (i = 0; i < NVOICE; i++)
            if (trk[p].v[i].active && trk[p].v[i].stage != 4u) {
                n++;
                nv[p]++;
            }
        s[p] = nv[p] ? part_pm(&trk[p]) + nv[p] * voice_pm(&trk[p]) : 0u;
        pm += s[p];
        if (ENGINES[trk[p].engine]->vsplit && nv[p] > 1u && (k == NPART || s[p] > s[k]))
            k = p;
    }
    *busy = n;
    if (!voice_two)
        return pm > VOICE_LIMIT - over ? pm : 0u;
    lo = pm > h ? pm : h;
    for (m = 0; m < 1u << NPART; m++) {
        uint32_t c1 = h, c0, cv;
        for (p = 0; p < NPART; p++)
            if (m >> p & 1u)
                c1 += s[p];
        c0 = pm + h - c1;
        if (k < NPART && !(m >> k & 1u))
            for (cv = voice_pm(&trk[k]), i = nv[k]; i > 1u && c0 > c1 + cv; i--) {   /* (while the busier core
                                                         * falls: with the halls the second core starts loaded) */
                c0 -= cv;
                c1 += cv;
            }
        if (c0 < c1)
            c0 = c1;
        if (c0 < lo)
            lo = c0;
    }
    return lo > VOICE_CORE2 - over ? pm : 0u;
}
static int voice_space(const track_t *t)        /* a voice of part t may start without taking one */
{
    uint32_t n;
    if (voice_sum(t, &n))
        return 0;
    if (n < NVOICE)
        return 1;
    if (n >= NPART * NVOICE || voice_extra || voice_load_q8 >= VOICE_ADMIT)
        return 0;
    voice_extra = 1;
    return 1;
}

static uint32_t lowest_held(const track_t *t)           /* index of the lowest held note (the bass), NVOICE = none */
{
    uint32_t i, low = NVOICE;
    for (i = 0; i < NVOICE; i++)
        if (t->v[i].active && t->v[i].gate && (low == NVOICE || t->v[i].note < t->v[low].note))
            low = i;
    return low;
}

/* the voice to give up for a new one (see the top); soft: only released voices and
 * extra voices of other non-POLY parts (also ones left after a mode change).
 * Returns its index, *pp its part; NVOICE = none */
static uint32_t voice_victim(const track_t *self, int soft, track_t **pp)
{
    uint32_t p, i, best = NVOICE, cat = 4;
    for (p = 0; p < NPART; p++) {
        track_t *t = &trk[p];
        uint32_t mode = trk_vmode(t);
        uint32_t low = mode == V_POLY ? lowest_held(t) : NVOICE;
        if (soft && t == self)
            continue;
        for (i = 0; i < NVOICE; i++) {
            const voice_t *v = &t->v[i];
            uint32_t c;
            if (!v->active || v->stage == 4u)
                continue;
            if (!v->gate)
                c = 1;                                  /* released */
            else if (mode != V_POLY && i > 0)
                c = 2;                                  /* extra UNISON, or a voice left by a mode / cap change */
            else if (!soft && mode == V_POLY && i != low)
                c = 3;                                  /* held, not the bass */
            else
                continue;
            if (c < cat || (c == cat && v->age < (*pp)->v[best].age)) {
                cat = c;
                best = i;
                *pp = t;
            }
        }
    }
    return best;
}

static uint32_t voice_kills;                            /* voices given up (budget, overload): console, hostsim */
static void voice_kill(voice_t *v)                      /* fade out over the next block (env_tick stage 4) */
{
    v->gate = 0;
    v->stage = 4;
    voice_kills++;
}

/* the budget is full: free a voice for part t, and more while the cost model still does not fit (a cheaper voice taken
 * for a dearer one: the voices sounding never creep over VOICE_LIMIT while there is one to take; one voice a note
 * where the live load alone is full, as before). 0 = nothing to take (soft) */
static int voice_room(track_t *t, int soft)
{
    track_t *vp = 0;
    uint32_t k, n;
    if (voice_space(t))
        return 1;
    for (;;) {
        k = voice_victim(t, soft, &vp);
        if (k == NVOICE)
            return !soft;                               /* hard: over the budget with nothing to take (every part down
                                                         * to its bass, which the model lets through; the live load
                                                         * alone: cannot happen, NPART < NVOICE) */
        voice_kill(&vp->v[k]);
        if (!voice_sum(t, &n))
            return 1;
    }
}

static voice_t *voice_reuse(track_t *t, voice_t *v)
{
    if (v->stage == 4u)
        voice_room(t, 0);                               /* its budget was taken before this block */
    return v;
}

/* POLY allocation (within the engine's voice cap). DRUM: reuse its lane; other engines: the same note.
 * Else a free voice: ROTATE takes
 * the next one round-robin (release tails ring out), REUSE (or any GLIDE) takes
 * the free voice whose last pitch is closest, so poly portamento moves each
 * voice the shortest way. Steal: the oldest released voice, else the oldest
 * held one, never the lowest held note (the bass). A free voice needs room in the
 * shared budget: when the voice to give up is one of this part's, it is restarted
 * in place instead. */
static voice_t *voice_alloc(track_t *t, uint32_t note)
{
    uint32_t i, np = trk_nvoice(t), best = np, low = np, nfree = 0;
    int32_t bd = 0x7FFFFFFF;
    if (t->engine == ENGI_DRUM || t->engine == ENGI_VDRUM) {   /* a lane / part that sounds: its voice */
        voice_t *v = t->engine == ENGI_DRUM ? drum_reuse(t, note) : vd_reuse(t, note);
        if (v)
            return voice_reuse(t, v);
    }
    for (i = 0; i < np; i++) {
        if (t->v[i].active && t->v[i].note == note)
            return voice_reuse(t, &t->v[i]);
        nfree += !t->v[i].active;
    }
    if (nfree && !voice_space(t)) {                     /* (voices go until the model fits: voice_room) */
        track_t *vp = 0;
        uint32_t k, n;
        for (;;) {
            k = voice_victim(t, 0, &vp);
            if (k == NVOICE)
                break;
            if (k < np && vp == t)
                return &t->v[k];                        /* our own: restart it in place (no click) */
            voice_kill(&vp->v[k]);
            if (!voice_sum(t, &n))
                break;
        }
    }
    if (t->p[P_ALLOC] || t->p[P_GLIDE]) {
        for (i = 0; i < np; i++) {
            int32_t d = t->v[i].pitch_cur - (int32_t)note * 16;
            if (t->v[i].active)
                continue;
            d = d < 0 ? -d : d;
            if (!t->v[i].pitch_cur)
                d = 0x7FFFFFF0;                          /* never played: last choice */
            if (d < bd) {
                bd = d;
                best = i;
            }
        }
    } else {
        for (i = 0; i < np && best == np; i++) {
            uint32_t k = (t->rr + i) % np;
            if (!t->v[k].active)
                best = k;
        }
        t->rr = (uint8_t)((best == np ? t->rr : best) + 1u) % np;
    }
    if (best < np)
        return &t->v[best];
    for (i = 0; i < np; i++)                             /* the lowest held note is protected */
        if (t->v[i].gate && (low == np || t->v[i].note < t->v[low].note))
            low = i;
    for (i = 0; i < np; i++)                             /* oldest released (not one fading out for another part) */
        if (!t->v[i].gate && t->v[i].stage != 4u && (best == np || t->v[i].age < t->v[best].age))
            best = i;
    if (best == np)
        for (i = 0; i < np; i++)                         /* oldest held, not the bass */
            if (i != low && (best == np || t->v[i].age < t->v[best].age))
                best = i;
    return voice_reuse(t, &t->v[best == np ? 0 : best]);
}

/* glide: RATE = a fixed speed, TIME = the same time for any interval */
static void glide_set(track_t *t, voice_t *v, int glide)
{
    if (!glide || !v->pitch_cur) {
        v->pitch_cur = v->pitch16;
        v->gstep = 0;
        return;
    }
    if (t->p[P_GLMODE]) {
        int32_t d = v->pitch16 - v->pitch_cur, ticks = 1 + t->p[P_GLIDE] * t->p[P_GLIDE] / 8;
        d = d < 0 ? -d : d;
        v->gstep = d / ticks > 0 ? d / ticks : 1;
    } else {
        v->gstep = 0;
    }
}

static void voice_start(track_t *t, voice_t *v, uint32_t note, uint32_t vel, int glide)
{
    const engine_t *e = ENGINES[t->engine];
    int sounding = v->active && v->stage != 0;
    uint32_t ph0 = v->ph[0], ph1 = v->ph[1], ph2 = v->ph[2];
    int32_t s0 = v->s[0], s1 = v->s[1], s4 = v->s[4], s5 = v->s[5], s6 = v->s[6], s7 = v->s[7];
    uint32_t keep = e->keep;
    v->note = (uint8_t)note;
    v->vel = (uint8_t)vel;
    v->gate = 1;
    v->active = 1;
    v->stage = 1;
    v->age = ++vage;
    v->pitch16 = (int32_t)note * 16;
    v->mvel = t->m_vel;                                 /* mod.c: the note's VEL and RAND */
    v->mrnd = t->m_rnd;
    t->m_vi = (uint8_t)voice_index(t, v);
    glide_set(t, v, glide);
    if (!sounding) {
        v->env = 0;
        v->env_out = 0;
        v->side = t->sp_alt;                            /* SPREAD: left, right, left .. (UNISON: mono_play); a */
        t->sp_alt ^= 1u;                                /* sounding voice keeps its side (no jump) */
    }                                                   /* sounding: the attack starts from the current level */
    e->note_on(t, v);
    if (sounding && !e->sampled) {                     /* retrigger / steal: keep phases and filter */
        v->ph[0] = ph0;                                 /* states (resetting them clicks) */
        v->ph[1] = ph1;
        v->ph[2] = ph2;
        if (keep & 0x01u)                               /* engine_t.keep: the slots the engines use */
            v->s[0] = s0;
        if (keep & 0x02u)
            v->s[1] = s1;
        if (keep & 0x10u)
            v->s[4] = s4;
        if (keep & 0x20u)
            v->s[5] = s5;
        if (keep & 0x40u)
            v->s[6] = s6;
        if (keep & 0x80u)
            v->s[7] = s7;
    }
}

/* MONO / LEGATO / UNISON: one note on one voice (eight for UNISON, or the
 * engine's voice cap, spread by DETUNE over the same width) */
static void mono_play(track_t *t, uint32_t note, uint32_t vel, int retrig, int glide)
{
    uint32_t mode = (uint32_t)t->p[P_VOICE], nv = mode == V_UNISON ? trk_nvoice(t) : 1u, i;
    for (i = 0; i < nv; i++) {
        voice_t *v = &t->v[i];
        int32_t k = 2 * (int32_t)i - (int32_t)(nv - 1u);   /* -7 .. 7 */
        if (nv > 1u && nv < NVOICE)
            k = k * (NVOICE - 1) / (int32_t)(nv - 1u);      /* fewer voices: the outer ones as wide */
        v->fine = nv > 1u ? k * t->p[P_DETUNE] * 56 / 889 : 0;   /* up to ~±40 cents */
        if (retrig || !v->active || !v->gate) {
            if ((!v->active || v->stage == 4u) && !voice_room(t, i > 0))
                continue;                                   /* no room for this extra UNISON voice */
            /* level: about the same sum for 8 or 4 voices at random phases */
            voice_start(t, v, note, nv >= NVOICE ? vel * 36u / 100u : nv > 1u ? vel / 2u : vel, glide);
            v->side = (uint8_t)(i & 1u);                    /* SPREAD: the detuned voices alternate */
            if (nv > 1u && i && !ENGINES[t->engine]->sampled) {   /* random start phases: */
                static uint32_t seed = 0x1234567u;          /* in phase they stack, evenly spread they cancel */
                seed = seed * 1664525u + 1013904223u;
                v->ph[0] += seed;
            }
        } else {                                            /* legato: new pitch, same envelope */
            v->note = (uint8_t)note;
            v->pitch16 = (int32_t)note * 16;
            v->mvel = t->m_vel;
            v->mrnd = t->m_rnd;
            if (vel > v->vel && nv == 1u)
                v->vel = (uint8_t)vel;
            glide_set(t, v, glide);
        }
    }
    t->mono_note = (uint8_t)note;
}

/* the note the mono stack asks for (PRIO: LAST / LOW / HIGH), 0 = none */
static uint32_t mono_pick(const track_t *t)
{
    uint32_t i, n;
    if (!t->nmono)
        return 0;
    n = t->mono_stack[t->nmono - 1u];
    for (i = 0; i < t->nmono; i++) {
        if (t->p[P_PRIO] == 1 && t->mono_stack[i] < n)
            n = t->mono_stack[i];
        if (t->p[P_PRIO] == 2 && t->mono_stack[i] > n)
            n = t->mono_stack[i];
    }
    return n;
}

static void mono_remove(track_t *t, uint32_t note)
{
    uint32_t j, k = 0;
    for (j = 0; j < t->nmono; j++)
        if (t->mono_stack[j] != note)
            t->mono_stack[k++] = t->mono_stack[j];
    t->nmono = (uint8_t)k;
}

static void trk_note_on(track_t *t, uint32_t note, uint32_t vel)
{
    uint32_t any = 0, i, mode = trk_vmode(t);
    if (t->p[P_MUTE] || t->out == TOUT_MIDI)          /* (MUTE; M-Vave-OP1: T OUT MIDI, LOCAL OFF: midi_out.c) */
        return;
    if (t->xf_on || t->eng_req != t->engine) {          /* engine switch under way: after the fade */
        for (i = 0; i < t->xp_n && t->xp_note[i] != note; i++)
            ;
        if (i == t->xp_n && t->xp_n < 4u)
            t->xp_n++;
        i = i < t->xp_n ? i : t->xp_n - 1u;             /* (full: the last one is replaced) */
        t->xp_note[i] = (uint8_t)note;
        t->xp_vel[i] = (uint8_t)vel;
        return;
    }
    mod_note(t, note, vel);                             /* the matrix's VEL / KEY / RAND */
    for (i = 0; i < NVOICE; i++)
        any |= t->v[i].gate;
    if (!any) {                                        /* fresh phrase: LFO retrigger (TRIG NOTE) and fade */
        if (!t->p[P_LTRIG])
            t->lfo_ph = (uint32_t)t->p[P_LPHASE] << 25;
        t->lfo_fade = 0;
    }
    if (mode == V_POLY) {
        voice_t *v = voice_alloc(t, note);
        t->nmono = 0;                                   /* no stale mono stack after a mode change */
        t->mono_note = 0;
        v->fine = 0;
        voice_start(t, v, note, vel, t->p[P_GLIDE] != 0 && !ENGINES[t->engine]->oneshot);
        return;
    }
    {
        uint32_t sounding = t->mono_note && t->v[0].active && t->v[0].gate, want;
        mono_remove(t, note);
        if (t->nmono >= 8u)
            mono_remove(t, t->mono_stack[0]);
        t->mono_stack[t->nmono++] = (uint8_t)note;
        want = mono_pick(t);
        if (sounding && want == t->mono_note)
            return;                                     /* LOW / HIGH priority: this key does not win */
        if (mode == V_MONO)                             /* MONO: always retrigger, glide when GLIDE is set */
            mono_play(t, want, vel, 1, t->p[P_GLIDE] != 0 || t->slide_glide);
        else                                            /* LEGATO / UNISON: glide only between held notes */
            mono_play(t, want, vel, !sounding, sounding && (t->p[P_GLIDE] != 0 || t->slide_glide));
    }
}

static void trk_note_off(track_t *t, uint32_t note)
{
    uint32_t i, k = 0, mode = trk_vmode(t);
    for (i = 0; i < t->xp_n; i++)                       /* not sounding yet (engine switch): forget it */
        if (t->xp_note[i] != note) {
            t->xp_note[k] = t->xp_note[i];
            t->xp_vel[k++] = t->xp_vel[i];
        }
    t->xp_n = (uint8_t)k;
    mono_remove(t, note);                              /* a mode change must not retain a released key */
    if (mode != V_POLY) {
        uint32_t nv = mode == V_UNISON ? trk_nvoice(t) : 1u;
        if (t->mono_note == note) {
            uint32_t next = mono_pick(t);
            if (next) {                                 /* fall back to a held note, legato */
                mono_play(t, next, t->v[0].vel, 0, t->p[P_GLIDE] != 0);
            } else {
                for (i = 0; i < nv; i++)
                    if (t->v[i].gate) {
                        t->v[i].gate = 0;
                        t->v[i].stage = 3;
                    }
                t->mono_note = 0;
            }
        }
    }
    for (i = 0; i < NVOICE; i++)                        /* a fallback above already has its new pitch */
        if (t->v[i].note == note && t->v[i].gate) {
            t->v[i].gate = 0;
            t->v[i].stage = 3;
        }
}

static void trk_all_off(track_t *t)
{
    uint32_t i;
    for (i = 0; i < NVOICE; i++) {
        t->v[i].gate = 0;
        t->v[i].stage = t->v[i].active ? 3 : 0;
    }
    t->nmono = 0;
    t->mono_note = 0;
    t->xp_n = 0;
}

/* engine switch, at each block start (events_block), before any note of the block. The UI writes
 * eng_req and the new engine's P_E0..P_E7 together (IRQ off). The part's sounding voices (released by
 * the preset change) then fade out over XF_BLOCKS blocks on the old engine, rendered with its own
 * parameters (pe_old: an engine never reads another engine's values, which index its tables); only
 * then the engine switches and the notes that came during the fade start on it. A part with nothing
 * sounding switches at once. */
#define XF_BLOCKS 4u                                    /* 4 x 32 samples: 2.9 ms */
static void engine_block(track_t *t)
{
    uint32_t i, any = 0;
    if (t->xf_on || t->eng_req != t->engine) {
        if (!t->xf_on) {
            for (i = 0; i < NVOICE; i++)
                any |= t->v[i].active;
            if (any) {
                t->xf_on = 1;
                t->xf = XF_BLOCKS;
                return;
            }
        } else if (t->xf) {
            return;                                     /* still fading (track_render counts down) */
        }
        for (i = 0; i < NVOICE; i++) {                  /* faded to 0: gone */
            voice_t *v = &t->v[i];
            v->active = v->gate = 0;
            v->stage = 0;
            v->env = v->env_out = 0;
        }
        t->engine = eng_idx(t->eng_req);
        eng_mem_claim(t);                               /* its state region, before the waiting notes */
        t->xf_on = 0;
        t->nmono = 0;
        t->mono_note = 0;
        {
            uint32_t n = t->xp_n;
            t->xp_n = 0;
            for (i = 0; i < n; i++)
                trk_note_on(t, t->xp_note[i], t->xp_vel[i]);
        }
    }
    eng_mem_claim(t);                                   /* (an engine set directly: power-on, a test) */
    for (i = 0; i < 8u; i++)                            /* the engine's own values, for a later fade */
        t->pe_old[i] = t->p[P_E0 + i];
}

/* ENV SYNC (1.5, #175; P_ESYNC, params.c ESYNC_NAMES): ATK DEC REL as note values of the tempo (BPM, or the external
 * clock's measured tempo: fx.c beat_samples, as LFO 2 SYNC). The part's three steps, made once a block before its
 * voices (track_render; the parts render one at a time), as gen_tables.py makes ENV_LIN / ENV_EXP for a time in ms:
 * the attack's linear step 2^24 CTL / T (rounded), the decay's and release's 1 - e^-x (x = 4.6 CTL / T: ~99 % of the way
 * after T), here as x - x^2/2 + x^3/6 - x^4/24 (x <= 0.33 at the shortest, 1/64T at 240 BPM: under 0.04 % off). The
 * coefficient is Q16 as ENV_EXP's: past ~2 s it is a few units, the time within half of one (4BAR at 90 BPM: 2.5 %).
 * Value 0 (and a time below a block) takes the tables' 0, as with SYNC OFF. OFF: the tables' values, as before (looked
 * up once a block here instead of once a voice in env_tick: the same numbers) */
static uint32_t beat_samples(void);                /* (fx.c) */
_Static_assert(CTL == 32, "esync_one: 4.6 CTL in Q16 is 9646899");
#if FELUCCA_CPU2
#define T_ESYNC(t) ((t)->esync_k)                       /* the part's own (two cores render parts at once) */
#else
static uint32_t esync_k[3];      /* ATK's step, DEC's and REL's coefficient (Q16): the part's, this block (env_tick) */
#define T_ESYNC(t) esync_k                              /* (one core: one for the part rendering) */
#endif
static uint32_t esync_one(uint32_t quarter, int32_t v, uint32_t i)
{
    uint32_t u = ESYNC_UNITS[esync_idx(v)], T = quarter * u / 96u, x, x2, x3, x4;   /* T: samples */
    if (T < CTL)
        return i ? ENV_EXP[0] : ENV_LIN[0];
    if (!i)
        return ((1u << 24) * CTL + T / 2u) / T;
    x = (9646899u + T / 2u) / T;                        /* 4.6 CTL (CTL 32), Q16, rounded */
    if (x > 49152u)                                     /* (below ~200 samples: 0.75, the series 0.3 % low) */
        x = 49152u;
    x2 = x * x >> 16;
    x3 = x2 * x >> 16;
    x4 = x3 * x >> 16;
    x = x - x2 / 2u + x3 / 6u - x4 / 24u;
    return x < 1u ? 1u : x > 65535u ? 65535u : x;
}
/* M-Vave-OP1 (the audio plan, Phase 2.2): the three steps are a function of the quarter and the three times' note values
 * (esync_idx: 25 of them) alone, so they are made once a change of any (six divides a part a block before): esync_c
 * holds what the part's T_ESYNC(t) was made from, the part's own (indexed by its part: the second core). OFF puts q 0
 * (never a quarter), so ON again computes; the matrix (mod.c) moving a time a block misses a block, as it cost before */
static struct { uint32_t q, idx; } esync_c[NTRK];
static __attribute__((noinline)) void esync_calc(uint32_t *k, uint32_t q, const int16_t *p)   /* (not inlined: its
                                                              * divides stay out of the audio ISR's loop over the voices) */
{
    k[0] = esync_one(q, p[P_ATK], 0);
    k[1] = esync_one(q, p[P_DEC], 1);
    k[2] = esync_one(q, p[P_REL], 2);
}
static __attribute__((noinline)) void esync_coef(track_t *t)   /* (out of line, as before: the key's work off the
                                                              * ISR's loop over the voices) */
{
    const int16_t *p = t->p;
    uint32_t *k = T_ESYNC(t), part = trk_index(t) % NTRK;
    if (p[P_ESYNC]) {
        uint32_t q = beat_samples(), idx = esync_idx(p[P_ATK]) | esync_idx(p[P_DEC]) << 5 | esync_idx(p[P_REL]) << 10;
        if (esync_c[part].q != q || esync_c[part].idx != idx) {
            esync_calc(k, q, p);
            esync_c[part].q = q;
            esync_c[part].idx = idx;
        }
    } else {                                            /* OFF: the tables, as always */
        k[0] = ENV_LIN[p[P_ATK] & 127];
        k[1] = ENV_EXP[p[P_DEC] & 127];
        k[2] = ENV_EXP[p[P_REL] & 127];
        esync_c[part].q = 0;
    }
}

/* one control tick (CTL samples) of the amplitude envelope; returns Q15 */
static int32_t env_tick(track_t *t, voice_t *v)
{
    const int16_t *p = t->p;
    int32_t sus = (int32_t)p[P_SUS] << 17;              /* Q24 */
    switch (v->stage) {
    case 1:
        v->env += (int32_t)T_ESYNC(t)[0];               /* ATK's step (esync_coef: the table's, or ENV SYNC's) */
        if (v->env >= (1 << 24)) {
            v->env = 1 << 24;
            v->stage = 2;
        }
        break;
    case 2:
        v->env += mulq16(sus - v->env, T_ESYNC(t)[1]);
        break;
    case 3:
        v->env -= mulq16(v->env, T_ESYNC(t)[2]);
        if (v->env < (1 << 12)) {
            v->env = 0;
            v->stage = 0;
            v->active = 0;
        }
        break;
    case 4:                                             /* given up for another part: this block fades it */
        v->env = 0;
        v->stage = 0;
        v->active = 0;
        break;
    default:
        v->env = 0;
        break;
    }
    return v->env >> 9;
}

/* SPREAD (#148, fx.c mix_spread): while T_SPREAD(t) (mix_part sets it for the part it renders), track_render renders
 * the voices of side 0 into the part's SPREAD_BUF and the others into out, then adds SPREAD_BUF to out: out is every
 * voice, as always (the engines add into either the same way), SPREAD_BUF the left ones. A cost per block, none per
 * voice. A flag and a buffer per part with the second core (two parts render at once, fx.c mix_block), one for all
 * without (C1_NP 1) */
#if FELUCCA_CPU2
#define T_SPREAD(t) ((t)->spread_on)
#else
static uint8_t spread_on;
#define T_SPREAD(t) spread_on
#endif
static int32_t spread_buf[C1_NP][CTL] __attribute__((section(".pool")));
#define SPREAD_BUF(t) spread_buf[C1_PI(t)]
static __attribute__((noinline)) void spread_clear(int32_t *sb)
{
    uint32_t i;
    for (i = 0; i < CTL; i++)
        sb[i] = 0;
}
static __attribute__((noinline)) void spread_sum(int32_t *out, const int32_t *sb)
{
    uint32_t i;
    for (i = 0; i < CTL; i++)
        out[i] += sb[i];
}

/* MENU > AUDIO TUNE's two terms (track_render: whole 1/16 semitones in the pitch, the rest as a fine factor, no dead
 * zone), four signed divides a part a block on the target, made once when TUNE moves (M-Vave-OP1, the audio plan,
 * Phase 2.2). tune_c is refreshed at the block's start on this core (tune_block, from seq.c events_block before the
 * parts: a render only reads it, the second core's rule); a TUNE that differs from its key (the main loop moved it since;
 * a test before its first block) is computed as before, out of line (tune_terms): the same numbers in every case. At
 * boot all 0: TUNE 0's terms are 0 */
static struct { int32_t cents, tune, fine; } tune_c;
static __attribute__((noinline)) int32_t tune_terms(int32_t cents, int32_t *fine)
{
    int32_t tune = cents >= 0 ? cents * 16 / 100 : -((-cents * 16 + 99) / 100);
    *fine = (cents * 16 - tune * 100) * 2367 / 16000;   /* rest, in 1/4096 (1 ct = 2.367) */
    return tune;
}
static inline void tune_block(void)
{
    int32_t c = song.g[G_TUNE];
    if (c != tune_c.cents) {
        tune_c.tune = tune_terms(c, &tune_c.fine);
        tune_c.cents = c;
    }
}
static inline int32_t tune_of(int32_t cents, int32_t *fine)   /* the terms of cents: the cache's, or computed */
{
    if (cents == tune_c.cents) {
        *fine = tune_c.fine;
        return tune_c.tune;
    }
    return tune_terms(cents, fine);
}
/* the bend's fine term, r x 2367 / 2560 for the rest r (-15 .. 15) of the bend under a 1/16 semitone (track_render:
 * the divide a part a block on the target, Phase 2.2), rounded towards zero as the divide rounds: the table for
 * 0 .. 15, negated for a negative r (tests/divcache_test.c checks the 31 against the formula) */
static const int8_t BEND_FINE[16] = {0, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 12, 13};

/* render one block of a part into out (cleared here); returns the voices rendered. In three parts since the audio plan's
 * 2.8b (a part's voices on both cores, fx.c mix_parts2): the prelude once a block on this core (track_render_begin: the
 * part's per-block work and the terms every voice reads, into vblk[]), the voices (track_render_voices: those of a mask,
 * on either core, each touching its own state, the core's scratch and the part's terms, which nothing writes meanwhile),
 * and the end once on this core after the cores' buffers are added (track_render_end: SPREAD's sum, the engine's post,
 * the fade's values back). track_render is the three in a row, the one-core path */
/* Channel bend is live performance state, outside projects/presets. Q8 semitones. */
static int32_t midi_bend_q8[NTRK], midi_bend_target[NTRK];
typedef struct {                                        /* a part's terms of the block, for its voices on either core */
    int32_t lfo, tune, tune_fine, bend16, bend_fine;
    int16_t pe_new[8];                                  /* an engine switch's fade: the new engine's values, held back */
    uint8_t fade;
} vblk_t;
static vblk_t vblk[NTRK] __attribute__((section(".pool")));   /* (160 B: the pool, RAM's 4 KB headroom was 16 B short) */
static __attribute__((noinline)) void track_render_begin(track_t *t)
{
    const engine_t *e = ENGINES[t->engine];
    vblk_t *b = &vblk[trk_index(t) % NTRK];
    uint32_t i;
    int32_t lfo = mulq15(t->lfo_val, t->lfo_fade);
    int32_t bend, bend16, br;
    uint32_t ti = trk_index(t);
    b->tune = tune_of(song.g[G_TUNE], &b->tune_fine);   /* TUNE's terms (tune_c, above) */
    if (ENGINES[eng_idx(t->eng_req)] == &ENG_DRUM) {
        midi_bend_q8[ti] = midi_bend_target[ti] = 0;
    } else {
        int32_t d = midi_bend_target[ti] - midi_bend_q8[ti];
        /* ~6 ms smoothing, with an exact landing (no permanent small offset): a quarter of the way towards zero (d + 3
         * / 4 and d - 3 / 4 of before, as shifts of a positive value, Phase 2.2) */
        midi_bend_q8[ti] += d > 0 ? (d < 4 ? d : (d + 3) >> 2) : (d > -4 ? d : -((3 - d) >> 2));
    }
    bend = midi_bend_q8[ti];
    bend16 = bend >= 0 ? bend >> 4 : -((15 - bend) >> 4);   /* (bend / 16 and -((-bend + 15) / 16): positive, so shifts) */
    br = bend - bend16 * 16;                              /* -15 .. 15 */
    b->bend16 = bend16;
    b->bend_fine = br >= 0 ? BEND_FINE[br] : -BEND_FINE[-br];
    b->fade = (uint8_t)(t->xf_on && t->xf);
    if (MOD(t).on && MOD(t).ldep < 32767)               /* the matrix's DEPTH (mod.c) */
        lfo = mulq15(lfo, MOD(t).ldep);
    b->lfo = lfo;
    if (T_SPREAD(t))
        spread_clear(SPREAD_BUF(t));
    if (b->fade)                                        /* engine switch: the old engine, its own values */
        for (i = 0; i < 8u; i++) {
            b->pe_new[i] = t->p[P_E0 + i];
            t->p[P_E0 + i] = t->pe_old[i];
        }
#if FELUCCA_CPU2
    track_lfo_adv(t);                                   /* (the rest of its block after the parts: fx.c mix_block) */
#else
    track_lfo_tick(t);
#endif
    esync_coef(t);                                      /* this block's envelope steps for env_tick (ENV SYNC) */
    if (e->block)                                       /* the engine's per-part work (WHEEL: bars, rotor) */
        e->block(t);
}
/* the voices of vmask (bit i: voice i) into out (cleared here), on the core whose scratch is sc; returns those rendered */
static __attribute__((noinline)) uint32_t track_render_voices(track_t *t, int32_t *out, uint32_t n, uint32_t vmask,
                                                              uint32_t sc)
{
    const engine_t *e = ENGINES[t->engine];
    const int16_t *p = t->p;
    const vblk_t *b = &vblk[trk_index(t) % NTRK];
    const int32_t lfo = b->lfo, tune = b->tune, tune_fine = b->tune_fine, bend16 = b->bend16, bend_fine = b->bend_fine;
    const uint32_t fade = b->fade;
    uint32_t i, nr = 0;
    for (i = 0; i < n; i++)
        out[i] = 0;
    for (i = 0; i < NVOICE; i++) {
        voice_t *v = &t->v[i];
        vmod_t m;
        int32_t env, pitch;
        if (!(vmask >> i & 1u) || !v->active)        /* (the mask first: a voice outside it is the other core's,
                                                         * which may be ending it this block) */
            continue;
        m.sc = sc;
        {
            env = env_tick(t, v);
            if (e->ownenv && v->active) {               /* the engine's envelopes (FM6): they end the voice */
                if (e->done(t, v)) {
                    v->active = v->gate = 0;
                    v->stage = 0;
                    v->env = v->env_out = 0;
                    continue;
                }
                v->env = 1 << 24;                       /* (the ADSR's release never ends it) */
                env = 32767;
            }
            if (e->amp)                                 /* the engine's own amplitude curve */
                env = e->amp(t, v, env);
            m.envq15 = e->ownenv ? 0 : env;
            m.amp1 = e->ownenv ? env : mulq15(env, v->vel * 258);
            if (p[P_LD_AMP])
                m.amp1 = mulq15(m.amp1, 32767 - mulq15(p[P_LPOL] ? lfo : (lfo + 32768) >> 1, p[P_LD_AMP] * 258));
            if (fade) {                                 /* linear to 0 over the fade: x / XF_BLOCKS rounded towards zero
                                                         * (as the signed divide the target kept, Phase 2.2) */
                int32_t x = m.amp1 * (int32_t)(t->xf - 1u);
                m.amp1 = (x + ((x >> 31) & (int32_t)(XF_BLOCKS - 1u))) >> 2;
            }
            m.amp0 = v->env_out;
            v->env_out = m.amp1;
        }
        if (v->pitch_cur != v->pitch16) {               /* glide */
            int32_t d = v->pitch16 - v->pitch_cur;
            int32_t st = v->gstep ? v->gstep : (int32_t)(ENV_LIN[(p[P_GLIDE] ? p[P_GLIDE] : 40) & 127] >> 14);   /* slide: ~45 ms */
            if (st < 1)
                st = 1;
            v->pitch_cur += d > 0 ? (d < st ? d : st) : (-d < st ? d : -st);
        }
        if (!env && !m.amp0 && v->stage == 2 && !e->sampled)
            continue;                                   /* held at a silent sustain (SUS 0): nothing to render */
        pitch = v->pitch_cur + tune + bend16 + ((lfo * p[P_LD_PIT] * 3) >> 15) + ((m.envq15 * p[P_ED_PIT] * 3) >> 15);
        m.pitch16 = clamp(pitch, 0, 2047);
        m.inc = pitch_inc(m.pitch16);
        m.fine = v->fine + tune_fine + bend_fine;
        if (v->fine + tune_fine + bend_fine)             /* residual below 1/16 semitone */
            m.inc += (uint32_t)((int32_t)(m.inc >> 12) * (v->fine + tune_fine + bend_fine));
        m.cutoff = ((lfo * p[P_LD_FLT]) >> 7) + ((m.envq15 * p[P_ED_FLT]) >> 7);
        if (v->vel > 110)                               /* accent opens the filter with the env */
            m.cutoff += (m.envq15 * 24) >> 7;
        m.shape = (64 << 8) + ((lfo * p[P_LD_SHP]) >> 7) + ((m.envq15 * p[P_ED_SHP]) >> 7);
        if (MOD(t).on)                                  /* the modulation matrix (mod.c) */
            mod_voice(t, v, &m, v->fine + tune_fine + bend_fine);
        e->render(t, v, T_SPREAD(t) > v->side ? SPREAD_BUF(t) : out, n, &m);   /* (SPREAD: the left ones) */
        nr++;
    }
    return nr;
}
/* after the part's voices (nr of them), on this core: the part's sum out; returns the voices rendered */
static __attribute__((noinline)) uint32_t track_render_end(track_t *t, int32_t *out, uint32_t n, uint32_t nr)
{
    const engine_t *e = ENGINES[t->engine];
    const vblk_t *b = &vblk[trk_index(t) % NTRK];
    uint32_t i;
    if (T_SPREAD(t))
        spread_sum(out, SPREAD_BUF(t));                 /* out: every voice; SPREAD_BUF: the left ones */
    if (e->post && e->post(t, out, n, b->fade ? (int32_t)(32767u * (t->xf - 1u) / XF_BLOCKS) : 32767))
        nr += !nr;                                      /* (VDRUM's resonator rings on: the part still sounds) */
    if (b->fade) {
        for (i = 0; i < 8u; i++)
            t->p[P_E0 + i] = b->pe_new[i];
        t->xf--;
    }
    return nr;
}
static uint32_t track_render(track_t *t, int32_t *out, uint32_t n)
{
    track_render_begin(t);
    return track_render_end(t, out, n, track_render_voices(t, out, n, 0xFFu, 0));
}
