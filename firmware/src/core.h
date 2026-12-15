/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
/* FELUCCA core types: tracks, voices, engines, parameters.
 * Four tracks, each a synth part: its own engine, preset, parameters, voices and 128-step (M-Vave-OP1; Felucca: 64)
 * pattern. The parts share one budget of NVOICE sounding voices (voice.c). Drums are the DRUM
 * engine (General MIDI map) on any part; the SAMPLE engine's PERC set is retired (drum_from_perc).
 * Sections: sizes, parameters, voices and engines, tracks and the song, system. */
#include <stdint.h>

/* ------------------------------------------------------------ sizes --- */
#define NVOICE 8                 /* voices per part, and the budget shared by all parts */
#define NPART 4                  /* synth parts: tracks 1..4 */
#define NTRK NPART               /* tracks (the formats and the protocol count these): every track is a part */
#define NSTEP 64                 /* steps a track (LEN 1..64; M-Vave-OP1 had 128 for a while: the pool could not hold them
                                  * with the SHIMMER bus and the grouped undo, so its formats' extra room stays empty) */
#define NSTEP_FMT 64u            /* the steps every stored format of before holds (projects, user presets' sources,
                                  * the extras' first lanes, the editor's INFO): steps 65..128 are kept in the project's
                                  * extras (opstore.c XTRA_V7), a scene's in its wide form (scene.c SCN_F_WIDE) */
#define HALF_FRAMES 128          /* I2S half buffer: 2.9 ms at 44.1 kHz (a key waits 0..1 half, then plays 1 half later) */
#ifndef FELUCCA_FM4
#define FELUCCA_FM4 0            /* the DIGITAL engine (eng_digital.c, four-operator FM): kept in the tree, not built
                                  * by default; replaced by FM6, its sounds convert (fm4_convert.c) */
#endif
#ifndef FELUCCA_CPU2
#define FELUCCA_CPU2 1           /* the second core (docs/DUALCORE_PLAN.md, after Felucca 1.6.1): 1 = the parts render
                                  * into sums of their own and share no state while they render (fx.c mix_block), so a
                                  * second core can take some of them; until it is started (plan step 4) this core renders
                                  * them all, bit for bit as before. 0 = none of it (one part's state at a time, as
                                  * before) */
#endif
#define C1_NP (FELUCCA_CPU2 ? NPART : 1)   /* the copies of the state a part's render writes that the parts shared before
                                            * the second core (mod.c's matrix, voice.c's SPREAD buffer): one each with
                                            * two cores, one for all with one */
#ifndef C1_PI
#define C1_PI(t) (trk_index(t) % C1_NP)   /* a part's copy (tests/dualcore_test.c DUALCORE_BREAK: one for all; trk_index: below) */
#endif
#define NENGINES 23u             /* .. SLICE 13, ANALOG2 14, VDRUM 15, DBOX 16, WSHAPE 17, HRMNC 18, PRTCL 19, WTABLE 20,
                                  * SWARM 21, ACID 22 (M-Vave-OP1): appended, the others keep
                                  * their numbers; a retired engine keeps its number as a reserved slot (engines.c ENG_GONE) */
#define ENGI_SLICE 13u           /* (retired, M-Vave-OP1: PHASE 2, VOICE 5, TRIO 6, SLICE 13, DBOX 16) */
#define ENGI_VDRUM 15u
#define ENGI_DBOX 16u
#define ENGI_WSHAPE 17u          /* (M-Vave-OP1: the Plaits waveshaper, PHASE's successor) */
#define ENGI_HARMON 18u          /* (M-Vave-OP1: the Plaits additive model, TRIO's successor) */
#define ENGI_PRTCL 19u           /* (M-Vave-OP1: the Plaits particle model) */
#define ENGI_WTABLE 20u          /* (M-Vave-OP1: the Plaits wavetable model, VOICE's successor) */
#define ENGI_SWARM 21u           /* (M-Vave-OP1: the Plaits swarm model, SLICE's successor) */
#define ENGI_ACID 22u            /* (M-Vave-OP1: the TB-303 bass line) */
#define NENG_RETIRED 5u
#define ENGI_DIGITAL 1u          /* reserved without FELUCCA_FM4: never selectable (eng_ok), its sounds load as FM6 */
#define NENG_SHOWN (NENGINES - !FELUCCA_FM4 - NENG_RETIRED)   /* the engines one can pick: PRESETS, the EDIT layer, the editor,
                                                * in the display order of engines.c ENGINE_ORDER */
#define UP_SLOTS 32u             /* user presets (upreset.c) */
#define NELEM(a) (sizeof(a) / sizeof((a)[0]))

/* ------------------------------------------------------- parameters --- */
enum {
    F_INT, F_PCT, F_BIPCT, F_TIME, F_LFOHZ, F_CUTOFF, F_DB, F_SEMI, F_ENUM, F_BPM, F_NOTE,
    F_ONOFF, F_OCT, F_STEPS,
    F_EQHZ, F_HDB, F_EQQ,       /* M-Vave-OP1, HOME > EQ (eq.c): a FREQ step, half dB, a Q step (no track parameter's) */
    F_DYNMS, F_LIMDB            /* .. HOME > MASTER (dyn.c): RELEASE's time, LIMIT's threshold in dBFS */
};

typedef struct {
    const char *label;
    uint8_t fmt;
    int16_t min, max, def;
    const char *const *names;   /* F_ENUM */
    const char *unit;           /* F_INT / F_ENUM optional unit */
} param_desc_t;

