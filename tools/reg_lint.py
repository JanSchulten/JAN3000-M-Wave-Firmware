#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
# Copyright (C) 2026 M-Vave-OP1 contributors
"""Register lint of the firmware's assembly (build/felucca.s, clang -S of the image's own IR): does the compiler's
calling convention match the interrupt wrappers in firmware/hal/fm1_isr.S?

The wrappers save psr, rets, reti and r0..r3 around a plain C body and nothing else, so the audio ISR and the
timer ISR are only safe if every function the compiler emits writes no other register without saving it in its
prolog ('[--sp] = {rets, r15-r4}') and restoring it ('{pc, r15-r4} = [sp++]'). Floats live in r0..r15 on this
pi32v2 (docs/PLAITS_PLAN.md, fpu_probe.c), so the same rule covers the FPU code; what it cannot see is a hidden
FP status register, which only the probe on the unit can.

For every function in the listing:
  - the registers it writes, less those its prolog saves, must be within r0..r3 (CALLER_SAVED)
  - a function that calls must save rets (its own return address) first
  - every '{...} = [sp++]' restore must pop only what the prolog pushed (plus pc, the return)
  - the stack adjustments must be one frame size, 'sp += -N' on entry and 'sp += N' before each return
  - special registers it writes (icfg, ...) are listed; those reachable from the ISR roots are reported, and any
    the wrappers do not save and that is not an interrupt mask fails the lint
  - an 'sti' (fm1_irq_on) reachable from an ISR is reported: it would let interrupts nest inside the ISR
Reachability follows 'call NAME' and tail 'goto NAME'; calls through registers (engine tables, page hooks) are
counted, not followed, so the closure is a lower bound. The per-function rule needs no closure: it holds for
every function, so it holds for whatever the ISR reaches.
  reg_lint.py build/felucca.s [--roots fm1_alnk0_irq,fm1_timer5_irq] [-v]
Exit 1 on a finding. Mutations that must fail it: a 'r5 = 0' in a function without a prolog, a register dropped
from a prolog's braces, an extra 'sp += 8' before a return."""
import re
import sys

CALLER_SAVED = {"r0", "r1", "r2", "r3"}
WRAPPER_SAVED = {"psr", "rets", "reti"} | CALLER_SAVED      # firmware/hal/fm1_isr.S
MASKS = {"icfg"}                                             # interrupt masks: fm1_irq_save / restore pairs
ROOTS = ("fm1_alnk0_irq", "fm1_timer5_irq")
LABEL = re.compile(r"^([A-Za-z_][\w.]*):")
STMT = re.compile(r"^(\{[^}]*\}|[bhdw]?\[[^\]]*\]|r\d+(?:_r\d+)?|[a-z][a-z0-9]*)\s*(?:[-+|&^*/]|<<|>>>?)?=(?!=)\s*(.*)$")
RANGE = re.compile(r"^r(\d+)-r(\d+)$")


def funcs(path):
    """name -> its instruction lines (comments, directives and labels dropped)"""
    out, cur, fn = {}, None, set()
    for raw in open(path):
        line = raw.split(";")[0].rstrip()
        if line.startswith(".Lfunc_end"):
            cur = None
            continue
        m = LABEL.match(line)
        if m:
            if m.group(1) in fn:                         # a data label ('.type X,@object') is not a function
                cur = out.setdefault(m.group(1), [])
            continue
        s = line.strip()
        if s.startswith(".type") and s.endswith("@function"):
            fn.add(s[5:].split(",")[0].strip())
        if not s or s.startswith((".", "#")) or s in ("{", "}", "} else {"):
            continue
        if cur is not None:
            cur.append(s)
    return out


def regs(brace):
    """'{rets, r15-r4}' -> {'rets', 'r4', ..., 'r15'}"""
    out = set()
    for item in brace.strip("{}").split(","):
        item = item.strip()
        m = RANGE.match(item)
        if m:
            a, b = int(m.group(1)), int(m.group(2))
            out.update(f"r{i}" for i in range(min(a, b), max(a, b) + 1))
        elif item:
            out.add(item)
    return out


