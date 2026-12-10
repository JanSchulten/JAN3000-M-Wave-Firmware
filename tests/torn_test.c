/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 M-Vave-OP1 contributors */
/* Torn reads between the main loop and the audio ISR (M-Vave-OP1, the audio plan's phase 1), on the firmware's own
 * sources (ui_test.c's harness). The main loop writes sets of values the ISR reads a block at a time; where a set is
 * several words the ISR could take a block with half of it. core.h ISR_HOOK is a seam between two of those writes: the
 * test runs one mix_block there, as persistence_test.c runs the ISR's block inside fm1_irq_off, and compares that
 * block with the same block of a run where the set was written whole (OLD: the block before the load; NEW: the block
 * after it). A torn block equals neither; a block taken whole equals OLD (the hook comes before the hand-over) and the
 * block after the hook equals the run's NEW. The runs start from the same power-on state, so every block is bit for bit
 * comparable (the host's random numbers are the firmware's own).
 *   PRESET   ui.c preset_load_to: a sound of some thirty parameters into a sounding ANALOG track (SQR BASS with its
 *            cutoff turned down -> SOFT PAD); the hook between the sound's defaults and the preset's own values.
 *   MASTER   dyn.c dyn_poll: HOME > MASTER's terms (COMP 50 GAIN 6 -> COMP 100 RELEASE 0 LIMIT -15.2 GAIN 12) on a
 *            loud track; the hook between the attack and the release coefficient.
 *   FX1      opstore.c xtra_fx1: a project's CLOUD (SIZE 100 DENS 50 .. MIX 80: the grains' level 1 / sqrt 5.7) replaced
 *            by another's (SIZE 0 DENS 100 PITCH -24 .. MIX 100) under a track sending to it; the hook between SPREAD and
 *            PITCH: half of it is the new level at the old MIX.
 *   CHORUS   opstore.c xtra_misc: the CHORUS's TYPE and FDBK from a project (CHORUS 0 -> FLANGER 100) under a track
 *            sending to it; the hook between the two.
 * Each case: the torn block is a block of neither run (the race is real: red with the writes in place), the block at
 * the hook is OLD whole, the block after is NEW. Built and run by tests/run_tests.sh. */
#define UI_TEST_NO_MAIN 1
static void torn_hook(void);
#define ISR_HOOK() torn_hook()
#include "ui_test.c"

static int bad;
static int ck(const char *what, int ok)
{
    printf("torn: %-100s %s\n", what, ok ? "ok" : "FAIL");
    bad += !ok;
    return ok;
}

/* the ISR's block at the seam: armed once; what it rendered */
static uint32_t torn_arm, torn_fired;
static int32_t torn_out[2 * CTL];
static void torn_hook(void)
{
    if (!torn_arm)
        return;
    torn_arm = 0;
    torn_fired++;
    mix_block(torn_out, CTL);
}
static int32_t ob[2 * CTL];
/* the audio's state as at boot, so a scene set up again renders bit for bit the same (sound14_test.c fresh): the lines,
 * the master, the seeds, the engines' memory; ui_power_on resets the rest */
static void audio_fresh(void)
{
    uint32_t k;
    ui_power_on();
    memset(dly_buf, 0, sizeof dly_buf);
    memset(cho_buf, 0, sizeof cho_buf);
    memset(rev_comb, 0, sizeof rev_comb);
    memset(&rev_u, 0, sizeof rev_u);
    memset(&fx, 0, sizeof fx);
    memset(&cld, 0, sizeof cld);
    memset(&hl, 0, sizeof hl);
    memset(&pf, 0, sizeof pf);
    for (k = 0; k < NTRK; k++)
        pf.mg[k] = 32768;
    perf_held = perf_latched = perf_act = 0;
    lim_env = LIM_T;
    dc_l = dc_r = dce_l = dce_r = 0;
    lc_l1 = lc_l2 = lc_r1 = lc_r2 = 0;
    memset(lce, 0, sizeof lce);
    memset(&dyna, 0, sizeof dyna);
    dyna.g = 1.0f;
    vage = 0;
    rng_state = 0x1234567u;
    mod_seed = 0x2545F491u;
    MOD_W_CLEAR();
    memset(sl, 0, sizeof sl);
    memset(ins, 0, sizeof ins);
    memset(eng_mem, 0, sizeof eng_mem);
    memset(&eqa, 0, sizeof eqa);
    panic_req = 0;
    song.master_q12 = MASTER_FULL;
}
static void mixes(uint32_t n)
{
    while (n--)
        mix_block(ob, CTL);
}
static int same(const int32_t *a, const int32_t *b) { return !memcmp(a, b, 2u * CTL * sizeof *a); }
static int loud(const int32_t *a)                       /* (a block with sound in it: the cases must not pass on silence) */
{
    uint32_t i;
    for (i = 0; i < 2u * CTL; i++)
        if (a[i] > 200 || a[i] < -200)
            return 1;
    return 0;
}

