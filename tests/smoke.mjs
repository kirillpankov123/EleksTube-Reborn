// Smoke test of the firmware drawing code through the WebAssembly simulator (sim/).
//
//   node tests/smoke.mjs <pr1sim.js> [--sheet out.png] [--quick]
//
// Covers every face and every effect, every variant of each, in four configurations (base, speed 300,
// brightness 30, night red forced), plus the whole menu (every top-level page; the Palette page stepped through
// ALL variants of every item that has any). Nothing is listed by hand: the lists come from the simulator
// (sim_count / sim_variant_count), so a new item in src/Items.cpp is covered automatically.
//
// The simulator runs on a virtual clock (performance.now is replaced), so no real sleeping: a few seconds of
// sim time per run cost milliseconds. Exit code 1 on any failure; one line per failure on stdout.
import { createRequire } from "module";
import { writeFileSync, readFileSync } from "fs";
import { deflateSync } from "zlib";
import path from "path";
import { drawGlow } from "../sim/preview.mjs";

const argv = process.argv.slice(2);
const simPath = argv.find((a) => !a.startsWith("--"));
const opt = (n) => { const i = argv.indexOf("--" + n); return i < 0 ? undefined : (argv[i + 1] && !argv[i + 1].startsWith("--") ? argv[i + 1] : true); };
if (!simPath) { console.error("usage: node tests/smoke.mjs <pr1sim.js> [--sheet out.png] [--quick]"); process.exit(2); }
const QUICK = !!opt("quick");
const SHEET = opt("sheet");

// ---- virtual time: emscripten_get_now() calls performance.now()
let vnow = 1_000_000;
Object.defineProperty(globalThis, "performance", { value: { now: () => vnow }, configurable: true, writable: true });

const require = createRequire(import.meta.url);
const createPR1Sim = require(path.resolve(simPath));

const failures = [];
let checks = 0;
function check(ok, what) { checks++; if (!ok) { failures.push(what); console.log("FAIL " + what); } return ok; }

const T0 = new Date(2026, 10, 16, 23, 4, 5); // local time shown by the faces
let clockSec = 0;

async function fresh() {
  const M = await createPR1Sim({ print: () => {}, printErr: () => {} });
  M._sim_init(12345);
  clockSec = 0;
  setClock(M);
  return M;
}
function setClock(M) {
  const d = new Date(T0.getTime() + clockSec * 1000);
  M._sim_set_time(d.getFullYear(), d.getMonth() + 1, d.getDate(), d.getDay() + 1, d.getHours(), d.getMinutes(), d.getSeconds());
}
const str = (M, p) => M.UTF8ToString(p);
const W = 135, H = 240;
const tube = (M, s) => { const p = M._sim_fb(s) >> 1; return M.HEAPU16.subarray(p, p + W * H); };

function hashAll(M) {
  let h = 2166136261;
  for (let s = 0; s < 6; s++) { const t = tube(M, s); for (let i = 0; i < t.length; i++) h = Math.imul(h ^ t[i], 16777619); }
  return h >>> 0;
}
function nonBlack(t) { for (let i = 0; i < t.length; i++) if (t[i]) return true; return false; }

// Runs `ms` of sim time in 20 ms steps. Returns what was seen: per tube "ever lit" and "ever written".
function run(M, ms, f0 = [0, 1, 2, 3, 4, 5].map((s) => M._sim_frame(s))) {
  const seen = { lit: [0, 0, 0, 0, 0, 0].map(() => false), written: [0, 0, 0, 0, 0, 0].map(() => false), changes: 0 };
  let last = hashAll(M);
  for (let t = 0; t < ms; t += 20) {
    vnow += 20;
    if (Math.floor((t + 20) / 1000) !== Math.floor(t / 1000)) { clockSec++; setClock(M); }
    M._sim_tick();
    for (let s = 0; s < 6; s++) if (!seen.lit[s] && nonBlack(tube(M, s))) seen.lit[s] = true;
    if (t % 100 === 0) { const h = hashAll(M); if (h !== last) { seen.changes++; last = h; } }
  }
  for (let s = 0; s < 6; s++) seen.written[s] = M._sim_frame(s) !== f0[s];
  return seen;
}
function nonRedPixels(M) { // pixels with green or blue in RGB565
  let n = 0;
  for (let s = 0; s < 6; s++) { const t = tube(M, s); for (let i = 0; i < t.length; i++) if (t[i] & 0x07ff) n++; }
  return n;
}

// ---- PNG (same encoder as sim/render.mjs) and a tiny 3x5 font for the contact sheet
const crcT = new Int32Array(256).map((_, n) => { let c = n; for (let k = 0; k < 8; k++) c = c & 1 ? 0xedb88320 ^ (c >>> 1) : c >>> 1; return c; });
const crc = (b) => { let c = -1; for (const x of b) c = crcT[(c ^ x) & 255] ^ (c >>> 8); return (c ^ -1) >>> 0; };
function chunk(t, data) {
  const len = Buffer.alloc(4); len.writeUInt32BE(data.length);
  const td = Buffer.concat([Buffer.from(t), data]);
  const c = Buffer.alloc(4); c.writeUInt32BE(crc(td));
  return Buffer.concat([len, td, c]);
}
function writePng(file, rgb, w, h) {
  const raw = Buffer.alloc((w * 3 + 1) * h);
  for (let y = 0; y < h; y++) rgb.copy(raw, y * (w * 3 + 1) + 1, y * w * 3, (y + 1) * w * 3);
  const ihdr = Buffer.alloc(13); ihdr.writeUInt32BE(w, 0); ihdr.writeUInt32BE(h, 4); ihdr[8] = 8; ihdr[9] = 2;
  writeFileSync(file, Buffer.concat([Buffer.from([137, 80, 78, 71, 13, 10, 26, 10]), chunk("IHDR", ihdr), chunk("IDAT", deflateSync(raw)), chunk("IEND", Buffer.alloc(0))]));
}
const FONT = { // 3 columns x 5 rows, row bits MSB = left
  A: "010101111101101", B: "110101110101110", C: "011100100100011", D: "110101101101110", E: "111100110100111", F: "111100110100100",
  G: "011100101101011", H: "101101111101101", I: "111010010010111", J: "001001001101010", K: "101101110101101", L: "100100100100111",
  M: "101111111101101", N: "110101101101101", O: "010101101101010", P: "110101110100100", Q: "010101101111011", R: "110101110101101",
  S: "011100010001110", T: "111010010010010", U: "101101101101111", V: "101101101101010", W: "101101111111101", X: "101101010101101",
  Y: "101101010010010", Z: "111001010100111", 0: "111101101101111", 1: "010110010010111", 2: "110001010100111", 3: "110001010001110",
  4: "101101111001001", 5: "111100110001110", 6: "011100111101111", 7: "111001010010010", 8: "111101111101111", 9: "111101111001110",
  "-": "000000111000000", "/": "001001010100100", ".": "000000000000010", " ": "000000000000000",
};
const PANEL_GLOW = [0.09, 0.09, 0.20], PANEL_GAMMA = 0.65; // same look as render.mjs --panel 1
const look = (v, ch) => 255 * (PANEL_GLOW[ch] + (1 - PANEL_GLOW[ch]) * Math.pow(v / 255, PANEL_GAMMA));
const LUT5 = Array.from({ length: 32 }, (_, v) => [look(v * 255 / 31, 0), look(v * 255 / 31, 2)]);
const LUT6 = Array.from({ length: 64 }, (_, v) => look(v * 255 / 63, 1));

const sheetTiles = []; // {label, tubes:[Uint16Array x6 copies]}
function snapTiles(M, label) {
  if (!SHEET) return;
  sheetTiles.push({ label, tubes: [0, 1, 2, 3, 4, 5].map((s) => Uint16Array.from(tube(M, s))), leds: [0, 1, 2, 3, 4, 5].map((t) => M._sim_led(t) >>> 0) });
}
function writeSheet(file) {
  const DS = 2, tw = Math.ceil(W / DS), th = Math.ceil(H / DS), gap = 12, tileW = 6 * (tw + gap) + 6, labelH = 8, GLH = 8, tileH = th + labelH + 4 + 2 * GLH;
  const cols = 4, rows = Math.ceil(sheetTiles.length / cols), PAD = 8;
  const CW = PAD * 2 + cols * tileW, CH = PAD * 2 + rows * tileH;
  const rgb = Buffer.alloc(CW * CH * 3, 20);
  const put = (x, y, r, g, b) => { const o = (y * CW + x) * 3; rgb[o] = r; rgb[o + 1] = g; rgb[o + 2] = b; };
  sheetTiles.forEach((tile, n) => {
    const ox = PAD + (n % cols) * tileW, oy = PAD + Math.floor(n / cols) * tileH;
    let cx = ox;
    for (const ch of tile.label.toUpperCase().slice(0, 30)) {
      const g = FONT[ch] || FONT[" "];
      for (let i = 0; i < 15; i++) if (g[i] === "1") put(cx + (i % 3), oy + Math.floor(i / 3), 230, 230, 230);
      cx += 4;
    }
    drawGlow(rgb, CW, CH, tile.leds, tile.tubes.map((_, s) => ox + s * (tw + gap) + tw / 2), oy + labelH + GLH, tw, th, GLH);
    tile.tubes.forEach((t, s) => {
      const x0 = ox + s * (tw + gap), y0 = oy + labelH + GLH;
      for (let y = 0; y < th; y++) for (let x = 0; x < tw; x++) { // DS x DS box filter
        let r = 0, g = 0, b = 0, c = 0;
        for (let dy = 0; dy < DS; dy++) for (let dx = 0; dx < DS; dx++) {
          const sx = x * DS + dx, sy = y * DS + dy;
          if (sx >= W || sy >= H) continue;
          const v = t[sy * W + sx]; r += LUT5[v >> 11][0]; g += LUT6[(v >> 5) & 63]; b += LUT5[v & 31][1]; c++;
        }
        put(x0 + x, y0 + y, r / c, g / c, b / c);
      }
    });
  });
  writePng(file, rgb, CW, CH);
}

