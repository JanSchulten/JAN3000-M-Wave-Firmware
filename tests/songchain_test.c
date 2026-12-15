/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 M-Vave-OP1 contributors */
/* SONG as the OP-Z's pattern chains (M-Vave-OP1: song_chain.c chain_next_row), on the real sequencer, project and UI
 * sources (the stubs of tests/ui_test.c). The device's page no longer edits or plays the chain (SEQ > PATTERN is the
 * scenes' patterns now: docs/PATTERN_PLAN.md); a stored one still loads, saves and plays from the editor
 * (editor.c ED_SONG: chain_config set stopped, chain_prepare), and the ISR's side of a chain handed over while it plays
 * (chain_next, chain.req) stays. These checks drive that side directly:
 *   LOOP     a LOOP song starts over at its end; END STOP handed over while it plays ends it there; kept with the
 *            project.
 *   LIVE     playing: a new chain starts at the end of the loop playing (its repeats not waited for); an added section
 *            plays after the ones before; a cell edited plays when its section comes; a slot not saved plays silent;
 *            STOP drops what waits; the FX TRACKS play on.
 *   PAGE     SEQ > PATTERN: PLAY runs the transport (not the chain), REC arms the selected track (no chain typing).
 * Built and run by tests/run_tests.sh. */
#define UI_TEST_NO_MAIN 1
#include "ui_test.c"

static int bad;
#define SLOT_NOTE(s) (60u + 5u * (s))
/* the slots A..C saved: every track 4 steps of a 1/16, step 1 a note of its own; D not saved */
static void four_patterns(void)
{
    uint32_t s, i;
    ui_power_on();
    song.g[G_BPM] = 120;
    for (s = 0; s < 3u; s++) {
        for (i = 0; i < NTRK; i++) {
            track_defaults_steps(&trk[i]);
            trk[i].p[P_SLEN] = 4;
            trk[i].p[P_SDIV] = 2;
            trk[i].p[P_SSWING] = 0;
            trk[i].step[0] = (step_t){{(uint8_t)SLOT_NOTE(s), 0, 0, 0}, 1, ST_NOTE, 0, 96, 0, 0};
        }
        project_save(s);
    }
    chain_defaults(&chain_config);
    fm1_ms += 1000u;
    frames(400);
}
static uint32_t playing(void) { return chain.lane[0]; }             /* the slot track 1 plays */
static int row_is(uint32_t r, uint32_t s, uint32_t rep)
{
    chain_row_t w = chain_row_of(s, rep);
    return !memcmp(&chain_config.row[r], &w, sizeof w);
}
/* a chain of whole sections (every track on one slot), LOOP on: slots s[0..n-1], repeats rep[] */
static void chain_set(const uint8_t *s, const uint8_t *rep, uint32_t n)
{
    uint32_t i;
    chain_defaults(&chain_config);
    for (i = 0; i < n; i++)
        chain_config.row[i] = chain_row_of(s[i], rep[i]);
    chain_config.count = (uint8_t)n;
    chain_config.rsv[0] |= CHAIN_LOOP;
}
/* chain_config handed to the song playing as an edit (CHN_EDIT) or a new chain (CHN_NEW); a new chain waiting stays one
 * (the main loop's side, as the device did while its page typed chains) */
static void hand_over(uint32_t kind)
{
    if (!chain_busy() || !chain_valid(&chain_config))
        return;
    fm1_irq_off();
    if (chain.req > kind)
        kind = chain.req;
    chain_next = chain_config;
    chain.req = (uint8_t)kind;
    fm1_irq_on();
}
/* on until the next loop of a section starts (track 1 back on its step 1: every lane is 4 steps); the slot it plays */
static uint32_t next_section(void)
{
    uint32_t guard = 0;
    while (chain.running && trk[0].seq_idx == 0u && guard++ < 100000u)
        events_block(CTL);
    while (chain.running && trk[0].seq_idx != 0u && guard++ < 100000u)
        events_block(CTL);
    return playing();
}
static void blocks_n(uint32_t n) { while (n--) events_block(CTL); }
static void start(void) { chain_prepare(); events_block(CTL); }
static void stop(void) { transport_req = 2; events_block(CTL); }

static void test_loop(void)
{
    static const uint8_t S[] = {0, 1, 2}, R[] = {2, 1, 1};
    uint32_t ok;
    four_patterns();
    chain_set(S, R, 3);
    start();
    ok = chain.running && playing() == 0u && seq_steps(&trk[0])[0].note[0] == SLOT_NOTE(0);
    ok &= next_section() == 0u && chain.remaining == 1u;
    ok &= next_section() == 1u && seq_steps(&trk[0])[0].note[0] == SLOT_NOTE(1);
    ok &= next_section() == 2u;
    ok &= next_section() == 0u && chain.row == 0u && song.playing;
    bad += check("LOOP: A A B C, then A again (the song goes on)", ok);
    chain_config.rsv[0] &= (uint8_t)~CHAIN_LOOP;
    hand_over(CHN_EDIT);
    ok = chain.req == CHN_EDIT;
    ok &= next_section() == 0u && next_section() == 1u && next_section() == 2u && chain.running;
    next_section();
    ok &= !song.playing && !chain.running;
    bad += check("END STOP handed over while it plays: the song stops at its end", ok);
    chain_config.rsv[0] |= CHAIN_LOOP;
    project_save(0);
    chain_defaults(&chain_config);
    project_load(0);
    bad += check("END LOOP: kept with the project", (chain_config.rsv[0] & CHAIN_LOOP) && chain_config.count == 3u &&
                 row_is(0, 0, 2) && row_is(2, 2, 1));
}

