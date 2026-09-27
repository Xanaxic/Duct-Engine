import assert from 'node:assert/strict';
import { parse } from '../src/io.js';
let failed = 0;
const ok = (n, f) => { try { f(); console.log('PASS', n); } catch (e) { failed++; console.log('FAIL', n, '-', e.message); } };
const good = { format: 'duct-modeling-scene', version: 1, scene: { next: 3, objects: [{ id: 'o1', name: 'Block_01', pos: [0, 0, 0], rot: [0, 0, 0], scl: [1, 1, 1], mesh: { v: [[0, 0, 0], [1, 0, 0], [1, 1, 0]], f: [{ v: [0, 1, 2], m: 'Blockout' }] } }] } };
ok('parse accepts a valid scene', () => assert.equal(parse(JSON.stringify(good)).scene.objects.length, 1));
ok('parse rejects non-JSON', () => assert.throws(() => parse('{oops'), /JSON/));
ok('parse rejects other formats', () => assert.throws(() => parse(JSON.stringify({ format: 'x' })), /Not a Duct/));
ok('parse rejects newer versions', () => assert.throws(() => parse(JSON.stringify({ ...good, version: 99 })), /newer/));
ok('parse rejects a face pointing past the vertex list', () => {
  const bad = structuredClone(good); bad.scene.objects[0].mesh.f[0].v = [0, 1, 7];
  assert.throws(() => parse(JSON.stringify(bad)), /damaged/);
});
ok('parse rejects NaN positions', () => {
  const bad = structuredClone(good); bad.scene.objects[0].pos = [0, null, 0];
  assert.throws(() => parse(JSON.stringify(bad)), /damaged/);
});
process.exitCode = failed ? 1 : 0;
