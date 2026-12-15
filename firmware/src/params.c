/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
/* Parameter descriptors, formatting and the page table. */
static const char *const N_LWAVE[] = {"SIN", "TRI", "SAW", "SQR", "S&H"};
/* LFO 2 (1.2, #154). SYNC: OFF (RATE), or one cycle per note value of the tempo, longest first (LSYNC_DIV: its N_DIV);
 * TRIG: NOTE restarts it at PHS on a fresh phrase (as before), FREE never; POL: BI -1..+1 (as before), UNI 0..+1 */
static const char *const N_LSYNC[] = {"OFF", "4BAR", "2BAR", "1/1", "1/2", "1/4", "1/8", "8T", "1/16", "16T", "1/32"};
static const uint8_t LSYNC_DIV[11] = {0, 9, 8, 7, 6, 0, 1, 4, 2, 5, 3};
static const char *const N_LTRIG[] = {"NOTE", "FREE"};
static const char *const N_LPOL[] = {"BI", "UNI"};
static const char *const N_AMODE[] = {"OFF", "UP", "DN", "UPDN", "RND", "ORD", "REPEAT",   /* (append-only: seq.c AM_*) */
                                       "DNUP", "UP+8", "CONV", "DIVG", "PINKY", "THUMB", "WALK", "CHORD"};
/* ARP > J-6's STYLE (M-Vave-OP1, j6phrase.c): the J-6's nine phrase styles as its Phrase List orders them (append-only) */
static const char *const N_ASTYLE[] = {"OFF", "ARP 8", "ARP 16", "BEAT", "PHR A", "PHR B", "CHD S", "CHD R", "STR S",
                                       "STR R"};
static const char *const N_DIV[] = {"1/4", "1/8", "1/16", "1/32", "8T", "16T", "1/2", "1/1", "2BAR", "4BAR"};
/* the delay's TIME (G_DTIME): N_DIV's ten (their values kept), then 1.5.1's dotted ones appended (stored values:
 * append-only). A list of its own: ARP RATE, SEQ DIV and LFO SYNC keep N_DIV's ten (fx.c delay_samples) */
static const char *const N_DTIME[] = {"1/4", "1/8", "1/16", "1/32", "8T", "16T", "1/2", "1/1", "2BAR", "4BAR",
                                      "1/8D", "1/16D", "1/4D"};
static const char *const N_SCALE[] = {"CHR", "MAJ", "MIN", "DOR", "MIX", "PEN", "MPEN", "HARM",
                                    "PHRY", "LYD", "LOC", "MEL", "BLUES", "WHOLE", "DIMHW", "DIMWH"};
/* ANALOG's filter TYPE (1.5, #104; eng_analog.c): the SVF's low-pass (as always), band-pass, high-pass output */
static const char *const N_FTYPE[] = {"LP", "BP", "HP"};
/* ENV SYNC (1.5, #175; voice.c esync_coef): ATK DEC REL as note values of the tempo, shortest first. 0..127 split
 * evenly over these 25 (param_format's F_INT name list: value v is ESYNC_NAMES[v * 25 / 128]); ESYNC_UNITS: each in
 * 1/384 of a bar of 4/4 (a quarter 96), 0 = the shortest time ATK / DEC / REL 0 has. 0-terminated (param_format) */
#define ESYNC_N 25u
static const char *const ESYNC_NAMES[ESYNC_N + 1u] = {
    "0", "1/64T", "1/64", "1/32T", "1/64D", "1/32", "1/16T", "1/32D", "1/16", "1/8T", "1/16D", "1/8", "1/4T", "1/8D",
    "1/4", "1/2T", "1/4D", "1/2", "1/1T", "1/2D", "1/1", "1/1D", "2BAR", "3BAR", "4BAR", 0};
static const uint16_t ESYNC_UNITS[ESYNC_N] = {0, 4, 6, 8, 9, 12, 16, 18, 24, 32, 36, 48, 64, 72,
                                              96, 128, 144, 192, 256, 288, 384, 576, 768, 1152, 1536};
static const param_desc_t ESYNC_DESC[3] = {   /* ATK DEC REL with ENV SYNC on: the range and defaults as ever */
    {"ATK", F_INT, 0, 127, 10, ESYNC_NAMES, 0},
    {"DEC", F_INT, 0, 127, 70, ESYNC_NAMES, 0},
    {"REL", F_INT, 0, 127, 60, ESYNC_NAMES, 0},
};
static uint32_t esync_idx(int32_t v) { return (uint32_t)(v & 127) * ESYNC_N >> 7; }   /* (param_format's split) */
/* seq.c kb_map; 1 = SNAP (stored projects: the former ON); 3 = SEQ: SNAP, and the sequencer's notes snap too as
 * they play (seq.c seq_step; the steps keep what was written). Append-only: older projects hold 0..2 */
static const char *const N_QUANT[] = {"OFF", "SNAP", "WHITE", "SEQ"};
/* chord keys (chord.c): OFF, the diatonic triad / seventh of the track's ROOT and SCALE on the key, fixed shapes */
static const char *const N_CHRD[] = {"OFF", "DIA3", "DIA7", "MAJ", "MIN", "DOM7", "MAJ7", "MIN7", "SUS4", "POW"};
static const char *const N_VOIC[] = {"CLOSE", "OPEN", "INV1", "INV2", "+OCT"};   /* VC_CLOSE .. VC_BASS */
static const char *const N_VOICE[] = {"POLY", "MONO", "LEG", "UNI"};   /* V_POLY .. V_UNISON */
static const char *const N_GLMODE[] = {"RATE", "TIME"};
static const char *const N_PRIO[] = {"LAST", "LOW", "HIGH"};
static const char *const N_ALLOC[] = {"ROT", "REUSE"};
static const char *const N_ORDER[] = {"NOTE", "PLAY"};
static const char *const N_CLOCK[] = {"INT", "USB", "TRS"};
static const char *const N_MIDI_INPUT[] = {"USB", "TRS"};
/* MIDI IN (seq.c midi_base): 1..4 -> parts, 5..16 ignored / all -> selected / (1.2, append-only) 5..8, 9..12, 13..16 -> parts */
static const char *const N_ROUTE[] = {"CH1-4", "SEL", "CH5-8", "CH9-12", "CH13-16"};
static const char *const N_NOTE[] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
static const char *const N_DASH[] = {"--"};
static const char *const N_RTYPE[] = {"ROOM", "SPRING", "HALL"};   /* G_RTYPE: the reverb bus's model (fx.c; 3, SHIMMER,
                                                                    * retired: a HALL; the chain's SHIMMER stage is its own) */
static const char *const N_GO[] = {"--", "GO"};
static const char *const N_SLCR[] = {"OFF", "GATE", "STUT", "PUMP"};   /* SL_OFF .. SL_PUMP (slicer.c; stored,
                                                  * append-only: 4 and 5, GATE END and PUMP END, retired) */
static const char *const N_SLDIV[] = {"1/8", "1/16", "1/32", "8T", "16T", "32T", "1/4"};   /* SL_DEN (1/4: M-Vave-OP1,
                                                                                         * appended, the PUMP's) */
/* the DRIVE's types (the INSERT of 1.5, fx.c IT_*; append-only: stored; 6 .. 8, PHASR FLANG CHOR, retired: OFF). Its
 * three values A B C mean what the type says (ins_desc) */
static const char *const N_ITYPE[] = {"OFF", "SOFT", "HARD", "FOLD", "FUZZ", "CRUSH"};
/* CRUSH: BITS 1..16 and RATE (the held sample's rate, fx.c INS_HOLD) over the range in 16 even parts (0-terminated) */
static const char *const N_IBITS[] = {"1", "2", "3", "4", "5", "6", "7", "8", "9", "10", "11", "12", "13", "14", "15",
                                      "16", 0};
static const char *const N_IRATE[] = {"689", "919", "1.1k", "1.4k", "1.8k", "2.2k", "2.8k", "3.7k", "4.4k", "5.5k",
                                      "7.4k", "8.8k", "11k", "15k", "22k", "44k", 0};
