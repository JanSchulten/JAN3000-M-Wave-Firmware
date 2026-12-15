/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 M-Vave-OP1 contributors */
/* SCENES (M-Vave-OP1): 16 patterns in a project, as the OP-Z's, picked while they play (SEQ held + a white key; SEQ +
 * OCT+ / OCT- the next / the one before; SEQ + OCT+ held a copy into the next free one, SEQ + OCT- held the one playing
 * cleared: ui_layer.c). A scene is what
 * the SONG chain calls a pattern (song_chain.c chain_pattern_t): the four tracks' steps, their LEN DIV SWING GATE and
 * QUANTIZE, the automation and the locks, the two FX TRACKS, and GLO > KEY's run (key.c: a scene has one of its own when it
 * holds anything or its KEY was set for it, key_own; one without takes the KEY playing). The sounds, the mixer, ARP,
 * SCL, FX1 and the song stay the project's.
 * The scene playing is where the music always was (trk[].step and p[], motion, fxt_lane): every page, tool, undo,
 * recording, save and the autosave work on it as before, and a project saved by Felucca or an older M-Vave-OP1 is its
 * scene 1. The other fifteen wait in the bank (scb, in the pool), packed one after the other in scene order
 * (scn_encode: a track's timing; a step only where it differs from an empty one (SCN_REST), and of it only the bytes
 * that do; the automation's records; the lanes' used steps). An empty scene takes no byte, and takes the timing of the
 * one it is reached from. SCN_CAP bytes in all: a scene of four 16-step parts takes ~250 .. 500 B, the densest
 * possible of 64 steps ~3.9 KB, of 128 (SCN_F_WIDE) ~8 KB: more than the bank holds, so a pick says SCENE MEMORY FULL.
 * A pick (scene_queue): the main loop unpacks the scene into the buffer (SCN_BUF: the SONG chain's first source, free
 * while no song plays; songs and scene picks exclude each other) and then, stopped, swaps it in at once (with the
 * interrupts off); playing, the ISR swaps it where the pattern ends (SCN_END): at the end of a loop of the scene's
 * longest track that holds a note or a hit (scene_clock; none: track 1), as a SONG section ends on its clock track
 * (song_chain.c chain_tick), the sample's remainder carried so the grid does not drift. With MENU > CONTROL > SCENE CHANGE
 * NEXT BAR (scn_bar) it swaps at the next bar line of the transport instead (the click's 4/4 bar of 1/16s, seq.c
 * clk_bar_end), whatever the tracks' lengths: the scene it brings starts from step 1 there. A swap first measures the scene
 * that leaves (scn_encode, no output): if it does not fit what the bank has for it (scn.room) the pick is dropped
 * (scn.full: "SCENE MEMORY FULL") and nothing is lost. Then the sequenced notes are released and the automated values
 * go back (as at a SONG section), the buffer and the tracks trade places (steps, timing, automation, lanes), and every
 * track and lane starts from its step 1. The buffer then holds the scene left: scene_poll packs it into the bank and
 * drops the bank's copy of the one now playing. Kept with the project: opstore.c (USR2's flash). */
/* M-Vave-OP1, SEQ > PATTERN (the K.O. II's patterns, docs/PATTERN_PLAN.md): each track has 16 patterns, pattern n of
 * track k being what bank entry n holds on track k (scene n's, as before), and each scene names the pattern each of its
 * tracks plays (scb.off: 0 its own, so every project of before plays as it did). Two scenes on one pattern play the same
 * music: an edit in one is heard in the other. A scene's record (its FX TRACKS and KEY) stays its own (entry n). The
 * tracks hold the four patterns of the scene playing and its record; the bank lacks exactly those parts (its entries pack
 * them empty: before, the scene playing's whole entry). A switch trades only the parts that change (scn.keep: a track on
 * the same pattern in both scenes keeps its music and automation), scene_done packs the parts that left into their
 * entries and empties the ones that came; SEQ > PATTERN's knobs trade one track at once, where it plays (scene_pat_set).
 * Kept with the bank (opstore.c: version 2 of its header, written only while a scene plays a pattern not its own;
 * firmware before refuses it, as a bank with a scene's own KEY) */
#define SCN_N 16u
#define SCN_CAP 7880u                             /* the bank's bytes: a flash copy's two sectors less its commit page and
                                                  * the bank's header (opstore.c scb_hdr_t, 52 B), 4-aligned */
#define SCN_PARTS 5u                              /* a scene's parts: its tracks' patterns (0..3) and its record */
#define SCN_REC 4u
#define SCN_MAPB (SCN_N * NTRK / 2u)               /* the table in the bank's header (opstore.c): a nibble a scene's track */
#define SCN_CAP2 (SCN_CAP - SCN_MAPB)              /* .. the bank's bytes while it is written (its header that much longer) */
#define SCN_OVH (1u + 5u * NTRK + 2u + 2u + KEY_BARS)   /* the bytes an entry packing nothing takes once it holds a part, at
                                                  * most: its flags, the tracks' timing, the automation's count, a KEY */
#define SCN_BUF (&chain.source[0])                /* the scene waiting, after a swap the one left (no song plays) */
#define SCN_TMP (&chain.source[1])                /* an entry unpacked to change it (main loop; no song plays) */
enum { SCN_IDLE, SCN_END };
static uint8_t scn_bar;                           /* main (ui.c rp_apply, MENU > SCENE CHANGE): 1 NEXT BAR, 0 AT END */
/* M-Vave-OP1, SEQ > SCENE SONG: the project's scenes one after another, each `repeat` times (a pass: the loop of its
 * longest track, as a pick waits for: scene_clock), then the next; at the end the first again (SSG_LOOP) or STOP. Kept
 * with the project (opstore.c XTRA_V8). Playing it is picking scenes: the main loop unpacks the next row's scene into
 * the buffer while the last pass of a row plays (ssong_poll: scene_queue), and the ISR counts the passes and swaps at
 * the last one's end (ssong_tick: scene_swap, the remainder carried); always at the scene's end (MENU > SCENE CHANGE
 * NEXT BAR is for picks). A row on the scene playing (the same one twice) needs no swap. Not unpacked in time (a pass
 * shorter than the main loop's turn) or the scene leaving too big for the bank: the scene plays its pass again and
 * the row waits. Editing and live recording go on in the scene playing; a pick by hand (SEQ + a key, OCT+ / OCT-, a
 * copy) ends the song there, as does STOP. A SEQ > PATTERN chain and the scene song exclude each other */
#define SSG_ROWS 16u
#define SSG_LOOP 1u
typedef struct {                                  /* (stored: XTRA_V8) */
    uint8_t count, flags;                         /* rows in use; SSG_LOOP */
    uint8_t rsv[2];
    uint8_t scene[SSG_ROWS];                      /* a row's scene, 0..15 */
    uint8_t repeat[SSG_ROWS];                     /* .. its passes, 1..16 */
} ssong_t;
_Static_assert(sizeof(ssong_t) == 36u, "scene song layout (stored)");
static ssong_t ssong;                             /* main: the page edits it; the ISR reads it row by row */
static volatile struct {
    uint8_t on;                                   /* main: 1 plays (ssong_start); ISR: 0 at the song's end */
    uint8_t row;                                  /* ISR: the row playing */
    uint8_t left;                                 /* ISR: its passes still to come, this one included */
} ssp;
static uint32_t clk_bar_end(uint32_t n);          /* (seq.c: the bar ends in the next n samples: past it + 1, else 0) */
/* the bank: main loop only (the ISR never reads it) */
static struct {
    uint16_t len[SCN_N];                         /* each scene's bytes in data, in scene order (0: empty; the one
                                                  * playing: 0, it is in the tracks) */
    uint16_t used;                               /* .. their sum */
    uint16_t gen;                                /* bumped by every change (the SEQ layer's cells redraw) */
    uint16_t pok;                                /* bit e: pused[e] is entry e's (scb_resize drops it) */
    uint8_t pused[SCN_N];                        /* entry e's parts that hold something, bit p (scb_pused) */
    uint8_t off[SCN_N][NTRK];                    /* scene s's track k plays pattern (s + off) % SCN_N (0: its own) */
    uint8_t data[SCN_CAP];
} scb __attribute__((section(".pool")));
static volatile struct {
    uint8_t req;                                 /* main: SCN_END the buffer waits for the pattern's end; ISR: back 0 */
    uint8_t next;                                /* main: the scene in the buffer */
    uint8_t clk;                                 /* main: the track whose loop ends the pattern (scene_clock) */
    uint8_t cur;                                 /* the scene the tracks hold (main; the ISR at a swap) */
    uint8_t from;                                /* ISR: after a swap, the scene the buffer holds */
    uint8_t done;                                /* ISR: swapped: the buffer holds the scene left (scene_poll) */
    uint8_t full;                                /* ISR: a pick dropped: the scene left would not fit the bank */
    uint16_t room;                               /* main: the bank's bytes for the parts leaving (scn_measure) */
    uint8_t moved;                               /* main: the tracks hold another scene since the UI last looked */
    uint8_t keep;                                /* main: the parts a swap leaves in the tracks (bit p; scene_prepare) */
    uint8_t restart;                             /* main: the tracks that start from step 1 there (a pick: all) */
    uint8_t drop;                                /* main: the parts leaving that are dropped, not packed (a clear's) */
    uint8_t exact;                               /* main: the parts leaving all go into one entry packing nothing:
                                                  * measured as they pack (scn_encode), not by scn_cost */
    uint8_t evk;                                 /* main: the automation records the parts arriving bring */
    uint8_t src[SCN_PARTS];                      /* main: the entry each part arriving comes from */
    uint8_t dst[SCN_PARTS];                      /* main: the entry each part leaving goes into */
    uint8_t evr[SCN_PARTS];                      /* main: the records that entry takes besides its own */
} scn;
static uint8_t scn_wipe = SCN_N;                  /* main: the entry a clear empties whole (scene_done; SCN_N none) */
static const step_t SCN_REST = {{0, 0, 0, 0}, 0, ST_REST, 0, 0, 0, 0, 0};   /* step_clear's empty step */
typedef struct {                                 /* a scene where it is: the tracks, or a chain_pattern_t */
    const step_t *st[NTRK];
    uint8_t tm[NTRK][5];                         /* LEN DIV SWING GATE QUANTIZE */
    const motion_store_t *mo;
    const fxt_lane_t *fx;
    const uint8_t *key;                          /* its KEY (18 bytes) and whether it is its own */
    uint8_t key_own;
} scn_view_t;
#define SCN_F_MO 0x10u                           /* the scene's packed flags: bit k track k has steps; its automation; */
#define SCN_F_FX 0x20u                           /* .. its FX TRACKS */
#define SCN_F_KEY 0x40u                          /* .. its KEY (18 bytes, key.c keyt; firmware before refuses a bank
                                                  * holding one, as any other bank it cannot read: one is written only
                                                  * for a KEY of its own or one in use, scn_encode) */
