#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
# Copyright (C) 2026 M-Vave-OP1 contributors
"""What the app image holds (docs/FLASH_AUDIT.md): every symbol of build/felucca.elf by file and by kind (code, the
generated tables, fonts, icons, keycaps, samples, presets, the engine descriptors, strings), the largest symbols, and
what nothing reaches from _start, the vectors and core 1 through calls and data pointers. Run after ./build.sh:

  python3 tools/flash_audit.py [--json OUT.json] [--top N]

It reads build/felucca.elf (objdump -t), build/felucca.dis, build/text.bin and the optimised IR it makes from
build/felucca_size.ll (clang -Os -S -emit-llvm: the strings that survive, their users), and maps symbols to files by
scanning firmware/src, firmware/hal and build/gen for their definitions (a local static such as `fpu_probe.IN` goes
to its function's file). The unity build has no per-file sections, so this scan is the only map there is.

What it cannot see: a string's bytes are counted from the IR, not the image (the linker keeps them in .text with no
symbol), and a symbol inside another's range (the compiler's merged globals, aliases) counts with its container."""
import json
import os
import re
import struct
import subprocess
import sys
from collections import defaultdict
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
OUT = ROOT / "build"
APP_XIP = 0x02000120
TC = Path(os.environ.get("JIELI_TOOLCHAIN", Path.home() / ".jieli" / "toolchain"))
os.chdir(ROOT)
syms_path, dis_path, bin_path = OUT / "syms.txt", OUT / "felucca.dis", OUT / "text.bin"
ll_path = OUT / "felucca_opt.ll"
syms_path.write_text(subprocess.run([str(TC / "common" / "bin" / "objdump"), "-t", str(OUT / "felucca.elf")],
                                    capture_output=True, text=True, check=True).stdout)
subprocess.run([str(TC / "pi32v2" / "bin" / "clang"), "-target", "pi32v2", "-Os", "-ffunction-sections", "-fno-builtin",
                "-S", "-emit-llvm", str(OUT / "felucca_size.ll"), "-o", str(ll_path)], check=True)

# ---- symbols
syms = []            # dict(name, addr, size, sect, func, obj)
obj = None
for ln in Path(syms_path).read_text().splitlines():
    m = re.match(r"^([0-9a-f]{8})\s+(l|g|\s)\s+(df|F|O|d|\s)?\s*(\S+)\s+([0-9a-f]{8})\s+(\S+)$", ln)
    if not m:
        continue
    addr, bind, flag, sect, size, name = m.groups()
    if flag == "df":
        obj = name
        continue
    if sect.startswith("*"):
        continue
    syms.append(dict(name=name, addr=int(addr, 16), size=int(size, 16), sect=sect, func=(flag == "F"), obj=obj))
by_name = {}
for s in syms:
    by_name.setdefault(s["name"], s)
flash = [s for s in syms if s["sect"] in (".text", ".ram_text", ".data")]
sized = [s for s in flash if s["size"] > 0]

# ---- IR: strings and their users, globals' users
ll = Path(ll_path).read_text()
ir_funcs = {}        # name -> body
for m in re.finditer(r"^define [^\n]*?@\"?([\w.$]+)\"?\(.*?^\}", ll, re.M | re.S):
    ir_funcs[m.group(1)] = m.group(0)
ir_globals = {}      # name -> (size_bytes or None, initializer line)
for m in re.finditer(r'^@"?([\w.$]+)"? = ([^\n]*)$', ll, re.M):
    name, rest = m.group(1), m.group(2)
    sz = None
    mm = re.search(r"\[(\d+) x i8\] c\"", rest)
    if mm:
        sz = int(mm.group(1))
    ir_globals[name] = (sz, rest)
REF = re.compile(r'@"?([\w.$]+)"?')
users = defaultdict(set)            # global/function -> functions and globals that name it
for f, body in ir_funcs.items():
    head_end = body.index("{")
    for r in set(REF.findall(body[head_end:])):
        if r != f:
            users[r].add(f)
for g, (sz, rest) in ir_globals.items():
    for r in set(REF.findall(rest)):
        if r != g:
            users[r].add(g)

