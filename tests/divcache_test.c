/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 M-Vave-OP1 contributors */
/* The audio ISR's divides taken out of its per-block paths (M-Vave-OP1, the audio plan's Phase 2.2): every one is
 * either cached, keyed on the inputs it is made from, or replaced by an identity, and the output has to stay bit for bit
 * what the divides gave while those inputs move under a render. The caches: the quarter's samples FS x 60 / BPM
 * (fx.c tempo_c, refreshed at a block's start, the divide again when the key misses), MENU > AUDIO TUNE's two terms
 * (voice.c tune_c), the sends' clamps 0x7FFFFFFF / m a part (fx.c mixg_t xm_d / xm_lim, sh_d / sh_lim: send_lim), LFO 2
 * SYNC's step and ENV SYNC's three a part (voice.c lsync_c, esync_c). The
 * identities: a note value's denominator by shifts and a multiply (fx.c div_den), SWG's / 250 (core.h div250), the bend's
 * terms by shifts and a table (voice.c BEND_FINE), an engine fade's / 4 (voice.c track_render), a step's successor by a
 * compare (core.h seq_next), a track's and a voice's index without the pointer difference's divide (core.h trk_index,
 * voice_index).
 *   1. scenes, each in its own fork()ed child from boot state, its mix one 64-bit FNV-1a hash against GOLDEN_FILE
 *      (tests/divcache_golden.txt), written by this test built against the sources before the caches (0c4b632: a git
 *      worktree of it, this file compiled with -DDIVCACHE_OLD, GOLDEN_UPDATE=1): a cache that served a stale value, or
 *      an identity off by one anywhere, changes a hash.
 *        TEMPO    the four parts' sequencer (SWG on two, LFO 2 SYNC and ENV SYNC on, the arp with its SWG on one, the
 *                 click) while BPM jumps every 24 blocks (120 .. 240 .. 40), a LEN cut to 3 under a step past 6 and put
 *                 back, SWG turned under it;
 *        CLOCK    held chords with LFO 2 SYNC and ENV SYNC on the external clock, its measured beat moving every 24 blocks,
 *                 SYNC's note value, ATK and REL moved under it, ENV SYNC off and on again;
 *        SENDS    an 8-voice chord at LEVEL 127 through a full DRIVE (the part's block far above the sends' clamp, which
 *                 bites every block a send is up) with CHO DLY REV SHIM stepping every 8 blocks, LEVEL with them; SPREAD
 *                 the same through mix_spread;
 *        TUNE     held chords on two engines while TUNE sweeps -50 .. 50 a cent every 2 blocks;
 *        BEND     a held chord while the channel bend's target sweeps every value -40 .. 40 (every rest under a 1/16
 *                 semitone, the smoothing's quarters) and jumps;
 *        FADE     a chord switched to another engine (the fade's / 4 a voice a block), twice.
 *   2. the identities and the caches on their own (the sources with them: not built against the old ones): div_den
 *      against the divide for every k over the beats' range and random words, div250 the same, BEND_FINE's 16 against
 *      the formula, seq_next against the modulo for every idx and len to 2 x NSTEP, trk_index and voice_index for every
 *      track and voice, the two caches hit and miss (a BPM / TUNE moved without a block reads as the divide would).
 * env: GOLDEN_UPDATE=1 rewrites GOLDEN_FILE (only from the old sources: the point is the comparison). */
#define main hostsim_main
#include "hostsim.c"
#undef main
#include <sys/wait.h>

static int bad;
static int ck(const char *what, int ok)
{
    printf("divcache: %-100s %s\n", what, ok ? "ok" : "FAIL");
    bad += !ok;
    return ok;
}

/* -------------------------------------------------------------------------------------------------- the scenes --- */
static uint64_t dh;
static void dblocks(uint32_t n)
{
    int32_t o[2 * CTL];
    uint32_t i;
    while (n--) {
        mix_block(o, CTL);
        for (i = 0; i < 2u * CTL; i++) {
            dh ^= (uint32_t)o[i];
            dh *= 0x100000001b3ull;
        }
    }
}
static void chord(track_t *t, uint32_t base, uint32_t n, uint32_t vel)
{
    static const uint8_t CH[8] = {0, 4, 7, 11, 14, 17, 19, 24};
    uint32_t i;
    for (i = 0; i < n; i++)
        input_on(t, base + CH[i], vel);
}

