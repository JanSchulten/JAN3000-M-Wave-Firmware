/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 M-Vave-OP1 contributors */
/* SEQ > PATTERN (M-Vave-OP1, docs/PATTERN_PLAN.md): each track has 16 patterns (pattern n: what scene n holds on it),
 * each scene names the pattern each of its tracks plays (scene.c scb.off, scene_pat_set), on the firmware's own sources
 * (ui_test.c's harness):
 *   REF      scene 2's T1 set to pattern 3 plays scene 3's T1; an edit there is heard in scene 3, and back.
 *   NOW      playing: the pattern changes at once, the track on from the step it is at (modulo the new LEN), the
 *            other tracks, the automation of theirs and the FX TRACKS untouched; no switch waits after.
 *   AUTO     patterns whose automation together would be more than 128 records: AUTOMATION FULL, nothing changed.
 *   FULL     a bank fuller than its bytes with the table (the header 32 B longer): the change refused, nothing
 *            changed; a pick there still works (no table: the bank's bytes as before).
 *   BANK     no scene on a pattern not its own: the bank saved as version 1 (52 B header, as before); with one,
 *            version 2 (84 B, the table): saved and loaded, every scene as it was; damaged tables and headers refused.
 *   SONG     a scene waiting (the scene song's next, a pick by hand) is taken back by a change and waits again, and
 *            switches at the pattern's end with the new table.
 *   COPY     SEQ + OCT+ held: the copy on its own patterns (fresh copies of what the scene played), the scene copied
 *            still on its references; a scene whose pattern another plays is not free.
 *   CLEAR    SEQ + OCT- held: only the scene's own (the patterns numbered as it is, its FX TRACKS): another scene on
 *            one of them plays it empty, the patterns of other numbers it played stay; its table back to its own.
 *   PAGE     SEQ > PATTERN: the white keys (silent) and KNOB 1..4 set the patterns, PLAY the transport's, REC the
 *            track's, the panel's signature; screens into build/pattern_shots.
 *   FUZZ     4000 random changes, picks, copies, clears, edits, saves and loads against a model of the 64 patterns,
 *            the 16 records and the table: the tracks always the model's, the bank never holds what the tracks hold,
 *            within its bytes; a refused change changes nothing. Then 6000 more playing (SCENE CHANGE NEXT BAR): picks
 *            waiting for the bar while the music they leave grows (dropped at the bar when past the room), changes
 *            taking them back and queuing them again, copies and clears, the switches in the audio blocks.
 * Built and run by tests/run_tests.sh. */
#define UI_TEST_NO_MAIN 1
#include "ui_test.c"

static int bad;
static int ck(const char *what, int ok)
{
    printf("pattern: %-100s %s\n", what, ok ? "ok" : "FAIL");
    bad += !ok;
    return ok;
}
static uint32_t rs = 0x6D2B79F5u;
static uint32_t rnd32(void) { rs ^= rs << 13; rs ^= rs >> 17; rs ^= rs << 5; return rs; }
static uint32_t rnd(uint32_t n) { return n ? rnd32() % n : 0u; }
static void blk(void) { static int32_t o[2 * CTL]; mix_block(o, CTL); }

/* a track's pattern as the model keeps it: its steps, its automation (sorted), its PLAY bit, its LEN */
typedef struct {
    step_t st[NSTEP];
    uint32_t n;
    motion_event_t ev[MOTION_MAX];
    uint8_t on;
    int16_t len;
} tc_t;
static void tc_of(tc_t *c, const step_t *st, const motion_store_t *mo, uint32_t k, int16_t len)
{
    uint32_t i, j;
    memset(c, 0, sizeof *c);
    memcpy(c->st, st, sizeof c->st);
    for (i = 0; i < mo->count; i++) {
        motion_event_t e = mo->event[i];
        uint32_t key = (uint32_t)e.place << 8 | e.param;
        if (MO_TRK(&e) != k)
            continue;
        for (j = c->n; j > 0u && ((uint32_t)c->ev[j - 1u].place << 8 | c->ev[j - 1u].param) > key; j--)
            c->ev[j] = c->ev[j - 1u];
        c->ev[j] = e;
        c->n++;
    }
    c->on = (uint8_t)((mo->on >> k) & 1u);
    c->len = len;
}
static void tc_trk(tc_t *c, uint32_t k) { tc_of(c, trk[k].step, &motion, k, trk[k].p[P_SLEN]); }
static int tc_empty(const tc_t *c)
{
    uint32_t i;
    if (c->n || c->on)
        return 0;
    for (i = 0; i < NSTEP; i++)
        if (memcmp(&c->st[i], &SCN_REST, sizeof SCN_REST))
            return 0;
    return 1;
}
static int tc_eq(const tc_t *a, const tc_t *b)     /* (an empty pattern's LEN: the one it is reached from) */
{
    return !memcmp(a->st, b->st, sizeof a->st) && a->n == b->n && !memcmp(a->ev, b->ev, a->n * sizeof a->ev[0]) &&
           a->on == b->on && (tc_empty(a) || a->len == b->len);
}
static void tc_clear(tc_t *c)
{
    uint32_t i;
    memset(c, 0, sizeof *c);
    for (i = 0; i < NSTEP; i++)
        c->st[i] = SCN_REST;
}

static void melody(track_t *t, uint32_t base, uint32_t len)
{
    uint32_t i;
    for (i = 0; i < NSTEP; i++)
        step_clear(&t->step[i]);
    for (i = 0; i < len; i += 2u) {
        uint8_t n = (uint8_t)(base + i % 12u);
        put_step(t, i, 1, &n, ST_NOTE, 0);
    }
    t->p[P_SLEN] = (int16_t)len;
}
static void pat_setup(void)
{
    ui_power_on();
    stop_transport();
    song.g[G_BPM] = 120;
    frame();
}
static int idle_ok(void)                           /* the bank as scene.c keeps it (nothing waiting) */
{
    return scn.req == SCN_IDLE && scene_bank_check(scn.cur) && scb.used <= scn_cap();
}

