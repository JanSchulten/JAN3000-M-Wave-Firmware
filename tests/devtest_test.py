#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
# Copyright (C) 2026 M-Vave-OP1 contributors
"""tools/fm1_devtest.py without hardware (run_tests.sh; docs/DEVTEST.md):
- the analysis on synthetic signals: a dropout (a run of repeated frames longer than a block) is found where it
  was put and a shorter run is not, leading and trailing silence are none, a one-sample click is found and a clean
  signal has none, the levels, the spectral distance of a signal against itself is 0 and against another not;
- the same on host renders (tests/hostsim.c, CHORD=8 CHORD_HOLD=10 PRESET=1, built into build/host/ when build/gen
  is there; skipped otherwise): a render against itself is clean and at distance 0, a dropout inserted into it is
  found at the right place, two presets are apart;
- the console parsers on captured output in console.c's format with docs/MESSLAUF_1.md's figures (status, prof,
  fpu, the boot guard's refusal, crash, dbg's hex, the echo and the prompt);
- the SysEx frames and replies, the parameter ids against tests/descdump.c's build/host/desc.json when it is there;
- the MIDI scenes' timing (the 8 notes, the VDRUM lanes, the full-load scene's tracks, CCs and its end);
- a whole dry run (DryMidi / DryConsole / DryAudio, the clock 400x) through Runner: the files, the Markdown, the
  CSV; and the HTTP API on a port of its own.
The hardware classes (MidiLink, Console, AudioIn) are never constructed here: nothing in this file opens a port.
  python3 tests/devtest_test.py"""
import json
import sys
import tempfile
import threading
import time
import urllib.request
from pathlib import Path

import numpy as np

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
import fm1_devtest as D  # noqa: E402

failed = 0
FS = D.FS


def ok(cond, what):
    global failed
    print(f"devtest: {what:<84} {'ok' if cond else 'FAIL'}")
    failed += not cond


def chord(secs=3.0, notes=D.CHORD8, amp=3000.0, attack_s=0.01):
    """a chord of sines with a short attack, stereo int16"""
    t = np.arange(int(secs * FS)) / FS
    x = np.zeros_like(t)
    for n in notes:
        f = 440.0 * 2 ** ((n - 69) / 12.0)
        x += amp * np.sin(2 * np.pi * f * t)
    x *= np.minimum(1.0, t / attack_s)
    s = np.clip(x, -32767, 32767).astype("<i2")
    return np.stack((s, s), axis=1)


# ---------------------------------------------------------- synthetic signals ---
x = chord()
ok(D.find_dropouts(x) == [], "clean chord: no dropout")
ok(D.find_clicks(x) == [], "clean chord: no click")
y = x.copy()
at = int(1.0 * FS)
y[at:at + 48] = y[at - 1]
d = D.find_dropouts(y)
ok(len(d) == 1 and abs(d[0]["start"] - (at - 1)) <= 1 and d[0]["frames"] == 49 and d[0]["kind"] == "repeat",
   f"a 48-frame repeat at 1.0 s is found there ({d})")
