/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 M-Vave-OP1 contributors */
/* Voice admission by cost (the audio plan's 2.8c; src/voice.c voice_space, VOICE_PM, PART_PM, VOICE_LIMIT), through
 * hostsim.c and the real audio ISR (src/audio.c) with a simulated clock, as tests/audio_test.c drives it: each half's
 * time is what the cost model says the parts sounding cost (the device run of 2026-12-14, docs/MESSLAUF_1.md, the mean
 * of a steady hold: a part's own while it sounds, 4.4 % for HRMNC, 10.1 for PRTCL, and a voice: HRMNC with OUT and AUX
 * 17.7 %, WTABLE 9.2, SWARM 8.9, PRTCL 8.2, WSHAPE 7.3, a VDRUM lane 3) plus the 15 % of events, master and out, so
 * audio.c's shedding (85 % twice in a row) fires as it did on the unit.
 *   build/host/voice_budget_test
 * 1. 8 HRMNC AIR PAD notes struck at once (the unit: 156 % of a half, 6 of the 8 notes shed over the next halves):
 *    at most N sound, N from the model ((620 - 44) / 177 = 3), the lowest held note and the newest ones are the ones
 *    kept (the stealing policy, voice_alloc: the bass is protected, the oldest held goes), and in the first second no
 *    voice is shed by audio.c's rule (shed_count 0). Before the model: all 8 sound and 5 are shed.
 * 2. the same for other engines: DRAWBARS (AUX alone) 6, GLASS BELL (OUT alone) 4, PRTCL 6 (its own once: 101 + 6 x 82;
 *    counted a voice it would be 3, not at all 7), WTABLE 5, SWARM 6, WSHAPE 7, a VDRUM kit's 8 lanes all 8; ANALOG and
 *    LOFI all 8.
 * 3. four expensive parts played at random for 2 s: after every block the model's sum of the voices sounding is within
 *    the limit, or every voice sounding is its part's bass (each part protects one: then a note is admitted over it,
 *    and the shedding stays the guard); none shed while a victim existed */
#include <stdint.h>
static uint32_t ap_clk, ap_step;                        /* the profile's clock: a step a read (the chain case: 74, 16 reads a half in the fixed stages) */
#define AP_TICKS() (ap_clk += ap_step)
#define main hostsim_main
#include "hostsim.c"
#undef main

#define FM1_AUDIO_HALF 0x80u
#define FM1_TICKS_PER_US 1u
static uint32_t host_clock, host_us, host_acks;
static uint8_t host_pending = FM1_AUDIO_HALF;
static volatile uint32_t t5_nested_ticks;              /* audio.c's: TIMER5 nested in the render (main.c) */
static uint32_t fm1_ticks(void) { host_clock += host_us; return host_clock; }
static uint8_t fm1_audio_pending(void) { return host_pending; }
static void fm1_audio_ack_aux(uint8_t p) { (void)p; }
static uint32_t fm1_audio_free_half(void) { return 0; }
static void fm1_audio_ack_half(void) { host_acks++; }
static void fm1_audio_init(int32_t *b, uint32_t n, void (*isr)(void), uint32_t p)
{ (void)b; (void)n; (void)isr; (void)p; }
void isr_alnk0(void) {}
#undef FELUCCA_UAC
#define FELUCCA_UAC 1
static void uac_tap(const int32_t *out, uint32_t n) { (void)out; (void)n; }
static void uac_render_start(void) {}
#include "../firmware/src/audio.c"
enum { FM1_ADC_BATT = 3, FM1_ADC_MASTER = 4 };
static int32_t fm1_adc_read(uint32_t ch) { return ch == FM1_ADC_MASTER ? 1023 : 620; }
#include "../firmware/src/master.c"

#define HALF_US (HALF_FRAMES * 1000000u / FS)           /* 2 902 */
#define FIXED_PM 150u                                   /* events, master and out: the run's ev 8, master 5, out 2 */

static uint32_t fixed_pm = FIXED_PM;                    /* what a half costs whatever the voices (the chain case: more) */
static uint32_t hall_pm;                                /* the hall kernels on the second core (fx.c hall_job), tenths of a
                                                         * percent of a half: its load before any part */