static void sc_tempo(void)
{
    static const uint8_t A[16] = {36, 0, 36, 0, 39, 0, 36, 43, 0, 36, 0, 41, 36, 0, 46, 0};
    static const uint8_t L[12] = {60, 63, 0, 67, 0, 70, 72, 0, 67, 0, 63, 62};
    static const int16_t BPM[] = {120, 97, 240, 40, 133, 120, 61, 180, 120};
    uint32_t i, k;
    host_tracks_init();
    song.g[G_BPM] = 120;
    host_preset(&trk[0], 0, 4);
    host_preset(&trk[1], 7, 0);
    host_preset(&trk[2], 3, 0);
    host_drums(&trk[3]);
    for (i = 0; i < 16u; i++) {
        uint8_t n = A[i];
        put_step(&trk[0], i, n ? 1u : 0u, &n, n ? ST_NOTE : ST_REST, i == 0u ? SF_ACCENT : 0u);
    }
    trk[0].p[P_SSWING] = 40;
    trk[0].p[P_SDIV] = 2;
    trk[0].p[P_LSYNC] = 3;                              /* LFO 2 SYNC: a note value of the tempo (fx.c div_samples) */
    trk[0].p[P_LD_PIT] = 12;
    trk[0].p[P_ESYNC] = 1;                              /* ENV SYNC: ATK DEC REL of the tempo (voice.c esync_coef) */
    trk[1].p[P_SLEN] = 12;
    trk[1].p[P_SDIV] = 4;                               /* 8T: the third's multiply (div_den) */
    trk[1].p[P_SSWING] = 25;
    for (i = 0; i < 12u; i++) {
        uint8_t n = L[i];
        put_step(&trk[1], i, n ? 1u : 0u, &n, n ? ST_NOTE : ST_REST, 0);
    }
    trk[2].p[P_AMODE] = 1;                              /* the arp, swung: its SWG / 250 (seq.c arp_step) */
    trk[2].p[P_ARATE] = 5;                              /* 16T */
    trk[2].p[P_ASWING] = 30;
    trk[2].p[P_LSYNC] = 7;
    trk[2].p[P_ESYNC] = 1;
    for (i = 0; i < 16u; i++) {
        uint8_t n[2];
        k = 0;
        if (i % 4u == 0u) n[k++] = 36;
        if (i % 2u == 0u) n[k++] = 42;
        put_step(&trk[3], i, k, n, k ? ST_NOTE : ST_REST, i % 4u == 0u ? SF_ACCENT : 0u);
    }
    trk[3].p[P_SSWING] = 60;
    click_mode = CLICK_ON;
    chord(&trk[2], 60, 3, 100);
    transport_req = 1;
    dblocks(24);
    for (k = 0; k < sizeof BPM / sizeof BPM[0]; k++) {
        song.g[G_BPM] = BPM[k];
        dblocks(24);
        if (k == 2u) {                                  /* LEN cut under a step past 6: (idx + 1) % 3 by the divide */
            while (trk[0].seq_idx < 7u) dblocks(1);
            trk[0].p[P_SLEN] = 3;
            dblocks(12);
            trk[0].p[P_SLEN] = 16;
        }
        if (k == 4u) {
            trk[0].p[P_SSWING] = 0;
            trk[2].p[P_ASWING] = 100;
            trk[3].p[P_SSWING] = 100;
        }
    }
    transport_req = 2;
    dblocks(60);
}

