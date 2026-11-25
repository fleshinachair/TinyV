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
  of the 8 voices), `preset_name` ("<n> <name>"), `import_status` (JSON `{"rev","ok","count","message"}`),
  `bank_names` (JSON `{"bank":b,"names":[...]}`).
- Program change: `setParam(comp+":preset", n)`; bank: `comp+":bank"` (0 Factory, 1..8 user banks, in the order of
  `bank_names.banks`). The host pushes `bank_names` as `{"bank":b,"banks":[{"name","count"},...],"names":[...]}`.
- Bank and program commands (small values; each carries a nonce after `|` so repeats are never deduplicated):
  `bank_new "<name>|<x>"` (creates and selects), `bank_rename "<b>|<name>"`, `bank_delete "<b>|<x>"`,
  `program_delete "<n>|<x>"`, `program_rename "<n>|<name>"`, `program_copy "<n>|<dest bank>"` (n and the source bank are
  the current selection; Factory programs may be copied). Answers arrive as `import_status` (`{"rev","ok","count","message"}`).
  User-bank edits are memory only (no file I/O off the loader thread) until saved: the page reads a bank back with
  `bank_export "<b>|<from>|<x>"` (16 programs per chunk, answer in `export_data`, a second extra-keys declaration on
  bend_range), builds a `tinyv-bank` .json and POSTs it to the manager's `/files/upload` (X-CSRF-Token from the csrf_token
  cookie) into `/data/UserData/schwung/tinyv_banks/`. `program_store "<b>|<name>"` / `program_update` save the current sound.
  The module scans `banks/` then that folder at load (one bank per file; a later file with the same bank name replaces). The iframe sandbox has no `allow-modals`, so confirm()/prompt() do nothing:
  destructive buttons arm on the first click instead.
- File import (drag and drop .syx/.mid/.fxb/.fxp/.json): base64 the file, cut into chunks of <= 48 KB, send each as
  `setParam(comp+":import", seq + "/" + total + "/" + target + "/" + fileName + "|" + b64chunk)` (target 0 = a new bank named
  after the file, k = append to user bank k) padded with trailing spaces to at least 256 characters (values under 256 bytes
  take a different host path and can overtake larger ones), in order. Watch `import_status.rev` for the result.
  Max file size 512 KB.
- Layout: the manager sizes this iframe to the page height (schwung-remote-api.js reports it). Layout switches
  (`#app.compact` / `.narrow`, set by `layoutMode()` with a dead band) must never be hard `@media` breakpoints whose two
  layouts differ in height, or the host scrollbar and the width can chase each other and the page flickers. The manager
  already provides a "Pop out" button in the slot header; the sandbox blocks `window.open`, so the page has none of its own.

## Calibration
- Black-box sound-matching tooling is kept outside this repository (the user's private notes and auto-memory say
  where). Do not add calibration scripts, manifests, reference-engine notes or results to this repo, and keep this
  repo's scripts free of hooks into that tooling. `tools/tinyv_render` stays here; it is also a general test renderer.
  `presets/KStationMaps.h` (importer knob maps) is generated data from that tooling: regenerate, don't hand-edit.
- Engine constants changed as a result of calibration are ordinary DSP changes: make them here, rerun test.sh.

## UI work (done)
`move/ui/index.html` (remote UI), `move/ui.js` (OLED UI) and `tests/test_ui.js` exist. The remote UI follows the V-Station
plug-in's functional layout in polished brushed metal; keep Novation/V-Station logos, wordmarks, the large "V" graphic and
exact panel art out (clean-room rule; open-source catalog). The parameter and page tables inside both files are generated:
run `node tools/ui_meta.js` after a parameter change (test_ui.js fails when they are stale).

## Device (Move)
- `ssh ableton@move.local`. Module dir: `/data/UserData/schwung/modules/sound_generators/tinyv/`.
  Deploy: pipe TinyV.tar.gz into `tar -C .../sound_generators -xzf -`, `chmod 755 dsp.so`, compare sha256.
- `/data/UserData/schwung/restart-move.sh` interrupts the user's session - only when asked.
- Not yet run on hardware: CPU on the Cortex-A72 is unmeasured (host: ~75-115 us per 128-frame block worst case).
