/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
/* FELUCCA user interface.
 * Flat: SURF cards and panels on the palette's background, no rules, one type family (Inter Tight, three sizes), tracks
 * named by their numbers 1..4 on a cushion (icons.c trk_icon). Four columns <-> KNOB 1..4. Rendering is lazy:
 * every element remembers what it last drew and is redrawn only on change. */
static int project_save(uint32_t slot);
static void panel_setup(void);
#if FELUCCA_DISK
static void usb_disk_run(void);                         /* M-Vave-OP1: MENU > USB DISK (usbdisk.c) */
#endif
static void project_load(uint32_t slot);
static void project_new(uint32_t slot);         /* (M-Vave-OP1: SAVE > PROJECT > NEW; slot 0..3, else none) */
static int project_used(uint32_t slot);
static uint32_t chain_prepare(void);
static int up_used(uint32_t k);              /* user presets: upreset.c */
static int up_load(uint32_t k);
static uint32_t up_count(void);
static uint32_t up_nth(uint32_t n);
static uint32_t up_rank(uint32_t slot);
static uint32_t up_engine(uint32_t k);
static void up_name(uint32_t k, char *b);
static void up_slot_label(char *b, uint32_t k);
static void up_ui(uint32_t op, uint32_t k);
static int up_has_pat(uint32_t k);               /* user presets that hold a pattern */
static uint32_t up_pat_count(void);
static uint32_t up_pat_nth(uint32_t n);
static uint32_t up_pat_rank(uint32_t slot);
static void up_pat_load(track_t *t, uint32_t k);
static void up_auto_name(char *b, uint32_t e, uint32_t k);   /* naming (ui_name.c) */
static void up_ui_named(uint32_t op, uint32_t k, const char *name, uint32_t cat);
static uint32_t up_cat(uint32_t k);
static int project_save_as(uint32_t slot, const char *name);
static int project_name(uint32_t slot, char *b);
static int project_info(uint32_t slot, char *b, uint16_t *len48, uint32_t *den, uint8_t *n);
static int project_rename(uint32_t slot, const char *name);
static int project_erase(uint32_t slot);
static void project_cur_name(char *b);
static uint32_t user_of(const track_t *t)    /* user preset slot its sound came from, UP_SLOTS = none */
{
    return t->user && up_used(t->user - 1u) ? t->user - 1u : UP_SLOTS;
}
static uint32_t up_gen;                      /* bumped on every user bank change (redraws) */
#include "favorites.c"
/* favorites.c fav_at: the engines from 14 on in the upper halves of ANALOG's, PHASE's, LOFI's rows */
_Static_assert(NENGINES <= 14u + sizeof FAV_HOST, "favorites.c: an engine from 14 on needs a row's upper half (FAV_HOST)");
_Static_assert(NELEM(ANALOG2_PRESETS) <= 128u && NELEM(VDRUM_PRESETS) <= 128u && NELEM(WSHAPE_PRESETS) <= 128u &&
               NELEM(HARMON_PRESETS) <= 128u && NELEM(PRTCL_PRESETS) <= 128u &&
               NELEM(WTABLE_PRESETS) <= 128u && NELEM(SWARM_PRESETS) <= 128u && NELEM(ACID_PRESETS) <= 128u &&
               /* (PHASE's row: retired, none of */
               NELEM(ANALOG_PRESETS) <= 128u && NELEM(LOFI_PRESETS) <= 128u && NELEM(WHEEL_PRESETS) <= 128u &&
               NELEM(GRAIN_PRESETS) <= 128u && NELEM(DRUM_PRESETS) <= 128u,   /* its own; LOFI's holds DBOX's, retired) */
               "favorites.c: an engine from 14 on and its host share a row of 256 presets");
#include "category.c"                   /* sound categories (Discussion #90): PRESETS > LIST */
/* MENU's two-valued settings (ui_menu.c MENU_FLAGS), a bit each in a byte no engine uses (as ui_layer.c layer_seen):
 * saved with the settings; 0 in older ones = every setting's default (append-only: a new setting takes a new bit,
 * its default is 0) */
#define ui_prefs (favorites.factory[15][30])
#define PREF_LATCH 1u                          /* MENU > FX LATCH ON (#40) */
#define PREF_ANIM_OFF 2u                       /* MENU > ANIM OFF (#46): values snap (no rolling digits, no glide) */
#define PREF_ACCEL 4u                          /* MENU > KNOB ACCEL ON (#52): fast turns of wide values x2..x8 */
#define PREF_USB_FIXED 8u                      /* MENU > USB LEVEL FIXED: USB audio at the full level, MASTER after */
#define PREF_BPM_LOCK 16u                      /* reserved: old BPM LOCK setting; no panel control or behavior */
#define PREF_LARGE 32u                         /* MENU > LARGE ON (#15, Discussion #80): big knob labels and values
                                                * (ui_draw.c large_kind); clear in every older setting = OFF */
#define PREF_SERIAL_OFF 64u                    /* MENU > USB SERIAL OFF (#67): no serial console, the device enumerates as
                                                * audio + MIDI only (usb.c usb_cdc_switch); clear in every older setting = ON */
#define PREF_RESTORE_OFF 128u                  /* MENU > RESTORE LAST OFF (1.2, Discussion #130): no autosave written, none
                                                * restored at power-on (project.c); clear in every older setting = ON */
#define fx_latch ui_prefs
/* MENU > AUDIO CLICK, CLICK LEVEL, COUNT-IN (1.1, Discussion #131; click.c, seq.c): two bits each in another byte no
 * engine uses, saved with the settings: bits 0-1 CLICK (OFF REC ON), 2-3 CLICK LEVEL (stored 0 MID, 1 LOW, 2 HIGH),
 * 4-5 COUNT-IN (OFF, 1 BAR, 2 BARS); 0 in older settings = OFF / MID / OFF, so nothing clicks or counts in that did
 * not; 3 (unknown) reads as 0 (settings_persist.c puts it back). Bit 6 (1.2): MENU > SCALE LEDS ON (Discussion #127,
 * ui_input.c scale_leds; 0 in older settings = OFF). Bit 7 (M-Vave-OP1): MENU > MIDI > CC OUT ON (midi_out.c; 0 in
 * older settings = OFF) */
#define ui_rec_prefs (favorites.factory[15][28])
#define PREF_REC 0xFF00u                       /* (menu_items.c MENU_FLAGS: a bit of ui_rec_prefs, << 8) */
#define PREF_SCALE_LEDS (0x40u << 8)
#define PREF_CC_OUT (0x80u << 8)
/* 1.2: three more two-valued MENU settings, bits of another byte no engine uses, saved with the settings; 0 in older
 * settings = today's behaviour (append-only, as ui_prefs): bit 0 DISPLAY > SCOPE MIX (Discussion #165, fx.c scope_mix),
 * bit 1 CONTROL > STEP PREVIEW ON (Discussion #169, ui_input.c step_preview), bit 2 CONTROL > CHORD ENTRY ADD (#155,
 * ui_input.c seq_entry). 1.5: bit 3 SYSTEM > HELP ON (Discussion #156, ui_help.c). M-Vave-OP1: bits 4, 5 SYNC OUT (below),
 * bit 6 CONTROL > SCENE CHANGE NEXT BAR (scene.c scene_due), bit 7 MIDI > CLOCK OUT OFF (midi_out.c; 0 in older
 * settings = ON) */
#define ui_prefs2 (favorites.factory[15][24])
#define PREF_X 0xFF0000u                       /* (menu_items.c MENU_FLAGS: a bit of ui_prefs2, << 16) */
#define PREF_SCOPE_MIX (0x01u << 16)
#define PREF_PREVIEW (0x02u << 16)
#define PREF_CHORD_ADD (0x04u << 16)
#define PREF_HELP (0x08u << 16)
#define PREF_SYNC_OUT (0x10u << 16)            /* M-Vave-OP1: bit 4, MENU > AUDIO > SYNC OUT PO (click.c po_sync) */
#define PREF_SYNC_INV (0x20u << 16)            /* .. bit 5, with it: PO INV (the pulses upside down) */
#define PREF_SCENE_BAR (0x40u << 16)           /* M-Vave-OP1: bit 6, a scene picked while playing switches at the next
                                                * bar (0: AT END, at the end of the scene playing) */
#define PREF_CLKOUT_OFF (0x80u << 16)          /* M-Vave-OP1: bit 7, no MIDI clock out (0: ON, the default) */
/* M-Vave-OP1: a fourth byte of MENU flags (ui_prefs2 is full), no engine uses it, saved with the settings; 0 in older
 * settings = the default (append-only, as ui_prefs): bit 1 SYSTEM > 2ND CORE OFF: one core; clear = ON, the default
 * since the second core ran stable on a unit: the second core from power-on (cpu2.c). Bit 0 was the first builds'
 * 2ND CORE ON (BETA) while OFF was the default: read by nothing now, kept as saved, never reused. So a record saved
 * before this change comes up ON whether or not it has bit 0 (its owner never chose OFF: they only had the default),
 * and only a record saved with the OFF bit (the user turned it off, or cpu2.c did) runs on one core. (Before ui_prefs3
 * the first builds kept the bit in ui_prefs2's bit 7, which is CLOCK OUT OFF now: such a unit comes up with MIDI clock
 * off.) It turns itself OFF when core 1 misreads or a start with it fails (cpu2.c c1_tell) */
#define ui_prefs3 (favorites.factory[15][25])
#define PREF_Y 0xFF000000u                     /* (menu_items.c MENU_FLAGS: a bit of ui_prefs3, << 24) */
#define PREF_CPU2_ON (0x01u << 24)             /* retired: the first builds' ON; no panel control or behaviour */
#define PREF_CPU2_OFF (0x02u << 24)            /* MENU > SYSTEM > 2ND CORE OFF (cpu2.c c1_set) */
/* 1.3 (Discussions #112, #134): MENU > DISPLAY > HOME, what the HOME page shows under its four cards: 0 SCOPE (the
 * oscilloscope, as before), 1 TRACKS (the four tracks as rows: ui_graph.c draw_home_tracks), 2 LEVELS (1.5, #134: the
 * rows of TRACKS, and KNOB 1..4 the LEVEL of T1..T4 in place of the engine's four: home_param). A byte of its own no
 * engine uses, saved with the settings; 0 in older settings = SCOPE; an unknown value (a later firmware's view) reads as
 * SCOPE and is kept as saved (1.3 / 1.4 read LEVELS so) */
#define ui_home_view (favorites.factory[15][26])
/* M-Vave-OP1: HOME is the tracks by default; the scope is MENU > DISPLAY > HOME SCOPE. The byte: 0 (Felucca's SCOPE,
 * the old default) and 1 TRACKS, 2 LEVELS, 3 SCOPE; anything else TRACKS. The menu steps TRACKS LEVELS SCOPE (HVM_*) */
enum { HV_OLD, HV_TRACKS, HV_LEVELS, HV_SCOPE, HV_COUNT };
enum { HVM_TRACKS, HVM_LEVELS, HVM_SCOPE, HVM_COUNT };
static int home_tracks(void) { return ui_home_view != HV_SCOPE; }
static int home_levels(void) { return 0; }        /* HV_LEVELS stays reserved; old settings load as TRACKS */
enum { RP_CLICK, RP_LEVEL, RP_COUNTIN };
static uint32_t rp_get(uint32_t f)                     /* a field as the MENU steps it: 0..2 */
{
    uint32_t v = (ui_rec_prefs >> (2u * f)) & 3u;
    v = v == 3u ? 0u : v;
    return f == RP_LEVEL ? (v == 0u ? 1u : v == 1u ? 0u : 2u) : v;   /* (LEVEL: LOW MID HIGH, MID stored as 0) */
}
static void rp_apply(void)                             /* the settings into click.c / seq.c (every frame: ui_input) */
{
    click_mode = (uint8_t)rp_get(RP_CLICK);
    click_lvl = (uint8_t)rp_get(RP_LEVEL);
    cin_bars = (uint8_t)rp_get(RP_COUNTIN);
    po_sync = !(ui_prefs2 & (PREF_SYNC_OUT >> 16)) ? 0u : (ui_prefs2 & (PREF_SYNC_INV >> 16)) ? 2u : 1u;   /* (M-Vave-OP1:
                                                     * SYNC OUT OFF / PO / PO INV, click.c) */
    scn_bar = (ui_prefs2 & (PREF_SCENE_BAR >> 16)) != 0u;   /* (M-Vave-OP1: SCENE CHANGE NEXT BAR, scene.c scene_due) */
    clk_out_off = (ui_prefs2 & (PREF_CLKOUT_OFF >> 16)) != 0u;   /* (M-Vave-OP1: MIDI > CLOCK OUT, CC OUT: midi_out.c) */
    cc_out_on = (ui_rec_prefs & (PREF_CC_OUT >> 8)) != 0u;
}
static void rp_put(uint32_t f, uint32_t v)
{
    uint32_t st = f == RP_LEVEL ? (v == 1u ? 0u : v == 0u ? 1u : 2u) : v % 3u;
    ui_rec_prefs = (uint8_t)((ui_rec_prefs & ~(3u << (2u * f))) | st << (2u * f));
    rp_apply();
}
/* MENU > STYLE (ui_menu.c): ST_FLAT ST_LINE (gfx.c) in another byte no engine uses, saved with the settings;
 * 0 in older ones = FLAT; 2, the retired PIXEL (1.0.1), reads as LINE; anything else unknown as FLAT (settings_persist.c). gfx.c draws from its copy, ux.style
 * (ui_draw.c style_apply) */
#define ui_style (favorites.factory[15][29])
static void draw_gaps(uint32_t y, uint32_t h);        /* (ui_draw.c) */

static uint8_t sync_reload;                  /* engine / preset / project / user preset loaded: editor RELOAD push */

#define ACC T_THEME                /* values, curves */
#define VAL(c) ((c) == ui.hot_col && ui.hot_t ? T_ACCENT : T_THEME)   /* the knob just turned: accent */
#define RATIO(d, v) ((d)->max > (d)->min ? ((int32_t)(v) - (d)->min) * 1000 / ((d)->max - (d)->min) : -1)
/* layout: header 0..24, four cards 28..72 (57 px at x 3 + 59 c), the panel 76..218 (a SURF area; the graphs live
 * in it), footer 222..240 (one line: the engine, the sound, the page); BG between them. M-Vave-OP1 (the Alt 2
 * design): a page whose footer needs a row of key hints above that line (an action page's OCT+ / OCT-, the drum
 * grid's PAGE and STEPS: foot_tall, ui_draw.c), the layers and NAME keep Felucca's: the panel 76..198, the footer
 * 202..240 in two rows (H_GRAPH, Y_FOOT, H_FOOT); graph_h() and foot_y() say which */
