/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 M-Vave-OP1 contributors */
/* The four FX buses side by side (firmware/src/fx.c mix_block: CHORUS, SHIMMER, DELAY, REVERB) and FX > MIX 2, what
 * the REVERB takes of the other three (params.c fx_lvl), on the firmware's own sources (ui_test.c):
 *   FLOW     with MIX 2's feeds at 0 a track's CHR, SHIM, DLY or REV send alone fills that bus's line and no other (as
 *            one serial chain a CHR send alone ran all four: 27 % of a half buffer on the unit, docs/MESSLAUF_1.md).
 *   FEEDS    a feed up: that bus's wet fills the REVERB too, and still no third bus; all three full: the REVERB's
 *            input is the sum the serial chain gave it, all 0: its sends alone.
 *   LEVELS   REV 0: the REVERB silent; turned to 0 while it rings: no jump.
 *   STEREO   the CHORUS alone on a centred track: left and right differ (its two reads), their mean is the mono bus;
 *            without the CHORUS left and right are equal.
 *   BOUNDS   a feed's Q16 multiply keeps the sign and never grows; four loud tracks, every send, feed and level full:
 *            the REVERB's input clamped, the mix bounded.
 *   STORED   the feeds with the project (extras XTRA_V13) and in the autosave's signature; a project of the serial
 *            chain (XTRA_V12 and before): the DELAY's feed full, the CHORUS's and the SHIMMER's their old levels; a
 *            new project: no feeds.
 *   PAGE     MIX 2 after the sends: KNOB 1 2 3 the feeds, KNOB 4 the REVERB's level; its signature follows them.
 *   LAG      the hall kernels a block late (fx.c hall_job): HALL's wet and stereo are, bit for bit, the reverb run in
 *            place on the same inputs one block (32 samples) before; the SHIMMER's too.
 * Built and run by tests/run_tests.sh (a directory argument: the screen). */
#define UI_TEST_NO_MAIN 1
#include "ui_test.c"

static int bad;
static int ck(const char *what, int ok)
{
    printf("chain: %-92s %s\n", what, ok ? "ok" : "FAIL");
    bad += !ok;
    return ok;
}

/* boot state, the buses empty, track 1 a held chord (ANALOG SOFT PAD, centred), every send 0, the others silent */
static void fresh(void)
{
    uint32_t k;
    ui_power_on();
    memset(dly_buf, 0, sizeof dly_buf);
    memset(cho_buf, 0, sizeof cho_buf);
    memset(&fx, 0, sizeof fx);
    rev_clear();
    memset(&hl, 0, sizeof hl);
    song.g[G_RTYPE] = 0;                                /* (ROOM: its lines are rev_comb) */
    song.master_q12 = 4096;
    lim_env = LIM_T;                                    /* (the master's own states: as at power-on, left and right) */
    dc_l = dc_r = dce_l = dce_r = 0;
    lc_l1 = lc_l2 = lc_r1 = lc_r2 = 0;
    memset(lce, 0, sizeof lce);
    for (k = 0; k < NTRK; k++) {
        trk[k].p[P_CHOR] = trk[k].p[P_SHIM] = trk[k].p[P_DLY] = trk[k].p[P_REV] = 0;
        trk[k].p[P_ITYPE] = 0;
        trk[k].p[P_PAN] = 0;
        trk[k].p[P_SPRD] = 0;                           /* (SPREAD 0: the dry mix itself mono) */
    }
    trk_note_on(&trk[0], 48, 110);
    trk_note_on(&trk[0], 55, 110);
}
static int32_t ob[2 * CTL];
static uint32_t lr_diff;                                /* blocks whose left and right differed */
static void run(uint32_t blocks)
{
    uint32_t b, i;
    for (b = 0; b < blocks; b++) {
        int d = 0;
        mix_block(ob, CTL);
        for (i = 0; i < CTL; i++)
            d |= ob[2u * i] != ob[2u * i + 1u];
        lr_diff += (uint32_t)d;
    }
}
static int any16(const int16_t *x, uint32_t n)
{
    uint32_t i;
    for (i = 0; i < n; i++)
        if (x[i])
            return 1;
    return 0;
}
#define DLY_ANY() any16(dly_buf, DLY_LEN)
#define REV_ANY() any16(rev_comb, sizeof rev_comb / sizeof rev_comb[0])
#define SHIM_ANY() any16(shim_comb, sizeof shim_comb / sizeof shim_comb[0])

