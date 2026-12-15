/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 M-Vave-OP1 contributors */
/* M-Vave-OP1, whole .FM1 files over the editor's SysEx (firmware/src/editor_fm1.c, fm1x.c: FM1_GET 80, FM1_PUT 81) on
 * tests/opstore_test.c's harness (its NOR image, its demo lanes and scenes):
 *   GET      the files listed (CURRENT and the slots that hold a project), one read piece by piece: an FM1X whose
 *            table and entries hold their CRCs, each entry's bytes the flash's own; a piece past the end, a read
 *            without a list, after a USB reset or after a write: refused.
 *   PUT      that file's project, extras and scenes into another slot of an empty device: after a power-on LOAD
 *            brings the FX TRACKS' lanes and the three scenes; the extras and the scenes carry the id of the project
 *            as stored there.
 *   REFUSED  extras or scenes before their project; a CRC that does not hold (the slot as it was); extras and scenes
 *            of another project; scenes left unfinished (the copy before in charge); 15 s without a request; a USB
 *            reset; while it plays.
 *   OLDER    a project of an older format (FUN9) with extras and scenes that name it: stored as today's, another id;
 *            both re-tagged on their way in (LOAD brings them).
 *   EMPTY    size 0: extras (LOAD: empty lanes), scenes (LOAD: the project alone), the project (the slot empty).
 *   SERVE    "fm1x_test serve": the device for web/library/device_test.mjs (the page's side of the protocol against
 *            this firmware): slot B saved with lanes and scenes, then each line of stdin a request ("cmd byte byte ..",
 *            decimal), its reply the line back ("cmd byte .."; cmd 1, INFO: a name and the 59 01 3 block alone).
 * Built and run by tests/run_tests.sh. */
#define OPSTORE_NO_MAIN 1
#include "opstore_test.c"
#ifndef FELUCCA_VERSION
#define FELUCCA_VERSION "TEST"
#endif

static uint8_t rep[4096];
static uint32_t rep_n;
static void ed_b(uint32_t v) { if (rep_n < sizeof rep) rep[rep_n++] = (uint8_t)(v & 127u); }
static uint32_t ed_unpack7(const uint8_t *a, uint32_t na, uint8_t *out, uint32_t max)
{
    uint32_t n = 0;
    while (na && n < max) {
        uint32_t m = *a++, j;
        na--;
        uint32_t k = na > 7u ? 7u : na;
        if (!k || n + k > max || (m >> k))
            return 0;
        for (j = 0; j < k; j++, na--)
            out[n++] = (uint8_t)(*a++ | ((m >> j) & 1u) << 7);
    }
    return na ? 0u : n;
}
static uint8_t ed_smp_buf[512] __attribute__((aligned(4)));
static void fm1_wdt_feed(void) {}
static int ed_flash_stop(void) { return transport_busy(); }
enum { ED_BACKUP_LIST = 65, ED_BACKUP_GET, ED_BACKUP_PUT };
#include "../firmware/src/editor_backup.c"
#include "../firmware/src/fm1x.c"
#include "../firmware/src/editor_fm1.c"
#include "old_pack.h"

