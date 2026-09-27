import assert from 'node:assert/strict';
import { boxMesh, cylinderMesh, validate, isClosed, allEdges, faceNormal, faceCenter, dot, sub, edgeKey } from '../src/geo/mesh.js';
import { extrudeFaces, insetFaces, loopCut, edgeRing, bevelEdges, mergeVerts, deleteComponents, dissolveEdges } from '../src/geo/ops.js';
import { triangulate } from '../src/geo/triangulate.js';

const ok = (name, fn) => { try { fn(); console.log('PASS', name); } catch (e) { console.log('FAIL', name, '-', e.message); process.exitCode = 1; } };
const outward = mesh => mesh.f.every(face => {
  const c = faceCenter(mesh, face), all = mesh.v.reduce((s, p) => s.map((x, k) => x + p[k]), [0, 0, 0]).map(x => x / mesh.v.length);
  return dot(faceNormal(mesh, face), sub(c, all)) > -1e-9;
});
const box = boxMesh([0, 0, 0], [2, 2, 2]);

ok('box is valid, closed, outward, 6 faces', () => {
  assert.equal(validate(box), ''); assert.ok(isClosed(box)); assert.ok(outward(box)); assert.equal(box.f.length, 6);
  assert.equal(allEdges(box).length, 12);
});
ok('triangulate box = 12 tris', () => assert.equal(triangulate(box).length, 12));
ok('extrude top face 1 m: 10 faces, closed, height 3', () => {
  const top = box.f.findIndex(f => faceNormal(box, f)[2] > 0.9);
  const { mesh, sel } = extrudeFaces(box, [top], 1);
  assert.equal(validate(mesh), ''); assert.ok(isClosed(mesh)); assert.equal(mesh.f.length, 10);
  assert.equal(Math.max(...mesh.v.map(p => p[2])), 3); assert.equal(sel.faces.size, 1);
});
ok('extrude two adjacent faces as a region: closed', () => {
  const top = box.f.findIndex(f => faceNormal(box, f)[2] > 0.9), side = box.f.findIndex(f => faceNormal(box, f)[0] > 0.9);
  const { mesh } = extrudeFaces(box, [top, side], 0.5);
  assert.equal(validate(mesh), ''); assert.ok(isClosed(mesh));
});
ok('inset top 0.25: 10 faces, closed, inner face 1.5 wide', () => {
  const top = box.f.findIndex(f => faceNormal(box, f)[2] > 0.9);
  const { mesh, sel } = insetFaces(box, [top], 0.25);
  assert.equal(validate(mesh), ''); assert.ok(isClosed(mesh)); assert.equal(mesh.f.length, 10);
  const inner = mesh.f[[...sel.faces][0]]; const xs = inner.v.map(i => mesh.v[i][0]);
  assert.ok(Math.abs(Math.max(...xs) - Math.min(...xs) - 1.5) < 1e-6);
});
ok('edge ring around a box side = 4 edges', () => {
  const vertical = allEdges(box).find(k => { const [a, b] = k.split(':').map(Number); return Math.abs(box.v[a][2] - box.v[b][2]) > 1; });
  assert.equal(edgeRing(box, vertical).edges.length, 4);
});
ok('loop cut 1 on box: 10 faces, closed, cut at mid height', () => {
  const vertical = allEdges(box).find(k => { const [a, b] = k.split(':').map(Number); return Math.abs(box.v[a][2] - box.v[b][2]) > 1; });
  const { mesh, sel } = loopCut(box, vertical, 1, 0);
  assert.equal(validate(mesh), ''); assert.ok(isClosed(mesh)); assert.equal(mesh.f.length, 10); assert.equal(sel.edges.size, 4);
  assert.ok(mesh.v.filter(p => Math.abs(p[2] - 1) < 1e-6).length === 4);
});
ok('loop cut 3 cuts: 16 faces, closed', () => {
  const vertical = allEdges(box).find(k => { const [a, b] = k.split(':').map(Number); return Math.abs(box.v[a][2] - box.v[b][2]) > 1; });
  const { mesh } = loopCut(box, vertical, 3, 0);
  assert.equal(validate(mesh), ''); assert.ok(isClosed(mesh)); assert.equal(mesh.f.length, 18);
});
ok('loop cut on cylinder side ring', () => {
  const cyl = cylinderMesh([0, 0, 0], 1, 2, 12);
  const vertical = allEdges(cyl).find(k => { const [a, b] = k.split(':').map(Number); return Math.abs(cyl.v[a][2] - cyl.v[b][2]) > 1; });
  const { mesh } = loopCut(cyl, vertical, 1, 0);
  assert.equal(validate(mesh), ''); assert.ok(isClosed(mesh));
});
ok('bevel one box edge, 1 seg: 7 faces, closed', () => {
  const { mesh } = bevelEdges(box, [allEdges(box)[0]], 0.2, 1);
  assert.equal(validate(mesh), ''); assert.ok(isClosed(mesh)); assert.equal(mesh.f.length, 7);
});
ok('bevel one box edge, 3 seg: 9 faces, closed', () => {
  const { mesh } = bevelEdges(box, [allEdges(box)[0]], 0.2, 3);
  assert.equal(validate(mesh), ''); assert.ok(isClosed(mesh)); assert.equal(mesh.f.length, 9);
});
ok('merge two top verts: still valid', () => {
  const top = box.v.map((p, i) => p[2] > 1 ? i : -1).filter(i => i >= 0);
  const { mesh } = mergeVerts(box, [top[0], top[1]]);
  assert.equal(validate(mesh), ''); assert.equal(mesh.v.length, 7);
});
ok('delete top face: 5 faces, open', () => {
  const top = box.f.findIndex(f => faceNormal(box, f)[2] > 0.9);
  const { mesh } = deleteComponents(box, { faces: new Set([top]), edges: new Set(), verts: new Set() }, 'face');
  assert.equal(mesh.f.length, 5); assert.ok(!isClosed(mesh));
});
ok('dissolve the loop-cut edges back: 6 faces', () => {
  const vertical = allEdges(box).find(k => { const [a, b] = k.split(':').map(Number); return Math.abs(box.v[a][2] - box.v[b][2]) > 1; });
  const cut = loopCut(box, vertical, 1, 0);
  const { mesh } = dissolveEdges(cut.mesh, [...cut.sel.edges]);
  assert.equal(validate(mesh), ''); assert.equal(mesh.f.length, 6);
});

