#!/usr/bin/env bash
# Copyright (c) 2026 Mathew Taylor - Licensed under GPL-3.0-only
# SPDX-License-Identifier: GPL-3.0-only
# TinyV native test suite: source audits, then every test binary under -Wall -Wextra -Werror -pedantic.
#   scripts/test.sh            audits + engine (with and without hardware flush-to-zero) + presets + Move wrapper
#   SANITIZE=1 scripts/test.sh adds a UBSan pass (where the toolchain supports it)
#   CALIBRATE=1 scripts/test.sh runs the full calibration self-test (~30 s) instead of the quick subset
# Compiler: $CXX if set, else g++ / clang++ / `zig c++`.
set -euo pipefail
cd "$(dirname "$0")/.."

if [ -n "${CXX:-}" ]; then read -r -a CC <<<"$CXX"
elif command -v g++ >/dev/null 2>&1; then CC=(g++)
elif command -v clang++ >/dev/null 2>&1; then CC=(clang++)
elif command -v zig >/dev/null 2>&1; then CC=(zig c++)
else echo "no C++ compiler found (set CXX=...)" >&2; exit 2; fi
echo "== compiler: ${CC[*]}"

EXE=""
case "$(uname -s)" in MINGW*|MSYS*|CYGWIN*) EXE=".exe" ;; esac
FLAGS=(-std=c++17 -Wall -Wextra -Werror -pedantic -Wshadow -fno-exceptions -fno-rtti -O2)
DSP=(dsp/Voice.cpp dsp/Effects.cpp dsp/Arpeggiator.cpp dsp/TinyVEngine.cpp)
PRE=(presets/PatchJson.cpp presets/VStationImporter.cpp presets/FactoryPresets.cpp)
MOVE=(move/schwung_plugin.cpp move/MoveMeta.cpp move/BankScan.cpp)
mkdir -p build

echo "== source audit: dsp/ and presets/ are portable, allocation-free and framework-free"
# grep over the code with // comments stripped, reporting file:line
scan() { local pat=$1; shift; local f hit=0; for f in "$@"; do
  if sed -e 's://.*$::' "$f" | grep -nE "$pat" | sed "s|^|$f:|"; then hit=1; fi; done; return $((1 - hit)); }
CORE=(dsp/*.h dsp/*.cpp presets/*.h presets/*.cpp)
if scan '#include[[:space:]]*<(windows|unistd|pthread|dirent|sys/|juce|JuceHeader|IPlug|clap/|pluginterfaces|vector|string|map|list|memory|functional|thread|mutex|iostream|fstream|sstream)' "${CORE[@]}"; then
  echo "FAIL: OS / framework / allocating standard header in the portable core" >&2; exit 1
fi
if scan '\b(malloc|calloc|realloc|free|strdup)[[:space:]]*\(|\bnew[[:space:]]+[A-Za-z_]|\bdelete[[:space:]]|std::(vector|string|map|list|unique_ptr|shared_ptr|function)' "${CORE[@]}"; then
  echo "FAIL: heap allocation in the portable core" >&2; exit 1
fi
if scan '\b(fopen|fprintf|printf|puts|fwrite|fread|pthread_[a-z_]+|usleep|sleep)[[:space:]]*\(' "${CORE[@]}" move/schwung_plugin.cpp move/MoveMeta.cpp; then
  echo "FAIL: I/O or blocking call outside move/BankScan.cpp" >&2; exit 1
fi
echo "   clean"

echo "== engine (hardware flush-to-zero on)"
"${CC[@]}" "${FLAGS[@]}" -o "build/test_engine$EXE" tests/test_engine.cpp "${DSP[@]}"
"./build/test_engine$EXE" build/tinyv_demo.wav

echo "== engine (flush-to-zero OFF: explicit denormal flushing alone must keep the state clean)"
"${CC[@]}" "${FLAGS[@]}" -DTINYV_NO_FTZ -o "build/test_engine_noftz$EXE" tests/test_engine.cpp "${DSP[@]}"
"./build/test_engine_noftz$EXE" build/tinyv_demo_noftz.wav | tail -4

echo "== presets (SysEx / MIDI / FXP import, JSON, factory audit)"
"${CC[@]}" "${FLAGS[@]}" -o "build/test_presets$EXE" tests/test_presets.cpp "${DSP[@]}" "${PRE[@]}"
"./build/test_presets$EXE"

echo "== Move wrapper (plugin entry points, import protocol, metadata)"
"${CC[@]}" "${FLAGS[@]}" -o "build/test_move$EXE" tests/test_move.cpp "${DSP[@]}" "${PRE[@]}" "${MOVE[@]}"
"./build/test_move$EXE"

echo "== headless renderer (tinyv_render: allocation-free render loop, timing)"
"${CC[@]}" "${FLAGS[@]}" -o "build/tinyv_render$EXE" tools/tinyv_render.cpp "${DSP[@]}" "${PRE[@]}"
"./build/tinyv_render$EXE" --factory 0 --chord C4,E4,G4 --hold 1 --tail 0.5 -o build/render_smoke.wav
"./build/tinyv_render$EXE" --patch build/move_fixture/banks/Fixture.syx --index 1 --note C3 -o build/render_smoke_syx.wav

PY=""
for cand in python3 python py; do
  if command -v "$cand" >/dev/null 2>&1 && "$cand" -c 'import sys' >/dev/null 2>&1; then PY=$cand; break; fi
done
if [ -n "$PY" ]; then
  echo "== generated JSON is valid"
  "$PY" -I -c 'import json,sys; [json.load(open(f)) for f in sys.argv[1:]]; print("   ok:", ", ".join(sys.argv[1:]))' \
      build/chain_params.json build/ui_hierarchy.json build/module.json
fi

if command -v node >/dev/null 2>&1 && [ -f tests/test_ui.js ]; then
  echo "== remote UI / OLED UI scripts"
  node tests/test_ui.js
fi

if [ -n "$PY" ] && "$PY" -I -c 'import numpy, scipy' >/dev/null 2>&1; then
  if [ "${CALIBRATE:-0}" = "1" ]; then
    echo "== calibration self-test (full: every analyser recovers a hidden knob map)"
    "$PY" -I calibration/calibrate.py selftest
  else
    echo "== calibration self-test (quick subset; CALIBRATE=1 runs all analysers)"
    "$PY" -I calibration/calibrate.py selftest --only filter_cutoff_24,env_decay,reverb_size | tail -2
  fi
else
  echo "== calibration self-test skipped (python numpy + scipy not available)"
fi

if [ "${SANITIZE:-0}" = "1" ]; then
  echo "== UBSan"
  SAN=(-fsanitize=undefined -fno-sanitize-recover=undefined -O1 -g)
  "${CC[@]}" "${FLAGS[@]}" "${SAN[@]}" -o "build/test_presets_ubsan$EXE" tests/test_presets.cpp "${DSP[@]}" "${PRE[@]}" && "./build/test_presets_ubsan$EXE" | tail -1
  "${CC[@]}" "${FLAGS[@]}" "${SAN[@]}" -o "build/test_move_ubsan$EXE" tests/test_move.cpp "${DSP[@]}" "${PRE[@]}" "${MOVE[@]}" && "./build/test_move_ubsan$EXE" | tail -1
fi
echo "== all tests passed"