# ---- definitions -> files
SRC_FILES = sorted([*(ROOT / "firmware" / "src").glob("*.[ch]"), *(ROOT / "firmware" / "hal").glob("*.[hS]"),
                    *(ROOT / "firmware").glob("*.S"), *(ROOT / "build" / "gen").glob("*.h")])
DEFRE = re.compile(r"^(?:static|const|extern|__attribute__|struct|union|enum|unsigned|signed|void|int|char|float|double|uint\w*|int\w*|bool|[a-z_][\w]*_t)\b[^;{}()]*?\b([A-Za-z_]\w*)\s*(?:\[[^\]]*\]\s*)*(?:\(|=|;|__attribute__)", re.M)
def_file = {}
for f in SRC_FILES:
    text = f.read_text(errors="replace")
    text = re.sub(r"/\*.*?\*/", lambda m: "\n" * m.group(0).count("\n"), text, flags=re.S)
    text = re.sub(r"//[^\n]*", "", text)
    text = re.sub(r"__attribute__\s*\(\((?:[^()]|\([^()]*\))*\)\)", " ", text)
    rel = str(f.relative_to(ROOT)).replace("firmware/", "")
    if f.suffix == ".S":
        for m in re.finditer(r"^\s*([A-Za-z_]\w*):", text, re.M):
            def_file.setdefault(m.group(1), rel)
        continue
    for m in DEFRE.finditer(text):
        name = m.group(1)
        # skip local variable definitions: require column-0 start (the regex is anchored by ^)
        def_file.setdefault(name, rel)
    # macro-generated tables and _Static_assert leftovers are rare; fallback below

SRC_TEXT = {str(f.relative_to(ROOT)).replace("firmware/", ""): f.read_text(errors="replace") for f in SRC_FILES}
_fb = {}
def fallback_file(name):
    if name in _fb:
        return _fb[name]
    best, n = "?", 0
    rx = re.compile(r"\b" + re.escape(name) + r"\b")
    for rel, t in SRC_TEXT.items():
        k = len(rx.findall(t))
        if k > n:
            best, n = rel, k
    _fb[name] = best
    return best
def file_of(name):
    base = name.split(".")[0] if not name.startswith(".") else name
    if name in def_file:
        return def_file[name]
    if base in def_file:
        return def_file[base]
    if not name.startswith(".") and not name.startswith("switch.table"):
        fb = fallback_file(base)
        if fb != "?":
            return fb
    # a string: the file of its first user
    if name.startswith(".str") or name.startswith("switch.table") or name.startswith(".GJTIE"):
        for u in sorted(users.get(name, ())):
            fu = file_of(u)
            if fu != "?":
                return fu
    return "?"

GEN_KIND = {"ui_icons.h": "icons", "ui_fonts.h": "fonts", "ui_keycaps.h": "keycaps", "ui_palettes.h": "palettes",
            "felucca_samples.h": "samples", "felucca_tables.h": "tables", "felucca_fm6.h": "presets"}
def kind_of(s, fname):
    n = s["name"]
    if s["sect"] == ".data":
        return "data (.data init)"
    if s["sect"] == ".ram_text":
        return "code (RAM)"
    if s["func"]:
        return "code"
    f = Path(fname).name
    if f in GEN_KIND:
        return GEN_KIND[f]
    if n.startswith("ENG_") or "%struct.engine" in ir_globals.get(n, (0, ""))[1]:
        return "engine descriptors"
    if "PRESET" in n.upper() or "_PRESETS" in n or "preset_t" in ir_globals.get(n, (0, ""))[1] or "%struct.preset" in ir_globals.get(n, (0, ""))[1]:
        return "presets"
    if f in ("plaits_tables.h", "stmlib_tables.h", "plaits_wt8.h", "cset_data.h", "j6phrase_data.h", "uac_fir.h"):
        return "tables"
    if n.startswith(".GJTIE") or n.startswith("switch.table"):
        return "jump tables"
    if "N_" == n[:2] or n.endswith("_NAME") or n.endswith("_NAMES") or "[0 x i8*]" in ir_globals.get(n, (0, ""))[1] or "x i8*]" in ir_globals.get(n, (0, ""))[1]:
        return "strings (name tables)"
    return "const tables"