/* ------------------------------------------------------------ REF --- */
static void test_ref(void)
{
    tc_t a, b, c;
    uint32_t ok, r;
    pat_setup();
    melody(&trk[0], 60, 16);                          /* scene 1: T1 A */
    melody(&trk[1], 48, 8);
    tc_trk(&a, 0);
    ok = scene_queue(2) == SQ_NOW;                    /* scene 3: T1 B */
    melody(&trk[0], 72, 12);
    tc_trk(&b, 0);
    ok &= scene_queue(1) == SQ_NOW && seq_is_empty(&trk[0]) && !scene_used(1);
    r = scene_pat_set(0, 2);
    tc_trk(&c, 0);
    ok &= r == PS_OK && tc_eq(&c, &b) && trk[0].p[P_SLEN] == 12 && scb.off[1][0] == 1u && scene_used(1) && idle_ok();
    ok &= seq_is_empty(&trk[1]);                      /* (T2 on its own pattern 2, empty) */
    ck("REF: scene 2, T1 set to pattern 3: scene 3's T1 plays (its LEN too); scene 2 holds something now", ok);
    {
        uint8_t n = 90;
        put_step(&trk[0], 13, 1, &n, ST_NOTE, 0);     /* an edit in scene 2 */
        trk[0].p[P_SLEN] = 14;
        tc_trk(&b, 0);
    }
    ok = scene_queue(2) == SQ_NOW;
    tc_trk(&c, 0);
    ok &= tc_eq(&c, &b) && trk[0].p[P_SLEN] == 14 && idle_ok();
    ok &= scene_queue(0) == SQ_NOW;
    tc_trk(&c, 0);
    ok &= tc_eq(&c, &a) && idle_ok();
    ok &= scene_queue(1) == SQ_NOW;
    tc_trk(&c, 0);
    ok &= tc_eq(&c, &b) && idle_ok();
    ck("  an edit of T1 in scene 2 is heard in scene 3 (the same pattern); scene 1 as it was; back in scene 2 the same", ok);
    r = scene_pat_set(0, 1);
    tc_trk(&c, 0);
    ok = r == PS_OK && seq_is_empty(&trk[0]) && !scb.off[1][0] && !scene_used(1) && idle_ok() &&
         scene_pat_set(0, 1) == PS_SAME;
    ok &= scene_queue(2) == SQ_NOW;
    tc_trk(&c, 0);
    ok &= tc_eq(&c, &b) && idle_ok();
    ck("  T1 back to pattern 2: empty, scene 2 empty again; scene 3's T1 kept; the same pattern again: PS_SAME", ok);
}

/* ------------------------------------------------------------ NOW --- */
static void test_now(void)
{
    tc_t b, c, t2;
    fxt_lane_t fx[FXT_N];
    uint32_t ok, i, idx, pos, idx2, pos2, r;
    pat_setup();
    melody(&trk[0], 72, 12);                          /* scene 3: T1 B, 12 steps */
    scene_queue(2);
    melody(&trk[0], 72, 12);
    tc_trk(&b, 0);
    scene_queue(0);
    melody(&trk[0], 60, 16);                          /* scene 1: T1 A, 16 steps; T2, its automation; an FX lane */
    melody(&trk[1], 48, 16);
    motion_set_event(&trk[1], 4, P_ATK, 10);
    fxt_lane[1].len = 8;
    fxt_lane[1].step[3] = PF_LPF + 1u;
    frame();
    tc_trk(&t2, 1);
    memcpy(fx, fxt_lane, sizeof fx);
    transport_req = 1;
    for (i = 0; i < 40000u && !(song.playing && trk[0].seq_idx >= 13u && trk[0].seq_pos < 0x7FFFFFFFu); i++)
        blk();
    idx = trk[0].seq_idx;
    pos = trk[0].seq_pos;
    idx2 = trk[1].seq_idx;
    pos2 = trk[1].seq_pos;
    r = scene_pat_set(0, 2);
    tc_trk(&c, 0);
    ok = r == PS_OK && idx >= 13u && trk[0].seq_idx == idx % 12u && trk[0].seq_pos == pos && tc_eq(&c, &b) &&
         trk[1].seq_idx == idx2 && trk[1].seq_pos == pos2 && scn.cur == 0u && scn.req == SCN_IDLE;
    tc_trk(&c, 1);
    ok &= tc_eq(&c, &t2) && !memcmp(fx, fxt_lane, sizeof fx) && idle_ok();
    printf("  now: T1 at step %u of 16 -> step %u of 12, %u samples in, kept\n", idx + 1u, trk[0].seq_idx + 1u, pos);
    ck("NOW: playing, T1 to pattern 3 at once: on from its step (14 of 16 -> 2 of 12), T2, its automation, the FX lanes untouched", ok);
    for (i = 0; i < 300u; i++)
        blk();
    ok = scn.cur == 0u && song.playing && (trk[0].seq_idx != idx % 12u || trk[0].seq_pos != pos);
    {
        uint32_t s0 = trk[1].seq_idx;
        for (i = 0; i < 40000u && trk[1].seq_idx == s0; i++)
            blk();
        ok &= trk[1].seq_idx == (s0 + 1u) % 16u;      /* (T2 on its grid: its next step, not step 1) */
    }
    ck("  nothing waits after: the scene plays on, T2 on to its next step", ok);
    stop_transport();
}