enum {                          /* per-track parameters */
    P_LEVEL,
    P_ATK, P_DEC, P_SUS, P_REL,
    P_ED_FLT, P_ED_PIT, P_ED_SHP, P_ED_FX,     /* P_ED_FX: unused, kept for the formats / protocol */
    P_LRATE, P_LWAVE, P_LPHASE, P_LFADE,
    P_LD_PIT, P_LD_FLT, P_LD_SHP, P_LD_AMP,
    P_AMODE, P_ARATE, P_AOCT, P_AGATE,
    P_ASWING, P_APROB, P_AHOLD, P_AORDER,
    P_ROOT, P_SCALE, P_QUANT, P_TRANS,
    P_SLEN, P_SDIV, P_SSWING, P_SGATE,
    P_DIST, P_CHOR, P_DLY, P_REV,
    P_VOICE, P_GLIDE, P_PAN, P_MUTE,
    P_GLMODE, P_PRIO, P_ALLOC, P_DETUNE,
    P_SLCR, P_SLPAT, P_SLRATE, P_SLDEPTH,      /* SLICER insert (slicer.c) */
    P_M1SRC, P_M1DST, P_M1AMT,                 /* modulation matrix (mod.c): 4 slots of SRC, DST, AMT; */
    P_M2SRC, P_M2DST, P_M2AMT,                 /* new common parameters go just before P_E0 (user presets */
    P_M3SRC, P_M3DST, P_M3AMT,                 /* and projects map by count) */
    P_M4SRC, P_M4DST, P_M4AMT,
    P_FM1_ATK, P_FM1_DEC, P_FM1_SUS, P_FM1_REL, P_FM1_LEVEL,
    P_FM2_ATK, P_FM2_DEC, P_FM2_SUS, P_FM2_REL, P_FM2_LEVEL,
    P_FM3_ATK, P_FM3_DEC, P_FM3_SUS, P_FM3_REL, P_FM3_LEVEL,
    P_FM4_ATK, P_FM4_DEC, P_FM4_SUS, P_FM4_REL, P_FM4_LEVEL,
    P_CHRD, P_VOIC,                            /* chord keys (chord.c): one key plays a chord; its voicing */
    P_LN0, P_LN1, P_LN2, P_LN3, P_LN4, P_LN5, P_LN6, P_LN7,   /* DRUM lane levels (eng_drum.c, #97): KICK .. BELL */
    P_LSYNC, P_LTRIG, P_LPOL,                  /* 1.2 (#154): LFO SYNC (OFF, a note value), TRIG (NOTE, FREE), POL (BI, UNI) */
    P_SQNT,                                    /* 1.2 (#162): QUANTIZE, the steps' recorded / nudged timing (ON: none) */
    P_SPRD,                                    /* (#148): SPREAD, the voices of a POLY / UNISON track around PAN (fx.c) */
    P_ITYPE, P_IA, P_IB, P_IC, P_IMIX,         /* 1.5 (#78, #177): the INSERT, its TYPE, three values and MIX (fx.c) */
    P_FTYPE,                                   /* 1.5 (#104): ANALOG's filter TYPE, LP (as before) / BP / HP (eng_analog.c) */
    P_ESYNC,                                   /* 1.5 (#175): ENV SYNC: ATK DEC REL as note values of the tempo (voice.c) */
    P_SHIM,                                    /* independent shared SHIMMER send (append before engine values) */
    P_ASTYLE, P_AVAR, P_J6SNAP,                /* M-Vave-OP1, ARP > J-6: the J-6's phrase, STYLE (OFF, 1..9) and
                                                * VARIATION (1..12), SNAP to the next bar's one (j6phrase.c) */
    P_E0, P_E1, P_E2, P_E3, P_E4, P_E5, P_E6, P_E7,
    P_COUNT
};

enum {                          /* global parameters */
    G_BPM, G_SWING, G_CLOCK, G_TUNE,
    G_DTIME, G_DFDBK, G_DCOLOR, G_DMIX,
    G_RSIZE, G_RDAMP, G_CRATE, G_CDEPTH,
    G_MIDI, G_SYNC, G_ROUTE, G_INFO,   /* G_ROUTE: MIDI IN, 0 CH1-4 (channels 1..4 -> parts 1..4, 5..16 ignored), 1 SEL;
                                        * 1.2: 2..4 CH5-8 CH9-12 CH13-16 (seq.c midi_base) */
    G_SLOT, G_NAME, G_LOAD, G_SAVE,
    G_ENGSEL, G_ENGGO,          /* no page: the editor switches the engine with a SET of G_ENGSEL; G_ENGGO is
                                 * unused (ids are fixed by the formats and the protocol) */
    G_CLRSEQ, G_INITSND,
    G_RTYPE,                    /* REVERB TYPE: 0 ROOM, 1 SPRING, 2 HALL (1.2, the power-on default) (fx.c). Was
                                 * G_DRCH, the GM drum part's MIDI channel (inert since 1.0, never read); projects
                                 * of formats before FUN7 load it as ROOM (project.c proj_rtype_room) */
    G_DRLVL, G_DRREV,           /* inert (label "-", on no page): the GM drum part they set is gone; kept
                                 * because the ids and G_COUNT are fixed by the formats and the protocol (only
                                 * the import of an old project reads them: proj_drums_to_part) */
    G_COUNT
};

/* stored parameters of an older layout -> today's P_* order. A store keeps np = the P_COUNT it was
 * written with; common parameters are only ever added just before P_E0, so the first np - 8 are
 * P_LEVEL.. in order and the last 8 are P_E0..P_E7; the parameters a store does not have take def[]
 * (user presets, projects of formats 1 and 2) */
static void params_by_count(int16_t *out, const int16_t *in, uint32_t np, const int16_t *def)
{
    uint32_t i, nc = np - 8u;
    for (i = 0; i < P_E0; i++)
        out[i] = i < nc ? in[i] : def[i];
    for (i = 0; i < 8u; i++)
        out[P_E0 + i] = in[nc + i];
}

