/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 M-Vave-OP1 contributors */
/* The audio ISR's idle paths, the second round (the audio plan, Phase 2.5; fx.c idl, dyn.c master_block): the buses and
 * the master sleep while they have nothing to do, each bit for bit as the code before, in its output and in its state.
 * Each scene runs in its own fork()ed child from boot state (as idle_test.c) and is one 64-bit FNV-1a hash of the mix,
 * block by block, and then of the stages' states as the scene ends (the lines, the indices, the low-passes, the
 * limiter's envelope, the glides: the rule's second half, so a stage that slept one block early shows even where its
 * output stayed 0); tests/idle2_golden.txt holds the hashes of the code before the change (written by that code,
 * GOLDEN_UPDATE=1, only ever from a worktree of it). No argument: the hashes are printed.
 *   build/host/idle2_test [GOLDEN_FILE]
 * Each scene: silence, a burst, the tail to exact 0, silence long enough for the sleep, the knobs of the stage turned
 * and its TYPE changed while it sleeps, a new burst (the wake), the send turned while silent.
 *  1. CHORUS (fx.c cho_bus: asleep once a line's length of zeros went in): DEPTH, RATE, TYPE and FDBK while asleep,
 *     the send off under a held chord (its line rings out alone), on again, the CHORUS level (MIX 2) 0.
 *  2. DELAY (fx_buses, dly_glide: asleep once 65 536 zeros went in and the low-pass is 0): TIME while asleep (the
 *     glide over the empty line), COLOR, FDBK and MIX (its glide), TYPE CLOUD and back (fx1.c: the fade, the clearing,
 *     the empty line), the send off under a held chord.
 *  3. ROOM, 4. SPRING, 5. HALL (rev_room, rev_spring, rev_hall: asleep once the state words rested 256 blocks and the
 *     scan of the lines found nothing, or at once after rev_clear): SIZE and DAMP while asleep (SPRING: its fixed point
 *     is theirs, HALL: its gains' cache), the model changed while asleep and while ringing, the REVERB level (MIX 2) 0
 *     under a chord (chain_reverb's zeros), the send off under a held chord.
 *  6. the master (dyn.c master_block: asleep while the mix and the wet are 0 and the DC blocker, SPEAKER EQ and the
 *     limiter are at rest): a chord loud enough for the limiter, LOWCUT and BASS+ on and off while asleep, LIMIT turned
 *     while asleep (dyn_poll), the compressor on (never asleep) and off.
 *  7. the sums (mix_block: cleared only after a block that wrote them): parts stopping while the CHORUS's side, the
 *     SHIMMER, HALL's and the CLOUD's sides still write them.
 *  8. BASS+ at rest (fx.c sb_busy, the third round: the master asleep while spk_bass's eight states hold their fixed
 *     point, below 0 after a swing that ended negative, its output a small DC the sleep writes as the loop would): the
 *     swing, the tail to the DC, LOWCUT and off and back while at rest, LIMIT up and down, the values the floor would
 *     not keep put into the states (a sleep must not keep them), a rest with the output 0, the wake under the DC. Its
 *     hash is from f03a1ba, where the master ran its loop for every such block. */
#define main hostsim_main
#include "hostsim.c"
#undef main
#include <sys/wait.h>

