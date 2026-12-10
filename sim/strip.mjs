// Frame strip of an item with its backlight glow: N snapshots of the six tubes (downscaled) one after another.
//
//   node sim/strip.mjs <pr1sim.js> <out.png> --effect Fire [--variant 0] [--frames 10] [--every 250] [--cols 2]
//        [--warmup 3000] [--bl 100] [--until-led 5]
//
// Virtual clock (no real sleeping). --until-led T: run (up to 120 s of sim time) until the LED of tube T lights up
// (e.g. Rocket: the hot asteroid arrives on tube 5), then start capturing from 600 ms before. Prints the LED values
// of every frame (8 bit, after the master level) so the rise and fall can be read as numbers too.
import { createRequire } from "module";
import path from "path";
import { writePng, drawGlow } from "./preview.mjs";

let vnow = 1_000_000;
Object.defineProperty(globalThis, "performance", { value: { now: () => vnow }, configurable: true, writable: true });
const args = process.argv.slice(2);
const [simPath, outPath] = args;
const opt = {};
for (let i = 2; i < args.length; i += 2) opt[args[i].replace(/^--/, "")] = args[i + 1];
const require = createRequire(import.meta.url);
const M = await require(path.resolve(simPath))({ print: () => {}, printErr: () => {} });
M._sim_init(+(opt.seed ?? 12345));
const d = new Date(2026, 10, 16, 14, 4, 5);
M._sim_set_time(d.getFullYear(), d.getMonth() + 1, d.getDate(), d.getDay() + 1, 14, 4, 5);
M._sim_set_config(60, 1, 4, 1, 0, 7, 60, 0, 0, 0);
M._sim_set_backlight(1, +(opt.bl ?? 100));
const names = (m) => Array.from({ length: M._sim_count(m) }, (_, i) => M.UTF8ToString(M._sim_name(m, i)));
const mode = opt.face ? 0 : 1, idx = names(mode).findIndex((n) => n.toLowerCase() === (opt.face || opt.effect).toLowerCase());
M._sim_show(mode, idx, 1);
if (opt.variant !== undefined) M._sim_set_variant(+opt.variant);
const W = 135, H = 240, DS = 3, tw = W / DS, th = H / DS, gap = 12, GH = 10, PAD = 10;
const tick = (ms) => { for (let t = 0; t < ms; t += 20) { vnow += 20; M._sim_tick(); } };
const hist = [];
if (opt["until-led"] !== undefined) {
  const T = +opt["until-led"];
  for (let t = 0; t < 120000; t += 20) { vnow += 20; M._sim_tick(); hist.push(null); if ((M._sim_led(T) >>> 0) > 0) break; }
  // rewind is not possible: capture starts now, the asteroid is already entering (LED just lit)
} else tick(+(opt.warmup ?? 3000));

const frames = [], every = +(opt.every ?? 250), N = +(opt.frames ?? 10);
for (let f = 0; f < N; f++) {
  const tubes = [];
  for (let s = 0; s < 6; s++) { const p = M._sim_fb(s) >> 1; tubes.push(Uint16Array.from(M.HEAPU16.subarray(p, p + W * H))); }
  frames.push({ tubes, leds: [0, 1, 2, 3, 4, 5].map((t) => M._sim_led(t) >>> 0) });
  console.log(((f * every) / 1000).toFixed(2) + " s", frames[f].leds.map((c) => c.toString(16).padStart(6, "0")).join(" "));
  tick(every);
}
const cols = +(opt.cols ?? 2), rows = Math.ceil(N / cols);
const fw = 6 * tw + 5 * gap, fh = th + 2 * GH;
const CW = PAD * 2 + cols * fw + (cols - 1) * 20, CH = PAD * 2 + rows * fh + (rows - 1) * 6;
const rgb = Buffer.alloc(CW * CH * 3, 6);
const PG = [0.09, 0.09, 0.20];
const look = (v, ch) => 255 * (PG[ch] + (1 - PG[ch]) * Math.pow(v / 255, 0.65));
frames.forEach((fr, n) => {
  const ox = PAD + (n % cols) * (fw + 20), oy = PAD + Math.floor(n / cols) * (fh + 6);
  drawGlow(rgb, CW, CH, fr.leds, [0, 1, 2, 3, 4, 5].map((s) => ox + s * (tw + gap) + tw / 2), oy, tw, th, GH);
  fr.tubes.forEach((t, s) => {
    const x0 = ox + s * (tw + gap);
    for (let y = 0; y < th; y++) for (let x = 0; x < tw; x++) {
      let r = 0, g = 0, b = 0;
      for (let dy = 0; dy < DS; dy++) for (let dx = 0; dx < DS; dx++) {
        const v = t[(y * DS + dy) * W + x * DS + dx];
        r += ((v >> 11) & 31) * 255 / 31; g += ((v >> 5) & 63) * 255 / 63; b += (v & 31) * 255 / 31;
      }
      const o = ((oy + y) * CW + x0 + x) * 3;
      rgb[o] = look(r / (DS * DS), 0); rgb[o + 1] = look(g / (DS * DS), 1); rgb[o + 2] = look(b / (DS * DS), 2);
    }
  });
});
writePng(outPath, rgb, CW, CH);
console.log(`${outPath} ${CW}x${CH}`);