static void feeds(int16_t c, int16_t sh, int16_t d)
{
    fx_lvl[0] = c; fx_lvl[1] = sh; fx_lvl[2] = d;
}
/* which lines hold something: 1 CHORUS, 2 SHIMMER, 4 DELAY, 8 REVERB */
static uint32_t lines(void)
{
    return (uint32_t)any16(cho_buf, CHO_LEN) | (uint32_t)SHIM_ANY() << 1 | (uint32_t)DLY_ANY() << 2 | (uint32_t)REV_ANY() << 3;
}
static const uint8_t SEND[4] = {P_CHOR, P_SHIM, P_DLY, P_REV};
static const char *const BUS[4] = {"CHR", "SHIM", "DLY", "REV"};
static void test_flow(void)
{
    uint32_t k;
    for (k = 0; k < 4u; k++) {
        char what[120];
        uint32_t got;
        fresh();
        feeds(0, 0, 0);
        trk[0].p[SEND[k]] = 100;
        run(FS / CTL);
        got = lines();
        snprintf(what, sizeof what, "FLOW: a %s send alone, no feeds: its bus's line alone fills (lines %u, want %u)", BUS[k],
                 got, 1u << k);
        ck(what, got == 1u << k && (k == 1u) == (shim_live != 0));
    }
}

static void test_feeds(void)
{
    uint32_t k, i;
    int ok = 1, ok0 = 1;
    static int32_t in[CTL], out[CTL];
    for (k = 0; k < 3u; k++) {
        char what[120];
        uint32_t got;
        fresh();
        feeds(k == 0u ? 127 : 0, k == 1u ? 127 : 0, k == 2u ? 127 : 0);
        trk[0].p[SEND[k]] = 100;
        run(FS / CTL);
        got = lines();
        snprintf(what, sizeof what, "FEEDS: a %s send alone, its feed full: its line and the REVERB's (lines %u, want %u)",
                 BUS[k], got, 1u << k | 8u);
        ck(what, got == (1u << k | 8u));
    }
    fresh();
    for (i = 0; i < CTL; i++) {
        in[i] = (int32_t)(i * 977u) - 15000;
        cho_wet[i] = 9000 - (int32_t)(i * 613u);
        shim_wet[i] = (int32_t)(i * 401u) - 7000;
        out[i] = cho_wet[i] + 12000 - (int32_t)(i * 811u);  /* (the CHORUS's wet and the DELAY's echoes) */
    }
    cho_on = shim_live = 1;                             /* (both awake: asleep, their wet is passed by) */
    feeds(127, 127, 127);
    chain_reverb(in, out, CTL);
    for (i = 0; i < CTL; i++)
        ok &= chain_rev[i] == in[i] + shim_wet[i] + out[i];
    feeds(0, 0, 0);
    chain_reverb(in, out, CTL);
    for (i = 0; i < CTL; i++)
        ok0 &= chain_rev[i] == in[i];
    {
        static const int16_t F[5][3] = {{127, 0, 0}, {0, 127, 0}, {0, 0, 127}, {40, 90, 127}, {127, 64, 20}};
        int okm = 1;
        uint32_t c;
        for (c = 0; c < 5u; c++) {
            feeds(F[c][0], F[c][1], F[c][2]);
            chain_reverb(in, out, CTL);
            for (i = 0; i < CTL; i++) {                 /* (a multiply's rounding: 1 a feed at most) */
                double want = in[i] + cho_wet[i] * (chain_g(0) / 32768.0) + shim_wet[i] * (chain_g(1) / 32768.0) +
                              (out[i] - cho_wet[i]) * (chain_g(2) / 32768.0);
                okm &= fabs(chain_rev[i] - want) <= 3.0;
            }
        }
        ck("FEEDS: one alone and mixed (40 90 127, 127 64 20): each bus's wet at its own feed, the DELAY's echoes without the CHORUS's", okm);
        feeds(127, 127, 127);
        cho_on = shim_live = 0;                         /* asleep: passed by (their wet is zeros then; here it is not) */
        chain_reverb(in, out, CTL);
        for (okm = 1, i = 0; i < CTL; i++)
            okm &= chain_rev[i] == in[i] + out[i];
        ck("FEEDS: the CHORUS and the SHIMMER asleep: passed by, the sends and the wet so far alone", okm);
    }
    ck("FEEDS: all three full: the REVERB's input is its sends, the SHIMMER's wet and the wet so far (the serial chain's sum)", ok);
    ck("FEEDS: all three 0: the REVERB's input is its sends alone", ok0);
}