#define Y_HEAD 0
#define H_HEAD 24
#define Y_LABEL 28                    /* the cards */
#define Y_SEP_END 72
#define CARD_W 57
#define CARD_H 44
#define CARD_X(c) (3 + 59 * (int32_t)(c))
#define Y_GRAPH 76                    /* the panel */
#define H_GRAPH 122                   /* .. above a footer of two rows */
#define Y_FOOT 202
#define H_FOOT 38
#define H_GRAPH_S 142                 /* .. above a footer of one line */
#define Y_FOOT_S 222
#define H_FOOT_S 18
/* MENU > LARGE (large_kind below): on the value pages the cards are tall (28..132) and the panel a strip
 * (136..218, or 136..198 above two rows); elsewhere (lists, rolls, layers) the layout above, its card labels in M */
#define LG_CARD_H 104
#define LG_Y_GRAPH 136
#define LG_H_GRAPH 62
#define LG_H_GRAPH_S 82

static struct {
    uint8_t home;
    uint8_t page;                /* index into PAGES */
    uint8_t fam_last[FAM_COUNT]; /* last page used per family */
    uint8_t bank;                /* SEQ: 16-step bank (follows the cursor) */
    uint8_t cursor;              /* SEQ: step being edited (STEP page KNOB 1 moves it) */
    uint8_t entry_open;          /* SEQ: keys held since the first press of this entry */
    uint8_t lane;                /* SEQ > STEP on a DRUM track (the grid): the lane the keys and KNOB 3 / 4 edit */
    uint8_t plk_src;             /* parameter locks (ui_input.c lock_*): the sound page whose KNOB 1..4 a step held
                                  * locks, PAGES index + 1; 0 = HOME's four */
    uint8_t plk_lane, plk_trk;   /* .. the grid: the lane and the track of the hits plk_rm takes away */
    stepset_t plk_rm, plk_acc;   /* .. the grid's step keys pressed on a hit (bit = step): it goes when the key is let
                                  * go, unless the key was held for a lock (its accent: plk_acc) */
    uint8_t hot_col, hot_t;      /* column whose knob was just turned (drawn white) */
    uint8_t menu;                /* 0 off, 1 list, 2 about + credits, 3 info (1.2) (HOME held) */
    uint8_t menu_sel;            /* MENU: the row (menu_items.c MI_*; its tab MI_TAB), kept while the device runs */
    uint8_t menu_row[5];         /* MENU: the row last picked in each tab, from its first (ALGORITHM comes back to it) */
    uint16_t menu_scroll;        /* continuous ABOUT + CREDITS position, pixels */
    uint32_t menu_sig, home_t0;  /* HOME press time (btn_hold) */
    uint8_t force;               /* full redraw pending */
    uint8_t msg_t;               /* transient message frames */
    uint8_t help_t;              /* 1.5, MENU > HELP ON: frames the page's hint stays in the footer (ui_help.c) */
    uint8_t bpm_t;               /* frames the BPM stays highlighted after a SELECT turn */
    uint8_t act;                 /* action pages: the column whose action OCT+ does, + 1; 0 = none (act_col) */
    uint32_t rec_t0;             /* REC press time: a tap arms (btn_hold, no hold: held, REC opens its layer) */
    uint32_t save_t0;           /* SAVE press time (btn_hold: held = UNDO) */
    uint8_t confirm;             /* the OCT- / OCT+ dialog: CF_*, 0 = none */
    uint8_t confirm_trk;         /* the track it clears, the slot it overwrites */
    uint8_t uslot;               /* SAVE > USER: the selected user preset slot */
    uint8_t ppick;               /* SAVE > PHRASES: the pattern picked (pat_count list index) */
    uint8_t song_row;            /* SONG: the section selected, count selects + ADD */
    uint8_t ssg_row;             /* M-Vave-OP1, SEQ held > SONG: the cell selected, ssong.count selects + ADD */
    uint8_t seq_lv;              /* .. SEQ held: 0 SCENES, 1 SONG (SELECT turns them; kept between holds) */
    uint8_t song_trk;            /* SONG: the lane (track) selected, 0..NTRK-1 */
    uint8_t fxt_sel, fxt_cur;    /* FX TRACKS (M-Vave-OP1, fxtrack.c): the lane selected (FX1, FX2), its step KNOB 3 sets */
    uint8_t song_rec, song_new;  /* SONG (M-Vave-OP1): REC types a chain with A..D (on); the next key starts a new one */
    uint16_t ev_row;             /* SEQ > AUTOMATION (ui_events.c ev_*): the row selected (0 PLAY / CLEAR, 1 QUANTIZE, the
                                  * last + ADD; 1.2: up to EV_ROWS, past 255) */
    uint8_t ev_step, ev_id;      /* .. + ADD: the step and the parameter (or EV_CHANCE, EV_RATCH, EV_NUDGE, EV_VEL) it
                                  * adds on */
    uint16_t ev_keep;            /* .. the CHANCE / RATCH / NUDGE row being edited (its EVC code, 0 none): listed at its default */
    uint8_t ev_vel;              /* .. 1.5: the VEL rows shown (+ ADD VEL's SHOW / HIDE; off when the page is entered) */
    uint8_t uboot;               /* main.c: seconds left before UPDATE MODE (OCT- + OCT+ held), 0 = none */
    uint32_t ly_t0;              /* the layer button's press time | 1, LY_* bits (ui_layer.c layer_gesture) */
    uint8_t ly;                  /* the layer whose button is down (LAYER_*), 0 = none */
    uint8_t layer;               /* the layer whose map is shown (LAYER_*), 0 = none */
    uint8_t lock;                /* #83: the layer locked open by a double tap (LAYER_*), 0 = none (ui_layer.c) */
    uint16_t pg_down;            /* page buttons down (panel ids) that act when let go */
    uint32_t layer_sig;          /* drawn-state cache of the map */
    char msg[24];
    char msg2[24];               /* a second message, shown when the first is over */
    uint32_t enc_t[NE];
    /* drawn-state cache */
    char col[4][32];
    uint32_t graph_sig, head_sig, foot_sig, frame;
    /* rolling digits (ui_draw.c roll_*): the four card values and the header BPM */
    struct {
        char from[7];            /* the value rolling out; "" = idle */
        uint8_t t0;              /* (ui.frame) of the value's last change */
        int8_t dir;              /* +1: it went up (the old digit leaves upward), -1: down */
        uint8_t sig;             /* a card: what its value is of (label, unit, track, engine, palette) */
    } roll[5];
    int16_t roll_bpm;            /* the BPM last drawn */
    struct {                     /* MIDI LEARN (midi_learn.c; here, not loose globals: the audio ISR's data keeps its
                                  * layout and its cost, tests/target_budget.py) */
        uint8_t on;              /* MIDI LEARN is on */
        uint8_t pick, trk, id;   /* a parameter picked (1): its track and P_* id */
        volatile uint8_t io[2];  /* midi_control.c ml_arm, ml_heard */
    } ml;
    volatile uint8_t mpc[NTRK];  /* MIDI Program Change per track, 0x80 | program, 0 none (midi_control.c mpc_io: here
                                  * for the same reason as ml.io; midi_pc_poll) */
} ui;

enum { CF_NONE, CF_CLEAR_SEQ, CF_CLEAR_TRK, CF_OVR_PROJ, CF_OVR_USER, CF_LOAD_PAT,
       CF_DEL_ROW, CF_CLEAR_SONG, CF_INIT_SOUND, CF_CLEAR_MOTION, CF_ERASE_USER,
       CF_FXT_LANE, CF_FXT_ALL, CF_NEW_PROJ, CF_LOAD_PROJ, CF_ERASE_PROJ, CF_LOAD_USER,
       CF_CLEAR_SSONG };   /* ui.confirm: TOOLS' clears;
                                   * SAVE over a used slot; a pattern over the user's steps;
                                   * USER ERASE; FX TRACKS 2's CLEAR (a lane, both); PROJECT's NEW;
                                   * M-Vave-OP1: SEQ held > SONG's F#3 CLEAR (the scene song) */

/* MENU > DISPLAY > SCREEN OFF (1.1.5): after a while with no input on the panel the screen goes dark (the backlight
 * stays on: lcd.c lcd_power)
 * (a picture held for hours can stay faintly on the panel); the sound, the sequencer, MIDI and USB go on, the LEDs
 * stay as they are. NEVER (the default since 1.1.5.1), 5, 15, 30, 60 minutes, kept in a byte no engine uses, saved
 * with the settings (SCR_CODE). 1.1.5 stored value ^ 3, 0 (its default and every older setting) being 30 MIN; 1.1.5.1
 * reads that 0 as NEVER (the new default: the panel went dark for good on 1.1.5, see lcd.c lcd_power) and keeps the
 * other codes, 30 MIN now 4. Unknown codes read as NEVER.
 * Input is the panel's only: a button or key held or pressed, a knob turned (not MIDI, the editor or MASTER, an
 * analogue pot). The press, key or turn that wakes it is swallowed: no note (seq.c kb_asleep), no button, no
 * value, until everything is let go and the knobs rest for SCR_EAT_MS. A dialog, the count-in and the UPDATE MODE
 * countdown keep it on (and wake it); the crash screen, UPDATE and UBOOT wake it at once (lcd_wake_now).
 * Off: lcd_power(0) (DISPOFF, SLPIN) and nothing is drawn. Waking, a frame at a time (never a wait in
 * the loop): 120 ms after the SLPIN, SLPOUT (lcd_power(1)); 120 ms after that one frame redraws everything
 * (ui.force), then DISPON (lcd_power(2)) */
#define ui_scr (favorites.factory[15][27])
/* MENU > ANIM IDLE (1.2, Discussion #135; menu_items.c, ui_input.c idle_leds): bit 0, the LEDs' idle animation, in a
 * byte no engine uses, kept with the settings; 0 in every older setting = off. The other bits: 0 (room for a delay) */
#define ui_idle (favorites.factory[15][10])
#define SCR_DEF 0u                                     /* NEVER (1.1.5.1; 1.1.5: 30 MIN) */
static const uint8_t SCR_CODE[5] = {0, 2, 1, 4, 7};    /* the stored byte of NEVER 5 15 30 60 MIN (1.1.5: 3 2 1 0 7) */
static const uint8_t SCR_DEC[8] = {0, 2, 1, 0, 3, 0, 0, 4};   /* .. and back (3: 1.1.5's NEVER; 5, 6 unknown) */
#define SCR_EAT_MS 300u
static const uint8_t SCR_MIN[5] = {0, 5, 15, 30, 60};  /* NEVER, minutes */
enum { SCR_ON, SCR_OFF, SCR_WAKE, SCR_SLPOUT, SCR_SHOW };
static struct {
    uint8_t st;                  /* SCR_*: SCR_WAKE asked, SCR_SLPOUT sent, SCR_SHOW the frame that redraws */
    uint8_t eat;                 /* the wake gesture: panel input swallowed (ui_input) */
    uint32_t idle;               /* fm1_ms of the last panel input (or blocker) */
    uint32_t t;                  /* fm1_ms of the last panel command (SLPIN, SLPOUT) */
    uint32_t eat_t;              /* fm1_ms of the last swallowed knob detent */
} scrn;
static uint32_t scr_get(void)                          /* the MENU's value: 0 NEVER .. 4 60 MIN */
{
    return ui_scr < NELEM(SCR_DEC) ? SCR_DEC[ui_scr] : SCR_DEF;
}
static void scr_put(uint32_t v)                        /* (the time counts from the change: the editor's too) */
{
    ui_scr = SCR_CODE[v < NELEM(SCR_MIN) ? v : SCR_DEF];
    scrn.idle = fm1_ms;
}
static void scr_wake(void)
{
    if (scrn.st == SCR_OFF)
        scrn.st = SCR_WAKE;
    scrn.eat = 1;
}
static void scr_wake_now(void)                         /* main.c: the crash screen, UPDATE, UBOOT */
{
    if (scrn.st != SCR_ON)
        lcd_wake_now();
    scrn.st = SCR_ON;
    scrn.idle = fm1_ms;
}
/* ui_input, every pass: 1 = the pass is swallowed (the screen dark or waking, or the wake gesture going on) */
static int scr_input(uint32_t pressed, uint32_t notes)
{
    uint32_t held = fm1_in.buttons | fm1_in.notes, k;
    int32_t moved = 0;
    if (pressed | notes | held | panel_moved)
        scrn.idle = fm1_ms;
    panel_moved = 0;
    if (scrn.st == SCR_ON && !scrn.eat)
        return 0;
    for (k = 0; k < NE; k++)                           /* (every knob's turns go) */
        moved |= panel_enc(k);
    panel_moved = 0;
    if (moved)
        scrn.eat_t = scrn.idle = fm1_ms;
    if (pressed | notes | held | (uint32_t)moved)
        scr_wake();
    if (scrn.st != SCR_ON || held || (int32_t)(fm1_ms - scrn.eat_t) < (int32_t)SCR_EAT_MS)
        return 1;
    scrn.eat = 0;                                       /* all let go, the knobs at rest: input again */
    kb_asleep = 0;
    return 0;
}
/* ui_draw, every frame: 1 = draw it */
static int scr_frame(void)
{
    uint32_t lim = SCR_MIN[scr_get()] * 60000u;
    if (ui.confirm || ui.uboot || seq_counting()) {    /* (never dark under these) */
        scrn.idle = fm1_ms;
        if (scrn.st == SCR_OFF)
            scr_wake();
    }
    switch (scrn.st) {
    case SCR_ON:
        if (!lim || (int32_t)(fm1_ms - scrn.idle) < (int32_t)lim)   /* (signed: robust to a wrap) */
            return 1;
        lcd_power(0);
        scrn.st = SCR_OFF;
        scrn.t = fm1_ms;
        scrn.eat = 1;
        kb_asleep = 1;
        break;
    case SCR_WAKE:
        if (fm1_ms - scrn.t >= 120u) {
            lcd_power(1);
            scrn.st = SCR_SLPOUT;
            scrn.t = fm1_ms;
        }
        break;
    case SCR_SLPOUT:
        if (fm1_ms - scrn.t >= 120u) {
            scrn.st = SCR_SHOW;
            ui.force = 1;
            return 1;
        }
        break;
    case SCR_SHOW:
        return 1;
    }
    ui.msg_t = 0;                                      /* (dark: what would have shown is over; a clean page back) */
    ui.msg2[0] = 0;
    ui.hot_t = ui.bpm_t = 0;
    return 0;
}
static void scr_shown(void)                            /* after the frame: the redrawn page on */
{
    if (scrn.st != SCR_SHOW)
        return;
    lcd_power(2);
    scrn.st = SCR_ON;
    scrn.idle = fm1_ms;
}

static const page_t *page_over;   /* a quick layer's own four knobs (ui_layer.c), while it edits or draws them */
static const page_t *cur_page(void) { return page_over ? page_over : &PAGES[ui.page]; }