/* engine indices the stores name (engines.c ENGINES[]: append-only) */
#define ENGI_PHYS 9u
#define ENGI_DRUM 10u
/* M-Vave-OP1: the engine a stored engine number plays as: a retired one's successor (engines.c ENG_GONE: PHASE 2 ->
 * WSHAPE 17, TRIO 6 -> HRMNC 18, VOICE 5 -> WTABLE 20, SLICE 13 -> SWARM 21, DBOX 16 -> DRUM), any other itself. Projects (project.c proj_retired), user
 * presets (upreset.c), the editor and every engine switch (ui.c set_engine_of) go through it; the sound loads as the
 * successor's first preset. The Plaits engines will take ANALOG's place here as they come (docs/PLAITS_PLAN.md) */
static inline int eng_retired(uint32_t e) { return e == 2u || e == 5u || e == 6u || e == ENGI_SLICE || e == ENGI_DBOX; }
static inline uint32_t eng_successor(uint32_t e)
{
    return !eng_retired(e) ? e : e == ENGI_DBOX ? ENGI_DRUM : e == 2u ? ENGI_WSHAPE : e == 6u ? ENGI_HARMON : e == 5u ? ENGI_WTABLE : ENGI_SWARM;
}
/* PHYS MODEL DRUM (MODEL 4, before 1.0) -> the DRUM engine, its E values in place: {MODEL, TUNE, TONE, DECY,
 * SNAP, ACC, KICK 0..127, PERC 0..127} -> {KIT, TUNE, TONE, DECY, SNAP, ACC, KICK 0..1, DRV 0}. 1 = it was one
 * (its engine is ENGI_DRUM now); projects (project.c) and user presets (upreset.c) */
static int drum_from_phys(uint32_t engine, int16_t *e)
{
    if (engine != ENGI_PHYS || e[0] != 4)
        return 0;
    e[0] = (int16_t)((e[7] < 0 ? 0 : e[7] > 127 ? 127 : e[7]) >> 5);   /* PERC -> KIT: STD HAND CYM H+CYM */
    e[6] = (int16_t)(e[6] >= 64);                                       /* KICK: PUNCH, ROUND */
    e[7] = 0;
    return 1;
}

/* SAMPLE SET 4 was PERC, the GM-mapped drum kit (tools/gen_samples.py); retired after 1.0.2: its index stays
 * (SET / GRAIN SRC 4 is an alias of PIANO, USR1..3 keep 5..7). A sound that selected it is the DRUM engine with
 * its default kit (eng_drum.c DRUM_PRESETS[0]: the same GM key map, so its patterns still play as drums): its E
 * values become the kit's, the rest of the sound (mix, sends, matrix, ..) stays. 1 = it was one (its engine is
 * ENGI_DRUM now); projects (project.c proj_perc), user presets (upreset.c up_migrate), factory preset 4 and
 * favourites (ui.c, settings_persist.c). Idempotent */
#define ENGI_SAMPLE 4u
#define SMP_SET_PERC 4u
#define DRUM_KIT_E {0, 64, 70, 64, 64, 100, 0, 0}   /* {KIT STD, TUNE, TONE, DECY, SNAP, ACC, KICK PUNCH, DRV} */
/* M-Vave-OP1: a new DRUM sound (power-on, the engine picked, its preset) is the 808 model kit (KIT 80, eng_drum.c DK_80);
 * old data converted as before keeps DRUM_KIT_E (STD) */
#define DRUM_808_E {4, 64, 94, 64, 100, 100, 0, 0}   /* (after 1.0: TONE 94, SNAP 100, as the kit was tuned; until
                                                    * 1.0 70 and 64) */
static int drum_from_perc(uint32_t engine, int16_t *e)
{
    static const int16_t KIT[8] = DRUM_KIT_E;
    uint32_t i;
    if (engine != ENGI_SAMPLE || e[0] != (int16_t)SMP_SET_PERC)
        return 0;
    for (i = 0; i < 8u; i++)
        e[i] = KIT[i];
    return 1;
}

/* ------------------------------------------------- voices, engines --- */
enum { V_POLY, V_MONO, V_LEGATO, V_UNISON };   /* P_VOICE */
typedef struct {
    uint8_t note, vel, gate, active;
    uint8_t stage;               /* env: 0 off, 1 attack, 2 decay/sustain, 3 release */
    uint8_t side;                /* SPREAD (fx.c mix_spread): 0 left of PAN, 1 right; set as the voice starts */
    int32_t env;                 /* Q24 */
    int32_t env_out;             /* last control-rate amplitude, Q15 */
    int32_t pitch16, pitch_cur;  /* 1/16 semitone, with glide */
    int32_t gstep;               /* glide TIME mode: 1/16 st per control tick, 0 = RATE mode */
    int32_t fine;                /* unison detune: phase increment * (1 + fine / 4096) */
    uint32_t ph[3];
    int32_t s[8];                /* engine state (filters, envs) */
    uint32_t age;
    uint8_t mvel;                /* mod.c: the note-on velocity (before UNISON scaling) and RAND of the note */
    int16_t mrnd;
} voice_t;

typedef struct {                 /* per-voice control-rate modulation, computed in voice.c */
    uint32_t inc;                /* phase increment of the base pitch */
    int32_t pitch16;
    int32_t amp0, amp1;          /* Q15 ramp over the block */
    int32_t cutoff;              /* 0..127 << 8 */
    int32_t shape;               /* 0..127 << 8 */
    int32_t envq15;              /* env value (for engines that use it as a mod source) */
    int32_t fine;                /* the residual below 1/16 semitone in inc: unison detune, TUNE, bend (1/4096) */
    uint32_t sc;                 /* the scratch the render may use (plaits_voice.c PLV): the core's, 0 or 1, as a part's
                                  * voices render on both at once (fx.c c1_voices, the audio plan's 2.8b). A word: a byte
                                  * may alias the models' float stores, and the compiler reloads it in their loops */
} vmod_t;

