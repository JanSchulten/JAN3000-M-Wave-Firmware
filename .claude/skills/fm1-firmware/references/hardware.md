# FM-1 hardware, as the firmware sees it

Sources: the FM-1 Firmware Developers' Wiki (https://fm1-dev.github.io/wiki/, its Teardown and Audio Output pages,
read 2026-12-02), Felucca's HAL (`firmware/hal/*.h`), `firmware/app.ld`, `firmware/hal/fm1_flash.h`, `firmware/src/storage.c`,
AL-255/FM-1-RE (reverse engineering of the stock firmware), measurements from builds in this repository.

## Chip and memory

- **MCU:** JieLi AC791N / WL82 family, pi32v2 CPU. Some strings in the stock firmware say `JL-BR22`: inherited
  library naming, not the chip.
- **Toolchain:** JieLi Linux toolchain, clang 4.0.1 for pi32v2 (`~/.jieli/toolchain`, from
  `pkgman.jieliapp.com`). Newer toolchain drops produce slightly different code: the stock Felucca 1.5.1 ISR
  already measures 38 871 against its 37 502 budget line with toolchain 20260730.
- **Second core (CPU1):** built in (`FELUCCA_CPU2`, `firmware/hal/fm1_cpu1.h` from felucca-bsp, MPL-2.0), started at
  power-on unless MENU > SYSTEM > 2ND CORE is OFF (ON by default since Phase 1 of the audio plan, 2026-12-10, commit
  bf8a228: `ui.c PREF_CPU2_OFF` is the stored bit, set = OFF; `firmware/src/cpu2.c c1_boot`); it renders some of the
  four parts each block (`fx.c mix_block`, the split `mix_split`). Held first thing at every start and before every
  reset. Run on the owner's unit and stable: the first device test (2026-11-13) read 75 % load with OFF, 61 % with ON on
  an 8-voice scene; the audio plan's device run (2026-12-11, `docs/MESSLAUF_1.md`, results) read INFO "CPU 60+10" with
  four instruments and the FX on (this core's share + the second core's: `cpu_pct` and `cpu2_pct` on the console), the
  second core clean over 1.96 million blocks (`cpu2_blocks`; no misread, no fault) and its stack 844 B of 2 816 used
  (`cpu2_stack`, the high-water mark of `fm1_cpu1.S`'s `fm1_cpu1_ustack`: 70 % spare, so the plan's step 1.8, a larger
  stack under 25 % spare, is not needed). `docs/DUALCORE_PLAN.md` section 9 has what was built, the device tests and
  the default's migration. The fallbacks stay (`cpu2.c`): a start that follows a failed one, a misread, a fault or a
  late job runs on one core and turns the option OFF (saved, with a message); core 1's FPU is checked with the probe's
  results at its start, and until it passes the parts that compute on the FPU stay on core 0 (`fx.c mix_fpu_parts`).
  The mailbox's barriers are written down as a numbered protocol in `fm1_cpu1.h` (the audio plan's 1.7: the wait
  returns behind a `csync`, so the sums are read after the flag).