/* a case: setup() brings the power-on state to the scene, run for lead blocks, then change() writes the set. Three
 * runs: OLD (a block before the change, then the change, a block after), NEW (the change, a block), TORN (the change
 * with the hook's block in the middle, a block after). ref_old / ref_new / ref_after / torn / after: the blocks */
static int32_t ref_old[2 * CTL], ref_new[2 * CTL], ref_after[2 * CTL], torn[2 * CTL], after[2 * CTL];
static void run_case(void (*setup)(void), void (*change)(void), uint32_t lead)
{
    setup();
    mixes(lead);
    mix_block(ref_old, CTL);
    change();
    mix_block(ref_after, CTL);
    setup();
    mixes(lead);
    change();
    mix_block(ref_new, CTL);
    setup();
    mixes(lead);
    torn_arm = 1;
    torn_fired = 0;
    change();
    memcpy(torn, torn_out, sizeof torn);
    mix_block(after, CTL);
}
static void verdict(const char *what)
{
    int fired = torn_fired == 1u, is_old = same(torn, ref_old), is_new = same(torn, ref_new);
    printf("torn:   (%s: the block at the seam is %s)\n", what,
           !fired ? "missing (the seam was not reached)"
           : is_old ? "the set before, whole"
           : is_new ? "the new set already (or the half of it a block can tell: torn)"
                    : "NEITHER: torn");
    ck("  the scene sounds (no case passes on silence)", loud(ref_old) && loud(ref_new) && !same(ref_old, ref_new));
    ck("  the ISR's block between two writes of the set is the set before, whole", fired && is_old);
    ck("  the block after the writes is the new set, whole", same(after, ref_after));
}

/* --------------------------------------------------------------- PRESET --- */
/* track 1 ANALOG SQR BASS (preset 2, MONO), its CUT turned down, a note held, SOFT PAD (preset 1) loaded into it */
static void preset_setup(void)
{
    track_t *t = &trk[0];
    audio_fresh();
    set_engine_of(t, 0);
    apply_preset_to(t, 2);
    t->engine = t->eng_req;
    t->p[P_E4] = 40;                                    /* (CUT turned down: the preset puts its own) */
    t->p[P_CHOR] = t->p[P_DLY] = t->p[P_REV] = t->p[P_SHIM] = 0;
    panic_req = 0;                                      /* (the loads' release: before the note) */
    trk_note_on(t, 48, 110);
}
static void preset_change(void) { apply_preset_to(&trk[0], 1); }
static void test_preset(void)
{
    run_case(preset_setup, preset_change, 40);
    printf("torn: PRESET: preset_load_to, some thirty values of a sounding track\n");
    verdict("PRESET");
    ck("  after it the track plays the preset loaded (its VOICE, envelope and values), the undo copy the one before",
       trk[0].preset == 1u && trk[0].p[P_VOICE] == V_POLY && trk[0].p[P_SUS] == 110 && trk[0].p[P_E4] == 60 &&
           undo.p[P_E4] == 40 && undo.p[P_VOICE] == V_LEGATO);
}

