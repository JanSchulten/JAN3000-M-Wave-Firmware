/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
/* Effects: per track the DRIVE (the INSERT of 1.5), then sends into four shared buses (M-Vave-OP1): CHORUS, SHIMMER,
 * DELAY and REVERB, side by side. Each takes the tracks' sends to it alone, and its wet goes to the mix; the REVERB
 * takes as much of the other three's wet as MIX 2 says as well (params.c fx_lvl: CHR SHR DEL its feeds, REV the level of
 * its whole input; chain_reverb). Until the device runs of 2026-12-14 the four were one serial chain, and a CHORUS send
 * alone woke the SHIMMER, the DELAY and the REVERB: 27 % of a half buffer where its own is 5 % (docs/MESSLAUF_1.md).
 * Mono buses (the CHORUS, HALL, SHIMMER and the CLOUD add a side), stereo dry mix. */
#define DLY_LEN 65536u           /* 1.49 s: 1/4 fits from 41 BPM, 1/4D from 61, 1/2 from 81 */
/* M-Vave-OP1: the delay bus is FX1, of a TYPE (fx1.c): DELAY, or CLOUD (granular, in the delay's line). Its settings:
 * the main loop's (FX1 and CLOUD pages), kept with the project's extras (opstore.c); bytes the ISR reads a block at a
 * time: a knob writes one (a block with the step before is the same sound), a project all eight in one piece (opstore.c
 * xtra_fx1) */
enum { FX1_DELAY, FX1_CLOUD, FX1_NTYPE };
typedef struct {
    uint8_t type;                        /* FX1_* */
    uint8_t size, dens, spread;          /* CLOUD: the grains' length, rate and spread, 0..100 */
    int8_t pitch;                        /* .. their pitch, -24..+24 semitones */
    uint8_t rnd, fdbk, mix;              /* .. RAND (detune, reversed), FDBK, MIX, 0..100 */
} fx1s_t;
static volatile fx1s_t fx1s = {FX1_DELAY, 50, 50, 30, 0, 10, 0, 80};
/* M-Vave-OP1: the chorus bus's TYPE and FDBK (the CHORUS page; kept with the project's extras, opstore.c: both in one
 * piece; the ISR reads them a block at a time). TYPE CHORUS with FDBK 0 is Felucca's chorus bit for bit */
enum { CHO_CHORUS, CHO_FLANGER, CHO_VIBRATO, CHO_NTYPE };
typedef struct {
    uint8_t type;                        /* CHO_* */
    uint8_t fdbk;                        /* 0..100 */
} chos_t;
static volatile chos_t chos;
static int32_t cho_wet[CTL], cho_sd[CTL], shim_wet[CTL], chain_rev[CTL];
static uint8_t cho_on;                   /* the CHORUS gave something this block (cho_bus) */
static uint8_t shim_live, shim_quiet;    /* the SHIMMER bus is live (shimmer_bus; its quiet blocks since: its sleep) */
/* MIX 2's value k (params.c fx_lvl: 0 CHORUS, 1 SHIMMER, 2 DELAY into the REVERB, 3 the REVERB's level), Q15 */
static inline int32_t chain_g(uint32_t k) { return fx_lvl[k & 3u] >= 127 ? 32768 : fx_lvl[k & 3u] <= 0 ? 0 : fx_lvl[k & 3u] * 258; }
#define CHO_LEN 2048u
static int16_t dly_buf[DLY_LEN] __attribute__((section(".pool")));
static int16_t cho_buf[CHO_LEN] __attribute__((section(".pool")));
static const uint16_t REV_LEN[6] = {1116, 1188, 1277, 1356, 556, 441};   /* the 4 combs' lengths, the 2 allpasses' */
#define REV_COMB REV_LEN
#define REV_AP (REV_LEN + 4)
static int16_t rev_comb[1116 + 1188 + 1277 + 1356] __attribute__((section(".pool")));
static union {                          /* ROOM's allpasses; SPRING's allpass chain (int32: no clamps) */
    int16_t ap[556 + 441];
    int32_t sp[(556 + 441) / 2];
} rev_u __attribute__((section(".pool")));
#define rev_ap (rev_u.ap)
static struct {
    uint32_t dly_w, cho_w, cho_ph;
    int32_t dly_lp;
    uint16_t rev_i[6];                   /* the combs' indices, the allpasses' (REV_LEN's order) */
    int32_t comb_lp[4];
    uint8_t rtype;                       /* the reverb model running (G_RTYPE: 0 ROOM, 1 SPRING, 2 HALL; 3, the retired
                                          * SHIMMER, runs as 2) */
    uint16_t sp_w;                       /* SPRING: the loop's write index (SP_MASK) */
    int32_t sp_lp, sp_hp, sp_he, sp_size;   /* .. its loop low-pass, low cut (and its remainder), the loop
                                             * length (Q8, glides) */
    uint32_t sp_ph;                      /* .. the output tap's wobble */
    uint32_t dl_cur, dl_new;             /* M-Vave-OP1: the delay's tap (0: none yet), the one fading in (dly_glide) */
    int32_t dxf;                         /* .. samples of that fade still to go (0: none) */
    int32_t cd, dmix;                    /* M-Vave-OP1: the chorus's depth (samples) and the delay's MIX (Q15) gliding,
                                          * << GL_SH (mixg_t below: the same ramp); cd_set, dm_set 0: snapped first */
    uint8_t cd_set, dm_set;
} fx;
/* M-Vave-OP1 (the audio plan, Phase 2.5): the buses and the master sleep while they have nothing to do. A stage sleeps
 * only when its input block is all 0 (a scan of the 32 words: a host test feeds a stage its own buffer, so no flag from
 * mix_block is trusted) and its state is proven empty, so that its output is the zeros its loop would have written and
 * its state after the block is what the loop would have left: the lines' indices and the LFOs' phases move on, nothing
 * else changes. The proofs: the CHORUS's and the DELAY's lines are empty once a whole line's length of zeros has been
 * written into them (cho_nz, dly_nz: samples that may still hold sound, set to the line's length by a block that read or
 * wrote anything but 0 and counted down by the quiet ones; a low-pass is at rest at 0 only, its remainder may stay); the
 * REVERB's (any model) once its state words have been at rest for 256 blocks and a scan of its lines and states
 * (rev_scan) finds nothing (rev_nz, rev_cnt: shimmer_bus's shim_quiet is the model), or at once after rev_clear; the
 * master's once the DC blocker, SPEAKER EQ and the limiter are at rest (master_block; BASS+'s states at the fixed point
 * of their arithmetic, sb_busy: the third round, where the sleeping block is the loop's one sample, 32 times, a small
 * DC with BASS+ after a swing that ended negative, as the loop wrote it). All 0 at boot: the pool's and
 * .bss's zeros are every stage's empty state. tests/idle2_test.c hashes each stage's sleeping, waking and the knobs
 * turned meanwhile against the code before. Where the sleep's test sits matters to tests/target_budget.py: the compiler
 * sinks the branch it takes for the cold one behind the epilogue with a jump back, and the script reads a jump back as a
 * loop round all that lies between (slicer_track_sd had the same). So a sleep is its function's tail after the loop's own
 * return (rev_room, rev_spring, rev_hall, dly_block: a jump back over nothing but the sleep), the CHORUS's test is in
 * cho_stage (nobody's budget line) and dly_block and mix_clear are out of mix_block, lines of their own */
#define FX_IDLE 1                        /* (tests/idle2_test.c: the sleeps are in) */
static struct {
    uint32_t dly_nz;                     /* the DELAY's line: samples that may still hold sound (0: empty, dly_lp at rest) */
    uint16_t cho_nz;                     /* the CHORUS's line: the same */
    uint8_t rev_nz;                      /* the REVERB's lines and states may hold sound */
    uint8_t rev_cnt;                     /* .. blocks its state words have been at rest (wraps: the scan) */
    uint8_t chain_rev_nz;                /* chain_rev holds something not 0 */
} idl;
static __attribute__((noinline)) int32_t idl_any32(const int32_t *x, uint32_t n)   /* the words of x[0 .. n) ORed */
{
    int32_t a = 0;
    uint32_t i;
    for (i = 0; i < n; i++)
        a |= x[i];
    return a;
}
static __attribute__((noinline)) int32_t idl_any16(const int16_t *x, uint32_t n)
{
    int32_t a = 0;
    uint32_t i;
    for (i = 0; i < n; i++)
        a |= x[i];
    return a;
}

/* M-Vave-OP1 (the audio plan, Phase 1; tests/zipper_test.c): the mix's gains glide. LEVEL, PAN, the four sends, the
 * DRIVE's LEVEL, the CHORUS's DEPTH and the DELAY's MIX were read once a block and stepped the signal at the block's
 * first sample when turned (a detent 3 .. 15 % of the peak, a flick of 8 detents in one frame up to 68 %, DEPTH 64 %).
 * Each is now a linear ramp a sample from the gain of the block before towards the parameter's value, at most GL_* of
 * it a block (the order of the DRIVE's MIX, SL_SLOPE: the whole swing in a few blocks), one add and a shift a sample a
 * gain. A ramp's state holds the gain << GL_SH: a block of CTL = 1 << GL_SH samples, each a step of d, brings it exactly
 * to (gain + d) << GL_SH, so it lands on the value itself (LEVEL 0 is silence, PAN hard left nothing on the right) and
 * a value that holds renders bit for bit as before. The parts' states are per part (mixg[], written by the part's own
 * render only, as ins[]: the second core); set 0 (boot, a part from silence) snaps them to the values before the
 * block, so a note starts at its LEVEL and the renders of tests/golden.txt stay */
#define GL_SH 5
_Static_assert(CTL == 1u << GL_SH, "a block of CTL samples lands a ramp on its value");
#define GL_LVL 2048                      /* LEVEL (Q12) a block: 0 dB (4096) in 2 blocks, the top (9713) in 5 */
#define GL_PAN 1024                      /* a pan gain (Q12) a block: hard left to the centre in 4 */
#define GL_SEND 8192                     /* a send (Q15) a block: 0 to full in 4 (SL_SLOPE x CTL) */
#define GL_CD 2                          /* the CHORUS's DEPTH (samples) a block: a CHORUS detent (6) in 3, the swing (762)
                                          * in 0.28 s: the read moves 2 / 32 of a sample a sample at most, a wobble of a
                                          * semitone while it turns, no click */
typedef struct {
    int32_t lvl;                         /* LEVEL, Q12 << GL_SH */
    int32_t gl, gr;                      /* PAN's left and right gains, Q12 << GL_SH (with SPREAD the mid pair, mix_spread) */
    int32_t gld, grd;                    /* SPREAD's side pair, Q12 << GL_SH (0 without) */
    int32_t c, d, r, sh;                 /* the sends CHO DLY REV SHIM, Q15 << GL_SH */
    int32_t dlvl;                        /* LEVEL's step this block (shimmer_send ramps with it after the mix's loop) */
    int32_t xm_d, xm_lim;                /* the sends' clamp of the block (mix_xmax) and the divisor it was made for (odd:
                                          * 0 is none yet; the audio plan's Phase 2.2: the divide once a change) */
    int32_t sh_d, sh_lim;                /* .. the SHIMMER send's (shimmer_send) */
    uint8_t set;                         /* the state is this part's sound (0: snap to the values before the block) */
} mixg_t;
static mixg_t mixg[NTRK] __attribute__((section(".pool")));
/* the step a sample that brings *g (<< GL_SH) towards t, at most s a block */
static inline int32_t gl_step(const int32_t *g, int32_t t, int32_t s) { return clamp(t - (*g >> GL_SH), -s, s); }
/* a send's clamp 0x7FFFFFFF / m (m odd, the loudest of the block's sends: mix_xmax, shimmer_send), made again only
 * when m is not the one *d holds (M-Vave-OP1, the audio plan, Phase 2.2: a part a block took the divide, two with the
 * SHIMMER; cached in the part's own mixg_t, keyed on the divisor, so the value is the divide's in every block: a send
 * turned or gliding misses, one that holds hits; out of line, so the divide is not in the ISR's loop budget) */
static __attribute__((noinline)) int32_t send_lim(int32_t *d, int32_t *lim, int32_t m)
{
    *d = m;
    *lim = 0x7FFFFFFF / m;
    return *lim;
}
/* the pan gains of pan p (Q12): the far side down, the near one as it is */
#define PAN_GL(p) (4096 - ((p) > 0 ? (p) * 64 : 0))
#define PAN_GR(p) (4096 + ((p) < 0 ? (p) * 64 : 0))

/* the chorus bus: a short line read through a sine, between samples, the read fed back (FDBK). By TYPE: CHORUS
 * Felucca's (M-Vave-OP1: read twice, stereo: cho_bus), 9.1 .. 26 ms (DEPTH 6 samples a step), feedback up to 0.49; FLANGER 0.5 .. 6.3 ms (2 a step: the comb
 * swept through the audio band), up to 0.87 (the jet); VIBRATO 1 .. 9.6 ms (3 a step), up to 0.49: the copy's pitch
 * swings (the bus is all wet: a track with its CHO send up and its LEVEL down is a vibrato alone). Its constants a
 * block (cho_setup), a sample (cho_tick: read first, the line's shortest read 22 samples back, so the order does not
 * change Felucca's) */
typedef struct { int32_t base, cd, g, dcd; uint32_t inc; } cho_k_t;   /* (cd: the depth this sample; dcd its step: fx.cd glides) */
static __attribute__((noinline)) void cho_setup(cho_k_t *k)   /* (out of line: cho_bus's and cho_sleep's) */
{
    uint32_t ty = chos.type, fb = chos.fdbk > 100u ? 100u : chos.fdbk;
    int32_t cd = song.g[G_CDEPTH] * (ty == CHO_FLANGER ? 2 : ty == CHO_VIBRATO ? 3 : 6);
    k->inc = LFO_INC[song.g[G_CRATE] & 127] / CTL;
    k->base = (ty == CHO_FLANGER ? 22 : ty == CHO_VIBRATO ? 44 : 400) << 8;
    if (!fx.cd_set) {                               /* (boot, a fresh fx: the depth as set, no ramp from 0) */
        fx.cd = cd * (1 << GL_SH);
        fx.cd_set = 1;
    }
    k->dcd = gl_step(&fx.cd, cd, GL_CD);
    k->cd = fx.cd >> GL_SH;
    k->g = (int32_t)fb * (ty == CHO_FLANGER ? 285 : 160);   /* Q15 */
}
static inline int32_t cho_tick(const cho_k_t *k, int32_t in)
{
    int32_t r, f, c0, c1, c;
    uint32_t ri;
    fx.cho_ph += k->inc;
    r = k->base + ((osc_sine(fx.cho_ph) + 32768) * k->cd >> 8);   /* Q8 delay: read between samples */
    ri = (uint32_t)r >> 8;
    f = r & 255;
    c0 = cho_buf[(fx.cho_w - ri) & (CHO_LEN - 1u)];
    c1 = cho_buf[(fx.cho_w - ri - 1u) & (CHO_LEN - 1u)];
    c = c0 + (((c1 - c0) * f) >> 8);
    c1 = (c * k->g + (c < 0 ? 32767 : 0)) >> 15;     /* (the feedback rounded towards zero: no hum left after it) */
    cho_buf[fx.cho_w & (CHO_LEN - 1u)] = (int16_t)clamp((in >> 1) + c1, -32768, 32767);
    fx.cho_w++;
    return c * 2;
}
/* M-Vave-OP1: the chorus's second read, for the right (cho_bus), after cho_tick wrote this sample: its sine a quarter turn
 * on (ph), the same depth */
static inline int32_t cho_tap(const cho_k_t *k, uint32_t ph)
{
    int32_t r = k->base + ((osc_sine(ph) + 32768) * k->cd >> 8), f = r & 255, c0, c1;
    uint32_t ri = (uint32_t)r >> 8;
    c0 = cho_buf[(fx.cho_w - 1u - ri) & (CHO_LEN - 1u)];
    c1 = cho_buf[(fx.cho_w - 2u - ri) & (CHO_LEN - 1u)];
    return (c0 + (((c1 - c0) * f) >> 8)) * 2;
}
/* M-Vave-OP1: the CHORUS, the chain's first stage, a block: in (the sends, CHORUS's level on them) through the line,
 * read twice (cho_tick's read the left, cho_tap's a quarter turn on the right): cho_wet their mean (the mono bus, what
 * the stages after take), cho_sd half their difference (mix_block: added left, taken right). cho_on: any of it not 0.
 * Asleep (idl.cho_nz 0: the line holds nothing, and the sends are 0; cho_stage, cho_sleep below): the line's index,
 * the sine's phase and DEPTH's glide move on by the block, cho_wet is 0 (cho_sd is read only when cho_on). A block
 * writes only zeros into the line when its sends are 0 and its left read is 0 (the feedback of 0 is 0): a line's
 * length of those and it is empty */
