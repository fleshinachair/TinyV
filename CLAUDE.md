# TinyV - working notes for Claude

Native C++17 virtual analog synth (8 voices, 3 PolyBLEP oscillators, ZDF multimode filter, arp, 6-stage FX) for the
Ableton Move via Schwung, with the DSP kept portable for a future closed-source VST3/CLAP build.

## Commands
- `scripts/test.sh` - source audits + every test binary under `-std=c++17 -Wall -Wextra -Werror -pedantic -Wshadow`.
  Must stay green. `SANITIZE=1` adds UBSan. Runs `node tests/test_ui.js` when that file exists.
- `scripts/build.sh` - cross-compiles `dist/tinyv/dsp.so` (zig c++ -target aarch64-linux-gnu.2.28 here), audits its
  imports (`scripts/check_symbols.py`), generates module.json, packages `TinyV.tar.gz` (exits 3 if the UI files are missing).
- `build/tinyv_render` (built by test.sh): headless renderer, `--patch f.syx|.mid|.fxp|.json [--index N]` or
  `--factory N`, `--set key=value` (plain units / enum names), `--note C4 | --chord | --seq "C4@0:0.5,..."`,
  48 kHz 24-bit by default; prints a JSON stats line and exits 1 if processBlock allocated.
- `python -I calibration/calibrate.py plan|measure|fit|selftest` - black-box calibration (see "Calibration" below).
  `CALIBRATE=1 scripts/test.sh` runs the full self-test (~30 s); the default run does a quick subset.
- Compiler here is `zig c++` (zig 0.17). No gcc, make, ninja or MSVC toolset on this machine, so `CMakeLists.txt` and
  `cmake/aarch64-linux-gnu.cmake` are written for other machines and are NOT exercised locally. Python: `python` (3.10), use `python -I`.
- This directory is not a git repository yet.

## Layout
- `dsp/` portable engine. `TinyVParams.h` = the single parameter table (ids, keys, ranges, enum options); everything
  else (host metadata, JSON, UI) is generated from it. `TinyVEngine` is the ONLY interface wrappers may use:
  setParameter/getParameter (normalized), setParameterValue/getParameterValue (plain), noteOn/noteOff/controlChange/
  pitchBend, processBlock, loadPatch/storePatch.
- `presets/` `VStationImporter` (K-Station/V-Station SysEx, MIDI files, FXP/FXB), `PatchJson` (patch/bank JSON),
  `FactoryPresets` (32 original programs; `volume` per program is a level trim calibrated by `tests/test_presets.cpp`).