/* MENU > LARGE (#15, Discussion #80: what KNOB 1..4 do, in bigger type). Per page type:
 *   LK_TALL  HOME and the value pages (EDIT ENV LFO MOD FX SLICER SCL CHORD ARP VOICE, MIXER, CLOCK,
 *            TOOLS): tall cards (a K1..K4 keycap, the icon, the label in M, the value in L,
 *            in M or S when L is too wide or lacks a glyph, the unit under it, the gauge), the panel a strip: HOME's
 *            scope, ENV's ADSR, LFO's wave, MIXER's four tracks (name, state, meter) small; the
 *            page's title and number in L on the others (their charts cannot be read that small);
 *   LK_LABEL the list and graph pages (PRESETS, USER, PROJECT, PHRASES, PATTERN, the piano roll and the drum grid,
 *            AUTOMATION), HOME with MENU > HOME TRACKS (1.3) and the quick layers' maps: the layout as it
 *            is, the card labels in M;
 *   LK_OFF   LARGE off; the menu (its own LARGE: ui_menu.c), the dialogs and NAME keep their own layout in every case. */
enum { LK_OFF, LK_LABEL, LK_TALL };
/* M-Vave-OP1: FX's cards drawn as effect pedals (ui_graph.c graph_pedal), the knobs on the pedal in place of the
 * cards: the pedal from the cards' top to the footer, its top (the knobs) drawn by draw_columns, the rest by draw_graph */
static int fx_pedal(void)
{
    static const char *const C[8] = {"MIX", "MIX 2", "DRIVE", "CHORUS", "DELAY", "REVERB", "SHIMMER", "SLICER"};
    uint32_t k;
    if (ui.home || ui.layer || ui.menu || cur_page()->fam != FAM_FX)
        return 0;
    for (k = 0; k < 8u; k++)
        if (str_eq(cur_page()->title, C[k]))
            return 1;
    return 0;
}
static uint32_t large_kind(void)
{
    uint32_t g;
    if (!(ui_prefs & PREF_LARGE) || fx_pedal())
        return LK_OFF;
    if (ui.layer)
        return LK_LABEL;
    if (ui.home)                                        /* (HOME > TRACKS: its rows need the panel, the cards as on */
        return home_tracks() ? LK_LABEL : LK_TALL;      /* a list page; the rows' names in M: draw_home_tracks) */
    g = cur_page()->graph;
    return g == GR_ROLL ||
           g == GR_FX1 || g == GR_CLOUD || (page_ops(cur_page())->flags & PG_LIST) ? LK_LABEL
                                                                                                          : LK_TALL;
}
/* the geometry of the page shown: the cards' height, the panel's top and height */
static uint32_t card_h(void) { return large_kind() == LK_TALL ? LG_CARD_H : CARD_H; }
static uint32_t graph_y(void) { return large_kind() == LK_TALL ? LG_Y_GRAPH : Y_GRAPH; }
static int foot_tall(void);                             /* (ui_draw.c) */
static uint32_t graph_h(void)
{
    uint32_t t = (uint32_t)foot_tall();
    return large_kind() == LK_TALL ? (t ? LG_H_GRAPH : LG_H_GRAPH_S) : t ? H_GRAPH : H_GRAPH_S;
}
static uint32_t foot_y(void) { return foot_tall() ? Y_FOOT : Y_FOOT_S; }
static int large_face_has(const char *s)                /* every glyph of s in the sparse L face */
{
    for (; *s; s++)
        if (glyph_at(&AF_L, fold(&AF_L, (uint8_t)*s)) < 0)
            return 0;
    return 1;
}
static int32_t ink_w(const aafont_t *f, const char *s)
{
    int32_t b[4];
    text_ink(f, s, b);
    return b[2] > b[0] ? b[2] - b[0] : 0;
}

/* the quick layers (ui_layer.c): a button held, the keys and KNOB 1..4 are its shortcuts, its map over the page */
enum { LAYER_NONE, LAYER_FX, LAYER_GLO, LAYER_SCL, LAYER_EDIT, LAYER_SEQ, LAYER_REC, LAYER_N };
static void draw_layer(void);
static const char *layer_head(void);
static int layer_locked(void);
static uint32_t layer_leds(uint32_t *br);
static uint32_t layer_btn(void);

/* FM operator pages belong to DIGITAL; they never appear on other instruments (without FELUCCA_FM4: never). LANES / LANES 2 a DRUM track's (its lane levels); FILTER an ANALOG track's; OPERATOR, OP ENV, OPERATOR 2 an FM6
 * track's (its patch's operators, ui_fm6op.c) */
static int page_visible(uint32_t i)
{
    if (PAGES[i].graph == GR_CLOUD || (PAGES[i].scope == SC_GLOBAL && PAGES[i].id[0] == G_DTIME))
        return 0;                                     /* M-Vave-OP1: FX's nine pages (params.c); these on their own */
    if (PAGES[i].scope == SC_TRACK && PAGES[i].id[0] >= P_LN0 && PAGES[i].id[0] <= P_LN7)
        return TSEL->eng_req % NENGINES == ENGI_DRUM;
    if (PAGES[i].id[0] == P_A2_CUT2 && PAGES[i].graph == GR_NONE)   /* WAVE 2: ANALOG2's (eng_analog2.c) */
        return ENGINES[TSEL->eng_req % NENGINES] == &ENG_ANALOG2;
    if (PAGES[i].id[0] == P_FTYPE)                    /* FILTER (1.5, #104): ANALOG's */
        return ENGINES[TSEL->eng_req % NENGINES] == &ENG_ANALOG;
    if (PAGES[i].graph == GR_DLANE)                   /* SOUNDS: DRUM's (M-Vave-OP1) */
        return TSEL->eng_req % NENGINES == ENGI_DRUM;
    if (PAGES[i].graph >= GR_VDL && PAGES[i].graph <= GR_VDP2)   /* (M-Vave-OP1) VDRUM's part pages (ui_vdrum.c) */
        return TSEL->eng_req % NENGINES == ENGI_VDRUM;
    if (PAGES[i].graph >= GR_FMOP && PAGES[i].graph <= GR_FMENV)
        return TSEL->eng_req % NENGINES == ENGI_FM6;
    return !(PAGES[i].fam == FAM_EDIT && PAGES[i].id[0] >= P_FM1_ATK &&
             PAGES[i].id[0] <= P_FM4_LEVEL) || (FELUCCA_FM4 && TSEL->eng_req % NENGINES == ENGI_DIGITAL);
}

static uint32_t page_first(uint32_t fam)
{
    uint32_t i;
    for (i = 0; i < NPAGES; i++)
        if (PAGES[i].fam == fam)
            return i;
    return 0;
}

/* transient message in the top bar, right of the transport and the BPM: a + b */
static void ui_say(const char *a, const char *b)
{
    uint32_t n;
    str_cpy(ui.msg, a, sizeof ui.msg);
    n = str_len(ui.msg);
    str_cpy(ui.msg + n, b, sizeof ui.msg - n);
    ui.msg_t = 40;
    ui.msg2[0] = 0;
}

static void ui_message(const char *s) { ui_say(s, ""); }
/* a message led by an icon: its first byte (ui_draw.c draw_head draws the icon, then the words) */
#define MSG_NOFILE "\x01"                      /* the no-file icon (ICON_X_NOFILE) */
/* a missing sample (ui_input.c sample_notice): NO SAMPLE (SAMPLE NOT FOUND is 4 px too wide for the header's 130 px
 * after the icon) */
#define MSG_NO_SAMPLE MSG_NOFILE "NO SAMPLE"

static int chain_busy(void) { return chain.running || chain.armed; }
/* Main loop only, with interrupts enabled. PLAY may be consumed between reads;
 * take one coherent snapshot before a flash operation or song preparation. */
static int transport_busy(void)
{
    int busy;
    fm1_irq_off();
    busy = song.playing || chain_busy() || transport_req == 1u || seq_counting();   /* (a count-in: as playing) */
    fm1_irq_on();
    return busy;
}
/* M-Vave-OP1: the song playing takes chain_config as edited (CHN_EDIT) or as a new chain (CHN_NEW) where its section ends
 * (song_chain.c chain_next_row); stopped there is nothing to hand over (PLAY copies it). A new chain waiting stays one */
static void chain_live(uint32_t kind)
{
    if (!chain_busy() || !chain_valid(&chain_config))
        return;
    fm1_irq_off();                               /* (the ISR never sees half a chain) */
    if (chain.req > kind)
        kind = chain.req;
    chain_next = chain_config;
    chain.req = (uint8_t)kind;
    fm1_irq_on();
}
static void chain_play_ui(void)
{
    uint32_t rc = chain_prepare();
    if (!rc) {
        ui.force = 1;
    } else if (rc >= 3u) {
        char b[8] = "A EMPTY";
        b[0] = (char)('A' + rc - 3u);
        ui_say("PATTERN ", b);
    } else {
        ui_message(rc == 1u ? "ADD A SECTION" : "STOP FIRST");
    }
}


/* parameter locks: a page whose KNOB 1..4 can lock (a track's sound: one of its parameters can be motion; not MOD's
 * slots), the parameter KNOB k locks (ui.plk_src's page, HOME's four), 0xFF = none */
static int lock_page_ok(uint32_t i)
{
    uint32_t k;
    if (i >= NPAGES || (PAGES[i].scope != SC_TRACK && PAGES[i].scope != SC_ENGINE) || PAGES[i].graph == GR_MOD)
        return 0;
    for (k = 0; k < 4u; k++)
        if (PAGES[i].id[k] != 0xFFu && motion_param(PAGES[i].id[k]))
            return 1;
    return 0;
}
static uint32_t lock_id(uint32_t k)
{
    uint32_t id = ui.plk_src && lock_page_ok(ui.plk_src - 1u) ? PAGES[ui.plk_src - 1u].id[k & 3u]
                                                               : ENGINES[TSEL->eng_req % NENGINES]->knob[k & 3u];
    return id < P_COUNT && motion_param(id) ? id : 0xFFu;
}

/* 1.5 (Discussion #156): MENU > HELP ON: a page entered (here, go_home) shows its hint in the footer for ~2 s
 * (ui_help.c, ui_draw.c draw_foot) */
#define HELP_FRAMES 120u                       /* (~2 s at the UI's ~60 frames a second) */
static int help_on(void) { return (ui_prefs2 & (PREF_HELP >> 16)) != 0u; }
static void help_start(void) { ui.help_t = (uint8_t)(help_on() ? HELP_FRAMES : 0u); }
static void page_entered(void)
{
    const page_t *pg = cur_page();
    if (!ui.home && page_ops(pg)->enter)         /* (M-Vave-OP1: AUTOMATION, + ADD on the SEQ cursor's step) */
        page_ops(pg)->enter();
    if (!ui.home && lock_page_ok(ui.page))
        ui.plk_src = (uint8_t)(ui.page + 1u);
    song.seq_mode = !ui.home && pg->fam == FAM_SEQ && !(page_ops(pg)->flags & PG_CHAIN_KEYS);   /* (M-Vave-OP1: SEQ >
                                                  * PATTERN, the song of slots, has no step cursor: the footer's step
                                                  * markers show the playhead there, as on GLO > SONG before) */
    ui.entry_open = 0;
    ui.hot_t = 0;                                /* clear the previous page's emphasis */
    ui.act = 0u;     /* the save screen is ready for OCT+ */
    ui.song_rec = 0;                             /* (SONG's chain typing ends with the page) */
    help_start();
    ui.force = 1;
}

static int step_on(const step_t *st) { return st->time == ST_NOTE && (st->n || st->hit); }
/* 1.5.1 (#199): a step whose CHANCE, RATCH or NUDGE is off its default: marked on the roll and the grid (ui_graph.c).
 * Not VEL: every recorded step has one */
static int step_detailed(const step_t *st)
{
    return step_chance(st) < 100u || step_ratchet(st) > 1u || step_nudge(st) != 0;
}

static void step_clear(step_t *st)
{
    st->n = 0;
    st->time = ST_REST;
    st->flags = 0;
    st->vel = 0;
    st->hit = st->acc = 0;
    st->probability = 0;
}

/* LEN (1.5, Discussions #178, #173): a NOTE step's length on the piano roll is the step and the TIE steps after it
 * (inside LEN, no wrap); SEQ > STEP's KNOB 3 on a note sets it (ui_input.c step_edit). Longer: the steps after it
 * become clean TIEs (a REST or an empty step; it stops at the next step holding notes or hits, a REST's kept ones too,
 * which stays, and at LEN);
 * shorter: its last TIEs become RESTs (step_clear). The steps' locks stay. Returns the length it got */
static uint32_t note_len(const track_t *t, uint32_t i)
{
    uint32_t len = (uint32_t)clamp(t->p[P_SLEN], 1, NSTEP), n = 1;
    while (i + n < len && t->step[i + n].time == ST_TIE)
        n++;
    return n;
}
static uint32_t note_set_len(track_t *t, uint32_t i, uint32_t want)
{
    uint32_t len = (uint32_t)clamp(t->p[P_SLEN], 1, NSTEP), n = note_len(t, i);
    for (; n > want && n > 1u; n--)
        step_clear(&t->step[i + n - 1u]);
    for (; n < want && i + n < len && !t->step[i + n].n && !t->step[i + n].hit; n++) {
        step_clear(&t->step[i + n]);
        t->step[i + n].time = ST_TIE;
    }
    return n;
}

/* ------------------------------------------------------- the DRUM grid --- */
/* SEQ > STEP on a DRUM track is the grid: 8 lanes x the 16 steps of a page. The white keys are the
 * steps of the page shown (a tap toggles the selected lane there), black keys 1..8 select the lane (and play
 * it), black key 9 held is ACC (white keys toggle accents, their LEDs show them), black keys 10 / 11 the page
 * down / up. KNOB 1 STEP, 2 LANE, 3 HIT, 4 ACC edit the cursor step. A sound load never converts the
 * steps: the grid shows a step's notes on their lanes (kitlane.c step_lanes) and an edit makes the lane its
 * own (grid_own). Live recording on a DRUM track writes hits (seq.c rec_note). M-Vave-OP1: a VDRUM track's grid too
 * (its six parts: black keys 1..6): kitlane.c */
static int grid_on(void) { return !ui.home && !ui.menu && !ui.confirm && cur_page()->graph == GR_ROLL && kit_track(TSEL); }
/* SEQ > DETAIL (1.5.1, Discussion #199; params.c, between STEP and AUTOMATION): a step page as STEP (the cursor, the
 * roll's keys, the grid's lane and page keys), its knobs the cursor step's CHANCE RATCH NUDGE VEL (ui_input.c sd_turn),
 * its panel their lanes (ui_graph.c graph_detail). No state of its own: the page is what says so */
static int detail_on(void)
{
    return !ui.home && !ui.menu && !ui.confirm && cur_page()->scope == SC_STEP && str_eq(cur_page()->title, "DETAIL");
}
/* SEQ > PATTERN (1.2 up to now: GLO > SONG): the white keys A B C D (A3 B3 C4 D4, white places 2..5: seq.c song_key)
 * set the selected cell's slot; they do not sound there, the other keys play as anywhere (seq.c keyboard_block:
 * song.grid 3) */