static __attribute__((noinline)) void cho_bus(const int32_t *in, uint32_t n)
{
    cho_k_t k;
    uint32_t i;
    int32_t any = 0, q = 0;
    int32_t cd;
    cho_setup(&k);
    cd = fx.cd;
    for (i = 0; i < n; i++) {
        int32_t a, b;
        k.cd = (cd += k.dcd) >> GL_SH;                  /* (the depth glides: GL_CD) */
        a = cho_tick(&k, in[i]);
        b = cho_tap(&k, fx.cho_ph + 0x40000000u);
        cho_wet[i] = (a + b) >> 1;
        cho_sd[i] = (a - b) >> 1;
        any |= a | b;
        q |= in[i];                                     /* (the line was written something not 0 this block: a send,
                                                         * or the feedback of a left read, which any holds) */
    }
    fx.cd = cd;
    cho_on = any != 0;
    idl.cho_nz = (uint16_t)(q | any ? CHO_LEN : idl.cho_nz > n ? idl.cho_nz - n : 0u);
}
/* M-Vave-OP1: the CHORUS asleep (cho_stage: cho_bus's test sinks behind its epilogue as a jump back, read as a loop
 * round it by tests/target_budget.py; here it is nobody's budget line) */
static __attribute__((noinline)) void cho_sleep(uint32_t n)
{
    cho_k_t k;
    cho_setup(&k);
    fx.cho_w += n;
    fx.cho_ph += n * k.inc;
    fx.cd += (int32_t)n * k.dcd;
    memset(cho_wet, 0, n * sizeof cho_wet[0]);
    cho_on = 0;
}

/* SPRING (G_RTYPE 1): one spring of a spring tank, mono like the other buses, in the ROOM's own buffers (no
 * RAM of its own): the input and the loop's return -> a low cut (~110 Hz: a spring carries little bass) ->
 * SP_N stretched first-order allpasses, (a + z^-4) / (1 + a z^-4) (after Valimaki, Parker and Abel: below
 * fs / 8 = 5.5 kHz the group delay rises with frequency, the chirp; each pass round the loop adds more of
 * it: the "boing", the drips) -> the loop's delay line (rev_comb, SP_LEN) -> back through a one-pole
 * low-pass (DAMP) and the decay gain (SIZE). The output: the spring's far end, half way along the loop
 * (the first sound 15 .. 30 ms after the send: the tank's own pre-delay; a slow wobble of a sample or two
 * on it), plus a second, quieter pickup at three quarters (a shorter spring beside it: denser). SIZE sets
 * the loop's length (30 .. 60 ms) and its decay; DAMP the loop's low-pass. The allpasses' states: 4
 * samples each (int32), in rev_ap's memory. Changing the model fades the old one's block out and clears both buffers. */
#define SP_LEN 4096u                     /* the loop's line in rev_comb (4937 samples) */
#define SP_MASK (SP_LEN - 1u)
#define SP_N 10u                         /* allpass stages */
#define SP_A 2867                        /* their coefficient, Q12 (0.7: Q12 keeps (x - o) * a in 32 bits up to
                                          * |x - o| < 749000, far past any peak the chain reaches) */
_Static_assert(sizeof rev_comb / 2u >= SP_LEN && sizeof rev_u.sp / 4u >= 4u * (SP_N + 1u), "SPRING in ROOM's buffers");

/* HALL (G_RTYPE 2, 1.2): a smooth, dense, stereo reverb, again in ROOM's buffers (its few states and one block
 * of work shared with SHIMMER). ROOM's 4 combs each ring on their own (the metallic tone); here every echo
 * goes round 8 lines that all feed each other, and they run at half the rate (22.05 kHz: the same memory holds
 * twice the time, so twice the resonances, at half the work; the tail stops near 10 kHz, as a hall's air
 * does). The send (every other sample of it, low-passed 1 2 1; ROOM's level) -> a low cut (~110 Hz: no boom
 * in a long tail) -> 2 allpass diffusers (rev_ap: a drum's click smeared into a burst) -> into the 8 lines
 * (rev_comb, mutually prime lengths, 21 .. 34 ms). Lines 1, 2, 4, 7 are read through slow sines (+-HL_MOD
 * samples, between samples; 0.37 or 0.74 Hz, each in its own phase): the resonances drift instead of ringing.
 * Lines 0, 3, 5, 6, read at their ends, go through a one-pole low-pass (DAMP: the mixing takes every echo
 * through them); every
 * line through its gain (from its length: all decay alike; RT60 below the damping 0.5 s at SIZE 0, 4 s at
 * 90, 9 s at 127; ~2.9 s heard at 90 with DAMP 60, M-Vave-OP1: 2.4 before HL_IN, the quiet lines' rounding cut it); then the 8 x 8 mixing: a conference matrix (Paley,
 * order 8: every line feeds the 7 others, +-1 each, none itself: no flutter at a line's own length), with
 * the send added. Stereo: left lines 0 3 4 -7, right 1 2 5 6 (sums spread over the matrix's rows); the wet
 * bus (mono) gets left + right, rev_side left - right, which mix_block adds to the left and takes from the
 * right (rev_side_mix). M-Vave-OP1: down to 22.05 kHz and back up through a half-band low-pass (hall_down, hall_up:
 * Felucca's 1 2 1 down and its line between two samples up let what folds over at 11.025 kHz through, a hiss in the
 * tail's highs). Rounding: a loud line's gain rounds to the nearest
 * (the tail decays as it should), a quiet one's towards zero (it ends in exact silence: no limit cycle), and
 * the low-passes keep their steps' remainders (no offset). */
#define HL_NL 8u                         /* lines */
#define HL_NAP 2u                        /* diffusers */
#define HL_NC (CTL / 2u)                 /* a block at half the rate */
#define HL_MOD 8                         /* the taps' swing, samples (read 2 .. 18 samples short of the end) */
#define HL_LPM 0x69u                     /* the lines with a low-pass */
#define HL_KD(d) (32767 - (d) * 180)     /* its coefficient (Q15) for DAMP d: none at 0 .. ~1 kHz at 127 */
#define HL_LOUD 32                       /* a line this loud (two samples' sum) rounds its gain to the nearest */
#define HL_IN 5160                       /* the send into the lines, Q15 (M-Vave-OP1: ROOM's 2580 x 2, +6 dB: the lines'
                                          * int16 carried the tail 11 .. 23 dB below full scale in the demos, its last
                                          * second in the rounding's noise; the loudest demo now peaks 5 dB below) */
#define HL_OUT 2                         /* the outputs' gain: the level of ROOM's tail (M-Vave-OP1: 4 / 2, for HL_IN) */
static const uint16_t HL_LENS[HL_NL + HL_NAP] = {467, 509, 547, 593, 631, 673, 709, 743, 131, 307};   /* the lines' lengths
                                                                                * (+1 each: the mirror), the diffusers' */
#define HL_LEN HL_LENS
#define HL_AP (HL_LENS + HL_NL)
static const int16_t HL_APG[HL_NAP] = {11469, 10240};               /* Q14: 0.7, 0.625 */
_Static_assert(467 + 509 + 547 + 593 + 631 + 673 + 709 + 743 + HL_NL <= sizeof rev_comb / 2u &&
               131 + 307 <= sizeof rev_u.ap / 2u, "HALL in ROOM's buffers");
_Static_assert(CTL % 2u == 0u && HL_NC + 2u * HL_MOD + 2u < 467u && HL_NC <= 131u, "HALL: one wrap a block at most");
/* M-Vave-OP1: HALL's rate change, a half-band low-pass of 31 taps (Kaiser, beta 7): flat to 8 kHz, -0.4 dB at 9 kHz,
 * -6 dB at 11.025 kHz where the two rates fold over, 51 dB down and more from 14 kHz. The 1 2 1 down and the line between
 * two samples up it replaces let a 9 kHz tone ring in the tail with a mirror at 13 kHz 5 dB below it, and brought one of
 * 15 kHz back as 7 kHz (reverb_test: HALL ALIAS). A half-band's every other tap is 0 and the rest pair up, so its work
 * is 8 multiplies a sample down and 8 for each of mid and side up, on the FPU (single float: the send's 19 bits and the
 * lines' sums fit its 24). HB_K: the taps 0, 2 .. 14 of 31 (30, 28 .. 16 the same), scaled so they sum to 0.25 (the
 * centre, 15, is 0.5: unity gain at 0 Hz, both phases up). Its delay: 15 samples down, 15 up (0.7 ms; the first echo
 * comes 21 ms after the send). The histories are the bus's (hall_t: a block's samples in front of them in hb) */
#define HB_D 15u                         /* the centre tap: the delay, samples */
#define HB_N 8u                          /* the taps of one half that are not 0 */
static const float HB_K[HB_N] = {-0.000125854f, 0.001064443f, -0.003772257f, 0.009803523f, -0.021590671f, 0.043986472f,
                                 -0.093085237f, 0.313719582f};
typedef struct {                         /* persistent state, one per HALL / SHIMMER bus */
    uint16_t i[HL_NL + HL_NAP];          /* the lines' write indices, then the diffusers' (HL_LENS's order) */
    int32_t lp[HL_NL], le[HL_NL];        /* the low-passes and their steps' remainders */
    int32_t x, m, s, hp, he;             /* the send's last sample, its low cut and that step's remainder; the
                                          * last mid and side out (half rate) */
    union {
        struct {
            float hin[2u * HB_D];        /* M-Vave-OP1: the send's last 30 samples (hall_down) */
            float hm[HB_D], hs[HB_D];    /* .. the last 15 mid and side out (hall_up) */
        };
        int32_t hw[4u * HB_D];           /* .. the same 60 as words (rev_scan: a float not 0 has a bit set; -0.0 never
                                          * gets in, every entry is an integer made float) */
    };
    int16_t g[HL_NL], sz;                /* the lines' gains / sqrt(7) (Q14), for SIZE sz - 1 (0: none yet) */
    uint32_t ph;                         /* the taps' drift */
    uint8_t side;                        /* sd holds this block's stereo difference (HALL running) */
    int32_t sd[CTL];                     /* the block's left minus right (mix_block: rev_side_mix) */
    int32_t sh[HL_NC], shlp;             /* SHIMMER: its octave going into the next block's send; its low-pass */
    uint32_t shp;                        /* fractional pitch-shifter phase of the independent bus */
    uint16_t shw, shd;                   /* .. its line's write index, the first tap's distance */
} hall_t;
/* Small states and block scratch in RAM leave the pool's 8 KiB reserve intact; every long line stays in the pool. */
static hall_t hl, shim_hl;
static struct {                         /* shared scratch: the two buses render sequentially */
    int32_t bx[HL_NC], l[HL_NC], r[HL_NC];
    int16_t y[HL_NL][HL_NC];
} hw;
static struct {                         /* M-Vave-OP1: hall_down / hall_up's history and block, in a row */
    float x[2u * HB_D + CTL], m[HB_D + HL_NC], s[HB_D + HL_NC];
} hb;
static int16_t shim_shb[1024] __attribute__((section(".pool")));
static int16_t shim_comb[4872 + HL_NL] __attribute__((section(".pool")));
static int16_t shim_ap[131 + 307] __attribute__((section(".pool")));
#define rev_side (hl.sd)

/* master: peak limiter in front of the soft clipper. Fast attack (~0.1 ms),
 * ~150 ms release, threshold where tanh is still nearly linear, so chords
 * get quieter instead of crushed. M-Vave-OP1: the threshold is HOME > MASTER's LIMIT (lim_t, dyn.c dyn_poll; the main
 * loop writes the word, the ISR reads it), LIM_T its default: the threshold as it always was */
#define LIM_T 18000
static int32_t lim_env = LIM_T;
static int32_t lim_t = LIM_T;
/* MENU > USB LEVEL FIXED (for #42: record over USB with the speaker turned down): the mix goes to master_out at the
 * full MASTER level, USB audio takes that (audio.c uac_tap), and only then does MASTER scale what the DAC gets
 * (usb_fixed_dac). MASTER (0, the default): MASTER before master_out, as always (USB follows the knob) */
static volatile uint8_t fx_usb_fixed;
#define MASTER_FULL 4096                /* main.c: the MASTER knob's top, Q12 */
/* the MASTER pot (ADC 0..1023, smoothed in main.c) to its level, square law: 0 .. 4088 (Q12) */
static inline uint32_t master_of_pot(uint32_t k10) { return (k10 * k10) >> 8; }
static __attribute__((noinline)) void usb_fixed_dac(int32_t *out, uint32_t n)   /* audio ISR, after uac_tap */
{
    uint32_t i;
    int32_t m = (int32_t)song.master_q12;
    for (i = 0; i < 2u * n; i++)
        out[i] = (out[i] * m) >> 12;                /* (|out| <= 32767 after the soft clip: fits) */
}
static volatile uint8_t fx_lowcut;     /* settings: 1 LOWCUT 12 dB/oct ~110 Hz, 2 BASS+ (the small speaker):
                                        * 12 dB/oct ~220 Hz plus the harmonics of the bass (spk_bass) */
/* the master's filter states (M-Vave-OP1: in one struct, so master_block can test the ones at work for rest in one
 * scan: the DC blocker's two, SPEAKER EQ's four with LOWCUT; a state is at rest at 0 only, its step's remainder may
 * hold anything. BASS+'s eight (sb_t, spk_bass) floor, so after a swing that ended negative they rest a little below 0
 * for ever, and their rest is not 0 but a fixed point of the arithmetic, tested as such (sb_busy, the third round) */
typedef struct { int32_t lp1, lp2, lp3, lp4, env, h1, h2, hl; } sb_t;   /* BASS+'s states (spk_bass) */
static struct {
    int32_t dc_l, dc_r;
    int32_t lc_l1, lc_l2, lc_r1, lc_r2;
    sb_t sb;
    int32_t dce_l, dce_r, lce[4];
} mst;
#define dc_l mst.dc_l
#define dc_r mst.dc_r
#define dce_l mst.dce_l
#define dce_r mst.dce_r
#define lc_l1 mst.lc_l1
#define lc_l2 mst.lc_l2
#define lc_r1 mst.lc_r1
#define lc_r2 mst.lc_r2
#define lce mst.lce
#define sb_lp1 mst.sb.lp1
#define sb_lp2 mst.sb.lp2
#define sb_lp3 mst.sb.lp3
#define sb_lp4 mst.sb.lp4
#define sb_env mst.sb.env
#define sb_h1 mst.sb.h1
#define sb_h2 mst.sb.h2
#define sb_hl mst.sb.hl

/* DC blocker (~2 Hz), always on: a leaky integrator of the input (Q6 state) subtracted from it.
 * The >> 12 step keeps its remainder (error feedback, 0..4095) and adds it to the next one, so no
 * part of the step is lost: the state follows the input exactly, down to 0 after the sound stops.
 * (A rounded step of (x - dc) / 4096 would stop moving at |x - dc| < 2048 and leave an offset of up
 * to +-31 at the output after silence.) */
static inline int32_t dc_block(int32_t x, int32_t *dc, int32_t *err)
{
    int32_t e = x * 64 - *dc + *err, d = e >> 12;
    *err = e - d * 4096;
    *dc += d;
    return x - ((*dc + 32) >> 6);
}

static inline int32_t lowcut1(int32_t x, int32_t *lc, int32_t *err, uint32_t sh)   /* x minus its one-pole low-pass */
{
    int32_t e = x - *lc + *err, d = e >> sh;
    *err = e - d * (1 << sh);
    *lc += d;
    return x - *lc;
}

/* BASS+: what the speaker cannot play, heard through its harmonics. The bass below ~150 Hz is clipped at its
 * own envelope (a level-following trapezoid: odd harmonics), then band-passed ~220 Hz..1 kHz and added.
 * The low-pass has 4 poles (#42: with 2, the trapezoid rebuilt the 300 .. 600 Hz of the mix itself, late,
 * and cancelled up to 6 dB of it; now under 0.5 dB) */
static inline int32_t sb_run(sb_t *s, int32_t m)   /* (on s: the master's, or sb_busy's copy) */
{
    int32_t a, t, u;
    s->lp1 += ((m - s->lp1) * 692) >> 15;
    s->lp2 += ((s->lp1 - s->lp2) * 692) >> 15;
    s->lp3 += ((s->lp2 - s->lp3) * 692) >> 15;
    s->lp4 += ((s->lp3 - s->lp4) * 692) >> 15;
    a = s->lp4 < 0 ? -s->lp4 : s->lp4;
    if (a > s->env)
        s->env += (a - s->env) >> 2;
    else if (s->env > 0)
        s->env -= (s->env >> 11) + 1;
    t = clamp(s->lp4 * 8, -s->env, s->env);
    s->h1 += (t - s->h1) >> 5;
    u = t - s->h1;
    s->h2 += (u - s->h2) >> 5;
    u -= s->h2;
    s->hl += (u - s->hl) >> 3;
    return s->hl + (s->hl >> 1);      /* x1.5 (#180: x3 peaked at 1.5 .. 3.5 x a full-scale kick, the limiter */
}                                     /* pulled the mix down up to 16 dB on each hit and the buzz took over) */
static inline int32_t spk_bass(int32_t m) { return sb_run(&mst.sb, m); }
/* M-Vave-OP1 (the audio plan, Phase 2.5, the third round; idl above): BASS+ at rest, for the master's sleep. Its
 * eight states are not at 0 after a swing: every step above floors (an arithmetic shift), so a state moves only while
 * its error is at least a step, and rests anywhere under one. With the input 0 (the DC blocker's and the low cuts'
 * outputs at rest): lp1 holds for lp1 in -47 .. 0 (-lp1 x 692 under 32768; above 0 it steps down to 0 exactly, under
 * -47 up to -47), lp2 for lp1 - lp2 in 0 .. 47 and lp3, lp4 the same after them (so after a swing that ended negative
 * the four rest a little below 0 for ever, as found in the second round); env for env 0 with |lp4| at most 3, or
 * |lp4| - env in 1 .. 3 (over |lp4| it steps down one a sample until under it: it never passes 0); t is then +-env
 * (or lp4 x 8 within it); h1 holds for t - h1 in 0 .. 31, h2 for u - h2 in 0 .. 31 (u = t - h1), hl for u - hl in
 * 0 .. 7 (u = t - h1 - h2); and the output is hl x 1.5: a DC of up to 46 (-57 dBFS) wherever hl rests off 0, which it
 * does after most swings that ended negative (the high-passes land under their targets from below, anywhere in the
 * band): the code before wrote that DC for ever, and so does the sleep (dyn.c master_block: the loop's one sample, 32
 * times). The test is the arithmetic itself, not these ranges: one sample of sb_run with the input 0 on a copy of the
 * states leaves each as it is, or not; so every sample of the block would (each sees the same state and input), and
 * the output would be the copy's every sample. Not at rest: the loop (out of line: a sample's work, once a block) */