/* ------------------------------------------------------------ AUTO --- */
static void locks(uint32_t k, uint32_t n)        /* n locks on track k (REV on steps 1..64, then DLY) */
{
    uint32_t i;
    for (i = 0; i < n; i++)
        motion_set_lock(&trk[k], i % NSTEP, i < NSTEP ? P_REV : P_DLY, (int16_t)(i % 50u));
}
static void test_auto(void)
{
    tc_t c;
    uint32_t ok, i, r, n0;
    pat_setup();
    scene_queue(3);                                   /* scene 4: T1 with 60 locks */
    melody(&trk[0], 60, 16);
    locks(0, 60);
    scene_queue(0);                                   /* scene 1: T2 with 100 */
    melody(&trk[1], 48, 16);
    locks(1, 100);
    n0 = motion.count;
    tc_trk(&c, 0);
    r = scene_pat_set(0, 3);
    ok = n0 == 100u && r == PS_AUTO && motion.count == 100u && seq_is_empty(&trk[0]) && !scb.off[0][0] && idle_ok();
    ck("AUTO: T1 to a pattern with 60 records beside T2's 100: refused (AUTOMATION FULL), nothing changed", ok);
    for (i = 0; i < 50u; i++)                         /* (T2 down to 50: it fits) */
        motion_delete_event(&trk[1], i, P_REV);
    r = scene_pat_set(0, 3);
    ok = r == PS_OK && motion.count == 110u && scb.off[0][0] == 3u && idle_ok();
    ck("  T2 with 50: the change goes through (110 records)", ok);

    /* the patterns arriving alone: scene 1 on T1 4 and T2 5, each grown to 70 records in its own scene after */
    pat_setup();
    ok = scene_pat_set(0, 3) == PS_OK && scene_pat_set(1, 4) == PS_OK && scene_queue(3) == SQ_NOW;
    locks(0, 70);
    ok &= scene_queue(4) == SQ_NOW;
    locks(1, 70);
    ok &= scene_queue(6) == SQ_NOW;
    r = scene_queue(0);
    ok &= r == SQ_AUTO && scn.cur == 6u && !motion.count && idle_ok();
    ck("  a pick whose patterns together hold 140 records (each grown in its own scene): AUTOMATION FULL, nothing changed", ok);

    /* where a pattern goes: scene 3's T2 holds 100 records; scene 1's T1 on pattern 3 gets 60, then leaves */
    pat_setup();
    ok = scene_queue(2) == SQ_NOW;
    locks(1, 100);
    ok &= scene_queue(0) == SQ_NOW && scene_pat_set(0, 2) == PS_OK;
    locks(0, 60);
    n0 = motion.count;
    r = scene_queue(5);
    ok &= n0 == 60u && r == SQ_AUTO && scn.cur == 0u && motion.count == 60u && idle_ok();
    r = scene_pat_set(0, 0);
    ok &= r == PS_AUTO && scb.off[0][0] == 2u && motion.count == 60u && idle_ok();
    ck("  T1's pattern 3 (60 records) would go back beside scene 3's T2 (100): a pick and a change refused, nothing changed", ok);
}

/* ------------------------------------------------------------ FULL --- */
static chain_pattern_t pfill;
static void entry_put(uint32_t e, const chain_pattern_t *p)   /* entry e packed as p (a scene not playing) */
{
    scn_view_t v;
    uint32_t n, off;
    scn_view_pat(&v, p);
    n = scn_encode(&v, 0, 0);
    off = scb_resize(e, n);
    scn_encode(&v, scb.data + off, n);
}
static void pfill_empty(void)
{
    uint32_t k, i;
    memset(&pfill, 0, sizeof pfill);
    for (k = 0; k < NTRK; k++) {
        for (i = 0; i < NSTEP; i++)
            pfill.step[k][i] = SCN_REST;
        pfill.timing[k][0] = 16;
        pfill.timing[k][1] = TP[P_SDIV].def;
        pfill.timing[k][2] = TP[P_SSWING].def;
        pfill.timing[k][3] = TP[P_SGATE].def;
    }
    scn_key_clear(pfill.key);
}
static void bank_fill(uint32_t lo)              /* the bank past lo bytes (and less than 13 more), entries 9..15 */
{
    uint32_t e, k, i;
    for (e = 9; e < 15u; e++) {                   /* (dense tracks, one at a time, while one more fits below lo) */
        pfill_empty();
        for (k = 0; k < NTRK; k++) {
            for (i = 0; i < 64u; i++) {
                uint8_t n[4] = {(uint8_t)(40 + i), (uint8_t)(52 + k), 64, 90};
                memcpy(pfill.step[k][i].note, n, 4);
                pfill.step[k][i].n = 4;
                pfill.step[k][i].time = ST_NOTE;
                pfill.step[k][i].vel = 100;
                pfill.step[k][i].probability = (uint8_t)(1 + i);
                pfill.step[k][i].hit = (uint8_t)(i | 1u);
                pfill.step[k][i].acc = 1;
            }
            entry_put(e, &pfill);
            if (scb.used > lo) {                  /* (too much: this track left out, the rest 3 B at a time) */
                for (i = 0; i < NSTEP; i++)
                    pfill.step[k][i] = SCN_REST;
                entry_put(e, &pfill);
                e = 15;
                break;
            }
        }
    }
    pfill_empty();
    for (i = 0; i < NSTEP * NTRK && scb.used <= lo; i++) {   /* (then 3 B at a time) */
        pfill.step[i / NSTEP][i % NSTEP].note[0] = 1;
        entry_put(15, &pfill);
    }
}
static void test_used(void)                        /* a pattern of automation alone, its PLAY off: it holds something */
{
    uint32_t ok;
    pat_setup();
    scene_queue(2);
    motion_set_lock(&trk[0], 3, P_REV, 20);
    motion_set_enabled(&trk[0], 0);
    ok = !motion.on && motion.count == 1u && scene_queue(0) == SQ_NOW && scene_used(2) && pat_used(0, 2) &&
         scene_copy() == SC_EMPTY;
    melody(&trk[1], 50, 8);
    ok &= scene_copy() == SC_OK && scn.cur == 1u;     /* (scene 2 free, scene 3 not) */
    ck("USED: a pattern of one lock, its PLAY off, holds something (scene 3 used, not free for a copy)", ok);
}
static void test_full(void)
{
    tc_t c0, c1;
    uint32_t ok, r, used;
    pat_setup();                                       /* (scene 1 empty: a pick out of it takes no bytes) */
    bank_fill(SCN_CAP2 - SCN_OVH);                     /* (a change: an entry that takes a part counts SCN_OVH more) */
    used = scb.used;
    tc_trk(&c0, 0);
    printf("  full: %u B used (with the table: %u at most; without: %u)\n", used, SCN_CAP2, SCN_CAP);
    r = scene_pat_set(1, 5);
    tc_trk(&c1, 0);
    ok = used + SCN_OVH > SCN_CAP2 && used + SCN_OVH <= SCN_CAP && r == PS_FULL && !scn_refs() && scb.used == used && tc_eq(&c0, &c1) &&
         seq_is_empty(&trk[1]) && idle_ok();
    ck("FULL: a bank past the bytes it has with the table: a change refused (SCENE MEMORY FULL), nothing changed", ok);
    r = scene_queue(5);
    ok = r == SQ_NOW && scn.cur == 5u && idle_ok();
    r = scene_queue(0);
    tc_trk(&c1, 0);
    ok &= r == SQ_NOW && scn.cur == 0u && tc_eq(&c0, &c1) && idle_ok();
    ck("  a pick there still works and back (no table: the bank's bytes as before)", ok);
    {   /* each scene on its own patterns: a pick measures the scene leaving as it packs (as before), to the byte */
        scn_view_t v;
        uint32_t n;
        pat_setup();
        melody(&trk[0], 60, 16);
        melody(&trk[1], 48, 12);
        scn_view_trk(&v);
        n = scn_encode(&v, 0, 0);
        bank_fill(SCN_CAP - n - 13u);
        used = scb.used;
        r = scene_queue(5);
        ok = used + n <= SCN_CAP && used + n + SCN_OVH > SCN_CAP && r == SQ_NOW && scb.used == used + n && idle_ok();
        printf("  exact: %u B used, the scene leaving %u B: %u of %u after the pick\n", used, n, scb.used, SCN_CAP);
        ck("  each scene on its own patterns: the scene leaving measured to the byte (it fits with 13 B or less to spare)", ok);
    }
}