static int song_keys_on(void)
{
    return !ui.home && !ui.menu && !ui.confirm && !ui.layer && (page_ops(cur_page())->flags & PG_CHAIN_KEYS);   /* (SONG) */
}
/* M-Vave-OP1, GLO > KEY shown: the keys are roots (key.c), silent (seq.c keyboard_block: song.grid 4) */
static int key_keys_on(void)
{
    return !ui.home && !ui.menu && !ui.confirm && !ui.layer && (page_ops(cur_page())->flags & PG_ROOT_KEYS);   /* (KEY) */
}
/* M-Vave-OP1, SAVE > PROJECT: the keys pick the project (F3 G3 A3 B3: A..D), F#5 is NEW; OCT+ saves, OCT- loads */
#define SLOT_KEY_NEW 25u                          /* F#5, the highest black key */
static int slots_keys_on(void)
{
    return !ui.home && !ui.menu && !ui.confirm && !ui.layer && (page_ops(cur_page())->flags & PG_SLOTS);   /* (PROJECT, USER) */
}
/* the slot page shown keeps user presets (USER), else the projects (PROJECT) */
static int slots_user(void) { return (page_ops(cur_page())->flags & PG_USER_SLOTS) != 0u; }
/* FX > FX TRACKS or FX TRACKS 2 shown (fxtrack.c): REC arms the selected lane, its LED says so */
static int fxt_page(void) { return !ui.home && (page_ops(cur_page())->flags & PG_LANE_REC); }
/* .. the 16 steps shown follow the selected lane's play head: playing, STEP and EFFECT not just turned (ui_graph.c) */
static int fxt_follow(void) { return song.playing && !(ui.hot_t && (ui.hot_col == 1u || ui.hot_col == 2u)); }
/* the FX layer's effects (perform.c PF_*): their names (the messages, FX TRACKS' EFFECT; NONE: PF_N) and the map's cells'
 * (FX TRACKS' bars; M-Vave-OP1: here from ui_layer.c, the pages draw them too) */
static const char *const PF_NAME[PF_NFX + 1] = {"REPEAT 1/8", "REPEAT 1/16", "REPEAT 1/32", "REVERSE", "LPF", "HPF",
    "TAPE STOP", "FREEZE", "OCT UP", "OCT DN", "FLANGER", "PHASER", "REV THROW", "ECHO THROW", "CLOUD FREEZE",
    "DUCK", "STEREO", "PITCH 5TH UP", "PITCH 4TH DN", "RAMP UP", "GLITCH", "NONE"};   /* (E2: DUCK .. GLITCH) */
static const char *const PF_CELL[PF_NFX] = {"1/8", "1/16", "1/32", "REV", "LPF", "HPF", "STOP", "FRZ", "OCT+", "OCT-",
    "FLNG", "PHSR", "VERB", "ECHO", "CFRZ", "DUCK", "STER", "5TH+", "4TH-", "RAMP", "GLCH"};

/* black key place p (seq.c key_place) held, 0 = not */
static int black_held(uint32_t p)
{
    uint32_t k;
    for (k = 0; k < 27u; k++)
        if (key_black(k) && key_place(k) == p)
            return (int)(((fm1_in.notes & ~kb_layer) >> k) & 1u);
    return 0;
}

/* lane l of step s (engine e's kit) from now on is its hit alone: the step's lane notes become hits (nothing sounds
 * different), a note of another pitch on the lane (a low tom 41) becomes the lane's own; on VDRUM a hit of DRUM's
 * lanes 7 / 8 (RIM, BELL) on the part l too (kitlane.c kit_fold) */
static void grid_own(uint32_t e, step_t *s, uint32_t l)
{
    uint32_t k, j = 0;
    step_to_grid(e, s);
    for (k = 0; k < s->n; k++)
        if (lane_of(e, s->note[k]) == l)
            s->hit |= (uint8_t)(1u << l);
        else
            s->note[j++] = s->note[k];
    for (k = j; k < 4u; k++)
        s->note[k] = 0;
    s->n = (uint8_t)j;
    for (k = kit_lanes(e); k && k < NLANE; k++)
        if (((s->hit >> k) & 1u) && lane_of(e, DRUM_LANE_NOTE[k]) == l) {
            s->hit = (uint8_t)((s->hit & ~(1u << k)) | 1u << l);
            if ((s->acc >> k) & 1u)
                s->acc = (uint8_t)((s->acc & ~(1u << k)) | 1u << l);
        }
}

/* lane l of step i: on 1, off 0, toggled 2 */
static void grid_hit(track_t *t, uint32_t i, uint32_t l, uint32_t on)
{
    step_t *s = &t->step[i % NSTEP];
    uint32_t b = 1u << (l % NLANE);
    if (on == 2u)
        on = !(step_lanes(t->eng_req, s) & b);
    if (s->time != ST_NOTE) {                    /* a REST or a TIE: an empty step (nothing to turn off) */
        if (!on)
            return;
        step_clear(s);
        s->time = ST_NOTE;
    }
    grid_own(t->eng_req, s, l % NLANE);
    if (on) {
        s->hit |= (uint8_t)b;
    } else {
        s->hit &= (uint8_t)~b;
        s->acc &= (uint8_t)~b;
        if (!s->n && !s->hit)
            step_clear(s);
    }
}

/* the accent of lane l at step i (on 1, off 0, toggled 2); an accent on an empty lane adds the hit */
static void grid_acc(track_t *t, uint32_t i, uint32_t l, uint32_t on)
{
    step_t *s = &t->step[i % NSTEP];
    uint32_t b = 1u << (l % NLANE);
    if (on == 2u)
        on = !(step_accents(t->eng_req, s) & b);
    if (on)
        grid_hit(t, i, l, 1);
    if (!(step_lanes(t->eng_req, s) & b))
        return;
    grid_own(t->eng_req, s, l % NLANE);
    if (s->flags & SF_ACCENT) {                  /* a step accent: each hit's own from now on */
        s->acc |= s->hit;
        s->flags &= (uint8_t)~SF_ACCENT;
    }
    s->acc = (uint8_t)(on ? s->acc | b : s->acc & ~b);
}

/* SEQ cursor: wraps inside the pattern length, the bank follows, a step entry ends */
static void cursor_set(int32_t c)
{
    int32_t len = TSEL->p[P_SLEN] > 0 ? TSEL->p[P_SLEN] : 1;
    ui.cursor = (uint8_t)((c % len + len) % len);
    ui.bank = (uint8_t)(ui.cursor / 16u);
    ui.entry_open = 0;
}

static void cursor_fix(void)                           /* LEN got shorter: onto the last step */
{
    if (ui.cursor >= (uint32_t)TSEL->p[P_SLEN])
        cursor_set(TSEL->p[P_SLEN] - 1);
}

static void note_name(char *b, uint32_t n)
{
    str_cpy(b, N_NOTE[n % 12u], 4);
    fmt_int(b + str_len(b), (int32_t)(n / 12u) - 1);
}

/* SELECT pages within a family, including the virtual HOME page before MIXER and CLOCK. */
static void go_home(void);
static void page_step(int32_t dir)
{
    uint32_t n, i = ui.page, fam = ui.home ? FAM_TRK : cur_page()->fam;
    if (ui.home) {
        i = page_first(FAM_TRK);
        if (dir < 0)
            for (n = i; n < NPAGES; n++)
                if (PAGES[n].fam == FAM_TRK && page_visible(n)) i = n;
        ui.home = 0;
    } else {
        for (n = 0; n < NPAGES; n++) {
            i = (i + (dir > 0 ? 1u : NPAGES - 1u)) % NPAGES;
            if (PAGES[i].fam == fam && page_visible(i)) break;
        }
        if (fam == FAM_TRK && (dir > 0 ? i <= ui.page : i >= ui.page)) {
            go_home();
            return;
        }
    }
    ui.page = (uint8_t)i;
    ui.fam_last[fam] = ui.page;
    page_entered();
}
/* A family's button opens its last page; pressing it again returns HOME. */
static void open_family(uint32_t fam)
{
    if (!ui.home && cur_page()->fam == fam) {
        go_home();
        return;
    } else if (fam == FAM_SAVE) {
        uint32_t i;
        for (i = 0; i < NPAGES; i++)
            if (PAGES[i].fam == fam && (page_ops(&PAGES[i])->flags & PG_ENTRY)) break;
        ui.page = (uint8_t)(i < NPAGES ? i : page_first(fam));   /* SAVE enters PROJECT directly (M-Vave-OP1; Felucca:
                                                                  * USER); its first page where the ops are not built */
    } else {
        uint32_t i = ui.fam_last[fam];
        ui.page = (uint8_t)(i && i < NPAGES && PAGES[i].fam == fam && page_visible(i) ? i : page_first(fam));
    }
    ui.fam_last[fam] = ui.page;
    ui.home = 0;
    page_entered();
}

static void go_home(void)
{
    ui.home = 1;
    ui.plk_src = 0;                              /* (parameter locks: HOME's four) */
    ui.entry_open = 0;
    ui.hot_t = 0;
    song.seq_mode = 0;
    ui.song_rec = 0;
    ui.force = 1;
    help_start();
}

/* HOME always returns HOME; held HOME still opens the menu. */
static void home_tap(void) { go_home(); }

/* ------------------------------------------------------- track setup --- */
static int seq_is_empty(const track_t *t)
{
    uint32_t i;
    for (i = 0; i < NSTEP; i++)
        if (t->step[i].n || t->step[i].hit)
            return 0;
    return 1;
}

/* One-step UNDO of a load. A sound load (a factory or user preset, an engine jump, TOOLS INIT, the
 * editor's PRESET / G_ENGSEL / UP_LOAD) changes the sound only; a pattern load (SAVE > PHRASES) changes
 * the steps and the pattern parameters only. Each first copies the track as it was; SAVE held 0.7 s
 * swaps back what the loads changed (held again: the loads again), so steps recorded after a sound
 * load, or a sound edited after a pattern load, stay as they are. One copy for all tracks: the last
 * load wins. Loads in a row on one track with nothing changed in between (the PRESETS knob through the
 * list, one pattern after the other, an editor audition) keep the copy from before the first, so the
 * undo goes back past the whole browse. Not snapshotted: power-on, projects.
 * 1.1.5: a lock or automation edit by hand (a step held and a knob turned, a step's locks cleared, SEQ > AUTOMATION)
 * takes the copy too (UNDO_MOT: SAVE held puts the track's motion back, the sound and the steps stay; motion_undo_take).
 * A sound load keeps the track's motion on the parameters every engine has (load_end, motion.c motion_sound_loaded);
 * a pattern load drops it all (the steps it was on are gone) */
enum { UNDO_SOUND = 1, UNDO_PAT = 2, UNDO_MOT = 4, UNDO_MIX = 8, UNDO_SCALE = 16, UNDO_PREF = 32, UNDO_DRUM = 64, UNDO_RECORD = 128, UNDO_FAV = 256, UNDO_FXMAP = 512 };
typedef struct {
    uint8_t trk;                 /* track + 1, 0 = nothing to undo */
    uint8_t keep;                /* the track is as the last load left it (undo.after): a next load keeps the copy */
    uint16_t what;               /* UNDO_SOUND | UNDO_PAT: what the loads since the copy changed (undo_swap) */
    uint8_t eng, preset, user, patn;
    uint8_t fm6_slot;            /* the track's FM6 patch and its SLOT (eng_fm6.c): an edited or a project's */
    uint8_t fm6[FP_SIZE + 1u];   /* patch is the track's own, not a factory one */
    uint8_t vdk[VK_SIZE];        /* (M-Vave-OP1) the track's own VDRUM kit (eng_vdrum.c vd_own) */
    int16_t p[P_COUNT];
    step_t step[NSTEP];
    motion_store_t motion_backup; /* one track only, swaps with the shared event pool on undo */
    uint32_t after;              /* track_sig right after the last load */
    uint32_t pat;                /* pat_sig[] of the copy */
    uint32_t from_h;             /* pat_from_h[], pat_from[] of the copy (the header's slot letter) */
    uint8_t from;
    uint32_t t_ms;               /* time of the last load (the editor's SETs after it belong to it) */
    uint8_t undone;              /* M-Vave-OP1: the copy is swapped in (undo_swap once more: redo; REC + OCT- / OCT+) */
    int16_t mix[9];
    uint8_t cs_on, cs_set, cs_voice;   /* M-Vave-OP1: the track's chord set (cset.c), with UNDO_SCALE: SCL > CHORD */
    uint8_t mute[NPART], rec_pref;
    uint8_t fav[14][32], fxmap[20], fxbank;
    uint32_t fav_user;
} undo_t;
static undo_t undo __attribute__((section(".pool")));   /* (main loop only: off the audio code's .bss) */
static uint8_t undo_depth;       /* loads nest (an engine jump loads its first preset): the outer one counts;
                                  * felucca_init / project_load raise it to take no copy at all */
static uint32_t pat_sig[NTRK];   /* steps_sig of the pattern the last pattern load put into each track: such
                                  * steps, untouched, are replaced by the next pattern without asking */
static uint8_t pat_last[NTRK];   /* that pattern's list index + 1, 0 = none */
/* the header's slot letter (ui_draw.c head_slot): the PROJECT slot each track's working pattern came from (the last
 * PROJECT load or save: 1..4 = A..D; 0 none: power-on, a PHRASES pattern, the editor's restore) and pat_from_sig() of
 * it then: an edit since shows the letter with a mark */
static uint8_t pat_from[NTRK];
static uint32_t pat_from_h[NTRK];
static uint8_t load_from;        /* a sound load (the outer one): the engine before it (load_end) */
static uint8_t load_mo;          /* .. the track's motion paused while the sound changes: bit 0 set, bit 1 it was ON */

static uint32_t fnv(uint32_t h, const void *p, uint32_t n)
{
    const uint8_t *b = (const uint8_t *)p;
    while (n--)
        h = (h ^ *b++) * 16777619u;
    return h;
}
static uint32_t steps_sig(const track_t *t) { return fnv(2166136261u, t->step, sizeof t->step); }
static uint32_t track_sig(const track_t *t)      /* the sound (an FM6 track's patch too), the steps */
{
    uint8_t id[3] = {t->eng_req, t->preset, t->user};
    uint32_t h = fnv(fnv(steps_sig(t), t->p, sizeof t->p), id, 3), k = trk_index(t);
    h = fnv(h, fm6_patch[k], sizeof fm6_patch[k]); /* (a patch the editor sent between two loads) */
    h = fnv(h, vd_own[k], VK_SIZE);                /* (VDRUM's own kit: its part pages) */
    for (uint32_t j = 0; j < motion.count; j++)
        if (MO_TRK(&motion.event[j]) == k) h = fnv(h, &motion.event[j], sizeof motion.event[j]);
    return h ^ ((motion.on >> k) & 1u);
}
static uint32_t motion_sig(const track_t *t)     /* the track's motion only (the sound moves while it plays) */
{
    uint32_t h = 2166136261u, k = trk_index(t);
    for (uint32_t j = 0; j < motion.count; j++)
        if (MO_TRK(&motion.event[j]) == k) h = fnv(h, &motion.event[j], sizeof motion.event[j]);
    return h ^ ((motion.on >> k) & 1u);
}
/* the track's pattern as a song plays it from a slot: the steps, LEN DIV SWING GATE, QUANTIZE, the automation (the
 * editable ones: while a song plays the header shows the section's slot instead) */
