// Renders the six tubes of the simulator to a PNG, from the command line (no browser needed).
// Lets you (and agents) look at a face / effect / side panel / menu right after `sim/build.ps1`.
//
//   node sim/render.mjs <pr1sim.js> <out.png> [options]
//     --face Pixel | --effect Waves      what to show (default: first face)
//     --time 2026-11-16T23:04:05         clock time (local, default: now)
//     --left date --right week           side panels (names as in UiState::infoName / the web remote)
//     --layout sides|left|right          where the side panels sit (0|1|2, the "layout" command)
//     --bri 60 --night 1                 brightness %, force night red
//     --twelve 1 --blank0 1
//     --ms 1500                          run the animation this long before the snapshot (effects)
//     --speed 100                        effect speed in % (25..300), like the remote's slider
//     --gap phys|0|<px>                  gap drawn between tubes (default: the physical gap, like the preview)
//     --variant 2                        variant (colour theme) of the item, 0-based (see itemVariantCount)
//     --hue 280                          Pixel Custom at this colour wheel hue 0..359 (like {"pixel_hue": 280})
//     --scale 1                          integer upscale
//     --leds 1                           draw the backlight halo around each display (the level is --bl, default 60 %)
//     --panel 1                          look of the real IPS tubes (black glows blue-violet, lights brighter), like the web preview
//     --guest 0|1 --guestx 700 --guesty 120   Rocket: send a bolide (0) / satellite (1) now (test hook) and snapshot when it reaches canvas x
//     --menu <state>  --menu-keys "C,C,B" open the menu at a state and press keys (if the build has sim_menu_*)
//
// Node from emsdk works: <emsdk>/node/<ver>/bin/node
import { createRequire } from "module";
import { writeFileSync } from "fs";
import { deflateSync } from "zlib";
import path from "path";
import { drawGlow } from "./preview.mjs";

const args = process.argv.slice(2);
if (args.length < 2) {
  console.error("usage: node sim/render.mjs <pr1sim.js> <out.png> [--face X|--effect X] [--time ISO] ...");
  process.exit(2);
}
const [simPath, outPath] = args;
const opt = {};
for (let i = 2; i < args.length; i++) {
  const k = args[i].replace(/^--/, "");
  opt[k] = args[i + 1];
  i++;
}

const require = createRequire(import.meta.url);
const createPR1Sim = require(path.resolve(simPath));
const M = await createPR1Sim();
const W = M._sim_width(), H = M._sim_height();
M._sim_init(12345);

const INFO = [];
for (let k = 0; k < 32; k++) {
  const n = M.UTF8ToString(M._sim_info_name(k));
  if (!n || n === "?" || (k > 0 && n === INFO[0])) break;
  INFO.push(n);
}
const ALIAS = { off: 0, date: 1, weekday: 2, seconds: 3, week: 4 };
// Panel look, same constants as the web preview
const PANEL_GLOW = [0.09, 0.09, 0.20], PANEL_GAMMA = 0.65;
function look(v, ch) {
  return opt.panel && opt.panel !== "0" ? 255 * (PANEL_GLOW[ch] + (1 - PANEL_GLOW[ch]) * Math.pow(v / 255, PANEL_GAMMA)) : v;
}

function infoIdx(v, def) {
  if (v === undefined) return def;
  if (/^\d+$/.test(v)) return +v;
  const i = INFO.findIndex((n) => n.toLowerCase() === v.toLowerCase());
  if (i >= 0) return i;
  if (v in ALIAS) return ALIAS[v];
  throw new Error(`unknown side panel "${v}", known: ${INFO.join(", ")}`);
}

const d = opt.time ? new Date(opt.time) : new Date();
M._sim_set_time(d.getFullYear(), d.getMonth() + 1, d.getDate(), d.getDay() + 1, d.getHours(), d.getMinutes(), d.getSeconds());
M._sim_set_config(+(opt.bri ?? 60), infoIdx(opt.left, 1), infoIdx(opt.right, 4), 1, 0, 7, +(opt.nlvl ?? 60),
  +(opt.night ?? 0), +(opt.twelve ?? 0), +(opt.blank0 ?? 0));
if (opt.layout !== undefined) {
  if (!M._sim_set_layout) throw new Error("this build has no sim_set_layout");
  const L = { sides: 0, left: 1, right: 2 }[String(opt.layout).toLowerCase()] ?? +opt.layout;
  M._sim_set_layout(L);
}
if (opt.leds && opt.leds !== "0") M._sim_set_backlight(1, +(opt.bl ?? 60));
if (opt.speed && M._sim_set_speed) M._sim_set_speed(+opt.speed); // effect speed in % (25..300)

const names = (m) => Array.from({ length: M._sim_count(m) }, (_, i) => M.UTF8ToString(M._sim_name(m, i)));
let mode = 0, idx = 0;
if (opt.effect) { mode = 1; idx = names(1).findIndex((n) => n.toLowerCase() === opt.effect.toLowerCase()); }
if (opt.face) { mode = 0; idx = names(0).findIndex((n) => n.toLowerCase() === opt.face.toLowerCase()); }
if (idx < 0) throw new Error(`unknown item, faces: ${names(0)}, effects: ${names(1)}`);
M._sim_show(mode, idx, 1);
if (opt.variant !== undefined) {
  if (!M._sim_set_variant) throw new Error("this build has no sim_set_variant");
  M._sim_set_variant(+opt.variant);
}
if (opt.hue !== undefined) { // Pixel Custom at this colour wheel hue (the remote's "pixel_hue")
  if (!M._sim_pixel_hue) throw new Error("this build has no sim_pixel_hue");
  M._sim_pixel_hue(+opt.hue);
}


