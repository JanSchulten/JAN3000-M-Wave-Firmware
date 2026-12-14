/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
/* I2S output (ALNK0 -> external codec) and the
 * audio ISR: per half buffer, blocks of CTL samples: mix_block (fx.c: events ->
 * each synth part -> dist -> level / pan -> sends -> buses -> master) -> USB audio (uac_tap) -> the metronome's
 * click (click.c, the DAC only) -> 24-bit stereo. */
/* registers: hal/fm1_audio.h */
#define HALF_WORDS (HALF_FRAMES * 2u)
#define DAC_TICKS 544u            /* TIMER4 ticks per I2S frame (24 MHz / 44,117.6 Hz) */
#define CPU_AVG (4096u / HALF_FRAMES)   /* halves the load meter averages: ~93 ms whatever the half */
#define OUT_SHIFT 7               /* Q15 -> 24-bit, -6 dBFS ceiling (M0f ran clean at -18 dBFS) */
_Static_assert(((int64_t)PO_HIGH << OUT_SHIFT) <= 0x7FFFFF && -((int64_t)PO_HIGH << OUT_SHIFT) >= -0x800000,
               "SYNC OUT PO / PO INV (click.c): the pulse, either way up, fits the 24-bit word");

static int32_t abuf[2u * HALF_WORDS] __attribute__((aligned(4)));

/* diagnostics, kept across resets and UBOOT entry: read with `fm1t memr` */
#define DBG_MAGIC 0x44424731u                       /* "DBG1" */
struct felucca_dbg {
    uint32_t magic, halves, max_us, nested, in_audio, late, timer_irqs, ui_frames;
    uint32_t last_us, cpu_q8, boots;
    uint32_t stage, page, home;           /* where the main loop is (breadcrumbs) */
    uint32_t prev_stage, prev_page, prev_home, prev_rst, prev_frames;   /* as found at boot */
} felucca_dbg __attribute__((section(".noinit")));
static volatile uint32_t audio_halves, audio_max_us;
static volatile uint32_t t5_nested_ticks;              /* TIMER4 ticks TIMER5 spent nested in this ISR (main.c) */
static uint32_t audio_cpu_rem;                         /* keep the fractional IIR step: no low-load bias */

static void audio_block(int32_t *out, uint32_t n)       /* mix (fx.c), then Q15 -> 24 bit */
{
    uint32_t i;
    mix_block(out, n);
#if FELUCCA_UAC
    uac_tap(out, n);                                    /* the USB audio input: the same master output */
#endif
    if (fx_usb_fixed)                                   /* USB LEVEL FIXED: USB took the full level, the DAC */
        usb_fixed_dac(out, n);                          /* (speaker, headphones) gets MASTER's (fx.c) */
    if (!scope_mix)                                     /* the HOME scope (SCOPE OUT): the music, before the click */
        for (i = 1; i < n; i += 2u)                     /* (MIX: fx.c mix_block took it) */
            scope_buf[scope_w++ & (SCOPE_N - 1u)] = (int16_t)out[2u * i];
    click_render(out, n);                               /* the metronome (click.c): the DAC only, not USB */
    if (po_sync)
        po_render(out, n);                              /* M-Vave-OP1: SYNC OUT PO / PO INV, left the pulses, right mono */
    for (i = 0; i < n; i++) {                           /* no clamp here, by proof (tests/dac_bounds_test.c): the master
                                                         * ends in the soft clip (|out| <= 31588), the click clamps to
                                                         * 32767, PO's pulse is the static assert above; x 128 fits */
        out[2u * i] *= 1 << OUT_SHIFT;
        out[2u * i + 1u] *= 1 << OUT_SHIFT;
    }
    AP_MARK(AP_OUT);                                    /* (aprof.c: the block's rest, after the master) */
}