static __attribute__((noinline)) int32_t sb_busy(void)
{
    sb_t s = mst.sb;
    sb_run(&s, 0);
    return (s.lp1 ^ mst.sb.lp1) | (s.lp2 ^ mst.sb.lp2) | (s.lp3 ^ mst.sb.lp3) | (s.lp4 ^ mst.sb.lp4) |
           (s.env ^ mst.sb.env) | (s.h1 ^ mst.sb.h1) | (s.h2 ^ mst.sb.h2) | (s.hl ^ mst.sb.hl);
}

/* the master's first half: the DC blocker, SPEAKER EQ */
static inline void master_pre(int32_t *l, int32_t *r)
{
    *l = dc_block(*l, &dc_l, &dce_l);
    *r = dc_block(*r, &dc_r, &dce_r);
    if (fx_lowcut) {                  /* two one-pole high-passes, error feedback as dc_block (the */
        uint32_t sh = fx_lowcut == 2u ? 5u : 6u;    /* rounded step stopped at |x - lc| < 32: an offset) */
        int32_t b = fx_lowcut == 2u ? spk_bass((*l + *r) >> 1) : 0;
        *l = lowcut1(*l, &lc_l1, &lce[0], sh);
        *l = lowcut1(*l, &lc_l2, &lce[1], sh) + b;
        *r = lowcut1(*r, &lc_r1, &lce[2], sh);
        *r = lowcut1(*r, &lc_r2, &lce[3], sh) + b;
    }
}
/* .. its second: the limiter (at lim_t), the soft clip. HOME > MASTER's compressor goes between the two (dyn.c) */
static inline void master_lim(int32_t *l, int32_t *r)
{
    int32_t al, ar, a, lt = lim_t;
    al = *l < 0 ? -*l : *l;
    ar = *r < 0 ? -*r : *r;
    a = al > ar ? al : ar;
    if (a > lim_env)
        lim_env += (a - lim_env) >> 2;
    else if (lim_env > lt)
        lim_env -= ((lim_env - lt) >> 12) + 1;
    if (lim_env > lt) {
        int32_t g = (int32_t)(((uint32_t)lt << 15) / (uint32_t)lim_env);   /* < 32768 */
        *l = ((*l >> 4) * g) >> 11;                      /* >> 4 first: |l| may be far above Q15 */
        *r = ((*r >> 4) * g) >> 11;
    }
    *l = softclip(*l);
    *r = softclip(*r);
}
static inline void master_out(int32_t *l, int32_t *r)
{
    master_pre(l, r);
    master_lim(l, r);
}
/* length of one division (N_DIV order) in samples at the song tempo */
static const uint8_t DIV_DEN[6] = {1, 2, 4, 8, 3, 6};    /* original IDs stay fixed; slow rates append */
static uint32_t midi_beat_samples;                    /* zero until an external clock has a measured tempo */
/* M-Vave-OP1 (the audio plan, Phase 2.2): the quarter's divide, FS x 60 / BPM, once a tempo change. The audio ISR asked
 * it a dozen times a block (seq_tick a track, the arp a part, the click, the KEY, the lanes, ENV SYNC, LFO 2 SYNC, the
 * beat's LED), each a hardware divide (tests/target_budget.py weighs one as nine instructions), and div_samples divided
 * again by the note value's denominator. tempo_c holds the quotient and the BPM it was made for; tempo_block refreshes
 * it at the block's start on this core (events_block, before the parts render: a render only reads it, the second
 * core's rule), and a BPM that differs from its key (the main loop turned it since the block began; a host test before
 * its first block) is divided as before, so the value is the divide's in every case. At boot both are 0: BPM 0 (never
 * a project's: 40 .. 240) reads 0 where it divided by zero */
static struct { uint32_t bpm, beat; } tempo_c;
static uint32_t beat_samples(void)
{
    uint32_t bpm = (uint32_t)song.g[G_BPM];
    if (song.g[G_CLOCK] && midi_beat_samples)
        return midi_beat_samples;
    return bpm == tempo_c.bpm ? tempo_c.beat : (uint32_t)FS * 60u / bpm;
}
static __attribute__((noinline)) void tempo_refresh(uint32_t bpm)   /* (out of line: the divide off the ISR's loop budget) */
{
    tempo_c.beat = (uint32_t)FS * 60u / bpm;
    tempo_c.bpm = bpm;
}
static inline void tempo_block(void)                     /* (seq.c events_block, first thing) */
{
    uint32_t bpm = (uint32_t)song.g[G_BPM];
    if (bpm != tempo_c.bpm)
        tempo_refresh(bpm);
}
/* q / DIV_DEN[k] (k 0 .. 5) without the divide: 1 2 4 8 are shifts; a third is (q x 0xAAAAAAAB) >> 33 for every 32-bit
 * q (0xAAAAAAAB = (2^33 + 1) / 3: q x that / 2^33 = q / 3 + q / (3 x 2^33), the second term under 1/6 and q / 3's fraction
 * at most 2/3, so the floor is q / 3's; Hacker's Delight 10-9), a sixth that halved (floor(floor(q / 3) / 2) =
 * floor(q / 6)); tests/divcache_test.c checks the six against the divide over the range and random words */
static inline uint32_t div_den(uint32_t q, uint32_t k)
{
    uint32_t third = (uint32_t)(((uint64_t)q * 0xAAAAAAABu) >> 33);
    return k < 4u ? q >> k : k == 4u ? third : third >> 1;
}
static uint32_t div_samples(uint32_t div)
{
    uint32_t quarter = beat_samples();
    if (div < 6u)
        return div_den(quarter, div);
    if (div < 10u)
        return quarter << (div - 5u);
    return div_den(quarter, div % 6u);                  /* (past N_DIV's ten: as it always read) */
}

#include "perform.c"                                 /* the FX hold layer's effects (the master) */
#include "click.c"                                   /* the metronome's click (after the master: audio.c) */
static uint32_t delay_samples(void);
#include "fx1.c"                                     /* M-Vave-OP1: FX1's CLOUD, the TYPE switch (the delay's line) */
#include "eq.c"                                      /* M-Vave-OP1: HOME > EQ, each track's four bands */

/* M-Vave-OP1: the delay's feedback, rounded towards zero (as ROOM's: fx.c rev_room). Floored, a low-pass left at -2
 * fed -1 back for ever: an endless -1 in the line, which the chain (its echoes into the REVERB) made a tail that never
 * ended */
static inline int32_t dly_fb(int32_t lp, int32_t fb)
{
    int32_t f = lp * fb;
    return (f + ((f >> 31) & 32767)) >> 15;
}

/* the delay's TIME (params.c N_DTIME): N_DIV's ten (div_samples), then 1.5.1's dotted 1/8D 1/16D 1/4D (10, 11, 12: 3/4,
 * 3/8, 3/2 of a quarter); at most DLY_LEN - 1 samples (1.486 s): 1/4D clamps at 60 BPM and below (1/2 below 81) */
static const uint8_t DIV_DOT[3] = {2, 3, 1};           /* 3 quarters >> this */
static uint32_t delay_samples(void)
{
    uint32_t d = (uint32_t)song.g[G_DTIME];
    uint32_t s = d - 10u < 3u ? (beat_samples() * 3u) >> DIV_DOT[d - 10u] : div_samples(d);
    return s < 16u ? 16u : s >= DLY_LEN ? DLY_LEN - 1u : s;
}

/* ROOM's allpass stage k on x: the line c at index *ai (Freeverb: out = buf - in; o - v is a notch comb) */
static inline int32_t rev_ap1(int16_t *c, uint32_t *ai, uint32_t len, int32_t x)
{
    uint32_t j = *ai;
    int32_t o = c[j], v = x + ((o + (int32_t)((uint32_t)o >> 31)) >> 1);   /* (halved towards zero: a -1 floored
                                                                          * stayed for ever) */
    c[j] = (int16_t)clamp(v, -32768, 32767);
    *ai = j + 1u >= len ? 0u : j + 1u;
    return o - x;
}

/* ROOM (G_RTYPE 0): 4 damped combs + 2 allpasses (Freeverb-like, mono), added to out. M-Vave-OP1: each comb runs
 * over the whole block with its index and low-pass in registers (a comb reads and writes only its own line and
 * state: comb after comb over the block is the sample by sample order's arithmetic step for step, their sum the same
 * integers), then the two allpasses a sample, their indices in registers too; before, the loop a sample took the four
 * combs' and the two allpasses' indices and low-passes from fx and wrote them back, 5 loads and stores a comb a sample */
/* M-Vave-OP1: the REVERB asleep (idl.rev_nz 0, every line and state of the model at rest: idl above) with a silent
 * input: nothing to add to out, the lines' indices move on by the block (i + n mod len, n below every length). And
 * after a block that ran: the model's state words at rest (ROOM: the combs' low-passes 0; SPRING: its low-pass and low
 * cut at their fixed point; HALL: the shimmer bus's test) for 256 blocks in a row, then the scan of the lines */
static __attribute__((noinline)) int32_t rev_scan(void)   /* 0: the lines and HALL's states hold nothing */
{
    return idl_any16(rev_comb, NELEM(rev_comb)) | idl_any16(rev_u.ap, NELEM(rev_u.ap)) | idl_any32(hl.lp, HL_NL) |
           idl_any32(hl.hw, NELEM(hl.hw));
}
static __attribute__((noinline)) void rev_rest(int32_t busy)
{
    if (busy)
        idl.rev_cnt = 0;
    idl.rev_nz = busy || ++idl.rev_cnt || rev_scan();
}
static inline int rev_asleep(const int32_t *rev_in, uint32_t n) { return !idl.rev_nz && !idl_any32(rev_in, n); }
/* a sleeping model's cnt lines' indices i[] on by n (n under every length len[]) */
static __attribute__((noinline)) void idx_adv(uint16_t *i, const uint16_t *len, uint32_t cnt, uint32_t n)
{
    uint32_t k, v;
    for (k = 0; k < cnt; k++) {
        v = i[k] + n;
        i[k] = (uint16_t)(v >= len[k] ? v - len[k] : v);
    }
}

static __attribute__((noinline)) void rev_room(const int32_t *rev_in, int32_t *out, uint32_t n)
{
    uint32_t i, k, a0 = fx.rev_i[4], a1 = fx.rev_i[5];
    int32_t size = 25000 + song.g[G_RSIZE] * 50, damp = 32767 - song.g[G_RDAMP] * 200;
    int32_t a[CTL];                                     /* the combs' sum */
    int16_t *c = rev_comb;
    uint16_t *cip = fx.rev_i;
    int32_t *lpp = fx.comb_lp;
    if (!rev_asleep(rev_in, n)) {
        memset(a, 0, n * sizeof a[0]);
        for (k = 0; k < 4u; k++, cip++, lpp++) {
            uint32_t ci = *cip, len = REV_COMB[k];
            int32_t lp = *lpp;
            for (i = 0; i < n; i++) {
                int32_t in = mulq15(rev_in[i], 2580);   /* 1/8 at -4 dB: level as before the allpass fix */
                int32_t o = c[ci], f = (lp - o) * (32767 - damp);
                lp = o + ((f + ((f >> 31) & 32767)) >> 15);
                f = lp * size;                          /* the low-pass and the feedback rounded towards zero
                                                         * (floored, at DAMP 0 a pattern of small negatives went
                                                         * round for ever, a hum of 32 .. 40 Hz near -60 dBFS, on
                                                         * USB too; at other DAMPs an offset): the tail ends in 0 */
                c[ci] = (int16_t)clamp(in + ((f + ((f >> 31) & 32767)) >> 15), -32768, 32767);
                if (++ci >= len)
                    ci = 0;
                a[i] += o;
            }
            *cip = (uint16_t)ci;
            *lpp = lp;
            c += len;
        }
        for (i = 0; i < n; i++)
            out[i] += rev_ap1(rev_ap + REV_AP[0], &a1, REV_AP[1], rev_ap1(rev_ap, &a0, REV_AP[0], a[i]));
        fx.rev_i[4] = (uint16_t)a0;
        fx.rev_i[5] = (uint16_t)a1;
        rev_rest(fx.comb_lp[0] | fx.comb_lp[1] | fx.comb_lp[2] | fx.comb_lp[3]);   /* (at rest: a comb reading 0
                                                                                    * keeps its low-pass at 0, writes 0) */
        return;
    }
    idx_adv(fx.rev_i, REV_LEN, 6u, n);                  /* asleep */
}

/* SPRING at rest with an empty line, for the loop's gain g and low-pass kl: its low-pass lp holds (mulq15(-lp, kl) is 0:
 * lp = 0, or a small negative the floor keeps, -1 at DAMP 0 .. -5 at 127), the loop's return c = lp x g towards zero is
 * what its low cut holds (sp_hp = c: then the cut's step is its remainder alone, nothing moves, and the chain gets 0).
 * Not 0: the state still moves, or would with these knobs */
static __attribute__((noinline)) int32_t sp_busy(int32_t g, int32_t kl)
{
    int32_t o = fx.sp_lp * g;
    return mulq15(-fx.sp_lp, kl) | (fx.sp_hp - ((o + ((o >> 31) & 32767)) >> 15));
}
/* SPRING (see the top), added to out */
static __attribute__((noinline)) void rev_spring(const int32_t *rev_in, int32_t *out, uint32_t n)
{
    uint32_t i, k, s = (uint32_t)song.g[G_RSIZE];
    int32_t g = 19661 + (int32_t)s * 85;                /* the loop's gain: 0.6 .. 0.93 */
    int32_t kl = 26000 - song.g[G_RDAMP] * 160;         /* its low-pass: ~9 kHz .. ~1.3 kHz */
    int32_t len = (int32_t)(1323u + ((s * 1323u) >> 7)) << 8, L, L2, L3, f, w;
    int16_t *ln = rev_comb;
    int32_t *ap = rev_u.sp;
    if (!fx.sp_size)
        fx.sp_size = len;
    fx.sp_size += clamp(len - fx.sp_size, -256, 256);   /* SIZE glides (a sample a block at most) */
    L = fx.sp_size >> 8;
    fx.sp_ph += 2u * LFO_INC[24];                       /* the wobble: a slow sine, 1.5 samples deep */
    w = (fx.sp_size >> 1) + ((osc_sine(fx.sp_ph) * 3) >> 8);   /* the far end, Q8 */
    L2 = w >> 8;
    f = w & 255;
    L3 = (L * 3) >> 2;
    if (sp_busy(g, kl) || !rev_asleep(rev_in, n)) {    /* (the fixed point is SIZE's and DAMP's: tested with this
                                                         * block's, so a knob turned while asleep runs the loop) */
    for (i = 0; i < n; i++) {
        uint32_t wp = fx.sp_w, j = (wp & 3u) * (SP_N + 1u);
        int32_t x = mulq15(rev_in[i], 2580), r = ln[(wp - (uint32_t)L) & SP_MASK], p, o;
        int32_t t0 = ln[(wp - (uint32_t)L2) & SP_MASK], t1 = ln[(wp - (uint32_t)L2 - 1u) & SP_MASK];
        fx.sp_lp += mulq15(r - fx.sp_lp, kl);
        o = fx.sp_lp * g;
        x += (o + ((o >> 31) & 32767)) >> 15;       /* towards 0: a loop of floors would hold an offset */
        o = x - fx.sp_hp + fx.sp_he;                /* the low cut, its step's remainder kept (as */
        fx.sp_he = o & 63;                          /* dc_block): no dead band to hold an offset in the loop */
        fx.sp_hp += o >> 6;
        x -= fx.sp_hp;
        p = ap[j];                                  /* the chain: ap[j + k], stage k's output 4 samples ago */
        ap[j] = x;
        for (k = 1; k <= SP_N; k++) {               /* (lossless: bounded by the loop's input, no clamp) */
            int32_t v = (x - ap[j + k]) * SP_A;     /* towards 0, as the loop's gain: floors would feed */
            o = ap[j + k];                          /* the loop a little offset and noise for ever */
            x = ((v + ((v >> 31) & 4095)) >> 12) + p;
            p = o;
            ap[j + k] = x;
        }
        ln[wp & SP_MASK] = (int16_t)clamp(x, -32768, 32767);
        fx.sp_w = (uint16_t)(wp + 1u);
        out[i] += (t0 + (((t1 - t0) * f) >> 8)) * 4 + ln[(wp - (uint32_t)L3) & SP_MASK] * 2;
    }
    rev_rest(sp_busy(g, kl));
    return;
    }
    fx.sp_w = (uint16_t)(fx.sp_w + n);                  /* asleep */
}