static uint64_t ih = 0xcbf29ce484222325ull;
static void hash_bytes(const void *p, uint32_t n)     /* bytes into the hash */
{
    const uint8_t *b = p;
    uint32_t i;
    for (i = 0; i < n; i++) {
        ih ^= b[i];
        ih *= 0x100000001B3ull;
    }
}
static void iblock(void)
{
    int32_t o[2 * CTL];
    uint32_t i;
    mix_block(o, CTL);
    for (i = 0; i < 2u * CTL; i++) {
        ih ^= (uint32_t)o[i];
        ih *= 0x100000001B3ull;
    }
}
static void irun(uint32_t ms)
{
    uint32_t n = ms * (FS / 1000u) / CTL;
    static uint32_t calls;
    while (n--)
        iblock();
    if (getenv("IDLE2_TRACE")) {                      /* (a mismatch: the hash after each run, to diff two builds) */
        printf("  run %u: %016llx", ++calls, (unsigned long long)ih);
#ifdef FX_IDLE
        printf("  cho_nz %u dly_nz %u rev_nz %u chain_rev_nz %u mix_dirty %u lim %d/%d", idl.cho_nz, (unsigned)idl.dly_nz,
               idl.rev_nz, idl.chain_rev_nz, mix_dirty, lim_env, lim_t);   /* (the sleeps' states: this code only) */
#endif
        printf("  sb %d %d %d %d env %d h %d %d %d", sb_lp1, sb_lp2, sb_lp3, sb_lp4, sb_env, sb_h1, sb_h2, sb_hl);
        printf("\n");
    }
}
/* the stages' states as the scene ends (what a sleeping stage must leave exactly as the loop would; not the per-block
 * flags and scratch a sleep leaves alone by design: hl.side and hl.sd, cho_sd, the gains' cache hl.g / sz) */
static void state_in(void)
{
    hash_bytes(dly_buf, sizeof dly_buf);
    hash_bytes(cho_buf, sizeof cho_buf);
    hash_bytes(rev_comb, sizeof rev_comb);
    hash_bytes(rev_u.ap, sizeof rev_u.ap);
    hash_bytes(&fx, sizeof fx);
    hash_bytes(hl.i, 2u * (HL_NL + HL_NAP));            /* (the lines' indices, the diffusers' after them) */
    hash_bytes(hl.lp, sizeof hl.lp); hash_bytes(hl.le, sizeof hl.le);
    hash_bytes(&hl.x, sizeof hl.x); hash_bytes(&hl.m, sizeof hl.m); hash_bytes(&hl.s, sizeof hl.s); hash_bytes(&hl.hp, sizeof hl.hp); hash_bytes(&hl.he, sizeof hl.he);
    hash_bytes(hl.hin, sizeof hl.hin); hash_bytes(hl.hm, sizeof hl.hm); hash_bytes(hl.hs, sizeof hl.hs); hash_bytes(&hl.ph, sizeof hl.ph);
    hash_bytes(hl.sh, sizeof hl.sh); hash_bytes(&hl.shlp, sizeof hl.shlp);
    hash_bytes(&lim_env, sizeof lim_env); hash_bytes(&lim_t, sizeof lim_t);
    hash_bytes(&dc_l, 4); hash_bytes(&dc_r, 4); hash_bytes(&dce_l, 4); hash_bytes(&dce_r, 4);
    hash_bytes(&lc_l1, 4); hash_bytes(&lc_l2, 4); hash_bytes(&lc_r1, 4); hash_bytes(&lc_r2, 4); hash_bytes(lce, sizeof lce);
    hash_bytes(&sb_lp1, 4); hash_bytes(&sb_lp2, 4); hash_bytes(&sb_lp3, 4); hash_bytes(&sb_lp4, 4); hash_bytes(&sb_env, 4); hash_bytes(&sb_h1, 4); hash_bytes(&sb_h2, 4); hash_bytes(&sb_hl, 4);
    hash_bytes(&dyna, sizeof dyna);
    hash_bytes(mix_l, sizeof mix_l); hash_bytes(mix_r, sizeof mix_r); hash_bytes(send_c, sizeof send_c); hash_bytes(send_d, sizeof send_d);
    hash_bytes(send_r, sizeof send_r); hash_bytes(send_sh, sizeof send_sh); hash_bytes(shim_wet, sizeof shim_wet);
    hash_bytes(wet, sizeof wet); hash_bytes(cho_wet, sizeof cho_wet); hash_bytes(chain_rev, sizeof chain_rev);
    hash_bytes(&cho_on, 1); hash_bytes(&shim_live, 1);
}
static void chord_on(track_t *t, uint32_t base)
{
    input_on(t, base, 100);
    input_on(t, base + 4u, 90);
    input_on(t, base + 7u, 80);
}
static void chord_off(track_t *t, uint32_t base)
{
    input_off(t, base);
    input_off(t, base + 4u);
    input_off(t, base + 7u);
}
/* a part on ANALOG with the one send s (P_CHOR, P_DLY, P_REV, P_SHIM) at v, the others 0 */
static track_t *part_with(uint32_t k, uint32_t s, int32_t v)
{
    track_t *t = &trk[k];
    host_preset(t, 0, k);
    t->p[P_CHOR] = t->p[P_DLY] = t->p[P_REV] = t->p[P_SHIM] = 0;
    t->p[s] = (int16_t)v;
    return t;
}
static void scene_init(void)
{
    host_tracks_init();
    eq_power_on();
    dyn_power_on();
    song.g[G_BPM] = 120;
}