#define SCN_F_WIDE 0x80u                         /* .. M-Vave-OP1's 128 steps: its step and lane masks are 16 bytes (8:
                                                  * steps 1..64) and an automation record's place two (track << 7 | step,
                                                  * low byte first; one: track << 6 | step). Written only for a scene that
                                                  * holds something past step 64 (scn_wide): firmware of 64 steps refuses
                                                  * such a bank, every other one it reads as before */
#define SCN_MASK(w) ((w) ? NSTEP / 8u : NSTEP_FMT / 8u)   /* the bytes of a mask */

/* Scenes predate parameter counts on their wire: keep the original 103 common ids and eight engine ids
 * fixed. New common values use 111 upward, so an old scene's engine automation never turns into a new send. */
#define SCN_E0 103u
static uint32_t scn_param_put(uint32_t p)
{
    uint32_t id = p & ~MOTION_LOCK;
    return (p & MOTION_LOCK) | (id >= P_E0 ? SCN_E0 + id - P_E0 : id >= SCN_E0 ? id + 8u : id);
}
static uint32_t scn_param_get(uint32_t p)
{
    uint32_t id = p & ~MOTION_LOCK;
    id = id >= SCN_E0 + 8u ? (id - 8u < P_E0 ? id - 8u : 127u) : id >= SCN_E0 ? P_E0 + id - SCN_E0 : id;
    return (p & MOTION_LOCK) | id;
}

static uint8_t scn_u8(int32_t v) { return (uint8_t)(v < 0 ? 0 : v > 255 ? 255 : v); }
/* the main loop's guard against the audio ISR (as motion.c's: the target's interrupts; the host builds run one thread) */
static void scn_irq_off(void)
{
#if defined(FM1_IRQ_TARGET)
    fm1_irq_off();
#endif
}
static void scn_irq_on(void)
{
#if defined(FM1_IRQ_TARGET)
    fm1_irq_on();
#endif
}
static void scn_view_trk(scn_view_t *v)          /* the scene playing */
{
    uint32_t k, j;
    for (k = 0; k < NTRK; k++) {
        v->st[k] = trk[k].step;
        for (j = 0; j < 4u; j++)
            v->tm[k][j] = scn_u8(trk[k].p[P_SLEN + j]);
        v->tm[k][4] = scn_u8(trk[k].p[P_SQNT]);
    }
    v->mo = &motion;
    v->fx = fxt_lane;
    v->key = (const uint8_t *)&keyt;
    v->key_own = key_own;
}
static void scn_view_pat(scn_view_t *v, const chain_pattern_t *b)
{
    uint32_t k, j;
    for (k = 0; k < NTRK; k++) {
        v->st[k] = b->step[k];
        for (j = 0; j < 4u; j++)
            v->tm[k][j] = scn_u8(b->timing[k][j]);
        v->tm[k][4] = b->qnt[k];
    }
    v->mo = &b->motion;
    v->fx = b->fx;
    v->key = b->key;
    v->key_own = b->key_own;
}

/* KEY bytes k as key_defaults leaves them: OFF, 4 bars, no root (none in use) */
static int scn_key_none(const uint8_t *k)
{
    uint32_t i;
    for (i = 0; i < KEY_BARS; i++)
        if (k[2u + i] != KEY_NONE)
            return 0;
    return !k[0] && k[1] == 4u;
}
static void scn_key_clear(uint8_t *k)            /* .. KEY bytes k made so */
{
    k[0] = 0;
    k[1] = 4;
    memset(k + 2, KEY_NONE, KEY_BARS);
}
_Static_assert(sizeof(((chain_pattern_t *)0)->key) == sizeof keyt, "a scene's KEY bytes are key.c keyt's");
/* scene v holds something past step 64 (a step that is not SCN_REST, a lane's step or LEN, an automation record):
 * it packs in the wide form (SCN_F_WIDE) */
static int scn_wide(const scn_view_t *v)
{
    uint32_t k, i, l;
    for (k = 0; k < NTRK; k++)
        for (i = NSTEP_FMT; i < NSTEP; i++)
            if (memcmp(&v->st[k][i], &SCN_REST, sizeof SCN_REST))
                return 1;
    for (l = 0; l < FXT_N; l++) {
        if (v->fx[l].len > NSTEP_FMT)
            return 1;
        for (i = NSTEP_FMT; i < NSTEP; i++)
            if (v->fx[l].step[i])
                return 1;
    }
    for (i = 0; i < v->mo->count && i < MOTION_MAX; i++)
        if (MO_STEP(&v->mo->event[i]) >= NSTEP_FMT)
            return 1;
    return 0;
}
/* scene v packed into out (cap bytes; out 0: only measured): its bytes, 0 for an empty scene (no step that differs from
 * SCN_REST, no automation, empty lanes, no KEY of its own). A scene that holds something keeps the KEY it plays with
 * (none written when no KEY is in use: it takes the KEY playing, which is none then too).
 * noinline: the ISR measures with it once a switch (scene_due). wmin 1: in the wide form whatever it holds (a bound,
 * scene_prepare: the bytes only grow with it) */
static __attribute__((noinline)) uint32_t scn_encode_w(const scn_view_t *v, uint8_t *out, uint32_t cap, uint32_t wmin)
{
    uint32_t n = 1, k, i, j, l, fl = 0, w, nm;
#define SCN_PUT(b) do { if (out && n < cap) out[n] = (uint8_t)(b); n++; } while (0)
    for (k = 0; k < NTRK; k++)                   /* (which tracks have steps, first: the flags) */
        for (i = 0; i < NSTEP; i++)
            if (memcmp(&v->st[k][i], &SCN_REST, sizeof SCN_REST)) {
                fl |= 1u << k;
                break;
            }
    if (v->mo->count || v->mo->on)
        fl |= SCN_F_MO;
    for (l = 0; l < FXT_N; l++)
        for (i = 0; i < NSTEP + 1u; i++)
            if (i < NSTEP ? v->fx[l].step[i] != 0u : v->fx[l].len != 0u)
                fl |= SCN_F_FX;
    if (v->key_own || (fl && !scn_key_none(v->key)))   /* (no KEY in use: no bytes, a bank firmware before reads) */
        fl |= SCN_F_KEY;
    if (!fl)
        return 0;
    w = wmin || scn_wide(v);
    nm = SCN_MASK(w);
    fl |= w ? SCN_F_WIDE : 0u;
    if (out && cap)
        out[0] = (uint8_t)fl;
    for (k = 0; k < NTRK; k++) {
        for (j = 0; j < 5u; j++)
            SCN_PUT(v->tm[k][j]);
        if (!((fl >> k) & 1u))
            continue;
        {
            uint8_t m[NSTEP / 8u] = {0};          /* the steps that differ, a bit each (64; wide: 128) */
            for (i = 0; i < nm * 8u; i++)
                if (memcmp(&v->st[k][i], &SCN_REST, sizeof SCN_REST))
                    m[i / 8u] |= (uint8_t)(1u << (i % 8u));
            for (j = 0; j < nm; j++)
                SCN_PUT(m[j]);
            for (i = 0; i < nm * 8u; i++) {
                const uint8_t *s = (const uint8_t *)&v->st[k][i], *r = (const uint8_t *)&SCN_REST;
                uint32_t bm = 0;
                if (!((m[i / 8u] >> (i % 8u)) & 1u))
                    continue;
                for (j = 0; j < sizeof(step_t); j++)
                    bm |= (uint32_t)(s[j] != r[j]) << j;
                SCN_PUT(bm);
                SCN_PUT(bm >> 8);
                for (j = 0; j < sizeof(step_t); j++)
                    if ((bm >> j) & 1u)
                        SCN_PUT(s[j]);
            }
        }
    }
    if (fl & SCN_F_MO) {
        SCN_PUT(v->mo->count);
        SCN_PUT(v->mo->on);
        for (i = 0; i < v->mo->count && i < MOTION_MAX; i++) {
            const motion_event_t *e = &v->mo->event[i];
            if (w) {
                SCN_PUT(e->place);
                SCN_PUT(e->place >> 8);
            } else {
                SCN_PUT(MO_TRK(e) << 6 | MO_STEP(e));
            }
            SCN_PUT(scn_param_put(e->param));
            SCN_PUT((uint8_t)v->mo->event[i].value);
        }
    }
    if (fl & SCN_F_FX)
        for (l = 0; l < FXT_N; l++) {
            uint8_t m[NSTEP / 8u] = {0};
            SCN_PUT(v->fx[l].len);
            for (i = 0; i < nm * 8u; i++)
                if (v->fx[l].step[i])
                    m[i / 8u] |= (uint8_t)(1u << (i % 8u));
            for (j = 0; j < nm; j++)
                SCN_PUT(m[j]);
            for (i = 0; i < nm * 8u; i++)
                if (v->fx[l].step[i])
                    SCN_PUT(v->fx[l].step[i]);
        }
    if (fl & SCN_F_KEY)
        for (j = 0; j < 2u + KEY_BARS; j++) {    /* (written valid whatever it holds: a bank never fails for it) */
            uint32_t x = v->key[j];
            SCN_PUT(j == 0u ? x & 1u : j == 1u ? (x >= 1u && x <= KEY_BARS ? x : 4u) : x < 12u ? x : KEY_NONE);
        }
#undef SCN_PUT
    return n;
}
static uint32_t scn_encode(const scn_view_t *v, uint8_t *out, uint32_t cap) { return scn_encode_w(v, out, cap, 0u); }