typedef struct {
    const char *name;
    int8_t e[8];                 /* P_E0..P_E7 (signed: an interval below the note; every value fits) */
    uint8_t env[4];              /* ATK DEC SUS REL */
    int8_t fenv;                 /* ENV -> FILTER amount (-64..63) */
    uint8_t mono;                /* 1 = MONO (bass / lead), 0 = POLY */
    /* the rest of the patch; each value is stored + 1, 0 = the default */
    uint8_t fx[4];               /* DIST, CHORUS, DELAY, REVERB sends */
    uint8_t pat;                 /* suggested pattern (PATTERNS[pat - 1], 0 = none): only a hint. A sound load
                                  * never touches the steps; SEQ > PATTERNS loads a pattern (ui.c pat_load). The
                                  * arp is the track's too: a preset does not set it */
} preset_t;
#define FX(d, c, dl, r) .fx = {(d) + 1, (c) + 1, (dl) + 1, (r) + 1}
#define PAT(n) .pat = (n)

struct track;
typedef struct {                 /* an engine (engines.c ENGINES[]; the eng_*.c files) */
    const char *name;            /* "ANALOG" (PRESETS, the editor) */
    const char *page_title[2];   /* EDIT 1 and EDIT 2 */
    param_desc_t edit[8];        /* P_E0..P_E7 */
    const preset_t *presets;
    uint8_t npresets;
    uint8_t knob[4];             /* HOME: the four parameters on KNOB 1..4 */
    uint8_t poly;                /* voice cap for POLY and UNISON, 0 = NVOICE */
    uint8_t sampled;             /* 1 = plays recorded material (a position, not a phase): voice.c keeps
                                  * no phases over a retrigger, spreads none for UNISON, renders at SUS 0 */
    uint8_t keep;                /* bit k: s[k] is kept when a sounding voice is retriggered (filters) */
    uint8_t oneshot;             /* 1 = hits (DRUM): always POLY, no glide; amp ends its voices (eng_drum.c) */
    uint8_t vsplit;              /* 1 = its voices may render on both cores at once (fx.c mix_split, c1_voices): a
                                  * render touches its voice's state and the core's scratch (vmod_t.sc) only, nothing of
                                  * the part's (WSHAPE, HRMNC; not PRTCL and SWARM, which draw a part's random numbers
                                  * a voice, nor WTABLE, whose voices fill the part's wave cache) */
    void (*note_on)(struct track *t, voice_t *v);
    void (*render)(struct track *t, voice_t *v, int32_t *out, uint32_t n, const vmod_t *m);
    /* optional (0 = none): the voice amplitude instead of the ADSR curve, once per control tick;
     * gets the ADSR value (Q15, env_tick already ran: it still gates the voice), returns Q15 */
    int32_t (*amp)(struct track *t, voice_t *v, int32_t adsr);
    /* optional: a mode-dependent descriptor of EDIT k (the same range and default as edit[k],
     * another label / value names), 0 = edit[k] */
    const param_desc_t *(*desc)(const struct track *t, uint32_t k);
    /* optional: once per block and part, before its voices (also with no voice sounding) */
    void (*block)(struct track *t);
    /* optional: the note of key k (0 = the lowest) when the engine maps the keys itself, else -1
     * (then the scale keyboard of seq.c kb_map) */
    int32_t (*keys)(const struct track *t, uint32_t k);
    /* 1 = the engine's own envelopes are the voice's amplitude (FM6): voice.c renders it at 1.0 (no ADSR, no
     * velocity; LFO -> AMP, the matrix's AMP and the fades still apply; ENV is 0) and the voice ends when
     * done() says so (once per control tick, before the render), not at the end of the ADSR's release */
    uint8_t ownenv;
    int (*done)(struct track *t, voice_t *v);
    /* bytes of the part's engine memory (engines.c eng_mem, at most ENG_MEM_PART) the engine keeps its state
     * in, 0 = none: a part plays one engine at a time, so they share one region; on a switch to the engine
     * (after the old one's fade) the region is zeroed when another engine had it (eng_mem_claim) */
    uint16_t mem;
    /* optional: after the part's voices, on their sum (VDRUM's resonator); fade Q15 (32767, or an engine switch's fade
     * of the voices); returns 1 while it still sounds with no voice (track_render then reports the part as sounding) */
    int (*post)(struct track *t, int32_t *out, uint32_t n, int32_t fade);
} engine_t;

/* ------------------------------------------------- tracks, the song --- */
enum { ST_NOTE, ST_TIE, ST_REST };
#define SF_ACCENT 1u
#define SF_SLIDE 2u
#define SF_RATCH_SH 3u                   /* RATCH: the hits of a NOTE step - 1 (0..3: x1..x4, seq.c seq_ratchet); */
#define SF_RATCH (3u << SF_RATCH_SH)     /* bits 3..4, so a user preset's pattern (flag 4 = tie) carries it too */
#define NLANE 8                  /* drum lanes of a step (the DRUM engine's: eng_drum.c DRUM_LANE_NOTE) */
typedef struct {                 /* acid-style step: up to 4 notes (POLY), time, accent, slide; drum hits */
    uint8_t note[4];
    uint8_t n;                   /* notes in use, 0 = empty */
    uint8_t time;                /* ST_NOTE / ST_TIE / ST_REST */
    uint8_t flags;               /* SF_ACCENT | SF_SLIDE | SF_RATCH */
    uint8_t vel;
    uint8_t hit;                 /* bit l: lane l hits (its GM note, on any engine): the DRUM grid */
    uint8_t acc;                 /* bit l: that hit is accented (velocity 127) */
    uint8_t probability;         /* 0 = legacy 100%; 1..100 = percent, 101 = silent; bit 7 STEP_LEG (M-Vave-OP1) */
} step_t;
typedef struct {                 /* a step as formats 1..4 (projects to FUN4) stored it: no hits */
    uint8_t note[4];
    uint8_t n, time, flags, vel;
} step8_t;