static void test_levels(void)
{
    uint32_t b, i;
    fresh();
    trk[0].p[P_REV] = 100;
    fx_lvl[3] = 0;
    run(FS / CTL);
    ck("LEVELS: REV 0: the REVERB silent with its send up", !REV_ANY());
    /* REV turned to 0 while it rings: the input stops, the tail rings out (no jump on the wet bus) */
    fresh();
    trk[0].p[P_REV] = 127;
    run(FS / CTL);
    {
        int32_t prev = wet[CTL - 1u], mx = 0, own = 0;
        for (b = 0; b < 8u; b++) {                      /* (the bus's own steps, as it rings) */
            mix_block(ob, CTL);
            for (i = 0; i < CTL; i++) {
                int32_t st = abs(wet[i] - prev);
                prev = wet[i];
                own = st > own ? st : own;
            }
        }
        fx_lvl[3] = 0;
        for (b = 0; b < 8u; b++) {
            mix_block(ob, CTL);
            for (i = 0; i < CTL; i++) {
                int32_t st = abs(wet[i] - prev);
                prev = wet[i];
                mx = st > mx ? st : mx;
            }
        }
        {
            char what[160];
            snprintf(what, sizeof what, "LEVELS: REV turned to 0 while it rings: the largest step %d (the bus's own %d), the tail "
                     "still there", mx, own);
            ck(what, own > 0 && mx <= own + own / 4 && REV_ANY());
        }
    }
}

static void test_stereo(void)
{
    fresh();
    trk[0].p[P_CHOR] = 127;
    feeds(0, 0, 0);                                     /* (the CHORUS alone: nothing of it in the REVERB) */
    song.g[G_CDEPTH] = 100;
    lr_diff = 0;
    run(FS / CTL);
    {
        uint32_t i;
        int side = 0;
        for (i = 0; i < CTL; i++)
            side |= cho_sd[i];
        ck("STEREO: the CHORUS alone on a centred track: left and right differ (its side, the two reads)",
           lr_diff > FS / CTL / 2u && side);
    }
    fresh();
    lr_diff = 0;
    run(FS / CTL);
    ck("STEREO: without the CHORUS (and without HALL) left and right are equal", !lr_diff && !cho_on);
}