static int bad;
static void check(const char *what, int ok)
{
    printf("voice budget: %-100s %s\n", what, ok ? "ok" : "FAIL");
    bad += !ok;
}

static void fresh(void)
{
    memset(trk, 0, sizeof trk);
    memset(&song, 0, sizeof song);
    host_tracks_init();
    memset(&felucca_dbg, 0, sizeof felucca_dbg);
    audio_cpu_rem = audio_halves = audio_max_us = 0;
    shed_req = 0; shed_count = 0; shed_over = 0;
    voice_load_q8 = 255; voice_extra = 0;
    host_clock = host_us = host_acks = 0;
    transport_req = panic_req = 0;
    memset(&ap, 0, sizeof ap);
    voice_fix_q4 = voice_c1_q4 = 0;
    ap_step = 0;
    fixed_pm = FIXED_PM;
    hall_pm = 0;
}

/* the model's cost of the voices sounding (as voice.c voice_space sums it), in tenths of a percent of a half */
static uint32_t part_voices(const track_t *t)
{
    uint32_t i, n = 0;
    for (i = 0; i < NVOICE; i++)
        n += t->v[i].active && t->v[i].stage != 4u;
    return n;
}
static uint32_t model_pm(void)                          /* (a part's own once, while a voice of it sounds: part_pm) */
{
    uint32_t p, n, pm = 0;
    for (p = 0; p < NPART; p++)
        if ((n = part_voices(&trk[p])) != 0u)
            pm += part_pm(&trk[p]) + n * voice_pm(&trk[p]);
    return pm;
}

/* with the second core (voice_two): a half is the fixed share and the longer of the two cores' renders (fx.c mix_split
 * balances those alone). A part whose voices may split (engine_t.vsplit) is divided a voice at a time to the lower
 * core, a part that cannot goes whole to the lower one */
static uint32_t model_two_us(void)
{
    uint32_t p, c0 = 0, c1 = hall_pm;
    for (p = 0; p < NPART; p++) {
        uint32_t c = voice_pm(&trk[p]), n = part_voices(&trk[p]), s, v;
        if (!n)
            continue;
        s = part_pm(&trk[p]) + n * c;
        if (!ENGINES[trk[p].engine]->vsplit) {
            if (c0 <= c1) c0 += s; else c1 += s;
            continue;
        }
        c0 += part_pm(&trk[p]);                         /* (its prelude and the part after its voices: this core) */
        for (v = 0; v < n; v++)                         /* a voice at a time to the lower core */
            if (c0 <= c1) c0 += c; else c1 += c;
    }
    return (fixed_pm + (c0 > c1 ? c0 : c1)) * HALF_US / 1000u;
}
/* one half through the real ISR, its time what the voices sounding cost on the unit */
static void half(void)
{
    host_us = voice_two ? model_two_us() : (model_pm() + fixed_pm) * HALF_US / 1000u;
    ap.hall_half = hall_pm * HALF_TICKS / 1000u;        /* (as fx.c mix_parts2 adds the kernels the second core had) */
    fm1_alnk0_irq();
}

static uint32_t held_notes(const track_t *t, uint8_t *notes)   /* the notes held (gate), sorted */
{
    uint32_t i, j, n = 0;
    for (i = 0; i < NVOICE; i++)
        if (t->v[i].active && t->v[i].gate && t->v[i].stage != 4u)
            notes[n++] = t->v[i].note;
    for (i = 1; i < n; i++)
        for (j = i; j && notes[j - 1] > notes[j]; j--) {
            uint8_t x = notes[j]; notes[j] = notes[j - 1]; notes[j - 1] = x;
        }
    return n;
}

