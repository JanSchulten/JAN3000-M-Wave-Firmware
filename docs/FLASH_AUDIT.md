# Flash audit: what the app image holds (2026-12-10)

The app image sits in one XIP region of 581 564 B (firmware/app.ld). At claude/audio-perf 0c4b632 it measured
579 252 B, 2 312 B free, and the audio plan's next steps need flash (NOISE's loop per mode ~1.8 KB, ANALOG's BP / HP path
~1.7 KB, -O2 for the ISR roots). This is the audit of where the bytes are, what nothing reaches, what was freed without
changing a sound or a screen, and what could be freed with a decision. Numbers from `tools/flash_audit.py` (new: by
file and kind from the ELF's symbols, the strings from the optimised IR, reachability over calls and data pointers),
`python3 tests/target_budget.py`, `tools/reg_lint.py`, and builds with each option off. Toolchain 20260730.1.

## By kind

| Kind | Before | After | Note |
| --- | ---: | ---: | --- |
| code | 348 502 | 348 420 | 1 189 functions; 994 of the main loop built minsize (tools/size_fns.py), the sound and ISR code -Os |
| tables | 72 818 | 72 818 | the generated and hand-written numeric tables: WTABLE's pwt_steps 25 152, felucca_tables.h 14 252, plaits_tables.h 9 262, UAC_FIR 7 680, J6PH_EV 5 616, CSET 8 060, stmlib 2 048 |
| fonts | 47 502 | 47 502 | AF_S 10 410 + AF_M 13 030 + AF_L 5 839 + AF_X 2 409 glyph data, 8 944 glyph tables, 6 549 kerning, codes |
| samples | 41 655 | 41 655 | SMP_DATA 41 350 (five ADPCM sets) + zones, sets, presets |
| const tables | 18 167 | 18 115 | everything else const: TP 2 300, the drum / VDRUM / PHYS models, the UI's shapes and layouts |
| strings | 16 534 | 16 416 | string literals (their bytes from the IR; the linker keeps them in .text without a symbol) |
| icons | 8 819 | 8 265 | the Fukiai atlas: AI12 3 745, AI16 2 308, AI24 1 646 + OFF / INK / IDX |
| strings (name tables) | 7 520 | 7 512 | arrays of char pointers: the parameter names, enum values, menu rows |
| keycaps | 5 764 | 4 943 | KC_DATA 4 948, the pills' table, the knob arcs 584 |
| engine descriptors | 4 470 | 4 470 | engine_t: name, EDIT table, hooks (420 B each) |
| presets | 4 166 | 4 166 | preset_t arrays (factory sounds) + FM6's patches 1 152 |
| code (RAM) | 3 048 | 3 048 | .ram_text: the flash driver and core 1's loop, copied at boot |
| data (.data init) | 1 418 | 1 418 | .data's initial values, copied at boot |
| palettes | 180 | 180 | UI_PALETTES |
| **image** | **579 252** | **577 620** | felucca.bin: .text + .ram_text + .data |

Code is 60 % of the image, the generated tables and the fonts a quarter. "Before" is 0c4b632, "After" this commit. A
string literal has no symbol in the ELF: its bytes are counted from the IR (an upper bound of a few hundred bytes:
the gap between .text and the sized symbols is 15.8 KB, the IR's literals 16.4 KB, so the linker or the backend folds
a little). The .S files (crt0, the vectors, the ISR wrappers, core 1's entry) have no sizes in the symbol table and
sit in that gap too.

## By file

Each symbol goes to the file that defines it (firmware/src, firmware/hal, build/gen; a local static to its function's
file). The unity build has no per-file sections, so this map is a scan of the sources, not the linker's. "After" is
given where the file changed.

| File | Total | Code | Const | Strings | After |
| --- | ---: | ---: | ---: | ---: | ---: |
| build/gen/ui_fonts.h | 47 502 | 0 | 47 502 | 0 |  |
| build/gen/felucca_samples.h | 41 655 | 0 | 41 655 | 0 |  |
| src/ui_draw.c | 37 336 | 36 104 | 203 | 1 029 |  |
| src/ui_input.c | 35 182 | 33 380 | 31 | 1 771 |  |
| src/ui_graph.c | 29 996 | 29 084 | 579 | 333 |  |
| src/plaits_wt8.h | 25 536 | 0 | 25 536 | 0 |  |
| src/main.c | 21 793 | 20 320 | 0 | 1 473 |  |
| src/ui_pages.c | 16 758 | 15 108 | 776 | 874 |  |
| build/gen/felucca_tables.h | 14 252 | 0 | 14 252 | 0 |  |
| src/editor.c | 13 666 | 13 648 | 3 | 15 |  |
| src/ui.c | 13 658 | 12 322 | 834 | 502 |  |
| src/fx.c | 13 067 | 12 764 | 303 | 0 | 13 027 |
| src/drum_voice.c | 10 453 | 8 836 | 1 617 | 0 |  |
| src/cset_data.h | 10 096 | 0 | 8 424 | 1 672 |  |
| src/plaits_tables.h | 9 262 | 0 | 9 262 | 0 |  |
| src/project.c | 9 249 | 9 158 | 13 | 78 | 9 227 |
| src/perform.c | 9 206 | 8 284 | 922 | 0 |  |
| src/params.c | 8 943 | 2 162 | 5 843 | 938 |  |
| build/gen/ui_icons.h | 8 819 | 0 | 8 819 | 0 | 8 265 |
| src/uac_fir.h | 7 680 | 0 | 7 680 | 0 |  |
| src/eng_analog.c | 7 394 | 6 704 | 584 | 106 |  |
| src/seq.c | 7 385 | 7 326 | 59 | 0 |  |
| src/phys_dsp.c | 6 358 | 6 268 | 90 | 0 |  |
| build/gen/ui_keycaps.h | 5 797 | 0 | 5 764 | 33 | 4 976 |
| src/eng_vdrum.c | 5 769 | 4 076 | 1 603 | 90 |  |
| src/j6phrase_data.h | 5 616 | 0 | 5 616 | 0 |  |
| src/eng_fm6.c | 5 567 | 4 538 | 770 | 259 |  |
| src/audio.c | 5 512 | 5 512 | 0 | 0 |  |
| src/usb.c | 5 125 | 4 436 | 659 | 30 |  |
| src/eng_grain.c | 4 915 | 3 994 | 864 | 57 |  |
| src/gfx.c | 4 844 | 4 806 | 38 | 0 |  |
| src/scene.c | 4 405 | 4 392 | 13 | 0 |  |
| src/eng_wtable.c | 4 160 | 3 650 | 420 | 90 |  |
| src/opstore.c | 3 790 | 3 782 | 8 | 0 |  |
| src/eng_part.c | 3 577 | 3 088 | 420 | 69 |  |
| src/voice.c | 3 347 | 3 342 | 5 | 0 |  |
| src/ui_layer.c | 3 341 | 2 288 | 696 | 357 |  |
| src/ui_cards.c | 3 255 | 1 212 | 1 590 | 453 |  |
| src/eng_drum.c | 3 226 | 2 570 | 560 | 96 |  |
| src/ui_menu.c | 3 216 | 1 454 | 498 | 1 264 |  |
| src/eng_lofi.c | 3 128 | 1 948 | 916 | 264 |  |
| src/menu_items.c | 3 067 | 1 902 | 614 | 551 |  |
| hal/fm1_flash.h | 3 062 | 3 062 | 0 | 0 |  |
| src/motion.c | 3 044 | 3 044 | 0 | 0 | 3 028 |
| src/eng_analog2.c | 3 038 | 2 344 | 556 | 138 |  |
| src/icons.c | 2 844 | 1 098 | 1 503 | 243 |  |
| src/eng_acid.c | 2 704 | 1 946 | 684 | 74 |  |
| src/fm4_convert.c | 2 664 | 2 120 | 500 | 44 |  |
| src/eng_noise.c | 2 555 | 1 782 | 696 | 77 |  |
| src/ui_help.c | 2 531 | 164 | 612 | 1 755 | 2 389 |
| src/j6phrase.c | 2 530 | 1 882 | 648 | 0 |  |
| src/eng_swarm.c | 2 524 | 2 018 | 420 | 86 |  |
| src/eng_wheel.c | 2 494 | 1 632 | 690 | 172 |  |
| src/midi_control.c | 2 339 | 2 294 | 45 | 0 |  |
| src/ui_events.c | 2 273 | 2 226 | 4 | 43 |  |
| src/eng_sample.c | 2 238 | 1 742 | 454 | 42 |  |
| src/eng_phys.c | 2 101 | 1 206 | 801 | 94 |  |
| src/fpu_probe.c | 2 098 | 2 058 | 40 | 0 | 2 106 |
| src/slicer.c | 2 053 | 2 014 | 39 | 0 |  |
| src/stmlib_tables.h | 2 048 | 0 | 2 048 | 0 |  |
| src/eng_harm.c | 1 987 | 1 490 | 420 | 77 |  |
| src/plaits_wt.c | 1 948 | 1 884 | 64 | 0 |  |
| src/fx1.c | 1 870 | 1 870 | 0 | 0 |  |
| src/fm6_core.c | 1 753 | 784 | 969 | 0 |  |
| src/upreset.c | 1 720 | 1 720 | 0 | 0 |  |
| src/mod.c | 1 610 | 1 594 | 16 | 0 |  |
| src/dyn.c | 1 522 | 1 510 | 12 | 0 |  |
| src/song_chain.c | 1 488 | 784 | 704 | 0 |  |
| src/ota.c | 1 483 | 1 372 | 49 | 62 |  |
| src/eq.c | 1 454 | 1 434 | 20 | 0 |  |
| hal/fm1_input.h | 1 312 | 1 174 | 138 | 0 |  |
| src/console.c | 1 286 | 788 | 116 | 382 |  |
| src/fxtrack.c | 1 192 | 1 102 | 90 | 0 |  |
| src/ui_name.c | 1 178 | 654 | 273 | 251 |  |
| src/eng_wshape.c | 1 174 | 664 | 420 | 90 |  |
| build/gen/felucca_fm6.h | 1 152 | 0 | 1 152 | 0 |  |
| src/ui_eq.c | 1 152 | 1 130 | 15 | 7 |  |
| src/ui_tools.c | 1 151 | 1 148 | 3 | 0 |  |
| src/storage.c | 1 130 | 1 066 | 64 | 0 |  |
| src/midi_out.c | 1 058 | 1 058 | 0 | 0 |  |
| src/phys_symp.c | 1 010 | 1 010 | 0 | 0 |  |
| hal/fm1_irq.h | 876 | 862 | 0 | 14 |  |
| src/ui_dyn.c | 872 | 868 | 0 | 4 |  |
| src/chord.c | 838 | 810 | 28 | 0 |  |
| ? | 812 | 0 | 812 | 0 | 804 |
| src/usbdisk.c | 772 | 650 | 24 | 98 |  |
| src/up_fm6.c | 762 | 762 | 0 | 0 |  |
| src/plaits_ws.c | 736 | 712 | 24 | 0 |  |
| src/settings_persist.c | 726 | 726 | 0 | 0 |  |
| src/midi_clock.c | 688 | 688 | 0 | 0 |  |
| src/key.c | 673 | 654 | 19 | 0 |  |
| src/fm6_vbank.c | 670 | 670 | 0 | 0 |  |
| src/panel.c | 647 | 370 | 145 | 132 |  |
| src/engines.c | 611 | 262 | 349 | 0 |  |
| src/plaits_voice.c | 574 | 574 | 0 | 0 |  |
| src/core.h | 558 | 542 | 16 | 0 |  |
| src/kitlane.c | 558 | 558 | 0 | 0 |  |
| src/midi_learn.c | 514 | 514 | 0 | 0 |  |
| src/ui_vdrum.c | 497 | 358 | 112 | 27 |  |
| src/newproj.c | 488 | 476 | 12 | 0 |  |
| src/cset.c | 460 | 456 | 4 | 0 |  |
| src/lcd.c | 432 | 412 | 20 | 0 |  |
| src/category.c | 395 | 94 | 138 | 163 |  |
| src/libc.c | 384 | 380 | 4 | 0 |  |
| hal/fm1_sys.h | 362 | 346 | 16 | 0 |  |
| hal/fm1_cpu1.h | 362 | 362 | 0 | 0 |  |
| src/click.c | 361 | 354 | 7 | 0 |  |
| src/vdisk.c | 336 | 336 | 0 | 0 |  |
| src/editor_backup.c | 309 | 296 | 13 | 0 |  |
| src/favorites.c | 301 | 292 | 9 | 0 |  |
| src/ui_fm6op.c | 301 | 254 | 38 | 9 |  |
| src/plaits_add.c | 300 | 292 | 8 | 0 |  |
| src/editor_learn.c | 248 | 248 | 0 | 0 |  |
| build/gen/ui_palettes.h | 226 | 0 | 180 | 46 |  |
| src/plaits_part.c | 216 | 216 | 0 | 0 |  |
| src/editor_preferences.c | 208 | 208 | 0 | 0 |  |
| src/msc.c | 118 | 82 | 36 | 0 |  |
| hal/fm1_adc.h | 96 | 96 | 0 | 0 |  |
| src/cpu2.c | 80 | 52 | 28 | 0 | 40 |
| src/aprof.c | 72 | 72 | 0 | 0 |  |
| src/editor_menu.c | 68 | 0 | 68 | 0 |  |
| src/dsp.c | 66 | 66 | 0 | 0 |  |
| src/editor_fm6.c | 64 | 64 | 0 | 0 |  |
| src/master.c | 60 | 56 | 4 | 0 |  |
| hal/fm1_led_anim.h | 59 | 0 | 59 | 0 |  |
| hal/fm1_lcd_hw.h | 48 | 48 | 0 | 0 |  |
| src/ota_hw.c | 32 | 32 | 0 | 0 |  |
| hal/fm1_time.h | 26 | 26 | 0 | 0 |  |
| src/storage_hw.c | 24 | 24 | 0 | 0 |  |
| src/felucca.c | 4 | 4 | 0 | 0 |  |

## The 40 largest symbols

| Bytes | Symbol | File | Kind |
| ---: | --- | --- | --- |
| 41 350 | `SMP_DATA` | build/gen/felucca_samples.h | samples |
| 26 764 | `ui_input` | src/ui_input.c | code |
| 25 152 | `pwt_steps` | src/plaits_wt8.h | tables |
| 15 962 | `ui_draw_page` | src/ui_draw.c | code |
| 14 194 | `draw_graph` | src/ui_graph.c | code |
| 13 844 | `fm1_main` | src/main.c | code |
| 13 030 | `AF_M_DATA` | build/gen/ui_fonts.h | fonts |
| 11 228 | `ed_handle` | src/editor.c | code |
| 10 410 | `AF_S_DATA` | build/gen/ui_fonts.h | fonts |
| 9 146 | `draw_column` | src/ui_draw.c | code |
| 7 680 | `UAC_FIR` | src/uac_fir.h | tables |
| 6 080 | `draw_columns` | src/ui_draw.c | code |
| 5 839 | `AF_L_DATA` | build/gen/ui_fonts.h | fonts |
| 5 768 | `fm1_timer5_irq` | src/main.c | code |
| 5 616 | `J6PH_EV` | src/j6phrase_data.h | tables |
| 5 332 | `fm1_alnk0_irq` | src/audio.c | code |
| 5 276 | `dv_setup` | src/drum_voice.c | code |
| 4 948 | `KC_DATA` | build/gen/ui_keycaps.h | keycaps |
| 4 800 | `CSET_NOTE` | src/cset_data.h | tables |
| 4 100 | `FM6_EXP2` | build/gen/felucca_tables.h | tables |
| 4 082 | `graph_pedal` | src/ui_graph.c | code |
| 3 745 | `AI12_DATA` | build/gen/ui_icons.h | icons |
| 3 584 | `edit_param` | src/ui_input.c | code |
| 3 490 | `wtb_model` | src/eng_wtable.c | code |
| 3 360 | `AF_M_G` | build/gen/ui_fonts.h | fonts |
| 3 360 | `AF_S_G` | build/gen/ui_fonts.h | fonts |
| 3 234 | `analog_loop` | src/eng_analog.c | code |
| 3 164 | `song_panel` | src/ui_pages.c | code |
| 2 668 | `perf_block` | src/perform.c | code |
| 2 596 | `mix_part` | src/fx.c | code |
| 2 580 | `proj_import` | src/project.c | code |
| 2 564 | `lut_sine` | src/plaits_tables.h | tables |
| 2 409 | `AF_X_DATA` | build/gen/ui_fonts.h | fonts |
| 2 400 | `CSET_NAME` | src/cset_data.h | tables |
| 2 308 | `AI16_DATA` | build/gen/ui_icons.h | icons |
| 2 300 | `TP` | src/params.c | strings (name tables) |
| 2 290 | `grain_render` | src/eng_grain.c | code |
| 2 240 | `msc_service` | src/usb.c | code |
| 2 096 | `graph_fm6` | src/ui_graph.c | code |
| 2 064 | `lut_fold` | src/plaits_tables.h | tables |

## What nothing reaches

- **The compiler's view** (the unity build with `-Wunused-function -Wunused-const-variable -Wunused-variable`,
  which build.py silences): 19 unused static functions, 0 unused const tables. The 19 cost nothing: clang's global
  dead code elimination drops an unreferenced static before the object is written (the linker has no `--gc-sections`
  for the app and needs none). 9 are entry points of the host tests or of a build option, kept: `eq_power_on`,
  `dyn_power_on`, `key_defaults`, `key_is_default`, `arp_tick`, `click_beat_now`, `up_rename` (the host tests call
  them), `track_lfo_tick` (FELUCCA_CPU2=0's block), `fm_loop` (FELUCCA_FM4's chart). The other 10 were named by
  nothing in any build (target, every option, host tests, the browser emulator) and are gone since the audio plan's
  Phase 3.1, the image byte for byte the same: `leds_step`, `panel_alert`, `cv_blit_from`, and in hal/ `fl_verify_xip`,
  `fm1_wdt_stop`, `fm1_irq_mask`, `fm1_guard_unlock_top`, `fm1_cpu1_bar_build`, `fm1_input_scan` (and `fm1__wait`,
  which only it called), `fm1_led_key`.
- **The linker's view** (`tools/flash_audit.py`: from `_start`, the vectors and core 1's entry through every `call`,
  every address an instruction loads and every pointer word inside a const object): 3 of 1 763 sized symbols are
  not reached, 500 B, and all three are reached in ways the scan does not follow: `fl_status_ram` (.ram_text, called
  through a register by `fl_far`), `fm1_cpu1_main` (core 1's entry, handed over in a register), `pedal_knob_val.CL`
  (12 B, addressed relative to a neighbour). So no function and no table in the image is dead at the link level:
  what the image holds is what something names.
- **Features compiled in without a flag**: none of the optional parts is in the image against its flag. `fm4_convert.c`
  is not DIGITAL's DSP (that is `eng_digital.c`, built only with FELUCCA_FM4=1): it is the live converter of DIGITAL
  sounds in old projects, user presets, backups and the editor protocol to FM6 (engine 1 is reserved in every store), so
  it is a feature, 2 664 B (see the decisions). FELUCCA_DISK (MENU > USB DISK) has a flag in felucca.c but build.py
  does not pass it from the environment (a note, not a cost).
- **tests/hostsim.c's TRACKS and the engine switch test** name DIGITAL (engine 1, converted to FM6), PHASE (2) and
  the retired engines by number through `eng_live`: host-only code, 0 B of the image. Nothing to free.
- **Duplicated bytes** (`tools/flash_audit.py`'s companion check in this audit, byte for byte over the image): const
  objects with the same bytes under two names 42 B (the FPU probe's inputs twice, N_ONOFF twice, two fonts' extra
  code lists), functions with the same bytes 94 B (`osc_sine` / `sine_i`, `as_mix` / `fnv`, the IRQ save / restore
  wrappers three times), string literals with the same content under two names 0 (LLVM merges them), literals that
  are the tail of a longer one 1 654 B (a linker tail merge would need SHF_MERGE sections; this target puts every
  literal in .text, and `ld -O1` changes nothing: measured).
- **Cells nothing draws**: 10 of the 123 icon names appear in no source file (ICON_TAPE, ICON_MOUTH, ICON_TRIO,
  ICON_X_USB, ICON_X_HPF, ICON_X_REVERSE, ICON_X_TSTOP, ICON_X_FREEZE; ICON_X_OCT_UP / _DN had no cell already):
  506 B of cells plus their OFF / INK entries. 5 of the 29 keycap pills (ARP, HOLD, ON, OFF, ENV) are named by no
  `KC_*` and by no `[LABEL]` in a hint (gfx.c cv_free_hint finds a pill by its label): 781 B of pill data + 40 B of
  table. 3 of 54 help entries name pages that no longer exist (VOICE 3, FX TRACKS 2, TOOLS): 24 B + 3 strings.

## What was freed (this commit): 579 252 -> 577 620 B, 1 632 B

Every item is a build-proven no-op: the symbol was in the image before and is gone after, tests/golden.txt and
union_golden.txt unchanged, every screen the same (the cells and pills removed were drawn by nothing).

| Item | Bytes | Where |
| ---: | --- | --- |
| 5 keycap pills nothing names: ARP, HOLD, ON, OFF, ENV | 821 | tools/gen_aa_keycaps.py LABELS (KC_DATA 4 948 -> 4 167, KC 232 -> 192) |
| 10 icon cells nothing draws (12 / 16 / 24 px) | 554 | tools/gen_aa_icons.py NOT_DRAWN, SMALL_EXTRA, BIG_DEFAULT, HUGE_DEFAULT (AI12 -261, AI16 -156, AI24 -87, the OFF / INK tables -50) |
| 3 help entries of pages that no longer exist | ~140 | ui_help.c HELP_PAGE (24 B of entries + 118 B of strings) |
| `osc_sine` = `sine_i` (both outlined, 40 B each) | 40 | dsp.c: a macro |
| `as_mix` = ui.c's `fnv` (the same FNV-1a, 22 B each) | 22 | project.c: a macro |
| the FPU probe's inputs once (fpu_probe.c and cpu2.c each held IN[6], IV[1]) | 20 | fpu_probe.c FPB_IN / FPB_IV; fpb_check +12, its callers -16 |
| `motion_guard` / `motion_unguard` = the HAL's pair (a third outlined copy) | 16 | motion.c: macros |
| N_ONOFF once (eng_sample.c's N_ONOFF_E and params.c's) | 8 | eng_sample.c defines it, params.c uses it |
| alignment | ~10 | |

Not freed, though found: the two fonts' identical 10-byte extra-code lists (AF_S_EX, AF_M_EX: the generator writes one
per font); the 19 unused functions (0 B; 10 of them removed at the source level since, see above).

RAM .data+.bss 43 744 B and the pool 389 964 B are unchanged. `fm1_alnk0_irq` and every budget line of
tests/target_budget.txt unchanged (no OVER); `.ram_text: 916 insns, no calls`; tools/reg_lint.py 0 findings.

## What could be freed with a decision (numbers only, nothing changed)

Measured by a build with the option off where one exists (image delta), else from the by-file table (the files that
belong to the feature; the branches in shared files come on top).

| Option | Bytes | What goes |
| --- | ---: | --- |
| FELUCCA_UAC=0: no USB audio to the host | 9 976 | usb.c's UAC descriptors, the ring, the 48 kHz resampler and its UAC_FIR (7 680 B); RAM -2 608 |
| FELUCCA_UAC_48K=0: USB audio at 44.1 kHz only | ~8 000 | UAC_FIR 7 680 B and the resampler, the 48 kHz alternate setting (an estimate from the table, not a build) |
| FELUCCA_CDC=0: no USB serial console | 6 792 | console.c (1 286 B of it), usb.c's CDC endpoints and descriptors, `prof` / `status` / `fpu`; RAM -2 816 |
| FELUCCA_ICONS=0: no parameter icons on the cards | 2 772 | icons.c's maps and the atlas's parameter cells (the UI's own icons stay) |
| FELUCCA_UART=0: no TRS MIDI IN | 1 560 | midi_uart.c; RAM -144 |
| The sample sets (SAMPLE's five factory sets) | 41 655 | SMP_DATA 41 350 B, zones, sets, presets: the largest single item; one set less ~8 KB |
| WTABLE's wavetables | 25 536 | plaits_wt8.h pwt_steps (8-bit, already halved from Plaits' 16-bit); the engine's code 4 160 more |
| The fonts' lowercase glyphs (S, M, X; L has none) | 6 860 | AF_S 2 647, AF_M 3 517, AF_X 696: gfx.c folds to capitals in a font without them; 11 literals draw lowercase today (the splash's names, units) |
| The fonts' kerning pairs | 6 549 | AF_S 2 757, AF_M 2 976, AF_X 429, AF_L 387: every screen with a kerned pair moves |
| The fonts' punctuation (S, M, X) | 6 450 | AF_S 2 529, AF_M 3 272, AF_X 649: a UI without some of ASCII 33..47, 58..64, 91..96, 123..126 |
| SCL > CSET (the J-6 chord sets) | 10 556 | CSET_NOTE 4 800, CSET_NAME 2 400, CSET_QUAL 860, cset.c 460, plus the page |
| ARP > J-6 (the phrases) | 8 146 | J6PH_EV 5 616, j6phrase.c 2 530 |
| The web editor protocol | 14 563 | editor.c 13 666 and its parts: the only way to upload a sample or back up a unit |
| INFO's FPU probe and the console's `fpu` | 2 098 | fpu_probe.c; core 1's self-check keeps 100 B of it |
| DIGITAL's conversion (old DIGITAL sounds load as FM6) | 2 664 | fm4_convert.c: ENG_FM4_GONE 420, DIGITAL_PRESETS, FM4_ALG, the converter; plus its call sites in ui.c, project.c, upreset.c, settings_persist.c, editor.c. Without it engine 1 needs a stand-in and old projects lose those tracks |
| HELP's hints | 2 531 | ui_help.c: 51 entries and their text |
| MENU > USB DISK | 1 226 | usbdisk.c, msc.c, vdisk.c (no build flag reaches it today) |
| Any one engine | 2 000 .. 7 000 | code + descriptor 420 + presets; e.g. ANALOG2 3 038, ACID 2 704, WHEEL 2 494, SWARM 2 524, HRMNC ~1 000 + the Plaits tables shared with the others |
| The 16 px icon set | 2 152 | the header, footer and dialog icons at 12 px instead |

Not on the list: `-Oz` is already on for the 994 main-loop functions (tools/size_fns.py); `ld -O1` and `--gc-sections`
change nothing (measured, and the reachability above says why); shrinking a table's precision (the audio plan rules it
out).

## How to repeat

```sh
./build.sh
python3 tools/flash_audit.py                 # by file, by kind, the largest, what nothing reaches
FELUCCA_UAC=0 ./build.sh                     # an option's cost: the image line
```
