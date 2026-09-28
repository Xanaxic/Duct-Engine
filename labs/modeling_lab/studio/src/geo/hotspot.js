// Hotspot texturing (Source 2 Hammer). A trim sheet carries rectangles ("hotspots"); each face is measured in its
// own plane and mapped into the rectangle that fits its size and shape best. Walls get panels, doors get the door
// panel, jambs and ledges get trims that run along their length. No manual UV work.
import { cross, dot, faceNormal, norm } from './mesh.js';

// The sheet covers 8 m x 8 m (1 UV unit = 8 m). Rects are [u0, v0, u1, v1], v up. Strips span the full width
// so they can repeat along U with plain texture wrapping.
export const SHEET_METERS = 8;
export const TRIM_SHEET = [
  { name: 'Panel XL', rect: [0.00, 0.50, 0.50, 1.00] },
  { name: 'Panel', rect: [0.50, 0.75, 0.75, 1.00] },
  { name: 'Plate', rect: [0.75, 0.875, 0.875, 1.00] },
  { name: 'Small Plate', rect: [0.875, 0.9375, 0.9375, 1.00] },
  { name: 'Panel Wide', rect: [0.625, 0.625, 0.875, 0.75] },
  { name: 'Door', rect: [0.50, 0.50, 0.625, 0.75] },
  { name: 'Panel Tall', rect: [0.875, 0.50, 1.00, 0.9375] },
  { name: 'Band 1 m', rect: [0.00, 0.375, 1.00, 0.50], strip: true },
  { name: 'Trim 50', rect: [0.00, 0.3125, 1.00, 0.375], strip: true },
  { name: 'Trim 25', rect: [0.00, 0.28125, 1.00, 0.3125], strip: true },
  { name: 'Trim 16', rect: [0.00, 0.26, 1.00, 0.28], strip: true },
  { name: 'Trim 8', rect: [0.00, 0.25, 1.00, 0.26], strip: true },
].map(r => ({ ...r, size: [(r.rect[2] - r.rect[0]) * SHEET_METERS, (r.rect[3] - r.rect[1]) * SHEET_METERS] }));

// Face frame in its plane. Walls keep V up (doors stay upright); thin faces and floors run U along the long side.
function faceFrame(W, face) {
  const n = faceNormal({ v: W }, face);
  const flat = Math.abs(n[2]) > 0.9;
  let u = norm(cross(flat ? [0, 1, 0] : [0, 0, 1], n)), v = norm(cross(n, u));
  const measure = () => {
    const us = face.v.map(i => dot(W[i], u)), vs = face.v.map(i => dot(W[i], v));
    return [Math.max(...us) - Math.min(...us), Math.max(...vs) - Math.min(...vs)];
  };
  let [w, h] = measure();
  if (h > w && (flat || h > w * 2.5)) { [u, v] = [v, u.map(x => -x)]; [w, h] = measure(); }
  return { u, v, w, h };
}

// Best rectangle for a face of w x h meters. Strips: long thin faces, matched on height. Panels: aspect then size.
export function pickHotspot(w, h, sheet = TRIM_SHEET) {
  let best = null;
  for (const r of sheet) {
    let cost;
    if (r.strip) {
      if (w < h * 2.5) continue;
      cost = Math.abs(Math.log(h / r.size[1])) * 2;
    } else {
      if (w > h * 4 && h < 0.6) continue; // trims read better than a squashed panel on thin faces
      cost = Math.abs(Math.log((w / h) / (r.size[0] / r.size[1]))) * 2 + Math.abs(Math.log(Math.max(w, h) / Math.max(...r.size)));
    }
    if (!best || cost < best.cost) best = { r, cost };
  }
  return best?.r || sheet[0];
}

// UVs for one face. Panels fill their rectangle; strips fill the band height and repeat along the length at the
// texel density that height implies (so a 16 cm trim on a 4 m ledge repeats instead of stretching).
export function hotspotUV(W, face, sheet = TRIM_SHEET) {
  const { u, v, w, h } = faceFrame(W, face);
  const r = pickHotspot(w, h, sheet);
  const us = face.v.map(i => dot(W[i], u)), vs = face.v.map(i => dot(W[i], v));
  const u0 = Math.min(...us), v0 = Math.min(...vs);
  const [a0, b0, a1, b1] = r.rect;
  const uv = face.v.map((_, k) => {
    const s = w > 1e-9 ? (us[k] - u0) / w : 0, t = h > 1e-9 ? (vs[k] - v0) / h : 0;
    if (r.strip) return [(us[k] - u0) * (r.size[1] / h) / SHEET_METERS, b0 + t * (b1 - b0)];
    return [a0 + s * (a1 - a0), b0 + t * (b1 - b0)];
  });
  return { rect: r, uv, size: [w, h] };
}