// ---- scenarios
const MODES = [["face", 0], ["effect", 1]];
const CONFIGS = [
  { name: "base", bri: 60, speed: 100, night: 0 },
  { name: "speed300", bri: 60, speed: 300, night: 0 },
  { name: "bri30", bri: 30, speed: 100, night: 0 },
  { name: "nightred", bri: 60, speed: 100, night: 1 },
];
const runMs = (mode, cfg) => (mode ? (cfg.name === "base" ? 4000 : 2000) : (cfg.name === "base" ? 2500 : 1200)) / (QUICK ? 2 : 1);

async function itemsPhase() {
  let M = await fresh();
  const count = (m) => M._sim_count(m);
  console.log(`items: ${count(0)} faces, ${count(1)} effects`);
  check(count(0) > 0 && count(1) > 0, "sim reports at least one face and one effect");
  for (const [mname, mode] of MODES) {
    for (let idx = 0; idx < count(mode); idx++) {
      const name = str(M, M._sim_name(mode, idx));
      const where = `${mname} #${idx} "${name}"`;
      check(name.length > 0 && name.length <= 9, `${where}: name 1..9 chars (got ${name.length})`);
      const nv = M._sim_variant_count(mode, idx);
      check(nv >= 1 && nv < 64, `${where}: variant count ${nv} in 1..63`);
      const swatchOf = (v) => [0, 1, 2].map((k) => M._sim_item_variant_swatch(mode, idx, v, k));
      for (let v = 0; v < nv; v++) {
        const vname = str(M, M._sim_variant_name(mode, idx, v));
        if (nv > 1) check(vname.length > 0 && vname.length <= 9, `${where} variant ${v}: name 1..9 chars (got "${vname}")`);
        const sw = swatchOf(v), n = sw.filter((c) => c >= 0).length;
        check(sw.every((c, k) => (c >= 0) === (k < n)) && sw.every((c) => c <= 0xffffff), `${where} variant ${v}: swatches contiguous, 0..3, valid colour (${sw})`);
        check(M._sim_item_variant_swatch(mode, idx, v, 3) === -1, `${where} variant ${v}: no 4th swatch`);
        for (const cfg of CONFIGS) {
          const tag = `${where} variant ${v}${nv > 1 ? ` "${vname}"` : ""} [${cfg.name}]`;
          try {
            M._sim_set_config(cfg.bri, 1, 4, 1, 0, 7, 60, cfg.night, 0, 0);
            M._sim_set_speed(cfg.speed);
            M._sim_set_backlight(1, 100); // glow on the contact sheet at full level
            const f0 = [0, 1, 2, 3, 4, 5].map((s) => M._sim_frame(s)); // the first draw at start counts as a write
            M._sim_show(mode, idx, 1);
            M._sim_set_variant(v);
            check(M._sim_variant() === v, `${tag}: variant took effect (got ${M._sim_variant()})`);
            const seen = run(M, runMs(mode, cfg), f0);
            const dark = seen.lit.map((l, s) => (l ? -1 : s)).filter((s) => s >= 0);
            check(dark.length === 0, `${tag}: tubes never drawn: ${dark.join(",")}`);
            check(seen.written.every(Boolean), `${tag}: a tube got no display writes at all`);
            if (cfg.night && mode === 0) { // night red is for clock faces only (UiState::nightRedActive); effects ignore it
              const bad = nonRedPixels(M);
              check(bad === 0, `${tag}: night red but ${bad} pixels have green/blue`);
            }
            if (cfg.name === "base") snapTiles(M, `${mname === "face" ? "F" : "E"}${idx} ${name} ${nv > 1 ? vname : ""}`);
          } catch (e) {
            check(false, `${tag}: exception ${String(e && e.message || e).split("\n")[0]}`);
            M = await fresh(); // an abort leaves the instance unusable
          }
        }
      }
    }
  }
  return M;
}

async function menuPhase() {
  let M = await fresh();
  M._sim_set_config(60, 1, 4, 1, 0, 7, 60, 0, 0, 0);
  // 1. every top-level page: open, check it is the requested page, drawn, then edit it (A) and press B, C, back (A)
  const pagesSeen = [];
  try {
    M._sim_show(0, 0, 1);
    run(M, 300);
    M._sim_menu_open(1);
    check(M._sim_menu_active() === 1, "menu: opens");
    const first = M._sim_menu_state();
    check(first === 1, `menu: first page is state 1 (got ${first})`);
    let state = first, guard = 0;
    do {
      pagesSeen.push(state);
      const seen = run(M, 600);
      check(seen.lit.some(Boolean), `menu page state ${state}: nothing drawn`);
      const h0 = hashAll(M);
      M._sim_menu_key(0); // A: edit (web setup has nothing to edit)
      run(M, 60);
      M._sim_menu_key(2); run(M, 60); M._sim_menu_key(1); run(M, 60);
      M._sim_menu_key(0); run(M, 60); // back to the list
      check(M._sim_menu_state() === state, `menu page state ${state}: still on this page after edit round trip (now ${M._sim_menu_state()})`);
      check(M._sim_menu_editing() === 0, `menu page state ${state}: back in list mode`);
      void h0;
      M._sim_menu_key(2); // next page
      state = M._sim_menu_state();
      run(M, 60);
    } while (state !== first && ++guard < 40);
    check(guard < 40, "menu: C walks all pages and wraps around");
    check(new Set(pagesSeen).size === pagesSeen.length && pagesSeen.length >= 10, `menu: ${pagesSeen.length} distinct pages walked`);
    M._sim_menu_key(3); // D closes
    check(M._sim_menu_active() === 0, "menu: D closes it");
  } catch (e) {
    check(false, `menu pages: exception ${String(e && e.message || e).split("\n")[0]}`);
    M = await fresh();
  }
  // 2. Palette page: every item with variants; step through ALL of them in both directions
  for (const [mname, mode] of MODES) {
    for (let idx = 0; idx < M._sim_count(mode); idx++) {
      const nv = M._sim_variant_count(mode, idx);
      if (nv <= 1) continue;
      const name = str(M, M._sim_name(mode, idx));
      const tag = `menu Palette of ${mname} "${name}" (${nv} variants)`;
      try {
        M._sim_set_config(60, 1, 4, 1, 0, 7, 60, 0, 0, 0);
        M._sim_show(mode, idx, 1);
        M._sim_set_variant(0);
        run(M, 300);
        M._sim_menu_open(2); // state 2 = Palette (MP_VARIANT)
        check(M._sim_menu_state() === 2, `${tag}: opens on the Palette page (state ${M._sim_menu_state()})`);
        M._sim_menu_key(0); // A: edit
        check(M._sim_menu_editing() === 1, `${tag}: A starts editing`);
        const visited = new Set([M._sim_variant()]), frames = new Set([hashAll(M)]);
        for (let i = 1; i < nv; i++) {
          M._sim_menu_key(2); // C: next
          run(M, 40);
          const v = M._sim_variant();
          check(v === i, `${tag}: after ${i} x C the selected variant is ${v}, expected ${i}`);
          check(str(M, M._sim_variant_name(mode, idx, v)).length > 0, `${tag}: variant ${v} has a name`);
          visited.add(v);
          frames.add(hashAll(M));
        }
        check(visited.size === nv, `${tag}: reached ${visited.size} of ${nv} variants`);
        check(frames.size === nv, `${tag}: ${frames.size} distinct screens for ${nv} variants (the menu does not show every variant)`);
        M._sim_menu_key(2); run(M, 40);
        check(M._sim_variant() === 0, `${tag}: one more C wraps to variant 0 (got ${M._sim_variant()})`);
        M._sim_menu_key(1); run(M, 40);
        check(M._sim_variant() === nv - 1, `${tag}: B from variant 0 wraps to ${nv - 1} (got ${M._sim_variant()})`);
        for (let i = nv - 2; i >= 0; i--) { M._sim_menu_key(1); run(M, 40); check(M._sim_variant() === i, `${tag}: stepping back, expected ${i} got ${M._sim_variant()}`); }
        M._sim_menu_key(3); M._sim_menu_key(3);
        check(M._sim_menu_active() === 0, `${tag}: menu closes`);
        run(M, 300);
      } catch (e) {
        check(false, `${tag}: exception ${String(e && e.message || e).split("\n")[0]}`);
        M = await fresh();
      }
    }
  }
}