# ---- references from code (disassembly) and from data (pointer words)
addr_sym = {}
for s in sized:
    addr_sym[s["addr"]] = s
addrs_sorted = sorted(addr_sym)
import bisect
def sym_at(a):
    i = bisect.bisect_right(addrs_sorted, a) - 1
    if i < 0:
        return None
    s = addr_sym[addrs_sorted[i]]
    return s if s["addr"] <= a < s["addr"] + s["size"] else None

refs = defaultdict(set)
cur = None
dis = Path(dis_path).read_text()
for ln in dis.splitlines():
    m = re.match(r"^([A-Za-z_.$][\w.$]*):$", ln)
    if m:
        cur = m.group(1)
        continue
    ma = re.match(r"^\s*([0-9a-f]+):", ln)
    if ma:                                   # the containing sized symbol (jump-table labels .GJTIE* are size 0)
        t = sym_at(int(ma.group(1), 16))
        if t:
            cur = t["name"]
    if cur is None:
        continue
    for mm in re.finditer(r"<([\w.$]+)(?:\+0x[0-9a-f]+)? : ([0-9a-f]+) >", ln):
        a = int(mm.group(2), 16)
        nm = mm.group(1)
        t = by_name.get(nm) if nm in by_name and by_name[nm]["size"] > 0 else sym_at(a)
        if t and t["name"] != cur:
            refs[cur].add(t["name"])
    for mm in re.finditer(r"= (-?\d+)\b", ln):            # objdump annotates even addresses only: the immediates
        v = int(mm.group(1)) & 0xFFFFFFFF
        if 0x02000000 <= v < 0x02100000 or 0x01C00000 <= v < 0x01C80000:
            t = sym_at(v)
            if t and t["name"] != cur:
                refs[cur].add(t["name"])
img = Path(bin_path).read_bytes()
def img_at(a, n):
    if a >= APP_XIP and a - APP_XIP + n <= len(img):
        return img[a - APP_XIP:a - APP_XIP + n]
    return None
for s in sized:
    if s["func"] or s["sect"] != ".text":
        continue
    blob = img_at(s["addr"], s["size"])
    if not blob:
        continue
    for off in range(0, len(blob) - 3, 2):
        w = struct.unpack_from("<I", blob, off)[0]
        if 0x02000000 <= w < 0x02100000 or 0x01C00000 <= w < 0x01C80000:
            t = sym_at(w)
            if t and t["name"] != s["name"]:
                refs[s["name"]].add(t["name"])
# .data initialisers live at _data_load in the image
data_load = by_name["_data_load"]["addr"] if "_data_load" in by_name else None
data_org = 0x01C08000
for s in sized:
    if s["sect"] != ".data" or data_load is None:
        continue
    blob = img_at(data_load + s["addr"] - data_org, s["size"])
    if not blob:
        continue
    for off in range(0, len(blob) - 3, 2):
        w = struct.unpack_from("<I", blob, off)[0]
        if 0x02000000 <= w < 0x02100000 or 0x01C00000 <= w < 0x01C80000:
            t = sym_at(w)
            if t and t["name"] != s["name"]:
                refs[s["name"]].add(t["name"])

roots = {s["name"] for s in sized if s["obj"] and s["obj"].endswith(".o")}   # crt0, fm1_vec, fm1_isr, fm1_cpu1
roots |= {"_start"}
# IR-level users of strings for attribution; and reachability over the ELF graph
reached, todo = set(), list(roots)
while todo:
    n = todo.pop()
    if n in reached:
        continue
    reached.add(n)
    todo += [t for t in refs.get(n, ()) if t not in reached]
# aliases and merged globals: a symbol inside a reached symbol's range is reached with it
for s in sized:
    if s["name"] in reached:
        continue
    for r in reached:
        rs = by_name.get(r)
        if rs and rs["size"] and rs["addr"] <= s["addr"] < rs["addr"] + rs["size"] and rs["sect"] == s["sect"]:
            reached.add(s["name"])
            break
dead = [s for s in sized if s["name"] not in reached]