/* ----------------------------------------------------------- 1. CHORUS --- */
static void scene_chorus(void)
{
    track_t *t1;
    scene_init();
    t1 = part_with(0, P_CHOR, 90);
    chos.type = CHO_CHORUS;
    chos.fdbk = 60;
    irun(200);                                          /* silence: asleep from boot */
    chord_on(t1, 57);
    irun(400);
    chord_off(t1, 57);
    irun(1500);                                         /* the tail, the line empties, the sleep */
    song.g[G_CDEPTH] = 100;                             /* the knobs while asleep: DEPTH glides (GL_CD), RATE, TYPE, FDBK */
    irun(100);
    song.g[G_CRATE] = 90;
    chos.type = CHO_FLANGER;
    chos.fdbk = 100;
    irun(300);
    chord_on(t1, 62);                                   /* the wake */
    irun(300);
    t1->p[P_CHOR] = 0;                                  /* the send off under the chord: the line rings out alone */
    irun(1200);
    t1->p[P_CHOR] = 50;                                 /* .. and on again */
    irun(200);
    chord_off(t1, 62);
    irun(1500);
    chos.type = CHO_VIBRATO;                            /* TYPE while asleep, then the level: nothing goes in */
    fx_lvl[0] = 0;
    chord_on(t1, 50);
    irun(300);
    chord_off(t1, 50);
    irun(1500);
    fx_lvl[0] = FX_LVL_DEF;
    chord_on(t1, 55);
    irun(200);
    chord_off(t1, 55);
    irun(800);
    chos.type = CHO_CHORUS;                             /* FDBK 0: the line holds the sends alone; the send cut under the
                                                         * chord leaves its glide's last samples in the line (a sleep one
                                                         * block early would keep them) */
    chos.fdbk = 0;
    chord_on(t1, 60);
    irun(200);
    t1->p[P_CHOR] = 0;
    irun(300);
    chord_off(t1, 60);
    irun(600);
    state_in();
}

/* ------------------------------------------------------------ 2. DELAY --- */
static void scene_delay(void)
{
    track_t *t1;
    scene_init();
    t1 = part_with(0, P_DLY, 100);
    song.g[G_DFDBK] = 60;
    irun(200);
    chord_on(t1, 57);
    irun(300);
    chord_off(t1, 57);
    irun(4500);                                         /* the echoes die, 1.49 s of zeros go in, the sleep */
    song.g[G_DTIME] = 3;                                /* TIME while asleep: the glide over the empty line */
    irun(100);
    fx.dly_lp = -2;                                     /* the low-pass left where the floor would not keep it at this
                                                         * COLOR (it rests at -1): the loop takes it there, a sleep
                                                         * must not keep it */
    irun(100);
    song.g[G_DCOLOR] = 20;                              /* COLOR, FDBK, MIX (its glide) */
    song.g[G_DFDBK] = 100;
    song.g[G_DMIX] = 40;
    irun(300);
    chord_on(t1, 62);                                   /* the wake */
    irun(300);
    t1->p[P_DLY] = 0;                                   /* the send off under the chord: the echoes alone */
    irun(2000);
    chord_off(t1, 62);
    irun(3000);
    fx1s.type = FX1_CLOUD;                              /* TYPE while asleep: the fade, the clearing, the CLOUD */
    irun(500);
    t1->p[P_DLY] = 100;
    chord_on(t1, 50);
    irun(300);
    chord_off(t1, 50);
    irun(1000);
    fx1s.type = FX1_DELAY;                              /* back: cleared, empty: asleep at once */
    song.g[G_DFDBK] = 30;
    irun(600);
    chord_on(t1, 55);
    irun(200);
    chord_off(t1, 55);
    irun(3500);                                         /* (the echoes gone, the line of zeros, asleep at the end: a
                                                         * sleep before the last echo left the line would keep it) */
    state_in();
}

