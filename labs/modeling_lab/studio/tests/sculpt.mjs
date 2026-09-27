import assert from 'node:assert/strict';
import { validate } from '../src/geo/mesh.js';
import { dab, falloff, terrainGrid } from '../src/geo/sculpt.js';
let failed = 0;
const ok = (name, fn) => { try { fn(); console.log('PASS', name); } catch (e) { failed++; console.log('FAIL', name, '-', e.message.split('\n')[0]); } };
const g = terrainGrid(10, 10, 20);
const zAt = (m, x, y) => m.v.reduce((best, p) => Math.hypot(p[0] - x, p[1] - y) < Math.hypot(best[0] - x, best[1] - y) ? p : best)[2];
ok('grid 20x20 = 400 quads, valid', () => { assert.equal(g.f.length, 400); assert.equal(validate(g), ''); });
ok('falloff: 1 inside inner, 0 past outer, smooth between', () => { assert.equal(falloff(0.5, 1, 2), 1); assert.equal(falloff(2.5, 1, 2), 0); const m = falloff(1.5, 1, 2); assert.ok(m > 0.4 && m < 0.6); });
ok('raise: center up by strength, outside untouched', () => {
  const r = dab(g, [0, 0, 0], { mode: 'raise', inner: 1, outer: 3, strength: 0.5 });
  const m = { ...g, v: r.v };
  assert.ok(Math.abs(zAt(m, 0, 0) - 0.5) < 1e-9); assert.equal(zAt(m, 4.5, 4.5), 0);
  const mid = zAt(m, 2, 0); assert.ok(mid > 0 && mid < 0.5);
});
ok('lower: center goes down', () => { const r = dab(g, [0, 0, 0], { mode: 'lower', inner: 1, outer: 2, strength: 0.3 }); assert.ok(zAt({ ...g, v: r.v }, 0, 0) < 0); });
ok('smooth reduces a spike', () => {
  const spiky = { ...g, v: g.v.map(p => (Math.abs(p[0]) < 1e-9 && Math.abs(p[1]) < 1e-9 ? [p[0], p[1], 2] : [...p])) };
  const r = dab(spiky, [0, 0, 0], { mode: 'smooth', inner: 0.6, outer: 1.2, strength: 0.25 });
  assert.ok(zAt({ ...g, v: r.v }, 0, 0) < 2);
});
ok('flatten pulls toward the average height', () => {
  const raised = { ...g, v: dab(g, [0, 0, 0], { mode: 'raise', inner: 1, outer: 3, strength: 1 }).v };
  const r = dab(raised, [0, 0, 0], { mode: 'flatten', inner: 3, outer: 4, strength: 0.25 });
  const spread = m => { const zs = m.v.filter(p => Math.hypot(p[0], p[1]) < 2).map(p => p[2]); return Math.max(...zs) - Math.min(...zs); };
  assert.ok(spread({ ...g, v: r.v }) < spread(raised));
});
ok('noise is deterministic', () => { const a = dab(g, [0, 0, 0], { mode: 'noise', inner: 2, outer: 4, strength: 0.3 }); const b = dab(g, [0, 0, 0], { mode: 'noise', inner: 2, outer: 4, strength: 0.3 }); assert.deepEqual(a.v, b.v); });
process.exitCode = failed ? 1 : 0;
