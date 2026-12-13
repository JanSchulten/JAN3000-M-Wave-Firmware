#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
# Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments
"""Target-side cost estimate of the hot DSP code, from the pi32v2 objdump listing tools/build.py writes
(build/felucca.dis). For each engine's render function and the audio ISR: the instructions
inside loops (every address range closed by a backward branch: the per-sample loops and what they
contain), and the hardware divides and calls in them. cost = the loop instructions, each weighted 4 per
level of nesting (an inner loop runs several times per sample) and 1 + 8 for a divide (many cycles). A static count, not a cycle count: it changes only when the compiled code changes,
so it is exact run to run, and it catches a render loop that grew (more work per sample, a new divide,
something not inlined any more). Compared with tests/target_budget.txt at +10 %. The host
CPU check (regress.c) is the primary one; this one sees the target compiler's code.
  tests/target_budget.py [DIS [BUDGET]]      BUDGET_UPDATE=1 rewrites BUDGET"""
import os
import re
import sys

FUNCS = ["analog_render", "analog_loop", "analog2_render", "a2_osc", "digital_render", "digital_render_legacy", "digital_render_custom", "lofi_render", "lofi_loop", "sample_render",
         "wheel_render", "wheel_block",
         "grain_render", "grain_block", "phys_render", "drum_render", "noise_render", "noise_loop", "fm6_render", "fm6_op_run", "fm6_op_fb", "px_modal_block", "px_modal_run", "px_memb_block",
         "px_string_excite", "px_string_run", "px_symp_run",
         "dv_metal_run", "dv_kick_run", "dv_snare_run", "dv_clap_run", "dv_hat_run", "dv_tom_run",   # drum_voice.c
         "dv_rim_run", "dv_bell_run", "dv_cym_run", "dv_out", "dv_metal_mix",
         "slicer_track",                                    # .. M-Vave-OP1: the SLICER (slicer.c),
         "sl_pump", "sl_pump_seg",                          # .. its PUMP (slicer.c)
         "vd_render", "vd_layer_run", "vd_post",             # M-Vave-OP1: VDRUM (eng_vdrum.c): the parts, a layer, the resonator
         "plv_post",                                        # M-Vave-OP1: the Plaits engines' filter (plaits_voice.c)
         "wsh_model", "pws_render", "pws_slope",            # .. WSHAPE (eng_wshape.c, plaits_ws.c: on the FPU)
         "har_model", "pad_spectrum",                       # .. HRMNC (eng_harm.c, plaits_add.c: on the FPU)
         "prt_model", "prt_post", "pun_sqrt",               # .. PRTCL (eng_part.c, plaits_part.c: on the FPU)
         "wtb_model",                                       # .. WTABLE (eng_wtable.c, plaits_wt.c: on the FPU; a sample whole)
         "swm_model",                                       # .. SWARM (eng_swarm.c, plaits_swarm.c: on the FPU)
         "acid_render", "acid_model",                       # .. M-Vave-OP1: ACID (eng_acid.c: the ladder on the FPU)
         "fm1_alnk0_irq", "fm1_timer5_irq",               # the audio ISR; TIMER5: the key / LED scan (hal/fm1_input.h)
         "uac_tap48",                                       # the USB audio input at 48 kHz: the 44.1 -> 48 resampler (usb.c)
         "click_render",                                    # the metronome's click (click.c), while it sounds
         "po_render",                                       # .. M-Vave-OP1: SYNC OUT PO's pulses (click.c), while on
         "mod_begin", "mod_voice", "mod_end",                 # the modulation matrix (mod.c), called when active
         "perf_begin", "perf_mute", "perf_pre", "perf_block", "perf_master",   # the FX layer (perform.c), when busy
         "master_dyn",                                     # M-Vave-OP1: HOME > MASTER's compressor (dyn.c), when on
         "idl_mix_any", "out_fill", "sb_busy",             # .. the master's sleep (the audio plan 2.5, the third round; dyn.c,
                                                            # fx.c): the mix's scan, the sleeping block's fill, BASS+'s fixed point
         "perf_flanger", "perf_phaser",                     # .. FLANGER, PHASER (1.2), while held or fading
         "perf_throw",                                      # .. REV / ECHO THROW (1.5.1): per part, while held or gliding
         "perf_duck", "perf_stereo",                        # .. DUCK, STEREO (M-Vave-OP1 E2), while held or fading
         "rev_room", "rev_spring", "hall_block", "hall_down", "hall_up", "rev_side_mix",   # the reverb bus (fx.c): REVERB TYPE ROOM / SPRING / HALL (and its stereo)
         "dly_glide",                                       # .. M-Vave-OP1: the delay's taps crossfading after a TIME change
         "dly_block", "mix_clear",                          # .. M-Vave-OP1 (the audio plan 2.5): the DELAY's own loop with its
                                                            # sleep, the sums' clear (out of mix_block, each a line of its own)
         "aud_fade_half",                                   # .. M-Vave-OP1 (audio.c): the DAC faded around a flash erase
         "shimmer_pitch", "shimmer_send", "shimmer_bus", "chain_shimmer_in", "chain_delay_in", "chain_reverb", "shimmer_return",
         "cho_bus", "cho_side_mix", "chain_scale",          # .. M-Vave-OP1: the CHORUS, the chain's first stage (stereo); a level
         "track_insert", "ins_drive",                       # the per-track DRIVE (fx.c; the INSERT of 1.5), while a TYPE plays
         "mix_part", "mix_spread",                          # M-Vave-OP1: a part's render and its mix (fx.c; out of line since the
                                                            # second core's structure: LEVEL / PAN / the sends gliding)
         "track_render_voices",                             # .. the voices' loop (voice.c; its own since the audio plan's 2.8b:
                                                            # a part's voices on both cores)
         "mix_parts_end",                                   # the second core's structure (fx.c): after the parts, every block
         "cloud_render", "cl_spawn", "fx1_block", "cloud_side"]   # M-Vave-OP1: FX1's CLOUD (fx1.c), while it is the TYPE
