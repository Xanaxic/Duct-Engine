import assert from 'node:assert/strict';
import { hotspotUV, pickHotspot, TRIM_SHEET } from '../src/geo/hotspot.js';
let failed = 0;
const ok = (n, f) => { try { f(); console.log('PASS', n); } catch (e) { failed++; console.log('FAIL', n, '-', e.message); } };
const pick = (w, h) => pickHotspot(w, h).name;
ok('big wall 4x3 -> a large panel', () => assert.ok(['Panel XL', 'Panel Wide'].includes(pick(4, 3)), pick(4, 3)));
ok('door-shaped 1.1x2.2 -> Door', () => assert.equal(pick(1.1, 2.2), 'Door'));
ok('1x1 -> Plate', () => assert.equal(pick(1, 1), 'Plate'));
ok('16 cm jamb x 2.2 m tall -> Trim 16', () => assert.equal(pick(2.2, 0.16), 'Trim 16'));
ok('8 cm ledge 3 m long -> Trim 8', () => assert.equal(pick(3, 0.08), 'Trim 8'));
ok('1 m band 6 m long -> Band 1 m', () => assert.equal(pick(6, 1), 'Band 1 m'));
ok('panel UVs stay inside their rect', () => {
  const W = [[0, 0, 0], [2, 0, 0], [2, 0, 2], [0, 0, 2]];
  const r = hotspotUV(W, { v: [0, 1, 2, 3] });
  const [a0, b0, a1, b1] = r.rect.rect;
  assert.ok(r.uv.every(([u, v]) => u >= a0 - 1e-9 && u <= a1 + 1e-9 && v >= b0 - 1e-9 && v <= b1 + 1e-9));
});
ok('strip UVs keep constant density: 4 m uses half the 8 m strip, 12 m repeats', () => {
  const span = len => { const W = [[0, 0, 0], [len, 0, 0], [len, 0, 0.16], [0, 0, 0.16]]; const r = hotspotUV(W, { v: [0, 1, 2, 3] }); assert.equal(r.rect.name, 'Trim 16'); return Math.max(...r.uv.map(p => p[0])); };
  assert.ok(Math.abs(span(4) - 0.5) < 1e-9, String(span(4)));
  assert.ok(span(12) > 1, 'repeats past one sheet width');
});
ok('every rect is inside the sheet', () => assert.ok(TRIM_SHEET.every(r => r.rect.every(x => x >= 0 && x <= 1))));
process.exitCode = failed ? 1 : 0;
