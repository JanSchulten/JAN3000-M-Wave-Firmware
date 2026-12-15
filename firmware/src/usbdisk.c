/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 M-Vave-OP1 contributors */
/* M-Vave-OP1, MENU > SYSTEM > USB DISK: the FM-1 shows itself as a USB drive (read-only) whose files are its projects,
 * so a phone's Files app or a computer copies them out without any app (usb.c msc on vdisk.c's made-up disk):
 *   README.TXT    what is on the disk: the slots and their names, the firmware
 *   CURRENT.FM1   the music as it is now (written into the autosave first: what a power-on with RESTORE LAST brings)
 *   PROJ_A.FM1 .. PROJ_D.FM1   the project slots that hold one
 * A .FM1 file (FM1X, below) holds the flash as it is, object by object: each one's commit record and payload from its
 * sector's start (storage.c: the record at 0, the payload from 256), its flash offset with it. So nothing is converted,
 * whatever the format: a reader (the browser emulator, web/emu: the same firmware) writes the bytes back where they
 * were and loads the slot, or boots into the autosave. The objects: the project (or the autosave), its extras
 * (opstore.c: FX TRACKS, KEY, the steps 65..128, the scene song ..), its scenes' set, and what a project's sound may
 * need besides: the settings (TUNE's neighbours, SPEAKER EQ ..), the user sample USR1, FM6's voice bank. An object
 * that is not there (never written, damaged) is left out.
 * The disk is made once, when USB DISK starts (CRCs of what is read: a few hundred KB through XIP), then it only reads:
 * nothing writes the flash while it is on (this loop holds the main loop, as CALIBRATION does: the transport stopped,
 * no autosave, no editor). Any button or key ends it: USB comes back as MIDI + audio (+ the console). */
#ifndef DISK_FLASH
#define DISK_FLASH(off) fm1_xip_ptr(off)        /* host tests: their NOR image */
#endif
#include "fm1x.c"                               /* the FM1X file: its header and entries (the editor's FM1_GET reads the
                                                 * same files over MIDI: editor_fm1.c) */
#define DISK_NF FM1X_NF                         /* CURRENT + A..D */

#ifndef USBDISK_SCREEN_ONLY                     /* (tests/vdisk_screen_test.c: the screen alone, on the UI harness) */
/* file k (0 CURRENT, 1..4 slot A..D) into vd: its header, its entries, their bytes */
static void dsk_file(uint32_t k, const char *fname, const char *pname)
{
    static const uint8_t pad[4];
    fm1x_hdr_t *h = &dsk.h[k];
    fm1x_ent_t *e = dsk.e[k];
    uint32_t i;
    if (!dsk_head(k, pname))
        return;                                 /* (no project: no file) */
    if (vd_begin(fname))
        return;
    vd_add(h, sizeof *h);
    vd_add(e, h->n * (uint32_t)sizeof *e);
    for (i = 0; i < h->n; i++) {
        vd_add(DISK_FLASH(e[i].off), e[i].len);
        vd_add(pad, ((e[i].len + 3u) & ~3u) - e[i].len);
    }
    vd_end();
}
static void dsk_line(char *b, uint32_t n, const char *s)   /* append s to b (n its room) */
{
    uint32_t l = str_len(b);
    str_cpy(b + l, s, n - l);
}
/* the disk: README first, then the music now, then the slots */
static void dsk_make(void)
{
    static const char *const FN[DISK_NF] = {"CURRENT.FM1", "PROJ_A.FM1", "PROJ_B.FM1", "PROJ_C.FM1", "PROJ_D.FM1"};
    char *r = dsk.readme, pn[4][PROJ_NAME_LEN + 1u];
    uint32_t k, n = sizeof dsk.readme, used = 0;
    memset(pn, 0, sizeof pn);
    for (k = 0; k < 4u; k++)
        if (project_used(k)) {                  /* (its name: proj_scratch, as project_used leaves it) */
            used |= 1u << k;
            memcpy(pn[k], proj_scratch.name, PROJ_NAME_LEN);
        }
    r[0] = 0;
    dsk_line(r, n, "M-Vave-OP1 " FELUCCA_VERSION " (based on Felucca): USB DISK, read only\r\n\r\n");
    dsk_line(r, n, "CURRENT.FM1  the music as it is now");
    for (k = 0; k < 5u; k++) {
        const char *p = k ? pn[k - 1u] : proj_name;
        char l[24] = "PROJ_A.FM1   project A";
        if (k && !((used >> (k - 1u)) & 1u))
            continue;
        if (k) {
            l[5] = l[21] = (char)('A' + k - 1u);
            dsk_line(r, n, l);
        }
        if (p[0]) {
            dsk_line(r, n, ": ");
            dsk_line(r, n, p);
        }
        dsk_line(r, n, "\r\n");
    }
    dsk_line(r, n, "\r\nA .FM1 file is a project as the FM-1 keeps it in its flash (FM1X: firmware/src/usbdisk.c).\r\n");
    vd_clear();
    if (!vd_begin("README.TXT")) {
        vd_add(r, str_len(r));
        vd_end();
    }
    dsk_file(0, FN[0], proj_name);
    for (k = 0; k < 4u; k++)
        if ((used >> k) & 1u)
            dsk_file(k + 1u, FN[k + 1u], pn[k]);
    dsk.made = 1;
}
#endif

