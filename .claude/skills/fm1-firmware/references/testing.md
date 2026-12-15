# Testing

## The suite

```sh
./build.sh                       # first: build/gen (tables, fonts, icons, samples) is needed by every test
. ~/emsdk/emsdk_env.sh           # optional: then run_tests.sh also builds and tests the browser emulator
tests/run_tests.sh > /tmp/t.log 2>&1   # ~25 min on 4 cores; run it in the background
grep -nE "FAIL|OVER BUDGET|runtime error|ThreadSanitizer|off by 1 px or more|HOST TESTS" /tmp/t.log
```

`run_tests.sh` runs everything even after a failure and ends with `ALL HOST TESTS PASSED` or `HOST TESTS FAILED`.
It took about 15 minutes before the audio plan; the ThreadSanitizer run of the second core (7.7 min measured on 4
cores, Phase 1.7) and the UBSan render pass (~1 min) are in it since, so count on 25. `TSAN=0` leaves the first out,
`UBSAN_DSP=0` the second, `SANITIZE=0` the ASan fuzz runs (only while iterating; the full suite before a push).

How to read a failure: each stage is `run "<description>" <command>`, which prints `== <description>` and then the
stage's own output; the stage's exit code sets the verdict (the runner prints nothing of its own on a failure, so a
stage that crashed or aborted shows only as the missing `ok` before the next `==`). Most checks print
`<suite>: <what> ... ok|FAIL`, with a summary line (`torn: all ok` / `FAILED`, `idle2: 8 scenes against ...: ok`,
`union_test: ... 0 differ from 1.4: ok`). The ones that read differently:

- The UI render lint reports its alignment as `alignment: N measurements of M places, K off by 1 px or more`: any
  K > 0 fails the run without a FAIL line.
- `regress` on a changed sound: `regress: the sound changed. If that is intended: GOLDEN_UPDATE=1 ...` with the list
  of renders whose hash moved; on cost `regress: CPU OVER BUDGET  <scene>: ... baseline B (+n %, limit +25 %)` where
  the host counts instructions, `regress: CPU over the time baseline (a note: time is noisy)` where it counts time.
- `tests/target_budget.py`: a line per function, `cost N (budget M) ok`, or `OVER BUDGET (+n %, limit +10 %)` (fails),
  or `note: -n % (BUDGET_UPDATE=1 to keep it)` for a cost that dropped (passes: tighten the line on purpose).
