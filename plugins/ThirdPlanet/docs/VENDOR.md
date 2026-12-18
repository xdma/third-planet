# Vendored code: NACHTFAHRT

Third Planet's sound engine is NACHTFAHRT's, by Cranky Man, taken without changes wherever possible.

- Upstream: <https://github.com/FartyPants/fm1-nachtfahrt>
- Pin: `f2de0d6f884d02ef29be58c010056224ef5dd98d` (2026-11-15)
- Licence: GPL-3.0-only (see `src/nachtfahrt/LICENSE` and `src/nachtfahrt/LICENSING.md` for every
  origin and licence inside the engine). Because Third Planet links this code, Third Planet is
  GPL-3.0-only as well.

## Files

`src/nachtfahrt/` mirrors upstream's `firmware/src/` layout at the pin:
- the engine in `dsp/`, from `firmware/src/dsp/`;
- the app in `app/` (`ui.c`, `project.c`, `app.h`, `plat.h`), from `firmware/src/app/`;
- `gfx.c`.

Every file was verified byte-identical against the upstream git blob hash when it was copied. The
tables below list the files before the patches.

| App file | Role |
| --- | --- |
| `app/ui.c` | the FM-1's whole behaviour (and its screen) |
| `app/project.c` | the saved project, the pieces' slots |
| `app/app.h`, `app/plat.h` | the app's types and its platform interface |
| `gfx.c` | the screen's drawing helpers (Felucca's) |

Added by Third Planet:
- `src/felucca_font.h` stands in for upstream's generated font (`tools/gen_font.py` needs Pillow and the
  TTFs). It has the same five fonts and the same struct, with every glyph blank. The MPC never shows
  the FM-1's screen.
- `src/app_unit.cpp` replaces the screen reader (`announce.c`) with stubs: no reader is attached, as on
  an FM-1 without one.

| File | Role |
| --- | --- |
| `amb.c` | the engine. It `#include`s `seq.c`, `fm.c`, `rainloop.c` and `pianosamp.c`, so it is one translation unit |
| `amb.h` | the engine API (`en_*`) |
| `seq.c`, `seq.h` | the sequences' patterns |
| `fm.c` | the FM voices |
| `fastmath.h` | the approximations the engine uses |
| `rainloop.c` | the Stereo Rain recording (SEA5-coded) |
| `pianosamp.c` | three piano notes (VCSL, CC0; SEA5-coded) |
| `LICENSE`, `LICENSING.md` | upstream's licence and origins table |

`tests/upstream/` holds reference copies that are never built into the plugin: `host/en_render.c`,
`host/amb_host.c` and `host/build_host.sh` (used by the null test), the app layer
`firmware/src/app/{ui.c,project.c,main_fm1.c,app.h,plat.h}` (the source of the behaviour port), and
`docs/MANUAL.md`.

Upstream builds the engine with `-O2 -ffp-contract=off -std=c99 -DEN_HOST`.

## Patches

The engine is compiled through `src/engine_unit.cpp`. Every change made to a file in
`src/nachtfahrt/` is listed here, with its reason.

1. `amb.c`: `fx_swm` was a C tentative definition at line 1578 (`static float fx_swm;`) that was
   defined again at line 5450 (`fx_swm = 1.0f`). C++ rejects the redefinition. The initialiser moved
   to line 1578 (`static float fx_swm = 1.0f;`) and the second definition was dropped. The behaviour
   is identical: the variable is one zero-cost static that starts at 1.0f either way.

2. `app/ui.c`, at the knob row's brightness arc (about line 2616): `&(int){0}, &(float){0.0f}` are C
   compound literals, which C++ does not have. Two named locals (`bo_i`, `bo_f`) take their place.
   This is drawing code only.
3. `app/ui.c`: `sp_buf` and `sp_n` were C tentative definitions at line 249 and were defined again at
   about line 2729. The second pair was dropped.

With patches 1 to 3 the behaviour is unchanged: `tests/app_null.sh` builds upstream's host simulator from the
unpatched `ui.c` (kept in `tests/upstream/orig/ui.c`) and compares the two byte for byte.

