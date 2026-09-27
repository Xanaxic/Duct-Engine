// Kernel v2 checks: polygon-aware bevel, subdivide, bridge, fill, connect, triangulate, weld, dissolve.
import assert from 'node:assert/strict';
import { allEdges, boxMesh, cylinderMesh, edgeVerts, faceNormal, isClosed, validate } from '../src/geo/mesh.js';
import { loopCut } from '../src/geo/ops.js';
import { hollow, openWall, wallFrame } from '../src/geo/level.js';
import {
  bevelEdges, bridgeFaces, connectVerts, dissolveFaces, dissolveVerts, duplicateFaces, fillEdges, flipFaces,
  openEdges, subdivideFaces, triangulateFaces, weldVerts,
} from '../src/geo/ops2.js';

let failed = 0;
const ok = (name, fn) => {
  try { fn(); console.log('PASS', name); } catch (e) { failed++; console.log('FAIL', name, '-', e.message.split('\n')[0]); }
};
const sound = (mesh, closed = true) => { assert.equal(validate(mesh), '', validate(mesh)); if (closed) assert.ok(isClosed(mesh), 'not closed'); };
const box = boxMesh([0, 0, 0], [2, 2, 2]);
const topFace = m => m.f.findIndex(f => faceNormal(m, f)[2] > 0.99 && f.v.every(i => m.v[i][2] > 1.99));
const edgeAt = (m, test) => allEdges(m).find(k => test(...edgeVerts(k).map(i => m.v[i])));