/* M-Vave-OP1: a flash erase stops everything for ~45 ms (storage_hw.c st_erase: XIP stalls, the interrupts are off),
 * and the audio was cut there and came back at once: two clicks on every save made while something sounded. Now the
 * main loop asks for silence first (aud_mute 1, storage_hw.c audio_fade_out): the next half buffer fades the DAC out
 * (2.9 ms) and the ones after are silent; at the start of its next pass the main loop asks for the sound again
 * (aud_mute 0, main.c) and the next half fades it in. aud_muted is the ISR's own level, so a fade only ever starts
 * from where the output is (no race with the flag); aud_quiet counts the silent halves since (two: both halves of the
 * buffer silent, the erase may start). USB audio is not faded (an erase stalls it anyway) */
#define HALF_LOG2 7
_Static_assert((1u << HALF_LOG2) == HALF_FRAMES, "HALF_LOG2 matches HALF_FRAMES");
static volatile uint8_t aud_mute, aud_muted, aud_quiet, aud_live;
static __attribute__((noinline)) void aud_fade_half(int32_t *o)   /* audio ISR, a half of 24-bit stereo */
{
    uint32_t want = aud_mute, i;
    if (want && aud_muted) {
        for (i = 0; i < HALF_WORDS; i++)
            o[i] = 0;
        if (aud_quiet < 255u)
            aud_quiet++;
        return;
    }
    for (i = 0; i < HALF_FRAMES; i++) {                 /* (|o| < 2^23, g <= 2^7: fits) */
        int32_t g = want ? (int32_t)(HALF_FRAMES - i) : (int32_t)i;
        o[2u * i] = (o[2u * i] * g) >> HALF_LOG2;
        o[2u * i + 1u] = (o[2u * i + 1u] * g) >> HALF_LOG2;
    }
    aud_muted = (uint8_t)want;
    aud_quiet = 0;
}

/* Overload: two halves in a row above 85 % (the render plus TIMER5 nested in it), fade one voice over the
 * next block, and one more each half while it lasts. Keep each part's
 * lowest POLY note and MONO / LEGATO / UNISON lead, as the shared budget does. */
static volatile uint8_t shed_req;
static uint8_t shed_over;                              /* bit k: the half k halves ago was over 85 % */
#define SHED_TICKS ((HALF_FRAMES * 1000000u / FS) * 85u / 100u * FM1_TICKS_PER_US)   /* 85 % of a half */
static uint32_t shed_count;
#define HALF_TICKS ((HALF_FRAMES * 1000000u / FS) * FM1_TICKS_PER_US)   /* a half's ticks */

/* end of a half: all = its ticks, TIMER5 nested in it included -> the render alone in us. The deadline sees
 * both; shed after 2 overloaded halves in a row (out of line: keeps the ISR's render loops as they were) */
static __attribute__((noinline)) uint32_t shed_check(uint32_t all)
{
    shed_over = (uint8_t)(shed_over << 1 | (all > SHED_TICKS));
    if ((shed_over & 3u) == 3u)
        shed_req = 1;
    voice_load_q8 = (uint8_t)(all >= HALF_TICKS ? 255u : all * 256u / HALF_TICKS);   /* (voice.c voice_space) */
    voice_extra = 0;
    return (all - t5_nested_ticks) / FM1_TICKS_PER_US;
}

static void shed_voice(void)
{
    uint32_t p, i;
    voice_t *best = 0;
    for (p = 0; p < NPART; p++)
        for (i = 0; i < NVOICE; i++) {
            voice_t *v = &trk[p].v[i];
            if (v->active && !v->gate && v->stage != 4u && (!best || v->env < best->env))
                best = v;
        }
    if (best) {
        voice_kill(best);
        shed_count++;
        return;
    }
    for (p = 0; p < NPART; p++) {
        const track_t *t = &trk[p];
        uint32_t mode = trk_vmode(t), low = mode == V_POLY ? lowest_held(t) : 0u;
        for (i = 0; i < NVOICE; i++) {
            voice_t *v = &trk[p].v[i];
            if (v->active && v->gate && v->stage != 4u &&
                ((mode == V_POLY && i != low) || (mode != V_POLY && i > 0u))) {
                if (!best || v->age < best->age)
                    best = v;
            }
        }
    }
    if (best) {
        voice_kill(best);
        shed_count++;
    }
}