- **FPU:** the chip has one: JieLi's SDK builds for WL82 with `-mcpu=r3 -mfprev1`. Felucca builds without (soft float,
  and its code is integer only). `__attribute__((target("fprev1")))` turns it on for one function (every float helper it
  calls needs the attribute too, or that helper is not inlined and runs as soft float). Measured on a unit with the
  FPU probe (`firmware/src/fpu_probe.c`: MENU > SYSTEM > INFO, OCT+, or the console's `fpu`; the device run of
  2026-12-11): usable after Felucca's start-up, the exact checks and the waveshaper's hash bit for bit the host's
  ("FPU OK"), and per dependent link a float multiply-add 33.5 ns, an integer multiply-add 28.2 ns, a float divide
  30.9 ns (`fpu_fmac_ns10` 335, `fpu_imac_ns10` 282, `fpu_fdiv_ns10` 309: the probe prints ns x 10); one WSHAPE voice
  4.5 % of the audio's time (`fpu_ws_pm` 45: a 32-sample block against its 17 415 TIMER4 ticks; the first run, before
  the audio plan, read ~6.3 %). WSHAPE, HRMNC, PRTCL, WTABLE and SWARM (`wsh_model`, `har_model`, `prt_model`,
  `wtb_model`, `swm_model`), ACID's ladder, the EQ and the compressor run on it (docs/PLAITS_PLAN.md). objdump shows its
  4-byte instructions as `3f e5` / `3f f5 <unknown instruction>` and decodes their second half as an instruction of its
  own, at times a branch (tests/target_budget.py counts the pair once); `clang -S` prints them (`r0 = r0 * r1 (f)`,
  `ftoi`, `itof`).
  Subnormals cost nothing: the probe's DEN chain (the console's `fpu`: `fpu_den_ns10` against `fpu_fmac_ns10`,
  `fpu_den` 0 kept / 1 flushed / 2 other; INFO's message "FPU OK DEN x1.0" / "DEN FLUSHED") read 337 against 337 and
  `fpu_den` 0 on the 2026-12-12 run (docs/MESSLAUF_1.md): the FPU keeps them (IEEE) at the normal speed, so the float
  states of EQ, HALL, Plaits and the compressor need no floor (the audio plan, Phase 1.4, closed).
  What that speed means for a chord (the same run, 8 notes held, the FX chain off): one HRMNC voice with OUT and AUX
  costs ~0.56 ms of a 2.9 ms half buffer (19 %), PRTCL and WTABLE ~12 %, SWARM and HRMNC on AUX alone ~10.6 %, WSHAPE
  ~6.7 %, a VDRUM lane ~3.3 %. Eight HRMNC AIR PAD voices are 156 % of a half, eight PRTCL or WTABLE 96 %: the shedding
  (audio.c, 85 % twice) then killed held notes until it fit, and the second core did not help a single part (it split
  by part only; since the audio plan's 2.8b, DUALCORE_PLAN step 7, a block's job also carries the voices of a mask of
  one WSHAPE or HRMNC part: `fx.c c1_voices`, `mix_split`, the sum bit for bit one core's, so 8 AIR PAD notes sound as
  7 at 78 % on the second core and 58.5 + 15 % here). Those were worst halves over 8 voices; the voice admission's
  cost model (the audio plan's 2.8c, `voice.c VOICE_PM`, `PART_PM`, `part_pm`, in tenths of a percent of a half) takes
  means since 2026-12-14 (docs/MESSLAUF_1.md, build/device-test/engine_cost_runner.py: one note and four held on the
  unit, the part's stage averaged): a part's own while it sounds (4.3 to 5.5 % whatever the engine, PRTCL 10.1, WTABLE
  6.9; the INSERT 3.5 % more, TYPE SOFT measured and the others taken as the same; an EQ band 1.9 %, one measured and more
  taken as that many times it; a silent part 1.4 %) and each voice: HRMNC 17.7 with OUT
  and AUX, 13.7 OUT alone, 8.8 AUX alone, PHYS 12.2, WTABLE 9.2, SWARM 8.9, PRTCL 8.2, WSHAPE 7.3, WHEEL 4.5, GRAIN and
  FM6 4.3, ANALOG and ANALOG2 3.8, a DRUM lane 3.7, NOISE and a VDRUM lane 3, LOFI 1.1, ACID 3.4 (SAMPLE 2.7 from the
  host). The integer engines are not cheap on the chip: their host estimates (`ENG_VCOST`) had GRAIN at 1.2 and PHYS
  at 2.2. A note past 62 % of a half (`VOICE_LIMIT`: 77 % less 15 % for the events, the master, out and the silent
  parts) steals a voice instead of being admitted and shed, so 8 AIR PAD notes sound as 3 from the start (DRAWBARS 6,
  GLASS BELL 4, PRTCL 6, WTABLE 5, SWARM 6, WSHAPE 7, the cheaper engines all 8); the shedding stays the guard behind
  it. 77 % and not 83: the means' spread (a note's start, the arp's steps) put the full load's halves 13 points over
  their median at the 99th percentile. The FX chain is measured, not modelled: audio.c averages the halves' events, FX,
  master and out (`voice_fix_q4`), and what that has over the fixed 15 % comes off the limit (`voice_over`, at most
  40 points; 41 % in the full load of 2026-12-13). With the second core up (`voice_two`, set by cpu2.c once its FPU is
  right) a half is the fixed share and the longer of the two renders, so the limit is on the busier core at the best
  split (`VOICE_CORE2`, the same 62 %, less the chain's; the second core starts with its hall kernels, `voice_c1_q4`; a
  split part's own stays on this core): AIR PAD 6 (three a core; the unit shed the seventh), GLASS BELL 8.
  tests/voice_budget_test.c drives the real ISR with a clock that reads what the model says, and shows the run's
  8-then-6-shed without the model and the shedding with the chain on and not counted.
- **SDK:** only three files of `fw-AC79_AIoT_SDK` (Apache-2.0) go into each package: `cpu/wl82/tools/uboot.boot`,
  `cfg_tool.bin`, `cfg/eq_cfg_hw.bin`. The firmware itself does not link the SDK.

### SRAM (512 KB, 0x01C00000 .. 0x01C80000), from app.ld

| Region | Address | Size | What |
| --- | --- | --- | --- |
| RAMTEXT | 0x01C00000 | 24 KB | code that runs while the flash is busy (flash driver) |
| (debug) | 0x01C06000 | 8 KB | kept free for RAM-run debugging |
| RAM | 0x01C08000 | 47 KB | `.data` + `.bss`: what the ISRs touch, small variables |
| POOL | 0x01C13C00 | 385 KB | `.pool`: big zero-initialised buffers (FX lines, canvases, engine memory, the song's sources) |
| stacks | 0x01C74000 .. 0x01C7C000 | 32 KB | user and system stacks with 256-byte guard bands |
| NOINIT | 0x01C7C000 | ~15 KB | survives resets and boot-mode entry (panel calibration, boot guard) |
| reserved | 0x01C7FD50 .. | | boot_info, boot-state mailbox, vector table |

The RAM / POOL split is only a budget line in the linker script; both are the same SRAM. It moved twice: Felucca 1.5
96 / 336 KB -> 72 / 360 KB; M-Vave-OP1's 128 steps 72 / 360 -> 56 / 376 KB (the song chain's four sources, 25 KB,
went to the pool); back to 64 steps with the SHIMMER bus and the grouped undo: 50 / 382 KB; the Alt 2 canvas, the
second core and MIDI OUT together: 47 / 385 KB, and `tools/build.py` keeps 4 KB of the pool spare (8 KB before; RAM
still 4 KB). Little is left on either side: a new big buffer needs a trade first.

### Budgets (the audio plan, Phases 0 to 3.2: claude/audio-perf f03a1ba, 2026-12-11; toolchain 20260730.1)

| | Used | Limit | Note |
| --- | --- | --- | --- |
| RAM `.data`+`.bss` | 43 872 B | 48 128 B | 47 KB (app.ld); build.py demands >= 4 096 B free, so 160 B of headroom are left to spend |
| Pool | 390 028 B | 394 240 B | 385 KB (app.ld, `0x60400`); build.py demands >= 4 096 B free: 116 B left |
| App image (XIP) | 579 436 B | 581 564 B | 2 128 B free; the flash audit freed 1 632 B, the loops per mode and the sleeps spent most of it (docs/FLASH_AUDIT.md) |
| Audio ISR static cost `fm1_alnk0_irq` | 9 116 | 10 027 | `tests/target_budget.txt` 9 116 + 10 % |
| Key-scan ISR `fm1_timer5_irq` | 33 987 | 37 385 | 33 987 + 10 % |

The RAM and pool limits above are app.ld's since the Alt 2 canvas (47 / 385 KB); the older tables below were measured
against the 50 / 382 KB split (51 200 / 391 168) and are history.

What `fm1_alnk0_irq` 9 116 means: `tests/target_budget.py`'s static count over `build/felucca.dis` of the instructions
inside the ISR's own loops (1 391 of its 1 543 instructions; each weighted x4 per level of nesting, a divide +8, 0 divides
and 112 calls in them), not a cycle count and not the whole audio's cost. `events_block` and `track_render` are inlined
into it, so the sequencer's per-block work is in the number; `mix_part` (2 099), the buses (`cho_bus`, `dly_block`,
`hall_block` ...), the master (`master_dyn`) and the engines' renders are out of line and have lines of their own. The
line stood at 40 736 against a measured 10 090 until Phase 2 re-measured every line (`BUDGET_UPDATE=1`, commit
f3a7ec3), so its +10 % guards the real figure again: the divides cached and the DELAY's loop and the sums' clear moved
out of it brought it to 9 116. tests/run_tests.sh runs the check last; `python3 tests/target_budget.py` after
`./build.sh` runs it alone (`OVER BUDGET` fails, a drop prints a `note:`).

### Budgets (the second core's structure, docs/DUALCORE_PLAN.md step 2; 2026-11-02)

| | Used | Limit | Note |
| --- | --- | --- | --- |
| RAM `.data`+`.bss` | 42 624 B | 51 200 B | before 44 528: the mix sums, SPREAD and Plaits buffers moved to the pool |
| Pool | 377 500 B | 391 168 B | before 373 652 (`mx[2]` 1 800, `plv_w` 1 536, `spread_buf` 512) |
| App image (XIP) | 540 820 B | 581 564 B | before 541 380 |
| Audio ISR static cost `fm1_alnk0_irq` | 37 478 | 44 810 | `tests/target_budget.txt` 40 736 + 10 % (a stale line: see above) |

### Budgets (64 steps, SHIMMER bus, grouped undo, PUMPER; 2026-10-27)

| | Used | Limit | Note |
| --- | --- | --- | --- |
| RAM `.data`+`.bss` | 41 912 B | 51 200 B | build.py demands >= 4 096 B free |
| Pool | 377 836 B | 391 168 B | build.py demands >= 8 192 B free |
| App image (XIP) | 531 436 B | 581 564 B | |
| Audio ISR static cost `fm1_alnk0_irq` | 40 412 | 41 252 | 37 502 + 10 % |

What the 128 steps cost while they were in (27 KB in all): `trk[]` 2 528 B a track (+768), the song chain's sources (`chain`, pool) 25 992 B (~6.5 KB a
pattern), the project's work copy `proj_scratch` 7.7 KB, the extras' staging `xtra_buf` 3 KB; the extras' tail
(steps 65..128, opstore.c `xtra_hi_t`) is read from the flash when needed, not kept with `xtra_slot`.