# ---- strings in the final image: from the optimized IR
strings = {}
for g, (sz, rest) in ir_globals.items():
    if sz is not None and "c\"" in rest and g.startswith(".str"):
        strings[g] = sz
str_total = sum(strings.values())
str_by_file = defaultdict(int)
for g, sz in strings.items():
    str_by_file[file_of(g)] += sz

# ---- tables
sect_text = 0
for ln in Path(syms_path).read_text().splitlines():
    pass
total_img = len((OUT / "felucca.bin").read_bytes())        # .text + .ram_text + .data as the flash holds them
sized_total = sum(s["size"] for s in sized)
ranges, covered, end = sorted((s["addr"], s["addr"] + s["size"]) for s in sized if s["sect"] == ".text"), 0, 0
for a, b in ranges:                                           # the union: aliases and merged globals once
    if b > end:
        covered += b - max(a, end)
        end = b
by_file = defaultdict(lambda: defaultdict(int))
for s in sized:
    f = file_of(s["name"])
    by_file[f][kind_of(s, f)] += s["size"]
for f, n in str_by_file.items():
    by_file[f]["strings"] += n
unmapped = sorted({s["name"] for s in sized if file_of(s["name"]) == "?"}, key=lambda n: -by_name[n]["size"])

out = {
    "image": total_img, "sized": sized_total, "strings": str_total,
    "by_file": {f: dict(k) for f, k in by_file.items()},
    "top": [(s["name"], s["size"], file_of(s["name"]), kind_of(s, file_of(s["name"]))) for s in sorted(sized, key=lambda s: -s["size"])[:60]],
    "dead": [(s["name"], s["size"], file_of(s["name"]), s["func"], sorted(users.get(s["name"], ()))[:6]) for s in sorted(dead, key=lambda s: -s["size"])],
    "unmapped": [(n, by_name[n]["size"]) for n in unmapped],
    "nsyms": len(sized), "nstrings": len(strings),
}
if "--json" in sys.argv:
    Path(sys.argv[sys.argv.index("--json") + 1]).write_text(json.dumps(out, indent=1))

def fmt(n):
    return f"{n:,}".replace(",", " ")
print(f"image {fmt(total_img)} B (.text {fmt(len(img))} B); .text covered by sized symbols {fmt(covered)} B ({len(sized)} symbols); "
      f"the gap {fmt(len(img) - covered)} B holds the strings ({fmt(str_total)} B in the IR, {len(strings)}), the .S code, "
      f"the jump tables and the alignment")
kinds = defaultdict(int)
for f, k in by_file.items():
    for kk, v in k.items():
        kinds[kk] += v
print("\nBY KIND")
for k, v in sorted(kinds.items(), key=lambda x: -x[1]):
    print(f"  {k:24s} {fmt(v):>9}")
print("\nBY FILE (total, code, const, strings)")
rows = []
for f, k in by_file.items():
    code = k.get("code", 0) + k.get("code (RAM)", 0)
    const = sum(v for kk, v in k.items() if kk not in ("code", "code (RAM)", "strings"))
    rows.append((f, sum(k.values()), code, const, k.get("strings", 0)))
for f, t, c, k, st in sorted(rows, key=lambda r: -r[1]):
    print(f"  {f:28s} {fmt(t):>8} {fmt(c):>8} {fmt(k):>8} {fmt(st):>7}")
print("\nLARGEST")
for n, sz, f, k in out["top"][:int(sys.argv[sys.argv.index("--top") + 1]) if "--top" in sys.argv else 40]:
    print(f"  {fmt(sz):>8}  {n:36s} {f:26s} {k}")
print(f"\nDEAD (not reached from _start / the vectors / core 1 through calls and data pointers): {len(dead)}, {fmt(sum(s['size'] for s in dead))} B")
for n, sz, f, fn, us in out["dead"]:
    print(f"  {fmt(sz):>7}  {'F' if fn else 'D'}  {n:36s} {f:24s} IR users: {', '.join(us) or '-'}")
print(f"\nUNMAPPED ({len(unmapped)}): " + ", ".join(f"{n}:{sz}" for n, sz in out['unmapped'][:40]))