static uint32_t pat_from_sig(const track_t *t)
{
    int16_t q = t->p[P_SQNT];
    uint32_t h = fnv(fnv(steps_sig(t), &t->p[P_SLEN], 4u * sizeof t->p[0]), &q, sizeof q);
    return h ^ motion_sig(t);
}
static void pat_from_set(uint32_t slot)             /* every track's pattern is slot's now (1..4), 0 none */
{
    for (uint32_t k = 0; k < NTRK; k++) {
        pat_from[k] = (uint8_t)slot;
        pat_from_h[k] = pat_from_sig(&trk[k]);
    }
}

/* A layer owns one transaction. Its working tools may still use undo.step as scratch; the opening copy is
 * published only after an actual input changed its domain. Peeking never replaces the preceding undo. */
static struct {
    undo_t before, prior;
    uint32_t sig[10];
    uint8_t open, dirty, wrote;
} undo_group __attribute__((section(".pool")));
/* One recording can arm several instrument tracks, KEY, FX lanes or the song. Keep those domains together;
 * the shared motion pool is rebuilt before swapping anything, so a capacity refusal cannot partly undo a take. */
static struct {
    step_t step[NTRK][NSTEP];
    motion_store_t mo[NTRK];
    fxt_lane_t fx[FXT_N];
    uint8_t key[sizeof keyt], own;
    chain_config_t chain;
    uint8_t tracks, lanes, keys, song, active, last;
    uint32_t sig;
} rec_undo __attribute__((section(".pool")));
static int param_kept(uint32_t i);
static void undo_bytes(void *a, void *b, uint32_t n)
{
    uint8_t *x = a, *y = b;
    while (n--) { uint8_t v = *x; *x++ = *y; *y++ = v; }
}
static uint32_t record_sig(void)
{
    uint32_t h = 2166136261u, k;
    for (k = 0; k < NTRK; k++)
        if ((rec_undo.tracks >> k) & 1u) h = (h ^ steps_sig(&trk[k]) ^ motion_sig(&trk[k])) * 16777619u;
    for (k = 0; k < FXT_N; k++)
        if ((rec_undo.lanes >> k) & 1u) h = fnv(h, &fxt_lane[k], sizeof fxt_lane[k]);
    if (rec_undo.keys) h = fnv(h, (const void *)&keyt, sizeof keyt) ^ key_own;
    if (rec_undo.song) h = fnv(h, &chain_config, sizeof chain_config);
    return h;
}
static void record_mark_edit(void)
{
    if (rec_undo.active) { rec_undo.last = 0; rec_undo.sig = record_sig(); }
}
static void record_begin(uint32_t tracks, uint32_t lanes, uint32_t keys, uint32_t chainrec)
{
    uint32_t k;
    if (!rec_undo.active) {
        rec_undo.tracks = rec_undo.lanes = rec_undo.keys = rec_undo.song = 0;
        rec_undo.active = 1;
    }
    fm1_irq_off();
    for (k = 0; k < NTRK; k++)
        if (((tracks & ~rec_undo.tracks) >> k) & 1u) {
            memcpy(rec_undo.step[k], trk[k].step, sizeof trk[k].step);
            motion_snapshot_track(&trk[k], &rec_undo.mo[k]);
        }
    for (k = 0; k < FXT_N; k++)
        if (((lanes & ~rec_undo.lanes) >> k) & 1u) rec_undo.fx[k] = fxt_lane[k];
    if (keys && !rec_undo.keys) {
        memcpy(rec_undo.key, (const void *)&keyt, sizeof keyt);
        rec_undo.own = key_own;
    }
    if (chainrec && !rec_undo.song) rec_undo.chain = chain_config;
    fm1_irq_on();
    rec_undo.tracks |= (uint8_t)tracks; rec_undo.lanes |= (uint8_t)lanes;
    rec_undo.keys |= (uint8_t)keys; rec_undo.song |= (uint8_t)chainrec;
    rec_undo.sig = record_sig(); rec_undo.last = 1;
    undo.trk = (uint8_t)(song.sel + 1u); undo.what = UNDO_RECORD; undo.keep = undo.undone = 0;
    if (undo_group.open) undo_group.prior = undo;
}
static void record_poll(void)
{
    if (rec_undo.active) {
        uint32_t sig = record_sig();
        if (sig != rec_undo.sig) { rec_undo.sig = sig; rec_undo.last = 1; }
    }
}
static void record_finish(uint32_t stop)
{
    if (!rec_undo.active) return;
    record_poll();
    if (stop) { song.rec = 0; fxt.arm = 0; key_arm = 0; ui.song_rec = 0; }
    if (rec_undo.last) {
        undo.trk = (uint8_t)(song.sel + 1u); undo.what = UNDO_RECORD; undo.keep = undo.undone = 0;
    }
    rec_undo.active = 0;
}
static int record_swap(void)
{
    motion_store_t next = {.count = 0}, old;
    uint32_t k, j, mask = rec_undo.tracks, guard = motion_guard();
    old = motion; motion_unguard(guard);
    next.on = old.on & (uint8_t)~mask;
    for (j = 0; j < old.count; j++)
        if (!((mask >> (old.event[j].place >> 6)) & 1u)) next.event[next.count++] = old.event[j];
    for (k = 0; k < NTRK; k++) if ((mask >> k) & 1u) {
        if ((uint32_t)next.count + rec_undo.mo[k].count > MOTION_MAX) { ui_message("AUTOMATION FULL"); return 0; }
        memcpy(next.event + next.count, rec_undo.mo[k].event, rec_undo.mo[k].count * sizeof next.event[0]);
        next.count += rec_undo.mo[k].count; next.on |= rec_undo.mo[k].on;
    }
    for (k = 0; k < NTRK; k++) if ((mask >> k) & 1u) motion_restore(&trk[k]);
    fm1_irq_off();
    old = motion;
    motion = next;
    for (k = 0; k < NTRK; k++) if ((mask >> k) & 1u) {
        undo_bytes(trk[k].step, rec_undo.step[k], sizeof trk[k].step);
        memset(&rec_undo.mo[k], 0, sizeof rec_undo.mo[k]);
        rec_undo.mo[k].on = old.on & (uint8_t)(1u << k);
        for (j = 0; j < old.count; j++)
            if ((old.event[j].place >> 6) == k) rec_undo.mo[k].event[rec_undo.mo[k].count++] = old.event[j];
        panic_req |= (uint8_t)(1u << k);
    }
    for (k = 0; k < FXT_N; k++) if ((rec_undo.lanes >> k) & 1u)
        undo_bytes(&fxt_lane[k], &rec_undo.fx[k], sizeof fxt_lane[k]);
    if (rec_undo.lanes) { fxt_stop(); fxt_section(); }
    if (rec_undo.keys) {
        undo_bytes((void *)&keyt, rec_undo.key, sizeof keyt);
        uint8_t own = key_own; key_own = rec_undo.own; rec_undo.own = own;
        key_scene(0); key_live = KEY_NONE;
    }
    fm1_irq_on();
    for (k = 0; k < NTRK; k++) if ((mask >> k) & 1u) motion_rebase(&trk[k]);
    if (rec_undo.song) {
        undo_bytes(&chain_config, &rec_undo.chain, sizeof chain_config);
        if (ui.song_row > chain_config.count) ui.song_row = chain_config.count;
        chain_live(CHN_EDIT);
    }
    undo.undone ^= 1u; undo.keep = 0; ui.force = 1;
    ui_message("UNDO/REDO RECORDING");
    return 1;
}
static void undo_capture(undo_t *u, track_t *t, uint32_t what)
{
    uint32_t i = trk_index(t), k, guard = motion_guard();
    memset(u, 0, sizeof *u);
    u->trk = (uint8_t)(i + 1u); u->what = (uint16_t)what;
    u->eng = t->eng_req; u->preset = t->preset; u->user = t->user;
    /* Motion's sounding values are temporary. Copy the patch without restoring it here: opening a layer
     * must leave the playing step untouched, and its undo must still recover the sound after STOP. */
    for (k = 0; k < P_COUNT; k++) u->p[k] = motion_base_value(t, k);
    memcpy(u->step, t->step, sizeof u->step);
    memcpy(u->fm6, fm6_patch[i], FP_SIZE); u->fm6_slot = fm6_slot[i];
    memcpy(u->vdk, vd_own[i], VK_SIZE);
    u->pat = pat_sig[i]; u->patn = pat_last[i]; u->from = pat_from[i]; u->from_h = pat_from_h[i];
    motion_snapshot_track(t, &u->motion_backup);
    for (k = 0; k < NTRK; k++) { u->mix[k] = trk[k].p[P_MUTE]; u->mix[4u + k] = trk[k].p[P_LEVEL]; }
    u->mix[8] = song.g[G_BPM]; u->rec_pref = ui_rec_prefs;
    memcpy(u->mute, drum_mute, sizeof u->mute);
    memcpy(u->fav, favorites.factory, sizeof u->fav); u->fav_user = favorites.user;
    memcpy(u->fxmap, favorites.factory[15], 10); memcpy(u->fxmap + 10, favorites.factory[15] + 14, 10);
    u->fxbank = perf_bank;
    u->cs_on = (uint8_t)((cset_en >> i) & 1u); u->cs_set = cset_set[i]; u->cs_voice = cset_voice[i];
    motion_unguard(guard);
}
static uint32_t undo_domain_sig(track_t *t, uint32_t what)
{
    uint32_t h = 2166136261u, k;
    if (what == UNDO_SOUND) {
        uint32_t guard = motion_guard();
        uint8_t id[] = {t->eng_req, t->preset, t->user};
        h = fnv(h, id, sizeof id);
        for (k = 0; k < P_COUNT; k++) if (!param_kept(k)) {
            int16_t v = motion_base_value(t, k);
            h = fnv(h, &v, sizeof v);
        }
        h = fnv(h, fm6_patch[trk_index(t)], FP_SIZE);
        h = fnv(h, vd_own[trk_index(t)], VK_SIZE);
        motion_unguard(guard);
        return h;
    }
    if (what == UNDO_PAT) return pat_from_sig(t);
    if (what == UNDO_MOT) return motion_sig(t);
    if (what == UNDO_MIX) {
        for (k = 0; k < NTRK; k++) {
            h = fnv(h, &trk[k].p[P_MUTE], sizeof(int16_t)); h = fnv(h, &trk[k].p[P_LEVEL], sizeof(int16_t));
        }
        return fnv(h, &song.g[G_BPM], sizeof(int16_t));
    }
    if (what == UNDO_SCALE) {                    /* (M-Vave-OP1: CHRD's chord sets too, and the POLY a set brings) */
        uint8_t cs[] = {(uint8_t)((cset_en >> trk_index(t)) & 1u), cset_set[trk_index(t)], (uint8_t)t->p[P_VOICE]};
        h = fnv(fnv(h, &t->p[P_ROOT], 4u * sizeof(int16_t)), &t->p[P_CHRD], 2u * sizeof(int16_t));
        return fnv(h, cs, sizeof cs);
    }
    if (what == UNDO_PREF) return ui_rec_prefs;
    if (what == UNDO_FAV) return fnv(h, favorites.factory, 14u * 32u) ^ favorites.user;
    if (what == UNDO_FXMAP) return fnv(fnv(h, favorites.factory[15], 10), favorites.factory[15] + 14, 10) ^ perf_bank;
    return fnv(h, drum_mute, sizeof drum_mute);
}
static void undo_group_begin(track_t *t, uint32_t what)
{
    uint32_t b;
    if (!what) { undo_group.open = 0; return; }
    undo_capture(&undo_group.before, t, what);
    for (b = 0; b < 10u; b++) if (what & (1u << b)) undo_group.sig[b] = undo_domain_sig(t, 1u << b);
    undo_group.prior = undo;
    undo_group.open = 1; undo_group.dirty = undo_group.wrote = 0;
}
static void undo_group_finish(void)
{
    uint32_t b, changed = 0;
    if (!undo_group.open) return;
    if (undo_group.dirty)
        for (b = 0; b < 10u; b++)
            if ((undo_group.before.what & (1u << b)) && undo_group.sig[b] != undo_domain_sig(&trk[undo_group.before.trk - 1u], 1u << b))
                changed |= 1u << b;
    if (changed) { undo = undo_group.before; undo.what = (uint16_t)changed; record_mark_edit(); }
    else if (undo_group.wrote) undo = undo_group.prior;
    undo_group.open = 0;
}
static void undo_clear(void) { undo.trk = 0; undo_group.open = 0; rec_undo.active = 0; }

/* load_begin, the copy taken: a pattern load drops the track's motion (its steps go); a sound load pauses it (PLAY
 * OFF while the sound changes under it) and load_end keeps what still means the same (motion_sound_loaded) */
static void load_motion_hold(track_t *t, uint32_t what)
{
    if (what & UNDO_PAT) {
        motion_reset(t);
        load_mo = 0;
        return;
    }
    load_from = t->eng_req;
    load_mo = (uint8_t)(1u | (motion_enabled(t) ? 2u : 0u));
    motion_set_enabled(t, 0);
}

/* MOMENTARY (ui_input.c mom_turn: LFO held, the knobs' changes go back when it is let go): the values turned, where
 * they are (a track's p[], song.g[]) and what they were. In the main loop's pool (no .bss) */
#define MOM_N 8u
static struct {
    uint8_t n;                                    /* values held, 0 = none */
    int16_t *vp[MOM_N];
    int16_t v[MOM_N];
} mom __attribute__((section(".pool")));
static void mom_restore(void)                     /* LFO let go: every value back */
{
    while (mom.n) {
        mom.n--;
        *mom.vp[mom.n] = mom.v[mom.n];
    }
}
static void mom_back(const track_t *t)            /* a sound load into t (0: a project): its values back first */
{
    uint32_t i, k = 0;
    for (i = 0; i < mom.n; i++)
        if (!t || (mom.vp[i] >= t->p && mom.vp[i] < t->p + P_COUNT) || (mom.vp[i] >= song.g && mom.vp[i] < song.g + G_COUNT)) {
            *mom.vp[i] = mom.v[i];                /* (a global: back too, before the load's undo copy) */
        } else {
            mom.vp[k] = mom.vp[i];
            mom.v[k++] = mom.v[i];
        }
    mom.n = (uint8_t)k;
}
static void load_begin(track_t *t, uint32_t what)
{
    uint32_t i = trk_index(t);
    record_mark_edit();
    if (what & UNDO_SOUND) {
        mom_back(t);                              /* (MOMENTARY: the sound as it was, then the load) */
        drum_mute[i] = 0;                         /* (1.4.1: the lanes' mutes go with the sound) */
    }
    if (undo_depth++)
        return;
    if (undo_group.open && undo_group.dirty) undo_group.wrote = 1;
    motion_restore(t);
    if (undo.keep && undo.trk == i + 1u && !(undo.what & UNDO_MOT) && track_sig(t) == undo.after) {
        undo.what |= (uint8_t)what;               /* browsing on: the copy from before the first load stays */
        load_motion_hold(t, what);
        return;
    }
    undo.trk = (uint8_t)(i + 1u);
    undo.what = (uint16_t)what;
    undo.undone = 0;
    undo.eng = t->eng_req;
    undo.preset = t->preset;
    undo.user = t->user;
    memcpy(undo.p, t->p, sizeof undo.p);
    memcpy(undo.step, t->step, sizeof undo.step);
    memcpy(undo.fm6, fm6_patch[i], FP_SIZE);
    undo.fm6_slot = fm6_slot[i];
    memcpy(undo.vdk, vd_own[i], VK_SIZE);
    undo.pat = pat_sig[i];
    undo.from = pat_from[i];
    undo.from_h = pat_from_h[i];
    undo.patn = pat_last[i];
    motion_snapshot_track(t, &undo.motion_backup);
    load_motion_hold(t, what);
}