/* ------------------------------------------------- 3. 4. 5. the REVERB --- */
static void scene_reverb(uint32_t rt, uint32_t other)
{
    track_t *t1;
    scene_init();
    t1 = part_with(0, P_REV, 100);
    song.g[G_RTYPE] = (int16_t)rt;
    song.g[G_RSIZE] = 90;
    song.g[G_RDAMP] = rt == 1u ? 127 : 30;              /* (SPRING: its low-pass stuck a little below 0) */
    irun(300);                                          /* silence: asleep from boot (the model's first block switches) */
    chord_on(t1, 57);
    irun(400);
    chord_off(t1, 57);
    irun(4000);                                         /* the tail to exact 0, 256 blocks at rest, the scan, the sleep */
    if (rt == 1u)
        fx.sp_lp = -5;                                  /* SPRING: its low-pass as the floor leaves it after a negative
                                                         * swing at DAMP 127; its low cut must follow SIZE's gain (the
                                                         * fixed point moves with the knob: the loop, not the sleep) */
    irun(200);
    song.g[G_RSIZE] = 30;                               /* the knobs while asleep */
    irun(200);
    song.g[G_RDAMP] = 80;
    irun(200);
    chord_on(t1, 62);                                   /* the wake */
    irun(300);
    t1->p[P_REV] = 0;                                   /* the send off under the chord: the tail alone */
    irun(2500);
    t1->p[P_REV] = 100;
    irun(200);
    chord_off(t1, 62);
    irun(3500);
    song.g[G_RTYPE] = (int16_t)other;                   /* TYPE while asleep: rev_switch, cleared, asleep at once */
    irun(300);
    chord_on(t1, 50);
    irun(300);
    song.g[G_RTYPE] = (int16_t)rt;                      /* .. and while ringing */
    irun(300);
    chord_off(t1, 50);
    irun(3000);
    fx_lvl[3] = 0;                                      /* the REVERB level 0 under a chord: chain_reverb's zeros */
    chord_on(t1, 55);
    irun(300);
    chord_off(t1, 55);
    irun(1500);
    fx_lvl[3] = FX_LVL_DEF;
    chord_on(t1, 48);
    irun(200);
    chord_off(t1, 48);
    irun(1500);
    state_in();
}
static void scene_room(void) { scene_reverb(0, 2); }
static void scene_spring(void) { scene_reverb(1, 0); }
static void scene_hall(void) { scene_reverb(2, 1); }