/* a timing value as a track parameter takes it (LEN DIV SWING GATE: TP's ranges; QUANTIZE 0 / 1) */
static int16_t scn_tm(uint32_t j, uint32_t v)
{
    const param_desc_t *d = &TP[j < 4u ? P_SLEN + j : P_SQNT];
    return (int16_t)clamp((int32_t)v, d->min, d->max);
}
/* n packed bytes (0: an empty scene, timing tm0's) -> the RAM form b. 0: not a scene this firmware packed (the bank
 * from flash: never trusted) */
static int scn_decode(const uint8_t *in, uint32_t n, chain_pattern_t *b, const uint8_t tm0[NTRK][5])
{
    uint32_t pos = 1, fl, k, i, j, l, w, nm;
#define SCN_GET(x) do { if (pos >= n) return 0; (x) = in[pos++]; } while (0)
    memset(b, 0, sizeof *b);
    for (k = 0; k < NTRK; k++)
        for (i = 0; i < NSTEP; i++)
            b->step[k][i] = SCN_REST;
    scn_key_clear(b->key);                       /* (no KEY bytes: none in use, as key_defaults; packed again it adds none) */
    if (!n) {
        for (k = 0; k < NTRK; k++) {
            for (j = 0; j < 4u; j++)
                b->timing[k][j] = scn_tm(j, tm0[k][j]);
            b->qnt[k] = (uint8_t)scn_tm(4, tm0[k][4]);
        }
        return 1;
    }
    fl = in[0];
    w = (fl & SCN_F_WIDE) != 0u;
    nm = SCN_MASK(w);
    for (k = 0; k < NTRK; k++) {
        uint8_t m[NSTEP / 8u] = {0};
        uint32_t x;
        for (j = 0; j < 5u; j++) {
            SCN_GET(x);
            if (j < 4u)
                b->timing[k][j] = scn_tm(j, x);
            else
                b->qnt[k] = (uint8_t)scn_tm(4, x);
        }
        if (!((fl >> k) & 1u))
            continue;
        for (j = 0; j < nm; j++)
            SCN_GET(m[j]);
        for (i = 0; i < nm * 8u; i++) {
            uint8_t *s = (uint8_t *)&b->step[k][i];
            const step_t *st = &b->step[k][i];
            uint32_t bm, lo, hi;
            if (!((m[i / 8u] >> (i % 8u)) & 1u))
                continue;
            SCN_GET(lo);
            SCN_GET(hi);
            bm = lo | hi << 8;
            if (!bm || (bm >> sizeof(step_t)))
                return 0;                            /* (a step kept differs in some byte, of 11) */
            for (j = 0; j < sizeof(step_t); j++)
                if ((bm >> j) & 1u)
                    SCN_GET(s[j]);
            if (st->n > 4u || st->time > ST_REST || (st->flags & ~(3u | SF_RATCH | SF_NUDGE)) ||
                (st->probability & ~STEP_LEG) > 101u)
                return 0;                            /* (what proj_pack takes: a scene played is always saved) */
        }
    }
    if (fl & SCN_F_MO) {
        uint32_t c, on;
        SCN_GET(c);
        SCN_GET(on);
        if (c > MOTION_MAX)
            return 0;
        b->motion.count = (uint8_t)c;
        b->motion.on = (uint8_t)on;
        for (i = 0; i < c; i++) {
            SCN_GET(j);
            if (w) {
                SCN_GET(l);
                b->motion.event[i].place = (uint16_t)(j | l << 8);
            } else {
                b->motion.event[i].place = (uint16_t)MO_PLACE(j >> 6, j & 63u);
            }
            SCN_GET(j);
            b->motion.event[i].param = (uint8_t)scn_param_get(j);
            SCN_GET(j);
            b->motion.event[i].value = (int8_t)j;
        }
        if (!motion_valid(&b->motion))
            return 0;
    }
    if (fl & SCN_F_FX)
        for (l = 0; l < FXT_N; l++) {
            uint8_t m[NSTEP / 8u] = {0};
            uint32_t x;
            SCN_GET(x);
            if (x > NSTEP)
                return 0;
            b->fx[l].len = (uint8_t)x;
            for (j = 0; j < nm; j++)
                SCN_GET(m[j]);
            for (i = 0; i < nm * 8u; i++)
                if ((m[i / 8u] >> (i % 8u)) & 1u) {
                    SCN_GET(b->fx[l].step[i]);
                    if (!b->fx[l].step[i])
                        return 0;
                }
        }
    if (fl & SCN_F_KEY) {                        /* (M-Vave-OP1) its KEY: ON, LEN 1..16, the roots (KEY_NONE: none) */
        for (j = 0; j < 2u + KEY_BARS; j++) {
            SCN_GET(b->key[j]);
            if (j == 0u ? b->key[j] > 1u : j == 1u ? b->key[j] < 1u || b->key[j] > KEY_BARS
                                                 : b->key[j] >= 12u && b->key[j] != KEY_NONE)
                return 0;
        }
        b->key_own = 1;
    }
#undef SCN_GET
    return pos == n;
}

/* ------------------------------------------------- a scene's parts (M-Vave-OP1) --- */
static uint32_t scn_mo_n(const motion_store_t *m, uint32_t k)   /* track k's records in m */
{
    uint32_t i, c = 0;
    for (i = 0; i < m->count && i < MOTION_MAX; i++)
        c += MO_TRK(&m->event[i]) == k;
    return c;
}
static void scn_mo_drop(motion_store_t *m, uint32_t k)          /* .. gone, and its PLAY bit */
{
    uint32_t i, j = 0;
    for (i = 0; i < m->count && i < MOTION_MAX; i++)
        if (MO_TRK(&m->event[i]) != k)
            m->event[j++] = m->event[i];
    m->count = (uint8_t)j;
    m->on &= (uint8_t)~(1u << k);
}
/* track k of a scene holds something: a step that is not SCN_REST, a record, its PLAY bit (what scn_encode packs) */
static int scn_trk_used(const step_t *st, const motion_store_t *mo, uint32_t k)
{
    uint32_t i;
    if (((mo->on >> k) & 1u) || scn_mo_n(mo, k))
        return 1;
    for (i = 0; i < NSTEP; i++)
        if (memcmp(&st[i], &SCN_REST, sizeof SCN_REST))
            return 1;
    return 0;
}
static int scn_rec_used(const fxt_lane_t *ln, uint32_t own)   /* a record holds something: an FX lane, a KEY of its own */
{
    uint32_t l, i;
    if (own)
        return 1;
    for (l = 0; l < FXT_N; l++) {
        if (ln[l].len)
            return 1;
        for (i = 0; i < NSTEP; i++)
            if (ln[l].step[i])
                return 1;
    }
    return 0;
}
/* part p of b emptied: a track's steps SCN_REST, its records and PLAY bit gone (its timing stays); the record: no FX
 * lane, no KEY */
static void scn_part_clear(chain_pattern_t *b, uint32_t p)
{
    uint32_t i;
    if (p >= SCN_REC) {
        memset(b->fx, 0, sizeof b->fx);
        scn_key_clear(b->key);
        b->key_own = 0;
        return;
    }
    for (i = 0; i < NSTEP; i++)
        b->step[p][i] = SCN_REST;
    scn_mo_drop(&b->motion, p);
}
/* part p of s into d (d's own part p gone first). 0: d would hold more than MOTION_MAX records (d unchanged) */
static int scn_part_take(chain_pattern_t *d, const chain_pattern_t *s, uint32_t p)
{
    uint32_t i;
    if (p >= SCN_REC) {
        memcpy(d->fx, s->fx, sizeof d->fx);
        memcpy(d->key, s->key, sizeof d->key);
        d->key_own = s->key_own;
        return 1;
    }
    if (d->motion.count - scn_mo_n(&d->motion, p) + scn_mo_n(&s->motion, p) > MOTION_MAX)
        return 0;
    scn_mo_drop(&d->motion, p);
    memcpy(d->step[p], s->step[p], sizeof d->step[p]);
    memcpy(d->timing[p], s->timing[p], sizeof d->timing[p]);
    d->qnt[p] = s->qnt[p];
    for (i = 0; i < s->motion.count && i < MOTION_MAX; i++)
        if (MO_TRK(&s->motion.event[i]) == p)
            d->motion.event[d->motion.count++] = s->motion.event[i];
    d->motion.on |= (uint8_t)(s->motion.on & (1u << p));
    return 1;
}
/* the bytes part p adds to a packed scene at most, in the wide form (scene_prepare's bound): a track's step mask, its
 * steps, its records; the record's FX lanes and a KEY. noinline: the ISR measures with it once a switch */
