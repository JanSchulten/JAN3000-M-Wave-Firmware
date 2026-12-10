/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
/* M-Vave-OP1 (the audio plan, Phase 1.3): what the DAC gets never leaves its word. The chain of bounds, written out:
 *   the master (fx.c master_lim) ends in the soft clip, whose table ends at TANH_Q15[256] = 31588; MASTER (<= 4096,
 *   Q12) and USB LEVEL FIXED (usb_fixed_dac, the same factor) only scale that down; the click (click.c click_render)
 *   adds its tone and clamps to +-32767; SYNC OUT PO (po_render) puts PO_HIGH (65535) or -PO_IDLE on the left and the
 *   mono mix on the right; audio.c's OUT_SHIFT (x 128) then fits all of it in the 24-bit word (its static assert
 *   covers PO_HIGH); the HOME scope takes the left channel as int16_t before the click, so nothing is cut there.
 *   The master's own input is bounded too: master_lim takes |l| >> 4 times a Q15 gain, which fits while
 *   |mix_l + wet| <= 2^20 (32 times full scale).
 * This test drives the whole of it as hard as the unit can be asked to (4 parts of held chords at LEVEL 110 through
 * DRIVE, every send up, the HALL at its largest, the compressor at COMP 100 with GAIN +12 dB and LIMIT at its top,
 * BASS+, MASTER at its top, the metronome's downbeat on every block at HIGH, PO on, USB LEVEL FIXED, the FX layer's
 * DUCK and TAPE) and checks every sample of every stage against those bounds; then it feeds the master extremes no
 * mix can reach (+-2^20 on every sample, the compressor on and off) and checks the same. The suite also runs it under
 * UBSan (run_tests.sh): a product that wraps on the way is a finding there, not a clamp's job. No clamp was added to
 * the ISR for this: each bound is in the code already; this is the proof that they chain */
#include <stdint.h>
#define FX_MIX_TAP(o, n, p) mix_tap((o), (n))        /* fx.c mix_block: the master's output and input (below) */
static void mix_tap(const int32_t *out, uint32_t n);
#define main hostsim_main
#include "hostsim.c"
#undef main
#undef FELUCCA_UAC
#define FELUCCA_UAC 1                                  /* audio.c taps USB audio: here into tap_blk (usb.c's own off) */

#define FM1_AUDIO_HALF 0x80u
#define FM1_TICKS_PER_US 1u
static volatile uint32_t t5_nested_ticks;
static uint32_t fm1_ticks(void) { return 0; }
static uint8_t fm1_audio_pending(void) { return FM1_AUDIO_HALF; }
static void fm1_audio_ack_aux(uint8_t p) { (void)p; }
static uint32_t fm1_audio_free_half(void) { return 0; }
static void fm1_audio_ack_half(void) {}
static void fm1_audio_init(int32_t *b, uint32_t n, void (*isr)(void), uint32_t p)
{ (void)b; (void)n; (void)isr; (void)p; }
void isr_alnk0(void) {}
static int32_t tap_blk[2 * CTL];
static void uac_tap(const int32_t *out, uint32_t n) { memcpy(tap_blk, out, 8u * n); }
static void uac_render_start(void) {}
#include "../firmware/src/audio.c"

static int bad;
static void check(const char *what, int ok)
{
    printf("dac: %-100s %s\n", what, ok ? "ok" : "FAIL");
    bad += !ok;
}
static int32_t iabs(int32_t x) { return x < 0 ? -x : x; }

/* the master's stage, from fx.c's tap: what master_block wrote (before USB LEVEL FIXED, the click and PO) and what it
 * was given (mix_l + wet is its input on both of mix_block's paths: perf_master folds wet into mix_l and zeroes it) */
static int32_t pk_master, pk_master_in;
static void mix_tap(const int32_t *out, uint32_t n)
{
    uint32_t i;
    for (i = 0; i < n; i++) {
        pk_master = iabs(out[2u * i]) > pk_master ? iabs(out[2u * i]) : pk_master;
        pk_master = iabs(out[2u * i + 1u]) > pk_master ? iabs(out[2u * i + 1u]) : pk_master;
        pk_master_in = iabs(mix_l[i] + wet[i]) > pk_master_in ? iabs(mix_l[i] + wet[i]) : pk_master_in;
        pk_master_in = iabs(mix_r[i] + wet[i]) > pk_master_in ? iabs(mix_r[i] + wet[i]) : pk_master_in;
    }
}