static void test_bounds(void)
{
    static const int32_t X[6] = {1 << 17, -(1 << 17), 262143, -262143, 70000, -70000};
    static int32_t zero[CTL];
    int32_t k;
    int ok = 1;
    uint32_t g, b, i;
    fresh();
    for (g = 0; g <= 127u; g++) {                       /* every feed, the CHORUS's wet alone (out: the wet so far, its) */
        feeds((int16_t)g, 0, 0);
        memset(cho_wet, 0, sizeof cho_wet);
        memset(shim_wet, 0, sizeof shim_wet);
        memcpy(cho_wet, X, sizeof X);
        cho_on = 1;
        chain_reverb(zero, cho_wet, CTL);
        for (k = 0; k < 6; k++)
            ok &= (X[k] < 0 ? chain_rev[k] <= 0 : chain_rev[k] >= 0) && abs(chain_rev[k]) <= abs(X[k]) &&
                  (g != 127u || chain_rev[k] == X[k]) && (g || !chain_rev[k]);
    }
    ck("BOUNDS: a feed's Q16 multiply keeps the sign and never grows (every feed: 0 nothing, full all of it)", ok);
    fresh();
    for (k = 0; k < NTRK; k++) {
        static const uint8_t N[4] = {36, 48, 55, 64};
        trk[k].p[P_CHOR] = trk[k].p[P_SHIM] = trk[k].p[P_DLY] = trk[k].p[P_REV] = 127;
        trk[k].p[P_LEVEL] = 127;
        if (k)
            for (i = 0; i < 4u; i++)
                trk_note_on(&trk[k], N[i] + (uint32_t)k, 127);
    }
    song.g[G_DFDBK] = 120;
    ok = 1;
    for (b = 0; b < 3u * FS / CTL; b++) {
        mix_block(ob, CTL);
        for (i = 0; i < CTL; i++)
            ok &= chain_rev[i] >= -262143 && chain_rev[i] <= 262143 && abs(ob[2u * i]) <= 32767 && abs(ob[2u * i + 1u]) <= 32767;
    }
    ck("BOUNDS: four loud tracks, every send, feed and level full, DLY FDBK 120: the REVERB's input clamped, the mix bounded", ok);
}

static void test_stored(void)
{
    static proj_xtra_t x;
    static xtra_hi_t xh;
    uint32_t sig;
    fresh();
    feeds(11, 22, 44);
    fx_lvl[3] = 33;
    sig = autosave_sig();
    fx_lvl[1] = 23;
    ck("STORED: a feed's edit changes the autosave's signature", sig != autosave_sig());
    ck("STORED: the project with its extras saves", project_save_as(0, "CHAIN") == 0);
    fx_lvl[0] = fx_lvl[1] = fx_lvl[2] = fx_lvl[3] = 99;
    project_load(0);
    ck("STORED: and loads MIX 2 (CHR 11, SHR 23, DEL 44, REV 33)", fx_lvl[0] == 11 && fx_lvl[1] == 23 && fx_lvl[2] == 44 &&
       fx_lvl[3] == 33);
    xtra_capture(&x, &xh, 7);
    ck("STORED: the extras grow by the feeds (XTRA_V13 = XTRA_V12 + 4), each 0x80 | the feed; the old levels' bytes full, REV's its",
       x.size == XTRA_V13 && XTRA_V13 == XTRA_V12 + 4u && xh.feed[0] == (0x80u | 11u) && xh.feed[1] == (0x80u | 23u) &&
       xh.feed[2] == (0x80u | 44u) && xh.lvl[0] == 0xFFu && xh.lvl[1] == 0xFFu && xh.lvl[2] == 0x80u &&
       xh.lvl[3] == (0x80u | 33u));
    x.size = XTRA_V12;                                  /* a project of the serial chain: CHR 50, SHR 60, REV 33 */
    xh.lvl[0] = 0x80u | 50u; xh.lvl[1] = 0x80u | 60u;
    xtra_apply(&x, 7, &xh);
    ck("STORED: extras of the serial chain (XTRA_V12): the DELAY's feed full, the CHORUS's and the SHIMMER's their levels",
       fx_lvl[0] == 50 && fx_lvl[1] == 60 && fx_lvl[2] == FX_LVL_DEF && fx_lvl[3] == 33);
    x.size = XTRA_V10;                                  /* extras of before the levels: all full */
    xtra_apply(&x, 7, &xh);
    ck("STORED: extras of before (XTRA_V10): every feed and the level full, as the chain played", fx_lvl[0] == FX_LVL_DEF &&
       fx_lvl[1] == FX_LVL_DEF && fx_lvl[2] == FX_LVL_DEF && fx_lvl[3] == FX_LVL_DEF);
    project_new(1);
    ck("STORED: a new project: no feeds, the REVERB's level full", !fx_lvl[0] && !fx_lvl[1] && !fx_lvl[2] &&
       fx_lvl[3] == FX_LVL_DEF);
}