/* HALL's helpers: m / 2^sh rounded towards zero (a product that feeds back must not floor: a loop of floors
 * holds an offset and a little noise for ever) */
static inline int32_t sh_tz(int32_t m, uint32_t sh) { return (m + ((m >> 31) & ((1 << sh) - 1))) >> sh; }
/* 2^-x, x Q16 (0 .. 16): Q15 (32768 at x = 0). 2^-x = 2^u / 2^(i + 1), u = 1 - frac(x); 2^u by a cubic (1e-4) */
static uint32_t exp2_neg(uint32_t x)
{
    uint32_t i = x >> 16, u = 32768u - ((x & 0xFFFFu) >> 1), p = 2579u;
    p = ((p * u) >> 15) + 7409u;
    p = ((p * u) >> 15) + 22780u;
    p = ((p * u) >> 15) + 32768u;
    return i < 15u ? p >> (i + 1u) : 0u;
}
/* the lines' gains for SIZE s: RT60 = 0.5 s * 2^(s / 30); a line of D samples (22.05 kHz) loses 60 dB in
 * RT60 * 22050 / D passes: g = 2^(-D * 3 log2(10) / (22050 * RT60)) = 2^(-D * 59.2 / 65536 * 2^(-s / 30)),
 * at most 0.99, over sqrt(7) (the matrix's rows have 7 entries of +-1: / sqrt(7) makes it orthogonal) */
static __attribute__((noinline)) void hall_gains(hall_t *h, int32_t s)
{
    uint32_t q = exp2_neg((uint32_t)s * 65536u / 30u), k, g;
    for (k = 0; k < HL_NL; k++) {
        g = exp2_neg((HL_LEN[k] * 59u * q) >> 15);
        h->g[k] = (int16_t)(((g > 32440u ? 32440u : g) * 6193u) >> 15);
    }
    h->sz = (int16_t)(s + 1);
}

/* an allpass diffuser over x[0 .. n) from q (its next samples, no wrap): its state rounded towards zero */
static inline void hall_ap(int16_t *q, int32_t g, int32_t *x, uint32_t n)
{
    uint32_t i;
    for (i = 0; i < n; i++) {
        int32_t y = q[i], v = x[i] + sh_tz(y * g, 14);
        q[i] = (int16_t)clamp(v, -32768, 32767);
        x[i] = y - ((v * g + 8192) >> 14);
    }
}
/* a line's end over y[0 .. n) from b (no wrap; b[n] is still the line's: its mirror at the end): between b[i]
 * and b[i + 1], f / 256 of the way (rounded to the nearest: it stays between the two), times its gain g (Q14).
 * The gain's product: rounded to the nearest while the line is loud (lo 0: the tail decays as it should; a
 * truncation would make it die early, the sooner the quieter), towards zero once it is quiet (lo 1: the last
 * steps of the tail, which then ends in exact silence) */
static inline void hall_end(const int16_t *b, int32_t f, int16_t *y, uint32_t n, int32_t g, int lo)
{
    uint32_t i;
    if (lo)
        for (i = 0; i < n; i++)
            y[i] = (int16_t)sh_tz((b[i] + (((b[i + 1u] - b[i]) * f + 128) >> 8)) * g, 14);
    else
        for (i = 0; i < n; i++)
            y[i] = (int16_t)(((b[i] + (((b[i + 1u] - b[i]) * f + 128) >> 8)) * g + 8192) >> 14);
}
/* a line's end over y[0 .. n) from b (no wrap), through the low-pass (kd, Q15; the state *lp and its step's
 * remainder *le), times its gain g (rounded as hall_end's) */
static inline void hall_end_lp(const int16_t *b, int16_t *y, uint32_t n, int32_t g, int lo, int32_t *lp, int32_t *le,
                               int32_t kd)
{
    uint32_t i;
    int32_t l = *lp, r = *le, e;
    if (lo)
        for (i = 0; i < n; i++) {
            e = (b[i] - l) * kd + r, r = e & 32767, l += e >> 15;
            y[i] = (int16_t)sh_tz(l * g, 14);
        }
    else
        for (i = 0; i < n; i++) {
            e = (b[i] - l) * kd + r, r = e & 32767, l += e >> 15;
            y[i] = (int16_t)((l * g + 8192) >> 14);
        }
    *lp = l;
    *le = r;
}
/* the block's HL_NC samples of a circular buffer of len from index d in at most two runs, no wrap inside them:
 * body with s (the run's start in the block) and k (its length); d moves on */
#define HL_RUNS(d, len, k, s, body)                                                         \
    for (s = 0; s < HL_NC; s += k) {                                                        \
        k = (len) - (d) < HL_NC - s ? (len) - (d) : HL_NC - s;                              \
        body;                                                                               \
        d = (d) + k >= (len) ? 0u : (d) + k;                                                \
    }

/* HALL (see the top): a block of the send (n = CTL samples: audio.c) -> the mid added to out, the side into
 * rev_side. At half the rate (HL_NC samples) in passes over the block, each with few states (every line is
 * longer than a block: what the lines give in this block was written before it): the send, every other
 * sample, low cut, diffusers (hl.bx); the lines' ends at their drifting taps, low-passed, scaled (hl.y); the
 * outputs and the matrix; back into the lines; the outputs back to 44.1 kHz. */
#define HL_LFO ((uint32_t)(0.37 * CTL / FS * 4294967296.0))   /* the drift: 0.37 Hz (even lines), 0.74 Hz (odd) */
/* the SHIMMER bus's octave (M-Vave-OP1; shimmer_pitch): the HALL's tail ((left + right) / 2, at the half rate) -> a
 * line of SH_LEN read by two taps half a line apart, each through a triangle (0 where it jumps back) -> a one-pole
 * low-pass -> the next block's send, before its low cut. (It was REVERB TYPE SHIMMER, G_RTYPE 3, too: retired, a
 * stored 3 plays HALL; the SHIMMER is the chain's own stage.) */
#define SH_LEN 1024u                     /* 46 ms at 22.05 kHz: the window the octave is read in */
#define SH_MASK (SH_LEN - 1u)
#define SH_G 12000                       /* Q15: the octave's level going back in (0.37: 16000 still dies away, slowly) */
#define SH_LP 20000                      /* Q15: its low-pass */
#define SH_IN 1                          /* the tail into the line: (left + right) / 2, the lines' sum over 4 */
_Static_assert(sizeof shim_shb / 2u == SH_LEN, "SHIMMER's line");
/* The independent bus's two windowed taps at a variable rate (-12 .. +24 semitones). At +12 and FDBK
 * 127 this is the legacy octave bit for bit. FDBK 100 % is the proven SH_G ceiling, not unity loop gain. */
static const uint32_t SH_RATE[37] = {32768u, 34716u, 36781u, 38968u, 41285u, 43740u, 46341u, 49097u, 52016u, 55109u, 58386u, 61858u, 65536u, 69433u, 73562u, 77936u, 82570u, 87480u, 92682u, 98193u, 104032u, 110218u, 116772u, 123715u, 131072u, 138866u, 147123u, 155872u, 165140u, 174960u, 185364u, 196386u, 208064u, 220436u, 233544u, 247431u, 262144u};
static __attribute__((noinline)) void shimmer_pitch(hall_t *h, int16_t *pitch)
{
    uint32_t i, w = h->shw, phase = h->shp, rate = SH_RATE[clamp(shim_p[2], -12, 24) + 12];
    int32_t lp = h->shlp, gain = SH_G * clamp(shim_p[3], 0, 127) / 127;
    if (!shim_p[2]) gain /= 32;                 /* no spectral shift: leave gain margin for the hall's resonances */
    for (i = 0; i < HL_NC; i++) {
        uint32_t d = phase >> 16, f = phase & 65535u, e = (d + SH_LEN / 2u) & SH_MASK;
        uint32_t a = (w - d) & SH_MASK, b = (w - e) & SH_MASK;
        int32_t g0 = (int32_t)(d < SH_LEN / 2u ? d : SH_LEN - d), y, u, v;
        pitch[w] = (int16_t)clamp((hw.l[i] + hw.r[i]) >> SH_IN, -32768, 32767);
        u = pitch[a] + mulq16(pitch[(a - 1u) & SH_MASK] - pitch[a], f);
        v = pitch[b] + mulq16(pitch[(b - 1u) & SH_MASK] - pitch[b], f);
        y = ((u * g0 + v * ((int32_t)SH_LEN / 2 - g0)) >> 9) - lp;
        lp += (y * SH_LP + (y < 0 ? 32767 : 0)) >> 15;
        h->sh[i] = (lp * gain + (lp < 0 ? 32767 : 0)) >> 15;
        w = (w + 1u) & SH_MASK;
        phase = (phase + 65536u - rate) & ((SH_LEN << 16) - 1u);
    }
    h->shw = (uint16_t)w; h->shp = phase; h->shlp = lp;
}

/* M-Vave-OP1: the send (CTL samples) to half the rate: y[i] the half-band's output at the pair i's second sample */
FM1_FPU static __attribute__((noinline)) void hall_down(hall_t *h, const int32_t *in, int32_t *y)
{
    float *x = hb.x;
    uint32_t i, j;
    memcpy(x, h->hin, sizeof h->hin);
    for (i = 0; i < CTL; i++)
        x[2u * HB_D + i] = (float)in[i];
    for (i = 0; i < HL_NC; i++) {
        const float *p = x + 2u * i + 1u;               /* p[30]: the pair's second sample; p[0] 30 before it */
        float a = 0.5f * p[HB_D];
        for (j = 0; j < HB_N; j++)
            a += HB_K[j] * (p[2u * j] + p[2u * HB_D - 2u * j]);
        y[i] = (int32_t)a;
    }
    memcpy(h->hin, x + CTL, sizeof h->hin);
}
/* .. and the lines' mid and side (hw.l, hw.r) back to 44.1 kHz: the even samples the taps', the odd ones the centre's
 * (the sample 7 before at half the rate) */
FM1_FPU static __attribute__((noinline)) void hall_up(hall_t *h, int32_t *out)
{
    float *m = hb.m, *s = hb.s;
    uint32_t i, j;
    memcpy(m, h->hm, sizeof h->hm);
    memcpy(s, h->hs, sizeof h->hs);
    for (i = 0; i < HL_NC; i++) {
        m[HB_D + i] = (float)((hw.l[i] + hw.r[i]) * HL_OUT);
        s[HB_D + i] = (float)((hw.l[i] - hw.r[i]) * HL_OUT);
    }
    for (i = 0; i < HL_NC; i++) {
        const float *pm = m + i, *ps = s + i;           /* pm[15]: this half-rate sample; pm[0] 15 before it */
        float a = 0.0f, b = 0.0f;
        for (j = 0; j < HB_N; j++) {
            a += HB_K[j] * (pm[j] + pm[HB_D - j]);
            b += HB_K[j] * (ps[j] + ps[HB_D - j]);
        }
        out[2u * i] += (int32_t)(2.0f * a);
        out[2u * i + 1u] += (int32_t)pm[HB_D / 2u + 1u];
        h->sd[2u * i] = (int32_t)(2.0f * b);
        h->sd[2u * i + 1u] = (int32_t)ps[HB_D / 2u + 1u];
    }
    memcpy(h->hm, m + HL_NC, sizeof h->hm);
    memcpy(h->hs, s + HL_NC, sizeof h->hs);
}
static __attribute__((noinline)) void hall_block(hall_t *h, int16_t *comb, int16_t *ap, int16_t *pitch,
                                              const int32_t *rev_in, int32_t *out, int32_t size, int32_t damp, int shimmer)
{
    int16_t *b = comb, *a = ap;
    uint32_t i, k, s, m, d;
    int32_t kd = HL_KD(damp);
    int32_t xp = h->x, hp = h->hp, he = h->he, mp = h->m, sp = h->s;
    if (h->sz != size + 1)
        hall_gains(h, size);
    hall_down(h, rev_in, hw.bx);                        /* (M-Vave-OP1: half the rate, the half-band's) */
    xp = rev_in[CTL - 1u];                              /* (the shimmer bus: still fed) */
    for (i = 0; i < HL_NC; i++) {
        int32_t x = hw.bx[i], v;
        x = mulq15(clamp(x, -262143, 262143), HL_IN) + h->sh[i];   /* (ROOM's level x 2; SHIMMER's octave, 0 in a HALL:
                                                                     * through the low cut too, no rumble round it) */
        v = x - hp + he;                                /* the low cut, its step's remainder kept */
        he = v & 31;
        hp += v >> 5;
        hw.bx[i] = x - hp;
    }
    h->x = xp, h->hp = hp, h->he = he;
    for (k = 0; k < HL_NAP; k++) {                      /* the diffusers */
        d = h->i[HL_NL + k];
        HL_RUNS(d, HL_AP[k], m, s, hall_ap(a + d, HL_APG[k], hw.bx + s, m));
        h->i[HL_NL + k] = (uint16_t)d;
        a += HL_AP[k];
    }
    h->ph += HL_LFO;
    for (k = 0; k < HL_NL; k++) {                       /* the lines' ends */
        int32_t g = h->g[k], f = 0, lo;
        if ((HL_LPM >> k) & 1u)
            d = h->i[k];                                /* (low-passed: the line's end) */
        else {                                          /* (drifting: HL_MOD + 2 +- HL_MOD samples short of it) */
            uint32_t r = (uint32_t)(((HL_MOD + 2) << 8) +
                                    ((osc_sine(h->ph * (1u + (k & 1u)) + k * 0x2C000000u) * HL_MOD) >> 7));
            f = (int32_t)(r & 255u);
            d = h->i[k] + (r >> 8);
            d = d >= HL_LEN[k] ? d - HL_LEN[k] : d;
        }
        s = d + HL_LEN[k] / 2u;                         /* quiet? (two samples half a line apart) */
        s = s >= HL_LEN[k] ? s - HL_LEN[k] : s;
        lo = (b[d] < 0 ? -b[d] : b[d]) + (b[s] < 0 ? -b[s] : b[s]) < HL_LOUD;
        if ((HL_LPM >> k) & 1u) {
            HL_RUNS(d, HL_LEN[k], m, s, hall_end_lp(b + d, hw.y[k] + s, m, g, lo, &h->lp[k], &h->le[k], kd));
        } else {
            HL_RUNS(d, HL_LEN[k], m, s, hall_end(b + d, f, hw.y[k] + s, m, g, lo));
        }
        b += HL_LEN[k] + 1u;
    }
    for (i = 0; i < HL_NC; i++) {
        int32_t y0 = hw.y[0][i], y1 = hw.y[1][i], y2 = hw.y[2][i], y3 = hw.y[3][i];
        int32_t y4 = hw.y[4][i], y5 = hw.y[5][i], y6 = hw.y[6][i], y7 = hw.y[7][i], x = hw.bx[i];
        int32_t t, p0, p1, p2, p3, p4, p5, p6;
        hw.l[i] = y0 + y3 + y4 - y7;                    /* the outputs */
        hw.r[i] = y1 + y2 + y5 + y6;
        /* the matrix: C = [0 1; -1 Q], Q (7 x 7) = chi(j - i), the quadratic character mod 7 (+1 at distances
         * 1 2 4, -1 at 3 5 6): row 1 + i of Q y = 2 (the three at +1) - (the sum of the 7) + y_1+i */
        t = y1 + y2 + y3 + y4 + y5 + y6 + y7;
        p0 = y2 + y3 + y5, p1 = y3 + y4 + y6, p2 = y4 + y5 + y7, p3 = y5 + y6 + y1;
        p4 = y6 + y7 + y2, p5 = y7 + y1 + y3, p6 = y1 + y2 + y4;
        y0 += t;
        hw.y[0][i] = (int16_t)clamp(t + x, -32768, 32767);   /* (+ the send: signs spread over the rows) */
        hw.y[1][i] = (int16_t)clamp(2 * p0 + y1 - y0 + x, -32768, 32767);
        hw.y[2][i] = (int16_t)clamp(2 * p1 + y2 - y0 + x, -32768, 32767);
        hw.y[3][i] = (int16_t)clamp(2 * p2 + y3 - y0 + x, -32768, 32767);
        hw.y[4][i] = (int16_t)clamp(2 * p3 + y4 - y0 + x, -32768, 32767);
        hw.y[5][i] = (int16_t)clamp(2 * p4 + y5 - y0 + x, -32768, 32767);
        hw.y[6][i] = (int16_t)clamp(2 * p5 + y6 - y0 + x, -32768, 32767);
        hw.y[7][i] = (int16_t)clamp(2 * p6 + y7 - y0 - x, -32768, 32767);
    }
    b = comb;
    for (k = 0; k < HL_NL; k++) {                       /* back into the lines (and the mirror after a wrap) */
        d = h->i[k];
        HL_RUNS(d, HL_LEN[k], m, s, for (i = 0; i < m; i++) b[d + i] = hw.y[k][s + i]; if (!d) b[HL_LEN[k]] = b[0]);
        h->i[k] = (uint16_t)d;
        b += HL_LEN[k] + 1u;
    }
    hall_up(h, out);                                    /* back to 44.1 kHz (M-Vave-OP1: the half-band's) */
    mp = (hw.l[HL_NC - 1u] + hw.r[HL_NC - 1u]) * HL_OUT;   /* (the last mid and side: the shimmer bus's still-sounding test) */
    sp = (hw.l[HL_NC - 1u] - hw.r[HL_NC - 1u]) * HL_OUT;
    h->m = mp, h->s = sp;
    h->side = 1;
    if (shimmer)
        shimmer_pitch(h, pitch);                        /* (the SHIMMER bus's octave) */
}