### Budgets (measured 2026-10, after M-Vave-OP1's step 4; toolchain 20260730)

| | Used | Limit | Note |
| --- | --- | --- | --- |
| RAM `.data`+`.bss` | 52 152 B | 73 728 B | before step 4 (PHASE VOICE TRIO SLICE DBOX retired): 56 616; WSHAPE +384 |
| Pool | 339 548 B | 368 640 B | build.py demands ≥ 8 192 B free |
| App image (XIP) | 576 648 B | 581 564 B | **4 916 B free**; before step 4: 569 516 (the FPU probe and its Plaits tables in it: 12 192 B); WSHAPE +1 904, HRMNC +2 228, PRTCL +5 704, WTABLE +30 688 (25.5 KB of 8-bit tables), SWARM +2 860, SCL > CSET +8 876 (from claude/cset-chords) |
| Audio ISR static cost `fm1_alnk0_irq` | 37 802 | 41 252 | 37 502 + 10 % (tests/target_budget.py) |
| Key-scan ISR `fm1_timer5_irq` | 33 887 | 36 725 | |

What things cost (measured with `nm` on the target build): a synth track ~23 KB (its `trk[]` entry 1 824 B, engine
memory 12 888 B, SLICER buffer 8 KB), an FX TRACK lane 66 B (130 B with 128 steps), a song pattern in RAM (`chain_pattern_t`) ~3.4 KB, the
scene bank (15 scenes packed, scene.c `scb`) 7.9 KB of pool.

