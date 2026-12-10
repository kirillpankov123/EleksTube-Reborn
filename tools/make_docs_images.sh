#!/usr/bin/env bash
# Renders the pictures in docs/img/ with the browser simulator (needs emscripten + node):  bash tools/make_docs_images.sh
# One PNG per clock face and per effect (six tubes, IPS panel look, backlight glow) and a contact sheet of everything.
set -euo pipefail
cd "$(dirname "$0")/.."
T="$(mktemp -d)"; trap 'rm -rf "$T"' EXIT
bash sim/build.sh "$T" >/dev/null
OUT=docs/img; mkdir -p "$OUT"
SIM="$T/pr1sim.js"; TIME=2026-11-18T10:42:07
for f in Neon LED VFD Thin CRT Pixel; do
  node sim/render.mjs "$SIM" "$OUT/face-$(echo "$f" | tr A-Z a-z).png" --face "$f" --time $TIME --panel 1 --leds 1 >/dev/null
done
for e in Matrix Warp Waves Rocket Lava Fire Snow Aurora Jelly; do
  node sim/render.mjs "$SIM" "$OUT/effect-$(echo "$e" | tr A-Z a-z).png" --effect "$e" --time $TIME --ms 6000 --panel 1 --leds 1 >/dev/null
done
node sim/render.mjs "$SIM" "$OUT/face-pixel-night.png" --face Pixel --time 2026-11-18T23:15:30 --night 1 --panel 1 --leds 1 >/dev/null
node tests/smoke.mjs "$SIM" --sheet "$OUT/overview.png" >/dev/null
ls -la "$OUT"