/* ------------------------------------------------------------ PAGE --- */
/* SEQ > PATTERN (ui_pages.c PATN_OPS): the white keys put the selected track on pattern 1..16, silently (the black keys
 * do nothing), its key lit; KNOB 1..4 turn T1..T4's pattern and select that track, clamped at 1 and 16 (no message
 * there); playing, a change at once, the track on from its step; PLAY is the transport's, REC arms the track; the
 * panel redraws on a change (its signature) and on a pattern filling elsewhere; screens into the directory given */
static uint32_t key_down_block(uint32_t k)        /* a key held over an audio block: its kb_note then; let go */
{
    uint32_t n;
    fm1_in.notes |= 1u << k; host_notes |= 1u << k; frame(); events_block(32);
    n = kb_note[k];
    fm1_in.notes &= ~(1u << k); frame(); events_block(32);
    return n;
}
static void test_page(const char *dir)
{
    uint32_t ok, k, h, i;
    pat_setup();
    melody(&trk[0], 60, 16);                          /* scene 1: T1, T2 */
    melody(&trk[1], 48, 8);
    ok = scene_queue(2) == SQ_NOW;                    /* scene 3: T1, T3 */
    melody(&trk[0], 72, 12);
    melody(&trk[2], 55, 16);
    ok &= scene_queue(0) == SQ_NOW;
    go_title("PATTERN");
    frame();
    if (dir) screen_save(dir, "pattern-scene1");
    ok &= song.grid == 3u && pat_keys_on() && cur_page()->fam == FAM_SEQ && !song.seq_mode;
    ck("PAGE: SEQ > PATTERN: the keys are the patterns' (song.grid 3), no step cursor", ok);
    k = key_at(0, 2);                                 /* A3: the third white key, pattern 3 */
    ui.msg_t = 0;
    ok = key_down_block(k) == KB_SILENT && scb.off[0][0] == 2u && pat_of(0, 0) == 2u && msg_is("T1 PATTERN 3");
    ok &= trk[0].p[P_SLEN] == 12;
    ok &= (key_leds(0) >> k & 1u) && !(key_leds(0) >> key_at(0, 0) & 1u);
    ck("  a white key (A3): T1 on pattern 3 (scene 3's T1 plays, its LEN), silently, that key lit", ok);
    ok = key_down_block(key_at(1, 0)) == KB_SILENT && key_down_block(key_at(1, 2)) == KB_SILENT && scb.off[0][0] == 2u;
    ok &= key_down_block(key_at(0, 15)) == KB_SILENT && pat_of(0, 0) == 15u && seq_is_empty(&trk[0]);
    ok &= key_down_block(key_at(0, 0)) == KB_SILENT && pat_of(0, 0) == 0u && trk[0].p[P_SLEN] == 16;
    ck("  the black keys do nothing; G5: pattern 16 (empty), F3: back on its own (pattern 1)", ok);
    turn(EN_K3, 2);
    ok = song.sel == 2u && pat_of(0, 2) == 2u && msg_is("T3 PATTERN 3") && !seq_is_empty(&trk[2]);
    ui.msg_t = 0;
    turn(EN_K3, 40);
    ok &= pat_of(0, 2) == 15u && msg_is("T3 PATTERN 16");
    ui.msg_t = 0;
    turn(EN_K3, 3);
    ok &= pat_of(0, 2) == 15u && !ui.msg_t;
    turn(EN_K3, -40);
    ok &= pat_of(0, 2) == 0u && msg_is("T3 PATTERN 1");
    ck("KNOB 3: T3 selected, its pattern up (3), to 16 and no further (no message there), down to 1", ok);
    turn(EN_K1, 2);                                   /* (T1 on scene 3's again) */
    if (dir) { ui.msg_t = 0; frame(); screen_save(dir, "pattern-t1-on-3"); }
    frames(400);
    press(B_PLAY);
    for (i = 0; i < 40u; i++) events_block(32);
    ok = song.playing && !chain.running;
    h = trk[1].seq_idx;
    turn(EN_K1, -2);                                  /* T1 back on its own, playing: at once */
    events_block(32);
    ok &= pat_of(0, 0) == 0u && trk[0].p[P_SLEN] == 16 && scn.req == SCN_IDLE && song.playing;
    ok &= trk[1].seq_idx == h || trk[1].seq_idx == (h + 1u) % (uint32_t)trk[1].p[P_SLEN];
    if (dir) { frame(); screen_save(dir, "pattern-playing"); }
    ck("PLAY: the transport (not a chain); KNOB 1 playing: T1 back on its own at once, T2 plays on", ok);
    frames(400);
    press(B_REC);
    ok = song.rec == 1u;
    frames(400);
    press(B_REC);
    ok &= !song.rec;
    frames(400);
    press(B_PLAY);
    events_block(32);
    ok &= !song.playing;
    ck("REC arms the selected track (T1), again disarms; PLAY stops", ok);
    h = PATN_OPS.sig(0);
    scene_pat_set(1, 2);
    ok = PATN_OPS.sig(0) != h;
    h = PATN_OPS.sig(0);
    ok &= PATN_OPS.sig(0) == h;
    melody(&trk[3], 40, 4);                           /* T4's own pattern fills: its cell's look */
    ok &= PATN_OPS.sig(0) != h;
    h = PATN_OPS.sig(0);
    track_select(3);
    ok &= PATN_OPS.sig(0) != h;
    ck("the panel's signature: a change, a pattern filling, the track selected each redraw it; nothing else", ok);
    stop_transport();
}