static void put32(uint8_t *a, uint32_t v) { for (uint32_t i = 0; i < 5u; i++) a[i] = (uint8_t)((v >> (7u * i)) & 127u); }
static uint32_t get32(const uint8_t *a) { return a[0] | a[1] << 7 | a[2] << 14 | a[3] << 21 | (uint32_t)a[4] << 28; }
static uint32_t pack7(const uint8_t *p, uint32_t n, uint8_t *out)
{
    uint32_t o = 0;
    while (n) {
        uint32_t k = n > 7u ? 7u : n, m = 0, i;
        for (i = 0; i < k; i++) m |= (uint32_t)(p[i] >> 7) << i;
        out[o++] = (uint8_t)m;
        for (i = 0; i < k; i++) out[o++] = p[i] & 127u;
        p += k; n -= k;
    }
    return o;
}
static uint32_t call(uint32_t cmd, const uint8_t *a, uint32_t n)
{
    rep_n = 0;
    ed_fm1_handle(cmd, a, n);
    return rep_n;
}
static uint32_t fsize[FM1X_NF];
static uint32_t list(void)                       /* rc; the sizes into fsize */
{
    uint8_t a[1] = {0};
    uint32_t k;
    call(ED_FM1_GET, a, 1);
    for (k = 0; k < FM1X_NF; k++) fsize[k] = get32(rep + 2u + 5u * k);
    return rep[1];
}
static uint32_t piece(uint32_t f, uint32_t at, uint32_t count, uint8_t *out)   /* rc */
{
    uint8_t a[9] = {1, (uint8_t)f};
    put32(a + 2, at);
    a[7] = count & 127u; a[8] = (uint8_t)(count >> 7);
    call(ED_FM1_GET, a, sizeof a);
    if (rep[2])
        return rep[2];
    return ed_unpack7(rep + 10, rep_n - 10u, out, count) == count && get32(rep + 3) == at ? 0u : 99u;
}
static uint8_t file[0x20000];
static uint32_t file_n;
static uint32_t read_file(uint32_t f)            /* rc */
{
    uint32_t at, rc;
    file_n = fsize[f];
    for (at = 0; at < file_n; at += 256u)
        if ((rc = piece(f, at, file_n - at < 256u ? file_n - at : 256u, file + at)) != 0)
            return rc;
    return 0;
}
/* the payload of the file's entry tag: its bytes and length (0 none) */
static const uint8_t *part_of(const char *tag, uint32_t *len)
{
    const fm1x_hdr_t *h = (const fm1x_hdr_t *)file;
    const fm1x_ent_t *e = (const fm1x_ent_t *)(file + 64);
    uint32_t i, at = 64u + 16u * h->n;
    *len = 0;
    for (i = 0; i < h->n; i++) {
        if (!memcmp(e[i].tag, tag, 4)) {
            *len = ((const st_hdr_t *)(file + at))->len;
            return file + at + ST_PAYLOAD_OFF;
        }
        at += (e[i].len + 3u) & ~3u;
    }
    return file;
}
static uint32_t put_begin(uint32_t slot, uint32_t part, uint32_t len, uint32_t crc)
{
    uint8_t a[13] = {0, (uint8_t)slot, (uint8_t)part};
    put32(a + 3, len);
    put32(a + 8, crc);
    call(ED_FM1_PUT, a, sizeof a);
    return rep[1];
}
static uint32_t put_data(const uint8_t *p, uint32_t at, uint32_t n)
{
    uint8_t a[6 + 300] = {1};
    put32(a + 1, at);
    call(ED_FM1_PUT, a, 6u + pack7(p, n, a + 6));
    return rep[1];
}
static uint32_t put_op(uint32_t op) { uint8_t a[1] = {(uint8_t)op}; call(ED_FM1_PUT, a, 1); return rep[1]; }
/* a part whole: begin, its pages, commit (stop: no commit, the part left open). The first rc not 0 */
static uint32_t put_part(uint32_t slot, uint32_t part, const uint8_t *p, uint32_t len, uint32_t crc, uint32_t stop)
{
    uint32_t at, rc = put_begin(slot, part, len, crc);
    for (at = 0; !rc && at < len; at += 256u)
        rc = put_data(p + at, at, len - at < 256u ? len - at : 256u);
    return rc || stop ? rc : put_op(2);
}
static uint8_t pj[3840], xt[4096], sc[8192];
static uint32_t pj_n, xt_n, sc_n;
static void take_parts(void)
{
    const uint8_t *p;
    p = part_of("PROJ", &pj_n); memcpy(pj, p, pj_n);
    p = part_of("XTRA", &xt_n); memcpy(xt, p, xt_n);
    p = part_of("SCNS", &sc_n); memcpy(sc, p, sc_n);
}
static uint32_t put_all(uint32_t slot)
{
    uint32_t rc = put_part(slot, F1_PROJ, pj, pj_n, st_crc32(pj, pj_n), 0);
    if (!rc) rc = put_part(slot, F1_XTRA, xt, xt_n, st_crc32(xt, xt_n), 0);
    if (!rc) rc = put_part(slot, F1_SCNS, sc, sc_n, st_crc32(sc, sc_n), 0);
    return rc;
}
static void f1_reset(void)
{
    reset();
    usb.resets = 0;
    memset(&f1, 0, sizeof f1);
    f1.chain = 0xFFu;
    ed_bk_valid = ed_bk_put = 0;
}