/* Probability keeps zero-initialized and legacy patterns at 100%. */
#define STEP_LEG 0x80u           /* M-Vave-OP1: bit 7 of probability, LEGATO: a NOTE step played legato from the notes held
                                  * into it (seq.c seq_step: no new envelope, a glide only as GLIDE says), as live recording
                                  * heard it on a LEG / UNI track (rec_note). Stored in the project's extras (opstore.c) */
static uint32_t step_chance(const step_t *s)
{
    uint32_t p = s->probability & ~STEP_LEG;
    return !p ? 100u : p <= 100u ? p : 0u;
}
static void step_set_chance(step_t *s, uint32_t chance)
{
    s->probability = (uint8_t)((s->probability & STEP_LEG) | (chance >= 100u ? 0u : chance ? chance : 101u));
}
static int step_leg(const step_t *s) { return s->time == ST_NOTE && s->n && (s->probability & STEP_LEG); }
/* RATCH: a NOTE step plays its notes and hits this many times (1..4), in equal parts of the step; every older
 * pattern holds 0 there, x1 */
static uint32_t step_ratchet(const step_t *s) { return ((s->flags & SF_RATCH) >> SF_RATCH_SH) + 1u; }
static void step_set_ratchet(step_t *s, uint32_t hits)
{
    s->flags = (uint8_t)((s->flags & ~SF_RATCH) | ((hits < 1u ? 0u : hits > 4u ? 3u : hits - 1u) << SF_RATCH_SH));
}
/* NUDGE (1.2, #162, D98): a step's timing, in 1/NUDGE_DIV of the track's DIV, -8..+7 (half a step early .. 7/16 late);
 * live recording keeps it, SEQ > AUTOMATION's NUDGE rows and STEP (steps held + PRESETS) set it, the track's QUANTIZE
 * OFF (P_SQNT, AUTOMATION's QUANTIZE row) plays it (seq.c seq_tick).
 * Four bits of the flags no other field uses: 4 (bit 3 of the nudge, its sign) and 32 64 128 (bits 0..2). 0 = on the
 * step: every older pattern. A user preset's pattern keeps none (upreset.c up_pat_norm) */
#define NUDGE_DIV 16
#define SF_NUDGE (4u | 0xE0u)
static int32_t step_nudge(const step_t *s)
{
    uint32_t u = (uint32_t)(s->flags >> 5) | (uint32_t)(s->flags & 4u) << 1;
    return (int32_t)(u ^ 8u) - 8;
}
static void step_set_nudge(step_t *s, int32_t v)
{
    uint32_t u = (uint32_t)(v < -8 ? -8 : v > 7 ? 7 : v) & 15u;
    s->flags = (uint8_t)((s->flags & ~SF_NUDGE) | (u & 7u) << 5 | (u >> 1 & 4u));
}
#define MOTION_MAX 128u          /* 1.2 (FUN10): 64 before */
/* place: the track and the step, track << 7 | step (MO_PLACE; M-Vave-OP1's 128 steps: four tracks x 64 steps were one
 * byte, track << 6 | step, as the formats keep it: motion_disk_t). Values retain their signed parameter range
 * (-64..127: an int8_t, 1.2). param: the P_* id (< 128: P_COUNT is at most 127, project.c), bit 7 (MOTION_LOCK, 1.1) a
 * parameter lock: the value sounds on that step only and goes back after it (motion.c motion_step); without it an
 * automation event, the value holds until another one changes it. One record per (track, step, id), of either kind */
#define MOTION_LOCK 0x80u
#define MOTION_ID(e) ((uint32_t)(e)->param & 0x7Fu)
#define MO_PLACE(k, s) ((uint32_t)(k) << 7 | (uint32_t)(s))
#define MO_TRK(e) ((uint32_t)(e)->place >> 7)
#define MO_STEP(e) ((uint32_t)(e)->place & 127u)
typedef struct { uint16_t place; uint8_t param; int8_t value; } motion_event_t;
typedef struct { uint8_t count, on, rsv[2]; motion_event_t event[MOTION_MAX]; } motion_store_t;
/* the records as FUN10 stores them (project.c, opstore.c XTRA_V7): place track << 6 | step, of steps 1..64 (the
 * extras hold the others' with step - 64) */
typedef struct { uint8_t place, param; int8_t value; } motion_disk_event_t;
typedef struct { uint8_t count, on, rsv[2]; motion_disk_event_t event[MOTION_MAX]; } motion_disk_t;
_Static_assert(sizeof(motion_disk_t) == 388u && NSTEP <= 128u, "motion disk layout (FUN10); a step in place's 7 bits");
#define CHAIN_ROWS 16u
/* A song section (1.2, FUN10): the PROJECT slot each track plays (0..3, A..D; CHAIN_SILENT "-": that track plays
 * nothing there) and its repeats (1..16). Up to 1.1 a row was {slot, repeat}, all four tracks on that slot
 * (chain_v9_t, FUN6..FUN9): it loads as a section with the four on it (song_chain.c chain_from_v9) */
#define CHAIN_SILENT 4u
typedef struct { uint8_t slot[NTRK], repeat; } chain_row_t;
typedef struct {
    uint8_t count, rsv[3];       /* rsv[0]: CHAIN_LOOP (M-Vave-OP1; every older song 0: it stops at its end) */
    chain_row_t row[CHAIN_ROWS];
} chain_config_t;
#define CHAIN_LOOP 1u            /* the song starts over at its end, as the OP-Z's pattern chains */
typedef struct { uint8_t slot, repeat; } chain_row_v9_t;   /* frozen: the rows of FUN6..FUN9 */
typedef struct {
    uint8_t count, rsv[3];
    chain_row_v9_t row[CHAIN_ROWS];
} chain_v9_t;
_Static_assert(sizeof(chain_config_t) == 84u && sizeof(chain_v9_t) == 36u, "song chain layouts (FUN10 / FUN6..FUN9)");
/* M-Vave-OP1: an FX track (fxtrack.c), OP-Z's FX tracks on the FM-1's punch-in effects: a byte a 1/16 step (FXT_TIE,
 * FXT_MUTE, an effect + 1, 0 nothing) and the lane's length in steps (0: 16, the default; all zero is an empty lane) */