/* ------------------------------------------------------------ BANK --- */
static void bank5(void)                            /* a project saved in slot 3: scene 5 playing, its T1 on pattern 3 */
{
    pat_setup();
    melody(&trk[0], 60, 16);
    scene_queue(2);
    melody(&trk[0], 72, 12);
    melody(&trk[2], 36, 8);
    scene_queue(4);
    scene_pat_set(0, 2);
    project_save_as(2, "PAT");
}
static void test_bank(void)
{
    tc_t a, b, c;
    uint32_t ok;
    pat_setup();
    melody(&trk[0], 60, 16);
    tc_trk(&a, 0);
    scene_queue(2);
    melody(&trk[0], 72, 12);
    melody(&trk[2], 36, 8);
    tc_trk(&b, 0);
    scene_queue(4);
    ok = project_save_as(2, "PAT") == 0 && scb_ram[2].h.h.ver == 1u && scb_ram[2].h.h.size == 52u;
    ck("BANK: no scene on a pattern not its own: saved as version 1 (52 B header, as before)", ok);
    ok = scene_pat_set(0, 2) == PS_OK && scene_pat_set(3, 0) == PS_OK;   /* scene 5: T1 on 3, T4 on 1 */
    ok &= project_save_as(2, "PAT") == 0 && scb_ram[2].h.h.ver == 2u && scb_ram[2].h.h.size == 84u &&
          scb_ram[2].h.map[4u * NTRK / 2u] == (uint8_t)((2u - 4u) & 15u) &&
          scb_ram[2].h.map[(4u * NTRK + 3u) / 2u] == (uint8_t)(((0u - 4u) & 15u) << 4);
    {
        project_store_t slot = proj_slot[2];
        pat_setup();                                   /* (another project now; the slot kept) */
        proj_slot[2] = slot;
    }
    melody(&trk[1], 50, 4);
    scene_queue(7);
    project_load(2);
    tc_trk(&c, 0);
    ok &= msg_is("LOADED") && scn.cur == 4u && scb.off[4][0] == 14u && scb.off[4][3] == 12u && tc_eq(&c, &b) &&
          seq_is_empty(&trk[2]) && idle_ok();
    ok &= scene_queue(2) == SQ_NOW;
    tc_trk(&c, 0);
    ok &= tc_eq(&c, &b) && !seq_is_empty(&trk[2]) && idle_ok();
    ok &= scene_queue(0) == SQ_NOW;
    tc_trk(&c, 0);
    ok &= tc_eq(&c, &a) && idle_ok();
    ck("  scene 5 on patterns 3 and 1: version 2 (84 B, the table); loaded, every scene as it was, scene 5 playing", ok);
    ok = scene_queue(4) == SQ_NOW && scene_pat_set(0, 4) == PS_OK && scene_pat_set(3, 4) == PS_OK && !scn_refs();
    ok &= project_save_as(2, "PAT") == 0 && scb_ram[2].h.h.ver == 1u && scb_ram[2].h.h.size == 52u;
    ck("  every scene on its own again: version 1 again", ok);
    bank5();
    scb_ram[2].h.h.size = 52;                         /* (version 2 with a short header: refused, the bank emptied) */
    project_load(2);
    ok = msg_is("LOADED") && !scb.used && !scn_refs() && scn.cur == 0u;
    bank5();
    scb_ram[2].h.h.ver = 3;
    project_load(2);
    ok &= msg_is("LOADED") && !scb.used && !scn_refs();
    bank5();                                           /* (scene 5's T3 on pattern 3: scene 3's T3 holds steps there) */
    scb_ram[2].h.map[(4u * NTRK + 2u) / 2u] = (uint8_t)((scb_ram[2].h.map[(4u * NTRK + 2u) / 2u] & 0xF0u) |
                                                       ((2u - 4u) & 15u));
    project_load(2);
    ok &= msg_is("LOADED") && !scb.used && !scn_refs();
    bank5();                                           /* (as saved: taken) */
    project_load(2);
    ok &= msg_is("LOADED") && scb.used && scn_refs() && scn.cur == 4u && idle_ok();
    ck("  refused, the bank emptied: version 2 with a short header, version 3, a table under which the bank holds what the tracks hold", ok);
}