4. `amb.c`, for MIDI out per layer (1.1): **the first patch that changes behaviour, and only when a layer's out
   is MIDI.** A layer whose notes go out as MIDI only must not sound itself, while its notes, its timing and
   everything the engine decides stay as they are. A mute would not do: a muted layer sends no notes (`dr_heard`,
   `ld_audible`, the sequences' own test), as on the FM-1. So each note layer has a gain of its own, 1 by default:
   - line 635, a new variable before `midi()`:
     `float tp_layer_gain[4] = {1.0f, 1.0f, 1.0f, 1.0f};` (Drone, Sequence, Lead, Sequence 2);
   - line 5629, `render_plucks`: `g0 = seq_vol * 1.2f * tp_layer_gain[1], g1 = seq2_vol * 1.2f * tp_layer_gain[3]`
     (was `g0 = seq_vol * 1.2f, g1 = seq2_vol * 1.2f`);
   - line 5904, `render_drone`: `g = (mutes & EN_M_CHORD ? 0.0f : chord_vol * 0.072f) * tp_layer_gain[0]`
     (was `g = mutes & EN_M_CHORD ? 0.0f : chord_vol * 0.072f`);
   - line 6062, `render_lead`: `g = lead_vol * 0.45f * tp_layer_gain[2]` (was `g = lead_vol * 0.45f`).

   Each `g` is the level every voice of the layer is multiplied by before it is added to the mix and to its reverb
   and echo sends (the Drone's Choir and ensemble, the Pluck strings and the Lead's piano notes included), so at 0
   the layer adds nothing anywhere. Nothing the engine decides reads `g`: the notes, the random draws, the
   envelopes and the layers' activity meters are the same at any gain. One readout does follow it: the piano
   Lead's level meter (`pn_pk`, shown as `en_bass_level`), which only the FM-1's own screen uses.

   At 1.0f the output is bit-exact: `x * 1.0f == x` for every float, and the build has no fast-math. The
   plugin writes 1.0f for a layer on Sound or Both and fades to 0.0f over 16 blocks for a layer on MIDI
   (`ThirdPlanet.cpp` `render()`). The variable is the engine's, so a power-on puts it back to 1.
   Proof at 1.0f: `tests/link_null.sh` compares the plugin's audio with the link baseline's (`d31f2a8`, the
   unpatched `amb.c`) byte for byte; and the ten pieces of `tests/null_test.sh`, rendered for 60 s from the
   unpatched `amb.c` (`git show 15a4109:plugins/ThirdPlanet/src/nachtfahrt/dsp/amb.c`) and from the patched one,
   are the same bytes (checked on 2026-12-18). `null_test.sh` and `app_null.sh` themselves build both of their
   sides from the patched file, so they show that the C++ build equals the C build, not that the patch is neutral.

Every variable in these files is placed in Third Planet's own sections (`TP_SECTIONS_BEGIN` in
`engine_unit.cpp` and `app_unit.cpp`, see `src/power.h`). That way a boot restores the power-on state.
This needs no change to the files.

With patch 1 the whole engine compiles as C++17 (`clang++ -Wall`: no errors, no warnings)
for native, arm32 and arm64.

C/C++ differences we checked:
- **Math overloads.** The engine calls no libm function: `<math.h>` is never included, and every
  `sin`, `exp`, `tan` and so on is upstream's own `fm_*` from `fastmath.h`. C++'s float overloads
  therefore cannot change any result.
- **Fused multiply-add.** `#pragma clang fp contract(off)` in `engine_unit.cpp` reproduces upstream's
  `-ffp-contract=off`.

`en_midi_out`, the engine's MIDI out (the FM-1's USB MIDI), is defined in `engine_unit.cpp`, outside the vendored
files: it passes the notes of the layers whose out is MIDI or Both to `src/midi_out.h` and drops the rest. The
engine's own "MIDI out" switch (`P_MIDI`) is on by default and is saved with the project, as on the FM-1; Third
Planet has no control for it and only makes sure it is on while a layer's out is MIDI or Both.

## EN_HOST audit

`engine_unit.cpp` defines `EN_HOST`, as upstream's host simulator and browser emulator builds do. All
27 `#ifdef EN_HOST` blocks in `amb.c` and `fm.c` were read:
- **Test readouts.** Most only add test counters and probes: `en_ks_struck`, `en_lead_*`,
  `en_ch_work`, and the `*_ok` state checks.
- **Pool placement.** `EN_POOL` loses the device's `.pool` RAM section.
- **Test hooks with neutral defaults.**
  - `shm_k *= en_shm_ret`, where `en_shm_ret` is 1.0f. Multiplying by 1.0f is exact.
  - `WN_PD` and `WN_PW` come from `en_wn_part`, which starts at 0, so both are 1.0f.

None of them changes the sound. `en_lead_motif` and `en_par_get` exist only under `EN_HOST`, and
Third Planet uses them to restore state.

## Updating

Move the pin and copy the same files again (and `firmware/src/app/ui.c` unpatched into `tests/upstream/orig/`). Check their blob hashes with
`gh api repos/FartyPants/fm1-nachtfahrt/git/trees/<sha>?recursive=1` against `git hash-object`.
Re-apply the patches above, then rerun `tests/null_test.sh`, `tests/app_null.sh`, `tests/link_null.sh` and
`tests/all.sh`.
