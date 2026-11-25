#!/usr/bin/env bash
# Copyright (c) 2026 Mathew Taylor - Licensed under GPL-3.0-only
# SPDX-License-Identifier: GPL-3.0-only
# Cross-compile TinyV for the Ableton Move (AArch64 Cortex-A72, glibc), audit dsp.so and package TinyV.tar.gz.
#
# Cross compiler (first match wins):
#   1. CROSS_PREFIX=aarch64-linux-gnu-   (${CROSS_PREFIX}g++)
#   2. aarch64-linux-gnu-g++ on PATH
#   3. zig c++ -target aarch64-linux-gnu.2.28   (no sysroot needed; works on Windows/macOS/Linux)
#   4. Docker (debian + g++-aarch64-linux-gnu)
# Run scripts/test.sh first: packaging assumes the native suite is green.
set -euo pipefail
cd "$(dirname "$0")/.."

ID=tinyv
OUT=dist/$ID
GLIBC=${GLIBC:-2.28}

if [ -n "${CROSS_PREFIX:-}" ] && command -v "${CROSS_PREFIX}g++" >/dev/null 2>&1; then
  ARM=("${CROSS_PREFIX}g++"); ARMF=(-mcpu=cortex-a72 -static-libstdc++ -static-libgcc)
elif command -v aarch64-linux-gnu-g++ >/dev/null 2>&1; then
  ARM=(aarch64-linux-gnu-g++); ARMF=(-mcpu=cortex-a72 -static-libstdc++ -static-libgcc)
elif command -v zig >/dev/null 2>&1; then
  ARM=(zig c++ -target "aarch64-linux-gnu.${GLIBC}"); ARMF=(-mcpu=cortex_a72)
elif command -v docker >/dev/null 2>&1; then
  echo "== no local cross compiler, building in Docker"
  exec docker run --rm -v "$PWD":/work -w /work debian:bookworm bash -c \
    'apt-get update -qq && apt-get install -y -qq g++-aarch64-linux-gnu g++ python3 tar >/dev/null && CROSS_PREFIX=aarch64-linux-gnu- scripts/build.sh'
else
  echo "no AArch64 cross compiler found (install g++-aarch64-linux-gnu, zig, or Docker)" >&2; exit 2
fi
echo "== cross compiler: ${ARM[*]} ${ARMF[*]}"

if [ -n "${CXX:-}" ]; then read -r -a HOST <<<"$CXX"
elif command -v g++ >/dev/null 2>&1; then HOST=(g++)
elif command -v clang++ >/dev/null 2>&1; then HOST=(clang++)
else HOST=(zig c++); fi

PY=""
for cand in python3 python py; do
  if command -v "$cand" >/dev/null 2>&1 && "$cand" -c 'import sys' >/dev/null 2>&1; then PY=$cand; break; fi
done
[ -n "$PY" ] || { echo "python3 is required for the dsp.so audit" >&2; exit 2; }

EXE=""
case "$(uname -s)" in MINGW*|MSYS*|CYGWIN*) EXE=".exe" ;; esac
rm -rf "$OUT" build/arm
mkdir -p "$OUT" build/arm

SRCS=(dsp/Voice.cpp dsp/Effects.cpp dsp/Arpeggiator.cpp dsp/TinyVEngine.cpp
      presets/PatchJson.cpp presets/VStationImporter.cpp presets/FactoryPresets.cpp
      move/MoveMeta.cpp move/BankScan.cpp move/schwung_plugin.cpp)
CFLAGS=(-std=c++17 -Wall -Wextra -Werror -pedantic -Wshadow -O3 -fPIC -shared -fvisibility=hidden
        -fno-exceptions -fno-rtti -fno-math-errno -fno-threadsafe-statics -ffunction-sections -fdata-sections
        -DTINYV_MOVE_DSO -Wl,--gc-sections -Wl,-z,relro -Wl,-z,now)

echo "== compile dsp.so"
"${ARM[@]}" "${ARMF[@]}" "${CFLAGS[@]}" -o build/arm/dsp-unstripped.so "${SRCS[@]}" -lm
"${ARM[@]}" "${ARMF[@]}" "${CFLAGS[@]}" -s -o "$OUT/dsp.so" "${SRCS[@]}" -lm

echo "== audit dsp.so"
"$PY" scripts/check_symbols.py "$OUT/dsp.so"

echo "== generate module.json"
"${HOST[@]}" -std=c++17 -Wall -Wextra -Werror -O1 -o "build/gen_module_json$EXE" tools/gen_module_json.cpp move/MoveMeta.cpp
"./build/gen_module_json$EXE" "$OUT/module.json"

MISSING=()
for f in LICENSE move/ui.js move/ui/index.html; do [ -f "$f" ] || MISSING+=("$f"); done
if [ ${#MISSING[@]} -gt 0 ]; then
  echo "== dsp.so built and audited; NOT packaged - missing UI files: ${MISSING[*]}" >&2
  exit 3
fi

cp move/ui.js "$OUT/ui.js"
cp move/ui/index.html "$OUT/web_ui.html"        # Schwung serves <module>/web_ui.html in the Remote UI page
if [ -d move/ui/assets ]; then cp -r move/ui/assets "$OUT/assets"; fi
cp README.md "$OUT/README.md"
cp LICENSE "$OUT/LICENSE"                       # GPL-3.0-only text must ship with every release
[ -f release.json ] && cp release.json "$OUT/release.json"
[ -f docs/help.json ] && cp docs/help.json "$OUT/help.json"
mkdir -p "$OUT/banks"
cat > "$OUT/banks/README.txt" <<'BANKS_EOF'
TinyV banks folder
==================
Files placed here are imported when the module is created (restart Move / reload the module afterwards):

  *.syx          K-Station / V-Station program dumps and bank files (F0 00 20 29 01 41 ...), X-Station accepted
  *.mid          Standard MIDI files containing those dumps (the V-Station's export format)
  *.fxp / *.fxb  V-Station VST presets / banks (embedded SysEx; other layouts are mapped approximately)
  *.json         TinyV patches or banks

Each file becomes its own bank, named after the file (up to 8 banks; Select Bank on the device, or the bank buttons in the web UI).
You can also drop files anywhere on the Remote UI (http://move.local:7700/remote-ui) without copying anything here.
Banks you save from the Remote UI (Save to Move) are kept in /data/UserData/schwung/tinyv_banks/ and are loaded after this folder;
a bank there replaces a bank of the same name from this folder.
Third-party bank files stay on your device; keep them out of version control.
BANKS_EOF

echo "== package"
rm -f TinyV.tar.gz
tar --owner=0 --group=0 --numeric-owner -czf TinyV.tar.gz -C dist "$ID"
tar -tzf TinyV.tar.gz
echo
ls -l "$OUT" TinyV.tar.gz | awk 'NF>=9 {printf "  %10d  %s\n", $5, $9}'
echo "built TinyV.tar.gz"
