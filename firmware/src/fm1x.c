/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 M-Vave-OP1 contributors */
/* M-Vave-OP1, the .FM1 file (FM1X): a project as the FM-1 keeps it in its flash, object by object: each one's commit
 * record and payload from its sector's start (storage.c: the record at 0, the payload from 256), its flash offset with
 * it. So nothing is converted, whatever the format: a reader (the browser emulator, web/emu: the same firmware) writes
 * the bytes back where they were and loads the slot, or boots into the autosave. The objects: the project (or the
 * autosave), its extras (opstore.c: FX TRACKS, KEY, the steps 65..128, the scene song ..), its scenes' set, and what a
 * project's sound may need besides: the settings (TUNE's neighbours, SPEAKER EQ ..), the user sample USR1, FM6's voice
 * bank. An object that is not there (never written, damaged) is left out.
 * Two ways out of the device, the same bytes: MENU > USB DISK's files (usbdisk.c) and the editor's FM1_GET over MIDI
 * (editor_fm1.c), which reads them piece by piece (fm1x_read); FM1_PUT takes a file's project, extras and scenes back
 * into a slot. Here: the header and the entries of file k (dsk_head), made from the flash as it is. Main loop only. */
#ifndef FM1X_C
#define FM1X_C
#define FM1X_VER 1u
#define FM1X_NENT 6u
#define FM1X_NF 5u                              /* the files: CURRENT + A..D */
typedef struct {
    uint8_t magic[4];                           /* "FM1X" */
    uint16_t ver, n;                            /* FM1X_VER; the entries */
    uint32_t size;                              /* the whole file */
    uint8_t slot, rsv0[3];                      /* 0..3 project A..D; 4 the music as it is now (the autosave) */
    char fw[16];                                /* FELUCCA_VERSION */
    char name[16];                              /* the project's name, 0-padded ("" none) */
    uint32_t tcrc;                              /* CRC-32 of the entries that follow */
    uint8_t rsv[12];
} fm1x_hdr_t;
typedef struct {
    uint8_t tag[4];                             /* PROJ XTRA SCNS SETS SMP1 FMVB */
    uint32_t off, len, crc;                     /* the flash extent [off, off + len) and its CRC-32; its bytes follow the
                                                 * table in the entries' order, each padded to 4 */
} fm1x_ent_t;
_Static_assert(sizeof(fm1x_hdr_t) == 64u && sizeof(fm1x_ent_t) == 16u, "FM1X layout");
static struct {
    fm1x_hdr_t h[FM1X_NF];
    fm1x_ent_t e[FM1X_NF][FM1X_NENT];
    char readme[640];
    uint8_t made;                               /* the disk is made: usb.c may show it */
} dsk __attribute__((section(".pool")));