static void load_end(track_t *t)
{
    if (--undo_depth)
        return;
    if (undo.what & UNDO_SOUND)                   /* (M-Vave-OP1, SCL > CSET on: the sound plays POLY, cset.c) */
        cset_loaded(t);
    if (load_mo & 1u) {                           /* a sound load: the motion on the common parameters stays */
        (void)motion_sound_loaded(t, load_from, t->eng_req);
        if ((load_mo & 2u) && motion_count(t))
            motion_set_enabled(t, 1);
        load_mo = 0;
    }
    motion_rebase(t);
    undo.after = track_sig(t);
    undo.keep = 1;
    undo.t_ms = fm1_ms;
}

/* the editor's SET right after a load on the selected track (an audition: G_ENGSEL, then the patch's
 * values): part of that load, the copy from before it stays */
static void load_extend(track_t *t)
{
    if (undo.keep && undo.trk == trk_index(t) + 1u && !(undo.what & UNDO_MOT) && fm1_ms - undo.t_ms < 1500u) {
        undo.after = track_sig(t);
        undo.t_ms = fm1_ms;
    }
}

/* 1.1.5: a lock / automation edit by hand on track t is about to happen: the undo copy of the track as it is (as
 * ui_tools.c tl_undo_take, UNDO_MOT: the swap puts back its motion only). A knob turned on (the same tag, not 0:
 * the same knob of the same gesture), on the same track, nothing else changed and less than 1.5 s apart, shares the
 * copy from before its first detent; tag 0 (an add, a delete, a clear, a kind) always takes its own.
 * motion_undo_done after each */
static uint32_t undo_mot_tag;
/* what an edit's copy compares (undo.after): the motion; with the steps (UNDO_PAT: step_undo_take) the steps too */
static uint32_t edit_sig(const track_t *t) { return undo.what & UNDO_PAT ? motion_sig(t) ^ steps_sig(t) : motion_sig(t); }
static void edit_undo_take(track_t *t, uint32_t tag, uint32_t what)
{
    uint32_t i = trk_index(t);
    record_mark_edit();
    if (tag && tag == undo_mot_tag && undo.keep && undo.trk == i + 1u && undo.what == what &&
        edit_sig(t) == undo.after && fm1_ms - undo.t_ms < 1500u)
        return;
    if (undo_group.open && undo_group.dirty) undo_group.wrote = 1;
    undo_mot_tag = tag;
    undo.trk = (uint8_t)(i + 1u);
    undo.what = (uint16_t)what;
    undo.undone = 0;
    undo.eng = t->eng_req;
    undo.preset = t->preset;
    undo.user = t->user;
    memcpy(undo.p, t->p, sizeof undo.p);
    memcpy(undo.step, t->step, sizeof undo.step);
    memcpy(undo.fm6, fm6_patch[i], FP_SIZE);
    undo.fm6_slot = fm6_slot[i];
    memcpy(undo.vdk, vd_own[i], VK_SIZE);
    undo.pat = pat_sig[i];
    undo.from = pat_from[i];
    undo.from_h = pat_from_h[i];
    undo.patn = pat_last[i];
    motion_snapshot_track(t, &undo.motion_backup);
    undo.keep = 0;
}
static void motion_undo_take(track_t *t, uint32_t tag) { edit_undo_take(t, tag, UNDO_MOT); }
/* 1.2: a step's CHANCE / RATCH edited on SEQ > AUTOMATION (ui_events.c): the swap puts back the steps (and LEN DIV
 * SWING GATE, as copied) and the motion, the sound stays. motion_undo_done after each, as for a lock */
static void step_undo_take(track_t *t, uint32_t tag) { edit_undo_take(t, tag, UNDO_MOT | UNDO_PAT); }
static void motion_undo_done(track_t *t)
{
    undo.after = edit_sig(t);
    undo.keep = 1;
    undo.t_ms = fm1_ms;
}

static int param_kept(uint32_t i);

/* SAVE held: what the loads changed (undo.what) and the copy change places, so held again = the loads
 * again. The sound: engine, preset and its parameters (not param_kept); the pattern: the steps and LEN
 * DIV SWING GATE. The mix (LEVEL PAN MUTE) stays: no load changes it */
static void undo_swap(void)
{
    track_t *t;
    uint32_t i, guard;
    char b[4] = {'T', 0, 0, 0};
    if (!undo.trk) {
        ui_message("NOTHING TO UNDO");
        return;
    }
    if (undo.what == UNDO_RECORD) { (void)record_swap(); return; }
    t = &trk[(undo.trk - 1u) % NTRK];
    /* Restore, exchange and rebase as one batch: a step between them could reapply motion to the old
     * sound, or remember that sound as the new patch's base. The nested motion guards preserve this one. */
    guard = motion_guard();
    if (undo.what & (UNDO_SOUND | UNDO_PAT | UNDO_MOT)) {
        motion_restore(t);
        motion_store_t current_motion;
        motion_snapshot_track(t, &current_motion);
        if (motion_replace_track(t, &undo.motion_backup) != 0) {
            motion_unguard(guard); ui_message("AUTOMATION FULL"); return;
        }
        undo.motion_backup = current_motion;
    }
    if (undo.what & UNDO_SOUND) {
        uint8_t e = t->eng_req, pr = t->preset, u = t->user;
        panic_req |= (uint8_t)(1u << trk_index(t));
        t->eng_req = undo.eng;
        t->preset = undo.preset;
        t->user = undo.user;
        undo.eng = e;
        undo.preset = pr;
        undo.user = u;
        for (i = 0; i < P_COUNT; i++)
            if (!param_kept(i)) {
                int16_t v = t->p[i];
                t->p[i] = undo.p[i];
                undo.p[i] = v;
            }
    }
    if (undo.what & UNDO_PAT) {
        uint32_t ps = pat_sig[trk_index(t)];
        uint8_t pn = pat_last[trk_index(t)];
        pat_sig[trk_index(t)] = undo.pat;
        undo.pat = ps;
        pat_last[trk_index(t)] = undo.patn;
        undo.patn = pn;
        pn = pat_from[trk_index(t)];
        ps = pat_from_h[trk_index(t)];
        pat_from[trk_index(t)] = undo.from;
        pat_from_h[trk_index(t)] = undo.from_h;
        undo.from = pn;
        undo.from_h = ps;
        for (i = P_SLEN; i <= P_SGATE; i++) {
            int16_t v = t->p[i];
            t->p[i] = undo.p[i];
            undo.p[i] = v;
        }
        for (i = 0; i < NSTEP; i++) {
            step_t s = t->step[i];
            t->step[i] = undo.step[i];
            undo.step[i] = s;
        }
    }
    if (undo.what & UNDO_MIX) {
        for (i = 0; i < NTRK; i++) {
            undo_bytes(&trk[i].p[P_MUTE], &undo.mix[i], sizeof(int16_t));
            undo_bytes(&trk[i].p[P_LEVEL], &undo.mix[4u + i], sizeof(int16_t));
        }
        undo_bytes(&song.g[G_BPM], &undo.mix[8], sizeof(int16_t));
    }
    if (undo.what & UNDO_SCALE) {
        uint32_t k = trk_index(t);
        uint8_t on = (uint8_t)((cset_en >> k) & 1u);
        undo_bytes(&t->p[P_ROOT], &undo.p[P_ROOT], 4u * sizeof(int16_t));
        undo_bytes(&t->p[P_CHRD], &undo.p[P_CHRD], 2u * sizeof(int16_t));
        if (on != undo.cs_on) {                   /* M-Vave-OP1: a chord set on / off, its POLY and the VOICE before */
            cset_en = (uint8_t)((cset_en & ~(1u << k)) | ((uint32_t)undo.cs_on << k));
            undo.cs_on = on;
            undo_bytes(&t->p[P_VOICE], &undo.p[P_VOICE], sizeof(int16_t));
            panic_req |= (uint8_t)(1u << k);
        }
        undo_bytes(&cset_set[k], &undo.cs_set, 1u);
        undo_bytes(&cset_voice[k], &undo.cs_voice, 1u);
    }
    if (undo.what & UNDO_PREF) undo_bytes(&ui_rec_prefs, &undo.rec_pref, 1u);
    if (undo.what & UNDO_DRUM) undo_bytes(drum_mute, undo.mute, sizeof drum_mute);
    if (undo.what & UNDO_FAV) {
        undo_bytes(favorites.factory, undo.fav, sizeof undo.fav);
        undo_bytes(&favorites.user, &undo.fav_user, sizeof favorites.user);
    }
    if (undo.what & UNDO_FXMAP) {
        undo_bytes(favorites.factory[15], undo.fxmap, 10);
        undo_bytes(favorites.factory[15] + 14, undo.fxmap + 10, 10);
        undo_bytes((void *)&perf_bank, &undo.fxbank, 1); perf_remap = 1;
    }
    if (undo.what & UNDO_SOUND) motion_rebase(t);
    motion_unguard(guard);
    if (undo.what & UNDO_SOUND) {                 /* FM6: the track's patch as it was (edited, a project's, a
                                                   * converted DIGITAL sound), not a factory one; VDRUM's own kit */
        uint32_t tr = trk_index(t);
        uint8_t kv[VK_SIZE];
        memcpy(kv, vd_own[tr], VK_SIZE);
        memcpy(vd_own[tr], undo.vdk, VK_SIZE);
        memcpy(undo.vdk, kv, VK_SIZE);
        vd_kgen[tr]++;
        uint8_t v[FP_SIZE + 1u], slot = fm6_slot[tr];
        memcpy(v, fm6_patch[tr], FP_SIZE);
        fm6_set_patch(tr, undo.fm6);
        fm6_slot[tr] = undo.fm6_slot;             /* (fm6_poll: the patch stays) */
        fm6_own_ok &= (uint8_t)~(1u << tr);
        memcpy(undo.fm6, v, FP_SIZE);
        undo.fm6_slot = slot;
    }
    if (undo.what & UNDO_PREF) rp_apply();
    if (undo.what & (UNDO_PREF | UNDO_FAV | UNDO_FXMAP)) settings_save();
    undo.keep = 0;                                /* the next load copies the track as it is now */
    undo.undone ^= 1u;
    if (t == TSEL)
        sync_reload = 1;
    b[1] = (char)('1' + trk_index(t));
    ui_say("UNDO/REDO ", b);
    ui.force = 1;
}

/* a 16-step pattern (PATTERNS[] format, user presets too) into steps 1..16, the rest empty, LEN 16 */
static void load_pat16(track_t *t, const uint8_t *note, const uint8_t *flags)
{
    uint32_t i;
    for (i = 0; i < NSTEP; i++) {
        step_t *s = &t->step[i];
        uint8_t n = i < 16u ? note[i] : 0, fl = i < 16u ? flags[i] : 0;
        s->note[0] = n;
        s->n = n ? 1 : 0;
        s->time = (fl & 4u) ? ST_TIE : n ? ST_NOTE : ST_REST;
        s->flags = n ? (fl & (SF_ACCENT | SF_SLIDE | SF_RATCH)) : 0;
        s->vel = n ? 96 : 0;
        s->hit = s->acc = 0;
        s->probability = 0;
        if (kit_track(t))                            /* a kit (DRUM, VDRUM): the lanes' notes as its grid */
            step_to_grid(t->eng_req, s);
    }
    t->p[P_SLEN] = 16;
}

/* a 16-step drum grid (user presets of version 3: lane hits, their accents) into steps 1..16, the rest empty,
 * LEN 16 */
static void load_grid16(track_t *t, const uint8_t *hit, const uint8_t *acc)
{
    uint32_t i;
    for (i = 0; i < NSTEP; i++) {
        step_t *s = &t->step[i];
        step_clear(s);
        if (i < 16u && hit[i]) {
            s->time = ST_NOTE;
            s->hit = hit[i];
            s->acc = acc[i] & hit[i];
        }
    }
    t->p[P_SLEN] = 16;
}

static void track_defaults_steps(track_t *t)
{
    uint32_t i;
    motion_reset(t);
    for (i = 0; i < NSTEP; i++)
        step_clear(&t->step[i]);
}

/* SAVE > PHRASES: the factory patterns (PATTERNS[], "01".."13"), then the used user presets that hold
 * one ("U07"): list index n. Loading one replaces the track's steps 1..16 (the rest cleared) and LEN;
 * a user preset's pattern brings its stored LEN (at most 16), DIV, SWING and GATE too. The notes are
 * loaded as they are: the patterns are written for the register of their kind of sound, DRUM
 * patterns are drum numbers, and SCL TRANS / OCT transpose what plays */
static uint32_t pat_count(void) { return NPATTERNS + up_pat_count(); }

static void pat_label(uint32_t n, char *tag, char *name)   /* tag: 4 bytes ("01", "U07"), name: 13 */
{
    if (n < NPATTERNS) {
        tag[0] = (char)('0' + (n + 1u) / 10u);
        tag[1] = (char)('0' + (n + 1u) % 10u);
        tag[2] = 0;
        str_cpy(name, PATTERNS[n].name, 13);
    } else {
        uint32_t k = up_pat_nth(n - NPATTERNS);
        up_slot_label(tag, k);
        up_name(k, name);
    }
}

static void pat_load(track_t *t, uint32_t n)
{
    load_begin(t, UNDO_PAT);
    if (n < NPATTERNS)
        load_pat16(t, PATTERNS[n].note, PATTERNS[n].flags);
    else
        up_pat_load(t, up_pat_nth(n - NPATTERNS));
    pat_sig[trk_index(t)] = steps_sig(t);
    pat_last[trk_index(t)] = (uint8_t)(n + 1u);
    pat_from[trk_index(t)] = 0;                     /* (a phrase: no PROJECT slot) */
    load_end(t);
    ui.force = 1;
}