static const uint8_t CHORD[4] = {36, 43, 48, 55};
static void scene(uint32_t click, uint32_t po, uint32_t usb_fixed, uint32_t mix_scope)
{
    uint32_t p, b, i;
    static const uint8_t ENG[4] = {ENGI_SWARM, 0u, ENGI_FM6, ENGI_WTABLE};   /* (0: ANALOG, engines.c) */
    memset(trk, 0, sizeof trk);
    memset(&song, 0, sizeof song);
    memset(&chain, 0, sizeof chain);
    host_tracks_init();
    for (p = 0; p < NPART; p++) {
        track_t *t = &trk[p];
        host_preset(t, ENG[p], 0);
        t->p[P_VOICE] = V_POLY;
        t->p[P_SUS] = 127;
        t->p[P_LEVEL] = 110;
        t->p[P_ITYPE] = IT_FUZZ;                        /* the DRIVE, at its most */
        t->p[P_IA] = 127;
        t->p[P_IMIX] = 100;
        t->p[P_CHOR] = 100;
        t->p[P_DLY] = 100;
        t->p[P_REV] = 100;
        t->p[P_SHIM] = 100;
        for (b = 0; b < EQ_NB; b++)                     /* every EQ band up: +12 dB bells */
            eq_set[p][b] = (eq_band_t){(int16_t)(20 + 30 * b), 12, EQT_BELL, 3};
    }
    song.g[G_BPM] = 150;
    song.g[G_RTYPE] = 2;                                /* HALL, at its largest */
    song.g[G_RSIZE] = 127;
    song.g[G_RDAMP] = 10;
    song.g[G_CDEPTH] = 127;
    song.g[G_DFDBK] = 80;
    song.g[G_DMIX] = 100;
    song.master_q12 = MASTER_FULL;
    dyn_set[DYN_COMP] = 100; dyn_set[DYN_REL] = 30; dyn_set[DYN_LIM] = DYN_NLIM - 1; dyn_set[DYN_GAIN] = DYN_GMAX;
    dyn_poll();
    eq_poll();
    fx_lowcut = 2;                                      /* BASS+: the speaker's harmonics on top */
    fx_usb_fixed = (uint8_t)usb_fixed;
    click_lvl = 2;
    click_mode = CLICK_ON;
    po_sync = (uint8_t)po;
    po_req = 0; po_left = 0;
    scope_mix = (uint8_t)mix_scope;
    scope_w = 0;
    memset(scope_buf, 0, sizeof scope_buf);
    lim_env = LIM_T; dc_l = dc_r = dce_l = dce_r = 0;
    memset(&clk, 0, sizeof clk);
    click_req = 0;
    transport_req = 1;
    perf_start();
    (void)click;
    for (p = 0; p < NPART; p++)
        for (i = 0; i < 4u; i++)
            trk_note_on(&trk[p], (uint32_t)(CHORD[i] + 12u * (p & 1u)), 127);
    pk_master = pk_master_in = 0;
}

#define NB 4000u                                        /* blocks a scene runs: 2.9 s */
static int32_t dac_l[NB * CTL], dac_r[NB * CTL];        /* the 24-bit words */

static void run_scene(uint32_t click, uint32_t po, uint32_t usb_fixed, uint32_t mix_scope)
{
    int32_t out[2 * CTL];
    uint32_t b, i, ms;
    scene(click, po, usb_fixed, mix_scope);
    for (b = 0; b < NB; b++) {
        ms = b * CTL / (FS / 1000u);
        if (ms == 300u) perf_press(PF_TAPE, 1);
        if (ms == 1500u) { perf_press(PF_TAPE, 0); perf_press(PF_DUCK, 1); }
        if (ms == 2200u) perf_press(PF_DUCK, 0);
        if (click)
            click_req = 2;                              /* the downbeat, again on every block: the tone at its loudest */
        audio_block(out, CTL);
        for (i = 0; i < CTL; i++) {
            dac_l[b * CTL + i] = out[2u * i];
            dac_r[b * CTL + i] = out[2u * i + 1u];
        }
    }
}