static void test_page(const char *dir)
{
    uint32_t sig;
    int16_t d0;
    int ok;
    fresh();
    go_title("MIX");
    turn(EN_SELECT, 1);
    frame();
    ok = str_eq(cur_page()->title, "MIX 2") && cur_page()->graph == GR_FXLVL;
    fx_lvl[0] = fx_lvl[1] = fx_lvl[2] = fx_lvl[3] = 64;
    d0 = song.g[G_DMIX];
    frame();
    sig = graph_signature();
    turn(EN_K1, 1); turn(EN_K2, -1); turn(EN_K3, 1); turn(EN_K4, -1);
    ok &= fx_lvl[0] > 64 && fx_lvl[1] < 64 && fx_lvl[2] > 64 && song.g[G_DMIX] == d0 && fx_lvl[3] < 64 && sig != graph_signature();
    ck("PAGE: MIX 2 after the sends: KNOB 1 2 3 the CHR SHR DEL feeds, KNOB 4 the REVERB's level; redrawn", ok);
    frame();
    if (dir)
        screen_save(dir, "mix2");
    track_select(2);
    ck("PAGE: the feeds are every track's", fx_lvl[0] > 64 && fx_lvl[1] < 64);
}

/* the hall kernels a block late: the bus's wet (and side) at block b + 1 is the kernel in place on block b's input,
 * from the same start (the first block's kernel ran on the latch's zeros: asleep, its indices on by a block). Through a
 * whole sleep: the chord, its tail to exact 0, the REVERB asleep (its rest and scan inside the kernel: on the latched
 * input now), a chord again (the wake); the lines' indices and states at the end too */
