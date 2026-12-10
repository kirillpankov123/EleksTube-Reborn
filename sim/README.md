# PR1 browser simulator

The real firmware drawing code (all faces and effects from `src/Items.cpp`, `DisplayEffect`, `ClockFaceBase`,
TFT_eSPI with its fonts and sprites) compiled to WebAssembly. It runs in a browser or in Node, so you can look at any
face or effect (any time, night mode, brightness, LED glow) without flashing the clock. `render.mjs` renders the six
tubes to a PNG from the command line (the pictures in `docs/img/` are made with it).

**Rule: every new face/effect is first checked in the simulator, then flashed.**

## How it works
Only the hardware is replaced (`sim_main.cpp`, `shim/`):
- SPI bus + DC pin → ST7789 emulator (CASET/RASET/RAMWR) writing six 135×240 RGB565 framebuffers
- `ChipSelect` → which emulated displays receive the bytes
- `Clock` → time pushed from JavaScript (`shim/Clock.h`)
- Arduino runtime (`millis`, `random`, `String`, `Print`, …) → minimal shims

Because the display is emulated at the SPI level, anything a face draws (sprites, `drawSmoothArc`,
`setAddrWindow` + `pushColors`, fonts) looks exactly like on the clock. Random effects are not frame-identical
with the clock (different random sequence), which is fine.

## Build
- Windows: `sim/build.ps1` (set `EMSDK` to your emsdk folder)
- macOS: `brew install emscripten`, then `./sim/build.sh`

Output: `sim/out/pr1sim.js` (WebAssembly embedded); `./sim/build.sh <dir>` or `SIM_OUT=<dir>` writes it elsewhere.

## Adding a face or effect
1. Write the class (`src/MyFace.cpp`, `include/MyFace.h`), derive from `ClockFaceBase` or `DisplayEffect`.
2. Register it in `src/Items.cpp` (name + `case`).
3. Build the simulator and look at it: `node sim/render.mjs sim/out/pr1sim.js out.png --face MyFace --panel 1 --leds 1`.
4. Test the firmware on your hardware. Wi-Fi updates require a custom build with OTA enabled.

Faces must only use what the shims provide (TFT_eSPI drawing, `random`, `millis`, `uclock`, `ui`); if a face needs
something new from Arduino/ESP32, add it to `shim/` too.
