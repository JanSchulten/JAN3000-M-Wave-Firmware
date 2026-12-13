#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
# Copyright (C) 2026 M-Vave-OP1 contributors
"""Device test runner for the FM-1 over one USB cable (M-Vave-OP1; docs/DEVTEST.md for the user).

Nothing here installs firmware. The unit is driven only through what it already offers:
  MIDI     notes, CCs and the editor's SysEx (web/EDITOR_PROTOCOL.md: TRACK, PRESET, TRACK_PARAM, NAMES, INFO),
           which load a preset on a track and set its parameters; mido with python-rtmidi, as tools/fm1_install.py
  console  the USB serial console (firmware/src/console.c; MENU > SYSTEM > USB SERIAL ON): `status`, `prof`, `fpu`,
           `crash`; pyserial, commands end in CR, a reply ends in the prompt "> "
  audio    the USB audio input (UAC1, firmware/src/usb.c: the master output, 16-bit stereo, 44.1 kHz, the DAC's
           samples bit for bit); sounddevice, always opened at 44100 (at 48 kHz the firmware resamples)

Runs (docs/MESSLAUF_1.md is the protocol they follow):
  presets  CHECKLISTE.md section 4, a row a preset: load it on track 1 (SysEx, or the user when there is no MIDI),
           `prof`, 8 notes held 10 s over MIDI while the audio is recorded, `prof` and `status`; the CPU figure
           (cpu_pct + cpu2_pct, INFO's row), every prof line, audio_late and voices_shed, the recording's analysis
           and, where the host renders the same preset and notes (tests/hostsim.c, CHORD_HOLD), the distance to it
  fullload TESTLISTE.md section K as far as MIDI reaches: four tracks (SWARM with chords and the arp, PRTCL, GRAIN,
           VDRUM), CC sweeps, 5 minutes by default (--minutes); `status` and `prof` before and after, the recording
  fpu      the FPU probe once (it refuses in the first 30 s after boot: the runner waits)
  own      the user's own pattern, playing on the unit (--only own; not in the default run: it needs the unit
           playing, or a scene): `status`, `dbg` and `prof` before, a recording of --seconds (30), the three
           again; the recording's clicks and dropouts laid onto the loop's grid (status's bpm, --loop-steps 1/16
           steps): grouped at one phase of the loop they come from the loop's end (a late half there, a
           retrigger), not from the sounds. With --scene FILE (tools/devtest_scenes/*.json: presets, parameters
           and the steps of each track, or a project slot) the runner sets the tracks up over SysEx
           (TRACK_STEP, TRACK_PARAM, SET bpm) and, --transport midi (the default with a scene), runs the unit's
           transport itself: CLOCK set to USB, MIDI clock at the scene's tempo, Start, the recording, Stop,
           CLOCK put back. Nothing is left for a hand on the unit but the FX chain (DELAY / CHORUS type, EQ,
           COMP: no SysEx), which stays as the unit has it

  python3 tools/fm1_devtest.py                  the page at http://127.0.0.1:<port>/ (web/devtest/)
  python3 tools/fm1_devtest.py --headless       everything without the page: JSON and a Markdown block
  python3 tools/fm1_devtest.py --dry-run        no hardware: recorded example answers and a synthetic recording
  options: --audio NAME --midi NAME --console DEV --minutes N --out DIR --port N --no-open --fast

Results: a folder a run (--out, default devtest-results/<timestamp>/): results.json, the recordings as WAV,
results.md (the Markdown block, German headings as docs/MESSLAUF_1.md), results.csv.

The analysis (numpy): dropouts (runs of repeated frames, exact zeros included, longer than a block where there
is signal), clicks (the sample step of a short window against the largest step of the 0.25 s before it, the
model of tests/regress.c chk_steal_fade), peak, RMS, DC, a spectrum, and against a host render the spectral
distance and the level difference.

Every transport is one class with a dry-run twin (DryMidi, DryConsole, DryAudio) that answers from recorded
example data, so the page and the headless run can be exercised without a unit; tests/devtest_test.py runs the
analysis, the parsers, the scenes and a dry run without hardware. Only the real transports touch hardware.
"""
import argparse
import csv
import datetime
import http.server
import io
import json
import math
import os
import queue
import re
import subprocess
import sys
import threading
import time
import urllib.parse
import wave
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
WEB = ROOT / "web" / "devtest"

FS = 44100                       # the FM-1's rate; the USB audio input is opened at it
CTL = 32                         # the render block, frames (core.h); a dropout is longer than one
HALF_FRAMES = 128                # a half buffer: the DMA's unit, what audio_late counts
PORT_RE = re.compile(r"fm-1|felucca", re.I)   # the FM-1's USB names (MIDI port, audio device): never other gear
NOTE_VEL = 100                   # the panel keys' velocity (seq.c key_on): so MIDI notes equal a host render's keys
CHORD8 = (60, 64, 67, 71, 62, 65, 69, 72)    # tests/hostsim.c CHORD=8: keys 7 11 14 18 9 12 16 19 above F3 (53)

# the editor protocol (web/EDITOR_PROTOCOL.md): the frame, the commands used here, the ids that are fixed
SYSEX_HDR = (0x7D, 0x46, 0x4C)
CMD = {"INFO": 1, "GET": 2, "SET": 3, "NAMES": 10, "PRESET": 8, "PROJECT": 9, "PING": 25, "TRACK": 27, "TRACK_STEP": 30,
       "TRACK_PARAM": 31, "MENU_SET": 73}
# the engine numbers (append-only; EDITOR_PROTOCOL.md "engine byte")
ENGINE = {"ANALOG": 0, "LOFI": 3, "SAMPLE": 4, "WHEEL": 7, "GRAIN": 8, "PHYS": 9, "DRUM": 10, "NOISE": 11, "FM6": 12,
          "ANALOG2": 14, "VDRUM": 15, "WSHAPE": 17, "HRMNC": 18, "PRTCL": 19, "WTABLE": 20, "SWARM": 21, "ACID": 22}
# track parameter ids (core.h, the P_* enum: append-only; tests/devtest_test.py checks them against descdump's
# build/host/desc.json when it is there)
P = {"LEVEL": 0, "ATK": 1, "DEC": 2, "SUS": 3, "REL": 4, "AMODE": 17, "ARATE": 18, "AOCT": 19, "AGATE": 20,
     "AHOLD": 23, "SLEN": 29, "SDIV": 30, "CHOR": 34, "DLY": 35, "REV": 36, "VOICE": 37, "PAN": 39, "MUTE": 40,
     "CHRD": 81, "VOIC": 82, "ITYPE": 96, "IA": 97, "IMIX": 100, "SHIM": 103}
G = {"BPM": 0, "CLOCK": 2, "RTYPE": 24}      # global ids (core.h G_*); CLOCK: 0 INT, 1 USB, 2 TRS (params.c N_CLOCK)
CLOCK_USB = 1
SDIV_16TH = 2                    # P_SDIV's 1/16 (params.c N_DIV)
STEP_TIME = {"note": 0, "tie": 1, "rest": 2}   # core.h ST_NOTE, ST_TIE, ST_REST
MENU_2ND_CORE = 33               # MENU_SET id (EDITOR_PROTOCOL.md: 2ND CORE, 0 ON / 1 OFF, from the next power-on)
# the standard CC map (midi_control.c MIDI_CC_MAP): the CCs a sweep can turn
CC = {"LEVEL": 7, "PAN": 10, "RES": 71, "REL": 72, "ATK": 73, "CUT": 74, "DEC": 75, "REV": 91, "CHO": 93, "DLY": 94}
GM_LANES = (36, 38, 39, 42, 46, 45, 37, 56)   # the grid's lanes as GM notes: KICK SNARE CLAP HATCL HATOP TOM RIM BELL

# CHECKLISTE.md section 4, a row a preset (plus the VDRUM row of MESSLAUF_1.md step 2): the engine, the preset's
# name (resolved by NAMES on the unit; the index is the table's order, the fallback), AUX and the expectation
PRESET_ROWS = [
    {"id": "wshape_soft_fold", "engine": "WSHAPE", "preset": "SOFT FOLD", "index": 0, "aux": 0, "expect": "~50 %"},
    {"id": "hrmnc_bright_lead", "engine": "HRMNC", "preset": "BRIGHT LEAD", "index": 2, "aux": 0, "expect": "~66 %"},
    {"id": "hrmnc_drawbars", "engine": "HRMNC", "preset": "DRAWBARS", "index": 0, "aux": 127, "expect": "~52 %"},
    {"id": "hrmnc_air_pad", "engine": "HRMNC", "preset": "AIR PAD", "index": 1, "aux": 30, "expect": "~80 %"},
    {"id": "prtcl_dust_cloud", "engine": "PRTCL", "preset": "DUST CLOUD", "index": 0, "aux": 0, "expect": "~55 %"},
    {"id": "wtable_wave_scan", "engine": "WTABLE", "preset": "WAVE SCAN", "index": 0, "aux": 0, "expect": "~65 %"},
    {"id": "swarm_saw_cloud", "engine": "SWARM", "preset": "SAW CLOUD", "index": 0, "aux": 0, "expect": "~60 %"},
    {"id": "vdrum_kit", "engine": "VDRUM", "preset": "(kit 1)", "index": 0, "aux": "-", "expect": "-", "kind": "vdrum"},
]
HOLD_S = 10.0                    # the 8 notes held (CHECKLISTE: "8 Töne 10 s halten")
LEAD_S = 0.1                     # recording before the first note (hostsim's chord starts at 0.1 s)
TAIL_S = 1.9                     # recording after the release (the tail; the host render's SECS = 12)
FULLLOAD_TRACKS = [              # TESTLISTE.md section K: the four tracks of the full-load scene
    {"track": 0, "engine": "SWARM", "index": 0, "arp": True, "chords": True},
    {"track": 1, "engine": "PRTCL", "index": 0},
    {"track": 2, "engine": "GRAIN", "index": 0},
    {"track": 3, "engine": "VDRUM", "index": 0, "kit": True},
]
FULLLOAD_MANUAL = ("Am Gerät einstellen (die FX-Kette hat keine SysEx-Parameter): FX > DELAY mit KNOB 1 auf CLOUD, "
                   "FDBK 60; FX > CHORUS auf FLANGER, FDBK 60..80; HOME > EQ alle vier Bänder an (KNOB 1 Band, KNOB 4 Typ, "
                   "KNOB 3 Gain); HOME > MASTER COMP 50..70. REVERB HALL, die Sends, der INSERT und der ARP kommen per SysEx")
FULLLOAD_RESTORE = ("Die Volllast ist vorbei: ARP, Sends und INSERT der vier Spuren sind per SysEx wieder 0. Die FX-Kette "
                    "am Gerät (DELAY, FLANGER, EQ, COMP) bitte von Hand zurückstellen, sie bleibt sonst für den nächsten Lauf")
# a track as the preset rows need it: no arp, no sends, no insert (a preset load keeps them: ui.c param_kept, and the
# INSERT and SHIM sit past P_E0); the full load sets them and they would stay for the next run's rows
TRACK_CLEAN = (("AMODE", 0), ("CHOR", 0), ("DLY", 0), ("REV", 0), ("SHIM", 0), ("ITYPE", 0))


# ------------------------------------------------------------ console output ---

def strip_prompt(text):
    """the console's reply without the echo of the command and the prompt"""
    text = text.replace("\r\n", "\n").replace("\r", "\n")
    lines = [l for l in text.split("\n")]
    while lines and lines[-1].strip() in ("", ">"):
        lines.pop()
    return "\n".join(lines)


def parse_kv(text):
    """`name value` lines (status, fpu, crash, dbg's hex) -> {name: int or str}. Lines with no value, the banner and
    the prompt are skipped; `engine WSHAPE` and `preset SOFT FOLD` keep their text; `felucca 1.0` -> version"""
    out = {}
    for line in strip_prompt(text).split("\n"):
        line = line.strip()
        if line.startswith(">"):
            line = line[1:].strip()
        if not line or line.startswith("Felucca ") or line.endswith(":"):
            continue
        m = re.match(r"^([A-Za-z_][A-Za-z0-9_]*)\s+(.*)$", line)
        if not m:
            continue
        key, val = m.group(1), m.group(2).strip()
        if key == "felucca":
            out["version"] = val
            continue
        if re.fullmatch(r"-?\d+", val):
            out[key] = int(val)
        elif re.fullmatch(r"0x[0-9A-Fa-f]+", val):
            out[key] = int(val, 16)
        else:
            out[key] = val
    return out


PROF_STAGES = ("ev", "parts", "wait", "fx", "master", "out", "p1", "p2", "p3", "p4")


def parse_prof(text):
    """the `prof` output (console.c con_prof): prof_halves, prof_half_us, then `stage avg_us max_us max_pct` a line
    -> {"halves": n, "half_us": n, "stages": {name: {"avg_us", "max_us", "max_pct"}}}"""
    out = {"halves": 0, "half_us": 0, "stages": {}}
    for line in strip_prompt(text).split("\n"):
        line = line.strip()
        m = re.match(r"^(prof_halves|prof_half_us)\s+(-?\d+)$", line)
        if m:
            out[m.group(1)[5:]] = int(m.group(2))
            continue
        m = re.match(r"^([a-z][a-z0-9]*)\s+(-?\d+)\s+(-?\d+)\s+(-?\d+)$", line)
        if m and m.group(1) != "stage":
            out["stages"][m.group(1)] = {"avg_us": int(m.group(2)), "max_us": int(m.group(3)),
                                         "max_pct": int(m.group(4))}
    return out