static __attribute__((noinline)) void rev_hall(const int32_t *in, int32_t *out, uint32_t n)
{
    if (!rev_asleep(in, n)) {
        hall_block(&hl, rev_comb, rev_ap, 0, in, out, song.g[G_RSIZE], song.g[G_RDAMP], 0);
        rev_rest(hl.m | hl.s | hl.x | hl.hp);           /* (at rest: shimmer_bus's test; the lines' low-passes and the
                                                         * half-band's histories are the scan's) */
        return;
    }
    hl.ph += HL_LFO;                                    /* asleep: the taps' drift and the lines' indices move on by a
                                                         * block; the gains' cache waits for a block that runs */
    idx_adv(hl.i, HL_LENS, HL_NL + HL_NAP, HL_NC);
}

#include "aprof.c"                                   /* M-Vave-OP1: where the ISR's time goes (console `prof`; here:
                                                     * hall_job times the kernels) */

/* M-Vave-OP1: the two hall kernels a block late, so that the second core can have them. On the unit a kernel is 310 us
 * of a half buffer and both ran on this core after the parts, 21 % of a half while the second core idled (docs/
 * MESSLAUF_1.md). Each now renders the input of the block before (hj_sin: the SHIMMER's sends; hj_rin: the REVERB's
 * input, chain_reverb's), latched after the buses took its output for this block: 0.73 ms more before the first echo
 * (21 ms). So a block's kernels need nothing of that block and run beside its parts, in the second core's job
 * (c1_parts; hall_due says which, mix_parts2 hands them over), or on this core where they ran before (shimmer_bus,
 * rev_hall_lag: no second core, its FPU wrong, a REVERB asleep): the same input either way, the same bits. What a
 * kernel touches is its own (hl, shim_hl, their lines, the scratch hw and hb, rev_nz and rev_cnt, shim_wet and hj_rout
 * as its output); this core leaves those alone from the job's hand-over to its join */
static int32_t hj_sin[CTL] __attribute__((section(".pool")));   /* (the pool: .bss keeps its 4 KiB spare) */
static int32_t hj_rin[CTL] __attribute__((section(".pool")));
static int32_t hj_rout[CTL] __attribute__((section(".pool")));
static uint8_t hj_due;                                  /* this block: 1 the SHIMMER's kernel runs, 2 the REVERB's (HALL) */
static uint8_t hj_done;                                 /* .. and the second core ran them */
static uint8_t hj_c1;                                   /* .. those it may have (hall_due) */
static uint32_t ap_hall[2] __attribute__((aligned(32)));   /* each kernel's ticks the last time it ran (the REVERB's:
                                                         * awake), on either core (mix_split: c1_fix) */
static __attribute__((noinline)) void hall_job(uint32_t f, uint32_t n)   /* either core: the kernels of f (1 the SHIMMER's, 2 the REVERB's) */
{
    uint32_t t = AP_TICKS(), u;
    if (f & 1u) {
        memset(shim_wet, 0, sizeof shim_wet);           /* (the kernel adds into it: a job run again after the second
                                                         * core stopped answering must not add twice) */
        hall_block(&shim_hl, shim_comb, shim_ap, shim_shb, hj_sin, shim_wet, shim_p[0], shim_p[1], 1);
        u = AP_TICKS();
        ap_hall[0] = u - t;
        t = u;
    }
    if (f & 2u) {
        memset(hj_rout, 0, sizeof hj_rout);
        hl.side = 0;
        rev_hall(hj_rin, hj_rout, n);
        if (hl.side)
            ap_hall[1] = AP_TICKS() - t;
    }
}
/* the block's kernels (hj_due), before its parts: the SHIMMER's while its bus is live, the REVERB's while its model is
 * HALL and stays it this block (a change: rev_switch, this core). Returns those the second core may have: with its FPU
 * right, and the REVERB's only awake (asleep it is a few adds: not worth a job) */
static uint32_t hall_due(void)
{
    uint32_t rt = (uint32_t)song.g[G_RTYPE], f;
    hj_done = 0;
    hj_due = f = (uint8_t)((shim_live != 0) | (fx.rtype >= 2u && (rt == 2u || rt == 3u)) << 1);
    if (!(idl.rev_nz | idl.chain_rev_nz))
        f &= 1u;
    return hj_c1 = (uint8_t)f;
}
/* the REVERB's HALL in fx_buses: its kernel if the second core did not run it, its wet of the block before's input
 * into the bus, this block's input latched */
static __attribute__((noinline)) void rev_hall_lag(const int32_t *in, int32_t *out, uint32_t n)
{
    uint32_t i;
    if (!(hj_done & 2u))
        hall_job(2u, n);
    if (hl.side)
        for (i = 0; i < n; i++)
            out[i] += hj_rout[i];
    memcpy(hj_rin, in, n * sizeof hj_rin[0]);
}

/* the reverb's buffers and states to silence (the model changed) */
static void rev_clear(void)
{
    uint32_t i;
    memset(hj_rin, 0, sizeof hj_rin);                   /* (M-Vave-OP1: the HALL's latched input) */
    for (i = 0; i < sizeof rev_comb / 2u; i++)
        rev_comb[i] = 0;
    for (i = 0; i < sizeof rev_u.ap / 2u; i++)          /* (int16: 997 of them, an odd count the int32 view misses one of) */
        rev_u.ap[i] = 0;
    for (i = 0; i < 4u; i++)
        fx.comb_lp[i] = 0;
    for (i = 0; i < HL_NL; i++)
        hl.lp[i] = hl.le[i] = 0;
    fx.sp_lp = fx.sp_hp = fx.sp_he = 0;
    hl.x = hl.m = hl.s = hl.hp = hl.he = 0;
    memset(hl.hin, 0, sizeof hl.hin);                   /* (M-Vave-OP1: the half-band's histories) */
    memset(hl.hm, 0, sizeof hl.hm);
    memset(hl.hs, 0, sizeof hl.hs);
    for (i = 0; i < HL_NC; i++)                         /* (the octave's of the retired SHIMMER TYPE: 0) */
        hl.sh[i] = 0;
    hl.shlp = 0;
    idl.rev_nz = idl.rev_cnt = 0;                       /* (M-Vave-OP1: empty, so the model sleeps until a send) */
}

#if FELUCCA_CPU2
/* the dry mix and the sends, as each core adds its parts into them (after Felucca 1.6.1 / Jangada: mx[1] is the
 * second core's, mix_block), a part's own block (b; mx[0].b also the fade of a reverb model change, after the parts)
 * and whether a part fed the SHIMMER (shl: shimmer_send, taken into shim_live after the parts). In the pool: the same
 * SRAM as .bss, its budget has the room */
typedef struct {
    int32_t l[CTL], r[CTL], c[CTL], d[CTL], v[CTL], sh[CTL], b[CTL];
    uint8_t shl;
    uint8_t used;                                       /* a part added into the sums (M-Vave-OP1: mix_block clears
                                                         * them before the next block only when something did) */
    uint8_t vnr;                                        /* the second core's: the voices of a split part it rendered
                                                         * into b (c1_voices, the audio plan's 2.8b) */
} mixsum_t;
static mixsum_t mx[2] __attribute__((section(".pool")));
#define mix_l (mx[0].l)
#define mix_r (mx[0].r)
#define send_c (mx[0].c)
#define send_d (mx[0].d)
#define send_r (mx[0].v)
#define send_sh (mx[0].sh)
#define part_buf (mx[0].b)
#define mix_used (mx[0].used)
#define SM_DECL , mixsum_t *sm                          /* mix_part, mix_spread, shimmer_send: the sums they add into */
#define SM_ARG(x) , (x)
#define SM(f) (sm->f)
#define VX_DECL , uint32_t vx                           /* mix_part: the part's voices on the second core (bits 0..7,
                                                         * c1_voices) and bit 8, its prelude ran (mix_part_begin) */
#define VX_ARG(x) , (x)
#else
/* one core: the arrays of before, the same code (SM(l) = mix_l, ...; send_c .. mix_r are declared below) */
static int32_t part_buf[CTL];                            /* a part's block (mix_part); the fade of a model change */
static uint8_t mix_used;                                 /* (as mixsum_t's) */
#define SM_DECL
#define SM_ARG(x)
#define VX_DECL
#define VX_ARG(x)
#define SM(f) SM1_##f
#define SM1_l mix_l
#define SM1_r mix_r
#define SM1_c send_c
#define SM1_d send_d
#define SM1_v send_r
#define SM1_sh send_sh
#define SM1_b part_buf
#define SM1_shl shim_live
#define SM1_used mix_used
#endif

/* the model changed (to rt): the old one's block fades out (HALL's stereo difference with it), its buffers are
 * cleared, the new one starts from silence */
static __attribute__((noinline)) void rev_switch(const int32_t *rev_in, int32_t *wet, uint32_t n, int32_t rt)
{
    int32_t *t = part_buf, g = 65536, d = 65536 / (int32_t)n;
    uint32_t i;
    for (i = 0; i < n; i++)
        t[i] = 0;
    if (fx.rtype >= 2u)
        rev_hall(rev_in, t, n);
    else if (fx.rtype)
        rev_spring(rev_in, t, n);
    else
        rev_room(rev_in, t, n);
    for (i = 0; i < n; i++, g -= d) {
        wet[i] += mulq16(t[i], (uint32_t)g);
        rev_side[i] = mulq16(rev_side[i], (uint32_t)g);   /* (HALL only: hl.side set) */
    }
    rev_clear();
    fx.rtype = (uint8_t)rt;
}

/* M-Vave-OP1: the delay's TIME changed (a detent, the tempo, an external clock's new estimate, which moves by ~176
 * samples a ms of its 1 ms timestamps): the read tap jumped there at once and every echo clicked, under an external
 * clock about every quarter note. Now the old tap fades into the new one over DLY_XF samples (23 ms, linear: no
 * pitch bend, no click), in the feedback as in the output; a change during a fade waits for its end. The rest as
 * fx_buses' own loop, which stays as it was while the tap holds still (this one out of line) */
#define DLY_XF_LOG2 10
#define DLY_XF (1 << DLY_XF_LOG2)
/* the DELAY's MIX (G_DMIX, Q15) this block: the ramp's start, its step a sample into *inc (GL_SEND a block; the loop
 * that ran it puts the end into fx.dmix: one of the two a block, dly_glide or fx_buses' own) */
static inline int32_t dly_mix(int32_t *inc)
{
    int32_t m = song.g[G_DMIX] * 258;
    if (!fx.dm_set) {
        fx.dmix = m * (1 << GL_SH);
        fx.dm_set = 1;
    }
    *inc = gl_step(&fx.dmix, m, GL_SEND);
    return fx.dmix;
}
/* M-Vave-OP1: after a block through the DELAY's line (dly_block's loop, dly_glide): the line is empty, and dly_lp at
 * rest, once a line's length of zeros went in. A block is quiet when it wrote only zeros and read only zeros with the
 * low-pass at rest at its start (dly_still: then it stays); busy: any of those was not so */
static inline void dly_rest(int32_t busy, uint32_t n)
{
    idl.dly_nz = busy ? DLY_LEN : idl.dly_nz > n ? idl.dly_nz - n : 0u;
}
/* the DELAY's low-pass lp reading zeros holds (0, or a small negative the floor keeps: -1 at COLOR 70, down to -16 at
 * COLOR 0) and feeds back 0 for the loop's gain fb: 0 then; not 0: it would move, or write (the fixed point is COLOR's
 * and FDBK's: tested with this block's, so a knob turned while asleep runs the loop) */
static inline int32_t dly_still(int32_t lp, int32_t col, int32_t fb) { return mulq15(-lp, col) | dly_fb(lp, fb); }
static __attribute__((noinline)) void dly_glide(const int32_t *dly_in, int32_t *wet, uint32_t n, int32_t fb, uint32_t dl)
{
    uint32_t i;
    int32_t col = 2000 + song.g[G_DCOLOR] * 240, dmi, dm = dly_mix(&dmi), q = 0, lp0 = dly_still(fx.dly_lp, col, fb);
    if (!fx.dl_cur)
        fx.dl_cur = dl;                                 /* (the first block: nothing to fade from) */
    if (!fx.dxf && dl != fx.dl_cur) {
        fx.dl_new = dl;
        fx.dxf = DLY_XF;
    }
    for (i = 0; i < n; i++) {
        int32_t y = cho_wet[i], x = dly_buf[(fx.dly_w - fx.dl_cur) & (DLY_LEN - 1u)], w;
        if (fx.dxf) {
            int32_t xb = dly_buf[(fx.dly_w - fx.dl_new) & (DLY_LEN - 1u)];
            x += ((xb - x) * (DLY_XF - fx.dxf)) >> DLY_XF_LOG2;   /* (|xb - x| < 2^16: fits) */
            if (!--fx.dxf)
                fx.dl_cur = fx.dl_new;
        }
        fx.dly_lp += mulq15(x - fx.dly_lp, col);
        w = clamp((dly_in[i] >> 1) + dly_fb(fx.dly_lp, fb), -32768, 32767);
        dly_buf[fx.dly_w & (DLY_LEN - 1u)] = (int16_t)w;
        fx.dly_w++;
        y += mulq15(x * 2, (dm += dmi) >> GL_SH);
        wet[i] = y;
        q |= w | x;                                     /* (the line was written, or read, something not 0: dly_rest) */
    }
    fx.dmix = dm;
    dly_rest(q | lp0, n);
}

/* f (Q16, -65536 .. 65536) of w onto x: nothing at 0 and a plain add at full, the two a feed mostly stands at (a
 * multiply a sample for each of the three feeds cost the unit 80 us of a half buffer, docs/MESSLAUF_1.md) */
/* (used: x is always chain_rev, and with every call known the compiler folds it into a constant whose address decides
 * the loops' addressing: 5 instructions more in them when .bss moved it 96 B, tests/target_budget.txt) */
static __attribute__((noinline, used)) void chain_feed(int32_t *x, const int32_t *w, uint32_t n, int32_t f)
{
    uint32_t i;
    if (f == 65536)
        for (i = 0; i < n; i++) x[i] += w[i];
    else if (f > 0)
        for (i = 0; i < n; i++) x[i] += mulq16(w[i], (uint32_t)f);
    else if (f)
        for (i = 0; i < n; i++) x[i] -= mulq16(w[i], (uint32_t)-f);
}
/* the REVERB's input: its sends, and MIX 2's feeds of the other buses' wet (the CHORUS's, the SHIMMER's, the DELAY's
 * echoes: out, fx_buses' wet so far, is the CHORUS's plus those, so out goes in at the DELAY's feed and the CHORUS's
 * wet at the difference of the two), at the REVERB's level (MIX 2). All three feeds full: the sum the serial chain
 * gave it. A bus asleep gives zeros and is passed by. Clamped before the reverb's Q15 multiply: several loud tracks
 * plus the feeds must not wrap */
static __attribute__((noinline)) const int32_t *chain_reverb(const int32_t *in, const int32_t *out, uint32_t n)
{
    uint32_t i;
    int32_t g = chain_g(3), fd = chain_g(2) << 1, any = 0;
    memcpy(chain_rev, in, n * sizeof chain_rev[0]);
    chain_feed(chain_rev, out, n, fd);
    if (cho_on)
        chain_feed(chain_rev, cho_wet, n, (chain_g(0) << 1) - fd);
    if (shim_live)
        chain_feed(chain_rev, shim_wet, n, chain_g(1) << 1);
    for (i = 0; i < n; i++) {
        int32_t x = clamp(chain_rev[i], -262143, 262143);
        any |= chain_rev[i] = g == 32768 ? x : mulq16(x, (uint32_t)g << 1);   /* (Q16: the sum of four loud tracks
                                                         * would wrap a Q15 multiply) */
    }
    idl.chain_rev_nz = any != 0;                        /* (M-Vave-OP1: fx_buses skips the call while it holds zeros) */
    return chain_rev;
}

/* the DELAY and the REVERB for one block, after the CHORUS (cho_bus) and the SHIMMER: their inputs in, wet (the
 * CHORUS's, the DELAY's, the REVERB's) stereo-equal out */
/* the DELAY's own loop for a block (M-Vave-OP1: out of line, with its sleep: the line's index and MIX's glide move on,
 * the wet is the chorus's; 1 then, 0 after the loop) */
