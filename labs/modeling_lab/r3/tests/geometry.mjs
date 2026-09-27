import assert from 'node:assert/strict';
import { blockMesh, bounds, emptyScene, faceNormal } from '../src/mesh.js';
import block from '../src/verbs/block.js';
import { hollowMesh } from '../src/verbs/hollow.js';
import opening, { openMesh, openingCandidate } from '../src/verbs/opening.js';
import { triangulateMesh } from '../src/triangulate.js';
import { validateBlockNormals, validateMesh } from '../src/validate.js';
import { worldMesh } from '../src/transform.js';

let checks = 0;
function check(name, run) { run(); checks++; console.log(`PASS ${name}`); }
const box = blockMesh([0, 0, 0], 4, 6.4, 3.2);
check('Block is six closed faces', () => { assert.equal(box.faces.length, 6); assert.equal(validateMesh(box, true), ''); });
check('Zero-height Block is one face', () => assert.equal(blockMesh([0, 0, 0], 4, 6.4, 0).faces.length, 1));
check('Negative Block drag normalizes corners and normals point outward', () => {
  const negative = block.build({ before: emptyScene(), start: [4, 6.4, 0], snap: true },
    { width: -4, depth: -6.4, height: 3.2 }).objects[0];
  assert.deepEqual(worldMesh(negative).vertices, box.vertices);
  assert.deepEqual(negative.mesh.faces, box.faces);
  assert.equal(validateBlockNormals(negative.mesh), '');
});
const hollow = hollowMesh(box, 0.16).mesh;
check('Hollow is twelve closed faces', () => { assert.equal(hollow.faces.length, 12); assert.equal(validateMesh(hollow, true), ''); });
check('Hollow inner bounds', () => {
  const inner = { vertices: hollow.vertices.slice(8) };
  assert.deepEqual(bounds(inner), [[0.16, 3.84], [0.16, 6.24], [0.16, 3.04]]);
});
check('Hollow thickness clamps to 1.59', () => assert.equal(hollowMesh(box, 5).thickness, 1.59));
const front = hollow.faces.findIndex(face => face.verts.every(index => hollow.vertices[index][1] === 0));
check('Opening bottom snaps to door sill unless Ctrl is held', () => {
  const ctx = { candidate: openingCandidate(hollow, front), start: [2, 0, 0.36], phase: 'draw' };
  opening.begin(ctx);
  ctx.phase = 'draw';
  opening.pointer(ctx, { type: 'move', wallPoint: [3, 0, 2.2], snap: true, ctrl: false });
  assert.equal(ctx.params.sill, 0);
  opening.pointer(ctx, { type: 'move', wallPoint: [3, 0, 2.2], snap: false, ctrl: true });
  assert.equal(Number(ctx.params.sill.toFixed(2)), 0.2);
});
const door = openMesh(hollow, front, { width: 1.12, height: 2.24, sill: 0, offset: 1.28 });
check('Door has 27 closed valid faces', () => {
  assert.equal(door.mesh.faces.length, 27);
  assert.equal(validateMesh(door.mesh, true), '');
  assert.deepEqual([door.candidate.uMin + door.offset, door.candidate.uMin + door.offset + door.width], [1.44, 2.56]);
  assert.deepEqual([door.candidate.vMin + door.sill, door.candidate.vMin + door.sill + door.height]
    .map(value => Number(value.toFixed(2))), [0.16, 2.4]);
});
const window = openMesh(hollow, front, { width: 1.12, height: 1.12, sill: 0.96, offset: 1.28 });
check('Window has 30 closed valid faces', () => {
  assert.equal(window.mesh.faces.length, 30);
  assert.equal(validateMesh(window.mesh, true), '');
});
const side = door.mesh.faces.findIndex(face => faceNormal(door.mesh, face)[0] > 0.9999 &&
  face.verts.every(index => Math.abs(door.mesh.vertices[index][0] - 4) < 1e-7));
const second = openMesh(door.mesh, side, { width: 1.12, height: 1.12, sill: 0.96, offset: 2 });
check('Door and adjacent window remain closed without T-junctions', () => assert.equal(validateMesh(second.mesh, true), ''));
check('Triangulation is deterministic', () =>
  assert.equal(JSON.stringify(triangulateMesh(second.mesh)), JSON.stringify(triangulateMesh(second.mesh))));
console.log(`${checks} geometry checks passed`);
