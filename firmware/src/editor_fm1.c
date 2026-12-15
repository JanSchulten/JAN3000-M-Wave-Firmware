/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 M-Vave-OP1 contributors */
/* M-Vave-OP1, the editor's .FM1 transfer (cmds 80, 81; INFO `59 01 3`): MENU > USB DISK's files (fm1x.c) read over
 * MIDI, and a file's project, extras and scenes written back into a slot, so a phone or a computer keeps whole
 * projects and hands them back (web/library). The full backup (editor_backup.c) carries the projects alone: one put
 * back that way has lost its FX TRACKS, its steps 65..128 and its scenes (opstore.c: they belong to the project as
 * written, its id).
 *   FM1_GET  op 0: the files as they are now (the transport stopped, the music written into the autosave first, as USB
 *            DISK does): each one's size, 0 none. op 1: a piece of one.
 *   FM1_PUT  a slot's parts, one after the other: 0 PROJ first (the project's payload, checked and stored as the
 *            backup's PUT stores one; size 0 empties the slot), then 1 XTRA and 2 SCNS (their payloads as the file
 *            holds them; size 0: the slot's are not this project's any more). The extras and the scenes name their
 *            project by its id, the CRC of its payload as written: here that is the id of the project as this firmware
 *            stored it (a project of an older format is written as today's), so both are re-tagged on their way in, as
 *            a rename re-tags them. PROJ and XTRA wait in the backup's staging RAM until their commit; the scenes
 *            (up to two sectors) go page by page into the copy that is not the set's newest, their commit record last:
 *            a transfer torn anywhere leaves what was there in charge.
 * Requests name files, slots and parts, never flash addresses. Main loop only. */
enum { ED_FM1_GET = 80, ED_FM1_PUT };
enum { F1_PROJ, F1_XTRA, F1_SCNS, F1_PARTS };
static struct {
    uint8_t listed, list_gen;                   /* FM1_GET: the files are made; proj_wire_gen then */
    uint8_t put, slot, part, gen;               /* FM1_PUT: a part is open; its slot, which, proj_wire_gen at its begin */
    uint8_t chain;                              /* the slot whose PROJ this session stored (0xFF none): XTRA, SCNS follow */
    uint8_t copy;                               /* SCNS: the copy being written */
    uint32_t usb, list_usb, ms;                 /* usb.resets at the begin / the list; the last request */
    uint32_t len, crc, pos;                     /* the open part: its size and CRC as announced, the bytes taken */
    uint32_t run_in, run_st;                    /* SCNS: the running CRCs of the bytes as sent / as stored (re-tagged) */
    uint32_t seq;                               /* SCNS: the set's newest sequence number */
    uint32_t was, id;                           /* the project's id in the file / as stored here */
} f1 = {.chain = 0xFFu};