/* a pattern load would throw away steps of the user's (recorded, edited, from a project): ask first */
static int pat_needs_confirm(const track_t *t)
{
    return !seq_is_empty(t) && steps_sig(t) != pat_sig[trk_index(t)];
}

static uint32_t pat_pick(void)                   /* ui.ppick inside the list (user presets may be gone) */
{
    uint32_t n = pat_count();
    return ui.ppick < n ? ui.ppick : n - 1u;
}

/* SAVE > PHRASES LOAD: pattern n into track t, "LOADED 03 MELODY" */
static void pat_load_ui(track_t *t, uint32_t n)
{
    char tag[4], nm[13], b[20];
    pat_label(n, tag, nm);
    pat_load(t, n);
    str_cpy(b, tag, sizeof b);
    str_cpy(b + str_len(b), " ", 2);
    str_cpy(b + str_len(b), nm, sizeof b - str_len(b));
    ui_say("LOADED ", b);
}

/* the track's settings, not the sound's: what a sound load (factory or user preset, an engine jump,
 * TOOLS INIT) leaves alone. The mix (LEVEL, PAN, MUTE: the TRACKS faders), the arpeggiator (ARP, ARP 2, J-6),
 * the scale and key map (SCL), the pattern parameters (LEN, DIV, SWING, GATE; 1.2: QUANTIZE) and the SLICER
 * insert, which chops whatever the track plays in time with its sequencer */
static int param_kept(uint32_t i)
{
    return i == P_LEVEL || i == P_PAN || i == P_MUTE || (i >= P_AMODE && i <= P_SGATE) ||
           (i >= P_SLCR && i <= P_SLDEPTH) || i == P_CHRD || i == P_VOIC || i == P_SQNT || (i >= P_ASTYLE && i <= P_J6SNAP);
}

/* a retired preset kept as an alias, so stored preset numbers stay valid: SAMPLE 1, once TRANH, is PIANO
 * (tools/gen_samples.py SMP_SET_ORIG). It loads as the original; browsing skips it. -> the preset k stands for.
 * (SAMPLE 4, once PERC, is past SMP_NPRESETS: apply_preset_to loads it as DRUM) */
static uint32_t preset_orig(const engine_t *e, uint32_t k)
{
    return e->presets == SMP_PRESET_TABLE && k < SMP_NSETS ? SMP_SET_ORIG[k] : k;
}

/* the presets of engine e that browsing shows before preset k (k = npresets: all of them) */
static uint32_t preset_rank(const engine_t *e, uint32_t k)
{
    uint32_t i, n = 0;
    if (e->presets != SMP_PRESET_TABLE)
        return k;
    for (i = 0; i < k; i++)
        n += preset_orig(e, i) == i;
    return n;
}

#define preset_shown(e) (ENGINES[e]->npresets - (ENGINES[e]->presets == SMP_PRESET_TABLE ? SMP_NALIAS : 0u))

#if !FELUCCA_FM4
/* DIGITAL (engine 1, retired): t's sound = p, values as DIGITAL has them, converted to FM6 with a patch of its own
 * (fm4_convert.c). Every path that brings a DIGITAL sound into a track ends here: a track never keeps engine 1 */
static void fm4_apply(track_t *t, int16_t *p)
{
    uint8_t v[FP_SIZE + 1u];
    uint32_t pr = fm4_convert(p, v), tr = trk_index(t), f;
    fm6_set_patch(tr, v);
    f = motion_guard();                               /* the audio ISR sees the old sound or the new one */
    memcpy(t->p, p, sizeof t->p);
    t->eng_req = ENGI_FM6;
    t->preset = (uint8_t)pr;
    motion_unguard(f);
    fm6_adopt(tr);                                    /* SLOT OWN: the converted patch is the track's own */
}
static void fm4_track(track_t *t)                     /* t holds a DIGITAL sound (engine 1): convert it */
{
    int16_t p[P_COUNT];
    memcpy(p, t->p, sizeof p);
    fm4_apply(t, p);
}
/* DIGITAL preset k (a stored preset number of engine 1: the editor's PRESET, SET G_ENGSEL, an old project's
 * power-on sound): its sound as a preset load sets it, converted. The sound only (not the steps, not param_kept) */
static void fm4_load_preset(track_t *t, uint32_t k)
{
    int16_t p[P_COUNT];
    uint32_t i;
    load_begin(t, UNDO_SOUND);
    panic_req |= (uint8_t)(1u << trk_index(t));
    t->user = 0;
    if (t == TSEL)
        sync_reload = 1;
    memcpy(p, t->p, sizeof p);
    for (i = 0; i < P_E0; i++)
        if (!param_kept(i))
            p[i] = TP[i].def;
    fm4_preset_values(p, k);
    fm4_apply(t, p);
    load_end(t);
}
#endif

static void set_engine_of(track_t *t, uint32_t ei);
/* M-Vave-OP1: a factory preset brings the sound, not the effects. The track's sends (DIST CHORUS DELAY REVERB) and
 * its DRIVE stay as they are on every load from the PRESETS list, the editor, a Program Change, a new project's
 * draw and an engine switch; a user preset brings what was saved with it (upreset.c up_load: param_kept only).
 * Only the power-on sounds still load with their sends (preset_load_to with sends: main.c felucca_init, project.c's
 * format-1 tracks), so the power-on project and the projects saved with it sound as they always did */
static int preset_fx(uint32_t i) { return (i >= P_DIST && i <= P_REV) || i == P_SHIM || (i >= P_ITYPE && i <= P_IMIX); }

/* preset pi of the engine the track asked for: the sound only (not the steps, not param_kept); sends: also the
 * preset's sends (or 0 0 28 36; CHO 24 before the serial chain) and the DRIVE OFF, as every load set them before M-Vave-OP1. The preset's old DIST
 * (retired, fx.c track_insert) becomes a SOFT DRIVE of about its gain (DIST d: 1 + d^2 / 2048, DRIVE a: 1 + 3 a^2 /
 * 4096, so a = 0.82 d), at the drives' default TONE and LEVEL.
 * The sound is built in a copy and the track takes it in one piece with the interrupts off (a copy of P_COUNT values,
 * as fm4_apply's; the release of what sounds, panic_req, goes with it): the audio ISR renders every block with the old
 * sound or the new one, never a block with the old engine values under the new filter and envelope (a click, a burst:
 * tests/torn_test.c). The main loop reads the track's values at once (the undo copy, motion_rebase, the cards), which a
 * request the ISR takes at a block's start would make a block stale */
static void preset_load_to(track_t *t, uint32_t pi, uint32_t sends)
{
    const engine_t *e = ENGINES[t->eng_req % NENGINES];
    int16_t p[P_COUNT];
    uint32_t i, f;
#if !FELUCCA_FM4
    if (t->eng_req % NENGINES == ENGI_DIGITAL) {
        fm4_load_preset(t, pi);
        return;
    }
#endif
    if (t->eng_req % NENGINES == ENGI_SAMPLE && pi == SMP_SET_PERC) {   /* SAMPLE preset 4 was PERC (retired, a stored */
        static const int16_t KIT[8] = DRUM_KIT_E;     /* number: the editor's PRESET, a favourite): DRUM's kit */
        set_engine_of(t, ENGI_DRUM);                  /* (core.h drum_from_perc; M-Vave-OP1: STD as ever, the 808 */
        memcpy(&t->p[P_E0], KIT, sizeof KIT);         /* the new sounds') */
        return;
    }
    load_begin(t, UNDO_SOUND);
    t->user = 0;
    if (t == TSEL)
        sync_reload = 1;
    if (!e->npresets) {
        panic_req |= (uint8_t)(1u << trk_index(t));   /* MONO/POLY may change: release what sounds */
        load_end(t);
        return;
    }
    pi = preset_orig(e, pi % e->npresets);
    memcpy(p, t->p, sizeof p);
    for (i = 0; i < P_E0; i++)                        /* the rest of the sound to its defaults: a preset */
        if (!param_kept(i) && (sends || !preset_fx(i)))   /* sounds the same after any edit */
            p[i] = TP[i].def;
    ISR_HOOK();                                       /* (a host test: a block here sees the old sound whole) */
    for (i = 0; i < 8u; i++)
        p[P_E0 + i] = (int16_t)e->presets[pi].e[i];
    p[P_ATK] = e->presets[pi].env[0];
    p[P_DEC] = e->presets[pi].env[1];
    p[P_SUS] = e->presets[pi].env[2];
    p[P_REL] = e->presets[pi].env[3];
    p[P_ED_FLT] = e->presets[pi].fenv;
    p[P_VOICE] = e->presets[pi].mono ? V_LEGATO : V_POLY;   /* mono presets keep the legato feel */
    if (sends) {   /* the power-on sounds' sends */
        static const uint8_t FX_DEF[4] = {0, 0, 28, 36};   /* (CHO 24 before the serial chain: a SHIMMER on all) */
        const preset_t *pr = &e->presets[pi];
        for (i = 0; i < 4u; i++)
            p[P_DIST + i] = (int16_t)(pr->fx[i] ? pr->fx[i] - 1 : FX_DEF[i]);
        if (p[P_DIST]) {
            p[P_ITYPE] = IT_SOFT;
            p[P_IA] = (int16_t)(p[P_DIST] * 13 / 16);
            p[P_DIST] = 0;
        }
    }
    if (e == &ENG_ANALOG2)                            /* ANALOG2: WAVE 2's values (eng_analog2.c) */
        a2_preset(p, pi);
    f = motion_guard();                               /* the audio ISR sees the old sound or the new one */
    memcpy(t->p, p, sizeof p);
    t->preset = (uint8_t)pi;
    panic_req |= (uint8_t)(1u << trk_index(t));       /* MONO/POLY may change: release what sounds */
    motion_unguard(f);
    fm6_track_loaded(t);                              /* FM6: the preset's patch (its SLOT; fm6_set_patch hands it
                                                       * over by a generation of its own) */
    load_end(t);
}
static void apply_preset_to(track_t *t, uint32_t pi) { preset_load_to(t, pi, 0); }

/* the engine's defaults and its first preset. The engine asked for and its own values go to the track in one piece
 * with the interrupts off (eight values): the ISR sees the old engine with its values or the new one with its own
 * (voice.c engine_block), never one with the other's, which index its tables; the preset comes after it, whole as
 * well (preset_load_to). Until M-Vave-OP1 the interrupts were off around the whole load, undo and motion included */
static void set_engine_of(track_t *t, uint32_t ei)
{
    const engine_t *e;
    uint32_t i, f;
    ei = eng_successor(ei % NENGINES);               /* (M-Vave-OP1: a retired engine asked for: its successor) */
    e = ENGINES[ei];
#if !FELUCCA_FM4
    if (ei % NENGINES == ENGI_DIGITAL) {             /* DIGITAL (retired): its first preset, as FM6 */
        fm4_load_preset(t, 0);
        return;
    }
#endif
    load_begin(t, UNDO_SOUND);
    f = motion_guard();                              /* (the nestable mask: fm1_irq.h; the preset's own swap below is
                                                      * guarded too, preset_load_to, so this section holds only the
                                                      * engine and its eight defaults) */
    t->eng_req = (uint8_t)(ei % NENGINES);
    for (i = 0; i < 8u; i++)
        t->p[P_E0 + i] = e->edit[i].def;
    motion_unguard(f);
    apply_preset_to(t, 0);
    load_end(t);
}

static void apply_preset(uint32_t pi) { apply_preset_to(TSEL, pi); }
static void set_engine(uint32_t ei) { set_engine_of(TSEL, ei); }

/* MIDI Program Change (1.5.1, #179 by renebohne): program n on track t, as the PRESETS list numbers the engine's sounds
 * from 0: its n-th preset, the aliases skipped (preset_orig), loaded as from there (the track's own settings kept, one
 * undo for a run of them). DRUM: its n-th KIT, the retired variants skipped (enum_orig); FM6: its presets (F1..F8),
 * then the voice bank's B1..B32 through SLOT as the knob loads them (fm6_poll; the rest of the sound stays), an empty
 * one ignored. A program past the last is ignored, not wrapped: a number is always the same sound */
static volatile uint8_t *const mpc_io = ui.mpc;
static void midi_pc_load(track_t *t, uint32_t n)
{
    uint32_t e = t->eng_req % NENGINES, k;
    if (e == ENGI_DRUM) {
        const param_desc_t *d = param_desc_of(e, P_E0);
        for (k = (uint32_t)d->min; k <= (uint32_t)d->max && (enum_orig(d, (int32_t)k) != (int32_t)k || n--); k++)
            ;
        if (k <= (uint32_t)d->max)
            t->p[P_E0] = (int16_t)k;
        return;
    }
    if (n >= preset_shown(e)) {
        int32_t s = (int32_t)(FM6_OWN + 1u + n - preset_shown(e));
        if (e == ENGI_FM6 && fm6_bank_slot(s) >= 0 && fm6_slot_ok(s))
            t->p[P_E7] = (int16_t)s;
        return;
    }
    for (k = 0; preset_orig(ENGINES[e], k) != k || n--; k++)   /* the n-th shown preset */
        ;
    apply_preset_to(t, k);
}
static void midi_pc_poll(void)                       /* main loop (ui_input) */
{
    uint32_t k, v;
    for (k = 0; k < NTRK; k++) {
        if (!ui.mpc[k])
            continue;
        fm1_irq_off();                               /* (the ISR may note another meanwhile) */
        v = ui.mpc[k];
        ui.mpc[k] = 0;
        fm1_irq_on();
        midi_pc_load(&trk[k], v & 127u);
        ui.force = 1;
    }
}

static void track_defaults(track_t *t)
{
    uint32_t i;
    for (i = 0; i < P_E0; i++)
        t->p[i] = TP[i].def;
    track_defaults_steps(t);
}

/* the name of the factory sound on t into b (n bytes): its preset's. M-Vave-OP1: a DRUM track's is its KIT's ("66 KIT",
 * "808 KIT" as the preset): DRUM has one preset, and a new project draws the kit (newproj.c). The footer and HOME
 * TRACKS show it; the PRESETS list lists the presets */
static void preset_name_of(const track_t *t, char *b, uint32_t n)
{
    const engine_t *e = ENGINES[t->eng_req % NENGINES];
    b[0] = 0;
    if (e == &ENG_DRUM) {
        const param_desc_t *d = &e->edit[0];
        str_cpy(b, d->names[clamp(t->p[P_E0], d->min, d->max)], n);
        str_cpy(b + str_len(b), " KIT", n - str_len(b));
    } else if (e->npresets) {
        str_cpy(b, e->presets[t->preset % e->npresets].name, n);
    }
}

/* switch engine (its defaults + first preset) and say so */
static void select_engine(uint32_t e)
{
    set_engine(e);
    ui_say("ENGINE ", ENGINES[TSEL->eng_req]->name);
    ui.force = 1;
}

/* the presets of every engine (in ENGINE_ORDER), then the used user presets, as one list (the PRESETS knob and the
 * PRESETS page browse it) */