#define FXT_N 2u                 /* FX TRACKS: FX1, FX2 */
typedef struct { uint8_t step[NSTEP]; uint8_t len, rsv; } fxt_lane_t;
typedef struct { uint8_t step[NSTEP_FMT]; uint8_t len, rsv; } fxt_lane64_t;   /* a lane as the first extras store it: steps
                                  * 1..64, len at most 64 (opstore.c; the rest in XTRA_V7) */
_Static_assert(sizeof(fxt_lane64_t) == 66u, "FX track layout (stored)");
/* a set of steps, a bit each (the steps held, the steps that hold a lock: main loop only) */
typedef struct { uint64_t w[NSTEP / 64u]; } stepset_t;
static inline void ss_add(stepset_t *m, uint32_t s) { if (s < NSTEP) m->w[s / 64u] |= (uint64_t)1 << (s % 64u); }
static inline int ss_has(const stepset_t *m, uint32_t s) { return s < NSTEP && ((m->w[s / 64u] >> (s % 64u)) & 1u); }
static inline int ss_any(const stepset_t *m)
{
    uint64_t a = 0;
    for (uint32_t i = 0; i < NSTEP / 64u; i++)
        a |= m->w[i];
    return a != 0;
}
static inline stepset_t ss_one(uint32_t s)
{
    stepset_t m = {{0}};
    ss_add(&m, s);
    return m;
}
static inline stepset_t ss_minus(stepset_t a, const stepset_t *b)   /* a without b's */
{
    for (uint32_t i = 0; i < NSTEP / 64u; i++)
        a.w[i] &= ~b->w[i];
    return a;
}
static inline stepset_t ss_and(stepset_t a, const stepset_t *b)
{
    for (uint32_t i = 0; i < NSTEP / 64u; i++)
        a.w[i] &= b->w[i];
    return a;
}

typedef struct track {
    int16_t p[P_COUNT];
    uint8_t engine, preset;      /* engine: what the audio ISR renders */
    uint8_t eng_req;             /* engine the UI asked for (the ISR switches at a block start) */
    uint8_t user;                /* user preset slot + 1 the sound came from (UI), 0 = none */
    voice_t v[NVOICE];
    /* LFO */
    uint32_t lfo_ph;
    int32_t lfo_val;             /* Q15 */
    int32_t lfo_fade;            /* Q15 ramp after note-on */
    uint32_t lfo_rnd;
    int16_t lfo_prev;            /* the S&H value of the cycle before (mod.c SLEW glides from it to lfo_rnd's) */
    /* keyboard / arp input: held notes in press order */
    uint8_t held[16];
    uint8_t nheld;
    uint8_t arp_phys;            /* keys physically held for the arp */
    uint8_t latched;             /* HOLD: keep notes after release */
    /* arp runtime */
    uint32_t arp_pos;            /* q8 samples into the current arp step */
    uint32_t arp_idx;
    uint8_t arp_note;            /* sounding arp note, 0 = none */
    uint8_t arp_walk;            /* WALK: the place in the note list it stands on */
    uint8_t arp_ch[3];           /* CHORD: the other notes sounding with arp_note, 0 = none */
    uint32_t arp_off;            /* q8 sample time of its note-off */
    /* sequencer */
    step_t step[NSTEP];
    uint32_t seq_pos;            /* q8 samples into the current step */
    uint16_t seq_idx;
    uint8_t seq_notes[4 + NLANE];   /* sounding seq notes (the step's notes, then its hits) */
    uint8_t seq_n;
    uint8_t seq_hold;            /* last step slides: keep the notes until the next step */
    uint8_t slide_glide;         /* next legato note glides (slide) */
    uint8_t rat_left;            /* RATCH: repeats of the playing step still to come (seq.c seq_ratchet) */
    uint32_t seq_off;
    uint8_t seq_active;          /* any step programmed */
    uint8_t rskip_idx;           /* live recording put notes into the step about to play: */
    uint8_t rskip_n, rskip[NLANE];   /* do not trigger them again there (they sound already) */
    /* NUDGE (QUANTIZE OFF, seq.c seq_tick): a step plays at its start + its nudge. Latched as a step starts: */
    uint32_t nd_late;            /* the step playing now plays at this seq_pos + 1 (0: it played) */
    uint32_t nd_early;           /* the next step plays early, at this seq_pos + 1 of this one (0: on its start) */
    uint8_t nd_fired;            /* that step + 1 once it played early (its start then plays nothing), 0 = none */
    /* live recording of held notes (seq.c rec_hold): the steps they are held into become TIEs */
    uint8_t rh_n, rh_note[4];    /* recorded notes still held, 0 = none */
    uint8_t rh_start;            /* the step they were recorded into */
    uint8_t rh_ties;             /* TIE steps written after it */
    uint8_t rh_last;             /* the last of them; rh_bak: what it held (an early release puts it back) */
    step_t rh_bak;
    /* mono */
    uint8_t mono_stack[8];
    uint8_t nmono;
    uint8_t mono_note;           /* note the MONO / LEGATO / UNISON voice(s) play, 0 = none */
    uint8_t rr;                  /* POLY ROTATE: next voice to try */
    /* mix runtime */
    int32_t peak;
    int32_t dist_hp, dist_lp1, dist_lp2;   /* DIST insert state (fx.c) */
    uint8_t tail;                /* blocks to mix after the last voice (the DIST / INSERT tail) */
    uint8_t ins_run;             /* the INSERT still sounds (fx.c track_insert: its wet share above 0) */
    uint8_t out;                 /* M-Vave-OP1: trk_out[] of this track (T OUT), copied by the ISR every block
                                  * (midi_out.c midi_out_block): voice.c trk_note_on reads it without an index */
#if FELUCCA_CPU2
    /* the second core: a part's render state of its own, so two parts rendering at once share nothing (fx.c
     * mix_block), in the pad (the J-6's settings took 6 of its 15, T OUT 1): the part is 16 bytes larger with the
     * second core built in, 64 bytes of RAM for the four */
    uint8_t lfo_wrap;            /* the LFO's phase wrapped this block: its S&H is drawn after the parts (voice.c) */
    uint8_t spread_on;           /* SPREAD this block (fx.c mix_part, voice.c track_render) */
    uint32_t esync_k[3];         /* ATK's step, DEC's and REL's coefficient (Q16) this block (voice.c esync_coef) */
    uint8_t nr;                  /* voices rendered last block (fx.c mix_part; the split's fallback, part_ticks) */
    uint8_t rsv_sz[6];           /* (sizeof(track_t) a multiple of 16: below; the block ends where it did without T OUT) */
#else
    uint8_t rsv_sz[8];           /* (sizeof(track_t) a multiple of 16: below) */
#endif
    int16_t armp, aholdp;        /* P_AMODE / P_AHOLD as last seen by the ISR */
    /* engine switch (voice.c engine_block): the old engine's voices fade out, then it switches */
    uint8_t xf_on, xf;           /* fading; blocks of the fade still to render */
    int16_t pe_old[8];           /* P_E0..P_E7 of the sounding engine: the fade renders with these */
    uint8_t xp_n, xp_note[4], xp_vel[4];   /* note-ons during the fade, played on the new engine */
    /* modulation matrix (mod.c): MIDI performance controllers of the track's channel, 0..127 */
    uint8_t mw, at;              /* CC1 mod wheel, channel aftertouch */
    uint8_t ex_off;              /* 127 - CC11 expression (0: full, the MIDI default) */
    uint8_t m_vel, m_key, m_vi;  /* the latest note-on: velocity, note, voice index (per-block destinations) */
    uint8_t sp_alt;              /* SPREAD: the side the next voice starts on (alternating, voice.c voice_start) */
    int16_t m_rnd;               /* .. its RAND */
    int32_t m_env;               /* the amp envelope of voice m_vi, last block (Q15) */
} track_t;
/* the audio ISR indexes trk[] with a multiply by a small immediate and a shift while the size is a multiple of 16; 1.5's
 * new track parameters (the INSERT, the filter TYPE, ENV SYNC) and state would make it no multiple (the constant
 * loaded first: +3 % on the ISR's static cost, target_budget.py): one pad, rsv_sz, keeps it */