- `tools/reg_lint.py`: a finding is `reg_lint: FAIL <function> writes rN ...` or `... writes <special register>`
  with its call chain from the ISR, exit 1; its last line counts the functions and the special registers the ISRs
  reach (`icfg` from motion's guard is expected, listed as a note).
- UBSan and the sanitizer builds abort at the first `runtime error:` (`-fno-sanitize-recover`); ThreadSanitizer at the
  first `WARNING: ThreadSanitizer` (`halt_on_error=1`), the report names both accesses and their stacks.
- The golden-hash stages (idle, idle2, divcache, union) print the scene, its hash, `as before` and `ok`, or the hash
  the file expected and `FAIL`: a hash that moved means the change is not bit for bit (see "The rule for a speed-up").

One test on its own (the HAL's inline assembly needs optimisation on, so keep `-O1`):

```sh
mkdir -p build/host
cc -O1 -w -Ibuild/gen -Ifirmware/src -Itests -o build/host/key_test tests/key_test.c -lm && build/host/key_test
```

M-Vave-OP1's own tests, good templates: `key_test.c` (an ISR feature driven block by block, its page through the UI harness), `fxtrack_test.c` (an
ISR feature plus its pages, through `mix_block`), `songchain_test.c` (UI gestures while the transport runs: space REC
taps 400 ms apart, two quick taps lock a layer), `opstore_test.c` (flash stores on a NOR image: round trip, power-on,
torn and damaged copies), `scene_test.c` (a codec fuzzed with random and damaged input, an ISR switch timed to the
block from the track's own state, mutations of the code proving the checks fail). A test that presses keys in a layer needs a `frame()` after the button goes down, so the
UI hands the keys to the layer (`kb_mask`), as on the unit.

Register a new test in `tests/run_tests.sh` next to a similar one (a `$CC … -o "$OUT/x" tests/x.c -lm` line and a
`run "description" "$OUT/x"` line) and describe it in the comment block at the top.

## The UI test harness (`tests/ui_test.c`)

Include it with `#define UI_TEST_NO_MAIN 1` / `#include "ui_test.c"` to get the real firmware with stubbed HAL:

- `ui_power_on()` mirrors `main.c`'s init. **Reset any new subsystem state there** (as it does for the KEY),
  or tests leak state into each other.
- `frame()`, `frames(ms)`: UI frames (16 ms each). The audio side does not run by itself: call
  `events_block(CTL)` (or `blocks(n)`) to advance the ISR, or `seq_tick()` for one track.
- `press(B_x)`, `hold(B_x)`, `btn_down` / `btn_up`, `turn(EN_x, steps)`, `tap_key(k)`, `fm1_in.notes` for held keys.
- **Two presses of the same layer button within ~300 ms are a double tap and lock the layer.** Put `frames(400)`
  between taps when a test cycles a family (GLO, SEQ, HOME …).
- `go_page(GR_x)`, `open_family(FAM_x)`, `track_select(k)`, `msg_is("TEXT")`, `check(label, ok)`.
- `screen_save(dir, name)` writes a 240 × 240 PPM of the current screen (grey palette). Convert with Pillow to
  look at it.
- `led_of()` and `led_pos` live in the part excluded by `UI_TEST_NO_MAIN`; test LED logic inside ui_test.c itself.

Prove a new test can fail: introduce a deliberate bug (copy the file aside, `sed` a line, rebuild, run, restore)
and confirm it goes red.

## Lints and budgets that run inside the suite

- **Screens unchanged** (`sh tools/ui_compare.sh [BASE]`, M-Vave-OP1): renders every screen from the working tree and
  from BASE (default `origin/main`) and compares them byte for byte (2868 screens, ~1 min); for UI refactors.
- **UI renders** (`tests/ui_render.c`): every page, every palette; text clipping, overlap, ink on its own colour,
  GREY / MONO purity, and alignment by ink: a centred glyph off by 1 px fails (odd cushion sizes do this).
- **Target budget** (`tests/target_budget.py`): static cost of the render loops and ISRs from the pi32v2
  disassembly (`build/felucca.dis`), +10 % allowed. Run it alone after `./build.sh`. What it counts (its docstring):
  for each function in its `FUNCS` list, the instructions inside loops (every address range closed by a backward
  branch), each weighted x4 per level of nesting, a hardware divide 1 + 8 (the pi32v2 has no fast divide), calls
  counted but not followed; compared with `tests/target_budget.txt`. It is exact run to run (no noise), so it catches a
  render loop that grew, a new divide or something no longer inlined. `BUDGET_UPDATE=1 python3 tests/target_budget.py`
  rewrites the file at the measured costs: do that on purpose, with the reason in the commit (Phase 2 did it for every
  line, f3a7ec3, after `fm1_alnk0_irq` had sat at 40 736 against a measured 10 090 for months). The trap: the
  compiler sinks a cold branch (a sleep, a rare case) behind the function's epilogue with a jump back, and the script
  reads that jump as a loop round everything between, tripling a line (`slicer_track_sd`, `dv_setup`, `perf_buf`
  did it). The cure is in the code's shape, not the script: a sleep is its function's tail after the loop's own
  return (fx.c's `idl` comment), a rare case goes to a `noinline` function, a new engine's render gets a line of its
  own in `FUNCS` and the file (recipes.md).
- **Regression renders** (`tests/regress.c`): golden hashes of every engine and preset, voice budget, routing.
  Its CPU budget counts instructions per sample where the host can (macOS `proc_pid_rusage`, Linux
  `perf_event_open` since Phase 0) against `tests/cpu_baseline_<os>_<arch>.txt` for that host kind, +25 % (and at
  least a slack of instructions, for the light presets) fails, far under only warns (`CPU note ... faster?`); a host
  without a counter (a container without a PMU) measures CPU time instead (perf task-clock, else the process clock)
  and only notes an overrun, and a baseline in the other unit is reported and not checked. `BUDGET_UPDATE=1` writes
  the baseline for the host it runs on (the Mac's, `cpu_baseline_darwin_arm64.txt`, is the one that gates; this
  container has none, so its lines are information: compare them on one machine, before and after).
- **Worst case** (`tests/worstcase_test.c`, M-Vave-OP1): the heaviest scene the unit can be asked for, every FX
  on, punch-ins, the health checks of regress.c, the cost per sample, and bit for bit with the second core.
  `WC_NOCLOUD`, `WC_NOHALL`, `WC_NODYN`, `WC_NOSHIM`, `WC_FDBK=n` take a stage out to find a culprit.
- **DAC bounds** (`tests/dac_bounds_test.c`, M-Vave-OP1): the proof that what the DAC gets never leaves its 24-bit
  word, as a chain of bounds rather than a clamp at the end (the ISR pays for none): the master ends in the soft
  clip (31588), MASTER and USB LEVEL FIXED only scale down, the click clamps to ±32767, PO's pulse is audio.c's
  static assert, OUT_SHIFT fits, the scope's int16 copy is exact, and the master's own input stays within the
  limiter's domain (|mix + wet| ≤ 2^20). The scene is the hardest the unit can be asked for; the master is also fed
  ±2^20 directly. Anything new after the master in `audio_block` keeps the chain: clamp what it adds, or prove it
  bounded here. The suite runs it under UBSan too.
- **UBSan over the render path**: regress, worst case and dual core with every UBSan check on (signed overflow,
  negative shifts, bounds, float casts), part of the suite (`UBSAN_DSP=0` skips it). The render path has no
  undefined arithmetic: a signed value is scaled with `* (1 << n)`, never `<< n`; a product that can pass 2^31
  takes `(int64_t)a * b` (one multiply on the pi32v2); `mulq15`'s contract is in dsp.c.
- **Torn reads** (`tests/torn_test.c`, M-Vave-OP1): a set of values the main loop writes and the audio ISR reads a block
  at a time must reach it whole: a preset's parameters (ui.c `preset_load_to`), HOME > MASTER's terms (dyn.c `dyn_poll`,
  `dyn_req`), FX1's eight, the CHORUS's two, the SHIMMER's four, SCL > CSET's ON / SET / VOICE and GLO > KEY's run from
  a project's extras (opstore.c `xtra_fx1`, `xtra_misc`). core.h `ISR_HOOK()` is a seam between two of those writes
  (nothing on the target); the test defines it to run one `mix_block` there, as persistence_test.c runs the ISR inside
  `fm1_irq_off`, and compares the block with the same block of a run where the set was written whole (OLD, NEW): the
  block at the seam must be OLD whole, the block after it NEW. Three runs start from the same boot state (`audio_fresh`:
  the lines, the master, the seeds, the engines' memory) so every block compares bit for bit. A function with several
  seams (`xtra_misc`: one a set) arms the hook for the n-th. A set that only tells when a note starts is changed under a
  block that starts one: the CSET case leaves a key down for the block at the seam to take (`before()`: not the
  harness's `key_down`, which runs `keyboard_block` itself), the KEY case finds the next block in which a step starts
  (`step_block`) with the transport running. A new hand-over gets a seam and a case here; with the writes in place
  every case went red.
- **Zipper noise** (`tests/zipper_test.c`, M-Vave-OP1): every engine holds a chord (kits: hits) while one parameter at
  a time is swept in knob-sized steps every 2.9 ms (a detent, then a flick of 8): LEVEL, PAN, the sends, ATK DEC REL,
  E0..E7, the DRIVE's MIX A B C TYPE, the chain's globals on ANALOG. At each step a fork keeps the old value; the
  difference of the two renders jumps at a block boundary when the value steps and not when it glides (flagged over
  1.5 × its own motion, 1 % of the peak, 8 units; the sends at their bus's input). It prints a table per engine and
  parameter with the worst jump of each sweep and where; a kind FAILs when its flick steps and it is one that glides:
  `level` (LEVEL, PAN), `send` (CHO DLY REV SHIM), `mix` (the DRIVE's MIX, `SL_SLOPE`), `insert` (the DRIVE's A B C)
  and `global` (the chain's); `cutoff`, `env`, `macro` and `switch` are `note` lines, the work list. The glides
  (`fx.c mixg_t`, `GL_*`): a linear ramp a sample from the gain of the block before to the value, at most a few blocks
  for the whole swing, per part (`mixg[]`, snapped to the values when a part starts from silence, so a note starts at
  its LEVEL and the goldens stay); the DRIVE's LEVEL in `ins_t`, the CHORUS's DEPTH and the DELAY's MIX in `fx`. A
  detent can still flag a glide on a signal with steps of its own on the block grid (LOFI's held samples, the kits:
  `(the detent only)` notes), so only the flick decides. `ZIPPER_ENGINE=NAME`, `ZIPPER_PARAM=LABEL`, `VERBOSE=1` (every
  flagged step), `JOBS=n`. ~10 s on 4 cores. To prove it bites: drop the `SL_SLOPE` clamp on `s->w` in `fx.c
  ins_drive` and the `mix` kind goes red; set a `GL_*` to its gain's whole range (a step in one sample) and its kind.
- **Flash audit** (`python3 tools/flash_audit.py` after `./build.sh`, M-Vave-OP1): the image by file and by kind (code,
  tables, fonts, icons, keycaps, samples, presets, strings), the largest symbols, and what nothing reaches from `_start`,
  the vectors and core 1 through calls and data pointers. `docs/FLASH_AUDIT.md` has the tables, what was freed and what
  each option or feature would free (`FELUCCA_UAC=0 ./build.sh` measures an option).
- **Register lint** (`tools/reg_lint.py build/felucca.s`, M-Vave-OP1): the ISR wrappers in `firmware/hal/fm1_isr.S`
  save only psr, rets, reti and r0..r3 around the C bodies, so every function the compiler emits must save in its
  prolog whatever else it writes (r4..r15, the FPU's floats live there too). The lint reads `clang -S` of the image's
  own IR (`build/felucca.s`, written by build.py beside the object) and checks every function: no write beyond
  r0..r3 without a prolog save, rets saved before a call, restores match the prolog, one frame size; it lists the
  special registers (icfg) the ISRs reach and any `sti` on an ISR path. Proven with mutated listings (its docstring).
  What it cannot see: a hidden FP status register; only `fpu_probe.c` on the unit can.

## The stages the audio plan added (Phases 0 to 3, 2026-12)

Each has its full description in the comment block at the top of `tests/run_tests.sh` and in its own file's header;
this is the map. Every one keeps going after a failure and prints `ok` / `FAIL` per check.

- **Second core** (`tests/dualcore_test.c`, `tests/c1_host.h`; `regress -DC1_HOST`, a `FELUCCA_CPU2=0` build of
  regress): a thread plays CPU1 and renders the parts `mix_block` hands it, 4 parts of every preset of every engine
  and mixes with the DRIVE, EQ, SLICER, SPREAD, SHIMMER send, THROW, mutes, the matrix's S&H, ENV SYNC and a PHYS
  model change, bit for bit on one core and on two at every split; `DUALCORE_BREAK` (the parts' copies put back into
  one) must differ, and the runner checks that it does. **TSAN**: the same binary under ThreadSanitizer, part of the
  suite since Phase 1.7 (7.7 min on 4 cores; `TSAN=0` leaves it out): no state two parts share while they render.
  A new engine or track stage that keeps state of its own gets a scene here (architecture.md, the second core).
- **Interrupt mask** (`tests/irq_test.c`, Phase 1.6): `fm1_irq_save / restore` nest (an inner section's end leaves
  the mask on); a project load's and an engine change's own nesting; the load's section with the interrupts off a
  fraction of a half buffer's render (the fitting and the patch scans before the mask). Built with the plain pair
  (`-DIRQ_OLD_PAIR`, `irq_break`) the test must fail.
- **libc** (`tests/libc_test.c`, Phase 2.1, built `-fno-builtin`): the firmware's memset / memcpy word loops at every
  alignment pair and every length 0..64 and whole sectors against the host's, guard bytes, the forward overlap, memcmp.
- **Divides** (`tests/divcache_test.c`, Phase 2.2): the ISR's per-block divides cached (the tempo's quarter, TUNE's
  terms, the sends' clamps, LFO 2 SYNC's and ENV SYNC's) or replaced by identities (`div_den`, `div250`, `BEND_FINE`,
  `seq_next`, `trk_index` / `voice_index`): seven scenes that move every input under a render hashed against
  `tests/divcache_golden.txt`, written by the same test built against the sources before the caches, and the
  identities against the divides over their ranges.
- **Idle paths** (`tests/idle_test.c`, Phase 2.5, `tests/idle_golden.txt`): the SLICER's clock through OFF / GATE /
  STUT / END / PUMP under a chord, GRAIN's grain lists under voices coming and going, ROOM comb by comb, the split
  from a table against the enumeration of before. **Idle paths 2** (`tests/idle2_test.c`, `tests/idle2_golden.txt`):
  the CHORUS, the DELAY, ROOM / SPRING / HALL, `chain_reverb`, the master and the sums' clear asleep on silence: a
  scene a stage, silence, a burst, the tail to 0, the sleep, the knobs and the TYPE turned while asleep, the wake;
  one hash of the mix and of the stages' states against the code before. The goldens of both were written once by
  the code before the change (a worktree of it) and are never rewritten by the new code.
- **CLOUD** (`tests/cloud_test.c`, the red list's R1): FX1's TYPE, the grains inside what was written, FDBK bounded
  and dying away ("the loop's gain": the coherent sum of the grains normalised, a DC blocker in the loop), FREEZE.
- **Worst case, DAC bounds, torn reads, zipper, UBSan, the register lint, the flash audit**: above, under lints.
- **The profile** (`firmware/src/aprof.c`): below, "Profiling on the unit"; `tests/audio_test.c` checks its counting.

### Warnings: the target and the host

- The target build is `-Wall -Wextra -Wshadow -Werror` (`tools/build.py` CFLAGS, the app's and the loader's) since
  Phase 3.2, at 0 warnings: a warning fails the build. `-Wno-unused-function` stays: the host tests' entry points and a
  build option's functions live in the unity build and cost no bytes (docs/FLASH_AUDIT.md). `FELUCCA_WARN=1` lists
  the warnings a build would otherwise count. A shadowed name is fixed by a rename, a missing field initialiser by
  spelling the field (both change no code: the image stayed byte for byte, commits 002a22f and 6881827).
- The host harnesses build with `HW` (`tests/run_tests.sh`): `-Wall -Wno-unused-function -Wno-unused-variable
  -Wno-int-to-pointer-cast -Wno-pointer-to-int-cast -Wno-maybe-uninitialized -Wno-unused-but-set-variable`, each
  silence with its reason beside it (the HAL's register casts, the variables only other files use, gcc's guesses).
  Eleven lines keep `-w`, each with its reason in the script: the nine harnesses that compile a part of the firmware
  without `ui_input.c` / `ui_draw.c` (persistence, vdisk, opstore, backup, fm6bank, editor, robust, irq, irq_break:
  what their part declares and never defines is dead code there, and gcc says so), `fm4_div0` (gcc's `-O2`
  array-bounds analysis over a 0.9 project, a smaller struct cast to a buffer) and the sanitizer builds' `SAN`; the
  C++ reference of PHYS (third-party) keeps its own. A new test line takes `$HW`, not `-w`.

### The rule for a speed-up

Every change on the audio path proves one of two things in its commit: **bit-identity** (`tests/golden.txt`'s
renders, `union_golden.txt`, the worst case and the second core unchanged, and where the change moves state the ISR
only reads at times, a golden of its own written by the code before: idle, idle2, divcache) or, where the sound is
meant to move, **a re-baselined golden with the reason** (`GOLDEN_UPDATE=1` and the hashes before -> after in the
message: Phase 1.1's four 808 / VDRUM hashes after the wrapped products, the glides' 412 union sequences after the
sends started to ramp). A speed-up that only "sounds the same" is not done. The budget lines move the same way:
`BUDGET_UPDATE=1` with the numbers before and after in the commit, never silently.

## Profiling on the unit (M-Vave-OP1)

The audio ISR keeps a profile of its stages in TIMER4 ticks (`firmware/src/aprof.c`, always on, ~1 % of the ISR's
budget): the events, this core's parts, the wait for the second core, the FX buses, the master, the rest of
`audio_block`, and each part's render on whichever core it ran. Over the USB serial console (MENU > SYSTEM > USB
SERIAL): `prof` prints a line a stage, the average half and the worst half in us and the worst as a share of a 2.9 ms
half, then starts a fresh count. So: `prof`, play the scene, `prof` again. `status` has `cpu_pct` (this core, the wait
included), `cpu2_pct` (the second core's parts), `audio_late` (halves the DMA overtook; since 2026-12-14 the ISR acknowledges before it renders, so one late half
that ends within 2.18 ms of the boundary sounds whole and only the second in a row drops the next half: audio.c),
`audio_max_us`, `voices_shed`, and the second core's `cpu2`, `cpu2_gave_up`, `cpu2_bad`, `cpu2_fpu`, `cpu2_blocks`
and `cpu2_stack` (its stack's high-water mark in bytes, of 2 816). `fpu` runs the FPU probe (fpu_probe.c; INFO's OCT+)
and prints its numbers as `name value` lines: the chains in ns x 10, the waveshaper voice in per mille of the audio's
time, the subnormal chain and what became of its operand (hardware.md has the device's figures). INFO's CPU row shows
`61+38` with the second core on: this core's share + its share. The host harnesses have no timer (`AP_TICKS` 0 in
hostsim.c), so the profile measures nothing there; `tests/audio_test.c` checks the counting. The protocol of a device
run and its results so far: `docs/MESSLAUF_1.md`.

## The browser emulator

`sh web/emu/build.sh` (needs `emcc`) builds `build/emu/{index.html, worklet.js, felucca.wasm}`: the whole
firmware as WebAssembly, the panel on screen, driven by an AudioWorklet. Serve it from localhost (Web MIDI and
AudioWorklet need a secure context): `cd build/emu && python3 -m http.server 8765`.

`scripts/emu_drive.js` drives it with Playwright and saves screenshots:

```sh
NODE_PATH=$(npm root -g) node .claude/skills/fm1-firmware/scripts/emu_drive.js http://127.0.0.1:8765/index.html /tmp/shots
```

Gotchas:

- Click "Switch on" (`#go`) and wait ~3.5 s for the splash before input.
- A focused knob swallows the keyboard: after turning a knob with arrow keys, blur it
  (`document.activeElement.blur()`), or the next button key is ignored.
- Keyboard map: `1`…`6` FX SCL ENV LFO EDIT GLO, `7` `8` `9` `0` `-` `=` HOME SAVE ARP SEQ PLAY REC, `[` `]` OCT− OCT+,
  `Z`… white keys, `S D F H J L ; '` black keys, arrows SELECT / ALGORITHM.
- Chromium in a sandbox may use `/opt/pw-browsers/...`; pass `executablePath` if the bundled one is missing.

## The Artifact page (`web/lab`)

`sh web/lab/build.sh` builds `build/lab`: `index.html` (an Artifact page fragment without doctype),
`local.html` (with doctype, for localhost), `felucca.wasm` and `felucca-js.mjs` (the same firmware through
Binaryen's `wasm2js`, bit-identical output, ~10× slower, used when a host blocks WebAssembly). The page runs the
firmware on its own thread: a ScriptProcessor drives the clock while sound is on, `requestAnimationFrame` while it
is off. Publish `build/lab/index.html` with the other two files as supporting files (`application/wasm`,
`text/javascript`).

`wasm2js` needs the features the build uses:
`--enable-bulk-memory --enable-sign-ext --enable-nontrapping-float-to-int --enable-mutable-globals`.
