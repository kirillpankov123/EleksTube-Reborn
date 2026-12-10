#!/usr/bin/env bash
# Builds the browser simulator (WebAssembly) on macOS/Linux. Same as build.ps1.
#   brew install emscripten      (or: emsdk install latest && emsdk activate latest && source emsdk_env.sh)
#   ./sim/build.sh [output-dir]      (default: sim/out, or $SIM_OUT)
set -euo pipefail
cd "$(dirname "$0")/.."
OUT="${1:-${SIM_OUT:-sim/out}}"
# Shared embedded modules: vendored in lib/ (public tree) or the sibling _lib/embedded checkout (private tree)
if [ -d lib/esp32-par ]; then EMB=lib; else EMB=../../../_lib/embedded; fi
SRC=(sim/sim_main.cpp lib/modified_TFT_eSPI/TFT_eSPI.cpp src/DisplayEffect.cpp src/ClockFaceBase.cpp src/UiState.cpp src/Ambient.cpp src/Items.cpp src/MenuView.cpp src/FrameSprite.cpp $EMB/esp32-par/src/Parallel.cpp)
for f in src/*.cpp; do
  b=$(basename "$f")
  [[ "$b" =~ (Face|Rain|Effect)\.cpp$ && "$b" != DisplayEffect.cpp && "$b" != ClockFaceBase.cpp ]] && SRC+=("$f")
done
# SIM_CFLAGS: extra compiler flags for experiments, e.g. SIM_CFLAGS='-DLAVA_DROP_SCALE=1.5f'
# SIM_BUILD_DIR: separate build output, so several builds can run at once (parallel agents); default sim/out
BD="${SIM_BUILD_DIR:-sim/out}"
mkdir -p "$BD" "$OUT"
em++ -std=gnu++17 -O2 ${SIM_CFLAGS:-} -DHARDWARE_ELEKSTUBE_GEN2_CLOCK -DPR1_SIMULATOR \
  -Isim/shim -Iinclude -I$EMB/esp32-par/src -I$EMB/rgb565-shade/src -Ilib/modified_TFT_eSPI -include GLOBAL_DEFINES.h \
  -Wno-non-c-typedef-for-linkage -Wno-unused-value -Wno-deprecated-register -Wno-c++11-narrowing \
  -sMODULARIZE=1 -sEXPORT_NAME=createPR1Sim -sSINGLE_FILE=1 -sENVIRONMENT=web,node \
  -sALLOW_MEMORY_GROWTH=1 -sEXPORTED_FUNCTIONS=_malloc,_free -sEXPORTED_RUNTIME_METHODS=UTF8ToString,HEAPU16,HEAPU8 \
  -o "$BD/pr1sim.js" "${SRC[@]}"
[ "$BD" -ef "$OUT" ] || cp "$BD/pr1sim.js" "$OUT/"
echo "OK -> $OUT/pr1sim.js (${#SRC[@]} files)"