/* ------------------------------------------------------- 6. the master --- */
static void loud_on(track_t *t, uint32_t base)
{
    uint32_t i;
    for (i = 0; i < 8u; i++)
        input_on(t, base + i * 3u, 127);
}
static void loud_off(track_t *t, uint32_t base)
{
    uint32_t i;
    for (i = 0; i < 8u; i++)
        input_off(t, base + i * 3u);
}
static void scene_master(void)
{
    track_t *t1;
    scene_init();
    t1 = part_with(0, P_REV, 0);
    t1->p[P_VOICE] = V_POLY;
    t1->p[P_LEVEL] = 127;
    irun(200);                                          /* silence: asleep from boot */
    loud_on(t1, 45);                                    /* eight notes at the top: the limiter works */
    irun(400);
    loud_off(t1, 45);
    irun(1500);                                         /* the tail, the envelope back to its threshold, the sleep */
    fx_lowcut = 1;                                      /* LOWCUT while asleep (its states at 0: still asleep) */
    irun(200);
    loud_on(t1, 50);
    irun(300);
    loud_off(t1, 50);
    irun(1500);
    fx_lowcut = 2;                                      /* BASS+ */
    irun(200);
    loud_on(t1, 40);
    irun(300);
    loud_off(t1, 40);
    irun(1500);
    fx_lowcut = 0;
    irun(200);
    dyn_set[DYN_LIM] = DYN_NLIM - 1;                    /* LIMIT up while asleep (the envelope under it: asleep) */
    dyn_poll();
    irun(200);
    loud_on(t1, 45);
    irun(300);
    loud_off(t1, 45);
    irun(1500);                                         /* (the envelope at rest at the high threshold, the mix 0) */
    dyn_set[DYN_LIM] = 0;                               /* .. and down: the envelope decays to it (the loop again), a
                                                         * burst before it has (a sleep then would meet it stale) */
    dyn_poll();
    irun(40);
    loud_on(t1, 45);
    irun(300);
    loud_off(t1, 45);
    irun(1500);
    dyn_set[DYN_COMP] = 60;                             /* the compressor: never asleep */
    dyn_set[DYN_GAIN] = 6;
    dyn_poll();
    irun(300);
    loud_on(t1, 45);
    irun(300);
    loud_off(t1, 45);
    irun(1000);
    dyn_set[DYN_COMP] = 0;
    dyn_set[DYN_GAIN] = 0;
    dyn_poll();
    irun(800);
    chord_on(t1, 60);
    irun(200);
    chord_off(t1, 60);
    irun(1000);
    state_in();
}

/* ---------------------------------------------------------- 7. the sums --- */
static void scene_sums(void)
{
    track_t *t1, *t2, *t3;
    scene_init();
    t1 = part_with(0, P_CHOR, 100);                     /* the CHORUS's side writes the mix after the part stops */
    t2 = part_with(1, P_SHIM, 100);                     /* the SHIMMER's side and wet */
    t3 = part_with(2, P_REV, 100);                      /* HALL's side */
    song.g[G_RTYPE] = 2;
    chos.fdbk = 90;
    irun(200);
    chord_on(t1, 57);
    irun(300);
    chord_off(t1, 57);
    irun(1200);
    chord_on(t2, 60);
    irun(300);
    chord_off(t2, 60);
    irun(3000);
    chord_on(t3, 52);
    irun(300);
    chord_off(t3, 52);
    irun(3000);
    fx1s.type = FX1_CLOUD;                              /* the CLOUD's side */
    t3->p[P_DLY] = 100;
    irun(800);
    chord_on(t3, 55);
    irun(300);
    chord_off(t3, 55);
    irun(2500);
    chord_on(t1, 50);                                   /* all three at once, let go one by one */
    chord_on(t2, 62);
    chord_on(t3, 45);
    irun(400);
    chord_off(t1, 50);
    irun(200);
    chord_off(t2, 62);
    irun(200);
    chord_off(t3, 45);
    irun(4000);
    state_in();
}