_Static_assert(sizeof(track_t) % 16u == 0, "track_t: a multiple of 16 bytes (a cheap trk[] index on the target)");

typedef struct {
    int16_t g[G_COUNT];
    uint8_t playing, seq_mode;
    uint8_t grid;                /* 1: the keys are the DRUM grid (ui.c grid_on): only the lane keys play (seq.c);
                                  * 2: NAME (ui_name.c): no key plays; 3: SONG, A..D are its (seq.c song_key) */
    uint8_t rec;                 /* live recording armed: bit per track */
    uint8_t sel;                 /* selected track 0..NTRK-1: keys, pages, editor */
    int8_t octave;
    uint32_t tick;               /* sub-blocks since play */
    uint32_t cpu_q8;             /* audio ISR load, 1/256 */
    uint32_t master_q12;
    int32_t batt_raw;            /* smoothed ADC ch3 (battery divider), 0 = not read yet */
} song_t;

static track_t trk[NTRK];        /* the instrument: four parts */
/* M-Vave-OP1 (the audio plan, Phase 2.2): a track's index from its pointer (t - trk), a voice's from its (v - t->v),
 * without the divide. The target's compiler keeps a pointer difference as a hardware divide by the element's size
 * (track_t 1 840, voice_t 84 bytes; tests/target_budget.py weighs one as nine instructions), and the audio ISR took one
 * in every per-part function of a block (mix_part, mix_spread, shimmer_send, the DRIVE, the EQ, the matrix, an engine's
 * memory) and one a voice in the engines that index their voice state. A size 2^s x o with o odd: the byte difference
 * >> s is a multiple of o, and a multiple of o times o's inverse mod 2^32 is the exact quotient (x o o' = x mod 2^32,
 * o o' = 1). The inverse at compile time by Newton's iteration (o is its own inverse mod 8, each step doubles the
 * bits: five steps pass 32); the asserts below hold the shift and the inverse to the sizes as they are */
#define CTZ8(x) ((x) & 1u ? 0 : (x) & 2u ? 1 : (x) & 4u ? 2 : (x) & 8u ? 3 : (x) & 16u ? 4 : (x) & 32u ? 5 : (x) & 64u ? 6 : 7)
#define ODD_INV_STEP(o, i) ((uint32_t)(i) * (2u - (uint32_t)(o) * (uint32_t)(i)))
#define ODD_INV(o) ODD_INV_STEP(o, ODD_INV_STEP(o, ODD_INV_STEP(o, ODD_INV_STEP(o, ODD_INV_STEP(o, o)))))
#define IDX_SH(T) CTZ8(sizeof(T))
#define IDX_ODD(T) ((uint32_t)(sizeof(T) >> IDX_SH(T)))
#define IDX_OF(p, base, T) (((uint32_t)((uintptr_t)(p) - (uintptr_t)(base)) >> IDX_SH(T)) * ODD_INV(IDX_ODD(T)))
_Static_assert((uint32_t)(IDX_ODD(track_t) * ODD_INV(IDX_ODD(track_t))) == 1u, "trk_index: the inverse of track_t's odd part");
_Static_assert((uint32_t)(IDX_ODD(voice_t) * ODD_INV(IDX_ODD(voice_t))) == 1u, "voice_index: the inverse of voice_t's odd part");
_Static_assert((sizeof(track_t) >> IDX_SH(track_t)) % 2u == 1u && (sizeof(voice_t) >> IDX_SH(voice_t)) % 2u == 1u,
               "trk_index / voice_index: the sizes as 2^s x odd (CTZ8 reads up to 7 low zero bits)");