/* modulation matrix (mod.c): sources, destinations (E1..E8 = P_E0..P_E7: shown with the engine's labels).
 * Append-only (stored values keep their meaning): S&H SLEW and DEPTH (#132) came after EXPR and E8 */
static const char *const N_MSRC[] = {"OFF", "LFO", "ENV", "VEL", "KEY", "RAND", "MODW", "AT", "EXPR", "S&H", "SLEW"};
static const char *const N_MDST[] = {"OFF", "PITCH", "CUT", "SHP", "AMP", "PAN", "DIST", "CHO", "DLY", "REV", "RATE",
                                     "VIB", "E1", "E2", "E3", "E4", "E5", "E6", "E7", "E8", "DEPTH"};
static const char *const N_ENGNAME[] = {"ANALOG", FELUCCA_FM4 ? "DIGITAL" : "-", "-", "LOFI", "SAMPLE", "-", "-", "WHEEL", "GRAIN", "PHYS",
                                             "DRUM", "NOISE", "FM6", "-", "ANLG2",
                                             "VDRUM", "-", "WSHAPE", "HRMNC", "PRTCL", "WTABLE", "SWARM",
                                             "ACID"};   /* (M-Vave-OP1: 14 .. 21; "-" a retired engine:
                                                                       * engines.c ENG_GONE) */

#define PD(l, f, mn, mx, df) {l, f, mn, mx, df, 0, 0}
#define PE(l, n, df) {l, F_ENUM, 0, (int16_t)(sizeof(n) / sizeof(n[0]) - 1), df, n, 0}