/* ------------------------------------------------------- 8. BASS+ at rest --- */
static void must(int ok, const char *what)              /* what the loop does to a value put into a state: the code
                                                         * before did it (the trace), a sleep that kept the value must
                                                         * not pass as the hash of a later block could hide it */
{
    if (!ok) {
        printf("  bass_rest: %s: not so (sb %d %d %d %d env %d h %d %d %d)\n", what, sb_lp1, sb_lp2, sb_lp3, sb_lp4,
               sb_env, sb_h1, sb_h2, sb_hl);
        _exit(2);
    }
}
static void sb_put(int32_t lp1, int32_t lp2, int32_t lp3, int32_t lp4, int32_t env, int32_t h1, int32_t h2, int32_t hl)
{
    sb_lp1 = lp1; sb_lp2 = lp2; sb_lp3 = lp3; sb_lp4 = lp4;
    sb_env = env; sb_h1 = h1; sb_h2 = h2; sb_hl = hl;
}
static void scene_bass(void)
{
    track_t *t1;
    scene_init();
    t1 = part_with(0, P_REV, 0);
    t1->p[P_VOICE] = V_POLY;
    t1->p[P_LEVEL] = 127;
    fx_lowcut = 2;                                      /* BASS+ from the start */
    irun(200);                                          /* silence: asleep from boot (every state 0) */
    loud_on(t1, 45);                                    /* eight notes at the top: a swing that ends negative (the
                                                         * trace: sb_lp4 under 0 as the tail ends) */
    irun(400);
    loud_off(t1, 45);
    irun(2500);                                         /* the tail: the low-passes rest below 0, the band-pass's last
                                                         * state at 1 .. 31, the output a DC for ever (fx.c sb_busy: the
                                                         * fixed point; asleep, the master writes the DC as the loop) */
    fx_lowcut = 1;                                      /* LOWCUT while at rest: BASS+'s states wait, the output 0 */
    irun(200);
    fx_lowcut = 2;                                      /* .. and back: the DC again */
    irun(200);
    dyn_set[DYN_LIM] = DYN_NLIM - 1;                    /* LIMIT up and down at rest (the envelope under it) */
    dyn_poll();
    irun(100);
    dyn_set[DYN_LIM] = 0;
    dyn_poll();
    irun(200);
    must(sb_lp4 < 0 && sb_hl > 0, "the swing ended negative, the output a DC");
    /* the values the floor would not keep, one state at a time (a sleep must not keep them; fx.c sb_busy's ranges):
     * the state two steps off its rest, every other one at rest for the value it holds and for the one it reaches
     * (a sleep of the master runs the loop's first sample for real, which heals a state one step off by itself, one
     * step a block: so each is checked after one block, where the loop has reached the rest in two samples and a kept
     * state is still off; and a neighbour still moving would run the loop and hide an untested state) */
    sb_put(-49, -60, -71, -100, 99, -130, 0, 24);       /* the first low-pass: -49 to -47 (-47 .. 0 rest) */
    iblock();
    must(sb_lp1 == -47, "lp1 -49 to -47");
    irun(100);
    sb_put(0, -49, -60, -80, 78, -90, 0, 12);           /* the second: -49 to -47 under the first's 0 */
    iblock();
    must(sb_lp2 == -47, "lp2 -49 to -47");
    irun(100);
    sb_put(0, 0, -49, -60, 58, -70, 0, 12);             /* the third */
    iblock();
    must(sb_lp3 == -47, "lp3 -49 to -47");
    irun(100);
    sb_put(0, 0, 0, -49, 46, -60, 0, 14);               /* the fourth (the envelope at rest for 49 and for 47) */
    iblock();
    must(sb_lp4 == -47, "lp4 -49 to -47");
    irun(100);
    sb_put(0, 0, 0, 0, 2, -5, 5, 0);                    /* the envelope over |lp4| 0: down one a sample to 0 */
    iblock();
    must(sb_env == 0, "env 2 to 0");
    irun(100);
    sb_put(0, 0, 0, 0, 0, -33, 16, 12);                 /* the first high-pass's state under its target 0 by 33: up to
                                                         * -31 (within 31 it rests) */
    iblock();
    must(sb_h1 == -31, "h1 -33 to -31");
    irun(100);
    sb_put(0, 0, 0, 0, 0, -31, -2, 28);                 /* the second's under its 31 by 33: up to 0 */
    iblock();
    must(sb_h2 == 0, "h2 -2 to 0");
    irun(100);
    sb_put(0, 0, 0, 0, 0, -5, 5, -16);                  /* the band-pass's low-pass under its 0 by 16: up to -7 (within
                                                         * 7 it rests), a negative DC (-7 - 4) */
    iblock();
    must(sb_hl == -7, "hl -16 to -7");
    irun(100);
    sb_put(0, 0, 0, 0, 0, -5, 5, 0);                    /* a rest with the output 0 and states not 0: t 0, the first
                                                         * high-pass's state within 31 under it, the second's at their
                                                         * difference, the low-pass at 0: asleep (the code before ran) */
    irun(200);
    must(sb_h1 == -5 && sb_h2 == 5 && sb_hl == 0, "h1 -5, h2 5, hl 0 rest");
    sb_put(0, 0, 0, 0, 0, -5, 5, 20);                   /* .. the low-pass over its rest: down to 0 */
    irun(100);
    must(sb_hl == 0, "hl 20 to 0");
    loud_on(t1, 50);                                    /* the wake under the DC */
    irun(300);
    loud_off(t1, 50);
    irun(2000);
    chord_on(t1, 60);                                   /* a quieter chord */
    irun(200);
    chord_off(t1, 60);
    irun(1500);
    fx_lowcut = 0;                                      /* SPEAKER EQ off at rest: the DC stops, the states wait */
    irun(200);
    fx_lowcut = 2;
    irun(200);
    state_in();
}