const sleep = (ms) => new Promise((r) => setTimeout(r, ms));
if (opt.guest !== undefined) {
  M._sim_test(1, +opt.guest, +(opt.guesty ?? 120));
  const gx = +(opt.guestx ?? 700), tg = Date.now();
  while (Date.now() - tg < 40000) {
    M._sim_tick(); await sleep(10);
    const x = M._sim_probe(0);
    if (x > -1e8 && x <= gx) break;
  }
}
const runMs = +(opt.ms ?? (mode ? 1500 : 300));
const t0 = Date.now();
while (Date.now() - t0 < runMs) { M._sim_tick(); await sleep(10); }

if (opt.menu !== undefined) {
  if (!M._sim_menu_open) throw new Error("this build has no sim_menu_open");
  M._sim_menu_open(+opt.menu);
  for (const key of (opt["menu-keys"] || "").split(",").filter(Boolean)) {
    M._sim_menu_key("ABCD".indexOf(key.trim().toUpperCase()));
  }
  for (let i = 0; i < 20; i++) { M._sim_tick(); await sleep(10); }
}

const shots = [];
const snapTubes = () => [0, 1, 2, 3, 4, 5].map((s) => { const p = M._sim_fb(s) >> 1; return Uint16Array.from(M.HEAPU16.subarray(p, p + W * H)); });
shots.push(snapTubes());

// compose
const gap = opt.gap === undefined || opt.gap === "phys" ? (M._sim_gap ? M._sim_gap() : 68) : +opt.gap;
const scale = Math.max(1, +(opt.scale ?? 1));
const LEDS = opt.leds && opt.leds !== "0", PAD = LEDS ? 40 : 8;
const ROW = H + PAD * 2;
const CW = PAD * 2 + 6 * W + 5 * gap, CH = PAD * 2 + H + (shots.length - 1) * ROW;
const rgb = Buffer.alloc(CW * CH * 3, 8);
if (LEDS) drawGlow(rgb, CW, CH, [0, 1, 2, 3, 4, 5].map((t) => M._sim_led(t)), [0, 1, 2, 3, 4, 5].map((s) => PAD + s * (W + gap) + W / 2), PAD, W, H, PAD);
for (let r = 0; r < shots.length; r++) for (let s = 0; s < 6; s++) {
  const fb = shots[r][s];
  const x0 = PAD + s * (W + gap), y0 = PAD + r * ROW;
  for (let y = 0; y < H; y++)
    for (let x = 0; x < W; x++) {
      const c = fb[y * W + x], o = ((y0 + y) * CW + x0 + x) * 3;
      rgb[o] = look(((c >> 11) & 31) * 255 / 31, 0); rgb[o + 1] = look(((c >> 5) & 63) * 255 / 63, 1); rgb[o + 2] = look((c & 31) * 255 / 31, 2);
    }
}
// PNG encode
const OW = CW * scale, OH = CH * scale;
const raw = Buffer.alloc((OW * 3 + 1) * OH);
for (let y = 0; y < OH; y++) {
  raw[y * (OW * 3 + 1)] = 0;
  for (let x = 0; x < OW; x++) {
    const si = ((y / scale | 0) * CW + (x / scale | 0)) * 3, di = y * (OW * 3 + 1) + 1 + x * 3;
    raw[di] = rgb[si]; raw[di + 1] = rgb[si + 1]; raw[di + 2] = rgb[si + 2];
  }
}
const crcT = new Int32Array(256).map((_, n) => { let c = n; for (let k = 0; k < 8; k++) c = c & 1 ? 0xedb88320 ^ (c >>> 1) : c >>> 1; return c; });
const crc = (b) => { let c = -1; for (const x of b) c = crcT[(c ^ x) & 255] ^ (c >>> 8); return (c ^ -1) >>> 0; };
const chunk = (t, data) => {
  const len = Buffer.alloc(4); len.writeUInt32BE(data.length);
  const td = Buffer.concat([Buffer.from(t), data]);
  const c = Buffer.alloc(4); c.writeUInt32BE(crc(td));
  return Buffer.concat([len, td, c]);
};
const ihdr = Buffer.alloc(13);
ihdr.writeUInt32BE(OW, 0); ihdr.writeUInt32BE(OH, 4); ihdr[8] = 8; ihdr[9] = 2;
writeFileSync(outPath, Buffer.concat([Buffer.from([137, 80, 78, 71, 13, 10, 26, 10]), chunk("IHDR", ihdr),
  chunk("IDAT", deflateSync(raw)), chunk("IEND", Buffer.alloc(0))]));
console.log(`${outPath} ${OW}x${OH} (${mode ? "effect" : "face"} ${names(mode)[idx]}${M._sim_variant ? " variant " + M._sim_variant() : ""}, side panels: ${INFO.join("/")})`);