static void test_live(void)
{
    static const uint8_t AB[] = {0, 1}, R2[] = {2, 1}, C[] = {2}, R1[] = {1}, CB[] = {2, 1}, R11[] = {1, 1},
                         ABB[] = {0, 1}, R12[] = {1, 2}, D[] = {3}, A[] = {0};
    uint32_t ok;
    four_patterns();
    chain_set(AB, R2, 2);
    start();
    blocks_n(100);
    chain_set(C, R1, 1);
    hand_over(CHN_NEW);
    ok = chain.req == CHN_NEW && playing() == 0u && chain.remaining == 2u;
    ok &= next_section() == 2u && chain.row == 0u && chain.config.count == 1u && !chain.req;
    bad += check("playing A (x2): a new chain C starts at the end of A's loop now, not after its repeats", ok);
    chain_set(CB, R11, 2);
    hand_over(CHN_EDIT);
    ok = chain.req == CHN_EDIT;
    ok &= next_section() == 1u && next_section() == 2u;
    bad += check("  B added while C plays: after C, then C again (the chain C B loops)", ok);
    chain_set(ABB, R12, 2);
    hand_over(CHN_NEW);
    hand_over(CHN_EDIT);                              /* (a new chain waiting stays one) */
    ok = chain.req == CHN_NEW;
    ok &= next_section() == 0u && next_section() == 1u && chain.remaining == 2u && next_section() == 1u &&
          next_section() == 0u;
    bad += check("  a new chain A B x2 within one loop: from A when that loop ends", ok);
    chain_config.row[1].slot[0] = 2;                  /* section 2, T1: B -> C */
    hand_over(CHN_EDIT);
    ok = chain.req == CHN_EDIT;
    while (chain.row != 1u && chain.running)
        next_section();
    ok &= chain.lane[0] == 2u && chain.lane[1] == 1u && seq_steps(&trk[0])[0].note[0] == SLOT_NOTE(2);
    bad += check("a cell edited while the song plays: it plays when its section comes", ok);
    chain_set(D, R1, 1);
    hand_over(CHN_NEW);
    ok = next_section() == 3u && chain.running && !seq_steps(&trk[0])[0].n;
    blocks_n(200);
    ok &= chain.running && !trk[0].seq_n;
    bad += check("a new chain on D (not saved): silent there, the song plays on", ok);
    chain_set(A, R1, 1);
    hand_over(CHN_NEW);
    stop();
    ok = !song.playing && !chain.running && !chain.req;
    start();
    ok &= chain.running && playing() == 0u && chain.config.count == 1u;
    bad += check("STOP drops the chain that waits; PLAY plays the song as set (A)", ok);
    stop();
    /* each section plays the FX TRACKS saved with its slot (opstore.c): A's LPF, B none */
    project_load(0);
    fxt_lane[0].step[0] = fxt_code(PF_LPF);
    fxt_lane[0].step[1] = FXT_TIE;
    fxt_lane[0].len = 4;
    project_save(0);
    memset(fxt_lane, 0, sizeof fxt_lane);
    chain_set(AB, R11, 2);
    start();
    blocks_n(10);
    ok = perf_fxt == PF_BIT(PF_LPF) && fxt.idx[0] == 0u;
    next_section();
    blocks_n(10);
    ok &= playing() == 1u && !perf_fxt;
    next_section();
    blocks_n(10);
    ok &= playing() == 0u && perf_fxt == PF_BIT(PF_LPF);
    bad += check("each section plays the FX TRACKS saved with its slot (A: LPF, B: none), from their step 1", ok);
    go_title("FX TRACKS");
    turn(EN_K3, 1);
    ok = msg_is("STOP TO EDIT") && !fxt_lane[0].step[0] && fxt_src(0)->step[0] == fxt_code(PF_LPF);
    frames(400);
    press(B_REC);
    ok &= !fxt.arm && msg_is("STOP TO RECORD");
    frames(400);
    press(B_PLAY);
    events_block(CTL);
    ok &= !chain.running && fxt_src(0) == &fxt_lane[0] && !fxt_lane[0].step[0];
    bad += check("  FX TRACKS in a song: shows the section's lanes, STOP TO EDIT, STOP TO RECORD; stopped: its own", ok);
}

/* SEQ > PATTERN, a chain stored: PLAY is the transport's, REC the track's (the page typed and played chains up to now) */
static void test_page(void)
{
    static const uint8_t AB[] = {0, 1}, R11[] = {1, 1};
    uint32_t ok;
    four_patterns();
    chain_set(AB, R11, 2);
    go_title("PATTERN");
    frames(400);
    press(B_PLAY);
    events_block(CTL);
    ok = song.playing && !chain.running && !chain.armed;
    frames(400);
    press(B_PLAY);
    events_block(CTL);
    ok &= !song.playing;
    bad += check("SEQ > PATTERN: PLAY runs the transport, not the stored chain", ok);
    frames(400);
    press(B_REC);
    ok = (song.rec & 1u) && chain_config.count == 2u && row_is(0, 0, 1) && row_is(1, 1, 1);
    frames(400);
    press(B_REC);
    ok &= !song.rec;
    bad += check("  REC arms the selected track (no chain typing), the chain untouched", ok);
}

int main(void)
{
    test_loop();
    test_live();
    test_page();
    if (bad) {
        printf("songchain: %d FAILED\n", bad);
        return 1;
    }
    printf("songchain: all ok\n");
    return 0;
}