/* a preset's 8 notes at once, then a second of halves: the voices that sound, the ones kept, the voices shed */
typedef struct { const char *name; uint8_t e, pi, want, chain; uint16_t hall; } row_t;
static void chord_row(const row_t *r)
{
    static const uint8_t NOTES[8] = {48, 52, 55, 59, 62, 65, 69, 72};
    static const uint8_t KIT[8] = {36, 38, 39, 42, 46, 45, 37, 56};
    track_t *t = &trk[0];
    uint8_t notes[NVOICE];
    uint32_t i, n, n1, pm, model_n, kept_ok = 1;
    char msg[200];
    int oneshot;
    fresh();
    if (r->chain) {                                     /* the chain on: the profile's clock runs, the average settles */
        ap_step = r->chain;
        for (i = 0; i < 200u; i++)
            half();
        fixed_pm = voice_fix_q4 >> 4;
    }
    if (r->hall) {                                      /* the halls on the second core: audio.c averages their ticks */
        hall_pm = r->hall;
        for (i = 0; i < 200u; i++)
            half();
    }
    host_preset(t, r->e, r->pi);
    oneshot = ENGINES[t->engine]->oneshot;
    t->p[P_VOICE] = V_POLY;
    t->p[P_SUS] = 127;
    t->p[P_AMODE] = 0;
    for (i = 0; i < 8u; i++)
        trk_note_on(t, oneshot ? KIT[i] : NOTES[i], 100);
    n = voices_busy();
    pm = model_pm();
    {
        uint32_t l = (voice_two ? VOICE_CORE2 : VOICE_LIMIT) - voice_over(), h = voice_c1_q4 >> 4, b = part_pm(t);
        model_n = voice_two && ENGINES[t->engine]->vsplit     /* (this core: the part's own and its voices; the second
                                                         * core: its voices beside the halls) */
                      ? (l > b ? (l - b) / voice_pm(t) : 0u) + (l > h ? (l - h) / voice_pm(t) : 0u)
                      : (l > b ? (l - b) / voice_pm(t) : 0u);
    }
    if (model_n > NVOICE)
        model_n = NVOICE;
    for (i = 0; i < FS / HALF_FRAMES; i++)              /* a second */
        half();
    n1 = voices_busy();
    if (!oneshot) {                                     /* the bass and the newest notes */
        uint32_t k = held_notes(t, notes);
        kept_ok = k == n && k && notes[0] == NOTES[0];
        for (i = 1; i < k; i++)
            kept_ok &= notes[i] == NOTES[8u - k + i];
    }
    if (r->chain)                                       /* (the case means something: the chain well over the 15 %) */
        kept_ok &= fixed_pm >= 300u && fixed_pm <= 500u;
    if (r->hall)                                        /* (the average settled on what the kernels cost) */
        kept_ok &= (voice_c1_q4 >> 4) + 5u >= r->hall && (voice_c1_q4 >> 4) <= r->hall + 5u;
    if (r->chain)
        printf("voice budget:   the chain measured %u.%u %% of a half (the limit less %u.%u)\n", fixed_pm / 10u,
               fixed_pm % 10u, voice_over() / 10u, voice_over() % 10u);
    snprintf(msg, sizeof msg, "%s%s, 8 notes at once: %u sound (%u.%u %% of a half; the model's %u, want %u), %u after 1 s, "
             "%u shed", voice_two ? "two cores: " : "", r->name, n, pm / 10u, pm % 10u, model_n, r->want, n1, shed_count);
    check(msg, n == r->want && (oneshot || (n == model_n && n1 == n && kept_ok)) && shed_count == 0u);
    if (!oneshot && !kept_ok)
        printf("voice budget:   kept %u %u %u %u (want the lowest, then the newest)\n", notes[0], notes[1], notes[2], notes[3]);
}

static uint32_t rnd_s = 0x2545F491u;
static uint32_t rnd(uint32_t n)
{
    rnd_s ^= rnd_s << 13;
    rnd_s ^= rnd_s >> 17;
    rnd_s ^= rnd_s << 5;
    return rnd_s % n;
}