// ---- Backlight LEDs (Ambient layer): off = 0, level scales, no NaN, smooth, min step, night level
async function ledPhase() {
  const M = await fresh();
  M._sim_set_config(60, 1, 4, 1, 0, 7, 60, 0, 0, 0); // night window 0..7, clock is at 23:04 -> day
  M._sim_show(0, 0, 1);
  const led = (t) => M._sim_led(t) >>> 0;
  const rgb = (c) => [(c >> 16) & 255, (c >> 8) & 255, c & 255];
  const settle = () => run(M, 600);
  const sum = () => { let s = 0; for (let t = 0; t < 6; t++) { const [r, g, b] = rgb(led(t)); s += r + g + b; } return s; };

  M._sim_show(0, 3, 1); // Thin: no colour of its own -> LEDs off
  settle();
  check(sum() === 0, "leds: Thin face is dark (nothing to repeat)");
  M._sim_show(0, 0, 1); // Neon: warm light, soft (about half strength at the 60 % level)
  settle();
  check(sum() > 0 && rgb(led(0))[0] > rgb(led(0))[1] && rgb(led(0))[1] >= rgb(led(0))[2], `leds: Neon is warm (${led(0).toString(16)})`);
  M._sim_show(0, 3, 1); settle();
  M._sim_set_led_base(0xFFFFFF);
  M._sim_set_backlight(1, 100); settle();
  check([0, 1, 2, 3, 4, 5].every((t) => led(t) === 0xFFFFFF), `leds: full level, white base -> 0xFFFFFF (got ${led(0).toString(16)})`);
  M._sim_set_backlight(1, 50); settle();
  const half = rgb(led(0))[0];
  check(half > 30 && half < 80, `leds: 50 % level is the gamma curve (2.2 -> ~55), got ${half}`);
  M._sim_set_backlight(1, 25); settle();
  const quarter = rgb(led(0))[0];
  check(quarter < half && quarter > 0, `leds: 25 % (${quarter}) is dimmer than 50 % (${half}) but not dark`);
  M._sim_set_backlight(1, 1); settle();
  check(rgb(led(0)).every((v) => v === 1), `leds: 1 % level keeps the minimum step 1 (got ${rgb(led(0))})`);
  M._sim_set_backlight(1, 0); settle();
  check(sum() === 0, "leds: level 0 -> dark");
  M._sim_set_backlight(1, 80); settle();
  check(sum() > 0, "leds: level 80 -> lit");
  M._sim_set_backlight(0, 80); settle();
  check(sum() === 0, "leds: switched off -> every LED is 0");
  M._sim_set_backlight(1, 80); settle();
  // smooth: right after a level change the value must not have jumped all the way
  const before = rgb(led(0))[0];
  M._sim_set_backlight(1, 20);
  run(M, 40);
  const mid = rgb(led(0))[0];
  settle();
  const after = rgb(led(0))[0];
  check(mid < before && mid > after, `leds: level change fades (${before} -> ${mid} after 40 ms -> ${after})`);
  // coloured base: channels keep their ratio, not NaN
  M._sim_set_led_base(0xFF8000); M._sim_set_backlight(1, 100); settle();
  const c = rgb(led(3));
  check(c[0] === 255 && c[1] > 100 && c[1] < 160 && c[2] === 0, `leds: orange base ${c}`);
  for (let t = 0; t < 6; t++) check(Number.isFinite(M._sim_led(t)) && led(t) <= 0xFFFFFF, `leds: LED ${t} is a valid colour`);
  check(M._sim_led(6) === 0 && M._sim_led(-1) === 0, "leds: out of range index -> 0");
  // night: inside the window the night level applies
  M._sim_set_backlight(1, 100); M._sim_set_backlight_night(10);
  M._sim_set_config(60, 1, 4, 1, 0, 7, 60, 1, 0, 0); // night forced
  settle();
  const night = rgb(led(0))[0];
  check(night > 0 && night < 10, `leds: forced night uses the night level (got ${night})`);
  check(M._sim_led_level() === 10, `leds: night level reported (${M._sim_led_level()})`);
  M._sim_set_config(60, 1, 4, 1, 0, 7, 60, 0, 0, 0);
  settle();
  check(rgb(led(0))[0] === 255, "leds: day level back after night");
  M._sim_set_led_base(-1);
  await ledItemsPhase(M);
}

// Every item x variant: valid colours all the time (finite, 0..255 per channel); faces other than Thin are lit, every
// effect paints. Then the designed behaviours: Fire never green > red (yellow..red only) and never off, Rocket's
// glowing asteroid lights the tube it is over, peaking at the tube's screen centre and zero at its edges.
async function ledItemsPhase(M0) {
  let M = M0;
  const rgb8 = (c) => [(c >> 16) & 255, (c >> 8) & 255, c & 255];
  M._sim_set_config(60, 1, 4, 1, 0, 7, 60, 0, 0, 0);
  M._sim_set_backlight(1, 100);
  for (const [mname, mode] of MODES) for (let idx = 0; idx < M._sim_count(mode); idx++) {
    const name = str(M, M._sim_name(mode, idx)), nv = M._sim_variant_count(mode, idx);
    for (let v = 0; v < nv; v++) {
      const tag = `leds: ${mname} ${name} variant ${v}`;
      M._sim_show(mode, idx, 1); M._sim_set_variant(v);
      let bad = 0, lit = false, ever = [0, 0, 0, 0, 0, 0];
      for (let t = 0; t < 3000; t += 20) {
        vnow += 20; M._sim_tick();
        for (let k = 0; k < 6; k++) {
          const c = M._sim_led(k) >>> 0;
          if (!Number.isFinite(c) || c > 0xFFFFFF) bad++;
          if (c) { lit = true; ever[k]++; }
        }
      }
      check(bad === 0, `${tag}: invalid LED value ${bad} times`);
      if (mode === 1 && name !== "Rocket") check(ever.every((n) => n > 0), `${tag}: an effect paints every tube's LED (Rocket: only where its light is; never lit: ${ever.map((n, k) => (n ? -1 : k)).filter((k) => k >= 0)})`);
      else if (name !== "Thin") check(lit, `${tag}: a face with a colour has lit LEDs`);
    }
  }
  // Fire: yellow -> orange -> red only, ember when low
  {
    M._sim_show(1, names(M, 1).indexOf("Fire"), 1);
    let worst = 0, minI = 1e9, maxI = 0, bad = 0, blue = 0;
    for (let t = 0; t < 12000; t += 20) {
      vnow += 20; M._sim_tick();
      if (t < 600) continue; // the LEDs fade in with the master level first
      for (let k = 0; k < 6; k++) {
        const [r, g, b] = rgb8(M._sim_led(k) >>> 0);
        if (g > r) bad++;
        if (b > g + 1) blue++;
        minI = Math.min(minI, r); maxI = Math.max(maxI, r);
      }
    }
    check(bad === 0, `leds: Fire has green > red in ${bad} samples`);
    check(blue === 0, `leds: Fire has blue > green in ${blue} samples (no cold colour)`);
    check(minI >= 1 && maxI > 3 * minI, `leds: Fire LED stays on (min ${minI}) and varies (max ${maxI})`);
    void worst;
  }
  // Rocket guest (satellite / bolide taking turns): comes by itself, both kinds, lights the tubes with a wide soft kernel
  {
    const PITCH = 216, TW = 135, CX = (k) => k * PITCH + TW / 2;
    const rocketIdx = names(M, 1).indexOf("Rocket");
    const warm = (k) => { // saturated warm pixels (bolide fire) on tube k
      const fb = tube(M, k); let n = 0;
      for (const c of fb) { const r = ((c >> 11) & 31) * 255 / 31, b = (c & 31) * 255 / 31; if (r > 90 && r - b > 60) n++; }
      return n;
    };
    const red = (k) => { // beacon red on tube k
      const fb = tube(M, k); let n = 0;
      for (const c of fb) { const r = ((c >> 11) & 31) * 255 / 31, g = ((c >> 5) & 63) * 255 / 63, b = (c & 31) * 255 / 31; if (r > 100 && g < 70 && b < 70) n++; }
      return n;
    };
    const tick = (n) => { for (let i = 0; i < n; i++) { vnow += 20; M._sim_tick(); } };
    // 1. by itself: guests appear, both kinds, one at a time, gone again
    M._sim_show(1, rocketIdx, 1);
    M._sim_set_speed(300);
    const seq = []; let prev = -1e9, maxPieces = 0;
    for (let t = 0; t < 120000; t += 20) {
      vnow += 20; M._sim_tick();
      const x = M._sim_probe(0);
      if (x > -1e8 && prev < -1e8) seq.push(M._sim_probe(1));
      if (x > -1e8) maxPieces = Math.max(maxPieces, M._sim_probe(2));
      prev = x;
    }
    M._sim_set_speed(100);
    check(seq.length >= 3, `leds: Rocket sent guests by itself (${seq.length} in 120 s x3)`);
    check(seq.includes(0) && seq.includes(1), `leds: Rocket guests: both a bolide and a satellite came (${seq.join("")})`);
    check(maxPieces > 0 && maxPieces <= 216, `leds: guest drawing pieces within bounds (${maxPieces})`);
    // 2. forced bolide: warm pixels on tubes right of the rocket while it passes, none after it is gone
    M._sim_show(1, rocketIdx, 1); tick(60);
    M._sim_test(1, 0, 120); tick(2);
    check(M._sim_probe(0) > 1000 && M._sim_probe(1) === 0, `leds: forced bolide appears at the right edge (x=${M._sim_probe(0).toFixed(0)})`);
    let seenWarm = 0, ledSeen = 0, n = 0;
    while (M._sim_probe(0) > -1e8 && n++ < 3000) { tick(1); for (const k of [3, 4, 5]) { seenWarm = Math.max(seenWarm, warm(k)); ledSeen = Math.max(ledSeen, rgb8(M._sim_led(k) >>> 0)[0]); } }
    check(n < 3000, "leds: the bolide flew out");
    check(seenWarm > 100, `leds: bolide painted warm pixels on tubes 3..5 (${seenWarm})`);
    check(ledSeen > 60, `leds: bolide lit the backlight of tubes 3..5 (${ledSeen})`);
    tick(80);
    check(M._sim_probe(2) < -1e8 || M._sim_probe(2) === -1e9, "leds: no guest pieces left after the pass");
    check([3, 4, 5].every((k) => warm(k) === 0), "leds: no warm leftovers on tubes 3..5 after the bolide (no ghosts)");
    // 3. forced satellite: beacon flashes red on its tube, LED follows the flashes
    M._sim_test(1, 1, 120); tick(2);
    check(M._sim_probe(1) === 1, "leds: forced satellite appears");
    let redPx = 0, lmax = 0, lmin = 1e9; n = 0;
    while (M._sim_probe(0) > -1e8 && n++ < 6000) {
      tick(1);
      const x = M._sim_probe(0);
      for (const k of [3, 4, 5]) redPx = Math.max(redPx, red(k));
      if (Math.abs(x - CX(4)) < 40) { const l = rgb8(M._sim_led(4) >>> 0)[0]; lmax = Math.max(lmax, l); lmin = Math.min(lmin, l); }
    }
    check(n < 6000, "leds: the satellite flew out");
    check(redPx > 0, `leds: beacon red pixels seen (${redPx})`);
    check(lmax > 40 && lmin < lmax / 3, `leds: satellite LED flashes with the beacon (min ${lmin}, max ${lmax})`);
    tick(80);
    check(M._sim_probe(0) < -1e8 && [3, 4, 5].every((k) => red(k) === 0), "leds: no red leftovers after the satellite");
    // 4. backlight kernel, frozen guest (test hook): over a tube centre the neighbours are dim, in the middle of a gap both are lit
    const R = (k) => rgb8(M._sim_led(k) >>> 0)[0];
    const at = (kind, x) => { M._sim_test(2, x, 0); tick(60); return [3, 4, 5].map(R); };
    for (const [kind, label, nbMax] of [[1, "satellite", 0.2], [0, "bolide", 0.3]]) {
      M._sim_show(1, rocketIdx, 1); tick(60);
      M._sim_test(1, kind, 120); tick(2);
      const centre = at(kind, CX(4)), peak = centre[1];
      check(peak > 60, `leds: ${label} frozen over tube 4: centre tube lit (${peak})`);
      check(centre[0] <= nbMax * peak && centre[2] <= nbMax * peak, `leds: ${label} over a tube centre: neighbours <= ${nbMax} of peak (${centre[0]}, ${peak}, ${centre[2]})`);
      const mid = at(kind, CX(3) + PITCH / 2);
      check(mid[0] >= 0.5 * peak && mid[1] >= 0.5 * peak, `leds: ${label} in the middle of a gap: both tubes >= 0.5 of peak (${mid[0]}, ${mid[1]}, peak ${peak})`);
    }
  }
}
const names = (M, mode) => Array.from({ length: M._sim_count(mode) }, (_, i) => str(M, M._sim_name(mode, i)));