/* ------------------------------------------------------------------------- */
typedef struct { const char *name; void (*run)(void); } scene_t;
static const scene_t SCENES[] = {
    {"chorus_sleep", scene_chorus},
    {"delay_sleep", scene_delay},
    {"room_sleep", scene_room},
    {"spring_sleep", scene_spring},
    {"hall_sleep", scene_hall},
    {"master_sleep", scene_master},
    {"sums_clean", scene_sums},
    {"bass_rest", scene_bass},
};

static uint64_t scene_fork(const scene_t *s)
{
    int fd[2];
    uint64_t h = 0;
    pid_t p;
    if (pipe(fd))
        return 0;
    if (!(p = fork())) {
        close(fd[0]);
        s->run();
        if (write(fd[1], &ih, sizeof ih) != (ssize_t)sizeof ih)
            _exit(2);
        _exit(0);
    }
    close(fd[1]);
    if (read(fd[0], &h, sizeof h) != (ssize_t)sizeof h)
        h = 0;
    close(fd[0]);
    waitpid(p, 0, 0);
    return h;
}

int main(int argc, char **argv)
{
    const char *gf = argc > 1 ? argv[1] : 0;
    char got[NELEM(SCENES)][80];
    uint32_t i, n = NELEM(SCENES), bad = 0;
    FILE *f;
    setvbuf(stdout, NULL, _IONBF, 0);                   /* (the scenes' children print their trace) */
    for (i = 0; i < n; i++)
        snprintf(got[i], sizeof got[i], "%s %016llx", SCENES[i].name, (unsigned long long)scene_fork(&SCENES[i]));
    if (!gf) {
        for (i = 0; i < n; i++)
            printf("%s\n", got[i]);
        return 0;
    }
    if (getenv("GOLDEN_UPDATE")) {
        if (!(f = fopen(gf, "w")))
            return 1;
        fprintf(f, "# M-Vave-OP1 idle paths, round 2 (tests/idle2_test.c): scene, FNV-1a 64 of the mix and the stages'\n"
                   "# states after, from the code before the buses' and the master's sleep (rewrite only from that code).\n");
        for (i = 0; i < n; i++)
            fprintf(f, "%s\n", got[i]);
        fclose(f);
        printf("idle2: %u hashes written to %s\n", n, gf);
        return 0;
    }
    if (!(f = fopen(gf, "r"))) {
        printf("idle2: no %s\n", gf);
        return 1;
    }
    for (i = 0; i < n; i++) {
        char ln[200];
        int ok;
        do {
            if (!fgets(ln, sizeof ln, f))
                ln[0] = 0;
        } while (ln[0] == '#');
        ln[strcspn(ln, "\n")] = 0;
        ok = !strcmp(ln, got[i]);
        printf("idle2: %-40s %s ... %s\n", got[i], ok ? "as before" : ln, ok ? "ok" : "FAIL");
        bad += !ok;
    }
    fclose(f);
    printf("idle2: %u scenes against %s: %s\n", n, gf, bad ? "FAIL" : "ok");
    return bad != 0;
}