/* four expensive parts, random notes on and off for 2 s */
static void four_parts(void)
{
    static const uint8_t E[NPART][2] = {{ENGI_HARMON, 1}, {ENGI_PRTCL, 0}, {ENGI_WTABLE, 0}, {ENGI_SWARM, 0}};
    uint8_t held[NPART][128] = {{0}};
    uint32_t p, k, i, over = 0, bad_on = 0, worst = 0, kills0, corner = 0, shed_bad = 0, ons = 0;
    char msg[320];
    fresh();
    for (p = 0; p < NPART; p++) {
        host_preset(&trk[p], E[p][0], E[p][1]);
        trk[p].p[P_VOICE] = V_POLY;
        trk[p].p[P_SUS] = 127;
        trk[p].p[P_AMODE] = 0;
    }
    kills0 = voice_kills;
    for (k = 0; k < 2u * FS / HALF_FRAMES; k++) {
        uint32_t pm, s0 = shed_count;
        for (i = 0; i < 3u; i++) {
            uint32_t note = 36u + rnd(48), before, after, victim = 0;
            p = rnd(NPART);
            if (held[p][note]) {
                trk_note_off(&trk[p], note);
                held[p][note] = 0;
                continue;
            }
            uint8_t cand[NPART][NVOICE];
            before = model_pm();
            for (i = 0; i < NPART; i++) {               /* the voices the model could take (voice_victim): released, or
                                                         * held and not the part's bass */
                uint32_t low = lowest_held(&trk[i]), j;
                for (j = 0; j < NVOICE; j++)
                    cand[i][j] = trk[i].v[j].active && trk[i].v[j].stage != 4u && (!trk[i].v[j].gate || j != low);
            }
            trk_note_on(&trk[p], note, 60u + rnd(60));
            held[p][note] = 1;
            ons++;
            after = model_pm();
            for (i = 0; i < NPART; i++) {               /* one of them left untaken (not restarted for the new note) */
                uint32_t j;
                for (j = 0; j < NVOICE; j++)
                    victim |= cand[i][j] && trk[i].v[j].active && trk[i].v[j].stage != 4u &&
                              !(i == p && trk[i].v[j].note == note);
            }
            /* within the model, or nothing was left to take (every other voice a part's bass: the note goes over it),
             * or the note restarted a voice of its own part (nothing grew) */
            if (after > VOICE_LIMIT && victim && after > before) {
                if (bad_on < 5u) {
                    uint32_t q, j;
                    printf("voice budget:   note %u on part %u: %u -> %u over %u with a voice to take; sounding:", note, p,
                           before, after, VOICE_LIMIT);
                    for (q = 0; q < NPART; q++)
                        for (j = 0; j < NVOICE; j++)
                            if (trk[q].v[j].active)
                                printf(" p%u/%u:%u%s%s", q, j, trk[q].v[j].note, trk[q].v[j].gate ? "h" : "r",
                                       trk[q].v[j].stage == 4u ? "f" : "");
                    printf("\n");
                }
                bad_on++;
            }
            break;                                      /* (one note-on a half: the ISR measures it before the next) */
        }
        pm = model_pm();
        if (pm > worst)
            worst = pm;
        if (pm > VOICE_LIMIT) {
            over++;
            corner = 3;                                 /* the guard may shed over the next halves */
        } else if (corner)
            corner--;
        half();
        if (shed_count > s0 && !corner)
            shed_bad++;                                 /* shed while the model held: the guard fired on its own */
    }
    snprintf(msg, sizeof msg, "four parts (HRMNC PRTCL WTABLE SWARM) at random, 2 s: %u notes, the model's sum (limit "
             "%u.%u %%, worst %u.%u) grew over it %u times with a voice to take; over it %u halves (the parts' basses "
             "alone); %u taken, %u shed, %u of them with the model within its limit",
             ons, VOICE_LIMIT / 10u, VOICE_LIMIT % 10u, worst / 10u, worst % 10u, bad_on, over, voice_kills - kills0,
             shed_count, shed_bad);
    check(msg, !bad_on && !shed_bad && voice_kills > kills0 && ons > 100u);
}