#ifndef USBDISK_NO_SCREEN                       /* (tests/vdisk_test.c: the disk alone) */
/* ---- the USB DISK screen and its loop (MENU > USB DISK, ui_menu.c) ---- */
static void dsk_title(void)
{
    static const char *const FN[DISK_NF] = {"CURRENT.FM1", "PROJ_A.FM1", "PROJ_B.FM1", "PROJ_C.FM1", "PROJ_D.FM1"};
    uint32_t k, y = 76;
    lcd_fill(0, 0, 240, 240, T_BG);
    {   /* the title with its icon, centred together (as CALIBRATION's) */
        const char *t = "USB DISK";
        int32_t x = (240 - (16 + 6 + text_w(&AF_M, t))) / 2;
        cv_begin(240, 24, T_BG);
        GFX_HOOK_ALIGN(0, 0, 240, 0, AL_H | AL_N(2), "usb disk title centred");
        GFX_HOOK_ALIGN(0, HEAD_MY + AF_M_CAP_Y, 0, HEAD_MY + AF_M_CAP_Y + AF_M_CAP_H, AL_V | AL_PASS,
                       "header icon on its title's line");
        cv_icon_mid(x, 12, 16, ICON_X_FOLDER, T_THEME, T_BG);
        cv_text(x + 22, HEAD_MY, &AF_M, t, T_TEXT);
        cv_blit(0, 5);
    }
    draw_text_box(0, 32, 240, &AF_S, "CONNECT A PHONE OR A COMPUTER", T_MID, 1);
    lcd_fill(16, 56, 208, 1, T_LINE);
    for (k = 0; k < DISK_NF; k++)               /* the files the disk has (README.TXT besides) */
        if (dsk.h[k].n) {
            char l[32];
            str_cpy(l, FN[k], sizeof l);
            if (dsk.h[k].name[0]) {
                str_cpy(l + str_len(l), "  ", sizeof l - str_len(l));
                str_cpy(l + str_len(l), dsk.h[k].name, sizeof l - str_len(l));
            }
            draw_text_box(0, y, 240, &AF_S, l, T_TEXT, 1);
            y += 18;
        }
    lcd_fill(16, 172, 208, 1, T_LINE);
    draw_text_box(0, 206, 240, &AF_S, "ANY BUTTON: BACK", T_DIM, 1);
}
static void dsk_status(const char *s)
{
    lcd_fill(0, 180, 240, 20, T_BG);
    draw_text_box(0, 180, 240, &AF_M, s, T_THEME, 1);
}
#if !defined USBDISK_NO_RUN && !defined USBDISK_SCREEN_ONLY
static void usb_disk_run(void)
{
    uint32_t t = 0, reads = 0, t_read = 0;
    const char *shown = 0;
    ed_flash_stop();                            /* (the transport stopped: an autosave's erase is not heard) */
    if (flash_ok && autosave_sig() != as.saved)
        autosave_write(autosave_sig());         /* CURRENT.FM1: the music as it is now */
    dsk_make();
    scr_wake_now();
    dsk_title();
    usb_disk_switch(1);                         /* (off the bus now; attached as the disk within a second) */
    while (fm1_in.buttons)                      /* OCT+ that started it let go first */
        fm1_wdt_feed();
    fm1_input_edges(0);
    for (;;) {
        const char *s;
        fm1_wdt_feed();
        usb_retry(fm1_ms);
        if (fm1_input_edges(0) || fm1_in.notes)
            break;
        if (fm1_ms - t < 100u)
            continue;
        t = fm1_ms;
        if (msc.reads != reads) {
            reads = msc.reads;
            t_read = fm1_ms;
        }
        s = msc.ejected ? "EJECTED: UNPLUG" : !usb.config || usb.suspended ? "WAITING FOR USB" :
            fm1_ms - t_read < 400u ? "READING" : "CONNECTED";
        if (s != shown)
            dsk_status(s);
        shown = s;
    }
    usb_disk_switch(0);                         /* MIDI + audio again (usb_retry, from the main loop) */
    dsk.made = 0;
    while (fm1_in.buttons || fm1_in.notes)
        fm1_wdt_feed();
    fm1_input_edges(0);
    fm1_input_note_edges();
    lcd_fill(0, 0, 240, 240, T_BG);
    ui.force = 1;
    ui_message("USB DISK OFF");
}
#endif
#endif