static __attribute__((noinline)) uint32_t dly_block(const int32_t *dly_in, int32_t *wet, uint32_t n, int32_t fb, uint32_t dl)
{
    uint32_t i;
    int32_t col = 2000 + song.g[G_DCOLOR] * 240, dmi, dm = dly_mix(&dmi), q = 0;   /* (MIX glides, GL_SEND) */
    int32_t lp0 = dly_still(fx.dly_lp, col, fb);
    if (idl.dly_nz || lp0 || idl_any32(dly_in, n)) {
        for (i = 0; i < n; i++) {
            int32_t y = cho_wet[i], x, w;               /* the chorus's (cho_bus) */
            /* delay with a low-passed feedback */
            x = dly_buf[(fx.dly_w - dl) & (DLY_LEN - 1u)];
            fx.dly_lp += mulq15(x - fx.dly_lp, col);
            w = clamp((dly_in[i] >> 1) + dly_fb(fx.dly_lp, fb), -32768, 32767);
            dly_buf[fx.dly_w & (DLY_LEN - 1u)] = (int16_t)w;
            fx.dly_w++;
            y += mulq15(x * 2, (dm += dmi) >> GL_SH);
            wet[i] = y;
            q |= w | x;                                 /* (the line was written, or read, something not 0: dly_rest) */
        }
        fx.dmix = dm;
        dly_rest(q | lp0, n);
        return 0;
    }
    fx.dmix = dm + (int32_t)n * dmi;                    /* asleep */
    fx.dly_w += n;
    memcpy(wet, cho_wet, n * sizeof wet[0]);
    return 1;
}
/* the REVERB's input (chain_reverb), or chain_rev as it is when that would compute zeros again: the sends 0, the
 * SHIMMER asleep (shim_wet 0) and the wet so far too (the DELAY asleep, so it is the CHORUS's, 0 when cho_on is 0) */
static __attribute__((noinline)) const int32_t *chain_stage(const int32_t *in, const int32_t *out, uint32_t n, uint32_t slept)
{
    if (slept && !(cho_on | shim_live) && !idl.chain_rev_nz && !idl_any32(in, n))
        return chain_rev;
    return chain_reverb(in, out, n);
}

static void fx_buses(const int32_t *dly_in, const int32_t *rev_in, int32_t *wet, uint32_t n)
{
    uint32_t dl = delay_samples(), slept = 0;
    int32_t fb = song.g[G_DFDBK] * 230, rt;
    if (pf.ew1 && fb < THR_FB)
        fb += mulq16(THR_FB - fb, (uint32_t)pf.ew1 << 1);   /* ECHO THROW (perform.c): more feedback while held, 0.7
                                                             * at most (the loop's gain below 1: it never runs away) */
    if (fx1s.type | cld.type | cld.busy)
        fx1_block(dly_in, wet, n, fb);                  /* M-Vave-OP1: FX1 not the DELAY, or changing (fx1.c) */
    else if ((dl != fx.dl_cur) | fx.dxf)
        dly_glide(dly_in, wet, n, fb, dl);              /* M-Vave-OP1: TIME changed, the taps crossfade */
    else
        slept = dly_block(dly_in, wet, n, fb, dl);      /* the DELAY's loop, or its sleep */
    rev_in = chain_stage(rev_in, wet, n, slept);
    rt = song.g[G_RTYPE];
    rt = rt == 1 ? 1 : rt == 2 || rt == 3 ? 2 : 0;     /* (3: the retired SHIMMER, a HALL now) */
    if (hj_due & 2u)
        rev_hall_lag(rev_in, wet, n);                   /* M-Vave-OP1: a block late (hall_job; a TYPE turned meanwhile:
                                                         * the next block's rev_switch, the kernel ran once) */
    else if (hl.side = 0, rt != fx.rtype)
        rev_switch(rev_in, wet, n, rt);
    else if (rt >= 2)
        rev_hall(rev_in, wet, n);                       /* (a test calling fx_buses alone: no hall_due before) */
    else if (rt)
        rev_spring(rev_in, wet, n);
    else
        rev_room(rev_in, wet, n);
    if (cld.side)
        cloud_side(n);                                  /* (fx1.c: the CLOUD's stereo, with HALL's or alone) */
}

/* after the buses: HALL's stereo difference to the left and from the right of the dry mix (the wet bus adds the
 * same to both) */
static __attribute__((noinline)) void rev_side_mix(int32_t *l, int32_t *r, uint32_t n)
{
    uint32_t i;
    for (i = 0; i < n; i++) {
        l[i] += rev_side[i];
        r[i] -= rev_side[i];
    }
}

/* DRIVE (the INSERT of 1.5, Discussions #78 and #177; M-Vave-OP1: the track's one drive): after the SLICER, before
 * LEVEL / PAN / the sends. TYPE (P_ITYPE, N_ITYPE; stored, append-only) and its three values A B C (P_IA .. P_IC, what
 * they mean: params.c ins_desc):
 *   SOFT HARD FOLD FUZZ  DRIVE (1x .. ~13x, squared), TONE (two one-pole low-passes at F_CUTOFF), LEVEL (F_DB, as the
 *                        track's LEVEL: 112 is 0 dB). A slow low cut in front (~27 Hz), a DC blocker after (FUZZ is
 *                        lopsided). SOFT tanh, HARD a flat clip at a voice's level, FOLD a triangle folder (the wave
 *                        reflected at +-16384: every fold more harmonics), FUZZ a hard top and a soft, halved bottom;
 *   CRUSH                BITS (1 .. 16, of a voice's full scale), RATE (a held sample, 689 Hz .. 44.1 kHz, INS_HOLD:
 *                        aliasing as the old samplers), LPF (two one-pole low-passes at F_CUTOFF after them, #177).
 * M-Vave-OP1: the swept types (PHASR FLANG CHOR, stored 6 .. 8) are retired and play as OFF: the CHORUS bus has its
 * CHORUS / FLANGER / VIBRATO, the FX layer its PHASER and FLANGER. So is the old pre-drive DIST (P_DIST, kept in the
 * stored formats; the power-on sounds that had it get a SOFT drive instead, ui.c preset_load_to).
 * MIX (P_IMIX, no longer on a page: 100 % by default; the editor and automation still reach it) blends dry and wet
 * linearly; MIX 0 or TYPE OFF: the track bit for bit as before (nothing runs). MIX glides (2.9 ms, SL_SLOPE); a TYPE
 * change fades the old one out, clears the state, fades the new one in; so does a start from MIX 0 (no stale filter).
 * With SPREAD (mix_spread) the drive takes the mono sum b; the side passes it by.
 * Order (M-Vave-OP1): SLICER -> DRIVE: the SLICER chops the sound first (the drive colours the gated sound, a STUT
 * repeats the sound before it). State in the pool, per track (ins[]); noinline, its own loop: the audio ISR's inlined
 * path gains one test per part (track_t ins_run) */
enum { IT_OFF, IT_SOFT, IT_HARD, IT_FOLD, IT_FUZZ, IT_CRUSH, IT_N };   /* (6 .. 8, PHASR FLANG CHOR: retired, OFF) */
static const uint8_t INS_HOLD[16] = {64, 48, 40, 32, 24, 20, 16, 12, 10, 8, 6, 5, 4, 3, 2, 1};   /* CRUSH RATE */
typedef struct {
    int32_t w;                          /* the wet share now, Q15 */
    uint8_t type;                       /* the type running */
    uint8_t cnt;                        /* CRUSH: samples left of the held one */
    int32_t hp, lp1, lp2, dc, hold;     /* low cut (Q8), the two low-passes, DC blocker (Q8), CRUSH's held sample */
    int32_t lvl;                        /* LEVEL (P_IC) gliding, Q12 << GL_SH (mixg_t; snapped as the DRIVE starts) */
} ins_t;
static ins_t ins[NTRK] __attribute__((section(".pool")));

static inline int32_t ins_mixq(int32_t m) { return m >= 127 ? 32768 : m <= 0 ? 0 : m * 258; }   /* MIX -> Q15 */
/* the one-pole low-pass (topology-preserving) coefficient of cutoff index c, Q16: G = g / (1 + g), g = tan(pi fc / FS) */
static int32_t ins_lpk(int32_t c)
{
    uint32_t g = SVF_G[clamp(c, 0, 127)];
    return (int32_t)((g << 16) / (4096u + g));
}
/* the drives' and CRUSH's shape of v (a voice's full scale 32768; v already through DRIVE): the curve the INSERT
 * graph draws too */
static inline int32_t ins_shape(uint32_t ty, int32_t v, uint32_t sh)
{
    switch (ty) {
    case IT_SOFT:
        return softclip(v);
    case IT_HARD:
        return clamp(v, -24000, 24000);
    case IT_FOLD: {
        int32_t u = (int32_t)((uint32_t)(v + 16384) & 0xFFFFu) - 32768;   /* a triangle of period 65536: +-16384 */
        u = 16384 - (u < 0 ? -u : u);
        return u + (u >> 1);                            /* x 1.5 (no divide) */
    }
    case IT_FUZZ:
        return v > 0 ? (v > 20000 ? 20000 : v) : softclip(v) >> 1;
    case IT_CRUSH:                                      /* sh: 16 - BITS; to the nearest step */
        return sh ? ((v + (1 << (sh - 1u))) >> sh) * (1 << sh) : v;
    default:
        return v;
    }
}
static inline uint32_t ins_bits_sh(int32_t a) { return 15u - (uint32_t)(clamp(a, 0, 127) >> 3); }   /* BITS 1..16 */

/* SOFT .. FUZZ: low cut -> DRIVE -> shape -> TONE -> LEVEL -> DC blocker; CRUSH: held sample -> bits -> LPF */
static __attribute__((noinline)) void ins_drive(ins_t *s, const track_t *t, int32_t *b, uint32_t n, int32_t tw)
{
    uint32_t i, ty = s->type, crush = ty == IT_CRUSH, sh = ins_bits_sh(t->p[P_IA]);
    uint32_t hold = INS_HOLD[clamp(t->p[P_IB], 0, 127) >> 3];
    int32_t a = t->p[P_IA], g = 4096 + a * a * 3;       /* DRIVE, Q12: 1x .. 12.8x, gentle at first */
    int32_t k = ins_lpk(crush ? t->p[P_IC] : t->p[P_IB]), tl = crush ? 4096 : LEVEL_Q12[t->p[P_IC] & 127];
    int32_t vl = s->lvl, dl = gl_step(&s->lvl, tl, GL_LVL);   /* LEVEL glides (GL_LVL a block) */
    for (i = 0; i < n; i++) {
        int32_t x = b[i], y, v, lvl = (vl += dl) >> GL_SH;
        s->w += clamp(tw - s->w, -SL_SLOPE, SL_SLOPE);
        if (crush) {
            if (!s->cnt) {
                s->hold = ins_shape(IT_CRUSH, clamp(x, -262144, 262143), sh);
                s->cnt = (uint8_t)hold;
            }
            s->cnt--;
            y = s->hold;
        } else {
            s->hp += (x * 256 - s->hp) >> 8;            /* ~27 Hz low cut (Q8: no offset left by the rounding) */
            v = clamp(x - (s->hp >> 8), -230000, 230000);
            y = ins_shape(ty, ((v >> 3) * g) >> 9, 0);    /* (>> 3 first: 32 bits) */
        }
        y *= 16;                                        /* (x16: the low cutoffs' rounding leaves no offset) */
        v = mulq16(y - s->lp1, (uint32_t)k);             /* TONE / LPF: two one-pole low-passes */
        y = v + s->lp1;
        s->lp1 = y + v;
        v = mulq16(y - s->lp2, (uint32_t)k);
        y = v + s->lp2;
        s->lp2 = y + v;
        y = (y + 8) >> 4;
        if (!crush) {
            y = (y * lvl) >> 12;                        /* LEVEL */
            s->dc += (y * 256 - s->dc) >> 9;           /* DC blocker, ~14 Hz (FUZZ's lopsided halves) */
            y -= s->dc >> 8;
        }
        b[i] = pf_mix(x, y, s->w);
    }
    s->lvl = vl;
}

/* the DRIVE at rest at once (mix_part: TYPE turned OFF while the part was silent, its fade never ran) */
static __attribute__((noinline)) void ins_rest(track_t *t)
{
    memset(&ins[trk_index(t) % NTRK], 0, sizeof(ins_t));
    t->ins_run = 0;
}

/* the track's DRIVE on its block b (mix_part, mix_spread): nothing while TYPE is OFF (or retired) or MIX is 0 and
 * faded */
static __attribute__((noinline)) void track_insert(track_t *t, int32_t *b, uint32_t n)
{
    ins_t *s = &ins[trk_index(t) % NTRK];
    int32_t ty = (uint32_t)t->p[P_ITYPE] < IT_N ? t->p[P_ITYPE] : IT_OFF, tw;
    if (s->type != ty && !s->w)                         /* faded out: the new type from rest */
        s->type = (uint8_t)ty;
    tw = s->type == ty && ty ? ins_mixq(t->p[P_IMIX]) : 0;
    if (!s->w) {
        if (!tw) {
            t->ins_run = 0;
            return;                                     /* dry: bit for bit */
        }
        memset(s, 0, sizeof *s);                        /* starting: no stale filter */
        s->type = (uint8_t)ty;
        s->lvl = (ty == IT_CRUSH ? 4096 : LEVEL_Q12[t->p[P_IC] & 127]) * (1 << GL_SH);   /* (LEVEL as set: no ramp from 0) */
    }
    ins_drive(s, t, b, n, tw);
    t->ins_run = s->w != 0;                             /* (mix_part calls again while it fades) */
}

/* one block of the whole mix (shared with hostsim.c): events -> each part (with its modulation matrix)
 * -> SLICER -> DRIVE -> EQ (M-Vave-OP1) -> level / pan / sends -> buses -> master; out: stereo Q15 */
static void events_block(uint32_t n);                    /* seq.c */
#if FELUCCA_CPU2
static int32_t wet[CTL];                                 /* (the dry mix and the sends: mx[0], above) */
#else
static int32_t send_c[CTL], send_d[CTL], send_r[CTL], send_sh[CTL], wet[CTL], mix_l[CTL], mix_r[CTL];
#endif

/* Silent buses sleep only after 256 zero-output blocks and empty delay/filter states. A low-pass can retain
 * an inaudible +/-1 rounding residue, and its fractional remainder alone cannot produce output. (shim_live, shim_quiet:
 * with cho_on at the top) */
static void mixg_snap(const track_t *t, mixg_t *g);   /* (below) */
static __attribute__((noinline)) void shimmer_send(const track_t *t, const int32_t *b, uint32_t n SM_DECL)
{
    mixg_t *mg = &mixg[trk_index(t) % NTRK];
    uint32_t i;
    int32_t tg, vg, dg, dl, vl, lim;
    if (!mg->set)
        mixg_snap(t, mg);                               /* (mix_part did: a test calling this alone gets the values at once) */
    tg = t->p[P_SHIM] * 258, vg = mg->sh, dg = gl_step(&mg->sh, tg, GL_SEND);   /* the send glides (GL_SEND) */
    dl = mg->dlvl, vl = mg->lvl - (int32_t)n * dl;      /* LEVEL's ramp again (mix_part's loop ran it to its end) */
    lim = ((vg >> GL_SH) > tg ? vg >> GL_SH : tg) | 1;  /* the clamp: 0x7FFFFFFF / the loudest of start and value */
    lim = lim == mg->sh_d ? mg->sh_lim : send_lim(&mg->sh_d, &mg->sh_lim, lim);
    SM(shl) = 1;                                        /* (two cores: the sums' flag, shim_live after the parts) */
    for (i = 0; i < n; i++) {
        int32_t x = ((b[i] >> 2) * ((vl += dl) >> GL_SH)) >> 10;
        SM(sh)[i] += mulq15(clamp(x, -lim, lim), (vg += dg) >> GL_SH);
    }
    mg->sh = vg;
}

/* the SHIMMER's bus after the parts: its kernel of the block before's sends (hall_job) if the second core did not run
 * it, its stereo into the mix; this block's sends latched (they keep the bus awake: they are sound to come); then its
 * sleep */
static __attribute__((noinline)) void shimmer_bus(uint32_t n)
{
    uint32_t i;
    if (!(hj_due & 1u)) {                               /* asleep until now: a part's send this block woke it (shim_live) */
        if (shim_live)
            memcpy(hj_sin, send_sh, n * sizeof hj_sin[0]);
        return;
    }
    if (!(hj_done & 1u))
        hall_job(1u, n);
    for (i = 0; i < n; i++) {
        mix_l[i] += shim_hl.sd[i];
        mix_r[i] -= shim_hl.sd[i];
    }
    memcpy(hj_sin, send_sh, n * sizeof hj_sin[0]);
    if (idl_any32(hj_sin, n) | shim_hl.m | shim_hl.s | shim_hl.x | shim_hl.hp | (shim_hl.shlp < -1 || shim_hl.shlp > 1))
        shim_quiet = 0;
    else if (!++shim_quiet) {
        int32_t busy = 0;
        for (i = 0; i < sizeof shim_comb / sizeof shim_comb[0]; i++) busy |= shim_comb[i];
        for (i = 0; i < sizeof shim_ap / sizeof shim_ap[0]; i++) busy |= shim_ap[i];
        for (i = 0; i < SH_LEN; i++) busy |= shim_shb[i];
        for (i = 0; i < HL_NL; i++) busy |= shim_hl.lp[i];
        for (i = 0; i < HL_NC; i++) busy |= shim_hl.sh[i];
        if (!busy) shim_live = 0;
    }
}

/* the CHORUS's stereo: its side to the left and from the right of the dry mix (cho_wet, the mid, is in wet) */
static __attribute__((noinline)) void cho_side_mix(uint32_t n)
{
    uint32_t i;
    for (i = 0; i < n; i++) {
        mix_l[i] += cho_sd[i];
        mix_r[i] -= cho_sd[i];
    }
}
static __attribute__((noinline)) void shimmer_return(uint32_t n)
{
    uint32_t i;
    for (i = 0; i < n; i++) wet[i] += shim_wet[i];
}