// ---- Jelly: even distribution over the tubes, smooth motion, no leftovers after blooms (self-contained block)
async function jellyPhase() {
  const M = await fresh();
  M._sim_set_config(60, 1, 4, 1, 0, 7, 60, 0, 0, 0);
  const idx = names(M, 1).indexOf("Jelly");
  if (idx < 0) return;
  M._sim_show(1, idx, 1);
  const PITCH = 216, TW = 135, NJ = 14;
  const cxs = [0, 1, 2, 3, 4, 5].map((t) => t * PITCH + TW / 2);
  const tick = (ms) => { for (let t = 0; t < ms; t += 20) { vnow += 20; M._sim_tick(); } };
  const copy = () => [0, 1, 2, 3, 4, 5].map((s) => Uint16Array.from(tube(M, s)));
  const freezeCheck = (label) => { // dirty tiles vs a full repaint of the same frozen state
    M._sim_probe(900); tick(200);
    const a = copy();
    M._sim_probe(902); tick(120);
    const b = copy();
    let bad = 0;
    for (let s = 0; s < 6; s++) for (let i = 0; i < a[s].length; i++) if (a[s][i] !== b[s][i]) bad++;
    M._sim_probe(901);
    prev.fill(null);
    check(bad === 0, `jelly: ${label}: dirty-tile picture equals a full repaint (${bad} px differ)`);
  };
  const prev = new Array(NJ).fill(null);
  const visited = [0, 0, 0, 0, 0, 0], over = [0, 0, 0, 0, 0, 0], maxOver = [0, 0, 0, 0, 0, 0];
  const gapT = new Array(NJ).fill(0); let maxGap = 0, maxDv = 0, maxStep = 0, bloomSeen = false, midDone = false, afterDone = false;
  const FRAME = 50, N = 300000 / FRAME; // 300 s
  let sinceBloomEnd = 0;
  for (let f = 0; f < N; f++) {
    tick(FRAME);
    const cnt = [0, 0, 0, 0, 0, 0];
    for (let i = 0; i < NJ; i++) {
      const x = M._sim_probe(i);
      if (x < -1e8) { prev[i] = null; gapT[i] = 0; continue; }
      const y = M._sim_probe(NJ + i), vx = M._sim_probe(2 * NJ + i), vy = M._sim_probe(3 * NJ + i);
      let near = 0;
      for (let t = 1; t < 6; t++) if (Math.abs(x - cxs[t]) < Math.abs(x - cxs[near])) near = t;
      const dx = Math.abs(x - cxs[near]);
      if (y > 0 && y < 240) { if (dx < 85) cnt[near]++; if (dx < 50) visited[near]++; }
      gapT[i] = dx > 80 ? gapT[i] + FRAME / 1000 : 0;
      maxGap = Math.max(maxGap, gapT[i]);
      if (prev[i]) {
        const st = Math.hypot(x - prev[i].x, y - prev[i].y);
        if (st < 40) { maxDv = Math.max(maxDv, Math.abs(vx - prev[i].vx), Math.abs(vy - prev[i].vy)); maxStep = Math.max(maxStep, st); }
      }
      prev[i] = { x, y, vx, vy };
    }
    for (let t = 0; t < 6; t++) { over[t] = cnt[t] > 2 ? over[t] + FRAME / 1000 : 0; maxOver[t] = Math.max(maxOver[t], over[t]); }
    const nb = M._sim_probe(100);
    if (nb > 0 && !bloomSeen) bloomSeen = true;
    if (nb > 0) sinceBloomEnd = -1;
    if (nb > 0 && !midDone && f * FRAME > 4000) { tick(700); freezeCheck("bloom running"); midDone = true; }
    if (nb === 0 && bloomSeen) { if (sinceBloomEnd < 0) sinceBloomEnd = 0; sinceBloomEnd += FRAME; }
    if (nb === 0 && bloomSeen && sinceBloomEnd > 1500 && !afterDone) { freezeCheck("after a bloom"); afterDone = true; }
  }
  check(visited.every((v) => v > 0), `jelly: every tube was visited in 300 s (frames per tube: ${visited.join("/")})`);
  check(Math.max(...maxOver) <= 25, `jelly: no tube holds more than 2 medusae for long (a school of three is an event; longest ${Math.max(...maxOver).toFixed(1)} s)`);
  check(maxGap <= 14, `jelly: no medusa hangs in a gap (longest ${maxGap.toFixed(1)} s)`);
  check(maxDv <= 12, `jelly: speed has no jumps (max |dv| per frame ${maxDv.toFixed(2)} px/s)`);
  check(maxStep <= 5, `jelly: no position jumps (max ${maxStep.toFixed(2)} px per frame)`);
  check(bloomSeen, "jelly: a bloom happened within 300 s");
  check(midDone && afterDone, "jelly: bloom picture checks ran");
}