static void full_drive(void)
{
    uint32_t i, hit = 0;
    int32_t pk24 = 0, pkq = 0, pk_usb = 0;
    int ok;
    /* 1: the scene alone (no click, no PO): the master's ceiling, the DAC's, the scope's copy */
    run_scene(0, 0, 0, 0);
    for (i = 0; i < NB * CTL; i++) {
        int32_t l = dac_l[i], r = dac_r[i];
        pk24 = iabs(l) > pk24 ? iabs(l) : pk24;
        pk24 = iabs(r) > pk24 ? iabs(r) : pk24;
        pkq = iabs(l) / (1 << OUT_SHIFT) > pkq ? iabs(l) / (1 << OUT_SHIFT) : pkq;
    }
    printf("dac: the scene: the master's input peaks at %d (the limiter takes up to %d), its output at %d (the limiter "
           "holds %d at LIMIT's top, through the soft clip %d; the clip's own top %d), the DAC's word at %d\n",
           pk_master_in, 1 << 20, pk_master, lim_t, softclip(lim_t), TANH_Q15[256], pk24);
    check("the scene drives the master onto its limiter (its output at least the threshold through the soft clip)",
          pk_master >= softclip(lim_t));
    check("the master's input stays in the limiter's domain, with 2x to spare (|mix + wet| <= 2^19)",
          pk_master_in <= (1 << 19));
    check("the master's output never passes the soft clip's top (31588), on either channel", pk_master <= TANH_Q15[256]);
    check("the DAC's words: every sample a multiple of 128 within +-31588 x 128 (-6 dBFS of the 24-bit word)",
          pk24 <= TANH_Q15[256] * (1 << OUT_SHIFT) && pkq <= TANH_Q15[256]);
    for (i = 0; i < NB * CTL; i++)
        if (dac_l[i] % (1 << OUT_SHIFT) || dac_r[i] % (1 << OUT_SHIFT)) break;
    check("  (and nothing below the shift: 24-bit words with 7 zero bits, the DAC's Q15 intact)", i == NB * CTL);
    {                                                  /* the scope's copy: the left channel, every other sample, exact */
        uint32_t w = scope_w, k, same = 1;
        for (k = 0; k < SCOPE_N; k++) {                 /* the last SCOPE_N entries: frame 2 j + 1 of the run */
            uint32_t e = w - SCOPE_N + k, frame = 2u * e + 1u;
            same &= scope_buf[e & (SCOPE_N - 1u)] == dac_l[frame] / (1 << OUT_SHIFT);
        }
        check("SCOPE OUT holds the DAC's left channel sample for sample (int16_t loses nothing at the ceiling)",
              same && w == NB * CTL / 2u);
    }
    /* 2: the click on top, at HIGH, its downbeat on every block */
    run_scene(1, 0, 0, 0);
    pk24 = 0;
    for (i = 0; i < NB * CTL; i++) {
        int32_t l = dac_l[i] / (1 << OUT_SHIFT), r = dac_r[i] / (1 << OUT_SHIFT);
        pk24 = iabs(l) > pk24 ? iabs(l) : pk24;
        pk24 = iabs(r) > pk24 ? iabs(r) : pk24;
        hit += iabs(l) == 32767 || iabs(r) == 32767;
    }
    printf("dac: with the click: the DAC's Q15 peaks at %d, %u samples on the clamp\n", pk24, hit);
    check("the click on the full mix: every sample within +-32767 (click_render's clamp), and the clamp is what holds it "
          "(samples on it)", pk24 <= 32767 && hit > 0u);
    /* 3: PO on top of that: the left the pulse or the idle level, the right the mono mix */
    run_scene(1, 1, 0, 0);
    ok = 1;
    for (i = 0; i < NB * CTL; i++) {
        int32_t l = dac_l[i], r = dac_r[i];
        ok &= (l == PO_HIGH * (1 << OUT_SHIFT) || l == -PO_IDLE * (1 << OUT_SHIFT)) && l <= 0x7FFFFF && l >= -0x800000;
        ok &= iabs(r) <= 32767 * (1 << OUT_SHIFT);
    }
    check("SYNC OUT PO with the click: the left PO_HIGH or -PO_IDLE (both within the 24-bit word), the right within "
          "+-32767", ok);
    run_scene(1, 2, 0, 0);
    ok = 1;
    for (i = 0; i < NB * CTL; i++) {
        int32_t l = dac_l[i], r = dac_r[i];
        ok &= (l == -PO_HIGH * (1 << OUT_SHIFT) || l == PO_IDLE * (1 << OUT_SHIFT)) && l <= 0x7FFFFF && l >= -0x800000;
        ok &= iabs(r) <= 32767 * (1 << OUT_SHIFT);
    }
    check("  PO INV: the same upside down", ok);
    /* 4: USB LEVEL FIXED: the DAC takes MASTER after the tap; at MASTER's top it is the tap itself */
    run_scene(0, 0, 1, 1);
    pk24 = 0; ok = 1;
    for (i = 0; i < NB * CTL; i++) {
        pk24 = iabs(dac_l[i]) > pk24 ? iabs(dac_l[i]) : pk24;
        pk24 = iabs(dac_r[i]) > pk24 ? iabs(dac_r[i]) : pk24;
    }
    for (i = 0; i < CTL; i++) {
        pk_usb = iabs(tap_blk[2u * i]) > pk_usb ? iabs(tap_blk[2u * i]) : pk_usb;
        ok &= dac_l[(NB - 1u) * CTL + i] == tap_blk[2u * i] * (1 << OUT_SHIFT);
    }
    check("USB LEVEL FIXED at MASTER's top: the DAC's word the tap x 128 (bit for bit), within -6 dBFS",
          ok && pk24 <= TANH_Q15[256] * (1 << OUT_SHIFT) && pk_usb <= TANH_Q15[256]);
    {                                                  /* SCOPE MIX: the sum before the master, clamped to int16 there */
        uint32_t k, in = 1;
        for (k = 0; k < SCOPE_N; k++)
            in &= scope_buf[k] >= -32767 && scope_buf[k] <= 32767;
        check("SCOPE MIX: its clamp (fx.c scope_take_mix) keeps every entry within +-32767", in);
    }
}