Run `scripts/budget_report.sh` to get the current numbers.

### Flash (1 MB SPI NOR, XIP at 0x02000000)

Two parts are in the field, the same size and the same commands: JEDEC `0x856014`, and in newer units the UC25HQ80,
`0xB36014` (Felucca 1.8.2). `flash_part_known()` (project.c) accepts both at boot; with any other id the firmware
stays RAM-only and starts no update (`flash_ok`). The emulator and the host tests simulate the first part only.

The flash is not a chip of its own: the board has no SOIC-8 or other 8-pin part anywhere, so it sits inside the SoC's
package (wiki Teardown, one Puya `0x856014` unit opened 2026-11-28; an owner reports the same for newer boards, no
photo yet). Nothing can be clipped onto it from outside: the chip's USB boot mode is the only way to read or write it.

| Range | What |
| --- | --- |
| 0x00000 .. ~0x96FFF | boot code, app image |
| 0x97000 .. 0x9EFFF | projects A–D (two 4 KB copies each) |
| 0x9F000 | FM6 patches of the user presets, copy A |
| 0xA0000 .. 0xB3FFF | user sample slot USR1 (80 KB, ADPCM, ~7 s at 22.05 kHz) |
| 0xB4000 .. 0xC7FFF | M-Vave-OP1 (opstore.c): the scenes, set A..D + autosave, two 8 KB copies each (commit record `OBJ_SCENES`) |
| 0xC8000 .. 0xCFFFF | M-Vave-OP1 (opstore.c): the projects' extras A/B (`OBJ_XPROJ0 + slot`: the FX TRACKS, steps 65..128) |
| 0xD0000 .. 0xD1FFF | the autosave's extras A/B (`OBJ_XAUTO`) |
| 0xD2000 .. 0xDBFFF | free since M6 (the dropped TAPE kept its copies A/B here) |
| 0xDC000 .. 0xDFFFF | user preset banks |
| 0xE0000 .. 0xE4FFF | OTA staging (the update loader) |
| 0xE5000 .. 0xE6FFF | autosave A/B (RESTORE LAST) |
| 0xE7000 | FM6 voice bank |
| 0xE8000 | the stock OTA's VM backup: never written |
| 0xFC000 .. 0xFFFFF | settings, FM6 patches copy B (0xFE000) |