static void sc_clock(void)
{
    static const uint32_t BEAT[] = {26460, 31752, 11025, 66150, 22050, 44100, 26460};
    uint32_t k;
    host_tracks_init();
    host_preset(&trk[0], 0, 4);
    host_preset(&trk[1], 7, 0);
    trk[0].p[P_LSYNC] = 2;
    trk[0].p[P_LD_PIT] = 20;
    trk[0].p[P_ESYNC] = 1;
    trk[0].p[P_ATK] = 40;
    trk[1].p[P_LSYNC] = 9;
    trk[1].p[P_ESYNC] = 1;
    trk[1].p[P_DEC] = 30;
    trk[1].p[P_SUS] = 20;
    song.g[G_CLOCK] = 1;
    midi_beat_samples = 26460;
    chord(&trk[0], 48, 4, 100);
    chord(&trk[1], 67, 3, 90);
    for (k = 0; k < sizeof BEAT / sizeof BEAT[0]; k++) {
        midi_beat_samples = BEAT[k];
        dblocks(24);
        if (k == 1u) {                                  /* SYNC's note value and a time moved under the beat */
            trk[0].p[P_LSYNC] = 5;
            trk[1].p[P_ATK] = 70;
            dblocks(12);
            trk[1].p[P_ESYNC] = 0;                      /* ENV SYNC off and on again: the tables between */
            dblocks(12);
            trk[1].p[P_ESYNC] = 1;
            trk[1].p[P_REL] = 90;
        }
    }
    midi_beat_samples = 0;                              /* (the BPM again) */
    dblocks(24);
    song.g[G_BPM] = 200;
    dblocks(24);
}

static void sc_sends(int spread)
{
    static const uint8_t S[][4] = {{0, 0, 0, 0}, {127, 127, 127, 127}, {60, 0, 100, 20}, {127, 10, 0, 127}, {30, 30, 30, 30},
                                   {0, 127, 0, 0}, {127, 127, 127, 127}, {1, 2, 3, 4}, {0, 0, 0, 0}, {90, 90, 90, 90}};
    static const uint8_t LV[] = {127, 100, 127, 64, 127, 127, 127, 110, 127, 127};
    uint32_t k;
    host_tracks_init();
    host_preset(&trk[0], 0, 4);
    trk[0].p[P_VOICE] = V_POLY;
    trk[0].p[P_SUS] = 127;
    trk[0].p[P_LEVEL] = 127;
    trk[0].p[P_AMODE] = 0;
    trk[0].p[P_ITYPE] = IT_SOFT;                        /* the DRIVE full: the part's block peaks at 150 .. 430 k, the
                                                         * clamp (65 538 at a full send) bites every block it is up */
    trk[0].p[P_IA] = 100;
    trk[0].p[P_IB] = 127;
    trk[0].p[P_IC] = 127;
    trk[0].p[P_IMIX] = 127;
    if (spread)
        trk[0].p[P_SPRD] = 100;                         /* (mix_spread's loop and clamp) */
    chord(&trk[0], 36, 8, 127);
    dblocks(16);
    for (k = 0; k < sizeof S / sizeof S[0]; k++) {
        trk[0].p[P_CHOR] = S[k][0];
        trk[0].p[P_DLY] = S[k][1];
        trk[0].p[P_REV] = S[k][2];
        trk[0].p[P_SHIM] = S[k][3];
        trk[0].p[P_LEVEL] = LV[k];
        dblocks(8);
    }
    dblocks(40);
}

static void sc_tune(void)
{
    int32_t c;
    host_tracks_init();
    host_preset(&trk[0], 0, 4);
    host_preset(&trk[1], ENGI_FM6, 0);
    chord(&trk[0], 48, 4, 100);
    chord(&trk[1], 64, 3, 100);
    dblocks(8);
    for (c = -50; c <= 50; c++) {
        song.g[G_TUNE] = (int16_t)c;
        dblocks(2);
    }
    song.g[G_TUNE] = -37;
    dblocks(8);
    song.g[G_TUNE] = 0;
    dblocks(8);
}

static void sc_bend(void)
{
    static const int32_t J[] = {512, -512, 37, -1, 1000, -1000, 15, -15, 16, -16, 0};
    int32_t v;
    uint32_t k;
    host_tracks_init();
    host_preset(&trk[0], 0, 4);
    chord(&trk[0], 52, 4, 100);
    dblocks(8);
    for (v = -40; v <= 40; v++) {
        midi_bend_target[0] = v;
        dblocks(1);
    }
    for (k = 0; k < sizeof J / sizeof J[0]; k++) {
        midi_bend_target[0] = J[k];
        dblocks(6);
    }
    dblocks(16);
}

static void sc_fade(void)
{
    host_tracks_init();
    host_preset(&trk[0], 0, 4);
    chord(&trk[0], 48, 5, 110);
    dblocks(20);
    host_preset(&trk[0], 7, 0);                         /* -> WHEEL: the ANALOG voices fade over XF_BLOCKS */
    dblocks(30);
    chord(&trk[0], 55, 4, 100);
    dblocks(20);
    host_preset(&trk[0], ENGI_FM6, 1);
    dblocks(40);
}