# built only with FELUCCA_FM4=1 (DIGITAL, src/eng_digital.c; not in the default build, so not in BUDGET): absent,
# they are skipped; present, checked against these (their budget lines until the engine was retired in 1.0)
OPTIONAL = {"digital_render": 12, "digital_render_legacy": 333, "digital_render_custom": 558,
            "uac_tap48": 504}           # (absent from a FELUCCA_UAC_48K=0 or FELUCCA_UAC=0 build)
TOL = 0.10                      # exact (no noise): small edits pass, a grown render loop does not
DIV_W = 8                       # a divide weighs 1 + 8 instructions
NEST = 4                        # an instruction in a loop inside a loop weighs 4, two deep 16, ...
MAXD = 4

dis = sys.argv[1] if len(sys.argv) > 1 else "build/felucca.dis"
budget = sys.argv[2] if len(sys.argv) > 2 else "tests/target_budget.txt"
LABEL = re.compile(r"^([A-Za-z_][A-Za-z_0-9.]*):$")
INSN = re.compile(r"^\s*([0-9a-f]+):\s+((?:[0-9a-f]{2} )+)\s*(.*)$")
TARGET = re.compile(r"goto -?\d+ <[^>]*: ([0-9a-f]+) >")


FPU = re.compile(r"^3f [ef]5 $")                     # the FPU's 4-byte instructions: objdump knows only their first half