/* ------------------------------------------------------------ SONG --- */
static void test_song(void)
{
    tc_t c, cc;
    uint32_t ok, i, r;
    pat_setup();
    melody(&trk[0], 60, 16);
    scene_queue(1);
    melody(&trk[0], 66, 8);                           /* scene 2: T1 C (8 steps) */
    tc_trk(&cc, 0);
    scene_queue(0);
    memset(&ssong, 0, sizeof ssong);
    ssong.scene[0] = 0;
    ssong.repeat[0] = 1;
    ssong.scene[1] = 1;
    ssong.repeat[1] = 1;
    ssong.count = 2;
    ok = ssong_start(0) == SQ_NOW;
    for (i = 0; i < 40000u && !(scn.req == SCN_END && scn.next == 1u); i++) {
        blk();
        if (!(i % 32u))
            frame();
    }
    ok &= scn.req == SCN_END && scn.next == 1u && scn.cur == 0u;
    r = scene_pat_set(2, 1);                          /* (T3 to pattern 2 while scene 2 waits) */
    ok &= r == PS_OK && scn.req == SCN_END && scn.next == 1u && scb.off[0][2] == 1u;
    for (i = 0; i < 60000u && scn.cur != 1u; i++)
        blk();
    frame();
    tc_trk(&c, 0);
    ok &= scn.cur == 1u && tc_eq(&c, &cc) && ssp.on && ssp.row == 1u;
    ck("SONG: the scene song's next scene waits; a change takes it back and it waits again, switching at the pattern's end", ok);
    ssong_off();
    stop_transport();
    for (i = 0; i < 4u; i++)
        frame();
    ok = idle_ok();
    transport_req = 1;
    for (i = 0; i < 200u; i++)
        blk();
    r = scene_queue(3);
    ok &= r == SQ_END && scene_pat_set(1, 0) == PS_OK && scn.req == SCN_END && scn.next == 3u;
    for (i = 0; i < 60000u && scn.cur != 3u; i++)
        blk();
    ok &= scn.cur == 3u;
    stop_transport();
    frame();
    ok &= idle_ok();
    ck("  a pick by hand waiting: taken back by a change, waits again and switches", ok);
    /* .. and one that no longer fits with the table (the bank's bytes 32 less, the scene leaving counted per pattern) */
    pat_setup();
    melody(&trk[0], 60, 16);
    melody(&trk[1], 48, 12);
    bank_fill(7700);
    transport_req = 1;
    for (i = 0; i < 200u; i++)
        blk();
    r = scene_queue(5);
    ok = r == SQ_END;
    r = scene_pat_set(2, 7);
    ok &= r == PS_PICK_FULL && scn.req == SCN_IDLE && scb.off[0][2] == 7u && scn.cur == 0u;
    stop_transport();
    frame();
    ok &= idle_ok();
    printf("  pick dropped: %u B used\n", scb.used);
    ck("  a pick by hand that no longer fits after a change: dropped and said (PS_PICK_FULL), the change made", ok);
}

/* ------------------------------------------------------------ COPY / CLEAR --- */
static void test_copy_clear(void)
{
    tc_t a, b, c, t2;
    uint32_t ok, r;
    pat_setup();
    scene_queue(2);
    melody(&trk[0], 72, 12);                          /* pattern 3 of T1: B */
    tc_trk(&b, 0);
    scene_queue(1);
    melody(&trk[1], 40, 8);                           /* scene 2: T2 and T3 its own */
    melody(&trk[2], 44, 8);
    scene_queue(0);
    melody(&trk[1], 50, 16);                          /* scene 1: T1 on 3 (B), T2 its own */
    scene_pat_set(0, 2);
    tc_trk(&t2, 1);
    r = scene_copy();
    tc_trk(&c, 0);
    ok = r == SC_OK && scn.cur == 3u && !scb.off[3][0] && scb.off[0][0] == 2u && tc_eq(&c, &b) && idle_ok();
    tc_trk(&c, 1);
    ok &= tc_eq(&c, &t2);
    ck("COPY: scene 1 (T1 on pattern 3) copied to scene 4 (2 used, 3 played by scene 1: not free), on its own patterns", ok);
    {
        uint8_t n = 99;
        put_step(&trk[0], 1, 1, &n, ST_NOTE, 0);      /* the copy's T1 edited: pattern 3 untouched */
        tc_trk(&a, 0);
    }
    ok = scene_queue(2) == SQ_NOW;
    tc_trk(&c, 0);
    ok &= tc_eq(&c, &b);
    ok &= scene_queue(3) == SQ_NOW;
    tc_trk(&c, 0);
    ok &= tc_eq(&c, &a) && idle_ok();
    ck("  the copy's own: an edit of its T1 is not heard in scene 3 or scene 1", ok);

    /* CLEAR: scene 1 (T1 on 3, T2 its own pattern 1) with scene 2's T2 on pattern 1 */
    ok = scene_queue(1) == SQ_NOW && scene_pat_set(1, 0) == PS_OK && scene_queue(0) == SQ_NOW;
    r = scene_clear();
    ok &= r == SC_OK && scn.cur == 1u && seq_is_empty(&trk[1]) && !seq_is_empty(&trk[2]) && scb.off[1][1] == 15u &&
          !scb.off[0][0] && !scb.off[0][1] && idle_ok();
    ok &= scene_queue(2) == SQ_NOW;
    tc_trk(&c, 0);
    ok &= tc_eq(&c, &b) && idle_ok();
    ok &= scene_queue(0) == SQ_NOW && seq_is_empty(&trk[0]) && seq_is_empty(&trk[1]) && !scene_used(0);
    ck("CLEAR: only its own: scene 2's T2 (on pattern 1) plays it empty; pattern 3 of T1 stays; scene 1 on its own, empty", ok);
}