- `move/` Schwung wrapper: `schwung_plugin.cpp` (API v2, static instance pool, import protocol), `MoveMeta.cpp`
  (14 encoder pages, chain_params / ui_hierarchy / module.json), `BankScan.cpp` (the only file I/O; runs from
  create_instance on Schwung's loader thread), `schwung_api.h` (ABI, checked against TinyK/schwung/src/host/plugin_api_v1.h).
- `tests/` test_engine (WAV demo, allocations, denormals, CPU), test_presets, test_move (fake host).

## Rules that matter
- Licence: GPL-3.0-only (`LICENSE`, packaged by build.sh - it refuses to package without it). Every source file starts
  with `Copyright (c) 2026 Mathew Taylor - Licensed under GPL-3.0-only` + `SPDX-License-Identifier: GPL-3.0-only`
  (`//`, `#` or `<!-- -->`); add them to new files. The author keeps the right to ship dsp/ under other terms
  (future VST3/CLAP), so dsp/ and presets/ stay 100 % original - no third-party code of any licence - and external
  PRs need the relicensing agreement in CONTRIBUTING.md.
- `dsp/` and `presets/`: no OS/framework headers, no heap (no new/malloc/std::vector/std::string), no GPL code, no I/O.
  `scripts/test.sh` greps for this. The importer and JSON code are allocation-free too, because on the Move the import
  runs inside `set_param`, which is the SPI audio callback (Schwung has no control thread; see TinyK/schwung/docs/REALTIME_SAFETY.md).
- Schwung entry points `set_param`/`get_param`/`on_midi`/`render_block` run on the audio callback: no allocation, locks,
  file I/O or logging there. Only `create_instance`/`destroy_instance` run on the loader thread.
- dsp.so must import nothing beyond libc/libm (check_symbols.py forbids allocators, pthread, C++ runtime, raw syscalls).
- K-Station SysEx facts come from the K-Station manual appendix (Program Data Block, A-6..A-10): header
  `F0 00 20 29 01 41 ch type ctrl ver inc bank prog`, 128-byte block sent as 256 nibbles (270 bytes total), no name field.
  Units the manual does not give (time curves, sync tables, bend units) are proportional approximations - say so;
  FXP/FXB chunk layouts are undocumented (embedded SysEx is exact, everything else is flagged `heuristic`).
  The V-Station manual ("Import / Export", Focusrite english97.pdf) confirms the V-Station's own import/export IS this
  K-Station SysEx, as `.syx` or as SysEx inside a `.mid` file; it cannot take a K-Station global dump.
- Clean-room: TinyV is an original implementation of the spec. Nothing is derived from the V-Station DLL
  (no disassembly, no extracted tables or assets) - keep it that way, and keep Novation logos/panel art out of the UI.
- Factory presets must stay within the audit window; after changing DSP gain or a preset, rerun `scripts/test.sh`.
  Nobody has auditioned them by ear yet - do not claim they sound good, only that they measure as intended.
- File-writing gotchas: Write/Edit can emit CRLF - run `sed -i 's/\r$//'` on shell scripts. Escape-heavy regexes in
  shell scripts: edit them with the Edit tool, not through Python/sed heredocs (backslashes get mangled).

## Remote UI contract (move/ui/index.html -> packaged as web_ui.html)
- Schwung's manager loads `<module>/web_ui.html` in a sandboxed iframe on `http://move.local:7700/remote-ui`.
  Include `<script src="/static/schwung-remote-api.js"></script>`; API: `schwungRemote.onParamChange(cb)`,
  `getParam(key)` (local cache only), `setParam(key, value)`, `getChainParams()`, `getHierarchy()`, `component`.
  Reference: TinyK/schwung/docs/MODULES.md "Remote UI Custom HTML" and schwung-manager/static/schwung-remote-api.js.
- Keys are component-prefixed: `const comp = schwungRemote.component || "synth"; key = comp + ":cutoff"`.
  Values are strings in plain units; enums are 0-based option indices. Ranges/options: `getChainParams()`.
- Live values pushed by the host every 500 ms (declared via `viz.extra_keys` on `volume`): `voices` (decimal bit mask
  of the 8 voices), `preset_name` ("<n> <name>"), `import_status` (JSON `{"rev","ok","count","bank","message"}`),
  `bank_names` (JSON `{"bank":b,"names":[...]}`).
- Program change: `setParam(comp+":preset", n)`; bank: `comp+":bank"` (0 Factory, 1 Imported).
- File import (drag and drop .syx/.mid/.fxb/.fxp/.json): base64 the file, cut into chunks of <= 48 KB, send each as
  `setParam(comp+":import", seq + "/" + total + "/" + fileName + "|" + b64chunk)` padded with trailing spaces to at
  least 256 characters (values under 256 bytes take a different host path and can overtake larger ones), in order.
  Watch `import_status.rev` for the result. Max file size 512 KB.

## Calibration (black-box only)
- `calibration/tests.json` = manifest: per test the reference file(s), identical MIDI, the reference-side setup text and
  the equivalent TinyV `--set` values (`base` applies to all). Sweep tests: one ref per knob value v (0-127); `fit`
  finds the TinyV parameter value matching each (grid + Illinois regula falsi until |feature error| <= tol), writes
  `calibration/out/fit.json` + `CalibrationMaps.inc` (128-entry knob maps). Points marked `out_of_range` mean TinyV
  cannot reach the reference at any setting: change the DSP constant (filter Q law, drive gain, env range, FX
  constants), rerun test.sh, refit. Spectrum tests report tilt / centroid / harmonics + multi-resolution LSD.
- `selftest` renders synthetic refs from TinyV with a hidden knob map and checks the fit recovers it (all 15 sweep
  analysers + spectra + a tri-vs-saw negative control pass). Known measurement limit: TinyV's chorus taps are
  symmetric, so its output pattern repeats twice per LFO cycle and `mod_rate_hz` reads 2x the LFO rate for chorus
  (phaser reads the true rate); compare chorus rates with that in mind.
- `calibration/ref/`, `calibration/out/` and any wav/syx/fxb/fxp/mid under calibration/ are git-ignored. No reference
  files exist yet - the actual tuning loop has NOT been run. Fitted maps are meant for VStationImporter's knob
  mappings after review; nothing generated is wired in automatically.

## Remaining work (phase 4)
1. `move/ui/index.html`: single-file responsive remote UI. Direction from the user: follow the V-Station plug-in's
   functional LAYOUT, restyled as polished brushed metal, modern and slick. Do NOT copy Novation/V-Station logos,
   wordmarks, the large "V" graphic or exact panel art (clean-room rule; open-source catalog). Layout to follow:
   - Top panel, left: three oscillator rows (Osc 1/2/3): octave LED selector (-1/0/+1/+2 -> TinyV oct -2..+2),
     semi, detune knobs, wave LED selector, PWM knob with source LEDs (pos/LFO2/env), mod-env and LFO1 depth knobs.
   - Centre column "Mixer": Osc 1, Ring 1x2, Osc 2, Noise, Osc 3 level knobs (solo buttons optional).
   - Right: Filter (12/24 dB LEDs, LP/BP/HP, freq, res, drive, keytrack, mod env, LFO2), Mod Env ADSR knobs,
     Amp Env ADSR as vertical sliders, LFO 1 and LFO 2 (wave LEDs, speed, delay, sync).
   - Bottom dark bar: program up/down buttons, backlit LCD (program number + name, last touched param + value,
     8 voice LEDs), volume knob, Arpeggiator (pattern, octaves, on/off), Portamento (time, on/off), Effects
     selector list (distortion/eq/chorus-phaser/delay/reverb/pan with LEDs) whose context knobs change per effect,
     voices meter, MIDI LED; page tabs Main / Extra (unison, voice mode, drift, bend, velocity, wheel routes).
   - Drag-and-drop loader on the LCD/toolbar using the import protocol above; local mock outside Schwung.
2. `move/ui.js`: on-device OLED UI for standalone loads (chain slots render from ui_hierarchy). Host globals as in
   TinyPro5 src/ui.js (clear_screen, print, fill_rect, host_module_get_param/set_param, init/tick/onMidiMessageInternal).
3. `tests/test_ui.js` (node smoke test), `README.md` polish, then `scripts/build.sh` -> TinyV.tar.gz.

## Device (Move)
- `ssh ableton@move.local`. Module dir: `/data/UserData/schwung/modules/sound_generators/tinyv/`.
  Deploy: pipe TinyV.tar.gz into `tar -C .../sound_generators -xzf -`, `chmod 755 dsp.so`, compare sha256.
- `/data/UserData/schwung/restart-move.sh` interrupts the user's session - only when asked.
- Not yet run on hardware: CPU on the Cortex-A72 is unmeasured (host: ~75-115 us per 128-frame block worst case).