Every sector is spoken for. USR3 and USR2 (the third and second sample slots) were given up for notes and settings:
the editor uploads into USR1 only (`SMP_USER_WRITABLE` 1), USR2 and USR3 read empty. New persistent data means packing
it into the extras (`proj_xtra_t`, append-only by its `size` field) or the scene sets' spare bytes, or giving up USR1
too. Flash is erased and written only while the transport is stopped: an erase stalls XIP.

## Panel

- **Keys:** 27, F3 .. G5 (key k = k semitones above F3); 16 white, 11 black. One 11-column × 6-row diode matrix
  behind two 74HC595 (PA4 SER, PA3 SRCLK, PA1 RCLK), scanned by a ~10 kHz TIMER5 ISR, asymmetric debounce.
- **Buttons (14):** FX SCL ENV LFO EDIT GLO HOME SAVE ARP SEQ PLAY REC OCT− OCT+ (`panel.c` B_*; the matrix ids are
  mapped through `panel_t`, recalibrated by holding OCT− and OCT+ at power-on).
- **Encoders (7):** SELECT, ALGORITHM, PRESETS, KNOB 1..4 (`EN_*`); one detent = one quadrature cycle.
- **MASTER:** a potentiometer on the ADC (0..1023), read before the audio starts.
- **LEDs:** one per button and key, on the matrix columns; levels dark, dim glow, breath, mid, lit
  (`fm1_led`, `fm1_led_dim`, `fm1_led_breath`, `fm1_led_mid`).