def analyse(lines):
    saved, written, specials, restores, adj = set(), set(), set(), [], []
    calls, targets, indirect, returns, sti = 0, set(), 0, 0, 0
    for s in lines:
        if s.startswith(("if", "ifs", "iff")):          # a branch, or the head of a conditional block
            continue
        w = s.split()
        if w[0] == "rts":
            returns += 1
            continue
        if w[0] == "sti":
            sti += 1
            continue
        if w[0] in ("call", "goto", "jump"):
            if re.fullmatch(r"r\d+", w[1]):
                indirect += 1
                returns += w[0] != "call"                # a tail call through a register leaves too
            elif not w[1].startswith(".L"):
                targets.add(w[1])
                returns += w[0] != "call"
            calls += w[0] == "call"
            continue
        m = STMT.match(s)
        if not m:
            continue                                     # rts, csync, cli, sti, tbb, ...
        lhs, rhs = m.group(1), m.group(2).strip()
        if lhs.startswith("{"):
            if rhs == "[sp++]":
                restores.append(regs(lhs))
                returns += "pc" in lhs
            else:
                written |= regs(lhs)
        elif lhs.endswith("]"):
            if lhs == "[--sp]":                          # the prolog: '{rets, r15-r4}' or a bare 'rets'
                saved |= regs(rhs) if rhs.startswith("{") else {rhs}
        elif "_" in lhs:
            written.update(lhs.split("_"))
        elif lhs.startswith("r"):
            written.add(lhs)
        elif lhs == "sp":
            adj.append(int(rhs) if re.fullmatch(r"-?\d+", rhs) else None)
        elif lhs == "pc":
            returns += 1                                 # 'pc = [sp++]': a return
        else:
            specials.add(lhs)
    findings = []
    if not returns:                                      # main, the CPU1 entry, the reset into boot mode: never
        return findings, specials, targets, indirect, False, sti   # returns, so saves nothing for a caller
    clobber = (written - saved) - CALLER_SAVED
    if clobber:
        findings.append("writes " + ", ".join(sorted(clobber, key=lambda r: int(r[1:]))) + " without saving it")
    if calls and "rets" not in saved:
        findings.append("calls without saving rets")
    for r in restores:
        extra = r - saved - {"pc"}
        if extra:
            findings.append("restores " + ", ".join(sorted(extra)) + " it never saved")
    if None in adj:
        findings.append("adjusts sp by a register")
    neg = {a for a in adj if a is not None and a < 0}
    pos = {a for a in adj if a is not None and a > 0}
    if len(neg) > 1 or len(pos) > 1 or bool(neg) != bool(pos) or (neg and -next(iter(neg)) != next(iter(pos))):
        findings.append(f"stack adjustments {sorted(a for a in adj if a is not None)} are not one frame")
    return findings, specials, targets, indirect, True, sti


def main():
    args = [a for a in sys.argv[1:] if not a.startswith("-")]
    verbose = "-v" in sys.argv
    roots = ROOTS
    for a in sys.argv[1:]:
        if a.startswith("--roots="):
            roots = tuple(a[8:].split(","))
    if not args:
        sys.exit(__doc__)
    fs = funcs(args[0])
    if not fs:
        sys.exit(f"reg_lint: no functions in {args[0]}")
    info = {name: analyse(lines) for name, lines in fs.items()}
    bad = {n: f for n, (f, *_) in info.items() if f}
    for n, f in sorted(bad.items()):
        print(f"reg_lint: FAIL {n}: " + "; ".join(f))
    missing = [r for r in roots if r not in fs]
    if missing:
        print(f"reg_lint: FAIL roots not in the listing: {', '.join(missing)}")
    reach, todo = {}, [(r, None) for r in roots if r in fs]     # name -> who reached it first
    while todo:
        n, via = todo.pop(0)
        if n in reach:
            continue
        reach[n] = via
        todo.extend((t, n) for t in sorted(info[n][2]) if t in info)

    def chain(n):
        out = []
        while n:
            out.append(n)
            n = reach[n]
        return " < ".join(out)
    unknown = sorted({t for n in reach for t in info[n][2] if t not in info})
    indirect = sum(info[n][3] for n in reach)
    spec = {n: s for n, (_, s, *_) in info.items() if s}
    isr_spec = {n: s for n, s in spec.items() if n in reach}
    fail = bool(bad) or bool(missing)
    for n, s in sorted(isr_spec.items()):
        hard = s - WRAPPER_SAVED - MASKS
        print(f"reg_lint: {'FAIL' if hard else 'note'} {n} writes " + ", ".join(sorted(s)) + f" ({chain(n)})")
        fail |= bool(hard)
    for n in sorted(reach):
        if info[n][5]:
            print(f"reg_lint: note {n} enables interrupts (sti) ({chain(n)})")
    noret = sorted(n for n, (*_, ret, _s) in info.items() if not ret)
    if verbose:
        print("reg_lint: never return, so save nothing: " + ", ".join(noret))
    if unknown:
        print("reg_lint: note: the ISRs call names outside the listing: " + ", ".join(unknown))
    if verbose:
        for n, s in sorted(spec.items()):
            if n not in isr_spec:
                print(f"reg_lint: {n} writes " + ", ".join(sorted(s)))
    print(f"reg_lint: {len(fs)} functions, {len(bad)} write beyond r0..r3 or misuse the stack; "
          f"{len(noret)} never return; the ISRs reach {len(reach)} by name ({indirect} calls through registers not followed), "
          f"{len(isr_spec)} of those write a special register"
          + (": " + ", ".join(sorted({r for s in isr_spec.values() for r in s})) if isr_spec else "")
          + f"; {len(spec) - len(isr_spec)} others do (-v lists them)")
    sys.exit(1 if fail else 0)


if __name__ == "__main__":
    main()