static __attribute__((noinline)) uint32_t scn_cost(const step_t *st, const motion_store_t *mo, uint32_t k)
{
    uint32_t i, j, n = 0;
    for (i = 0; i < NSTEP; i++) {
        const uint8_t *s = (const uint8_t *)&st[i], *r = (const uint8_t *)&SCN_REST;
        uint32_t c = 0;
        for (j = 0; j < sizeof(step_t); j++)
            c += s[j] != r[j];
        n += c ? 2u + c : 0u;
    }
    return (n ? n + NSTEP / 8u : 0u) + 4u * scn_mo_n(mo, k);
}
static uint32_t scn_cost_rec(const fxt_lane_t *ln, const uint8_t *key, uint32_t own)
{
    uint32_t l, i, n = 0, any = 0;
    for (l = 0; l < FXT_N; l++) {
        any |= ln[l].len;
        for (i = 0; i < NSTEP; i++)
            if (ln[l].step[i])
                n++, any = 1;
    }
    return (any ? n + FXT_N * (1u + NSTEP / 8u) : 0u) + (own || !scn_key_none(key) ? 2u + KEY_BARS : 0u);
}
/* the parts a packed scene holds something in (bit p), read off its bytes without unpacking them (the bank's: checked
 * when it came, scene_bank_check) */
static uint32_t scn_parts_of(const uint8_t *in, uint32_t n)
{
    uint32_t pos = 1, fl, k, i, j, w, nm, m = 0, c, mb;
    if (!n)
        return 0;
    fl = in[0];
    w = (fl & SCN_F_WIDE) != 0u;
    nm = SCN_MASK(w);
    for (k = 0; k < NTRK; k++) {
        pos += 5u;
        if (!((fl >> k) & 1u))
            continue;
        m |= 1u << k;
        mb = pos;
        pos += nm;
        for (i = 0; i < nm * 8u && mb + i / 8u < n; i++)
            if ((in[mb + i / 8u] >> (i % 8u)) & 1u) {
                uint32_t bm = pos + 1u < n ? (uint32_t)in[pos] | (uint32_t)in[pos + 1u] << 8 : 0u;
                for (j = 0, c = 0; j < 16u; j++)
                    c += (bm >> j) & 1u;
                pos += 2u + c;
            }
    }
    if ((fl & SCN_F_MO) && pos + 1u < n) {
        c = in[pos];
        m |= in[pos + 1u] & ((1u << NTRK) - 1u);   /* (the PLAY bits: their tracks') */
        pos += 2u;
        for (i = 0; i < c && pos < n; i++) {
            uint32_t pl = in[pos] | (w && pos + 1u < n ? (uint32_t)in[pos + 1u] << 8 : 0u);
            m |= 1u << ((w ? pl >> 7 : pl >> 6) % NTRK);
            pos += (w ? 2u : 1u) + 2u;
        }
    }
    if (fl & (SCN_F_FX | SCN_F_KEY))
        m |= 1u << SCN_REC;
    return m;
}

/* ------------------------------------------------------------ the bank --- */
static void scn_move(uint8_t *d, const uint8_t *s, uint32_t n)   /* (overlapping: libc.c has no memmove) */
{
    if (d < s)
        while (n--)
            *d++ = *s++;
    else
        while (n--)
            d[n] = s[n];
}
static uint32_t scb_off(uint32_t k)
{
    uint32_t i, o = 0;
    for (i = 0; i < k && i < SCN_N; i++)
        o += scb.len[i];
    return o;
}
/* scene k's place in the bank resized to n bytes (the rest moved along; the caller checked it fits): its offset */
static uint32_t scb_resize(uint32_t k, uint32_t n)
{
    uint32_t off = scb_off(k), old = scb.len[k], tail = scb.used - off - old;
    scn_move(scb.data + off + n, scb.data + off + old, tail);
    scb.len[k] = (uint16_t)n;
    scb.used = (uint16_t)(scb.used - old + n);
    scb.gen++;
    scb.pok &= (uint16_t)~(1u << k);
    return off;
}
/* M-Vave-OP1, SEQ > PATTERN: the pattern scene s plays on track k (0..15) */
static uint32_t pat_of(uint32_t s, uint32_t k) { return (s % SCN_N + scb.off[s % SCN_N][k % NTRK]) % SCN_N; }
static int scn_refs(void)                        /* some scene plays a pattern not its own (the table is written) */
{
    uint32_t i;
    for (i = 0; i < sizeof scb.off; i++)
        if (((const uint8_t *)scb.off)[i])
            return 1;
    return 0;
}
static uint32_t scn_cap(void) { return scn_refs() ? SCN_CAP2 : SCN_CAP; }   /* the bank's bytes now */
static uint32_t scb_pused(uint32_t e)            /* entry e's parts that hold something (bit p), kept until it changes */
{
    e %= SCN_N;
    if (!((scb.pok >> e) & 1u)) {
        scb.pused[e] = (uint8_t)scn_parts_of(scb.data + scb_off(e), scb.len[e]);
        scb.pok |= (uint16_t)(1u << e);
    }
    return scb.pused[e];
}
/* pattern p of track k holds something: the track's while the scene playing plays it, else its entry's */
static int pat_used(uint32_t k, uint32_t p)
{
    k %= NTRK;
    if (p % SCN_N == pat_of(scn.cur, k))
        return scn_trk_used(trk[k].step, &motion, k);
    return (scb_pused(p) >> k) & 1u;
}
static int rec_used(uint32_t s)                  /* scene s's record holds something */
{
    if (s % SCN_N == scn.cur)
        return scn_rec_used(fxt_lane, key_own);
    return (scb_pused(s) >> SCN_REC) & 1u;
}
/* the timing of the scene playing (an empty scene reached from it takes it) */
static void scn_timing_now(uint8_t tm[NTRK][5])
{
    scn_view_t v;
    scn_view_trk(&v);
    memcpy(tm, v.tm, sizeof v.tm);
}
/* the bank emptied: one scene, the one playing (a project loaded, power-on: every scene but 1 empty) */
static void scene_reset(void)
{
    scn.req = SCN_IDLE;
    scn.done = scn.full = 0;
    memset(scb.len, 0, sizeof scb.len);
    memset(scb.off, 0, sizeof scb.off);           /* (M-Vave-OP1: each scene on its own patterns) */
    scb.used = 0;
    scb.gen++;
    scb.pok = 0;
    scn.cur = 0;
    scn_wipe = SCN_N;
}
/* a bank read back (opstore.c; its table in scb.off): every scene must unpack, and the parts the tracks hold (the
 * patterns the scene playing plays, its record: before, its whole entry) must be empty in it; 0 refused (the bank
 * emptied) */
static int scene_bank_check(uint32_t cur)
{
    uint32_t k, e, off = 0;
    uint8_t tm[NTRK][5];
    chain_pattern_t *b = SCN_BUF;
    memset(tm, 0, sizeof tm);
    scb.pok = 0;
    if (cur >= SCN_N || scb.used > scn_cap())
        return 0;
    for (e = 0; e < SCN_N; e++) {
        if (off + scb.len[e] > scb.used || !scn_decode(scb.data + off, scb.len[e], b, tm))
            return 0;
        for (k = 0; k < NTRK; k++)
            if (pat_of(cur, k) == e && scn_trk_used(b->step[k], &b->motion, k))
                return 0;
        if (e == cur && scn_rec_used(b->fx, b->key_own))
            return 0;
        off += scb.len[e];
    }
    return off == scb.used;
}

/* M-Vave-OP1: a project's global SWG (0 .. 100) for its stored scenes as they load (opstore.c scene_loaded), then 0 */
static uint8_t scn_swing_fold;
/* the bank just read back: each stored scene's tracks' SWG with scn_swing_fold added (core.h swing_fold), as the
 * global and its own played it; the scene playing is the tracks' (project_restore_runtime folded them) */
static void scene_swing_folded(void)
{
    uint32_t k, t, off, n;
    uint8_t g = scn_swing_fold, tm[NTRK][5];
    scn_view_t v;
    scn_swing_fold = 0;
    if (!g)
        return;
    memset(tm, 0, sizeof tm);
    for (k = 0; k < SCN_N; k++) {
        if (!scb.len[k] || !scn_decode(scb.data + scb_off(k), scb.len[k], SCN_BUF, tm))
            continue;
        for (t = 0; t < NTRK; t++)
            SCN_BUF->timing[t][P_SSWING - P_SLEN] = swing_fold(SCN_BUF->timing[t][P_SSWING - P_SLEN], g);
        scn_view_pat(&v, SCN_BUF);
        n = scn_encode(&v, 0, 0);
        if (!n || scb.used - scb.len[k] + n > scn_cap())   /* (cannot be: only values change) */
            continue;
        off = scb_resize(k, n);
        scn_encode(&v, scb.data + off, n);
    }
}