int main(void)
{
    static const row_t ROWS[] = {
        {"HRMNC AIR PAD (AUX 30: OUT and AUX, 4.4 + 17.7 % a voice)", ENGI_HARMON, 1, 3},
        {"HRMNC DRAWBARS (AUX 127: AUX alone, 8.8 %)", ENGI_HARMON, 0, 6},
        {"HRMNC GLASS BELL (AUX 0: OUT alone, 13.7 %)", ENGI_HARMON, 4, 4},
        {"PRTCL DUST CLOUD (its own 10.1 % once, 8.2 a voice)", ENGI_PRTCL, 0, 6},
        {"WTABLE WAVE SCAN (6.9 + 9.2 %)", ENGI_WTABLE, 0, 5},
        {"SWARM SAW CLOUD (4.6 + 8.9 %)", ENGI_SWARM, 0, 6},
        {"WSHAPE SOFT FOLD (4.9 + 7.3 %)", ENGI_WSHAPE, 0, 7},
        {"VDRUM kit, 8 notes on its 6 parts (3 %)", ENGI_VDRUM, 0, 6},
        {"ANALOG SOFT PAD (3.8 %)", 0, 1, 8},
        {"LOFI (1.1 %)", 3, 0, 8},
    };
    /* the second core rendering (voice_two, the audio plan's 2.8b: a part's voices on both cores): the busier core
     * within 62 % (VOICE_CORE2). AIR PAD: 6 (three a core, 4.4 + 53.1 % here, 53.1 there; a fourth on one is 70.8 %,
     * shed on the unit), GLASS BELL 8 (4 + 4, 59.2 %), WSHAPE 8; PRTCL stays at 6, SWARM at 6 (their voices cannot
     * split: the part is one core's) */
    static const row_t TWO[] = {
        {"HRMNC AIR PAD (17.7 % a voice: 6 of 8, three a core)", ENGI_HARMON, 1, 6},
        {"HRMNC GLASS BELL (13.7 %: all 8)", ENGI_HARMON, 4, 8},
        {"WSHAPE SOFT FOLD (7.3 %)", ENGI_WSHAPE, 0, 8},
        {"PRTCL DUST CLOUD (10.1 + 8.2 %, its voices on one core: 6)", ENGI_PRTCL, 0, 6},
        {"SWARM SAW CLOUD (4.6 + 8.9 %, on one core: 6)", ENGI_SWARM, 0, 6},
    };
    /* the FX chain on (voice_over; the device run of 2026-12-13: ev + fx + master + out 41 % of a half in the full
     * load): the profile's clock steps, so audio.c measures the fixed share, and the limit gives way by what it has
     * over 15 %. Without that the 5 PRTCL voices and the chain are over 85 % and the guard sheds */
    static const row_t CHAIN[] = {                      /* (62 - 25.7 %: 36.3 for the parts) */
        {"the chain on, PRTCL DUST CLOUD (10.1 + 8.2 %: 3 in 36.3 %)", ENGI_PRTCL, 0, 3, 74},
        {"the chain on, WSHAPE SOFT FOLD (4.9 + 7.3 %: 4)", ENGI_WSHAPE, 0, 4, 74},
    };
    static const row_t CHAIN2[] = {                     /* .. and both cores: the busier one within 62 - 25.7 % */
        {"the chain on, HRMNC AIR PAD (17.7 %: one here with the part's own, two there)", ENGI_HARMON, 1, 3, 74},
        {"the chain on, WSHAPE SOFT FOLD (7.3 %: four a core, all 8)", ENGI_WSHAPE, 0, 8, 74},
    };
    /* M-Vave-OP1 (2026-12-14): the two hall kernels on the second core (fx.c hall_job), 20 % of a half there before any
     * part (the unit: 310 us each a half): AIR PAD five, three on this core, two beside the halls (57.5 and 55.4 %); six
     * would be 73.1 % on one of them */
    static const row_t HALL2[] = {
        {"the halls on the second core (20 %), HRMNC AIR PAD (17.7 %: 3 + 2)", ENGI_HARMON, 1, 5, 0, 200},
    };
    uint32_t i;
    setvbuf(stdout, NULL, _IONBF, 0);
    for (i = 0; i < sizeof ROWS / sizeof ROWS[0]; i++)
        chord_row(&ROWS[i]);
    four_parts();
    voice_two = 1;
    for (i = 0; i < sizeof TWO / sizeof TWO[0]; i++)
        chord_row(&TWO[i]);
    voice_two = 0;
    for (i = 0; i < sizeof CHAIN / sizeof CHAIN[0]; i++)
        chord_row(&CHAIN[i]);
    voice_two = 1;
    for (i = 0; i < sizeof CHAIN2 / sizeof CHAIN2[0]; i++)
        chord_row(&CHAIN2[i]);
    for (i = 0; i < sizeof HALL2 / sizeof HALL2[0]; i++)
        chord_row(&HALL2[i]);
    voice_two = 0;
    printf(bad ? "voice budget: %d FAILED\n" : "voice budget: all passed\n", bad);
    return bad != 0;
}