/* M-Vave-OP1: where a late half's time went (read with `memr` by build/device-test; nothing else reads it). Every half
 * puts its render alone (us, TIMER5 nested taken out) and the gap since the half before began into a histogram each.
 * The gap is the DMA's period (2 902 us) plus this start's delay less the last one's. The last 8 late halves
 * (felucca_dbg.late) keep the two, TIMER5's time nested in them (steady on the unit: 5.4 % of a half, 7.5 at most,
 * 2026-12-14), the idle time from the half before's render end to this start, and their stages (aprof.c ap.half: ev
 * parts wait fx master). A late half whose render and nested time fit the period began late: with an idle time of
 * the ISR's own tail (a few us) the half before held the start, with more something else did (TIMER5's own work at
 * its priority, a section with the interrupts off). Out of line, a few adds a half, no clock read of its own; the
 * pool's zeros at boot; 316 B (the pool and .bss keep 4 KiB spare: tools/build.py). Not static: nothing in the image
 * reads it, and as a static the compiler split it and dropped the ring */
#define HN_US (HALF_FRAMES * 1000000u / FS)
struct {
    uint32_t us[24];                   /* the render alone: bin 0 under 60 % of a half, then 2.5 % a bin, the last 115 % up */
    uint32_t gap[16];                  /* the gap less the period: 40 us a bin from -80 us (bin 0 under -40), the last
                                        * 520 us up */
    uint32_t t0, t1;                   /* the last half's start and render end (TIMER4 ticks) */
    uint32_t late;                     /* late halves noted: the ring's next is late % 8 */
    struct { uint16_t us, nest, gap, idle, st[AP_MASTER + 1u]; } ring[8];   /* (us each) */
} half_notes __attribute__((section(".pool")));
static __attribute__((noinline)) void half_note(uint32_t us, uint32_t t0, uint32_t t1, uint32_t late)
{
    uint32_t gap = (t0 - half_notes.t0) / FM1_TICKS_PER_US, idle = (t0 - half_notes.t1) / FM1_TICKS_PER_US, b, i, k;
    int32_t g = (int32_t)gap - (int32_t)HN_US + 80;
    half_notes.t0 = t0;
    half_notes.t1 = t1;
    b = us * 40u / HN_US;
    half_notes.us[b < 24u ? 0u : b - 23u > 23u ? 23u : b - 23u]++;
    b = g < 0 ? 0u : (uint32_t)g / 40u;
    half_notes.gap[b > 15u ? 15u : b]++;
    if (late) {
        k = half_notes.late++ % 8u;
        half_notes.ring[k].us = (uint16_t)us;
        half_notes.ring[k].nest = (uint16_t)(t5_nested_ticks / FM1_TICKS_PER_US);
        half_notes.ring[k].gap = (uint16_t)(gap > 65535u ? 65535u : gap);
        half_notes.ring[k].idle = (uint16_t)(idle > 65535u ? 65535u : idle);
        for (i = 0; i <= AP_MASTER; i++)
            half_notes.ring[k].st[i] = (uint16_t)(ap.half[i] / FM1_TICKS_PER_US);
    }
}

/* M-Vave-OP1: the half's interrupt is acknowledged before the render, not after it. The acknowledgement clears the
 * pending flag, whichever boundary set it: after the render it also cleared the next half's when the render ran past
 * the boundary, and that half was never rendered (2.9 ms of the buffer's old sound, the song 2.9 ms behind; 1 448 times
 * in 10 minutes of the full load, docs/MESSLAUF_1.md). Now the next one runs right after the late one, and the late one
 * still sounds whole when it ends less than 2.18 ms past the boundary (the DMA reaches its last block then; 690 us at
 * most measured). The valve: the second late half in a row acknowledges again at its end and drops the next one as
 * before, so a sustained overload cannot keep the ISR running back to back: the main loop (the watchdog's feed) gets
 * its turn. Late here is also a render of a period or more: the DMA's one bit reads unchanged after two crossings */
