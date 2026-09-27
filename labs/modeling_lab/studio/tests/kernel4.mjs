import assert from 'node:assert/strict';
import { boxMesh, faceNormal, isClosed, validate } from '../src/geo/mesh.js';
import { sewBorders, openLoops } from '../src/geo/ops4.js';
import { applyUV, uvFor } from '../src/geo/uv.js';
let failed = 0;
const ok = (n, f) => { try { f(); console.log('PASS', n); } catch (e) { failed++; console.log('FAIL', n, '-', e.message.split('\n')[0]); } };
// Two open-ended tubes facing each other (like two corridor pieces) -> sew closes the gap.
const tube = x0 => { const b = boxMesh([x0, 0, 0], [2, 2, 2]); return { ...b, f: b.f.filter(f => { const n = faceNormal(b, f); return Math.abs(n[0]) < 0.5; }) }; };
const a = tube(0), b = tube(2.5);
const two = { v: [...a.v, ...b.v], f: [...a.f, ...b.f.map(f => ({ ...f, v: f.v.map(i => i + a.v.length) }))] };
ok('two tubes have 4 open loops', () => assert.equal(openLoops(two).length, 4));
ok('sew the facing borders: gap closed, still valid, 2 open loops left', () => {
  const r = sewBorders(two, null);
  assert.ok(!r.error, r.error); assert.equal(validate(r.mesh), ''); assert.equal(openLoops(r.mesh).length, 2);
});
ok('uv world mode: face moving keeps world UV', () => { const m = boxMesh([0, 0, 0], [1, 1, 1]); const f = m.f[1]; const uv = uvFor(m, f, { mode: 'world', scale: [1, 1], offset: [0, 0], rot: 0 }); assert.equal(uv.length, 4); });
ok('uv fit maps a face to 0..1', () => {
  const m = boxMesh([0, 0, 0], [2, 3, 1]); const top = m.f.find(f => faceNormal(m, f)[2] > 0.9);
  const uv = uvFor(m, top, { mode: 'fit', scale: [1, 1], offset: [0, 0], rot: 0 });
  const us = uv.map(p => p[0]), vs = uv.map(p => p[1]);
  assert.ok(Math.abs(Math.min(...us)) < 1e-9 && Math.abs(Math.max(...us) - 1) < 1e-9 && Math.abs(Math.max(...vs) - 1) < 1e-9);
});
ok('applyUV stores per-face settings', () => { const m = boxMesh([0, 0, 0], [1, 1, 1]); const r = applyUV(m, [0, 1], { mode: 'fit' }); assert.equal(r.f[0].uv.mode, 'fit'); assert.equal(r.f[2].uv, undefined); });
process.exitCode = failed ? 1 : 0;