/* ----------------------------------------------------------- the switch --- */
/* track t holds a note or a hit (the pattern's length counts the tracks that play something) */
static int scn_plays(const track_t *t)
{
    uint32_t i;
    for (i = 0; i < NSTEP; i++)
        if (t->step[i].n || t->step[i].hit)
            return 1;
    return 0;
}
/* the track whose loop ends the pattern: the longest (LEN x DIV) of those that play something; none: track 1 */
static uint32_t scene_clock(void)
{
    uint32_t k, best = 0, bl = 0;
    for (k = 0; k < NTRK; k++) {
        uint32_t l = (uint32_t)trk[k].p[P_SLEN] * div_samples((uint32_t)trk[k].p[P_SDIV]);
        if (scn_plays(&trk[k]) && l > bl) {
            bl = l;
            best = k;
        }
    }
    return best;
}

static void scn_swap(void *a, void *b, uint32_t n)
{
    uint8_t *x = (uint8_t *)a, *y = (uint8_t *)b, c;
    while (n--) {
        c = *x;
        *x++ = *y;
        *y++ = c;
    }
}
/* the parts leaving measured (ISR at the switch, or the main loop with the interrupts off): 0 they fit; 1 their bytes do
 * not fit the bank's room (scn.room: scene_prepare), 2 the records do not fit (MOTION_MAX: the tracks' with the parts
 * arriving, or an entry's with the parts it takes) */
static uint32_t scn_measure(void)
{
    uint32_t p, q, lv = ~scn.keep & ((1u << SCN_PARTS) - 1u), pk = lv & ~scn.drop, n = 0, kev = 0, ev[NTRK], s;
    if (scn.exact) {                              /* (every part into one entry packing nothing: as it packs) */
        scn_view_t v;
        scn_view_trk(&v);
        n = scn_encode(&v, 0, 0);
    } else {
        for (p = 0; p < SCN_PARTS; p++)
            if ((pk >> p) & 1u)
                n += p < NTRK ? scn_cost(trk[p].step, &motion, p)
                              : scn_cost_rec(fxt_lane, (const uint8_t *)&keyt, key_own);
    }
    if (n > scn.room)
        return 1;
    for (p = 0; p < NTRK; p++) {
        ev[p] = scn_mo_n(&motion, p);
        if (!((lv >> p) & 1u))
            kev += ev[p];
    }
    if (kev + scn.evk > MOTION_MAX)
        return 2;
    for (p = 0; p < NTRK; p++) {                  /* (each entry: its own records and those of the parts it takes) */
        if (!((pk >> p) & 1u))
            continue;
        for (q = 0, s = 0; q < NTRK; q++)
            if (((pk >> q) & 1u) && scn.dst[q] == scn.dst[p])
                s += ev[q];
        if (s > scn.evr[p])
            return 2;
    }
    return 0;
}
/* the swap (ISR at the pattern's end, or the main loop with the interrupts off): the parts that change trade places
 * with the buffer's (scene_prepare: a track on the same pattern keeps its steps and automation, the record stays when
 * the scene does), then the tracks in scn.restart start from step 1 (a pick: all, carry samples in: the samples past the
 * end), the others play on from their step (SEQ > PATTERN). 0 done; 1 the parts leaving would not fit the bank, 2 their
 * automation would not (nothing changed; scn.full says which) */
static __attribute__((noinline)) int scene_swap(uint32_t carry)
{
    chain_pattern_t *b = SCN_BUF;
    uint32_t k, keep = scn.keep, rst = scn.restart, f = scn_measure();
    if (f) {
        scn.req = SCN_IDLE;
        scn.full = (uint8_t)f;
        return (int)f;
    }
    for (k = 0; k < NTRK; k++) {
        track_t *t = &trk[k];
        uint32_t tr = !((keep >> k) & 1u), r = (rst >> k) & 1u;
        int16_t tm[4];
        if (!tr && !r)
            continue;
        seq_release(t);
        motion_restore(t);
        if (tr) {
            scn_swap(t->step, b->step[k], sizeof t->step);
            memcpy(tm, &t->p[P_SLEN], sizeof tm);
            memcpy(&t->p[P_SLEN], b->timing[k], sizeof tm);
            memcpy(b->timing[k], tm, sizeof tm);
            tm[0] = t->p[P_SQNT];
            t->p[P_SQNT] = b->qnt[k];
            b->qnt[k] = (uint8_t)tm[0];
        }
        if (r || t->seq_pos >= 0x7FFFFFFFu) {
            t->seq_idx = (uint16_t)(t->p[P_SLEN] - 1);
            if (r)
                t->seq_pos = 0x7FFFFFFFu;            /* (step 1 on this block, carry samples in) */
        } else if (t->seq_idx >= (uint32_t)t->p[P_SLEN]) {
            t->seq_idx = (uint16_t)(t->seq_idx % (uint32_t)t->p[P_SLEN]);   /* (a shorter pattern: its step there) */
        }
        t->rh_n = t->rskip_n = 0;
        t->rat_left = 0;
        t->nd_late = t->nd_early = ND_NONE;
        t->nd_fired = 0;
    }
    {   /* the automation: the buffer's (the parts arriving) in, the kept tracks' back from the old, the buffer keeps the
         * leaving tracks' (scn_measure: the tracks' stay within MOTION_MAX) */
        uint32_t i, j = 0, km = keep & ((1u << NTRK) - 1u);
        uint8_t on = motion.on;
        scn_swap(&motion, &b->motion, sizeof motion);
        for (i = 0; i < b->motion.count && i < MOTION_MAX; i++) {
            motion_event_t e = b->motion.event[i];
            if ((km >> MO_TRK(&e)) & 1u)
                motion.event[motion.count++] = e;
            else
                b->motion.event[j++] = e;
        }
        b->motion.count = (uint8_t)j;
        motion.on = (uint8_t)((motion.on & ~km) | (on & km));
        b->motion.on = (uint8_t)(on & ~km);
    }
    if (!((keep >> SCN_REC) & 1u)) {
        scn_swap(fxt_lane, b->fx, sizeof fxt_lane);
        {   /* (M-Vave-OP1) the KEY: the scene's own in, the one leaving out; a scene with none of its own plays the KEY
             * playing on (the scene left keeps a copy). Its run from bar 1 (key.c) */
            uint8_t own = b->key_own;
            if (own)
                scn_swap((void *)&keyt, b->key, sizeof b->key);
            else
                memcpy(b->key, (const void *)&keyt, sizeof b->key);
            b->key_own = key_own;
            key_own = own;
            key_scene(carry);
        }
    }
    if (rst) {
        chain.carry = carry;
        fxt_section();
    }
    scn.from = scn.cur;
    scn.cur = scn.next;
    scn.req = SCN_IDLE;
    scn.done = 1;
    return 0;
}
/* events_block, before the tracks: the pattern's end, where a scene waits (noinline: once a block only while one
 * waits; the check in events_block is one load) */
static __attribute__((noinline)) void scene_due(uint32_t n)
{
    const track_t *t = &trk[scn.clk % NTRK];
    uint32_t length;
    if (!song.playing || chain.running)
        return;
    if (scn_bar) {                                /* NEXT BAR: at the transport's bar line */
        if ((length = clk_bar_end(n)) != 0u)
            scene_swap(length - 1u);
        return;
    }
    if (t->seq_pos >= 0x7FFFFFFFu || t->seq_idx + 1u != (uint32_t)t->p[P_SLEN])
        return;
    length = step_samples(t, div_samples((uint32_t)t->p[P_SDIV]), t->seq_idx);
    if (t->seq_pos + n < length)
        return;
    scene_swap(t->seq_pos + n - length);
}

/* the scene song's row after r (count rows): r + 1, at the end the first (SSG_LOOP) or count (STOP) */
static uint32_t ssong_next(uint32_t r)
{
    return r + 1u < ssong.count ? r + 1u : (ssong.flags & SSG_LOOP) ? 0u : ssong.count;
}
/* events_block (ISR), while the scene song plays, before the tracks: a pass of the scene playing ends in this block
 * (its clock track's last step runs out): one pass less, or the next row (its scene swapped in, waiting in the buffer:
 * ssong_poll), or the end (STOP). noinline: once a block only while it plays */
static __attribute__((noinline)) void ssong_tick(uint32_t n)
{
    const track_t *t = &trk[scn.clk % NTRK];
    uint32_t length, nx, sc;
    if (!song.playing || chain.running || t->seq_pos >= 0x7FFFFFFFu || t->seq_idx + 1u != (uint32_t)t->p[P_SLEN])
        return;
    length = step_samples(t, div_samples((uint32_t)t->p[P_SDIV]), t->seq_idx);
    if (t->seq_pos + n < length)
        return;
    if (ssp.left > 1u) {
        ssp.left--;
        return;
    }
    nx = ssong_next(ssp.row);
    if (nx >= ssong.count) {                      /* the end (STOP): as the PLAY button */
        ssp.on = 0;
        transport_req = 2;
        return;
    }
    sc = ssong.scene[nx] % SCN_N;
    if (sc != scn.cur) {
        if (scn.req != SCN_END || scn.next != sc || scene_swap(t->seq_pos + n - length))
            return;                               /* (not there yet, or too big: this scene's pass again) */
    }
    ssp.row = (uint8_t)nx;
    ssp.left = (uint8_t)(ssong.repeat[nx] ? ssong.repeat[nx] : 1u);
}