/* SPREAD (#148): a POLY or UNISON part whose SPRD is above 0. Its voices start left and right of PAN in turn (voice.c
 * voice_start; UNISON's detuned voices alternate), at PAN -/+ SPRD / 2 (SPRD 127: hard left and right), with the pan
 * law PAN has (the far side down, the near one as it is). track_render gives every voice (b, as always) and the left
 * ones (spread_buf); here d = left - right, the side signal, so for a pair of pans L = b (gla + glb) / 2 + d (gla - glb)
 * / 2 (R alike): the mono sum is b's, the level of a centre pan less by SPRD / 256 at most. b goes through the DRIVE, the
 * SLICER and the FX layer's mute key as always; d gets the SLICER's gate and the mute's ramp (slicer_track_sd,
 * perf_mute_sd) and passes the DRIVE by (the spread of a distorted chord is its voices' clean difference). The sends
 * take b, mono, as before. SPRD 0, MONO or LEGATO: mix_part's own loop, bit for bit as before. The cost: a block's
 * clear and sum of spread_buf, the side and a wider mix loop, per part; per voice none (it picks its buffer) */
/* the mix's values of this block (the targets its gains glide to): LEVEL, the pan gains (SPREAD's two pairs, else the
 * one pair and 0), the sends CHO DLY REV, as mix_part and mix_spread read them; mixg_snap puts them in the state */
typedef struct { int32_t lvl, gl, gr, gld, grd, c, d, r; } mixv_t;
static __attribute__((noinline)) void mix_values(const track_t *t, mixv_t *v)   /* (once a part a block: out of line) */
{
    int32_t pan = t->p[P_PAN];
    v->lvl = LEVEL_Q12[t->p[P_LEVEL] & 127];
    if (T_SPREAD(t)) {
        int32_t s = (t->p[P_SPRD] + 1) >> 1, pa = clamp(pan - s, -64, 63), pb = clamp(pan + s, -64, 63);
        int32_t gla = PAN_GL(pa), gra = PAN_GR(pa), glb = PAN_GL(pb), grb = PAN_GR(pb);
        v->gl = (gla + glb) >> 1, v->gr = (gra + grb) >> 1, v->gld = (gla - glb) >> 1, v->grd = (gra - grb) >> 1;
    } else {
        v->gl = PAN_GL(pan), v->gr = PAN_GR(pan);
        v->gld = v->grd = 0;
    }
    v->c = t->p[P_CHOR] * 258, v->d = t->p[P_DLY] * 258, v->r = t->p[P_REV] * 258;
}
/* a part's gains at their values at once: boot, or the part from silence (its last block went through mix_part's
 * silent path: set 0), so a note starts at its LEVEL; the SHIMMER send too */
static __attribute__((noinline)) void mixg_snap(const track_t *t, mixg_t *g)
{
    mixv_t v;                                           /* (declared above shimmer_send) */
    mix_values(t, &v);
    g->lvl = v.lvl * (1 << GL_SH), g->gl = v.gl * (1 << GL_SH), g->gr = v.gr * (1 << GL_SH);   /* (* not <<: the side */
    g->gld = v.gld * (1 << GL_SH), g->grd = v.grd * (1 << GL_SH);                                /* pair can be negative) */
    g->c = v.c * (1 << GL_SH), g->d = v.d * (1 << GL_SH), g->r = v.r * (1 << GL_SH), g->sh = t->p[P_SHIM] * 258 * (1 << GL_SH);
    g->dlvl = 0;
    g->set = 1;
}
/* the sends' clamp of the block: the loudest of a send's start and its value (a ramp stays between them); the divide
 * only when that loudest moved (send_lim) */
static inline int32_t mix_xmax(mixg_t *g, const mixv_t *v)
{
    int32_t m = g->c >> GL_SH, k;
    k = g->d >> GL_SH, m = k > m ? k : m;
    k = g->r >> GL_SH, m = k > m ? k : m;
    m = v->c > m ? v->c : m, m = v->d > m ? v->d : m, m = v->r > m ? v->r : m;
    m |= 1;
    return m == g->xm_d ? g->xm_lim : send_lim(&g->xm_d, &g->xm_lim, m);
}

static __attribute__((noinline)) void mix_spread(track_t *t, int32_t *b, uint32_t n SM_DECL)
{
    int32_t *d = SPREAD_BUF(t);
    uint32_t i, k = trk_index(t);
    mixg_t *g = &mixg[k % NTRK];
    mixv_t v;
    int32_t il, igl, igr, igld, igrd, ic, id, ir, vl, vgl, vgr, vgld, vgrd, vc, vd, vr, xmax, pk = t->peak;
    for (i = 0; i < n; i++)
        d[i] = d[i] * 2 - b[i];                      /* left - right */
    slicer_track_sd(t, b, d, n);                        /* (M-Vave-OP1: the SLICER first, then the DRIVE) */
    if (t->p[P_ITYPE] | t->ins_run)
        track_insert(t, b, n);                          /* (the mono sum) */
    if (eqa.run[k] | eqx.req[k])
        track_eq(t, b, d, n);                           /* (M-Vave-OP1: the EQ, the side too) */
    if ((pf.mute >> k) & 1u)
        perf_mute_sd(k, b, d, n);
    mix_values(t, &v);                                  /* the gains glide to the values (mixg_t: GL_LVL, GL_PAN, GL_SEND) */
    xmax = mix_xmax(g, &v);
    il = gl_step(&g->lvl, v.lvl, GL_LVL), vl = g->lvl;
    igl = gl_step(&g->gl, v.gl, GL_PAN), vgl = g->gl;
    igr = gl_step(&g->gr, v.gr, GL_PAN), vgr = g->gr;
    igld = gl_step(&g->gld, v.gld, GL_PAN), vgld = g->gld;
    igrd = gl_step(&g->grd, v.grd, GL_PAN), vgrd = g->grd;
    ic = gl_step(&g->c, v.c, GL_SEND), vc = g->c;
    id = gl_step(&g->d, v.d, GL_SEND), vd = g->d;
    ir = gl_step(&g->r, v.r, GL_SEND), vr = g->r;
    for (i = 0; i < n; i++) {
        int32_t lvl = (vl += il) >> GL_SH, c = (vc += ic) >> GL_SH, dl = (vd += id) >> GL_SH, r = (vr += ir) >> GL_SH;
        int32_t x = ((b[i] >> 2) * lvl) >> 10, a = x < 0 ? -x : x, y = ((d[i] >> 2) * lvl) >> 10;
        int32_t xs = clamp(x, -xmax, xmax);
        if (a > pk)
            pk = a;
        if (c)
            SM(c)[i] += mulq15(xs, c);
        if (dl)
            SM(d)[i] += mulq15(xs, dl);
        if (r)
            SM(v)[i] += mulq15(xs, r);
        SM(l)[i] += ((x * ((vgl += igl) >> GL_SH)) >> 12) + ((y * ((vgld += igld) >> GL_SH)) >> 12);
        SM(r)[i] += ((x * ((vgr += igr) >> GL_SH)) >> 12) + ((y * ((vgrd += igrd) >> GL_SH)) >> 12);
    }
    g->lvl = vl, g->gl = vgl, g->gr = vgr, g->gld = vgld, g->grd = vgrd, g->c = vc, g->d = vd, g->r = vr;
    g->dlvl = il;
    t->peak = pk;
}

/* a part's cost a voice for the second core's split where nothing was measured yet (part_ticks, after Felucca 1.6.1 /
 * Jangada; the audio plan's 2.8a: the split goes by the parts' measured ticks, aprof.c, and this is its fallback):
 * ENG_VCOST is the host's instructions a sample, tests/cpu_baseline.txt at 8 notes held less the idle mix, over 8
 * voices; the engines it lacks scaled from the host's time a voice, ~9 instructions a ns; the FPU engines by the unit's
 * first measure, a WSHAPE voice ~6.3 % of the audio's time, about three ANALOG voices. ENGINES[] order, a retired number
 * 0. An estimate (the device run of 2026-12-12 read a HRMNC voice at three times a WSHAPE voice, not 1.3): it only
 * steers the split for a block, the sound does not depend on it */
#if FELUCCA_CPU2
static const uint16_t ENG_VCOST[NENGINES] = {
    147,                /* 0 ANALOG */
    0, 0,               /* 1 DIGITAL, 2 PHASE (retired) */
    65,                 /* 3 LOFI */
    78,                 /* 4 SAMPLE */
    0, 0,               /* 5 VOICE, 6 TRIO (retired) */
    142,                /* 7 WHEEL */
    78,                 /* 8 GRAIN */
    146,                /* 9 PHYS */
    116,                /* 10 DRUM */
    139,                /* 11 NOISE */
    149,                /* 12 FM6 */
    0,                  /* 13 SLICE (retired) */
    170,                /* 14 ANALOG2 */
    130,                /* 15 VDRUM */
    0,                  /* 16 DBOX (retired) */
    450,                /* 17 WSHAPE (the FPU, as the four after it) */
    600,                /* 18 HRMNC */
    600,                /* 19 PRTCL */
    600,                /* 20 WTABLE */
    900,                /* 21 SWARM */
    400,                /* 22 ACID (one voice, its ladder on the FPU) */
};
#endif

/* a part's prelude: what runs once a block before its voices, on this core (the matrix's per-block values into t->p,
 * mod.c; SPREAD this block; voice.c track_render_begin). mix_part's, unless the part's voices go to both cores: then
 * before the job is handed over (mix_parts2: the second core reads what it wrote) */
static void mix_part_begin(track_t *t)
{
    mod_begin(t);
    T_SPREAD(t) = t->p[P_SPRD] > 0 && (trk_vmode(t) == V_POLY || trk_vmode(t) == V_UNISON);   /* (SPREAD, mix_spread) */
    track_render_begin(t);
}
#if FELUCCA_CPU2
static uint32_t c1_voices_join(track_t *t, int32_t *b, uint32_t n, uint32_t vm);   /* (below) */
#endif
/* one synth part into the dry mix and the sends of sm (mx[0]; mx[1] on the second core); a part with no voice sounding
 * costs the LFO tick and a cleared buffer only (after the DRIVE tail has run out). vx: the part's voices the second
 * core renders meanwhile (c1_voices): this core renders the others, adds its buffer in, and the part goes on as one */
static void mix_part(track_t *t, uint32_t n SM_DECL VX_DECL)
{
    int32_t *b = SM(b);
    uint32_t i, k = trk_index(t), nr;
    mixg_t *g = &mixg[k % NTRK];
#if FELUCCA_CPU2
    if (!(vx & 0x100u))
        mix_part_begin(t);
    nr = track_render_voices(t, b, n, ~vx & 0xFFu, (uint32_t)(sm - mx));
    if (vx & 0xFFu)
        nr += c1_voices_join(t, b, n, vx & 0xFFu);
    nr = track_render_end(t, b, n, nr);
    t->nr = (uint8_t)nr;                                /* (the split's fallback, part_ticks) */
#else
    mix_part_begin(t);
    nr = track_render_end(t, b, n, track_render_voices(t, b, n, 0xFFu, 0));
#endif
    if (nr)
        t->tail = 16;                                   /* blocks of DRIVE / EQ state to run out after the last voice */
    else if ((!t->tail || !(t->p[P_ITYPE] | eqa.run[k]) || !--t->tail) && !slicer_busy(t)) {
        slicer_track(t, 0, n);                          /* (the SLICER's step clock runs on) */
        if (eqa.live[k] | eqx.req[k])
            eq_rest(t);                                 /* (M-Vave-OP1: the EQ from rest at the next note) */
        if (t->ins_run && !t->p[P_ITYPE])
            ins_rest(t);                                /* TYPE OFF while silent: no fade-out left for the next note */
        if (MOD(t).on)
            mod_end(t);
        g->set = 0;                                     /* (the mix's gains snap to the values at the next note) */
        return;
    }
    if (!g->set)
        mixg_snap(t, g);                                /* from silence: the gains at their values, no ramp */
    SM(used) = 1;                                       /* (the sums get this part: mix_block clears them next block) */
    if (T_SPREAD(t))
        mix_spread(t, b, n SM_ARG(sm));
    else {
        slicer_track(t, b, n);                          /* slicer.c (M-Vave-OP1: first, before the DRIVE) */
        if (t->p[P_ITYPE] | t->ins_run)
            track_insert(t, b, n);                      /* the DRIVE: off, nothing */
        if (eqa.run[k] | eqx.req[k])
            track_eq(t, b, 0, n);                       /* M-Vave-OP1: the EQ (flat: nothing) */
        if ((pf.mute >> k) & 1u)
            perf_mute(k, b, n);                         /* perform.c: a black key in the FX layer */
    }
    if (!T_SPREAD(t)) {                                 /* (the ramps' values read after the calls: none is held over
                                                         * them; the loop 53 -> 68 instructions a sample with the six
                                                         * gains gliding, target_budget.py mix_part) */
        mixv_t v;
        int32_t il, igl, igr, ic, id, ir, vl, vgl, vgr, vc, vd, vr, xmax, pk = t->peak;
        mix_values(t, &v);                              /* the gains glide to the values (mixg_t: GL_LVL, GL_PAN, GL_SEND) */
        xmax = mix_xmax(g, &v);                         /* sends: loud chords at a high LEVEL */
        il = gl_step(&g->lvl, v.lvl, GL_LVL), vl = g->lvl;
        igl = gl_step(&g->gl, v.gl, GL_PAN), vgl = g->gl;
        igr = gl_step(&g->gr, v.gr, GL_PAN), vgr = g->gr;
        ic = gl_step(&g->c, v.c, GL_SEND), vc = g->c;
        id = gl_step(&g->d, v.d, GL_SEND), vd = g->d;
        ir = gl_step(&g->r, v.r, GL_SEND), vr = g->r;
        g->gld = g->grd = 0;                            /* (no SPREAD: its side pair from 0 when it comes) */
        for (i = 0; i < n; i++) {
            int32_t lvl = (vl += il) >> GL_SH, c = (vc += ic) >> GL_SH, d = (vd += id) >> GL_SH, r = (vr += ir) >> GL_SH;
            int32_t x = ((b[i] >> 2) * lvl) >> 10, a = x < 0 ? -x : x;   /* pre-shift: 8 loud voices */
            int32_t xs = clamp(x, -xmax, xmax);         /* sends: mulq15 would overflow */
            if (a > pk)
                pk = a;
            if (c)
                SM(c)[i] += mulq15(xs, c);
            if (d)
                SM(d)[i] += mulq15(xs, d);
            if (r)
                SM(v)[i] += mulq15(xs, r);
            SM(l)[i] += (x * ((vgl += igl) >> GL_SH)) >> 12;
            SM(r)[i] += (x * ((vgr += igr) >> GL_SH)) >> 12;
        }
        g->lvl = vl, g->gl = vgl, g->gr = vgr, g->c = vc, g->d = vd, g->r = vr;
        g->dlvl = il;
        t->peak = pk;
    }
    if (t->p[P_SHIM] | g->sh)                           /* (the send glides down to 0 before it stops) */
        shimmer_send(t, b, n SM_ARG(sm));
    if (pf.thr)
        perf_throw(t, b, SM(d), SM(v), n);              /* perform.c: REV / ECHO THROW (1.5.1), the sends towards full */
    if (MOD(t).on)
        mod_end(t);                                     /* the stored values back */
}

/* the HOME oscilloscope (ui_graph.c graph_scope): every other sample of the left channel. MENU > DISPLAY > SCOPE (1.2,
 * Discussion #165): OUT (0, the default) what goes out, after MASTER (audio.c audio_block, before the click); MIX the
 * mix before MASTER (and before the FX layer, SPEAKER EQ and the limiter), at the level MASTER at its top gives, so its
 * size does not follow the volume. The click is in neither */
#define SCOPE_N 512u
static int16_t scope_buf[SCOPE_N];
static uint32_t scope_w;
static volatile uint8_t scope_mix;
static __attribute__((noinline)) void scope_take_mix(uint32_t n)
{
    uint32_t i;
    for (i = 1; i < n; i += 2u)                         /* (((x >> 2) * MASTER_FULL) >> 10 is x) */
        scope_buf[scope_w++ & (SCOPE_N - 1u)] = (int16_t)clamp(mix_l[i] + wet[i], -32767, 32767);
}

#include "dyn.c"                                     /* M-Vave-OP1: HOME > MASTER, the compressor (master_block) */

/* the master with the FX layer's effects before it (perform.c): the buses' returns in the mix (wet 0 after), the layer
 * on the sum at the full level, then master_block. (M-Vave-OP1: the layer took the sum after MASTER until HOME >
 * MASTER put the knob at the end) */
static __attribute__((noinline)) void perf_master(int32_t *out, uint32_t n)
{
    uint32_t i;
    for (i = 0; i < n; i++) {
        mix_l[i] = (mix_l[i] + wet[i]) & ~3;            /* (dyn.c master_block says why ~3) */
        mix_r[i] = (mix_r[i] + wet[i]) & ~3;
        wet[i] = 0;
    }
    perf_block(mix_l, mix_r, n);
    master_block(out, n, ~0);
}