// Night screen level is separate from night red: inside the night window (22..7, the clock is at 23:04) the screens use
// night_level whether night red is on or off; red only recolours (faces only). By day the day brightness applies.
// Every face and effect, plus the menu (same level as the faces). Channel maxima are compared with the full-brightness
// picture: level 30 % may not exceed ~30 % of it (+2 LSB for dither / rounding).
async function nightLevelPhase() {
  const M = await fresh();
  const stats = () => {
    const st = { r: 0, g: 0, b: 0, sum: 0, colour: 0 };
    for (let s = 0; s < 6; s++) {
      const t = tube(M, s);
      for (let i = 0; i < t.length; i++) {
        const x = t[i], r = x >> 11, g = (x >> 5) & 63, b = x & 31;
        if (r > st.r) st.r = r; if (g > st.g) st.g = g; if (b > st.b) st.b = b;
        st.sum += r * 2 + g + b * 2;
        if (x & 0x07ff) st.colour++;
      }
    }
    return st;
  };
  // cfg: [brightness %, night_red, night_from, night_to, night_level %]
  const DAY100 = [100, 1, 0, 7, 30], DAY60 = [60, 1, 0, 7, 30], NIGHT_NORED = [100, 0, 22, 7, 30], NIGHT_RED = [100, 1, 22, 7, 30];
  const shot = (mode, idx, cfg, menu = false) => {
    M._sim_set_config(cfg[0], 1, 4, cfg[1], cfg[2], cfg[3], cfg[4], 0, 0, 0);
    M._sim_show(mode, idx, 1);
    run(M, 400);
    if (menu) { M._sim_menu_open(1); run(M, 400); }
    const st = stats();
    if (menu) { M._sim_menu_close(); run(M, 100); }
    return st;
  };
  const within = (n, full) => n <= Math.ceil(full * 0.3) + 2;
  const items = [];
  for (const mode of [0, 1]) for (let idx = 0; idx < M._sim_count(mode); idx++) items.push([mode, idx, false]);
  items.push([0, 0, true]); // the menu over the first face
  for (const [mode, idx, menu] of items) {
    const tag = `night level ${menu ? "menu" : `${mode ? "effect" : "face"} "${str(M, M._sim_name(mode, idx))}"`}`;
    try {
      const day = shot(mode, idx, DAY100, menu), day60 = shot(mode, idx, DAY60, menu);
      const off = shot(mode, idx, NIGHT_NORED, menu), red = shot(mode, idx, NIGHT_RED, menu);
      if (day.sum === 0) { check(false, `${tag}: nothing drawn by day`); continue; }
      const q = day60.sum / day.sum, top = (st) => Math.max(st.r * 2, st.g, st.b * 2);
      const dayOk = mode === 0 ? q > 0.4 && q < 0.8 // faces are the same picture each time; effects move: only the peaks
        : top(day60) <= Math.ceil(top(day) * 0.6) + 4 && (top(day) < 40 || top(day60) > Math.ceil(top(day) * 0.3) + 4); // (a nearly dark frame says nothing)
      check(dayOk, `${tag}: by day the day brightness applies (60 %: sum ${(q * 100).toFixed(0)} %, peak ${top(day60)} of ${top(day)})`);
      check(within(off.r, day.r) && within(off.g, day.g) && within(off.b, day.b) && off.sum < day.sum * 0.45,
        `${tag}: night, red off -> night level (max r/g/b ${off.r}/${off.g}/${off.b} vs day ${day.r}/${day.g}/${day.b})`);
      check(off.sum > 0, `${tag}: night, red off -> still drawn`);
      if (day.colour > 0) check(off.colour > 0, `${tag}: night, red off -> colours kept (not red)`);
      check(within(red.r, Math.max(day.r, day.g >> 1, day.b)) && red.sum < day.sum * 0.45,
        `${tag}: night, red on -> night level (max r ${red.r})`);
      if (mode === 0 || menu) check(red.colour === 0, `${tag}: night, red on -> only red (${red.colour} pixels with green/blue)`);
    } catch (e) {
      check(false, `${tag}: exception ${String(e && e.message || e).split("\n")[0]}`);
      return;
    }
  }
  // LEDs: the night level inside the window with night red off too
  M._sim_set_backlight(1, 100); M._sim_set_backlight_night(10);
  M._sim_set_config(100, 1, 4, 0, 22, 7, 30, 0, 0, 0);
  check(M._sim_led_level() === 10, `night level: LEDs use their night level with night red off (got ${M._sim_led_level()})`);
  M._sim_set_config(100, 1, 4, 0, 0, 7, 30, 0, 0, 0);
  check(M._sim_led_level() === 100, `night level: LEDs back to the day level by day (got ${M._sim_led_level()})`);
}

// Pixel Classic and Red must stay pixel for pixel what they were before the hue model (06.12.2026): hashes of all six
// tubes over brightness / night / every side panel / two layouts, taken from the build before the change. Regenerate
// ONLY on purpose (a deliberate change of Classic): node tests/smoke.mjs <sim.js> --write-pixel-ref
const PIXEL_REF = new URL("./fixtures/pixel_classic_red.json", import.meta.url);
function pixelRefHashes(M, idx) {
  const out = {};
  for (const v of [0, 1])
    for (const [bri, night] of [[100, 0], [100, 1], [30, 0]])
      for (const [l, r, lay] of [[1, 4, 0], [2, 3, 0], [5, 0, 1], [3, 5, 2]]) {
        M._sim_set_config(bri, l, r, 1, 0, 7, 100, night, 0, 0);
        M._sim_set_layout(lay);
        M._sim_show(0, idx, 1);
        M._sim_set_variant(v);
        M._sim_restart();
        run(M, 400);
        out[`v${v} bri${bri} night${night} L${l} R${r} lay${lay}`] = hashAll(M);
      }
  M._sim_set_layout(0);
  return out;
}

// OKLab of 0xRRGGBB and the colour difference dE (OKLab distance x 100, ~1 = just noticeable)
function oklab(c) {
  const lin = (v) => { v /= 255; return v <= 0.04045 ? v / 12.92 : Math.pow((v + 0.055) / 1.055, 2.4); };
  const r = lin((c >> 16) & 255), g = lin((c >> 8) & 255), b = lin(c & 255);
  const l = Math.cbrt(0.4122214708 * r + 0.5363325363 * g + 0.0514459929 * b);
  const m = Math.cbrt(0.2119034982 * r + 0.6806995451 * g + 0.1073969566 * b);
  const s = Math.cbrt(0.0883024619 * r + 0.2817188376 * g + 0.6299787005 * b);
  return [0.2104542553 * l + 0.7936177850 * m - 0.0040720468 * s, 1.9779984951 * l - 2.4285922050 * m + 0.4505937099 * s,
    0.0259040371 * l + 0.7827717662 * m - 0.8086757660 * s];
}
const dE = (a, b) => { const p = oklab(a), q = oklab(b); return 100 * Math.hypot(p[0] - q[0], p[1] - q[1], p[2] - q[2]); };
const PIXEL_CLASSIC = [0x82ebff, 0xf0ffff, 0x1e8cc8, 0xbe1e96, 0x283caa, 0x5064eb, 0xff82d7, 0xaa288c]; // PAL in PixelFace.cpp

// Hue family model "dark field, saturated tile" (06.12.2026, after "red has no red digits", "yellow-green has a light
// field"): on all 24 wheel hues the field is as dark as Classic's (seen through the panel look), the tile is saturated,
// its hue is the one picked; 0 red, 60 yellow, 120 green. It no longer has to give Classic back at the Classic hue.
async function pixelModelPhase() {
  const M = await fresh();
  let pidx = -1;
  for (let i = 0; i < M._sim_count(0); i++) if (str(M, M._sim_name(0, i)) === "Pixel") pidx = i;
  const hex = (c) => "#" + (c >>> 0).toString(16).padStart(6, "0");
  const rgb565 = (c) => [((c >> 11) & 31) * 255 / 31, ((c >> 5) & 63) * 255 / 63, (c & 31) * 255 / 31];
  // field = an unlit tile (tube 1, top row: grid offset 3, the digit starts at row 2), as the panel shows it
  const fieldL = () => { const c = rgb565(tube(M, 1)[5 * W + 5]).map((v, ch) => Math.round(look(v, ch)));
    return oklab((c[0] << 16) | (c[1] << 8) | c[2])[0]; };
  const lch = (c) => { const [L, a, b] = oklab(c); return [L, Math.hypot(a, b), (Math.atan2(b, a) * 180 / Math.PI + 360) % 360]; };
  const hsvHue = (c) => { const r = (c >> 16) & 255, g = (c >> 8) & 255, b = c & 255, mx = Math.max(r, g, b), d = mx - Math.min(r, g, b);
    if (!d) return 0; const h = mx === r ? (g - b) / d : mx === g ? 2 + (b - r) / d : 4 + (r - g) / d; return (h * 60 + 360) % 360; };
  const hueDist = (a, b) => { const d = Math.abs(a - b) % 360; return d > 180 ? 360 - d : d; };
  // tolerance 0.03: one RGB565 green step through the panel look (dark teal 0.264 vs the Classic navy 0.241 at 60 %)
  for (const bri of [100, 60]) {
    M._sim_set_config(bri, 1, 4, 1, 0, 7, 100, 0, 0, 0);
    M._sim_show(0, pidx, 1); M._sim_set_variant(0); M._sim_restart(); run(M, 200);
    const classic = fieldL();
    for (let h = 0; h < 360; h += 15) {
      M._sim_pixel_hue(h); run(M, 200);
      const f = fieldL();
      check(f <= classic + 0.03, `pixel model ${h} bri ${bri}: field as dark as Classic's (L ${f.toFixed(3)} vs ${classic.toFixed(3)})`);
    }
    M._sim_show(0, pidx, 1); M._sim_set_variant(2); M._sim_restart(); run(M, 200);
    check(fieldL() <= classic + 0.03, `pixel model Green bri ${bri}: field as dark as Classic's (L ${fieldL().toFixed(3)} vs ${classic.toFixed(3)})`);
  }
  for (let h = 0; h < 360; h += 15) {
    M._sim_pixel_hue(h);
    const m = M._sim_item_variant_swatch(0, pidx, 3, 0) >>> 0, [L, C] = lch(m);
    check(C >= 0.14, `pixel model ${h}: tile ${hex(m)} saturated (OKLCH C ${C.toFixed(3)} >= 0.14)`);
    check(L <= 0.92, `pixel model ${h}: tile ${hex(m)} not washed out (L ${L.toFixed(2)})`);
    // 25 deg: the wheel is spaced in OKLCH between the six pure colours (wheelToOklchHue), 225 -> azure #009dff (HSV 203)
    check(hueDist(hsvHue(m), h) <= 25, `pixel model ${h}: tile ${hex(m)} has the picked hue (HSV ${hsvHue(m).toFixed(0)})`);
    const g = M._sim_pixel_model(h, 0, 4) >>> 0; // the grid colour itself (OKLCH hue h) stays dark
    check(lch(g)[0] < 0.5, `pixel model: grid ${hex(g)} dark`);
  }
  const at = (h) => { M._sim_pixel_hue(h); const m = M._sim_item_variant_swatch(0, pidx, 3, 0) >>> 0; return [(m >> 16) & 255, (m >> 8) & 255, m & 255, hex(m)]; };
  { const [r, g, b, x] = at(0); check(r >= 200 && g < 40 && b < 40, `pixel model: hue 0 is red (${x})`); }
  { const [r, g, b, x] = at(60); check(r >= 180 && g >= 180 && b < 40, `pixel model: hue 60 is yellow (${x})`); }
  { const [r, g, b, x] = at(120); check(g >= 200 && r < 60 && b < 60, `pixel model: hue 120 is green (${x})`); }
  // Classic and Red pixel for pixel as before the model (fixture from the build before the change)
  const M2 = await fresh(); let idx = -1;
  for (let i = 0; i < M2._sim_count(0); i++) if (str(M2, M2._sim_name(0, i)) === "Pixel") idx = i;
  const ref = JSON.parse(readFileSync(PIXEL_REF, "utf8")), now = pixelRefHashes(M2, idx);
  for (const k of Object.keys(ref)) check(now[k] === ref[k], `pixel Classic/Red unchanged: ${k} (hash ${now[k]} != fixture ${ref[k]})`);
}