/* the results of a pick (scene_queue), and of scene_prepare's (SQ_NOW, SQ_FULL, SQ_BAD, SQ_AUTO) */
enum { SQ_NOW, SQ_END, SQ_SAME, SQ_CANCEL, SQ_FULL, SQ_SONG, SQ_BAD, SQ_AUTO };
/* entry e as a switch leaves it, unpacked into t (scene_done): the parts that came from it emptied, the parts leaving
 * that go into it taken from the buffer (held: the scene left held something: its record keeps the KEY it played with,
 * as its entry kept it before); scn_wipe's entry empty whole */
static void scn_entry_after(uint32_t e, chain_pattern_t *t, const uint8_t tm[NTRK][5], uint32_t lv, uint32_t held)
{
    chain_pattern_t *b = SCN_BUF;
    uint32_t p, pk = lv & ~scn.drop;
    if (e == scn_wipe || !scn_decode(scb.data + scb_off(e), scb.len[e], t, tm))
        scn_decode(0, 0, t, tm);
    for (p = 0; p < SCN_PARTS; p++)
        if (((lv >> p) & 1u) && scn.src[p] == e)
            scn_part_clear(t, p);
    for (p = 0; p < SCN_PARTS; p++)
        if (((pk >> p) & 1u) && scn.dst[p] == e) {
            if (p == SCN_REC && held && !b->key_own && !scn_key_none(b->key))
                b->key_own = 1;
            scn_part_take(t, b, p);
            if (p == SCN_REC && !t->key_own)     /* (none of its own: none packed, it takes the KEY playing) */
                scn_key_clear(t->key);
        }
}
/* main loop: a swap done -> the parts that left packed into their entries (they fit: scene_swap measured them), the
 * ones that came out of theirs. Returns 1 when the tracks changed (the UI drops what it kept of the old scene:
 * scene_switched) */
static int scene_done(void)
{
    chain_pattern_t *t = SCN_TMP, *b = SCN_BUF;
    uint8_t tm[NTRK][5];
    uint32_t lv, E = 0, e, p, pass, held = 0, n, off;
    int32_t d[SCN_N] = {0};
    if (!scn.done)
        return 0;
    lv = ~scn.keep & ((1u << SCN_PARTS) - 1u);
    for (p = 0; p < SCN_PARTS; p++) {
        if (!((lv >> p) & 1u)) {
            if (p < NTRK)
                held |= (uint32_t)scn_trk_used(trk[p].step, &motion, p);
            continue;
        }
        E |= 1u << scn.src[p];
        if (!((scn.drop >> p) & 1u))
            E |= 1u << scn.dst[p];
        held |= p < NTRK ? (uint32_t)scn_trk_used(b->step[p], &b->motion, p) : (uint32_t)scn_rec_used(b->fx, 0);
    }
    if (scn_wipe < SCN_N)
        E |= 1u << scn_wipe;
    scn_timing_now(tm);
    for (pass = 0; pass < 3u; pass++)            /* each entry measured, then packed: those that shrink first, so the */
        for (e = 0; e < SCN_N; e++) {            /* bank never holds more than its bytes on the way */
            scn_view_t v;
            if (!((E >> e) & 1u) || (pass && (pass == 1u) != (d[e] <= 0)))
                continue;
            scn_entry_after(e, t, tm, lv, held);
            scn_view_pat(&v, t);
            n = scn_encode(&v, 0, 0);
            if (!pass) {
                d[e] = (int32_t)n - (int32_t)scb.len[e];
                continue;
            }
            if (scb.used - scb.len[e] + n > SCN_CAP)   /* (cannot be: measured before the swap) */
                n = 0;
            off = scb_resize(e, n);
            if (n)
                scn_encode(&v, scb.data + off, n);
        }
    scn_wipe = SCN_N;
    scn.drop = 0;
    scn.done = 0;
    scn.moved = 1;                               /* (the UI drops what it kept of the scene left: ui_layer.c) */
    return 1;
}
/* main loop, nothing waiting (scn.req idle, scene_done done): a move to scene `next` with track k on pattern tp[k]
 * (next == scn.cur: the record stays) made ready for scene_swap: the parts that change unpacked into SCN_BUF (scn.keep
 * the others: a track on the pattern it plays keeps it), where each part arriving comes from (scn.src) and each leaving
 * goes (scn.dst), the room the bank and the entries' automation have for the parts leaving (scn.room, scn.evr, scn.evk:
 * scn_measure; an entry taking a part counted in the wide form with SCN_OVH more, a bound: the parts can grow until the
 * switch, by recording, and the ISR cannot pack). force: parts traded even where they stay; drop: parts leaving not
 * packed (a clear's, empty after); wipe: an entry emptied whole (a clear's; SCN_N none); cap: the bank's bytes after
 * (SCN_CAP2 with the table). SQ_NOW ready; SQ_BAD an entry would not unpack, SQ_FULL the bank has no room even for empty
 * parts, SQ_AUTO the parts arriving would hold more than MOTION_MAX records */
static uint32_t scene_prepare(uint32_t next, const uint8_t tp[NTRK], uint32_t force, uint32_t drop, uint32_t wipe,
                              uint32_t cap)
{
    chain_pattern_t *b = SCN_BUF, *t = SCN_TMP;
    uint8_t tm[NTRK][5];
    uint32_t from = scn.cur, keep = 0, lv, pk, p, e, E = 0, D = 0, need = 0, other = scb.used, n, base0 = 1;
    for (p = 0; p < NTRK; p++)
        keep |= (uint32_t)(tp[p] % SCN_N == pat_of(from, p)) << p;
    keep |= (uint32_t)(next == from) << SCN_REC;
    keep &= ~force;
    lv = ~keep & ((1u << SCN_PARTS) - 1u);
    pk = lv & ~drop;
    for (p = 0; p < SCN_PARTS; p++) {
        scn.src[p] = (uint8_t)(p < NTRK ? tp[p] % SCN_N : next);
        scn.dst[p] = (uint8_t)(p < NTRK ? pat_of(from, p) : from);
        scn.evr[p] = 0;
        if ((lv >> p) & 1u)
            E |= 1u << scn.src[p];
        if ((pk >> p) & 1u)
            D |= 1u << scn.dst[p];
    }
    if (wipe < SCN_N)
        E |= 1u << wipe;
    E |= D;
    scn_timing_now(tm);
    scn_decode(0, 0, b, tm);                     /* (the buffer: empty parts, the tracks' timing: an empty pattern takes
                                                  * the timing it is reached from) */
    for (e = 0; e < SCN_N; e++) {
        scn_view_t v;
        if (!((E >> e) & 1u))
            continue;
        other -= scb.len[e];
        if (e == wipe)
            scn_decode(0, 0, t, tm);
        else if (!scn_decode(scb.data + scb_off(e), scb.len[e], t, tm))
            return SQ_BAD;
        for (p = 0; p < SCN_PARTS; p++)
            if (((lv >> p) & 1u) && scn.src[p] == e) {
                if (!scn_part_take(b, t, p))
                    return SQ_AUTO;
                scn_part_clear(t, p);
            }
        scn_view_pat(&v, t);
        if (!((D >> e) & 1u)) {
            need += scn_encode(&v, 0, 0);
            continue;
        }
        n = scn_encode_w(&v, 0, 0, 1u);
        base0 &= !n;
        need += n + SCN_OVH;
        for (p = 0; p < SCN_PARTS; p++)
            if (((pk >> p) & 1u) && scn.dst[p] == e)
                scn.evr[p] = (uint8_t)(MOTION_MAX - t->motion.count);
    }
    /* every part leaving into one entry that packs nothing, none kept or dropped (each scene on its own patterns: the
     * switch of before): measured as it packs */
    scn.exact = (uint8_t)(!keep && !drop && base0 && D && !(D & (D - 1u)));
    if (scn.exact)
        need -= SCN_OVH;
    if (other + need > cap)
        return SQ_FULL;
    scn.room = (uint16_t)(cap - other - need);
    scn.keep = (uint8_t)keep;
    scn.drop = (uint8_t)drop;
    scn_wipe = (uint8_t)wipe;
    scn.evk = b->motion.count;
    for (p = 0; p < NTRK; p++)                   /* (a VDRUM track's lane notes as hits: kitlane.c) */
        if ((lv >> p) & 1u)
            kit_steps_load(trk[p].eng_req, b->step[p]);
    return SQ_NOW;
}
/* a pick (main loop): scene k, at once stopped, at the pattern's end playing. The results: */
static uint32_t scene_queue(uint32_t k)
{
    uint8_t tp[NTRK];
    uint32_t was = scn.req, j, r;
    k %= SCN_N;
    if (chain.running || chain.armed)
        return SQ_SONG;
    scn.req = SCN_IDLE;                          /* (the ISR leaves the buffer alone from here) */
    scene_done();
    if (k == scn.cur)                            /* (the one playing: a pick waiting taken back) */
        return was == SCN_END ? SQ_CANCEL : SQ_SAME;
    for (j = 0; j < NTRK; j++)
        tp[j] = (uint8_t)pat_of(k, j);
    if ((r = scene_prepare(k, tp, 0, 0, SCN_N, scn_cap())) != SQ_NOW)
        return r;
    scn.restart = (1u << NTRK) - 1u;
    if ((r = scn_measure()) != 0u)               /* (the parts leaving would not fit: as they are now) */
        return r == 2u ? SQ_AUTO : SQ_FULL;
    scn.next = (uint8_t)k;
    scn.full = 0;
    scn.clk = (uint8_t)scene_clock();
    scn_irq_off();                               /* (one coherent look at the transport; main loop: interrupts on) */
    if (!song.playing && transport_req != 1u) {  /* stopped: now */
        scene_swap(0);
        scn_irq_on();
        if (scn.full) {
            r = scn.full;
            scn.full = 0;
            return r == 2u ? SQ_AUTO : SQ_FULL;
        }
        scene_done();
        return SQ_NOW;
    }
    scn.req = SCN_END;
    scn_irq_on();
    return SQ_END;
}
/* the scene a pick counts from: the one waiting, else the one playing (OCT+ / OCT- step from it) */
static uint32_t scene_target(void) { return scn.req == SCN_END ? scn.next : scn.cur; }
/* scene k holds something (its cell on the layer): its record, or one of the patterns it plays */
static int scene_used(uint32_t k)
{
    uint32_t j;
    k %= SCN_N;
    if (rec_used(k))
        return 1;
    for (j = 0; j < NTRK; j++)
        if (pat_used(j, pat_of(k, j)))
            return 1;
    return 0;
}
/* SEQ + OCT+ held (main loop): the scene playing copied into the next free scene (the first one after it, round past 16
 * to 1, that takes it: scene_free), which then plays. Nothing is swapped: the copy is the same music, so the tracks play
 * on as they are (no step starts again, nothing is heard, playing or stopped); the bank takes the scene's parts in their
 * own places instead (each pattern into its entry, the record into the scene's), and from here on the tracks are the
 * copy, scene f on its own patterns (K.O. II: a commit's new pattern numbers): every page, tool and recording works on
 * it. A pick waiting is taken back (the copy is what plays). The results: */