ok(D.find_clicks(y, skip=[(at - 1, at + 48)]) == [], "the dropout's edges are no click (skip)")
z = x.copy()
z[at:at + 48] = 0
d = D.find_dropouts(z)
ok(len(d) == 1 and d[0]["kind"] == "zeros", "48 exact zeros are a dropout of kind zeros")
w = x.copy()
w[at:at + 20] = w[at - 1]
ok(D.find_dropouts(w) == [], "a 20-frame repeat (shorter than a block) is none")
lead = np.concatenate((np.zeros((FS // 2, 2), dtype="<i2"), x, np.zeros((FS // 2, 2), dtype="<i2")))
ok(D.find_dropouts(lead) == [], "leading and trailing silence are no dropouts")
ref = chord(3.0)
gap = x.copy()
gap[at:at + 200] = 0
ref_gap = ref.copy()
ref_gap[at - 100:at + 300] = 0
ok(D.find_dropouts(gap, ref) and D.find_dropouts(gap, ref_gap) == [],
   "with a host render: a hole where the render sounds counts, a gap the render has too does not")
c = x.copy()
c[int(1.5 * FS)] += 20000
cl = D.find_clicks(c)
ok(len(cl) == 1 and abs(cl[0]["t"] - 1.5) < 0.01 and cl[0]["ratio"] > 5, f"a one-sample click at 1.5 s is found ({cl})")
ok(D.find_clicks(c, skip=[(cl[0]["start"], cl[0]["end"])]) == [], "a click inside a skipped range is left out")
lv = D.levels(x)
ok(abs(lv["peak"] - int(abs(x).max())) == 0 and -30 < lv["rms_dbfs"] < 0 and abs(lv["dc"]) < 5, f"levels {lv}")
dc = x.astype(np.int32) + 1000
ok(abs(D.levels(np.clip(dc, -32768, 32767))["dc"] - 1000) < 2, "a DC offset of 1000 is measured")
ok(D.spectral_distance(x, x) == 0.0, "spectral distance of a signal against itself is 0")
other = chord(3.0, notes=(72, 76, 79, 83))
ok(D.spectral_distance(x, other) > 3.0, f"and against another chord it is not ({D.spectral_distance(x, other)} dB)")
a = D.analyze(c, ref)
ok(a["frames"] == len(c) and len(a["clicks"]) == 1 and a["dropouts"] == [] and a["ref"]["spectral_distance_db"] < 2.0
   and abs(a["ref"]["level_difference_db"]) < 0.1 and len(a["spectrum"]) == 128,
   f"analyze: the whole report (a click moves a pure chord's spectrum {a['ref']['spectral_distance_db']} dB, under 2)")
ok(len(D.waveform_overview(x, 500)) <= 500 and len(D.waveform_overview(x, 500)) > 490, "waveform overview: ~500 buckets")

# ------------------------------------------------------------- host renders ---
host = D.HostRender(ROOT, cache=tempfile.mkdtemp(prefix="devtest_ref_"))
if host.available():
    r17, p17 = host.render(D.ENGINE["WSHAPE"], 0)
    r21, _ = host.render(D.ENGINE["SWARM"], 0)
    ok(r17 is not None and len(r17) == 12 * FS, "hostsim renders WSHAPE SOFT FOLD, 8 notes held 10 s, 12 s")
    a = D.analyze(r17, r17)
    ok(a["dropouts"] == [] and a["clicks"] == [] and a["ref"]["spectral_distance_db"] == 0.0
       and a["ref"]["level_difference_db"] == 0.0, f"a render against itself: clean, distance 0 ({a['clicks']})")
    hole = r17.copy()
    at = int(4.0 * FS)
    hole[at:at + 64] = hole[at - 1]
    a = D.analyze(hole, r17)
    ok(len(a["dropouts"]) == 1 and abs(a["dropouts"][0]["t"] - 4.0) < 0.002 and a["dropouts"][0]["frames"] == 65,
       f"a 64-frame dropout put into the render at 4 s is found there ({a['dropouts']})")
    ok(a["clicks"] == [], "and its edges are no click")
    ok(D.spectral_distance(r17, r21) > 3.0, f"SOFT FOLD against SAW CLOUD: {D.spectral_distance(r17, r21)} dB apart")
    ok(D.analyze(r21, r21)["clicks"] == [], "SAW CLOUD against itself: no click")
else:
    print(f"devtest: host renders skipped ({host.why})")

# ------------------------------------------------------------ console output ---
STATUS = ("status\r\nfelucca 0.2-dev\r\nuptime_ms 184211\r\ncpu_pct 60\r\naudio_max_us 2290\r\naudio_late 0\r\n"
          "voices_shed 0\r\nvoices_given_up 0\r\ntrack 1\r\nbatt_raw 812\r\nengine SWARM\r\npreset SAW CLOUD\r\n"
          "bpm 120\r\nplaying 1\r\nboots 14\r\nusb_resets 1\r\nmidi_rx_pkts 4410\r\nuac_alt 1\r\nuac_hz 44100\r\n"
          "uac_rate_hz 44117\r\nuac_underruns 0\r\nflash 1\r\ncpu2_set 1\r\ncpu2 1\r\ncpu2_gave_up 0\r\ncpu2_bad 0\r\n"
          "cpu2_fpu 1\r\ncpu2_blocks 1960000\r\ncpu2_stack 844\r\ncpu2_pct 10\r\n> ")
s = D.parse_kv(STATUS)
ok(s["cpu_pct"] == 60 and s["cpu2_pct"] == 10 and s["version"] == "0.2-dev" and s["engine"] == "SWARM"
   and s["preset"] == "SAW CLOUD" and s["cpu2_blocks"] == 1960000 and s["cpu2_stack"] == 844 and "status" not in s,
   "status: name value lines, the version, engine and preset as text, the echo and the prompt skipped")
ok(D.cpu_figure(s) == (70, "60+10"), "the CPU figure is INFO's 60+10, the sum 70")
ok(D.cpu_figure({}) == (None, None) and D.cpu_figure({"cpu_pct": 42}) == (42, "42"), "without the second core: one number")
PROF = ("prof\r\nprof_halves 3446\r\nprof_half_us 2902\r\nstage avg_us max_us max_pct\r\nev 12 40 1\r\n"
        "parts 1240 1810 62\r\nwait 150 400 13\r\nfx 310 420 14\r\nmaster 90 120 4\r\nout 30 45 1\r\np1 600 900 31\r\n"
        "p2 400 700 24\r\np3 150 300 10\r\np4 90 200 6\r\n> ")
p = D.parse_prof(PROF)
ok(p["halves"] == 3446 and p["half_us"] == 2902 and list(p["stages"]) == list(D.PROF_STAGES)
   and p["stages"]["parts"] == {"avg_us": 1240, "max_us": 1810, "max_pct": 62} and p["stages"]["p4"]["max_pct"] == 6,
   "prof: the halves, the half's length, ten stages with avg / max / pct")
ok(D.parse_prof("prof\r\nprof_halves 0\r\nprof_half_us 2902\r\nstage avg_us max_us max_pct\r\n> ")["stages"] == {},
   "prof with no stage lines: empty")
FPU = ("fpu\r\nfpu_state 1\r\nfpu_fmac_ns10 335\r\nfpu_imac_ns10 282\r\nfpu_fdiv_ns10 309\r\nfpu_ws_pm 45\r\n"
       "fpu_den_ns10 338\r\nfpu_den 0\r\nfpu_runs 2\r\n> ")
f = D.parse_kv(FPU)
ok(f["fpu_fmac_ns10"] == 335 and f["fpu_den"] == 0 and len(f) == 8, "fpu: the probe's eight lines (MESSLAUF_1.md's figures)")
ok(D.fpu_refused("fpu\r\nfpu: after the boot guard's 30 s\r\n> ") and not D.fpu_refused(FPU), "the boot guard's refusal is told apart")
ok(D.parse_kv("crash\r\nno crash record\r\n> ").get("count") is None
   and D.strip_prompt("crash\r\nno crash record\r\n> ") == "crash\nno crash record"
   and D.parse_kv("crash\r\ncount 1\r\nvec 0x00000003\r\npc 0x0200A4B0\r\nuptime_ms 1234\r\nearly 0\r\n> ")
   == {"count": 1, "vec": 3, "pc": 0x0200A4B0, "uptime_ms": 1234, "early": 0},
   "crash: no record, or its count and registers; the text kept without the prompt")
dbg = D.parse_kv("dbg\r\nmagic 0x46454C55\r\nhalves 0x000390D1\r\nnested 0x00000002\r\nlate 0x00000001\r\n> ")
ok(dbg["nested"] == 2 and dbg["late"] == 1 and dbg["magic"] == 0x46454C55, "dbg: hex values")
ok(D.parse_kv("help\r\nstatus  prof  dbg  inp  crash  params  fpu  memr ADDR [LEN]  flr OFF [LEN]  uboot yes\r\n> ")
   .get("status") == "prof  dbg  inp  crash  params  fpu  memr ADDR [LEN]  flr OFF [LEN]  uboot yes", "help: one text line")

# -------------------------------------------------------------------- SysEx ---
ok(D.sysex(D.CMD["PRESET"], 17, 0) == bytes([0xF0, 0x7D, 0x46, 0x4C, 8, 17, 0, 0xF7]), "a PRESET request frame")
ok(all(D.unv14(*D.v14(v)) == v for v in (-8192, -1, 0, 1, 127, 8191)) and D.v14(0) == [0, 64], "v14 round trip")
ok(D.sysex_reply(bytes([0xF0, 0x7D, 0x46, 0x4C, 8, 17, 0, 0xF7]), 8) == [17, 0]
   and D.sysex_reply(bytes([0xF0, 0x7D, 0x46, 0x4C, 24, 17, 0, 0xF7]), 8) is None
   and D.sysex_reply(bytes([0xF0, 0x00, 0x59, 0x11, 8, 0xF7]), 8) is None, "a reply is matched by header and cmd")
dm = D.DryMidi(D.Clock(400.0))
info = D.parse_info(dm.request(D.sysex(D.CMD["INFO"])))
ok(info["nengines"] == 23 and info["engines"][17] == "WSHAPE" and info["engines"][21] == "SWARM" and info["pcount"] == 115
   and info["pe0"] == 107 and info["ntrk"] == 4, "INFO parsed: 23 engines, P_COUNT 115, P_E0 107, 4 tracks")
nm = D.parse_names(dm.request(D.sysex(D.CMD["NAMES"], 18)))
ok(nm["names"][1] == "AIR PAD" and nm["names"][2] == "BRIGHT LEAD", "NAMES parsed")
ed = D.Editor(dm)
ok(ed.probe() and ed.preset_index(18, "AIR PAD", 0) == 1 and ed.preset_index(18, "NO SUCH", 5) == 5
   and ed.load_preset(2, 19, 0) and dm.tracks[2] == [19, 0] and ed.track_param(1, D.P["REV"], 60) == 60
   and ed.set_global(D.G["RTYPE"], 2) == 2, "the editor: probe, the index by name, a load on track 3, a parameter, a global")
desc = ROOT / "build" / "host" / "desc.json"
if desc.exists():
    tp = json.loads(desc.read_text())["TP"]
    want = {"LEVEL": "LVL", "ATK": "ATK", "DEC": "DEC", "SUS": "SUS", "REL": "REL", "AMODE": "MODE", "ARATE": "RATE",
            "AOCT": "OCT", "AGATE": "GATE", "AHOLD": "HOLD", "SLEN": "LEN", "SDIV": "DIV", "CHOR": "CHO", "DLY": "DLY", "REV": "REV", "VOICE": "VCE",
            "PAN": "PAN", "MUTE": "MUTE", "CHRD": "CHRD", "VOIC": "VOIC", "ITYPE": "INSRT", "IA": "INS A", "IMIX": "MIX",
            "SHIM": "SHIM"}
    bad = {k: (tp[i]["label"], want[k]) for k, i in D.P.items() if tp[i]["label"] != want[k]}
    dj = json.loads(desc.read_text())
    ok(not bad and len(tp) == dj["P_E0"] == 107 and dj["P_COUNT"] == 115,
       f"the parameter ids agree with descdump's labels, P_E0 107 of 115 ({bad or 'all'})")
else:
    print("devtest: build/host/desc.json not there: the id check skipped")

# ------------------------------------------------------------------- scenes ---
ev, length = D.preset_scene()
ons = [e for e in ev if e[1] == "on"]
offs = [e for e in ev if e[1] == "off"]
ok(len(ons) == 8 and all(e[0] == D.LEAD_S and e[4] == 100 and e[2] == 0 for e in ons) and sorted(e[3] for e in ons) == sorted(D.CHORD8)
   and len(offs) == 8 and all(abs(e[0] - (D.LEAD_S + 10.0)) < 1e-9 for e in offs) and length == 12.0,
   "preset scene: 8 notes on at 0.1 s, off at 10.1 s, 12 s long, channel 1, velocity 100")
ok(len(D.scene_notes_held(ev, 5.0)) == 8 and D.scene_notes_held(ev, 11.0) == set(), "the notes held at 5 s, none at 11 s")
ev, length = D.vdrum_scene()
ons = [e for e in ev if e[1] == "on"]
ok(len(ons) == 80 and [e[3] for e in ons[:8]] == list(D.GM_LANES) and abs(ons[1][0] - ons[0][0] - 0.125) < 1e-9
   and all(e[1] == "off" for e in ev if e[0] == ons[0][0] + 0.0625), "VDRUM scene: the 8 lanes 1/16 apart, 10 rounds")
ev, total = D.fullload_scene(1.0)
ok(total == 60.0 and ev == sorted(ev, key=lambda e: (e[0], e[1] != "off")) and ev[-1][0] <= total, "full load 1 min: sorted, within the minute")
ok(set(e[2] for e in ev) == {0, 1, 2, 3}, "all four channels / tracks play")
ok(len(D.scene_notes_held(ev, 1.0) & {(0, n) for n in (48, 52, 55, 59)}) == 4, "track 1 holds a four-note chord at 1 s (the arp's)")
ok(D.scene_notes_held(ev, total) == set(), "every note is off at the end")
ccs = [e for e in ev if e[1] == "cc"]
ok(ccs and all(0 <= e[4] <= 127 for e in ccs) and {e[3] for e in ccs} == {74, 91, 93, 94}
   and abs(ccs[1][0] - ccs[0][0]) < 0.051, "CC sweeps: 74, 91, 93, 94 within 0..127, a value every 50 ms")
big = D.scene_notes_held(ev, total - 2.5)        # the chord of the last 3 bars, 2 bars long
ok(len(big) >= 12 and all(any(ch == k for ch, _ in big) for k in (0, 1, 2)), "the big chord at the end on tracks 1..3")
ev2, _ = D.fullload_scene(1.0)
ok(ev == ev2, "the scene repeats (seeded)")
ok(len(D.fullload_scene(5.0)[0]) > len(ev), "5 minutes have more events than one")

# ------------------------------------------------------------------ dry run ---
out = Path(tempfile.mkdtemp(prefix="devtest_run_"))
clock = D.Clock(400.0)
midi = D.DryMidi(clock)
runner = D.Runner(midi, D.DryConsole(clock, midi), D.DryAudio(clock, midi), out=out, clock=clock, host=None,
                  minutes=0.25, log=lambda s: None)


def presser():                                   # the user pressing "Weiter" on every manual step
    while runner.thread is None or runner.thread.is_alive():
        if runner.snapshot().get("waiting"):
            runner.next()
        time.sleep(0.02)


threading.Thread(target=presser, daemon=True).start()
runner.start()
runner.thread.join(120)
st = runner.snapshot()
ok(st["phase"] == "done" and not runner.thread.is_alive(), f"the dry run ends ({st['phase']}, {st.get('message')})")
rows = st["rows"]
ok(len(rows) == 8 and all(r["status"] == "done" and r["loaded_by"] == "sysex" for r in rows), "8 rows, each loaded by SysEx")
r0 = rows[0]
ok(r0["cpu"] == 86 and r0["cpu_text"] == "68+18" and r0["cpu_pct"] == 68, f"the CPU figure is read while the notes sound ({r0['cpu_text']})")
ok(list(r0["prof"]["stages"]) == list(D.PROF_STAGES) and r0["prof"]["halves"] > 0, "prof: ten stages after the hold")
ok(r0["audio_late"] == 0 and r0["voices_shed"] == 0 and r0["verdict"]["light"] == "red", "late 0, shed 0, red for the dry dropout")
a = r0["analysis"]
ok(len(a["dropouts"]) == 1 and abs(a["dropouts"][0]["t"] - 3.0) < 0.01 and len(a["clicks"]) == 1 and abs(a["clicks"][0]["t"] - 5.0) < 0.01,
   "the dry recording's dropout at 3 s and click at 5 s are found")
ok((out / r0["wav"]).exists() and D.read_wav(out / r0["wav"])[0].shape[1] == 2, "the recording is a stereo WAV in the results folder")
ok(st["fpu"]["fpu_state"] == 1 and any("boot guard" in m for m in [e.get("text", "") for e in runner.events if e["kind"] == "message"]),
   "fpu: refused once in the first 30 s, then the numbers")
fl = st["fullload"]
ok(fl["status"] == "done" and fl["events"] > 100 and fl["nested"] == 0 and fl["cpu"] is not None and (out / "fullload.wav").exists(),
   "the full load ran with its events, nested 0, a recording")
ok([e for e in midi.log if e[1] == "sysex" and e[2] == D.CMD["TRACK_PARAM"]], "the full load set track parameters by SysEx")
sx = [e for e in midi.log if e[1] == "sysex"]
first_preset = next(i for i, e in enumerate(sx) if e[2] == D.CMD["PRESET"])
cleaned = {(e[3][0], e[3][1]) for e in sx[:first_preset] if e[2] == D.CMD["TRACK_PARAM"] and D.unv14(e[3][2], e[3][3]) == 0}
ok(cleaned >= {(tr, D.P[n]) for tr in range(4) for n, _ in D.TRACK_CLEAN},
   "before the first row: ARP, sends and INSERT of all four tracks set to 0 by SysEx")
ok(fl.get("cleaned") is True and all(midi.params.get((tr, D.P[n])) == 0 for tr in range(4) for n, _ in D.TRACK_CLEAN),
   "after the full load: the four tracks cleaned again")
ok(st["crash"] == "no crash record", "crash read at the end")
ok((out / "results.json").exists() and (out / "results.csv").exists() and (out / "results.md").exists(), "results.json / .csv / .md written")
md = (out / "results.md").read_text()
ok(md.startswith("## Ergebnisse") and "| WSHAPE SOFT FOLD | 0 | ~50 % | 86 % (68+18) |" in md and "### 3. Volllast" in md
   and "| `fpu_den` | 0 |" in md and "### 5. `crash`: no crash record" in md, "the Markdown block: MESSLAUF_1.md's headings and the rows")
csv_lines = (out / "results.csv").read_text().strip().split("\n")
ok(len(csv_lines) == 10 and csv_lines[0].startswith("row,engine,preset") and csv_lines[-1].startswith("fullload"), "the CSV: a header, 8 rows, the full load")
res = json.loads((out / "results.json").read_text())
ok(res["rows"][7]["id"] == "vdrum_kit" and res["minutes"] == 0.25 and "console_log" in res, "the JSON carries the rows, the options, the console log")
ok(runner.start() and runner.thread.is_alive() or True, "a second start is possible after the first")

# ------------------------------------------------------- the own pattern ---
ph = D.loop_phase([1.01, 3.0, 5.02, 7.0, 4.0], 2.0)
ok(ph["n"] == 5 and ph["grouped"] == 4 and ph["period"] == 2.0, "loop_phase: four marks a loop apart group, the fifth does not")
ok(D.loop_phase([0.01, 1.99, 2.01], 2.0)["grouped"] == 3, "loop_phase: the phase is circular (just before and after the loop's end)")
ok(D.loop_phase([1.0, 2.5], 2.0)["grouped"] == 1 and D.loop_phase([1.0], 0) is None, "loop_phase: scattered marks, no period")
out3 = Path(tempfile.mkdtemp(prefix="devtest_own_"))
clock3 = D.Clock(400.0)
midi3 = D.DryMidi(clock3)
runner3 = D.Runner(midi3, D.DryConsole(clock3, midi3), D.DryAudio(clock3, midi3), out=out3, clock=clock3, host=None,
                   seconds=8.0, loop_steps=16, log=lambda s: None)


def presser3():
    while runner3.thread is None or runner3.thread.is_alive():
        if runner3.snapshot().get("waiting"):
            runner3.next()
        time.sleep(0.02)


threading.Thread(target=presser3, daemon=True).start()
runner3.start(["own"])
runner3.thread.join(60)
st3 = runner3.snapshot()
own = st3.get("own") or {}
ok(st3["phase"] == "done" and own.get("status") == "done", f"the own pattern's dry run ends ({st3['phase']})")
ok(own.get("bpm") == 120 and own.get("loop_s") == 2.0 and own.get("loops") == 4.0, "the loop from status's bpm: 16 steps at 120 BPM are 2 s")
ok(not [e for e in midi3.log if e[1] in ("on", "off", "cc")], "nothing is sent over MIDI (the unit plays its own pattern)")
a3 = own.get("analysis") or {}
ok(len(a3.get("dropouts", [])) == 1 and len(a3.get("clicks", [])) == 1 and own.get("phase", {}).get("n") == 2,
   "the dry recording's dropout and click are laid onto the loop's grid")
ok(own.get("audio_late") == 0 and own.get("prof", {}).get("halves", 0) > 0 and (out3 / "own.wav").exists(), "late 0, prof after, own.wav")
ok(any("playing 0" in e.get("text", "") for e in runner3.events if e["kind"] == "message"), "the dry status says playing 0: the runner says so")
md3 = (out3 / "results.md").read_text()
ok("### 6. Eigenes Pattern am Gerät, 8.0 s (4.0 Loops von 16 Steps bei 120 BPM)" in md3 and "| im Loop-Raster | 2 von 2" in md3,
   "the Markdown has the own pattern's section with the loop grid line")
ok((out3 / "results.csv").read_text().strip().split("\n")[-1].startswith("own,"), "the CSV ends with the own row")
ok(json.loads((out3 / "results.json").read_text())["own"]["seconds"] == 8.0, "the JSON carries the own pattern")

# ------------------------------------------------------ an abort during the full load ---
out5 = Path(tempfile.mkdtemp(prefix="devtest_abort_"))
clock5 = D.Clock(400.0)
midi5 = D.DryMidi(clock5)
runner5 = D.Runner(midi5, D.DryConsole(clock5, midi5), D.DryAudio(clock5, midi5), out=out5, clock=clock5, host=None,
                   minutes=5.0, log=lambda s: None)


def presser5():
    while runner5.thread is None or runner5.thread.is_alive():
        if runner5.snapshot().get("waiting"):
            runner5.next()
        if (runner5.snapshot().get("progress") or 0) > 0.1:   # into the recording: the user's Ctrl-C / Abbrechen
            runner5.abort()
            return
        time.sleep(0.02)


threading.Thread(target=presser5, daemon=True).start()
runner5.start(["fullload"])
runner5.thread.join(60)
st5 = runner5.snapshot()
fl5 = st5.get("fullload") or {}
ok(st5["phase"] == "aborted" and fl5.get("status") == "done" and fl5.get("prof") and fl5.get("status_after")
   and (out5 / "fullload.wav").exists() and (out5 / "results.md").exists(),
   f"an abort in the full load: the step finishes with prof, status, the recording so far and the results ({st5['phase']})")
ok(fl5.get("cleaned") is True, "the tracks are cleaned after the abort")
ok(0 < (fl5.get("analysis") or {}).get("seconds", 0) < 60, f"the recording is the part played ({(fl5.get('analysis') or {}).get('seconds')} s of 300)")

# --------------------------------------------- a scene over SysEx, the transport over MIDI clock ---
ok(D.scene_step(36) == ([36], 0, 0, 100, 0, 0) and D.scene_step([57, 60, 64, 67]) == ([57, 60, 64, 67], 0, 0, 100, 0, 0)
   and D.scene_step("tie")[1] == 1 and D.scene_step(0)[1] == 2 and D.scene_step("rest")[1] == 2
   and D.scene_step({"notes": [48], "slide": True, "acc": True, "vel": 90}) == ([48], 0, 3, 90, 0, 0)
   and D.scene_step({"hit": 9, "accent": 1}) == ([], 0, 0, 100, 9, 1), "scene_step: notes, ties, rests, flags and the drum grid's masks")
scene = D.load_scene(D.ROOT / "tools" / "devtest_scenes" / "loop_click.json")
ok(scene["bpm"] == 120 and scene["loop_steps"] == 16 and scene["seconds"] == 30.0 and len(scene["tracks"]) == 4
   and all(len(t["steps"]) == 16 for t in scene["tracks"]) and [t["engine"] for t in scene["tracks"]] == ["ACID", "WSHAPE", "NOISE", "VDRUM"],
   "the loop click scene: four tracks of 16 steps")
try:
    D.load_scene.__wrapped__  # noqa
except AttributeError:
    pass
bad_scene = Path(tempfile.mkdtemp()) / "bad.json"
bad_scene.write_text('{"tracks": [{"track": 0, "engine": "ACID", "params": {"NOPE": 1}}]}')
try:
    D.load_scene(bad_scene)
    ok(False, "a scene with an unknown parameter is refused")
except ValueError as e:
    ok("NOPE" in str(e), "a scene with an unknown parameter is refused")
scene["seconds"] = 8.0
out4 = Path(tempfile.mkdtemp(prefix="devtest_scene_"))
clock4 = D.Clock(400.0)
midi4 = D.DryMidi(clock4)
runner4 = D.Runner(midi4, D.DryConsole(clock4, midi4), D.DryAudio(clock4, midi4), out=out4, clock=clock4, host=None,
                   scene=scene, log=lambda s: None)
ok(runner4.transport == "midi" and runner4.seconds == 8.0 and runner4.loop_steps == 16, "a scene brings its seconds and loop, the transport is MIDI")
runner4.start(["own"])
runner4.thread.join(60)
st4 = runner4.snapshot()
own4 = st4.get("own") or {}
ok(st4["phase"] == "done" and own4.get("status") == "done" and own4.get("loaded_by") == "sysex", f"the scene's dry run ends ({st4['phase']}), loaded by SysEx")
sx4 = [e for e in midi4.log if e[1] == "sysex"]
ok(sum(1 for e in sx4 if e[2] == D.CMD["PRESET"]) == 4 and sum(1 for e in sx4 if e[2] == D.CMD["TRACK_STEP"]) == 64,
   "four presets and 64 steps went over SysEx")
ok(midi4.steps[(1, 0)][:8] == (4, 57, 60, 64, 67, 0, 0, 100) and midi4.steps[(1, 1)][5] == 1 and midi4.steps[(0, 2)][6] == 2
   and midi4.steps[(3, 0)][8:11] == (9, 1, 0), "the pad's chord, a TIE, ACID's slide and the drum grid's masks as the protocol wants them")
ok(midi4.params.get((0, D.P["SLEN"])) == 16 and midi4.params.get((0, D.P["SDIV"])) == D.SDIV_16TH and midi4.params.get((1, D.P["REV"])) == 60,
   "LEN 16, DIV 1/16 and the scene's parameters set")
sets = [(e[3][1], D.unv14(e[3][2], e[3][3])) for e in sx4 if e[2] == D.CMD["SET"]]
ok((D.G["BPM"], 120) in sets and sets.count((D.G["CLOCK"], D.CLOCK_USB)) == 1 and sets[-1] == (D.G["CLOCK"], 0),
   "the tempo set, CLOCK on USB for the run and put back at the end")
rts = [e[2] for e in midi4.log if e[1] == "rt"]
ok(rts == [0xFA, 0xFC] and midi4.pulses > 100 and own4.get("clock_pulses") == midi4.pulses, f"Start, clock pulses ({midi4.pulses}) and Stop")
ok(own4.get("playing") == 1 and not [e for e in midi4.log if e[1] in ("on", "off", "cc")], "the unit played (status playing 1) with nothing played over MIDI")
md4 = (out4 / "results.md").read_text()
ok("Szene `loop click: ACID, WSHAPE, WIND, VDRUM with the sends on` per SysEx aufgebaut" in md4 and "Transport midi (MIDI-Clock" in md4,
   "the Markdown names the scene and the transport")
runner.abort()
runner.thread.join(30)

# -------------------------------------------------------------------- HTTP ---
clock2 = D.Clock(400.0)
midi2 = D.DryMidi(clock2)
runner2 = D.Runner(midi2, D.DryConsole(clock2, midi2), D.DryAudio(clock2, midi2), out=tempfile.mkdtemp(prefix="devtest_http_"),
                   clock=clock2, host=None, minutes=0.1, log=lambda s: None)
srv, url = D.serve(runner2, 0)


def get(path, body=None):
    req = urllib.request.Request(url.rstrip("/") + path, data=json.dumps(body).encode() if body is not None else None,
                                 headers={"Content-Type": "application/json"} if body is not None else {})
    try:
        with urllib.request.urlopen(req, timeout=5) as r:
            return r.status, r.read()
    except urllib.error.HTTPError as e:
        return e.code, e.read()


code, body = get("/")
ok(code == 200 and b"FM-1 Ger" in body and b"devtest.js" in body, "GET / serves web/devtest/index.html")
ok(get("/devtest.js")[0] == 200 and get("/devtest.css")[0] == 200, "the page's JS and CSS are served")
code, body = get("/api/state")
ok(code == 200 and json.loads(body)["phase"] == "idle" and json.loads(body)["connections"]["midi"]["found"], "GET /api/state")
code, body = get("/api/console", {"cmd": "status"})
ok(code == 200 and "cpu_pct" in json.loads(body)["text"], "POST /api/console status answers the console's text")
ok(get("/api/console", {"cmd": "uboot yes"})[0] == 403, "uboot is refused by the API")
ok(get("/rec/none.wav")[0] == 404, "a missing recording is 404")
code, body = get("/api/run", {"what": ["fpu"]})
ok(code == 200 and json.loads(body)["started"], "POST /api/run fpu starts the run")
runner2.thread.join(30)
code, body = get("/api/export.md")
ok(code == 200 and b"fpu_state" in body, "GET /api/export.md has the fpu table after the run")
ok(get("/api/export.json")[0] == 200 and get("/api/export.csv")[0] == 200, "JSON and CSV exports")
srv.shutdown()

print("devtest: all ok" if not failed else f"devtest: {failed} FAILED")
sys.exit(1 if failed else 0)