## Display, audio, I/O

- **Display:** ST7789-class 240 × 240 RGB565 on SPI1 at 12 MHz with DMA (PC9 CLK, PC10 DO, PC7 CS, PC8 D/C,
  backlight PA2 active low, which is also the key matrix's /OE). A full 240 × 122 panel blit is ~53 KB, ~36 ms:
  redraw only what changed.
- **Audio:** I²S at 44.1 kHz nominal (the wiki measures ~44 118 Hz, derived from the 24 MHz crystal: ~0.7 cent,
  harmless), half buffers of 128 frames (2.9 ms), rendered in blocks of 32 (`CTL`). ALNK0 drives PC0 MCLK, PC1 BCLK,
  PC2 LRCK, PC6 data (`fm1_audio.h`; PC6 is the data line, not a codec reset) into **U9, a Cirrus Logic CS4344**
  (MSOP-10 marked 344C, 24-bit stereo DAC; identified from the board photo, the marking not yet checked against the
  datasheet). The CS4344 has no control interface: no register to set up, no hardware volume; every level is digital.
- **Analog out:** U5 (16-pin QFN, unidentified) is most likely the headphone / line amplifier after the DAC; U4, an
  SL5316D (ChipSourceTek, built-in boost and automatic gain control), drives the speaker. A dead headphone output
  while the speaker and USB audio work, with U5 running hot, is a hardware fault, not the firmware.
- **Speaker:** mono, ~28 mm, in the back panel; next to nothing below ~250 Hz (an owner's measurement). Bass lines and
  kicks (ACID, VDRUM) are barely audible on it, and the amplifier's AGC can pump on loud low content: judge the low
  end on headphones or USB audio.
- **USB:** MIDI, USB audio *to the host* (the master output, 44.1 / 48 kHz), CDC serial console (optional).
- **MIDI:** TRS MIDI IN on UART1 (PH8), through an optocoupler by the jacks (the MIDI-in stage). M-Vave-OP1's MIDI
  OUT goes over USB only (`midi_out.c`). A TRS out would need no extra chip (a SoC pin and resistors light the
  receiver's optocoupler), but whether any pin reaches the jack is open (wiki Open Questions Q14): nobody has followed
  the traces yet. Do not build a TRS out until someone has.
- **No audio input** is used by any known firmware: no mic, line-in or radio sampling as on the OP-1.
- **Radio:** Bluetooth and WiFi are inside the SoC; the antenna is a wire on the board. No known JAN3000 use (fm1-base
  has BLE MIDI and WiFi).
- **Battery:** ADC channel 3 through a divider. The cell is a 2000 mAh Li-polymer pouch on a three-pin plug (+, −,
  NTC): replaceable without soldering.

## Board (wiki Teardown, one unit, 2026-11-28)

Main board `DX7 MB V07`. The SoC is most likely a QFN-48 (the marking reads like a lot code, not the part name), with
a 24 MHz crystal. No UART, debug or test pads were found: the unexplained through-hole pads are the electrolytic
capacitors' leads. So **opening an FM-1 does not help to recover it**, and the power switch's lever (J6) breaks off
easily while the unit is apart (two owners so far). The back panel has six screws, one under the sticker.

## Packages and identity

`build.py` writes `build/felucca.fwsc`: app + loader + the three SDK files, identity `FM-1_953` (JAN3000's own since v0.2,
development and release alike: `tools/build.py` PRODUCT, passed to the app and the loader; `FM-1_900` before). The
installers check the identity; keep it unless the user decides otherwise.