enum { SC_OK, SC_EMPTY, SC_NONE, SC_FULL, SC_SONG };
enum { SC_BAD = SC_SONG + 1, SC_AUTO };
/* scene f takes a copy: it holds nothing, its entry nothing (none of its patterns in the tracks either), and no other
 * scene plays a pattern of its (the copy would be heard there) */
static int scene_free(uint32_t f)
{
    uint32_t s, k;
    if (f == scn.cur || scb.len[f] || scene_used(f))
        return 0;
    for (s = 0; s < SCN_N; s++)
        for (k = 0; k < NTRK; k++)
            if (s != f && pat_of(s, k) == f)
                return 0;
    return 1;
}
/* where a copy goes (SCN_N: no scene free); *n nonzero when the scene playing holds something (0: nothing to copy) */
static uint32_t scene_copy_to(uint32_t *n)
{
    uint32_t k, f;
    *n = (uint32_t)scene_used(scn.cur);
    for (k = 1; k < SCN_N; k++)
        if (scene_free(f = (scn.cur + k) % SCN_N))
            return f;
    return SCN_N;
}
/* entry e with the scene playing's parts that go into it (the buffer's: scene_copy), unpacked into t: SC_OK; SC_AUTO its
 * records would be more than MOTION_MAX, SC_BAD it does not unpack */
static uint32_t scn_entry_with(uint32_t e, chain_pattern_t *t, const uint8_t tm[NTRK][5])
{
    chain_pattern_t *b = SCN_BUF;
    uint32_t p;
    if (!scn_decode(scb.data + scb_off(e), scb.len[e], t, tm))
        return SC_BAD;
    for (p = 0; p < SCN_PARTS; p++)
        if (scn.dst[p] == e && !scn_part_take(t, b, p))
            return SC_AUTO;
    return SC_OK;
}
static uint32_t scene_copy(void)
{
    chain_pattern_t *b = SCN_BUF, *t = SCN_TMP;
    uint8_t tm[NTRK][5], o[NTRK];
    uint32_t n, f, k, p, e, was, wn, from, E = 0, used, cap, off, r = SC_OK;
    if (chain.running || chain.armed)
        return SC_SONG;
    scn_irq_off();                               /* (a pick waiting taken back: the ISR leaves the buffer and scn.cur */
    was = scn.req;                               /* alone from here) */
    wn = scn.next;
    scn.req = SCN_IDLE;
    scn_irq_on();
    scene_done();                                /* (a switch the ISR made: packed away first) */
    from = scn.cur;
    f = scene_copy_to(&n);
    if (!n || f >= SCN_N) {
        scn.req = (uint8_t)was;                  /* (refused: nothing changed, a pick waiting still waits) */
        return !n ? SC_EMPTY : SC_NONE;
    }
    scn_irq_off();                               /* the scene into the buffer whole (live recording writes the tracks */
    for (k = 0; k < NTRK; k++) {                 /* in the ISR): a memcpy with the interrupts off, not the packing */
        memcpy(b->step[k], trk[k].step, sizeof b->step[k]);
        memcpy(b->timing[k], &trk[k].p[P_SLEN], sizeof b->timing[k]);
        b->qnt[k] = scn_u8(trk[k].p[P_SQNT]);
    }
    memcpy(&b->motion, &motion, sizeof motion);
    memcpy(b->fx, fxt_lane, sizeof b->fx);
    memcpy(b->key, (const void *)&keyt, sizeof b->key);   /* (M-Vave-OP1: its KEY, the copy's the same) */
    b->key_own = key_own;
    scn_irq_on();
    if (!b->key_own && !scn_key_none(b->key))   /* (the scene held something: it keeps the KEY it plays with) */
        b->key_own = 1;
    for (p = 0; p < SCN_PARTS; p++) {
        scn.dst[p] = (uint8_t)(p < NTRK ? pat_of(from, p) : from);
        E |= 1u << scn.dst[p];
    }
    memcpy(o, scb.off[f], NTRK);                 /* (the bank's bytes with scene f on its own patterns) */
    memset(scb.off[f], 0, NTRK);
    cap = scn_cap();
    memcpy(scb.off[f], o, NTRK);
    scn_timing_now(tm);
    for (used = scb.used, e = 0; e < SCN_N && r == SC_OK; e++)   /* measured first: refused, nothing changed */
        if ((E >> e) & 1u) {
            scn_view_t v;
            r = scn_entry_with(e, t, tm);
            scn_view_pat(&v, t);
            used = used - scb.len[e] + scn_encode(&v, 0, 0);
        }
    if (r == SC_OK && used > cap)
        r = SC_FULL;
    if (r != SC_OK) {
        if (was == SCN_END)
            scene_queue(wn);                     /* (the buffer was the copy's: the pick waiting made again) */
        return r;
    }
    for (e = 0; e < SCN_N; e++)                  /* (each grows: the bank within its bytes all the way) */
        if ((E >> e) & 1u) {
            scn_view_t v;
            scn_entry_with(e, t, tm);
            scn_view_pat(&v, t);
            n = scn_encode(&v, 0, 0);
            off = scb_resize(e, n);
            if (n)
                scn_encode(&v, scb.data + off, n);
        }
    memset(scb.off[f], 0, NTRK);
    scn.cur = (uint8_t)f;
    scn.moved = 1;                               /* (the UI drops what it kept of the scene: scene_switched_ui) */
    return SC_OK;
}
/* SEQ + OCT- held (main loop, M-Vave-OP1): the scene playing cleared (its own patterns, the ones numbered as it is, and
 * its record: a scene playing one of them plays it empty after; the patterns of other numbers it played stay theirs,
 * and its tracks go back to its own numbers), and at once (playing or stopped) the nearest scene before it that holds
 * something plays, from its step 1; none before: the nearest after; none at all: the cleared one stays, empty (its
 * timing kept, as an empty scene reached from it takes it). One path for both: scene_prepare with its own parts forced
 * out and dropped (not packed) and its entry wiped, swapped in with the interrupts off as a pick stopped is (scene_swap:
 * the notes released, the automated values back, every track and lane from step 1). A pick waiting is taken back.
 * Results: SC_OK, SC_EMPTY (nothing to clear: nothing changed), SC_SONG, SC_BAD (an entry would not unpack: the scene
 * playing plays on; a pick waiting is dropped, its buffer overwritten), SC_FULL / SC_AUTO (the patterns of other numbers
 * would not go back into their entries) */