typedef struct { const char *name; void (*run)(void); int arg; } scene_t;
static void sc_sends0(void) { sc_sends(0); }
static void sc_sends1(void) { sc_sends(1); }
static const scene_t SCENES[] = {
    {"TEMPO", sc_tempo, 0}, {"CLOCK", sc_clock, 0}, {"SENDS", sc_sends0, 0}, {"SPREAD", sc_sends1, 0},
    {"TUNE", sc_tune, 0}, {"BEND", sc_bend, 0}, {"FADE", sc_fade, 0},
};
#define NSC (sizeof SCENES / sizeof SCENES[0])

static uint64_t scene_hash(const scene_t *s)
{
    pid_t pid;
    int fd[2];
    uint64_t h = 0;
    if (pipe(fd))
        return 0;
    if (!(pid = fork())) {
        dh = 0xcbf29ce484222325ull;
        s->run();
        if (write(fd[1], &dh, 8) != 8)
            _exit(1);
        _exit(0);
    }
    close(fd[1]);
    if (read(fd[0], &h, 8) != 8)
        h = 0;
    close(fd[0]);
    waitpid(pid, 0, 0);
    return h;
}

/* ------------------------------------------------------------------------------------- the identities, the caches --- */
#ifndef DIVCACHE_OLD
static uint32_t xr(uint32_t *s) { *s ^= *s << 13; *s ^= *s >> 17; *s ^= *s << 5; return *s; }
static void identities(void)
{
    uint32_t q, k, s = 0x9E3779B9u, n, ok = 1, i, len;
    static const uint32_t EDGE[] = {0, 1, 2, 3, 5, 6, 124, 125, 249, 250, 251, 749, 750, 751, 0xFFFFu, 0x10000u, 0x7FFFFFFFu,
                                    0x80000000u, 0xFFFFFFFEu, 0xFFFFFFFFu};
    for (q = 0; q <= 1100000u && ok; q++)             /* the beats' range (40 BPM: 66 150 a quarter, 4BAR 16 x that) */
        for (k = 0; k < 6u; k++)
            ok &= div_den(q, k) == q / DIV_DEN[k];
    for (n = 0; n < 4000000u && ok; n++) {
        q = xr(&s);
        for (k = 0; k < 6u; k++)
            ok &= div_den(q, k) == q / DIV_DEN[k];
    }
    for (i = 0; i < sizeof EDGE / sizeof EDGE[0]; i++)
        for (k = 0; k < 6u; k++)
            ok &= div_den(EDGE[i], k) == EDGE[i] / DIV_DEN[k];
    ck("div_den: q / {1 2 4 8 3 6} as the divide, q to 1.1 M, 4 M random words, the edges", ok);
    ok = 1;
    for (q = 0; q <= 110000000u && ok; q++)            /* SWG 100 x 4BAR at 40 BPM: 105.8 M */
        ok &= div250(q) == q / 250u;
    for (n = 0; n < 4000000u && ok; n++) {
        q = xr(&s);
        ok &= div250(q) == q / 250u;
    }
    for (i = 0; i < sizeof EDGE / sizeof EDGE[0]; i++)
        ok &= div250(EDGE[i]) == EDGE[i] / 250u;
    ck("div250: x / 250 as the divide, x to 110 M, 4 M random words, the edges", ok);
    ok = 1;
    for (i = 0; i < 16u; i++)
        ok &= BEND_FINE[i] == (int32_t)i * 2367 / 2560 && -BEND_FINE[i] == -(int32_t)i * 2367 / 2560;
    ck("BEND_FINE: r x 2367 / 2560 for r -15 .. 15, towards zero", ok);
    ok = 1;
    for (len = 1; len <= 2u * NSTEP + 2u; len++)
        for (i = 0; i <= 4u * NSTEP; i++)
            ok &= seq_next(i, len) == (i + 1u) % len;
    ok &= seq_next(0xFFFFu, 3u) == 0x10000u % 3u;
    ck("seq_next: (idx + 1) % len for every idx to 512, len to 258 (LEN cut under a step)", ok);
    ok = 1;
    for (k = 0; k < NTRK; k++) {
        ok &= trk_index(&trk[k]) == k && C1_PI(&trk[k]) == k % C1_NP;
        for (i = 0; i < NVOICE; i++)
            ok &= voice_index(&trk[k], &trk[k].v[i]) == i;
    }
    ck("trk_index / voice_index: every track and voice (the odd parts' inverses)", ok);
    ok = 1;
    host_tracks_init();
    song.g[G_CLOCK] = 0;
    midi_beat_samples = 0;
    song.g[G_BPM] = 120;
    tempo_block();
    ok &= tempo_c.bpm == 120u && beat_samples() == (uint32_t)FS * 60u / 120u;
    song.g[G_BPM] = 97;                                 /* moved without a block: the key misses, the divide answers */
    ok &= tempo_c.bpm == 120u && beat_samples() == (uint32_t)FS * 60u / 97u && div_samples(4) == (uint32_t)FS * 60u / 97u / 3u;
    tempo_block();
    ok &= tempo_c.bpm == 97u && tempo_c.beat == (uint32_t)FS * 60u / 97u && beat_samples() == tempo_c.beat;
    song.g[G_CLOCK] = 1;
    midi_beat_samples = 31752;
    ok &= beat_samples() == 31752u && div_samples(5) == 31752u / 6u && div_samples(8) == 31752u << 3;
    song.g[G_CLOCK] = 0;
    midi_beat_samples = 0;
    ck("tempo_c: hit, miss (BPM moved without a block), refreshed, the external clock's beat first", ok);
    ok = 1;
    song.g[G_TUNE] = 0;
    tune_block();
    for (i = 0; i < 101u; i++) {
        int32_t c = (int32_t)i - 50, t, f, t0, f0;
        song.g[G_TUNE] = (int16_t)c;
        t0 = c >= 0 ? c * 16 / 100 : -((-c * 16 + 99) / 100);
        f0 = (c * 16 - t0 * 100) * 2367 / 16000;
        t = tune_terms(c, &f);
        ok &= t == t0 && f == f0;                       /* the terms as the formula */
        ok &= tune_c.cents == (i ? c - 1 : 0);          /* the key is the block before's until the block refreshes it */
        t = tune_of(c, &f);
        ok &= t == t0 && f == f0;                       /* .. and a render asking before that gets the formula's */
        tune_block();
        ok &= tune_c.cents == c && tune_c.tune == t0 && tune_c.fine == f0;
        t = tune_of(c, &f);
        ok &= t == t0 && f == f0;                       /* (the cache's) */
    }
    song.g[G_TUNE] = 0;
    tune_block();
    ck("tune_c: the terms of every TUNE as the formula, the key a block behind until refreshed, tune_of either way", ok);
}
#endif