#define LAG_B 40000u
static void test_lag(void)
{
    static int32_t rin[LAG_B][CTL], got[LAG_B][CTL], gsd[LAG_B][CTL], out[CTL], zero[CTL];
    static uint8_t gside[LAG_B];
    static hall_t end;
    static int16_t comb[sizeof rev_comb / 2], ap[sizeof rev_u.ap / 2];
    uint32_t b, i, nb = 0, slept = 0, woke = 0, off = 0, on2 = 0;
    int ok = 1, any = 0;
    fresh();
    feeds(0, 0, 0);
    song.g[G_RTYPE] = 2;                                /* HALL, already the model (no switch) */
    fx.rtype = 2;
    trk[0].p[P_REV] = 100;
    for (b = 0; b < LAG_B; b++) {
        if (b == 200u) {                                /* the chord off: the tail */
            trk_note_off(&trk[0], 48);
            trk_note_off(&trk[0], 55);
            off = b;
        }
        if (!on2 && slept >= 64u) {                     /* asleep a while: the wake */
            trk_note_on(&trk[0], 50, 110);
            on2 = b;
        }
        mix_block(ob, CTL);
        memcpy(rin[b], chain_rev, sizeof rin[b]);       /* the REVERB's input this block */
        memcpy(got[b], wet, sizeof got[b]);             /* (no DELAY, CHORUS or SHIMMER: wet is the REVERB's) */
        memcpy(gsd[b], hl.sd, sizeof gsd[b]);
        gside[b] = hl.side;
        if (off && !on2)
            slept = idl.rev_nz ? 0u : slept + 1u;
        if (on2 && idl.rev_nz)
            woke = 1;
        nb = b + 1u;
        if (on2 && b >= on2 + 200u)
            break;
    }
    end = hl;
    memcpy(comb, rev_comb, sizeof comb);
    memcpy(ap, rev_u.ap, sizeof ap);
    rev_clear();
    memset(&hl, 0, sizeof hl);
    idl.rev_nz = idl.rev_cnt = 0;
    rev_hall(zero, out, CTL);                           /* (the first block's kernel: the latch's zeros) */
    for (b = 0; b + 1u < nb; b++) {
        int bo = 1;
        memset(out, 0, sizeof out);
        hl.side = 0;
        rev_hall(rin[b], out, CTL);
        bo &= gside[b + 1u] == hl.side;
        for (i = 0; i < CTL; i++) {
            bo &= got[b + 1u][i] == out[i] && (!hl.side || gsd[b + 1u][i] == hl.sd[i]);
            any |= out[i];
        }
        if (!bo && ok)
            printf("chain:   LAG: block %u first differs (side %u, want %u)\n", b + 1u, gside[b + 1u], hl.side);
        ok &= bo;
    }
    {                                                   /* (the bus's kernel still owes the last block's input: latched) */
        int st = !memcmp(&end, &hl, sizeof end), lines = !memcmp(comb, rev_comb, sizeof comb) && !memcmp(ap, rev_u.ap, sizeof ap);
        if (!st || !lines)
            printf("chain:   LAG: at the end, the states %s, the lines %s\n", st ? "the same" : "differ", lines ? "the same" : "differ");
        ok &= st && lines;
    }
    {
        char w[200];
        snprintf(w, sizeof w, "LAG: HALL a block late through a sleep (%u blocks: asleep at %u, woken at %u): the reverb in "
                 "place on the block before's input, bit for bit", nb, on2 - slept, on2);
        ck(w, ok && any && on2 && woke);
    }
}
/* a TYPE change in or out of HALL (rev_switch) renders the model in place on the block's own input, the latch dropped
 * (out) or left at zeros (in): a block late all the same only if a block's output never holds that block's input, the
 * kernels' shortest path longer than a block. An impulse at a block's first sample, at every SIZE: nothing out in that
 * block, something in the next ones */
static void test_hall_path(void)
{
    int32_t in[CTL] = {0}, out[CTL], zero[CTL] = {0};
    uint32_t s, b, i, first = 0, ok = 1, late = 0;
    for (s = 0; s <= 127u; s += 127u) {
        song.g[G_RSIZE] = (int16_t)s;
        rev_clear();
        memset(&hl, 0, sizeof hl);
        idl.rev_nz = idl.rev_cnt = 0;
        in[0] = 1 << 20;
        memset(out, 0, sizeof out);
        rev_hall(in, out, CTL);
        for (i = 0; i < CTL; i++)
            ok &= !out[i] && (!hl.side || !hl.sd[i]);
        for (b = 1; b < 400u && !first; b++) {
            memset(out, 0, sizeof out);
            rev_hall(zero, out, CTL);
            for (i = 0; i < CTL && !first; i++)
                if (out[i])
                    first = b * CTL + i;
        }
        late = !late || first < late ? first : late;
        first = 0;
    }
    {
        char w[160];
        snprintf(w, sizeof w, "LAG: HALL's shortest path %u samples (over a block: a TYPE change needs no latch)", late);
        ck(w, ok && late >= CTL);
    }
}
static void shim_empty(void)
{
    memset(&shim_hl, 0, sizeof shim_hl);
    memset(shim_comb, 0, sizeof shim_comb);
    memset(shim_ap, 0, sizeof shim_ap);
    memset(shim_shb, 0, sizeof shim_shb);
    memset(hj_sin, 0, sizeof hj_sin);
    shim_live = shim_quiet = 0;
}
/* the SHIMMER's: woken by a part's send in block 0 (its sends latched), its kernel from block 1 on the block before's;
 * then the chord off, the tail to exact 0, the bus asleep (shim_live 0: no kernel, no wet; its pitch shifter's phase
 * stands, as before the change) and woken again. The reference sleeps where the bus did; the bus falls asleep only
 * with its lines, its pitch buffer and the latched sends all 0 (nothing owed) */