def cpu_figure(status):
    """INFO's CPU row from `status`: this core + the second core ("60+10"); the sum is the figure a row stores"""
    a, b = status.get("cpu_pct"), status.get("cpu2_pct")
    if a is None:
        return None, None
    return (a + (b or 0)), f"{a}+{b}" if b is not None else str(a)


def fpu_refused(text):
    return "after the boot guard" in text


# ------------------------------------------------------------------- SysEx ---

def v14(v):
    """a protocol value: 2 bytes LSB first holding v + 8192"""
    v = int(v) + 8192
    return [v & 0x7F, (v >> 7) & 0x7F]


def unv14(lo, hi):
    return (lo | (hi << 7)) - 8192


def sysex(cmd, *args):
    """F0 7D 46 4C cmd args F7 as bytes"""
    return bytes([0xF0, *SYSEX_HDR, cmd, *args, 0xF7])


def sysex_reply(pkt, cmd):
    """the args of a reply to cmd, or None if pkt is not one"""
    if len(pkt) < 6 or pkt[0] != 0xF0 or pkt[-1] != 0xF7 or tuple(pkt[1:4]) != SYSEX_HDR or pkt[4] != cmd:
        return None
    return list(pkt[5:-1])


def take_str(args, i):
    s = bytearray()
    while i < len(args) and args[i] != 0:
        s.append(args[i])
        i += 1
    return s.decode("ascii", "replace"), i + 1


def parse_info(args):
    """INFO: version, nengines, pcount, gcount, nstep, pe0, the engine names, ntrk"""
    ver, i = take_str(args, 0)
    if i + 5 > len(args):
        return None
    nengines, pcount, gcount, nstep, pe0 = args[i:i + 5]
    i += 5
    names = []
    for _ in range(nengines):
        s, i = take_str(args, i)
        names.append(s)
    ntrk = args[i] if i < len(args) else 1
    return {"version": ver, "nengines": nengines, "pcount": pcount, "gcount": gcount, "nstep": nstep, "pe0": pe0,
            "engines": names, "ntrk": ntrk}


def parse_names(args):
    """NAMES: engine, count, the preset names"""
    if len(args) < 2:
        return None
    eng, count = args[0], args[1]
    names, i = [], 2
    for _ in range(count):
        s, i = take_str(args, i)
        names.append(s)
    return {"engine": eng, "names": names}


# ------------------------------------------------------------------ scenes ---
# A scene is a list of events (t, kind, ch, a, b) sorted by t: kind "on" / "off" (a note, b velocity), "cc"
# (a controller, b value). Channels are 0-based (channel 1 = track 1 with MIDI IN CH1-4). Pure functions: the
# tests check their timing without hardware.

def preset_scene(notes=CHORD8, hold_s=HOLD_S, lead_s=LEAD_S, tail_s=TAIL_S, vel=NOTE_VEL, ch=0):
    """8 notes held together: on at lead_s, off hold_s later, the scene ends tail_s after (the recording's length)"""
    ev = [(lead_s, "on", ch, n, vel) for n in notes]
    ev += [(lead_s + hold_s, "off", ch, n, 0) for n in notes]
    return sorted(ev, key=lambda e: e[0]), lead_s + hold_s + tail_s


def vdrum_scene(lanes=GM_LANES, gap_s=0.125, rounds=10, lead_s=LEAD_S, tail_s=TAIL_S, vel=NOTE_VEL, ch=0):
    """MESSLAUF_1.md step 2's VDRUM row: all 8 lanes one after another, fast (a 1/16 at 120 BPM apart), rounds times"""
    ev, t = [], lead_s
    for _ in range(rounds):
        for n in lanes:
            ev.append((t, "on", ch, n, vel))
            ev.append((t + gap_s * 0.5, "off", ch, n, 0))
            t += gap_s
    return sorted(ev, key=lambda e: e[0]), t + tail_s


