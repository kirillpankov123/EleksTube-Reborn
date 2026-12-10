# Tests

There is no hardware-in-the-loop test. What exists runs on a computer, through the browser simulator (`sim/`), which is the
real drawing code of the firmware compiled to WebAssembly:

```bash
bash sim/build.sh sim/out                  # needs Emscripten (brew install emscripten / emsdk)
node tests/smoke.mjs sim/out/pr1sim.js     # ~25 s, virtual time, no waiting
node tests/smoke.mjs sim/out/pr1sim.js --sheet sheet.png   # also writes a contact sheet of every item x variant
```

`smoke.mjs` covers every clock face and every effect, every colour variant of each, in four configurations (normal,
speed 300 %, brightness 30 %, forced night red), and the whole menu. It checks: no exception or abort, every tube is drawn,
names are 1..9 characters, 0..3 swatches per variant, every page of the menu opens, and the palette page steps through all
variants. Nothing is listed by hand: the lists come from the simulator, so a new item registered in `src/Items.cpp` is
covered automatically.

The firmware itself is checked by building it: `pio run -e EleksTube_Gen2` (GitHub Actions does both on every push).