/* scene s holds something once the patterns numbered w and w's record are gone (a clear of w; w itself: nothing) */
static int scene_used_x(uint32_t s, uint32_t w)
{
    uint32_t k, p;
    if (s == w)
        return 0;
    if (rec_used(s))
        return 1;
    for (k = 0; k < NTRK; k++)
        if ((p = pat_of(s, k)) != w && pat_used(k, p))
            return 1;
    return 0;
}
static uint32_t scene_next_used(void)
{
    uint32_t k;
    for (k = scn.cur; k-- > 0u;)
        if (scene_used_x(k, scn.cur))
            return k;
    for (k = scn.cur + 1u; k < SCN_N; k++)
        if (scene_used_x(k, scn.cur))
            return k;
    return scn.cur;
}
static uint32_t scene_clear(void)
{
    uint8_t tp[NTRK], o[NTRK];
    uint32_t k, t, was, cur, force = 1u << SCN_REC, r, own = 0, cap;
    if (chain.running || chain.armed)
        return SC_SONG;
    scn_irq_off();                               /* (a pick waiting taken back: the ISR leaves the buffer alone) */
    was = scn.req;
    scn.req = SCN_IDLE;
    scn_irq_on();
    scene_done();
    cur = scn.cur;
    for (k = 0; k < NTRK; k++)
        own |= (uint32_t)pat_used(k, cur) | scb.off[cur][k];
    if (!own && !rec_used(cur)) {
        scn.req = (uint8_t)was;                  /* (refused: a pick waiting still waits) */
        return SC_EMPTY;
    }
    t = scene_next_used();
    memcpy(o, scb.off[cur], NTRK);               /* (its table as it will be: each track on its own, empty pattern) */
    memset(scb.off[cur], 0, NTRK);
    cap = scn_cap();
    for (k = 0; k < NTRK; k++)
        tp[k] = (uint8_t)pat_of(t, k);
    memcpy(scb.off[cur], o, NTRK);
    for (k = 0; k < NTRK; k++)                   /* (its own patterns in the tracks: out, empty, not packed) */
        if (pat_of(cur, k) == cur)
            force |= 1u << k;
    r = scene_prepare(t, tp, force, force, cur, cap);
    if (r != SQ_NOW)                             /* (scn.req stays SCN_IDLE: SCN_BUF holds no scene now) */
        return r == SQ_AUTO ? SC_AUTO : r == SQ_FULL ? SC_FULL : SC_BAD;
    scn.restart = (1u << NTRK) - 1u;
    scn.next = (uint8_t)t;
    scn.full = 0;
    scn_irq_off();
    r = (uint32_t)scene_swap(0);
    scn_irq_on();
    if (r) {
        scn.full = 0;
        return r == 2u ? SC_AUTO : SC_FULL;
    }
    memset(scb.off[cur], 0, NTRK);
    scene_done();
    scb.gen++;
    scn.moved = 1;                               /* (the UI drops what it kept of the scene: scene_switched_ui) */
    return SC_OK;
}
/* M-Vave-OP1, SEQ > PATTERN (main loop): track k of the scene playing plays pattern pn from now on, at once (playing:
 * from the step it is at, scene_swap restarting nothing), the pattern it played packed into its entry, the new one out
 * of its. A switch waiting (a pick, the scene song's next scene) is taken back and made ready again for the new table.
 * The results: the change's (PS_OK .. PS_BAD); PS_PICK_FULL / PS_PICK_AUTO the change made, a pick by hand waiting
 * dropped (it no longer fits with the table: SCENE MEMORY FULL, AUTOMATION FULL; the scene song's next scene is tried
 * again by ssong_poll, which says so) */
enum { PS_OK, PS_SAME, PS_FULL, PS_AUTO, PS_SONG, PS_BAD, PS_PICK_FULL, PS_PICK_AUTO };
static uint32_t scene_pat_set(uint32_t k, uint32_t pn)
{
    uint8_t tp[NTRK], o, nw;
    uint32_t was, wn, cur, r, cap, j;
    k %= NTRK;
    pn %= SCN_N;
    if (chain.running || chain.armed)
        return PS_SONG;
    scn_irq_off();
    was = scn.req;
    wn = scn.next;
    scn.req = SCN_IDLE;
    scn_irq_on();
    scene_done();
    cur = scn.cur;
    nw = (uint8_t)((pn + SCN_N - cur) % SCN_N);
    if (pn == pat_of(cur, k)) {
        r = PS_SAME;
    } else {
        o = scb.off[cur][k];                     /* (the bank's bytes with the table as it will be) */
        scb.off[cur][k] = nw;
        cap = scn_cap();
        scb.off[cur][k] = o;
        for (j = 0; j < NTRK; j++)
            tp[j] = (uint8_t)pat_of(cur, j);
        tp[k] = (uint8_t)pn;
        r = scene_prepare(cur, tp, 0, 0, SCN_N, cap);
        r = r == SQ_NOW ? PS_OK : r == SQ_AUTO ? PS_AUTO : r == SQ_FULL ? PS_FULL : PS_BAD;
        if (r == PS_OK) {
            scn.restart = 0;
            scn.next = (uint8_t)cur;
            scn.full = 0;
            scn_irq_off();
            j = (uint32_t)scene_swap(0);
            scn_irq_on();
            if (j) {
                scn.full = 0;
                r = j == 2u ? PS_AUTO : PS_FULL;
            } else {
                scb.off[cur][k] = nw;
                scene_done();
            }
        }
    }
    if (was == SCN_END && wn != scn.cur) {
        uint32_t q = scene_queue(wn);
        if (q != SQ_END && q != SQ_NOW && !ssp.on && (r == PS_OK || r == PS_SAME))
            r = q == SQ_AUTO ? PS_PICK_AUTO : PS_PICK_FULL;
    }
    return r;
}
/* main loop, every pass: a swap the ISR made packed away; the pattern's clock kept to the tracks' LEN and DIV while a
 * scene waits; one waiting when the transport stopped: at once. Returns SP_SWITCHED when the tracks changed,
 * SP_FULL when a pick was dropped (the scene leaving grew past what the bank had for it) */
enum { SP_SWITCHED = 1, SP_FULL = 2, SP_AUTO = 4 };   /* (M-Vave-OP1: AUTOMATION FULL, scene.c scn_measure) */
/* ---------------------------------------------------- the scene song --- */
static uint8_t ssg_tried = 0xFFu;                 /* main: the row whose next scene could not be unpacked (said once) */
static uint8_t ssg_seen = 0xFFu;                  /* main: the row ssong_poll saw last (a new one: try again) */
/* a song as stored (opstore.c) holds rows the page could have made: 0 not */
static int ssong_ok(const ssong_t *g)
{
    uint32_t i;
    if (g->count > SSG_ROWS || (g->flags & ~SSG_LOOP))
        return 0;
    for (i = 0; i < g->count; i++)
        if (g->scene[i] >= SCN_N || !g->repeat[i] || g->repeat[i] > 16u)
            return 0;
    return 1;
}
static void ssong_clear(void)                     /* (a new project, one without a song) */
{
    memset(&ssong, 0, sizeof ssong);
    ssp.on = 0;
}
/* the song ends where it is (STOP, a pick by hand, a SEQ > PATTERN chain); the scene it had waiting taken back */
static void ssong_off(void)
{
    if (!ssp.on)
        return;
    ssp.on = 0;
    scn_irq_off();
    scn.req = SCN_IDLE;                           /* (the buffer the ISR's no more; scene_queue would do the same) */
    scn_irq_on();
}
/* SCENE SONG's PLAY (main loop, stopped): from row r, its scene swapped in now. SQ_NOW started; SQ_BAD no rows; else
 * scene_queue's refusal (SQ_FULL, SQ_SONG) */
static uint32_t ssong_start(uint32_t r)
{
    uint32_t q = SQ_NOW, sc;
    if (chain.running || chain.armed)
        return SQ_SONG;
    if (!ssong.count)
        return SQ_BAD;
    r = r < ssong.count ? r : 0u;
    sc = ssong.scene[r] % SCN_N;
    if (sc != scn.cur && (q = scene_queue(sc)) != SQ_NOW)
        return q;
    ssp.row = (uint8_t)r;
    ssp.left = (uint8_t)ssong.repeat[r];
    scn.clk = (uint8_t)scene_clock();
    ssg_tried = 0xFFu;
    ssp.on = 1;
    transport_req = 1;
    return SQ_NOW;
}
/* every main loop pass while it plays: the clock track of the scene playing; in a row's last pass the next row's scene
 * unpacked into the buffer (scene_queue: the ISR swaps it at the pass's end); stopped: the song is over. SP_FULL when
 * the next scene could not be unpacked (said once a row) */
static uint32_t ssong_poll(void)
{
    uint32_t nx, sc, q;
    if (!ssp.on)
        return 0;
    if ((!song.playing && transport_req != 1u) || chain.running || chain.armed) {
        ssong_off();
        return 0;
    }
    scn.clk = (uint8_t)scene_clock();             /* (the tracks may change: recording, editing) */
    if (ssp.row != ssg_seen) {
        ssg_seen = ssp.row;
        ssg_tried = 0xFFu;
    }
    if (ssp.left != 1u || scn.req == SCN_END || ssg_tried == ssp.row)
        return 0;
    nx = ssong_next(ssp.row);
    if (nx >= ssong.count || (sc = ssong.scene[nx] % SCN_N) == scn.cur)
        return 0;
    q = scene_queue(sc);
    if (q == SQ_END)
        return 0;
    ssg_tried = ssp.row;                          /* (not every pass: an unpack is ~1 ms) */
    return q == SQ_FULL ? SP_FULL : q == SQ_AUTO ? SP_AUTO : 0u;
}

static uint32_t scene_poll(void)
{
    uint32_t r = ssong_poll() | (scene_done() ? SP_SWITCHED : 0u);
    if (scn.req == SCN_END) {
        if (!song.playing && transport_req != 1u && !chain.running && !chain.armed) {
            scn_irq_off();
            if (scn.req == SCN_END && !song.playing)
                scene_swap(0);
            scn_irq_on();
            r |= scene_done() ? SP_SWITCHED : 0u;
        } else {
            scn.clk = (uint8_t)scene_clock();
        }
    }
    if (scn.full) {
        r |= scn.full == 2u ? SP_AUTO : SP_FULL;
        scn.full = 0;
    }
    return r;
}
/* before a song starts or the project is written: nothing waiting, the bank whole (a swap packed away) */
static void scene_settle(void)
{
    scn.req = SCN_IDLE;
    scene_done();
}