// Pixel: Red by day at full brightness is exactly Classic at night (same pixels), Green / Yellow keep the Classic
// brightness order of the tiles, and a stored variant past the end (the face once had 15) draws as Classic.
async function pixelPhase() {
  const M = await fresh();
  let idx = -1;
  for (let i = 0; i < M._sim_count(0); i++) if (str(M, M._sim_name(0, i)) === "Pixel") idx = i;
  check(idx >= 0, "pixel: face found");
  if (idx < 0) return;
  check(M._sim_variant_count(0, idx) === 4, `pixel: 4 variants (Classic, Red, Green, Custom) (got ${M._sim_variant_count(0, idx)})`);
  const snap = (v, night) => {
    M._sim_set_config(100, 1, 4, 1, 0, 7, 100, night, 0, 0);
    M._sim_show(0, idx, 1);
    M._sim_set_variant(v);
    run(M, 400);
    const out = []; for (let s = 0; s < 6; s++) out.push(Uint16Array.from(tube(M, s)));
    return out;
  };
  const same = (a, b) => a.every((t, s) => t.every((x, i) => x === b[s][i]));
  const classicNight = snap(0, 1), redDay = snap(1, 0), classicDay = snap(0, 0);
  check(same(classicNight, redDay), "pixel: Red by day == Classic at night (pixel for pixel)");
  check(same(classicDay, snap(15, 0)), "pixel: variant 15 (out of range) draws as Classic");
  check(same(snap(2, 1), classicNight) && same(snap(3, 1), classicNight), "pixel: at night every variant is the night red");
  // brightest lit pixel per variant: Green / Yellow tile is not dimmer than 60 % of Red-scaled expectations and has no blue
  // Green: the main tile is a dark saturated green (green channel dominant, red and blue low, not too light)
  {
    const m = M._sim_item_variant_swatch(0, idx, 2, 0) >>> 0, r = m >> 16, g = (m >> 8) & 255, b = m & 255;
    check(g >= 120 && g <= 200 && r < g / 3 && b < g / 2, `pixel: Green main tile is a dark saturated green (#${m.toString(16)})`);
    check(dE(m, PIXEL_CLASSIC[0]) > 20, `pixel: Green main tile far from Classic cyan (dE ${dE(m, PIXEL_CLASSIC[0]).toFixed(1)})`);
  }
  check(str(M, M._sim_variant_name(0, idx, 3)) === "Custom", `pixel: variant 3 is Custom (got "${str(M, M._sim_variant_name(0, idx, 3))}")`);
}

// Pixel Custom: one hue (colour wheel degrees, UiState::pixel_hue) -> the whole palette; remote "pixel_hue", NVS, menu "Hue"
async function pixelCustomPhase() {
  let M = await fresh();
  let idx = -1;
  for (let i = 0; i < M._sim_count(0); i++) if (str(M, M._sim_name(0, i)) === "Pixel") idx = i;
  const hex = (c) => "#" + (c >>> 0).toString(16).padStart(6, "0");
  const sw = (k) => M._sim_item_variant_swatch(0, idx, 3, k) >>> 0; // 0 main, 1 weekend, 2 shadow
  const lum = (c) => oklab(c)[0];
  check(M._sim_pixel_hue_value() === 280, `pixel custom: default hue 280 (got ${M._sim_pixel_hue_value()})`);
  // default Custom vs Green / Classic / Red: clearly different main tiles
  const green = M._sim_item_variant_swatch(0, idx, 2, 0) >>> 0, cust = sw(0);
  check(dE(cust, green) > 25, `pixel custom: default Custom ${hex(cust)} far from Green ${hex(green)} (dE ${dE(cust, green).toFixed(1)})`);
  check(dE(cust, PIXEL_CLASSIC[0]) > 25, `pixel custom: default Custom far from Classic (dE ${dE(cust, PIXEL_CLASSIC[0]).toFixed(1)})`);
  // 12 hues: different tiles (neighbours 30 deg apart differ), weekend set apart from the weekday tile
  const mains = [], frames = new Set();
  M._sim_set_config(100, 1, 4, 1, 0, 7, 100, 0, 0, 0);
  for (let h = 0; h < 360; h += 30) {
    M._sim_pixel_hue(h);
    check(M._sim_variant() === 3 && str(M, M._sim_name(0, M._sim_count(0) > idx ? idx : 0)) === "Pixel", `pixel custom ${h}: Pixel in Custom`);
    const m = sw(0), w = sw(1);
    mains.push(m);
    check(dE(m, w) > 20, `pixel custom ${h}: weekend ${hex(w)} set apart from the tile ${hex(m)} (dE ${dE(m, w).toFixed(1)})`);
    check(lum(sw(2)) < lum(m) + 0.02 || dE(sw(2), m) > 20, `pixel custom ${h}: shadow ${hex(sw(2))} darker than or distinct from the tile`);
    const seen = run(M, 400);
    check(seen.lit.every(Boolean), `pixel custom ${h}: all six tubes lit`);
    frames.add(hashAll(M));
  }
  check(frames.size === 12, `pixel custom: 12 hues give 12 different screens (got ${frames.size})`);
  for (let i = 0; i < 12; i++) {
    const a = mains[i], b = mains[(i + 1) % 12];
    check(dE(a, b) > 5, `pixel custom: tiles at ${i * 30} and ${((i + 1) % 12) * 30} deg differ (${hex(a)} / ${hex(b)}, dE ${dE(a, b).toFixed(1)})`);
  }
  // remote: wraps into 0..359, reported in the state, switches to Pixel Custom from another face / variant
  M._sim_show(0, 0, 1);
  M._sim_pixel_hue(400);
  let st = JSON.parse(str(M, M._sim_state_json()));
  check(st.pixel_hue === 40 && st.face === "Pixel" && st.variant === 3 && st.mode === "clock", `pixel_hue 400: hue 40, Pixel Custom (state ${JSON.stringify({ h: st.pixel_hue, f: st.face, v: st.variant })})`);
  M._sim_pixel_hue(-15);
  check(JSON.parse(str(M, M._sim_state_json())).pixel_hue === 345, "pixel_hue -15: wraps to 345");
  // {"pixel_hue": 0}: 0 is a hue (red), not "no value"; the palette is redone at once, every command a new screen
  {
    const shots = {};
    for (const h of [0, 60, 120]) { M._sim_pixel_hue(h); run(M, 200); shots[h] = hashAll(M); }
    check(M._sim_pixel_hue_value() === 120 && new Set(Object.values(shots)).size === 3, `pixel_hue 0/60/120: three different screens at once (${JSON.stringify(shots)})`);
    M._sim_pixel_hue(0); run(M, 200);
    check(M._sim_pixel_hue_value() === 0 && hashAll(M) === shots[0], `pixel_hue 0 applies (hue ${M._sim_pixel_hue_value()}, same screen as before)`);
  }
  // web preview hook (Module._sim_set_pixel_hue(state.pixel_hue)): mirrors the hue without
  // switching faces; the running Pixel Custom redraws in it
  if (check(typeof M._sim_set_pixel_hue === "function", "preview hook sim_set_pixel_hue exported")) {
    M._sim_show(0, 0, 1); run(M, 100);
    M._sim_set_pixel_hue(0);
    check(M._sim_pixel_hue_value() === 0 && str(M, M._sim_name(0, 0)) === JSON.parse(str(M, M._sim_state_json())).face,
      "preview hook: sets the hue, keeps the running face");
    M._sim_pixel_hue(280); run(M, 200); const violet = hashAll(M);
    M._sim_set_pixel_hue(0); run(M, 200);
    check(M._sim_pixel_hue_value() === 0 && hashAll(M) !== violet, "preview hook: Pixel Custom redraws at the new hue");
  }
  // LEDs follow the Custom tile
  M._sim_set_backlight(1, 100);
  const ledAt = (h) => { M._sim_pixel_hue(h); run(M, 3000); return M._sim_led(2) >>> 0; };
  const l0 = ledAt(0), l120 = ledAt(120), l240 = ledAt(240);
  check(new Set([l0, l120, l240]).size === 3 && l0 && l120 && l240, `pixel custom: LED colour follows the hue (${hex(l0)} ${hex(l120)} ${hex(l240)})`);
  // NVS: hue and the variant survive save / load; an older stored 3 (Yellow) opens Custom without trouble
  M._sim_nvs_clear();
  M._sim_pixel_hue(135);
  M._sim_ui_save(); M._sim_ui_reset();
  check(M._sim_pixel_hue_value() === 280, "pixel custom NVS: reset brings the default back");
  M._sim_ui_load();
  check(M._sim_pixel_hue_value() === 135, `pixel custom NVS: "pxhue" round trip (got ${M._sim_pixel_hue_value()})`);
  try {
    M._sim_show(0, idx, 1); const seen = run(M, 400);
    check(M._sim_variant() === 3 && seen.lit.every(Boolean), `pixel custom NVS: stored variant 3 shows Custom (variant ${M._sim_variant()})`);
  } catch (e) { check(false, `pixel custom NVS: exception ${e}`); M = await fresh(); }
  M._sim_nvs_clear();
  // menu: "Hue" is listed right after Palette only with Pixel Custom; C steps +15 and the preview follows
  M._sim_set_config(60, 1, 4, 1, 0, 7, 60, 0, 0, 0);
  M._sim_show(0, idx, 1); M._sim_set_variant(0); run(M, 300);
  M._sim_menu_open(2); M._sim_menu_key(2);
  check(M._sim_menu_state() === 4, `pixel menu: with Classic, Palette is followed by Brightness (state ${M._sim_menu_state()})`);
  M._sim_menu_key(3);
  M._sim_pixel_hue(280); run(M, 300);
  M._sim_menu_open(2); M._sim_menu_key(2); run(M, 300);
  check(M._sim_menu_state() === 3, `pixel menu: with Custom, Palette is followed by Hue (state ${M._sim_menu_state()})`);
  const before = hashAll(M);
  M._sim_menu_key(0); M._sim_menu_key(2); run(M, 300);
  check(M._sim_pixel_hue_value() === 295 && hashAll(M) !== before, `pixel menu: C on Hue -> 295, the page redraws (hue ${M._sim_pixel_hue_value()})`);
  M._sim_menu_key(1); M._sim_menu_key(1); run(M, 100);
  check(M._sim_pixel_hue_value() === 265, `pixel menu: B B -> 265 (got ${M._sim_pixel_hue_value()})`);
  M._sim_pixel_hue(350); M._sim_menu_open(3); M._sim_menu_key(0); M._sim_menu_key(2);
  check(M._sim_pixel_hue_value() === 5, `pixel menu: 350 + 15 wraps to 5 (got ${M._sim_pixel_hue_value()})`);
  M._sim_menu_key(3); M._sim_menu_key(3); run(M, 300);
  check(M._sim_menu_active() === 0, "pixel menu: closes");
}