static inline uint32_t trk_index(const track_t *t) { return IDX_OF(t, trk, track_t); }
static inline uint32_t voice_index(const track_t *t, const voice_t *v) { return IDX_OF(v, t->v, voice_t); }
/* M-Vave-OP1: MENU > MIDI > T1..T4 OUT, where each track's notes go: BOTH the FM-1's sound and MIDI OUT (USB), MIDI
 * OUT only (LOCAL OFF: the FM-1 plays an outside instrument with this track, its own voices silent: voice.c
 * trk_note_on), or the FM-1 only (nothing of the track's sent: notes, CCs; midi_out.c). Kept with the project (opstore.c
 * extras, XTRA_V12); 0 (BOTH) is every project's of before. Stored values: append-only */
enum { TOUT_BOTH, TOUT_MIDI, TOUT_FM1, TOUT_N };
static volatile uint8_t trk_out[NTRK];
static song_t song;
#define TSEL (&trk[song.sel])    /* the selected track */

/* SWING of a track's step clock (#31). The sequencer (seq.c step_samples) and the SLICER (slicer.c sl_enter) both
 * time steps with it. At 100 the even steps are 1.4 x the straight length and the odd ones 0.6 x. M-Vave-OP1: the
 * track's own SWG only; the global SWG of HOME > CLOCK is gone, a project's goes into its tracks' as it loads
 * (swing_fold; project.c project_restore_runtime, the scenes, a song's slots), the sum at most 100 as before */
#define SWING_MAX 100
static inline int32_t track_swing(const track_t *t)
{
    int32_t sw = t->p[P_SSWING];
    return sw < 0 ? 0 : sw > SWING_MAX ? SWING_MAX : sw;
}
/* a track's own SWG with a stored global one added: what the two summed played (both 0 .. 100, the sum at most 100) */
static inline int16_t swing_fold(int32_t own, int32_t global)
{
    int32_t sw = (own < 0 ? 0 : own) + (global < 0 ? 0 : global);
    return (int16_t)(sw > SWING_MAX ? SWING_MAX : sw);
}
/* x / 250 without the divide (M-Vave-OP1, the audio plan, Phase 2.2: the target's compiler keeps a divide by a constant
 * as a hardware divide, and swing_step_len runs it a track a block in the audio ISR, SWG 0 or not): x / 250 =
 * (x / 2) / 125, and n / 125 = (n x 0x10624DD3) >> 35 for every 32-bit n (Hacker's Delight 10-9: 0x10624DD3 =
 * ceil(2^35 / 125), off by 0.056 / 2^35 a unit, so n x that is under 0.0071, and n / 125's fraction is at most 124 / 125:
 * the floor never moves; tests/divcache_test.c runs the identity over the range and random words) */
static inline uint32_t div250(uint32_t x) { return (uint32_t)(((uint64_t)(x >> 1) * 0x10624DD3u) >> 35); }
/* the length of step idx of a straight length `base`, swung: even steps longer, odd ones shorter (out of line since
 * Phase 2.2: the multiply's constant is longer than the divide's, and a dozen places time steps with it) */
static __attribute__((noinline)) uint32_t swing_step_len(const track_t *t, uint32_t base, uint32_t idx)
{
    int32_t sw = (int32_t)div250((uint32_t)(track_swing(t) * (int32_t)base));   /* (0 .. 100 x base: never negative) */
    return base + (uint32_t)((idx & 1u) ? -sw : sw);
}
/* the step after idx in a pattern of len steps: (idx + 1) % len (seq.c seq_tick, its NUDGE and ratchet paths, key.c's
 * bar clock). idx is below len unless LEN was just shortened under it (the main loop writes P_SLEN as a knob turns; a
 * scene or a song's row swaps the steps), so the wrap is a compare, and the modulo's divide (M-Vave-OP1, the audio
 * plan, Phase 2.2: on the target a hardware one, once a step) only when LEN shrank to less than half of where the track
 * was. Out of line (the divide off the ISR's loop budget, the compare smaller than the modulo at its six places). Every
 * input gives (idx + 1) % len */
static __attribute__((noinline)) uint32_t seq_next(uint32_t idx, uint32_t len)
{
    uint32_t nx = idx + 1u;
    return nx < len ? nx : nx - len < len ? nx - len : nx % len;
}

/* ----------------------------------------------------------- system --- */
#define RING_PUBLISH() __asm__ volatile("" ::: "memory")   /* slot store before the index update */
/* M-Vave-OP1: a host test's seam between two of the main loop's writes that make one set the audio ISR reads (a
 * preset's parameters, the MASTER's terms, FX1's and the CHORUS's settings from a store): tests/torn_test.c runs a
 * block there to show that the ISR takes the set whole, never half of it. Nothing on the target */
#ifndef ISR_HOOK
#define ISR_HOOK() ((void)0)
#endif
/* M-Vave-OP1: the chip's FPU (JieLi's SDK builds WL82 with -mfprev1; this build does not, its code is integer only). A
 * function marked FM1_FPU computes its floats with it; every float helper it calls needs the mark too, else that helper
 * is not inlined and runs as soft float (docs/PLAITS_PLAN.md). Host and browser builds: plain float */
#ifdef __PI32V2__
#define FM1_FPU __attribute__((target("fprev1")))
#else
#define FM1_FPU
#endif
static volatile uint32_t fm1_ms;  /* milliseconds since boot (TIMER4-based, TIMER5 ISR in main.c) */
/* boot-loop guard (main.c): two boots in a row that die in the first 30 s -> UBOOT */
#define BOOTGUARD_MAGIC 0x42475244u
struct { uint32_t magic, failed, pending; } bootguard __attribute__((section(".noinit")));