/* ------------------------------------------------------------ FUZZ --- */
static tc_t mdl[NTRK][SCN_N];
static fxt_lane_t mfx[SCN_N][FXT_N];
static uint8_t moff[SCN_N][NTRK], mcur;
static uint32_t mpat(uint32_t s, uint32_t k) { return (s + moff[s][k]) % SCN_N; }
static int fx_empty(const fxt_lane_t *fx)
{
    static const fxt_lane_t z[FXT_N];
    return !memcmp(fx, z, sizeof z);
}
static int m_used(uint32_t s, uint32_t w)          /* scene s holds something in the model (w: its patterns gone) */
{
    uint32_t k;
    if (s == w)
        return 0;
    if (!fx_empty(mfx[s]))
        return 1;
    for (k = 0; k < NTRK; k++)
        if (mpat(s, k) != w && !tc_empty(&mdl[k][mpat(s, k)]))
            return 1;
    return 0;
}
static void m_take(void)                           /* the model takes the tracks (after an edit) */
{
    uint32_t k;
    for (k = 0; k < NTRK; k++)
        tc_trk(&mdl[k][mpat(mcur, k)], k);
    memcpy(mfx[mcur], fxt_lane, sizeof fxt_lane);
}
static int m_check(void)
{
    uint32_t k, s;
    tc_t c;
    int ok = scn.cur == mcur && !memcmp(scb.off, moff, sizeof moff) && idle_ok() &&
             !memcmp(fxt_lane, mfx[mcur], sizeof fxt_lane);
    for (k = 0; k < NTRK; k++) {
        tc_trk(&c, k);
        ok &= tc_eq(&c, &mdl[k][mpat(mcur, k)]);
    }
    for (s = 0; s < SCN_N; s++)
        ok &= scene_used(s) == m_used(s, SCN_N);
    return ok;
}
static void edit(void)
{
    uint32_t k = rnd(NTRK), i, n;
    switch (rnd(6)) {
    case 0:                                            /* a few notes */
        for (n = 1 + rnd(4); n--;) {
            uint8_t nt = (uint8_t)(36 + rnd(48));
            put_step(&trk[k], rnd(NSTEP), 1 + rnd(2), (const uint8_t[]){nt, (uint8_t)(nt + 7u)}, ST_NOTE, 0);
        }
        break;
    case 1:                                            /* the track emptied */
        for (i = 0; i < NSTEP; i++)
            step_clear(&trk[k].step[i]);
        motion_clear(&trk[k]);
        break;
    case 2:                                            /* automation, sometimes a burst */
        for (n = rnd(3) ? 1 + rnd(3) : 20 + rnd(30); n--;)
            motion_set_lock(&trk[k], rnd(NSTEP), rnd(2) ? P_REV : P_DLY, (int16_t)rnd(50));
        break;
    case 3:                                            /* dense (the bank fills) */
        for (i = 0; i < NSTEP; i += 1u + rnd(2)) {
            uint8_t nt[4] = {(uint8_t)rnd(128), (uint8_t)rnd(128), (uint8_t)rnd(128), (uint8_t)rnd(128)};
            put_step(&trk[k], i, 4, nt, ST_NOTE, rnd(4));
            trk[k].step[i].probability = (uint8_t)(1 + rnd(100));
            trk[k].step[i].hit = (uint8_t)rnd(256);
        }
        break;
    case 4:
        if (rnd(2))
            trk[k].p[P_SLEN] = (int16_t)(1 + rnd(NSTEP));
        else
            motion_set_enabled(&trk[k], rnd(2));      /* (PLAY off: automation alone still holds something) */
        break;
    default:                                           /* an FX lane */
        i = rnd(FXT_N);
        if (rnd(3))
            fxt_lane[i].step[rnd(NSTEP)] = (uint8_t)(PF_LPF + 1u);
        else
            memset(&fxt_lane[i], 0, sizeof fxt_lane[i]);
        break;
    }
    m_take();
}
static void test_fuzz(void)
{
    uint32_t it, k, s, r, ok = 1, first = 0, ops[8] = {0}, refused = 0;
    pat_setup();
    for (k = 0; k < NTRK; k++)
        for (s = 0; s < SCN_N; s++)
            tc_clear(&mdl[k][s]);
    memset(mfx, 0, sizeof mfx);
    memset(moff, 0, sizeof moff);
    mcur = 0;
    m_take();
    for (it = 0; it < 4000u && ok; it++) {
        uint32_t op = rnd(16);
        if (op < 5u) {                                 /* a pattern */
            uint32_t p;
            k = rnd(NTRK);
            p = rnd(SCN_N);
            r = scene_pat_set(k, p);
            if (r == PS_OK)
                moff[mcur][k] = (uint8_t)((p + SCN_N - mcur) % SCN_N);
            ok &= r == PS_OK || r == PS_SAME || r == PS_FULL || r == PS_AUTO;
            refused += r == PS_FULL || r == PS_AUTO;
            ops[0]++;
        } else if (op < 8u) {                          /* a pick */
            s = rnd(SCN_N);
            r = scene_queue(s);
            if (r == SQ_NOW)
                mcur = (uint8_t)s;
            ok &= r == SQ_NOW || (r == SQ_SAME && s == mcur) || r == SQ_FULL || r == SQ_AUTO;
            refused += r == SQ_FULL || r == SQ_AUTO;
            ops[1]++;
        } else if (op == 8u) {                         /* a copy */
            uint32_t f, from = mcur, free = SCN_N;
            for (f = 1; f < SCN_N && free == SCN_N; f++) {
                uint32_t g = (mcur + f) % SCN_N, used = m_used(g, SCN_N), j, kk;
                for (kk = 0; kk < NTRK; kk++)
                    used |= !tc_empty(&mdl[kk][g]);
                used |= !fx_empty(mfx[g]);
                for (j = 0; j < SCN_N; j++)
                    for (kk = 0; kk < NTRK; kk++)
                        used |= j != g && mpat(j, kk) == g;
                if (!used)
                    free = g;
            }
            r = scene_copy();
            if (r == SC_OK) {
                ok &= scn.cur == free;
                for (k = 0; k < NTRK; k++)
                    mdl[k][free] = mdl[k][mpat(from, k)];
                memcpy(mfx[free], mfx[from], sizeof mfx[free]);
                memset(moff[free], 0, NTRK);
                mcur = (uint8_t)free;
            } else {
                ok &= r == SC_EMPTY ? !m_used(mcur, SCN_N) : r == SC_NONE ? free == SCN_N : r == SC_FULL || r == SC_AUTO;
                refused += r == SC_FULL || r == SC_AUTO;
            }
            ops[2]++;
        } else if (op == 9u) {                         /* a clear */
            uint32_t w = mcur, t = w, own = !fx_empty(mfx[w]);
            for (k = 0; k < NTRK; k++)
                own |= !tc_empty(&mdl[k][w]) || moff[w][k];
            for (s = w; s-- > 0u && t == w;)
                if (m_used(s, w))
                    t = s;
            for (s = w + 1u; s < SCN_N && t == w; s++)
                if (m_used(s, w))
                    t = s;
            r = scene_clear();
            if (r == SC_OK) {
                for (k = 0; k < NTRK; k++)
                    tc_clear(&mdl[k][w]);
                memset(mfx[w], 0, sizeof mfx[w]);
                memset(moff[w], 0, NTRK);
                mcur = (uint8_t)t;
            } else {
                ok &= r == SC_EMPTY ? !own : r == SC_FULL || r == SC_AUTO;
                refused += r == SC_FULL || r == SC_AUTO;
            }
            ops[3]++;
        } else if (op == 10u && !rnd(4)) {             /* saved and loaded */
            ok &= project_save_as(2, "FZ") == 0;
            project_load(2);
            ok &= msg_is("LOADED");
            ops[4]++;
        } else {
            edit();
            ops[5]++;
        }
        if (ok && !m_check()) {
            ok = 0;
            first = it;
        }
    }
    printf("  fuzz: %u steps (%u patterns, %u picks, %u copies, %u clears, %u saves, %u edits; %u refused), %u B used, "
           "the table %s\n", it, ops[0], ops[1], ops[2], ops[3], ops[4], ops[5], refused, scb.used,
           scn_refs() ? "written" : "not written");
    if (!ok)
        printf("  fuzz: first wrong after step %u\n", first);
    ck("FUZZ: 4000 random changes, picks, copies, clears, edits, saves: the tracks the model's, the bank within its bytes", ok);
}

