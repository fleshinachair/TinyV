# TinyV

An 8-voice virtual analog synthesizer in portable C++17, built as a native module for the Ableton Move (via Schwung).
The DSP core has no framework, OS or GPL dependencies so it can later be wrapped as a VST3/CLAP plug-in.

## Sound engine
- **Voices:** 8-voice polyphony, Mono and Legato modes, up to 8-voice unison with continuous detune and stereo spread,
  exponential or linear portamento with auto-glide, per-oscillator VCO drift.
- **Oscillators (3):** band-limited (polyBLEP/polyBLAMP) sine, triangle, saw and variable-width pulse with LFO / envelope
  PWM; octave -2..+2, semitone -12..+12, detune +-50 cents.
- **Cross-mod & mixer:** Osc 1 -> 2 hard sync (band-limited), Osc 2 -> 3 FM, ring modulator (Osc 1 x Osc 2),
  white/pink noise, individual levels.
- **Filter:** soft-clipping pre-filter drive into a zero-delay-feedback state-variable filter: LP / BP / HP, 12 or
  24 dB/oct, self-oscillating resonance, key tracking, velocity, bipolar envelope and LFO 2 depth.
- **Modulation:** 2 exponential ADSR envelopes (amp + filter/pitch, single/multi trigger), 2 LFOs (sine, triangle, saw,
  square, S&H) with free rate or host-tempo sync, key sync and delayed fade-in. Mod wheel vibrato / cutoff, pitch bend.
- **Arpeggiator:** host-tempo synced; Up, Down, Up/Down, Random, Played, Chord; 1-4 octaves; gate length (100 % ties).
- **FX chain:** distortion (soft/hard + tone) -> 2-band shelving EQ -> BBD-style chorus or 6-stage phaser -> tempo-synced
  stereo / ping-pong delay with damping -> 8-line FDN reverb -> pan / auto-pan.
- **32 original factory programs:** leads, supersaw pads, hoover-style basses, acid lines, plucks and arps, level-matched.

## Banks and the user interfaces
There are two banks. **Factory** holds the 32 built-in programs. **Imported** holds every patch file you bring in, as one
separate bank, so your own sounds never mix with the factory ones.
- **Remote UI** (`http://move.local:7700/remote-ui`): a brushed-metal panel with the V-Station-style layout (oscillators,
  mixer, filter, envelopes, LFOs, arpeggiator, effects, portamento), a Main / Extra page switch, an LCD with a program list,
  a Factory / Imported bank switch, and drag-and-drop patch loading. Opened as a plain file it runs against a local mock.
- **Move display:** 14 pages of 8 encoders (Left/Right or the Track buttons change page). The jog wheel scrolls the
  programs of the current bank and loads each as you go; clicking the jog wheel switches between Factory and Imported.

## Patch import
Drop files into the module's `banks/` folder (read when the module loads) or onto the Remote UI (anywhere on the page, up
to 512 KB per file):
- K-Station / V-Station SysEx program dumps (270 bytes) and multi-patch bank files, program-pair dumps; X-Station dumps leniently.
- Standard MIDI files with embedded dumps (the V-Station's export format).
- V-Station `.fxp` / `.fxb`: embedded SysEx is decoded exactly; other chunk layouts are mapped approximately.
- TinyV JSON patches and banks.

The byte layout follows the K-Station manual's Program Data Block. That block carries no patch name, so imported patches
are named from the file, bank/program number, MIDI track name or FXP program name. Where the manual doesn't define units
(envelope and LFO time curves, sync tables), values are mapped proportionally: imports are a close starting point, not an
exact emulation.

## Building
- `scripts/test.sh`: native tests (engine WAV render with allocation / denormal / CPU checks, importer and JSON tests,
  factory bank audit, Move wrapper through a fake host).
- `scripts/build.sh`: cross-compiles `dsp.so` for the Move (aarch64-linux-gnu g++, zig, or Docker), audits its imports,
  packages `TinyV.tar.gz`.
- CMake: `cmake -S . -B build && cmake --build build && ctest --test-dir build` for the host tests;
  `-DCMAKE_TOOLCHAIN_FILE=cmake/aarch64-linux-gnu.cmake` for the Move module.

## Black-box calibration
`calibration/calibrate.py` (numpy + scipy) compares TinyV renders from `build/tinyv_render` against reference
recordings you place in `calibration/ref/` (git-ignored). Only the audio is compared; no third-party binaries are
inspected. `plan` writes a render guide and the MIDI to play, `measure` reports oscillator spectra, filter cutoff /
slope / resonance peak, drive THD, envelope times, unison detune and width, modulation rate / depth, delay feedback and
damping, and reverb RT60. `fit` finds the TinyV setting that matches each reference knob value. `selftest` checks the
analysers against synthetic references with a known answer.

## Licence
GPL-3.0-only (see [LICENSE](LICENSE)). Copyright (c) 2026 Mathew Taylor. Contributions need the agreement in
[CONTRIBUTING.md](CONTRIBUTING.md).

## Layout
`dsp/` engine · `presets/` importer, JSON, factory programs · `move/` Schwung wrapper and UIs · `tests/` · `tools/` · `scripts/`