/* the master given what no mix reaches: +-2^20 on every sample (the limiter's whole domain), a square wave at its
 * top, the compressor off and on. Everything downstream is as above; here the check is the stage itself (and UBSan's,
 * in the suite: no product wraps on the way) */
static void master_extremes(void)
{
    int32_t out[2 * CTL];
    uint32_t v, i, b;
    int ok = 1;
    for (v = 0; v < 2u; v++) {
        memset(trk, 0, sizeof trk);
        memset(&song, 0, sizeof song);
        host_tracks_init();
        song.master_q12 = MASTER_FULL;
        dyn_set[DYN_COMP] = v ? 100 : 0; dyn_set[DYN_REL] = 30; dyn_set[DYN_LIM] = DYN_NLIM - 1;
        dyn_set[DYN_GAIN] = v ? DYN_GMAX : 0;
        dyn_poll();
        fx_lowcut = 2;
        lim_env = LIM_T; dc_l = dc_r = dce_l = dce_r = 0;
        for (b = 0; b < 400u; b++) {
            int32_t x = (b / 25u) & 1u ? (1 << 20) : -(1 << 20);   /* 25 blocks up, 25 down: ~27 Hz, the lowcut's worst */
            for (i = 0; i < CTL; i++) {
                mix_l[i] = x; mix_r[i] = -x; wet[i] = 0;
            }
            master_block(out, CTL, ~3);
            for (i = 0; i < 2u * CTL; i++)
                ok &= iabs(out[i]) <= TANH_Q15[256];
        }
    }
    check("the master fed +-2^20 (32 x full scale) on every sample, the compressor off and on: its output within the "
          "soft clip's top", ok);
}

int main(void)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    full_drive();
    master_extremes();
    printf(bad ? "dac: %d FAILED\n" : "dac: all passed\n", bad);
    return bad != 0;
}
