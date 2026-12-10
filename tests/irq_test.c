/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 M-Vave-OP1 contributors */
/* The nestable interrupt mask (hal/fm1_irq.h fm1_irq_save / fm1_irq_restore; audio plan 1.6) on the host, where
 * tests/hostsim.c keeps the mask as a count of the sections open, and the length of a project load's section with the
 * interrupts off (project.c project_restore_runtime).
 *   1. Nesting: a section inside another. The inner restore must leave the mask on, the outer restore takes it off.
 *      Built with -DIRQ_OLD_PAIR the sections use the plain fm1_irq_off / fm1_irq_on, as the code did before: the
 *      inner on enables the interrupts inside the outer section, and this check must fail (run_tests.sh builds both:
 *      the test can see the fault it is for).
 *   2. The firmware's own nesting: a project load (its section calls seq_stop, which reaches motion's guard) and an
 *      engine change (set_engine_of: the whole preset load inside its section) end with the mask off, and the inner
 *      guards went two deep without enabling in between (hostsim's deepest count).
 *   3. The section's length: the longest section of a project load (every sound and kit drawn anew each time) against
 *      the render of a half buffer (HALF_FRAMES, what the DMA allows the ISR to be late: 2.9 ms on the unit) with four
 *      parts sounding, on the host's clock, printed as a relative figure. The check: with the fitting, the patch scans
 *      and the unpacks moved before the mask, the section is shorter than a quarter of that render; before (the old
 *      code, built in a checkout of it with -DIRQ_OLD_PAIR, where this test's own stubs time the old pair) it was
 *      longer than the render itself.
 *   build/host/irq_test [LOADS]       LOADS project loads timed (default 64) */
#define EDITOR_TEST_NO_MAIN 1
#define EDITOR_TEST_IRQ_STUBS 1
#include <stdint.h>
#include <time.h>
static uint32_t old_masked;                             /* the plain pair's state: 1 = off (fm1_irq_off) */
static uint64_t old_t0, old_ns, old_max_ns;             /* the plain pair's last and longest section */
static uint64_t t_now(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000u + (uint64_t)ts.tv_nsec;
}
static void fm1_irq_off(void)
{
    if (!old_masked)
        old_t0 = t_now();
    old_masked = 1;
}
static void fm1_irq_on(void)
{
    if (old_masked) {
        old_ns = t_now() - old_t0;
        if (old_ns > old_max_ns)
            old_max_ns = old_ns;
    }
    old_masked = 0;
}
#include "editor_test.c"                                /* hostsim, the stubs, RAM flash, reset() */

#ifdef IRQ_OLD_PAIR                                     /* the sections as the old code wrote them */
#ifndef HOST_IRQ_DEPTH
static uint32_t host_irq_depth, host_irq_max_depth;     /* (a checkout without hostsim's count) */
static uint64_t host_irq_max_ns;
#endif
#define SEC_ENTER() (fm1_irq_off(), 0u)
#define SEC_LEAVE(f) ((void)(f), fm1_irq_on())
#else
#define SEC_ENTER() fm1_irq_save()
#define SEC_LEAVE(f) fm1_irq_restore(f)
#endif
static int masked(void) { return old_masked || host_irq_depth; }

static int bad;
static void chk(const char *what, int ok)
{
    printf("irq: %-78s %s\n", what, ok ? "ok" : "FAIL");
    if (!ok)
        bad++;
}

static uint32_t parts_sounding;                         /* bit k: part k had a voice active in the render timed */
static int cmp_u64(const void *a, const void *b)
{
    uint64_t x = *(const uint64_t *)a, y = *(const uint64_t *)b;
    return x < y ? -1 : x > y;
}