def functions(path):
    """{name: [(addr, text)]}: a function runs to the next label not starting with '.' (the compiler's
    jump-table labels are inside functions); jump-table data ('< n : 0x.. >') is left out. An FPU instruction
    (3f e5 / 3f f5 .. : objdump prints '<unknown instruction>' and decodes its second half as an instruction of
    its own, at times a branch) counts once, as 'fpu'"""
    out, cur, half = {}, None, None
    with open(path) as f:
        for line in f:
            m = LABEL.match(line.strip())
            if m:
                name = m.group(1)
                if not name.startswith("."):
                    cur = out.setdefault(name, []) if name in FUNCS else None
                half = None
                continue
            m = INSN.match(line)
            if not m:
                continue
            a = int(m.group(1), 16)
            if half is not None and a == half:
                half = None                              # (the FPU instruction's second half)
                continue
            half = None
            if FPU.match(m.group(2)) and m.group(3).strip() == "<unknown instruction>":
                half = a + 2
                if cur is not None:
                    cur.append((a, "fpu"))
                continue
            if cur is not None and not m.group(3).lstrip().startswith("<"):
                cur.append((a, m.group(3).strip()))
    return out


def cost(insns):
    """loops: one span per loop head (the farthest backward branch to it); an instruction inside d
    spans weighs NEST ** (d - 1) (an inner loop runs several times per pass of the outer one)"""
    lo = insns[0][0]
    heads = {}
    for a, t in insns:
        m = TARGET.search(t)
        if m and lo <= int(m.group(1), 16) < a:
            h = int(m.group(1), 16)
            heads[h] = max(heads.get(h, a), a)
    n = divs = calls = 0
    w = 0
    for a, t in insns:
        d = min(sum(1 for h, e in heads.items() if h <= a <= e), MAXD)
        if not d:
            continue
        k = NEST ** (d - 1)
        n += 1
        if re.search(r"= r\d+ / r\d+", t):
            divs += 1
            k *= 1 + DIV_W
        calls += t.startswith("call")
        w += k
    return {"insns": len(insns), "loop": n, "div": divs, "call": calls, "cost": w}


def main():
    if not os.path.exists(dis):
        print(f"target: skip ({dis} missing: run ./build.sh)")
        return 0
    fns = functions(dis)
    res = {n: cost(fns[n]) for n in FUNCS if fns.get(n)}
    missing = [n for n in FUNCS if n not in res and n not in OPTIONAL]
    base = {}
    if os.path.exists(budget):
        for line in open(budget):
            p = line.split()
            if len(p) >= 2 and not line.startswith("#"):
                base[p[0]] = int(p[1])
    if os.environ.get("BUDGET_UPDATE"):
        with open(budget, "w") as f:
            f.write("# FELUCCA target cost budget (tests/target_budget.py): instructions in the loops of each\n"
                    f"# function in build/felucca.dis, x{NEST} per nesting level, divides x{1 + DIV_W}. The check allows "
                    f"+{TOL * 100:.0f} %.\n# Rewritten by BUDGET_UPDATE=1.\n")
            for n, r in res.items():
                if n not in OPTIONAL:
                    f.write(f"{n} {r['cost']}\n")
        print(f"target: budget {budget} rewritten ({len(res)} functions)")
    fail = 0
    for n in missing:
        print(f"target: FAIL {n} not found in {dis} (renamed? inlined? update FUNCS)")
        fail += 1
    for n, r in res.items():
        b = base.get(n, OPTIONAL.get(n))
        state = "no budget (BUDGET_UPDATE=1 adds it)" if b is None else "ok"
        if b is not None and not os.environ.get("BUDGET_UPDATE"):
            if r["cost"] > b * (1 + TOL):
                state = f"OVER BUDGET (+{(r['cost'] / b - 1) * 100:.0f} %, limit +{TOL * 100:.0f} %)"
                fail += 1
            elif r["cost"] < b * (1 - TOL):
                state = f"note: {(r['cost'] / b - 1) * 100:.0f} % (BUDGET_UPDATE=1 to keep it)"
        print(f"target: {n:15s} {r['insns']:5d} instructions, {r['loop']:4d} in loops, {r['div']} divides, "
              f"{r['call']:2d} calls there: cost {r['cost']:5d} (budget {b if b is not None else '-'}) {state}")
    return 1 if fail else 0


if __name__ == "__main__":
    sys.exit(main())