static uint32_t preset_all_pos(uint32_t *total)          /* list index of the selected track's preset */
{
    uint32_t n = 0, cur = 0, e, r;
    for (r = 0; r < NENG_SHOWN; r++) {                  /* (engines.c ENGINE_ORDER) */
        const engine_t *en = ENGINES[e = eng_vis(r)];
        if (e == TSEL->eng_req)
            cur = n + preset_rank(en, preset_orig(en, TSEL->preset % (en->npresets ? en->npresets : 1u)));
        n += preset_shown(e);
    }
    if (user_of(TSEL) < UP_SLOTS)
        cur = n + up_rank(user_of(TSEL));
    *total = n + up_count();
    return cur;
}

/* list index n (< total) -> engine, *k its preset; NENGINES = user preset, *k its slot */
static uint32_t preset_all_at(uint32_t n, uint32_t *k)
{
    uint32_t e = 0, i, r;
    for (r = 0; r < NENG_SHOWN && n >= preset_shown(eng_vis(r)); r++)
        n -= preset_shown(eng_vis(r));
    if (r == NENG_SHOWN) {
        *k = up_nth(n);
        return NENGINES;
    }
    e = eng_vis(r);
    for (i = 0; preset_orig(ENGINES[e], i) != i || n--; i++)    /* the n-th shown preset */
        ;
    *k = i;
    return e;
}

/* PRESETS > LIST (KNOB 4): ALL, FAV (favorites.filter, as up to 1.1.5), or one category (1.2, Discussion #90: BASS ..
 * OTHER, category.c): the list mode 0 ALL, 1 FAV, 1 + CAT_* a category. The category is kept with the settings in a
 * byte no engine uses (ui_lcat: 0 = none; firmware before reads ALL there, and favorites.filter stays 0 / 1 for it, the
 * editor and backups); the PRESETS knob and page browse that list */
#define ui_lcat (favorites.factory[15][11])
#define LIST_N (1u + CAT_N)                              /* ALL FAV BASS LEAD PAD PLUCK KEYS DRUM FX OTHER */
static uint32_t list_mode(void) { return favorites.filter ? 1u : ui_lcat && ui_lcat < CAT_N ? 1u + ui_lcat : 0u; }
static void list_set(uint32_t m)
{
    favorites.filter = m == 1u;
    ui_lcat = (uint8_t)(m >= 2u && m < LIST_N ? m - 1u : 0u);
}
static const char *list_name(uint32_t m) { return m == 0u ? "ALL" : m == 1u ? "FAV" : CAT_NAME[(m - 1u) % CAT_N]; }
/* the category of list entry e, k (preset_all_at: NENGINES = user preset k) */
static uint32_t sound_cat(uint32_t e, uint32_t k) { return e == NENGINES ? up_cat(k) : preset_cat(e, k); }
/* the category of the sound track t plays: its user preset's, else its factory preset's (the NAME screen's default);
 * never CAT_NONE (up_cat_of, preset_cat: a sound without one is its engine's, cat_of_engine) */
static uint32_t track_cat(const track_t *t)
{
    uint32_t u = user_of(t);
    return u < UP_SLOTS ? up_cat(u) : preset_cat(t->eng_req % NENGINES, t->preset);
}
/* M-Vave-OP1 (user report: LIST on BASS, then the PRESETS knob on HOME turned a drum kit into a bass, and back only
 * into another bass): the list the PRESETS knob browses. On SAVE > PRESETS (the browser, its LIST shown on KNOB 4):
 * LIST as set. Everywhere else (HOME, the other pages, preset_step) the selected sound's own category, so a kit steps
 * through the kits, a bass through the basses, whatever LIST was left on; FAV, a list the player made, as set. The
 * stored LIST is not changed: the browser opens on it again */
static int browse_open(void) { return !ui.home && cur_page()->graph == GR_BROWSE; }
static uint32_t list_view(void) { return favorites.filter || browse_open() ? list_mode() : 1u + track_cat(TSEL); }
static int list_keep(uint32_t m, uint32_t e, uint32_t k)   /* list entry e, k is in list m (list_mode's numbers) */
{
    return m == 1u ? favorite_has(e, k) : m ? sound_cat(e, k) == m - 1u : 1;
}

static uint32_t preset_pos(uint32_t *total)
{
    uint32_t all, current = preset_all_pos(&all), n = 0, pos = 0xFFFFFFFFu, m = list_view();
    if (!m) { *total = all; return current; }
    for (uint32_t i = 0; i < all; i++) {
        uint32_t k, e = preset_all_at(i, &k);
        if (!list_keep(m, e, k)) continue;
        if (i == current) pos = n;
        n++;
    }
    *total = n;
    return pos == 0xFFFFFFFFu ? n : pos; /* current sound need not be in the list */
}
static uint32_t preset_at(uint32_t n, uint32_t *k)
{
    uint32_t all, m = list_view();
    if (!m) return preset_all_at(n, k);
    preset_all_pos(&all);
    for (uint32_t i = 0; i < all; i++) {
        uint32_t e = preset_all_at(i, k);
        if (list_keep(m, e, *k) && !n--) return e;
    }
    *k = UP_SLOTS;
    return NENGINES;
}
static int preset_favorite(void)
{
    uint32_t k = user_of(TSEL);
    return favorite_has(k < UP_SLOTS ? NENGINES : TSEL->eng_req,
                                        k < UP_SLOTS ? k : TSEL->preset);
}
/* #197: a settings change made by a knob (PRESETS > LIST, the FAV mark on PRESETS and in the EDIT layer) is written
 * later, as MENU's are when it closes: a write erases a flash sector with the interrupts off (~40 ms), which stops the
 * LED scan (every LED but one column's goes dark: a flash of the whole panel) and the audio. Written once the view it
 * was made in is left (another page, HOME, a layer opened or let go, the MENU) or after SET_LATER_MS without panel
 * input (ui.c scrn.idle; the autosave's wait), never on every detent; settings_poll still waits for the transport */
#define SET_LATER_MS 10000u
static struct { uint8_t on, page, home, layer; } set_later __attribute__((section(".pool")));   /* (.bss as before) */
static void settings_later(void)
{
    set_later.on = 1;
    set_later.page = ui.page;
    set_later.home = ui.home;
    set_later.layer = ui.layer;
}
static void settings_later_poll(void)                  /* ui_input, every pass */
{
    if (set_later.on && (set_later.page != ui.page || set_later.home != ui.home || set_later.layer != ui.layer ||
                         ui.menu || fm1_ms - scrn.idle >= SET_LATER_MS)) {
        set_later.on = 0;
        settings_save();
    }
}
static void preset_mark(int on)
{
    uint32_t k = user_of(TSEL);
    if (favorite_set(k < UP_SLOTS ? NENGINES : TSEL->eng_req, k < UP_SLOTS ? k : TSEL->preset, on)) {
        ui.force = 1;
        settings_later();
    }
}

/* the pattern the selected track's sound suggests: its index in the SAVE > PHRASES list, or -1. A factory
 * preset's PAT(n); a user preset that holds a pattern: that one ("U07") */
static int32_t preset_pat_hint(void)
{
    const engine_t *e = ENGINES[TSEL->eng_req % NENGINES];
    uint32_t u = user_of(TSEL);
    if (u < UP_SLOTS)
        return up_has_pat(u) ? (int32_t)(NPATTERNS + up_pat_rank(u)) : -1;
    if (!e->npresets)
        return -1;
    u = e->presets[TSEL->preset % e->npresets].pat;
    return u && u <= NPATTERNS ? (int32_t)u - 1 : -1;
}

static void preset_hinted(void)                     /* after a sound load: SAVE > PHRASES starts at the suggested pattern */
{
    int32_t h;
    if ((h = preset_pat_hint()) >= 0)
        ui.ppick = (uint8_t)h;
    ui.force = 1;
}

static void preset_go(uint32_t n)                    /* load list index n into the selected track (the sound only) */
{
    uint32_t k, e = preset_at(n, &k);
    if (e == NENGINES) {
        up_load(k);
    } else {
        if (e != TSEL->eng_req)
            select_engine(e);
        apply_preset(k);
    }
    preset_hinted();
}

/* the EDIT layer's KNOB 2 (ui_layer.c): the selected track's engine only: its factory presets, then the used user presets
 * made with it (slot order). List index of the current sound; *total the length */
static uint32_t eng_list_pos(uint32_t *total)
{
    const engine_t *en = ENGINES[TSEL->eng_req % NENGINES];
    uint32_t e = TSEL->eng_req % NENGINES, np = preset_shown(e), u = user_of(TSEL), k, n = 0;
    uint32_t cur = np ? preset_rank(en, preset_orig(en, TSEL->preset % en->npresets)) : 0u;   /* (#124: the aliases
                                        * skipped, as on PRESETS: SAMPLE 1 loads as 0, so counting it stuck KNOB 2) */
    for (k = 0; k < UP_SLOTS; k++)
        if (up_used(k) && up_engine(k) == e) {
            if (k == u)
                cur = np + n;
            n++;
        }
    *total = np + n;
    return cur;
}

static void eng_list_step(int32_t direction)         /* the next / previous sound of the engine (wraps) */
{
    uint32_t total, cur = eng_list_pos(&total), e = TSEL->eng_req % NENGINES, np = preset_shown(e), k, n;
    if (total < 2u)
        return;
    n = (cur + (direction > 0 ? 1u : total - 1u)) % total;
    if (n < np) {
        for (k = 0; preset_orig(ENGINES[e], k) != k || n--; k++)   /* the n-th shown preset */
            ;
        apply_preset(k);
    } else {
        n -= np;
        for (k = 0; k < UP_SLOTS; k++)
            if (up_used(k) && up_engine(k) == e && !n--) {
                up_load(k);
                break;
            }
    }
    preset_hinted();
}

static void preset_step(int32_t direction)
{
    uint32_t total, cur = preset_pos(&total);
    if (!total) { ui_message(list_view() == 1u ? "NO FAVORITES" : "NO SOUNDS IN LIST"); return; }
    preset_go(cur >= total ? (direction > 0 ? 0 : total - 1) :
              (cur + (direction > 0 ? 1u : total - 1u)) % total);
}

/* Seven display rows. FAV and a category use a bounded window, not a repeating carousel.
 * Return total for an empty row; a current sound not in the list shows the start. */
static uint32_t preset_visible(uint32_t cur, uint32_t total, uint32_t row)
{
    uint32_t first, last;
    if (!total || row >= 7u) return total;
    if (!list_view())
        return (cur + total * 4u + row - 3u) % total;
    first = cur < total && cur > 3u ? cur - 3u : 0u;
    last = total > 7u ? total - 7u : 0u;
    if (first > last) first = last;
    return first + row < total ? first + row : total;
}

/* HOME: the track KNOB k edits (MENU > HOME LEVELS, 1.5: track k; else the selected one) and what: the engine's four
 * main parameters, or (LEVELS) the track's LEVEL, as the GLO layer's knobs */
static track_t *home_trk(uint32_t k) { (void)k; return TSEL; }
static const param_desc_t *home_param(uint32_t k, int16_t **vp)
{
    uint32_t id = ENGINES[TSEL->eng_req % NENGINES]->knob[k & 3u];
    *vp = &home_trk(k)->p[id];
    return track_desc(home_trk(k), id);
}

/* select track i (KNOB 1 on TRACKS, the editor): its sound, pages and pattern from now on */
static void track_select(uint32_t i)
{
    uint32_t f;
    if (i >= NTRK || i == song.sel)
        return;
    song.sel = (uint8_t)i;
    for (f = 0; f < FAM_COUNT; f++)              /* M-Vave-OP1: another track opens each family at its first page (FX: */
        if (ui.home || f != cur_page()->fam)     /* SEND), not where the last track was left; the family shown stays */
            ui.fam_last[f] = 0;
    ui.entry_open = 0;
    ui.hot_t = 0;
    ui.ev_keep = 0;                              /* (AUTOMATION: a row kept at its default was the other track's) */
    ui.cursor = 0;
    ui.bank = 0;
    sync_reload = 1;
    ui.force = 1;
}

#include "ui_events.c"                            /* SEQ > AUTOMATION: locks, events, CHANCE, RATCH as a list (an action page) */
#include "midi_learn.c"                           /* MIDI LEARN (1.5): GLO + D4, a knob, a CC */

/* ---------------------------------------------------- action pages --- */
/* Pages whose purpose is an action (SAVE > USER, PHRASES, PROJECT, TOOLS, SEQ > AUTOMATION): the knobs pick,
 * OCT+ does it, OCT- cancels the picked action or goes HOME (ui_input.c). There OCT- / OCT+ do not
 * shift the octave */
static int go_id(uint32_t id) { return id == G_LOAD || id == G_SAVE || id == G_CLRSEQ || id == G_INITSND; }

static uint32_t act_cols(void)                   /* the columns that are actions, a bit each; 0 = not such a page */
{
    const page_t *pg = cur_page();
    uint32_t c, m = 0;
    if (ui.home)
        return 0;
    if (page_ops(pg)->acts)                      /* M-Vave-OP1: the page's (AUTOMATION, SONG, PHRASES: ui_pages.c) */
        return page_ops(pg)->acts;
    if (page_ops(pg)->flags & PG_SLOTS)
        return 0;                                /* M-Vave-OP1: PROJECT, USER: the keys and OCT+ / OCT- (slots_keys) */
    if (pg->scope == SC_GLOBAL)
        for (c = 0; c < 4u; c++)
            if (go_id(pg->id[c]))
                m |= 1u << c;
    return m;
}

/* the action OCT+ does: its column + 1, 0 = none picked yet (PHRASES has LOAD only) */
static uint32_t act_col(void)
{
    return !ui.home && page_ops(cur_page())->act_col ? page_ops(cur_page())->act_col : ui.act;   /* (the page's: ui_pages.c) */
}

static const char *act_name(uint32_t c)          /* column c's action (the footer hint) */
{
    uint32_t id = cur_page()->id[c & 3u];
    if (page_ops(cur_page())->act_name)            /* M-Vave-OP1: the page's (ui_pages.c) */
        return page_ops(cur_page())->act_name(c);
    return id == G_CLRSEQ ? "CLEAR" : id == G_INITSND ? "INIT" : id == G_LOAD ? "LOAD" : "SAVE";
}

/* the picked action would do something now (OCT+ breathes): another pattern, a used slot, stopped for
 * a flash write, steps to clear */
static int act_ready(void)
{
    uint32_t c = act_col(), id;
    if (!c--)
        return 0;
    if (page_ops(cur_page())->act_ready)                /* M-Vave-OP1: the page's (ui_pages.c) */
        return page_ops(cur_page())->act_ready(c);
    id = cur_page()->id[c & 3u];
    if (id == G_LOAD)
        return project_used((uint32_t)song.g[G_SLOT] - 1u);
    if (id == G_SAVE)
        return !song.playing;
    if (id == G_CLRSEQ)
        return !seq_is_empty(TSEL);
    return 1;
}