def fullload_scene(minutes=5.0, bpm=120.0, seed=1):
    """TESTLISTE.md section K as far as MIDI reaches: track 1 (ch 1) chords of 4 held a bar at a time (the arp runs
    on them), track 2 (ch 2) a 1/8 line, track 3 (ch 3) long notes, track 4 (ch 4) a kit pattern on the GM lanes,
    and CC sweeps (CC74 cutoff on 1..3, CC91 / 93 / 94 sends on 1 and 2) a value every 50 ms; a big chord on every
    track at the end. Deterministic (seed) so a run repeats"""
    import random
    rnd = random.Random(seed)
    beat = 60.0 / bpm
    bar = 4 * beat
    total = minutes * 60.0
    ev = []
    chords = [(48, 52, 55, 59), (53, 57, 60, 64), (55, 59, 62, 65), (57, 60, 64, 67)]
    t = LEAD_S
    k = 0
    while t + bar <= total - 4 * bar:
        ch = chords[k % len(chords)]
        for n in ch:
            ev.append((t, "on", 0, n, NOTE_VEL))
            ev.append((t + bar - 0.02, "off", 0, n, 0))
        t += bar
        k += 1
    line = (36, 43, 48, 43, 39, 46, 51, 46)
    t, k = LEAD_S, 0
    while t + beat / 2 <= total - 4 * bar:
        n = line[k % len(line)]
        ev.append((t, "on", 1, n, 90))
        ev.append((t + beat / 2 * 0.8, "off", 1, n, 0))
        t += beat / 2
        k += 1
    t, k = LEAD_S, 0
    while t + 2 * bar <= total - 4 * bar:
        n = (60, 67, 65, 62)[k % 4]
        ev.append((t, "on", 2, n, 80))
        ev.append((t + 2 * bar - 0.05, "off", 2, n, 0))
        t += 2 * bar
        k += 1
    kit = [(0, 36), (1, 42), (2, 38), (3, 42), (4, 36), (5, 42), (6, 38), (7, 46)]
    t = LEAD_S
    while t + bar <= total - 4 * bar:
        for step, n in kit:
            ev.append((t + step * beat / 2, "on", 3, n, 110 if step % 4 == 0 else 90))
            ev.append((t + step * beat / 2 + 0.05, "off", 3, n, 0))
        if rnd.random() < 0.5:
            n = rnd.choice(GM_LANES)
            ev.append((t + 3.5 * beat, "on", 3, n, 100))
            ev.append((t + 3.5 * beat + 0.05, "off", 3, n, 0))
        t += bar
    t = LEAD_S
    while t <= total - 4 * bar:                      # the sweeps: a slow triangle on the cutoff, slower on the sends
        ph = (t / 8.0) % 1.0
        tri = int(127 * (2 * ph if ph < 0.5 else 2 - 2 * ph))
        for ch in (0, 1, 2):
            ev.append((t, "cc", ch, CC["CUT"], tri))
        ph2 = (t / 30.0) % 1.0
        sends = int(100 * (2 * ph2 if ph2 < 0.5 else 2 - 2 * ph2))
        ev.append((t, "cc", 0, CC["REV"], sends))
        ev.append((t, "cc", 1, CC["DLY"], sends))
        ev.append((t, "cc", 1, CC["CHO"], sends // 2))
        t += 0.05
    t = total - 3 * bar                              # the big chord on every track at the end
    for ch, base in ((0, 48), (1, 55), (2, 60)):
        for n in (base, base + 4, base + 7, base + 11):
            ev.append((t, "on", ch, n, NOTE_VEL))
            ev.append((t + 2 * bar, "off", ch, n, 0))
    for n in GM_LANES:
        ev.append((t, "on", 3, n, 120))
        ev.append((t + 0.1, "off", 3, n, 0))
    ev.sort(key=lambda e: (e[0], e[1] != "off"))     # offs before ons at the same time
    return ev, total


def scene_notes_held(events, t):
    """the notes held at time t: {(ch, note)} (the dry audio and the tests)"""
    held = set()
    for et, kind, ch, a, _b in events:
        if et > t:
            break
        if kind == "on":
            held.add((ch, a))
        elif kind == "off":
            held.discard((ch, a))
    return held


# ----------------------------------------------------------------- analysis ---

def to_mono(x):
    import numpy as np
    x = np.asarray(x)
    if x.ndim == 2:
        return x.astype(np.float64).mean(axis=1)
    return x.astype(np.float64)


def db(v, floor=1e-9):
    return 20.0 * math.log10(max(float(v), floor))


def levels(x):
    """peak and RMS in dBFS (16-bit full scale), the DC offset in units and dBFS"""
    import numpy as np
    m = to_mono(x)
    if not len(m):
        return {"peak_dbfs": -120.0, "rms_dbfs": -120.0, "dc": 0.0, "dc_dbfs": -120.0, "peak": 0}
    peak = float(np.abs(np.asarray(x, dtype=np.float64)).max())
    rms = float(np.sqrt(np.mean(m * m)))
    dc = float(m.mean())
    return {"peak_dbfs": round(db(peak / 32768.0), 2), "rms_dbfs": round(db(rms / 32768.0), 2),
            "dc": round(dc, 2), "dc_dbfs": round(db(abs(dc) / 32768.0), 2), "peak": int(peak)}


def _runs(mask):
    """[start, end) of every run of True in a bool array"""
    import numpy as np
    if not len(mask):
        return []
    d = np.diff(np.concatenate(([0], mask.astype(np.int8), [0])))
    starts = np.flatnonzero(d == 1)
    ends = np.flatnonzero(d == -1)
    return list(zip(starts.tolist(), ends.tolist()))


def local_rms(m, start, fs=FS, win_s=0.05):
    """the RMS of the signal in the win_s before start (a hole in the sound has sound right before it; a tail that
    has died away, or a recording's leading silence, has none)"""
    import numpy as np
    w = int(win_s * fs)
    seg = m[max(0, start - w):start]
    return float(np.sqrt(np.mean(seg * seg))) if len(seg) else 0.0


def find_dropouts(x, ref=None, fs=FS, min_frames=CTL + 1, signal_floor=200.0):
    """runs of repeated frames (both channels equal to the frame before: the USB input repeats the last frame on an
    underrun, a DMA overrun plays a half twice, and a run of exact zeros is a repeated frame too) longer than a
    block, where there is signal: the recording's own level in the 50 ms before the run (a hole in the sound), and
    with ref the host render's level over the same frames too (its RMS over the run above signal_floor: a gap the
    music has is no dropout). -> [{start, end, frames, kind}]"""
    import numpy as np
    x = np.asarray(x)
    if x.ndim == 1:
        x = x[:, None]
    if len(x) < 2:
        return []
    same = (x[1:] == x[:-1]).all(axis=1)
    m = to_mono(x)
    refm = to_mono(ref) if ref is not None else None
    out = []
    for s, e in _runs(same):
        frames = e - s + 1                           # the run of equal frames includes the first of them
        if frames < min_frames:
            continue
        start, end = s, e + 1
        if end >= len(x):                        # the run reaches the end: the recording stopped, not the sound
            continue
        if local_rms(m, start, fs) < signal_floor:
            continue
        if refm is not None:
            seg = refm[start:min(end, len(refm))]
            if not len(seg) or float(np.sqrt(np.mean(seg * seg))) < signal_floor:
                continue
        kind = "zeros" if not np.any(x[start:end]) else "repeat"
        out.append({"start": int(start), "end": int(end), "frames": int(frames), "t": round(start / fs, 4),
                    "kind": kind})
    return out


def find_clicks(x, fs=FS, win=2 * CTL, calm_s=0.25, ratio=5.0, min_step=256, calm_floor=256, skip=()):
    """the model of tests/regress.c chk_steal_fade: the largest sample step inside a window of win frames against
    the largest step in the calm_s before it; a step ratio times the calm one (regress: 1.5 on plain sines; a
    recording of real sounds gets 5, so a note's attack over sound is not one) and at least min_step units is a
    click. Where the calm is under calm_floor (silence or next to it before: a note's own start) nothing is a
    click. skip: [start, end) ranges to leave out (dropouts: their edges step). A sharp attack in a quiet passage
    can still count; the ratio is in the result. -> [{start, end, step, calm, ratio, t}], windows merged"""
    import numpy as np
    m = to_mono(x)
    if len(m) < win * 2:
        return []
    steps = np.abs(np.diff(m))
    nwin = len(steps) // win
    if nwin < 2:
        return []
    wmax = steps[:nwin * win].reshape(nwin, win).max(axis=1)
    back = max(1, int(calm_s * fs / win))
    found = []
    # the calm before window k: the largest window maximum of the back windows ending two before it (as the
    # regress check leaves the 2 blocks at the take out of the calm)
    from numpy.lib.stride_tricks import sliding_window_view
    pad = np.concatenate((np.zeros(back + 2), wmax))
    calm = sliding_window_view(pad, back)[: nwin].max(axis=1)   # calm[k] = max(wmax[k - back - 2 .. k - 3])
    for k in range(nwin):
        a, c = float(wmax[k]), float(calm[k])
        if a < min_step or c < calm_floor or a < ratio * c:
            continue
        start, end = k * win, (k + 1) * win
        if any(s0 - win <= start < e0 + win for s0, e0 in skip):
            continue
        if found and found[-1]["end"] >= start:
            found[-1]["end"] = end
            found[-1]["step"] = max(found[-1]["step"], int(a))
            found[-1]["ratio"] = round(max(found[-1]["ratio"], a / c), 2)
            continue
        found.append({"start": int(start), "end": int(end), "step": int(a), "calm": int(c),
                      "ratio": round(a / c, 2), "t": round(start / fs, 4)})
    return found


def spectrum(x, fs=FS, nfft=4096):
    """the average power spectrum in dB (Welch: Hann windows of nfft, hop nfft / 2) -> (freqs, dB)"""
    import numpy as np
    m = to_mono(x)
    if len(m) < nfft:
        m = np.concatenate((m, np.zeros(nfft - len(m))))
    hop = nfft // 2
    w = np.hanning(nfft)
    n = (len(m) - nfft) // hop + 1
    acc = np.zeros(nfft // 2 + 1)
    for k in range(n):
        seg = m[k * hop:k * hop + nfft] * w
        acc += np.abs(np.fft.rfft(seg)) ** 2
    acc /= max(n, 1)
    freqs = np.fft.rfftfreq(nfft, 1.0 / fs)
    return freqs, 10.0 * np.log10(acc / (nfft * 32768.0) ** 2 + 1e-20)


def spectrum_bins(freqs, spec, nbins=128, lo=40.0, hi=16000.0):
    """the spectrum on nbins log-spaced bands lo..hi for the page: [{f, db}]"""
    import numpy as np
    edges = np.geomspace(lo, hi, nbins + 1)
    out = []
    for i in range(nbins):
        sel = (freqs >= edges[i]) & (freqs < edges[i + 1])
        v = float(spec[sel].max()) if sel.any() else -120.0
        out.append({"f": round(float(math.sqrt(edges[i] * edges[i + 1])), 1), "db": round(v, 1)})
    return out


def spectral_distance(a, b, fs=FS, lo=40.0, hi=16000.0, floor_db=70.0):
    """the RMS difference in dB of the two spectra over lo..hi, each spectrum cut at floor_db under its own peak
    (the valleys between a chord's partials would otherwise count a click's broadband floor as a new sound) and
    shifted to its own mean (so the level does not count): 0 for a signal against itself, a few dB for another
    preset"""
    import numpy as np
    fa, sa = spectrum(a, fs)
    fb, sb = spectrum(b, fs)
    sel = (fa >= lo) & (fa <= hi)
    sa = np.maximum(sa[sel], sa[sel].max() - floor_db)
    sb = np.maximum(sb[sel], sb[sel].max() - floor_db)
    da = sa - sa.mean()
    dbb = sb - sb.mean()
    return round(float(np.sqrt(np.mean((da - dbb) ** 2))), 2)


def onset(x, thresh=164):
    """the first frame where |x| passes thresh (0.5 % of full scale): the recording's and the render's start"""
    import numpy as np
    m = np.abs(to_mono(x))
    idx = np.flatnonzero(m > thresh)
    return int(idx[0]) if len(idx) else 0


def align(rec, ref):
    """both from their onsets, cut to the shorter: a recording started whenever the stream began"""
    a, b = onset(rec), onset(ref)
    rec2, ref2 = rec[a:], ref[b:]
    n = min(len(rec2), len(ref2))
    return rec2[:n], ref2[:n], a, b


def analyze(rec, ref=None, fs=FS):
    """everything the page and the Markdown show about a recording; ref: the host render of the same preset and
    notes (int16 frames), then the dropouts are judged against it and the distance and level difference are in"""
    import numpy as np
    rec = np.asarray(rec)
    if rec.ndim == 1:
        rec = rec[:, None]
    res = {"frames": int(len(rec)), "seconds": round(len(rec) / fs, 3), "levels": levels(rec)}
    aligned_ref = None
    if ref is not None and len(ref) and len(rec):
        r2, f2, a, b = align(rec, np.asarray(ref))
        res["align"] = {"rec_onset": a, "ref_onset": b, "frames": int(len(r2))}
        aligned_ref = np.zeros((len(rec), 1))
        aligned_ref[a:a + len(f2), 0] = to_mono(f2)
    drops = find_dropouts(rec, aligned_ref, fs)
    res["dropouts"] = drops
    res["clicks"] = find_clicks(rec, fs, skip=[(d["start"], d["end"]) for d in drops])
    freqs, spec = spectrum(rec, fs)
    res["spectrum"] = spectrum_bins(freqs, spec)
    if aligned_ref is not None:                  # both from their onsets, the same length: the levels compare
        res["ref"] = {"levels": levels(f2), "spectral_distance_db": spectral_distance(r2, f2, fs),
                      "level_difference_db": round(levels(r2)["rms_dbfs"] - levels(f2)["rms_dbfs"], 2)}
    return res


def waveform_overview(x, points=1000):
    """min / max per bucket for the page's waveform: [[min, max], ...]"""
    m = to_mono(x)
    if not len(m):
        return []
    n = max(1, -(-len(m) // points))             # frames a bucket: at most `points` buckets
    k = len(m) // n
    seg = m[:k * n].reshape(k, n)
    return [[int(a), int(b)] for a, b in zip(seg.min(axis=1), seg.max(axis=1))]


# ------------------------------------------------------------------- WAV ---

def write_wav(path, frames, fs=FS):
    import numpy as np
    x = np.asarray(frames, dtype="<i2")
    if x.ndim == 1:
        x = np.stack((x, x), axis=1)
    with wave.open(str(path), "wb") as w:
        w.setnchannels(2)
        w.setsampwidth(2)
        w.setframerate(fs)
        w.writeframes(x.tobytes())


def read_wav(path):
    import numpy as np
    with wave.open(str(path), "rb") as w:
        ch, width, rate, n = w.getnchannels(), w.getsampwidth(), w.getframerate(), w.getnframes()
        raw = w.readframes(n)
    if width != 2:
        raise ValueError(f"{path}: {8 * width}-bit, need 16-bit")
    x = np.frombuffer(raw, dtype="<i2").reshape(-1, ch)
    return x, rate


# --------------------------------------------------------------- host render ---

class HostRender:
    """tests/hostsim.c as the reference: the same preset, the same 8 notes held (CHORD=8 CHORD_HOLD=10 SECS=12,
    PRESET=1: the whole preset as the unit loads it). Built into build/host/ when build/gen is there and a C
    compiler is; otherwise render() says None and the comparison is left out"""

    def __init__(self, root=ROOT, cache=None):
        self.root = Path(root)
        self.exe = self.root / "build" / "host" / "hostsim"
        self.cache = Path(cache) if cache else self.root / "build" / "devtest_ref"
        self.why = None

    def available(self):
        if self.exe.exists():
            return True
        gen = self.root / "build" / "gen" / "felucca_tables.h"
        if not gen.exists():
            self.why = "no build/gen (run ./build.sh first): no host render"
            return False
        cc = os.environ.get("CC", "cc")
        self.exe.parent.mkdir(parents=True, exist_ok=True)
        cmd = [cc, "-O2", "-w", "-Ibuild/gen", "-Ifirmware/src", "-o", str(self.exe), "tests/hostsim.c", "-lm"]
        try:
            r = subprocess.run(cmd, cwd=self.root, capture_output=True, text=True, timeout=600)
        except (OSError, subprocess.SubprocessError) as e:
            self.why = f"hostsim not built ({e}): no host render"
            return False
        if r.returncode:
            self.why = f"hostsim not built: {r.stderr.strip()[:200]}"
            return False
        return True

    def render(self, engine, index, hold_s=HOLD_S, secs=None):
        """-> (frames int16 (n, 2), path) or (None, None)"""
        if not self.available():
            return None, None
        secs = secs or int(math.ceil(LEAD_S + hold_s + TAIL_S))
        self.cache.mkdir(parents=True, exist_ok=True)
        out = self.cache / f"ref_e{engine}_p{index}_h{int(hold_s)}.wav"
        if not out.exists():
            env = dict(os.environ, CHORD="8", CHORD_HOLD=str(int(hold_s)), SECS=str(secs), PRESET="1")
            try:
                subprocess.run([str(self.exe), str(engine), str(index), "0", str(out)], env=env, cwd=self.root,
                               check=True, capture_output=True, timeout=600)
            except (OSError, subprocess.SubprocessError) as e:
                self.why = f"hostsim failed: {e}"
                return None, None
        x, _rate = read_wav(out)
        return x, out


# ------------------------------------------------------------------ clock ---

class Clock:
    """time for a run: real, or scaled for a dry run (--fast: a 10 s hold takes 0.2 s)"""

    def __init__(self, scale=1.0):
        self.scale = scale
        self.t0 = time.monotonic()
        self.stop = threading.Event()

    def now(self):
        return (time.monotonic() - self.t0) * self.scale

    def sleep(self, s):
        """False if the run was aborted meanwhile"""
        return not self.stop.wait(max(0.0, s / self.scale))


# ------------------------------------------------------------- transports ---
# One class per transport, small and obvious; each has a dry-run twin below. `found` and `name` say what the page
# shows; close() never raises.

class MidiLink:
    """the FM-1's USB-MIDI port through mido (python-rtmidi): notes, CCs and SysEx with a reply queue"""

    def __init__(self, port=None):
        import mido
        self.mido = mido
        self.q = queue.Queue()
        ins = [n for n in dict.fromkeys(mido.get_input_names()) if (port and port.lower() in n.lower()) or
               (not port and PORT_RE.search(n))]
        outs = [n for n in dict.fromkeys(mido.get_output_names()) if (port and port.lower() in n.lower()) or
                (not port and PORT_RE.search(n))]
        if not ins or not outs:
            raise OSError("no FM-1 MIDI port (inputs: %s)" % ", ".join(mido.get_input_names()) if not ins else
                          "no FM-1 MIDI output")
        self.name = ins[0]
        self.inp = mido.open_input(ins[0], callback=self._rx)
        self.out = mido.open_output(outs[0])
        time.sleep(0.3)                              # CoreMIDI may drop a message sent just after opening
        self.found = True

    def _rx(self, msg):
        if msg.type == "sysex":
            self.q.put(bytes([0xF0, *msg.data, 0xF7]))

    def note(self, ch, note, vel, on=True):
        self.out.send(self.mido.Message("note_on" if on else "note_off", channel=ch, note=note,
                                        velocity=vel if on else 0))

    def cc(self, ch, cc, value):
        self.out.send(self.mido.Message("control_change", channel=ch, control=cc, value=value))

    def all_off(self):
        for ch in range(4):
            self.cc(ch, 123, 0)

    def realtime(self, status):
        """0xF8 clock, 0xFA start, 0xFC stop (the unit follows them with CLOCK on USB)"""
        self.out.send(self.mido.Message({0xF8: "clock", 0xFA: "start", 0xFB: "continue", 0xFC: "stop"}[status]))

    def request(self, pkt, timeout=0.5):
        """one SysEx request, its reply (the device answers one at a time; a push frame is skipped)"""
        cmd = pkt[4]
        while not self.q.empty():
            self.q.get_nowait()
        self.out.send(self.mido.Message("sysex", data=pkt[1:-1]))
        end = time.monotonic() + timeout
        while (left := end - time.monotonic()) > 0:
            try:
                r = self.q.get(timeout=left)
            except queue.Empty:
                break
            a = sysex_reply(r, cmd)
            if a is not None:
                return a
        return None

    def close(self):
        for p in (self.inp, self.out):
            try:
                p.close()
            except Exception:
                pass


class Console:
    """the USB serial console (CDC): commands end in CR, a reply ends in the prompt '> '. The port is exclusive:
    close `screen` first. macOS /dev/cu.usbmodem*, Linux /dev/ttyACM*"""

    def __init__(self, dev=None, timeout=3.0):
        import serial
        from serial.tools import list_ports
        self.serial = serial
        if not dev:
            cands = []
            for p in list_ports.comports():
                text = " ".join(str(v) for v in (p.device, p.description, p.manufacturer, p.product) if v)
                if PORT_RE.search(text) or (p.vid == 0x1209 and p.pid == 0x0001):
                    cands.append(p.device)
            if not cands:
                import glob
                cands = sorted(glob.glob("/dev/cu.usbmodem*") + glob.glob("/dev/ttyACM*"))
            if not cands:
                raise OSError("no serial console (MENU > SYSTEM > USB SERIAL ON? screen still open?)")
            dev = cands[0]
        self.name = dev
        self.port = serial.Serial(dev, 115200, timeout=0.1)
        self.timeout = timeout
        self.found = True
        self.lock = threading.Lock()
        time.sleep(0.2)
        self._read_until_prompt(1.0)                 # the banner the console prints when the port opens

    def _read_until_prompt(self, timeout):
        buf, end = bytearray(), time.monotonic() + timeout
        while time.monotonic() < end:
            chunk = self.port.read(256)
            if chunk:
                buf += chunk
                if buf.endswith(b"> "):
                    break
            elif buf.endswith(b"> "):
                break
        return buf.decode("ascii", "replace")

    def command(self, cmd, timeout=None):
        """the reply text (without the echo and the prompt)"""
        with self.lock:
            self.port.reset_input_buffer()
            self.port.write((cmd.strip() + "\r").encode("ascii"))
            self.port.flush()
            text = self._read_until_prompt(timeout or self.timeout)
        text = text.replace("\r\n", "\n")
        if text.startswith(cmd.strip()):             # the console echoes the command, then CR LF
            text = text[len(cmd.strip()):]
        return strip_prompt(text.lstrip("\n"))

    def close(self):
        try:
            self.port.close()
        except Exception:
            pass


class AudioIn:
    """the USB audio input through sounddevice: 44100 Hz, 2 channels, int16; the device whose name matches the
    FM-1 unless --audio names one (a substring of the name, or its index)"""

    def __init__(self, device=None):
        import sounddevice as sd
        self.sd = sd
        idx = None
        devs = sd.query_devices()
        for i, d in enumerate(devs):
            if d["max_input_channels"] < 2:
                continue
            if device is not None:
                if str(device).isdigit() and int(device) == i or (not str(device).isdigit() and
                                                                   str(device).lower() in d["name"].lower()):
                    idx = i
                    break
            elif PORT_RE.search(d["name"]):
                idx = i
                break
        if idx is None:
            names = [f"{i}: {d['name']}" for i, d in enumerate(devs) if d["max_input_channels"] >= 2]
            raise OSError("no FM-1 audio input (--audio NAME; inputs: %s)" % "; ".join(names))
        self.index = idx
        self.name = devs[idx]["name"]
        self.found = True
        self.chunks = []
        self.stream = None
        self.overflows = 0

    def _cb(self, indata, frames, t, status):
        if status and status.input_overflow:
            self.overflows += 1
        self.chunks.append(indata.copy())

    def start(self):
        self.chunks, self.overflows = [], 0
        self.stream = self.sd.InputStream(samplerate=FS, channels=2, dtype="int16", device=self.index,
                                          callback=self._cb, blocksize=0)
        self.stream.start()

    def stop(self):
        import numpy as np
        if self.stream:
            self.stream.stop()
            self.stream.close()
            self.stream = None
        return np.concatenate(self.chunks) if self.chunks else np.zeros((0, 2), dtype=np.int16)

    def close(self):
        try:
            if self.stream:
                self.stream.close()
        except Exception:
            pass


# -------------------------------------------------------------- dry twins ---
# The example answers follow console.c's format and the figures of docs/MESSLAUF_1.md (2026-12-11). The dry MIDI
# answers the SysEx the runner uses; the dry audio makes a chord of sines from the notes the dry MIDI saw, with
# one dropout and one click in it, so the page shows every mark.

DRY_PRESET_NAMES = {
    17: ["SOFT FOLD", "FOLD BASS", "GLASS LEAD", "WARM PAD", "BUZZ SAW", "SOFT KEYS", "METAL PLUCK", "SWEEP"],
    18: ["DRAWBARS", "AIR PAD", "BRIGHT LEAD", "SUB BASS", "GLASS BELL", "VOWEL", "COMB KEYS", "SPECTRAL"],
    19: ["DUST CLOUD", "RAIN", "RESO PING", "CRACKLE", "GLITTER PAD", "WOOD TAPS"],
    20: ["WAVE SCAN", "DIGI BASS", "GLASS KEYS", "SCAN PAD", "BIT LEAD", "STEP TABLE"],
    21: ["SAW CLOUD", "SUPERSAW", "GRAIN BUZZ", "DRONE", "SINE SWARM", "BURST PLUCK"],
}
DRY_ENGINES = ["ANALOG", "-", "-", "LOFI", "SAMPLE", "-", "-", "WHEEL", "GRAIN", "PHYS", "DRUM", "NOISE", "FM6", "-",
               "ANLG2", "VDRUM", "-", "WSHAPE", "HRMNC", "PRTCL", "WTABLE", "SWARM", "ACID"]


class DryMidi:
    """answers like a unit: INFO, NAMES, TRACK, PRESET, TRACK_PARAM, MENU_SET; keeps the notes held a channel and
    a log of everything sent (the tests read it)"""

    def __init__(self, clock=None):
        self.name = "Felucca (dry run)"
        self.found = True
        self.clock = clock or Clock()
        self.log = []                                # (t, kind, ch, a, b)
        self.held = {}                               # ch -> {note}
        self.track = 0
        self.tracks = [[17, 0] for _ in range(4)]    # engine, preset a track
        self.params = {}
        self.steps = {}                              # (track, index) -> the TRACK_STEP bytes
        self.playing = 0                             # the transport (MIDI start / stop with CLOCK on USB)
        self.pulses = 0                              # MIDI clock pulses seen

    def note(self, ch, note, vel, on=True):
        self.log.append((self.clock.now(), "on" if on else "off", ch, note, vel))
        s = self.held.setdefault(ch, set())
        (s.add if on else s.discard)(note)

    def cc(self, ch, cc, value):
        self.log.append((self.clock.now(), "cc", ch, cc, value))

    def all_off(self):
        self.held.clear()

    def realtime(self, status):
        if status == 0xF8:
            self.pulses += 1                         # (not logged: 48 a second)
            return
        self.log.append((self.clock.now(), "rt", status, None, None))
        if self.params.get(("g", G["CLOCK"]), 0) == CLOCK_USB:   # as the unit: only with CLOCK on USB
            self.playing = 1 if status in (0xFA, 0xFB) else 0

    def request(self, pkt, timeout=0.5):
        cmd, a = pkt[4], list(pkt[5:-1])
        self.log.append((self.clock.now(), "sysex", cmd, tuple(a), None))
        if cmd == CMD["GET"]:
            return [a[0], a[1]] + v14(self.params.get(("g", a[1]), 0))
        if cmd == CMD["PROJECT"]:
            return [a[0], a[1], 1]
        if cmd == CMD["TRACK_STEP"]:
            if len(a) > 2:
                self.steps[(a[0], a[1])] = tuple(a[2:])
            return a if len(a) > 2 else [a[0], a[1], 0, 0, 0, 0, 0, 2, 0, 100, 0, 0, 0]
        if cmd == CMD["INFO"]:
            out = list(b"0.2-dev\0") + [len(DRY_ENGINES), 115, 27, 64, 107]
            for n in DRY_ENGINES:
                out += list(n.encode()) + [0]
            return out + [4, 16]
        if cmd == CMD["NAMES"]:
            names = DRY_PRESET_NAMES.get(a[0], [])
            out = [a[0], len(names)]
            for n in names:
                out += list(n.encode()) + [0]
            return out
        if cmd == CMD["TRACK"]:
            if a:
                self.track = a[0] % 4
            out = [self.track, 4]
            for e, p in self.tracks:
                out += [e, p] + v14(104) + [0, 0]
            return out
        if cmd == CMD["PRESET"]:
            self.tracks[self.track] = [a[0], a[1]]
            return [a[0], a[1]]
        if cmd == CMD["TRACK_PARAM"]:
            if len(a) >= 4:
                self.params[(a[0], a[1])] = unv14(a[2], a[3])
            return [a[0], a[1]] + v14(self.params.get((a[0], a[1]), 0))
        if cmd == CMD["SET"]:
            self.params[("g", a[1])] = unv14(a[2], a[3])
            return a
        if cmd == CMD["MENU_SET"]:
            return [0, a[0], a[1], a[2]]
        if cmd == CMD["PING"]:
            return [0]
        return None

    def notes_held(self):
        return sum(len(s) for s in self.held.values())

    def close(self):
        pass


DRY_STATUS = """felucca 0.2-dev
uptime_ms {uptime}
cpu_pct {cpu}
audio_max_us {max_us}
audio_late {late}
voices_shed {shed}
voices_given_up 0
track {track}
batt_raw 812
engine {engine}
preset {preset}
bpm {bpm}
playing {playing}
boots 14
usb_resets 1
usb_sof 1
usb_suspends 0
usb_retries 0
usb_frame 8812
usb_frame_stalls 0
usb_max_gap_polls 2
midi_rx_pkts {rx}
midi_tx_pkts 0
uac_alt {alt}
uac_hz 44100
uac_rate_sets 0
uac_starts {alt}
uac_pkts {pkts}
uac_rate_hz 44117
uac_underruns 0
uac_overruns 0
uac_missed 0
uac_stalls 0
uac_adj_up 3
uac_adj_down 2
uac_fill 96
uac_fill_lo 88
uac_fill_hi 131
uart_enabled 1
uart_rx_bytes 0
uart_rx_msgs 0
uart_rx_drops 0
flash 1
cpu2_set 1
cpu2 1
cpu2_gave_up 0
cpu2_bad 0
cpu2_fpu 1
cpu2_blocks {blocks}
cpu2_stack 844
cpu2_pct {cpu2}"""
DRY_FPU = """fpu_state 1
fpu_fmac_ns10 335
fpu_imac_ns10 282
fpu_fdiv_ns10 309
fpu_ws_pm 45
fpu_den_ns10 338
fpu_den 0
fpu_runs 2"""


class DryConsole:
    """answers status, prof, fpu, crash and help from console.c's format; the load follows the notes the dry
    MIDI holds (7 % a note on this core; uptime follows the clock from a boot 5 s before the start, so the FPU
    probe refuses once, as the unit does in its first 30 s)"""

    def __init__(self, clock=None, midi=None, boot_offset=5.0):
        self.name = "/dev/cu.usbmodemDRY (dry run)"
        self.found = True
        self.clock = clock or Clock()
        self.midi = midi
        self.boot_offset = boot_offset
        self.prof_t = self.clock.now()
        self.log = []

    def uptime_ms(self):
        return int((self.clock.now() + self.boot_offset) * 1000)

    def _load(self):
        n = self.midi.notes_held() if self.midi else 0
        cpu = min(80, 12 + 7 * n)
        return cpu, min(96 - cpu, 2 + 2 * n)

    def command(self, cmd, timeout=None):
        self.log.append(cmd)
        w = cmd.strip().split()
        name = w[0] if w else ""
        if name == "status":
            cpu, cpu2 = self._load()
            e, p = self.midi.tracks[self.midi.track] if self.midi else (17, 0)
            return DRY_STATUS.format(uptime=self.uptime_ms(), cpu=cpu, cpu2=cpu2, max_us=1800 + cpu * 9, late=0,
                                     shed=0, track=(self.midi.track + 1) if self.midi else 1,
                                     bpm=(self.midi.params.get(("g", G["BPM"])) or 120) if self.midi else 120,
                                     playing=self.midi.playing if self.midi else 0,
                                     engine=DRY_ENGINES[e], preset=DRY_PRESET_NAMES.get(e, ["-"])[p % 8],
                                     rx=len(self.midi.log) if self.midi else 0, alt=1,
                                     pkts=self.uptime_ms(), blocks=self.uptime_ms() * 1378 // 1000)
        if name == "prof":
            cpu, cpu2 = self._load()
            halves = int((self.clock.now() - self.prof_t) * FS / HALF_FRAMES)
            self.prof_t = self.clock.now()
            half = 2902
            stage = {"ev": 0.02, "parts": 0.55, "wait": 0.08, "fx": 0.22, "master": 0.08, "out": 0.05,
                     "p1": 0.5, "p2": 0.02, "p3": 0.02, "p4": 0.02}
            lines = [f"prof_halves {halves}", f"prof_half_us {half}", "stage avg_us max_us max_pct"]
            for s, share in stage.items():
                avg = int(half * cpu / 100 * share)
                top = int(avg * 1.25)
                lines.append(f"{s} {avg} {top} {top * 100 // half}")
            return "\n".join(lines)
        if name == "fpu":
            if self.uptime_ms() < 30000:
                return "fpu: after the boot guard's 30 s"
            return DRY_FPU
        if name == "crash":
            return "no crash record"
        if name == "dbg":
            halves = self.uptime_ms() * FS // 1000 // HALF_FRAMES
            return "\n".join(f"{k} 0x{v:08X}" for k, v in (
                ("magic", 0x46454C55), ("halves", halves), ("max_us", 2290), ("nested", 0), ("in_audio", 0),
                ("late", 0), ("timer_irqs", self.uptime_ms() * 10), ("ui_frames", self.uptime_ms() // 16),
                ("last_us", 1810), ("cpu_q8", 36), ("boots", 14)))
        if name == "help" or name == "?":
            return "status  prof  dbg  inp  crash  params  fpu  memr ADDR [LEN]  flr OFF [LEN]  uboot yes"
        if name == "params":
            return " ".join(f"{i}={0}" for i in range(8))
        return "? (help)"

    def close(self):
        pass


class DryAudio:
    """a recording made from the notes the dry MIDI saw between start and stop: a sum of decaying sines at the
    notes' pitches, a 48-frame repeated run (a dropout) at 3 s and a one-sample click at 5 s, so the analysis and
    the page have something to mark"""

    def __init__(self, clock=None, midi=None, marks=True):
        self.name = "Felucca (dry run)"
        self.found = True
        self.clock = clock or Clock()
        self.midi = midi
        self.marks = marks
        self.t0 = None
        self.overflows = 0

    def start(self):
        self.t0 = self.clock.now()
        self.n0 = len(self.midi.log) if self.midi else 0

    def stop(self):
        import numpy as np
        secs = max(0.5, self.clock.now() - self.t0)
        n = int(secs * FS)
        t = np.arange(n) / FS
        out = np.zeros(n)
        events = [e for e in (self.midi.log[self.n0:] if self.midi else []) if e[1] in ("on", "off")]
        held = {}
        for et, kind, ch, note, vel in events:
            rel = et - self.t0
            if kind == "on":
                held[(ch, note)] = (rel, vel)
            elif (ch, note) in held:
                (s, v), e = held.pop((ch, note)), int(rel * FS)
                self._tone(out, t, note, v, int(s * FS), min(e, n), n)
        for (ch, note), (s, v) in held.items():
            self._tone(out, t, note, v, int(s * FS), n, n)
        if not events and not held:               # nothing sent (the own pattern's step): the unit's own playing,
            out += (0.6 + 0.4 * np.sin(2 * np.pi * t)) * (6000.0 * np.sin(2 * np.pi * 440.0 * t)   # loud enough that
                                                        + 3000.0 * np.sin(2 * np.pi * 880.0 * t))  # the marks are heard
        if self.marks and n > 6 * FS:
            a = 3 * FS
            out[a:a + 48] = out[a - 1]
            out[5 * FS] += 20000
        x = np.clip(out, -32767, 32767).astype("<i2")
        return np.stack((x, x), axis=1)

    def close(self):
        pass

    @staticmethod
    def _tone(out, t, note, vel, s, e, n):
        import numpy as np
        if e <= s or s >= n:
            return
        f = 440.0 * 2 ** ((note - 69) / 12.0)
        seg = t[s:e] - t[s]
        env = np.minimum(1.0, seg / 0.01) * (0.6 + 0.4 * np.exp(-seg / 2.0))
        out[s:e] += 2200.0 * vel / 127.0 * env * (np.sin(2 * np.pi * f * seg) + 0.3 * np.sin(4 * np.pi * f * seg))
        tail = min(n, e + int(0.3 * FS))
        if tail > e:
            seg2 = t[e:tail] - t[e]
            out[e:tail] += 2200.0 * vel / 127.0 * np.exp(-seg2 / 0.08) * np.sin(2 * np.pi * f * (seg2 + t[e] - t[s]))


# -------------------------------------------------------------- the editor ---

class Editor:
    """the SysEx the runner needs, on a MidiLink or a DryMidi. Everything answers None when the unit does not
    (an older firmware, no reply): the runner then asks the user"""

    def __init__(self, link):
        self.link = link
        self.info = None
        self.names = {}

    def probe(self):
        a = self.link.request(sysex(CMD["INFO"]), timeout=1.0)
        self.info = parse_info(a) if a else None
        return self.info

    def preset_names(self, engine):
        if engine not in self.names:
            a = self.link.request(sysex(CMD["NAMES"], engine))
            r = parse_names(a) if a else None
            self.names[engine] = r["names"] if r else []
        return self.names[engine]

    def preset_index(self, engine, name, fallback):
        names = self.preset_names(engine)
        return names.index(name) if name in names else fallback

    def select_track(self, track):
        a = self.link.request(sysex(CMD["TRACK"], track))
        return a is not None and a[0] == track

    def load_preset(self, track, engine, index):
        """the preset on that track: TRACK (select), PRESET; True when the unit confirmed"""
        if not self.select_track(track):
            return False
        a = self.link.request(sysex(CMD["PRESET"], engine, index))
        return a is not None and a[:2] == [engine, index]

    def track_param(self, track, pid, value):
        a = self.link.request(sysex(CMD["TRACK_PARAM"], track, pid, *v14(value)))
        return unv14(a[2], a[3]) if a and len(a) >= 4 else None

    def clean_tracks(self, tracks=(0, 1, 2, 3)):
        """TRACK_CLEAN on those tracks; True when the unit confirmed every value"""
        ok = True
        for tr in tracks:
            for name, value in TRACK_CLEAN:
                ok = self.track_param(tr, P[name], value) == value and ok
        return ok

    def set_global(self, gid, value):
        a = self.link.request(sysex(CMD["SET"], 1, gid, *v14(value)))
        return unv14(a[2], a[3]) if a and len(a) >= 4 else None

    def get_global(self, gid):
        a = self.link.request(sysex(CMD["GET"], 1, gid))
        return unv14(a[2], a[3]) if a and len(a) >= 4 else None

    def track_step(self, track, index, notes, time_, flags, vel, hit=0, accent=0):
        """TRACK_STEP: the step's notes (up to 4), time (0 NOTE, 1 TIE, 2 REST), flags (1 accent, 2 slide), velocity
        and the drum grid's hit / accent lane masks (EDITOR_PROTOCOL.md v5: three bytes); True when the unit echoed"""
        n = [int(x) & 0x7F for x in notes][:4]
        hits = [hit & 0x7F, accent & 0x7F, (hit >> 7) | ((accent >> 7) << 1)]
        a = self.link.request(sysex(CMD["TRACK_STEP"], track, index, len(n), *(n + [0] * (4 - len(n))), time_, flags,
                                    vel, *hits))
        return a is not None and a[:2] == [track, index]

    def project_load(self, slot):
        a = self.link.request(sysex(CMD["PROJECT"], 0, slot), timeout=2.5)
        return a is not None and a[:2] == [0, slot] and (len(a) < 3 or a[2] == 1)


# ------------------------------------------------------------------ runner ---

STEPS = ("fpu", "presets", "fullload")
OWN_STEP = "own"                 # the user's own pattern: not in STEPS (it needs the unit playing), --only own
ALL_STEPS = STEPS + (OWN_STEP,)
OWN_SECONDS = 30.0
OWN_MANUAL = ("Am Gerät das eigene Pattern starten (PLAY) und laufen lassen; nichts drücken, bis die Aufnahme vorbei "
              "ist. Dann Weiter")


def scene_step(x):
    """one step of a scene file -> (notes, time, flags, vel, hit, accent): a list of notes, a note, "tie", "rest"
    or 0, or {notes, time, acc, slide, vel, hit, accent} (hit / accent: the drum grid's lane masks)"""
    if x is None or x == 0 or x == "rest":
        return [], STEP_TIME["rest"], 0, 100, 0, 0
    if x == "tie":
        return [], STEP_TIME["tie"], 0, 100, 0, 0
    if isinstance(x, int):
        x = {"notes": [x]}
    elif isinstance(x, list):
        x = {"notes": x}
    notes = [int(n) & 0x7F for n in x.get("notes", [])][:4]
    time_ = STEP_TIME[x.get("time", "note")]
    flags = (1 if x.get("acc") else 0) | (2 if x.get("slide") else 0)
    return notes, time_, flags, int(x.get("vel", 100)) & 0x7F, int(x.get("hit", 0)) & 0xFF, int(x.get("accent", 0)) & 0xFF


def load_scene(path):
    """a scene file (tools/devtest_scenes/*.json): {name, bpm, loop_steps, seconds, tracks: [{track, engine, preset,
    params: {P name: value}, steps: [..]}], or project: slot 0..3 instead of tracks}; checked, the steps parsed"""
    sc = json.loads(Path(path).read_text())
    out = {"name": sc.get("name", Path(path).stem), "bpm": int(sc.get("bpm", 120)),
           "loop_steps": int(sc.get("loop_steps", 16)), "seconds": float(sc.get("seconds", OWN_SECONDS)),
           "project": sc.get("project"), "tracks": []}
    if out["project"] is not None and not 0 <= int(out["project"]) <= 3:
        raise ValueError("scene: project slot 0..3")
    for t in sc.get("tracks", []):
        if t["engine"] not in ENGINE:
            raise ValueError(f"scene: engine {t['engine']}?")
        for k in t.get("params", {}):
            if k not in P:
                raise ValueError(f"scene: parameter {k}? ({', '.join(P)})")
        steps = [scene_step(x) for x in t.get("steps", [])]
        if len(steps) > 128:
            raise ValueError("scene: at most 128 steps")
        out["tracks"].append({"track": int(t["track"]) & 3, "engine": t["engine"], "preset": t.get("preset", ""),
                              "index": int(t.get("index", 0)), "params": dict(t.get("params", {})), "steps": steps})
    return out


class MidiClock:
    """MIDI clock on the link's port from a thread: 24 pulses a beat at bpm (the firmware takes its tempo from them:
    midi_clock.c, six clocks a 1/16), scheduled on the clock (the dry run's runs fast), until stop()"""

    def __init__(self, link, bpm, clock=None):
        self.link, self.bpm, self.clock = link, float(bpm), clock or Clock()
        self.pulses = 0
        self._stop = threading.Event()
        self.thread = None

    def _run(self):
        step = 60.0 / self.bpm / 24.0
        nxt = self.clock.now()
        while not self._stop.is_set():
            self.link.realtime(0xF8)
            self.pulses += 1
            nxt += step
            wait = nxt - self.clock.now()
            if wait > 0:
                self.clock.sleep(wait)
            elif wait < -1.0:                        # far behind (the host slept): start the schedule afresh
                nxt = self.clock.now()

    def start(self):
        self._stop.clear()
        self.thread = threading.Thread(target=self._run, daemon=True)
        self.thread.start()

    def stop(self):
        self._stop.set()
        if self.thread:
            self.thread.join(2.0)


def loop_phase(times, period, window=0.06):
    """where in the loop the marks (seconds into the recording) fall: the largest group within `window` s of one
    phase of the loop (its period in s, circular). The recording does not start on step 1, so the phase's value
    says nothing; the grouping does: all of them at one phase, they come from the loop's end -> {period, n,
    grouped, phase, window}, None without a period"""
    if not period or period <= 0:
        return None
    ph = sorted(t % period for t in times)
    best, best_n = None, 0
    for p in ph:
        n = sum(1 for q in ph if min(abs(q - p), period - abs(q - p)) <= window)
        if n > best_n:
            best, best_n = p, n
    return {"period": round(period, 4), "n": len(ph), "grouped": best_n,
            "phase": round(best, 3) if best is not None else None, "window": window}


class Runner:
    """the runs, their state for the page and the files under the results folder. One thread runs; the page (or
    the headless loop) follows the events; a manual step waits on `go` ("Weiter")"""

    def __init__(self, midi=None, console=None, audio=None, out=None, clock=None, host=None, minutes=5.0,
                 hold_s=HOLD_S, rows=None, log=print, seconds=OWN_SECONDS, loop_steps=16, scene=None, transport=None):
        self.midi, self.console, self.audio = midi, console, audio
        self.scene = scene                           # load_scene's dict, or None: the unit's own pattern
        self.transport = transport or ("midi" if scene else "hand")   # who starts the unit: MIDI clock, or a hand
        if scene:
            seconds, loop_steps = scene["seconds"], scene["loop_steps"]
        self.seconds, self.loop_steps = seconds, loop_steps
        self.editor = Editor(midi) if midi else None
        self.clock = clock or Clock()
        self.host = host
        self.minutes = minutes
        self.hold_s = hold_s
        self.rows = rows if rows is not None else [dict(r) for r in PRESET_ROWS]
        self.out = Path(out) if out else ROOT / "devtest-results" / datetime.datetime.now().strftime("%Y%m%d-%H%M%S")
        self.log = log
        self.go = threading.Event()
        self.aborted = False
        self.thread = None
        self.lock = threading.Lock()
        self.listeners = []
        self.console_log = []
        self.state = {"phase": "idle", "step": None, "message": "", "waiting": None, "progress": 0.0,
                      "connections": self.connections(), "rows": [], "fullload": None, "fpu": None,
                      "started": None, "out": str(self.out), "editor": None, "host_render": None}
        self.events = []

    # --- state and events ---
    def connections(self):
        def one(t):
            return {"found": bool(t and getattr(t, "found", False)), "name": getattr(t, "name", None) if t else None}
        return {"midi": one(self.midi), "console": one(self.console), "audio": one(self.audio)}

    def emit(self, kind, **data):
        ev = {"kind": kind, "t": round(time.time(), 3), **data}
        with self.lock:
            self.events.append(ev)
            for q in list(self.listeners):
                q.put(ev)
        if kind == "message":
            self.log(data.get("text", ""))

    def set_state(self, **kw):
        with self.lock:
            self.state.update(kw)
        self.emit("state", **kw)

    def snapshot(self):
        with self.lock:
            s = json.loads(json.dumps(self.state))
            s["console_log"] = self.console_log[-40:]
        return s

    def listen(self):
        q = queue.Queue()
        with self.lock:
            self.listeners.append(q)
        return q

    def unlisten(self, q):
        with self.lock:
            if q in self.listeners:
                self.listeners.remove(q)

    # --- the console ---
    def cmd(self, name, timeout=None):
        """a console command, logged for the page; '' without a console"""
        if not self.console:
            return ""
        text = self.console.command(name, timeout)
        entry = {"t": round(self.clock.now(), 2), "cmd": name, "text": text}
        with self.lock:
            self.console_log.append(entry)
        self.emit("console", **entry)
        return text

    def status(self):
        return parse_kv(self.cmd("status"))

    def prof(self):
        return parse_prof(self.cmd("prof"))

    # --- waiting for the user ---
    def wait_user(self, text, step):
        """a manual step: the page shows text and a "Weiter" button; headless: Enter on the terminal"""
        self.go.clear()
        self.set_state(waiting={"text": text, "step": step})
        self.emit("message", text=f"[{step}] {text}")
        while not self.go.wait(0.2):
            if self.clock.stop.is_set():
                return False
        self.set_state(waiting=None)
        return True

    def next(self):
        self.go.set()

    def abort(self):
        self.aborted = True
        self.clock.stop.set()
        self.go.set()

    # --- playing a scene while recording ---
    def play(self, events, length_s, progress=None, at=None, notes_off=True):
        """notes and CCs at their times (the clock's), the audio recorded meanwhile -> the recording (int16 (n, 2)).
        at = (t, fn): fn() once at t into the scene (a `status` while the notes sound: the load meter averages
        ~93 ms, audio.c CPU_AVG, so a reading after the release says nothing about the scene). notes_off: all
        notes off on the four channels at the end (not for a recording of the unit's own playing: nothing was sent)"""
        if self.audio:
            self.audio.start()
        t0 = self.clock.now()
        i = 0
        last_p = -1
        at_t, at_fn = at if at else (None, None)
        while i < len(events) or self.clock.now() - t0 < length_s:
            now = self.clock.now() - t0
            if at_fn and now >= at_t:
                at_fn()
                at_fn = None
            while i < len(events) and events[i][0] <= now:
                et, kind, ch, a, b = events[i]
                if self.midi:
                    if kind == "on":
                        self.midi.note(ch, a, b, True)
                    elif kind == "off":
                        self.midi.note(ch, a, 0, False)
                    else:
                        self.midi.cc(ch, a, b)
                i += 1
            if progress and int(now * 10) != last_p:
                last_p = int(now * 10)
                progress(min(1.0, now / length_s))
            nxt = events[i][0] - now if i < len(events) else length_s - now
            if not self.clock.sleep(min(max(nxt, 0.001), 0.05)):
                break
        if self.midi and notes_off:
            self.midi.all_off()
        if self.audio:
            rec = self.audio.stop()
            if getattr(self.audio, "overflows", 0):
                self.emit("message", text=f"audio: {self.audio.overflows} input overflows on the host side")
            return rec
        import numpy as np
        return np.zeros((0, 2), dtype=np.int16)

    # --- the runs ---
    def run_all(self, what=STEPS):
        self.aborted = False
        self.clock.stop.clear()
        self.out.mkdir(parents=True, exist_ok=True)
        self.set_state(phase="running", started=datetime.datetime.now().isoformat(timespec="seconds"),
                       out=str(self.out))
        try:
            if self.editor:
                info = self.editor.probe()
                self.set_state(editor=info)
                self.emit("message", text=("SysEx editor: firmware %s, %d engines" % (info["version"], info["nengines"]))
                          if info else "SysEx editor: no reply (presets are loaded by hand)")
            if self.host:
                ok = self.host.available()
                self.set_state(host_render=str(self.host.exe) if ok else self.host.why)
            if self.console:
                self.status()
            for step in what:
                if self.aborted:
                    break
                self.set_state(step=step)
                getattr(self, "run_" + step)()
            if self.console and not self.aborted:
                crash = self.cmd("crash")
                self.set_state(crash=crash)
            self.write_results()
            self.set_state(phase="aborted" if self.aborted else "done", step=None, waiting=None)
        except Exception as e:                       # the page must hear why
            self.set_state(phase="error", message=f"{type(e).__name__}: {e}", waiting=None)
            raise

    def start(self, what=STEPS):
        if self.thread and self.thread.is_alive():
            return False
        self.thread = threading.Thread(target=self.run_all, args=(tuple(what),), daemon=True)
        self.thread.start()
        return True

    def run_fpu(self):
        """the probe once; it refuses in the first 30 s after boot: wait (status says the uptime) and retry"""
        if not self.console:
            self.set_state(fpu={"skipped": "no console"})
            return
        for _ in range(8):
            text = self.cmd("fpu", timeout=8.0)
            if not fpu_refused(text):
                self.set_state(fpu=parse_kv(text))
                return
            up = self.status().get("uptime_ms", 0)
            wait = max(2.0, 31.0 - up / 1000.0)
            self.emit("message", text=f"fpu: the boot guard's 30 s, waiting {wait:.0f} s")
            if not self.clock.sleep(wait):
                return
        self.set_state(fpu={"skipped": "refused"})

    def load_or_ask(self, track, engine_name, index, preset_name):
        """the preset on the track over SysEx; by hand when the unit does not take it. -> "sysex" / "manual" / False"""
        eng = ENGINE[engine_name]
        if self.editor and self.editor.info:
            idx = self.editor.preset_index(eng, preset_name, index)
            if self.editor.load_preset(track, eng, idx):
                return "sysex"
        text = f"Bitte auf Spur {track + 1} das Preset {engine_name} {preset_name} laden, dann Weiter"
        return "manual" if self.wait_user(text, "preset") else False

    def run_presets(self):
        rows = []
        self.set_state(rows=rows)
        if self.editor and self.editor.info:                   # the rows' track clean, the others silent
            if not self.editor.clean_tracks():
                self.emit("message", text="Spuren: nicht jeder Reset-Wert wurde bestätigt (ARP, Sends, INSERT)")
        for k, row in enumerate(self.rows):
            if self.aborted:
                break
            r = dict(row, status="running", track=0)
            rows.append(r)
            self.set_state(rows=rows, progress=0.0, message=f"{row['engine']} {row['preset']}")
            how = self.load_or_ask(0, row["engine"], row["index"], row["preset"])
            if how is False:
                r["status"] = "aborted"
                break
            r["loaded_by"] = how
            if not self.clock.sleep(0.3):
                break
            before = self.status()
            self.prof()                              # starts a fresh count
            if row.get("kind") == "vdrum":
                events, length = vdrum_scene()
            else:
                events, length = preset_scene(hold_s=self.hold_s)
            during = {}
            rec = self.play(events, length, progress=lambda p: self.set_state(progress=p),
                            at=(length - TAIL_S - 1.0, lambda: during.update(self.status())))
            r["prof"] = self.prof()
            after = self.status()
            r["status_before"], r["status_during"], r["status_after"] = before, during, after
            r["cpu"], r["cpu_text"] = cpu_figure(during)
            r["cpu_pct"], r["cpu2_pct"] = during.get("cpu_pct"), during.get("cpu2_pct")
            r["audio_late"] = (after.get("audio_late", 0) or 0) - (before.get("audio_late", 0) or 0)
            r["voices_shed"] = (after.get("voices_shed", 0) or 0) - (before.get("voices_shed", 0) or 0)
            r["audio_max_us"] = after.get("audio_max_us")
            ref, ref_path = (None, None)
            if self.host and row.get("kind") != "vdrum":
                ref, ref_path = self.host.render(ENGINE[row["engine"]], row["index"], self.hold_s)
            r["ref_wav"] = str(ref_path) if ref_path else None
            r["analysis"] = analyze(rec, ref) if len(rec) else None
            r["waveform"] = waveform_overview(rec) if len(rec) else []
            if len(rec):
                wav = self.out / f"{k + 1:02d}_{row['id']}.wav"
                write_wav(wav, rec)
                r["wav"] = wav.name
            r["verdict"] = verdict(r)
            r["status"] = "done"
            self.set_state(rows=rows, progress=1.0)
            self.emit("row", index=k, row=r)
        if self.midi:
            self.midi.all_off()

    def run_fullload(self):
        """TESTLISTE.md section K over MIDI: the four tracks' presets, the arp and the sends by SysEx, the chain by
        hand; status and prof before and after"""
        res = {"minutes": self.minutes, "status": "running", "manual": FULLLOAD_MANUAL}
        self.set_state(fullload=res, progress=0.0, message="Volllast")
        for t in FULLLOAD_TRACKS:
            if self.aborted:
                return
            how = self.load_or_ask(t["track"], t["engine"], t["index"], "(preset %d)" % (t["index"] + 1))
            if how is False:
                res["status"] = "aborted"
                return
            if how == "sysex":
                tr = t["track"]
                self.editor.track_param(tr, P["REV"], 60)
                self.editor.track_param(tr, P["DLY"], 50)
                self.editor.track_param(tr, P["SHIM"], 40)
                self.editor.track_param(tr, P["ITYPE"], 1)
                self.editor.track_param(tr, P["IA"], 70)
                if t.get("arp"):
                    self.editor.track_param(tr, P["AMODE"], 1)      # ARP UP
                    self.editor.track_param(tr, P["ARATE"], 2)      # 1/16
                    self.editor.track_param(tr, P["AOCT"], 2)
                if t.get("chords"):
                    self.editor.track_param(tr, P["VOICE"], 0)      # POLY
        res["loaded_by"] = how
        if self.editor and self.editor.info:
            self.editor.set_global(G["RTYPE"], 2)                   # HALL (the SHIMMER's bus)
        if not self.wait_user(FULLLOAD_MANUAL + ". Dann Weiter: der Lauf dauert %.0f Minuten" % self.minutes,
                              "fullload"):
            res["status"] = "aborted"
            return
        res["status_before"] = self.status()
        res["dbg_before"] = parse_kv(self.cmd("dbg"))              # `nested` and `late` live there, in hex
        res["prof_before"] = self.prof()
        events, length = fullload_scene(self.minutes)
        during = {}
        rec = self.play(events, length, progress=lambda p: self.set_state(progress=p),
                        at=(length - 2.0, lambda: during.update(self.status())))
        res["prof"] = self.prof()
        after = self.status()
        res["status_during"], res["status_after"] = during, after
        res["dbg_after"] = parse_kv(self.cmd("dbg"))
        res["nested"] = (res["dbg_after"].get("nested", 0) or 0) - (res["dbg_before"].get("nested", 0) or 0)
        res["cpu"], res["cpu_text"] = cpu_figure(during)
        res["audio_late"] = (after.get("audio_late", 0) or 0) - (res["status_before"].get("audio_late", 0) or 0)
        res["voices_shed"] = (after.get("voices_shed", 0) or 0) - (res["status_before"].get("voices_shed", 0) or 0)
        res["events"] = len(events)
        res["analysis"] = analyze(rec) if len(rec) else None
        res["waveform"] = waveform_overview(rec) if len(rec) else []
        if len(rec):
            wav = self.out / "fullload.wav"
            write_wav(wav, rec)
            res["wav"] = wav.name
        res["verdict"] = verdict(res)
        res["status"] = "done"
        if how == "sysex":                                       # the unit as the rows want it, for the next run
            res["cleaned"] = self.editor.clean_tracks()
            self.emit("message", text=FULLLOAD_RESTORE)
        self.set_state(fullload=res, progress=1.0)

    def setup_scene(self, res):
        """the scene's tracks on the unit over SysEx (or its project slot): presets, parameters, the steps, LEN and
        DIV 1/16, the tempo. -> "sysex", "manual" (a preset the unit did not take: by hand) or False (aborted)"""
        sc = self.scene
        how = "sysex"
        if self.editor and self.editor.info:
            self.editor.set_global(G["BPM"], sc["bpm"])
        if sc.get("project") is not None:
            if not (self.editor and self.editor.info and self.editor.project_load(int(sc["project"]))):
                text = f"Bitte am Gerät das Projekt {'ABCD'[int(sc['project'])]} laden (SAVE > PROJECT), dann Weiter"
                how = "manual" if self.wait_user(text, "preset") else False
            return how
        for t in sc["tracks"]:
            if self.aborted:
                return False
            h = self.load_or_ask(t["track"], t["engine"], t["index"], t["preset"])
            if h is False:
                return False
            if h != "sysex":
                how = "manual"
                continue
            tr = t["track"]
            for name, value in t["params"].items():
                self.editor.track_param(tr, P[name], value)
            n = len(t["steps"])
            if n:
                self.editor.track_param(tr, P["SLEN"], n)
                self.editor.track_param(tr, P["SDIV"], SDIV_16TH)
                for i, (notes, time_, flags, vel, hit, accent) in enumerate(t["steps"]):
                    if not self.editor.track_step(tr, i, notes, time_, flags, vel, hit, accent):
                        self.emit("message", text=f"TRACK_STEP {tr + 1}/{i + 1}: keine Antwort")
                        how = "manual"
                        break
        return how

    def run_own(self):
        """the user's own pattern on the unit (or --scene's tracks, set up over SysEx): status, dbg and prof
        before, a recording of --seconds, the three again; nothing played over MIDI. --transport midi: the runner
        runs the unit's transport (CLOCK on USB, MIDI clock at the tempo, Start .. Stop, CLOCK put back); hand: the
        user starts PLAY and presses Weiter. The recording's clicks and dropouts on the loop's grid (loop_phase)"""
        sc = self.scene
        res = {"seconds": self.seconds, "loop_steps": self.loop_steps, "status": "running", "manual": OWN_MANUAL,
               "scene": sc["name"] if sc else None, "transport": self.transport}
        self.set_state(own=res, progress=0.0, message="Eigenes Pattern")
        if sc:
            how = self.setup_scene(res)
            if how is False:
                res["status"] = "aborted"
                return
            res["loaded_by"] = how
        clk = None
        midi_transport = self.transport == "midi" and self.editor is not None and self.editor.info is not None
        if midi_transport:
            res["manual"] = "nichts: der Runner startet und stoppt das Gerät über MIDI-Clock"
            clk = self.editor.get_global(G["CLOCK"])
            if self.editor.set_global(G["CLOCK"], CLOCK_USB) != CLOCK_USB:
                self.emit("message", text="CLOCK lässt sich nicht auf USB stellen: bitte PLAY von Hand")
                midi_transport = False
        if not midi_transport:
            if not self.wait_user(OWN_MANUAL + ": die Aufnahme dauert %.0f Sekunden" % self.seconds, "own"):
                res["status"] = "aborted"
                return
        before = self.status()
        res["status_before"] = before
        res["dbg_before"] = parse_kv(self.cmd("dbg"))
        res["prof_before"] = self.prof()
        bpm = (sc["bpm"] if sc else None) or before.get("bpm") or 120
        res["bpm"] = bpm
        res["loop_s"] = round(self.loop_steps * 15.0 / bpm, 4)      # a 1/16 step is a quarter of a beat
        ticker = None
        if midi_transport:                           # the clock first (the unit reads its tempo from it), then Start
            ticker = MidiClock(self.midi, bpm, self.clock)
            ticker.start()
            self.clock.sleep(0.3)
            self.midi.realtime(0xFA)
        elif self.console and not before.get("playing"):
            self.emit("message", text="status sagt playing 0: läuft das Pattern am Gerät?")
        during = {}
        rec = self.play([], self.seconds, progress=lambda p: self.set_state(progress=p),
                        at=(self.seconds / 2.0, lambda: during.update(self.status())), notes_off=False)
        if midi_transport:
            self.midi.realtime(0xFC)
            ticker.stop()
            res["clock_pulses"] = ticker.pulses
            self.editor.set_global(G["CLOCK"], clk if clk is not None else 0)
        res["playing"] = during.get("playing", before.get("playing"))
        if self.console and not res["playing"]:
            self.emit("message", text="status sagt playing 0 während der Aufnahme: das Gerät hat nicht gespielt")
        res["prof"] = self.prof()
        after = self.status()
        res["status_during"], res["status_after"] = during, after
        res["dbg_after"] = parse_kv(self.cmd("dbg"))
        res["nested"] = (res["dbg_after"].get("nested", 0) or 0) - (res["dbg_before"].get("nested", 0) or 0)
        res["cpu"], res["cpu_text"] = cpu_figure(during)
        res["audio_late"] = (after.get("audio_late", 0) or 0) - (before.get("audio_late", 0) or 0)
        res["voices_shed"] = (after.get("voices_shed", 0) or 0) - (before.get("voices_shed", 0) or 0)
        res["loops"] = round(self.seconds / res["loop_s"], 1) if res["loop_s"] else None
        res["analysis"] = analyze(rec) if len(rec) else None
        res["waveform"] = waveform_overview(rec) if len(rec) else []
        a = res["analysis"] or {}
        marks = [c["t"] for c in a.get("clicks", [])] + [d["t"] for d in a.get("dropouts", [])]
        res["phase"] = loop_phase(marks, res["loop_s"]) if marks else None
        if len(rec):
            wav = self.out / "own.wav"
            write_wav(wav, rec)
            res["wav"] = wav.name
        res["verdict"] = verdict(res)
        res["status"] = "done"
        self.set_state(own=res, progress=1.0)

    # --- results ---
    def results(self):
        s = self.snapshot()
        return {"version": 1, "started": s.get("started"), "connections": s["connections"], "editor": s.get("editor"),
                "host_render": s.get("host_render"), "minutes": self.minutes, "hold_s": self.hold_s,
                "fpu": s.get("fpu"), "rows": s.get("rows", []), "fullload": s.get("fullload"), "own": s.get("own"),
                "seconds": self.seconds, "loop_steps": self.loop_steps, "scene": self.scene["name"] if self.scene else None,
                "crash": s.get("crash"), "console_log": self.console_log}

    def write_results(self):
        self.out.mkdir(parents=True, exist_ok=True)
        r = self.results()
        (self.out / "results.json").write_text(json.dumps(r, indent=1))
        (self.out / "results.md").write_text(markdown(r))
        (self.out / "results.csv").write_text(csv_text(r))
        self.emit("message", text=f"results: {self.out}")


def verdict(r):
    """the traffic light: red for a late half, a dropout or a crash; yellow for a shed voice or a click; else green"""
    a = r.get("analysis") or {}
    reasons = []
    if (r.get("audio_late") or 0) > 0:
        reasons.append(f"audio_late +{r['audio_late']}")
    if a.get("dropouts"):
        reasons.append(f"{len(a['dropouts'])} Aussetzer")
    red = bool(reasons)
    if (r.get("voices_shed") or 0) > 0:
        reasons.append(f"voices_shed +{r['voices_shed']}")
    if a.get("clicks"):
        reasons.append(f"{len(a['clicks'])} Knacken")
    return {"light": "red" if red else ("yellow" if reasons else "green"), "reasons": reasons}


# ------------------------------------------------------------------ export ---

def _stage(prof, name, key="max_pct"):
    s = (prof or {}).get("stages", {}).get(name)
    return str(s[key]) if s else "-"


def markdown(r):
    """the Markdown block for docs/MESSLAUF_1.md (German headings as there) and the CPU table's column of
    docs/CHECKLISTE.md section 4"""
    day = (r.get("started") or datetime.datetime.now().isoformat())[:10]
    L = [f"## Ergebnisse (Stand {day}, tools/fm1_devtest.py)", ""]
    ed = r.get("editor")
    L.append("Gelaufen mit dem Device-Test-Runner über ein USB-Kabel: Presets per SysEx geladen, Noten per MIDI, "
             "die Konsole für `status` / `prof` / `fpu`, die Aufnahme über den USB-Audio-Eingang."
             + (f" Firmware laut INFO: {ed['version']}." if ed else ""))
    L.append("")
    L.append("### 2. Eine Engine, 8 Töne (CHECKLISTE.md, Abschnitt 4)")
    L.append("")
    L.append("Vor den Zeilen: ARP, Sends und INSERT der vier Spuren per SysEx auf 0. Die FX-Kette bleibt, wie sie am Gerät "
             "steht: `fx max %` zeigt sie (ohne Sends etwa 3 bis 5 %).")
    L.append("")
    L.append("| Engine / Preset | AUX | erwartet | gemessen (CPU) | parts max % | fx max % | master max % | wait max % "
             "| audio_late | voices_shed | Aussetzer | Knacken | Abstand zum Host (dB) | Pegel zum Host (dB) |")
    L.append("| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |")
    for row in r.get("rows", []):
        a = row.get("analysis") or {}
        ref = a.get("ref") or {}
        cpu = f"{row['cpu']} % ({row.get('cpu_text')})" if row.get("cpu") is not None else "offen"
        L.append(f"| {row['engine']} {row['preset']} | {row.get('aux', '-')} | {row.get('expect', '-')} | {cpu} | "
                 f"{_stage(row.get('prof'), 'parts')} | {_stage(row.get('prof'), 'fx')} | "
                 f"{_stage(row.get('prof'), 'master')} | {_stage(row.get('prof'), 'wait')} | "
                 f"{row.get('audio_late', '-')} | {row.get('voices_shed', '-')} | {len(a.get('dropouts', []))} | "
                 f"{len(a.get('clicks', []))} | {ref.get('spectral_distance_db', '-')} | "
                 f"{ref.get('level_difference_db', '-')} |")
    L.append("")
    L.append("Die `prof`-Zeilen je Preset (avg_us / max_us / max_pct je Stufe):")
    L.append("")
    for row in r.get("rows", []):
        st = (row.get("prof") or {}).get("stages", {})
        if st:
            L.append(f"- {row['engine']} {row['preset']}: " + ", ".join(
                f"{k} {v['avg_us']}/{v['max_us']}/{v['max_pct']}" for k, v in st.items()))
    L.append("")
    fl = r.get("fullload")
    if fl:
        L.append(f"### 3. Volllast (TESTLISTE.md, Abschnitt K), {fl.get('minutes', '-')} Minuten")
        L.append("")
        L.append("| Wert | gemessen | Bedeutung |")
        L.append("| --- | --- | --- |")
        a = fl.get("analysis") or {}
        sb, sa = fl.get("status_before") or {}, fl.get("status_after") or {}
        L.append(f"| INFO > CPU | {fl.get('cpu_text', 'offen')} | dieser Kern + die Parts des zweiten Kerns "
                 f"(`cpu_pct`, `cpu2_pct`) nach dem Lauf |")
        L.append(f"| `audio_late` | {fl.get('audio_late', '-')} | Halbpuffer, die der DMA im Lauf überholt hat (Ziel 0) |")
        L.append(f"| `voices_shed` | {fl.get('voices_shed', '-')} | Stimmen, die die Firmware im Lauf weggenommen hat |")
        L.append(f"| `audio_max_us` | {sa.get('audio_max_us', '-')} | das längste Halbpuffer-Rendern in us |")
        L.append(f"| `cpu2_stack` | {sa.get('cpu2_stack', '-')} | Bytes des CPU1-Stacks, die je benutzt wurden, von 2816 |")
        L.append(f"| `cpu2_blocks` | {sa.get('cpu2_blocks', '-')} | Blöcke des zweiten Kerns (vorher {sb.get('cpu2_blocks', '-')}) |")
        L.append(f"| `nested` | {fl.get('nested', '-')} | TIMER5-Ticks (Tastenscan, USB-Audio) im Audio-Interrupt im Lauf "
                 f"(`dbg`; erwartet, etwa 10 000 je Sekunde mal die CPU-Last, kein Fehler) |")
        L.append(f"| Aussetzer in der Aufnahme | {len(a.get('dropouts', []))} | Läufe gleicher Frames länger als ein Block |")
        L.append(f"| Knacken in der Aufnahme | {len(a.get('clicks', []))} | Sprünge weit über dem Pegel davor |")
        st = (fl.get("prof") or {}).get("stages", {})
        if st:
            L.append("| `prof` | " + ", ".join(f"{k} {v['avg_us']}/{v['max_us']}/{v['max_pct']}" for k, v in st.items())
                     + " | avg_us / max_us / max_pct je Stufe nach dem Lauf |")
        L.append("")
    own = r.get("own")
    if own:
        L.append(f"### 6. Eigenes Pattern am Gerät, {own.get('seconds', '-')} s "
                 f"({own.get('loops', '-')} Loops von {own.get('loop_steps', '-')} Steps bei {own.get('bpm', '-')} BPM)")
        L.append("")
        if own.get("scene"):
            L.append(f"Szene `{own['scene']}` per SysEx aufgebaut (Presets, Parameter, Steps; geladen: "
                     f"{own.get('loaded_by', '-')}), Transport {own.get('transport')}"
                     + (f" (MIDI-Clock, {own['clock_pulses']} Pulse)" if own.get("clock_pulses") is not None else "")
                     + f"; `playing` in der Aufnahme: {own.get('playing', '-')}.")
        else:
            L.append(f"Das Pattern, das am Gerät lief; Transport {own.get('transport')}; `playing` in der Aufnahme: "
                     f"{own.get('playing', '-')}.")
        L.append("")
        L.append("| Wert | gemessen | Bedeutung |")
        L.append("| --- | --- | --- |")
        a = own.get("analysis") or {}
        sa = own.get("status_after") or {}
        L.append(f"| INFO > CPU | {own.get('cpu_text', 'offen')} | dieser Kern + die Parts des zweiten Kerns, mitten in der "
                 f"Aufnahme |")
        L.append(f"| `audio_late` | {own.get('audio_late', '-')} | Halbpuffer, die der DMA in der Aufnahme überholt hat "
                 f"(jeder ein Knacken; einer je Loop: der Block am Takt 1 ist zu lang) |")
        L.append(f"| `voices_shed` | {own.get('voices_shed', '-')} | Stimmen, die die Firmware in der Aufnahme weggenommen hat |")
        L.append(f"| `audio_max_us` | {sa.get('audio_max_us', '-')} | das längste Halbpuffer-Rendern in us (2 902 ist ein "
                 f"ganzer Halbpuffer) |")
        L.append(f"| `nested` | {own.get('nested', '-')} | TIMER5-Ticks im Audio-Interrupt (erwartet, kein Fehler) |")
        L.append(f"| Aussetzer in der Aufnahme | {len(a.get('dropouts', []))} | Läufe gleicher Frames länger als ein Block |")
        L.append(f"| Knacken in der Aufnahme | {len(a.get('clicks', []))} | Sprünge weit über dem Pegel davor |")
        ph = own.get("phase")
        if ph:
            L.append(f"| im Loop-Raster | {ph['grouped']} von {ph['n']} an einer Stelle des Loops ({ph['period']} s) | "
                     f"alle an einer Stelle: das Loop-Ende, nicht die Klänge; verstreut: die Klänge selbst |")
        st = (own.get("prof") or {}).get("stages", {})
        if st:
            L.append("| `prof` | " + ", ".join(f"{k} {v['avg_us']}/{v['max_us']}/{v['max_pct']}" for k, v in st.items())
                     + " | avg_us / max_us / max_pct je Stufe in der Aufnahme |")
        L.append("")
    fpu = r.get("fpu")
    if fpu and "fpu_state" in fpu:
        L.append("### 1. `fpu`")
        L.append("")
        L.append("| Wert | gemessen | Bedeutung |")
        L.append("| --- | --- | --- |")
        meaning = {"fpu_state": "1 OK: die exakten Prüfungen und der Waveshaper-Hash bitgleich mit dem Host",
                   "fpu_fmac_ns10": "Float-Multiply-Add je Glied der Kette, ns x 10",
                   "fpu_imac_ns10": "Integer-Multiply-Add, ns x 10", "fpu_fdiv_ns10": "Float-Division, ns x 10",
                   "fpu_ws_pm": "eine WSHAPE-Stimme in Promille der Audio-Zeit",
                   "fpu_den_ns10": "die subnormale Kette, ns x 10 (gegen fpu_fmac_ns10)",
                   "fpu_den": "0 behalten (IEEE), 1 auf null gesetzt, 2 anderes", "fpu_runs": "Läufe der Sonde"}
        for k, v in fpu.items():
            L.append(f"| `{k}` | {v} | {meaning.get(k, '')} |")
        L.append("")
    if r.get("crash") is not None:
        L.append(f"### 5. `crash`: {r['crash'].strip() or '-'}")
        L.append("")
    return "\n".join(L)


def csv_text(r):
    buf = io.StringIO()
    w = csv.writer(buf)
    w.writerow(["row", "engine", "preset", "aux", "expected", "cpu", "cpu_pct", "cpu2_pct", "audio_late", "voices_shed",
                "parts_max_pct", "fx_max_pct", "master_max_pct", "wait_max_pct", "dropouts", "clicks", "peak_dbfs",
                "rms_dbfs", "dc", "spectral_distance_db", "level_difference_db", "light", "wav"])
    for row in r.get("rows", []):
        a = row.get("analysis") or {}
        lv, ref = a.get("levels", {}), a.get("ref", {})
        w.writerow([row["id"], row["engine"], row["preset"], row.get("aux"), row.get("expect"), row.get("cpu"),
                    row.get("cpu_pct"), row.get("cpu2_pct"), row.get("audio_late"), row.get("voices_shed"),
                    _stage(row.get("prof"), "parts"), _stage(row.get("prof"), "fx"), _stage(row.get("prof"), "master"),
                    _stage(row.get("prof"), "wait"), len(a.get("dropouts", [])), len(a.get("clicks", [])),
                    lv.get("peak_dbfs"), lv.get("rms_dbfs"), lv.get("dc"), ref.get("spectral_distance_db"),
                    ref.get("level_difference_db"), (row.get("verdict") or {}).get("light"), row.get("wav")])
    fl = r.get("fullload")
    if fl:
        a = fl.get("analysis") or {}
        lv = a.get("levels", {})
        w.writerow(["fullload", "-", f"{fl.get('minutes')} min", "-", "-", fl.get("cpu"), (fl.get("status_after") or {}).get("cpu_pct"),
                    (fl.get("status_after") or {}).get("cpu2_pct"), fl.get("audio_late"), fl.get("voices_shed"),
                    _stage(fl.get("prof"), "parts"), _stage(fl.get("prof"), "fx"), _stage(fl.get("prof"), "master"),
                    _stage(fl.get("prof"), "wait"), len(a.get("dropouts", [])), len(a.get("clicks", [])),
                    lv.get("peak_dbfs"), lv.get("rms_dbfs"), lv.get("dc"), "", "", (fl.get("verdict") or {}).get("light"),
                    fl.get("wav")])
    own = r.get("own")
    if own:
        a = own.get("analysis") or {}
        lv = a.get("levels", {})
        w.writerow(["own", "-", f"{own.get('seconds')} s", "-", "-", own.get("cpu"), (own.get("status_after") or {}).get("cpu_pct"),
                    (own.get("status_after") or {}).get("cpu2_pct"), own.get("audio_late"), own.get("voices_shed"),
                    _stage(own.get("prof"), "parts"), _stage(own.get("prof"), "fx"), _stage(own.get("prof"), "master"),
                    _stage(own.get("prof"), "wait"), len(a.get("dropouts", [])), len(a.get("clicks", [])),
                    lv.get("peak_dbfs"), lv.get("rms_dbfs"), lv.get("dc"), "", "", (own.get("verdict") or {}).get("light"),
                    own.get("wav")])
    return buf.getvalue()


# ------------------------------------------------------------------ server ---

class Handler(http.server.SimpleHTTPRequestHandler):
    """web/devtest/ as files, the API under /api/, the recordings under /rec/"""
    runner = None
    web = WEB

    def __init__(self, *a, **kw):
        super().__init__(*a, directory=str(self.web), **kw)

    def log_message(self, fmt, *args):             # quiet
        pass

    def end_headers(self):
        self.send_header("Cache-Control", "no-store")
        super().end_headers()

    def _json(self, obj, code=200):
        body = json.dumps(obj).encode()
        self.send_response(code)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def _text(self, text, ctype, name=None):
        body = text.encode() if isinstance(text, str) else text
        self.send_response(200)
        self.send_header("Content-Type", ctype)
        if name:
            self.send_header("Content-Disposition", f'attachment; filename="{name}"')
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def do_GET(self):
        u = urllib.parse.urlparse(self.path)
        r = self.runner
        if u.path == "/api/state":
            return self._json(r.snapshot())
        if u.path == "/api/events":
            return self.sse()
        if u.path == "/api/export.json":
            return self._text(json.dumps(r.results(), indent=1), "application/json", "results.json")
        if u.path == "/api/export.md":
            return self._text(markdown(r.results()), "text/markdown; charset=utf-8", "results.md")
        if u.path == "/api/export.csv":
            return self._text(csv_text(r.results()), "text/csv; charset=utf-8", "results.csv")
        if u.path.startswith("/rec/"):
            name = os.path.basename(u.path[5:])
            p = r.out / name
            if p.exists() and name.endswith(".wav"):
                return self._text(p.read_bytes(), "audio/wav")
            return self._json({"error": "no such recording"}, 404)
        if u.path == "/":
            self.path = "/index.html"
        return super().do_GET()

    def do_POST(self):
        u = urllib.parse.urlparse(self.path)
        n = int(self.headers.get("Content-Length") or 0)
        body = json.loads(self.rfile.read(n) or b"{}") if n else {}
        r = self.runner
        if u.path == "/api/run":
            what = body.get("what") or list(STEPS)
            if isinstance(what, str):
                what = [what] if what != "all" else list(STEPS)
            what = [w for w in what if w in ALL_STEPS]
            return self._json({"started": r.start(what), "what": what})
        if u.path == "/api/next":
            r.next()
            return self._json({"ok": True})
        if u.path == "/api/abort":
            r.abort()
            return self._json({"ok": True})
        if u.path == "/api/console":
            cmd = str(body.get("cmd", "")).strip()[:60]
            if not cmd:
                return self._json({"error": "no command"}, 400)
            if cmd.split()[0] == "uboot":            # the one command that changes the unit's state: never from here
                return self._json({"error": "uboot is not sent from the test runner"}, 403)
            return self._json({"cmd": cmd, "text": r.cmd(cmd)})
        return self._json({"error": "unknown"}, 404)

    def sse(self):
        r = self.runner
        q = r.listen()
        self.send_response(200)
        self.send_header("Content-Type", "text/event-stream")
        self.send_header("Connection", "keep-alive")
        self.end_headers()
        try:
            self.wfile.write(b"data: " + json.dumps({"kind": "hello", "state": r.snapshot()}).encode() + b"\n\n")
            self.wfile.flush()
            while True:
                try:
                    ev = q.get(timeout=15)
                    self.wfile.write(b"data: " + json.dumps(ev).encode() + b"\n\n")
                except queue.Empty:
                    self.wfile.write(b": keepalive\n\n")
                self.wfile.flush()
        except (BrokenPipeError, ConnectionResetError, OSError):
            pass
        finally:
            r.unlisten(q)


def serve(runner, port=0, web=WEB):
    """-> (server, url); the server runs on its own thread"""
    cls = type("DevtestHandler", (Handler,), {"runner": runner, "web": web})
    srv = http.server.ThreadingHTTPServer(("127.0.0.1", port), cls)
    srv.daemon_threads = True
    th = threading.Thread(target=srv.serve_forever, daemon=True)
    th.start()
    return srv, "http://127.0.0.1:%d/" % srv.server_address[1]


# --------------------------------------------------------------------- CLI ---

def open_transports(a, clock):
    """the three transports, each None with its reason when it is not there (the page shows "not found")"""
    why = {}
    if a.dry_run:
        midi = DryMidi(clock)
        return midi, DryConsole(clock, midi), DryAudio(clock, midi), why
    midi = console = audio = None
    try:
        midi = MidiLink(a.midi)
    except Exception as e:
        why["midi"] = str(e)
    try:
        console = Console(a.console)
    except Exception as e:
        why["console"] = str(e)
    try:
        audio = AudioIn(a.audio)
    except Exception as e:
        why["audio"] = str(e)
    return midi, console, audio, why


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--headless", action="store_true", help="run everything without the page, write the results")
    ap.add_argument("--dry-run", action="store_true", help="no hardware: example answers and a synthetic recording")
    ap.add_argument("--fast", action="store_true", help="with --dry-run: time runs 50x faster")
    ap.add_argument("--minutes", type=float, default=5.0, help="the full-load scene's length (default 5)")
    ap.add_argument("--hold", type=float, default=HOLD_S, help="seconds the 8 notes are held (default 10)")
    ap.add_argument("--only", choices=ALL_STEPS, action="append",
                    help="run only this step (repeatable); own: the unit's own pattern, not in the default run")
    ap.add_argument("--seconds", type=float, default=OWN_SECONDS, help="the own pattern's recording (default 30)")
    ap.add_argument("--loop-steps", type=int, default=16, help="the own pattern's loop in 1/16 steps (default 16)")
    ap.add_argument("--scene", metavar="FILE", help="own: a scene file (tools/devtest_scenes/*.json) set up over SysEx")
    ap.add_argument("--transport", choices=("midi", "hand"),
                    help="own: who starts the unit: midi (MIDI clock and Start; the default with a scene) or hand")
    ap.add_argument("--audio", metavar="NAME", help="the audio input device (part of its name, or its index)")
    ap.add_argument("--midi", metavar="NAME", help="the MIDI port (part of its name)")
    ap.add_argument("--console", metavar="DEV", help="the serial console device")
    ap.add_argument("--out", metavar="DIR", help="the results folder (default devtest-results/<timestamp>)")
    ap.add_argument("--port", type=int, default=0, help="the page's port (default: a free one)")
    ap.add_argument("--no-open", action="store_true", help="do not open the browser")
    ap.add_argument("--no-render", action="store_true", help="no host render (no comparison)")
    a = ap.parse_args(argv)
    clock = Clock(50.0 if (a.dry_run and a.fast) else 1.0)
    midi, console, audio, why = open_transports(a, clock)
    for k, v in why.items():
        print(f"{k}: {v}", file=sys.stderr)
    host = None if a.no_render else HostRender()
    scene = load_scene(a.scene) if a.scene else None
    runner = Runner(midi, console, audio, out=a.out, clock=clock, host=host, minutes=a.minutes, hold_s=a.hold,
                    seconds=a.seconds, loop_steps=a.loop_steps, scene=scene, transport=a.transport)
    what = a.only or list(STEPS)
    try:
        if a.headless:
            def ask(text, step):                   # a manual step on the terminal
                print(text)
                try:
                    input("[Enter] ")
                except EOFError:
                    pass
                runner.next()
            runner.emit = _headless_emit(runner, ask)
            runner.start(what)                     # on its thread, as under the page: Ctrl-C is the page's
            while runner.thread.is_alive():        # "Abbrechen", not a stack unwound mid-recording (nothing
                try:                               # written, the tracks not cleaned, CLOCK left on USB)
                    runner.thread.join(0.5)
                except KeyboardInterrupt:
                    print("\nabgebrochen: der laufende Schritt wird beendet, die Ergebnisse geschrieben ..")
                    runner.abort()
                    runner.thread.join(60)
            print(markdown(runner.results()))
            return 0 if runner.snapshot().get("phase") == "done" else 1
        srv, url = serve(runner, a.port)
        print(f"FM-1 device test: {url}  (Ctrl-C stops)")
        for k, t in (("MIDI", midi), ("console", console), ("audio", audio)):
            print(f"  {k}: {t.name if t else 'not found'}")
        if not a.no_open:
            import webbrowser
            webbrowser.open(url)
        try:
            while True:
                time.sleep(1)
        except KeyboardInterrupt:
            runner.abort()
            srv.shutdown()
        return 0
    finally:
        for t in (midi, console, audio):
            if t:
                t.close()


def _headless_emit(runner, ask):
    """the runner's emit for the terminal: messages printed, a manual step asked on stdin"""
    orig = runner.emit

    def emit(kind, **data):
        orig(kind, **data)
        if kind == "state" and data.get("waiting"):
            threading.Thread(target=ask, args=(data["waiting"]["text"], data["waiting"]["step"]), daemon=True).start()
        elif kind == "console":
            print(f"> {data['cmd']}\n{data['text']}")
    return emit


if __name__ == "__main__":
    sys.exit(main())