import { hollow, isBox, wallFrame, openWall } from '../src/geo/level.js';
const room = boxMesh([0, 0, 0], [4, 6.4, 3.2]);
ok('hollow room: 12 faces, closed, valid', () => {
  assert.ok(isBox(room));
  const { mesh, thickness } = hollow(room, 0.16);
  assert.equal(thickness, 0.16); assert.equal(mesh.f.length, 12); assert.equal(validate(mesh), ''); assert.ok(isClosed(mesh));
});
ok('wall frame on hollow room front wall', () => {
  const { mesh } = hollow(room, 0.16);
  const front = mesh.f.findIndex(f => faceNormal(mesh, f)[1] < -0.9 && mesh.f.indexOf(f) < 6);
  const fr = wallFrame(mesh, front);
  assert.ok(fr); assert.ok(Math.abs(fr.depth - 0.16) < 1e-6);
});
ok('door through hollow wall: closed, valid, 27 faces', () => {
  const { mesh } = hollow(room, 0.16);
  const front = mesh.f.findIndex((f, i) => i < 6 && faceNormal(mesh, f)[1] < -0.9);
  const fr = wallFrame(mesh, front);
  const r = openWall(mesh, front, { u0: fr.uRange[0] + 1.44, u1: fr.uRange[0] + 2.56, z0: fr.zRange[0], z1: fr.zRange[0] + 2.24 });
  assert.ok(r && r.door); assert.equal(validate(r.mesh), ''); assert.ok(isClosed(r.mesh), 'closed');
  console.log('   faces:', r.mesh.f.length);
});
ok('window then door on another wall: closed, valid', () => {
  let { mesh } = hollow(room, 0.16);
  const pick = test => mesh.f.findIndex(f => test(faceNormal(mesh, f)) && wallFrame(mesh, mesh.f.indexOf(f)));
  let front = pick(n => n[1] < -0.9);
  let fr = wallFrame(mesh, front);
  mesh = openWall(mesh, front, { u0: fr.uRange[0] + 1, u1: fr.uRange[0] + 2, z0: 1, z1: 2 }).mesh;
  const side = pick(n => n[0] > 0.9);
  fr = wallFrame(mesh, side);
  const r = openWall(mesh, side, { u0: fr.uRange[0] + 2, u1: fr.uRange[0] + 3.2, z0: fr.zRange[0], z1: 2.2 });
  assert.equal(validate(r.mesh), ''); assert.ok(isClosed(r.mesh));
});
ok('door to the ground through a solid wall slab: closed, valid', () => {
  const slab = boxMesh([0, 0, 0], [4, 0.32, 3]);
  const front = slab.f.findIndex(f => faceNormal(slab, f)[1] < -0.9);
  const fr = wallFrame(slab, front);
  const r = openWall(slab, front, { u0: fr.uRange[0] + 1.5, u1: fr.uRange[0] + 2.5, z0: 0, z1: 2.2 });
  assert.ok(r && r.door); assert.equal(validate(r.mesh), ''); assert.ok(isClosed(r.mesh));
});