// ---- VFD Red (variant 1, old car stereo): registered like Pixel's variants (name, swatches, backlight); deep red
// segments on a black field (owner); night red = the common night look; variant 0 (Cyan) keeps its teal.
async function vfdRedPhase() {
  const M = await fresh();
  let vi = -1; for (let i = 0; i < M._sim_count(0); i++) if (str(M, M._sim_name(0, i)) === "VFD") vi = i;
  if (!check(vi >= 0, "vfd red: face found")) return;
  check(M._sim_variant_count(0, vi) === 2, `vfd red: VFD has 2 variants (${M._sim_variant_count(0, vi)})`);
  check(str(M, M._sim_variant_name(0, vi, 0)) === "Cyan" && str(M, M._sim_variant_name(0, vi, 1)) === "Red", "vfd red: variants named Cyan / Red");
  const sw = [0, 1, 2].map((k) => M._sim_item_variant_swatch(0, vi, 1, k));
  check(sw[0] === 0xff0000, `vfd red: first swatch is pure red (#${(sw[0] >>> 0).toString(16)})`);
  const c8 = (c) => [((c >> 11) & 31) * 255 / 31, ((c >> 5) & 63) * 255 / 63, (c & 31) * 255 / 31];
  const shot = (v, night) => {
    M._sim_set_config(100, 1, 4, 1, 0, 7, 60, night, 0, 0);
    M._sim_set_backlight(1, 100);
    M._sim_show(0, vi, 1); M._sim_set_variant(v); M._sim_restart(); run(M, 600);
    return [0, 1, 2, 3, 4, 5].map((s) => Uint16Array.from(tube(M, s)));
  };
  for (const v of [0, 1]) {
    const t = shot(v, 0)[1];
    const glass = t[2 * W + 2], lit = t.reduce((b, c) => { const [r, g, bb] = c8(c), [R, G, B] = c8(b); return r + g + bb > R + G + B ? c : b; }, 0);
    const [r, g, b] = c8(lit), [gr, gg, gb] = c8(glass);
    const led = M._sim_led(1), lr = (led >> 16) & 255, lg = (led >> 8) & 255;
    if (v === 0) {
      check(glass === 0, `vfd cyan: glass stays black (${glass})`);
      check(g > r && b > r, `vfd cyan: digits stay teal (${c8(lit).map(Math.round)})`);
      check(lg > lr, `vfd cyan: backlight teal (#${led.toString(16)})`);
    } else {
      const blackShare = t.filter((c) => c === 0).length / t.length;
      check(glass === 0 && blackShare > 0.6, `vfd red: field black, no tinted glass (${[gr, gg, gb].map(Math.round)}, ${(blackShare * 100).toFixed(0)} % black)`);
      // a deep red, not red-orange / pink: raw and through the panel look (black lifts blue-violet, light brightens)
      const hsv = (c) => { const mx = Math.max(...c), d = mx - Math.min(...c); if (!d) return [0, 0];
        const h = mx === c[0] ? (c[1] - c[2]) / d : mx === c[1] ? 2 + (c[2] - c[0]) / d : 4 + (c[0] - c[1]) / d; return [(h * 60 + 360) % 360, d / mx]; };
      const hd = (h) => Math.min(h, 360 - h);
      for (const [what, c] of [["raw", [r, g, b]], ["panel", [r, g, b].map((v, ch) => look(v, ch))]]) {
        const [h, sat] = hsv(c);
        check(r > 200 && hd(h) <= 10 && sat >= 0.85, `vfd red: digits deep red (${what}: ${c.map(Math.round)}, hue ${h.toFixed(0)}, sat ${sat.toFixed(2)})`);
      }
      check(lr > 0 && lg === 0 && ((led & 255) === 0), `vfd red: backlight deep red (#${led.toString(16)})`);
    }
  }
  const n = shot(1, 1)[1], n0 = shot(0, 1)[1];
  check(n[2 * W + 2] === 0, "vfd red: night red, glass black (the dim digits keep their contrast)");
  check(n.every((c) => (c & 0x07ff) === 0), "vfd red: night red, only red");
  check(n.every((c, i) => c === n0[i]), "vfd red: night red, the common night look of every variant (= Cyan at night)");
}

// ---- Face layouts (UiState::layout): the face draws six logical slots [L][H][H][M][M][R], the base puts them on the
// tubes: sides = as is, left = [L][R][H][H][M][M], right = [H][H][M][M][L][R]. Every face in left / right must be exactly
// the sides picture with its tubes moved; a change on the fly leaves no stale tube.
async function layoutPhase() {
  const LNAME = ["sides", "left", "right"];
  const SLOT_ON_TUBE = [[0, 1, 2, 3, 4, 5], [0, 5, 1, 2, 3, 4], [1, 2, 3, 4, 0, 5]]; // [layout][tube] -> slot
  const snapM = (M) => [0, 1, 2, 3, 4, 5].map((s) => Uint16Array.from(tube(M, s)));
  const eq = (a, b) => a.every((x, i) => x === b[i]);
  const faces = []; { const M = await fresh(); for (let i = 0; i < M._sim_count(0); i++) faces.push(str(M, M._sim_name(0, i))); }
  const shot = async (idx, lay, night = 0) => {
    const M = await fresh();
    M._sim_set_config(100, 1, 4, 1, 0, 7, 60, night, 0, 0); // date left, week right
    M._sim_set_layout(lay); M._sim_show(0, idx, 1); run(M, 600);
    return { M, s: snapM(M) };
  };
  for (let idx = 0; idx < faces.length; idx++) {
    const ref = (await shot(idx, 0)).s;
    for (const lay of [1, 2]) {
      const { M, s } = await shot(idx, lay);
      const bad = s.map((t, k) => (eq(t, ref[SLOT_ON_TUBE[lay][k]]) ? -1 : k)).filter((k) => k >= 0);
      check(bad.length === 0, `layout ${faces[idx]} ${LNAME[lay]}: every tube is the sides picture moved (wrong tubes: ${bad})`);
      check(JSON.parse(str(M, M._sim_state_json())).layout === lay, `layout ${faces[idx]} ${LNAME[lay]}: state report has "layout": ${lay}`);
    }
  }
  // on the fly: sides -> left -> right -> sides, each step equals a fresh start in that layout
  for (const face of ["Neon", "CRT", "Pixel"]) {
    const idx = faces.indexOf(face);
    const refs = [];
    for (const lay of [0, 1, 2]) refs.push((await shot(idx, lay)).s);
    const { M } = await shot(idx, 0);
    for (const lay of [1, 2, 0]) {
      M._sim_set_layout(lay); run(M, 400);
      const s = snapM(M);
      check(s.every((t, k) => eq(t, refs[lay][k])), `layout ${face}: switched on the fly to ${LNAME[lay]}, no stale tube`);
    }
  }
  // menu: the Layout page (Menu::face_layout = state 7) shows Left / Sides / Right in that order (stored values stay
  // 0 sides, 1 left, 2 right): from Sides one step back is Left, one step on is Right; the face comes back in it
  {
    const idx = faces.indexOf("Neon");
    const refLeft = (await shot(idx, 1)).s;
    {
      const { M } = await shot(idx, 0);
      M._sim_menu_open(7); M._sim_menu_key(0); M._sim_menu_key(2);
      check(JSON.parse(str(M, M._sim_state_json())).layout === 2, "layout menu: C on the Layout page steps Sides -> Right");
      M._sim_menu_key(2);
      check(JSON.parse(str(M, M._sim_state_json())).layout === 1, "layout menu: and Right -> Left (wraps)");
    }
    const { M } = await shot(idx, 0);
    M._sim_menu_open(7);
    check(M._sim_menu_state() === 7, `layout menu: the Layout page opens (state ${M._sim_menu_state()})`);
    M._sim_menu_key(0); M._sim_menu_key(1);
    check(JSON.parse(str(M, M._sim_state_json())).layout === 1, "layout menu: B on the Layout page steps Sides -> Left");
    M._sim_menu_key(3); M._sim_menu_key(3); run(M, 600);
    check(M._sim_menu_active() === 0 && snapM(M).every((t, k) => eq(t, refLeft[k])), "layout menu: after the menu the face is in the left layout");
    M._sim_set_layout(0);
  }
  // night red: the same permutation
  {
    const idx = faces.indexOf("Neon");
    const ref = (await shot(idx, 0, 1)).s, s = (await shot(idx, 2, 1)).s;
    check(s.every((t, k) => eq(t, ref[SLOT_ON_TUBE[2][k]])), "layout Neon right, night red: tubes moved, colours kept");
  }
}

