// Shared helpers of the command line previews (render.mjs, strip.mjs, tests/smoke.mjs): PNG writer and the LED glow
// around a display, drawn the way the web preview does (web preview, paintGlow).
import { writeFileSync } from "fs";
import { deflateSync } from "zlib";

const crcT = new Int32Array(256).map((_, n) => { let c = n; for (let k = 0; k < 8; k++) c = c & 1 ? 0xedb88320 ^ (c >>> 1) : c >>> 1; return c; });
const crc = (b) => { let c = -1; for (const x of b) c = crcT[(c ^ x) & 255] ^ (c >>> 8); return (c ^ -1) >>> 0; };
function chunk(t, data) {
  const len = Buffer.alloc(4); len.writeUInt32BE(data.length);
  const td = Buffer.concat([Buffer.from(t), data]);
  const c = Buffer.alloc(4); c.writeUInt32BE(crc(td));
  return Buffer.concat([len, td, c]);
}
export function writePng(file, rgb, w, h) {
  const raw = Buffer.alloc((w * 3 + 1) * h);
  for (let y = 0; y < h; y++) rgb.copy(raw, y * (w * 3 + 1) + 1, y * w * 3, (y + 1) * w * 3);
  const ihdr = Buffer.alloc(13); ihdr.writeUInt32BE(w, 0); ihdr.writeUInt32BE(h, 4); ihdr[8] = 8; ihdr[9] = 2;
  writeFileSync(file, Buffer.concat([Buffer.from([137, 80, 78, 71, 13, 10, 26, 10]), chunk("IHDR", ihdr), chunk("IDAT", deflateSync(raw)), chunk("IEND", Buffer.alloc(0))]));
}

// A rear-facing LED produces a diffuse halo outside the opaque panel.
// Keep the falloff in sync with the browser preview.
export function drawGlow(rgb, CW, CH, leds, cx, top, tw, th, radius) {
  for (let t = 0; t < leds.length; t++) {
    const c = leds[t] >>> 0;
    if (!c) continue;
    const col = [16, 8, 0].map(shift => 255 * Math.pow(((c >> shift) & 255) / 255, 1 / 2.2));
    for (let y = Math.max(0, top - radius); y < Math.min(CH, top + th + radius); y++) {
      const dy = Math.max(0, Math.abs(y + 0.5 - top - th / 2) - th / 2);
      for (let x = Math.max(0, cx[t] - tw / 2 - radius); x < Math.min(CW, cx[t] + tw / 2 + radius); x++) {
        const dx = Math.max(0, Math.abs(x + 0.5 - cx[t]) - tw / 2);
        const d = Math.hypot(dx, dy);
        if (!d || d >= radius) continue;
        const alpha = 0.72 * (1 - d / radius) ** 2;
        const o = (y * CW + x) * 3;
        for (let k = 0; k < 3; k++) rgb[o + k] = Math.min(255, rgb[o + k] + col[k] * alpha);
      }
    }
  }
}
