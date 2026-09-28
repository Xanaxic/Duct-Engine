// Procedural trim sheet texture drawn from TRIM_SHEET: panels with bevelled borders and bolts, a door, trim strips.
// Readable at blockout distance so it is obvious which hotspot each face picked.
import * as THREE from 'three';
import { TRIM_SHEET } from '../geo/hotspot.js';

let cached = null;

export function trimSheetTexture() {
  if (cached) return cached;
  const N = 1024, c = document.createElement('canvas');
  c.width = c.height = N;
  const g = c.getContext('2d');
  g.fillStyle = '#4e555b'; g.fillRect(0, 0, N, N);
  const px = r => [r[0] * N, (1 - r[3]) * N, (r[2] - r[0]) * N, (r[3] - r[1]) * N]; // v up -> canvas y down
  const bevel = (x, y, w, h, b, light, dark) => {
    g.fillStyle = light; g.fillRect(x, y, w, b); g.fillRect(x, y, b, h);
    g.fillStyle = dark; g.fillRect(x, y + h - b, w, b); g.fillRect(x + w - b, y, b, h);
  };
  const bolt = (x, y, r) => {
    g.fillStyle = '#2e3337'; g.beginPath(); g.arc(x, y, r + 1.5, 0, Math.PI * 2); g.fill();
    g.fillStyle = '#9aa2a8'; g.beginPath(); g.arc(x - 0.6, y - 0.6, r, 0, Math.PI * 2); g.fill();
  };
  for (const r of TRIM_SHEET) {
    const [x, y, w, h] = px(r.rect);
    if (r.strip) {
      const grad = g.createLinearGradient(0, y, 0, y + h);
      grad.addColorStop(0, '#7a8288'); grad.addColorStop(0.5, '#646c72'); grad.addColorStop(1, '#4a5157');
      g.fillStyle = grad; g.fillRect(x, y, w, h);
      g.fillStyle = 'rgba(0,0,0,.35)'; g.fillRect(x, y + h - Math.max(1, h * 0.12), w, Math.max(1, h * 0.12));
      g.fillStyle = 'rgba(255,255,255,.18)'; g.fillRect(x, y, w, Math.max(1, h * 0.08));
      if (h > 12) for (let k = 0; k < w; k += h * 2.2) g.fillRect(x + k, y + h * 0.2, 1.5, h * 0.6); // segment grooves
      if (r.name === 'Band 1 m') {
        g.fillStyle = '#c98a2e'; // hazard band reads as a trim from far away
        for (let k = -h; k < w; k += h * 0.8) { g.beginPath(); g.moveTo(x + k, y + h * 0.7); g.lineTo(x + k + h * 0.35, y + h * 0.7); g.lineTo(x + k + h * 0.75, y + h * 0.3); g.lineTo(x + k + h * 0.4, y + h * 0.3); g.fill(); }
      }
      continue;
    }
    const b = Math.max(3, Math.min(w, h) * 0.035);
    g.fillStyle = '#636b71'; g.fillRect(x, y, w, h);
    bevel(x, y, w, h, b, '#8b939a', '#353b40');
    const inset = Math.min(w, h) * 0.08;
    g.fillStyle = '#5a6268'; g.fillRect(x + inset, y + inset, w - inset * 2, h - inset * 2);
    bevel(x + inset, y + inset, w - inset * 2, h - inset * 2, b * 0.6, '#3c4247', '#7c848a');
    const br = Math.max(2.5, Math.min(w, h) * 0.02);
    for (const [bx, by] of [[x + inset * 0.5, y + inset * 0.5], [x + w - inset * 0.5, y + inset * 0.5], [x + inset * 0.5, y + h - inset * 0.5], [x + w - inset * 0.5, y + h - inset * 0.5]]) bolt(bx, by, br);
    if (r.name === 'Door') {
      g.fillStyle = '#3f464b'; g.fillRect(x + w * 0.46, y + inset, w * 0.08, h - inset * 2);
      g.fillStyle = '#c98a2e'; g.fillRect(x + inset, y + h * 0.48, w - inset * 2, h * 0.04);
    } else if (r.name.startsWith('Panel')) {
      g.strokeStyle = 'rgba(0,0,0,.35)'; g.lineWidth = Math.max(1, b * 0.5);
      for (let k = 1; k < 4; k++) { g.beginPath(); g.moveTo(x + inset * 1.6, y + inset + (h - inset * 2) * k / 4); g.lineTo(x + w - inset * 1.6, y + inset + (h - inset * 2) * k / 4); g.stroke(); }
    }
  }
  const t = new THREE.CanvasTexture(c);
  t.wrapS = t.wrapT = THREE.RepeatWrapping;
  t.colorSpace = THREE.SRGBColorSpace;
  t.anisotropy = 8;
  t.generateMipmaps = true;
  cached = t;
  return t;
}