static void test_lag_shimmer(void)
{
    static int32_t ssh[LAG_B][CTL], got[LAG_B][CTL], gsd[LAG_B][CTL], out[CTL];
    static uint8_t live[LAG_B];
    uint32_t b, i, nb = 0, slept = 0, off = 0, on2 = 0, woke = 0;
    int ok = 1, any = 0, rest = 1;
    fresh();
    feeds(0, 0, 0);
    shim_empty();
    trk[0].p[P_SHIM] = 100;
    for (b = 0; b < LAG_B; b++) {
        if (b == 200u) {
            trk_note_off(&trk[0], 48);
            trk_note_off(&trk[0], 55);
            off = b;
        }
        if (!on2 && slept >= 64u) {
            trk_note_on(&trk[0], 50, 110);
            on2 = b;
        }
        mix_block(ob, CTL);
        memcpy(ssh[b], send_sh, sizeof ssh[b]);         /* the SHIMMER's sends this block */
        memcpy(got[b], shim_wet, sizeof got[b]);
        memcpy(gsd[b], shim_hl.sd, sizeof gsd[b]);
        live[b] = shim_live != 0;
        if (b && live[b - 1u] && !live[b])              /* asleep now: nothing left in it */
            rest &= !idl_any16(shim_comb, NELEM(shim_comb)) && !idl_any16(shim_ap, NELEM(shim_ap)) &&
                    !idl_any16(shim_shb, NELEM(shim_shb)) && !idl_any32(hj_sin, CTL);
        if (off && !on2)
            slept = shim_live ? 0u : slept + 1u;
        if (on2 && shim_live)
            woke = 1;
        nb = b + 1u;
        if (on2 && b >= on2 + 200u)
            break;
    }
    shim_empty();
    for (i = 0; i < CTL; i++)
        ok &= !got[0][i];                               /* (block 0: woken, nothing rendered yet) */
    for (b = 0; b + 1u < nb; b++) {
        int bo = 1;
        memset(out, 0, sizeof out);
        if (live[b])                                    /* (the kernel of block b + 1: due while the bus was live) */
            hall_block(&shim_hl, shim_comb, shim_ap, shim_shb, ssh[b], out, shim_p[0], shim_p[1], 1);
        for (i = 0; i < CTL; i++) {
            bo &= got[b + 1u][i] == out[i] && (!live[b] || gsd[b + 1u][i] == shim_hl.sd[i]);
            any |= out[i];
        }
        if (!bo && ok)
            printf("chain:   LAG: the SHIMMER's block %u first differs (live %u)\n", b + 1u, live[b]);
        ok &= bo;
    }
    {
        char w[220];
        if (!rest)
            printf("chain:   LAG: the SHIMMER fell asleep with something left in it\n");
        snprintf(w, sizeof w, "LAG: the SHIMMER a block late through a sleep (%u blocks: asleep at %u, woken at %u): its kernel "
                 "in place on the block before's sends, bit for bit; asleep at rest alone", nb, on2 - slept, on2);
        ck(w, ok && any && on2 && woke && rest);
    }
}

int main(int argc, char **argv)
{
    const char *dir = argc > 1 ? argv[1] : 0;
    test_flow();
    test_feeds();
    test_levels();
    test_stereo();
    test_bounds();
    test_stored();
    test_page(dir);
    test_lag();
    test_hall_path();
    test_lag_shimmer();
    printf("chain: %s\n", bad ? "FAILED" : "all ok");
    return bad ? 1 : 0;
}