/* --------------------------------------------------------------- MASTER --- */
static void master_setup(void)
{
    track_t *t = &trk[0];
    audio_fresh();
    set_engine_of(t, 0);
    apply_preset_to(t, 2);
    t->engine = t->eng_req;
    t->p[P_CHOR] = t->p[P_DLY] = t->p[P_REV] = t->p[P_SHIM] = 0;
    t->p[P_LEVEL] = 127;
    panic_req = 0;
    trk_note_on(t, 36, 127);
    dyn_set[DYN_COMP] = 50, dyn_set[DYN_REL] = 50, dyn_set[DYN_LIM] = DYN_LIM_DEF, dyn_set[DYN_GAIN] = 6;
    dyn_poll();
}
static void master_change(void)
{
    dyn_set[DYN_COMP] = 100, dyn_set[DYN_REL] = 0, dyn_set[DYN_LIM] = 0, dyn_set[DYN_GAIN] = 12;
    dyn_poll();
}
static void test_master(void)
{
    run_case(master_setup, master_change, 40);
    printf("torn: MASTER: dyn_poll, the compressor's and the limiter's terms\n");
    verdict("MASTER");
    ck("  after it the ISR runs with the new terms (COMP 100's threshold, GAIN 12, LIMIT -15.2 dB)",
       !dyn_req && fabs(dynx.thr + 24.0f) < 1e-5 && fabs(dynx.mk - 6.0f) < 1e-5 && lim_t == dyn_lim_t(0) && dynx.on);
}

/* ------------------------------------------------------------------ FX1 --- */
static proj_xtra_t xa, xb;                              /* two projects' extras, FX1's eight and the CHORUS's two */
static void xtra_make(proj_xtra_t *x, const uint8_t *fx1, uint32_t cho_type, uint32_t cho_fdbk)
{
    memset(x, 0, sizeof *x);
    x->magic = XTRA_MAGIC;
    x->size = XTRA_V12;
    x->ver = 1;
    x->proj = 7;
    memcpy(x->fx1, fx1, 8);
    x->cho[0] = (uint8_t)cho_type;
    x->cho[1] = (uint8_t)cho_fdbk;
    x->fx_serial = 0x81u;
    x->shim_size = 0x80u | 90u; x->shim_damp = 0x80u | 60u; x->shim_pitch = 0x80u | 24u; x->shim_fdbk = 0x80u | 127u;
    memset(x->cset_voice, CSET_VNONE, sizeof x->cset_voice);
}
static void fx_setup(void)
{
    static const uint8_t A[8] = {FX1_CLOUD, 100, 50, 30, 0, 0, 20, 80};   /* (grains of a second, 5.7 of them at once: */
    static const uint8_t B[8] = {FX1_CLOUD, 0, 100, 100, (uint8_t)-24, 0, 50, 100};   /* the level 1 / sqrt 5.7, MIX 80) */
    track_t *t = &trk[0];
    audio_fresh();
    set_engine_of(t, 0);
    apply_preset_to(t, 1);
    t->engine = t->eng_req;
    t->p[P_CHOR] = 100;
    t->p[P_DLY] = 100;
    t->p[P_REV] = t->p[P_SHIM] = 0;
    xtra_make(&xa, A, CHO_CHORUS, 0);
    xtra_make(&xb, B, CHO_FLANGER, 100);
    xtra_fx1(&xa, 7);                                   /* (a project's: the CLOUD, as a load sets it) */
    xtra_misc(&xa, 7);
    panic_req = 0;
    trk_note_on(t, 60, 110);
}
static void fx1_change(void) { xtra_fx1(&xb, 7); }
static void test_fx1(void)
{
    run_case(fx_setup, fx1_change, CL_CLEAR + 500u);    /* (the TYPE change's fade and clearing over, two grains sounding:
                                                         * the first spawns once the line holds a grain's worth) */
    printf("torn: FX1: xtra_fx1, the CLOUD's eight from a project\n");
    verdict("FX1");
    ck("  after it the settings are the project's (SIZE 0, DENS 100, PITCH -24, MIX 100)",
       fx1s.type == FX1_CLOUD && fx1s.size == 0u && fx1s.dens == 100u && fx1s.pitch == -24 && fx1s.mix == 100u);
}

/* --------------------------------------------------------------- CHORUS --- */
static void cho_change(void) { xtra_misc(&xb, 7); }
static void test_chorus(void)
{
    run_case(fx_setup, cho_change, 40);
    printf("torn: CHORUS: xtra_misc, the CHORUS's TYPE and FDBK from a project\n");
    verdict("CHORUS");
    ck("  after it the CHORUS is the project's (FLANGER, FDBK 100)", chos.type == CHO_FLANGER && chos.fdbk == 100u);
}

int main(void)
{
    test_preset();
    test_master();
    test_fx1();
    test_chorus();
    printf("torn: %s\n", bad ? "FAILED" : "all ok");
    return bad != 0;
}