#ifndef USBDISK_SCREEN_ONLY                     /* (tests/vdisk_screen_test.c: the screen alone, on the UI harness) */
static uint32_t dsk_crc(uint32_t off, uint32_t len)   /* the extent's CRC as it is in flash */
{
    uint8_t b[256];
    uint32_t at, crc = 0xFFFFFFFFu, n;
    for (at = 0; at < len; at += n) {
        n = len - at < sizeof b ? len - at : (uint32_t)sizeof b;
        st_read(off + at, b, n);
        crc = st_crc32_add(crc, b, n);
    }
    return ~crc;
}
static void dsk_ent(fm1x_hdr_t *h, fm1x_ent_t *e, const char *tag, uint32_t off, uint32_t len)
{
    fm1x_ent_t *x = &e[h->n];
    if (!len || h->n >= FM1X_NENT)
        return;
    memcpy(x->tag, tag, 4);
    x->off = off;
    x->len = len;
    x->crc = dsk_crc(off, len);
    h->n++;
}
/* a storage object's current copy as an extent: its sector's start, the record and its payload; 0 none */
static uint32_t dsk_obj(uint32_t obj, uint32_t *off)
{
    st_hdr_t h;
    int c = st_current(obj, &h);
    if (c < 0)
        return 0;
    *off = st_sector(obj, (uint32_t)c);
    return ST_PAYLOAD_OFF + h.len;
}
static uint32_t dsk_scenes(uint32_t s, uint32_t *off)   /* scene set s's newest whole copy (opstore.c) */
{
    st_hdr_t h;
    uint32_t seq;
    int c = scb_newest(s, &h, &seq);
    if (c < 0)
        return 0;
    *off = SCB_BASE(s, (uint32_t)c);
    return ST_PAYLOAD_OFF + h.len;
}
/* file k's (0 CURRENT, 1..4 slot A..D) header and entries, pname its project's name; its size, 0 no project: no file */
static uint32_t dsk_head(uint32_t k, const char *pname)
{
    fm1x_hdr_t *h = &dsk.h[k];
    fm1x_ent_t *e = dsk.e[k];
    uint32_t off = 0, len, i, size;
    memset(h, 0, sizeof *h);
    memcpy(h->magic, "FM1X", 4);
    h->ver = FM1X_VER;
    h->slot = (uint8_t)(k ? k - 1u : 4u);
    str_cpy(h->fw, FELUCCA_VERSION, sizeof h->fw);
    str_cpy(h->name, pname, sizeof h->name);
    len = dsk_obj(k ? OBJ_PROJECT0 + k - 1u : OBJ_AUTOSAVE, &off);
    if (!len)
        return 0;
    dsk_ent(h, e, "PROJ", off, len);
    len = dsk_obj(k ? OBJ_XPROJ0 + k - 1u : OBJ_XAUTO, &off);
    dsk_ent(h, e, "XTRA", off, len);
    len = dsk_scenes(k ? k - 1u : 4u, &off);
    dsk_ent(h, e, "SCNS", off, len);
    len = dsk_obj(OBJ_SETTINGS, &off);
    dsk_ent(h, e, "SETS", off, len);
    {                                           /* USR1, as the editor's backup takes it (editor_backup.c id 32) */
        const smp_user_hdr_t *sh = (const smp_user_hdr_t *)smp_user_xip(0);
        if (usr_nz[0] && sh->magic == SMP_USER_MAGIC && sh->data_len <= SMP_USER_SIZE - SMP_USER_DATA)
            dsk_ent(h, e, "SMP1", SMP_USER_BASE, SMP_USER_DATA + sh->data_len);
    }
    {
        st_hdr_t vh;
        if (fvb_valid(FVB_HOME, 0, &vh) == 0)
            dsk_ent(h, e, "FMVB", FVB_HOME, FVB_INFO + FVB_LEN);
    }
    size = sizeof *h + h->n * (uint32_t)sizeof *e;
    for (i = 0; i < h->n; i++)
        size += (e[i].len + 3u) & ~3u;
    h->size = size;
    h->tcrc = st_crc32(e, h->n * (uint32_t)sizeof *e);
    return size;
}
/* n bytes of file k from its byte at: the header, the entries, then each entry's bytes from the flash, padded to 4.
 * The caller keeps [at, at + n) inside the file (dsk.h[k].size) */
static void fm1x_read(uint32_t k, uint32_t at, uint8_t *out, uint32_t n)
{
    const fm1x_hdr_t *h = &dsk.h[k];
    const fm1x_ent_t *e = dsk.e[k];
    uint32_t base = 0, i, tab = h->n * (uint32_t)sizeof *e;
    memset(out, 0, n);                          /* (the padding) */
    for (i = 0; i < h->n + 2u; i++) {
        uint32_t len = i == 0u ? (uint32_t)sizeof *h : i == 1u ? tab : e[i - 2u].len;
        uint32_t lo = at > base ? at : base, hi = at + n < base + len ? at + n : base + len;
        if (lo < hi) {
            if (i < 2u)
                memcpy(out + (lo - at), (i ? (const uint8_t *)e : (const uint8_t *)h) + (lo - base), hi - lo);
            else
                st_read(e[i - 2u].off + (lo - base), out + (lo - at), hi - lo);
        }
        base += (len + 3u) & ~3u;
    }
}
#endif
#endif