static uint32_t ed_fm1_list(void)
{
    char pn[PROJ_NAME_LEN + 1u];
    uint32_t k;
    if (ed_flash_stop())
        return 3;
    if (!flash_ok)
        return 4;
    if (autosave_sig() != as.saved)
        autosave_write(autosave_sig());         /* CURRENT.FM1: the music as it is now */
    dsk_head(0, proj_name);
    for (k = 0; k < 4u; k++) {
        memset(pn, 0, sizeof pn);
        memset(&dsk.h[k + 1u], 0, sizeof dsk.h[0]);
        if (!project_used(k))                   /* (its name: proj_scratch, as project_used leaves it) */
            continue;
        memcpy(pn, proj_scratch.name, PROJ_NAME_LEN);
        dsk_head(k + 1u, pn);
        fm1_wdt_feed();
    }
    f1.listed = 1; f1.list_gen = proj_wire_gen; f1.list_usb = usb.resets;
    return 0;
}
/* the scene set s is not project id's any more: its copies that say so lose their commit record */
static uint32_t ed_fm1_noscenes(uint32_t s, uint32_t id)
{
    st_hdr_t h;
    uint32_t seq, i;
    for (i = 0; i < 2u; i++) {
        int c = scb_newest(s, &h, &seq);
        if (c < 0 || h.rsv[0] != id)
            break;
        if (st_erase(SCB_BASE(s, (uint32_t)c)))
            return 4;
    }
    return 0;
}
static uint32_t ed_fm1_commit(void)
{
    uint8_t *raw = ED_BK_RAW;
    uint32_t s = f1.slot;
    if (f1.pos != f1.len)
        return 2;
    if (f1.part == F1_SCNS) {
        st_hdr_t h, chk;
        uint32_t base = SCB_BASE(s, f1.copy);
        if (!f1.len)
            return ed_fm1_noscenes(s, f1.id);
        if (~f1.run_in != f1.crc)
            return 2;                           /* (no commit record: the copy written counts for nothing) */
        h.magic = ST_MAGIC;
        h.type = OBJ_SCENES;
        h.slot = f1.copy;
        h.seq = f1.seq + 1u;
        h.len = f1.len;
        h.crc = ~f1.run_st;
        h.rsv[0] = f1.id;
        h.rsv[1] = 0xFFFFFFFFu;
        h.hcrc = st_crc32(&h, sizeof h - 4u);
        if (st_prog(base, &h, sizeof h) || scb_head(s, f1.copy, &chk) || chk.seq != h.seq ||
            scb_crc(s, f1.copy, f1.len) != h.crc)
            return 4;
        return 0;
    }
    if (f1.gen != proj_wire_gen)                /* (a project save / load reused the staging RAM) */
        return 5;
    if (st_crc32(raw, f1.len) != f1.crc)
        return 2;
    if (f1.part == F1_PROJ) {
        f1.was = f1.crc;
        if (f1.len) {                           /* an older format becomes FUN10 inside its ranges */
            if (!proj_import(&proj_scratch, raw, (int)f1.len))
                return 2;
            proj_bound(&proj_scratch);
            if (!proj_pack((project_store_t *)raw, &proj_scratch))
                return 2;
            f1.len = sizeof(project_store_t);
        }
        if (st_save(OBJ_PROJECT0 + s, raw, f1.len))
            return 4;
        memset(&proj_slot[s], 0, sizeof proj_slot[0]);
        memcpy(&proj_slot[s], raw, f1.len);
        if (proj_cur == s) {                    /* (another project there now: the music keeps its name) */
            proj_cur = PROJ_NO_SLOT;
            pat_from_set(0);
        }
        f1.id = f1.len ? xtra_id(raw, f1.len) : 0u;
        f1.chain = (uint8_t)s;
        sync_reload = 1; ui.force = 1;
        return 0;
    }
    if (f1.len) {                               /* XTRA: this project's, under its id here */
        proj_xtra_t *x = (proj_xtra_t *)raw;
        if (x->magic != XTRA_MAGIC || x->size < XTRA_V1 || !f1.was || x->proj != f1.was || !f1.id)
            return 2;
        x->proj = f1.id;
    }
    if (st_save(OBJ_XPROJ0 + s, raw, f1.len))
        return 4;
    memset(&xtra_slot[s], 0, sizeof xtra_slot[0]);
    memcpy(&xtra_slot[s], raw, f1.len < sizeof xtra_slot[0] ? f1.len : sizeof xtra_slot[0]);
    return 0;
}
static uint32_t ed_fm1_write(const uint8_t *a, uint32_t n)
{
    /* the arguments first: a malformed request never stops the transport */
    if (!n || a[0] > 3u)
        return 1;
    if (a[0] == 0u) {
        uint32_t len;
        if (n != 13u || a[1] > 3u || a[2] >= F1_PARTS || a[7] > 15u || a[12] > 15u)
            return 1;
        len = ed_bk_r32(a + 3);
        if ((a[2] == F1_PROJ && len && !proj_store_len(len)) ||
            (a[2] == F1_XTRA && len && (len < XTRA_V1 || len > ED_BK_MAX || len > ST_PAYLOAD_MAX)) ||
            (a[2] == F1_SCNS && len && (len < sizeof(scb_hdr_t) || len > SCB_ROOM)))
            return 1;
        if (a[2] != F1_PROJ && (f1.chain != a[1] || f1.usb != usb.resets))
            return 5;                           /* (its project first, in this session) */
        if (ed_flash_stop())
            return 3;
        if (!flash_ok)
            return 4;
        if (a[2] == F1_PROJ)
            f1.chain = 0xFFu;
        ed_bk_valid = 0; ed_bk_put = 0;         /* (the backup's staging RAM is this transfer's now) */
        f1.put = 1; f1.slot = a[1]; f1.part = a[2]; f1.len = len; f1.crc = ed_bk_r32(a + 8); f1.pos = 0;
        f1.gen = ++proj_wire_gen;
        f1.usb = usb.resets; f1.ms = fm1_ms;
        f1.run_in = f1.run_st = 0xFFFFFFFFu;
        if (a[2] == F1_SCNS && len) {           /* the copy that is not the newest, erased */
            st_hdr_t h;
            int c = scb_newest(f1.slot, &h, &f1.seq);
            f1.copy = c == 0 ? 1u : 0u;
            if (st_erase(SCB_BASE(f1.slot, f1.copy)) || st_erase(SCB_BASE(f1.slot, f1.copy) + ST_SECTOR)) {
                f1.put = 0;
                return 4;
            }
        }
        return 0;
    }
    if (!f1.put || f1.usb != usb.resets || fm1_ms - f1.ms > 15000u) {
        f1.put = 0;
        return 5;
    }
    f1.ms = fm1_ms;
    if (a[0] == 3u) { f1.put = 0; return n == 1u ? 0u : 1u; }
    if (a[0] == 2u) {
        uint32_t rc;
        if (n != 1u)
            return 1;
        if (ed_flash_stop())
            return 3;
        rc = ed_fm1_commit();
        f1.put = 0;
        return rc;
    }
    {
        uint32_t count, left = f1.len - f1.pos;
        if (n < 8u || a[5] > 15u || ed_bk_r32(a + 1) != f1.pos)
            return 1;
        count = ed_unpack7(a + 6, n - 6u, ed_smp_buf, 256u);
        if (!count || count > left)
            return 1;
        if (f1.part != F1_SCNS) {
            if (f1.gen != proj_wire_gen) { f1.put = 0; return 5; }
            memcpy(ED_BK_RAW + f1.pos, ed_smp_buf, count);
            f1.pos += count;
            return 0;
        }
        if (count != (left < 256u ? left : 256u))   /* (whole pages, the last one what is left) */
            return 1;
        if (ed_flash_stop())
            return 3;
        f1.run_in = st_crc32_add(f1.run_in, ed_smp_buf, count);
        if (!f1.pos) {                          /* the header: this project's bank, one scene.c can take; its id here */
            scb_hdr_t hd;
            memcpy(&hd, ed_smp_buf, sizeof hd);
            if (!f1.was || !f1.id || !scb_hdr_ok(&hd, f1.was) || f1.len != (uint32_t)hd.size + hd.used) {
                f1.put = 0;
                return 2;
            }
            memcpy(ed_smp_buf + __builtin_offsetof(scb_hdr_t, proj), &f1.id, sizeof f1.id);
        }
        f1.run_st = st_crc32_add(f1.run_st, ed_smp_buf, count);
        if (st_prog(SCB_BASE(f1.slot, f1.copy) + ST_PAYLOAD_OFF + f1.pos, ed_smp_buf, count)) {
            f1.put = 0;
            return 4;
        }
        f1.pos += count;
        return 0;
    }
}
static int ed_fm1_handle(uint32_t cmd, const uint8_t *a, uint32_t n)
{
    if (cmd == ED_FM1_GET) {
        uint32_t k, rc;
        if (n == 1u && a[0] == 0u) {            /* the files: 0, rc, then each one's size (CURRENT, A..D; 0 none) */
            rc = ed_fm1_list();
            ed_b(0); ed_b(rc);
            for (k = 0; k < FM1X_NF; k++)
                ed_bk_u32(rc ? 0u : dsk.h[k].size);
            return 1;
        }
        {                                       /* a piece: 1, file, offset u32, count (LSB first, 7 bits each) */
            uint32_t at = n == 9u ? ed_bk_r32(a + 2) : 0u, count = n == 9u ? (uint32_t)a[7] | (uint32_t)a[8] << 7 : 0u;
            uint32_t size = n >= 2u && a[1] < FM1X_NF ? dsk.h[a[1]].size : 0u;
            rc = n != 9u || a[0] != 1u || a[1] >= FM1X_NF || a[6] > 15u || !count || count > 256u ? 1u :
                 !f1.listed || f1.list_usb != usb.resets || f1.list_gen != proj_wire_gen ? 5u :
                 transport_busy() ? 3u : at > size || count > size - at ? 1u : 0u;
            ed_b(1); ed_b(n >= 2u ? a[1] : 127u); ed_b(rc); ed_bk_u32(at);
            ed_b(rc ? 0u : count & 127u); ed_b(rc ? 0u : count >> 7);
            if (!rc) {
                fm1x_read(a[1], at, ed_smp_buf, count);
                ed_bk_pack(ed_smp_buf, count);
            }
            return 1;
        }
    }
    if (cmd == ED_FM1_PUT) {
        uint32_t rc = ed_fm1_write(a, n);
        ed_b(n ? a[0] : 127u); ed_b(rc);
        return 1;
    }
    return 0;
}