// ---- Aurora: no meteor any more (owner, 2026-12). The curtains and the twinkle change slowly; the meteor was a fast
// streak that lit dozens of pixels from one 100 ms frame to the next (up to 75 with the meteor, 2 without, measured).
async function auroraPhase() {
  const M = await fresh();
  let idx = -1; for (let i = 0; i < M._sim_count(1); i++) if (str(M, M._sim_name(1, i)) === "Aurora") idx = i;
  if (!check(idx >= 0, "aurora: the effect is registered")) return;
  M._sim_set_config(100, 1, 4, 1, 0, 7, 100, 0, 0, 0);
  M._sim_show(1, idx, 1);
  const lum = (v) => (v >> 11) * 8 + ((v >> 5) & 63) * 4 + (v & 31) * 8;
  let prev = null, worst = 0;
  for (let t = 0; t < 40000; t += 20) {
    vnow += 20; M._sim_tick();
    if (t % 100) continue;
    const cur = [0, 1, 2, 3, 4, 5].map((s) => Uint16Array.from(tube(M, s)));
    if (prev && t > 1000) {
      let n = 0;
      for (let s = 0; s < 6; s++) for (let i = 0; i < W * H; i++) if (lum(cur[s][i]) - lum(prev[s][i]) > 150) n++;
      if (n > worst) worst = n;
    }
    prev = cur;
  }
  check(worst <= 10, `aurora: no meteor streak in 40 s (most pixels flaring up between two frames: ${worst})`);
}

const t0 = Date.now();

if (opt("write-pixel-ref")) {
  const M = await fresh(); let idx = -1;
  for (let i = 0; i < M._sim_count(0); i++) if (str(M, M._sim_name(0, i)) === "Pixel") idx = i;
  writeFileSync(PIXEL_REF, JSON.stringify(pixelRefHashes(M, idx), null, 1) + "\n");
  console.log("written " + PIXEL_REF.pathname); process.exit(0);
}

// ---- Calendar side panel (owner, 2026-12): in every face the month grid fills the tube (>= 85 % of its height), today's
// cell stands out from a past and from a coming day, past days stay readable (>= ~55 % of a coming day's brightness)
// but quieter, and the panel is redrawn right when the day / month changes.
const CALENDAR_FACES = ["LED", "CRT", "VFD", "Thin", "Neon"]; // faces with a reworked calendar (the rest join as they are redone)
async function calendarPhase() {
  const luma = (v) => Math.max(((v >> 11) & 31) * 255 / 31, ((v >> 5) & 63) * 255 / 63, (v & 31) * 255 / 31);
  const at = (M, y, mo, d, h, mi, sec) => { const wd = new Date(y, mo - 1, d).getDay() + 1; M._sim_set_time(y, mo, d, wd, h, mi, sec); };
  const tick = (M, ms, onSec) => { for (let t = 0; t < ms; t += 20) { vnow += 20; if (onSec && (t + 20) % 1000 === 0) onSec(); M._sim_tick(); } };
  const shot = async (idx, y, mo, d, h = 12, mi = 30, sec = 0) => {
    const M = await fresh();
    M._sim_set_config(100, 5, 5, 0, 0, 0, 100, 0, 0, 0); // calendar on both sides, no night window
    at(M, y, mo, d, h, mi, sec); M._sim_show(0, idx, 1); tick(M, 600);
    return { M, t: Uint16Array.from(tube(M, 0)) };
  };
  const COLX = (c) => 2 + c * 19 + (c >= 5 ? 2 : 0); // ClockFaceBase::calendarColX
  const strip = (c) => [COLX(c) - 2, COLX(c) + 17];
  const changed = (a, b, c, y0 = 60) => { // pixels in column c's strip below the header that differ clearly
    const [x0, x1] = strip(c); let n = 0;
    for (let y = y0; y < H; y++) for (let x = x0; x < x1; x++) if (Math.abs(luma(a[y * W + x]) - luma(b[y * W + x])) >= 48) n++;
    return n;
  };
  const faces = []; { const M = await fresh(); for (let i = 0; i < M._sim_count(0); i++) faces.push(str(M, M._sim_name(0, i))); }
  for (const face of CALENDAR_FACES) {
    const idx = faces.indexOf(face);
    if (!check(idx >= 0, `calendar ${face}: face exists`)) continue;
    // 1. height: rows with content (>= 2 px clearly brighter than the row's own background) span >= 85 % of the tube
    for (const [y, mo, d] of [[2026, 8, 19], [2026, 12, 6], [2027, 2, 10]]) {
      const { t } = await shot(idx, y, mo, d);
      let first = -1, last = -1;
      for (let yy = 0; yy < H; yy++) {
        const hist = new Map(); let mode = 0, best = 0;
        for (let x = 0; x < W; x++) { const l = luma(t[yy * W + x]) | 0; const k = (hist.get(l) || 0) + 1; hist.set(l, k); if (k > best) { best = k; mode = l; } }
        let n = 0; for (let x = 0; x < W; x++) if (luma(t[yy * W + x]) > mode + 24) n++;
        if (n >= 2) { if (first < 0) first = yy; last = yy; }
      }
      const span = first < 0 ? 0 : last - first + 1;
      check(span >= 0.85 * H, `calendar ${face} ${y}-${mo}: the grid fills the tube (${span} of ${H} px high, rows ${first}..${last})`);
    }
    // 2. today stands out: Aug 19 2026 is a Wednesday (column 2); in that column only the 19 differs between
    //    today = 19 and today = 20 (19 past) / today = 18 (19 coming)
    const A = (await shot(idx, 2026, 8, 19)).t, P = (await shot(idx, 2026, 8, 20)).t, F = (await shot(idx, 2026, 8, 18)).t;
    const vsPast = changed(A, P, 2), vsFut = changed(A, F, 2);
    check(vsPast >= 60, `calendar ${face}: today differs clearly from a past day (${vsPast} px)`);
    check(vsFut >= 60, `calendar ${face}: today differs clearly from a coming day (${vsFut} px)`);
    // 3. past days readable but quieter: brightest pixels of the Monday numbers 3/10/17 (past) vs 24/31 (coming)
    {
      const [x0, x1] = strip(0), rowsLit = [];
      for (let y = 60; y < H; y++) { let m = 0; for (let x = x0; x < x1; x++) m = Math.max(m, luma(A[y * W + x])); rowsLit.push([y, m]); }
      const bg = Math.min(...rowsLit.map((r) => r[1]));
      let groups = []; let cur = null;
      for (const [y, m] of rowsLit) {
        if (m > bg + 40) { if (!cur || y - cur.end > 3) { cur = { start: y, end: y, peak: 0 }; groups.push(cur); } cur.end = y; cur.peak = Math.max(cur.peak, m); }
      }
      groups = groups.filter((g) => g.end - g.start >= 8); // numbers only (VFD draws a 3 px bar under each)
      if (check(groups.length === 5, `calendar ${face}: five Monday numbers found in column 0 (${groups.map((g) => g.start + "-" + g.end).join(" ")})`)) {
        const past = Math.max(...groups.slice(0, 3).map((g) => g.peak)) - bg, fut = Math.min(...groups.slice(3).map((g) => g.peak)) - bg;
        const ratio = past / fut;
        check(ratio >= 0.55 && ratio <= 0.92, `calendar ${face}: past days at ${(ratio * 100).toFixed(0)} % of coming ones (55..92 %)`);
      }
    }
    // 4. redraw on the day change and the month change: the running face equals a fresh start on the new day
    for (const [y, mo, d, y2, mo2, d2] of [[2026, 8, 19, 2026, 8, 20], [2026, 8, 31, 2026, 9, 1]]) {
      const { M } = await shot(idx, y, mo, d, 23, 59, 58);
      let sec = 58;
      tick(M, 3000, () => { sec++; if (sec >= 60) at(M, y2, mo2, d2, 0, 0, sec - 60); else at(M, y, mo, d, 23, 59, sec); });
      const ref = (await shot(idx, y2, mo2, d2, 0, 0, 1)).t;
      const t = tube(M, 0); let diff = 0;
      for (let i = 0; i < t.length; i++) if (t[i] !== ref[i]) diff++;
      check(diff === 0, `calendar ${face}: redrawn after ${y}-${mo}-${d} -> ${mo2}-${d2} (${diff} px differ from a fresh start)`);
    }
  }
}

await calendarPhase();
await ledPhase();
await pixelPhase();
await pixelModelPhase();
await pixelCustomPhase();
await nightLevelPhase();
await itemsPhase();
await menuPhase();
await jellyPhase();
await vfdRedPhase();
await layoutPhase();
await auroraPhase();
if (SHEET) { writeSheet(SHEET); console.log(`contact sheet: ${SHEET} (${sheetTiles.length} tiles)`); }
console.log(`${checks} checks, ${failures.length} failed, ${((Date.now() - t0) / 1000).toFixed(1)} s`);
process.exit(failures.length ? 1 : 0);