static const param_desc_t TP[P_COUNT] = {
    [P_LEVEL] = PD("LVL", F_DB, 0, 127, 104),
    [P_ATK] = PD("ATK", F_TIME, 0, 127, 10),
    [P_DEC] = PD("DEC", F_TIME, 0, 127, 70),
    [P_SUS] = PD("SUS", F_PCT, 0, 127, 90),
    [P_REL] = PD("REL", F_TIME, 0, 127, 60),
    [P_ED_FLT] = PD("FLT", F_BIPCT, -64, 63, 0),
    [P_ED_PIT] = PD("PIT", F_BIPCT, -64, 63, 0),
    [P_ED_SHP] = PD("SHP", F_BIPCT, -64, 63, 0),
    [P_ED_FX] = PD("FX", F_BIPCT, -64, 63, 0),
    [P_LRATE] = PD("RATE", F_LFOHZ, 0, 127, 60),
    [P_LWAVE] = PE("WAVE", N_LWAVE, 0),
    [P_LPHASE] = PD("PHS", F_INT, 0, 127, 0),
    [P_LFADE] = PD("FADE", F_TIME, 0, 127, 0),
    [P_LD_PIT] = PD("PIT", F_BIPCT, -64, 63, 0),
    [P_LD_FLT] = PD("FLT", F_BIPCT, -64, 63, 0),
    [P_LD_SHP] = PD("SHP", F_BIPCT, -64, 63, 0),
    [P_LD_AMP] = PD("AMP", F_PCT, 0, 127, 0),
    [P_AMODE] = PE("MODE", N_AMODE, 0),
    [P_ARATE] = PE("RATE", N_DIV, 2),
    [P_AOCT] = PD("OCT", F_INT, 1, 4, 1),
    [P_AGATE] = PD("GATE", F_PCT, 1, 127, 64),
    [P_ASWING] = PD("SWG", F_PCT, 0, 100, 0),
    [P_APROB] = PD("PROB", F_PCT, 0, 127, 127),
    [P_AHOLD] = PE("HOLD", N_ONOFF, 0),
    [P_AORDER] = PE("ORD", N_ORDER, 0),
    [P_ROOT] = PD("ROOT", F_NOTE, 0, 11, 0),
    [P_SCALE] = PE("SCL", N_SCALE, 0),
    [P_QUANT] = PE("QNT", N_QUANT, 0),
    [P_TRANS] = PD("TRN", F_SEMI, -24, 24, 0),
    [P_SLEN] = PD("LEN", F_STEPS, 1, NSTEP, 16),
    [P_SDIV] = PE("DIV", N_DIV, 2),
    [P_SSWING] = PD("SWG", F_PCT, 0, 100, 0),
    [P_SGATE] = PD("GATE", F_PCT, 1, 127, 64),
    [P_DIST] = PD("DST", F_PCT, 0, 127, 0),       /* (retired: nothing reads it; fx.c track_insert) */
    [P_CHOR] = PD("CHO", F_PCT, 0, 127, 0),
    [P_DLY] = PD("DLY", F_PCT, 0, 127, 0),
    [P_REV] = PD("REV", F_PCT, 0, 127, 0),
    [P_SHIM] = PD("SHIM", F_PCT, 0, 127, 0),
    [P_ASTYLE] = PE("STYLE", N_ASTYLE, 0),        /* M-Vave-OP1, ARP > J-6: OFF = the arp as before (j6phrase.c) */
    [P_AVAR] = PD("VAR", F_INT, 1, 12, 1),
    [P_J6SNAP] = PE("SNAP", N_ONOFF, 0),          /* .. ON: a chord starts the phrase on the next bar's one */
    [P_VOICE] = PE("VCE", N_VOICE, 0),
    [P_GLIDE] = PD("GLD", F_TIME, 0, 127, 0),
    [P_GLMODE] = PE("GLMOD", N_GLMODE, 0),
    [P_PRIO] = PE("PRIO", N_PRIO, 0),
    [P_ALLOC] = PE("ALLOC", N_ALLOC, 0),
    [P_DETUNE] = PD("DTUNE", F_INT, 0, 127, 40),
    [P_PAN] = PD("PAN", F_BIPCT, -64, 63, 0),
    [P_MUTE] = PE("MUTE", N_ONOFF, 0),
    [P_SLCR] = PE("SLCR", N_SLCR, 0),
    [P_SLPAT] = PD("PAT", F_INT, 1, 16, 1),        /* SL_PAT[] */
    [P_SLRATE] = PE("RATE", N_SLDIV, 1),
    [P_SLDEPTH] = PD("DEPTH", F_PCT, 0, 127, 127),
#define MSLOT(k) [P_M##k##SRC] = PE("SRC" #k, N_MSRC, 0), [P_M##k##DST] = PE("DST" #k, N_MDST, 0), \
                 [P_M##k##AMT] = PD("AMT" #k, F_BIPCT, -64, 63, 0)
    MSLOT(1), MSLOT(2), MSLOT(3), MSLOT(4),
#undef MSLOT
/* the OP ENV / OP LEVEL values of DIGITAL (ids 61..80): with FELUCCA_FM4 its operator envelopes; without it
 * inert, on no page and in no editor layout, read only when a DIGITAL sound converts (fm4_convert.c). Their labels
 * stay: the editor's library files key parameters by label ("ATK#2" ..), so an old file's values still find them */
#define FMOP(k) [P_FM##k##_ATK] = PD("ATK", F_TIME, 0, 127, 0), \
                [P_FM##k##_DEC] = PD("DEC", F_TIME, 0, 127, 0), \
                [P_FM##k##_SUS] = PD("SUS", F_PCT, 0, 127, 127), \
                [P_FM##k##_REL] = PD("REL", F_TIME, 0, 127, 0), \
                [P_FM##k##_LEVEL] = PD("LVL", F_PCT, 0, 127, 127)
    FMOP(1), FMOP(2), FMOP(3), FMOP(4),
#undef FMOP
    [P_CHRD] = PE("CHRD", N_CHRD, 0),
    [P_VOIC] = PE("VOIC", N_VOIC, 0),
/* the DRUM engine's lane levels (eng_drum.c, #97): 100 % = the kit as designed (the sound before 1.1) */
#define LANE(k, l) [P_LN0 + (k)] = PD(l, F_PCT, 0, 127, 127)
    LANE(0, "KICK"), LANE(1, "SNARE"), LANE(2, "CLAP"), LANE(3, "HATCL"),
    LANE(4, "HATOP"), LANE(5, "TOM"), LANE(6, "RIM"), LANE(7, "BELL"),
#undef LANE
    [P_LSYNC] = PE("SYNC", N_LSYNC, 0),
    [P_LTRIG] = PE("TRIG", N_LTRIG, 0),
    [P_LPOL] = PE("POL", N_LPOL, 0),
    [P_SQNT] = PE("QNTZ", N_ONOFF, 1),            /* ON: every step on its start, as before 1.2 */
    [P_SPRD] = PD("SPRD", F_PCT, 0, 127, 0),      /* #148: 0 = every voice on PAN, as before (fx.c mix_spread) */
    /* the DRIVE (the INSERT of 1.5, fx.c track_insert): TYPE OFF = as before. A B C as the editor protocol names them;
     * the device shows the type's own labels (ins_desc). MIX: on no page (100 %), the editor and automation reach it */
    [P_ITYPE] = PE("INSRT", N_ITYPE, 0),
    [P_IA] = PD("INS A", F_PCT, 0, 127, 64),
    [P_IB] = PD("INS B", F_PCT, 0, 127, 96),
    [P_IC] = PD("INS C", F_PCT, 0, 127, 96),
    [P_IMIX] = PD("MIX", F_PCT, 0, 127, 127),
    [P_FTYPE] = PE("TYPE", N_FTYPE, 0),           /* 1.5 (#104): ANALOG's filter, LP = as before (eng_analog.c) */
    [P_ESYNC] = PE("ESYNC", N_ONOFF, 0),          /* 1.5 (#175): OFF = ATK DEC REL in ms, as before (voice.c esync) */
};

/* the DRIVE's A B C as its TYPE means them (TP's ranges and defaults): the drives DRIVE TONE LEVEL, CRUSH BITS RATE
 * LPF; OFF (and a retired type) the drives' names too: the page reads DRIVE TONE LEVEL before a TYPE is picked */
#define PU(l, f, df, n, u) {l, f, 0, 127, df, n, u}
static const param_desc_t INS_DESC[2][3] = {
    {PU("DRIVE", F_PCT, 64, 0, 0), PU("TONE", F_CUTOFF, 96, 0, 0), PU("LEVEL", F_DB, 96, 0, 0)},
    {PU("BITS", F_INT, 64, N_IBITS, 0), PU("RATE", F_INT, 96, N_IRATE, "Hz"), PU("LPF", F_CUTOFF, 96, 0, 0)},
};
#undef PU
static const param_desc_t *ins_desc(int32_t type, uint32_t k)
{
    return &INS_DESC[type == 5][k];                     /* (IT_CRUSH; the rest the drives') */
}

static const param_desc_t GP[G_COUNT] = {
    [G_BPM] = PD("BPM", F_BPM, 40, 240, 120),
    [G_SWING] = PD("SWG", F_PCT, 0, 0, 0),         /* M-Vave-OP1: retired, 0 (a project's goes into its tracks') */
    [G_CLOCK] = PE("CLK", N_CLOCK, 0),
    [G_TUNE] = PD("TUNE", F_INT, -50, 50, 0),     /* cents; edited on MENU > AUDIO TUNE (1.2: menu_items.c MI_TUNE) */
    [G_DTIME] = PE("TIME", N_DTIME, 1),
    [G_DFDBK] = PD("FDBK", F_PCT, 0, 120, 60),
    [G_DCOLOR] = PD("COLR", F_PCT, 0, 127, 70),
    [G_DMIX] = PD("MIX", F_PCT, 0, 127, 90),
    [G_RSIZE] = PD("SIZE", F_PCT, 0, 127, 90),
    [G_RDAMP] = PD("DAMP", F_PCT, 0, 127, 60),
    [G_CRATE] = PD("CRT", F_LFOHZ, 0, 127, 40),
    [G_CDEPTH] = PD("CDP", F_PCT, 0, 127, 60),
    /* G_MIDI, G_SYNC, G_INFO: the old SYSTEM page's (gone in 1.2), on no page: MIDI's value was never read (its card
     * showed the USB state), SYNC was a placeholder, CPU a reading; the USB state and the CPU load are MENU > SYSTEM >
     * INFO's now (ui_menu.c). Kept: the ids and G_COUNT are fixed by the formats and the protocol */
    [G_MIDI] = PE("MIDI", N_MIDI_INPUT, 0),
    [G_SYNC] = PE("SYNC", N_DASH, 0),
    /* MIDI IN's routing, edited on MENU > MIDI > MIDI IN (1.2: menu_items.c MI_MIDIIN; up to 1.1.5 GLO > SYSTEM ROUT),
     * stored with the project as before. (was "--": stored 0 = CH1-4, as MIDI IN always was) */
    [G_ROUTE] = PE("ROUT", N_ROUTE, 0),
    [G_INFO] = PD("CPU", F_INT, 0, 0, 0),
    [G_SLOT] = PD("SLOT", F_INT, 1, 4, 1),
    [G_NAME] = PE("NAME", N_DASH, 0),
    [G_LOAD] = PE("LOAD", N_GO, 0),
    [G_SAVE] = PE("SAVE", N_GO, 0),
    [G_ENGSEL] = PE("ENG", N_ENGNAME, 0),
    [G_ENGGO] = PE("SET", N_GO, 0),
    [G_CLRSEQ] = PE("CLRSQ", N_GO, 0),
    [G_INITSND] = PE("INIT", N_GO, 0),
    /* the reverb's model on the REVERB page: the id of the old GM drum channel (G_DRCH, inert since 1.0) */
    [G_RTYPE] = PE("TYPE", N_RTYPE, 2),         /* HALL at power-on since 1.2 (ROOM before; projects keep theirs) */
    /* inert: they set the GM drum part (level, reverb send), which is gone (drums are the DRUM engine
     * on any part). On no page; kept so the ids and G_COUNT, which the project format and the
     * editor protocol depend on, do not move */
    [G_DRLVL] = PD("-", F_INT, 0, 0, 0),
    [G_DRREV] = PD("-", F_INT, 0, 0, 0),
};

static const param_desc_t *track_desc(const track_t *t, uint32_t id)
{
    if (id >= P_E0 && id <= P_E7) {                   /* the engine asked for (t->engine follows after a fade) */
        const engine_t *e = ENGINES[eng_idx(t->eng_req)];
        const param_desc_t *d = e->desc ? e->desc(t, id - P_E0) : 0;   /* a mode-dependent label / names */
        return d ? d : &e->edit[id - P_E0];
    }
    if (id >= P_IA && id <= P_IC)                     /* the INSERT's values as its TYPE names them */
        return ins_desc(t->p[P_ITYPE], id - P_IA);
    if (a2_osc2_id(id) && ENGINES[eng_idx(t->eng_req)] == &ENG_ANALOG2)   /* ANALOG2's WAVE 2 (eng_analog2.c) */
        return &A2_OSC2[id - P_A2_CUT2];
    if (dl_id(id) && eng_idx(t->eng_req) == ENGI_DRUM)   /* DRUM's lanes' own values (eng_drum.c) */
        return dl_desc(id);
    if (t->p[P_ESYNC] && (id == P_ATK || id == P_DEC || id == P_REL))   /* ENV SYNC: note values (1.5, #175) */
        return &ESYNC_DESC[id == P_ATK ? 0 : id == P_DEC ? 1 : 2];
    return &TP[id];
}

/* the descriptor of parameter id for engine e without the engine's desc hook (the device display
 * only; range and default are the same): what the editor protocol, user presets and projects use */
static const param_desc_t *param_desc_of(uint32_t e, uint32_t id)
{
    if (a2_osc2_id(id) && ENGINES[e % NENGINES] == &ENG_ANALOG2)
        return &A2_OSC2[id - P_A2_CUT2];
    if (dl_id(id) && e % NENGINES == ENGI_DRUM)
        return dl_desc(id);
    return id >= P_E0 ? &ENGINES[e]->edit[id - P_E0] : &TP[id];
}

/* a retired F_ENUM value kept as an alias, so stored values stay valid: SAMPLE SET and GRAIN SRC 1, once
 * TRANH, and 4, once PERC (a SAMPLE sound of it loads as DRUM: core.h drum_from_perc), play PIANO
 * (tools/gen_samples.py SMP_SET_ORIG); DRUM KIT 1..3, once HAND CYM H+CYM, play 66 10 77 (eng_drum.c DK_PLAYS).
 * It shows the original's name; knobs step over it and the editor's SET lands on the original. -> the value v
 * stands for */
static int32_t enum_orig(const param_desc_t *d, int32_t v)
{
    if (d->names == N_DRUM_KIT)
        return v >= 0 && v < DK_COUNT ? (int32_t)DK_PLAYS[v] : v;
    return d->names == SMP_ALL_NAMES && v >= 0 && v < SMP_NSETS ? SMP_SET_ORIG[v] : v;
}

/* a stored value as the parameter takes it (projects, user presets, motion): inside d's range, and a retired
 * DRUM KIT (1..3) as the kit it plays, so KIT never holds one again. (SAMPLE / GRAIN's aliases keep their
 * number: they are what the sound was saved with, and play the original anyway.) FM6's SLOT is never stored as a
 * bank slot: 9..40 (1.4.1's B1..B32; 1.0.2's B1..B27 were 8..34) is 8, OWN, and the patch comes with what is loaded */
static int32_t param_fit(const param_desc_t *d, int32_t v)
{
    v = clamp(v, d->min, d->max);
    if (d->names == N_FM6_PATCH)
        return v > (int32_t)FM6_OWN ? (int32_t)FM6_OWN : v;
    return d->names == N_DRUM_KIT ? enum_orig(d, v) : v;
}

/* v is a value a knob passes over: an alias, or one of FM6's bank slots without a voice */
static int enum_skip(const param_desc_t *d, int32_t v)
{
    return enum_orig(d, v) != v || (d->names == N_FM6_PATCH && !fm6_slot_ok(v));
}
/* a knob moved an F_ENUM from `from` to v: past any value it skips in that direction; with none left to the end, the
 * last one it does not skip on the way from `from` (else `from`) */
static int32_t enum_step(const param_desc_t *d, int32_t from, int32_t v)
{
    int32_t dir = v > from ? 1 : -1, w = v;
    while (w != from && enum_skip(d, w))
        w = w + dir > d->max || w + dir < d->min ? from : w + dir;
    while (w == from && v != from && enum_skip(d, v))
        v -= dir;
    return w == from ? v : w;
}

/* #48: the note divisions in the order of their length, longest first (triplets between their neighbours), on the
 * knobs and the gauges; the stored values (N_DIV, N_SLDIV indices: projects, presets, the editor protocol) stay.
 * -> the shown order of d's values (index: position, entry: value), 0 = the values' own order */
static const uint8_t DIV_ORDER[10] = {9, 8, 7, 6, 0, 1, 4, 2, 5, 3};   /* 4BAR 2BAR 1/1 1/2 1/4 1/8 8T 1/16 16T 1/32 */
static const uint8_t SLDIV_ORDER[7] = {6, 0, 3, 1, 4, 2, 5};           /* 1/4 1/8 8T 1/16 16T 1/32 32T */
static const uint8_t DTIME_ORDER[13] = {9, 8, 7, 6, 12, 0, 10, 1, 11, 4, 2, 5, 3};   /* 4BAR 2BAR 1/1 1/2 1/4D 1/4 1/8D
                                                                                      * 1/8 1/16D 8T 1/16 16T 1/32 */
static const uint8_t *enum_order(const param_desc_t *d)
{
    return d->names == N_DIV ? DIV_ORDER : d->names == N_SLDIV ? SLDIV_ORDER : d->names == N_DTIME ? DTIME_ORDER : 0;
}
static int32_t enum_rank(const param_desc_t *d, int32_t v)   /* v's place in the shown order (+ min): the gauges */
{
    const uint8_t *o = enum_order(d);
    int32_t r;
    for (r = 0; o && r < d->max - d->min; r++)
        if (o[r] == v - d->min)
            break;
    return o ? r + d->min : v;
}
/* a knob turned `steps` (signed) from v: clamped, over the shown order, past aliases (enum_step) */
static int32_t param_turn(const param_desc_t *d, int32_t v, int32_t steps)
{
    const uint8_t *o = enum_order(d);
    if (o)
        return o[clamp(enum_rank(d, v) - d->min + steps, 0, d->max - d->min)] + d->min;
    if (d->names == ESYNC_NAMES) {                    /* ENV SYNC: a note value a step (the first value showing it) */
        int32_t k = clamp((int32_t)esync_idx(v) + steps, 0, ESYNC_N - 1);
        return (k * 128 + ESYNC_N - 1) / ESYNC_N;
    }
    return enum_step(d, v, clamp(v + steps, d->min, d->max));
}

#define EQ_NB 4u                         /* M-Vave-OP1, HOME > EQ: bands a track, FREQ steps, RESO steps (eq_set below) */
#define EQ_NF 121
#define EQ_NQ 18
#define DYN_NLIM 31                      /* M-Vave-OP1, HOME > MASTER: LIMIT's steps, -15.2 .. -0.2 dBFS (dyn_set below) */
#define DYN_LIM_DEF 20                   /* .. its default, -5.2 dBFS: fx.c LIM_T's 18000 */
#define DYN_GMAX 24                      /* .. GAIN's top, +12 dB in half dB */
FM1_FPU static int32_t dyn_rel_ms(int32_t r);   /* .. RELEASE r (0..100) in ms: 20 x 50^(r / 100), 141 at 50 */
static uint8_t fmt_named;        /* the last param_format was a name (F_ENUM, even "4"): ui_draw.c's digits do not roll it */

/* value string (<= 5 chars) and unit for a parameter value */
static void param_format(const param_desc_t *d, int32_t v, char *val, const char **unit)
{
    *unit = "";
    fmt_named = d->fmt == F_ENUM;
    switch (d->fmt) {
    case F_PCT:                                     /* a 0..100 range (SWG) is its value, others a share of 127 */
        fmt_int(val, d->max == 100 ? v : (v * 100 + 63) / 127);
        *unit = "%";
        break;
    case F_BIPCT:
        fmt_int(val, v * 100 / 64);
        if (v > 0) {
            char t[8];
            fmt_int(t, v * 100 / 64);
            val[0] = '+';
            str_cpy(val + 1, t, 6);
        }
        *unit = "%";
        break;
    case F_TIME: {
        uint32_t ms10 = TIME_MS_X10[v & 127];
        if (ms10 < 100u) {
            fmt_fix(val, (int32_t)ms10, 1);
            *unit = "ms";
        } else if (ms10 < 10000u) {
            fmt_int(val, (int32_t)((ms10 + 5u) / 10u));
            *unit = "ms";
        } else {
            fmt_fix(val, (int32_t)(ms10 / 100u), 2);
            if (ms10 >= 100000u)
                fmt_fix(val, (int32_t)(ms10 / 1000u), 1);
            *unit = "s";
        }
        break;
    }
    case F_LFOHZ: {
        uint32_t h = LFO_HZ_X100[v & 127];
        if (h < 1000u)
            fmt_fix(val, (int32_t)h, 2);
        else
            fmt_fix(val, (int32_t)(h / 10u), 1);
        *unit = "Hz";
        break;
    }
    case F_CUTOFF: {
        uint32_t h = CUTOFF_HZ[v & 127];
        if (h < 1000u) {
            fmt_int(val, (int32_t)h);
            *unit = "Hz";
        } else {
            fmt_fix(val, (int32_t)(h / 100u), 1);
            *unit = "kHz";
        }
        break;
    }
    case F_DB:
        if (v <= 0) {
            str_cpy(val, "OFF", 6);
        } else {
            fmt_fix(val, LEVEL_DB_X10[v], 1);
            *unit = "dB";
        }
        break;
    case F_SEMI:
        fmt_int(val, v);
        if (v > 0) {
            char t[8];
            fmt_int(t, v);
            val[0] = '+';
            str_cpy(val + 1, t, 6);
        }
        *unit = "st";
        break;
    case F_ENUM:
        str_cpy(val, d->names[v < d->min ? d->min : v > d->max ? d->max : v], 6);
        if (d->unit)
            *unit = d->unit;
        break;
    case F_BPM:
        fmt_int(val, v);
        *unit = "BPM";
        break;
    case F_NOTE:
        str_cpy(val, N_NOTE[v % 12], 6);
        break;
    case F_ONOFF:
        str_cpy(val, N_ONOFF[v ? 1 : 0], 6);
        break;
    case F_STEPS:
        fmt_int(val, v);
        *unit = v < 100 ? "STEP" : "";               /* (M-Vave-OP1: LEN 100..128 fills a card on its own) */
        break;
    case F_EQHZ: {                                   /* M-Vave-OP1, EQ: 21.2 Hz, 106 Hz, 1.06 kHz, 10.6 kHz */
        uint32_t h = EQ_HZ_X10[clamp(v, 0, EQ_NF - 1)];
        if (h < 1000u)
            fmt_fix(val, (int32_t)h, 1);
        else if (h < 10000u)
            fmt_int(val, (int32_t)(h / 10u));
        else if (h < 100000u)
            fmt_fix(val, (int32_t)(h / 100u), 2);
        else
            fmt_fix(val, (int32_t)(h / 1000u), 1);
        *unit = h < 10000u ? "Hz" : "kHz";
        break;
    }
    case F_HDB: {                                    /* .. half dB: -12.0 .. +12.0, 0.0 (fmt_fix: .5) */
        int32_t a = (v < 0 ? -v : v) * 5;
        char *p = val;
        if (v)
            *p++ = v < 0 ? '-' : '+';
        fmt_int(p, a / 10);
        p += str_len(p);
        *p++ = '.';
        *p++ = (char)('0' + a % 10);
        *p = 0;
        *unit = "dB";
        break;
    }
    case F_EQQ:                                      /* .. a Q: 0.71 */
        fmt_fix(val, EQ_Q_X100[clamp(v, 0, EQ_NQ - 1)], 2);
        *unit = "Q";
        break;
    case F_DYNMS:                                    /* M-Vave-OP1, MASTER: RELEASE, 20 .. 1000 ms */
        fmt_int(val, dyn_rel_ms(v));
        *unit = "ms";
        break;
    case F_LIMDB: {                                  /* .. LIMIT: -15.2 .. -0.2 dBFS in half dB, -5.2 (LIM_T) */
        int32_t a = 52 - 5 * (clamp(v, 0, DYN_NLIM - 1) - DYN_LIM_DEF);   /* (tenths of a dB under full scale) */
        char *p = val;
        *p++ = '-';
        fmt_int(p, a / 10);
        p += str_len(p);
        *p++ = '.';
        *p++ = (char)('0' + a % 10);
        *p = 0;
        *unit = "dB";
        break;
    }
    default:
        if (d->names) {                               /* F_INT with a 0-terminated name list: the range */
            uint32_t k = 0;                           /* split evenly over the names (engine desc hooks) */
            while (d->names[k])
                k++;
            str_cpy(val, d->names[(uint32_t)(clamp(v, d->min, d->max) - d->min) * k / (uint32_t)(d->max - d->min + 1)], 6);
        } else {
            fmt_int(val, v);
        }
        if (d->unit)
            *unit = d->unit;
        break;
    }
}

/* ------------------------------------------------------------ pages --- */
enum { FAM_HOME, FAM_ENV, FAM_LFO, FAM_FX, FAM_SCL, FAM_EDIT, FAM_GLO, FAM_SAVE, FAM_ARP, FAM_SEQ, FAM_TRK,
       FAM_COUNT };
enum { SC_TRACK, SC_GLOBAL, SC_ENGINE, SC_STEP, SC_TRK };   /* SC_TRK: the TRACKS page (ui_input.c tracks_edit) */
enum { GR_NONE, GR_ADSR, GR_LFO, GR_STEPS, GR_ARP, GR_SCALE, GR_FX, GR_ROLL, GR_BROWSE, GR_SLOTS, GR_USER, GR_TRK,
       GR_SLCR, GR_MOD, GR_PATS, GR_SONG, GR_TOOLS,   /* (GR_TOOLS: retired, its CLEAR and INIT on their pages, fa3884a) */
       GR_CHORD, GR_EVENTS,
       GR_FMOP, GR_FMOP2, GR_FMENV, GR_INS,     /* (GR_STEPS: SEQ TOOLS' knobs; GR_FMOP..: FM6's operator pages, ui_fm6op.c) */
       GR_KEY,                                  /* M-Vave-OP1: GLO > KEY (key.c, ui_graph.c graph_key) */
       GR_FXT, GR_FXT2,                         /* .. FX > FX TRACKS (fxtrack.c, ui_graph.c graph_fxt); FX TRACKS 2
                                                 * (retired: its CLEARs are FX TRACKS' EDIT and the FX layer's, fa3884a) */
       GR_FX1, GR_CLOUD,                        /* .. FX > FX1 (the delay bus's TYPE), CLOUD (fx1.c, ui_graph.c graph_fx1) */
       GR_CSET,                                 /* .. (retired: SCL > CSET, now SCL > CHORD's sets) */
       GR_CHO,                                  /* .. FX > CHORUS: TYPE and FDBK of its own (fx.c chos) */
       GR_DLANE,                                /* .. EDIT > SOUNDS: a DRUM lane's own values (eng_drum.c dl_get) */
       GR_VDL, GR_VDLP, GR_VDLE, GR_VDP, GR_VDP2, GR_SHIM,   /* .. EDIT > VDRUM's part pages (ui_vdrum.c), in this order */
       GR_EQ,                                   /* .. HOME > EQ: the selected track's four bands (eq.c, ui_eq.c) */
       GR_DYN,                                  /* .. HOME > MASTER: the master's dynamics (dyn.c, ui_dyn.c) */
       GR_ARPH,                                 /* .. ARP > J-6: the J-6's phrases (j6phrase.c, ui_pages.c) */
       GR_FXLVL,                                /* .. FX > MIX 2: the REVERB's feeds and level (fx_lvl) */
       GR_N };                                  /* (the count: new kinds go before it) */

typedef struct {
    const char *title;
    uint8_t fam, scope, graph;
    uint8_t id[4];               /* param ids; 0xFF = empty slot */
    const struct page_ops *ops;  /* M-Vave-OP1: the page's own code (below; 0: none) */
} page_t;
/* M-Vave-OP1: a page's own code, in one place (ui_pages.c) instead of a test of its GR_* in each shared function that
 * treats it differently (tools/ui_pages.py lists the tests still left). Every member may be 0: the shared code's
 * default. The ops are declared here (PAGES points at them) and defined in ui_pages.c, included last by the UI; a
 * build without the UI's drawing and input (the storage tests, the sound tests) leaves them zero: tentative
 * definitions, no warning in C */
typedef struct page_ops {
    uint16_t flags;              /* PG_* */
    uint8_t acts;                /* an action page's action columns, a bit each (ui.c act_cols) */
    uint8_t act_col;             /* .. the one OCT+ does, 1..5 (act_col; 5: none of the four, the page's own); 0: picked */
    uint8_t hot;                 /* the columns a turned knob lights (ui_input.c ui_input) besides page_desc's */
    const param_desc_t *(*desc)(uint32_t slot, int16_t **valp);   /* KNOB slot's value and its descriptor, the page's
                                                                     * own (page_desc) */
    void (*knob)(uint32_t slot, int32_t steps);    /* KNOB slot turned (ui_input.c edit_param) */
    void (*enter)(void);                           /* the page opened (ui.c page_entered) */
    void (*cards)(void);                           /* the four cards (ui_draw.c draw_columns) */
    void (*draw)(const track_t *t, uint16_t c);    /* the panel (ui_graph.c draw_graph) */
    uint32_t (*sig)(uint32_t h);                   /* h with everything the panel draws mixed in (graph_signature) */
    const char *(*act_name)(uint32_t c);           /* action column c's name (ui.c act_name) */
    int (*act_ready)(uint32_t c);                  /* .. it can run (act_ready) */
    void (*act_do)(uint32_t c);                    /* .. OCT+ (ui_input.c act_do) */
    uint32_t (*icon)(void);                        /* the icon before the title in the footer (icons.c page_icon) */
    void (*title_short)(char *ti, uint32_t n);     /* the footer's title cut where the sound's name would be (ui_draw.c) */
    void (*title_add)(char *ti);                   /* .. something after the page's name (ui_graph.c page_title: KEY S3) */
    void (*edit)(void);                            /* EDIT tapped (ui_input.c page_tap) */
    uint32_t (*edit_state)(void);                  /* .. its footer key: 0 none, 1 dim, 2 lit (ui_draw.c foot_rename) */
    const char *edit_word;                         /* .. its word there (0: "NAME") */
    int (*rec)(uint32_t bit);                      /* REC tapped for track bit (ui_input.c rec_tap): 1 the arming
                                                    * changed, 0 not (said why), -1 not the page's: the track's */
} page_ops_t;
enum {
    PG_LIST = 1,                 /* MENU > LARGE keeps the cards and the panel as on a list page (ui.c large_kind) */
    PG_K1 = 2,                   /* the PRESETS knob turns KNOB 1 (ui_input.c presets_turn) */
    PG_ACT_FIXED = 4,            /* the action is the page's, no knob picks one: OCT- goes back (ui_input.c, ui_draw.c) */
    PG_PAT_KEYS = 8,             /* the white keys pick the selected track's pattern, none sounds (ui.c pat_keys_on: SEQ >
                                  * PATTERN; M-Vave-OP1 1.2 .. this: the song chain's A..D) */
    PG_NO_MOM = 16,              /* its knobs are its own: no MOMENTARY on them (ui_input.c mom_turn) */
    PG_SLOTS = 32,               /* the keys pick a slot, OCT+ saves, OCT- loads; no knob action, the PRESETS knob nothing
                                  * (ui.c slots_keys_on, ui_input.c slots_keys, slots_oct) */
    PG_USER_SLOTS = 64,          /* .. the slots are user presets (two banks of 16), else the four projects */
    PG_ENTRY = 128,              /* its family's button opens it, not the page last shown (ui.c open_family: PROJECT) */
    PG_ROOT_KEYS = 256,          /* the keys play the roots of a key run, REC arms its recording (ui.c key_keys_on: KEY) */
    PG_LANE_REC = 512            /* REC arms the selected FX lane, its LED says so (ui.c fxt_page: FX TRACKS) */
};
static const page_ops_t EQ_OPS, DYN_OPS, PATN_OPS, PATS_OPS, EVENTS_OPS, BROWSE_OPS, SLOTS_OPS, USER_OPS, KEY_OPS, FXT_OPS,
                        ARPH_OPS;
                                 /* (ui_pages.c) */
static const page_ops_t *page_ops(const page_t *pg)
{
    static const page_ops_t none;
    return pg->ops ? pg->ops : &none;
}

/* Global SHIMMER settings live in the project extras; G_* ids stay fixed on the wire. The ISR reads the four a block at
 * a time (fx.c shimmer_bus): a knob writes one, a project all four whole (opstore.c xtra_misc, tests/torn_test.c). */
static int16_t shim_p[4] = {90, 60, 12, 127};          /* SIZE, DAMP, semitones, feedback */
/* M-Vave-OP1: MIX 2, what the REVERB takes (fx.c chain_reverb), kept with the project's extras (opstore.c): 0 CHORUS,
 * 1 SHIMMER, 2 DELAY: how much of that bus's wet goes into the REVERB as well (0: the buses side by side, a new
 * project's; full: as the serial chain of before gave it); 3 REVERB: the level of its whole input. The ISR reads them a
 * block at a time. */
#define FX_LVL_DEF 127
static int16_t fx_lvl[4] = {0, 0, 0, FX_LVL_DEF};
static const param_desc_t LVL_DESC[4] = {
    PD("CHR", F_PCT, 0, 127, 0), PD("SHR", F_PCT, 0, 127, 0),
    PD("DEL", F_PCT, 0, 127, 0), PD("REV", F_PCT, 0, 127, FX_LVL_DEF)
};
static const param_desc_t SHIM_DESC[4] = {
    PD("SIZE", F_PCT, 0, 127, 90), PD("DAMP", F_PCT, 0, 127, 60),
    PD("PITCH", F_SEMI, -12, 24, 12), PD("FDBK", F_PCT, 0, 127, 127)
};
/* M-Vave-OP1, HOME > EQ (the tap after CLOCK): each track's four bands, the track's (as LEVEL and PAN: a sound loaded
 * keeps them) and the project's (its extras, opstore.c XTRA_V9), not automated. A band: FREQ, one of the 121 steps of
 * gen_tables.py EQ_HZ_X10 (20 Hz .. 20 kHz); GAIN in half dB (-24..24: -12 .. +12 dB) of a shelf or a bell; TYPE (EQT_*:
 * stored, append-only); RESO, a LP / HP's Q (EQ_QV, 18 steps; 2: 0.71), its own value so a type changed and back
 * keeps both. Main loop only: eq.c eq_poll hands what changed to the audio ISR as coefficients. The defaults: a
 * LOW SHELF at 100 Hz, BELLs at 500 Hz and 2 kHz, a HIGH SHELF at 8 kHz, all at 0 dB (flat: the ISR does nothing) */
enum { EQT_LSHF, EQT_BELL, EQT_HSHF, EQT_LP, EQT_HP, EQT_N };
typedef struct { int16_t f, g, ty, q; } eq_band_t;
#define EQ_DEF_INIT {{28, 0, EQT_LSHF, 2}, {56, 0, EQT_BELL, 2}, {80, 0, EQT_BELL, 2}, {104, 0, EQT_HSHF, 2}}
static const eq_band_t EQ_DEF[EQ_NB] = EQ_DEF_INIT;
static eq_band_t eq_set[NTRK][EQ_NB] = {EQ_DEF_INIT, EQ_DEF_INIT, EQ_DEF_INIT, EQ_DEF_INIT};
static int16_t eq_ui_band;                           /* KNOB 1: the band KNOB 2..4 edit (0..3) */
static const char *const N_EQBAND[] = {"1", "2", "3", "4"};
static const char *const N_EQT[] = {"L.SHF", "BELL", "H.SHF", "LP", "HP"};
static const param_desc_t EQ_DESC[5] = {
    {"BAND", F_ENUM, 0, EQ_NB - 1, 0, N_EQBAND, 0}, PD("FREQ", F_EQHZ, 0, EQ_NF - 1, 56),
    PD("GAIN", F_HDB, -24, 24, 0), {"TYPE", F_ENUM, 0, EQT_N - 1, EQT_BELL, N_EQT, 0}, PD("RESO", F_EQQ, 0, EQ_NQ - 1, 2)
};
static void eq_defaults(void)                        /* (a new project; one without them) */
{
    uint32_t k;
    for (k = 0; k < NTRK; k++)
        memcpy(eq_set[k], EQ_DEF, sizeof EQ_DEF);
}
static int eq_pass(const eq_band_t *b) { return b->ty == EQT_LP || b->ty == EQT_HP; }   /* (KNOB 3: RESO, not GAIN) */
/* M-Vave-OP1, HOME > MASTER (the tap after EQ): the master's dynamics (dyn.c), the project's (its extras, opstore.c
 * XTRA_V10), not automated. COMP 0..100 % (0: no compressor), RELEASE 0..100 (20 ms .. 1 s, dyn_rel_ms; the attack
 * follows), LIMIT the limiter's threshold in half-dB steps (DYN_LIM_DEF: fx.c LIM_T, the threshold of before), GAIN
 * the make-up in half dB (0 .. +12 dB). Main loop only: dyn.c dyn_poll hands what changed to the audio ISR. The
 * defaults (and every project of before): no compressor, the limiter as it always was */
enum { DYN_COMP, DYN_REL, DYN_LIM, DYN_GAIN, DYN_N };
#define DYN_DEF_INIT {0, 50, DYN_LIM_DEF, 0}
static const int16_t DYN_DEF[DYN_N] = DYN_DEF_INIT;
static int16_t dyn_set[DYN_N] = DYN_DEF_INIT;
static const param_desc_t DYN_DESC[DYN_N] = {
    PD("COMP", F_PCT, 0, 100, 0), PD("RELEASE", F_DYNMS, 0, 100, 50), PD("LIMIT", F_LIMDB, 0, DYN_NLIM - 1, DYN_LIM_DEF),
    PD("GAIN", F_HDB, 0, DYN_GMAX, 0)
};
static void dyn_defaults(void) { memcpy(dyn_set, DYN_DEF, sizeof DYN_DEF); }   /* (a new project; one without them) */
FM1_FPU static int32_t dyn_rel_ms(int32_t r)
{
    return (int32_t)(20.0f * acid_exp2((float)clamp(r, 0, 100) * 0.05643856f) + 0.5f);
}
static const page_t PAGES[] = {
    {"ENV", FAM_ENV, SC_TRACK, GR_ADSR, {P_ATK, P_DEC, P_SUS, P_REL}, 0},
    {"ENV DEST", FAM_ENV, SC_TRACK, GR_NONE, {P_ED_FLT, P_ED_PIT, P_ED_SHP, P_ESYNC}, 0},   /* (P_ED_FX: nothing reads it);
                                                                             * 1.5: ESYNC, ENV's times as note values */
    {"LFO", FAM_LFO, SC_TRACK, GR_LFO, {P_LRATE, P_LWAVE, P_LPHASE, P_LFADE}, 0},
    {"LFO 2", FAM_LFO, SC_TRACK, GR_LFO, {P_LSYNC, P_LTRIG, P_LPOL, 0xFF}, 0},   /* 1.2: SYNC TRIG POL */
    {"LFO DEST", FAM_LFO, SC_TRACK, GR_NONE, {P_LD_PIT, P_LD_FLT, P_LD_SHP, P_LD_AMP}, 0},
    {"MOD", FAM_LFO, SC_TRACK, GR_MOD, {0xFF, P_M1SRC, P_M1DST, P_M1AMT}, 0},   /* KNOB 1: the slot (mod_ui_slot) */
    /* FX: MIX, four track sends (CHO SHIM DLY REV), the chain's levels (MIX 2), the DRIVE (TYPE and its three values), then
     * the shared CHORUS, SHIMMER, DELAY and REVERB settings, SLICER and FX TRACKS. The four buses run side by side; MIX 2
     * says what the REVERB takes of the other three (fx.c). The hidden pages retain the remaining CLOUD / FX TRACK values. */
    {"MIX", FAM_FX, SC_TRACK, GR_FX, {P_CHOR, P_SHIM, P_DLY, P_REV}, 0},   /* M-Vave-OP1: FX's first card (was "FX") */
    {"MIX 2", FAM_FX, SC_GLOBAL, GR_FXLVL, {0xFF, 0xFF, 0xFF, 0xFF}, 0},   /* M-Vave-OP1: the REVERB's feeds, its level (fx_lvl) */
    {"DRIVE", FAM_FX, SC_TRACK, GR_INS, {P_ITYPE, P_IA, P_IB, P_IC}, 0},   /* M-Vave-OP1: the track's DRIVE (fx.c) */
    {"CHORUS", FAM_FX, SC_GLOBAL, GR_CHO, {0xFF, G_CRATE, G_CDEPTH, 0xFF}, 0},   /* M-Vave-OP1: TYPE RATE DEPTH FDBK */
    {"SHIMMER", FAM_FX, SC_GLOBAL, GR_SHIM, {0xFF, 0xFF, 0xFF, 0xFF}, 0},
    {"DELAY", FAM_FX, SC_GLOBAL, GR_FX1, {0xFF, 0xFF, 0xFF, 0xFF}, 0},
    {"REVERB", FAM_FX, SC_GLOBAL, GR_NONE, {G_RTYPE, G_RSIZE, G_RDAMP, 0xFF}, 0},   /* (stored TYPE 3: a HALL) */
    {"SLICER", FAM_FX, SC_TRACK, GR_SLCR, {P_SLCR, P_SLPAT, P_SLRATE, P_SLDEPTH}, 0},
    {"FX TRACKS", FAM_FX, SC_GLOBAL, GR_FXT, {0xFF, 0xFF, 0xFF, 0xFF}, &FXT_OPS},
    {"DLY", FAM_FX, SC_GLOBAL, GR_NONE, {G_DTIME, G_DFDBK, G_DCOLOR, G_DMIX}, 0},   /* (hidden: all the DELAY's) */
    {"CLOUD", FAM_FX, SC_GLOBAL, GR_CLOUD, {0xFF, 0xFF, 0xFF, 0xFF}, 0},   /* (hidden: all the CLOUD's) */
    {"SCL", FAM_SCL, SC_TRACK, GR_SCALE, {P_ROOT, P_SCALE, P_QUANT, P_TRANS}, 0},
    /* SCL again: the chord keys (chord.c). M-Vave-OP1: KNOB 1 CHRD goes on past POW into the chord sets after the Roland
     * J-6's, SET 1 .. 100 (cset.c; ui_input.c chrd_turn), KNOB 3 GENRE steps through them (chrd_genre); the panel the
     * shape or the set and the chord played (ui_graph.c graph_chord, graph_cset) */
    {"CHORD", FAM_SCL, SC_TRACK, GR_CHORD, {P_CHRD, P_VOIC, 0xFF, 0xFF}, 0},
    {"EDIT 1", FAM_EDIT, SC_ENGINE, GR_NONE, {P_E0, P_E1, P_E2, P_E3}, 0},
    {"EDIT 2", FAM_EDIT, SC_ENGINE, GR_NONE, {P_E4, P_E5, P_E6, P_E7}, 0},
    {"FILTER", FAM_EDIT, SC_TRACK, GR_NONE, {P_FTYPE, P_E4, P_E5, P_E7}, 0},   /* ANALOG only (1.5, #104): TYPE CUT RES KTR */
    {"WAVE 2", FAM_EDIT, SC_TRACK, GR_NONE, {P_A2_CUT2, P_A2_RES2, P_A2_LFO2, P_A2_RATE2}, 0},   /* ANALOG2 only: its third row */
    {"LANES", FAM_EDIT, SC_TRACK, GR_NONE, {P_LN0, P_LN1, P_LN2, P_LN3}, 0},   /* DRUM only: the lane levels */
    {"LANES 2", FAM_EDIT, SC_TRACK, GR_NONE, {P_LN4, P_LN5, P_LN6, P_LN7}, 0},
    {"SOUNDS", FAM_EDIT, SC_TRACK, GR_DLANE, {0xFF, 0xFF, 0xFF, 0xFF}, 0},   /* M-Vave-OP1, DRUM only: a key picks the lane,
                                                                           * KNOB 1..4 its TUNE DECAY TONE SOUND */
    {"OPERATOR", FAM_EDIT, SC_TRACK, GR_FMOP, {0xFF, 0xFF, 0xFF, 0xFF}, 0},    /* FM6 only: KNOB 1 the operator, then its */
    {"OP ENV", FAM_EDIT, SC_TRACK, GR_FMENV, {0xFF, 0xFF, 0xFF, 0xFF}, 0},     /* bytes of the track's patch (ui_fm6op.c): */
    {"OPERATOR 2", FAM_EDIT, SC_TRACK, GR_FMOP2, {0xFF, 0xFF, 0xFF, 0xFF}, 0}, /* CRS FINE LEVEL / STG RATE LEVEL / MODE DTUN VEL */
    /* M-Vave-OP1: VDRUM only, the part struck last (ui_vdrum.c): LYR SRC MOD EG / LYR PITCH MAMT MRAT / LYR ATK REL LVL /
     * BIT FOLD DRV GAIN / SEND CHOK */
    {"LAYER", FAM_EDIT, SC_TRACK, GR_VDL, {0xFF, 0xFF, 0xFF, 0xFF}, 0},
    {"LAYER PITCH", FAM_EDIT, SC_TRACK, GR_VDLP, {0xFF, 0xFF, 0xFF, 0xFF}, 0},
    {"LAYER ENV", FAM_EDIT, SC_TRACK, GR_VDLE, {0xFF, 0xFF, 0xFF, 0xFF}, 0},
    {"PART", FAM_EDIT, SC_TRACK, GR_VDP, {0xFF, 0xFF, 0xFF, 0xFF}, 0},
    {"PART 2", FAM_EDIT, SC_TRACK, GR_VDP2, {0xFF, 0xFF, 0xFF, 0xFF}, 0},
    {"OP1 ENV", FAM_EDIT, SC_TRACK, GR_ADSR, {P_FM1_ATK, P_FM1_DEC, P_FM1_SUS, P_FM1_REL}, 0},
    {"OP2 ENV", FAM_EDIT, SC_TRACK, GR_ADSR, {P_FM2_ATK, P_FM2_DEC, P_FM2_SUS, P_FM2_REL}, 0},
    {"OP3 ENV", FAM_EDIT, SC_TRACK, GR_ADSR, {P_FM3_ATK, P_FM3_DEC, P_FM3_SUS, P_FM3_REL}, 0},
    {"OP4 ENV", FAM_EDIT, SC_TRACK, GR_ADSR, {P_FM4_ATK, P_FM4_DEC, P_FM4_SUS, P_FM4_REL}, 0},
    {"OP LEVEL", FAM_EDIT, SC_TRACK, GR_NONE, {P_FM1_LEVEL, P_FM2_LEVEL, P_FM3_LEVEL, P_FM4_LEVEL}, 0},
    {"VOICE", FAM_EDIT, SC_TRACK, GR_NONE, {P_VOICE, P_GLIDE, P_GLMODE, P_PRIO}, 0},
    {"VOICE 2", FAM_EDIT, SC_TRACK, GR_NONE, {P_ALLOC, P_DETUNE, P_SPRD, 0xFF}, 0},
    /* 1.2 (Discussion #153): a family's pages go round in this order, a tap of its button each (ui.c open_family) */
    /* M-Vave-OP1: GLO's page the KEY (key.c): KNOB 1 BAR, 2 ROOT, 3 LEN, 4 ON; a key sets the bar's root (its only
     * one since the chains of project slots moved to SEQ > PATTERN, below) */
    {"KEY", FAM_GLO, SC_GLOBAL, GR_KEY, {0xFF, 0xFF, 0xFF, 0xFF}, &KEY_OPS},
    /* SAVE's taps (1.5, #173): USER (SAVE from another page: the quick save, SAVE OCT+ OCT+), PRESETS (the engines and
     * sounds one tap on; up to 1.4.1 the last), PHRASES, PROJECT, TOOLS */
    {"PROJECT", FAM_SAVE, SC_GLOBAL, GR_SLOTS, {G_SLOT, 0xFF, G_LOAD, G_SAVE}, &SLOTS_OPS},   /* M-Vave-OP1: SAVE's first (the keys pick) */
    {"USER", FAM_SAVE, SC_GLOBAL, GR_USER, {0xFF, 0xFF, 0xFF, 0xFF}, &USER_OPS},       /* user presets: SLOT LOAD ERASE SAVE */
    {"PRESETS", FAM_SAVE, SC_GLOBAL, GR_BROWSE, {0xFF, 0xFF, 0xFF, 0xFF}, &BROWSE_OPS},   /* browser: PRESETS knob / KNOB 1 */
    {"PHRASES", FAM_SAVE, SC_GLOBAL, GR_PATS, {0xFF, 0xFF, 0xFF, 0xFF}, &PATS_OPS},    /* pattern loader: PAT LOAD (ui.c pat_load);
                                                                             * the tap after PRESETS (up to 1.1.5 SEQ's) */
    {"ARP", FAM_ARP, SC_TRACK, GR_ARP, {P_AMODE, P_ARATE, P_AOCT, P_AGATE}, 0},
    {"ARP 2", FAM_ARP, SC_TRACK, GR_ARP, {P_ASWING, P_APROB, P_AHOLD, P_AORDER}, 0},   /* (M-Vave-OP1: one screen with ARP) */
    {"J-6", FAM_ARP, SC_TRACK, GR_ARPH, {P_ASTYLE, P_AVAR, P_J6SNAP, P_AHOLD}, &ARPH_OPS},   /* M-Vave-OP1: the J-6's
                                                                             * phrases instead of the arp (HOLD: ARP 2's) */
    {"STEP", FAM_SEQ, SC_STEP, GR_ROLL, {0, 1, 2, 3}, 0},
    {"DETAIL", FAM_SEQ, SC_STEP, GR_ROLL, {0, 1, 2, 3}, 0},   /* 1.5.1 (#199): the cursor step's CHANCE RATCH NUDGE VEL
                                                             * (ui.c detail_on, ui_input.c sd_turn) */
    {"AUTOMATION", FAM_SEQ, SC_TRACK, GR_EVENTS, {0xFF, 0xFF, 0xFF, 0xFF}, &EVENTS_OPS},  /* the locks, events, CHANCE and RATCH as a
                                                                             * list, PLAY and CLEAR (ui_events.c) */
    /* M-Vave-OP1: SEQ's last page, the patterns the scene playing's tracks play (ui_pages.c PATN_OPS, scene.c scb.off,
     * docs/PATTERN_PLAN.md). Up to now the song of project slots A..D (from 1.2 GLO's SONG): stored chains still load and
     * save, the editor (ED_SONG) still edits and plays them, the device's own page no longer does. After the step pages, so SEQ and
     * its layer (ui_layer.c page_first) still open on STEP; not a step page (ui.c page_entered: song.seq_mode stays 0) */
    {"PATTERN", FAM_SEQ, SC_GLOBAL, GR_SONG, {0xFF, 0xFF, 0xFF, 0xFF}, &PATN_OPS},
    /* HOME's pages (1.2): HOME tapped on HOME the MIXER (up to 1.1.5 GLO's; LEVEL PAN REV MUTE), again CLOCK (up to 1.1.5
     * GLO > GLOBAL; its TUNE is MENU > AUDIO's now), again HOME (ui.c home_tap). M-Vave-OP1: EQ and MASTER after CLOCK */
    {"MIXER", FAM_TRK, SC_TRK, GR_TRK, {0, 1, 2, 3}, 0},
    {"CLOCK", FAM_TRK, SC_GLOBAL, GR_NONE, {G_BPM, 0xFF, G_CLOCK, 0xFF}, 0},   /* (M-Vave-OP1: SWG per track only) */
    {"EQ", FAM_TRK, SC_GLOBAL, GR_EQ, {0xFF, 0xFF, 0xFF, 0xFF}, &EQ_OPS},   /* M-Vave-OP1: the selected track's (eq_set) */
    {"MASTER", FAM_TRK, SC_GLOBAL, GR_DYN, {0xFF, 0xFF, 0xFF, 0xFF}, &DYN_OPS},   /* M-Vave-OP1: the project's (dyn_set) */
};
#define NPAGES (sizeof(PAGES) / sizeof(PAGES[0]))
static uint8_t mod_ui_slot;      /* the MOD page: the matrix slot (0..3) KNOB 2..4 edit */

static const param_desc_t *page_desc(const page_t *pg, uint32_t slot, int16_t **valp)
{
    uint32_t id = pg->id[slot];
    if (pg->graph == GR_SHIM) {
        *valp = &shim_p[slot];
        return &SHIM_DESC[slot];
    }
    if (page_ops(pg)->desc)                           /* M-Vave-OP1: a page with values of its own (EQ) */
        return page_ops(pg)->desc(slot, valp);
    if (pg->graph == GR_FXLVL) {
        *valp = &fx_lvl[slot & 3u];
        return &LVL_DESC[slot & 3u];
    }
    if (id == 0xFFu) {
        *valp = 0;
        return 0;
    }
    if (pg->scope == SC_STEP || pg->scope == SC_TRK) {
        *valp = 0;
        return 0;
    }
    if (pg->scope == SC_GLOBAL) {
        *valp = &song.g[id];
        return &GP[id];
    }
    if (pg->graph == GR_MOD)                          /* SRC DST AMT of the slot shown */
        id += 3u * mod_ui_slot;
    *valp = &TSEL->p[id];
    return track_desc(TSEL, id);
}