ok('bevel 1 box edge: 7 faces, closed', () => { const r = bevelEdges(box, [allEdges(box)[0]], 0.2, 1); sound(r.mesh); assert.equal(r.mesh.f.length, 7); });
ok('bevel 1 box edge, 4 segments: 10 faces', () => { const r = bevelEdges(box, [allEdges(box)[0]], 0.2, 4); sound(r.mesh); assert.equal(r.mesh.f.length, 10); });
ok('bevel all 4 top edges (corner patches)', () => {
  const keys = allEdges(box).filter(k => edgeVerts(k).every(i => box.v[i][2] > 1.9));
  const r = bevelEdges(box, keys, 0.2, 2); sound(r.mesh);
});
ok('bevel all 12 edges of a box', () => { const r = bevelEdges(box, allEdges(box), 0.15, 2); sound(r.mesh); });
ok('bevel an edge of an n-gon face (roof after a door cut)', () => {
  const room = hollow(boxMesh([0, 0, 0], [4, 6.4, 3.2]), 0.16).mesh;
  const front = room.f.findIndex((f, i) => i < 6 && faceNormal(room, f)[1] < -0.9);
  const fr = wallFrame(room, front);
  const cut = openWall(room, front, { u0: fr.uRange[0] + 1.4, u1: fr.uRange[0] + 2.6, z0: fr.zRange[0], z1: 2.2 }).mesh;
  const roofEdge = edgeAt(cut, (a, b) => a[2] > 3.19 && b[2] > 3.19 && Math.abs(a[1]) < 1e-6 && Math.abs(b[1]) < 1e-6);
  const r = bevelEdges(cut, [roofEdge], 0.1, 3);
  assert.ok(!r.error, r.error); sound(r.mesh);
});
ok('bevel on a cylinder rim (16-gon cap)', () => {
  const c = cylinderMesh([0, 0, 0], 1, 2, 16);
  const rim = allEdges(c).filter(k => edgeVerts(k).every(i => c.v[i][2] > 1.9));
  const r = bevelEdges(c, rim, 0.1, 2); assert.ok(!r.error, r.error); sound(r.mesh);
});
ok('bevel after loop cuts (T-free quads)', () => {
  const vertical = edgeAt(box, (a, b) => Math.abs(a[2] - b[2]) > 1);
  const m = loopCut(box, vertical, 2, 0).mesh;
  const k = edgeAt(m, (a, b) => a[2] > 1.99 && b[2] > 1.99);
  const r = bevelEdges(m, [k], 0.1, 2); assert.ok(!r.error, r.error); sound(r.mesh);
});
ok('bevel width is clamped, never crosses the face', () => {
  const r = bevelEdges(box, [allEdges(box)[0]], 50, 1); sound(r.mesh); assert.ok(r.width < 2);
});
ok('subdivide top quad -> 4 (neighbours get midpoints, closed)', () => {
  const r = subdivideFaces(box, [topFace(box)]); sound(r.mesh); assert.equal(r.sel.faces.size, 4);
});
ok('subdivide all faces twice', () => {
  let m = box; for (let k = 0; k < 2; k++) m = subdivideFaces(m, m.f.map((_, i) => i)).mesh;
  sound(m); assert.equal(m.f.length, 96);
});
ok('flip face reverses normal', () => { const t = topFace(box); const r = flipFaces(box, [t]); assert.ok(faceNormal(r.mesh, r.mesh.f[t])[2] < -0.99); });
ok('bridge two opposite faces of a hollow room makes a closed tube', () => {
  const two = { v: [...boxMesh([0, 0, 0], [1, 1, 1]).v, ...boxMesh([3, 0, 0], [1, 1, 1]).v], f: [] };
  const a = boxMesh([0, 0, 0], [1, 1, 1]), b = boxMesh([3, 0, 0], [1, 1, 1]);
  two.f = [...a.f, ...b.f.map(f => ({ ...f, v: f.v.map(i => i + 8) }))];
  const fa = two.f.findIndex(f => faceNormal(two, f)[0] > 0.99 && f.v[0] < 8);
  const fb = two.f.findIndex(f => faceNormal(two, f)[0] < -0.99 && f.v[0] >= 8);
  const r = bridgeFaces(two, fa, fb); assert.ok(!r.error, r.error); sound(r.mesh); assert.equal(r.mesh.f.length, 14);
});
ok('fill closes a deleted face', () => {
  const t = topFace(box); const open = { ...box, f: box.f.filter((_, i) => i !== t) };
  const r = fillEdges(open, openEdges(open)); assert.ok(!r.error, r.error); sound(r.mesh); assert.ok(faceNormal(r.mesh, r.mesh.f[r.mesh.f.length - 1])[2] > 0.99);
});
ok('connect two opposite verts of the top face splits it', () => {
  const t = box.f[topFace(box)].v; const r = connectVerts(box, t[0], t[2]); sound(r.mesh); assert.equal(r.mesh.f.length, 7);
});
ok('triangulate top face -> 2 tris, closed', () => { const r = triangulateFaces(box, [topFace(box)]); sound(r.mesh); assert.equal(r.mesh.f.length, 7); });
ok('duplicate faces makes an open island', () => { const r = duplicateFaces(box, [topFace(box)]); assert.equal(r.mesh.f.length, 7); assert.equal(validate(r.mesh), ''); });
ok('weld by distance merges a doubled box', () => {
  const b = boxMesh([0, 0, 0], [1, 1, 1]); const d = { v: [...b.v, ...b.v.map(p => p.map(x => x + 1e-4))], f: b.f };
  const r = weldVerts(d, null, 1e-3); assert.equal(r.mesh.v.length, 8); assert.equal(r.merged, 8);
});
ok('dissolve faces merges the 4 subdivided quads back into one', () => {
  const s = subdivideFaces(box, [topFace(box)]);
  const r = dissolveFaces(s.mesh, [...s.sel.faces]); sound(r.mesh);
  assert.equal(r.mesh.f.filter(f => faceNormal(r.mesh, f)[2] > 0.99).length, 1);
});
ok('dissolve vertex (center of a subdivided face)', () => {
  const s = subdivideFaces(box, [topFace(box)]);
  const center = s.mesh.v.findIndex(p => Math.abs(p[0] - 1) < 1e-6 && Math.abs(p[1] - 1) < 1e-6 && p[2] > 1.99);
  const r = dissolveVerts(s.mesh, [center]); assert.ok(!r.error, r.error); sound(r.mesh);
});

console.log(failed ? `\n${failed} failed` : '\nall passed');
process.exitCode = failed ? 1 : 0;