int main(int argc, char **argv)
{
    static char got[NSC][80];
    const char *gf = argc > 1 ? argv[1] : 0;
    uint32_t i, n = 0;
    FILE *f;
    for (i = 0; i < NSC; i++)
        snprintf(got[n++], 80, "%s %016llx", SCENES[i].name, (unsigned long long)scene_hash(&SCENES[i]));
    if (gf && getenv("GOLDEN_UPDATE")) {
        if (!(f = fopen(gf, "w")))
            return 1;
        for (i = 0; i < n; i++)
            fprintf(f, "%s\n", got[i]);
        fclose(f);
        printf("divcache_test: %u hashes written to %s\n", n, gf);
        return 0;
    }
    if (gf) {
        char line[80];
        uint32_t seen = 0;
        if (!(f = fopen(gf, "r"))) {
            printf("divcache_test: no %s\n", gf);
            return 1;
        }
        while (fgets(line, sizeof line, f)) {
            line[strcspn(line, "\n")] = 0;
            for (i = 0; i < n; i++)
                if (!strncmp(line, got[i], strcspn(got[i], " ") + 1u)) {
                    ck(got[i], !strcmp(line, got[i]));
                    seen++;
                }
        }
        fclose(f);
        ck("every scene has its hash in the file", seen == n);
    } else
        for (i = 0; i < n; i++)
            printf("%s\n", got[i]);
#ifndef DIVCACHE_OLD
    identities();
#endif
    printf("divcache_test: %s\n", bad ? "FAILED" : "all ok");
    return bad ? 1 : 0;
}