static int serve(void)
{
    static char line[8192];
    static uint8_t a[2048];
    f1_reset();
    scenes_demo();
    lanes_demo();
    if (project_save(1))
        return 1;
    while (fgets(line, sizeof line, stdin)) {
        char *p = line;
        uint32_t n = 0, cmd = (uint32_t)strtoul(p, &p, 10), i;
        for (;;) {
            char *q;
            unsigned long v = strtoul(p, &q, 10);
            if (q == p || n >= sizeof a)
                break;
            a[n++] = (uint8_t)v;
            p = q;
        }
        rep_n = 0;
        if (cmd == 1u) {
            const char *v = "FELUCCA TEST";
            for (i = 0; v[i]; i++) ed_b((uint8_t)v[i]);
            ed_b(0); ed_b(0x59); ed_b(1); ed_b(3);
        } else if (!ed_fm1_handle(cmd, a, n))
            continue;                             /* (no such command: no reply) */
        printf("%u", cmd);
        for (i = 0; i < rep_n; i++) printf(" %u", rep[i]);
        printf("\n");
        fflush(stdout);
    }
    return 0;
}

int main(int argc, char **argv)
{
    int bad = 0, ok;
    uint32_t i, at, rc;
    const fm1x_hdr_t *h = (const fm1x_hdr_t *)file;
    const fm1x_ent_t *e = (const fm1x_ent_t *)(file + 64);
    uint8_t b[256];

    if (argc > 1 && !strcmp(argv[1], "serve"))
        return serve();
    /* ---- GET ---- */
    f1_reset();
    bad += check("GET: a piece before any list: refused (5)", piece(0, 0, 64, b) == 5u);
    scenes_demo();
    lanes_demo();                                 /* (scene 3's, the one playing) */
    ok = project_save(1) == 0;
    power_on();
    project_load(1);
    ok &= lanes_are_demo() && scenes_are(61, 62, 63);
    rc = list();
    bad += check("GET: slot B saved (lanes, three scenes); the list: CURRENT and PROJ_B, A C D none",
                 ok && !rc && fsize[0] && fsize[2] && !fsize[1] && !fsize[3] && !fsize[4]);
    rc = read_file(2);
    ok = !rc && !memcmp(h->magic, "FM1X", 4) && h->ver == 1u && h->size == file_n && h->slot == 1u && h->n >= 3u &&
         h->tcrc == st_crc32(e, 16u * h->n) && !memcmp(e[0].tag, "PROJ", 4) && !memcmp(e[1].tag, "XTRA", 4) &&
         !memcmp(e[2].tag, "SCNS", 4);
    for (i = 0, at = 64u + 16u * h->n; ok && i < h->n; i++) {
        ok &= st_crc32(file + at, e[i].len) == e[i].crc && !memcmp(file + at, nor + e[i].off, e[i].len);
        at += (e[i].len + 3u) & ~3u;
    }
    bad += check("  PROJ_B read in pieces of 256: FM1X, its table's CRC, PROJ XTRA SCNS, each entry the flash's bytes", ok && at == file_n);
    bad += check("  a piece past the end, of a file that is none, of file 5: refused (1)",
                 piece(2, file_n - 4u, 8, b) == 1u && piece(1, 0, 4, b) == 1u && piece(5, 0, 4, b) == 1u);
    usb.resets++;
    bad += check("  after a USB reset: refused (5) until the next list", piece(2, 0, 64, b) == 5u && !list() && !piece(2, 0, 64, b));
    song.playing = 1;
    bad += check("  while it plays: a piece and a list refused (3)", piece(2, 0, 64, b) == 3u && list() == 3u);
    song.playing = 0;
    take_parts();
    bad += check("  the file's parts: a FUN10 project, extras and a scene bank that name it",
                 pj_n == sizeof(project_store_t) && xt_n >= XTRA_V1 && sc_n > sizeof(scb_hdr_t) &&
                 ((const proj_xtra_t *)xt)->proj == st_crc32(pj, pj_n) && ((const scb_hdr_t *)sc)->proj == st_crc32(pj, pj_n));

    /* ---- PUT into an empty device's slot C ---- */
    f1_reset();
    bad += check("PUT: extras before their project: refused (5)", put_begin(2, F1_XTRA, xt_n, st_crc32(xt, xt_n)) == 5u);
    ok = !list() && !piece(0, 0, 64, b);            /* (a list of this device: CURRENT) */
    rc = put_all(2);
    {
        st_hdr_t ph, sh;
        uint32_t seq;
        int c = st_current(OBJ_PROJECT0 + 2u, &ph), s = scb_newest(2, &sh, &seq);
        ok = !rc && c >= 0 && s >= 0 && xtra_slot[2].proj == ph.crc && sh.rsv[0] == ph.crc && project_used(2) &&
             !project_used(1);
    }
    bad += check("  the project, its extras, its scenes into slot C: stored, both under the project's id there", ok);
    bad += check("  a piece of the list made before: refused (5, the flash is another now)", ok && piece(0, 0, 64, b) == 5u);
    power_on();
    project_load(2);
    bad += check("  LOAD C after a power-on: the FX TRACKS' lanes, scene 3 playing, scenes 1 and 2", lanes_are_demo() && scenes_are(61, 62, 63));
    rc = list();
    ok = !rc && fsize[3] && !read_file(3);
    {
        uint32_t n2;
        const uint8_t *p2 = part_of("SCNS", &n2);
        ok &= n2 == sc_n && !memcmp(p2 + 12, sc + 12, sc_n - 12u);
        p2 = part_of("XTRA", &n2);
        ok &= n2 == xt_n && !memcmp(p2 + 12, xt + 12, xt_n - 12u);
        p2 = part_of("PROJ", &n2);
        ok &= n2 == pj_n && !memcmp(p2, pj, pj_n);
    }
    bad += check("  read back as PROJ_C: the project byte for byte, the extras and the scenes but for their id", ok);

    /* ---- refused ---- */
    {
        uint8_t was[sizeof proj_slot[0]];
        memcpy(was, &proj_slot[2], sizeof was);
        ok = put_part(2, F1_PROJ, pj, pj_n, st_crc32(pj, pj_n) ^ 1u, 0) == 2u && !memcmp(was, &proj_slot[2], sizeof was);
        ok &= put_begin(2, F1_XTRA, xt_n, st_crc32(xt, xt_n)) == 5u;
        bad += check("REFUSED: a project whose CRC does not hold (2): the slot as it was; no extras after it (5)", ok);
    }
    ok = put_part(2, F1_PROJ, pj, pj_n, st_crc32(pj, pj_n), 0) == 0u;
    xt[8] ^= 0x55u;                               /* (another project's id) */
    ok &= put_part(2, F1_XTRA, xt, xt_n, st_crc32(xt, xt_n), 0) == 2u;
    xt[8] ^= 0x55u;
    sc[8] ^= 0x55u;
    ok &= put_part(2, F1_SCNS, sc, sc_n, st_crc32(sc, sc_n), 0) == 2u;
    sc[8] ^= 0x55u;
    ok &= put_part(2, F1_SCNS, sc, sc_n, st_crc32(sc, sc_n) ^ 1u, 0) == 2u;   /* (a CRC that does not hold) */
    power_on();
    project_load(2);
    bad += check("  extras and scenes of another project, scenes whose CRC does not hold (2 each): LOAD C: those before", ok && lanes_are_demo() && scenes_are(61, 62, 63));
    {
        st_hdr_t h0, h1;
        uint32_t q0, q1;
        int c0 = scb_newest(2, &h0, &q0), c1;
        ok = put_part(2, F1_PROJ, pj, pj_n, st_crc32(pj, pj_n), 0) == 0u;
        ok &= put_part(2, F1_SCNS, sc, sc_n, st_crc32(sc, sc_n), 1) == 0u;   /* (its pages, no commit) */
        c1 = scb_newest(2, &h1, &q1);
        ok &= c0 >= 0 && c1 == c0 && h1.seq == h0.seq && scb_head(2, 1u - (uint32_t)c0, &h1) != 0;
        power_on();
        project_load(2);
        bad += check("  scenes left unfinished (no commit): the other copy holds no record; LOAD C: the copy before",
                     ok && scenes_are(61, 62, 63));
        fm1_ms += 15001u;
        bad += check("  15 s without a request: the part is closed (5)", put_op(2) == 5u && put_op(2) == 5u);
    }
    ok = put_part(2, F1_PROJ, pj, pj_n, st_crc32(pj, pj_n), 0) == 0u;
    usb.resets++;
    ok &= put_begin(2, F1_XTRA, xt_n, st_crc32(xt, xt_n)) == 5u;
    bad += check("  a USB reset after the project: its extras refused (5)", ok);
    song.playing = 1;
    ok = put_begin(2, F1_PROJ, pj_n, st_crc32(pj, pj_n)) == 3u;
    song.playing = 0;
    ok &= put_begin(4, F1_PROJ, pj_n, 0) == 1u && put_begin(2, 3, 0, 0) == 1u && put_begin(2, F1_PROJ, 100, 0) == 1u;
    bad += check("  while it plays (3); slot 5, part 4, a project of 100 bytes (1)", ok);

    /* ---- an older project: its id changes on its way in ---- */
    {
        static uint8_t old[3840];
        uint32_t on, oid, nid;
        st_hdr_t ph;
        put_all(2);
        power_on();
        project_load(2);
        project_capture(&proj_scratch);
        on = old_pack(old, &proj_scratch, OLD_FUN9, 99);
        oid = st_crc32(old, on);
        memcpy(xt + 8, &oid, 4);
        memcpy(sc + 8, &oid, 4);
        ok = on == 3648u && put_part(3, F1_PROJ, old, on, oid, 0) == 0u;
        ok &= put_part(3, F1_XTRA, xt, xt_n, st_crc32(xt, xt_n), 0) == 0u;
        ok &= put_part(3, F1_SCNS, sc, sc_n, st_crc32(sc, sc_n), 0) == 0u;
        nid = st_current(OBJ_PROJECT0 + 3u, &ph) < 0 ? 0u : ph.crc;
        ok &= ph.len == sizeof(project_store_t) && nid && nid != oid && xtra_slot[3].proj == nid;
        power_on();
        project_load(3);
        bad += check("OLDER: a FUN9 project, extras and scenes that name it, into slot D: today's format, both under its new id",
                     ok && lanes_are_demo() && scenes_are(61, 62, 63));
        take_parts();                             /* (the parts as the file had them, for what follows) */
    }

    /* ---- size 0 ---- */
    ok = put_part(2, F1_PROJ, pj, pj_n, st_crc32(pj, pj_n), 0) == 0u;
    ok &= put_part(2, F1_XTRA, xt, 0, 0, 0) == 0u && put_part(2, F1_SCNS, sc, 0, 0, 0) == 0u;
    power_on();
    project_load(2);
    bad += check("EMPTY: extras and scenes of size 0: LOAD C: empty lanes, the project alone", ok && lanes_empty() && scenes_none(63));
    ok = put_part(2, F1_PROJ, pj, 0, 0, 0) == 0u;
    power_on();
    bad += check("  a project of size 0: the slot is empty, after a power-on too", ok && !project_used(2));
    if (bad) {
        printf("fm1x: %d FAILED\n", bad);
        return 1;
    }
    printf("fm1x: all ok\n");
    return 0;
}