static uint8_t audio_late_run;

void fm1_alnk0_irq(void)                       /* via isr_alnk0 (hal/fm1_isr.S) */
{
    uint8_t p;
    uint32_t t0, t1;
    felucca_dbg.in_audio = 1;                   /* first: TIMER5 nests from here on (main.c) */
    p = fm1_audio_pending();
    t0 = fm1_ticks();
    t5_nested_ticks = 0;
    fm1_audio_ack_aux(p);
    if (p & FM1_AUDIO_HALF) {
        uint32_t half = fm1_audio_free_half(), b, us;
        int32_t *o = &abuf[half * HALF_WORDS];
        fm1_audio_ack_half();                           /* first (audio_late_run above) */
        if (shed_req) {
            shed_req = 0;
            shed_voice();
        }
#if FELUCCA_UAC
        uac_render_start();
#endif
        for (b = 0; b < HALF_FRAMES; b += CTL) {
#ifdef FM1_INPUT_LAT
            kb_out_tick = t0 + (HALF_FRAMES + b) * DAC_TICKS;   /* when this block plays (seq.c kb_lat) */
#endif
            audio_block(o + 2u * b, CTL);
        }
        if (aud_mute | aud_muted)
            aud_fade_half(o);                           /* M-Vave-OP1: a flash erase coming or just done */
        aud_live = 1;
        audio_halves++;
        t1 = fm1_ticks();                               /* the render's end (half_note's idle time) */
        us = shed_check(t1 - t0);
        if (us > audio_max_us)
            audio_max_us = us;
        {
            uint32_t load = song.cpu_q8 * (CPU_AVG - 1u) + (us * 256u) / (HALF_FRAMES * 1000000u / FS) + audio_cpu_rem;
            song.cpu_q8 = load / CPU_AVG;
            audio_cpu_rem = load % CPU_AVG;
        }
        b = fm1_audio_free_half() != half;              /* the DMA moved on while we rendered */
        felucca_dbg.late += b;
        {
            uint32_t lt = b | (t1 - t0 >= HALF_TICKS);
            if (lt && audio_late_run)
                fm1_audio_ack_half();                   /* the valve: the next one dropped */
            audio_late_run = (uint8_t)(lt && !audio_late_run);
        }
        half_note(us, t0, t1, b);                       /* (the stages before ap_half_end clears them) */
        {
            uint32_t c1 = ap_half_end();                /* the stages' ticks into the profile (aprof.c) */
            uint32_t load = c1_cpu_q8 * (CPU_AVG - 1u) + (c1 >= HALF_TICKS ? 256u : c1 * 256u / HALF_TICKS) + c1_cpu_rem;
            c1_cpu_q8 = load / CPU_AVG;
            c1_cpu_rem = load % CPU_AVG;
            load = ap.fix >= HALF_TICKS ? 1000u : ap.fix * 1000u / HALF_TICKS;   /* the chain's share, tenths of a
                                                                                  * percent (voice.c voice_over) */
            voice_fix_q4 = (uint16_t)(voice_fix_q4 - (voice_fix_q4 >> 4) + load);   /* (16 halves: 46 ms) */
            load = ap.hall >= HALF_TICKS ? 1000u : ap.hall * 1000u / HALF_TICKS;   /* the second core's hall kernels */
            voice_c1_q4 = (uint16_t)(voice_c1_q4 - (voice_c1_q4 >> 4) + load);
        }
        felucca_dbg.halves++;
        felucca_dbg.last_us = us;
        if (us > felucca_dbg.max_us)
            felucca_dbg.max_us = us;
        felucca_dbg.cpu_q8 = song.cpu_q8;
    }
    felucca_dbg.in_audio = 0;
}
extern void isr_alnk0(void);

static void audio_init(void)                   /* codec and ALNK0 bring-up (fm1_audio.h) */
{
    uint32_t i;
    for (i = 0; i < 2u * HALF_WORDS; i++)
        abuf[i] = 0;
    fm1_audio_init(abuf, HALF_WORDS, isr_alnk0, 3);
}