/* the same playing (SCENE CHANGE NEXT BAR: a pick waits up to a bar): picks wait, the music they leave grows meanwhile
 * (edits, as recording does), changes take them back and queue them again, the switch happens in the audio blocks */
static int m_check_wait(void)                      /* (a pick waiting: its buffer not touched, the bank not checked) */
{
    uint32_t k;
    tc_t c;
    int ok = scn.cur == mcur && !memcmp(scb.off, moff, sizeof moff) && !memcmp(fxt_lane, mfx[mcur], sizeof fxt_lane);
    for (k = 0; k < NTRK; k++) {
        tc_trk(&c, k);
        ok &= tc_eq(&c, &mdl[k][mpat(mcur, k)]);
    }
    return ok;
}
static void test_fuzz_play(void)
{
    uint32_t it, k, s, r, ok = 1, first = 0, sw = 0, dropped = 0, kept = 0, requeued = 0;
    for (it = 0; it < 6000u && ok; it++) {
        uint32_t op, wait, wn;
        if (!(it % 600u)) {                          /* (ten rounds, each from an empty bank: it fills up) */
            stop_transport();
            pat_setup();
            for (k = 0; k < NTRK; k++)
                for (s = 0; s < SCN_N; s++)
                    tc_clear(&mdl[k][s]);
            memset(mfx, 0, sizeof mfx);
            memset(moff, 0, sizeof moff);
            mcur = 0;
            menu_put(MI_SCENE, 1);
            frame();
            m_take();
            transport_req = 1;
            for (s = 0; s < 64u; s++)
                blk();
        }
        op = rnd(16);
        wait = scn.req == SCN_END;
        wn = scn.next;
        if (wait && rnd(2))                          /* (while one waits, mostly edits: the music grows) */
            op = 15;
        if (op < 5u) {
            uint32_t p;
            k = rnd(NTRK);
            p = rnd(SCN_N);
            r = scene_pat_set(k, p);
            if (r == PS_OK || r == PS_PICK_FULL || r == PS_PICK_AUTO)
                moff[mcur][k] = (uint8_t)((p + SCN_N - mcur) % SCN_N);
            ok &= r == PS_OK || r == PS_SAME || r == PS_FULL || r == PS_AUTO ||
                  (wait && (r == PS_PICK_FULL || r == PS_PICK_AUTO) && scn.req == SCN_IDLE);
            if (wait && scn.req == SCN_END)          /* (the pick waits again, for the same scene) */
                ok &= scn.next == wn, requeued++;
            else if (wait)
                ok &= r != PS_OK && r != PS_SAME;    /* (dropped: said) */
        } else if (op < 8u && !wait) {
            s = rnd(SCN_N);
            r = scene_queue(s);
            ok &= r == SQ_END || (r == SQ_SAME && s == mcur) || r == SQ_FULL || r == SQ_AUTO;
        } else if (op < 10u) {                       /* the audio up to the switch (a bar at most) */
            for (s = 0; s < 4000u && scn.req == SCN_END; s++)
                blk();
            ok &= scn.req == SCN_IDLE;
            if (wait) {
                if (scn.cur == wn)
                    mcur = (uint8_t)wn, sw++;
                else
                    ok &= scn.cur == mcur && scn.full, dropped++;
                scn.full = 0;
            }
            scene_done();
        } else if (op == 10u && !rnd(3)) {           /* a copy (takes a pick waiting back) */
            uint32_t from = mcur;
            r = scene_copy();
            if (r == SC_OK) {
                for (k = 0; k < NTRK; k++)
                    mdl[k][scn.cur] = mdl[k][mpat(from, k)];
                memcpy(mfx[scn.cur], mfx[from], sizeof mfx[0]);
                memset(moff[scn.cur], 0, NTRK);
                mcur = scn.cur;
                ok &= scn.req == SCN_IDLE;
            }
        } else if (op == 11u && !rnd(3)) {           /* a clear (takes a pick waiting back) */
            uint32_t w = mcur;
            r = scene_clear();
            if (r == SC_OK) {
                for (k = 0; k < NTRK; k++)
                    tc_clear(&mdl[k][w]);
                memset(mfx[w], 0, sizeof mfx[w]);
                memset(moff[w], 0, NTRK);
                mcur = scn.cur;
                ok &= scn.req == SCN_IDLE;
            }
        } else {
            edit();
            kept += wait;
        }
        if (ok && !(scn.req == SCN_END ? m_check_wait() : (scene_done(), m_check()))) {
            ok = 0;
            first = it;
        }
    }
    stop_transport();
    printf("  fuzz playing: %u steps, %u switches at the bar, %u dropped there (grown past the room), %u edits while one "
           "waited, %u picks waiting again after a change; %u B used\n", it, sw, dropped, kept, requeued, scb.used);
    if (!ok)
        printf("  fuzz playing: first wrong after step %u\n", first);
    menu_put(MI_SCENE, 0);
    frame();
    ok &= sw > 100u && dropped > 5u && requeued > 50u;
    ck("  playing: picks waiting for the bar, the music growing meanwhile, changes queuing them again: always the model's", ok);
}

int main(int argc, char **argv)
{
    test_page(argc > 1 ? argv[1] : 0);
    test_ref();
    test_now();
    test_auto();
    test_used();
    test_full();
    test_bank();
    test_song();
    test_copy_clear();
    test_fuzz();
    test_fuzz_play();
    if (bad) {
        printf("pattern: %d FAILED\n", bad);
        return 1;
    }
    printf("pattern: all ok\n");
    return 0;
}