/* ---- the second core (docs/DUALCORE_PLAN.md; after Felucca 1.6.1 and Jangada, github.com/zednaked/jangada, GPL-3.0)
 * renders some of the parts of each block into its own sums (mx[1]) while this core renders the others; then this core
 * adds them in and goes on (the LFOs' blocks, the FX layer, the chain, the master) as with one core. The sums are
 * integers, so the order they add up in changes nothing: the output is bit for bit one core's. A part's render touches
 * its own state only (its track_t with its SPREAD, ENV SYNC and LFO phase, its voices, its matrix: mod.c MOD, its SPREAD
 * buffer, its engine's memory, its SLICER, DRIVE and EQ; the engines' scratch is on the stack) and what nobody writes
 * meanwhile (song, the settings, the tables, the FX layer's values of this block); what the parts share is done before
 * the split (events_block: the notes, voice stealing; perf_begin) or after it (the LFOs' S&H draw from the shared
 * generator, part by part: voice.c track_lfo_end; shim_live). tests/dualcore_test.c checks it, under ThreadSanitizer
 * too. Without a second core (the host, the browser, until it is started, one that stopped answering) C1_ON() is 0 and
 * this core renders them all */
#if FELUCCA_CPU2
#ifndef C1_RUN
#define C1_ON() 0                                       /* a second core is answering */
#define C1_RUN(fn, arg) 0                               /* hand it fn(arg): 1 = taken */
#define C1_WAIT() 0                                     /* wait for it: 0 = done, else it stopped (its parts not done) */
#endif
#ifndef C1_SPLIT
#define C1_SPLIT() mix_split()
#endif
#ifndef C1_FPU
#define C1_FPU() 1                                      /* the second core's FPU is right (the unit: checked at its start,
                                                         * cpu2.c; the host: plain float either way) */
#endif
static uint32_t c1_blocks;                              /* blocks the second core took parts of (console, INFO) */

/* ---- a part's voices on both cores (the audio plan's 2.8b, docs/DUALCORE_PLAN.md step 7): a single part with eight
 * expensive voices is the case the split by parts cannot help (the run of 2026-12-12: 8 HRMNC AIR PAD voices 156 % of
 * a half, the second core at 0 %). So a block's job may carry, besides whole parts, the voices of a mask of one part:
 * the second core renders them into its b (c1_voices, after its whole parts, which use b as scratch), this core renders
 * the part's other voices into its own b, waits, adds the two (integer sums: the same bits as one core's, whatever the
 * order) and goes on with the part once (SPREAD's sum, the engine's post, DRIVE, EQ, the sends: mix_part). What the
 * two halves share is read only: the part's terms of the block (voice.c vblk, written by the prelude on this core
 * before the job is handed over, protocol step 1 of hal/fm1_cpu1.h), its values (mod_begin before the job, mod_end
 * after), the tables; each voice writes its own state and the core's scratch (vmod_t.sc: plaits_voice.c PLV). Only
 * engines whose voices touch nothing of the part's may split (engine_t.vsplit: WSHAPE, HRMNC), never a SPREAD part
 * (its left voices share a buffer), and only with the second core's FPU right (C1_FPU). The job's argument: the parts'
 * mask (bits 0..3), n (8..13), the split part (14..15), its voices for the second core (16..23) and the hall kernels
 * it has (24..25: hall_job, after its parts); the mailbox's protocol is as it was, one job a block */
#define C1_ARG(m, n, k, vm) ((m) | (n) << 8 | (k) << 14 | (vm) << 16)
static void c1_voices(uint32_t k, uint32_t vm, uint32_t n)   /* on the second core: the voices vm of part k into mx[1].b */
{
    mx[1].vnr = (uint8_t)track_render_voices(&trk[k], mx[1].b, n, vm, 1);
}
static void c1_parts(uint32_t arg)                      /* arg: C1_ARG */
{
    uint32_t i, n = arg >> 8 & 63u, vm = arg >> 16 & 255u;
    mixsum_t *sm = &mx[1];
    for (i = 0; i < n; i++)
        sm->l[i] = sm->r[i] = sm->c[i] = sm->d[i] = sm->v[i] = sm->sh[i] = 0;
    for (i = 0; i < NPART; i++)
        if (arg >> i & 1u)
            AP_PART(ap_part_c1[i], mix_part(&trk[i], n, sm, 0));
    if (vm)
        AP_PART(ap_part_c1[arg >> 14 & 3u], c1_voices(arg >> 14 & 3u, vm, n));
    if (arg >> 24)
        hall_job(arg >> 24, n);                         /* (its ticks: ap_hall) */
}
/* this core, the split part's own voices rendered into b: the second core's added in (its ticks waited for go to the
 * wait, not the part: ap_vwait, mix_parts2); returns the voices it rendered. It stopped answering: its voices here */
static uint32_t ap_vwait;
static __attribute__((noinline)) uint32_t c1_voices_join(track_t *t, int32_t *b, uint32_t n, uint32_t vm)
{
    uint32_t i, t0 = AP_TICKS();
    if (C1_WAIT())
        c1_voices(trk_index(t) % NPART, vm, n);
    ap_vwait = AP_TICKS() - t0;
    for (i = 0; i < n; i++)
        b[i] += mx[1].b[i];
    return mx[1].vnr;
}
/* whether part k's voices may go to both cores this block (the engine, SPREAD, the FPU) */
static uint32_t mix_vsplit_ok(uint32_t k)
{
    const track_t *t = &trk[k];
    return ENGINES[t->engine]->vsplit && C1_FPU() &&
           !(t->p[P_SPRD] > 0 && (trk_vmode(t) == V_POLY || trk_vmode(t) == V_UNISON));
}

/* the parts that compute on the FPU: the Plaits engines and ACID (ENGINES[] 17..22, core.h FM1_FPU) and a part whose
 * EQ runs (eq.c). Nobody had run the second core's FPU on an FM-1 before: until it has given the right results at its
 * start (C1_FPU), these stay on this core */
static __attribute__((noinline)) uint32_t mix_fpu_parts(void)
{
    uint32_t i, m = 0;
    for (i = 0; i < NPART; i++)
        if (eng_idx(trk[i].engine) >= 17u || (eqa.run[i] | eqa.live[i] | eqx.req[i]))
            m |= 1u << i;
    return m;
}
/* a part's cost for the split, in TIMER4 ticks (24 a us; a block is 17 415): the ticks its render took last block on
 * whichever core had it (aprof.c ap_part_last), or, where that measured nothing of what it will cost now (nothing
 * yet: the host, the first block; a part silent last block whose voices started this block, so the measure is a
 * cleared buffer and the LFO tick), the estimate: its voices now x ENG_VCOST, 5/2 ticks a unit (a WSHAPE voice 450 =
 * 1 125 ticks, 6.5 % of a block, the first run's 6.3 %), and 150 for the DRIVE, EQ and sends while it sounds or its
 * tail runs. The voices are counted after events_block (the chord struck this block is in the count) */
static uint32_t part_ticks(uint32_t k, uint32_t *nv)   /* *nv: its voices sounding */
{
    const track_t *t = &trk[k];
    uint32_t c = ap_part_last(k), n = 0, i;
    for (i = 0; i < NVOICE; i++)
        n += t->v[i].active;
    *nv = n;
    if (c && (t->nr || !n))
        return c;
    return n * ENG_VCOST[eng_idx(t->engine)] * 5u / 2u + (n || t->tail ? 150u : 0u);
}
/* Which parts go to the second core: minimize the longer of the two concurrent renders. Events run before the job,
 * and FX, master and out after its join. Their time is the same for every split. A split must save more than its
 * hand-over (C1_HAND: mailbox and join, ~4 us), so subtract that cost once from the local-only render's time. Then
 * try moving voices of the dearest splittable part at its cost per voice, against every mask of the other parts.
 * The second core's hall kernels (c1_fix: each one's ticks the last time it ran, on either core: hall_job; 0 on the
 * host, which has no timer) are its load before any part; with them handed over a split need not save the hand-over.
 * Returns C1_ARG without n (the parts' mask, the split part, and its first v sounding voices for the second core). */
#define C1_HAND 100u
static uint32_t c1_fix;
static uint32_t mix_split(void)
{
    uint32_t m, i, best = 0, all, lo, keep = C1_FPU() ? 0u : mix_fpu_parts();
    uint32_t nv[NPART], k = NPART, ck = 0, bv = 0, vm = 0;
    uint32_t a[1u << NPART];                            /* every set's cost: a[m] = a[m less its top part] + that part's
                                                         * (15 adds; before, the four parts tested and summed for each of
                                                         * the 14 masks a block) */
    a[0] = 0;
    for (i = 0; i < NPART; i++) {
        uint32_t c = part_ticks(i, &nv[i]);
        for (m = 0; m < 1u << i; m++)
            a[m | 1u << i] = a[m] + c;
        if (c > ck && nv[i] >= 2u && !(keep >> i & 1u) && mix_vsplit_ok(i)) {
            ck = c;
            k = i;
        }
    }
    all = a[(1u << NPART) - 1u];
    if (!c1_fix && all <= C1_HAND)
        return 0;
    lo = !c1_fix ? all - C1_HAND : all > c1_fix ? all : c1_fix;   /* (kernels handed over: the hand-over is paid) */
    for (m = 1; m < 1u << NPART; m++) {
        uint32_t w0, w;
        if (m & keep)
            continue;
        w0 = all - a[m];
        w = a[m] + c1_fix;
        w = w0 > w ? w0 : w;                            /* the longer of the two renders */
        if (w < lo) {
            lo = w;
            best = m;
        }
    }
    if (k < NPART) {
        uint32_t cv = ck / nv[k], v;                    /* a voice's ticks (the one divide a block) */
        for (m = 0; m < 1u << NPART; m++) {
            uint32_t c0, c1;
            if ((m & keep) || (m >> k & 1u))
                continue;
            c0 = all - a[m];                            /* this core with the split part whole .. */
            c1 = a[m] + c1_fix;
            for (v = 1; v < nv[k]; v++) {               /* .. v of its voices moved over, while the busier core falls */
                uint32_t w0 = c0 - v * cv, w1 = c1 + v * cv, w = w0 > w1 ? w0 : w1;
                if (w >= lo && w1 >= w0)
                    break;
                if (w < lo) {
                    lo = w;
                    best = m;
                    bv = v;
                }
            }
        }
        if (bv) {
            for (i = 0; i < NVOICE && bv; i++)
                if (trk[k].v[i].active) {
                    vm |= 1u << i;
                    bv--;
                }
            return best | k << 14 | vm << 16;
        }
    }
    return best;
}

/* the second core's sums into this core's (and the parts' SHIMMER flags into shim_live) */
static __attribute__((noinline)) void c1_add(uint32_t n)
{
    const mixsum_t *sm = &mx[1];
    uint32_t i;
    mix_used = 1;
    for (i = 0; i < n; i++) {
        mix_l[i] += sm->l[i];
        mix_r[i] += sm->r[i];
        send_c[i] += sm->c[i];
        send_d[i] += sm->d[i];
        send_r[i] += sm->v[i];
        send_sh[i] += sm->sh[i];
    }
}

/* the parts of a block: those of the split (mix_split) on the second core, the others here, then its sums added; a
 * split part's voices on both (c1_voices): its prelude before the job, the part itself last here, its join inside
 * mix_part (the second core's whole parts are done by then too: one job) */
static __attribute__((noinline)) void mix_parts2(uint32_t n)
{
    uint32_t i, hf = C1_FPU() ? hj_c1 : 0u, d, m, k, vm, vx = 0;
    c1_fix = 0;
    for (i = 0; i < 2u; i++)
        if (hf >> i & 1u)
            c1_fix += ap_hall[i];
    d = C1_SPLIT(), m = d & ((1u << NPART) - 1u), k = d >> 14 & 3u, vm = d >> 16 & 255u;
    if (vm && !(m >> k & 1u) && mix_vsplit_ok(k)) {
        mix_part_begin(&trk[k]);                        /* (protocol step 1: the job reads what it wrote) */
        vx = 0x100u;
    } else
        vm = 0;
    if ((m | vm | hf) && !C1_RUN(c1_parts, C1_ARG(m, n, k, vm) | hf << 24))
        m = vm = hf = 0;
    c1_blocks += (m | vm | hf) != 0;
    vx |= vm;
    for (i = 0; i < NPART; i++)
        if (!(m >> i & 1u) && !(vx && i == k))
            AP_PART(ap_part_c0[i], mix_part(&trk[i], n, &mx[0], 0));
    if (vx) {                                           /* the split part last (its join waits for the whole job) */
        ap_vwait = 0;
        AP_PART(ap_part_c0[k], mix_part(&trk[k], n, &mx[0], vx));
        ap_part_c0[k] -= ap_vwait;
        ap.half[AP_WAIT] += ap_vwait;
        ap.t += ap_vwait;                               /* (not the parts' stage) */
        if (vm) {                                       /* the part's ticks: both cores' (the next split's measure of
                                                         * the whole part); the second core's share into its load */
            ap_part_c0[k] += ap_part_c1[k];
            ap.c1_half += ap_part_c1[k];
        }
    }
    if (m | hf) {
        AP_MARK(AP_PARTS);
        if (C1_WAIT()) {                                /* it stopped answering (held from now on): its parts here, and
                                                         * its kernels (again, if it was in them: one block's sound) */
            AP_MARK(AP_WAIT);
            c1_parts(C1_ARG(m, n, 0u, 0u) | hf << 24);
        } else
            AP_MARK(AP_WAIT);
        if (m)
            c1_add(n);
        if (hf) {
            hj_done = (uint8_t)hf;
            ap.c1_half += c1_fix;                       /* (its load: INFO's CPU row, cpu2_pct; voice.c voice_c1_q4) */
            ap.hall_half += c1_fix;
        }
    }
    ap_parts_done(m);
}

/* after the parts, on this core: what they share (the LFOs' S&H from the shared generator, part by part as one core
 * draws it: voice.c; shim_live, from the sums' flags) */
static __attribute__((noinline)) void mix_parts_end(void)
{
    uint32_t i;
    for (i = 0; i < NPART; i++)
        track_lfo_end(&trk[i]);
    if (mx[0].shl | mx[1].shl) {                        /* a part fed the SHIMMER (shimmer_send) */
        shim_live = 1;
        mx[0].shl = mx[1].shl = 0;
    }
}
#endif

/* M-Vave-OP1: the sums are cleared at a block's start only when the block before wrote them (mix_dirty: a part took
 * its mixing path on either core (mixsum_t.used, c1_add), the FX layer was at work, the CHORUS gave something, the
 * SHIMMER was live, HALL or the CLOUD had a side), else they are the zeros they were left: 224 stores a silent block.
 * 0 at boot: the pool's and .bss's zeros */
static __attribute__((noinline)) void cho_stage(uint32_t n)   /* mix_block: the CHORUS on the sends, or its sleep (cho_sleep) */
{
    if (idl.cho_nz || idl_any32(send_c, n))
        cho_bus(send_c, n);
    else
        cho_sleep(n);
}
static uint8_t mix_dirty;
static __attribute__((noinline)) void mix_clear(uint32_t n)
{
    uint32_t i;
    if (!mix_dirty)
        return;
    for (i = 0; i < n; i++)
        send_c[i] = send_d[i] = send_r[i] = send_sh[i] = shim_wet[i] = mix_l[i] = mix_r[i] = 0;
}
static void mix_block(int32_t *out, uint32_t n)
{
    uint32_t i;
    int perf;
    AP_BEGIN();
    mix_clear(n);
    events_block(n);
    perf = perf_begin(n);                               /* the FX hold layer at work (perform.c) */
    AP_MARK(AP_EV);
    hall_due();
#if FELUCCA_CPU2
    if (C1_ON())
        mix_parts2(n);
    else
#endif
    {
        for (i = 0; i < NPART; i++) {
            AP_PART(ap_part_c0[i], mix_part(&trk[i], n SM_ARG(&mx[0]) VX_ARG(0)));
#ifdef FX_PART_TAP
            FX_PART_TAP(i, n);                          /* (M-Vave-OP1, web/bounce: each part's share of mix_l / mix_r;
                                                         * one core) */
#endif
        }
        ap_parts_done(0);
    }
    AP_MARK(AP_PARTS);
#if FELUCCA_CPU2
    mix_parts_end();
#endif
    if (perf)
        perf_pre(mix_l, mix_r, send_d, send_r, n);
    cho_stage(n);                                       /* the buses: CHORUS, SHIMMER, DELAY, then the REVERB (it takes
                                                         * MIX 2's feeds of the three) */
    shimmer_bus(n);
    fx_buses(send_d, send_r, wet, n);
    hj_due = 0;                                         /* (a test calling a bus alone: the kernels in place) */
    if (cho_on)
        cho_side_mix(n);                                /* CHORUS: stereo */
    if (hl.side)
        rev_side_mix(mix_l, mix_r, n);                  /* HALL: stereo */
    if (shim_live) shimmer_return(n);
    if (scope_mix)
        scope_take_mix(n);
    mix_dirty = (uint8_t)(mix_used | (perf != 0) | cho_on | shim_live | hl.side);
    mix_used = 0;
    AP_MARK(AP_FX);
    if (perf) {
        perf_master(out, n);
#ifdef FX_MIX_TAP
        FX_MIX_TAP(out, n, 1);                          /* (web/bounce: the master as USB audio has it; mix_l / mix_r
                                                         * what went into master_out, the buses and the layer in it) */
#endif
        AP_MARK(AP_MASTER);
        return;
    }
    master_block(out, n, ~3);
#ifdef FX_MIX_TAP
    FX_MIX_TAP(out, n, 0);                              /* (mix_l / mix_r the parts', the HALL's side; wet the buses') */
#endif
    AP_MARK(AP_MASTER);
}