/* a half buffer rendered with four parts sounding: the median of n, in ns */
static uint64_t half_buffer_ns(uint32_t n)
{
    static int32_t o[CTL * 2 + 16];
    static uint64_t t[256];
    uint32_t i, k;
    if (n > 256u)
        n = 256u;
    for (i = 0; i < 8u; i++)                            /* (the loads' panic and engine switches taken first) */
        mix_block(o, CTL);
    for (k = 0; k < NTRK; k++)
        trk_note_on(&trk[k], 48u + 5u * k, 100u);
    for (i = 0; i < 8u; i++)                            /* (warm: the notes' attacks) */
        mix_block(o, CTL);
    for (k = 0; k < NTRK; k++)
        for (i = 0; i < NVOICE; i++)
            parts_sounding |= trk[k].v[i].active ? 1u << k : 0u;
    for (i = 0; i < n; i++) {
        uint64_t t0 = t_now();
        for (k = 0; k < HALF_FRAMES / CTL; k++)
            mix_block(o, CTL);
        t[i] = t_now() - t0;
    }
    qsort(t, n, sizeof t[0], cmp_u64);
    return t[n / 2u];
}

int main(int argc, char **argv)
{
    uint32_t loads = argc > 1 ? (uint32_t)atoi(argv[1]) : 64u, i;
    if (loads > 1024u)
        loads = 1024u;
    if (!loads)
        loads = 1u;
    static uint64_t sect[1024];
    uint64_t render, longest = 0, median, t0;
    double ratio;
    reset();

    {   /* 1. two sections, one inside the other */
        uint32_t f1, f2;
        f1 = SEC_ENTER();
        chk("a section masks", masked());
        f2 = SEC_ENTER();
        chk("a section inside it: still masked", masked());
        SEC_LEAVE(f2);
        chk("the inner section's end leaves the mask on (the outer one still runs)", masked());
        SEC_LEAVE(f1);
        chk("the outer section's end enables", !masked());
    }

    {   /* 2. the firmware's nesting */
        host_irq_max_depth = 0;
        project_new(0);
        chk("a project load ends with the interrupts on", !masked());
        chk("its section ran another guard inside (seq_stop -> motion): two deep, as nested, never enabled between",
              host_irq_max_depth >= 2u);
        host_irq_max_depth = 0;
        set_engine_of(&trk[1], ENGI_FM6);
        chk("an engine change ends with the interrupts on", !masked());
        chk("its preset load ran inside the section (load_begin -> motion_restore: two deep)", host_irq_max_depth >= 2u);
        set_engine_of(&trk[2], ENGI_VDRUM);
        chk("a VDRUM engine change ends with the interrupts on", !masked());
    }

    /* 3. the section's length against a half buffer's render */
    render = half_buffer_ns(64);
    chk("the render timed has all four parts sounding", parts_sounding == (1u << NTRK) - 1u);
    t0 = t_now();
    for (i = 0; i < loads; i++) {
        host_irq_max_ns = old_max_ns = 0;
        project_new(i & 3u);                            /* (newproj.c: the sounds and the kit drawn anew) */
        if (i & 1u) {                                   /* and back from a slot: project_load's path (RAM slots here) */
            project_save(i & 3u);
            host_irq_max_ns = old_max_ns = 0;
            project_load(i & 3u);
        }
        sect[i] = host_irq_max_ns > old_max_ns ? host_irq_max_ns : old_max_ns;
        if (sect[i] > longest)
            longest = sect[i];
    }
    qsort(sect, loads, sizeof sect[0], cmp_u64);
    median = sect[loads / 2u];
    ratio = render ? (double)median / (double)render : 0.0;
    printf("irq: %u project loads in %.1f ms: the section with the interrupts off %.1f us (median), %.1f us (longest); "
           "a half buffer's render (%u frames, 4 parts) %.1f us: the median %.2f of it\n",
           loads, (double)(t_now() - t0) / 1e6, (double)median / 1e3, (double)longest / 1e3, (unsigned)HALF_FRAMES,
           (double)render / 1e3, ratio);
    chk("the load's section with the interrupts off (median) is shorter than 0.15 of a half buffer's render", ratio < 0.15);
    chk("the loads end with the interrupts on", !masked());

    if (bad)
        printf("irq: %d FAILED\n", bad);
    else
        printf("irq: all ok\n");
    return bad ? 1 : 0;
}
