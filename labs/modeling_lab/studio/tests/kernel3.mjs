// Kernel v3: loose parts, plane cut (clip / knife), spin.
import assert from 'node:assert/strict';
import { allEdges, boxMesh, edgeVerts, faceNormal, isClosed, planeMesh, validate } from '../src/geo/mesh.js';
import { hollow } from '../src/geo/level.js';
import { looseParts, planeCut, spin } from '../src/geo/ops3.js';

let failed = 0;
const ok = (name, fn) => {
  try { fn(); console.log('PASS', name); } catch (e) { failed++; console.log('FAIL', name, '-', e.message.split('\n')[0]); }
};
const sound = (m, closed = true) => { assert.equal(validate(m), '', validate(m)); if (closed) assert.ok(isClosed(m), 'not closed'); };
const box = boxMesh([0, 0, 0], [2, 2, 2]);

ok('loose parts: two joined boxes split back into two', () => {
  const b = boxMesh([5, 0, 0], [1, 1, 1]);
  const joined = { v: [...box.v, ...b.v], f: [...box.f, ...b.f.map(f => ({ ...f, v: f.v.map(i => i + 8) }))] };
  const parts = looseParts(joined);
  assert.equal(parts.length, 2); parts.forEach(p => sound(p));
});
ok('loose parts: a single box stays one part', () => assert.equal(looseParts(box).length, 1));
ok('clip keep front: half box, closed with a cap', () => {
  const r = planeCut(box, [1, 0, 0], [1, 0, 0], 'front', true);
  sound(r.mesh); assert.ok(r.mesh.v.every(p => p[0] >= 1 - 1e-9));
});
ok('clip keep back at an angle: closed', () => {
  const n = [0.6, 0, 0.8];
  const r = planeCut(box, [1, 1, 1], n, 'back', true);
  sound(r.mesh);
});
ok('clip a hollow room in half: closed (two cap loops)', () => {
  const room = hollow(boxMesh([0, 0, 0], [4, 6, 3]), 0.2).mesh;
  const r = planeCut(room, [2, 0, 0], [1, 0, 0], 'front', true);
  sound(r.mesh);
});
ok('knife (both) on a box splits the faces it crosses, stays closed', () => {
  const r = planeCut(box, [0, 0, 1], [0, 0, 1], 'both', false);
  sound(r.mesh); assert.equal(r.mesh.f.length, 10); assert.equal(r.cut.length, 4);
});
ok('knife on selected faces only inserts points into neighbours (no T-junctions)', () => {
  const top = box.f.findIndex(f => faceNormal(box, f)[2] > 0.99);
  const r = planeCut(box, [1, 0, 0], [1, 0, 0], 'both', false, new Set([top]));
  sound(r.mesh); assert.equal(r.mesh.f.length, 7);
});
ok('spin a vertical edge 360 around Z makes a tube wall of 16 quads, valid', () => {
  const r = spin({ v: [[1, 0, 0], [1, 0, 2], [3, 3, 3]], f: [] }, ['0:1'], [0, 0, 0], [0, 0, 1], 360, 16);
  assert.ok(!r.error); assert.equal(validate(r.mesh), '');
  assert.equal(r.sel.faces.size, 16);
  assert.ok(r.mesh.f.every(f => { const n = faceNormal(r.mesh, f); const c = f.v.map(i => r.mesh.v[i]).reduce((s, p) => [s[0] + p[0], s[1] + p[1]], [0, 0]); return n[0] * c[0] + n[1] * c[1] > 0; }), 'normals face outward');
});
ok('spin 90 degrees makes an open quarter', () => {
  const r = spin({ v: [[1, 0, 0], [1, 0, 1], [2, 0, 0]], f: [{ v: [0, 1, 2], m: 'Blockout' }] }, ['0:1'], [0, 0, 0], [0, 0, 1], 90, 4);
  assert.equal(r.sel.faces.size, 4); assert.equal(validate(r.mesh), '');
});

console.log(failed ? `\n${failed} failed` : '\nall passed');
process.exitCode = failed ? 1 : 0;
